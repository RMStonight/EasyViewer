#include "cad/XtPolar.h"
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <GProp_GProps.hxx>
#include <stdexcept>

namespace {
using namespace rcv::xt;
constexpr double pi = std::numbers::pi;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void verify(const TopoDS_Face& result, double area) {
    check(!result.IsNull(), "missing polar face");
    check(BRepCheck_Analyzer(result).IsValid(), "invalid polar face");
    GProp_GProps props;
    BRepGProp::SurfaceProperties(result,props,1.e-9);
    check(std::abs(props.Mass()-area)<1.e-6, "wrong trim or complement");
    BRepMesh_IncrementalMesh mesh(result,.08,false,.32,false);
    check(mesh.IsDone() && BRepCheck_Analyzer(result).IsValid(), "meshing changed topology");
}

TopoDS_Wire wire(const QVector<TopoDS_Edge>& edges) {
    BRep_Builder builder;
    TopoDS_Wire w;
    builder.MakeWire(w);
    for (const auto& e : edges) builder.Add(w,e);
    return w;
}

void sphericalZone() {
    Node node{53,{}};
    const gp_Pnt center(4.,-7.,2.);
    const Handle(Geom_Surface) sphere = new Geom_SphericalSurface(gp_Ax3(center,gp::DZ()),5.);
    const auto rim = [&](double h, bool reverse) {
        auto origin = center.Translated(gp_Vec(gp::DY())*h);
        auto e = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(origin,gp::DY()),4.)).Edge();
        if (reverse) e.Reverse();
        return wire({e});
    };
    const QVector<TopoDS_Wire> rims{rim(-3.,false),rim(3.,true)};
    verify(polarFace(node,1.,sphere,rims,{},false,false),2.*pi*5.*6.);
    check(polarFace(node,1.,sphere,rims,{},false,true).IsNull(), "promoted an approximation");
    check(polarFace(node,1.,sphere,{rims[0],rim(3.,false)}, {},false,false).IsNull(), "winding");
    check(polarFace(node,1.,sphere,{rims[0],rim(2.,true)}, {},false,false).IsNull(), "off sphere");
}

void revolution() {
    Node node{68,QVector<double>(25,0.)};
    node.values[16]=-.005;
    node.values[19]=.005;
    node.values[20]=-pi*.5;
    node.values[21]= pi*.5;
    node.values[22]=1.;
    const gp_Ax2 frame(gp::Origin(),gp::DY().Reversed(),gp::DX());
    const Handle(Geom_Circle) base = new Geom_Circle(frame,5.);
    const Handle(Geom_Surface) rev = new Geom_SurfaceOfRevolution(base,gp::OZ());
    const auto side = [&](double u, bool reverse) {
        auto c = base->Circ();
        c.Rotate(gp::OZ(),u);
        auto e = BRepBuilderAPI_MakeEdge(c,-pi*.5,pi*.5).Edge();
        if (reverse) e.Reverse();
        return e;
    };
    for (double angle : {.5*pi,pi,1.5*pi}) {
        const auto loop = wire({side(0.,true),side(angle,false)});
        verify(polarFace(node,1000.,rev,{loop},{},false,false),2.*25.*angle);
    }
    const auto loop = wire({side(0.,true),side(pi,true)});
    check(polarFace(node,1000.,rev,{loop},{},false,false).IsNull(), "same-directed meridians");
    const auto parallel = [](double r, bool reverse) {
        gp_Ax2 frame(gp_Pnt(0.,0.,std::sqrt(25.-r*r)),gp::DZ());
        auto edge = BRepBuilderAPI_MakeEdge(gp_Circ(frame,r)).Edge();
        if (reverse) edge.Reverse();
        return wire({edge});
    };
    auto patch = rev;
    check(!polar::alignSpunPatch(node,1000.,patch,{parallel(2.,false),parallel(1.,false)}),
          "two exteriors cannot define a local patch");
    check(polar::alignSpunPatch(node,1000.,patch,{parallel(2.,false),parallel(1.,true)}),
          "failed to reorient patch with a hole");
    check(patch->IsKind(STANDARD_TYPE(Geom_SphericalSurface)) &&
          std::abs(patch->Value(.3,.7).Distance(gp::Origin())-5.)<1.e-9,
          "reorientation changed support");
    node.values[21] += .01;
    check(polarFace(node,1000.,rev,{wire({side(0.,true),side(pi,false)})},{},false,false).IsNull(),
          "invalid pole limits");
}

void conicalCap() {
    Node node{52,{}};
    const Handle(Geom_ConicalSurface) cone = new Geom_ConicalSurface(gp_Ax3(),std::atan2(6.,8.),6.);
    const Handle(Geom_Circle) circle = new Geom_Circle(gp_Ax2(gp::Origin(),gp::DZ()),6.);
    QVector<TopoDS_Edge> arcs;
    QVector<gp_Pnt> points{cone->Apex()};
    for (int i=3; i>0; --i) {
        points.append(circle->Value(2.*pi*i/3.));
        auto e = BRepBuilderAPI_MakeEdge(circle,2.*pi*(i-1)/3.,2.*pi*i/3.).Edge();
        e.Reverse();
        arcs.append(e);
    }
    const auto loop = wire(arcs);
    verify(polarFace(node,1.,cone,{loop},points,true,false),pi*6.*10.);
    points[0].SetY(1.);
    check(polarFace(node,1.,cone,{loop},points,true,false).IsNull(), "misplaced conical apex");
}

void tolerantConeSections() {
    // z = hypot(x,y), clipped by four vertical planes. Independently
    // shortened branches leave a small gap at each corner of the square.
    const Handle(Geom_ConicalSurface) cone = new Geom_ConicalSurface(gp_Ax3(),pi/4.,0.);
    QVector<TopoDS_Edge> edges;
    QVector<polar::RimVertex> ends;
    QVector<gp_Pnt> vertices{cone->Apex()};
    const double t=std::asinh(1.);
    for (int i=0; i<4; ++i) {
        const gp_Dir radial(std::cos(i*pi/2.),-std::sin(i*pi/2.),0.);
        const gp_Ax2 frame(gp_Pnt(4.*radial.X(),4.*radial.Y(),0.),radial,gp::DZ());
        const Handle(Geom_Hyperbola) h = new Geom_Hyperbola(frame,4.,4.);
        edges.append(BRepBuilderAPI_MakeEdge(h,-t+.02,t-.02).Edge());
        ends.append({h->Value(t),.20});
        vertices.append(h->Value(t));
    }
    const auto rim=polar::previewRim(edges,ends);
    check(!rim.IsNull(),"missing preview of transverse cone sections");
    verify(polar::conicalCap(cone,rim,vertices),64.*std::sqrt(2.));
    ends[1].tolerance=.01;
    check(polar::previewRim(edges,ends).IsNull(),"exceeded source tolerance");
    ends[1].tolerance=.20;
    edges[2].Reverse();
    check(polar::previewRim(edges,ends).IsNull(),"wrong branch direction");
}
}

int main() {
    sphericalZone();
    revolution();
    conicalCap();
    tolerantConeSections();
}
