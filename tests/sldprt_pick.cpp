#include "cad/SldprtIndex.h"
#include "view/PickIndex.h"
#include "view/SldprtPick.h"
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS.hxx>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace rcv;
using namespace sldprt;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

Occurrence square(double x, double y, double z, double side) {
    Handle(Poly_Triangulation) mesh = new Poly_Triangulation(4,2,false,false);
    mesh->SetNode(1,{x,y,z});
    mesh->SetNode(2,{x+side,y,z});
    mesh->SetNode(3,{x+side,y+side,z});
    mesh->SetNode(4,{x,y+side,z});
    mesh->SetTriangle(1,Poly_Triangle(1,2,3));
    mesh->SetTriangle(2,Poly_Triangle(1,4,3)); // reversed winding
    TopoDS_Face face;
    BRep_Builder().MakeFace(face,mesh);
    Occurrence out;
    out.shape = face;
    out.bounds = {{x,y,z},{x+side,y+side,z}};
    return out;
}

Document scene() {
    Document doc;
    doc.sourceUnit = "m";
    doc.sourceFormat = "SLDPRT";
    doc.generation = 7;
    doc.nodes = {square(0,0,10,10), square(0,3,0,10), square(4.95,-.05,20,.1)};
    // The first display mesh contains two independently addressable source
    // faces. Its second triangle is a chord of a cylinder of radius 13.
    Feature plane{Kind::Plane,{0,0,10},{},{0,0,1},{1,0,0}};
    Feature arc{Kind::Circle,{5,5,10},{},{0,0,1},{1,0,0},5.,
                1.75*std::numbers::pi,2.25*std::numbers::pi};
    Feature vertex{Kind::Vertex,{10,0,10},{},{},{}};
    Feature edge{Kind::Line,{0,0,10},{10,0,10},{},{}};
    Feature cylinder{Kind::Cylinder,{0,5,22},{},{1,0,0},{0,1,0},13.};
    Feature rear{Kind::Line,{0,3,0},{10,3,0},{},{}};
    auto index = std::make_shared<Index>();
    index->nodes.resize(doc.nodes.size());
    index->nodes[0] = {{0,1,{plane,arc,vertex,edge}},{1,2,{cylinder}}};
    index->nodes[1] = {{0,2,{rear}}};
    // The tiny third body has no validated features. It must still occlude.
    doc.sldprt.emplace().index = std::move(index);
    return doc;
}

void run() {
    const auto doc = scene();
    const PickIndex index(doc);
    const auto pick = [&](double x, double y, TopAbs_ShapeEnum type, FaceUse use = FaceUse::Bounded,
                          SnapKind snap = SnapKind::Original, int hidden = -1) {
        // Both sides of the view plane must participate in depth ordering.
        return pickFeature(doc,index,gp_Lin({x,y,5.},{0,0,-1}),.2,type,snap,use,
                           [&](int n){ return n != hidden; });
    };
    const auto p = pick(7,3,TopAbs_FACE,FaceUse::Plane);
    check(owns(doc,p) && p.node == 0 && p.sldFace == 0, "plane ownership");
    const auto mark = highlightShape(doc,p);
    TopLoc_Location loc;
    const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(mark),loc);
    check(mesh && mesh->NbTriangles() == 1 && mesh->NbNodes() == 3, "untrimmed plane highlighted");
    check(!pick(2,3,TopAbs_FACE,FaceUse::Plane).valid(), "plane leaked into adjacent face");
    const auto cylinder = pick(2,3,TopAbs_SHAPE,FaceUse::Cylinder);
    const auto diameter = measure(doc,MeasureMode::Diameter,cylinder);
    check(cylinder.sldFace == 1 && diameter.ok() && diameter.value == 26., "diameter from display chord");
    for (auto use : {FaceUse::SurfaceInfo, FaceUse::Axis}) {
        check(sameSource(cylinder,pick(2,3,TopAbs_FACE,use)), "cylinder missing from surface selection");
        check(!pick(7,3,TopAbs_FACE,use).valid(), "plane accepted as curved support");
    }

    check(!pick(6,3,TopAbs_EDGE).valid(), "picked through front plate");
    check(pick(6,3,TopAbs_EDGE,FaceUse::Bounded,SnapKind::Original,0).node == 1, "hidden plate occluded");
    check(!pick(5,0,TopAbs_EDGE).valid(), "picked through unindexed face");
    check(!pick(5,.1,TopAbs_VERTEX).valid(), "midpoint obscured despite clear cursor");
    const auto mid = pick(5,.1,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::Original,2);
    check(owns(doc,mid) && mid.snap == SnapKind::Midpoint && mid.sldFeature == 3, "midpoint");
    check(pick(10,0,TopAbs_VERTEX).sldFeature == 2, "shared endpoint");
    check(!pick(10.15,-.15,TopAbs_VERTEX).valid(), "square snap zone exceeded radial tolerance");
    check(!pick(6,.21,TopAbs_EDGE).valid(), "edge tolerance too wide");
    check(pick(6,.19,TopAbs_EDGE).sldFeature == 3, "edge not found inside tolerance");
    check(pick(6,-.1,TopAbs_EDGE).sldFeature == 3, "silhouette edge missed");
    check(!pick(6,-.1,TopAbs_VERTEX).valid(), "arbitrary line point snapped");

    const auto centre = pick(10.1,5,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::CircleCenter);
    check(owns(doc,centre) && centre.snap == SnapKind::CircleCenter && centre.sldFeature == 1,
          "arc spanning periodic seam");
    check(!pick(5,0,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::CircleCenter,2).valid(), "arc extended past trim");
    check(!pick(10.21,5,TopAbs_EDGE,FaceUse::Cylinder).valid(), "rim tolerance too wide");
    const auto rim = pick(9.9,5,TopAbs_SHAPE,FaceUse::Cylinder);
    check(rim.sldFeature == 1 && rim.snap == SnapKind::Original, "diameter did not accept rim");
    const auto pair = pick(10,5,TopAbs_EDGE,FaceUse::Cylinder);
    check(owns(doc,pair) && pair.sldFeature == 1 && pair.snap == SnapKind::Original, "centre distance rim");
    check(!pick(10,5,TopAbs_EDGE).valid(), "round rim picked as line");
    const auto finiteLine = pick(6,.19,TopAbs_EDGE,FaceUse::FiniteEdge);
    const auto finiteArc = pick(10,5,TopAbs_EDGE,FaceUse::FiniteEdge);
    check(owns(doc,finiteLine) && finiteLine.sldFeature == 3 && sameSource(pair,finiteArc),
          "minimum distance requires finite lines and arcs");
    const auto gap = measure(doc,MeasureMode::Minimum,finiteLine,finiteArc);
    check(gap.ok() && std::abs(gap.value-(5.-5./std::sqrt(2.))) < 1.e-7,
          "minimum extended picked arc to full circle");
    check(!measure(doc,MeasureMode::Minimum,pair,finiteArc).ok(), "duplicate edge accepted for minimum");
    const auto length = measure(doc,MeasureMode::ArcLength,pair);
    check(length.ok() && std::abs(length.value-2.5*std::numbers::pi) < 1.e-9,
          "arc length ignored pick trim");
    check(!pick(5,0,TopAbs_EDGE,FaceUse::FiniteEdge).valid(), "minimum picked through unindexed face");
    check(!pick(5,0,TopAbs_EDGE,FaceUse::Cylinder,SnapKind::Original,2).valid(),
          "arc length accepted straight edge");
    const auto extreme = pick(10.1,5,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::Extremum);
    const auto point = snappedPoint(extreme);
    check(owns(doc,extreme) && extreme.snap == SnapKind::Extremum &&
          point && point->Distance({10,5,10}) < 1.e-9, "missed extremum across arc seam");
    check(sameSource(extreme,centre) && !sameHover(extreme,centre), "centre retained over extremum");
    check(!pick(5,0,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::Extremum,2).valid(),
          "extremum extended past arc trim");
    check(pick(10,5,TopAbs_VERTEX,FaceUse::Bounded,SnapKind::Auto).snap == SnapKind::CircleCenter,
          "explicit extremum stole automatic centre");
    // This interior point lies beyond 2*pi in the trimmed interval. It must
    // still be found when a deep zoom makes angular sampling insufficient.
    const gp_Pnt arcPoint(5.+5.*std::cos(.37),5.+5.*std::sin(.37),10.);
    const auto oblique = pickFeature(doc,index,gp_Lin(arcPoint,{.23,.71,-1.}),1.e-9,
        TopAbs_EDGE,SnapKind::Original,FaceUse::Cylinder,[](int){return true;});
    check(sameSource(pair,oblique), "oblique zoomed rim lost beyond seam");
}

// A display proxy with an unindexed occluder covering only the right extremum.
Document covered(Feature feature) {
    auto doc = scene();
    doc.nodes = {square(0,0,10,10), square(8.95,4.95,20,.1)};
    auto index = std::make_shared<Index>();
    index->nodes.resize(2);
    index->nodes[0] = {{0,2,{feature}}};
    doc.sldprt->index = std::move(index);
    return doc;
}

void extrema() {
    Feature circle{Kind::Circle,{5,5,10},{},{0,0,1},{1,0,0},4.,0.,2.*std::numbers::pi};
    const auto doc = covered(circle);
    const PickIndex index(doc);
    const auto pick = [&](double x, double y, bool occlude = false) {
        return pickFeature(doc,index,gp_Lin({x,y,5.},{0,0,-1}),.2,TopAbs_VERTEX,
                           SnapKind::Extremum,FaceUse::Bounded,[&](int n){ return n == 0 || occlude; });
    };
    check(!pick(9,5.1,true).valid(), "occluded extremum selected from clear cursor");
    check(!pick(9,5.21).valid(), "arbitrary rim point picked as extremum");
    const auto right = pick(9,5.1), left = pick(1,5);
    check(owns(doc,right) && owns(doc,left) && sameSource(right,left) &&
          !sameHover(right,left) && sameHover(right,pick(9,5)), "opposite extrema lost identity");
    const auto width = measure(doc,MeasureMode::VertexDistance,right,left);
    check(width.ok() && std::abs(width.value-8.) < 1.e-9, "same rim lost distinct extrema");
    check(!measure(doc,MeasureMode::VertexDistance,right,pick(9,5)).ok(), "duplicate extremum accepted");
    auto forged = right;
    forged.parameter = left.parameter;
    check(!owns(doc,forged) && highlightShape(doc,forged).IsNull(), "altered extremum survived binding");

    circle.last = std::numbers::pi/2.;
    const auto quarter = covered(circle);
    check(!pickFeature(quarter,PickIndex(quarter),gp_Lin({5,9,5},{0,0,-1}),.2,TopAbs_VERTEX,
                       SnapKind::Extremum,FaceUse::Bounded,[](int){return true;}).valid(),
          "open arc endpoint treated as interior extremum");
    circle.last = 2.*std::numbers::pi;
    circle.axis = {1,1,1};
    circle.x = {1,-1,0};
    const auto tilted = covered(circle);
    const double d = 4./std::sqrt(6.);
    const gp_Pnt top(5.-d,5.-d,10.+2.*d);
    const auto high = pickFeature(tilted,PickIndex(tilted),gp_Lin(top,{.1,.2,-1}),.01,TopAbs_VERTEX,
                                  SnapKind::Extremum,FaceUse::Bounded,[](int){return true;});
    const auto z = snappedPoint(high);
    check(owns(tilted,high) && z && z->Distance(top) < 1.e-9, "view replaced world Z extremum");
}

void surfaces() {
    for (const auto kind : {Kind::Cone, Kind::Sphere, Kind::Torus}) {
        // All four corners of the square lie on a circular section.
        Feature f{kind,{5,5,10},{},{0,0,1},{1,0,0},std::sqrt(50.)};
        if (kind == Kind::Cone) f.semiAngle = std::numbers::pi/4.;
        if (kind == Kind::Torus) {
            f.minorRadius = 1.;
            f.radius -= f.minorRadius;
        }
        const auto doc = covered(f);
        const PickIndex index(doc);
        const auto pick = [&](double x, FaceUse use) {
            return pickFeature(doc,index,gp_Lin({x,5,5},{0,0,-1}),.2,
                               use == FaceUse::Cylinder ? TopAbs_SHAPE : TopAbs_FACE,
                               SnapKind::Original,use,[](int){return true;});
        };
        const auto support = pick(5,FaceUse::SurfaceInfo);
        check(owns(doc,support) && support.shape.ShapeType() == TopAbs_FACE, "missing curved support");
        const auto info = measure(doc,MeasureMode::SurfaceInfo,support);
        const double expected = kind == Kind::Cone ? 45. : kind == Kind::Sphere ? f.radius : f.minorRadius;
        check(info.ok() && std::abs(info.value-expected) < 1.e-9, "wrong support selected");
        const auto round = pick(5,FaceUse::Cylinder);
        check(round.valid() == (kind == Kind::Sphere), "diameter support filter");
        if (kind == Kind::Sphere) {
            const auto diameter = measure(doc,MeasureMode::Diameter,round);
            check(diameter.ok() && std::abs(diameter.value-2.*f.radius) < 1.e-9, "sphere diameter");
        }
        check(pick(5,FaceUse::Axis).valid() == (kind != Kind::Sphere), "axis support filter");
        check(!pick(5,FaceUse::Plane).valid(), "curved support accepted as plane");
        check(!pick(9,FaceUse::SurfaceInfo).valid(), "picked support behind unindexed face");
        check(!pick(10.1,FaceUse::SurfaceInfo).valid(), "picked beyond display extent");
        TopLoc_Location loc;
        const auto mark = highlightShape(doc,support);
        const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(mark),loc);
        check(mesh && mesh->NbTriangles() == 2 && mesh->NbNodes() == 4, "curved support highlight untrimmed");
    }
}

void translatedLayers() {
    // Quantization of a large X offset must not create a permissive Z gap
    // through a separate opaque plate.
    constexpr double x = 1.e8;
    auto doc = scene();
    doc.nodes = {square(x,0,1,32), square(x,0,0,32)};
    Feature edge{Kind::Line,{x,0,0},{x+32,0,0},{},{}};
    auto index = std::make_shared<Index>();
    index->nodes.resize(2);
    index->nodes[1] = {{0,2,{edge}}};
    doc.sldprt->index = std::move(index);
    const auto pick = [&](double z) {
        return pickFeature(doc,PickIndex(doc),gp_Lin({x+16,.05,0.},{0,0,z}),.2,
                           TopAbs_EDGE,SnapKind::Original,FaceUse::Bounded,[](int){return true;});
    };
    check(pick(1.).valid() && !pick(-1.).valid(), "large offset allowed picking through plate");
}
} // namespace

int main() try {
    run();
    extrema();
    surfaces();
    translatedLayers();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
