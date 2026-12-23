#pragma once

#include "cad/XtReader.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GeomProjLib.hxx>
#include <Geom_Circle.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_Hyperbola.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace rcv::xt {
namespace polar {
constexpr double tol = 1.e-5;
constexpr double pi = std::numbers::pi;

// For a sphere bounded by two opposing non-circular loops, the source
// polar axis can pass through the middle of a trim. Pick a better chart
// for a second attempt. Only the UV frame changes. The caller must still
// verify both full source wires, tolerances and the resulting topology.
inline bool alignSphere(Handle(Geom_Surface)& carrier, const QVector<TopoDS_Wire>& wires) {
    const auto sphere = Handle(Geom_SphericalSurface)::DownCast(carrier);
    if (!sphere || wires.size() != 2 || wires[0].NbChildren() < 2 || wires[1].NbChildren() < 2)
        return false;
    const auto center = sphere->Location();
    gp_Pnt start;
    std::array<gp_Dir,2> poles;
    for (int i=0; i<2; ++i) {
        gp_XYZ mean;
        for (TopExp_Explorer it(wires[i],TopAbs_EDGE); it.More(); it.Next()) {
            const auto& edge = TopoDS::Edge(it.Current());
            if (BRep_Tool::Degenerated(edge)) return false;
            BRepAdaptor_Curve c(edge);
            const double lo = c.FirstParameter(), span = c.LastParameter()-lo;
            if (i==0) start = c.Value(lo);
            for (int j=0; j<16; ++j) {
                const auto p = c.Value(lo+span*j/16.);
                if (std::abs(p.Distance(center)-sphere->Radius()) > .08) return false;
                mean += gp_Vec(center,p).XYZ();
            }
        }
        if (mean.Modulus() <= tol) return false;
        poles[i] = gp_Dir(mean);
    }
    const gp_Dir x(gp_Vec(center,start));
    if (poles[0].Dot(poles[1]) > -.9 || poles[0].IsParallel(x,Precision::Angular())) return false;
    carrier = new Geom_SphericalSurface(gp_Ax3(center,poles[0],x),sphere->Radius());
    return true;
}

struct RimVertex {
    gp_Pnt point;
    double tolerance;
};

// Two plane sections of the same cone can stop short of their meeting
// point at a tolerant vertex. Extend only transverse hyperbola branches,
// locally and inside the *source* vertex tolerance. Never add a chord or
// move a vertex. The changed intervals are exclusively for display.
inline TopoDS_Wire previewRim(const QVector<TopoDS_Edge>& edges, const QVector<RimVertex>& ends) {
    if (edges.size()<2 || edges.size()>256 || ends.size()!=edges.size()) return {};
    struct Arc {
        Handle(Geom_Curve) curve;
        double start, end, span;
    };
    QVector<Arc> arcs;
    for (const auto& edge : edges) {
        double a,b;
        const auto c=BRep_Tool::Curve(edge,a,b);
        if (!c || !(b>a) || BRep_Tool::Degenerated(edge)) return {};
        if (edge.Orientation()==TopAbs_REVERSED) std::swap(a,b);
        arcs.append(Arc{c,a,b,b-a});
    }
    bool changed=false;
    for (int i=0; i<arcs.size(); ++i) {
        auto& x=arcs[i];
        auto& y=arcs[(i+1)%arcs.size()];
        const auto a=x.curve->Value(x.end), b=y.curve->Value(y.start);
        if (a.Distance(b)<=Precision::Confusion()) continue;
        const auto& v=ends.at(i);
        if (!x.curve->IsKind(STANDARD_TYPE(Geom_Hyperbola)) ||
            !y.curve->IsKind(STANDARD_TYPE(Geom_Hyperbola)) ||
            !(v.tolerance>0. && v.tolerance<=1.) ||
            a.Distance(v.point)>v.tolerance || b.Distance(v.point)>v.tolerance) return {};
        double s=x.end,t=y.start;
        for (int k=0; k<12; ++k) {
            gp_Pnt p,q;
            gp_Vec dx,dy;
            x.curve->D1(s,p,dx);
            y.curve->D1(t,q,dy);
            const auto n=dx.Crossed(dy);
            const double det=n.SquareMagnitude();
            if (!(det>1.e-10*dx.SquareMagnitude()*dy.SquareMagnitude())) return {};
            const gp_Vec d(p,q);
            if (d.Magnitude()<=Precision::Confusion()) break;
            s+=d.Crossed(dy).Dot(n)/det;
            t+=d.Crossed(dx).Dot(n)/det;
            if (!(std::abs((s-x.end)/x.span)<.25 && std::abs((t-y.start)/y.span)<.25)) return {};
        }
        const auto p=x.curve->Value(s), q=y.curve->Value(t);
        if (!((s-x.end)/x.span>=0. && (y.start-t)/y.span>=0. &&
              p.Distance(q)<=Precision::Confusion() && p.Distance(v.point)<=v.tolerance &&
              q.Distance(v.point)<=v.tolerance && p.Distance(a)<=v.tolerance &&
              q.Distance(b)<=v.tolerance)) return {};
        x.end=s;
        y.start=t;
        changed=true;
    }
    if (!changed) return {};
    TopoDS_Wire wire;
    BRep_Builder builder;
    builder.MakeWire(wire);
    for (const auto& arc : arcs) {
        auto e=BRepBuilderAPI_MakeEdge(arc.curve,std::min(arc.start,arc.end),
                                       std::max(arc.start,arc.end)).Edge();
        if (arc.span<0.) e.Reverse();
        builder.Add(wire,e);
    }
    return wire;
}

// Keep the contours of a cone with a single isolated apex. OCCT can
// construct the singular vertex and two pcurves of the seam directly.
// Replace only the outer circle of that seed with the source trims.
inline TopoDS_Face conicalCap(const Handle(Geom_ConicalSurface)& source, const TopoDS_Wire& wire,
                              const QVector<gp_Pnt>& vertices) {
    if (!source || wire.NbChildren() < 2 || wire.NbChildren() > 256 ||
        wire.NbChildren()+1 != vertices.size()) return {};
    const auto apex = source->Apex();
    if (std::count_if(vertices.cbegin(),vertices.cend(),[&](auto& p){
            return p.Distance(apex) <= tol;
        }) != 1) return {};
    QVector<TopoDS_Edge> chain;
    for (TopoDS_Iterator it(wire); it.More(); it.Next()) chain.append(TopoDS::Edge(it.Value()));
    if (wire.Orientation()==TopAbs_REVERSED) std::reverse(chain.begin(),chain.end());
    const auto p = BRep_Tool::Pnt(TopExp::FirstVertex(chain.front(),true));
    auto frame = source->Position();
    const auto angle = source->SemiAngle();
    if (angle<=0. || gp_Lin(source->Axis()).Distance(p)<=tol) return {};
    frame.SetXDirection(gp_Dir(gp_Vec(apex,p)));
    Handle(Geom_ConicalSurface) cone = new Geom_ConicalSurface(frame,angle,source->RefRadius());
    const double v0 = -cone->RefRadius()/std::sin(angle), v1 = v0+p.Distance(apex);
    if (cone->Value(0.,v1).Distance(p)>tol) return {};
    auto seed = BRepBuilderAPI_MakeFace(cone,0.,2.*pi,v0,v1,tol).Face();
    auto face = TopoDS::Face(seed.EmptyCopied());
    BRep_Builder builder;
    TopoDS_Wire cap;
    builder.MakeWire(cap);
    TopoDS_Vertex rim;
    for (TopExp_Explorer it(seed,TopAbs_EDGE); it.More(); it.Next()) {
        const auto edge = TopoDS::Edge(it.Current());
        if (BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge,seed)) builder.Add(cap,edge);
        else {
            rim=TopExp::FirstVertex(edge);
            if (!rim.IsSame(TopExp::LastVertex(edge)) || BRep_Tool::Pnt(rim).Distance(p)>tol) return {};
        }
    }
    if (rim.IsNull() || cap.NbChildren()!=3) return {};
    auto start = rim;
    double u = 2.*pi;
    for (int i=0; i<chain.size(); ++i) {
        const auto& original = chain[i];
        const bool forward = original.Orientation() == TopAbs_FORWARD;
        double a,b;
        const auto curve = BRep_Tool::Curve(original,a,b);
        if (!curve || BRep_Tool::Degenerated(original) ||
            BRepAdaptor_Curve(original).GetType() > GeomAbs_Hyperbola) return {};
        auto end = i+1==chain.size() ? rim : BRepBuilderAPI_MakeVertex(curve->Value(forward ? b : a)).Vertex();
        auto edge = BRepBuilderAPI_MakeEdge(curve,forward ? start : end,forward ? end : start,a,b).Edge();
        edge.Orientation(original.Orientation());
        double error=Precision::Confusion();
        auto uv=GeomProjLib::Curve2d(curve,a,b,cone,error);
        if (!uv || error>tol) return {};
        const double step = u-uv->Value(forward ? a:b).X();
        uv->Translate(gp_Vec2d(2.*pi*std::round(step/(2.*pi)),0.));
        if (std::abs(u-uv->Value(forward ? a:b).X())>1.e-7) return {};
        u=uv->Value(forward ? b:a).X();
        if (u < -1.e-7 || u>2.*pi+1.e-7) return {};
        builder.UpdateEdge(edge,uv,face,tol);
        builder.Add(cap,edge);
        start=end;
    }
    if (std::abs(u)>1.e-7) return {};
    cap.Closed(true);
    builder.Add(face,cap);
    return face;
}

// A spherical zone is uniquely defined by two oriented parallel sections.
// Choose the polar axis from the first rim, away from the old surface seam.
inline TopoDS_Face sphereZone(const Handle(Geom_SphericalSurface)& sphere,
                             const QVector<TopoDS_Wire>& wires) {
    if (!sphere || wires.size() != 2) return {};
    const auto center = sphere->Location();
    const double radius = sphere->Radius();
    gp_Dir axis;
    std::array<double,2> latitude;
    for (int i=0; i<2; ++i) {
        TopExp_Explorer ex(wires[i],TopAbs_EDGE);
        if (!ex.More()) return {};
        const auto edge = TopoDS::Edge(ex.Current());
        ex.Next();
        if (ex.More() || BRep_Tool::Degenerated(edge)) return {};
        const BRepAdaptor_Curve c(edge);
        if (c.GetType() != GeomAbs_Circle ||
            std::abs(c.LastParameter()-c.FirstParameter()-2.*pi) > Precision::PConfusion()) return {};
        const auto circle = c.Circle();
        auto normal = circle.Axis().Direction();
        if (edge.Orientation() == TopAbs_REVERSED) normal.Reverse();
        if (i == 0) axis = normal;
        else if (!normal.IsOpposite(axis,Precision::Angular())) return {};
        const double height = gp_Vec(center,circle.Location()).Dot(gp_Vec(axis));
        const double r = circle.Radius();
        if (r <= tol || gp_Lin(center,axis).Distance(circle.Location()) > tol ||
            std::abs(std::hypot(height,r)-radius) > tol) return {};
        latitude[i] = std::atan2(height,r);
    }
    if (latitude[1] <= latitude[0] + Precision::PConfusion()) return {};
    Handle(Geom_SphericalSurface) support = new Geom_SphericalSurface(gp_Ax3(center,axis),radius);
    return BRepBuilderAPI_MakeFace(support,0.,2.*pi,latitude[0],latitude[1],tol).Face();
}

// A circular profile meeting the rotation axis at both poles sweeps the
// same sphere twice with opposite normals if its full period is used.
// XT records the valid profile interval and the positions of both poles.
inline Handle(Geom_Circle) semicircle(const Node& source, double scale,
                                     const Handle(Geom_SurfaceOfRevolution)& rev) {
    if (!rev || source.values.size() < 25) return {};
    for (int i=14; i<25; ++i)
        if (!std::isfinite(source.values.at(i))) return {};
    const auto base = Handle(Geom_Circle)::DownCast(rev->BasisCurve());
    if (!base) return {};
    const auto axis = rev->Axis();
    const auto dir = axis.Direction();
    const auto center = base->Location();
    const auto radius = base->Radius();
    if (radius <= tol || !base->Axis().Direction().IsNormal(dir,Precision::Angular()) ||
        gp_Lin(axis).Distance(center)>tol) return {};
    const double a = source.values.at(20), b = source.values.at(21);
    if (!(std::abs(b-a-pi) <= Precision::PConfusion())) return {};
    const auto read = [&](int i) {
        return gp_XYZ(source.number(i),source.number(i+1),source.number(i+2));
    };
    const auto p = base->Value(a), q = base->Value(b);
    const auto midpoint = base->Value((a+b)*.5);
    if (p.Distance(gp_Pnt(read(14)*scale)) > tol || q.Distance(gp_Pnt(read(17)*scale)) > tol ||
        gp_Lin(axis).Distance(p) > tol || gp_Lin(axis).Distance(q) > tol ||
        midpoint.Distance(gp_Pnt(center.XYZ()+read(22)*radius)) > tol) return {};
    return base;
}

// A patch with holes can cross the poles in the spun parametrization.
// Rebuild its pcurves in a single chart only when all loops fit inside
// one hemisphere and exactly one bounds the exterior. Preview use only.
inline bool alignSpunPatch(const Node& source, double scale, Handle(Geom_Surface)& carrier,
                            const QVector<TopoDS_Wire>& wires) {
    const auto rev = Handle(Geom_SurfaceOfRevolution)::DownCast(carrier);
    const auto base = semicircle(source,scale,rev);
    if (!base || wires.size()<2) return false;
    const auto center = base->Location();
    gp_XYZ mean;
    for (const auto& wire : wires) {
        for (TopExp_Explorer it(wire,TopAbs_EDGE); it.More(); it.Next()) {
            BRepAdaptor_Curve c(TopoDS::Edge(it.Current()));
            mean += gp_Dir(gp_Vec(center,c.Value(.5*(c.FirstParameter()+c.LastParameter())))).XYZ();
        }
    }
    if (mean.Modulus() <= tol) return false;
    const gp_Dir pole(mean);
    gp_Vec du,dv;
    gp_Pnt p;
    rev->D1(0.,.5*(source.number(20)+source.number(21)),p,du,dv);
    const bool flipped = du.Crossed(dv).Dot(gp_Vec(center,p)) < 0.;
    int outer = 0;
    for (const auto& wire : wires) {
        double area = 0.;
        for (TopExp_Explorer it(wire,TopAbs_EDGE); it.More(); it.Next()) {
            const auto& edge = TopoDS::Edge(it.Current());
            BRepAdaptor_Curve c(edge);
            const double a = c.FirstParameter(), span = c.LastParameter()-a;
            gp_Vec prev;
            for (int i=0; i<=16; ++i) {
                const gp_Vec radial(center,c.Value(a+span*i/16.));
                if (std::abs(radial.Magnitude()-base->Radius())>tol || gp_Dir(radial).Dot(pole)<.25)
                    return false;
                if (i) area += prev.Crossed(radial).Dot(gp_Vec(pole)) *
                                (edge.Orientation()==TopAbs_REVERSED ? -1. : 1.);
                prev = radial;
            }
        }
        if (std::abs(area)<=tol*tol) return false;
        if ((area<0.)==flipped) ++outer;
    }
    if (outer!=1) return false;
    const gp_Ax3 frame(center,gp_Ax3(center,pole).XDirection(),pole.Reversed());
    carrier = new Geom_SphericalSurface(frame,base->Radius());
    if (flipped) carrier->UReverse();
    return true;
}

inline TopoDS_Face spunZone(const Node& source, double scale,
                            const Handle(Geom_SurfaceOfRevolution)& rev, const TopoDS_Wire& wire) {
    const auto base = semicircle(source,scale,rev);
    if (!base) return {};
    const auto axis = rev->Axis();
    const auto dir = axis.Direction();
    const auto center = base->Location();
    const auto radius = base->Radius();
    const double a = source.number(20), b = source.number(21);
    const auto p = base->Value(a), q = base->Value(b), midpoint = base->Value((a+b)*.5);
    std::array<double,2> azimuth;
    std::array<bool,2> found{};
    const gp_Dir x(gp_Vec(center,midpoint));
    for (TopExp_Explorer ex(wire,TopAbs_EDGE); ex.More(); ex.Next()) {
        const auto& edge = TopoDS::Edge(ex.Current());
        if (BRep_Tool::Degenerated(edge)) return {};
        const BRepAdaptor_Curve curve(edge);
        const auto start = curve.FirstParameter(), end = curve.LastParameter();
        if (curve.GetType() != GeomAbs_Circle || std::abs(end-start-pi)>Precision::PConfusion() ||
            curve.Circle().Location().Distance(center)>tol ||
            std::abs(curve.Circle().Radius()-radius)>tol) return {};
        auto first = curve.Value(start), last = curve.Value(end);
        if (edge.Orientation() == TopAbs_REVERSED) std::swap(first,last);
        // On a forward UV face, V decreases along the minimum-U meridian.
        const int side = first.Distance(q) <= tol && last.Distance(p) <= tol ? 0 : 1;
        if (found[side] || (side && (first.Distance(p)>tol || last.Distance(q)>tol))) return {};
        found[side] = true;
        const auto half = curve.Value((start+end)*.5);
        const gp_Dir y(gp_Vec(center,half));
        azimuth[side] = x.AngleWithRef(y,dir);
        if (rev->Value(azimuth[side],(a+b)*.5).Distance(half)>tol) return {};
    }
    if (!found[0] || !found[1]) return {};
    if (azimuth[1] < azimuth[0]) azimuth[1] += 2.*pi;
    const auto span = azimuth[1]-azimuth[0];
    if (span < Precision::PConfusion() || span >= 2.*pi-Precision::PConfusion()) return {};
    Handle(Geom_TrimmedCurve) profile = new Geom_TrimmedCurve(base,a,b,true,false);
    Handle(Geom_SurfaceOfRevolution) segment = new Geom_SurfaceOfRevolution(profile,axis);
    return BRepBuilderAPI_MakeFace(segment,azimuth[0],azimuth[1],a,b,tol).Face();
}
}

inline TopoDS_Face polarFace(const Node& source, double scale, const Handle(Geom_Surface)& carrier,
                             const QVector<TopoDS_Wire>& wires, const QVector<gp_Pnt>& vertices,
                             bool isolated, bool approx) try {
    if (!carrier || approx) return {};
    if (isolated) {
        if (source.type==52 && wires.size()==1)
            return polar::conicalCap(Handle(Geom_ConicalSurface)::DownCast(carrier),wires.front(),vertices);
        return {};
    }
    if (source.type == 53)
        return polar::sphereZone(Handle(Geom_SphericalSurface)::DownCast(carrier),wires);
    if (source.type == 68 && wires.size()==1)
        return polar::spunZone(source,scale,Handle(Geom_SurfaceOfRevolution)::DownCast(carrier),wires.front());
    return {};
} catch (const Standard_Failure&) {
    return {};
}
}
