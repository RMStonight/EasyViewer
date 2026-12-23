// Native benchmark. Each complete stdout line is a JSON record.
#ifdef _WIN32
// OCCT excludes parts of Win32 if it includes windows.h first.
#include <windows.h>
#include <psapi.h>
#else
#include "CocoaBenchPool.h"
#include <mach/mach.h>
#include <malloc/malloc.h>
#include <sys/sysctl.h>
#endif
#include "app/MainWindow.h"
#include "cad/Demo.h"
#include "cad/GlbExport.h"
#include "cad/StepImport.h"
#include "view/Viewport.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMouseEvent>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <BRep_Tool.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Standard_Version.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace rcv;

void report(const QJsonObject& record) {
    std::cout << QJsonDocument(record).toJson(QJsonDocument::Compact).constData() << std::endl;
}

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

double ms(qint64 ns) { return double(ns) / 1e6; }

#ifdef Q_OS_WIN
constexpr auto nativePlatform = "windows";

PROCESS_MEMORY_COUNTERS_EX memoryCounters() {
    PROCESS_MEMORY_COUNTERS_EX stats{};
    stats.cb = sizeof(stats);
    require(GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&stats), stats.cb), "memory counters unavailable");
    return stats;
}

qint64 residentBytes() { return qint64(memoryCounters().WorkingSetSize); }

void recordMemory(QJsonObject& row, bool closed = false) {
    // Windows private commit is not a malloc heap statistic.
    const auto stats = memoryCounters();
    row[closed ? "privateAfterCloseBytes" : "privateBytes"] = qint64(stats.PrivateUsage);
    row[closed ? "rssAfterCloseBytes" : "rssBytes"] = qint64(stats.WorkingSetSize);
}
#else
constexpr auto nativePlatform = "cocoa";
qint64 residentBytes() {
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    require(task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                      reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS,
            "RSS unavailable");
    return static_cast<qint64>(info.resident_size);
}

QJsonObject heapStats() {
    malloc_statistics_t stats{};
    malloc_zone_statistics(nullptr, &stats);
    return {{"inUseBytes", qint64(stats.size_in_use)}, {"allocatedBytes", qint64(stats.size_allocated)},
            {"blocks", qint64(stats.blocks_in_use)}};
}

void recordMemory(QJsonObject& row, bool closed = false) {
    row[closed ? "mallocAfterClose" : "malloc"] = heapStats();
    row[closed ? "rssAfterCloseBytes" : "rssBytes"] = residentBytes();
}
#endif

QJsonObject machine() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX stats{};
    stats.dwLength = sizeof(stats);
    const bool ramKnown = GlobalMemoryStatusEx(&stats);
    const auto memory = stats.ullTotalPhys;
    const auto chip = qEnvironmentVariable("PROCESSOR_IDENTIFIER", "unknown");
    SYSTEM_POWER_STATUS power{};
    QString supply = "unknown";
    if (GetSystemPowerStatus(&power) && power.ACLineStatus <= 1)
        supply = power.ACLineStatus ? "AC" : "battery";
#else
    char cpu[256]{};
    quint64 memory = 0;
    size_t n = sizeof cpu;
    const bool cpuKnown = sysctlbyname("machdep.cpu.brand_string", cpu, &n, nullptr, 0) == 0;
    const auto chip = cpuKnown ? QString::fromUtf8(cpu) : QStringLiteral("unknown");
    n = sizeof memory;
    const bool ramKnown = sysctlbyname("hw.memsize", &memory, &n, nullptr, 0) == 0;
    QProcess power;
    power.start("/usr/bin/pmset", {"-g", "batt"});
    QString supply = "unknown";
    if (power.waitForFinished(3000)) {
        const auto source = power.readLine();
        if (source.contains("AC Power")) supply = "AC";
        else if (source.contains("Battery Power")) supply = "battery";
    }
#endif
#ifdef RCV_BUILD_ID
    const QString build = RCV_BUILD_ID;
#elif defined(NDEBUG)
    const QString build = "NDEBUG";
#else
    const QString build = "debug";
#endif
    return {{"event", "environment"}, {"os", QSysInfo::prettyProductName()},
            {"architecture", QSysInfo::currentCpuArchitecture()}, {"power", supply},
            {"chip", chip},
            {"ramBytes", ramKnown ? QJsonValue(qint64(memory)) : QJsonValue()},
            {"qt", qVersion()}, {"occt", OCC_VERSION_COMPLETE}, {"build", build},
            {"display", "shaded+edges"}, {"projection", "orthographic"}};
}

void expose(MainWindow& w) {
    w.show();
    require(QTest::qWaitForWindowExposed(&w) && QTest::qWaitFor([&] { return w.viewport()->ready(); }),
            "native viewport unavailable");
    w.viewport()->setEdges(true);
}

void mouse(Viewport* v, QEvent::Type type, const QPointF& point, Qt::MouseButton button) {
    QMouseEvent event(type, point, v->mapToGlobal(point),
                      type == QEvent::MouseMove ? Qt::NoButton : button,
                      type == QEvent::MouseButtonRelease ? Qt::NoButton : button, Qt::NoModifier);
    QApplication::sendEvent(v, &event);
}

int lastPlate(const Document& doc) {
    // Pick an outermost top face from actual positions, independent of tree order.
    int target = -1;
    std::array<double, 3> best{};
    for (int i = 0; i < doc.nodes.size(); ++i) {
        const auto& node = doc.nodes[i];
        if (node.shape.IsNull()) continue;
        const auto& hi = node.bounds.max;
        const std::array rank{hi[2], hi[1], hi[0]};
        if (target < 0 || rank > best) {
            best = rank;
            target = i;
        }
    }
    require(target >= 0, "no leaf to pick");
    return target;
}

QJsonObject sceneStats(Viewport* v) {
    const auto doc = v->document();
    qint64 triangles = 0, uniqueTriangles = 0, faces = 0;
    int leaves = 0, displayed = 0;
    QSet<QString> definitions;
    for (int i = 0; i < doc->nodes.size(); ++i) {
        const auto& node = doc->nodes[i];
        if (node.shape.IsNull()) continue;
        ++leaves;
        displayed += v->isDisplayed(i);
        int count = 0;
        for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
            ++faces;
            TopLoc_Location loc;
            const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
            require(!mesh.IsNull(), "missing triangulation");
            count += mesh->NbTriangles();
        }
        triangles += count;
        if (!definitions.contains(node.definitionId)) uniqueTriangles += count;
        definitions.insert(node.definitionId);
    }
    require(leaves && leaves == displayed, "undisplayed occurrence");
    const auto map = v->pixelMap();
    return {{"displayed", displayed}, {"leaves", leaves}, {"definitions", definitions.size()},
            {"faces", faces}, {"triangles", triangles}, {"definitionTriangles", uniqueTriangles},
            {"widthPx", map.pixelWidth}, {"heightPx", map.pixelHeight}, {"dpr", v->devicePixelRatioF()}};
}

void checkLocalScene(Viewport* v) {
    const auto doc = v->document();
    auto diagonal = [](const Bounds& b) { return std::hypot(b.span(0), b.span(1), b.span(2)); };
    const double extent = diagonal(doc->bounds);
    std::array<qint64,5> triangles{};
    const std::array<double,4> fractions{.01, .02, .04, .08};
    for (const auto& node : doc->nodes) {
        if (node.shape.IsNull()) continue;
        const auto ratio = diagonal(node.bounds) / extent;
        const auto bin = std::upper_bound(fractions.begin(), fractions.end(), ratio) - fractions.begin();
        triangles[bin] += node.displayTriangleCount;
    }
    QJsonArray costs;
    for (auto count : triangles) costs.append(count);
    // Pick a real surface instead of the center of a bounding box, which
    // may be empty. Rank triangles by area in the orthographic image plane.
    const auto eye = v->camera().eye;
    const gp_XYZ axis(eye[0], eye[1], eye[2]);
    double area = 0.;
    gp_Pnt target;
    for (const auto& node : doc->nodes) {
        if (node.shape.IsNull()) continue;
        for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
            TopLoc_Location loc;
            const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
            for (int i = 1; i <= mesh->NbTriangles(); ++i) {
                int ia, ib, ic;
                mesh->Triangle(i).Get(ia, ib, ic);
                const auto a = mesh->Node(ia).Transformed(loc.Transformation()).XYZ();
                const auto b = mesh->Node(ib).Transformed(loc.Transformation()).XYZ();
                const auto c = mesh->Node(ic).Transformed(loc.Transformation()).XYZ();
                const auto weight = std::abs((b-a).Crossed(c-a).Dot(axis));
                if (weight > area) {
                    area = weight;
                    target.SetXYZ((a+b+c) / 3.);
                }
            }
        }
    }
    require(area > 0., "no projected surface available");
    const auto p = v->project(target);
    require(v->rect().contains(p.toPoint()), "projected point outside the viewport");
    QElapsedTimer timer;
    timer.start();
    mouse(v, QEvent::MouseButtonPress, p, Qt::LeftButton);
    mouse(v, QEvent::MouseButtonRelease, p, Qt::LeftButton);
    const auto hit = v->selected();
    report({{"event", "localPick"}, {"selected", hit.valid()}, {"hovered", v->hovered().valid()},
            {"nodes", v->selectedNodes().size()}, {"pickMs", ms(timer.nsecsElapsed())},
            {"trianglesByRelativeSize", costs}});
    require(hit.valid() && hit.generation == doc->generation && v->isDisplayed(hit.node),
            "projected surface pick failed");
    v->clearSelection();
}

QJsonObject openModel(MainWindow& w, const QString& path, bool privateModel = false) {
    auto* v = w.viewport();
    QEventLoop loop;
    QElapsedTimer timer;
    qint64 ais = -1, installed = -1, firstFrame = -1;
    QObject::connect(v, &Viewport::sceneSubmitted, &loop, [&](qint64 elapsed) { ais = elapsed; });
    QObject::connect(&w, &MainWindow::opened, &loop, [&] { installed = timer.nsecsElapsed(); });
    QObject::connect(&w, &MainWindow::openFailed, &loop, [&] { loop.exit(1); });
    QObject::connect(v, &Viewport::failed, &loop, [&] { loop.exit(1); });
    QObject::connect(v, &Viewport::frameDrawn, &loop, [&] {
        if (installed < 0 || firstFrame >= 0) return;
        firstFrame = timer.nsecsElapsed();
        loop.quit();
    });
    QTimer timeout;
    QObject::connect(&timeout, &QTimer::timeout, &loop, [&] { loop.exit(2); });
    timeout.start(privateModel ? 600000 : 60000);
    timer.start();
    w.replaceFile(path);
    require(loop.exec() == 0 && firstFrame > 0 && ais >= 0 && !w.loading(), "open or frame failed");
    const auto doc = v->document();
    require(doc && doc->fileName == QFileInfo(path).fileName(), "stale document");
    if (privateModel) {
        const auto& t = doc->stepTimings;
        return {{"event", "localOpen"}, {"fileBytes", QFileInfo(path).size()},
                {"complete", doc->complete}, {"canMeasure", doc->canMeasure()},
                {"readMs", ms(t.readNs)}, {"transferMs", ms(t.transferNs)},
                {"extractMs", ms(t.extractNs)}, {"meshMs", ms(t.meshNs)},
                {"submitMs", ms(ais)}, {"installedMs", ms(installed)},
                {"firstFrameMs", ms(firstFrame)}, {"rssBytes", residentBytes()},
                {"scene", sceneStats(v)}};
    }
    require(doc->complete, "incomplete fixture");
    const int target = lastPlate(*doc);
    const auto& box = doc->nodes[target].bounds;
    const gp_Pnt top((box.min[0] + box.max[0]) * .5, (box.min[1] + box.max[1]) * .5, box.max[2]);
    const auto point = v->project(top);
    mouse(v, QEvent::MouseButtonPress, point, Qt::LeftButton);
    mouse(v, QEvent::MouseButtonRelease, point, Qt::LeftButton);
    const auto pick = v->selected();
    const auto selected = timer.nsecsElapsed();
    require(pick.valid() && pick.generation == doc->generation && pick.node == target,
            "first pick did not select target occurrence");
    const auto& t = doc->stepTimings;
    const QJsonObject phases{{"readParse", ms(t.readNs)}, {"transfer", ms(t.transferNs)},
                             {"extractXde", ms(t.extractNs)}, {"mesh", ms(t.meshNs)},
                             {"aisSubmit", ms(ais)}, {"untilInstalled", ms(installed)},
                             {"untilFirstFrame", ms(firstFrame)}, {"untilPick", ms(selected)}};
    return {{"file", doc->fileName}, {"fileBytes", QFileInfo(path).size()}, {"timesMs", phases},
            {"rssBytes", residentBytes()}, {"scene", sceneStats(v)}, {"selectedNode", target},
            {"pickWorld", QJsonArray{top.X(), top.Y(), top.Z()}}};
}

void hotOpens(MainWindow& w, const QString& path) {
    QMap<QString, QVector<double>> samples;
    QJsonObject scene;
    for (int i = 0; i <= 5; ++i) {
        auto row = openModel(w, path);
        row["event"] = i == 0 ? "firstOpen" : "warmOpen";
        row["iteration"] = i;
        report(row);
        if (!i) continue;
        const auto current = row.value("scene").toObject();
        if (i == 1) scene = current;
        require(scene == current, "test geometry, visibility or viewport changed");
        const auto times = row.value("timesMs").toObject();
        for (auto it = times.cbegin(); it != times.cend(); ++it)
            samples[it.key()].append(it.value().toDouble());
    }
    QJsonObject medians;
    for (auto it = samples.begin(); it != samples.end(); ++it) {
        auto& values = it.value();
        std::sort(values.begin(), values.end());
        medians[it.key()] = values.at(values.size() / 2);
    }
    report({{"event", "warmMedian"}, {"file", QFileInfo(path).fileName()}, {"timesMs", medians}});
}

void rotate(Viewport* v, bool privateModel = false) {
    // A fresh mouse move is delivered only after the preceding Redraw returned.
    // Sample completion-to-completion gaps, including event processing and swap.
    v->clearSelection();
    QEventLoop frame;
    QElapsedTimer clock;
    qint64 drawn = -1;
    QObject::connect(v, &Viewport::frameDrawn, &frame, [&] {
        drawn = clock.nsecsElapsed();
        frame.quit();
    });
    QObject::connect(v, &Viewport::failed, &frame, [&] { frame.exit(1); });
    QTimer timeout;
    QObject::connect(&timeout, &QTimer::timeout, &frame, [&] { frame.exit(2); });
    timeout.start(90000);
    const auto center = QPointF(v->rect().center());
    const double radius = std::min(v->width(), v->height()) * .23;
    const auto initial = sceneStats(v);
    const auto initialRss = residentBytes();
    QPointF point = center;
    mouse(v, QEvent::MouseButtonPress, point, Qt::MiddleButton);
    QVector<double> gaps;
    qint64 start = -1;
    int changed = 0;
    clock.start();
    for (int i = 0; start < 0 || drawn - start < 30'000'000'000LL; ++i) {
        const auto previous = drawn;
        const auto camera = v->camera();
        point = center + radius * QPointF(std::cos(.028 * i), std::sin(.028 * i));
        mouse(v, QEvent::MouseMove, point, Qt::MiddleButton);
        require(frame.exec() == 0 && drawn > previous, "rotation redraw timeout");
        if (start >= 0) {
            gaps.append(ms(drawn - previous));
            changed += v->camera().eye != camera.eye;
        } else if (drawn >= 1'000'000'000LL) {
            start = drawn;
        }
    }
    const auto released = clock.nsecsElapsed();
    mouse(v, QEvent::MouseButtonRelease, point, Qt::MiddleButton);
    const double releaseMs = ms(clock.nsecsElapsed() - released);
    require(changed == gaps.size() && !gaps.empty() && sceneStats(v) == initial,
            "camera stopped rotating or visible scene changed");
    QJsonArray samples;
    for (auto gap : gaps) samples.append(gap);
    std::sort(gaps.begin(), gaps.end());
    const auto p95 = gaps.at(qsizetype(std::ceil(.95 * gaps.size())) - 1);
    auto over = [&](double limit) { return gaps.end() - std::upper_bound(gaps.begin(), gaps.end(), limit); };
    report({{"event", "rotation"}, {"file", privateModel ? QStringLiteral("local") : v->document()->fileName},
            {"frames", gaps.size()}, {"releaseMs", releaseMs}, {"medianMs", gaps.at(gaps.size()/2)},
            {"durationMs", ms(drawn - start)}, {"warmupMs", ms(start)}, {"p95Ms", p95},
            {"maxMs", gaps.last()}, {"over33_3ms", over(33.3)}, {"over100ms", over(100.)},
            {"rssStartBytes", initialRss}, {"rssEndBytes", residentBytes()}, {"scene", initial},
            {"samplesMs", samples}});
}

const QStringList files{"F01_mount.step", "F02_platform.stp", "F09_array.step"};

void settle() {
    QTest::qWait(100);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

void isolate(const QDir& dir) {
    auto sample = [](const QString& group, int iteration, QJsonObject row = {}) {
        settle();
        row["event"] = "isolate";
        row["group"] = group;
        row["iteration"] = iteration;
        row["widgets"] = QApplication::allWidgets().size();
        row["windows"] = QApplication::allWindows().size();
        row["liveContexts"] = Viewport::liveContexts();
        row["liveDrivers"] = Viewport::liveDrivers();
        recordMemory(row);
        report(row);
    };
    // Exercise repeated reloads in a single persistent window. Compare
    // equal phases of successive three-file sequences, including the last pick.
    sample("start", 0);
    {
        MainWindow w;
        expose(w);
        for (int i = 0; i < 21; ++i) {
            std::weak_ptr<const Document> previous = w.viewport()->document();
            std::weak_ptr<const XdeStorage> previousXde = w.viewport()->document()->xde;
            const auto row = openModel(w, dir.filePath(files.at(i % files.size())));
            sample("reuseWindow", i + 1, {{"file", row.value("file")}, {"scene", row.value("scene")},
                   {"previousDocumentAlive", !previous.expired()}, {"previousXdeAlive", !previousXde.expired()}});
        }
        require(w.close(), "reuse window did not close");
    }
    sample("reuseClosed", 0);
    // Remove the import queue, then compare an ordinary native child against
    // the OCCT child with just the demo and the complete demo window with docks.
    for (int group = 0; group < 3; ++group) {
        for (int i = 1; i <= 10; ++i) {
            {
#ifdef Q_OS_MACOS
                CocoaBenchPool pool;
#endif
                if (group == 2) {
                    MainWindow w;
                    expose(w);
                    require(w.close(), "demo window did not close");
                } else {
                    QWidget host;
                    host.resize(960, 700);
                    QWidget* child = nullptr;
                    if (group == 0) {
                        child = new QWidget(&host);
                        child->setAttribute(Qt::WA_NativeWindow);
                    } else {
                        auto* v = new Viewport(&host);
                        require(v->setDocument(makeDemo()), "demo setup failed");
                        child = v;
                    }
                    child->setGeometry(host.rect());
                    host.show();
                    require(QTest::qWaitForWindowExposed(&host), "control window unavailable");
                    if (auto* v = qobject_cast<Viewport*>(child))
                        require(QTest::qWaitFor([&] { return v->ready(); }), "demo viewport unavailable");
                    require(host.close(), "control window did not close");
                }
            }
            sample(group == 0 ? "nativeWidget" : group == 1 ? "demoViewport" : "demoMainWindow", i);
        }
    }
}

void cycles(const QDir& dir) {
    QVector<std::weak_ptr<const Document>> documents;
    QVector<std::weak_ptr<const XdeStorage>> stores;
    QTemporaryDir temp;
    require(temp.isValid(), "cannot create export test directory");
    QJsonObject before{{"event", "beforeCycles"}, {"liveContexts", Viewport::liveContexts()},
                       {"liveDrivers", Viewport::liveDrivers()}};
    recordMemory(before);
    report(before);
    for (int i = 0; i < 20; ++i) {
        const auto& name = files.at(i % files.size());
        QJsonObject row;
        {
#ifdef Q_OS_MACOS
            CocoaBenchPool pool;
#endif
            MainWindow w;
            expose(w);
            row = openModel(w, dir.filePath(name));
            auto* v = w.viewport();
            row["liveContexts"] = Viewport::liveContexts();
            row["liveDrivers"] = Viewport::liveDrivers();
            documents.append(v->document());
            stores.append(v->document()->xde);
            if (i % 3 == 0) {
                QSignalSpy replaced(&w, &MainWindow::opened);
                QSignalSpy failed(&w, &MainWindow::openFailed);
                w.replaceFile(dir.filePath(files.last()));
                require(w.loading(), "cancelled request was not started");
                w.cancelLoad();
                require(QTest::qWaitFor([&] { return !w.loading(); }, 30000)
                        && replaced.isEmpty() && failed.isEmpty() && documents.last().lock() == v->document(),
                        "late callback changed the current model");
                row["cancelledOpen"] = files.last();
            } else if (i % 3 == 1) {
                const auto output = temp.filePath(QString::number(i) + ".glb");
                require(exportGlb(*v->document(), output, false).isEmpty() && QFileInfo(output).size() > 0,
                        "GLB export failed");
                row["glbBytes"] = QFileInfo(output).size();
            }
            const auto count = v->document()->nodes.size();
            require(w.close() && !v->document() && !v->ready(), "view did not close");
            int shown = 0;
            for (int j = 0; j < count; ++j) shown += v->isDisplayed(j);
            row["displayedAfterClose"] = shown;
        }
        settle();
        auto alive = [](const auto& p) { return !p.expired(); };
        const auto live = std::count_if(documents.cbegin(), documents.cend(), alive);
        const auto xde = std::count_if(stores.cbegin(), stores.cend(), alive);
        row["event"] = "cycle";
        row["iteration"] = i + 1;
        row["documentsAfterClose"] = live;
        row["xdeOwnersAfterClose"] = xde;
        row["contextsAfterClose"] = Viewport::liveContexts();
        row["driversAfterClose"] = Viewport::liveDrivers();
        row["widgetsAfterClose"] = QApplication::allWidgets().size();
        row["windowsAfterClose"] = QApplication::allWindows().size();
        recordMemory(row, true);
        report(row);
        require(!live && !xde && !row.value("displayedAfterClose").toInt(), "retained scene after close");
    }
    require(Viewport::liveContexts() == 0 && Viewport::liveDrivers() == 0,
            "retained interactive context or driver after cycles");
}
}

int main(int argc, char** argv) {
    QElapsedTimer startup;
    startup.start();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    try {
        auto args = app.arguments();
        const bool repeat = args.removeAll("--repeat") != 0;
        if (args.size() == 3 && args[1] == "--model") {
            // Real models may be partial and do not have a known pick target.
            // No source paths, model names, geometry, labels or screenshots in the report.
            Message::DefaultMessenger()->ChangePrinters().Clear();
            require(QApplication::platformName() == nativePlatform, "native desktop required");
            const auto path = args[2];
            const auto suffix = QFileInfo(path).suffix().toLower();
            require(suffix == "stp" || suffix == "step", "provide one local STEP");
            report(machine());
            MainWindow w;
            expose(w);
            const auto initial = openModel(w, path, true);
            report(initial);
            checkLocalScene(w.viewport());
            settle();
            // Count actual idle redraws separately from camera input. A Cocoa
            // expose/resize cycle can otherwise hide behind the rotation rate.
            {
                QSignalSpy frames(w.viewport(), &Viewport::frameDrawn);
                QElapsedTimer watch;
                watch.start();
                QTest::qWait(1300);
                report({{"event", "stationary"}, {"frames", frames.size()}, {"durationMs", watch.elapsed()}});
            }
            rotate(w.viewport(), true);
            if (repeat) {
                for (int i = 1; i <= 5; ++i) {
                    const auto generation = w.viewport()->document()->generation;
                    auto row = openModel(w, path, true);
                    require(row.value("scene") == initial.value("scene") &&
                            w.viewport()->document()->generation != generation, "reload changed assembly");
                    row["iteration"] = i;
                    report(row);
                }
                checkLocalScene(w.viewport());
            }
            require(w.close(), "close failed");
            return 0;
        }
        require(!repeat, "--repeat requires --model");
        const bool onlyCycles = args.removeAll("--cycles-only") != 0;
        const bool controls = args.removeAll("--isolate") != 0;
        require(args.size() == 2 && !(controls && onlyCycles) && QApplication::platformName() == nativePlatform,
                "usage on native desktop: rcv_bench fixtures [--cycles-only | --isolate]");
        const QDir dir(args.at(1));
        if (controls) {
            report(machine());
            isolate(dir);
            report({{"event", "finished"}, {"mode", "isolate"}});
            return 0;
        } else if (onlyCycles) {
            report(machine());
        } else {
            MainWindow w;
            qint64 first = -1;
            const auto connection = QObject::connect(w.viewport(), &Viewport::frameDrawn, &w, [&] {
                if (first < 0) first = startup.nsecsElapsed();
            });
            expose(w);
            QObject::disconnect(connection);
            require(first > 0, "missing startup frame");
            report(machine());
            report({{"event", "startup"}, {"mainToDemoFrameMs", ms(first)}, {"rssBytes", residentBytes()}});
            hotOpens(w, dir.filePath("F01_mount.step"));
            hotOpens(w, dir.filePath("F09_array.step"));
            rotate(w.viewport());
            require(w.close(), "close after rotation failed");
        }
        cycles(dir);
        report({{"event", "finished"}, {"sleepWakeTested", false}});
        return 0;
    } catch (const std::exception& e) {
        report({{"event", "failed"}, {"reason", e.what()}});
    } catch (...) {
        report({{"event", "failed"}, {"reason", "benchmark exception"}});
    }
    return 1;
}
