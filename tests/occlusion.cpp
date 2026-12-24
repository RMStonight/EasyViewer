#include "cad/Measure.h"
#include "cad/StepImport.h"
#include "view/Viewport.h"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <QApplication>
#include <QDir>
#include <QMouseEvent>
#include <QTest>

using namespace rcv;
namespace {
// Cocoa can deactivate a test window between the scripted move and the
// delayed pick. Such an event cancels hovering by design. Observe it without
// suppressing the actual event and submit a new mouse move in that case.
struct HoverEvents final : QObject {
    bool interrupted = false;
    bool eventFilter(QObject*, QEvent* event) override {
        // Qt can forward a native deactivation as a non-spontaneous focus
        // event. Match the cancellation events handled by Viewport::event.
        if (event->type()==QEvent::FocusOut || event->type()==QEvent::Hide ||
            event->type()==QEvent::WindowDeactivate || event->type()==QEvent::Leave ||
            event->type()==QEvent::UngrabMouse ||
            (event->type()==QEvent::MouseMove && event->spontaneous())) {
            qInfo() << "Hover input interrupted by" << event->type();
            interrupted = true;
        }
        return false;
    }
};

Occurrence block(const gp_Pnt& corner, double width, double height, double depth) {
    Occurrence node;
    node.shape = BRepPrimAPI_MakeBox(corner, width, height, depth).Shape();
    BRepMesh_IncrementalMesh mesh(node.shape, .01);
    node.bounds.min = {corner.X(), corner.Y(), corner.Z()};
    node.bounds.max = {corner.X()+width, corner.Y()+height, corner.Z()+depth};
    return node;
}
}

class OcclusionTests final : public QObject {
    Q_OBJECT
private slots:
    void derivedPointsAndSupports() {
        const auto plate = importStep(QDir(RCV_FIXTURES).filePath("F01_mount.step"), 1);
        QVERIFY2(plate.document, qPrintable(plate.error));
        auto doc = std::make_shared<Document>();
        doc->generation = 1;
        doc->nodes = {plate.document->nodes.last(), block({10.,20.,11.},20.,20.,3.)};
        Viewport view;
        view.setAttribute(Qt::WA_ShowWithoutActivating);
        view.setWindowFlag(Qt::WindowDoesNotAcceptFocus);
        view.resize(965,683);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        QVERIFY(view.setDocument(doc));
        view.setOrientation(Orientation::Front);
        view.captureMeasurements(true);
        Pick clicked;
        connect(&view, &Viewport::measurementPicked, &view, [&] { clicked = view.hovered(); });
        const auto pick = [&](gp_Pnt point) {
            clicked.node = -2;
            QTest::mouseClick(&view, Qt::LeftButton, {}, view.project(point).toPoint());
        };
        const gp_Pnt rim(20.,33.25,8.);
        for (auto kind : {SnapKind::Auto, SnapKind::CircleCenter, SnapKind::Extremum}) {
            view.setPickType(TopAbs_VERTEX,kind);
            view.applyDisplay({},{});
            pick(rim);
            QCOMPARE(clicked.node,-1);
            view.applyDisplay({},{1});
            pick(rim);
            QCOMPARE(clicked.node,0);
            QCOMPARE(clicked.snap,kind==SnapKind::Auto ? SnapKind::Extremum : kind);
            const auto p = snappedPoint(clicked);
            QVERIFY(p && p->Distance(kind == SnapKind::CircleCenter ? gp_Pnt(20.,30.,8.) : rim) < 1.e-6);
            view.applyDisplay({1},{});
            pick(rim);
            QCOMPARE(clicked.node,0);
            view.applyDisplay({0,1},{});
            pick(rim);
            QCOMPARE(clicked.node,-1);
        }

        view.setPickType(TopAbs_FACE,SnapKind::SurfacePoint);
        view.applyDisplay({},{});
        pick({14.,30.,8.});
        QCOMPARE(clicked.node,1);
        QVERIFY(snappedPoint(clicked) && std::abs(snappedPoint(clicked)->Z()-14.)<1.e-6);
        view.applyDisplay({},{1});
        pick({14.,30.,8.});
        QCOMPARE(clicked.node,0);
        QVERIFY(snappedPoint(clicked) && std::abs(snappedPoint(clicked)->Z()-8.)<1.e-6);
        pick({20.,30.,8.}); // The trimmed opening does not contain a surface point.
        QCOMPARE(clicked.node,-1);

        // Only the analytic support of the upper face has survived. Its
        // footprint must not become a target for bounded measurements.
        auto preview = std::make_shared<Document>(*doc);
        preview->generation++;
        auto& node = preview->nodes[0];
        node.measurementGeometry = std::make_shared<TopTools_MapOfShape>();
        auto planes = std::make_shared<TopTools_MapOfShape>();
        for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next())
            if (matchesSupport(it.Current(),FaceUse::Plane)) planes->Add(it.Current());
        node.analyticSupports = planes;
        QVERIFY(view.setDocument(preview));
        view.setOrientation(Orientation::Front);
        view.captureMeasurements(true);
        for (auto use : {FaceUse::Plane,FaceUse::Bounded,FaceUse::Cylinder}) {
            view.setPickType(TopAbs_FACE,SnapKind::Original,use);
            pick({55.,30.,8.});
            QCOMPARE(clicked.node,use == FaceUse::Plane ? 0 : -1);
        }
        view.setPickType(TopAbs_VERTEX,SnapKind::CircleCenter);
        view.applyDisplay({1},{});
        pick(rim);
        QCOMPARE(clicked.node,-1);
        for (auto kind : {SnapKind::SurfacePoint,SnapKind::TangentPlane,SnapKind::NormalLine}) {
            view.setPickType(TopAbs_FACE,kind);
            pick({55.,30.,8.});
            QCOMPARE(clicked.node,-1);
        }
    }

    void layeredPicking_data() {
        QTest::addColumn<bool>("large");
        QTest::newRow("immediate") << false;
        QTest::newRow("deferred") << true;
    }

    void layeredPicking() {
        QFETCH(bool, large);
        const auto plate = importStep(QDir(RCV_FIXTURES).filePath("F01_mount.step"), 1);
        QVERIFY2(plate.document, qPrintable(plate.error));
        auto doc = std::make_shared<Document>();
        doc->generation = 1;
        // One corner of the middle block is visible through a hole. A smaller
        // block behind it must stay blocked after making the plate transparent.
        doc->nodes = {plate.document->nodes.last(), block({20.,30.,-10.},25.,10.,5.),
                      block({26.,32.,-20.},11.,6.,3.)};
        if (large) doc->displayFaceCount = 20000; // Exercise lazy selection activation.

        Viewport view;
        view.setAttribute(Qt::WA_ShowWithoutActivating);
        view.setWindowFlag(Qt::WindowDoesNotAcceptFocus);
        view.resize(965,683);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        QVERIFY(view.setDocument(doc));
        view.setOrientation(Orientation::Front);
        view.captureMeasurements(true);
        HoverEvents events;
        view.installEventFilter(&events);
        Pick clicked;
        connect(&view, &Viewport::measurementPicked, &view, [&] { clicked = view.hovered(); });
        const auto check = [&](TopAbs_ShapeEnum type, const gp_Pnt& point, int expected,
                               bool midpoint = false, QPoint offset = {}) {
            view.setPickType(type);
            view.clearSelection();
            const auto p = view.project(point).toPoint() + offset;
            QVERIFY(view.rect().contains(p));
            for (int attempt = 0; attempt < 3; ++attempt) {
                events.interrupted = false;
                QMouseEvent move(QEvent::MouseMove, p, view.mapToGlobal(p), Qt::NoButton, {}, {});
                QApplication::sendEvent(&view, &move);
                if (large && expected >= 0) {
                    QVERIFY(QTest::qWaitFor([&]{return events.interrupted || view.hovered().valid();},1000));
                } else if (large) {
                    QTest::qWait(80);
                }
                if (!events.interrupted) break;
                view.clearSelection();
            }
            QVERIFY(!events.interrupted);
            const auto hover = view.hovered();
            clicked.node = -2;
            // Inject all three events into the same widget without warping
            // the native pointer or mixing in a synthetic Cocoa leave.
            QMouseEvent press(QEvent::MouseButtonPress, p, view.mapToGlobal(p),
                              Qt::LeftButton, Qt::LeftButton, {});
            QMouseEvent release(QEvent::MouseButtonRelease, p, view.mapToGlobal(p),
                                Qt::LeftButton, {}, {});
            QApplication::sendEvent(&view, &press);
            QApplication::sendEvent(&view, &release);
            QCOMPARE(hover.node, expected);
            QCOMPARE(clicked.node, expected);
            if (expected < 0) return;
            QVERIFY(clicked.shape.IsSame(hover.shape));
            QCOMPARE(clicked.isMidpoint(), midpoint);
            QCOMPARE(clicked.shape.ShapeType(), midpoint ? TopAbs_EDGE : type);
            if (type == TopAbs_VERTEX) {
                const auto actual = midpoint ? segmentMidpoint(clicked.shape)
                    : std::optional{BRep_Tool::Pnt(TopoDS::Vertex(clicked.shape))};
                QVERIFY(actual && actual->Distance(point) < 1.e-6);
            }
        };

        for (const auto offset : {QPoint(), QPoint(1,1)}) {
            check(TopAbs_VERTEX, {60.,0.,8.}, 0, true, offset);
            check(TopAbs_VERTEX, {45.,30.,-5.}, -1, false, offset);
            check(TopAbs_VERTEX, {32.5,30.,-5.}, -1, false, offset);
            check(TopAbs_VERTEX, {20.,30.,-5.}, 1, false, offset);
            check(TopAbs_EDGE, {40.,30.,-5.}, -1, false, offset);
            check(TopAbs_EDGE, {21.,30.,-5.}, 1, false, offset);
        }
        check(TopAbs_FACE, {34.,35.,8.}, 0);
        check(TopAbs_SOLID, {34.,35.,8.}, 0);
        view.applyDisplay({}, {0});
        check(TopAbs_VERTEX, {60.,0.,8.}, -1);
        check(TopAbs_VERTEX, {45.,30.,-5.}, 1);
        check(TopAbs_VERTEX, {32.5,30.,-5.}, 1, true);
        check(TopAbs_VERTEX, {26.,32.,-17.}, -1);
        check(TopAbs_EDGE, {40.,30.,-5.}, 1);
        check(TopAbs_FACE, {34.,35.,-5.}, 1);
        check(TopAbs_SOLID, {34.,35.,-5.}, 1);
        view.captureMeasurements(false);
        QVERIFY(!view.hovered().valid());
        view.setPickType(TopAbs_SHAPE);
        QTest::mouseClick(&view, Qt::LeftButton, {}, view.project({34.,35.,8.}).toPoint());
        QCOMPARE(view.selected().node, 0);
        view.captureMeasurements(true);
        view.applyDisplay({0}, {1});
        check(TopAbs_VERTEX, {26.,32.,-17.}, 2);
        check(TopAbs_FACE, {34.,35.,-17.}, 2);
        view.applyDisplay({}, {});
        check(TopAbs_VERTEX, {45.,30.,-5.}, -1);
        check(TopAbs_FACE, {34.,35.,8.}, 0);
        view.setOrientation(Orientation::Back);
        QVERIFY(!view.hovered().valid());
        check(TopAbs_VERTEX, {45.,30.,-10.}, 1);
        view.zoom(1.1);
        QVERIFY(!view.hovered().valid());
        check(TopAbs_FACE, {34.,35.,-20.}, 2);
        view.focusNodes({0});
        QVERIFY(!view.hovered().valid());

        // Back and front features of one solid project to distinct positions.
        view.setOrientation(Orientation::Iso);
        check(TopAbs_VERTEX, {0.,0.,0.}, -1);
        check(TopAbs_VERTEX, {0.,0.,8.}, 0);
        check(TopAbs_VERTEX, {60.,0.,0.}, -1);
        check(TopAbs_VERTEX, {60.,0.,8.}, 0, true);
        check(TopAbs_EDGE, {50.,0.,0.}, -1);
        check(TopAbs_EDGE, {50.,0.,8.}, 0);

        // A display-only face still blocks targets behind it, yet none of
        // its own geometry may be accepted as an exact measurement.
        auto preview = std::make_shared<Document>(*doc);
        preview->generation++;
        preview->nodes[0].measurementGeometry = std::make_shared<TopTools_MapOfShape>();
        QVERIFY(view.setDocument(preview));
        view.setOrientation(Orientation::Front);
        view.captureMeasurements(true);
        check(TopAbs_VERTEX, {60.,0.,8.}, -1);
        check(TopAbs_VERTEX, {45.,30.,-5.}, -1);
        check(TopAbs_FACE, {34.,35.,8.}, -1);
        view.applyDisplay({}, {0});
        check(TopAbs_FACE, {34.,35.,-5.}, 1);
    }
};

QTEST_MAIN(OcclusionTests)
#include "occlusion.moc"
