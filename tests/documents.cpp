#include "app/MainWindow.h"
#include "cad/Import.h"
#include "view/Viewport.h"
#ifdef RCV_ENABLE_XT
#include "xt_sample.h"
#endif

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMimeData>
#include <QSemaphore>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTest>
#include <TopExp_Explorer.hxx>

#include <atomic>

using namespace rcv;

// Run the real window controller, import queue and document installation
// without exposing a native view. Frame and camera checks live in gui.cpp.
class DocumentTests : public QObject {
    Q_OBJECT
    const QDir files{RCV_FIXTURES};

private slots:
    void failedOpenKeepsDocument() {
        MainWindow window;
        auto* view = window.viewport();
        auto* info = window.findChild<QLabel*>("modelInfo");
        QVERIFY(info);
        QSignalSpy opened(&window, &MainWindow::opened);
        QSignalSpy errors(&window, &MainWindow::openFailed);
        const auto bad = files.filePath("F08_invalid.stp");
        window.openFile(files.filePath("F01_mount.step"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 10000);
        const auto plate = view->document();
        QVERIFY(plate->complete && plate->xde && plate->sourceUnit == "mm");
        window.openFile(bad);
        QTRY_COMPARE(errors.size(), 1);
        QCOMPARE(view->document(), plate);
        QVERIFY(window.statusBar()->currentMessage().contains("已保留"));

        window.replaceFile(files.filePath("F03_inch.step"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 2, 10000);
        const auto block = view->document();
        QVERIFY(block->complete && block->xde && block->xde != plate->xde);
        QCOMPARE(block->sourceUnit, QStringLiteral("inch"));
        QCOMPARE(block->internalUnit, QStringLiteral("mm"));
        QVERIFY(block->generation > plate->generation);
        const auto title = window.windowTitle(), details = info->text();
        const auto bounds = measure(*block, MeasureMode::Bounds);
        QVERIFY(bounds.ok());
        for (int i = 0; i < 3; ++i)
            QVERIFY(details.contains(QString::number(bounds.bounds.span(i), 'f', 2)));
        TopExp_Explorer it(block->nodes.front().shape, TopAbs_EDGE);
        QVERIFY(it.More());
        const Entity edge{block->generation, 0, it.Current()};
        const auto length = measure(*block, MeasureMode::EdgeLength, edge);
        QVERIFY(length.ok() && length.value > 0);

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QFile empty(temp.filePath("empty.step"));
        QVERIFY(empty.open(QIODevice::WriteOnly));
        empty.close();
        const auto unknown = temp.filePath("unknown.xyz");
        QVERIFY(QFile::copy(files.filePath("F01_mount.step"), unknown));
        for (const auto& path : {bad, empty.fileName(), unknown}) {
            const auto previous = errors.size();
            window.openFile(path);
            QTRY_COMPARE(errors.size(), previous + 1);
            QVERIFY(!window.loading() && window.statusBar()->currentMessage().contains("已保留"));
            QCOMPARE(opened.size(), 2);
            QCOMPARE(window.windowTitle(), title);
            QCOMPARE(info->text(), details);
            QCOMPARE(view->document(), block);
            const auto again = measure(*view->document(), MeasureMode::EdgeLength, edge);
            QVERIFY(again.ok());
            QCOMPARE(again.value, length.value);
        }
        // Also fail an in-place replacement, then exercise the menu action.
        // A stale source path would reload the rejected file here.
        const auto previous = errors.size();
        window.replaceFile(bad);
        QTRY_COMPARE(errors.size(), previous + 1);
        QCOMPARE(view->document(), block);
        auto* reload = window.findChild<QAction*>("reloadModel");
        QVERIFY(reload && reload->isEnabled());
        reload->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 3, 10000);
        QCOMPARE(view->document()->fileName, block->fileName);
        QVERIFY(view->document()->generation > block->generation);
        QVERIFY(!measure(*view->document(), MeasureMode::EdgeLength, edge).ok());
        QVERIFY(!window.isVisible() && !view->ready());
        qInfo().noquote() << "F01 and F03 each survived F08. Current source unit:" << block->sourceUnit
                          << "spans (mm)" << bounds.bounds.span(0) << bounds.bounds.span(1)
                          << bounds.bounds.span(2) << "remeasured edge (mm)" << length.value;
    }

    void dropUnicodePath_data() {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("format");
        QTest::addColumn<QByteArray>("contents");
        QFile original(files.filePath("F01_mount.step"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        QTest::newRow("step") << QStringLiteral("安装 板.STEP") << QStringLiteral("STEP") << original.readAll();
#ifdef RCV_ENABLE_XT
        QTest::newRow("xt-crlf") << QStringLiteral("三角 片 Ω.x_t") << QStringLiteral("X_T")
                                 << xtSample().replace("\n", "\r\n");
#endif
    }

    void dropUnicodePath() {
        QFETCH(QString, name);
        QFETCH(QString, format);
        QFETCH(QByteArray, contents);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto path = temp.filePath(name);
        QFile copy(path);
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QCOMPARE(copy.write(contents), contents.size());
        copy.close();
        MainWindow window;
        QSignalSpy opened(&window, &MainWindow::opened);
        QMimeData data;
        data.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(QPointF(5,5), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(window.viewport(), &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(5,5), Qt::CopyAction, &data, Qt::LeftButton, {});
        QApplication::sendEvent(window.viewport(), &drop);
        QVERIFY(drop.isAccepted());
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 10000);
        const auto doc = window.viewport()->document();
        QCOMPARE(doc->fileName, name);
        QCOMPARE(doc->sourceFormat, format);
        QVERIFY(copy.open(QIODevice::ReadOnly));
        QCOMPARE(copy.readAll(), contents);
        copy.close();

        // A truncated replacement on disk must leave the loaded geometry usable.
        QVERIFY(copy.resize(contents.size() / 2));
        QSignalSpy errors(&window, &MainWindow::openFailed);
        window.replaceFile(path);
        QTRY_COMPARE(errors.size(), 1);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(window.viewport()->document(), doc);
        QVERIFY(measure(*doc, MeasureMode::Bounds).ok());
    }

    void lateStepResult() {
        const auto array = files.filePath("F09_array.step");
        const auto plate = files.filePath("F01_mount.step");
        const auto block = files.filePath("F03_inch.step");
        QSemaphore entered, resume;
        std::atomic<bool> timeout{false};
        // Delay a successful OCCT result after parsing, when it is too late
        // to interrupt the reader. No fabricated document or timing sleeps.
        MainWindow window([&](const QString& path, quint64 id, const auto&, const auto& report) {
            auto result = importStep(path, id, {}, report);
            if (path == array && result.document) {
                entered.release();
                if (!resume.tryAcquire(1, 10000)) timeout = true;
            }
            return result;
        });
        QSignalSpy opened(&window, &MainWindow::opened);
        QSignalSpy errors(&window, &MainWindow::openFailed);
        window.openFile(plate);
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 10000);
        const auto original = window.viewport()->document();
        window.replaceFile(array);
        QTRY_COMPARE_WITH_TIMEOUT(entered.available(), 1, 10000);
        window.cancelLoad();
        resume.release();
        QTRY_VERIFY(!window.loading());
        QCOMPARE(window.viewport()->document(), original);
        QCOMPARE(opened.size(), 1);
        window.replaceFile(array);
        QTRY_COMPARE_WITH_TIMEOUT(entered.available(), 2, 10000);
        window.replaceFile(plate);
        window.replaceFile(block);
        resume.release();
        QTRY_VERIFY_WITH_TIMEOUT(!window.loading(), 10000);
        QCOMPARE(opened.size(), 2);
        QVERIFY(errors.isEmpty() && !timeout);
        QCOMPARE(window.viewport()->document()->fileName, QFileInfo(block).fileName());

        // Let the worker finish but close before the owning thread can
        // process its queued publication. No callback should outlive the view.
        window.replaceFile(array);
        QTRY_COMPARE_WITH_TIMEOUT(entered.available(), 3, 10000);
        resume.release();
        QVERIFY(window.close());
        QCoreApplication::processEvents();
        QVERIFY(!window.loading() && !window.viewport()->document() && !timeout);
        QCOMPARE(opened.size(), 2);
        QVERIFY(errors.isEmpty());
    }
};

QTEST_MAIN(DocumentTests)
#include "documents.moc"
