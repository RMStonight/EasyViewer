// One real window and one private SLDPRT per process. Emit no model identifiers,
// coordinates, diagnostic text or images, even on an unsuccessful open.
#include "app/MainWindow.h"
#include "app/MeasurePanel.h"
#include "core/LocalPath.h"
#include "view/Viewport.h"

#include <Message.hxx>
#include <Message_Messenger.hxx>

#include <QApplication>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <iostream>

namespace {
using namespace rcv;

QJsonValue ms(qint64 ns) {
    return ns < 0 ? QJsonValue(QJsonValue::Null) : QJsonValue(ns / 1.e6);
}

// Check the fitted model away from the corner gizmo. Read back only after
// collecting both timings so GPU synchronization cannot delay either sample.
bool rendered(Viewport* view) {
    const auto frame = view->captureFrame();
    const auto pixels = view->pixelMap();
    if (frame.isNull() || frame.size() != QSize(pixels.pixelWidth,pixels.pixelHeight)) return false;
    const auto background = frame.pixel(0,0);
    int hits = 0;
    for (int y = frame.height()/6; y < 5*frame.height()/6; y += 4)
        for (int x = frame.width()/6; x < 5*frame.width()/6; x += 4)
            if (frame.pixel(x,y) != background && ++hits >= 16) return true;
    return false;
}

QString sample(const QString& path, const QString& expected, QJsonObject& row) {
#ifdef Q_OS_MACOS
    if (QApplication::platformName() != "cocoa") return "native-desktop-required";
#elif defined(Q_OS_WIN)
    if (QApplication::platformName() != "windows") return "native-desktop-required";
#endif
    MainWindow window;
    auto* view = window.viewport();
    auto* label = window.findChild<QLabel*>("modelInfo");
    auto* mode = window.findChild<QComboBox*>("measureMode");
    auto* button = window.findChild<QToolButton*>("measureButton");
    auto* panel = window.findChild<MeasurePanel*>();
    if (!label || !mode || !button || !panel) return "missing-controls";
    window.show();
    if (!QTest::qWaitForWindowExposed(&window) || !QTest::qWaitFor([&] { return view->ready(); }))
        return "native-viewport";

    QElapsedTimer clock;
    QEventLoop loop;
    QTimer poll;
    poll.setTimerType(Qt::PreciseTimer);
    qint64 submitted = -1, installed = -1, drawn = -1, ready = -1;
    quint64 generation = 0;
    int opens = 0;
    QString failure;
    const auto fail = [&](const QString& why) {
        if (failure.isEmpty()) failure = why;
        loop.exit(1);
    };
    const auto previewLocked = [&](const Document& doc) {
        // A complete *mesh* may offer its approximate bounds, but never
        // the exact tools until the geometry verification has succeeded.
        return !doc.hasSldprtIndex() && !doc.partialMeasurement && doc.canMeasure() == doc.complete
            && button->isEnabled() == doc.complete && !mode->isEnabled()
            && panel->mode() == MeasureMode::Bounds;
    };
    QObject::connect(&window,&MainWindow::openDiagnostic,&loop,[&](ImportError code) {
        row["importError"] = int(code);
    });
    QObject::connect(&window,&MainWindow::openFailed,&loop,[&] { fail("import"); });
    QObject::connect(view,&Viewport::failed,&loop,[&] { fail("display"); });
    QObject::connect(view,&Viewport::sceneSubmitted,&loop,[&](qint64 ns) {
        if (view->document() && view->document()->sldprt) submitted = ns;
    });
    QObject::connect(&window,&MainWindow::opened,&loop,[&] {
        installed = clock.nsecsElapsed();
        const auto doc = view->document();
        if (++opens != 1 || !doc || !doc->sldprt || !doc->generation ||
            doc->sourceFormat != "SLDPRT" || doc->fileName != QFileInfo(path).fileName())
            return fail("wrong-document");
        generation = doc->generation;
        if (!previewLocked(*doc)) fail("initial-permissions");
    });
    QObject::connect(view,&Viewport::frameDrawn,&loop,[&] {
        if (generation && drawn < 0 && view->document() && view->document()->generation == generation)
            drawn = clock.nsecsElapsed();
    });
    QObject::connect(&poll,&QTimer::timeout,&loop,[&] {
        if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            dialog->reject();
            return fail("unexpected-dialog");
        }
        if (!generation) return;
        const auto doc = view->document();
        if (!doc || !doc->sldprt || doc->generation != generation) return fail("document-replaced");
        if (doc->hasSldprtIndex()) {
            if (ready < 0) ready = clock.nsecsElapsed();
        } else {
            if (!previewLocked(*doc)) return fail("preview-permissions");
            if (label->text().contains("正在核验原始几何")) return;
        }
        if (drawn >= 0 && !window.loading()) loop.quit();
    });
    QTimer::singleShot(120000,&loop,[&] { fail("timeout"); });
    QTimer::singleShot(0,&loop,[&] {
        poll.start(2);
        clock.start();
        window.replaceFile(path);
    });
    const auto status = loop.exec();
    poll.stop();
    row["submitMs"] = ms(submitted);
    row["installedMs"] = ms(installed);
    row["firstFrameMs"] = ms(drawn);
    row["measureReadyMs"] = ms(ready);
    row["openSignals"] = opens;
    if (!failure.isEmpty()) return failure;
    if (status || opens != 1 || submitted < 0 || drawn < installed) return "missing-frame";

    const auto doc = view->document();
    const auto& info = *doc->sldprt;
    const bool exact = doc->hasSldprtIndex();
    const auto stats = view->stats();
    row["version"] = info.version;
    row["exact"] = exact;
    row["complete"] = doc->complete;
    row["pausedMs"] = doc->stepTimings.pausedMs;
    row["reducedForPressure"] = doc->stepTimings.reducedForPressure;
    if (doc->stepTimings.reused || doc->stepTimings.diskHit) return "unexpected-cache-hit";
    row["containerMs"] = ms(info.containerNs);
    row["decodeMs"] = ms(info.decodeNs);
    row["meshMs"] = ms(info.meshNs);
    row["verifyMs"] = ms(info.verifyNs);
    row["treeMs"] = ms(window.treeSetupNs());
    row["firstDrawMs"] = ms(stats.firstDrawNs);
    row["indexWorkMs"] = ms(exact ? info.indexNs : -1);
    const bool visible = view->isVisible() && stats.objects > 0 && stats.firstDrawNs > 0
        && doc->displayTriangleCount > 0 && rendered(view);
    row["rendered"] = visible;
    if (!visible) return "empty-view";
    if (exact && (!doc->canMeasure() || !mode->isEnabled() || !button->isEnabled() ||
                  doc->partialMeasurement != !doc->complete || info.measurableFaces <= 0))
        return "index-permissions";
    const auto bounds = measure(*doc,MeasureMode::Bounds);
    if (bounds.ok() != doc->complete || (bounds.ok() && bounds.category != "mesh_approx"))
        return "bounds-permissions";
    if (!expected.isEmpty() && exact != (expected == "exact")) return "unexpected-access";
    return {};
}
} // namespace

int main(int argc, char** argv) {
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc,argv);
    app.setQuitOnLastWindowClosed(false);
    Message::DefaultMessenger()->ChangePrinters().Clear();
    QCommandLineParser parser;
    parser.addOption({"model","Local SLDPRT","file"});
    parser.addOption({"out","New local JSON file","file"});
    parser.addOption({"expect","Require exact or preview access","access"});
    if (!parser.parse(app.arguments()) || !parser.positionalArguments().isEmpty()) return 2;
    const auto path = parser.value("model"), expected = parser.value("expect");
    if (!isLocalPath(path) || !QFileInfo(path).isFile() || QFileInfo(path).suffix().toLower() != "sldprt"
        || (parser.isSet("expect") && expected != "preview" && expected != "exact")) return 2;
    QFile out(parser.value("out"));
    if (parser.isSet("out") && (!isLocalPath(out.fileName()) ||
        !out.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFileDevice::ReadOwner | QFileDevice::WriteOwner)))
        return 2;
    QJsonObject row{{"event","open"}};
    QString failure;
    try {
        failure = sample(path,expected,row);
    } catch (...) {
        failure = "exception";
    }
    const int status = failure.isEmpty() ? 0 : 1;
    row["status"] = status;
    if (status) row["reason"] = failure;
    const auto json = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
    if (out.isOpen()) {
        if (out.write(json) != json.size() || !out.flush()) return 2;
    } else std::cout << json.constData();
    return status;
}
