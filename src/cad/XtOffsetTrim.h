#pragma once

#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_OffsetSurface.hxx>
#include <Geom_Plane.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>

// A globally C0 spline cannot define a trusted offset. A *neighbouring*
// plane can still be displayed when its specific boundary has consistent
// one-sided normals. These routines never yield a measurable edge or face.
namespace rcv::xt::preview {
inline bool planarRim(const Handle(Geom_BSplineSurface)& base, const gp_Pln& plane,
                      double distance, const gp_Pnt2d& p, const gp_Pnt2d& q) try {
    if (!base || base->IsUPeriodic() || base->IsVPeriodic() ||
        base->NbUKnots()>512 || base->NbVKnots()>512) return false;
    const bool alongV = p.X()==q.X();
    if (alongV == (p.Y()==q.Y())) return false;
    const auto knot = [&](int i) { return alongV ? base->VKnot(i) : base->UKnot(i); };
    const int first = alongV ? base->FirstVKnotIndex() : base->FirstUKnotIndex();
    const int last = alongV ? base->LastVKnotIndex() : base->LastUKnotIndex();
    const int low = alongV ? base->FirstUKnotIndex() : base->FirstVKnotIndex();
    const int high = alongV ? base->LastUKnotIndex() : base->LastVKnotIndex();
    const auto cross = [&](int i) { return alongV ? base->UKnot(i) : base->VKnot(i); };
    const double a = alongV ? p.Y() : p.X(), b = alongV ? q.Y() : q.X();
    const double x = alongV ? p.X() : p.Y();
    const double eps = Precision::PConfusion();
    if (std::min(a,b)<knot(first)-eps || std::max(a,b)>knot(last)+eps) return false;
    if (std::min(std::abs(x-cross(low)),std::abs(x-cross(high)))>eps) return false;
    const int j = std::abs(x-cross(low))<=eps ? low : high-1;
    gp_Pnt previous;
    bool seen = false;
    for (int i=first;i<last;++i) {
        const double t0=std::max(knot(i),std::min(a,b));
        const double t1=std::min(knot(i+1),std::max(a,b));
        if (t0>=t1) continue;
        const int u=alongV ? j : i, v=alongV ? i : j;
        for (int k=0;k<=8;++k) {
            const double t=std::lerp(t0,t1,k/8.);
            gp_Pnt origin;
            gp_Vec du,dv;
            base->LocalD1(alongV?x:t,alongV?t:x,u,u+1,v,v+1,origin,du,dv);
            const auto normal=du.Normalized().Crossed(dv.Normalized());
            if (!(normal.Magnitude()>1.e-8)) return false;
            const auto sample=origin.Translated(normal.Normalized()*distance);
            if (!(plane.Distance(sample)<=1.e-5)) return false;
            if (!k && seen && !(sample.Distance(previous)<=1.e-5)) return false;
            previous=sample;
            seen=true;
        }
    }
    return seen;
} catch (const Standard_Failure&) {
    return false;
}

// Some trimmed intersections end just beyond the last chord. Require an
// outward continuation, an explicit trim and a common trace on both sides.
// Never use the declared chordal deflection to enlarge an endpoint tolerance.
inline bool followsOffset(const Handle(Geom_OffsetSurface)& surface, const gp_Pln& plane,
                          const gp_Pnt& a, const gp_Pnt& b, const gp_Pnt& end) try {
    if (!surface) return false;
    const gp_Vec ref(a,b), tail(b,end);
    if (!(tail.Magnitude()>Precision::Confusion() && tail.Magnitude()<=ref.Magnitude() &&
          tail.Dot(ref)>0. && tail.Crossed(ref.Normalized()).Magnitude()<=.005)) return false;
    for (int i=0;i<=8;++i) {
        const auto p=b.Translated(tail*(i/8.));
        if (!(plane.Distance(p)<=1.e-5)) return false;
        GeomAPI_ProjectPointOnSurf projection(p,surface);
        if (!projection.NbPoints() || !(projection.LowerDistance()<=1.e-5)) return false;
    }
    return true;
} catch (const Standard_Failure&) {
    return false;
}
}
