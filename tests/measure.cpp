#include "cad/Measure.h"
#include "cad/Construction.h"
#include "cad/BodySelection.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Builder.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Elips.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Cone.hxx>

#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace rcv;
using enum MeasureMode;

void require(bool condition, const char* what) {
    if (!condition)
        throw std::runtime_error(what);
}

void checkNear(double actual, double expected, const char* what, double tolerance = 1e-8) {
    require(std::abs(actual - expected) <= tolerance, what);
}

void reject(const Measurement& m) {
    require(!m.ok() && !m.error.isEmpty() && std::isnan(m.value) && std::isnan(m.radius),
            "rejected input produced a measurement");
}

struct Sample {
    Document doc;
    Sample() {
        doc.generation = 91;
        doc.sourceFormat = "B-Rep";
        doc.sourceUnit = "mm";
    }
    Entity add(TopoDS_Shape shape, int parent = -1) {
        const auto index = static_cast<int>(doc.nodes.size());
        Occurrence node;
        node.parent = parent;
        node.id = QString::number(index);
        node.name = "同名实例";
        node.shape = shape;
        doc.nodes.append(node);
        return {doc.generation, index, shape};
    }
    Measurement get(MeasureMode mode, Entity a = {}, Entity b = {}) const {
        auto m = measure(doc, mode, a, b);
        if (!m.ok())
            throw std::runtime_error(m.error.toStdString());
        require(m.generation == doc.generation && m.mode == mode && !m.note.isEmpty(), "metadata");
        return m;
    }
};

TopLoc_Location translate(double x, double y, double z) {
    gp_Trsf transform;
    transform.SetTranslation(gp_Vec(x, y, z));
    return transform;
}

void basic() {
    Sample s;
    const gp_Pnt a(1e8, -4., 12.);
    const gp_Pnt b(1e8 - 3., 0., 0.);
    const auto p = s.add(BRepBuilderAPI_MakeVertex(a).Shape());
    const auto q = s.add(BRepBuilderAPI_MakeVertex(b).Shape());
    const auto copy = s.add(p.shape);
    const auto line = s.add(BRepBuilderAPI_MakeEdge(a, b).Shape());
    const auto d = s.get(VertexDistance, p, q);
    checkNear(d.value, 13., "vertex distance");
    require(d.delta == std::array{-3., 4., -12.}, "signed vertex delta");
    checkNear(s.get(VertexDistance, p, copy).value, 0., "distinct coincident instances");
    checkNear(s.get(EdgeLength, line).value, d.value, "finite line");
    reject(measure(s.doc, VertexDistance, p, p));
    reject(measure(s.doc, VertexDistance, p));
    reject(measure(s.doc, VertexDistance, p, line));
    auto stale = p;
    ++stale.generation;
    reject(measure(s.doc, VertexDistance, stale, q));
    reject(measure(s.doc, Bounds, stale));
    auto foreign = p;
    foreign.shape = q.shape;
    reject(measure(s.doc, VertexDistance, foreign, q));
    auto degenerate = BRepBuilderAPI_MakeEdge(a, b).Edge();
    BRep_Builder{}.Degenerated(degenerate, true);
    const auto bad = s.add(degenerate);
    const auto infinite = s.add(BRepBuilderAPI_MakeEdge(gp_Lin(gp::OX())).Shape());
    reject(measure(s.doc, EdgeLength, bad));
    reject(measure(s.doc, EdgeLength, infinite));
    reject(measure(s.doc, Minimum, infinite, line));
    require(!segmentMidpoint({}) && !segmentMidpoint(p.shape) && !segmentMidpoint(bad.shape)
            && !segmentMidpoint(infinite.shape), "non-segment produced a midpoint");
    s.doc.sourceUnit.clear();
    reject(measure(s.doc, EdgeLength, line));
}

void midpoints() {
    Sample s;
    const auto edge = BRepBuilderAPI_MakeEdge(gp_Lin(gp::OX()), 3.25, 12.75).Shape();
    gp_Trsf placement;
    placement.SetRotation(gp::OZ(), std::numbers::pi / 2.);
    placement.SetTranslationPart({4.125, -5., 7.25});
    auto a = s.add(edge.Reversed().Moved(placement));
    auto b = s.add(a.shape.Moved(translate(-3., 4., -12.)));
    a.snap = b.snap = SnapKind::Midpoint;
    const gp_Pnt expected(4.125, 3., 7.25);
    const auto snap = segmentMidpoint(a.shape);
    require(snap.has_value(), "trimmed segment not recognized");
    checkNear(snap->Distance(expected), 0., "world midpoint of rotated and reversed edge");
    const auto d = s.get(VertexDistance, a, b);
    checkNear(d.value, 13., "midpoints of repeated occurrences");
    checkNear(d.a.Distance(expected), 0., "midpoint anchor");
    checkNear(d.delta[2], -12., "midpoint signed delta");
    const auto vertex = s.add(BRepBuilderAPI_MakeVertex({4.125, 3., 5.}).Shape());
    checkNear(s.get(VertexDistance, vertex, a).value, 2.25, "vertex to midpoint");
    const auto xy = s.add(BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()), -1., 1., -1., 1.).Shape());
    const auto projected = s.get(PointPlane, a, xy);
    checkNear(projected.value, expected.Z(), "midpoint to plane");
    checkNear(s.get(PointPlane, xy, a).a.Distance(projected.b), 0., "reversed midpoint projection");
    reject(measure(s.doc, VertexDistance, a, a));
    reject(measure(s.doc, EdgeLength, a));
    reject(measure(s.doc, Minimum, a, b));
    reject(measure(s.doc, Bounds, a));
    auto wrong = a;
    wrong.node = b.node;
    reject(measure(s.doc, VertexDistance, wrong, vertex));
    wrong = a;
    ++wrong.generation;
    reject(measure(s.doc, VertexDistance, wrong, vertex));
    auto arc = s.add(BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(), 1.25), .1, .9).Shape());
    arc.snap = SnapKind::Midpoint;
    require(!segmentMidpoint(arc.shape), "arc produced a midpoint");
    reject(measure(s.doc, VertexDistance, a, arc));
    auto shortEdge = BRepBuilderAPI_MakeEdge(gp_Lin(gp::OX()), 0., .002).Edge();
    BRep_Builder{}.UpdateEdge(shortEdge, .003);
    require(!segmentMidpoint(shortEdge), "midpoint within edge tolerance");
    s.doc.complete = false;
    reject(measure(s.doc, VertexDistance, a, b));
    s.doc.partialMeasurement = true;
    checkNear(s.get(VertexDistance, a, b).value, d.value, "verified local midpoint");
    s.doc.complete = true;
    s.doc.sourceFormat = "GLB";
    reject(measure(s.doc, VertexDistance, a, b));
}

void derivedPoints() {
    Sample s;
    const gp_Circ rim(gp::XOY(), 6.);
    auto a = s.add(BRepBuilderAPI_MakeEdge(rim, 2., 4.).Shape().Moved(translate(7.,0.,9.)));
    auto b = s.add(BRepBuilderAPI_MakeEdge(rim).Shape().Moved(translate(7.,8.,3.)));
    auto plane = s.add(BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()),-1.,1.,-1.,1.).Shape());
    auto vertex = s.add(BRepBuilderAPI_MakeVertex({4.,4.,9.}).Shape());
    const double centers = s.get(CenterDistance, a, b).value;
    a.snap = b.snap = SnapKind::CircleCenter;
    checkNear(s.get(VertexDistance,a,vertex).value,5.,"arc center to vertex");
    checkNear(s.get(VertexDistance,a,b).value,centers,"same as center-distance tool");
    checkNear(s.get(PointPlane,a,plane).value,9.,"arc center to infinite plane");
    checkNear(s.get(PointPlane,plane,a).a.Distance({7.,0.,0.}),0.,"arc center foot");
    auto tip = a;
    tip.snap = SnapKind::Extremum;
    tip.parameter = std::numbers::pi;
    checkNear(s.get(VertexDistance,tip,a).value,6.,"tip to center of same curve");
    checkNear(s.get(PointPlane,tip,plane).a.Distance({1.,0.,9.}),0.,"extremum projection");
    auto outer = b, opposite = b;
    outer.snap = opposite.snap = SnapKind::Extremum;
    opposite.parameter = std::numbers::pi;
    checkNear(s.get(VertexDistance,outer,opposite).value,12.,"opposite points of one rim");
    reject(measure(s.doc,VertexDistance,tip,tip));
    tip.parameter += .01;
    reject(measure(s.doc,VertexDistance,tip,vertex));
    reject(measure(s.doc,Minimum,a,b));
    reject(measure(s.doc,Diameter,a));
    reject(measure(s.doc,CenterDistance,a,b));
    auto straight = s.add(BRepBuilderAPI_MakeEdge(gp_Pnt(),gp_Pnt(1.,1.,1.)).Shape());
    straight.snap = SnapKind::CircleCenter;
    reject(measure(s.doc,VertexDistance,straight,a));
    auto blocked = std::make_shared<TopTools_MapOfShape>();
    s.doc.nodes[a.node].measurementGeometry = blocked;
    reject(measure(s.doc,VertexDistance,a,vertex));
    tip.parameter = std::numbers::pi;
    reject(measure(s.doc,PointPlane,tip,plane));
}

void guides() {
    Sample s;
    const gp_Ax3 frame({0.,0.,0.},gp::DZ(),gp::DX());
    auto face = s.add(BRepBuilderAPI_MakeFace(gp_Cylinder(frame,10.),0.,2.*std::numbers::pi,0.,12.).Shape()
                      .Moved(translate(100.,0.,0.)));
    const auto p = s.add(BRepBuilderAPI_MakeVertex({115.,4.,15.}).Shape());
    const gp_Lin ray({130.,.05,5.},-gp::DX());
    const auto create = [&](SnapKind k) {
        auto hit = locateGuide(face,k,ray,{},.1);
        require(hit && validateGuide(s.doc,*hit).isEmpty(),"cylinder construction");
        return *hit;
    };
    auto point = create(SnapKind::SurfacePoint), tangent = create(SnapKind::TangentPlane);
    const auto axis = create(SnapKind::AxisLine), normal = create(SnapKind::NormalLine);
    require(point.aligned && tangent.aligned && normal.aligned,"axis snap");
    checkNear(snappedPoint(point)->Distance({110.,0.,5.}),0.,"front hit and location");
    checkNear(s.get(PointPlane,p,tangent).value,5.,"tangent plane");
    checkNear(s.get(PointPlane,point,tangent).value,0.,"contact with own tangent plane");
    checkNear(s.get(PointLine,normal,p).value,std::hypot(4.,10.),"distance to normal");
    checkNear(s.get(PointLine,point,axis).value,10.,"axis distance");
    checkNear(s.get(VertexDistance,p,point).value,std::hypot(5.,4.,10.),"distance to selected cylinder contact");
    auto opposite = tangent;
    opposite.parameter = std::numbers::pi;
    checkNear(s.get(PlaneDistance,tangent,opposite).value,20.,"two planes on one face");
    opposite.parameter *= .5;
    checkNear(s.get(PlaneAngle,tangent,opposite).value,90.,"tangent angle");
    reject(measure(s.doc,PlaneDistance,tangent,opposite));
    reject(measure(s.doc,PointPlane,p,face));
    reject(measure(s.doc,Minimum,p,face));
    reject(measure(s.doc,Minimum,point,face));
    reject(measure(s.doc,Minimum,normal,face));
    reject(measure(s.doc,PointPlane,p,point));
    reject(measure(s.doc,PlaneDistance,tangent,tangent));
    auto straight = s.add(BRepBuilderAPI_MakeEdge(gp_Pnt(100.,0.,0.),gp_Pnt(101.,0.,0.)).Shape());
    checkNear(s.get(PointLine,p,straight).value,std::hypot(4.,15.),"extend line");
    auto rim = s.add(BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(),10.)).Shape());
    auto edgeTangent = locateGuide(rim,SnapKind::TangentLine,ray,{10.,.01,0.},.1);
    require(edgeTangent && edgeTangent->aligned,"tangent extremum");
    checkNear(s.get(PointLine,p,*edgeTangent).value,std::hypot(105.,15.),"edge tangent");
    rim.snap = SnapKind::CircleCenter;
    checkNear(s.get(PointLine,rim,*edgeTangent).diameterA,20.,"diameter on point input");
    reject(measure(s.doc,PointLine,rim,face));
    auto outside = point;
    outside.v = 18.;
    require(!guideFrame(outside),"outside trimming limits");
    require(!locateGuide(face,SnapKind::SurfacePoint,gp_Lin({120.,0.,15.},-gp::DX()),{},.2),"no extension beyond trim");
    tangent.generation++;
    reject(measure(s.doc,PointPlane,p,tangent));
    auto preview = std::make_shared<TopTools_MapOfShape>();
    preview->Add(face.shape);
    s.doc.nodes[face.node].analyticSupports = preview;
    reject(measure(s.doc,PointLine,p,axis));
    reject(measure(s.doc,VertexDistance,p,point));
    const auto sphere = s.add(BRepBuilderAPI_MakeFace(gp_Sphere(frame,8.)).Shape());
    const auto pole = locateGuide(sphere,SnapKind::TangentPlane,gp_Lin({.02,0.,16.},-gp::DZ()),{},.1);
    require(pole && pole->aligned,"sphere pole");
    checkNear(s.get(PointPlane,p,*pole).value,7.,"pole plane");
    const auto cone = s.add(BRepBuilderAPI_MakeFace(gp_Cone(frame,.45,5.),0.,
                                          2.*std::numbers::pi,0.,10.).Shape());
    const auto coneAxis = locateGuide(cone,SnapKind::AxisLine,gp_Lin({20.,1.,3.},-gp::DX()),{},.2);
    require(bool(coneAxis),"cone axis");
    checkNear(s.get(PointLine,p,*coneAxis).value,std::hypot(115.,4.),"cone axis distance");
    auto autoInput = p;
    autoInput.snap=SnapKind::Auto;
    reject(measure(s.doc,VertexDistance,autoInput,rim));
}

void originalSupports() {
    Sample s;
    const auto vertex = s.add(BRepBuilderAPI_MakeVertex({0,0,5}).Shape());
    const auto xy = s.add(BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()),-2.,2.,-2.,2.).Shape());
    const auto upper = s.add(xy.shape.Moved(translate(0.,0.,7.)));
    const auto wall = s.add(BRepBuilderAPI_MakeFace(gp_Cylinder(gp::XOY(),3.),0.,2.,0.,1.).Shape());
    s.doc.complete = false;
    s.doc.partialMeasurement = true;
    for (const auto& input : {xy,wall}) {
        auto& node = s.doc.nodes[input.node];
        node.geometryOmitted = true;
        node.measurementGeometry = std::make_shared<TopTools_MapOfShape>();
        auto support = std::make_shared<TopTools_MapOfShape>();
        support->Add(input.shape);
        node.analyticSupports = support;
    }
    checkNear(s.get(PointPlane,vertex,xy).value,5.,"verified plane support");
    checkNear(s.get(PlaneDistance,xy,upper).value,7.,"parallel plane support");
    checkNear(s.get(PlaneAngle,xy,upper).value,0.,"plane orientation");
    checkNear(s.get(Diameter,wall).value,6.,"verified cylinder support");
    require(s.get(Diameter,wall).note.contains("边界"),"missing support-only diagnostic");
    reject(measure(s.doc,Minimum,xy,upper));
    reject(measure(s.doc,Minimum,wall,upper));
    reject(measure(s.doc,PointPlane,vertex,wall));
    reject(measure(s.doc,Diameter,xy));
    reject(measureBounds(s.doc,{xy.node}));
    require(!validateInput(s.doc,Minimum,xy,false).isEmpty(),"finite range not validated");
}

void ranges() {
    Sample s;
    const auto parent = s.add({});
    const std::array size{7.375, 2.125, 19.625};
    const auto box = BRepPrimAPI_MakeBox(size[0], size[1], size[2]).Shape();
    const auto left = s.add(box.Moved(translate(-9., 0., -4.)), parent.node);
    const auto right = s.add(box.Moved(translate(6., 2., 0.)), parent.node);
    s.add(box.Moved(translate(100., 0., 0.)));
    for (int axis = 0; axis < 3; ++axis)
        checkNear(s.get(Bounds, left).bounds.span(axis), size[axis], "arbitrary box size");
    checkNear(s.get(Bounds, parent).bounds.span(0), size[0] + 15., "parent extent");
    const auto whole = s.get(Bounds);
    checkNear(whole.bounds.span(0), size[0] + 109., "whole-document extent");
    const auto selected = measureBounds(s.doc, {parent.node, left.node, right.node});
    require(selected.ok(), "multi-node bounds");
    require(whole.note.contains("包含隐藏件") && !selected.note.contains("包含隐藏件"),
            "hidden-parts note only applies to whole-document bounds");
    checkNear(selected.bounds.span(1), size[1] + 2., "selected subtree extent");
    reject(measureBounds(s.doc, {-1}));
    auto vertex = TopExp_Explorer(left.shape, TopAbs_VERTEX).Current();
    require(validateInput(s.doc, VertexDistance, {s.doc.generation, left.node, vertex}, false).isEmpty(),
            "valid subshape");
    require(!validateInput(s.doc, VertexDistance, {s.doc.generation, right.node, vertex}, false).isEmpty(),
            "foreign world placement accepted");
    Sample empty;
    reject(measure(empty.doc, Bounds));
    Sample mesh;
    mesh.doc.sourceFormat = "STL";
    Handle(Poly_Triangulation) triangle = new Poly_Triangulation(3, 1, false);
    triangle->SetNode(1, {-1., 2., 0.});
    triangle->SetNode(2, {1., 2., 0.});
    triangle->SetNode(3, {0., 3., 1.});
    triangle->SetTriangle(1, Poly_Triangle(1, 2, 3));
    TopoDS_Face face;
    BRep_Builder{}.MakeFace(face, triangle);
    const auto instance = mesh.add(face.Moved(translate(10., -5., 2.)));
    const auto approx = mesh.get(Bounds, instance);
    require(approx.category == "mesh_approx" && approx.bounds.min == std::array{9., -3., 2.},
            "use world mesh vertices and label approximation");
    reject(measure(mesh.doc, Diameter, instance));
}

void splitPermissions() {
    Sample s;
    s.doc.sourceFormat = "STEP";
    s.doc.complete = false;
    s.doc.partialMeasurement = true;
    s.doc.recovery.emplace();
    BRep_Builder builder;
    TopoDS_Compound mixed;
    builder.MakeCompound(mixed);
    const auto cube = BRepPrimAPI_MakeBox(3., 3., 3.).Shape();
    const auto copy = cube.Moved(translate(10., 0., 0.));
    builder.Add(mixed, cube);
    builder.Add(mixed, copy);
    const Entity edge{s.doc.generation, 1, TopExp_Explorer(cube, TopAbs_EDGE).Current()};
    const Entity other{s.doc.generation, 2, TopExp_Explorer(copy, TopAbs_EDGE).Current()};
    auto permitted = std::make_shared<TopTools_MapOfShape>();
    permitted->Add(edge.shape);
    Occurrence part;
    part.shape = mixed;
    part.geometryOmitted = true;
    part.measurementGeometry = permitted;
    appendSelectableBodies(s.doc, part);
    const auto& nodes = s.doc.nodes;
    require(nodes.size() == 3 && !nodes[0].measurementGeometry &&
            nodes[1].measurementGeometry && nodes[1].measurementGeometry->Contains(edge.shape) &&
            nodes[2].measurementGeometry && nodes[2].measurementGeometry->IsEmpty(),
            "body split did not isolate permissions by world placement");
    checkNear(s.get(EdgeLength, edge).value, 3., "permitted edge after body split");
    reject(measure(s.doc, EdgeLength, other));
    reject(measure(s.doc, Minimum, {s.doc.generation, 1, cube}, {s.doc.generation, 2, copy}));
    s.doc.nodes[1].geometryOmitted = false;
    reject(measureBounds(s.doc, {1})); // A permitted edge cannot authorize the entire solid.
    s.doc.nodes[2].measurementGeometry.reset();
    reject(measure(s.doc, EdgeLength, other)); // Missing provenance on a damaged recovery leaf.
}

void partialDocument() {
    Sample s;
    const auto root = s.add({});
    const auto branch = s.add({}, root.node);
    const auto box = BRepPrimAPI_MakeBox(3.25, 4., 5.).Shape();
    const auto first = s.add(box, branch.node);
    const auto second = s.add(box.Moved(translate(8., 0., 0.)), branch.node);
    s.doc.complete = false;
    reject(measure(s.doc, Minimum, first, second));
    s.doc.partialMeasurement = true;
    const auto gap = s.get(Minimum, first, second);
    checkNear(gap.value, 4.75, "local interval");
    checkNear(gap.delta[0], 4.75, "signed witness separation");
    checkNear(s.get(Minimum, second, first).delta[0], -4.75, "swapped witness separation");
    require(gap.note.contains("局部"), "unqualified partial result");
    reject(measureBounds(s.doc, {}));
    reject(measure(s.doc, Bounds, root));
    reject(measureBounds(s.doc, {first.node, second.node}));
    require(!validateInput(s.doc, Bounds, root, false).isEmpty(), "whole assembly accepted");
    checkNear(s.get(Bounds, first).bounds.span(0), 3.25, "verified local box");

    // A face with an inconsistent edge cannot establish a reliable target.
    // Its sound sibling in the same occurrence should still be measurable.
    BRep_Builder builder;
    const auto face = BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()), -2., 2., -2., 2.).Shape();
    const auto edge = TopoDS::Edge(TopExp_Explorer(face, TopAbs_EDGE).Current());
    builder.SameParameter(edge, false);
    require(!BRepCheck_Analyzer(face).IsValid(), "fault injection did not invalidate face");
    const auto rim = BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(), 2.625)).Shape();
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    builder.Add(compound, face);
    builder.Add(compound, rim);
    const auto mixed = s.add(compound, root.node);
    const Entity circle{s.doc.generation, mixed.node, rim};
    const Entity invalid{s.doc.generation, mixed.node, face};
    require(validateInput(s.doc, CenterDistance, circle, false).isEmpty(), "sound edge rejected");
    checkNear(s.get(Diameter, circle).value, 5.25, "sound subshape of invalid occurrence");
    checkNear(s.get(Bounds, branch).bounds.span(0), 11.25, "verified local subtree");
    require(!validateInput(s.doc, PlaneDistance, invalid, false).isEmpty(), "invalid face selected");
    const Entity vertex{s.doc.generation, first.node, TopExp_Explorer(box, TopAbs_VERTEX).Current()};
    reject(measure(s.doc, PointPlane, vertex, invalid));
    reject(measure(s.doc, Minimum, circle, invalid));
    reject(measure(s.doc, Bounds, mixed));
    auto foreign = circle;
    foreign.node = second.node;
    reject(measure(s.doc, Diameter, foreign));

    s.doc.nodes[first.node].geometryOmitted = true;
    reject(measure(s.doc, Bounds, first));
    reject(measure(s.doc, Bounds, branch));
    checkNear(s.get(Minimum, first, second).value, gap.value, "retained solids remain measurable");
    s.doc.nodes[first.node].geometryOmitted = false;
    s.doc.nodes[branch.node].geometryOmitted = true;
    reject(measure(s.doc, Bounds, branch));
    checkNear(s.get(Bounds, first).bounds.span(0), 3.25, "sound leaf of an incomplete subtree");

    s.doc.sourceUnit = " ";
    reject(measure(s.doc, Diameter, circle));
    s.doc.sourceUnit = "mm";
    s.doc.internalUnit = "in";
    reject(measure(s.doc, Diameter, circle));
    s.doc.internalUnit = "mm";
    s.doc.sourceFormat = "STL";
    reject(measure(s.doc, Diameter, circle));
}

void circles() {
    Sample s;
    const gp_Circ circle(gp::XOY(), 2.125);
    const auto arc = s.add(BRepBuilderAPI_MakeEdge(circle, .2, 1.8).Shape());
    const auto rim = s.add(BRepBuilderAPI_MakeEdge(circle).Shape());
    const auto moved = s.add(rim.shape.Moved(translate(6., -2., -4.)));
    const auto wall = s.add(BRepBuilderAPI_MakeFace(gp_Cylinder(gp::XOY(), 1.875),
                                                    0., 2 * std::numbers::pi, 2., 5.).Shape());
    const auto m = s.get(Diameter, arc);
    require(m.note.contains("所在圆"), "arc semantics");
    checkNear(m.value, 2. * circle.Radius(), "arc diameter");
    checkNear(s.get(Diameter, wall).value, 3.75, "cylinder diameter");
    const auto forward = s.get(CenterDistance, rim, moved);
    const auto reverse = s.get(CenterDistance, moved, rim);
    checkNear(forward.value, std::sqrt(56.), "cross-height centers");
    checkNear(forward.diameterA, 2 * circle.Radius(), "first diameter");
    checkNear(forward.diameterB, 2 * circle.Radius(), "second diameter");
    checkNear(forward.delta[2], -4., "signed height");
    for (int i = 0; i < 3; ++i)
        checkNear(reverse.delta[i], -forward.delta[i], "swapped sign");
    reject(measure(s.doc, CenterDistance, wall, rim));
    reject(measure(s.doc, EdgeLength, rim));
    const auto ellipse = s.add(BRepBuilderAPI_MakeEdge(gp_Elips(gp::XOY(), 2., 1.)).Shape());
    reject(measure(s.doc, Diameter, ellipse));
    TColgp_Array1OfPnt poles(1, 4);
    poles(1) = {0., 0., 0.};
    poles(2) = {1., 4., 0.};
    poles(3) = {2., 2., 0.};
    poles(4) = {4., 0., 0.};
    const auto spline = s.add(BRepBuilderAPI_MakeEdge(GeomAPI_PointsToBSpline(poles).Curve()).Shape());
    require(!segmentMidpoint(spline.shape), "spline produced a midpoint");
    reject(measure(s.doc, Diameter, spline));
    reject(measure(s.doc, CenterDistance, rim, spline));
    const auto tiny = s.add(BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(), 1e-4)).Shape());
    checkNear(s.get(Diameter, tiny).value, 2e-4, "tiny circle", 1e-12);
}

void displayPrecision() {
    for (double deflection : {.8, .002}) {
        Sample s;
        const auto cylinder = BRepPrimAPI_MakeCylinder(3.875, 17.625).Shape();
        BRepMesh_IncrementalMesh mesh(cylinder, deflection, false, deflection > .1 ? .7 : .1);
        require(mesh.IsDone(), "display mesh");
        const auto solid = s.add(cylinder);
        QVector<Entity> rims;
        for (TopExp_Explorer it(cylinder, TopAbs_EDGE); it.More(); it.Next()) {
            Entity edge{s.doc.generation, solid.node, it.Current()};
            if (validateInput(s.doc, CenterDistance, edge, false).isEmpty()
                && (rims.empty() || !rims.front().shape.IsSame(edge.shape)))
                rims.append(edge);
            if (rims.size() == 2)
                break;
        }
        require(rims.size() == 2, "cylinder rims");
        checkNear(s.get(Diameter, rims[0]).value, 7.75, "diameter independent of mesh");
        checkNear(s.get(CenterDistance, rims[0], rims[1]).value, 17.625, "center distance independent of mesh");
    }
}

void planes() {
    Sample s;
    const auto flat = [&](gp_Pnt origin, gp_Dir normal) {
        return s.add(BRepBuilderAPI_MakeFace(gp_Pln(origin, normal), -1., 1., -1., 1.).Shape());
    };
    const auto xy = flat({}, gp::DZ());
    auto upper = flat({10., 0., 5.}, gp::DZ());
    upper.shape.Reverse();
    const auto point = s.add(BRepBuilderAPI_MakeVertex({11., 0., -3.}).Shape());
    const auto projected = s.get(PointPlane, point, xy);
    checkNear(projected.value, 3., "infinite-plane distance");
    checkNear(projected.b.X(), 11., "foot beyond boundary");
    checkNear(projected.b.Z(), 0., "foot height");
    const auto swapped = s.get(PointPlane, xy, point);
    checkNear(swapped.a.Distance(projected.b), 0., "point-plane swap keeps the foot");
    checkNear(projected.delta[2], 3., "point-to-foot height");
    checkNear(swapped.delta[2], -3., "foot-to-point height");
    checkNear(s.get(PlaneDistance, xy, upper).value, 5., "antiparallel spacing");
    checkNear(s.get(PlaneDistance, upper, xy).delta[2], -5., "swapped plane spacing");
    checkNear(s.get(PlaneAngle, xy, upper).value, 0., "antiparallel angle");
    checkNear(s.get(Minimum, xy, upper).value, std::sqrt(89.), "finite-face separation");
    const auto slant = flat({}, gp_Dir(.5, 0., -std::sqrt(.75)));
    checkNear(s.get(PlaneAngle, xy, slant).value, 30., "acute angle");
    reject(measure(s.doc, PlaneDistance, xy, slant));
    const auto low = flat({0., 0., 2.}, gp_Dir(.99e-7, 0., 1.));
    const auto high = flat({0., 0., 2.}, gp_Dir(1.01e-7, 0., 1.));
    checkNear(s.get(PlaneDistance, xy, low).value, 2., "parallel threshold");
    const auto nearParallel = flat({1e5, 0., 2.}, gp_Dir(.99e-7, 0., 1.));
    checkNear(s.get(PlaneDistance, xy, nearParallel).value, s.get(PlaneDistance, nearParallel, xy).value,
         "parallel tolerance must not break symmetry");
    reject(measure(s.doc, PlaneDistance, xy, high));
}

void gaps() {
    Sample s;
    const auto cube = BRepPrimAPI_MakeBox(6., 6., 6.).Shape();
    const auto outer = s.add(cube);
    const auto touching = s.add(cube.Moved(translate(6., 0., 0.)));
    const auto inside = s.add(BRepPrimAPI_MakeBox(gp_Pnt(1., 1., 1.), 2., 2., 2.).Shape());
    const auto overlap = s.add(cube.Moved(translate(4., 2., 1.)));
    for (const auto& other : {touching, inside, overlap}) {
        const auto m = s.get(Minimum, outer, other);
        checkNear(m.value, 0., "touch, inclusion, or intersection");
        require(m.note.contains("无正间隔"), "ambiguous zero semantics");
    }
    const auto distantBox = s.add(cube.Moved(translate(10., 0., 0.)));
    const auto m = s.get(Minimum, outer, distantBox);
    checkNear(m.a.Distance(m.b), 4., "witness points");
    const auto rim = BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(), 1.5)).Shape();
    const auto a = s.add(rim);
    const auto b = s.add(rim.Moved(translate(3., 0., 0.)));
    checkNear(s.get(Minimum, a, b).value, 0., "tangent circles");
    reject(measure(s.doc, Minimum, a, distantBox));
    TopoDS_Solid invalid;
    BRep_Builder{}.MakeSolid(invalid);
    const auto bad = s.add(invalid);
    reject(measure(s.doc, Minimum, bad, outer));
    auto wrap = [](const TopoDS_Shape& value) {
        BRep_Builder builder;
        TopoDS_Compound group;
        builder.MakeCompound(group);
        builder.Add(group,value);
        return group;
    };
    const auto wrappedEdge = s.add(wrap(wrap(rim)));
    const auto face = TopExp_Explorer(cube, TopAbs_FACE).Current();
    const auto wrappedFace = s.add(wrap(wrap(face)));
    require(!validateInput(s.doc,Minimum,wrappedFace,false).isEmpty(),"face in compound accepted as solid");
    reject(measure(s.doc,Minimum,wrappedEdge,wrappedFace));
    const auto wrappedSolid = s.add(wrap(wrap(cube)));
    checkNear(s.get(Minimum,wrappedSolid,distantBox).value,4.,"wrapped solid");
}
} // namespace

int main() {
    try {
        basic();
        midpoints();
        derivedPoints();
        guides();
        originalSupports();
        ranges();
        splitPermissions();
        partialDocument();
        circles();
        displayPrecision();
        planes();
        gaps();
        std::cout << "G01-G10 generated geometry checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Measurement test failed: " << e.what() << '\n';
        return 1;
    }
}
