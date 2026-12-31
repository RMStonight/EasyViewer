#include "cad/Measure.h"
#include "cad/Construction.h"
#include "cad/SldprtIndex.h"

#include <BRep_Builder.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS_Face.hxx>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace {
using namespace rcv;
using namespace sldprt;
using Mode = MeasureMode;

void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

Document model() {
    // Intentionally coarse, slightly offset display mesh. None of its
    // vertices can supply the reference dimensions below.
    Handle(Poly_Triangulation) mesh = new Poly_Triangulation(4,2,false,false);
    mesh->SetNode(1,{20.03,10.01,7.0002});
    mesh->SetNode(2,{24.98,10.02,7.0002});
    mesh->SetNode(3,{20.01,14.98,7.0002});
    mesh->SetNode(4,{25.01,15.01,7.0002});
    mesh->SetTriangle(1,Poly_Triangle(1,2,3));
    mesh->SetTriangle(2,Poly_Triangle(2,4,3));
    TopoDS_Face surface;
    BRep_Builder().MakeFace(surface,mesh);
    Document doc;
    doc.generation = 12;
    doc.complete = false;
    doc.nodes.resize(2);
    doc.nodes[0].shape = doc.nodes[1].shape = surface;
    doc.sourceUnit = "m";
    doc.sourceFormat = "SLDPRT";
    const gp_Pnt p(20,10,7);
    Feature circle{Kind::Circle,p,{}, {0,0,1},{1,0,0},2.75,0,2*std::numbers::pi,25};
    const Feature line{Kind::Line,p,{20,15,7},{},{}};
    const Feature flat{Kind::Plane,p,{}, {0,0,1},{}};
    const Feature cyl{Kind::Cylinder,p,{}, {0,0,1},{1,0,0},2.75};
    const Feature vertex{Kind::Vertex,p,{},{},{}};
    auto index = std::make_shared<Index>();
    index->nodes.resize(2);
    index->nodes[0] = {{0,1,{circle,line,flat,cyl,vertex}},{1,2,{circle}},{2,2,{line}}};
    circle.a = {23,14,19};
    circle.last = std::numbers::pi;
    index->nodes[1] = {{0,2,{circle,{Kind::Plane,circle.a,{}, {0,0,-1},{}},
                          {Kind::Plane,circle.a,{}, {1,0,0},{}},{Kind::Vertex,circle.a,{},{},{}}}}};
    doc.sldprt.emplace().index = std::move(index);
    return doc;
}

void verifyCurvesAndSurfaces() {
    auto doc = model();
    auto next = std::make_shared<Index>(*doc.sldprt->index);
    auto& features = next->nodes[1][0].features;
    constexpr double pi = std::numbers::pi;
    const auto add = [&](Feature f) {
        f.source = 100+int(features.size());
        features.append(f);
        return int(features.size()-1);
    };
    const int cone = add({Kind::Cone,{23,14,19},{},{0,0,-1},{1,0,0},5.,0.,0.,0,-pi/6.});
    const int tip = add({Kind::Cone,{20,10,4},{},{0,0,1},{1,0,0},0.,0.,0.,0,pi/4.});
    const int ball = add({Kind::Sphere,{5,0,0},{},{0,0,1},{1,0,0},4.});
    const int ring = add({Kind::Torus,{21,14,15},{},{1,0,0},{0,0,1},3.,0.,0.,0,0.,1.25});
    const int badRing = add({Kind::Torus,{0,0,0},{},{1,0,0},{0,0,1},1.,0.,0.,0,0.,1.25});
    const int badCone = add({Kind::Cone,{0,0,0},{},{1,0,0},{0,0,1},2.});
    const int arc = add({Kind::Circle,{0,0,0},{},{0,0,1},{1,0,0},2.,1.75*pi,2.25*pi});
    const int line = add({Kind::Line,{6,0,0},{8,0,0},{},{}});
    const int line2 = add({Kind::Line,{4,3,0},{4,1,0},{},{}});
    const int otherCircle = add({Kind::Circle,{5,0,0},{},{0,0,1},{1,0,0},1.,0.,2*pi});
    const int almostParallel = add({Kind::Cylinder,{22,13,0},{},{4.e-12,0,1},{0,1,0},2.});
    const int reversed = add({Kind::Cylinder,{23,14,0},{},{0,0,-1},{0,1,0},2.});
    doc.sldprt->index = std::move(next);
    const auto pick = [&](int i){ return entity(doc,1,0,i,SnapKind::Original); };
    const auto cylinder = entity(doc,0,0,3,SnapKind::Original);
    const auto result = [&](Mode mode,const Entity& x,const Entity& y,double expected) {
        auto m = measure(doc,mode,x,y);
        if (!m.ok() || std::abs(m.value-expected)>1.e-8)
            throw std::runtime_error("K2 measurement " + std::to_string(int(mode)) + " " + m.error.toStdString());
        check(m.category==(mode==Mode::Minimum ? "brep" : "analytic"),"wrong category");
        check(m.swapInputs()!=singleInput(mode),"wrong input arity");
        return m;
    };
    const auto angle = result(Mode::SurfaceInfo,pick(cone),{},30.);
    check(angle.angular() && std::abs(angle.semiAngle-30.) < 1.e-10,"cone half angle unit");
    result(Mode::SurfaceInfo,pick(tip),{},45.);
    const auto torus = result(Mode::SurfaceInfo,pick(ring),{},1.25);
    check(!torus.angular() && torus.majorRadius==3. && torus.radius==1.25,"torus radii");
    result(Mode::SurfaceInfo,pick(ball),{},4.);
    result(Mode::Diameter,pick(ball),{},8.);
    result(Mode::SurfaceInfo,cylinder,{},2.75);
    result(Mode::AxisDistance,cylinder,pick(cone),5.);
    result(Mode::AxisDistance,cylinder,pick(tip),0.);
    result(Mode::AxisDistance,cylinder,pick(ring),4.);
    result(Mode::AxisDistance,cylinder,pick(reversed),5.);
    check(measure(doc,Mode::AxisDistance,cylinder,pick(almostParallel)).error.contains("接近平行"),
          "ill-conditioned axis pair");
    const auto length = result(Mode::ArcLength,pick(arc),{},pi);
    check(std::abs(length.sweep-90.) < 1.e-9 && length.radius==2.,"trimmed sweep");
    result(Mode::ArcLength,pick(otherCircle),{},2.*pi);
    result(Mode::Minimum,pick(arc),pick(line),4.);
    result(Mode::Minimum,pick(line),pick(line2),std::sqrt(5.));
    result(Mode::Minimum,pick(arc),pick(otherCircle),2.);
    check(!pick(badRing).valid() && !pick(badCone).valid(),"invalid surfaces");
    check(!measure(doc,Mode::AxisDistance,cylinder,pick(ball)).ok() &&
          !measure(doc,Mode::AxisDistance,pick(cone),pick(cone)).ok() &&
          !measure(doc,Mode::Diameter,pick(cone)).ok() &&
          !measure(doc,Mode::Diameter,pick(ring)).ok() &&
          !measure(doc,Mode::ArcLength,pick(line)).ok() &&
          !measure(doc,Mode::SurfaceInfo,pick(arc)).ok(),"ineligible shape");
    check(!measure(doc,Mode::Minimum,pick(line),pick(line)).ok() &&
          !measure(doc,Mode::Minimum,pick(line),pick(ring)).ok() &&
          !measure(doc,Mode::Minimum,entity(doc,0,0,0,SnapKind::Original),
                     entity(doc,0,1,0,SnapKind::Original)).ok(),"invalid finite boundary");
    auto hi = entity(doc,1,0,arc,SnapKind::Extremum,2.*pi);
    check(hi.valid() && !entity(doc,1,0,arc,SnapKind::Extremum,pi).valid() &&
          !entity(doc,1,0,arc,SnapKind::Extremum,1.75*pi).valid(),"trimmed extremum");
    hi.parameter += .01;
    check(!owns(doc,hi),"tampered extremum");
}

void verify() {
    auto doc = model();
    const auto pick = [&](int n,int f,SnapKind s=SnapKind::Original){ return entity(doc,n,0,f,s); };
    const auto diameter = pick(0,0), edge = pick(0,1), plane = pick(0,2), cylinder = pick(0,3);
    const auto p = pick(0,4), q = pick(1,3), arc = pick(1,0);
    check(doc.meshOnly() && doc.hasSldprtIndex() && doc.canMeasure(),"permissions");
    const auto exact = [&](Mode mode,double expected,const Entity& a,const Entity& b = {}) {
        const auto m = measure(doc,mode,a,b);
        check(m.ok() && m.category=="analytic" && m.note.contains("局部") &&
              std::abs(m.value-expected)<1.e-9,"source parameter measurement");
    };
    exact(Mode::Diameter,5.5,diameter);
    exact(Mode::Diameter,5.5,cylinder);
    exact(Mode::EdgeLength,5.,edge);
    exact(Mode::CenterDistance,13.,diameter,arc);
    exact(Mode::VertexDistance,13.,p,q);
    exact(Mode::VertexDistance,2.5,pick(0,1,SnapKind::Midpoint),pick(0,0,SnapKind::CircleCenter));
    exact(Mode::PointLine,std::sqrt(153.),q,edge);
    exact(Mode::PointPlane,12.,q,plane);
    exact(Mode::PlaneDistance,12.,plane,pick(1,1));
    exact(Mode::PlaneAngle,90.,plane,pick(1,2));
    check(!measure(doc,Mode::PlaneDistance,plane,pick(1,2)).ok() &&
          !measure(doc,Mode::Minimum,plane,pick(1,1)).ok() &&
          !measureBounds(doc,{0}).ok() && !estimateDisplayBounds(doc,{0}).ok(),"support scope");
    check(!measure(doc,Mode::CenterDistance,diameter,pick(0,0)).ok() &&
          !measure(doc,Mode::CenterDistance,diameter,entity(doc,0,1,0,SnapKind::Original)).ok(),
          "same edge on adjacent faces");
    check(!pick(-1,0).valid() && !pick(0,8).valid() && !entity(doc,0,2,0,SnapKind::Original).valid() &&
          !pick(0,0,SnapKind::Midpoint).valid() && !pick(0,2,SnapKind::TangentPlane).valid(),"unavailable picks");
    const auto reject = [&](const Entity& e) { check(!measure(doc,Mode::Diameter,e).ok(),"unbound input"); };
    reject({doc.generation,0,doc.nodes[0].shape});
    auto forged = diameter;
    forged.shape = arc.shape;
    reject(forged);
    forged = diameter;
    forged.node = 1;
    reject(forged);
    forged = diameter;
    ++forged.sldFeature;
    reject(forged);
    forged = diameter;
    forged.sldBinding.reset();
    reject(forged);
    forged = plane;
    forged.snap = SnapKind::TangentPlane;
    check(!validateGuide(doc,forged).isEmpty(),"synthetic support as guide");
    ++doc.generation;
    reject(diameter);
    --doc.generation;
    doc.sldprt->index = std::make_shared<Index>(*doc.sldprt->index);
    reject(diameter);
    doc.sourceUnit = "mm";
    check(!doc.canMeasure() && !pick(0,0).valid(),"wrong source unit");
}
}

int main() try {
    verify();
    verifyCurvesAndSurfaces();
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
