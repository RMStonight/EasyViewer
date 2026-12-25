#include "cad/XtBlend.h"
#include "cad/XtGeometry.h"
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Plane.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp.hxx>
#include <gp_Elips.hxx>
#include <iostream>

using namespace rcv::xt::rolling;

namespace {
void verify(const TopoDS_Face& face, double expectedArea) {
    if (!BRepCheck_Analyzer(face).IsValid()) throw std::runtime_error("invalid rolling-ball face");
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(face,properties,1.e-6);
    if (std::abs(properties.Mass()-expectedArea)>expectedArea*.002)
        throw std::runtime_error("unexpected strip area");
    if (!BRepMesh_IncrementalMesh(face,.05).IsDone()) throw std::runtime_error("strip meshing failed");
}

template<typename F>
void rejects(F f) {
    try { f(); }
    catch (const Rejected&) { return; }
    throw std::runtime_error("unmatched rolling-ball boundary accepted");
}

void quarterCylinder() {
    Handle(Geom_Plane) a = new Geom_Plane(gp::Origin(),gp::DX());
    Handle(Geom_Plane) b = new Geom_Plane(gp::Origin(),gp::DY());
    Envelope ball(a,b,true,true,2.);
    std::array<QVector<gp_Pnt>,2> sides{QVector<gp_Pnt>{{0,2,0},{0,2,6}},
                                        QVector<gp_Pnt>{{2,0,6},{2,0,0}}};
    QVector<TopoDS_Edge> caps;
    for (double z : {0.,6.}) {
        gp_Circ circle(gp_Ax2({2.,2.,z},gp::DZ(),-gp::DX()),2.);
        caps.append(BRepBuilderAPI_MakeEdge(circle,0.,std::numbers::pi/2.).Edge());
    }
    verify(patch(ball,sides,caps),6.*std::numbers::pi);
    caps[0]=ball.endArc(sides[1].last(),sides[0].first());
    verify(patch(ball,sides,caps),6.*std::numbers::pi);
    rejects([&] { ball.endArc(sides[1].last(),sides[0].last()); });
    rejects([&] { patch(ball,sides,{caps[0],caps[0]}); });
    rejects([&] { patch(ball,sides,{}); });
    std::reverse(sides[1].begin(),sides[1].end());
    rejects([&] { patch(ball,sides,caps); });
    std::reverse(sides[1].begin(),sides[1].end());
    sides[1].last().SetX(1.99);
    rejects([&] { patch(ball,sides,caps); });
}

void sweepRetry() {
    // Split one straight generatrix in two. The five-edge strip needs the
    // second pass to project the whole loop onto a pipe around the spine.
    using namespace rcv::xt;
    Nodes nodes;
    nodes[1] = {14,{0,0,0,0,0,2,0,3,'+'}};
    nodes[2] = {15,{0,0,10,1,0}};
    nodes[3] = {56,{0,0,0,0,0,0,'+','R',4,5,6,2,2}};
    nodes[4] = {50,{0,0,0,0,0,0,'+',0,0,0,1,0,0,0,1,0}};
    nodes[5] = {50,{0,0,0,0,0,0,'+',0,0,0,0,1,0,1,0,0}};
    nodes[6] = {38,{0,0,0,0,0,0,'+',4,5,7}};
    nodes[7] = {40,{0,0,3,0,0,0,0,2,2,-1,2,2,3,2,2,7}};
    const gp_Pnt points[] = {{2,0,0},{2,0,3},{2,0,6},{0,2,6},{0,2,0}};
    for (int i = 0; i < 5; ++i) {
        const auto& p = points[i];
        const double sign = i == 3 ? '-' : '+';
        nodes[10+i] = {17,{0,2,10.+(i+1)%5,10.+(i+4)%5,20.+i,0,40.+i,0,0,sign}};
        nodes[20+i] = {18,{0,0,0,0,0,30.+i,0}};
        nodes[30+i] = {29,{0,0,0,0,0,p.X(),p.Y(),p.Z()}};
        nodes[40+i] = {16,{0,0,0,0,0,0,50.+i}};
    }
    nodes[50] = {31,{0,0,0,0,0,0,'+',2,2,0,0,0,1,-1,0,0,2}};
    for (int id : {51,52}) nodes[id] = {30,{0,0,0,0,0,0,'+',2,0,0,0,0,1}};
    nodes[53] = {31,{0,0,0,0,0,0,'+',2,2,6,0,0,1,-1,0,0,2}};
    nodes[54] = {30,{0,0,0,0,0,0,'+',0,2,6,0,0,-1}};
    const std::function<bool()> cancel;
    const Geometry geometry(nodes,1.,cancel);
    const auto strip = geometry.build({1},{});
    if (strip.stats.retries != 1 || strip.stats.recovered != 1 || strip.surfaces != 1 ||
        strip.approximate != 1 || strip.omitted || !strip.triangles)
        throw std::runtime_error("sweep retry did not restore the preview");
    const auto face = TopExp_Explorer(strip.shape,TopAbs_FACE).Current();
    if (strip.original.Contains(face)) throw std::runtime_error("preview strip became measurable");
    verify(TopoDS::Face(face),6.*std::numbers::pi);
    nodes[3].values[11] = nodes[3].values[12] = 1.8;
    const auto invalid = geometry.build({1},{});
    if (invalid.stats.retries != 1 || invalid.stats.recovered || invalid.surfaces || invalid.omitted != 1)
        throw std::runtime_error("sweep retry accepted an off-radius strip");
}

void obliqueEnd() {
    Handle(Geom_Plane) a = new Geom_Plane(gp::Origin(),gp::DX());
    Handle(Geom_Plane) b = new Geom_Plane(gp::Origin(),gp::DY());
    Envelope ball(a,b,true,true,2.);
    const auto arc=ball.endArc({2,0,0},{0,2,0});
    // A cut advancing from z=4 to z=6 across a quarter cylinder.
    // The symmetry about z=5 determines its area independently.
    QVector<Trim> loop{
        {{{0,2,0},{0,2,4}},0,0.,{}},
        {{{0,2,4},{2-std::sqrt(2.),2-std::sqrt(2.),5},{2,0,6}},-1,.2,{}},
        {{{2,0,6},{2,0,0}},1,0.,{}},
        {{{2,0,0},{0,2,0}},-1,0.,arc}
    };
    verify(trimmed(ball,loop),5.*std::numbers::pi);
    loop[1].points.first().SetZ(4.001);
    rejects([&] { meetRail(loop[0],loop[1],{0,2,4},.0001); });
    rejects([&] { meetRail(loop[0],loop[1],{0,2,5},.002); });
    rejects([&] { meetRail(loop[1],loop[1],{0,2,4},.002); });
    meetRail(loop[0],loop[1],{0,2,4},.002);
    if (!loop[1].points.first().IsEqual({0,2,4},1.e-12)) throw std::runtime_error("moved the source rail");
    // The two ends alone do not constrain this cut. With z=x+4 as a
    // third surface its area is the integral of 2(6-2 cos(t)).
    auto diagonal=loop;
    auto& cut=diagonal[1];
    cut.points.removeAt(1);
    cut.error=1.;
    cut.cut=[](const gp_Pnt& p) {
        return std::pair{(p.Z()-p.X()-4.)/std::sqrt(2.),gp_Vec(-1,0,1).Normalized()};
    };
    const auto clipped=trimmed(ball,diagonal);
    verify(clipped,6.*std::numbers::pi-4.);
    int checked=0;
    for (TopExp_Explorer it(clipped,TopAbs_EDGE);it.More();it.Next()) {
        BRepAdaptor_Curve c(TopoDS::Edge(it.Current()));
        const auto error=[&](double t) { return std::abs(cut.cut(c.Value(t)).first); };
        const double first=c.FirstParameter(),last=c.LastParameter();
        if (error(first)>1.e-5 || error(last)>1.e-5) continue;
        ++checked;
        for (int j=1;j<7;++j)
            if (error(std::lerp(first,last,j/7.))>.0004) throw std::runtime_error("oblique cut left its plane");
    }
    if (!checked) throw std::runtime_error("no verified cut boundary");
    Envelope interrupted(a,b,true,true,2.,[]{return true;});
    bool cancelled=false;
    try { trimmed(interrupted,diagonal); }
    catch (const std::runtime_error&) { cancelled=true; }
    if (!cancelled) throw std::runtime_error("cut ignored cancellation");
    auto invalid=diagonal;
    invalid[1].points.clear();
    rejects([&] { trimmed(ball,invalid); });
    invalid=diagonal;
    invalid[1].side=4;
    rejects([&] { trimmed(ball,invalid); });
    loop[1].error=0.;
    rejects([&] { trimmed(ball,loop); });
    loop[1].error=.2;
    loop[1].points[1].SetY(.2);
    rejects([&] { trimmed(ball,loop); });
    loop[3].points.last().SetZ(.1);
    rejects([&] { trimmed(ball,loop); });
}

void shortRuling() {
    Handle(Geom_Plane) a=new Geom_Plane(gp::Origin(),gp::DX());
    TColgp_Array2OfPnt poles(1,4,1,2);
    for (int i=1;i<=4;++i)
        for (int j=1;j<=2;++j) poles(i,j)=gp_Pnt(4.*(j-1),0.,2.*(i-1));
    TColStd_Array1OfReal knots(1,2);
    TColStd_Array1OfInteger u(1,2),v(1,2);
    knots(1)=0.; knots(2)=1.;
    u(1)=u(2)=4;
    v(1)=v(2)=2;
    Handle(Geom_BSplineSurface) b=new Geom_BSplineSurface(poles,knots,knots,u,v,3,1);
    Envelope ball(a,b,true,true,2.);
    // The other contact ends just before this one. Its supporting ruling
    // can constrain a ball centre but the finite input must not change.
    const auto path=ball.trace({{0,2,1},{0,2,6.08}},0);
    if (path.last().center.Distance({2,2,6.08})>1.e-6 || b->Value(1.,.5).Distance({2,0,6})>1.e-9)
        throw std::runtime_error("incorrect end of short ruled support");
    rejects([&] { ball.trace({{2,0,1},{2,0,6.08}},1); });
    rejects([&] { ball.trace({{0,2,1},{0,2,6.25}},0); });
    auto changed=Handle(Geom_BSplineSurface)::DownCast(b->Copy());
    changed->SetPole(2,1,{0.,.02,2.});
    Envelope curved(a,changed,true,true,2.);
    rejects([&] { curved.trace({{0,2,6.08},{0,2,6.1}},0); });
}

void ellipticSpine() {
    // Two units outside a radius-8 vertical cylinder and a tilted plane.
    // The centre runs on x=10 cos(t), y=10 sin(t), z=(2-0.6x)/0.8.
    const gp_Dir normal(.6,0,.8);
    Handle(Geom_CylindricalSurface) a=new Geom_CylindricalSurface(gp::XOY(),8.);
    Handle(Geom_Plane) b=new Geom_Plane(gp::Origin(),normal);
    Envelope ball(a,b,true,true,2.);
    gp_Elips q(gp_Ax2({0,0,2.5},{7.5,0,8},{8,0,-7.5}),std::hypot(8.,7.5),8.);
    gp_Elips p(gp_Ax2({-1.2,0,.9},normal,{.8,0,-.6}),12.5,10.);
    auto first=BRepBuilderAPI_MakeEdge(q,.1,1.2).Edge();
    auto last=BRepBuilderAPI_MakeEdge(p,.1,1.2).Edge();
    last.Reverse();
    const auto [side0,s0]=ball.ellipticContact(first);
    const auto [side1,s1]=ball.ellipticContact(last);
    if (side0!=0 || side1!=1) throw std::runtime_error("incorrect elliptic support");
    const auto start=ball.endArc(s0.first(),s1.last()), end=ball.endArc(s0.last(),s1.first());
    const auto face=patch(ball,{s0,s1},{start,end});
    if (!BRepCheck_Analyzer(face).IsValid() || !BRepMesh_IncrementalMesh(face,.05).IsDone())
        throw std::runtime_error("invalid elliptic blend");
    rejects([&] { ball.ellipticContact(start); });
    p.Translate(gp_Vec(normal)*.001);
    rejects([&] { ball.ellipticContact(BRepBuilderAPI_MakeEdge(p,.1,1.2).Edge()); });
}

void nestedFillet() {
    Handle(Geom_Plane) a = new Geom_Plane(gp::Origin(),gp::DX());
    Handle(Geom_Plane) b = new Geom_Plane(gp::Origin(),gp::DY());
    Envelope parent(a,b,true,true,2.);
    const QVector<gp_Pnt> guide{{2,2,0},{2,2,6}};
    const gp_Pnt query{2.-std::sqrt(8.),2.-std::sqrt(8.),2.5};
    const auto [p,n]=parent.project(query,guide,false);
    if (p.Translated(n*2.).Distance(query)>1.e-6)
        throw std::runtime_error("unexpected parent blend projection");
    std::array<Envelope::Projection,2> supports;
    supports[1]=[&](const gp_Pnt& x) { return parent.project(x,guide,false); };
    // A secondary radius of 1 lies outside the quarter-cylinder with
    // radius 2. Its centres are at distance 3 from the first spine.
    Handle(Geom_Plane) plane = new Geom_Plane(gp_Pnt(0,1,0),gp::DY());
    Envelope second(plane,{},false,true,1.,{},supports);
    const auto path=second.trace({{2.-std::sqrt(5.),1,1},{2.-std::sqrt(5.),1,5}},0);
    if (path.first().center.Distance({2.-std::sqrt(5.),0,1})>1.e-6)
        throw std::runtime_error("unexpected nested blend centre");
}

void closedFillet() {
    // A quarter of a torus. The two source intersections have distinct
    // seams and opposite traversal, just like independent boundary loops.
    Handle(Geom_CylindricalSurface) a = new Geom_CylindricalSurface(gp::XOY(),8.);
    Handle(Geom_Plane) b = new Geom_Plane(gp::Origin(),gp::DZ());
    Envelope ball(a,b,true,true,2.);
    std::array<QVector<gp_Pnt>,2> sides;
    for (int i=0; i<=16; ++i) {
        const double u = i*std::numbers::pi/8.;
        sides[0].append({8.*std::cos(u),8.*std::sin(u),2.});
        sides[1].append({10.*std::cos(.1-u),10.*std::sin(.1-u),0.});
    }
    const auto face=patch(ball,sides,{});
    verify(face,4.*std::numbers::pi*(5.*std::numbers::pi-2.));
    // Check between chart stations, including the seam and both rails.
    // Each point of the fillet must be two units away from its spine.
    const auto surface=BRep_Tool::Surface(face);
    double u0,u1,v0,v1;
    surface->Bounds(u0,u1,v0,v1);
    for (int i=0; i<=137; ++i) {
        for (int j=0; j<=8; ++j) {
            const auto p=surface->Value(u0+(u1-u0)*i/137.,v0+(v1-v0)*j/8.);
            const double d=std::hypot(10.-std::hypot(p.X(),p.Y()),2.-p.Z());
            if (std::abs(d-2.)>1.e-6) throw std::runtime_error("rolling radius varies between stations");
        }
    }
    sides[1].removeLast();
    rejects([&] { patch(ball,sides,{}); });
}
}

int main() {
    try {
        quarterCylinder();
        sweepRetry();
        closedFillet();
        obliqueEnd();
        shortRuling();
        ellipticSpine();
        nestedFillet();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    } catch (...) {
        std::cerr << "rolling-ball reconstruction failed\n";
    }
    return 1;
}
