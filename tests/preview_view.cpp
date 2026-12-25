#include "cad/Demo.h"
#include "cad/Pinned.h"
#include "cad/StepPreview.h"
#include "view/Viewport.h"
#include <QSignalSpy>
#include <QTest>

using namespace rcv;
namespace {
// Two placements of one definition, one inside a subassembly.
StepPreview sample(bool shaded) {
    auto tree = std::make_shared<PreviewTree>();
    tree->bounds = {0.,0.,0.,40.,30.,20.};
    tree->nodes.resize(4);
    tree->nodes[1].parent = tree->nodes[3].parent = 0;
    tree->nodes[2].parent = 1;
    tree->nodes[2].definition = tree->nodes[3].definition = 0;
    tree->nodes[2].color = {.75f,.1f,.1f};
    tree->nodes[3].color = {.1f,.75f,.1f};
    tree->nodes[3].world[3] = 21.;
    auto mesh = std::make_shared<PreviewMesh>();
    mesh->positions = {{4,8,5},{14,8,5},{14,18,5},{4,18,5}};
    if (shaded) mesh->triangles = {{0,1,2},{0,2,3}};
    else mesh->lines = {{0,1},{1,2},{2,3},{3,0}};
    StepPreview frame;
    frame.generation = 17;
    frame.stage = shaded ? StepPreview::Stage::Mesh : StepPreview::Stage::Outline;
    frame.tree = tree;
    frame.meshes = {mesh};
    frame.ready = 1;
    return frame;
}

bool drawn(const Viewport& view, const QImage& image, const gp_Pnt& world) {
    if (image.isNull()) return false;
    const auto p = view.project(world);
    const auto [x,y] = view.pixelMap().toPixel(p.x(),p.y());
    // Cover both sides of a one-pixel stroke on fractional-DPR displays.
    for (int i=x-2; i<=x+2; ++i)
        for (int j=y-2; j<=y+2; ++j)
            if (image.valid(i,j) && image.pixel(i,j) != image.pixel(0,0)) return true;
    return false;
}
}

class PreviewViewTests final : public QObject {
    Q_OBJECT
private slots:
    void previewAndRollback() {
        Viewport view;
        view.setAttribute(Qt::WA_ShowWithoutActivating);
        view.setWindowFlag(Qt::WindowDoesNotAcceptFocus);
        view.resize(840,640);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        const auto original = makeDemo();
        QVERIFY(view.setDocument(original));
        view.setOrientation(Orientation::Right);
        view.zoom(1.2);
        view.selectNodes({0});
        QVERIFY(view.selectedNodes().contains(0));
        view.setClip(0,8.);
        Pinned pin;
        pin.id = 1;
        pin.nodes = {0};
        pin.label = "demo";
        pin.result = measureBounds(*original,{});
        view.setPins({pin});
        const gp_Pnt a(9,13,5), b(30,13,5);
        const auto originalPoint = view.project(a);
        const auto originalFrame = view.currentFrame();
        QVERIFY(!originalFrame.isNull());
        QSignalSpy preview(&view,&Viewport::previewFrameDrawn), submit(&view,&Viewport::sceneSubmitted);
        QSignalSpy picks(&view,&Viewport::measurementPicked), selection(&view,&Viewport::selectionChanged);
        QSignalSpy menus(&view,&Viewport::selectionMenuRequested);
        auto outline = sample(false);
        QVERIFY(view.showPreview(outline));
        QTRY_COMPARE(preview.count(),1);
        QCOMPARE(preview.first().first().toULongLong(),outline.generation);
        QVERIFY(view.previewing() && !view.clipped() && !view.isDisplayed(0));
        QVERIFY(view.document() == original && view.selectedNodes().isEmpty());
        QVERIFY(!view.selected().valid() && !view.hovered().valid() && view.captureFrame().isNull());
        QVERIFY(view.navigationLayout().valid);
        QTest::mouseClick(&view,Qt::LeftButton,{},view.navigationLayout().node[4].toPoint());
        QTRY_COMPARE(view.navigationLayout().aligned,4);
        view.zoom(1.05);
        const auto anchor = view.project(a);
        const auto lines = view.currentFrame();
        QVERIFY(drawn(view,lines,{4.,13.,5.}) && !drawn(view,lines,a));
        auto shaded = sample(true);
        QVERIFY(view.showPreview(shaded));
        QTRY_COMPARE(preview.count(),2);
        QCOMPARE(view.project(a),anchor);
        const auto both = view.currentFrame();
        QVERIFY(drawn(view,both,a) && drawn(view,both,b));
        const auto color = [&](const gp_Pnt& p) {
            const auto pos = view.project(p);
            const auto [x,y] = view.pixelMap().toPixel(pos.x(),pos.y());
            return both.pixelColor(x,y);
        };
        QVERIFY(color(a).red() > color(a).green());
        QVERIFY(color(b).green() > color(b).red());
        view.setPreviewHidden({1});
        const auto isolated = view.currentFrame();
        QVERIFY(!drawn(view,isolated,a) && drawn(view,isolated,b));
        // Replace geometry without replacing the tree. Hidden instances stay hidden.
        shaded.meshes = outline.meshes;
        QVERIFY(view.showPreview(shaded));
        const auto updated = view.currentFrame();
        QVERIFY(!drawn(view,updated,{4.,13.,5.}) && drawn(view,updated,{25.,13.,5.}));
        QVERIFY(!drawn(view,updated,b));
        view.setPreviewHidden({});
        QVERIFY(drawn(view,view.currentFrame(),{4.,13.,5.}));
        view.clearSelection();
        view.selectNodes({0});
        view.setClip();
        view.setPins({});
        QTest::mouseClick(&view,Qt::LeftButton,{},anchor.toPoint());
        QTest::mouseClick(&view,Qt::RightButton,{},anchor.toPoint());
        QVERIFY(picks.empty() && menus.empty() && selection.empty() && submit.empty());
        view.clearPreview();
        QVERIFY(!view.previewing() && view.clipped() && view.isDisplayed(0));
        QVERIFY(view.selectedNodes().contains(0));
        QCOMPARE(view.project(a),originalPoint);
        QCOMPARE(view.currentFrame(),originalFrame);

        // Invalid geometry must unwind even if a valid batch had already rendered.
        QVERIFY(view.showPreview(outline));
        auto malformed = std::make_shared<PreviewMesh>(*outline.meshes.front());
        malformed->lines.front()[0] = -1;
        outline.meshes[0] = malformed;
        QVERIFY(!view.showPreview(outline));
        QVERIFY(!view.previewing() && view.document() == original);
        QCOMPARE(view.project(a),originalPoint);
        QVERIFY(view.selectedNodes().contains(0));
    }

    void commit() {
        Viewport view;
        view.resize(840,640);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        const auto original = makeDemo();
        QVERIFY(view.setDocument(original));
        view.captureMeasurements(true);
        QSignalSpy picks(&view,&Viewport::measurementPicked);
        const auto shaded = sample(true);
        QVERIFY(view.showPreview(shaded));
        auto candidate = std::make_shared<Document>();
        candidate->generation = shaded.generation;
        candidate->guardedDisplay = true;
        QVERIFY(!view.setDocument(candidate));
        QVERIFY(!view.previewing() && view.document() == original);
        QVERIFY(view.showPreview(shaded));
        view.setOrientation(Orientation::Front);
        view.zoom(1.2);
        const gp_Pnt a(9.,13.,5.);
        const auto point = view.project(a);
        QTest::mouseClick(&view,Qt::LeftButton,{},point.toPoint());
        QVERIFY(picks.empty() && !view.hovered().valid());
        candidate->nodes = original->nodes;
        QVERIFY(view.setDocument(candidate));
        QVERIFY(!view.previewing() && view.document() == candidate);
        QCOMPARE(view.project(a),point);
        QTest::mouseClick(&view,Qt::LeftButton,{},point.toPoint());
        QCOMPARE(picks.count(),1);
        QVERIFY(view.hovered().valid());
        QCOMPARE(view.hovered().generation,candidate->generation);
    }

    void transition_data() {
        QTest::addColumn<bool>("isolate");
        QTest::newRow("all definitions") << false;
        QTest::newRow("isolate during fill") << true;
    }

    void transition() {
        QFETCH(bool,isolate);
        Viewport view;
        view.resize(840,640);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QTRY_VERIFY(view.ready());
        auto outline = sample(false);
        auto first = std::make_shared<PreviewTree>(*outline.tree);
        first->bounds = {-10.,-10.,-5.,50.,40.,30.};
        outline.tree = first;
        QVERIFY(view.showPreview(outline));
        view.setOrientation(Orientation::Front);
        const gp_Pnt a(9.,13.,5.), b(30.,13.,5.), edge(25.,13.,5.);
        const auto anchor = view.project(a);
        QVERIFY(drawn(view,view.currentFrame(),edge));

        // XDE's conservative fit hint and occurrence identities differ from
        // the raw outline. Only the left part has a shaded mesh so far.
        auto shaded = sample(true);
        auto tree = std::make_shared<PreviewTree>(*shaded.tree);
        tree->bounds = {-70.,-40.,-5.,90.,80.,30.};
        tree->nodes[3].definition = 1;
        tree->nodes[3].world[3] += 2.;
        shaded.tree = tree;
        shaded.meshes.resize(2);
        QVERIFY(view.showPreview(shaded));
        QCOMPARE(view.project(a),anchor);
        const auto filling = view.currentFrame();
        QVERIFY(drawn(view,filling,a) && drawn(view,filling,edge) && !drawn(view,filling,b));
        if (isolate) {
            view.setPreviewHidden({3});
            const auto left = view.currentFrame();
            QVERIFY(drawn(view,left,a) && !drawn(view,left,edge));
            view.setPreviewHidden({});
            QVERIFY(!drawn(view,view.currentFrame(),edge));
        }
        shaded.meshes[1] = shaded.meshes.first();
        shaded.ready = 2;
        QVERIFY(view.showPreview(shaded));
        QCOMPARE(drawn(view,view.currentFrame(),edge),!isolate);
        shaded.finalized = true;
        QVERIFY(view.showPreview(shaded));
        const auto ready = view.currentFrame();
        QVERIFY(drawn(view,ready,a) && drawn(view,ready,b) && !drawn(view,ready,edge));
        QCOMPARE(view.project(a),anchor);
        auto doc = std::make_shared<Document>(*makeDemo());
        doc->generation = shaded.generation;
        QVERIFY(view.setDocument(doc));
        QCOMPARE(view.project(a),anchor);
    }
};

QTEST_MAIN(PreviewViewTests)
#include "preview_view.moc"
