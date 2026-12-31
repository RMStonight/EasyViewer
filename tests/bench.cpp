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
#include "app/MeasurePanel.h"
#ifdef RCV_ENABLE_SLDPRT
#include "app/AssemblyPanel.h"
#include "app/PngExport.h"
#include "core/LocalPath.h"
#include <QBuffer>
#include <QTreeView>
#endif
#include "cad/Demo.h"
#include "cad/GlbExport.h"
#include "cad/StepImport.h"
#include "cad/StepCache.h"
#include "cad/Measure.h"
#include "view/Viewport.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QAction>
#include <QComboBox>
#include <QDockWidget>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineF>
#include <QMouseEvent>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <BRep_Tool.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <OSD_Chronometer.hxx>
#include <Standard_Version.hxx>
#include <TopExp_Explorer.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <utility>

namespace {
using namespace rcv;

void report(const QJsonObject& record) {
    std::cout << QJsonDocument(record).toJson(QJsonDocument::Compact).constData() << std::endl;
}

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void reportPeak(const char* stage) {
#ifndef Q_OS_WIN
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS) {
        report({{"event", stage}, {"footprintBytes", qint64(info.phys_footprint)},
                {"footprintPeakBytes", qint64(info.ledger_phys_footprint_peak)},
                {"rssPeakBytes", qint64(info.resident_size_peak)},
                {"availableBytes", qint64(systemMemory().available)}, {"pressure", int(systemPressure())}});
    }
#else
    PROCESS_MEMORY_COUNTERS_EX stats{};
    stats.cb = sizeof(stats);
    QJsonObject row{{"event", stage}, {"availableBytes", qint64(systemMemory().available)},
                    {"pressure", int(systemPressure())}};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&stats), stats.cb)) {
        row["workingSetBytes"] = qint64(stats.WorkingSetSize);
        row["privateCommitBytes"] = qint64(stats.PrivateUsage);
        if (stats.PeakWorkingSetSize) row["peakWorkingSetBytes"] = qint64(stats.PeakWorkingSetSize);
        if (stats.PeakPagefileUsage) row["peakCommitBytes"] = qint64(stats.PeakPagefileUsage);
    }
    report(row);
#endif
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
#ifdef RCV_ENABLE_SLDPRT
    if (doc->sourceFormat == "SLDPRT") {
        // Keep geometry counts private, including in rotation diagnostics.
        require(doc->sldprt && leaves == doc->sldprt->stats.bodies - doc->sldprt->stats.emptyBodies &&
                triangles > 0 && triangles == doc->displayTriangleCount, "inconsistent mesh submission");
        return {{"widthPx", map.pixelWidth}, {"heightPx", map.pixelHeight}, {"dpr", v->devicePixelRatioF()}};
    }
#endif
    return {{"displayed", displayed}, {"leaves", leaves}, {"definitions", definitions.size()},
            {"faces", faces}, {"triangles", triangles}, {"definitionTriangles", uniqueTriangles},
            {"widthPx", map.pixelWidth}, {"heightPx", map.pixelHeight}, {"dpr", v->devicePixelRatioF()}};
}

// Find a real surface rather than the (possibly empty) center of a box.
// The native pick below still decides which occurrence is in front.
struct Probe {
    double area = 0.;
    QPointF point;
};

void considerTriangles(Viewport* v, const Occurrence& node, const gp_XYZ& axis, Probe& best) {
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
            if (weight > best.area) {
                const auto point = v->project(gp_Pnt((a+b+c) / 3.));
                if (!v->navigationLayout().contains(point)) best = {weight, point};
            }
        }
    }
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
    const auto eye = v->camera().eye;
    const gp_XYZ axis(eye[0], eye[1], eye[2]);
    Probe best;
    for (const auto& node : doc->nodes) {
        if (!node.shape.IsNull()) considerTriangles(v, node, axis, best);
    }
    require(best.area > 0., "no projected surface available");
    const auto p = best.point;
    require(v->rect().contains(p.toPoint()), "projected point outside the viewport");
    QElapsedTimer timer;
    timer.start();
    mouse(v, QEvent::MouseButtonPress, p, Qt::LeftButton);
    mouse(v, QEvent::MouseButtonRelease, p, Qt::LeftButton);
    const auto hit = v->selected();
    report({{"event", "localPick"}, {"selected", hit.valid()}, {"hovered", v->hovered().valid()},
            {"nodes", v->selectedNodes().size()}, {"pickMs", ms(timer.nsecsElapsed())},
            {"candidates",v->stats().firstCandidates},{"activationMs",ms(v->stats().activationNs)},
            {"firstPickMs",ms(v->stats().firstPickNs)},{"trianglesByRelativeSize", costs}});
    require(hit.valid() && hit.generation == doc->generation && v->isDisplayed(hit.node),
            "projected surface pick failed");
    reportPeak("afterPick");
    v->clearSelection();
}

// Exercise production B-Rep measurements without recording geometry, source
// strings, dimensions or identifiers of a private assembly.
void checkLocalMeasurements(const Document& doc, bool verify) {
    int full = 0, local = 0, blocked = 0;
    int localEdges = 0, rejectedEdges = 0;
    bool length = false, denied = false, bounds = false, diameter = false;
    for (int i = 0; i < doc.nodes.size(); ++i) {
        const auto& node = doc.nodes.at(i);
        if (node.shape.IsNull()) continue;
        // X_T retains a pick whitelist even on a fully reconstructed sheet.
        const auto access = doc.sourceFormat != "X_T" ? doc.stepAccess(node)
            : !doc.canMeasure() ? StepAccess::Preview
            : !node.geometryOmitted ? StepAccess::Full
            : (node.analyticSupports || (node.measurementGeometry && !node.measurementGeometry->IsEmpty()))
                ? StepAccess::Local : StepAccess::Preview;
        if (access == StepAccess::Full) ++full;
        else if (access == StepAccess::Local) ++local;
        else ++blocked;
        if (!verify) continue;
        if (access == StepAccess::Full && !bounds)
            bounds = measureBounds(doc, {i}).ok();
        if (access != StepAccess::Full)
            require(!measureBounds(doc, {i}).ok(), "incomplete bounds accepted");
        if (access == StepAccess::Preview) {
            TopExp_Explorer it(node.shape, TopAbs_VERTEX);
            if (it.More()) {
                const Entity p{doc.generation, i, it.Current()};
                require(!validateInput(doc, MeasureMode::VertexDistance, p, false).isEmpty(),
                        "preview vertex accepted");
                denied = true;
            }
            continue;
        }
        bool checkedLocal = access != StepAccess::Local, checkedDenial = checkedLocal;
        for (TopExp_Explorer it(node.shape, TopAbs_EDGE);
             it.More() && !(length && diameter && checkedLocal && checkedDenial); it.Next()) {
            const Entity edge{doc.generation, i, it.Current()};
            if (node.measurementGeometry && !node.measurementGeometry->Contains(edge.shape)) {
                if (!checkedDenial) {
                    require(!measure(doc, MeasureMode::EdgeLength, edge).ok(), "restricted edge accepted");
                    checkedDenial = true;
                    ++rejectedEdges;
                }
                continue;
            }
            if (!diameter && circleRadius(edge.shape))
                diameter = measure(doc, MeasureMode::Diameter, edge).ok();
            if ((length && checkedLocal) || !segmentMidpoint(edge.shape)) continue;
            const auto result = measure(doc, MeasureMode::EdgeLength, edge);
            if (!result.ok()) continue;
            const auto& shape = TopoDS::Edge(edge.shape);
            const Entity a{doc.generation, i, TopExp::FirstVertex(shape)};
            const Entity b{doc.generation, i, TopExp::LastVertex(shape)};
            const auto distance = measure(doc, MeasureMode::VertexDistance, a, b);
            if (!distance.ok()) continue;
            require(std::abs(distance.value - result.value) < 1e-5 && result.value > 0.,
                    "straight edge and endpoints disagree");
            if (!checkedLocal) ++localEdges;
            checkedLocal = true;
            length = true;
        }
    }
    report({{"event","localPermissions"},{"full",full},{"local",local},{"blocked",blocked},
            {"checked",verify},{"edgeAndEndpoints",length},{"diameter",diameter},
            {"localStraightEdges",localEdges},{"restrictedEdgesRejected",rejectedEdges},
            {"previewRejected",denied},{"selectedBounds",bounds}});
    if (verify) require(doc.canMeasure() && length && (!blocked || denied) && (!full || bounds),
                        "local precision verification failed");
}

// End-to-end pick after the timed scenarios. A projected midpoint is just
// a candidate. The normal occlusion/permission filters decide what is hit.
void checkLocalTool(MainWindow& window) {
    auto* v = window.viewport();
    const auto doc = v->document();
    auto* panel = window.findChild<MeasurePanel*>();
    auto* dock = window.findChild<QDockWidget*>("measureDock");
    auto* modes = window.findChild<QComboBox*>("measureMode");
    require(panel && dock && modes && dock->toggleViewAction()->isEnabled(), "measurement tool unavailable");
    dock->toggleViewAction()->trigger();
    require(QTest::qWaitFor([&]{ return panel->active(); }), "could not enter measurement");
    modes->setCurrentIndex(modes->findData(int(MeasureMode::EdgeLength)));
    require(panel->mode()==MeasureMode::EdgeLength && v->pickType()==TopAbs_EDGE, "wrong selection mode");
    QTest::qWait(100);
    struct Candidate { double span; gp_Pnt midpoint; };
    QVector<Candidate> candidates;
    QVector<Candidate> alternatives;
    for (const auto& node : doc->nodes) {
        if (node.shape.IsNull() || doc->stepAccess(node) == StepAccess::Preview) continue;
        Candidate best{};
        for (TopExp_Explorer it(node.shape, TopAbs_EDGE); it.More(); it.Next()) {
            const auto& edge = TopoDS::Edge(it.Current());
            if (node.measurementGeometry && !node.measurementGeometry->Contains(edge)) continue;
            const auto vertex = TopExp::FirstVertex(edge);
            const auto other = TopExp::LastVertex(edge);
            if (vertex.IsNull() || other.IsNull()) continue;
            const double span = BRep_Tool::Pnt(vertex).SquareDistance(BRep_Tool::Pnt(other));
            if (span <= 0. || (span <= best.span && alternatives.size() >= 64)) continue;
            if (const auto middle = segmentMidpoint(edge)) {
                if (span > best.span) best = {span,*middle};
                if (alternatives.size() < 64) alternatives.append(Candidate{span,*middle});
            }
        }
        if (best.span > 0.) candidates.append(best);
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b){return a.span>b.span;});
    // A part's longest edge may be occluded. Keep the original probes first.
    candidates.append(alternatives);
    QVector<QPoint> tried;
    int attempts = 0;
    for (const auto& candidate : std::as_const(candidates)) {
        const auto point = v->project(candidate.midpoint);
        if (!v->rect().contains(point.toPoint()) || v->navigationLayout().contains(point)) continue;
        if (tried.contains(point.toPoint())) continue;
        tried.append(point.toPoint());
        ++attempts;
        mouse(v, QEvent::MouseButtonPress, point, Qt::LeftButton);
        mouse(v, QEvent::MouseButtonRelease, point, Qt::LeftButton);
        if (panel->result().ok()) break;
        if (attempts == 64) break;
    }
    const auto picked = panel->first();
    require(picked.valid() && panel->result().ok() && panel->result().mode == MeasureMode::EdgeLength,
            "no measurable edge picked through the native viewport");
    const auto& shape = TopoDS::Edge(picked.shape);
    const Entity a{doc->generation, picked.node, TopExp::FirstVertex(shape)};
    const Entity b{doc->generation, picked.node, TopExp::LastVertex(shape)};
    const auto reference = measure(*doc, MeasureMode::VertexDistance, a, b);
    require(reference.ok() && std::abs(panel->result().value-reference.value)<1.e-5 &&
            (doc->complete || panel->resultText().contains("局部测量")), "incorrect displayed edge result");
    // Private diagnostic only. Compare the exact picked instance, endpoints
    // and unrounded measurement across builds without exporting coordinates.
    if (qEnvironmentVariableIsSet("EASYVIEWER_VERIFY_PICK")) {
        QByteArray bytes;
        QDataStream stream(&bytes, QIODevice::WriteOnly);
        stream << qint64(picked.node) << panel->result().value;
        for (const auto& point : {BRep_Tool::Pnt(TopExp::FirstVertex(shape)),
                                  BRep_Tool::Pnt(TopExp::LastVertex(shape))})
            stream << point.X() << point.Y() << point.Z();
        const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        report({{"event", "privateComparison"}, {"signature", QString::fromLatin1(hash.toHex())}});
    }
    report({{"event","localTool"},{"picked",true},{"attempts",attempts},{"matchesEndpoints",true},{"firstExactMs",ms(panel->firstExactNs())}});
    dock->toggleViewAction()->trigger();
}

QJsonObject limits(const QMap<int,int>& counts) {
    QJsonObject result;
    for (auto it=counts.cbegin(); it!=counts.cend(); ++it)
        result.insert(QString::number(it.key()),it.value());
    return result;
}

void reportXtTimings(const XtTimings& x) {
    QJsonArray slow;
    for (const auto& s : x.slowest)
        slow.append(QJsonObject{{"faces",s.faces},{"loops",s.loops},{"fins",s.fins},{"complex",s.complexTrims},
                                {"blends",s.blends},{"retries",s.retries},{"workMs",ms(s.totalNs)}});
    report({{"event","xtStages"},{"readFileMs",ms(x.ioNs)},{"decodeMs",ms(x.decodeNs)},
            {"indexMs",ms(x.indexNs)},{"buildMs",ms(x.buildNs)},{"assemblyMs",ms(x.assemblyNs)},
            {"boundsMs",ms(x.boundsNs)},{"firstWorkMs",ms(x.firstNs)},{"retryWorkMs",ms(x.retryNs)},
            {"boundaryWorkMs",ms(x.boundaryNs)},{"validationWorkMs",ms(x.validationNs)},{"meshWorkMs",ms(x.meshNs)},
            {"p95WorkMs",ms(x.p95Ns)},{"tailMs",ms(x.tailNs)},{"definitions",x.definitions},{"instances",x.instances},
            {"tasks",x.tasks},{"peakWorkers",x.peakWorkers},{"limitSamples",limits(x.limits)},
            {"retries",x.retries},{"retryMeshed",x.recovered},{"exact",x.exact},{"approximate",x.approximate},
            {"omitted",x.omitted},{"supports",x.supports},{"slowDefinitions",slow}});
}

void reportTimings(const StepTimings& t) {
#ifdef Q_OS_WIN
    if (!t.kernel.isEmpty()) {
        QJsonObject data{{"event","occtTransfer"}};
        for (auto i = t.kernel.cbegin(); i != t.kernel.cend(); ++i)
            data.insert(i.key(), qint64(i.value()));
        report(data);
    }
#endif
    QJsonArray slow;
    for (const auto& s : t.slowest)
        slow.append(QJsonObject{{"ordinal",s.ordinal},{"faces",s.faces},{"totalMs",ms(s.totalNs)},
                               {"meshMs",ms(s.meshNs)},{"checkMs",ms(s.checkNs)},
                               {"initialMeshMs",ms(s.initialMeshNs)},{"retryMs",ms(s.retryNs)},
                               {"retryFaces",s.retryFaces},{"omitted",s.omitted}});
#ifdef Q_OS_WIN
    if (!t.diskHit && !t.reused && t.convertNs) {
        const auto snapshot = [](const char* event, const MemorySample& m) {
            QJsonObject row{{"event",event}};
            if (m.physical) {
                row["privateCommitBytes"] = qint64(m.footprint);
                row["workingSetBytes"] = qint64(m.rss);
                row["availableBytes"] = qint64(m.available);
                if (m.footprintPeak) row["peakCommitBytes"] = qint64(m.footprintPeak);
                if (m.rssPeak) row["peakWorkingSetBytes"] = qint64(m.rssPeak);
            }
            report(row);
        };
        snapshot("beforeTransfer", t.transferStart);
        snapshot("afterTransfer", t.transferEnd);
        snapshot("beforeRelease", t.releaseStart);
        snapshot("afterRelease", t.releaseEnd);
        snapshot("afterMesh", t.afterMesh);
    }
#endif
    report({{"event","stepStages"},{"preflightMs",ms(t.preflightNs)},
            {"outlineMs",ms(t.outlineNs)},
            {"previewScanMs",ms(t.previewScanNs)},{"previewCopyMs",ms(t.previewCopyNs)},
#ifndef Q_OS_WIN
            {"preTransferFootprintBytes",qint64(t.preTransferFootprintBytes)},
            {"convertFootprintBytes",qint64(t.convertFootprintBytes)},
            {"convertPeakBytes",qint64(t.convertPeakBytes)},
            {"convertRssPeakBytes",qint64(t.convertRssPeakBytes)},
#endif
            {"readCpuMs",ms(t.readCpuNs)},{"transferCpuMs",ms(t.transferCpuNs)},
            {"prepareCpuMs",ms(t.prepareCpuNs)},{"parseMs",ms(t.parseNs)},{"reparseMs",ms(t.reparseNs)},
            {"isolateMs",ms(t.isolateNs)},{"validationMs",ms(t.validationNs)},{"convertMs",ms(t.convertNs)},
            {"bindMs",ms(t.bindNs)},{"releaseMs",ms(t.releaseNs)},{"topologyMs",ms(t.topologyNs)},
            {"boundsMs",ms(t.boundsNs)},{"instanceColorMs",ms(t.styleNs)},{"permissionMs",ms(t.permissionNs)},
            {"verifyMs",ms(t.verifyNs)},
            {"initialMeshMs",ms(t.initialMeshNs)},{"retryMs",ms(t.retryNs)},{"retryFaces",t.retryFaces},
            {"secondAttempts",t.secondAttempts},{"failedBatches",t.failedBatches},
            {"checkWorkers",t.checkWorkers},{"meshWorkers",t.meshWorkers},{"serialBatches",t.meshLimits.value(1)},
            {"dualBatches",t.meshLimits.value(2)},{"quadBatches",t.meshLimits.value(4)},
            {"checkLimits",limits(t.checkLimits)},{"meshLimits",limits(t.meshLimits)},{"minBatchRoom",qint64(t.minRoom)},
            {"limitedTransfer",t.limitedTransfer},{"shuo",t.shuo},{"styles",t.styles},{"aspects",t.aspects},{"entities",t.entities},
            {"definitions",t.definitions},{"slowDefinitions",slow}});
}

QJsonObject openModel(MainWindow& w, const QString& path, bool privateModel = false, bool reload = false) {
    auto* v = w.viewport();
    QEventLoop loop;
    QElapsedTimer timer;
    qint64 ais = -1, installed = -1, firstFrame = -1;
    int previewFrames = 0, coverage = 0;
    QObject::connect(&w, &MainWindow::previewDrawn, &loop,
        [&](quint64, int ready, int total, bool outline, bool cache) {
            if (!privateModel) return;
            ++previewFrames;
            // Do not collapse outline, partial shading and final model into
            // a single first-frame number. Never emit occurrence identities.
            if (!outline) coverage = std::max(coverage,ready);
            report({{"event","previewFrame"},{"elapsedMs",ms(timer.nsecsElapsed())},
                    {"outline",outline},{"cache",cache},{"ready",ready},{"definitions",total}});
        });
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
    QTimer sampler;
    if (privateModel) {
        reportPeak("beforeOpen");
        QObject::connect(&sampler, &QTimer::timeout, &loop, [&] {
            double user = 0, system = 0;
            OSD_Chronometer::GetProcessCPU(user, system);
            const auto memory = systemMemory();
            QJsonObject sample{{"event","openSample"},{"ms",ms(timer.nsecsElapsed())},
                               {"pressure",int(systemPressure())},{"footprint",qint64(memory.footprint)},
                               {"room",qint64(memoryRoom(memory))},{"processCpuMs",(user+system)*1000.},
                               {"foreground",QApplication::applicationState()==Qt::ApplicationActive}};
#ifndef Q_OS_WIN
            struct xsw_usage swap{};
            size_t bytes = sizeof(swap);
            if (!sysctlbyname("vm.swapusage", &swap, &bytes, nullptr, 0))
                sample.insert("systemSwapUsed",qint64(swap.xsu_used));
            sample.insert("thermalState",CocoaBenchPool::thermalState());
            sample.insert("occluded",CocoaBenchPool::occluded());
#endif
            report(sample);
        });
        sampler.start(1000);
        QObject::connect(&w, &MainWindow::openDiagnostic, &loop, [&](ImportError code) {
            reportPeak("openFailed");
            report({{"elapsedMs", ms(timer.nsecsElapsed())},
                    {"code",int(code)}, {"resource",code==ImportError::ResourceLimit}, {"display",code==ImportError::DisplayFailed}});
        });
    }
    timer.start();
    if (reload) {
        auto* action = w.findChild<QAction*>("reloadModel");
        require(action && action->isEnabled(), "reload disabled");
        action->trigger();
    } else w.replaceFile(path);
    require(loop.exec() == 0 && firstFrame > 0 && ais >= 0 && !w.loading(), "open or frame failed");
    sampler.stop();
    const auto doc = v->document();
    require(doc && doc->fileName == QFileInfo(path).fileName(), "stale document");
    if (privateModel) {
        const auto& t = doc->stepTimings;
        reportPeak("firstFrame");
#ifdef RCV_ENABLE_SLDPRT
        if (doc->sourceFormat == "SLDPRT") {
            require(doc->sldprt && !t.reused && !t.diskHit && !previewFrames, "unexpected mesh cache or preview");
            const auto& info = *doc->sldprt;
            return {{"event", "localOpen"}, {"format", doc->sourceFormat}, {"complete", doc->complete},
                    {"canMeasure", doc->canMeasure()}, {"reload", reload}, {"treeMs", ms(w.treeSetupNs())},
                    {"containerMs", ms(info.containerNs)}, {"decodeMs", ms(info.decodeNs)},
                    {"meshMs", ms(info.meshNs)}, {"verifyMs", ms(info.verifyNs)},
                    {"submitMs", ms(ais)}, {"installedMs", ms(installed)}, {"firstFrameMs", ms(firstFrame)},
                    {"rssBytes", residentBytes()}, {"scene", sceneStats(v)}};
        }
#endif
        if (doc->recovery) {
            const auto& r=*doc->recovery;
            require(!doc->complete && r.affectedInstances>0 && !measure(*doc,MeasureMode::Bounds).ok()
                    && doc->canMeasure()==doc->partialMeasurement, "unsafe recovery");
            report({{"event","recovery"},{"wrong",r.wrongReferences},{"missing",r.missingCurves},
                    {"solids",r.solids},{"openShells",r.openShells},{"badFaces",r.badFaces},
                    {"candidates",r.candidates},{"submitted",r.submitted},{"retained",r.retained},
                    {"marked",r.affectedInstances}});
        }
        if (doc->sourceFormat == "X_T") {
            if (!t.reused && !t.diskHit) reportXtTimings(t.xt);
        } else reportTimings(t);
        const auto view = v->stats();
        report({{"event","viewStages"},{"treeMs",ms(w.treeSetupNs())},{"objects",view.objects},
                {"presentationMs",ms(view.presentationNs)},{"displayMs",ms(view.displayNs)},
                {"indexMs",ms(view.indexNs)},{"deferred",view.deferred},{"indexed",view.indexed},
                {"firstDrawMs",ms(view.firstDrawNs)}});
        return {{"beforeRelease", qint64(t.beforeRelease)}, {"afterRelease", qint64(t.afterRelease)},
                {"previewFrames",previewFrames},{"previewDefinitions",coverage},
                {"previewMs",w.previewNs() ? QJsonValue(ms(w.previewNs())) : QJsonValue(QJsonValue::Null)},
                {"shadedPreviewMs",w.shadedPreviewNs() ? QJsonValue(ms(w.shadedPreviewNs())) : QJsonValue(QJsonValue::Null)},
                {"diskHit", t.diskHit}, {"cacheBytes", t.cacheBytes}, {"fingerprintMs",ms(t.fingerprintNs)},
                {"sourceEstimate",qint64(t.sourceEstimate)},{"reducedForPressure",t.reducedForPressure},
                {"cacheRejected",t.cacheFallback == CacheFallback::Unreadable},
                {"cacheBudgetSkipped",t.cacheFallback == CacheFallback::Budget},
                {"cacheReadMs",ms(t.cacheReadNs)},{"cacheWriteMs",ms(t.cacheWriteNs)},
                {"batches", t.batches}, {"largestBatch", t.largestBatch}, {"waitMs", t.pausedMs},
                {"omitted", t.omitted}, {"recovered", t.recovered}, {"format",doc->sourceFormat}, {"event", "localOpen"}, {"fileBytes", QFileInfo(path).size()},
                {"complete", doc->complete}, {"canMeasure", doc->canMeasure()}, {"reused",t.reused},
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

void rotate(Viewport* v, bool privateModel = false, bool gizmo = false) {
    // A fresh mouse move is delivered only after the preceding Redraw returned.
    // Sample completion-to-completion gaps, including event processing and swap.
    v->clearSelection();
    // Flush focus changes and pending repaints from opening the last file.
    QTest::qWait(100);
    QEventLoop frame;
    struct InputWatch final : QObject {
        int lostFocus = 0, deactivated = 0, ungrabbed = 0, hidden = 0;
        int nativeMoves = 0, releases = 0;
        bool eventFilter(QObject*, QEvent* event) override {
            switch (event->type()) {
            case QEvent::FocusOut: ++lostFocus; break;
            case QEvent::WindowDeactivate: ++deactivated; break;
            case QEvent::UngrabMouse: ++ungrabbed; break;
            case QEvent::Hide: ++hidden; break;
            case QEvent::MouseMove: nativeMoves += event->spontaneous(); break;
            case QEvent::MouseButtonRelease: releases += event->spontaneous(); break;
            default: break;
            }
            return false;
        }
    } input;
    v->installEventFilter(&input);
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
    if (gizmo) require(v->navigationLayout().valid, "navigation not available");
    const auto button = gizmo ? Qt::LeftButton : Qt::MiddleButton;
    QPointF point = gizmo ? v->navigationLayout().center : center;
    mouse(v, QEvent::MouseButtonPress, point, button);
    QVector<double> gaps;
    qint64 start = -1;
    int changed = 0;
    clock.start();
    for (int i = 0; start < 0 || drawn - start < 30'000'000'000LL; ++i) {
        const auto previous = drawn;
        const auto camera = v->camera();
        point = center + radius * QPointF(std::cos(.028 * i), std::sin(.028 * i));
        mouse(v, QEvent::MouseMove, point, button);
        const bool applied=v->camera().eye != camera.eye;
        const auto result = frame.exec();
        if (result != 0 || drawn <= previous || (start>=0 && v->camera().eye==camera.eye)) {
            report({{"event","rotationInterrupted"},{"gizmo",gizmo},{"move",i},
                    {"elapsedMs",clock.elapsed()},{"lastFrameMs",ms(drawn)},
                    {"gapMs",ms(drawn-previous)},{"applied",applied},{"stableScene",sceneStats(v)==initial},
                    {"nativeMoves",input.nativeMoves},{"nativeReleases",input.releases},
                    {"focusOut",input.lostFocus},{"deactivated",input.deactivated},
                    {"ungrabbed",input.ungrabbed},{"hidden",input.hidden},
                    {"active",v->isActiveWindow()},{"ready",v->ready()},{"result",result}});
            require(false, result == 1 ? "viewport failed while rotating" :
                           result == 2 ? "rotation redraw timeout" :
                           drawn <= previous ? "rotation frame did not advance" : "rotation camera did not advance");
        }
        if (start >= 0) {
            gaps.append(ms(drawn - previous));
            changed += v->camera().eye != camera.eye;
        } else if (drawn >= 1'000'000'000LL) {
            start = drawn;
        }
    }
    const auto released = clock.nsecsElapsed();
    mouse(v, QEvent::MouseButtonRelease, point, button);
    const double releaseMs = ms(clock.nsecsElapsed() - released);
    if (privateModel) report({{"event","rotationCheck"},{"changed",changed},{"intervals",gaps.size()},
                              {"stableScene",sceneStats(v)==initial}});
    require(changed == gaps.size() && !gaps.empty() && sceneStats(v) == initial,
            "camera stopped rotating or visible scene changed");
    QJsonArray samples;
    for (auto gap : gaps) samples.append(gap);
    std::sort(gaps.begin(), gaps.end());
    const auto p95 = gaps.at(qsizetype(std::ceil(.95 * gaps.size())) - 1);
    auto over = [&](double limit) { return gaps.end() - std::upper_bound(gaps.begin(), gaps.end(), limit); };
    report({{"event", gizmo ? "gizmoRotation" : "rotation"}, {"file", privateModel ? QStringLiteral("local") : v->document()->fileName},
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

void sixViews(Viewport* v, const std::function<void(int)>& capture = {}) {
    for (int i = 0; i < 6; ++i) {
        v->setOrientation(Orientation::Iso);
        require(QTest::qWaitFor([&]{return v->navigationLayout().aligned==-1;},10000),
                "isometric frame failed");
        const auto p = v->navigationLayout().node[i];
        mouse(v, QEvent::MouseButtonPress, p, Qt::LeftButton);
        mouse(v, QEvent::MouseButtonRelease, p, Qt::LeftButton);
        require(QTest::qWaitFor([&]{return v->navigationLayout().aligned == i;},10000),
                "axis orientation failed");
        if (capture) capture(i);
        const auto c = v->navigationLayout().center;
        mouse(v, QEvent::MouseButtonPress, c, Qt::LeftButton);
        mouse(v, QEvent::MouseButtonRelease, c, Qt::LeftButton);
        require(QTest::qWaitFor([&]{return v->navigationLayout().aligned == (i^1);},10000),
                "axis reversal failed");
    }
    report({{"event", "sixViews"}, {"passed", true}, {"reversals",6}});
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

void cycles(const QDir& dir, const QString& privatePath = {}) {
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
            const bool local = !privatePath.isEmpty();
            row = local ? openModel(w, privatePath, true) : openModel(w, dir.filePath(name));
            auto* v = w.viewport();
            row["liveContexts"] = Viewport::liveContexts();
            row["liveDrivers"] = Viewport::liveDrivers();
            documents.append(v->document());
            stores.append(v->document()->xde);
            if (i % 3 == 0) {
                const auto before = v->document();
                QSignalSpy replaced(&w, &MainWindow::opened);
                QSignalSpy failed(&w, &MainWindow::openFailed);
                w.replaceFile(local ? privatePath : dir.filePath(files.last()));
                require(w.loading(), "cancelled request was not started");
                QElapsedTimer elapsed;
                elapsed.start();
                w.cancelLoad();
                require(QTest::qWaitFor([&] { return !w.loading(); }, 30000)
                        && replaced.isEmpty() && failed.isEmpty(),
                        "late callback changed the current model");
                const auto after = v->document();
                // Cancellation can coincide with the *previous* model's
                // independent index publication. Its display must be intact.
                if (before != after) {
                    require(local && before->sldprt && !before->hasSldprtIndex() && after &&
                            after->hasSldprtIndex() && before->generation == after->generation &&
                            before->sldprt->source.digest == after->sldprt->source.digest &&
                            before->nodes.size() == after->nodes.size(), "cancel replaced document");
                    for (int n=0; n<before->nodes.size(); ++n)
                        require(before->nodes[n].shape.IsSame(after->nodes[n].shape), "cancel replaced display");
                    documents.append(after);
                }
                if (local) row["cancelMs"] = ms(elapsed.nsecsElapsed());
                else row["cancelledOpen"] = files.last();
            } else if (!local && i % 3 == 1) {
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

#ifdef RCV_ENABLE_SLDPRT
// A triangle centroid is only a proposed click. Count distinct visible hits
// returned by the viewport and spread subsequent probes across the image.
double pickMesh(MainWindow& w, bool verify) {
    auto* v = w.viewport();
    const auto doc = v->document();
    auto* panel = w.findChild<AssemblyPanel*>();
    auto* tree = w.findChild<QTreeView*>("assemblyTree");
    require(panel && tree && doc->meshOnly() && doc->sourceFormat == "SLDPRT", "mesh tree unavailable");
    const auto eye = v->camera().eye;
    QVector<Probe> targets;
    QSet<int> leaves;
    for (int i = 0; i < doc->nodes.size(); ++i) {
        if (!v->isDisplayed(i)) continue;
        leaves.insert(i);
        Probe target;
        considerTriangles(v, doc->nodes[i], gp_XYZ(eye[0],eye[1],eye[2]), target);
        if (target.area > 0 && v->rect().contains(target.point.toPoint())) targets.append(target);
    }
    QSet<int> picked;
    QVector<QPointF> points;
    double firstMs = 0;
    const int goal = verify ? 3 : 1;
    for (int attempt = 0; attempt < 96 && !targets.isEmpty() && picked.size() < goal; ++attempt) {
        auto score = [&](const Probe& probe) {
            if (points.empty()) return probe.area;
            double gap = v->width() + v->height();
            for (auto p : std::as_const(points)) gap = std::min(gap, QLineF(p,probe.point).length());
            return gap;
        };
        auto it = std::max_element(targets.begin(),targets.end(),
            [&](const Probe& a, const Probe& b){ return score(a) < score(b); });
        // A run of adjacent fasteners is not evidence that the rest of the
        // scene is selectable. Require room between every pair of clicks.
        if (!points.isEmpty() && score(*it) < .15 * std::min(v->width(),v->height())) break;
        const auto p = it->point;
        targets.erase(it);
        QElapsedTimer timer;
        timer.start();
        mouse(v, QEvent::MouseButtonPress, p, Qt::LeftButton);
        mouse(v, QEvent::MouseButtonRelease, p, Qt::LeftButton);
        const auto hit = v->selected();
        if (!hit.valid() || picked.contains(hit.node)) continue;
        if (picked.isEmpty()) firstMs = ms(timer.nsecsElapsed());
        const QSet<int> only{hit.node};
        const auto row = tree->currentIndex();
        require(hit.generation == doc->generation && v->isDisplayed(hit.node) && v->selectedNodes() == only &&
                panel->selectedLeaves() == only && row.isValid() && row.data(Qt::UserRole).toInt() == hit.node,
                "mesh selection and structure tree disagree");
        picked.insert(hit.node);
        points.append(p);
        if (!verify) break;
        require(!measure(*doc,MeasureMode::Diameter,hit).ok() &&
                !validateInput(*doc,MeasureMode::Minimum,hit,false).isEmpty() &&
                measureBounds(*doc,only).ok() == doc->complete, "mesh measurement permission mismatch");
        v->clearSelection();
        tree->scrollTo(row);
        const auto target = tree->visualRect(row).center();
        require(tree->indexAt(target) == row, "tree row unavailable");
        QTest::mouseClick(tree->viewport(), Qt::LeftButton, {}, target);
        require(v->selectedNodes() == only, "tree did not select the picked body");
        panel->toggleTransparent();
        require(panel->transparent() == only && v->transparency(hit.node) > 0., "mesh transparency failed");
        panel->toggleTransparent();
        panel->isolate();
        require(panel->hidden() == leaves - only, "incorrect isolated mesh set");
        for (int i : std::as_const(leaves))
            require(v->isDisplayed(i) == (i == hit.node), "isolation changed another mesh");
        panel->restoreIsolation();
        panel->hideSelected();
        require(panel->hidden() == only && !v->isDisplayed(hit.node), "incorrect hidden mesh set");
        panel->showAll();
        for (int i : std::as_const(leaves))
            require(v->isDisplayed(i) && v->transparency(i) == 0., "mesh display was not restored");
    }
    require(picked.size() == goal, "not enough separated, distinct visible mesh picks");
    v->clearSelection();
    report({{"event","localPick"},{"pickMs",firstMs},{"distinct",picked.size()},
            {"treeAndDisplayChecked",verify},{"activationMs",ms(v->stats().activationNs)}});
    return firstMs;
}

void checkMeshPermissions(MainWindow& w) {
    const auto doc = w.viewport()->document();
    auto* measureDock = w.findChild<QDockWidget*>("measureDock");
    auto* clip = w.findChild<QDockWidget*>("clipDock");
    auto* png = w.findChild<QAction*>("exportPng");
    auto* glb = w.findChild<QAction*>("exportGlb");
    const auto bounds = measure(*doc,MeasureMode::Bounds);
    require(measureDock && clip && png && png->isEnabled() && glb && glb->isEnabled() &&
            measureDock->toggleViewAction()->isEnabled() == doc->canMeasure() &&
            clip->toggleViewAction()->isEnabled() == doc->complete && !w.viewport()->clipped() &&
            doc->canMeasure() == (doc->complete || doc->hasSldprtIndex()) && bounds.ok() == doc->complete &&
            (doc->complete ? bounds.category == "mesh_approx" :
                             doc->partialMeasurement == doc->hasSldprtIndex() && glb->text().contains("部分模型")),
            "mesh permissions inconsistent");
    report({{"event","localPermissions"},{"meshOnly",true},{"nativeIndex",doc->hasSldprtIndex()},{"approximateBounds",bounds.ok()},
            {"clipAllowed",clip->toggleViewAction()->isEnabled()},{"partialExport",!doc->complete}});
}

void checkMeshViews(Viewport* v, const QString& shots) {
    // No files are written by default. Restrict explicit saves to a new
    // directory under this checkout's private test area.
    if (!shots.isEmpty()) {
        const auto path = QDir(shots).absolutePath();
        const auto root = QDir("work/local/sldprt").absolutePath();
        require(isLocalPath(shots) && QFileInfo("work/STATUS.md").isFile() &&
                path.startsWith(root + "/") && !QFileInfo::exists(path), "use a new local SLDPRT directory");
        for (auto part = path; part.startsWith(QDir("work").absolutePath()); part = QFileInfo(part).absolutePath()) {
            const QFileInfo info(part);
            require(!info.isSymLink() && !info.isAlias(), "linked screenshot directory");
        }
        require(QDir().mkpath(path), "cannot create local screenshot directory");
    }
    auto capture = [&](int axis) {
        static const QStringList names{"right","left","top","bottom","front","back","iso"};
        const auto frame = v->captureFrame();
        const auto pixels = v->pixelMap();
        require(!frame.isNull() && frame.size() == QSize(pixels.pixelWidth,pixels.pixelHeight),
                "missing or incorrectly sized viewport frame");
        // Check the centre of the fitted view, excluding the corner gizmo.
        const auto background = frame.pixel(0,0);
        bool visible = false;
        for (int y = frame.height()/6; y < 5*frame.height()/6 && !visible; y += 4)
            for (int x = frame.width()/6; x < 5*frame.width()/6 && !visible; x += 4)
                visible = frame.pixel(x,y) != background;
        require(visible, "blank mesh view");
        if (!shots.isEmpty()) {
            const auto file = QDir(shots).filePath(names.at(axis) + ".png");
            require(savePng(file,frame,false).isEmpty() && QFileInfo(file).size() > 0 &&
                    QImage(file,"PNG").size() == frame.size(), "private PNG write or readback failed");
        } else {
            QBuffer buffer;
            require(buffer.open(QIODevice::WriteOnly) && frame.save(&buffer,"PNG") &&
                    QImage::fromData(buffer.data(),"PNG").size() == frame.size(), "PNG encode or decode failed");
        }
    };
    v->setOrientation(Orientation::Iso);
    capture(6);
    sixViews(v,capture);
    v->setOrientation(Orientation::Iso);
    report({{"event","meshViews"},{"pngChecked",7},{"saved",!shots.isEmpty()}});
}

void meshBench(MainWindow& w, const QString& path, bool verify, bool openOnly, bool repeat, const QString& shots) {
    QVector<double> frames, picks;
    auto* v = w.viewport();
    for (int i = 0; i <= (repeat ? 5 : 0); ++i) {
        const auto generation = v->document()->generation;
        auto row = openModel(w,path,true,i > 0);
        require(v->document()->generation != generation && v->selectedNodes().empty(), "stale mesh after open");
        row["iteration"] = i;
        report(row);
        const double picked = pickMesh(w,verify && !i);
        checkMeshPermissions(w);
        if (i) {
            frames.append(row["firstFrameMs"].toDouble());
            picks.append(picked);
        }
    }
    if (repeat) {
        std::sort(frames.begin(),frames.end());
        std::sort(picks.begin(),picks.end());
        report({{"event","warmMedian"},{"samples",frames.size()},{"firstFrameMs",frames.at(2)},{"pickMs",picks.at(2)}});
    }
    if (verify || !shots.isEmpty()) checkMeshViews(v,shots);
    if (!openOnly) {
        settle();
        rotate(v,true,true);
        reportPeak("afterRotation");
    }
    require(w.close(), "mesh window did not close");
}
#endif
}

int main(int argc, char** argv) {
    QElapsedTimer startup;
    startup.start();
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    try {
        auto args = app.arguments();
        const bool repeat = args.removeAll("--repeat") != 0;
        const bool openOnly = args.removeAll("--open-only") != 0;
        const bool verify = args.removeAll("--verify-local") != 0;
        const bool onlyCycles = args.removeAll("--cycles-only") != 0;
#ifdef RCV_ENABLE_SLDPRT
        QString shots;
        if (const auto pos = args.indexOf("--sldprt-shots"); pos >= 0) {
            require(pos + 1 < args.size() && !args[pos+1].isEmpty(), "missing private screenshot directory");
            shots = args.at(pos+1);
            args.remove(pos,2);
        }
#endif
        std::shared_ptr<StepCache> cache;
        if (const auto pos = args.indexOf("--cache-dir"); pos >= 0) {
            require(pos + 1 < args.size() && QDir::isAbsolutePath(args[pos+1]),
                    "provide an isolated absolute cache path");
            cache = std::make_shared<StepCache>(args[pos+1]);
            args.remove(pos, 2);
        }
        require(!(repeat && openOnly), "choose either independent opens or repeat");
        if (args.size() == 3 && args[1] == "--model") {
            // Real models may be partial and do not have a known pick target.
            // No source paths, model names, geometry, labels or screenshots in the report.
            Message::DefaultMessenger()->ChangePrinters().Clear();
            require(QApplication::platformName() == nativePlatform, "native desktop required");
            const auto path = args[2];
            const auto suffix = QFileInfo(path).suffix().toLower();
#ifdef RCV_ENABLE_SLDPRT
            if (suffix == "sldprt") {
                require(!onlyCycles || (!repeat && !verify && !openOnly && shots.isEmpty() && !cache),
                        "run mesh cycles separately");
                auto environment = machine();
                environment["display"] = "shaded";
                report(environment);
                if (onlyCycles) cycles({},path);
                else {
                    MainWindow w({},systemMemory,cache);
                    expose(w);
                    meshBench(w,path,verify,openOnly,repeat,shots);
                }
                return 0;
            }
            require(shots.isEmpty(), "private screenshots require a local SLDPRT");
#endif
            require(!onlyCycles, "private model cycles require SLDPRT");
            require(suffix == "stp" || suffix == "step" || suffix == "x_t", "provide one local STEP or X_T");
            report(machine());
            MainWindow w({}, systemMemory, cache);
            expose(w);
            const auto initial = openModel(w, path, true);
            report(initial);
            checkLocalMeasurements(*w.viewport()->document(),verify);
            if (openOnly) {
                checkLocalScene(w.viewport());
                if (verify) checkLocalTool(w);
                require(w.close(), "close failed");
                return 0;
            }
            QElapsedTimer untilPick;
            untilPick.start();
            checkLocalScene(w.viewport());
            report({{"event", "firstSelection"}, {"afterOpenReturnMs", ms(untilPick.nsecsElapsed())}});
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
            sixViews(w.viewport());
            auto* view=w.viewport();
            // Check isolation on a visible leaf without serializing
            // model data, or creating a screenshot of private geometry.
            const auto scene=sceneStats(view);
            QSet<int> hide;
            int first=-1;
            for (int n=0;n<view->document()->nodes.size();++n) if (view->isDisplayed(n)) {
                if (first<0) first=n;
                else hide.insert(n);
            }
            require(first>=0,"no leaf to isolate");
            view->applyDisplay(hide,{});
            require(view->isDisplayed(first),"isolated leaf disappeared");
            for (int n:hide) require(!view->isDisplayed(n),"isolation failed");
            view->applyDisplay({},{});
            require(sceneStats(view)==scene,"restoring visibility failed");
            report({{"event","isolateRestore"},{"passed",true}});
            w.viewport()->setOrientation(Orientation::Iso);
            settle();
            rotate(w.viewport(), true, true);
            reportPeak("afterRotation");
            if (repeat) {
                for (int i = 1; i <= 5; ++i) {
                    const auto generation = w.viewport()->document()->generation;
                    auto row = openModel(w, path, true);
                    require(row.value("scene") == initial.value("scene") &&
                            w.viewport()->document()->generation != generation, "reload changed assembly");
                    for (auto key:{"complete","canMeasure"})
                        require(row.value(key)==initial.value(key),"reload changed preview permission");
                    row["iteration"] = i;
                    report(row);
                    if (verify) checkLocalMeasurements(*w.viewport()->document(),true);
                }
                checkLocalScene(w.viewport());
            }
            if (verify) checkLocalTool(w);
            require(w.close(), "close failed");
            return 0;
        }
        require(!repeat && !openOnly && !verify && !cache, "private model option requires --model");
#ifdef RCV_ENABLE_SLDPRT
        require(shots.isEmpty(), "private screenshots require --model");
#endif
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
            w.viewport()->setOrientation(Orientation::Iso);
            settle();
            rotate(w.viewport(), false, true);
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
