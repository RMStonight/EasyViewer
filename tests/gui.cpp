#include <QElapsedTimer>
#include <QDesktopServices>
#include "app/StepCacheDialog.h"
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenu>
#include <QToolBar>
#include <QToolButton>
#include <QCheckBox>
#include <QScopeGuard>
#include <QSettings>
#include <QDoubleSpinBox>
#include "app/MainWindow.h"
#include "app/MeasurePanel.h"
#include <QDockWidget>
#include <QComboBox>
#include "app/AssemblyPanel.h"
#include <QTreeView>
#include <QTreeWidget>
#include <QLineEdit>
#include "view/Viewport.h"
#include "view/PickIndex.h"
#include "cad/BodySelection.h"
#include "cad/Demo.h"
#include "cad/CurveExtrema.h"
#include "cad/Construction.h"
#include "cad/StepImport.h"
#include "cad/StepCache.h"
#include "cad/Import.h"
#ifdef RCV_ENABLE_XT
#include "xt_sample.h"
#endif
#include <QPointer>
#include <QDir>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QLabel>
#include <QPushButton>
#include <QStatusBar>
#include <QSemaphore>
#include <QTemporaryDir>
#include <QThread>
#include <thread>
#include "platform/NativeView.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <QApplication>
#include <QScreen>
#include <QTest>
#include <QSignalSpy>
#include <QSpinBox>

using namespace rcv;
namespace {
// Schedule the response from Show itself. On macOS a nested exec() reached
// from the import callback can block the polling timer in the outer test loop.
template<class Dialog, class Function>
void onDialog(QWidget& window, Function respond) {
    class Watcher final : public QObject {
    public:
        Watcher(QWidget* parent, Function action) : QObject(parent), action_(action) {}
        bool eventFilter(QObject* watched, QEvent* event) override {
            if (event->type() != QEvent::Show) return false;
            auto* dialog = qobject_cast<Dialog*>(watched);
            if (!dialog || !dialog->isModal() || dialog->parentWidget() != parent()) return false;
            qApp->removeEventFilter(this);
            QMetaObject::invokeMethod(dialog, [action = action_, dialog]{ action(dialog); },
                                      Qt::QueuedConnection);
            deleteLater();
            return false;
        }
    private:
        Function action_;
    };
    qApp->installEventFilter(new Watcher(&window, respond));
}
void driveSave(QWidget& window, QAction* action, const QString& path, bool accept) {
    onDialog<QFileDialog>(window,[path,accept](QFileDialog* picker){
        if (!accept) return picker->reject();
        const QFileInfo file(path);
        picker->setDirectory(file.absolutePath());
        auto* edit = picker->findChild<QLineEdit*>("fileNameEdit");
        if (edit) edit->setText(file.fileName());
        if (picker->selectedFiles() != QStringList{path}) {
            picker->reject();
            QFAIL("unexpected save target");
        }
        static_cast<QDialog*>(picker)->accept();
    });
    action->trigger();
}
void moveTo(Viewport* v, QPoint p, Qt::MouseButtons buttons = {}, Qt::KeyboardModifiers mods = {}) {
    QMouseEvent event(QEvent::MouseMove, p, v->mapToGlobal(p), Qt::NoButton, buttons, mods);
    QApplication::sendEvent(v, &event);
}
void drag(Viewport* v, QPoint a, QPoint b, Qt::MouseButton button, Qt::KeyboardModifiers mods) {
    QTest::mousePress(v, button, mods, a);
    moveTo(v, b, button, mods);
    QTest::mouseRelease(v, button, mods, b);
}
template<class Hit>
bool matches(const Hit& p, const gp_Pnt& expected) {
    return p.node >= 0 && !p.shape.IsNull() && p.shape.ShapeType() == TopAbs_VERTEX &&
        BRep_Tool::Pnt(TopoDS::Vertex(p.shape)).Distance(expected) < 1.e-7;
}
bool atOrientation(Viewport* v, Orientation orientation) {
    const auto actual = v->camera(), expected = frame(orientation);
    const auto closeEnough = [](double a, double b) { return std::abs(a - b) < 1.e-10; };
    return std::ranges::equal(actual.eye, expected.eye, closeEnough)
        && std::ranges::equal(actual.up, expected.up, closeEnough);
}
void saveFrame(const QImage& image, const QString& name) {
    auto folder = qEnvironmentVariable("RCV_TEST_IMAGES");
    if (!folder.isEmpty()) QVERIFY(image.save(folder + "/" + name + ".png"));
}
}

class DirectoryOpener : public QObject {
    Q_OBJECT
public:
    QUrl requested;
public slots:
    void capture(const QUrl& url) { requested = url; }
};

class GuiTests : public QObject {
    Q_OBJECT
private slots:
    void startupLabels_data() {
        QTest::addColumn<bool>("interactive");
        QTest::newRow("annotation-first") << true;
        QTest::newRow("static-axis-first") << false;
    }
    void startupLabels() {
        QFETCH(bool, interactive);
        Viewport view;
        QSignalSpy errors(&view, &Viewport::failed);
        view.resize(640,480);
        view.enableGizmo(interactive);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        QTRY_COMPARE(view.navigationLayout().valid, interactive);
        const auto clean = view.captureFrame();
        QVERIFY(!clean.isNull());
        // Capture immediately. Equal-width marks change only the glyphs,
        // so a deferred or missing first label cannot pass as a leader line.
        Pinned pin;
        pin.label = "A";
        view.setPins({pin});
        const auto first = view.captureFrame();
        QVERIFY(!first.isNull() && first != clean);
        pin.label = "B";
        view.setPins({pin});
        const auto second = view.captureFrame();
        QVERIFY(!second.isNull() && second != first);
        pin.label = "A";
        view.setPins({pin});
        QCOMPARE(view.captureFrame(), first);
        view.setPins({});
        QCOMPARE(view.captureFrame(), clean);
        QVERIFY(errors.isEmpty());
    }
    void mouseNavigation() {
        MainWindow w;
        w.resize(960,700);
        auto* v = w.viewport();
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        v->setOrientation(Orientation::Front);
        QSignalSpy selections(v, &Viewport::selectionChanged);
        QSignalSpy measurements(v, &Viewport::measurementPicked);
        const gp_Pnt a(10,10,20), b(30,10,20);
        auto span = [&] { return QLineF(v->project(a),v->project(b)).length(); };
        const double initial = span();
        const auto anchor = v->project(a);
        const QPointingDevice pad("pad", 83, QInputDevice::DeviceType::TouchPad,
            QPointingDevice::PointerType::Finger, QInputDevice::Capability::PixelScroll, 5, 0);
        auto wheel = [&](QPoint pixels, QPoint angle, Qt::ScrollPhase phase) {
            // A trackpad and mouse can be reported under the same device ID.
            const auto source = phase == Qt::NoScrollPhase || pixels.isNull()
                ? Qt::MouseEventNotSynthesized : Qt::MouseEventSynthesizedBySystem;
            QWheelEvent event(anchor, v->mapToGlobal(anchor), pixels, angle, {}, {}, phase, false, source, &pad);
            QApplication::sendEvent(v, &event);
        };
        // A wheel notch can have a variable pixel delta. Use just one step.
        wheel({0,2}, {0,120}, Qt::NoScrollPhase);
        QVERIFY(std::abs(span() - initial * 1.18) <= 2.);
        QVERIFY(QLineF(anchor,v->project(a)).length() <= 2.);
        wheel({0,-36}, {0,-120}, Qt::NoScrollPhase);
        QVERIFY(std::abs(span() - initial) <= 2.);
        QVERIFY(QLineF(anchor,v->project(a)).length() <= 2.);
        wheel({}, {0,120}, Qt::ScrollUpdate);
        QVERIFY(std::abs(span() - initial * 1.18) <= 2.);
        wheel({}, {0,-120}, Qt::NoScrollPhase);
        QVERIFY(std::abs(span() - initial) <= 2.);

#ifdef Q_OS_WIN
        const auto origin = v->project(a);
        wheel({}, {60,0}, Qt::NoScrollPhase);
        QVERIFY(QLineF(origin + QPointF(30,0),v->project(a)).length() <= 2.);
        wheel({}, {-60,0}, Qt::NoScrollPhase);
        QVERIFY(QLineF(origin,v->project(a)).length() <= 2.);
        QVERIFY(std::abs(span() - initial) <= 2.);
#endif
        const auto before = v->project(a);
        wheel({}, {}, Qt::ScrollBegin);
        wheel({18,-24}, {36,-48}, Qt::ScrollUpdate);
        wheel({5,-7}, {10,-14}, Qt::ScrollMomentum);
        wheel({}, {}, Qt::ScrollEnd);
        QVERIFY(QLineF(before + QPoint(23,-31),v->project(a)).length() <= 2.);
        QVERIFY(std::abs(span() - initial) <= 2.);

        const auto center = v->rect().center();
        const QPoint offset(-46,35);
        const auto start = v->project(a);
        moveTo(v, v->project(a).toPoint());
        QVERIFY(v->hovered().valid() && !v->hovered().isMidpoint());
        drag(v, center, center + offset, Qt::RightButton, {});
        QVERIFY(!v->hovered().valid());
        QVERIFY(QLineF(start + offset,v->project(a)).length() <= 2.);
        QVERIFY(std::abs(span() - initial) <= 2.);
        QVERIFY(atOrientation(v, Orientation::Front));
        v->captureMeasurements(true);
        drag(v, center, center - offset, Qt::RightButton, {});
        QVERIFY(QLineF(start,v->project(a)).length() <= 2.);
        QCOMPARE(selections.count(),0);
        QCOMPARE(measurements.count(),0);

        v->setScrollZoom(true);
        wheel({0,60}, {0,120}, Qt::ScrollUpdate);
        QVERIFY(std::abs(span() - initial * 1.18) <= 2.);
        auto pinch = [&](Qt::NativeGestureType type, double amount = 0.) {
            QNativeGestureEvent event(type, &pad, 2, anchor, v->mapTo(&w,anchor),
                                      v->mapToGlobal(anchor), amount, {});
            QApplication::sendEvent(v, &event);
        };
        const double beforePinch = span();
        pinch(Qt::BeginNativeGesture);
        pinch(Qt::ZoomNativeGesture, .25);
        wheel({0,60}, {0,120}, Qt::ScrollUpdate);
        pinch(Qt::EndNativeGesture);
        QVERIFY(std::abs(span() - beforePinch * 1.25) <= 2.);
    }
    void nativeView() {
        QVERIFY(!wrapView(0));
        QVERIFY(backingSize(0).isEmpty());
        MainWindow w;
        w.resize(960,700);
        auto* v = w.viewport();
        QSignalSpy errors(v, &Viewport::failed);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        qInfo() << QApplication::platformName() << "screens" << QApplication::screens().size()
                << v->diagnostic();
#ifdef Q_OS_WIN
        QCOMPARE(QApplication::platformName(), QStringLiteral("windows"));
        QVERIFY(v->windowFlags().testFlag(Qt::MSWindowsOwnDC));
#endif
        for (auto orientation : {Orientation::Front, Orientation::Back, Orientation::Left,
                                 Orientation::Right, Orientation::Top, Orientation::Bottom, Orientation::Iso}) {
            v->setOrientation(orientation);
            QVERIFY(atOrientation(v, orientation));
        }
        auto image = v->currentFrame();
        auto m = v->pixelMap();
        QCOMPARE(image.size(), QSize(m.pixelWidth, m.pixelHeight));
        saveFrame(image,"M1");
        int red=0, green=0, blue=0;
        for (int y=0; y<image.height(); y+=8) for (int x=0; x<image.width(); x+=8) {
            auto color = image.pixelColor(x,y);
            red += color.red() > std::max(color.green(),color.blue())+25;
            green += color.green() > std::max(color.red(),color.blue())+25;
            blue += color.blue() > std::max(color.red(),color.green())+25;
        }
        qInfo() << "RGB samples" << red << green << blue;
        QVERIFY(red > 300 && green > 300 && blue > 300);
        v->setEdges(false);
        QVERIFY(v->currentFrame() != image);
        v->setEdges(true);
        w.showMinimized();
        QTRY_VERIFY(w.isMinimized());
        QTest::qWait(350);
        w.showNormal();
        QTRY_VERIFY(!w.isMinimized());
#ifdef Q_OS_MACOS
        // A restored background Cocoa window can still be fully occluded.
        // Use the same foreground request as ModelWindows::install.
        w.raise();
        w.activateWindow();
#endif
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        for (int i=0; i<10; ++i) {
            w.resize(820 + i*13, 600 + i*9);
            QTest::qWait(40);
            QVERIFY(v->pixelMap().valid());
            QVERIFY(!v->currentFrame().isNull());
        }
        qInfo() << "Restored and resized x10" << v->diagnostic();
        auto* panel = w.findChild<MeasurePanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        QVERIFY(panel && dock);
        dock->show();
        QTRY_VERIFY(panel->active());
        QCOMPARE(v->pickType(), TopAbs_VERTEX);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        moveTo(v, v->project({0.,30.,20.}).toPoint());
        QVERIFY(!v->hovered().valid()); // Removed by the asymmetric chamfer.
        const gp_Pnt notch(7.,30.,20.);
        moveTo(v, v->project(notch).toPoint());
        QVERIFY(matches(v->hovered(), notch));
        QTest::mouseClick(v, Qt::LeftButton, {}, v->project(notch).toPoint());
        QVERIFY(matches(panel->first(), notch));
        QVERIFY(panel->escape());
        v->setOrientation(Orientation::Iso);
        const gp_Pnt corner(40., 30., 20.); // The three visible sides meet here in +XYZ isometric.
        const auto screens = QApplication::screens();
        for (int i=0; i<=screens.size(); ++i) {
            auto* screen = screens[i % screens.size()];
            // At a fractional global scale, Qt's virtual desktop rectangles
            // may overlap. Select the destination before mapping its centre.
            qInfo() << "Move to" << i % screens.size() << screen->availableGeometry()
                    << "from" << screens.indexOf(w.screen()) << w.frameGeometry();
            w.setScreen(screen);
            w.move(screen->availableGeometry().center() - w.rect().center());
            QTRY_VERIFY(v->ready());
            QTRY_COMPARE(w.screen(),screen);
            QTest::qWait(250);
            qInfo() << "Screen" << (i % screens.size()) << v->diagnostic();
            auto map = v->pixelMap();
            QCOMPARE(QSize(map.pixelWidth, map.pixelHeight), backingSize(v->internalWinId()));
#ifdef Q_OS_WIN
            // The two edges of a fractional-DPI window can round independently.
            const auto dpr = v->devicePixelRatioF();
            QVERIFY(std::abs(map.pixelWidth - map.logicalWidth * dpr) <= 1.);
            QVERIFY(std::abs(map.pixelHeight - map.logicalHeight * dpr) <= 1.);
#endif
            v->clearSelection();
            double worst = 0;
            for (double factor : {1., .65, 1.6}) {
                v->fit();
                v->zoom(factor);
                const auto center = v->rect().center();
                for (const auto& frac : {QPointF(.5,.5), QPointF(.25,.25), QPointF(.75,.25),
                                         QPointF(.75,.75), QPointF(.25,.75)}) {
                    const QPoint target(qRound(v->width()*frac.x()),qRound(v->height()*frac.y()));
                    auto delta = target - v->project(corner).toPoint();
                    drag(v, center, center + delta, Qt::LeftButton, Qt::AltModifier | Qt::ShiftModifier);
                    auto projected = v->project(corner);
                    double err = QLineF(projected,target).length();
                    worst = std::max(worst,err);
                    QVERIFY2(err <= 2., qPrintable(QString("projection error %1 px").arg(err)));
                    moveTo(v, target);
                    QVERIFY(matches(v->hovered(),corner));
                    QTest::mouseClick(v, Qt::LeftButton, Qt::NoModifier, target);
                    QVERIFY(matches(panel->first(),corner));
                    QVERIFY(panel->first().shape.IsSame(v->hovered().shape));
                    QVERIFY(panel->escape());
                }
            }
            qInfo() << "15 project/hover/select checks, worst error (logical px)" << worst;
        }
        w.showMaximized();
        QTRY_VERIFY(w.isMaximized());
        QTest::qWait(350);
        v->fit();
        QTest::mouseClick(v,Qt::LeftButton,{},v->project(corner).toPoint());
        QVERIFY(matches(panel->first(),corner));
        qInfo() << "Maximized" << v->diagnostic();
        w.showNormal();
        QTest::qWait(350);
        v->fit();
        const auto center = v->rect().center();
        auto a = v->project(corner);
        QWheelEvent wheel(a, v->mapToGlobal(a), {}, {0,120}, {}, {}, Qt::NoScrollPhase, false);
        auto b = v->project(gp_Pnt(0,0,0));
        QApplication::sendEvent(v, &wheel);
        QVERIFY(QLineF(a,v->project(corner)).length() <= 2.);
        QVERIFY(QLineF(a,v->project(gp_Pnt(0,0,0))).length() > QLineF(a,b).length());
        for (auto button : {Qt::MiddleButton, Qt::LeftButton}) {
            auto old = v->camera().eye;
            drag(v,center,center + QPoint(94,52),button,
                 button == Qt::MiddleButton ? Qt::NoModifier : Qt::AltModifier);
            QVERIFY(old != v->camera().eye);
        }
        QCOMPARE(errors.count(),0);
        w.close();
    }
    void gizmoNavigation() {
        MainWindow w;
        w.resize(960,700);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->navigationLayout().valid);
        QSignalSpy picks(v,&Viewport::measurementPicked), selections(v,&Viewport::selectionChanged);
        QSignalSpy frames(v,&Viewport::frameDrawn);
        auto click = [&](int i) {
            const auto p = v->navigationLayout().node[i].toPoint();
            QTest::mouseClick(v,Qt::LeftButton,{},p);
            QVERIFY(atOrientation(v,axes[i]));
            QTRY_COMPARE(v->navigationLayout().aligned,i);
        };
        for (int from=0;from<7;++from) {
            for (int to=0;to<6;++to) {
                if (Orientation(from)==axes[to]) continue; // already front, click would flip
                frames.clear();
                v->setOrientation(Orientation(from));
                QTRY_VERIFY(!frames.isEmpty());
                click(to);
            }
        }
        for (int i=0;i<6;++i) {
            v->setOrientation(axes[i]);
            QTRY_COMPARE(v->navigationLayout().aligned,i);
            click(i^1);
            click(i);
        }
        v->setOrientation(Orientation::Top);
        QTRY_COMPARE(v->navigationLayout().aligned,2);
        auto middle=v->navigationLayout().center.toPoint();
        moveTo(v,middle);
        QCOMPARE(v->navigationHover(),2);
        QTest::mouseClick(v,Qt::LeftButton,{},middle);
        QTRY_COMPARE(v->navigationLayout().aligned,3);
        QCOMPARE(v->navigationHover(),3);
        auto bottom=v->captureFrame();
        moveTo(v,middle+QPoint(18,18));
        QCOMPARE(v->navigationHover(),-1);
        QCOMPARE(v->captureFrame(),bottom);
        saveFrame(bottom,"gizmo-bottom");
        // A subpixel outline used to disappear on the four sides at 1x.
        // Check the captured -Y rim and ensure the rear Y does not shine through.
        const auto scale=v->devicePixelRatioF();
        if (scale==1. || scale==2.) {
            const int x=bottom.width()-qRound(50*scale), y=qRound(50*scale);
            const int r=scale==1. ? 4 : 10;
            for (auto p : {QPoint(x+r,y),QPoint(x-r-1,y),QPoint(x,y+r),QPoint(x,y-r-1)}) {
                auto c=bottom.pixelColor(p);
                QVERIFY(c.green()>std::max(c.red(),c.blue())+25);
            }
            auto c=bottom.pixelColor(x,y);
            QVERIFY(c.red()>215 && c.green()>215 && c.blue()>215);
        }
        QTest::mouseClick(v,Qt::LeftButton,{},middle);
        QTest::mouseDClick(v,Qt::LeftButton,{},middle);
        QTest::mouseRelease(v,Qt::LeftButton,{},middle);
        QTRY_COMPARE(v->navigationLayout().aligned,3);
        QVERIFY(atOrientation(v,Orientation::Bottom));
        click(4);
        auto start = v->navigationLayout().center.toPoint();
        moveTo(v,start);
        QTest::qWait(50);
        QVERIFY(!v->hovered().valid());
        saveFrame(v->captureFrame(),"gizmo-front");
        QSignalSpy menus(v,&Viewport::selectionMenuRequested);
        QTest::mouseClick(v,Qt::LeftButton,Qt::ControlModifier,start);
        QTest::mouseClick(v,Qt::RightButton,{},start);
        QTest::mouseClick(v,Qt::LeftButton,{},start+QPoint(-20,20));
        QCOMPARE(menus.size(),0);
        QVERIFY(atOrientation(v,Orientation::Front));
        v->zoom(1.75);
        const auto center = v->rect().center();
        drag(v,center,center+QPoint(-33,20),Qt::RightButton,{});
        const gp_Pnt a(0.,0.,0.), b(10.,10.,10.);
        const auto beforeA = v->project(a), beforeB = v->project(b);
        QTest::mousePress(v,Qt::LeftButton,{},start);
        moveTo(v,start+QPoint(3,0),Qt::LeftButton);
        QVERIFY(atOrientation(v,Orientation::Front));
        moveTo(v,start+QPoint(4,0),Qt::LeftButton);
        QVERIFY(!atOrientation(v,Orientation::Front));
        moveTo(v,start+QPoint(-180,130),Qt::LeftButton);
        QVERIFY(v->gestureActive());
        QVERIFY(v->captureFrame().isNull());
        QTest::keyClick(v, Qt::Key_Escape);
        QTRY_VERIFY(!v->gestureActive());
        QTest::mouseRelease(v,Qt::LeftButton,{},start);
        QVERIFY(atOrientation(v,Orientation::Front));
        QVERIFY(QLineF(beforeA,v->project(a)).length() < 1.);
        QVERIFY(QLineF(beforeB,v->project(b)).length() < 1.);
        v->captureMeasurements(true);
        drag(v,start+QPoint(-20,20),start+QPoint(-20,170),Qt::LeftButton,{});
        QVERIFY(atOrientation(v,Orientation::Top));
        QTRY_COMPARE(v->navigationLayout().aligned,2);
        click(3);
        v->captureMeasurements(false);
        v->setClip(0,0.,false);
        click(0);
        QVERIFY(v->clipped());
        v->setClip();
        QCOMPARE(picks.size(),0);
        QCOMPARE(selections.size(),0);
        QSet<int> hidden;
        for (int i=0;i<v->document()->nodes.size();++i) hidden.insert(i);
        v->applyDisplay(hidden,{});
        v->setOrientation(Orientation::Left);
        QVERIFY(atOrientation(v,Orientation::Right));
        v->applyDisplay({},{});
        auto* action = w.findChild<QAction*>("interactiveAxes");
        QVERIFY(action);
        action->trigger();
        QTRY_VERIFY(!v->navigationLayout().valid);
        action->trigger();
        QTRY_VERIFY(v->navigationLayout().valid);
        v->setOrientation(Orientation::Iso);
        QTRY_COMPARE(v->navigationLayout().aligned,-1);
        saveFrame(v->captureFrame(),"gizmo-iso");
    }

    void orientationControls() {
        MainWindow w;
        w.resize(1340, 800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QVERIFY(atOrientation(v, Orientation::Iso));
        auto* bar = w.findChild<QToolBar*>();
        auto* menu = w.findChild<QMenu*>("orientationMenu");
        auto* popup = w.findChild<QToolButton*>("orientationPopup");
        QVERIFY(bar && menu && popup && popup->menu() == menu);
        QTRY_VERIFY(!popup->isVisible());
        saveFrame(bar->grab().toImage(), "orientation-wide");
        struct View {
            const char* action;
            Orientation direction;
            gp_Vec right, up;
        };
        const View views[] = {
            {"orientationFront",  Orientation::Front,  { 1, 0,  0}, {0, 1,  0}},
            {"orientationBack",   Orientation::Back,   {-1, 0,  0}, {0, 1,  0}},
            {"orientationLeft",   Orientation::Left,   { 0, 0,  1}, {0, 1,  0}},
            {"orientationRight",  Orientation::Right,  { 0, 0, -1}, {0, 1,  0}},
            {"orientationTop",    Orientation::Top,    { 1, 0,  0}, {0, 0, -1}},
            {"orientationBottom", Orientation::Bottom, { 1, 0,  0}, {0, 0,  1}},
            {"orientationIso",    Orientation::Iso,    { 1, 0, -1}, {0, 1,  0}},
        };
        QList<QImage> icons;
        for (int i = 0; i < int(std::size(views)); ++i) {
            const auto& view = views[i];
            const auto id = QString::fromLatin1(view.action);
            auto* action = w.findChild<QAction*>(id);
            auto* button = w.findChild<QToolButton*>(id + "Button");
            QVERIFY2(action && button && button->defaultAction() == action, view.action);
            QVERIFY(menu->actions().contains(action) && action->isIconVisibleInMenu());
            QVERIFY(!action->icon().isNull());
            QCOMPARE(action->shortcut(), QKeySequence(Qt::CTRL | Qt::Key(Qt::Key_1 + i)));
            const auto image = action->icon().pixmap(24, 24).toImage();
            QVERIFY2(!image.isNull() && !icons.contains(image), view.action);
            icons.append(image);
            QVERIFY2(button->isVisible() && button->isEnabled(), view.action);
            QTest::mouseClick(button, Qt::LeftButton);
            QVERIFY2(atOrientation(v, view.direction), view.action);
            QTRY_VERIFY(action->isChecked());
            // Check OCCT's projection, including handedness and Qt's downward screen Y.
            const gp_Pnt center(20., 15., 10.);
            const auto origin = v->project(center);
            const auto right = v->project(center.Translated(view.right)) - origin;
            const auto up = v->project(center.Translated(view.up)) - origin;
            QVERIFY2(right.x() > 1. && std::abs(right.y()) <= 1., view.action);
            QVERIFY2(up.y() < -1. && std::abs(up.x()) <= 1., view.action);
            const auto start = v->rect().center();
            drag(v, start, start + QPoint(58, 36), Qt::MiddleButton, {});
            QVERIFY2(!atOrientation(v, view.direction), view.action);
            QTRY_VERIFY(!action->isChecked());
        }
        w.resize(960, 700);
        saveFrame(bar->grab().toImage(), "orientation-medium");
        w.resize(670, 700);
        QTRY_VERIFY(popup->isVisible() && popup->isEnabled());
        QTRY_VERIFY(popup->parentWidget()->rect().contains(popup->geometry()));
        QTRY_VERIFY(popup->width() >= popup->sizeHint().width());
        QCOMPARE(popup->popupMode(), QToolButton::InstantPopup);
        saveFrame(bar->grab().toImage(), "orientation-narrow");
        for (const auto& view : views) {
            const auto id = QString::fromLatin1(view.action);
            auto* button = w.findChild<QToolButton*>(id + "Button");
            QVERIFY(button && !button->isVisible());
            auto* action = w.findChild<QAction*>(id);
            QVERIFY(action && popup->menu()->actions().contains(action) && action->isEnabled());
            action->trigger();
            QVERIFY2(atOrientation(v, view.direction), view.action);
            QTRY_VERIFY(action->isChecked());
        }
        w.resize(1340, 800);
        QTRY_VERIFY(!popup->isVisible());
        w.close();
    }
    void measureToolbar() {
        MainWindow w;
        w.resize(1350,750);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(w.viewport()->ready());
        auto* button = w.findChild<QToolButton*>("measureButton");
        auto* select = w.findChild<QToolButton*>("selectButton");
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* review = w.findChild<QToolButton*>("measureReview");
        QVERIFY(button && dock && panel && mode && review && select);
        QVERIFY(!w.findChild<QComboBox*>("pickMode"));
        QVERIFY(select->isVisible() && select->isChecked() && !button->isChecked());
        QCOMPARE(w.viewport()->pickType(), TopAbs_SHAPE);
        QVERIFY(button->isVisible() && !button->icon().isNull() && button->text().contains("测量"));
        auto* bar = w.findChild<QToolBar*>();
        QVERIFY(bar);
        QCOMPARE(bar->iconSize(), QSize(22,22));
        QCOMPARE(select->iconSize(), bar->iconSize());
        QCOMPARE(button->iconSize(), bar->iconSize());
        QCOMPARE(select->height(), button->height());
        const auto width = w.viewport()->width();
        QTest::mouseClick(button,Qt::LeftButton);
        QTRY_VERIFY(panel->active());
        QVERIFY(!select->isChecked() && button->isChecked());
        QCOMPARE(panel->mode(), MeasureMode::VertexDistance);
        QCOMPARE(w.viewport()->pickType(), TopAbs_VERTEX);
        QCOMPARE(w.dockWidgetArea(dock),Qt::TopDockWidgetArea);
        QTRY_COMPARE(w.viewport()->width(),width);
        QVERIFY(dock->height() < 120);
        QCOMPARE(mode->count(),7);
        QList<QImage> icons;
        for (int i = 0; i < mode->count(); ++i) {
            const auto id = mode->itemData(i).toInt();
            auto* choice = panel->findChild<QToolButton*>("measureMode" + QString::number(id));
            QVERIFY(choice && choice->isVisible() && !choice->toolTip().isEmpty());
            QCOMPARE(choice->iconSize(), QSize(20,20));
            const int extraHeight = button->height() - choice->height();
            QVERIFY(extraHeight > 0 && extraHeight <= 4);
            if (i == 0)
                qInfo() << "toolbar / mode button / measurement button heights"
                        << bar->height() << button->height() << choice->height();
            const auto image = choice->icon().pixmap(24,24).toImage();
            QVERIFY(!image.isNull() && !icons.contains(image));
            icons.append(image);
            QTest::mouseClick(choice,Qt::LeftButton);
            QCOMPARE(panel->mode(),MeasureMode(id));
            QVERIFY(choice->isChecked());
        }
        QVERIFY(review->menu());
        // Switching tools resizes the result label before Qt lays out its neighbour.
        auto* value = panel->findChild<QLabel*>("measureValue");
        auto* step = panel->findChild<QLabel*>("measureStep");
        QVERIFY(value && step);
        QTRY_VERIFY(value->geometry().right() < step->geometry().left());
        saveFrame(dock->grab().toImage(),"measure-wide");
        saveFrame(w.grab(bar->geometry().united(dock->geometry())).toImage(),"toolbars");
        for (int size : {960,670,1200}) {
            w.resize(size,650);
            QTest::qWait(80);
            QVERIFY(panel->isVisible() && button->isVisible());
            QVERIFY(panel->rect().contains(review->geometry()));
            QVERIFY(w.viewport()->height() > 400);
            saveFrame(dock->grab().toImage(),"measure-" + QString::number(size));
        }
        QTest::mouseClick(button,Qt::LeftButton);
        QTRY_VERIFY(!panel->active());
        QVERIFY(select->isChecked() && !button->isChecked());
        QCOMPARE(w.viewport()->pickType(), TopAbs_SHAPE);
        QTest::mouseClick(button,Qt::LeftButton);
        QTRY_VERIFY(panel->active());
        QCOMPARE(panel->mode(), MeasureMode::VertexDistance);
        QCOMPARE(w.viewport()->pickType(), TopAbs_VERTEX);
        QTest::mouseClick(select,Qt::LeftButton);
        QTRY_VERIFY(!panel->active());
        QVERIFY(select->isChecked() && !button->isChecked());
        QCOMPARE(w.viewport()->pickType(), TopAbs_SHAPE);
        QTest::mouseClick(select,Qt::LeftButton);
        QVERIFY(select->isChecked() && !panel->active());
        dock->toggleViewAction()->trigger();
        QTRY_VERIFY(panel->active());
        select->setChecked(true); // Direct macOS accessibility toggle.
        QTRY_VERIFY(!panel->active());
        QCOMPARE(w.viewport()->pickType(), TopAbs_SHAPE);
        button->setChecked(true);
        QTRY_VERIFY_WITH_TIMEOUT(panel->active() && !select->isChecked(), 1000);
        QCOMPARE(panel->mode(), MeasureMode::VertexDistance);
        QCOMPARE(w.viewport()->pickType(), TopAbs_VERTEX);
        button->setChecked(false);
        QTRY_VERIFY_WITH_TIMEOUT(!panel->active() && select->isChecked(), 1000);
        QCOMPARE(w.viewport()->pickType(), TopAbs_SHAPE);
        w.close();
    }

    void multipleFiles() {
        MainWindow w;
        w.resize(1200,800);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* view = w.viewport();
        QTRY_VERIFY(view->ready());
        const QDir files(RCV_FIXTURES);
        const auto plate = files.filePath("F01_mount.step");
        const auto invalid = files.filePath("F08_invalid.stp");
        const auto block = files.filePath("F03_inch.step");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto mesh = temp.filePath("模型 副本.GLB");
        QVERIFY(QFile::copy(files.filePath("F07_box.glb"),mesh));
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(plate), QUrl("https://invalid.example/model.step")});
        QDragEnterEvent remote(QPointF(42,42),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(view,&remote);
        QVERIFY(!remote.isAccepted());
        mime.setUrls({QUrl::fromLocalFile(plate),QUrl::fromLocalFile(invalid),
                      QUrl::fromLocalFile(block),QUrl::fromLocalFile(mesh)});
        QDragEnterEvent enter(QPointF(42,42),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(view,&enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPoint(42,42),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(view,&drop);
        QVERIFY(drop.isAccepted());
        QTRY_VERIFY(view->document()->generation && !w.loading());
        QCOMPARE(view->document()->fileName, QFileInfo(plate).fileName());
        const auto lookup = [](const QString& path) -> MainWindow* {
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* model = qobject_cast<MainWindow*>(widget);
                if (model && model->isVisible() && model->viewport()->document()
                    && model->viewport()->document()->fileName == QFileInfo(path).fileName()) return model;
            }
            return nullptr;
        };
        QPointer<MainWindow> second = lookup(block), third = lookup(mesh);
        QVERIFY(second && third && second != third && !lookup(invalid));
        QTRY_VERIFY(second->viewport()->ready() && third->viewport()->ready());
        QVERIFY(!third->viewport()->captureFrame().isNull());
        QVERIFY(view->document()->generation < second->viewport()->document()->generation);
        QVERIFY(second->viewport()->document()->generation < third->viewport()->document()->generation);
        QCOMPARE(w.findChild<QPushButton*>("openErrors")->text(),QString("1 份未打开"));
        QVERIFY(std::abs(second->viewport()->document()->bounds.span(0)-50.8) < .001);
        view->setOrientation(Orientation::Front);
        second->viewport()->setOrientation(Orientation::Back);
        QVERIFY(atOrientation(view,Orientation::Front));
        QVERIFY(atOrientation(second->viewport(),Orientation::Back));
        auto* menu = w.findChild<QMenu*>("modelWindows");
        QVERIFY(menu);
        // An empty menu will never receive aboutToShow on macOS.
        QCOMPARE(menu->actions().size(),3);
        QCOMPARE(menu->actions().at(0)->text(),QFileInfo(plate).fileName());
        QCOMPARE(menu->actions().at(1)->text(),QFileInfo(block).fileName());
        QCOMPARE(menu->actions().at(2)->text(),QFileInfo(mesh).fileName());
        emit menu->aboutToShow();
        QVERIFY(menu->actions().at(0)->isChecked());
        // Exporting one file over any other currently open source is refused.
        QFile source(mesh);
        QVERIFY(source.open(QIODevice::ReadOnly));
        const auto original = source.readAll();
        source.close();
        onDialog<QMessageBox>(w, [](QMessageBox* warning){
            const auto text = warning->text();
            warning->reject();
            QVERIFY(text.contains("源模型"));
        });
        driveSave(w,w.findChild<QAction*>("exportGlb"),mesh,true);
        QVERIFY(source.open(QIODevice::ReadOnly));
        QCOMPARE(source.readAll(),original);
        source.close();

        // Opening another model must keep even a pinned session untouched.
        w.raise();
        w.activateWindow();
        w.findChild<QDockWidget*>("measureDock")->toggleViewAction()->trigger();
        auto* panel = w.findChild<MeasurePanel*>();
        QTRY_VERIFY(panel && panel->active());
        QTest::qWait(100);
        auto* mode = w.findChild<QComboBox*>("measureMode");
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        auto* centers = w.findChild<QComboBox*>("measureSnap");
        centers->setCurrentIndex(centers->findData(int(SnapKind::CircleCenter)));
        // The toolbar changes the native drawable height. Pick around both
        // rims immediately after the resize, without a second fit/orientation.
        const auto frame = view->captureFrame();
        QVERIFY(!frame.isNull());
        for (const auto& offset : {QPointF(0.,3.25),QPointF(0.,-3.25),
                                   QPointF(-3.25,0.),QPointF(3.25,0.)}) {
            for (double x : {100.,20.}) {
                const auto pt = view->project({x+offset.x(),30.+offset.y(),8.}).toPoint();
                auto [px,py] = view->pixelMap().toPixel(pt.x(),pt.y());
                bool onRim = false;
                for (int dy = -2; dy <= 2; ++dy)
                    for (int dx = -2; dx <= 2; ++dx)
                        if (qGray(frame.pixel(px+dx,py+dy)) < 150) onRim = true;
                QVERIFY(onRim);
                qInfo() << "native rim" << view->mapTo(&w,pt) << "viewport" << view->size();
                QTest::mouseClick(view->windowHandle(),Qt::LeftButton,{},pt);
                QVERIFY(panel->first().node >= 0);
                QCOMPARE(panel->second().node >= 0, x == 20.);
            }
            QVERIFY2(panel->result().ok(),qPrintable(QString("circle pick at offset %1,%2")
                                                      .arg(offset.x()).arg(offset.y())));
        }
        QVERIFY(panel->result().ok());
        w.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel->pins().size(),1);
        const auto wedge = files.filePath("F04_wedge.step");
        w.openFile(wedge);
        QTRY_VERIFY(!w.loading());
        QPointer<MainWindow> fourth = lookup(wedge);
        QVERIFY(fourth && fourth != &w);
        QTRY_VERIFY(fourth->viewport()->ready());
        QCOMPARE(panel->pins().size(),1);
        QCOMPARE(view->document()->fileName,QFileInfo(plate).fileName());
        QVERIFY(fourth->findChild<MeasurePanel*>()->pins().isEmpty());
        QVERIFY(fourth->close());
        QTRY_VERIFY(fourth.isNull());
        w.findChild<QPushButton*>("measureClearPins")->click();
        QVERIFY(w.close());
        QVERIFY(!view->ready() && second->viewport()->ready() && third->viewport()->ready());
        QCOMPARE(second->findChild<QMenu*>("modelWindows")->actions().size(),2);
        const auto before = second->viewport()->document();
        second->findChild<QAction*>("reloadModel")->trigger();
        QTRY_VERIFY(!second->loading() && second->viewport()->document() != before);
        QVERIFY(third->viewport()->ready());
        QVERIFY(second->close() && third->close());
        QTRY_VERIFY(second.isNull() && third.isNull());
        QTRY_COMPARE(Viewport::liveContexts(),0);
    }

    void stagedDisplay() {
        MainWindow w;
        w.resize(900,680);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto old = v->document();
        const auto drivers = Viewport::liveDrivers();
        v->setOrientation(Orientation::Back);
        auto bad = std::make_shared<Document>();
        bad->guardedDisplay = true;
        QVERIFY(!v->setDocument(bad));
        QCOMPARE(v->document(),old);
        QVERIFY(atOrientation(v,Orientation::Back));
        QVERIFY(!v->captureFrame().isNull());
        auto good = std::make_shared<Document>(*old);
        good->guardedDisplay = true;
        good->generation++;
        QVERIFY(v->setDocument(good));
        QTest::qWait(100);
        QCOMPARE(v->document()->generation,good->generation);
        QVERIFY(atOrientation(v,Orientation::Iso));
        QVERIFY(!v->captureFrame().isNull());
        QCOMPARE(Viewport::liveDrivers(),drivers);
        for (int i=0;i<8;++i) {
            auto candidate=std::make_shared<Document>(*good);
            candidate->generation+=i+1;
            QSignalSpy frames(v,&Viewport::frameDrawn);
            QVERIFY(v->setDocument(candidate));
            QTRY_VERIFY(frames.size()>0);
            QCOMPARE(v->document()->generation,candidate->generation);
            QCOMPARE(Viewport::liveDrivers(),drivers);
        }
    }

    void progressiveAssembly() {
        // Exercise both schemas independently. Never carry an outline index
        // over to the XDE tree, even when the displayed names coincide.
        auto nodes = std::make_shared<PreviewTree>();
        for (int parent : {-1,0,0,2,2}) {
            auto& row = nodes->nodes.emplaceBack();
            row.parent = parent;
            row.name = QStringLiteral("Row %1").arg(nodes->nodes.size());
        }
        nodes->nodes[1].definition = 0;
        nodes->nodes[3].definition = nodes->nodes[4].definition = 1;
        auto frame = std::make_shared<StepPreview>();
        frame->tree = nodes;
        frame->stage = StepPreview::Stage::Outline;
        frame->meshes = {std::make_shared<PreviewMesh>(),std::make_shared<PreviewMesh>()};
        frame->ready = 2;
        AssemblyPanel panel;
        panel.resize(360,480);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        auto* view = panel.findChild<QTreeView*>("assemblyTree");
        auto* model = view->model();
        const auto branch = [&]{ return model->index(1,0,model->index(0,0)); };
        QSignalSpy requests(&panel,&AssemblyPanel::prioritize);
        panel.setPreview(frame);
        view->expand(branch());
        QVERIFY(view->isExpanded(branch()) && model->rowCount(branch()) == 2);
        QVERIFY(!model->setData(branch(), Qt::Unchecked, Qt::CheckStateRole));
        QVERIFY(requests.isEmpty());

        auto pending = std::make_shared<StepPreview>(*frame);
        pending->tree = std::make_shared<PreviewTree>(*nodes);
        pending->stage = StepPreview::Stage::Mesh;
        pending->meshes[1].reset();
        pending->ready = 1;
        panel.setPreview(pending);
        QVERIFY(branch().data().toString().contains("待准备"));
        view->expand(branch());
        QCOMPARE(requests.size(),1);
        QCOMPARE(requests.first().first().toInt(),2);
        const auto item = model->index(0,0,branch());
        QTRY_VERIFY(!view->visualRect(item).isEmpty());
        QTest::mouseClick(view->viewport(),Qt::LeftButton,{},view->visualRect(item).center());
        QCOMPARE(requests.size(),2);
        QCOMPARE(requests.last().first().toInt(),3);
        QVERIFY(model->setData(item,Qt::Unchecked,Qt::CheckStateRole));
        auto ready = std::make_shared<StepPreview>(*pending);
        ready->meshes[1] = frame->meshes[1];
        ready->ready = 2;
        ready->finalized = true;
        panel.setPreview(ready);
        QVERIFY(view->isExpanded(branch()) && branch().data().toString().contains("已显示"));
        QCOMPARE(panel.hidden(),QSet<int>{3});
        view->collapse(branch());
        view->expand(branch());
        QCOMPARE(requests.size(),2);
    }

    void progressiveStep() {
        const auto oldMode = qgetenv("EASYVIEWER_STEP_PREVIEW");
        qputenv("EASYVIEWER_STEP_PREVIEW", "on");
        const auto restore = qScopeGuard([&]{
            if (oldMode.isNull()) qunsetenv("EASYVIEWER_STEP_PREVIEW");
            else qputenv("EASYVIEWER_STEP_PREVIEW", oldMode);
        });
        for (int outcome = 0; outcome < 3; ++outcome) {
            // Pause at the worker's post-import budget check. The GUI is
            // free to consume the real cumulative snapshots on its timer.
            QSemaphore release;
            int calls = 0;
            constexpr quint64 MiB = 1024 * 1024;
            MainWindow w({}, [&]{
                if (QThread::currentThread() != qApp->thread() && ++calls == 2) {
                    release.tryAcquire(1, 15000);
                    if (outcome == 2) return MemorySample{8192*MiB, 260*MiB, 400*MiB};
                }
                return MemorySample{8192*MiB, 4096*MiB, 400*MiB};
            });
            const auto unblock = qScopeGuard([&]{ release.release(); });
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            auto* v = w.viewport();
            QTRY_VERIFY(v->ready());
            const auto original = v->document();
            const auto title = w.windowTitle();
            auto* formal = w.findChild<AssemblyPanel*>();
            QSignalSpy opened(&w, &MainWindow::opened), failed(&w, &MainWindow::openFailed);
            QSignalSpy frames(&w, &MainWindow::previewDrawn);
            w.openFile(QDir(RCV_FIXTURES).filePath("F02_platform.stp"));
            QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(w.loading() && v->previewing() && v->document() == original);
            QVERIFY(opened.isEmpty());
            auto* measurement = w.findChild<QDockWidget*>("measureDock");
            auto* clip = w.findChild<QDockWidget*>("clipDock");
            QVERIFY(!measurement->toggleViewAction()->isEnabled() && !clip->toggleViewAction()->isEnabled());
            QVERIFY(!w.findChild<QToolButton*>("selectButton")->isEnabled());
            QVERIFY(!w.findChild<QAction*>("exportGlb")->isEnabled());
            QVERIFY(!w.findChild<QAction*>("exportPng")->isEnabled());
            QTest::keyClick(v, Qt::Key_M);
            QVERIFY(!measurement->isVisible());
            auto* provisional = w.findChild<AssemblyPanel*>("previewAssembly");
            QVERIFY(provisional && provisional->isVisible() && !formal->isVisible());
            auto* tree = provisional->findChild<QTreeView*>("assemblyTree");
            auto* model = tree->model();
            QVector<QModelIndex> leaves;
            const auto visit = [&](auto&& self, const QModelIndex& parent) -> void {
                if (!model->rowCount(parent)) leaves.append(parent);
                for (int i = 0; i < model->rowCount(parent); ++i)
                    self(self, model->index(i,0,parent));
            };
            visit(visit, {});
            QCOMPARE(leaves.size(), 3);
            tree->expandAll();
            QVERIFY(model->setData(leaves.at(0), Qt::Unchecked, Qt::CheckStateRole));
            const auto before = provisional->hidden();
            QVERIFY(!before.isEmpty());
            tree->setCurrentIndex(leaves.at(1));
            provisional->isolate();
            const auto isolated = provisional->hidden();
            QVERIFY(isolated.size() > before.size());
            v->setOrientation(Orientation::Front);
            if (outcome == 1) w.cancelLoad();
            release.release();
            QTRY_VERIFY(!w.loading());
            QVERIFY(!v->previewing() && !provisional->isVisible());
            QVERIFY(measurement->toggleViewAction()->isEnabled());
            QVERIFY(w.findChild<QToolButton*>("selectButton")->isEnabled());
            QCOMPARE(failed.size(), outcome == 2 ? 1 : 0);
            if (outcome == 0) {
                QCOMPARE(opened.size(), 1);
                QVERIFY(w.previewNs() > 0 && w.shadedPreviewNs() >= w.previewNs());
                QVERIFY(atOrientation(v, Orientation::Front));
                QCOMPARE(formal->hidden(), isolated);
                formal->restoreIsolation();
                QCOMPARE(formal->hidden(), before);
                for (int row : before) QVERIFY(!v->isDisplayed(row));
                QVERIFY(v->selectedNodes().isEmpty());
            } else {
                QVERIFY(opened.isEmpty() && v->document() == original);
                QCOMPARE(w.windowTitle(), title);
                QVERIFY(formal->hidden().isEmpty());
            }
        }
    }

    void progressiveSecondWindow() {
        const auto oldMode = qgetenv("EASYVIEWER_STEP_PREVIEW");
        qputenv("EASYVIEWER_STEP_PREVIEW", "on");
        const auto restore = qScopeGuard([&]{
            if (oldMode.isNull()) qunsetenv("EASYVIEWER_STEP_PREVIEW");
            else qputenv("EASYVIEWER_STEP_PREVIEW", oldMode);
        });
        QSemaphore release;
        int calls = 0;
        MainWindow w({}, [&]{
            if (QThread::currentThread() != qApp->thread() && ++calls > 2 && calls % 2 == 0)
                release.tryAcquire(1, 15000);
            return MemorySample{8ull << 30, 4ull << 30, 400ull << 20};
        });
        const auto unblock = qScopeGuard([&]{ release.release(); });
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(w.viewport()->ready());
        const QDir files(RCV_FIXTURES);
        w.openFile(files.filePath("F03_inch.step"));
        QTRY_VERIFY(!w.loading() && w.viewport()->document()->generation);
        const auto previous = w.viewport()->document();
        const auto other = [&]() -> MainWindow* {
            for (auto* widget : QApplication::topLevelWidgets()) {
                auto* model = qobject_cast<MainWindow*>(widget);
                if (model && model != &w && model->isVisible() && model->viewport()->previewing())
                    return model;
            }
            return nullptr;
        };
        for (bool closeDuringPreview : {true, false}) {
            w.openFile(files.filePath("F02_platform.stp"));
            QTRY_VERIFY(other());
            QPointer<MainWindow> target = other();
            QVERIFY(w.viewport()->document() == previous && !w.viewport()->previewing());
            QVERIFY(w.findChild<QDockWidget*>("measureDock")->toggleViewAction()->isEnabled());
            w.viewport()->setOrientation(Orientation::Right);
            if (closeDuringPreview) target->close();
            release.release();
            QTRY_VERIFY(!w.loading());
            QVERIFY(w.viewport()->document() == previous && atOrientation(w.viewport(),Orientation::Right));
            if (!closeDuringPreview) {
                QVERIFY(target && !target->viewport()->previewing());
                QCOMPARE(target->viewport()->document()->fileName, QString("F02_platform.stp"));
                target->close();
            }
            QTRY_VERIFY(!target);
        }
    }

#if defined(Q_OS_WIN) && defined(RCV_ENABLE_XT)
    void xtCacheBeforeSourceBudget() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("受保护 三角片.X_T");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        auto bytes = xtSample();
        bytes.resize(guardedXtBytes, ' ');
        QCOMPARE(file.write(bytes), guardedXtBytes);
        file.close();

        const auto cache = std::make_shared<StepCache>(dir.filePath("cache"));
        constexpr quint64 M = 1ull << 20;
        // Only 88 MiB after the reserve. The cold estimate exceeds the
        // process ceiling, so a miss should fail without waiting for recovery.
        const MemorySample tight{512*M,344*M,64*M};
        QVERIFY(importEstimate("x_t", file.size()) > memoryRoom(tight));
        const auto seeded = SessionImporter(1,cache)(path,1).document;
        QVERIFY(seeded && seeded->stepTimings.cacheBytes > 0);
        std::atomic<bool> denyDisplay = false;
        auto* const gui = QThread::currentThread();
        auto memory = [&] {
            if (denyDisplay && QThread::currentThread() == gui)
                return MemorySample{512*M,260*M,64*M};
            return tight;
        };
        MainWindow w({},memory,cache);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(w.viewport()->ready());
        QSignalSpy opened(&w,&MainWindow::opened);
        QSignalSpy failed(&w,&MainWindow::openFailed);
        w.replaceFile(path);
        QTRY_VERIFY(!w.loading());
        QCOMPARE(opened.size(),1);
        const auto hit = w.viewport()->document();
        QVERIFY(hit->stepTimings.diskHit && !hit->stepTimings.sourceEstimate && hit->canMeasure());
        w.replaceFile(path);
        QTRY_COMPARE(opened.size(),2);
        const auto reused = w.viewport()->document();
        QVERIFY(reused->stepTimings.reused && !reused->stepTimings.sourceEstimate);
        QVERIFY(reused->generation != hit->generation);
        denyDisplay = true;
        w.replaceFile(path);
        QTRY_COMPARE(failed.size(),1);
        QVERIFY(failed.last().first().toString().contains("显示"));
        QCOMPARE(w.viewport()->document(),reused);
        denyDisplay = false;
        QVERIFY(cache->clear());
        w.replaceFile(path);
        QTRY_COMPARE(failed.size(),2);
        QVERIFY(failed.last().first().toString().contains("读取 X_T"));
        QCOMPARE(w.viewport()->document(),reused);
        QVERIFY(cache->entries().isEmpty());
    }
#endif

    void memoryGuard() {
        // Tighten the system budget once before parsing, then once between
        // parsing and presentation. Only the middle input should be skipped.
        const QDir files(RCV_FIXTURES);
        constexpr quint64 MiB = 1024 * 1024;
        const auto normal = MemorySample{8192*MiB, 4096*MiB, 400*MiB};
        const auto exhausted = MemorySample{8192*MiB, 260*MiB, 400*MiB};
        std::atomic<int> samples = 0, loads = 0;
        MainWindow w([&](const QString& path, quint64 id, const auto& stop, const auto& progress) {
            ++loads;
            return importModel(path,id,stop,progress);
        }, [&]{
            const auto n = ++samples;
            return n == 3 || n == 7 ? exhausted : normal;
        });
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(w.viewport()->ready());
        const auto a = files.filePath("F01_mount.step");
        const auto b = files.filePath("F02_platform.stp");
        const auto c = files.filePath("F03_inch.step");
        QSignalSpy failed(&w,&MainWindow::openFailed);
        w.openFiles({a,b});
        w.openFile(c); // An additional event while the first import is pending.
        QTRY_VERIFY(!w.loading());
        QCOMPARE(loads.load(),2);
        QCOMPARE(samples.load(),5);
        QCOMPARE(failed.size(),1);
        QVERIFY(failed.first().first().toString().contains("内存不足"));
        QVERIFY(failed.first().first().toString().contains(QFileInfo(b).fileName()));
        const auto first = w.viewport()->document();
        QCOMPARE(first->fileName,QFileInfo(a).fileName());
        QPointer<MainWindow> other;
        for (auto* widget : QApplication::topLevelWidgets()) {
            auto* model = qobject_cast<MainWindow*>(widget);
            if (model && model->isVisible() && model != &w) other = model;
        }
        QVERIFY(other);
        QCOMPARE(other->viewport()->document()->fileName,QFileInfo(c).fileName());
        w.replaceFile(b);
        QTRY_COMPARE(failed.size(),2);
        QCOMPARE(loads.load(),3);
        QVERIFY(failed.last().first().toString().contains("显示"));
        QCOMPARE(w.viewport()->document(),first);
        other->close();
        QTRY_VERIFY(other.isNull());
        w.close();
    }

    void transactions() {
        MainWindow w;
        QVERIFY(w.windowTitle().endsWith(" — EasyViewer"));
        w.resize(1100,720);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w,&MainWindow::opened);
        QSignalSpy errors(&w,&MainWindow::openFailed);
        const QDir fixtures(RCV_FIXTURES);
        auto* info = w.findChild<QLabel*>("modelInfo");
        QVERIFY(info);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto plate = fixtures.filePath("F01_mount.step");
        const auto block = fixtures.filePath("F03_inch.step");
        const auto bad = fixtures.filePath("F08_invalid.stp");
        const auto copy = temp.filePath("中文 测试板.STEP");
        QVERIFY(QFile::copy(plate,copy));
        const auto empty = temp.filePath("empty.step");
        QFile file(empty);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(copy)});
        QDragEnterEvent enter(QPointF(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(&w,&enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(QPoint(50,50),Qt::CopyAction,&mime,Qt::LeftButton,{});
        QApplication::sendEvent(&w,&drop);
        QVERIFY(drop.isAccepted());
        QTRY_COMPARE(opened.size(),1);
        QCOMPARE(v->document()->fileName,QFileInfo(copy).fileName());
        QCOMPARE(w.windowTitle(), QFileInfo(copy).fileName() + " — EasyViewer");
        QFile original(plate), duplicate(copy);
        QVERIFY(original.open(QIODevice::ReadOnly) && duplicate.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), duplicate.readAll());
        w.replaceFile(plate);
        QTRY_COMPARE(opened.size(),2);
        QVERIFY(v->document()->fileName == QFileInfo(plate).fileName());
        qInfo() << "F01" << info->text();
        saveFrame(v->currentFrame(),"F01");
        w.openFile(bad);
        QTRY_COMPARE(errors.size(),1);
        QCOMPARE(opened.size(),2);
        QCOMPARE(v->document()->fileName,QFileInfo(plate).fileName());
        w.openFile(empty);
        QTRY_COMPARE(errors.size(),2);
        QCOMPARE(v->document()->fileName,QFileInfo(plate).fileName());

        w.replaceFile(block);
        QTRY_COMPARE(opened.size(),3);
        auto current = v->document();
        QCOMPARE(current->fileName,QFileInfo(block).fileName());
        QVERIFY(info->text().contains("50.80 × 25.40 × 12.70 mm"));
        qInfo() << "F03" << info->text();
        saveFrame(v->currentFrame(),"F03");
        v->setOrientation(Orientation::Front);
        v->zoom(.8);
        auto pos = v->project(gp_Pnt(0.,0.,0.));
        QTest::mouseClick(v,Qt::LeftButton,{},v->rect().center());
        auto selected = v->selected();
        QVERIFY(selected.valid());
        const auto title = w.windowTitle();
        const auto frame = v->currentFrame();
        w.openFile(bad);
        QTRY_COMPARE(errors.size(),3);
        QVERIFY(w.statusBar()->currentMessage().contains("已保留"));
        QCOMPARE(w.windowTitle(),title);
        QCOMPARE(v->document().get(),current.get());
        QCOMPARE(v->project(gp_Pnt(0.,0.,0.)),pos);
        QVERIFY(v->selected().shape.IsSame(selected.shape));
        QCOMPARE(v->currentFrame(),frame);
        qInfo() << "F08 rejected, document, camera, selection and rendered frame unchanged";
        w.openFile(temp.filePath("other.unknown"));
        QTRY_COMPARE(errors.size(),4);
        QCOMPARE(v->document().get(),current.get());
        drag(v, v->rect().center(),v->rect().center()+QPoint(20,50), Qt::MiddleButton,{});
        QVERIFY(v->project(gp_Pnt(0.,0.,0.)) != pos);
        w.close();
    }

    void slowOpen() {
        // A real F09 import finishes before we release its result. Emulate a
        // reader that cannot observe a cancellation during its last operation.
        const QDir fixtures(RCV_FIXTURES);
        const auto array = fixtures.filePath("F09_array.step");
        QSemaphore entered, release;
        std::atomic<int> completed = 0;
        MainWindow w([&](const QString& path, quint64 generation, const auto&, const auto& report){
            auto result = importStep(path,generation,{},report);
            if (path == array && result.document) {
                entered.release();
                release.tryAcquire(1,5000);
                ++completed;
            }
            return result;
        });
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        w.openFile(fixtures.filePath("F03_inch.step"));
        QTRY_VERIFY(!w.loading() && v->document()->fileName == "F03_inch.step");
        const auto original = v->document();
        QSignalSpy opened(&w,&MainWindow::opened);
        QSignalSpy errors(&w,&MainWindow::openFailed);
        w.openFiles({array, fixtures.filePath("F01_mount.step")});
        QTRY_COMPARE(entered.available(),1);
        auto* cancel = w.findChild<QPushButton*>("cancelLoad");
        QVERIFY(cancel && cancel->isVisible());
        // Exercise the existing document while the next one is held in the reader.
        const auto eye = v->camera().eye;
        drag(v, v->rect().center(), v->rect().center()+QPoint(20,50), Qt::MiddleButton,{});
        QVERIFY(v->camera().eye != eye);
        QTest::mouseClick(v,Qt::LeftButton,{},v->rect().center());
        QVERIFY(v->selected().valid());
        auto* measure = w.findChild<QToolButton*>("measureButton");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* modes = w.findChild<QComboBox*>("measureMode");
        QVERIFY(measure && panel && modes);
        QTest::mouseClick(measure,Qt::LeftButton);
        QTRY_VERIFY(panel->active());
        modes->setCurrentIndex(modes->findData(int(MeasureMode::Bounds)));
        QVERIFY(panel->result().ok() && w.loading() && v->document() == original);
        QTest::mouseClick(measure,Qt::LeftButton);
        QTest::mouseClick(cancel,Qt::LeftButton);
        release.release();
        QTRY_VERIFY(!w.loading());
        QCOMPARE(opened.size(),0);
        QCOMPARE(v->document().get(),original.get());
        w.replaceFile(array);
        QTRY_COMPARE(entered.available(),2);
        w.replaceFile(fixtures.filePath("F01_mount.step"));
        w.replaceFile(fixtures.filePath("F03_inch.step"));
        release.release();
        QTRY_COMPARE(opened.size(),1);
        QCOMPARE(v->document()->fileName,QString("F03_inch.step"));
        w.replaceFile(array);
        QTRY_COMPARE(entered.available(),3);
        std::jthread reader([&]{ QThread::msleep(50); release.release(); });
        w.close();
        QCoreApplication::processEvents();
        QCOMPARE(completed.load(),3);
        QVERIFY(!v->ready());
        QCOMPARE(opened.size(),1);
        QCOMPARE(errors.size(),0);
        qInfo("F09 slow result discarded on cancel / supersession / close");
    }
    void assembly() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        const QDir fixtures(RCV_FIXTURES);
        auto* panel = w.findChild<AssemblyPanel*>();
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        auto* search = w.findChild<QLineEdit*>("assemblySearch");
        QVERIFY(panel && tree && search);
        QSignalSpy opened(&w,&MainWindow::opened);
        w.openFile(fixtures.filePath("F02_platform.stp"));
        QTRY_COMPARE(opened.size(),1);
        QTest::qWait(100);
        QVERIFY(panel->isVisible());
        v->fit();
        saveFrame(v->currentFrame(),"F02");
        v->setOrientation(Orientation::Front);
        auto first = v->project({100.,25.,28.}).toPoint();
        auto second = v->project({100.,70.,28.}).toPoint();
        QTest::mouseClick(v,Qt::LeftButton,{},first);
        auto a = v->selected().node;
        QVERIFY(a>=0);
        QCOMPARE(panel->selectedLeaves(),QSet<int>{a});
        QCOMPARE(tree->currentIndex().data(Qt::UserRole).toInt(),a);
        auto rowA = tree->currentIndex();
        QVERIFY(tree->isExpanded(rowA.parent()));
        QTest::mouseClick(v,Qt::LeftButton,{},second);
        auto b = v->selected().node;
        QVERIFY(b>=0 && b!=a);
        QCOMPARE(panel->selectedLeaves(),QSet<int>{b});
        QCOMPARE(tree->currentIndex().data(Qt::UserRole).toInt(),b);
        QCOMPARE(v->document()->nodes[a].definitionId,v->document()->nodes[b].definitionId);
        qInfo() << "F02 world points selected distinct nodes" << a << b;
        panel->toggleTransparent();
        QVERIFY(std::abs(v->transparency(b)-.65)<1e-6);
        QCOMPARE(v->transparency(a),0.);
        QTest::mouseClick(v,Qt::LeftButton,{},first);
        saveFrame(v->currentFrame(),"F02-front");
        search->setText("#" + QString::number(b+1));
        QCOMPARE(v->selectedNodes(),QSet<int>{a});
        QVERIFY(v->isDisplayed(a));
        search->clear();
        QTest::mouseClick(v,Qt::LeftButton,{},second);
        QCOMPARE(v->selected().node,b);
        panel->toggleTransparent();
        QCOMPARE(v->transparency(b),0.);
        auto rowB = tree->currentIndex();
        QVERIFY(rowB.parent().isValid());
        QVERIFY(tree->model()->setData(rowB, Qt::Unchecked,Qt::CheckStateRole));
        QVERIFY(!v->isDisplayed(b) && v->isDisplayed(a));
        QCOMPARE(rowB.parent().data(Qt::CheckStateRole).toInt(),int(Qt::PartiallyChecked));
        QVERIFY(v->selectedNodes().empty());
        QTest::mouseClick(v,Qt::LeftButton,{},second);
        QVERIFY(v->selected().node != b);
        tree->setCurrentIndex(rowA);
        QCOMPARE(v->selectedNodes(),QSet<int>{a});
        panel->isolate();
        QVERIFY(v->isDisplayed(a) && !v->isDisplayed(b));
        QCOMPARE(panel->hidden().size(),2);
        panel->restoreIsolation();
        QCOMPARE(panel->hidden(),QSet<int>{b});
        QVERIFY(!v->isDisplayed(b));
        panel->showAll();
        QVERIFY(v->isDisplayed(b));
        panel->focusSelected();
        QVERIFY(QLineF(v->project({100.,25.,28.}),v->rect().center()).length()<3.);
        panel->hideSelected();
        QVERIFY(!v->isDisplayed(a));
        QElapsedTimer clock;
        clock.start();
        w.replaceFile(fixtures.filePath("F09_array.step"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(),2,30000);
        QTest::qWait(100);
        qInfo() << "F09 UI ready incl. 100 ms wait" << clock.elapsed() << "ms";
        QVERIFY(panel->selectedLeaves().isEmpty() && panel->hidden().isEmpty() && panel->transparent().isEmpty());
        int shown = 0;
        for (int i=0; i<v->document()->nodes.size(); ++i) shown += v->isDisplayed(i);
        QCOMPARE(shown,400);
        v->setOrientation(Orientation::Front);
        const gp_Pnt corner{2530.,1360.,8.};
        if (v->navigationLayout().contains(v->project(corner))) {
            const auto center = v->rect().center();
            drag(v,center,center + QPoint(-135,115),Qt::RightButton,{});
        }
        const auto point = v->project(corner).toPoint();
        QVERIFY(v->rect().contains(point) && !v->navigationLayout().contains(point));
        QTest::mouseClick(v,Qt::LeftButton,{},point);
        QVERIFY(v->selected().valid());
        QCOMPARE(panel->selectedLeaves().size(),1);
        saveFrame(v->currentFrame(),"F09");
        w.close();
    }
    void selectionMenu() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* menu = w.findChild<QMenu*>("selectionMenu");
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(menu && assembly && tree && dock && mode);
        auto* hide = menu->findChild<QAction*>("hideSelection");
        auto* transparent = menu->findChild<QAction*>("toggleSelectionTransparency");
        QVERIFY(hide && transparent && menu->actions().size() == 2);
        QCOMPARE(hide->text(), QString("隐藏"));
        QSignalSpy opened(&w, &MainWindow::opened);
        QSignalSpy shown(menu, &QMenu::aboutToShow);
        w.openFile(QDir(RCV_FIXTURES).filePath("F02_platform.stp"));
        QTRY_COMPARE(opened.size(), 1);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        const gp_Pnt low(100.,25.,28.), high(100.,70.,28.);
        const auto at = [v](const gp_Pnt& p){ return v->project(p).toPoint(); };
        const auto click = [&](const gp_Pnt& p, Qt::KeyboardModifiers mods = {}){
            QTest::mouseClick(v, Qt::LeftButton, mods, at(p));
        };
        const auto choose = [&](QAction* item, const QString& label) {
            QTest::mouseClick(v, Qt::RightButton, {}, at(low));
            QTRY_VERIFY(menu->isVisible());
            QCOMPARE(item->text(), label);
            QTest::mouseClick(menu, Qt::LeftButton, {}, menu->actionGeometry(item).center());
            QTRY_VERIFY(!menu->isVisible());
        };
        QTest::mouseClick(v, Qt::RightButton, {}, at(low));
        QCOMPARE(shown.count(), 0);
        click(low);
        const int a = v->selected().node;
        QVERIFY(a >= 0 && assembly->selectedLeaves() == QSet<int>{a});
        const auto row = tree->currentIndex();
        QCOMPARE(row.data(Qt::UserRole).toInt(), a);

        // Crossing the drag threshold consumes the gesture, even on return
        // to the same screen point with a body selected.
        const auto start = at(low);
        const QPoint offset(40, -28);
        QTest::mousePress(v, Qt::RightButton, {}, start);
        moveTo(v, start + offset, Qt::RightButton);
        QVERIFY(QLineF(v->project(low),start + offset).length() < 2.);
        moveTo(v, start, Qt::RightButton);
        QTest::mouseRelease(v, Qt::RightButton, {}, start);
        QVERIFY(QLineF(v->project(low),start).length() < 2.);
        QCOMPARE(v->selected().node, a);
        QCOMPARE(shown.count(), 0);
        choose(transparent, "透明");
        QCOMPARE(assembly->transparent(), QSet<int>{a});
        QVERIFY(std::abs(v->transparency(a)-.65) < 1.e-6);
        QVERIFY(v->selectedNodes().isEmpty() && assembly->selectedLeaves().isEmpty());
        QCOMPARE(row.data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
        click(low);
        QCOMPARE(v->selected().node, a);
        click(high, Qt::ControlModifier);
        const auto both = v->selectedNodes();
        QCOMPARE(both.size(), 2);
        QVERIFY(both.contains(a));
        choose(transparent, "透明"); // Mixed selection becomes uniformly transparent.
        QCOMPARE(assembly->transparent(), both);
        for (int i : both) QVERIFY(std::abs(v->transparency(i)-.65) < 1.e-6);
        click(low);
        click(high, Qt::ControlModifier);
        choose(transparent, "取消透明");
        QVERIFY(assembly->transparent().isEmpty());
        for (int i : both) QCOMPARE(v->transparency(i), 0.);
        click(low);
        choose(hide, "隐藏");
        QCOMPARE(shown.count(), 4);
        QCOMPARE(assembly->hidden(), QSet<int>{a});
        QVERIFY(!v->isDisplayed(a) && v->selectedNodes().isEmpty());
        QCOMPARE(row.data(Qt::CheckStateRole).toInt(), int(Qt::Unchecked));
        QCOMPARE(row.parent().data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
        QVERIFY(tree->model()->setData(row, Qt::Checked, Qt::CheckStateRole));
        QVERIFY(v->isDisplayed(a) && assembly->hidden().isEmpty());
        click(low);
        QCOMPARE(v->selected().node, a);
        dock->show();
        QTRY_VERIFY(dock->isVisible());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Bounds)));
        QCOMPARE(v->selectedNodes(), QSet<int>{a});
        auto* boundsPanel = w.findChild<MeasurePanel*>();
        QVERIFY(boundsPanel->result().ok());
        QCOMPARE(boundsPanel->selection(), QSet<int>{a});
        saveFrame(v->captureFrame(), "F02-selected-box");
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        click(low);
        QCOMPARE(v->selected().node, a);
        QTest::mouseClick(v, Qt::RightButton, {}, at(low));
        QCOMPARE(shown.count(), 4);
        w.close();
    }
    void multiBodySelection() {
        // Put two occurrences of an imported solid in one part. Keep their
        // shared triangulation and locate the second solid in the compound.
        MainWindow w([](const QString& path, quint64 id, const auto& stop, const auto& report) {
            auto result = importStep(path, id, stop, report);
            if (!result.document || result.document->nodes.size() != 1) return result;
            auto doc = std::make_shared<Document>(*result.document);
            auto part = doc->nodes.takeFirst();
            gp_Trsf move;
            const double offset = doc->bounds.span(0) * 1.5;
            move.SetTranslation(gp_Vec(offset,0.,0.));
            TopoDS_Compound compound;
            BRep_Builder builder;
            builder.MakeCompound(compound);
            builder.Add(compound, part.shape);
            builder.Add(compound, part.shape.Moved(TopLoc_Location(move)));
            part.shape = compound;
            doc->bounds.max[0] += offset;
            part.bounds = doc->bounds;
            doc->solids *= 2;
            doc->displayFaceCount *= 2;
            doc->displayTriangleCount *= 2;
            appendSelectableBodies(*doc, std::move(part));
            result.document = std::move(doc);
            return result;
        });
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        auto* menu = w.findChild<QMenu*>("selectionMenu");
        QVERIFY(assembly && tree && menu);
        auto* transparent = menu->findChild<QAction*>("toggleSelectionTransparency");
        auto* hide = menu->findChild<QAction*>("hideSelection");
        QVERIFY(transparent && hide);
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(QDir(RCV_FIXTURES).filePath("F03_inch.step"));
        QTRY_COMPARE(opened.size(), 1);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        const auto doc = v->document();
        QCOMPARE(doc->nodes.size(), 3);
        QVERIFY(doc->nodes.first().shape.IsNull());
        const auto click = [&](int i, Qt::MouseButton button = Qt::LeftButton) {
            const auto& b = doc->nodes[i].bounds;
            const gp_Pnt center(b.min[0]+b.span(0)/2, b.min[1]+b.span(1)/2, b.max[2]);
            QTest::mouseClick(v, button, {}, v->project(center).toPoint());
        };
        for (int i : {1,2}) {
            QCOMPARE(doc->nodes[i].parent, 0);
            QCOMPARE(doc->nodes[i].shape.ShapeType(), TopAbs_SOLID);
            click(i);
            QCOMPARE(v->selectedNodes(), QSet<int>{i});
            QVERIFY(v->selected().shape.IsSame(doc->nodes[i].shape));
            QCOMPARE(assembly->selectedLeaves(), QSet<int>{i});
            QCOMPARE(tree->currentIndex().data(Qt::UserRole).toInt(), i);
        }
        const auto right = tree->currentIndex();
        const auto left = right.siblingAtRow(0);
        click(2, Qt::RightButton);
        QTRY_VERIFY(menu->isVisible());
        transparent->trigger();
        QVERIFY(std::abs(v->transparency(2) - .65) < 1.e-6);
        QCOMPARE(v->transparency(1), 0.);
        click(2);
        click(2, Qt::RightButton);
        QTRY_VERIFY(menu->isVisible());
        hide->trigger();
        QVERIFY(!v->isDisplayed(2) && v->isDisplayed(1));
        QCOMPARE(right.data(Qt::CheckStateRole).toInt(), int(Qt::Unchecked));
        QCOMPARE(left.data(Qt::CheckStateRole).toInt(), int(Qt::Checked));
        QCOMPARE(right.parent().data(Qt::CheckStateRole).toInt(), int(Qt::PartiallyChecked));
        assembly->showAll();
        tree->setCurrentIndex(right.parent());
        QCOMPARE(v->selectedNodes(), (QSet<int>{1,2}));
        QCOMPARE(tree->currentIndex(), right.parent());
        w.close();
    }
    void pickIndex() {
        // Compare the spatial broad phase with a full, ordered Bnd_Box scan.
        // Use flat boxes, degenerate and missing extents, different depths
        // and rays passing close to the edges of several buckets.
        Document doc;
        doc.nodes.append(Occurrence{}); // Group, never a pick candidate.
        Occurrence leaf;
        leaf.shape = makeDemo()->nodes.first().shape;
        for (int z = 0; z < 3; ++z) {
            for (int y = -7; y <= 7; ++y) {
                for (int x = -7; x <= 7; ++x) {
                    leaf.bounds.min = {4.*x, 4.*y, 4.*z};
                    leaf.bounds.max = {4.*x+2., 4.*y+2., 4.*z + (x % 2 ? 0. : 1.)};
                    doc.nodes.append(leaf);
                }
            }
        }
        const int valid = static_cast<int>(doc.nodes.size()) - 1;
        leaf.bounds = {};
        doc.nodes.append(leaf);
        leaf.bounds.min[0] = 1.;
        doc.nodes.append(leaf);
        leaf.bounds.min[0] = std::numeric_limits<double>::quiet_NaN();
        doc.nodes.append(leaf);
        leaf.bounds.min[0] = -std::numeric_limits<double>::infinity();
        doc.nodes.append(leaf);
        const PickIndex tree(doc);
        QCOMPARE(tree.indexed(), valid);
        for (const gp_Dir& d : {gp_Dir(0,0,1), gp_Dir(0,-1,0), gp_Dir(1,1,1), gp_Dir(.01,2,-3)}) {
            for (double margin : {0., .25, 2., 100.}) {
                for (double offset : {-29., -3., -.25, 0., 2., 23., 90.}) {
                    gp_Lin ray(gp_Pnt(offset,0.,0.),d);
                    QVector<int> expected, hits;
                    for (int i = 1; i < doc.nodes.size(); ++i) {
                        if (i <= valid) {
                            const auto& b = doc.nodes[i].bounds;
                            Bnd_Box box;
                            box.Update(b.min[0],b.min[1],b.min[2],b.max[0],b.max[1],b.max[2]);
                            box.Enlarge(margin);
                            if (box.IsOut(ray)) continue;
                        }
                        expected.append(i);
                    }
                    int visited = 0;
                    tree.query(doc, ray, margin, [&](int) { ++visited; return true; },
                        [&](int i, const Bnd_Box& box) {
                            QCOMPARE(box.IsVoid(), i > valid);
                            hits.append(i);
                        });
                    QCOMPARE(hits, expected);
                    if (offset == 90. && margin == 0.) QVERIFY(visited < valid);
                }
            }
        }
    }
    void manyLeafPicking() {
        // Repeated instances of one actual triangulated definition, with a
        // preview-only occluder whose metadata has no usable display bounds.
        auto doc = std::make_shared<Document>(*makeDemo());
        auto sample = doc->nodes.takeFirst();
        sample.subshapeColors.clear();
        doc->generation = 1;
        doc->nodes.append(Occurrence{});
        const auto& size = sample.bounds.max;
        const auto add = [&](int x, int y, int z) {
            auto node = sample;
            node.parent = 0;
            node.id = QString::number(doc->nodes.size());
            const gp_Vec offset(x*size[0]*2., y*size[1]*2., z*size[2]*2.);
            gp_Trsf move;
            move.SetTranslation(offset);
            node.localToParent = node.localToWorld = TopLoc_Location(move);
            node.shape = node.shape.Moved(node.localToWorld);
            for (int d = 0; d < 3; ++d) {
                node.bounds.min[d] += offset.Coord(d+1);
                node.bounds.max[d] += offset.Coord(d+1);
                doc->bounds.max[d] = std::max(doc->bounds.max[d], node.bounds.max[d]);
            }
            doc->nodes.append(std::move(node));
            return static_cast<int>(doc->nodes.size()) - 1;
        };
        const int side = static_cast<int>(std::ceil(std::sqrt(PickIndex::leafThreshold)));
        const int middle = side / 2;
        int rear = -1;
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x) {
                const auto i = add(x,y,0);
                if (x == middle && y == middle) rear = i;
            }
        const int front = add(middle,middle,1);
        doc->nodes[front].measurementGeometry = std::make_shared<TopTools_MapOfShape>();
        doc->nodes[front].bounds = {};
        Viewport view;
        view.resize(1000,720);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        QVERIFY(view.setDocument(doc));
        view.setOrientation(Orientation::Front);
        const auto stats = view.stats();
        QVERIFY(stats.deferred);
        QCOMPARE(stats.objects, doc->nodes.size()-1);
        QCOMPARE(stats.indexed, stats.objects-1);
        QCOMPARE(stats.activations, 0);
        const auto& b = doc->nodes[rear].bounds;
        const gp_Pnt aim(b.min[0]+b.span(0)/2., b.min[1]+b.span(1)/2., b.max[2]);
        const auto click = [&] {
            QTest::mouseClick(&view, Qt::LeftButton, {}, view.project(aim).toPoint());
        };
        click();
        QCOMPARE(view.selected().node, front);
        const auto picked = view.stats();
        QVERIFY(picked.firstCandidates > 0 && picked.firstCandidates < picked.objects);
        QVERIFY(picked.activations > 0 && picked.activations < picked.objects);
        click();
        QCOMPARE(view.stats().activations, picked.activations);
        QCOMPARE(view.stats().firstPickNs, picked.firstPickNs);
        QTRY_VERIFY(view.stats().firstDrawNs > 0);
        view.selectNodes({0, rear, front, 1});
        QCOMPARE(view.selectedNodes(), (QSet<int>{rear,front,1}));
        view.captureMeasurements(true);
        view.setPickType(TopAbs_FACE);
        Pick hit;
        connect(&view, &Viewport::measurementPicked, &view, [&] { hit = view.hovered(); });
        click();
        QVERIFY(!hit.valid()); // No measuring the preview or the part behind it.
        view.applyDisplay({}, {front});
        click();
        QCOMPARE(hit.node, rear);
        QCOMPARE(hit.shape.ShapeType(), TopAbs_FACE);
        view.applyDisplay({front}, {});
        click();
        QCOMPARE(hit.node, rear);
        view.applyDisplay({}, {});
        click();
        QVERIFY(!hit.valid());
        view.setOrientation(Orientation::Back);
        click();
        QCOMPARE(hit.node, rear);
        view.captureMeasurements(false);
        QVERIFY(!view.setDocument(std::make_shared<Document>()));
        QCOMPARE(view.stats().objects, picked.objects);
        QVERIFY(view.setDocument(makeDemo()));
        QVERIFY(!view.stats().deferred);
        QCOMPARE(view.stats().indexed, 0);
        QCOMPARE(view.stats().activations, 0);
        QCOMPARE(view.stats().firstPickNs, 0);
    }
    void largeNavigation() {
        // Exercise the large-scene policy on the original F02 geometry. Only
        // the scheduler's workload estimate changes in this in-memory copy.
        MainWindow w([](const QString& path, quint64 generation, const auto& stop, const auto& report) {
            auto result = importStep(path, generation, stop, report);
            if (result.document) {
                auto copy = std::make_shared<Document>(*result.document);
                copy->displayFaceCount = 20000;
                result.document = copy;
            }
            return result;
        });
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy errors(v, &Viewport::failed);
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(QDir(RCV_FIXTURES).filePath("F02_platform.stp"));
        QTRY_COMPARE(opened.size(), 1);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        auto* assembly = w.findChild<AssemblyPanel*>();
        QVERIFY(assembly);
        const gp_Pnt a(100.,25.,28.), b(100.,70.,28.);
        const auto first = v->project(a).toPoint(), second = v->project(b).toPoint();
        v->clearSelection();
        moveTo(v, first);
        moveTo(v, second);
        QVERIFY(!v->hovered().valid());
        QTRY_VERIFY(v->hovered().valid());
        const int high = v->hovered().node;
        // A click must use its own position even with a pending hover sample.
        moveTo(v, second);
        QTest::mouseClick(v, Qt::LeftButton, {}, first);
        const int low = v->selected().node;
        QVERIFY(low >= 0 && low != high);
        QCOMPARE(v->document()->nodes[low].definitionId, v->document()->nodes[high].definitionId);
        assembly->hideSelected();
        QVERIFY(!v->isDisplayed(low));
        QTest::mouseClick(v, Qt::LeftButton, {}, first);
        QVERIFY(v->selected().node != low);
        assembly->showAll();
        v->selectNodes({low}); // Cold selection from the tree after re-display.
        QCOMPARE(v->selectedNodes(), QSet<int>{low});
        assembly->toggleTransparent();

        QSignalSpy frames(v, &Viewport::frameDrawn);
        v->fit();
        QTRY_VERIFY(!frames.isEmpty());
        QTest::qWait(200);
        frames.clear();
        QTest::qWait(500);
        // A few native paints may arrive after the window settles. The
        // expose/resize feedback loop used to draw dozens of idle frames.
        qInfo() << "Stationary redraws in 500 ms" << frames.size();
        QVERIFY2(frames.size() < 5, "stationary view keeps redrawing");
        const auto center = v->rect().center(), end = center + QPoint(63, 41);
        const auto eye = v->camera().eye;
        QTest::mousePress(v, Qt::MiddleButton, {}, center);
        frames.clear();
        moveTo(v, end, Qt::MiddleButton);
        QTRY_VERIFY(!frames.isEmpty());
        QVERIFY(v->camera().eye != eye);
        const auto duringDrag = v->currentFrame();
        QVERIFY(!duringDrag.isNull());
        frames.clear();
        QTest::mouseRelease(v, Qt::MiddleButton, {}, end);
        QTRY_VERIFY(!frames.isEmpty());
        QCOMPARE(v->captureFrame(), duringDrag);
        QCOMPARE(v->selectedNodes(), QSet<int>{low});
        QVERIFY(std::abs(v->transparency(low) - .65) < 1.e-6);
        assembly->toggleTransparent();
        v->clearSelection();
        v->setOrientation(Orientation::Front);
        const auto edges = v->captureFrame();
        v->setEdges(false);
        const auto shaded = v->captureFrame();
        QVERIFY(edges != shaded);
        QWheelEvent wheel(first, v->mapToGlobal(first), {}, {0,120}, {}, {}, Qt::NoScrollPhase, false);
        frames.clear();
        QApplication::sendEvent(v, &wheel);
        QTRY_VERIFY(frames.size() >= 2); // Motion followed by the idle restoration frame.
        QVERIFY(QLineF(v->project(a), first).length() < 2.);
        v->fit();
        QCOMPARE(v->captureFrame(), shaded);
        v->setEdges(true);
        QCOMPARE(v->captureFrame(), edges);
        moveTo(v, first);
        v->setClip(2, 12.);
        QTest::mouseClick(v, Qt::LeftButton, {}, first);
        QVERIFY(v->clipped() && !v->hovered().valid() && v->selectedNodes().empty());
        QVERIFY(v->captureFrame() != edges);
        v->setClip();
        QCOMPARE(v->captureFrame(), edges);

        auto* panel = w.findChild<MeasurePanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* target = w.findChild<QComboBox*>("measureTarget");
        QVERIFY(panel && dock && mode && target);
        dock->show();
        QTRY_VERIFY(panel->active());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Minimum)));
        target->setCurrentIndex(target->findData(int(TopAbs_SOLID)));
        QTest::qWait(100);
        v->fit();
        for (const auto& p : {a,b}) QTest::mouseClick(v, Qt::LeftButton, {}, v->project(p).toPoint());
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        QCOMPARE(panel->first().node, low);
        QCOMPARE(panel->second().node, high);
        QCOMPARE(panel->result().value, 15.);
        QCOMPARE(panel->annotations().size(), 1);
        const auto anchor = v->project(a);
        drag(v, v->rect().center(), v->rect().center() + QPoint(24, 16), Qt::MiddleButton, Qt::ShiftModifier);
        QVERIFY(QLineF(v->project(a), anchor + QPointF(24, 16)).length() < 2.);
        QCOMPARE(panel->result().value, 15.);

        // The same local edge in two rotated occurrences must be indexed
        // independently, including when selection is activated lazily.
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        const gp_Pnt midA(100.,40.,28.), midB(100.,85.,28.);
        moveTo(v, v->project(midA).toPoint());
        QTRY_VERIFY(v->hovered().isMidpoint());
        QCOMPARE(v->hovered().node, low);
        for (const auto& mid : {midA, midB})
            QTest::mouseClick(v, Qt::LeftButton, {}, v->project(mid).toPoint());
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        QVERIFY(panel->first().isMidpoint() && panel->second().isMidpoint());
        QCOMPARE(panel->first().node, low);
        QCOMPARE(panel->second().node, high);
        QCOMPARE(panel->result().value, 45.);
        QVERIFY(panel->result().a.Distance(midA) < 1.e-7 && panel->result().b.Distance(midB) < 1.e-7);
        auto* stats = w.findChild<QAction*>("stepStats");
        QVERIFY(stats && stats->isEnabled());
        QString detail;
        onDialog<QMessageBox>(w,[&](QMessageBox* report) {
            detail = report->detailedText();
            report->accept();
        });
        stats->trigger();
        QVERIFY(detail.contains("按需激活") && detail.contains("首次拾取候选"));
        QVERIFY(detail.contains("首次拾取检测") && detail.contains("首次成功精测计算"));
        QCOMPARE(errors.size(), 0);
        w.close();
    }
    void faceHighlight() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QTRY_COMPARE(opened.size(), 1);
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(dock && panel && mode);
        const auto pixel = [&](const QImage& image, const gp_Pnt& point) {
            const auto p = v->project(point);
            const auto [x, y] = v->pixelMap().toPixel(p.x(), p.y());
            return image.pixelColor(x, y);
        };
        const gp_Pnt a(15., 12., 8.), b(105., 48., 0.);
        const auto interior = {a, gp_Pnt(55., 48., 8.), gp_Pnt(105., 12., 8.)};
        const auto checkHoles = [&](const QImage& image, const QImage& clear) {
            for (double x : {20., 100.}) {
                const gp_Pnt hole(x, 30., 8.);
                QCOMPARE(pixel(image, hole), pixel(clear, hole));
            }
        };
        const auto checkHover = [&](const QImage& clear, const QString& name) {
            moveTo(v, v->project(a).toPoint());
            QVERIFY(v->hovered().valid());
            QCOMPARE(v->hovered().shape.ShapeType(), TopAbs_FACE);
            const auto hover = v->currentFrame();
            saveFrame(hover, name);
            for (const auto& p : interior) {
                const auto c = pixel(hover, p);
                QVERIFY(c.green() > c.red() + 60 && c.blue() > c.red() + 60);
            }
            checkHoles(hover, clear);
            QCOMPARE(v->captureFrame(), clear);
            QVERIFY(!v->hovered().valid());
        };
        // Both sides, edges and vertices belong to one ordinary selection.
        QCOMPARE(v->pickType(),TopAbs_SHAPE);
        v->setOrientation(Orientation::Front);
        const auto normal = v->captureFrame();
        QVERIFY(!normal.isNull());
        for (const auto& point : {a, gp_Pnt(60.,0.,8.), gp_Pnt(0.,0.,8.)}) {
            moveTo(v, v->project(point).toPoint());
            const auto hit = v->hovered();
            QVERIFY(hit.valid() && !hit.isMidpoint());
            QVERIFY(hit.shape.IsSame(v->document()->nodes.at(hit.node).shape));
        }
        QTest::mouseClick(v, Qt::LeftButton, {}, v->project(a).toPoint());
        const auto body = v->selected();
        QVERIFY(body.valid() && body.shape.IsSame(v->document()->nodes.at(body.node).shape));
        const auto picked = v->captureFrame();
        QVERIFY(picked != normal);
        saveFrame(picked, "F01-body-selected");
        checkHoles(picked, normal);
        v->setOrientation(Orientation::Back);
        QTest::mouseClick(v, Qt::LeftButton, {}, v->project(b).toPoint());
        QVERIFY(v->selected().shape.IsSame(body.shape));
        dock->show();
        QTRY_VERIFY(panel->active());
        QVERIFY(!v->selected().valid());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::PlaneAngle)));
        QCOMPARE(v->pickType(), TopAbs_FACE);
        QTest::qWait(100);
        v->setOrientation(Orientation::Back);
        const auto clearBack = v->captureFrame();
        v->setOrientation(Orientation::Front);
        const auto clear = v->captureFrame();
        QVERIFY(!clear.isNull());
        checkHover(clear, "F01-face-measure-hover");
        moveTo(v, v->project(a).toPoint());
        v->setOrientation(Orientation::Back);
        QCOMPARE(pixel(v->currentFrame(), b), pixel(clearBack, b));
        v->setOrientation(Orientation::Front);
        const auto pt = v->project(a).toPoint();
        moveTo(v, pt);
        QVERIFY(v->hovered().valid());
        QTest::mouseClick(v, Qt::LeftButton, {}, pt);
        QVERIFY(panel->first().node >= 0);
        const auto underCursor = pixel(v->currentFrame(), a);
        const auto selected = v->captureFrame();
        QCOMPARE(underCursor, pixel(selected, a));
        saveFrame(selected, "F01-face-A");
        // Check interior pixels across the trimmed face, away from all leaders and edges.
        for (const auto& p : interior) {
            const auto c = pixel(selected, p);
            QVERIFY(c.blue() > c.red() + 60);
            QVERIFY(c.red() + 30 < pixel(clear, p).red());
        }
        checkHoles(selected, clear);
        moveTo(v, pt);
        QVERIFY(v->hovered().valid());
        QCOMPARE(pixel(v->currentFrame(), a), pixel(selected, a));
        QVERIFY(panel->escape());
        checkHover(clear, "F01-face-hover-restored");
        QTest::mouseClick(v, Qt::LeftButton, {}, pt);
        QVERIFY(panel->first().node >= 0);
        v->setOrientation(Orientation::Back);
        const auto back = v->captureFrame();
        // The front face must not bleed through the plate or intercept the second pick.
        QCOMPARE(pixel(back, b), pixel(clearBack, b));
        QTest::mouseClick(v, Qt::LeftButton, {}, v->project(b).toPoint());
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        const auto underCursorB = pixel(v->currentFrame(), b);
        const auto both = v->captureFrame();
        saveFrame(both, "F01-face-B");
        const auto c = pixel(both, b);
        QCOMPARE(underCursorB, c);
        QVERIFY(c.red() > c.blue() + 60);
        auto* swap = w.findChild<QPushButton*>("measureSwap");
        QVERIFY(swap);
        swap->click();
        const auto swapped = pixel(v->captureFrame(), b);
        QVERIFY(swapped.blue() > swapped.red() + 60);
        QVERIFY(panel->escape());
        v->setOrientation(Orientation::Front);
        QCOMPARE(v->captureFrame(), clear);
        w.close();
    }
    void stepCacheManagement() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Keep the cache preference and its contents out of the user's
        // application settings, even if a dialog assertion fails.
        const auto originalFormat = QSettings::defaultFormat();
        const auto originalOrg = QCoreApplication::organizationName();
        const auto restore = qScopeGuard([&] {
            QSettings::setDefaultFormat(originalFormat);
            QCoreApplication::setOrganizationName(originalOrg);
        });
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QCoreApplication::setOrganizationName("EasyViewerCacheTest");
        const auto cache = std::make_shared<StepCache>(dir.filePath("step"));
        auto stock = QDir(RCV_FIXTURES);
        const auto plate = stock.filePath("F01_mount.step");
        const auto assembly = stock.filePath("F02_platform.stp");
        {
            MainWindow initial({},systemMemory,cache);
            initial.show();
            QVERIFY(QTest::qWaitForWindowExposed(&initial));
            QTRY_VERIFY(initial.viewport()->ready());
            QSignalSpy opened(&initial,&MainWindow::opened);
            for (const auto& path : {plate,assembly}) {
                opened.clear();
                initial.replaceFile(path);
                QTRY_COMPARE(opened.size(),1);
                QVERIFY(initial.viewport()->document()->stepTimings.cacheBytes>0);
            }
            QCOMPARE(cache->entries().size(),2);
        }
        MainWindow window({},systemMemory,cache);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QTRY_VERIFY(window.viewport()->ready());
        auto* stats = window.findChild<QAction*>("stepStats");
        auto* manage = window.findChild<QAction*>("manageStepCache");
        QVERIFY(stats && !stats->isEnabled() && manage);
        QSignalSpy opened(&window,&MainWindow::opened);
        window.replaceFile(assembly);
        QTRY_COMPARE(opened.size(),1);
        const auto doc = window.viewport()->document();
        QVERIFY(doc->stepTimings.diskHit && doc->canMeasure());
        QVERIFY(stats->isEnabled());
        bool shown = false;
        onDialog<QMessageBox>(window,[&](QMessageBox* report){
            shown = report->text().contains("本地缓存命中") && report->informativeText().contains("缓存读取")
                && report->detailedText().contains("模型树初始化") && report->detailedText().contains("空间索引叶数");
            report->accept();
        });
        stats->trigger();
        QVERIFY(shown);
        manage->trigger();
        auto* dialog = window.findChild<StepCacheDialog*>("stepCacheDialog");
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->isVisible());
        auto* list = dialog->findChild<QTreeWidget*>("stepCacheList");
        auto* summary = dialog->findChild<QLabel*>("stepCacheSummary");
        auto* remove = dialog->findChild<QPushButton*>("stepCacheRemove");
        auto* clear = dialog->findChild<QPushButton*>("stepCacheClear");
        auto* enabled = dialog->findChild<QCheckBox*>("stepCacheEnabled");
        QVERIFY(list && summary && remove && clear && enabled && enabled->isChecked());
        enabled->click();
        QVERIFY(!cache->enabled() && !QSettings().value("step/cacheEnabled", true).toBool());
        enabled->click();
        QVERIFY(cache->enabled() && QSettings().value("step/cacheEnabled", false).toBool());
        QCOMPARE(list->topLevelItemCount(),2);
        const auto files = cache->entries();
        QVERIFY(summary->text().contains("共 2 项") && summary->text().contains(
            QLocale().formattedDataSize(files[0].bytes + files[1].bytes,1,QLocale::DataSizeIecFormat)));
        QVERIFY(!remove->isEnabled() && clear->isEnabled());
        const auto matches = list->findItems(QFileInfo(assembly).fileName(),Qt::MatchExactly);
        QCOMPARE(matches.size(),1);
        matches.first()->setSelected(true);
        QVERIFY(remove->isEnabled());
        onDialog<QMessageBox>(*dialog,[](QMessageBox* confirm){ confirm->reject(); });
        remove->click();
        QCOMPARE(list->topLevelItemCount(),2);
        const auto approve = [](QMessageBox* confirm){
            for (auto* button : confirm->buttons())
                if (confirm->buttonRole(button)==QMessageBox::DestructiveRole) return button->click();
            confirm->reject();
        };
        onDialog<QMessageBox>(*dialog,approve);
        remove->click();
        QCOMPARE(list->topLevelItemCount(),1);
        QCOMPARE(list->topLevelItem(0)->text(0),QFileInfo(plate).fileName());
        QVERIFY(summary->text().contains("共 1 项"));
        onDialog<QMessageBox>(*dialog,approve);
        clear->click();
        QVERIFY(summary->text().contains("共 0 项") && !clear->isEnabled() && !remove->isEnabled());
        QVERIFY(cache->entries().isEmpty());

        auto* path = dialog->findChild<QLineEdit*>("modelCacheDirectory");
        auto* open = dialog->findChild<QPushButton*>("modelCacheOpen");
        auto* choose = dialog->findChild<QPushButton*>("modelCacheChoose");
        auto* reset = dialog->findChild<QPushButton*>("modelCacheDefault");
        auto* quota = dialog->findChild<QSpinBox*>("modelCacheQuota");
        auto* apply = dialog->findChild<QPushButton*>("modelCacheApply");
        QVERIFY(path && path->isReadOnly() && open && choose && reset && quota && apply);
        QCOMPARE(QDir::fromNativeSeparators(path->text()),cache->directory());
        QCOMPARE(quota->value(),2048);
        const auto parent = dir.filePath("缓存 位置");
        QVERIFY(QDir().mkdir(parent));
        dialog->chooseDirectory(parent);
        const auto folder = QDir(parent).filePath("EasyViewerCache");
        QCOMPARE(cache->directory(),folder);
        QCOMPARE(QDir::fromNativeSeparators(path->text()),folder);
        dialog->chooseDirectory(folder);
        QCOMPARE(cache->directory(),folder);
        QVERIFY(reset->isEnabled() && QFileInfo(folder).isDir());
        {
            // Check the URL handed to the platform without launching an external app.
            DirectoryOpener opener;
            QDesktopServices::setUrlHandler("file", &opener, "capture");
            const auto cleanup = qScopeGuard([] { QDesktopServices::unsetUrlHandler("file"); });
            open->click();
            QCOMPARE(opener.requested, QUrl::fromLocalFile(folder));
        }
        quota->setValue(513);
        QVERIFY(apply->isEnabled());
        apply->click();
        QVERIFY(!apply->isEnabled());
        const auto persisted = StepCacheDialog::fromSettings();
        QCOMPARE(persisted->quotaBytes(),513LL << 20);
        QCOMPARE(persisted->directory(),folder);
        QCOMPARE(persisted->quotaBytes(),cache->quotaBytes());
        dialog->reject();
        QVERIFY(window.viewport()->document()==doc && measure(*doc,MeasureMode::Bounds).ok());
#ifdef RCV_ENABLE_XT
        const auto xt = dir.filePath("triangle.x_t");
        QFile triangle(xt);
        const auto raw = xtSample();
        QVERIFY(triangle.open(QIODevice::WriteOnly) && triangle.write(raw) == raw.size());
        triangle.close();
        for (const auto& file : {assembly,xt,assembly,xt}) {
            opened.clear();
            window.replaceFile(file);
            QTRY_COMPARE(opened.size(),1);
        }
        QVERIFY(window.viewport()->document()->stepTimings.diskHit && stats->isEnabled());
        shown = false;
        onDialog<QMessageBox>(window,[&](QMessageBox* report){
            shown = report->text().contains("本地缓存命中") && report->informativeText().contains("源单位 m")
                && report->detailedText().contains("首次绘制") && report->detailedText().contains("创建及样式");
            report->accept();
        });
        stats->trigger();
        QVERIFY(shown);
        StepCacheDialog reopened(persisted,&window);
        reopened.show();
        QTRY_VERIFY(reopened.isVisible());
        auto* rows = reopened.findChild<QTreeWidget*>("stepCacheList");
        QVERIFY(rows && rows->topLevelItemCount()==2);
        for (const auto& format : {QString("STEP"),QString("X_T")}) {
            const auto found = rows->findItems(format,Qt::MatchExactly,1);
            QCOMPARE(found.size(),1);
            QCOMPARE(found.first()->text(2), format == "STEP" ? QString("mm") : QString("m"));
        }
        saveFrame(reopened.grab().toImage(), "model-cache");
        // Grow just the temporary cache file to exercise the UI's eviction confirmation.
        const auto models = QDir(folder).entryList({"*.evxt"}, QDir::Files);
        QCOMPARE(models.size(),1);
        QVERIFY(QFile::resize(QDir(folder).filePath(models.first()),2LL << 20));
        auto* newQuota = reopened.findChild<QSpinBox*>("modelCacheQuota");
        auto* newApply = reopened.findChild<QPushButton*>("modelCacheApply");
        QVERIFY(newQuota && newApply);
        newQuota->setValue(1);
        onDialog<QMessageBox>(reopened,[](QMessageBox* confirm){ confirm->reject(); });
        newApply->click();
        QCOMPARE(persisted->quotaBytes(),513LL << 20);
        QCOMPARE(persisted->entries().size(),2);
        onDialog<QMessageBox>(reopened,approve);
        newApply->click();
        QCOMPARE(StepCacheDialog::fromSettings()->quotaBytes(),1LL << 20);
        QVERIFY(!QFileInfo::exists(QDir(folder).filePath(models.first())));
        QVERIFY(QFileInfo::exists(xt) && window.viewport()->document()->canMeasure());
        reopened.reject();
#endif
        QVERIFY(QFileInfo::exists(plate) && QFileInfo::exists(assembly));
    }
    void stepBoundaryPreview() {
        QTemporaryDir dir;
        QFile source(QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        auto raw=source.readAll();
        auto shell=raw.indexOf(" = CLOSED_SHELL");
        auto id=raw.lastIndexOf('#',shell);
        auto edge=raw.indexOf("ORIENTED_EDGE(");
        auto ref=raw.indexOf('#',edge);
        QVERIFY(shell>id && id>=0 && ref>edge && edge>=0);
        raw.replace(ref,raw.indexOf(',',ref)-ref,raw.mid(id,shell-id));
        QFile f(dir.filePath("preview.step"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(raw),raw.size());
        f.close();
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v=w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w,&MainWindow::opened);
        w.replaceFile(f.fileName());
        QTRY_COMPARE(opened.size(),1);
        QVERIFY(v->document()->recovery && !v->document()->canMeasure());
        QVERIFY(w.findChild<QLabel*>("modelInfo")->text().contains("仅预览"));
        for (auto dock:{"measureDock","clipDock"})
            QVERIFY(!w.findChild<QDockWidget*>(dock)->toggleViewAction()->isEnabled());
        QVERIFY(w.findChild<QAction*>("exportGlb")->text().contains("部分模型"));
        QTRY_VERIFY(v->navigationLayout().valid);
        v->setOrientation(Orientation::Top);
        QTRY_COMPARE(v->navigationLayout().aligned,2);
        QTest::mouseClick(v,Qt::LeftButton,{},v->navigationLayout().center.toPoint());
        QTRY_COMPARE(v->navigationLayout().aligned,3);
        QVERIFY(!v->captureFrame().isNull());
    }

    void stepRecoveredMeasurement() {
        // A plate with a damaged side wall sits below two intact, rotated
        // instances. Recovered top sheets remain visible but cannot be picked
        // for planar measurements, even after switching tools.
        QTemporaryDir dir;
        QFile source(QDir(RCV_FIXTURES).filePath("F02_platform.stp"));
        QVERIFY(source.open(QIODevice::ReadOnly));
        auto raw=source.readAll();
        const auto shell=raw.indexOf(" = CLOSED_SHELL"), id=raw.lastIndexOf('#',shell);
        const auto edge=raw.indexOf("ORIENTED_EDGE(",shell), ref=raw.indexOf('#',edge);
        QVERIFY(shell>id && id>=0 && ref>edge && edge>shell);
        raw.replace(ref,raw.indexOf(',',ref)-ref,raw.mid(id,shell-id));
        QFile f(dir.filePath("recovered-assembly.step"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(raw),raw.size());
        f.close();
        MainWindow w;
        w.resize(1100,760);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v=w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w,&MainWindow::opened);
        w.replaceFile(f.fileName());
        QTRY_COMPARE(opened.size(),1);
        QVERIFY(v->document()->recovery && v->document()->canMeasure() && !v->document()->complete);
        QVERIFY(w.findChild<QLabel*>("modelInfo")->text().contains("可局部测量"));
        QVERIFY(!w.findChild<QDockWidget*>("clipDock")->toggleViewAction()->isEnabled());
        v->setClip(2,3.);
        QVERIFY(!v->clipped());
        v->setOrientation(Orientation::Front);
        const auto click=[&](const gp_Pnt& p) {
            QTest::mouseClick(v,Qt::LeftButton,{},v->project(p).toPoint());
        };
        const gp_Pnt plate(40.,25.,6.);
        click(plate);
        QVERIFY(v->selected().valid());
        auto* tree=w.findChild<QTreeView*>("assemblyTree");
        QVERIFY(tree->currentIndex().data().toString().contains("仅预览"));
        auto* action=w.findChild<QDockWidget*>("measureDock")->toggleViewAction();
        auto* panel=w.findChild<MeasurePanel*>();
        auto* mode=w.findChild<QComboBox*>("measureMode");
        auto* target=w.findChild<QComboBox*>("measureTarget");
        QVERIFY(action && action->isEnabled() && mode && target && panel);
        action->trigger();
        QTRY_VERIFY(panel->active());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::PlaneAngle)));
        click(plate);
        QVERIFY(!v->hovered().valid() && !panel->first().valid());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Minimum)));
        target->setCurrentIndex(target->findData(int(TopAbs_SOLID)));
        click({100.,25.,28.});
        QVERIFY(panel->first().valid());
        click({100.,70.,28.});
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QVERIFY(std::abs(panel->result().value-15.)<1.e-6);
        QVERIFY(panel->resultText().contains("局部测量"));
        QVERIFY(panel->annotations().first().label.contains("Local"));
        w.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel->pins().size(),1);
        QVERIFY(panel->pins().first().label.contains("Local"));
        QVERIFY(!v->captureFrame().isNull());
        w.findChild<QPushButton*>("measureClearPins")->click();
        w.close();
    }

    void partialMeasurement() {
        // Keep the original fixture untouched. Remove one boundary curve from
        // a copy and pick intact circles through the viewer's actual hit tests.
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile original(QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QVERIFY(original.open(QIODevice::ReadOnly));
        auto bytes = original.readAll();
        const auto edge = bytes.indexOf("EDGE_CURVE(");
        const auto end = bytes.indexOf(");", edge);
        const auto sense = bytes.lastIndexOf(',', end);
        const auto curve = bytes.lastIndexOf(',', sense - 1);
        QVERIFY(edge >= 0 && curve > edge && sense > curve && end > sense);
        bytes.replace(curve + 1, sense - curve - 1, "$");
        QFile copy(dir.filePath("incomplete.step"));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QCOMPARE(copy.write(bytes), bytes.size());
        copy.close();

        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(copy.fileName());
        QTRY_COMPARE(opened.size(), 1);
        QVERIFY(!v->document()->complete);
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(dock && panel && mode && dock->toggleViewAction()->isEnabled());
        QVERIFY(w.findChild<QLabel*>("modelInfo")->text().contains("局部测量"));
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        QVERIFY(tree && tree->model()->index(0,0).data().toString().contains("缺失几何"));
        auto* exportAction = w.findChild<QAction*>("exportGlb");
        QVERIFY(exportAction && exportAction->isEnabled() && exportAction->text().contains("部分模型"));
        const auto partial = dir.filePath("partial.glb");
        onDialog<QMessageBox>(w, [](QMessageBox* box){
            QCOMPARE(box->objectName(), QString("partialExport"));
            box->button(QMessageBox::Cancel)->click();
        });
        exportAction->trigger();
        QVERIFY(!QFileInfo::exists(partial));
        onDialog<QMessageBox>(w, [](QMessageBox* box){
            box->button(QMessageBox::Yes)->click();
        });
        driveSave(w,exportAction,partial,true);
        const auto preview = importModel(partial, 73);
        QVERIFY2(preview.document && !preview.document->complete, qPrintable(preview.error));
        QVERIFY(!preview.document->canMeasure() && !preview.document->warnings.empty());
        QVERIFY(!w.findChild<QDockWidget*>("clipDock")->toggleViewAction()->isEnabled());
        dock->toggleViewAction()->trigger();
        QTRY_VERIFY(panel->active());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Bounds)));
        QVERIFY(!panel->result().ok());
        auto* scope = w.findChild<QComboBox*>("measureScope");
        QVERIFY(scope->isEnabled() && scope->itemText(1).contains("显示估算"));
        scope->setCurrentIndex(1);
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QCOMPARE(panel->result().category, "display_approx");
        QVERIFY(panel->resultText().contains("≈") && panel->resultText().contains("忽略缺面"));
        QCOMPARE(panel->annotations().first().label.front(), '~');
        saveFrame(v->captureFrame(),"F01-estimated-box");
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        auto* centers = w.findChild<QComboBox*>("measureSnap");
        centers->setCurrentIndex(centers->findData(int(SnapKind::CircleCenter)));
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        for (const double x : {20., 100.}) {
            const auto pt = v->project({x, 33.25, 8.}).toPoint();
            moveTo(v,pt);
            QVERIFY(v->hovered().valid());
            QTest::mouseClick(v,Qt::LeftButton,{},pt);
        }
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        QVERIFY(std::abs(panel->result().value - 80.) < .001);
        QVERIFY(panel->resultText().contains("局部测量"));
        QCOMPARE(panel->annotations().size(), 1);
        w.close();
    }
    void midpointSnap() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy errors(v, &Viewport::failed);
        auto* info = w.findChild<QLabel*>("selectionInfo");
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* mode = w.findChild<QComboBox*>("measureMode");
        QVERIFY(info && dock && panel && mode);
        dock->show();
        QTRY_VERIFY(panel->active());
        QCOMPARE(v->pickType(), TopAbs_VERTEX);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        // Colored demo and single-color STEP use different AIS presentations.
        moveTo(v, v->project({20., 0., 20.}).toPoint());
        QVERIFY(v->hovered().isMidpoint());
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QTRY_COMPARE(opened.size(), 1);
        QTest::qWait(100);
        QVERIFY(!v->hovered().valid());
        QVERIFY(!panel->active());
        QCOMPARE(v->pickType(), TopAbs_SHAPE);
        dock->show();
        QTRY_VERIFY(panel->active());
        QCOMPARE(v->pickType(), TopAbs_VERTEX);
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        const gp_Pnt a(60.,0.,8.), b(60.,60.,8.);
        auto pos = [&](const gp_Pnt& p) { return v->project(p).toPoint(); };
        auto click = [&](const gp_Pnt& p) { QTest::mouseClick(v, Qt::LeftButton, {}, pos(p)); };
        // Verify the three corners of the hollow symbol, away from the
        // underlying edge. It must keep its screen size as the camera changes.
        // Hover and picked triangles have different circumradii. Checking
        // both at an intermediate size drifts by multiple pixels at high DPI.
        constexpr double hoverRadius = 8., pickedRadius = 10.;
        auto checkTriangle = [&](const QImage& frame, const gp_Pnt& p, double radius, auto matchColor) {
            const auto center = v->project(p);
            const double halfWidth = radius * std::sqrt(.75);
            for (const auto& offset : {QPointF(0, -radius), QPointF(-halfWidth, radius / 2.),
                                       QPointF(halfWidth, radius / 2.)}) {
                const auto q = center + offset;
                const auto [x,y] = v->pixelMap().toPixel(q.x(),q.y());
                bool found = false;
                for (int i = x-3; i <= x+3; ++i) for (int j = y-3; j <= y+3; ++j)
                    if (frame.valid(i,j) && matchColor(frame.pixelColor(i,j))) found = true;
                QVERIFY2(found, qPrintable(QString("missing triangle at %1,%2 (radius %3, DPR %4)")
                    .arg(x).arg(y).arg(radius).arg(v->devicePixelRatioF())));
            }
        };
        const auto clear = v->captureFrame();
        // Check actual rendered hover spans in logical pixels, independently
        // of the selected-point symbols and OS backing scale.
        const auto hoverSpan = [&](const gp_Pnt& point, const QImage& image) {
            const auto [x,y] = v->pixelMap().toPixel(pos(point).x(),pos(point).y());
            const double scale = double(image.width()) / v->width();
            const int r = qRound(13*scale);
            QRect painted;
            for (int i = x-r; i <= x+r; ++i) for (int j = y-r; j <= y+r; ++j) {
                if (!image.valid(i,j)) continue;
                const auto c = image.pixelColor(i,j);
                if (c.green() > c.red()+80 && c.blue() > c.red()+100)
                    painted |= QRect(i,j,1,1);
            }
            return std::max(painted.width(),painted.height()) / scale;
        };
        moveTo(v, pos({0.,0.,8.}));
        QVERIFY(matches(v->hovered(), {0.,0.,8.}));
        const auto vertexImage = v->currentFrame();
        saveFrame(vertexImage, "F01-vertex-hover");
        moveTo(v, pos({22.,32.56,8.}));
        QVERIFY(v->hovered().snap == SnapKind::CircleCenter);
        const auto circleImage = v->currentFrame();
        saveFrame(circleImage, "F01-circle-hover");
        moveTo(v, pos(a) + QPoint(1,1));
        const auto hover = v->hovered();
        QVERIFY(hover.valid() && hover.isMidpoint() && hover.shape.ShapeType() == TopAbs_EDGE);
        QVERIFY(info->text().contains("线段中点") && info->text().contains("60.00"));
        const auto preview = v->currentFrame();
        saveFrame(preview, "F01-midpoint-hover");
        const std::array spans{hoverSpan({0.,0.,8.},vertexImage), hoverSpan(a,preview),
                               hoverSpan({20.,30.,8.},circleImage)};
        qInfo() << "vertex / midpoint / center span (logical px)" << spans[0] << spans[1] << spans[2];
        QVERIFY(std::ranges::min(spans) >= 12 && std::ranges::max(spans) <= 19);
        QVERIFY(std::ranges::max(spans)-std::ranges::min(spans) <= 4);
        checkTriangle(preview, a, hoverRadius, [](QColor c) { return c.green() > c.red()+80 && c.blue() > c.red()+100; });
        QCOMPARE(v->captureFrame(), clear);
        click(a);
        QVERIFY(panel->first().isMidpoint() && panel->first().shape.IsSame(hover.shape));
        QCOMPARE(panel->first().node, hover.node);
        QVERIFY(v->selectedNodes().isEmpty());
        moveTo(v, pos({30.,0.,8.}));
        QVERIFY(!v->hovered().valid());
        const auto selected = v->captureFrame();
        saveFrame(selected, "F01-midpoint-selected");
        const auto blue = [](QColor c) { return c.blue() > c.red()+100; };
        const auto orange = [](QColor c) { return c.red() > c.blue()+100 && c.red() > c.green()+70; };
        checkTriangle(selected, a, pickedRadius, blue);
        v->setOrientation(Orientation::Iso);
        v->zoom(.75);
        checkTriangle(v->captureFrame(), a, pickedRadius, blue);
        v->setOrientation(Orientation::Front);
        moveTo(v, pos({20.,33.25,8.}));
        QVERIFY(!v->hovered().isMidpoint()); // Circular rim.
        const gp_Pnt corner(0.,0.,8.);
        moveTo(v, pos(corner));
        QVERIFY(matches(v->hovered(),corner));
        QVERIFY(info->text().contains("悬停顶点"));
        saveFrame(v->currentFrame(), "F01-vertex-and-midpoint");
        QVERIFY(panel->escape());
        QCOMPARE(v->captureFrame(), clear);
        mode->setCurrentIndex(mode->findData(int(MeasureMode::EdgeLength)));
        click(a);
        QVERIFY(!panel->first().isMidpoint() && panel->first().shape.IsSame(hover.shape));
        QVERIFY(panel->result().ok());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        QVERIFY(panel->first().node < 0 && !panel->result().ok());
        v->setOrientation(Orientation::Front);
        click(a);
        QVERIFY(panel->first().isMidpoint());
        checkTriangle(v->captureFrame(), a, pickedRadius, blue);
        click(b);
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        QVERIFY(panel->second().isMidpoint() && panel->result().a.Distance(a) < 1.e-7);
        QCOMPARE(panel->result().value, 60.);
        const auto measured = v->captureFrame();
        saveFrame(measured, "F01-midpoints");
        checkTriangle(measured, a, pickedRadius, blue);
        checkTriangle(measured, b, pickedRadius, orange);
        click(corner);
        click(a);
        QVERIFY(panel->result().ok() && !panel->first().isMidpoint() && panel->second().isMidpoint());
        QCOMPARE(panel->result().value, 60.);
        mode->setCurrentIndex(mode->findData(int(MeasureMode::PointPlane)));
        click(a);
        QCOMPARE(v->pickType(), TopAbs_FACE);
        v->setOrientation(Orientation::Back);
        click({45.,15.,0.});
        QVERIFY2(panel->result().ok(), qPrintable(panel->result().error));
        QCOMPARE(panel->result().value, 8.);
        QVERIFY(panel->result().a.Distance(a) < 1.e-7);
        QCOMPARE(errors.size(), 0);
        w.close();
    }

    void curveSnaps_data() {
        QTest::addColumn<bool>("external");
        QTest::newRow("mount") << false;
        if (!qEnvironmentVariableIsEmpty("RCV_TIP_FILE"))
            QTest::newRow("twin-contours") << true;
    }
    void curveSnaps() {
        QFETCH(bool, external);
        MainWindow w;
        w.resize(1250,780);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* panel = w.findChild<MeasurePanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* snap = w.findChild<QComboBox*>("measureSnap");
        auto* info = w.findChild<QLabel*>("selectionInfo");
        QVERIFY(panel && dock && mode && snap && info);
        QSignalSpy opened(&w,&MainWindow::opened);
        w.openFile(external ? qEnvironmentVariable("RCV_TIP_FILE") : QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(),1,120000);
        dock->show();
        QTRY_VERIFY(panel->active() && snap->isVisible());
        QTest::qWait(100);
        v->setOrientation(external ? Orientation::Top : Orientation::Front);
        const auto choose = [&](SnapKind kind) {
            snap->setCurrentIndex(snap->findData(int(kind)));
            QCOMPARE(panel->pointSource(),kind);
            QVERIFY(!v->hovered().valid());
        };
        const auto pick = [&](gp_Pnt rim, gp_Pnt expected, SnapKind kind) {
            QPoint pos;
            // A dock resize can refit the view and clear a pending move.
            // Track the same 3D target through the layout change. A valid
            // hover on a large scene can still belong to the previous click.
            QVERIFY(QTest::qWaitFor([&] {
                pos = v->project(rim).toPoint();
                if (!v->rect().contains(pos)) return false;
                moveTo(v,pos);
                const auto candidate = v->hovered();
                if (!candidate.valid() || candidate.snap != kind) return false;
                const auto point = snappedPoint(candidate);
                return point && point->Distance(expected) < 1.e-5;
            },1000));
            const auto hit = v->hovered();
            QCOMPARE(hit.snap,kind);
            const auto point = snappedPoint(hit);
            QVERIFY(point && point->Distance(expected) < 1.e-5);
            const bool first = !panel->first().valid() || panel->result().ok();
            QTest::mouseClick(v,Qt::LeftButton,{},pos);
            const auto used = first ? panel->first() : panel->second();
            QVERIFY(used.valid() && used.node == hit.node && used.shape.IsSame(hit.shape));
            QCOMPARE(used.snap,kind);
            QCOMPARE(used.parameter,hit.parameter);
        };
        if (external) {
            // From the two leftmost curved contours in plan view, select
            // the upper visible rim on each. No stored coordinates or images.
            QVector<gp_Pnt> points;
            double left = std::numeric_limits<double>::max();
            for (const auto& node : v->document()->nodes) {
                if (!node.measurementGeometry) continue;
                for (TopTools_MapOfShape::Iterator it(*node.measurementGeometry); it.More(); it.Next()) {
                    if (it.Key().ShapeType() != TopAbs_EDGE) continue;
                    for (const auto& candidate : curveExtrema(it.Key())) {
                        left = std::min(left,candidate.point.X());
                        points.append(candidate.point);
                    }
                }
            }
            points.removeIf([&](const gp_Pnt& p){return p.X() > left + 1.e-5;});
            QVERIFY(points.size() >= 2);
            const auto ends = std::minmax_element(points.cbegin(),points.cend(),
                [](const auto& a,const auto& b){return a.Z() < b.Z();});
            QVERIFY(ends.second->Z() > ends.first->Z() + 1.e-5);
            const auto nearest = [&](gp_Pnt p) {
                for (const auto& q : std::as_const(points))
                    if (std::abs(q.Z()-p.Z()) < 1.e-5 && q.Y() > p.Y()) p = q;
                return p;
            };
            const auto a = nearest(*ends.first), b = nearest(*ends.second);
            QCOMPARE(panel->pointSource(),SnapKind::Auto);
            pick(a,a,SnapKind::Extremum);
            pick(b,b,SnapKind::Extremum);
            QVERIFY(panel->result().ok());
            choose(SnapKind::Extremum);
            pick(a,a,SnapKind::Extremum);
            pick(b,b,SnapKind::Extremum);
            QVERIFY(panel->result().ok());
            QVERIFY(std::abs(panel->result().value - a.Distance(b)) < 1.e-5);
            QVERIFY(panel->resultText().contains("曲线极点"));
            // Independently check the X support of the underlying circle,
            // and distinguish these locations from existing CAD vertices.
            const auto circleA = BRepAdaptor_Curve(TopoDS::Edge(panel->first().shape)).Circle();
            const auto circleB = BRepAdaptor_Curve(TopoDS::Edge(panel->second().shape)).Circle();
            const auto minX = [](const gp_Circ& c) {
                const auto& d = c.Axis().Direction();
                return c.Location().X()-c.Radius()*std::hypot(d.Y(),d.Z());
            };
            QVERIFY(std::abs(a.X()-minX(circleA)) < 1.e-5 && std::abs(b.X()-minX(circleB)) < 1.e-5);
            for (const auto& node : v->document()->nodes) {
                if (!node.measurementGeometry) continue;
                for (TopTools_MapOfShape::Iterator it(*node.measurementGeometry); it.More(); it.Next()) {
                    if (it.Key().ShapeType() != TopAbs_VERTEX) continue;
                    const auto p = BRep_Tool::Pnt(TopoDS::Vertex(it.Key()));
                    QVERIFY(p.Distance(a) > .001 && p.Distance(b) > .001);
                }
            }
            choose(SnapKind::CircleCenter);
            pick(a,circleA.Location(),SnapKind::CircleCenter);
            pick(b,circleB.Location(),SnapKind::CircleCenter);
            QVERIFY(panel->result().ok());
            QVERIFY(std::abs(panel->result().value-circleA.Location().Distance(circleB.Location())) < 1.e-5);
            w.close();
            return;
        }
        QCOMPARE(panel->pointSource(),SnapKind::Auto);
        const gp_Pnt a(20.,30.,8.), rim(20.,33.25,8.), b(100.,30.,8.);
        const double diagonal = 3.25/std::sqrt(2.);
        pick({20.+diagonal,30.+diagonal,8.},a,SnapKind::CircleCenter);
        QVERIFY(info->text().contains("R3.25"));
        pick(rim,rim,SnapKind::Extremum);
        QVERIFY(panel->result().ok() && std::abs(panel->result().value-3.25)<1.e-7);
        pick({60.,0.,8.},{60.,0.,8.},SnapKind::Midpoint);
        pick({0.,60.,8.},{0.,60.,8.},SnapKind::Original);
        QVERIFY(panel->result().ok());
        choose(SnapKind::CircleCenter);
        saveFrame(dock->grab().toImage(),"measure-circle");
        moveTo(v,v->project({60.,0.,8.}).toPoint());
        QVERIFY(!v->hovered().valid()); // A straight edge must not compete.
        pick(rim,a,SnapKind::CircleCenter);
        QVERIFY(info->text().contains("圆心"));
        saveFrame(v->currentFrame(),"F01-center");
        choose(SnapKind::Original);
        QVERIFY(panel->first().snap == SnapKind::CircleCenter);
        const gp_Pnt mid(60.,0.,8.);
        pick(mid,mid,SnapKind::Midpoint);
        QVERIFY(panel->result().ok() && std::abs(panel->result().value-50.) < 1.e-7);
        QVERIFY(panel->resultText().contains("A   圆心") && panel->resultText().contains("B   线段中点"));
        choose(SnapKind::CircleCenter);
        pick(rim,a,SnapKind::CircleCenter);
        pick({100.,33.25,8.},b,SnapKind::CircleCenter);
        QVERIFY(panel->result().ok() && std::abs(panel->result().value-80.) < 1.e-7);
        choose(SnapKind::Extremum);
        moveTo(v,v->project({20.,30.,8.}).toPoint());
        QVERIFY(!v->hovered().valid());
        pick(rim,rim,SnapKind::Extremum);
        QVERIFY(info->text().contains("曲线极点"));
        saveFrame(v->currentFrame(),"F01-extremum");
        choose(SnapKind::CircleCenter);
        pick(rim,a,SnapKind::CircleCenter);
        QVERIFY(panel->result().ok() && std::abs(panel->result().value-3.25) < 1.e-7);
        mode->setCurrentIndex(mode->findData(int(MeasureMode::PointPlane)));
        choose(SnapKind::CircleCenter);
        pick(rim,a,SnapKind::CircleCenter);
        QCOMPARE(v->pickType(),TopAbs_FACE);
        QVERIFY(!snap->isEnabled());
        v->setOrientation(Orientation::Back);
        QTest::mouseClick(v,Qt::LeftButton,{},v->project({60.,30.,0.}).toPoint());
        QVERIFY(panel->result().ok() && std::abs(panel->result().value-8.) < 1.e-7);
        QVERIFY(snap->isEnabled() && panel->pointSource() == SnapKind::CircleCenter);
        dock->hide();
        dock->show();
        QTRY_VERIFY(panel->active() && panel->pointSource() == SnapKind::Auto);
        w.close();
    }
    void constructionTools() {
        MainWindow w;
        w.resize(1250,790);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        auto* panel = w.findChild<MeasurePanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* tools = w.findChild<QToolButton*>("measureGuides");
        auto* bar = w.findChild<QWidget*>("guideTools");
        auto* items = w.findChild<QComboBox*>("guideList");
        auto* current = w.findChild<QCheckBox*>("currentGuidesOnly");
        QVERIFY(panel && dock && mode && tools && !tools->menu() && bar && items && current);
        QSignalSpy opened(&w,&MainWindow::opened);
        w.openFile(QDir(RCV_FIXTURES).filePath("F01_mount.step"));
        QTRY_COMPARE(opened.size(),1);
        dock->show();
        QTRY_VERIFY(panel->active() && tools->isEnabled());
        QVERIFY(!bar->isVisible());
        QTest::mouseClick(tools,Qt::LeftButton);
        QTRY_VERIFY(bar->isVisible() && bar->height() > 0 && !items->isEnabled());
        QTest::qWait(100);
        saveFrame(dock->grab().toImage(),"measure-guides-empty");
        const auto run = [&](const QString& name) {
            auto* button = bar->findChild<QToolButton*>(name);
            QVERIFY2(button && button->isEnabled() && button->isVisible(),qPrintable(name));
            QTest::mouseClick(button,Qt::LeftButton);
        };
        const auto selectGuide = [&](int id) {
            items->setCurrentIndex(items->findData(id));
            QCOMPARE(items->currentData().toInt(),id);
        };
        const auto begin = [&](SnapKind kind) {
            const auto id = "addGuide"+QString::number(int(kind));
            run(id);
            QCOMPARE(panel->pointSource(),kind);
            QVERIFY(bar->findChild<QToolButton*>(id)->isChecked());
        };
        const auto click = [&](gp_Pnt p) {
            QTest::mouseClick(v,Qt::LeftButton,{},v->project(p).toPoint());
        };
        v->setOrientation(Orientation::Front);
        const gp_Pnt corner(0.,0.,8.), rim(20.,33.25,8.);
        click(corner);
        begin(SnapKind::TangentLine);
        moveTo(v,v->project(rim).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(v->hovered().aligned,1000);
        click(rim);
        QCOMPARE(panel->mode(),MeasureMode::PointLine);
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QVERIFY(std::abs(panel->result().value-33.25)<1.e-6);
        QCOMPARE(panel->guides().size(),1);
        saveFrame(v->captureFrame(),"F01-tangent-line");
        begin(SnapKind::SurfacePoint);
        run("cancelGuide");
        QVERIFY(!panel->previewingGuide() && panel->result().ok());
        begin(SnapKind::SurfacePoint);
        QVERIFY(panel->escape());
        QVERIFY(panel->result().ok());
        QVERIFY(panel->escape());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        v->setOrientation(Orientation::Iso);
        // Pick the inner wall of a hole through its front opening.
        const gp_Pnt wall(16.75,30.,6.5);
        begin(SnapKind::SurfacePoint);
        QTest::qWait(180);
        moveTo(v,v->project(wall).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(v->hovered().valid(),1500);
        const auto hover = v->hovered();
        QVERIFY(matchesSupport(hover.shape,FaceUse::Cylinder));
        const auto contact = snappedPoint(hover);
        QVERIFY(contact && std::abs(contact->X()-16.75)<1.e-6);
        click(wall);
        QCOMPARE(panel->guides().size(),2);
        QVERIFY(panel->first().snap==SnapKind::SurfacePoint);
        QVERIFY(items->isEnabled() && items->currentText().contains("P2"));
        const auto viewRect = v->geometry();
        saveFrame(dock->grab().toImage(),"measure-guides");
        begin(SnapKind::AxisLine);
        auto* value = panel->findChild<QLabel*>("measureValue");
        auto* prompt = panel->findChild<QLabel*>("measureStep");
        QVERIFY(value && prompt && value->text().contains("轴线") && prompt->text().contains("圆柱"));
        QTRY_VERIFY(value->geometry().right() < prompt->geometry().left());
        QCOMPARE(v->geometry(),viewRect);
        saveFrame(dock->grab().toImage(),"measure-guides-axis");
        click(wall);
        QCOMPARE(panel->mode(),MeasureMode::PointLine);
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QVERIFY(std::abs(panel->result().value-3.25)<1.e-6);
        begin(SnapKind::TangentPlane);
        moveTo(v,v->project(wall).toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(v->hovered().valid(),1000);
        saveFrame(v->currentFrame(),"F01-plane-preview");
        click(wall);
        QCOMPARE(panel->mode(),MeasureMode::PointPlane);
        QCOMPARE(panel->first().snap,SnapKind::TangentPlane);
        v->setOrientation(Orientation::Front);
        click(corner);
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QVERIFY(std::abs(panel->result().value-16.75)<1.e-6);
        QVERIFY(panel->resultText().contains("F4") && panel->resultText().contains("切平面"));
        saveFrame(v->captureFrame(),"F01-tangent-plane");
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        selectGuide(2);
        run("useGuide");
        QCOMPARE(v->pickType(),TopAbs_VERTEX);
        QCOMPARE(panel->first().snap,SnapKind::SurfacePoint);
        click(corner);
        QVERIFY2(panel->result().ok(),qPrintable(panel->result().error));
        QVERIFY(panel->result().a.Distance(*contact)<1.e-6);
        QVERIFY(std::abs(panel->result().value-contact->Distance(corner))<1.e-6);
        saveFrame(v->captureFrame(),"F01-contact-distance");
        v->setOrientation(Orientation::Iso);
        begin(SnapKind::NormalLine);
        click(wall);
        QCOMPARE(panel->guides().size(),5);
        selectGuide(2);
        run("useGuide");
        QVERIFY(panel->result().ok());
        QVERIFY(panel->result().value<1.e-6);
        run("guidePointPlane");
        QCOMPARE(panel->first().snap,SnapKind::TangentPlane);
        QCOMPARE(panel->first().parameter,hover.parameter);
        QCOMPARE(panel->first().v,hover.v);
        QCOMPARE(panel->guides().size(),6);
        saveFrame(v->captureFrame(),"F01-guide-reuse");
        dock->hide();
        dock->show();
        QTRY_VERIFY(panel->active());
        QCOMPARE(panel->guides().size(),6);
        selectGuide(1);
        run("useGuide");
        QCOMPARE(panel->first().snap,SnapKind::TangentLine);
        QTest::mouseClick(current,Qt::LeftButton);
        QCOMPARE(panel->visibleGuides().size(),1);
        selectGuide(2);
        for (int width : {670,470,1250}) {
            w.resize(width,700);
            QTest::qWait(100);
            QVERIFY(panel->rect().contains(bar->geometry()));
            for (auto* button : bar->findChildren<QToolButton*>()) {
                const QRect box(button->mapTo(bar,QPoint()),button->size());
                QVERIFY2(bar->rect().contains(box),qPrintable(button->objectName()));
            }
            QCOMPARE(items->currentData().toInt(),2);
            saveFrame(dock->grab().toImage(),"measure-guides-"+QString::number(width));
        }
        run("guidePointNormal");
        QCOMPARE(panel->first().snap,SnapKind::NormalLine);
        QCOMPARE(panel->first().parameter,hover.parameter);
        QCOMPARE(panel->first().v,hover.v);
        run("deleteGuide");
        QCOMPARE(items->count(),6);
        QVERIFY(!panel->first().valid());
        begin(SnapKind::TangentPlane);
        QTest::mouseClick(tools,Qt::LeftButton);
        QVERIFY(!panel->previewingGuide() && !bar->isVisible());
        QTest::mouseClick(tools,Qt::LeftButton);
        selectGuide(2);
        panel->onHidden({hover.node});
        QVERIFY(items->currentText().contains("已隐藏"));
        QVERIFY(!bar->findChild<QToolButton*>("useGuide")->isEnabled());
        panel->onHidden({});
        run("useGuide");
        QCOMPARE(panel->first().guideId,2);
        run("guidePointPlane");
        QCOMPARE(panel->first().snap,SnapKind::TangentPlane);
        QVERIFY(!panel->second().valid() && !panel->result().ok());
        QCOMPARE(panel->pickType(),TopAbs_VERTEX);
        begin(SnapKind::SurfacePoint);
        run("addGuide"+QString::number(int(SnapKind::SurfacePoint)));
        QVERIFY(!panel->previewingGuide());
        panel->setClipped(true);
        QVERIFY(!bar->isVisible() && !tools->isEnabled());
        panel->setClipped(false);
        QTest::mouseClick(tools,Qt::LeftButton);
        run("clearGuides");
        QVERIFY(panel->guides().isEmpty() && !panel->first().valid() && !items->isEnabled());
        w.close();
    }
    void measurement() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* panel = w.findChild<MeasurePanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* target = w.findChild<QComboBox*>("measureTarget");
        QVERIFY(panel && dock && mode && target);
        QSignalSpy opened(&w,&MainWindow::opened);
        const QDir fixtures(RCV_FIXTURES);
        const auto load = [&](const QString& name, int n){
            w.replaceFile(fixtures.filePath(name));
            QTRY_COMPARE(opened.size(),n);
            dock->show();
            QTRY_VERIFY(panel->active());
            QTest::qWait(100);
            v->setOrientation(Orientation::Front);
        };
        auto choose = [&](MeasureMode m){
            mode->setCurrentIndex(mode->findData(int(m)));
            QCOMPARE(panel->mode(),m);
        };
        auto pick = [&](gp_Pnt p){
            auto pt = v->project(p).toPoint();
            QVERIFY(v->rect().contains(pt));
            if (v->navigationLayout().contains(pt)) {
                moveTo(v,pt);
                QVERIFY(!v->hovered().valid());
                const auto center = v->rect().center();
                drag(v,center,center + QPoint(-135,115),Qt::RightButton,{});
                pt = v->project(p).toPoint();
                QVERIFY(v->rect().contains(pt));
                QVERIFY(!v->navigationLayout().contains(pt));
            }
            moveTo(v,pt);
            QVERIFY2(v->hovered().valid(), qPrintable(QString("no hover at %1,%2").arg(pt.x()).arg(pt.y())));
            QTest::mouseClick(v,Qt::LeftButton,{},pt);
        };
        auto expect = [&](double n){
            const auto& r = panel->result();
            qInfo().noquote() << panel->resultText();
            QVERIFY2(r.ok(),qPrintable(r.error));
            QVERIFY2(std::abs(r.value - n)<.001,qPrintable(QString("measured %1 vs %2").arg(r.value).arg(n)));
        };
        load("F01_mount.step",1);
        auto* snap = w.findChild<QComboBox*>("measureSnap");
        const auto centers = [&] {
            choose(MeasureMode::VertexDistance);
            snap->setCurrentIndex(snap->findData(int(SnapKind::CircleCenter)));
        };
        centers();
        pick({20.,33.25,8.});
        QVERIFY(panel->findChild<QLabel*>("measureStep")->text().contains("Ø6.50"));
        pick({100.,33.25,8.});
        expect(80.);
        QCOMPARE(panel->result().diameterA, 6.5);
        QCOMPARE(panel->result().diameterB, 6.5);
        QCOMPARE(panel->result().delta[0],80.);
        QCOMPARE(panel->result().a.Z(),8.);
        QCOMPARE(panel->result().b.Z(),8.);
        saveFrame(v->currentFrame(),"F01-pitch");
        auto old = panel->first();
        v->setOrientation(Orientation::Iso);
        v->zoom(.76);
        v->setEdges(false);
        expect(80.);
        v->setEdges(true);
        v->setOrientation(Orientation::Front);
        choose(MeasureMode::Minimum);
        target->setCurrentIndex(target->findData(int(TopAbs_EDGE)));
        pick({20.,33.25,8.});
        pick({100.,33.25,8.});
        expect(73.5);
        centers();
        pick({20.,33.25,8.});
        v->setOrientation(Orientation::Back);
        pick({100.,33.25,0.});
        expect(std::sqrt(6464.));
        QCOMPARE(panel->result().delta[2],-8.);
        QCOMPARE(panel->annotations().front().axisLabels[2], QString("ΔZ  8.00 mm"));
        saveFrame(v->captureFrame(),"F01-cross-height");
        choose(MeasureMode::VertexDistance);
        snap->setCurrentIndex(snap->findData(int(SnapKind::Auto)));
        pick({0.,0.,0.});
        v->setOrientation(Orientation::Front);
        pick({120.,60.,8.});
        expect(std::sqrt(18064.));
        v->setOrientation(Orientation::Iso);
        const auto live = v->captureFrame();
        saveFrame(live,"F01-dimensions");
        // Sample projected segments away from leaders. A label, painted axis
        // widget or sidebar alone must not satisfy the 3D dimension check.
        auto colored = [&](gp_Pnt anchor, int axis) {
            const auto p = v->project(anchor);
            const auto [x, y] = v->pixelMap().toPixel(p.x(), p.y());
            for (int i = x-4; i <= x+4; ++i) for (int j = y-4; j <= y+4; ++j) {
                if (!live.valid(i, j)) continue;
                const auto c = live.pixelColor(i,j);
                const int rgb[] = {c.red(), c.green(), c.blue()};
                if (rgb[axis] > 120 && rgb[axis] > 55 + std::max(rgb[(axis+1)%3], rgb[(axis+2)%3]))
                    return true;
            }
            return false;
        };
        QVERIFY(colored({40.,0.,0.}, 0));
        QVERIFY(colored({120.,20.,0.}, 1));
        QVERIFY(colored({120.,60.,4.}, 2));
        const auto precision = w.findChild<QSpinBox*>("measurePrecision");
        QVERIFY(precision);
        precision->setValue(4);
        QVERIFY(v->captureFrame() != live);
        precision->setValue(2);
        QCOMPARE(v->captureFrame(),live);
        w.findChild<QPushButton*>("measureSwap")->click();
        QCOMPARE(panel->result().delta[0],-120.);
        QCOMPARE(panel->annotations().front().axisLabels[0], QString("ΔX  120.00 mm"));
        const auto swapped = v->captureFrame();
        QVERIFY(swapped != live);
        saveFrame(swapped,"F01-reversed");
        v->setOrientation(Orientation::Front);
        choose(MeasureMode::PointPlane);
        pick({120.,60.,8.});
        v->setOrientation(Orientation::Back);
        pick({50.,30.,0.});
        expect(8.);
        saveFrame(v->captureFrame(),"F01-normal");
        load("F02_platform.stp",2);
        choose(MeasureMode::Minimum);
        target->setCurrentIndex(target->findData(int(TopAbs_SOLID)));
        pick({100.,25.,28.});
        pick({100.,70.,28.});
        expect(15.);
        saveFrame(v->captureFrame(),"F02-gap");
        const auto originalGap = panel->result();
        auto* swap = w.findChild<QPushButton*>("measureSwap");
        swap->click();
        QCOMPARE(panel->result().value, originalGap.value);
        QCOMPARE(panel->result().a.Distance(originalGap.b), 0.);
        QCOMPARE(panel->result().b.Distance(originalGap.a), 0.);
        for (int i = 0; i < 3; ++i)
            QCOMPARE(panel->result().delta[i], -originalGap.delta[i]);
        swap->click();
        // Visibility changes reduce a tree selection, but are not a new pick.
        auto* tree = w.findChild<QTreeView*>("assemblyTree");
        auto* assembly = w.findChild<AssemblyPanel*>();
        QVERIFY(tree && assembly);
        const int low = panel->first().node, high = panel->second().node;
        QVERIFY(panel->escape());
        assembly->selectFromView({low});
        const auto rowA = tree->currentIndex();
        assembly->selectFromView({high});
        const auto rowB = tree->currentIndex();
        QVERIFY(rowA.isValid() && rowB.isValid());
        tree->selectionModel()->select(rowA,QItemSelectionModel::ClearAndSelect);
        QCOMPARE(panel->first().node,low);
        tree->selectionModel()->select(rowB,QItemSelectionModel::Select);
        QCOMPARE(assembly->selectedLeaves().size(),2);
        QVERIFY(tree->model()->setData(rowA,Qt::Unchecked,Qt::CheckStateRole));
        QCOMPARE(assembly->selectedLeaves(),QSet<int>{high});
        QCOMPARE(panel->first().node,-1);
        QVERIFY(!panel->result().ok());
        assembly->showAll();
        load("F03_inch.step",3);
        choose(MeasureMode::EdgeLength);
        panel->acceptPick(old);
        QVERIFY(!panel->result().ok());
        pick({25.4,0.,12.7});
        expect(50.8);
        load("F04_wedge.step",4);
        choose(MeasureMode::PlaneAngle);
        pick({20.,15.,30.});
        v->setOrientation(Orientation::Back);
        pick({20.,15.,0.});
        expect(45.);
        QVERIFY(panel->escape());
        pick({20.,15.,0.});
        v->setOrientation(Orientation::Front);
        pick({20.,15.,30.});
        expect(45.);
        w.close();
    }
    void review() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* panel = w.findChild<MeasurePanel*>();
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* add = w.findChild<QPushButton*>("measurePin");
        auto* remove = w.findChild<QPushButton*>("measureDeletePin");
        auto* clear = w.findChild<QPushButton*>("measureClearPins");
        auto* save = w.findChild<QAction*>("exportPng");
        QVERIFY(panel && assembly && dock && mode && add && remove && clear && save);
        QSignalSpy opened(&w,&MainWindow::opened), failed(&w,&MainWindow::openFailed);
        const QDir fixtures(RCV_FIXTURES);
        w.openFile(fixtures.filePath("F01_mount.step"));
        QTRY_COMPARE(opened.size(),1);
        dock->show();
        QTRY_VERIFY(panel->active());
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        const auto pick = [v](gp_Pnt p){
            QTest::mouseClick(v,Qt::LeftButton,{},v->project(p).toPoint());
        };
        const auto a = gp_Pnt(20.,33.25,8.), b = gp_Pnt(100.,33.25,8.);
        const auto start = v->project(a);
        const auto clean = v->captureFrame();
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        auto* centers = w.findChild<QComboBox*>("measureSnap");
        centers->setCurrentIndex(centers->findData(int(SnapKind::CircleCenter)));
        pick(a);
        pick(b);
        QVERIFY(panel->result().ok());
        QCOMPARE(panel->result().value,80.);
        add->click();
        QCOMPARE(panel->pins().size(),1);
        QVERIFY(!panel->result().ok());
        qInfo() << "pinned" << v->diagnostic();
        const auto pinned = v->captureFrame();
        QVERIFY(pinned != clean);
        saveFrame(pinned,"F01-one-pin");
        v->fit();
        QVERIFY(QLineF(start,v->project(a)).length() < 1.);
        centers->setCurrentIndex(centers->findData(int(SnapKind::Extremum)));
        pick(a);
        centers->setCurrentIndex(centers->findData(int(SnapKind::CircleCenter)));
        pick(a);
        QCOMPARE(panel->result().value,3.25);
        add->click();
        QCOMPARE(panel->pins().size(),2);
        moveTo(v,v->project(a).toPoint());
        QVERIFY(v->hovered().valid());
        const auto two = v->captureFrame();
        QVERIFY(!v->hovered().valid());
        QVERIFY(two != pinned);
        saveFrame(two,"F01-two-pins");
        v->setOrientation(Orientation::Iso);
        v->zoom(.83);
        QTest::qWait(80);
        auto rotated = v->captureFrame();
        saveFrame(rotated,"F01-rotated");
        QVERIFY(rotated != two);
        assembly->selectFromView({0});
        assembly->hideSelected();
        QVERIFY(!panel->pins()[0].visible && !panel->pins()[1].visible);
        assembly->showAll();
        QVERIFY(panel->pins()[0].visible && panel->pins()[1].visible);
        remove->click();
        QCOMPARE(panel->pins().size(),1);
        QCOMPARE(panel->pins().front().id,1);
        v->setOrientation(Orientation::Front);
        qInfo() << "restored" << v->diagnostic();
        const auto restoredFrame = v->captureFrame();
        saveFrame(restoredFrame,"F01-restored-pin");
        QCOMPARE(restoredFrame,pinned);

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        auto path = temp.filePath("安装板_视图.png");
        // Drive the actual dialogs and confirm the final image contains the pin.
        auto dialog = [&](bool accept){ driveSave(w,save,path,accept); };
        dialog(false);
        QVERIFY(!QFileInfo::exists(path));
        dialog(true);
        auto saved = QImage(path).convertToFormat(pinned.format());
        QCOMPARE(saved.size(), backingSize(v->winId()));
        QCOMPARE(saved,pinned);
        qInfo() << "saved pin PNG" << saved.size() << v->diagnostic();
        auto answer = [&](QMessageBox::ButtonRole role) {
            onDialog<QMessageBox>(w,[role](QMessageBox* box){
                for (auto* button : box->buttons()) {
                    if (box->buttonRole(button) == role) {
                        button->click();
                        return;
                    }
                }
                box->reject();
                QFAIL("expected confirmation button");
            });
        };
        v->setOrientation(Orientation::Iso);
        answer(QMessageBox::RejectRole);
        dialog(true);
        QCOMPARE(QImage(path).convertToFormat(pinned.format()),pinned);
        answer(QMessageBox::YesRole);
        dialog(true);
        QCOMPARE(QImage(path).convertToFormat(pinned.format()),v->captureFrame());

        w.openFile(fixtures.filePath("F08_invalid.stp"));
        QTRY_COMPARE(failed.size(),1);
        QCOMPARE(panel->pins().size(),1);
        answer(QMessageBox::RejectRole);
        QVERIFY(!w.close());
        QCOMPARE(panel->pins().size(),1);
        answer(QMessageBox::RejectRole);
        w.replaceFile(fixtures.filePath("F03_inch.step"));
        QTRY_VERIFY(!w.loading());
        QCOMPARE(opened.size(),1);
        QCOMPARE(panel->pins().size(),1);
        clear->click();
        QVERIFY(panel->pins().empty());
        v->setOrientation(Orientation::Front);
        QCOMPARE(v->captureFrame(),clean);
        pick(a);
        pick(b);
        add->click();
        QCOMPARE(panel->pins().size(),1);
        answer(QMessageBox::DestructiveRole);
        w.replaceFile(fixtures.filePath("F03_inch.step"));
        QTRY_COMPARE(opened.size(),2);
        QVERIFY(panel->pins().empty());
        w.close();
    }
#ifdef RCV_BEARING_DEMO
    void bearingAssembly() {
        MainWindow w;
        w.resize(1160, 780);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        QSignalSpy opened(&w, &MainWindow::opened);
        w.openFile(QString::fromUtf8(RCV_BEARING_DEMO));
        QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 30000);
        const auto doc = v->document();
        const auto leaves = std::ranges::count_if(doc->nodes, [](const auto& n){ return !n.shape.IsNull(); });
        const auto& bounds = doc->bounds;
        qInfo() << "Bearing instances" << leaves << "spans (mm)"
                << bounds.span(0) << bounds.span(1) << bounds.span(2);
        QCOMPARE(leaves, 39);
        QVERIFY(std::abs(bounds.span(0) - 220.) < .01);
        QVERIFY(std::abs(bounds.span(1) - 143.) < .01);
        QVERIFY(std::abs(bounds.span(2) - 108.5) < .01);
        v->setOrientation(Orientation::Iso);
        saveFrame(v->captureFrame(), "bearing");

        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* panel = w.findChild<MeasurePanel*>();
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* snap = w.findChild<QComboBox*>("measureSnap");
        QVERIFY(dock && panel && mode && snap);
        dock->show();
        QTRY_VERIFY(panel->active());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::VertexDistance)));
        snap->setCurrentIndex(snap->findData(int(SnapKind::CircleCenter)));
        v->setOrientation(Orientation::Top);
        // Project a point on each front counterbore rim. All dimensions below
        // come from the two actual GUI picks after the STEP round trip.
        for (double x : {-92., 92.}) {
            const auto p = v->project({x, 12., 41.}).toPoint();
            QVERIFY(v->rect().contains(p));
            moveTo(v, p);
            QCOMPARE(v->hovered().snap, SnapKind::CircleCenter);
            QTest::mouseClick(v, Qt::LeftButton, {}, p);
        }
        const auto& result = panel->result();
        QVERIFY2(result.ok(), qPrintable(result.error));
        qInfo() << "Bearing counterbores (mm)" << result.diameterA << result.diameterB
                << "pitch (mm)" << result.value;
        QVERIFY(std::abs(result.diameterA - 20.) < .001);
        QVERIFY(std::abs(result.diameterB - 20.) < .001);
        QVERIFY(std::abs(result.value - 184.) < .001);
        saveFrame(v->captureFrame(), "bearing-pitch");
        dock->hide();
        auto* clip = w.findChild<QDockWidget*>("clipDock");
        auto* plane = w.findChild<QComboBox*>("clipPlane");
        auto* pos = w.findChild<QDoubleSpinBox*>("clipPosition");
        auto* flip = w.findChild<QCheckBox*>("clipFlip");
        QVERIFY(clip && plane && pos && flip);
        clip->show();
        QTRY_VERIFY(v->clipped());
        plane->setCurrentIndex(plane->findData(1));
        QCOMPARE(plane->currentText(), QString("XZ"));
        pos->setValue(81.);
        QCOMPARE(pos->value(), 81.);
        v->setOrientation(Orientation::Iso);
        const auto above = v->captureFrame();
        flip->click();
        const auto below = v->captureFrame();
        QVERIFY(!above.isNull() && !below.isNull() && above != below);
        saveFrame(below, "bearing-section");
        QVERIFY(w.close());
    }
#endif
    void section() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* panel = w.findChild<MeasurePanel*>();
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* clip = w.findChild<QDockWidget*>("clipDock");
        auto* plane = w.findChild<QComboBox*>("clipPlane");
        auto* pos = w.findChild<QDoubleSpinBox*>("clipPosition");
        auto* flip = w.findChild<QCheckBox*>("clipFlip");
        auto* reset = w.findChild<QPushButton*>("clipReset");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* target = w.findChild<QComboBox*>("measureTarget");
        QVERIFY(panel && assembly && dock && clip && plane && pos && flip && reset && mode && target);
        QSignalSpy opened(&w,&MainWindow::opened);
        const QDir fixtures(RCV_FIXTURES);
        w.openFile(fixtures.filePath("F02_platform.stp"));
        QTRY_COMPARE(opened.size(),1);
        clip->show();
        QTRY_VERIFY(v->clipped());
        QTest::qWait(100);
        v->setOrientation(Orientation::Front);
        auto doc = v->document();
        QCOMPARE(pos->value(),14.);
        pos->setValue(12.);
        const auto sample = [v](const QImage& im, gp_Pnt p){
            const QPointF at = v->project(p);
            const auto [x,y] = v->pixelMap().toPixel(at.x(),at.y());
            return im.pixel(x,y);
        };
        auto upper = v->captureFrame();
        saveFrame(upper,"F02-above");
        const gp_Pnt plate(50.,30.,6.), a(100.,25.,28.), b(100.,70.,28.);
        const auto bg = upper.pixel(2,2);
        QCOMPARE(sample(upper,plate),bg);
        QVERIFY(sample(upper,a)!=bg && sample(upper,b)!=bg);
        const auto hit = v->project(a).toPoint();
        moveTo(v,hit);
        QTest::mouseClick(v,Qt::LeftButton,{},hit);
        QVERIFY(!v->hovered().valid() && v->selectedNodes().empty());
        flip->click();
        auto lower = v->captureFrame();
        saveFrame(lower,"F02-below");
        QVERIFY(sample(lower,plate)!=bg);
        QVERIFY(sample(lower,a)!=sample(upper,a));
        QCOMPARE(sample(lower,a),sample(lower,plate));
        QTest::mouseClick(v,Qt::LeftButton,{},hit);
        QVERIFY(!v->hovered().valid() && v->selectedNodes().empty());
        flip->click();
        const auto node = std::find_if(doc->nodes.cbegin(),doc->nodes.cend(), [](const auto& n){
            return !n.shape.IsNull() && n.bounds.min[2] > 12. && n.bounds.max[1] < 50.;
        });
        QVERIFY(node != doc->nodes.cend());
        int lowBlock = int(node - doc->nodes.cbegin());
        assembly->selectFromView({lowBlock});
        assembly->toggleTransparent();
        QVERIFY(v->transparency(lowBlock)>.6);
        const auto faded = v->captureFrame();
        QVERIFY(sample(faded,a)!=sample(upper,a));
        QCOMPARE(sample(faded,b),sample(upper,b));
        saveFrame(faded,"F02-clip-transparent");
        for (int i : {1,2,0}) {
            plane->setCurrentIndex(i);
            const auto axis = plane->currentData().toInt();
            QCOMPARE(pos->value(),(doc->bounds.min[axis]+doc->bounds.max[axis])*.5);
            pos->setValue(pos->minimum());
            flip->click();
            reset->click();
            QVERIFY(!flip->isChecked());
            QCOMPARE(pos->value(),(doc->bounds.min[axis]+doc->bounds.max[axis])*.5);
        }
        clip->hide();
        QVERIFY(!v->clipped());
        dock->show();
        QTRY_VERIFY(panel->active());
        QTest::qWait(100);
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Minimum)));
        target->setCurrentIndex(target->findData(int(TopAbs_SOLID)));
        v->setOrientation(Orientation::Front);
        // The transparent front block no longer intercepts a measurement.
        // Compare with the same plate at a location outside its projection.
        moveTo(v, v->project(plate).toPoint());
        const int platform = v->hovered().node;
        QVERIFY(platform >= 0 && platform != lowBlock);
        moveTo(v, v->project(a).toPoint());
        QCOMPARE(v->hovered().node, platform);
        for (auto p : {a,b}) QTest::mouseClick(v,Qt::LeftButton,{},v->project(p).toPoint());
        QVERIFY(panel->result().ok());
        QCOMPARE(panel->first().node, platform);
        QCOMPARE(panel->result().value, 10.);
        QVERIFY(panel->escape());
        assembly->selectFromView({lowBlock});
        assembly->toggleTransparent();
        QCOMPARE(v->transparency(lowBlock), 0.);
        for (auto p : {a,b}) QTest::mouseClick(v,Qt::LeftButton,{},v->project(p).toPoint());
        QVERIFY(panel->result().ok());
        QCOMPARE(panel->first().node, lowBlock);
        QCOMPARE(panel->result().value,15.);
        clip->show();
        QTRY_VERIFY(v->clipped());
        QVERIFY(panel->result().ok() && !mode->isEnabled());
        QCOMPARE(panel->result().value,15.);
        w.replaceFile(fixtures.filePath("F03_inch.step"));
        QTRY_COMPARE(opened.size(),2);
        QVERIFY(!v->clipped() && !clip->isVisible());
        QVERIFY(mode->isEnabled());
        w.close();
    }
#ifdef RCV_ENABLE_XT
    void xtImport() {
        // Use the same native open path for the synthetic sheet and an optional
        // local assembly. Keep the file name, model data and images out of logs.
        QTemporaryDir folder;
        auto path = qEnvironmentVariable("RCV_XT_FILE");
        const bool synthetic = path.isEmpty();
        if (synthetic) {
            QVERIFY(folder.isValid());
            path = folder.filePath("三角 片.X_T");
            QFile file(path);
            const auto bytes = xtSample();
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        }
        MainWindow w;
        auto* v = w.viewport();
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* panel = w.findChild<MeasurePanel*>();
        auto* measure = w.findChild<QToolButton*>("measureButton");
        QVERIFY(assembly && panel && measure);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        QTRY_VERIFY(v->ready());
        bool prompted = false;
        onDialog<QInputDialog>(w,[&](auto* dlg) {
            prompted = true;
            dlg->reject();
        });
        QSignalSpy opened(&w,&MainWindow::opened);
        QSignalSpy failed(&w,&MainWindow::openFailed);
        QElapsedTimer elapsed;
        elapsed.start();
        w.openFile(path);
        QTRY_VERIFY_WITH_TIMEOUT(!w.loading(),120000);
        QVERIFY(!prompted);
        QCOMPARE(failed.size(),0);
        QCOMPARE(opened.size(),1);
        const auto doc = v->document();
        QVERIFY(doc && doc->sourceFormat == "X_T" && doc->sourceUnit == "m" && doc->canMeasure());
        QCOMPARE(v->pickType(),TopAbs_SHAPE);
        QSignalSpy frames(v,&Viewport::frameDrawn);
        v->fit();
        QTRY_VERIFY(!frames.isEmpty());
        qInfo() << "X_T through first fitted frame (ms)" << elapsed.elapsed();

        // Try source vertices nearest the camera first. Shape selection may
        // miss a silhouette pixel, and dense assemblies may snap to a midpoint.
        QVector<gp_Pnt> points;
        for (const auto& part : doc->nodes) {
            if (!part.measurementGeometry) continue;
            for (TopTools_MapOfShape::Iterator it(*part.measurementGeometry); it.More(); it.Next())
                if (it.Key().ShapeType() == TopAbs_VERTEX)
                    points.append(BRep_Tool::Pnt(TopoDS::Vertex(it.Key())));
        }
        std::ranges::sort(points,std::greater{},[eye = v->camera().eye](const gp_Pnt& p){
            return p.X()*eye[0] + p.Y()*eye[1] + p.Z()*eye[2];
        });
        QSet<QPoint> tried;
        constexpr int maxAttempts = 100;
        for (const auto& p : std::as_const(points)) {
            const auto pos = v->project(p).toPoint();
            if (!v->rect().contains(pos) || tried.contains(pos)) continue;
            tried.insert(pos);
            QTest::mouseClick(v,Qt::LeftButton,{},pos);
            if (v->selected().valid() || tried.size() >= maxAttempts) break;
        }
        const auto selected = v->selected();
        QVERIFY(selected.valid() && selected.shape.IsSame(doc->nodes.at(selected.node).shape));
        QVERIFY(assembly->selectedLeaves() == QSet<int>{selected.node});
        QVERIFY(measure->isEnabled());
        frames.clear();
        QTest::mouseClick(measure,Qt::LeftButton);
        QTRY_VERIFY(panel->active() && !frames.isEmpty());
        QCOMPARE(panel->mode(),MeasureMode::VertexDistance);
        QCOMPARE(v->pickType(),TopAbs_VERTEX);
        QVector<gp_Pnt> picked;
        tried.clear(); // Opening the toolbar changes the projection.
        for (const auto& p : std::as_const(points)) {
            if (tried.size() >= maxAttempts) break;
            const auto pos = v->project(p).toPoint();
            if (!v->rect().contains(pos) || tried.contains(pos)) continue;
            if (!picked.isEmpty() && QLineF(pos,v->project(picked.first())).length() < 16.) continue;
            tried.insert(pos);
            moveTo(v,pos);
            // Hover is coalesced on large models. Wait for the new target
            // rather than accepting a stale hover from the first input.
            if (!QTest::qWaitFor([&]{
                    const auto hit = v->hovered();
                    return hit.valid() && !hit.shape.IsSame(panel->first().shape);
                }, 100)) continue;
            const auto hit = v->hovered();
            QVERIFY(hit.isMidpoint() || hit.shape.ShapeType() == TopAbs_VERTEX);
            const auto point = hit.isMidpoint() ? segmentMidpoint(hit.shape)
                : std::optional{BRep_Tool::Pnt(TopoDS::Vertex(hit.shape))};
            QVERIFY(point && QLineF(pos,v->project(*point)).length() < 10.);
            QTest::mouseClick(v,Qt::LeftButton,{},pos);
            const auto input = picked.isEmpty() ? panel->first() : panel->second();
            QVERIFY(input.node == hit.node && input.shape.IsSame(hit.shape) && input.isMidpoint() == hit.isMidpoint());
            picked.append(*point);
            if (picked.size() == 2) break;
        }
        QCOMPARE(picked.size(),2);
        const auto& result = panel->result();
        QVERIFY(result.ok() && result.mode == MeasureMode::VertexDistance && result.value > 0.);
        QVERIFY(std::abs(picked.first().Distance(picked.last()) - result.value) < 1.e-7);
        QVERIFY(panel->firstExactNs() > 0);
        auto* timingAction = w.findChild<QAction*>("stepStats");
        QVERIFY(timingAction && timingAction->isEnabled());
        QString summary, detail;
        onDialog<QMessageBox>(w,[&](QMessageBox* report) {
            summary = report->informativeText();
            detail = report->detailedText();
            report->accept();
        });
        timingAction->trigger();
        QVERIFY(summary.contains("并发峰值") && detail.contains("首轮") &&
                detail.contains("动态上限") && detail.contains("首次成功精测计算"));
        if (synthetic) saveFrame(v->captureFrame(), "xt-triangle-measure");
        auto* mode = panel->findChild<QComboBox*>("measureMode");
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Bounds)));
        QCOMPARE(panel->selection(), QSet<int>{selected.node});
        QCOMPARE(v->selectedNodes(), panel->selection());
        auto* scope = panel->findChild<QComboBox*>("measureScope");
        if (!doc->complete) {
            scope->setCurrentIndex(1);
            QCOMPARE(panel->result().category, "display_approx");
            v->clearSelection();
            QVERIFY(panel->selection().isEmpty());
            QCOMPARE(panel->result().category, "display_approx");
            QVERIFY(panel->resultText().contains("忽略缺面"));
            scope->setCurrentIndex(0);
            QVERIFY(!panel->result().ok());
        } else {
            QVERIFY(panel->result().ok());
        }
        w.close();
    }
    void xtUnits() {
        QTemporaryDir folder;
        QVERIFY(folder.isValid());
        const auto path = folder.filePath("unit.X_T");
        QFile file(path);
        const auto bytes = xtSample();
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        file.close();
        const auto cache = std::make_shared<StepCache>(folder.filePath("cache"));
        MainWindow w({}, systemMemory, cache);
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* button = w.findChild<QPushButton*>("xtUnitButton");
        auto* change = w.findChild<QAction*>("changeXtUnit");
        auto* reload = w.findChild<QAction*>("reloadModel");
        QVERIFY(button && change && reload && !button->isVisible() && !change->isVisible());
        QSignalSpy failed(&w,&MainWindow::openFailed);
        w.openFile(path);
        QTRY_VERIFY(!w.loading());
        QVERIFY(button->isVisible() && change->isVisible() && button->isEnabled() && change->isEnabled());
        auto verify = [&](const QString& unit, double span) {
            auto doc = v->document();
            QVERIFY(doc && doc->sourceUnit == unit && doc->internalUnit == "mm");
            QVERIFY(button->text().contains(unit + "…"));
            const auto box = measureBounds(*doc,{});
            QVERIFY(box.ok() && std::abs(box.bounds.span(0) - span) < 1e-7);
        };
        verify("m",30.);
        QCOMPARE(cache->entries().size(),1);
        QString previous;
        auto choose = [&](int index, bool byButton = false) {
            previous.clear();
            onDialog<QInputDialog>(w,[&previous,index](auto* dlg){
                previous = dlg->textValue();
                if (index < 0) return dlg->reject();
                dlg->setTextValue(dlg->comboBoxItems().at(index));
                dlg->accept();
            });
            if (byButton) button->click();
            else change->trigger();
        };
        choose(1,true);
        QVERIFY(previous.endsWith("(m)") && w.loading() && !change->isEnabled() && !button->isEnabled());
        QTRY_VERIFY(!w.loading());
        verify("mm",.03);
        QCOMPARE(cache->entries().size(),2);
        auto before = v->document();
        choose(-1);
        QVERIFY(previous.endsWith("(mm)") && !w.loading() && v->document() == before);
        choose(1);
        QVERIFY(!w.loading() && v->document() == before);
        reload->trigger();
        QTRY_VERIFY(!w.loading() && v->document() != before);
        verify("mm",.03);

        QVERIFY(v->document()->stepTimings.reused);

        // Another window, even for the same file, starts with the usual metre convention.
        w.openFile(path);
        QTRY_VERIFY(!w.loading());
        QPointer<MainWindow> other;
        for (auto* window : QApplication::topLevelWidgets()) {
            auto* model = qobject_cast<MainWindow*>(window);
            if (model && model->isVisible() && model != &w) other = model;
        }
        QVERIFY(other && other->viewport()->document()->sourceUnit == "m");
        QVERIFY(other->viewport()->document()->stepTimings.diskHit);
        verify("mm",.03);
        QVERIFY(other->close());
        QTRY_VERIFY(other.isNull());

        auto* panel = w.findChild<MeasurePanel*>();
        w.findChild<QDockWidget*>("measureDock")->show();
        QTRY_VERIFY(panel->active());
        auto* mode = w.findChild<QComboBox*>("measureMode");
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Bounds)));
        w.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel->pins().size(),1);
        before = v->document();
        onDialog<QMessageBox>(w,[](auto* dlg){ dlg->reject(); });
        choose(2);
        QTRY_VERIFY(!w.loading());
        QVERIFY(v->document() == before && panel->pins().size() == 1);
        w.findChild<QPushButton*>("measureClearPins")->click();
        choose(2);
        QTRY_VERIFY(!w.loading());
        verify("inch",.762);
        QCOMPARE(cache->entries().size(),3);
        before = v->document();
        choose(0);
        QVERIFY(previous.endsWith("(in)") && w.loading());
        w.cancelLoad();
        QTRY_VERIFY(!w.loading());
        QVERIFY(v->document() == before && failed.isEmpty());
        QVERIFY(file.rename(folder.filePath("moved.X_T")));
        choose(0);
        QTRY_VERIFY(!w.loading());
        QVERIFY(v->document() == before && failed.size() == 1);
        verify("inch",.762);
    }
#endif
    void exchange() {
        MainWindow w;
        w.show();
        QVERIFY(QTest::qWaitForWindowExposed(&w));
        auto* v = w.viewport();
        QTRY_VERIFY(v->ready());
        auto* panel = w.findChild<MeasurePanel*>();
        auto* assembly = w.findChild<AssemblyPanel*>();
        auto* dock = w.findChild<QDockWidget*>("measureDock");
        auto* clip = w.findChild<QDockWidget*>("clipDock");
        auto* mode = w.findChild<QComboBox*>("measureMode");
        auto* action = w.findChild<QAction*>("exportGlb");
        auto* info = w.findChild<QLabel*>("modelInfo");
        QVERIFY(panel && assembly && dock && mode && clip && action && info);
        QSignalSpy opened(&w,&MainWindow::opened);
        const QDir fixtures(RCV_FIXTURES);
        auto load = [&](const QString& name, int n){
            w.replaceFile(fixtures.filePath(name));
            QTRY_COMPARE(opened.size(),n);
            QTest::qWait(90);
            qInfo().noquote() << info->text();
            v->setOrientation(Orientation::Front);
        };
        load("F05_mount.igs",1);
        auto surfaces = v->document();
        QCOMPARE(surfaces->solids,0);
        QVERIFY(info->text().contains("无实体") && action->isEnabled());
        QCOMPARE(v->pickType(), TopAbs_SHAPE);
        QTest::mouseClick(v, Qt::LeftButton, {}, v->project({50.,30.,8.}).toPoint());
        QVERIFY(v->selected().valid());
        QVERIFY(w.findChild<QLabel*>("selectionInfo")->text().contains("结构"));
        dock->show();
        QTRY_VERIFY(panel->active());
        mode->setCurrentIndex(mode->findData(int(MeasureMode::Bounds)));
        QVERIFY(panel->result().ok() && panel->result().category=="brep");
        QVERIFY(std::abs(panel->result().bounds.span(0)-120.) < .01);
        saveFrame(v->captureFrame(),"F05");
        auto stl = [&](bool accept,int index){
            onDialog<QInputDialog>(w,[accept,index](auto* dlg){
                if (!accept) return dlg->reject();
                dlg->setTextValue(dlg->comboBoxItems().at(index));
                dlg->accept();
            });
            w.replaceFile(fixtures.filePath("F06_mount.stl"));
        };
        stl(false,0);
        QCOMPARE(surfaces.get(),v->document().get());
        QVERIFY(!w.loading());
        stl(true,0);
        QTRY_COMPARE(opened.size(),2);
        auto mesh = [&](const QString& id) {
            dock->show();
            QTRY_VERIFY(panel->active());
            QTest::qWait(100);
            v->setOrientation(Orientation::Front);
            qInfo().noquote() << info->text();
            QVERIFY(v->document()->meshOnly() && action->isEnabled());
            QCOMPARE(v->pickType(), TopAbs_SHAPE);
            QTemporaryDir folder;
            QVERIFY(folder.isValid());
            const auto path = folder.filePath(id + "_converted.glb");
            driveSave(w, action, path, true);
            const auto roundtrip = importModel(path, 88);
            QVERIFY2(roundtrip.document && roundtrip.document->meshOnly(), qPrintable(roundtrip.error));
            QVERIFY(std::abs(roundtrip.document->bounds.span(0) - v->document()->bounds.span(0)) < .05);
            QCOMPARE(panel->mode(),MeasureMode::Bounds);
            QVERIFY(!mode->isEnabled());
            QVERIFY(panel->result().ok() && panel->result().category=="mesh_approx");
            QVERIFY(std::abs(panel->result().bounds.span(0)-120.) < .01);
            auto image = v->captureFrame();
            const auto mid = v->project({50.,30.,8.});
            auto [x,y] = v->pixelMap().toPixel(mid.x(),mid.y());
            QVERIFY(image.pixel(x,y) != image.pixel(2,2));
            saveFrame(image,id);
            QTest::mouseClick(v,Qt::LeftButton,{},mid.toPoint());
            QVERIFY(!v->selectedNodes().isEmpty());
        };
        mesh("F06");
        stl(true,1);
        QTRY_COMPARE(opened.size(),3);
        QVERIFY(std::abs(v->document()->bounds.span(0)-120.*25.4)<.01);
        load("F07_box.glb",4);
        mesh("F07");
        load("F02_platform.stp",5);
        QVERIFY(!panel->active() && action->isEnabled() && mode->isEnabled());
        QCOMPARE(v->pickType(), TopAbs_SHAPE);
        QTest::mouseClick(v,Qt::LeftButton,{},v->project({100.,25.,28.}).toPoint());
        QCOMPARE(assembly->selectedLeaves().size(),1);
        assembly->toggleTransparent();
        QTest::mouseClick(v,Qt::LeftButton,{},v->project({100.,70.,28.}).toPoint());
        assembly->hideSelected();
        QCOMPARE(assembly->hidden().size(),1);
        clip->show();
        QTRY_VERIFY(v->clipped());
        QTest::qWait(100);
        saveFrame(v->captureFrame(),"F02-before-export");
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const auto path = temp.filePath("完整 装配.glb");
        driveSave(w,action,path,true);
        QVERIFY(QFileInfo(path).size() > 100);
        auto folder = qEnvironmentVariable("RCV_TEST_IMAGES");
        if (!folder.isEmpty()) {
            // Only copy to a new output. Never replace an existing user file.
            auto dest = folder + "/F02-ui.glb";
            if (!QFileInfo::exists(dest)) QVERIFY(QFile::copy(path,dest));
        }
        QCOMPARE(assembly->hidden().size(),1);
        QVERIFY(v->clipped());
        load(path,6);
        QVERIFY(!v->clipped() && assembly->hidden().empty() && assembly->transparent().empty());
        int shown=0;
        for (int i=0; i<v->document()->nodes.size(); ++i) shown+=v->isDisplayed(i);
        QCOMPARE(shown,3);
        QVERIFY(std::abs(v->document()->bounds.span(0)-160.)<.01);
        saveFrame(v->captureFrame(),"F02-reloaded");
        w.close();
    }
    void closeWindows() {
        const int contexts = Viewport::liveContexts(), drivers = Viewport::liveDrivers();
        for (int i = 0; i < 20; ++i) {
            MainWindow w;
            w.resize(640,480);
            w.show();
            QVERIFY(QTest::qWaitForWindowExposed(&w));
            QTRY_VERIFY(w.viewport()->ready());
            QVERIFY(w.close());
            QVERIFY(!w.viewport()->ready());
            QCOMPARE(Viewport::liveContexts(), contexts);
            QCOMPARE(Viewport::liveDrivers(), drivers);
        }
        QCoreApplication::processEvents();
        qInfo("20 native windows opened and closed");
    }
};
QTEST_MAIN(GuiTests)
#include "gui.moc"
