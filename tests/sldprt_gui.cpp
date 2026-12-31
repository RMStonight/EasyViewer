#include "SldprtFixture.h"
#include "SldprtMeshFixture.h"
#include "sldprt_glb.h"
#include "app/AssemblyPanel.h"
#include "app/MainWindow.h"
#include "app/MeasurePanel.h"
#include "cad/Import.h"
#include "core/LocalPath.h"
#include "view/Viewport.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeView>

#include <cmath>

using namespace rcv;
namespace {
QString localModel;

bool writePart(const QString& path, bool partial = false, int version = 11000) {
    const auto bytes = sldtest::container(sldtest::mesh(partial, version), version);
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size();
}

// Drive the actual modal dialogs, including the default-cancel partial
// warning. Refuse any save outside the test's private temporary directory.
class SaveDialogs final : public QObject {
public:
    SaveDialogs(MainWindow& w, const QString& path, QMessageBox::StandardButton answer)
        : QObject(&w), path_(path), answer_(answer) { qApp->installEventFilter(this); }
    int warnings = 0, saves = 0;
    bool unexpected = false;
private:
    QString path_;
    QMessageBox::StandardButton answer_;
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Show || watched->parent() != parent()) return false;
        auto* dialog = qobject_cast<QDialog*>(watched);
        if (!dialog || !dialog->isModal()) return false;
        QTimer::singleShot(0, dialog, [this,dialog] {
            if (auto* box = qobject_cast<QMessageBox*>(dialog);
                box && box->objectName() == "partialExport" && box->button(answer_) &&
                box->defaultButton() == box->button(QMessageBox::Cancel)) {
                ++warnings;
                return box->button(answer_)->click();
            }
            if (auto* picker = qobject_cast<QFileDialog*>(dialog);
                picker && answer_ != QMessageBox::Cancel && !saves) {
                picker->setDirectory(QFileInfo(path_).absolutePath());
                if (auto* edit = picker->findChild<QLineEdit*>("fileNameEdit"))
                    edit->setText(QFileInfo(path_).fileName());
                if (picker->selectedFiles() == QStringList{path_}) {
                    ++saves;
                    return dialog->accept();
                }
            }
            unexpected = true;
            dialog->reject();
        });
        return false;
    }
};

void save(MainWindow& w, QAction* action, const QString& path,
          QMessageBox::StandardButton answer = QMessageBox::NoButton) {
    SaveDialogs dialogs(w,path,answer);
    action->trigger();
    QVERIFY(!dialogs.unexpected);
    QCOMPARE(dialogs.warnings, answer == QMessageBox::NoButton ? 0 : 1);
    QCOMPARE(dialogs.saves, answer == QMessageBox::Cancel ? 0 : 1);
    if (answer == QMessageBox::Cancel) QVERIFY(!QFileInfo::exists(path));
    else QVERIFY(QFileInfo(path).size() > 0);
}
} // namespace

class SldprtGuiTests final : public QObject {
    Q_OBJECT
private slots:
    void unverifiedModernLayout() {
        QTemporaryDir dir;
        MainWindow w;
        w.show();
        auto* v = w.viewport();
        QVERIFY(dir.isValid() && QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        auto* info = w.findChild<QLabel*>("modelInfo");
        auto* button = w.findChild<QToolButton*>("measureButton");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(info && button && mode);
        QSignalSpy opened(&w,&MainWindow::opened), failed(&w,&MainWindow::openFailed);
        for (bool partial : {false, true}) {
            const auto path = dir.filePath(partial ? "partial.sldprt" : "full.sldprt");
            QVERIFY(writePart(path, partial, 18000));
            opened.clear();
            bool pending = false;
            const auto connection = connect(&w, &MainWindow::opened, &w, [&] {
                pending = info->text().contains("正在核验原始几何") && !mode->isEnabled();
            });
            w.replaceFile(path);
            QTRY_VERIFY(opened.size() == 1 && !w.loading());
            disconnect(connection);
            QVERIFY(pending);
            QTRY_VERIFY(!info->text().contains("正在核验"));
            const auto doc = v->document();
            QVERIFY(failed.isEmpty() && doc && doc->sldprt && !doc->hasSldprtIndex());
            QVERIFY(!doc->sldprt->saved.isEmpty() && doc->meshOnly() && !doc->partialMeasurement);
            QVERIFY(info->text().contains(partial ? "仅预览" : "仅近似包围盒"));
            QVERIFY(button->isEnabled() == !partial && !mode->isEnabled());
            const auto span = measure(*doc, MeasureMode::Bounds);
            QVERIFY(span.ok() == !partial && (partial || span.category == "mesh_approx"));
        }
        QVERIFY(w.close());
    }

    void openRoutes() {
        // CTest is self-contained. Only an explicit --model opens private data.
        QTemporaryDir dir;
        const auto path = localModel.isEmpty() ? dir.filePath("预览 零件.SLDPRT") : localModel;
        if (localModel.isEmpty()) QVERIFY(dir.isValid() && writePart(path, true));
        QVERIFY(isLocalPath(path) && QFileInfo(path).isFile() &&
                !QFileInfo(path).suffix().compare("sldprt", Qt::CaseInsensitive));
        qint64 triangles = 0;
        for (const bool menu : {true, false}) {
            MainWindow w;
            w.show();
            auto* v = w.viewport();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QTRY_VERIFY(v->ready());
            QSignalSpy opened(&w, &MainWindow::opened), failed(&w, &MainWindow::openFailed);
            auto* info = w.findChild<QLabel*>("modelInfo");
            auto* button = w.findChild<QToolButton*>("measureButton");
            auto* select = w.findChild<QToolButton*>("selectButton");
            auto* panel = w.findChild<MeasurePanel*>();
            auto* mode = w.findChild<QComboBox*>("measureMode");
            auto* assembly = w.findChild<AssemblyPanel*>();
            QVERIFY(info && button && select && panel && mode && assembly);

            // Observe the first publication synchronously. The synthetic file
            // may already have finished verification by the next event turn.
            DocumentPtr preview;
            CameraFrame orientation;
            int hidden = -1;
            bool pending = false;
            connect(&w, &MainWindow::opened, &w, [&] {
                preview = v->document();
                pending = info->text().contains("正在核验原始几何") && !preview->hasSldprtIndex()
                    && !preview->partialMeasurement && button->isEnabled() == preview->complete
                    && preview->canMeasure() == preview->complete && !mode->isEnabled();
                v->setOrientation(Orientation::Front);
                orientation = v->camera();
                if (preview->nodes.size() > 2) {
                    // A hidden body must stay hidden when the index arrives.
                    for (int i = 0; i < preview->nodes.size(); ++i) {
                        if (!v->isDisplayed(i)) continue;
                        hidden = i;
                        v->selectNodes({hidden});
                        assembly->hideSelected();
                        break;
                    }
                }
            }, Qt::SingleShotConnection);
            if (menu) {
                auto* action = w.findChild<QAction*>("openModels");
                QVERIFY(action && action->isEnabled());
                bool selected = false;
                QTimer::singleShot(0, &w, [&] {
                    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                    if (!dialog) return;
                    auto* picker = qobject_cast<QFileDialog*>(dialog);
                    if (!picker || !picker->nameFilters().join(' ').contains("*.SLDPRT")) return dialog->reject();
                    picker->setDirectory(QFileInfo(path).absolutePath());
                    auto* edit = picker->findChild<QLineEdit*>("fileNameEdit");
                    if (!edit) return dialog->reject();
                    edit->setText(QFileInfo(path).fileName());
                    const auto files = picker->selectedFiles();
                    if (files.size() != 1 || QFileInfo(files.first()) != QFileInfo(path)) return dialog->reject();
                    selected = true;
                    dialog->accept();
                });
                action->trigger();
                QVERIFY(selected);
            } else {
                QMimeData mime;
                mime.setUrls({QUrl::fromLocalFile(path)});
                QDragEnterEvent enter(QPointF(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
                QApplication::sendEvent(v,&enter);
                QVERIFY(enter.isAccepted());
                QDropEvent drop(QPointF(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
                QApplication::sendEvent(v,&drop);
                QVERIFY(drop.isAccepted());
            }
            QTRY_VERIFY_WITH_TIMEOUT(!w.loading() && (!opened.isEmpty() || !failed.isEmpty()), 45000);
            QVERIFY(failed.isEmpty() && opened.size() == 1 && preview && preview->sldprt && pending);
            QVERIFY(preview->fileName == QFileInfo(path).fileName());
            if (menu) triangles = preview->displayTriangleCount;
            QVERIFY(triangles > 0 && preview->displayTriangleCount == triangles);
            QTRY_VERIFY_WITH_TIMEOUT(!info->text().contains("正在核验原始几何"),90000);
            const auto doc = v->document();
            QVERIFY(doc->meshOnly() && doc->generation == preview->generation && !preview->hasSldprtIndex());
            QVERIFY(opened.size() == 1 && failed.isEmpty() && doc->displayTriangleCount == triangles);
            QVERIFY(v->camera().eye == orientation.eye && v->camera().up == orientation.up);
            if (preview->nodes.size() > 2)
                QVERIFY(hidden >= 0 && !v->isDisplayed(hidden) && assembly->hidden().contains(hidden));
            if (localModel.isEmpty()) {
                QVERIFY(doc == preview && info->text().contains("仅预览"));
                QVERIFY(!button->isEnabled() && !doc->canMeasure());
                QTest::keyClick(v, Qt::Key_M);
                QVERIFY(!panel->active() && !measure(*doc, MeasureMode::Bounds).ok());
            } else {
                QVERIFY(doc->hasSldprtIndex() && doc->canMeasure() && doc->partialMeasurement == !doc->complete);
                QVERIFY(info->text().contains("可局部精测") && button->isEnabled() && mode->isEnabled());
                QVERIFY(!panel->active() && select->isChecked());
                v->setFocus();
                QTest::keyClick(v, Qt::Key_M);
                QTRY_VERIFY(panel->active() && button->isChecked() && !select->isChecked());
                QCOMPARE(panel->mode(),MeasureMode::VertexDistance);
                QCOMPARE(v->pickType(),TopAbs_VERTEX);
                auto* snap = w.findChild<QComboBox*>("measureSnap");
                QVERIFY(snap && snap->isEnabled() && snap->findData(int(SnapKind::Extremum)) >= 0);
                snap->setCurrentIndex(snap->findData(int(SnapKind::Extremum)));
                QCOMPARE(panel->pointSource(),SnapKind::Extremum);
                QVERIFY((mode->findData(int(MeasureMode::Bounds)) >= 0) == doc->complete);
                if (!doc->complete) QVERIFY(!measure(*doc, MeasureMode::Bounds).ok());
                for (auto tool : {MeasureMode::SurfaceInfo, MeasureMode::AxisDistance, MeasureMode::ArcLength,
                                  MeasureMode::CenterDistance, MeasureMode::Minimum}) {
                    const int index = mode->findData(int(tool));
                    QVERIFY(index >= 0);
                    mode->setCurrentIndex(index);
                    QCOMPARE(panel->mode(),tool);
                    const bool surface = tool == MeasureMode::SurfaceInfo || tool == MeasureMode::AxisDistance;
                    QCOMPARE(v->pickType(),surface ? TopAbs_FACE : TopAbs_EDGE);
                    QCOMPARE(panel->pointSource(),SnapKind::Original);
                }
                // An exact supporting surface has no verified trim for a
                // minimum-distance operation. Only finite edges are eligible.
                auto* target = w.findChild<QComboBox*>("measureTarget");
                QVERIFY(target && target->findData(int(TopAbs_FACE)) < 0 && target->findData(int(TopAbs_SOLID)) < 0);
                mode->setCurrentIndex(mode->findData(int(MeasureMode::Diameter)));
                QCOMPARE(panel->mode(),MeasureMode::Diameter);
                // Diameter and ordinary selection both use TopAbs_SHAPE.
                // A background click must reach the tool only while active.
                QSignalSpy picked(v,&Viewport::measurementPicked);
                const QPoint corner(4,4);
                QVERIFY(!v->navigationLayout().contains(corner));
                QTest::mouseClick(v,Qt::LeftButton,{},corner);
                QCOMPARE(picked.size(),1);
                QTest::keyClick(v, Qt::Key_M);
                QTRY_VERIFY(!panel->active() && !button->isChecked() && select->isChecked());
                QCOMPARE(v->pickType(),TopAbs_SHAPE);
                QTest::mouseClick(v,Qt::LeftButton,{},corner);
                QCOMPARE(picked.size(),1);
            }
            auto* stats = w.findChild<QAction*>("stepStats");
            QVERIFY(stats && stats->isEnabled());
            bool checked = false;
            QTimer::singleShot(0, &w, [&] {
                if (auto* box = w.findChild<QMessageBox*>("stepStatsReport")) {
                    checked = box->informativeText().contains("三角形") &&
                              box->informativeText().contains(doc->hasSldprtIndex() ?
                                  "打开至可局部精测" : "未通过原始几何核验") &&
                              box->detailedText().contains("三角带") && !box->detailedText().contains("精确支撑");
                    box->accept();
                }
            });
            stats->trigger();
            QVERIFY(checked && w.close());
        }
    }

    void dropSelectAndReload() {
        QTemporaryDir dir;
        const auto path = dir.filePath("多体 零件.SlDpRt");
        QVERIFY(dir.isValid() && writePart(path));
        MainWindow w;
        w.show();
        auto* v = w.viewport();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w,&MainWindow::opened), failed(&w,&MainWindow::openFailed);
        auto* info = w.findChild<QLabel*>("modelInfo");
        auto* button = w.findChild<QToolButton*>("measureButton");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(info && button && mode);
        int previews = 0;
        connect(&w, &MainWindow::opened, &w, [&] {
            const auto doc = v->document();
            if (doc->sldprt && doc->complete && !doc->hasSldprtIndex() && doc->canMeasure()
                && info->text().contains("正在核验原始几何") && button->isEnabled() && !mode->isEnabled())
                ++previews;
        });
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent enter(QPointF(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(v,&enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(v,&drop);
        QVERIFY(drop.isAccepted());
        QTRY_VERIFY(opened.size() == 1 && !w.loading());
        const auto doc = v->document();
        QVERIFY(doc->sldprt && doc->meshOnly() && doc->complete && doc->canMeasure());
        QCOMPARE(previews,1);
        QTRY_VERIFY(info->text().contains("仅近似包围盒"));
        QVERIFY(v->document() == doc && !doc->hasSldprtIndex() && button->isEnabled() && !mode->isEnabled());
        for (auto tool : {MeasureMode::SurfaceInfo, MeasureMode::AxisDistance, MeasureMode::ArcLength,
                          MeasureMode::Minimum})
            QVERIFY(!measure(*doc,tool).ok());
        QVERIFY(button->toolTip().contains("未能核验原始几何"));
        QCOMPARE(doc->sourceFormat, QString("SLDPRT"));
        QCOMPARE(doc->fileName, QFileInfo(path).fileName());
        QCOMPARE(doc->nodes.size(), 3);
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        auto* panel = w.findChild<AssemblyPanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* clip = w.findChild<QDockWidget*>("clipDock");
        auto* tool = w.findChild<MeasurePanel*>();
        auto* guides = w.findChild<QToolButton*>("measureGuides");
        auto* png = w.findChild<QAction*>("exportPng");
        auto* glb = w.findChild<QAction*>("exportGlb");
        auto* reload = w.findChild<QAction*>("reloadModel");
        auto* edges = w.findChild<QAction*>("showEdges");
        QVERIFY(edges && !edges->isChecked());
        QVERIFY(tree && panel && dock && clip && tool && mode && guides && png && glb && reload && info);
        QVERIFY(info->text().contains("SLDPRT") && info->text().contains("网格") &&
                info->text().contains("近似") && info->text().contains("×"));
        QVERIFY(dock->toggleViewAction()->isEnabled() && clip->toggleViewAction()->isEnabled());
        QVERIFY(png->isEnabled() && reload->isEnabled());
        v->setOrientation(Orientation::Front);
        QTRY_COMPARE(v->navigationLayout().aligned, 4);
        const auto point = [&](int i) {
            const auto& b = doc->nodes[i].bounds;
            return v->project({b.min[0] + .4*b.span(0), b.min[1] + .5*b.span(1), b.max[2]});
        };
        const auto pathPng = dir.filePath("正视图.png");
        save(w,png,pathPng);
        const QImage image(pathPng,"PNG");
        const auto pixels = v->pixelMap();
        QCOMPARE(image.size(), QSize(pixels.pixelWidth,pixels.pixelHeight));
        for (int i : {1,2}) {
            const auto p = point(i);
            const auto [x,y] = pixels.toPixel(p.x(),p.y());
            QVERIFY(image.pixel(x,y) != image.pixel(2,2));
            QTest::mouseClick(v,Qt::LeftButton,{},p.toPoint());
            QCOMPARE(v->selectedNodes(),QSet<int>{i});
            QCOMPARE(tree->currentIndex().data(Qt::UserRole).toInt(),i);
            QCOMPARE(panel->selectedLeaves(),QSet<int>{i});
        }
        const auto old = v->selected();
        panel->isolate();
        QVERIFY(v->isDisplayed(2) && !v->isDisplayed(1));
        panel->restoreIsolation();
        QVERIFY(v->isDisplayed(1) && v->isDisplayed(2));
        tree->setCurrentIndex(tree->currentIndex().siblingAtRow(0));
        QCOMPARE(v->selectedNodes(),QSet<int>{1});
        panel->toggleTransparent();
        QVERIFY(v->transparency(1) > 0 && v->transparency(2) == 0);
        panel->hideSelected();
        QVERIFY(!v->isDisplayed(1) && v->isDisplayed(2));
        const auto complete = dir.filePath("完整模型.glb");
        QVERIFY(glb->isEnabled());
        save(w,glb,complete);
        sldtest::checkGlb(complete,false);
        edges->trigger();
        reload->trigger();
        QTRY_VERIFY(opened.size() == 2 && !w.loading());
        QCOMPARE(previews,2);
        QTRY_VERIFY(info->text().contains("仅近似包围盒"));
        QVERIFY(!v->document()->hasSldprtIndex() && button->isEnabled());
        QVERIFY(edges->isChecked());
        edges->trigger();
        QVERIFY(v->document()->generation != old.generation && v->selectedNodes().isEmpty());
        QVERIFY(panel->hidden().isEmpty() && panel->transparent().isEmpty());
        QVERIFY(v->isDisplayed(1) && v->isDisplayed(2) && v->transparency(1) == 0);
        dock->toggleViewAction()->trigger();
        QTRY_VERIFY(tool->active());
        QCOMPARE(tool->mode(),MeasureMode::Bounds);
        QVERIFY(!mode->isEnabled() && !guides->isEnabled());
        QCOMPARE(tool->result().category,QString("mesh_approx"));
        for (int k = 0; k < 3; ++k)
            QVERIFY(std::abs(tool->result().bounds.span(k) - doc->bounds.span(k)) < .05);
        dock->toggleViewAction()->trigger();
        clip->toggleViewAction()->trigger();
        QTRY_VERIFY(v->clipped());
        clip->toggleViewAction()->trigger();
        QTRY_VERIFY(!v->clipped());

        // Cancel and fail a same-window load. Neither may publish a new
        // document, clear the user's selection or poison the next request.
        v->selectNodes({1});
        const auto before = v->document();
        w.replaceFile(path);
        QVERIFY(w.loading());
        w.cancelLoad();
        QTRY_VERIFY(!w.loading());
        QVERIFY(failed.isEmpty() && opened.size() == 2 && v->document() == before);
        const auto broken = dir.filePath("损坏.SLDPRT");
        QFile truncated(broken);
        QVERIFY(truncated.open(QIODevice::WriteOnly) && truncated.write("bad") == 3);
        truncated.close();
        w.replaceFile(broken);
        QTRY_VERIFY(failed.size() == 1 && !w.loading());
        QVERIFY(v->document() == before && opened.size() == 2);
        QCOMPARE(v->selectedNodes(),QSet<int>{1});
        w.replaceFile(QDir(RCV_FIXTURES).filePath("F03_inch.step"));
        QTRY_VERIFY(opened.size() == 3 && !w.loading());
        QVERIFY(edges->isChecked());
        QVERIFY(!v->document()->meshOnly() && v->selectedNodes().isEmpty() && mode->isEnabled());
        QVERIFY(!validateInput(*v->document(),MeasureMode::Minimum,old,false).isEmpty());
        dock->toggleViewAction()->trigger();
        QTRY_VERIFY(tool->active() && guides->isEnabled());
        QCOMPARE(tool->mode(),MeasureMode::VertexDistance);
        QVERIFY(w.close());
    }

    void partialRestrictionsAndExport() {
        QTemporaryDir dir;
        const auto path = dir.filePath("部分.sldprt");
        QVERIFY(dir.isValid() && writePart(path,true));
        MainWindow w;
        w.show();
        auto* v = w.viewport();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w,&MainWindow::opened);
        w.openFile(path);
        QTRY_VERIFY(opened.size() == 1 && !w.loading());
        const auto doc = v->document();
        QVERIFY(doc->sldprt && doc->meshOnly() && !doc->complete && !doc->canMeasure());
        QCOMPARE(doc->nodes.size(),3);
        auto* info = w.findChild<QLabel*>("modelInfo");
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* clip = w.findChild<QDockWidget*>("clipDock");
        auto* tool = w.findChild<MeasurePanel*>();
        auto* panel = w.findChild<AssemblyPanel*>();
        auto* glb = w.findChild<QAction*>("exportGlb");
        auto* png = w.findChild<QAction*>("exportPng");
        auto* button = w.findChild<QToolButton*>("measureButton");
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        QVERIFY(info && dock && clip && tool && panel && glb && png && button);
        QTRY_VERIFY(info->text().contains("仅预览"));
        QVERIFY(v->document() == doc && !doc->hasSldprtIndex());
        QVERIFY(button->toolTip().contains("未能核验原始几何"));
        QVERIFY(info->text().contains("部分") && info->text().contains("空面") && !info->text().contains("×"));
        QVERIFY(tree && button && !button->isEnabled());
        const auto root = tree->model()->index(0,0);
        QCOMPARE(tree->model()->rowCount(root),2);
        for (int row = 0; row < 2; ++row) {
            const auto item = tree->model()->index(row,0,root);
            QCOMPARE(item.data().toString().contains("含空面"), doc->nodes[row+1].geometryOmitted);
        }
        QVERIFY(!dock->toggleViewAction()->isEnabled() && !clip->toggleViewAction()->isEnabled());
        button->click();
        QTest::keyClick(v,Qt::Key_M);
        QTest::keyClick(v,Qt::Key_S);
        QVERIFY(!tool->active() && !v->clipped() && !tool->result().ok());
        QVERIFY(!measureBounds(*doc,{1}).ok() && !measure(*doc,MeasureMode::Bounds).ok());
        QVERIFY(glb->isEnabled() && glb->text().contains("部分模型") && png->isEnabled());
        v->selectNodes({1});
        panel->hideSelected();
        QVERIFY(!v->isDisplayed(1) && v->isDisplayed(2));
        const auto target = dir.filePath("部分模型.glb");
        save(w,glb,target,QMessageBox::Cancel);
        save(w,glb,target,QMessageBox::Yes);
        sldtest::checkGlb(target,true);
        const auto result = importModel(target,73);
        QVERIFY(result.document && result.document->meshOnly() && !result.document->complete);
        QVERIFY(!result.document->canMeasure() && !result.document->warnings.isEmpty());
        for (int k = 0; k < 3; ++k)
            QVERIFY(std::abs(result.document->bounds.span(k) - doc->bounds.span(k)) < .1);
        QVERIFY(!v->isDisplayed(1) && v->isDisplayed(2));
        QVERIFY(w.close());
    }
};
int main(int argc, char** argv) {
    QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    auto args = app.arguments();
    if (const auto model = args.indexOf("--model"); model >= 0) {
        if (model + 1 >= args.size() || args.at(model + 1).isEmpty()) return 2;
        localModel = args.at(model + 1);
        args.remove(model, 2);
    }
    SldprtGuiTests suite;
    return QTest::qExec(&suite, args);
}
#include "sldprt_gui.moc"
