#include "app/MeasurePanel.h"
#include "app/MeasureTools.h"
#include "cad/GlbImport.h"
#include "cad/XtImport.h"
#ifdef RCV_ENABLE_SLDPRT
#include "cad/SldprtIndex.h"
#include <BRep_Builder.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS_Face.hxx>
#include <numbers>
#endif
#include "xt_sample.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFile>
#include <QTemporaryDir>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTest>
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

using namespace rcv;

namespace {
DocumentPtr load(const QString& name, quint64 id) {
    return importStep(QStringLiteral(RCV_FIXTURES) + "/" + name, id).document;
}

void choose(QComboBox* box, int data) {
    const int index = box->findData(data);
    QVERIFY(index >= 0);
    box->setCurrentIndex(index);
}
} // namespace

class MeasurePanelTests : public QObject {
    Q_OBJECT

private slots:
#ifdef RCV_ENABLE_SLDPRT
    void nativeToolsAndPins() {
        using namespace sldprt;
        using Mode = MeasureMode;
        auto doc = std::make_shared<Document>();
        doc->generation = 23;
        doc->complete = false;
        doc->sourceFormat = "SLDPRT";
        doc->sourceUnit = "m";
        doc->nodes.resize(1);
        Handle(Poly_Triangulation) mesh = new Poly_Triangulation(3,1,false,false);
        mesh->SetNode(1,{0,0,0});
        mesh->SetNode(2,{2,0,0});
        mesh->SetNode(3,{0,2,0});
        mesh->SetTriangle(1,Poly_Triangle(1,2,3));
        TopoDS_Face face;
        BRep_Builder().MakeFace(face,mesh);
        doc->nodes[0].shape = face;
        auto index = std::make_shared<Index>();
        const Feature arc{Kind::Circle,{},{},{0,0,1},{1,0,0},2.,0.,std::numbers::pi/2.,5};
        const Feature cone{Kind::Cone,{},{},{0,0,1},{1,0,0},0.,0.,0.,6,std::numbers::pi/6.};
        index->nodes = {{{0,1,{arc,cone}}}};
        doc->sldprt.emplace().index = std::move(index);
        MeasurePanel panel;
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        auto* pin = panel.findChild<QPushButton*>("measurePin");
        QVERIFY(modes && pin);
        panel.setDocument(doc);
        panel.activate();
        QCOMPARE(modes->count(),12);
        QCOMPARE(modes->findData(int(Mode::Bounds)),-1);
        choose(modes,int(Mode::Minimum));
        QCOMPARE(panel.pickType(),TopAbs_EDGE);
        QCOMPARE(panel.faceSource(),FaceUse::FiniteEdge);
        choose(modes,int(Mode::ArcLength));
        panel.acceptPick(entity(*doc,0,0,0,SnapKind::Original));
        QVERIFY(panel.result().ok());
        QVERIFY(panel.resultText().contains("90.00°"));
        pin->click();
        QCOMPARE(panel.pins().size(),1);
        QVERIFY(panel.pins().front().label.contains("Arc  3.14 mm"));
        choose(modes,int(Mode::SurfaceInfo));
        panel.acceptPick(entity(*doc,0,0,1,SnapKind::Original));
        QVERIFY(panel.result().angular());
        QVERIFY(panel.resultText().contains("60.00°"));
        pin->click();
        QCOMPARE(panel.pins().size(),2);
        QVERIFY(panel.pins().last().label.contains("Half angle  30.00 deg"));
        choose(modes,int(Mode::AxisDistance));
        QCOMPARE(panel.faceSource(),FaceUse::Axis);
        panel.setDocument(load("F01_mount.step",24));
        QVERIFY(panel.pins().isEmpty() && !panel.result().ok());
        QCOMPARE(modes->count(),7);
        for (auto mode : {Mode::ArcLength, Mode::SurfaceInfo, Mode::AxisDistance})
            QCOMPARE(modes->findData(int(mode)),-1);
    }
#endif

    void xtExactBoundsScope() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile input(dir.filePath("two.X_T"));
        QVERIFY(input.open(QIODevice::WriteOnly));
        const auto data = xtSample().replace("\n 1 0\n", R"XT(
 11 28 28 0 1 4 29 1 0 0 0 0
 100 29 29 28 0 0 1 0 0 0 1 0 0 0 1 .5 .2 .3 1 1 ?
 1 0
)XT");
        QCOMPARE(input.write(data),data.size());
        input.close();
        MeasurePanel panel;
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        auto* scope = panel.findChild<QComboBox*>("measureScope");
        QVERIFY(modes && scope);
        for (double factor : {1000.,1.}) {
            // Even a reused generation number is a different document.
            const auto doc = importXt(input.fileName(),5,factor).document;
            QVERIFY(doc && doc->complete);
            panel.setDocument(doc);
            QCOMPARE(panel.firstExactNs(),0);
            panel.activate();
            choose(modes,int(MeasureMode::Bounds));
            scope->setCurrentIndex(0);
            for (const int leaf : {1,2,1}) {
                panel.setSelection({leaf});
                QVERIFY(panel.result().ok());
                const auto expected = measureBounds(*doc,{leaf});
                QVERIFY(expected.ok());
                QCOMPARE(panel.result().bounds.min[0],expected.bounds.min[0]);
                QCOMPARE(panel.result().category,QStringLiteral("brep"));
            }
            scope->setCurrentIndex(1);
            QVERIFY(panel.result().ok() && std::abs(panel.result().bounds.span(0)-.43*factor)<1.e-6);
            const auto first = panel.firstExactNs();
            QVERIFY(first>0);
            panel.setSelection({2});
            QCOMPARE(panel.firstExactNs(),first);
            QVERIFY(std::abs(panel.result().bounds.span(0)-.43*factor)<1.e-6);
            panel.deactivate();
        }
    }

    void defaultTool() {
        const auto cad = load("F01_mount.step", 1);
        const auto mesh = importGlb(QStringLiteral(RCV_FIXTURES) + "/F07_box.glb", 2).document;
        QVERIFY(cad && mesh);
        MeasurePanel panel;
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        auto* points = panel.findChild<QToolButton*>("measureMode" + QString::number(int(MeasureMode::VertexDistance)));
        QVERIFY(modes && points);
        QSignalSpy picks(&panel, &MeasurePanel::pickTypeRequested);
        panel.setDocument(cad);
        for (int round = 0; round < 2; ++round) {
            panel.activate();
            QCOMPARE(panel.mode(), MeasureMode::VertexDistance);
            QVERIFY(points->isChecked());
            QCOMPARE(picks.count(), 1);
            QCOMPARE(picks.takeFirst().at(0).value<TopAbs_ShapeEnum>(), TopAbs_VERTEX);
            choose(modes, int(MeasureMode::PlaneAngle));
            panel.activate(); // A duplicate visibility notification should not reset the tool.
            QCOMPARE(panel.mode(), MeasureMode::PlaneAngle);
            panel.deactivate();
            picks.clear();
        }
        panel.setDocument(mesh);
        panel.activate();
        QCOMPARE(panel.mode(), MeasureMode::Bounds);
        QCOMPARE(picks.count(), 1);
        QCOMPARE(picks.takeFirst().at(0).value<TopAbs_ShapeEnum>(), TopAbs_SHAPE);
        QVERIFY(panel.result().ok() && panel.result().category == "mesh_approx");
        panel.deactivate();
        panel.setDocument(cad);
        panel.activate();
        QCOMPARE(panel.mode(), MeasureMode::VertexDistance);
        QVERIFY(points->isChecked());
    }

    void tools() {
        QWidget host;
        const QIcon pointer(new SelectionIcon);
        for (double scale : {1.,2.}) {
            const auto arrow = pointer.pixmap({24,24}, scale).toImage();
            QVERIFY(!arrow.isNull());
            QCOMPARE(arrow.pixelColor(0,0).alpha(), 0);
            QCOMPARE(arrow.pixelColor(arrow.width()-1,arrow.height()-1).alpha(), 0);
            QVERIFY(arrow.pixelColor(arrow.width()/3,arrow.height()/2).alpha() > 0);
        }
        QAction toggle("测量", &host);
        toggle.setCheckable(true);
        auto* ruler = createMeasureButton(&toggle, &host);
        QVERIFY(!ruler->icon().isNull());
        QCOMPARE(ruler->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
        ruler->click();
        QVERIFY(toggle.isChecked());

        MeasurePanel panel;
        const auto doc = load("F01_mount.step", 1);
        QVERIFY(doc);
        panel.setDocument(doc);
        panel.activate();
        panel.resize(1500, panel.sizeHint().height());
        panel.show();
        QCoreApplication::processEvents();
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        QVERIFY(modes && !modes->isVisible());
        constexpr std::array expected{MeasureMode::VertexDistance, MeasureMode::PointLine,
                                      MeasureMode::PointPlane, MeasureMode::Minimum, MeasureMode::EdgeLength,
                                      MeasureMode::PlaneAngle, MeasureMode::Bounds};
        QCOMPARE(modes->count(), int(expected.size()));
        QVERIFY(panel.sizeHint().height() < 100);
        QList<QImage> glyphs;
        auto* target = panel.findChild<QComboBox*>("measureTarget");
        auto* scope = panel.findChild<QComboBox*>("measureScope");
        QVERIFY(target && scope);
        QVector<QToolButton*> tools;
        for (int i = 0; i < modes->count(); ++i) {
            const int id = modes->itemData(i).toInt();
            QCOMPARE(id, int(expected[i]));
            auto* tool = panel.findChild<QToolButton*>("measureMode" + QString::number(id));
            QVERIFY(tool && tool->isVisible() && tool->isEnabled());
            tools.append(tool);
            QCOMPARE(tool->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
            QCOMPARE(tool->size(), tool->sizeHint());
            QVERIFY(tool->parentWidget()->rect().contains(tool->geometry()));
            QCOMPARE(tool->accessibleName(), modes->itemText(i));
            QVERIFY(tool->toolTip().contains(modes->itemText(i)));
            QVERIFY(!modes->itemIcon(i).isNull());
            const auto image = tool->icon().pixmap({24,24}, 2.).toImage();
            QVERIFY(!image.isNull() && !glyphs.contains(image));
            glyphs.append(image);
            QTest::mouseClick(tool, Qt::LeftButton);
            QCOMPARE(panel.mode(), MeasureMode(id));
            QVERIFY(tool->isChecked());
            QCOMPARE(scope->isVisible(), panel.mode() == MeasureMode::Bounds);
            QCOMPARE(target->isVisible(), panel.mode() == MeasureMode::Minimum);
        }
        choose(modes, int(MeasureMode::EdgeLength));
        // macOS accessibility can toggle a tool without delivering a mouse click.
        QSignalSpy picks(&panel, &MeasurePanel::pickTypeRequested);
        tools.at(modes->findData(int(MeasureMode::PlaneAngle)))->setChecked(true);
        QCOMPARE(panel.mode(), MeasureMode::PlaneAngle);
        QCOMPARE(picks.count(), 1);
        QCOMPARE(picks.last().at(0).value<TopAbs_ShapeEnum>(), TopAbs_FACE);
        tools.at(modes->findData(int(MeasureMode::VertexDistance)))->setChecked(true);
        QCOMPARE(panel.mode(), MeasureMode::VertexDistance);
        QCOMPARE(picks.count(), 2);
        QCOMPARE(picks.last().at(0).value<TopAbs_ShapeEnum>(), TopAbs_VERTEX);
        choose(modes, int(MeasureMode::EdgeLength));
        panel.resize(670, panel.height());
        QCoreApplication::processEvents();
        // Font metrics determine whether all seven labels still fit at 670.
        // Check this width and force the icon breakpoint independently.
        auto* selector = modes->parentWidget();
        const auto fullWidth = selector->sizeHint().width();
        qInfo() << "670px panel: selector / labelled width" << selector->width() << fullWidth;
        if (selector->width() >= fullWidth) {
            for (auto* tool : std::as_const(tools)) {
                QVERIFY(tool->isVisible());
                QCOMPARE(tool->toolButtonStyle(), Qt::ToolButtonTextBesideIcon);
                QVERIFY(selector->rect().contains(tool->geometry()));
            }
        }
        selector->setMaximumWidth(fullWidth - 1);
        QTRY_VERIFY(selector->width() < fullWidth);
        QVERIFY(!modes->isVisible());
        for (auto* tool : std::as_const(tools)) {
            QVERIFY(tool->isVisible());
            QCOMPARE(tool->toolButtonStyle(), Qt::ToolButtonIconOnly);
            QCOMPARE(tool->size(), tool->sizeHint());
            QVERIFY(tool->parentWidget()->rect().contains(tool->geometry()));
        }
        panel.setClipped(true);
        for (auto* tool : std::as_const(tools)) QVERIFY(!tool->isEnabled());
        panel.setClipped(false);
        choose(modes, int(MeasureMode::Bounds));
        QCoreApplication::processEvents();
        panel.resize(panel.minimumSizeHint().width(), panel.height());
        // The second row can keep the panel wide enough for seven icons.
        // Exercise the selector at its own minimum width on every style.
        selector->setMaximumWidth(selector->minimumSizeHint().width());
        QTRY_VERIFY(modes->isVisible());
        QVERIFY(modes->width() >= modes->sizeHint().width());
        for (auto* tool : std::as_const(tools)) QVERIFY(!tool->isVisible());
        QCOMPARE(panel.mode(), MeasureMode::Bounds);
        QVERIFY(panel.result().ok());
        selector->setMaximumWidth(QWIDGETSIZE_MAX);
        panel.resize(1500, panel.height());
        QTRY_VERIFY(!modes->isVisible());
        QVERIFY(tools.at(modes->currentIndex())->isChecked());
        QVERIFY(panel.result().ok());

        choose(modes, int(MeasureMode::PlaneAngle));
        const auto mesh = importGlb(QStringLiteral(RCV_FIXTURES) + "/F07_box.glb", 2).document;
        QVERIFY(mesh);
        panel.setDocument(mesh);
        QCOMPARE(panel.mode(), MeasureMode::Bounds);
        QVERIFY(panel.result().ok() && panel.result().category == "mesh_approx");
        QVERIFY(panel.findChild<QLabel*>("measureStep")->text().contains("网格近似"));
        for (auto* tool : std::as_const(tools)) QVERIFY(!tool->isEnabled());
        panel.setDocument(doc);
        QCOMPARE(panel.mode(), MeasureMode::PlaneAngle);
        QVERIFY(tools.at(modes->currentIndex())->isChecked());
        for (auto* tool : std::as_const(tools)) QVERIFY(tool->isEnabled());
    }

    void rounds() {
        const auto doc = load("F01_mount.step", 1);
        QVERIFY(doc && doc->nodes.size() == 1);
        TopTools_IndexedMapOfShape edges, faces;
        TopExp::MapShapes(doc->nodes.front().shape, TopAbs_EDGE, edges);
        TopExp::MapShapes(doc->nodes.front().shape, TopAbs_FACE, faces);
        struct Ring { Entity entity; gp_Pnt center; };
        QVector<Ring> rings;
        Entity line, cylinder;
        for (int i = 1; i <= edges.Extent(); ++i) {
            const auto& edge = edges(i);
            const BRepAdaptor_Curve curve(TopoDS::Edge(edge));
            if (curve.GetType() == GeomAbs_Circle)
                rings.append({{doc->generation, 0, edge}, curve.Circle().Location()});
            if (curve.GetType() == GeomAbs_Line) line = {doc->generation, 0, edge};
        }
        for (int i = 1; i <= faces.Extent(); ++i) {
            const auto& face = faces(i);
            if (BRepAdaptor_Surface(TopoDS::Face(face)).GetType() == GeomAbs_Cylinder)
                cylinder = {doc->generation, 0, face};
        }
        QCOMPARE(rings.size(), 4);
        std::sort(rings.begin(), rings.end(), [](const Ring& a, const Ring& b) {
            return a.center.X() == b.center.X() ? a.center.Z() > b.center.Z()
                                                : a.center.X() < b.center.X();
        });
        auto a = rings.front().entity, b = rings.back().entity;
        MeasurePanel panel;
        panel.setDocument(doc);
        panel.activate();
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        auto* target = panel.findChild<QComboBox*>("measureTarget");
        auto* precision = panel.findChild<QSpinBox*>("measurePrecision");
        auto* copy = panel.findChild<QPushButton*>("measureCopy");
        QVERIFY(modes && target && precision && copy);
        auto* snap = panel.findChild<QComboBox*>("measureSnap");
        QVERIFY(snap && !snap->isHidden());
        auto center = a;
        center.snap = SnapKind::CircleCenter;
        QCOMPARE(panel.pointSource(),SnapKind::Auto);
        panel.acceptPick(center);
        QVERIFY(panel.first().valid());
        QVERIFY(panel.findChild<QLabel*>("measureStep")->text().contains("R3.25 mm"));
        QVERIFY(panel.escape());
        choose(snap, int(SnapKind::Original));
        panel.acceptPick(center);
        QVERIFY(!panel.first().valid()); // manual vertex filter
        choose(snap, int(SnapKind::CircleCenter));
        panel.acceptPick(center);
        panel.acceptPick(center);
        QVERIFY(!panel.result().ok() && panel.first().snap == SnapKind::CircleCenter);
        choose(snap, int(SnapKind::Original));
        QVERIFY(panel.first().shape.IsSame(a.shape));
        line.snap = SnapKind::Midpoint;
        panel.acceptPick(line);
        QVERIFY(panel.result().ok());
        QVERIFY(panel.resultText().contains("A Ø6.50  R3.25 mm"));
        panel.findChild<QPushButton*>("measureSwap")->click();
        QVERIFY(panel.resultText().contains("B Ø6.50  R3.25 mm"));
        QVERIFY(panel.first().isMidpoint() && panel.second().snap == SnapKind::CircleCenter);
        panel.findChild<QPushButton*>("measureBack")->click();
        QVERIFY(panel.first().isMidpoint() && !panel.second().valid());
        choose(snap, int(SnapKind::CircleCenter));
        panel.acceptPick(center);
        QVERIFY(panel.result().ok());
        panel.findChild<QPushButton*>("measurePin")->click();
        QVERIFY(!panel.first().valid() && panel.annotations().size() == 1);
        panel.findChild<QPushButton*>("measureClearPins")->click();
        panel.setClipped(true);
        QVERIFY(!snap->isEnabled());
        panel.setClipped(false);
        QVERIFY(snap->isEnabled());
        panel.deactivate();
        panel.activate();
        QCOMPARE(panel.pointSource(), SnapKind::Auto);
        line.snap = SnapKind::Original;
        a.snap = b.snap = SnapKind::CircleCenter;
        choose(snap, int(SnapKind::CircleCenter));
        QVERIFY(!snap->isHidden());
        panel.acceptPick(line);
        QVERIFY(!panel.result().error.isEmpty() && panel.first().node < 0);
        panel.acceptPick(a);
        panel.acceptPick(a);
        QVERIFY(!panel.result().ok() && panel.first().shape.IsSame(a.shape) && panel.second().node < 0);
        panel.acceptPick(b);
        QVERIFY(panel.result().ok());
        const double distance = panel.result().value;
        QVERIFY(std::abs(distance - rings.front().center.Distance(rings.back().center)) < 1.e-8);
        QVERIFY(panel.result().delta[2] < 0);
        QCOMPARE(panel.annotations().size(), 1);
        const auto live = panel.annotations().front();
        QCOMPARE(live.id, 0);
        QCOMPARE(live.axisLabels[2], QString("ΔZ  8.00 mm"));
        for (const auto& label : live.axisLabels) QVERIFY(panel.resultText().contains(label));
        panel.findChild<QPushButton*>("measureSwap")->click();
        QCOMPARE(panel.result().value, distance);
        QVERIFY(panel.result().delta[2] > 0);
        QCOMPARE(panel.annotations().front().axisLabels, live.axisLabels);
        QCOMPARE(panel.annotations().front().axisLabels[0], QString("ΔX  80.00 mm"));
        QVERIFY(panel.resultText().contains("ΔZ  8.00 mm"));
        for (int digits : {0, 6, 2}) {
            precision->setValue(digits);
            QCOMPARE(panel.result().value, distance);
            QVERIFY(panel.resultText().contains(QString::number(distance, 'f', digits)));
            const auto updated = panel.annotations().front();
            QCOMPARE(updated.label, QString("D  %1 mm").arg(QString::number(distance, 'f', digits)));
            for (const auto& label : updated.axisLabels) QVERIFY(panel.resultText().contains(label));
        }
        copy->click();
        const auto copied = QApplication::clipboard()->text();
        QCOMPARE(copied, panel.resultText());
        QVERIFY(copied.contains("两点距离") && copied.contains("mm") && copied.contains("ΔZ  8.00 mm"));
        QVERIFY(!copied.contains("ΔX  -") && !copied.contains("ΔZ  +"));
        panel.findChild<QPushButton*>("measureBack")->click();
        QVERIFY(!copy->isEnabled() && panel.first().shape.IsSame(b.shape) && panel.second().node < 0);
        QVERIFY(panel.annotations().isEmpty());
        QVERIFY(panel.escape());
        QVERIFY(!panel.escape());
        panel.acceptPick(a);
        QVERIFY(!panel.result().ok());
        panel.acceptPick(b);
        QVERIFY(panel.result().ok());
        QCOMPARE(panel.result().diameterA, 6.5);
        QCOMPARE(panel.result().diameterB, 6.5);
        QCOMPARE(panel.annotations().size(), 1);
        QVERIFY(panel.resultText().contains("Ø6.50"));
        panel.onHidden({0});
        QVERIFY(!panel.result().ok() && panel.first().node < 0);
        panel.setDocument(load("F03_inch.step", 2));
        panel.acceptPick(cylinder);
        QVERIFY(!panel.result().error.isEmpty() && panel.first().node < 0 && !copy->isEnabled());
    }

    void midpoints() {
        const auto doc = load("F03_inch.step", 7);
        QVERIFY(doc && doc->nodes.size() == 1);
        const Entity face{doc->generation, 0, TopExp_Explorer(doc->nodes.front().shape, TopAbs_FACE).Current()};
        Entity edge{doc->generation, 0, TopExp_Explorer(face.shape, TopAbs_EDGE).Current()};
        const Entity vertex{doc->generation, 0, TopExp_Explorer(edge.shape, TopAbs_VERTEX).Current()};
        const auto length = measure(*doc, MeasureMode::EdgeLength, edge);
        QVERIFY(length.ok());
        MeasurePanel panel;
        panel.setDocument(doc);
        TopAbs_ShapeEnum requested = TopAbs_SHAPE;
        connect(&panel, &MeasurePanel::pickTypeRequested, &panel, [&](auto type){ requested = type; });
        panel.activate();
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        auto* step = panel.findChild<QLabel*>("measureStep");
        auto* swap = panel.findChild<QPushButton*>("measureSwap");
        auto* back = panel.findChild<QPushButton*>("measureBack");
        QVERIFY(modes && step && swap && back);
        choose(modes, int(MeasureMode::VertexDistance));
        QCOMPARE(requested, TopAbs_VERTEX);
        QVERIFY(step->text().contains("中点"));
        panel.acceptPick(edge);
        QVERIFY(panel.first().node < 0 && !panel.result().error.isEmpty());
        edge.snap = SnapKind::Midpoint;
        panel.acceptPick(edge);
        QVERIFY(panel.first().isMidpoint() && panel.first().shape.IsSame(edge.shape));
        panel.acceptPick(edge);
        QVERIFY(!panel.result().error.isEmpty() && panel.first().isMidpoint());
        panel.acceptPick(vertex);
        QVERIFY(panel.result().ok() && panel.resultText().contains("A   线段中点"));
        QVERIFY(std::abs(panel.result().value - length.value / 2.) < 1.e-8);
        const auto anchor = panel.result().a;
        swap->click();
        QVERIFY(panel.second().isMidpoint() && panel.resultText().contains("B   线段中点"));
        panel.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel.pins().size(), 1);
        QCOMPARE(anchor.Distance(panel.pins().first().result.b), 0.);

        choose(modes, int(MeasureMode::PointPlane));
        panel.acceptPick(edge);
        QCOMPARE(requested, TopAbs_FACE);
        panel.acceptPick(face);
        QVERIFY(panel.result().ok());
        QCOMPARE(requested, TopAbs_VERTEX);
        back->click();
        QCOMPARE(requested, TopAbs_FACE);
        panel.acceptPick(face);
        swap->click();
        back->click();
        QCOMPARE(requested, TopAbs_VERTEX);
        panel.acceptPick(edge);
        QVERIFY(panel.result().ok() && panel.second().isMidpoint());
        panel.onHidden({0});
        QVERIFY(!panel.result().ok() && !panel.pins().first().visible);
    }

    void assembly() {
        auto doc = load("F02_platform.stp", 3);
        QVERIFY(doc);
        QMap<QString, QSet<int>> byDefinition;
        for (int i = 0; i < doc->nodes.size(); ++i)
            if (!doc->nodes[i].shape.IsNull()) byDefinition[doc->nodes[i].definitionId].insert(i);
        QSet<int> blocks;
        for (const auto& ids : std::as_const(byDefinition))
            if (ids.size() == 2) blocks = ids;
        QCOMPARE(blocks.size(), 2);
        MeasurePanel panel;
        panel.setDocument(doc);
        panel.activate();
        auto* modes = panel.findChild<QComboBox*>("measureMode");
        choose(modes, int(MeasureMode::Minimum));
        choose(panel.findChild<QComboBox*>("measureTarget"), TopAbs_SOLID);
        for (int i : std::as_const(blocks))
            panel.acceptPick({doc->generation, i, doc->nodes[i].shape});
        QVERIFY(panel.result().ok() && panel.resultText().contains("15.00 mm"));
        choose(modes, int(MeasureMode::Bounds));
        panel.setSelection(blocks);
        QVERIFY(panel.result().ok());
        QCOMPARE(panel.result().bounds.span(1), 75.);
        panel.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel.pins().size(), 1);
        QCOMPARE(panel.pins().first().nodes, blocks);
        QVERIFY(panel.pins().first().label.contains("x"));
        QVERIFY(!panel.result().ok());
        panel.setSelection(blocks);
        QVERIFY(panel.result().ok());
        panel.onHidden({*blocks.begin()});
        QVERIFY(!panel.pins().first().visible);
        QCOMPARE(panel.pins().first().result.bounds.span(1), 75.);
        QCOMPARE(panel.result().bounds.span(1), 30.);
        panel.findChild<QComboBox*>("measureScope")->setCurrentIndex(1);
        QCOMPARE(panel.result().bounds.span(1), doc->bounds.span(1));
        QVERIFY(panel.resultText().contains("包含隐藏件"));
        panel.deactivate();
        QVERIFY(!panel.result().ok());

        auto partial = std::make_shared<Document>(*doc);
        partial->complete = false;
        partial->partialMeasurement = true;
        for (int i : blocks) partial->nodes[i].geometryOmitted = true;
        panel.setDocument(partial);
        panel.activate();
        choose(modes, int(MeasureMode::Bounds));
        auto* scope = panel.findChild<QComboBox*>("measureScope");
        QVERIFY(scope->isEnabled() && !panel.result().ok());
        panel.setSelection(blocks);
        QVERIFY(!panel.result().ok());
        scope->setCurrentIndex(1);
        QCOMPARE(panel.result().category, "display_approx");
        QCOMPARE(panel.result().bounds.span(1), 75.);
        QVERIFY(panel.resultText().contains("≈"));
        const QSet<int> hidden{*blocks.begin()};
        panel.onHidden(hidden);
        QCOMPARE(panel.result().bounds.span(1), 30.);
        panel.findChild<QPushButton*>("measurePin")->click();
        QCOMPARE(panel.pins().first().nodes, blocks - hidden);
        QVERIFY(panel.pins().first().label.contains("~"));
        panel.setSelection({});
        QSet<int> all;
        for (int i = 0; i < doc->nodes.size(); ++i) all.insert(i);
        panel.onHidden(all);
        QVERIFY(!panel.result().ok() && !panel.pins().first().visible);
        panel.onHidden({});
        QCOMPARE(panel.result().category, "display_approx");
        QCOMPARE(panel.result().bounds.span(1), doc->bounds.span(1));
        scope->setCurrentIndex(0);
        QVERIFY(!panel.result().ok());
    }

    void sessionPins() {
        const auto doc = load("F01_mount.step", 4);
        QVERIFY(doc && doc->nodes.size() == 1);
        TopTools_IndexedMapOfShape edges;
        TopExp::MapShapes(doc->nodes.front().shape, TopAbs_EDGE, edges);
        QVector<Entity> rims;
        for (int i = 1; i <= edges.Extent(); ++i) {
            const BRepAdaptor_Curve curve(TopoDS::Edge(edges(i)));
            if (curve.GetType() == GeomAbs_Circle &&
                qFuzzyCompare(curve.Circle().Location().Z(), doc->bounds.max[2]))
                rims.append({doc->generation, 0, edges(i)});
        }
        QCOMPARE(rims.size(), 2);
        MeasurePanel panel;
        panel.resize(900, panel.sizeHint().height());
        panel.show();
        panel.setDocument(doc);
        panel.activate();
        auto* mode = panel.findChild<QComboBox*>("measureMode");
        auto* pin = panel.findChild<QPushButton*>("measurePin");
        auto* remove = panel.findChild<QPushButton*>("measureDeletePin");
        auto* reset = panel.findChild<QPushButton*>("measureClearPins");
        auto* list = panel.findChild<QListWidget*>("measurePins");
        auto* review = panel.findChild<QToolButton*>("measureReview");
        auto* precision = panel.findChild<QSpinBox*>("measurePrecision");
        QVERIFY(mode && pin && remove && reset && list && precision && review);
        QSignalSpy changes(&panel, &MeasurePanel::pinsChanged);
        choose(mode, int(MeasureMode::VertexDistance));
        rims[0].snap = rims[1].snap = SnapKind::CircleCenter;
        panel.acceptPick(rims[0]);
        QVERIFY(!pin->isEnabled());
        panel.acceptPick(rims[1]);
        QVERIFY(pin->isEnabled());
        const auto pitch = panel.result();
        review->menu()->popup({10,10});
        auto* details = panel.findChild<QLabel*>("measureDetails");
        QVERIFY(details && details->isVisible());
        QVERIFY(details->height() >= details->heightForWidth(details->width()));
        QVERIFY(details->text().contains("ΔX  80.00 mm"));
        review->menu()->close();
        panel.setClipped(true);
        panel.acceptPick(rims[0]);
        QCOMPARE(panel.result().value, pitch.value);
        QVERIFY(panel.findChild<QLabel*>("measureStep")->text().contains("剖切"));
        panel.setClipped(false);
        pin->click();
        QCOMPARE(changes.count(), 1);
        QVERIFY(!panel.result().ok() && panel.first().node < 0 && panel.second().node < 0);
        QCOMPARE(panel.mode(), MeasureMode::VertexDistance);
        QCOMPARE(panel.pins().size(), 1);
        QCOMPARE(panel.pins().first().id, 1);
        QCOMPARE(panel.pins().first().result.a.Distance(pitch.a), 0.);
        QCOMPARE(panel.pins().first().result.b.Distance(pitch.b), 0.);
        QCOMPARE(panel.pins().first().axisLabels[0], QString("ΔX  80.00 mm"));
        panel.acceptPick(rims[1]);
        panel.acceptPick(rims[0]);
        pin->click();
        QCOMPARE(list->count(), 2);
        QCOMPARE(panel.pins().size(), 2);
        QCOMPARE(panel.pins().last().id, 2);
        QCoreApplication::processEvents();
        QVERIFY(!list->isVisible());
        QVERIFY(review->text().contains("2"));
        review->menu()->popup({10,10});
        QTRY_VERIFY(list->isVisible());
        QVERIFY(remove->isVisible() && reset->isVisible());
        review->menu()->close();
        QVERIFY(panel.minimumSizeHint().height() < 100);
        precision->setValue(4);
        QVERIFY(panel.pins().first().label.contains(QString::number(pitch.value, 'f', 4) + " mm"));
        QCOMPARE(panel.pins().first().axisLabels[0], QString("ΔX  80.0000 mm"));
        QCOMPARE(panel.pins().first().result.value, pitch.value);
        panel.deactivate();
        panel.onHidden({0});
        QVERIFY(!panel.pins().first().visible && !panel.pins().last().visible);
        QVERIFY(list->item(0)->text().contains("隐藏"));
        panel.onHidden({});
        QVERIFY(panel.pins().first().visible && panel.pins().last().visible);
        panel.activate();
        QCOMPARE(panel.mode(), MeasureMode::VertexDistance);
        list->setCurrentRow(0);
        remove->click();
        QCOMPARE(list->count(), 1);
        QCOMPARE(panel.pins().first().id, 2);
        reset->click();
        QVERIFY(panel.pins().isEmpty() && list->count() == 0);
        panel.acceptPick(rims[1]);
        panel.acceptPick(rims[0]);
        pin->click();
        QCOMPARE(panel.pins().first().id, 3);
        panel.setDocument(load("F03_inch.step", 5));
        QVERIFY(panel.pins().isEmpty() && list->count() == 0);
    }
};

int main(int argc, char** argv) {
    // Keep this test's clipboard in the offscreen plugin.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    MeasurePanelTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "measure_panel.moc"
