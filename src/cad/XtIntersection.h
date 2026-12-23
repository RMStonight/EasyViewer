#pragma once

#include "cad/XtParametricIntersection.h"
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <ElCLib.hxx>
#include <ElSLib.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <GeomConvert_BSplineCurveToBezierCurve.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_BezierCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Hyperbola.hxx>
#include <Geom_Line.hxx>
#include <Geom_Parabola.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <IntAna_QuadQuadGeo.hxx>
#include <Precision.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <QVector>

#include <algorithm>
#include <array>
#include <limits>
#include <cmath>
#include <optional>

namespace rcv::xt {
namespace intersection {

// The chart is used only to identify and orient an exact section of the
// source supports. Its chordal deflection is never a measurement tolerance.
inline constexpr double trimTolerance = 1.e-5;
using Curves = QVector<Handle(Geom_Curve)>;

inline double binomial(int n, int k) {
    double c = 1.;
    for (int i = 1; i <= k; ++i) c *= double(n-i+1)/i;
    return c;
}

// Undo the artificial C0 breaks created by Bezier subdivision. Only keep
// a reduction when inserting the same knots back reproduces all control
// points and weights at roundoff accuracy. Positive weights bound the
// Cartesian error by the sum of the pole error and the weight contribution.
inline Handle(Geom_BSplineCurve) joinSpans(const Handle(Geom_BSplineCurve)& product) try {
    if (product->NbKnots() <= 2 || product->NbKnots() > 128) return product;
    auto joined = Handle(Geom_BSplineCurve)::DownCast(product->Copy());
    for (int i = 2; i < joined->NbKnots(); ++i)
        if (!joined->RemoveKnot(i,joined->Degree()-1,1.e-10)) return product;
    auto restored = Handle(Geom_BSplineCurve)::DownCast(joined->Copy());
    restored->IncreaseMultiplicity(2,restored->NbKnots()-1,restored->Degree());
    if (restored->NbPoles() != product->NbPoles()) return product;
    double diameter = 0., shift = 0., relative = 0.;
    for (int i = 1; i <= product->NbPoles(); ++i) {
        diameter = std::max(diameter,2.*product->Pole(1).Distance(product->Pole(i)));
        shift = std::max(shift,restored->Pole(i).Distance(product->Pole(i)));
        relative = std::max(relative,std::abs(restored->Weight(i)/product->Weight(i)-1.));
    }
    if (relative < 1. && shift + diameter*relative/(1.-relative) <= 1.e-9) return joined;
    return product;
} catch (const Standard_Failure&) {
    return product;
}

// For a ruled patch take its two boundary curves P, Q in homogeneous
// coordinates. With h the plane's homogeneous equation, the intersection
// is h(Q)P - h(P)Q. Multiply the Bernstein polynomials on each knot span.
// No fitting, sampling or interpolation of the section is involved.
inline Handle(Geom_BSplineCurve) ruledSection(const gp_Pln& plane,
                                              const Handle(Geom_BSplineSurface)& surface) {
    const bool ruledV = surface->VDegree() == 1 && surface->NbVPoles() == 2;
    const bool ruledU = surface->UDegree() == 1 && surface->NbUPoles() == 2;
    if (!ruledV && !ruledU) return {};
    double u0,u1,v0,v1;
    surface->Bounds(u0,u1,v0,v1);
    const auto p = Handle(Geom_BSplineCurve)::DownCast(ruledV ? surface->VIso(v0) : surface->UIso(u0));
    const auto q = Handle(Geom_BSplineCurve)::DownCast(ruledV ? surface->VIso(v1) : surface->UIso(u1));
    if (!p || !q || p->Degree() != q->Degree() || 2*p->Degree() > Geom_BSplineCurve::MaxDegree()
        || p->NbKnots() > 1024 || q->NbKnots() != p->NbKnots()) return {};
    GeomConvert_BSplineCurveToBezierCurve left(p), right(q);
    const int n = left.NbArcs(), d = p->Degree(), degree = 2*d;
    if (!n || n != right.NbArcs()) return {};
    TColStd_Array1OfReal knots(1,n+1), other(1,n+1);
    left.Knots(knots);
    right.Knots(other);
    TColStd_Array1OfInteger mult(1,n+1);
    for (int i = 1; i <= n+1; ++i) {
        if (knots(i) != other(i)) return {};
        mult(i) = degree + (i == 1 || i == n+1);
    }
    TColgp_Array1OfPnt poles(1,n*degree+1);
    TColStd_Array1OfReal weights(1,n*degree+1);
    const auto origin = plane.Location();
    const gp_Vec normal(plane.Axis().Direction());
    const auto height = [&](const gp_Pnt& point){ return gp_Vec(origin,point).Dot(normal); };
    const double sign = height(p->StartPoint()) < height(q->StartPoint()) ? 1. : -1.;
    for (int span = 1; span <= n; ++span) {
        const auto a = left.Arc(span), b = right.Arc(span);
        for (int i = 1; i <= d+1; ++i) {
            // Reject near-coplanar or reversed rulings before dividing.
            if (sign*(height(b->Pole(i))-height(a->Pole(i))) <= Precision::Confusion()) return {};
        }
        double scale = 1.;
        for (int k = 0; k <= degree; ++k) {
            gp_XYZ sum(0.,0.,0.);
            double w = 0.;
            for (int i = std::max(0,k-d); i <= std::min(k,d); ++i) {
                const int j = k-i;
                const auto& from = a->Pole(i+1);
                const auto& to = b->Pole(j+1);
                const double h0 = sign*height(from), h1 = sign*height(to);
                // Convex-hull certificate that every ruling spans the plane.
                if (h0 > 0. || h1 < 0.) return {};
                const double c = binomial(d,i)*binomial(d,j)/binomial(degree,k)
                               * a->Weight(i+1)*b->Weight(j+1);
                w += (h1-h0)*c;
                sum += (from.XYZ()*h1 - to.XYZ()*h0)*c;
            }
            if (!(w > gp::Resolution()) || !std::isfinite(w)) return {};
            const gp_Pnt point(sum/w);
            if (!(plane.Distance(point) <= Precision::Confusion())) return {};
            const int index = 1 + (span-1)*degree + k;
            if (!k) {
                if (span > 1 && !(poles(index).Distance(point) <= Precision::Confusion())) return {};
                scale = (span == 1 ? 1. : weights(index))/w;
            }
            poles(index) = point;
            weights(index) = w*scale;
            if (!std::isfinite(weights(index)) || weights(index) <= gp::Resolution()) return {};
        }
    }
    auto product = joinSpans(new Geom_BSplineCurve(poles,weights,knots,mult,degree));
    // Reclose a periodic source only when the homogeneous endpoints agree.
    if (p->IsPeriodic() && q->IsPeriodic() &&
        product->StartPoint().Distance(product->EndPoint()) <= 1.e-10 &&
        std::abs(product->Weight(1)-product->Weight(product->NbPoles())) < 1.e-13)
        product->SetPeriodic();
    return product;
}

// A non-ruled patch can also have a planar iso. Projection only proposes
// a parameter. Every pole of the source iso must lie on the plane.
inline Curves isoSections(const gp_Pln& plane, const Handle(Geom_BSplineSurface)& surface,
                          const gp_Pnt& seed) {
    if (double(surface->NbUPoles())*surface->NbVPoles() > 4096.) return {};
    double low = Precision::Infinite(), high = -low;
    const gp_Vec normal(plane.Axis().Direction());
    for (int i = 1; i <= surface->NbUPoles(); ++i) {
        for (int j = 1; j <= surface->NbVPoles(); ++j) {
            const double h = gp_Vec(plane.Location(),surface->Pole(i,j)).Dot(normal);
            low = std::min(low,h);
            high = std::max(high,h);
        }
    }
    if (high-low <= Precision::Confusion()) return {};
    double u,v,u0,u1,v0,v1;
    surface->Bounds(u0,u1,v0,v1);
    Curves result;
    const auto consider = [&](const Handle(Geom_Curve)& iso) {
        const auto c = Handle(Geom_BSplineCurve)::DownCast(iso);
        if (!c) return;
        for (int i = 1; i <= c->NbPoles(); ++i)
            if (!(plane.Distance(c->Pole(i)) <= 1.e-11)) return;
        result.append(c);
    };
    // The section may coincide with a boundary, where an orthogonal
    // projection can miss the patch through roundoff. Never extrapolate.
    consider(surface->UIso(u0));
    if (!surface->IsUClosed()) consider(surface->UIso(u1));
    consider(surface->VIso(v0));
    if (!surface->IsVClosed()) consider(surface->VIso(v1));
    if (!result.isEmpty() || low > 0. || high < 0.) return result;
    const GeomAPI_ProjectPointOnSurf projection(seed,surface);
    if (!projection.NbPoints() || projection.LowerDistance() > trimTolerance) return {};
    projection.LowerDistanceParameters(u,v);
    if (!(u0 <= u && u <= u1 && v0 <= v && v <= v1)) return {};
    consider(surface->UIso(u));
    consider(surface->VIso(v));
    return result;
}

inline Curves sections(const GeomAdaptor_Surface& a, const GeomAdaptor_Surface& b,
                       const gp_Pnt& seed) {
    if (a.GetType() > b.GetType()) return sections(b,a,seed);
    if (a.GetType() == GeomAbs_Plane && b.GetType() == GeomAbs_BSplineSurface) {
        const auto c = ruledSection(a.Plane(), b.BSpline());
        if (c) return {c};
        return isoSections(a.Plane(),b.BSpline(),seed);
    }
    if (b.GetType() > GeomAbs_Torus) return {};
    constexpr double tol = 1.e-9;
    IntAna_QuadQuadGeo hit;
    const auto type = b.GetType();
    switch (a.GetType()) {
    case GeomAbs_Plane:
        if (type == GeomAbs_Plane) hit.Perform(a.Plane(),b.Plane(),Precision::Angular(),tol);
        if (type == GeomAbs_Cylinder) hit.Perform(a.Plane(),b.Cylinder(),Precision::Angular(),tol);
        if (type == GeomAbs_Cone) hit.Perform(a.Plane(),b.Cone(),Precision::Angular(),tol);
        if (type == GeomAbs_Sphere) hit.Perform(a.Plane(),b.Sphere());
        if (type == GeomAbs_Torus) hit.Perform(a.Plane(),b.Torus(),tol);
        break;
    case GeomAbs_Cylinder:
        if (type == GeomAbs_Cylinder) hit.Perform(a.Cylinder(),b.Cylinder(),tol);
        if (type == GeomAbs_Cone) hit.Perform(a.Cylinder(),b.Cone(),tol);
        if (type == GeomAbs_Sphere) hit.Perform(a.Cylinder(),b.Sphere(),tol);
        if (type == GeomAbs_Torus) hit.Perform(a.Cylinder(),b.Torus(),tol);
        break;
    case GeomAbs_Cone:
        if (type == GeomAbs_Cone) hit.Perform(a.Cone(),b.Cone(),tol);
        if (type == GeomAbs_Sphere) hit.Perform(b.Sphere(),a.Cone(),tol);
        if (type == GeomAbs_Torus) hit.Perform(a.Cone(),b.Torus(),tol);
        break;
    case GeomAbs_Sphere:
        if (type == GeomAbs_Sphere) hit.Perform(a.Sphere(),b.Sphere(),tol);
        if (type == GeomAbs_Torus) hit.Perform(a.Sphere(),b.Torus(),tol);
        break;
    case GeomAbs_Torus:
        if (type == GeomAbs_Torus) hit.Perform(a.Torus(),b.Torus(),tol);
        break;
    default: return {};
    }
    Curves curves;
    if (!hit.IsDone()) return {};
    for (int i = 1; i <= hit.NbSolutions(); ++i) {
        switch (hit.TypeInter()) {
        case IntAna_Line:      curves.append(new Geom_Line(hit.Line(i))); break;
        case IntAna_Circle:    curves.append(new Geom_Circle(hit.Circle(i))); break;
        case IntAna_Ellipse:   curves.append(new Geom_Ellipse(hit.Ellipse(i))); break;
        case IntAna_Parabola:  curves.append(new Geom_Parabola(hit.Parabola(i))); break;
        case IntAna_Hyperbola: curves.append(new Geom_Hyperbola(hit.Hyperbola(i))); break;
        default: return {};
        }
    }
    return curves;
}

// For positive rational weights, the squared radial residual is bounded
// by the ratios of its homogeneous Bernstein coefficients to those of
// the squared denominator. Check both cylinders over the whole arc.
inline bool onCylinder(const gp_Cylinder& cylinder, const TColgp_Array1OfPnt& poles,
                       const TColStd_Array1OfReal& weights) {
    const gp_Vec axis(cylinder.Axis().Direction());
    const double r = cylinder.Radius();
    std::array<gp_Vec,5> radial;
    double scale = r;
    for (int i = 0; i <= 4; ++i) {
        const gp_Vec v(cylinder.Location(),poles(i+1));
        radial[i] = v-axis*v.Dot(axis);
        scale = std::max({scale,v.Magnitude(),poles(i+1).XYZ().Modulus()});
    }
    const double roundoff = 64.*std::numeric_limits<double>::epsilon()*scale*scale;
    for (int k = 0; k <= 8; ++k) {
        double error = 0., weight = 0.;
        for (int i = std::max(k-4,0); i <= std::min(k,4); ++i) {
            const int j = k-i;
            const double w = binomial(4,i)*binomial(4,j)*weights(i+1)*weights(j+1);
            weight += w;
            error += w*(radial[i].Dot(radial[j])-r*r);
        }
        if (!(std::abs(error/weight)+roundoff < Precision::Confusion()*r)) return false;
    }
    return true;
}

// At internal contact the gradient cross product vanishes. For perpendicular
// axes let t be the inward distance from the common tangent plane, y and z
// the offsets along the large and small axes. The two source equations are
// y²=t(2r-t), z²=t(2R-t). With k=r/R, D=(1+u²)²-k(1-u²)², take t=8r u²/D.
// The four sign choices on [0,1] each give one arc from the contact point
// to the opposite generator. The chart must identify exactly one of them.
inline Curves tangentCylinders(gp_Cylinder inner, gp_Cylinder large) {
    if (inner.Radius() > large.Radius()) std::swap(inner,large);
    const double r = inner.Radius(), R = large.Radius(), d = R-r;
    if (!(r > trimTolerance && d > trimTolerance)) return {};
    const gp_Vec a(inner.Axis().Direction()), b(large.Axis().Direction());
    const gp_Vec offset(large.Location(),inner.Location());
    if (!(std::abs(a.Dot(b))*(offset.Magnitude()+2.*R) < 1.e-10)) return {};
    auto normal = a.Crossed(b).Normalized();
    if (offset.Dot(normal) < 0.) normal.Reverse();
    if (std::abs(offset.Dot(normal)-d) > 1.e-10) return {};
    const auto contact = inner.Location().Translated(normal*r - a*offset.Dot(a));
    const double k = r/R;
    const std::array<double,5> denom{1.-k,0.,2.+2.*k,0.,1.-k};
    Curves result;
    for (double sy : {-1.,1.}) for (double sz : {-1.,1.}) {
        const auto y = b*(sy*4.*r*std::sqrt(1.-k)), z = a*(sz*4.*std::sqrt(d*r));
        const std::array<gp_Vec,5> delta{gp_Vec(0.,0.,0.),y+z,normal*(-8.*r),z-y,gp_Vec(0.,0.,0.)};
        TColgp_Array1OfPnt poles(1,5);
        TColStd_Array1OfReal weights(1,5),knots(1,2);
        TColStd_Array1OfInteger mult(1,2);
        knots(1) = 0.; knots(2) = 1.; mult(1) = mult(2) = 5;
        for (int i = 0; i <= 4; ++i) {
            double weight = 0.;
            gp_Vec shift(0.,0.,0.);
            for (int j = 0; j <= i; ++j) {
                const double coeff = binomial(i,j)/binomial(4,j);
                weight += denom[j]*coeff;
                shift += delta[j]*coeff;
            }
            if (!(weight > 1.e-8)) return {};
            weights(i+1) = weight;
            poles(i+1) = contact.Translated(shift/weight);
        }
        if (!onCylinder(inner,poles,weights) || !onCylinder(large,poles,weights)) return {};
        result.append(new Geom_BSplineCurve(poles,weights,knots,mult,4));
    }
    return result;
}

// Some transverse sections cannot be represented by a conic. Work in
// local coordinates q = x - O. A quadric has f = qᵀ M q - r², ||M|| ≤ 1.
// For a torus let h = q·axis and w = q² - R² - r², then
// f = w²/(4R²) + h² - r². All derivatives below are for f/2.
struct Implicit {
    gp_Pnt origin;
    gp_Vec axis;
    double radial, radius;
    double major = 0.;
    bool plane = false;

    gp_Vec apply(const gp_Vec& q) const { return q*radial - axis*q.Dot(axis); }
    double w(const gp_Vec& q) const { return q.SquareMagnitude() - major*major - radius*radius; }
    gp_Vec normal(const gp_Pnt& p) const {
        if (plane) return axis;
        const gp_Vec q(origin,p);
        if (major) return q*(w(q)/(2.*major*major)) + axis*q.Dot(axis);
        return apply(q);
    }
    double second(const gp_Pnt& p, const gp_Vec& unit) const {
        if (plane) return 0.;
        if (!major) return unit.Dot(apply(unit));
        const gp_Vec q(origin,p);
        const double u = q.Dot(unit)/major, h = unit.Dot(axis);
        return w(q)/(2.*major*major) + u*u + h*h;
    }
    double value(const gp_Pnt& p) const {
        const gp_Vec q(origin,p);
        if (plane) return 2.*axis.Dot(q);
        if (!major) return apply(q).Dot(q) - radius*radius;
        const double u = w(q)/(2.*major), h = q.Dot(axis);
        return u*u+h*h-radius*radius;
    }

    // Bound the maximum residual and Hessian norm over one Bezier
    // span and its eps-neighbourhood. Products of quintic Bernstein
    // polynomials have degree ten (twenty for a torus).
    struct Bounds { double residual, hessian; };
    Bounds bounds(const std::array<gp_Pnt,6>& poles, double eps) const {
        double scale = std::max(major,radius);
        std::array<gp_Vec,6> q;
        double residual = 0.;
        for (int i = 0; i < 6; ++i) {
            q[i] = gp_Vec(origin,poles[i]);
            scale = std::max(scale,q[i].Magnitude()+eps);
            if (plane) residual = std::max(residual,std::abs(value(poles[i])));
        }
        const double roundoff = 64.*std::numeric_limits<double>::epsilon()*scale;
        if (plane) return {residual+roundoff,0.};
        static constexpr int five[] = {1,5,10,10,5,1};
        static constexpr int ten[] = {1,10,45,120,210,252,210,120,45,10,1};
        std::array<double,11> base{}, radialPart{};
        for (int k = 0; k <= 10; ++k) {
            for (int i = std::max(k-5,0); i <= std::min(k,5); ++i) {
                const int j = k-i;
                const double weight = double(five[i]*five[j])/ten[k];
                const double x = major ? q[i].Dot(axis)*q[j].Dot(axis) : apply(q[i]).Dot(q[j]);
                base[k] += weight*(x-radius*radius);
                if (major) radialPart[k] += weight*(q[i].Dot(q[j])-major*major-radius*radius)/(2.*major);
            }
            if (!major) residual = std::max(residual,std::abs(base[k]));
        }
        if (!major) return {residual+roundoff*scale,1.};
        // Elevate h²-r² to the same degree as (w/(2R))² via multiplication by 1.
        for (int k = 0; k <= 20; ++k) {
            double c = 0.;
            for (int i = std::max(k-10,0); i <= std::min(k,10); ++i) {
                const int j = k-i;
                c += ten[i]*ten[j]*(base[i]+radialPart[i]*radialPart[j]);
            }
            residual = std::max(residual,std::abs(c/binomial(20,k)));
        }
        const double ratio = scale/major;
        return {residual+4.*roundoff*scale*(1.+ratio*ratio),1.+2.*ratio*ratio};
    }
    static std::optional<Implicit> from(const GeomAdaptor_Surface& s, const gp_Pnt& referencePoint) {
        if (s.GetType() == GeomAbs_Plane)
            return Implicit{s.Plane().Location(),gp_Vec(s.Plane().Axis().Direction()),0.,0.,0.,true};
        if (s.GetType() == GeomAbs_Cylinder) {
            const auto c = s.Cylinder();
            const gp_Vec d(c.Axis().Direction());
            return Implicit{c.Location().Translated(d*gp_Vec(c.Location(),referencePoint).Dot(d)),d,1.,c.Radius()};
        }
        if (s.GetType() == GeomAbs_Cone) {
            const auto c = s.Cone();
            const double cs = std::cos(c.SemiAngle());
            return Implicit{c.Apex(),gp_Vec(c.Axis().Direction()),cs*cs,0.};
        }
        if (s.GetType() == GeomAbs_Sphere)
            return Implicit{s.Sphere().Location(),gp_Vec(0.,0.,0.),1.,s.Sphere().Radius()};
        if (s.GetType() == GeomAbs_Torus) {
            const auto t = s.Torus();
            if (t.MajorRadius() > t.MinorRadius())
                return Implicit{t.Location(),gp_Vec(t.Axis().Direction()),0.,t.MinorRadius(),t.MajorRadius()};
        }
        if (const auto rev = Handle(Geom_SurfaceOfRevolution)::DownCast(s.Surface())) {
            const auto circle = Handle(Geom_Circle)::DownCast(rev->BasisCurve());
            if (!circle) return {};
            const auto axis = rev->Axis();
            const gp_Vec d(axis.Direction()), normal(circle->Axis().Direction());
            const gp_Vec offset(axis.Location(),circle->Location());
            const auto centre = axis.Location().Translated(d*d.Dot(offset));
            const double r = circle->Radius(), R = centre.Distance(circle->Location());
            // Only a meridian circle swept around an axis in its plane
            // produces the ring torus used here.
            if (R > r && std::abs(normal.Dot(offset))+std::abs(normal.Dot(d))*(offset.Magnitude()+r) < 1.e-10)
                return Implicit{centre,d,0.,r,R};
        }
        return {};
    }
};

struct TransverseSection {
    const Implicit a,b;
    struct Frame { gp_Vec first, second, tangent; };
    struct Span {
        std::array<gp_Pnt,6> poles;
        double length;
    };
    QVector<Span> spans;

    // Right inverse of the two half-gradients in the normal plane.
    std::optional<Frame> frame(const gp_Pnt& p) const {
        const auto x = a.normal(p), y = b.normal(p);
        const auto t = x.Crossed(y);
        const double d = t.SquareMagnitude();
        if (!(d > 1.e-8*x.SquareMagnitude()*y.SquareMagnitude() && d > 1.e-24)) return {};
        return Frame{y.Crossed(t)/d,t.Crossed(x)/d,t/std::sqrt(d)};
    }

    // Newton iteration only proposes a contact. The entire final curve
    // is independently bounded against both implicit equations below.
    bool solve(gp_Pnt& p, double limit) const {
        const auto start = p;
        for (int i = 0; i < 10; ++i) {
            const auto f = frame(p);
            if (!f) return false;
            const auto delta = (f->first*a.value(p)+f->second*b.value(p)) * -.5;
            p.Translate(delta);
            if (!(p.Distance(start) <= limit)) return false;
            if (delta.SquareMagnitude() <= 1.e-22) return true;
        }
        return false;
    }

    // With D a fixed right inverse, restrict corrections h to the
    // normal plane at p[2]. For all t the map h -> h - D f(C(t)+h)/2
    // is a contraction onto the eps-ball if its derivative is below
    // .45 and the first step is under .45*eps. The residual bounds
    // include the intervals between the original guide points.
    bool certified(const std::array<gp_Pnt,6>& p) const {
        const auto f = frame(p[2]);
        if (!f) return false;
        const double eps = Precision::Confusion();
        double width = 0.;
        for (const auto& point : p) {
            if (64.*std::numeric_limits<double>::epsilon()*point.XYZ().Modulus() >= .1*eps) return false;
            width = std::max(width,p[2].Distance(point));
        }
        const auto u = a.bounds(p,eps), v = b.bounds(p,eps);
        const double x = f->first.Magnitude(), y = f->second.Magnitude();
        return (x*u.hessian + y*v.hessian)*(width+eps) < .45 &&
               x*u.residual + y*v.residual < .9*eps;
    }

    // A unit tangent and its derivative follow by differentiating both
    // equations twice. Build a Hermite span and subdivide if necessary.
    bool append(const gp_Pnt& p, const gp_Pnt& q, const gp_Pnt& start,
                const gp_Pnt& end, double error, int depth = 0) {
        if (spans.size() >= 512 || depth > 10) return false;
        const auto f = frame(p), g = frame(q);
        if (!f || !g) return false;
        const gp_Vec chord(p,q), guide(start,end);
        const double length = chord.Magnitude();
        if (!(length > Precision::Confusion() && f->tangent.Dot(chord) > 0.
              && g->tangent.Dot(chord) > 0. && guide.SquareMagnitude() > 0.)) return false;
        const auto curvature = [&](const Frame& h, const gp_Pnt& point) {
            const auto& t = h.tangent;
            return -h.first*a.second(point,t) - h.second*b.second(point,t);
        };
        const auto u = curvature(*f,p), v = curvature(*g,q);
        const double dt = length*(1.+std::min(.1,(u.SquareMagnitude()+v.SquareMagnitude())*length*length/48.));
        const auto s = f->tangent*(dt/5.), t = g->tangent*(dt/5.);
        const double k = dt*dt/20.;
        const Span span{{p,p.Translated(s),p.Translated(2.*s + k*u),
                         q.Translated(-2.*t + k*v),q.Translated(-t),q},dt};
        const auto& poles = span.poles;
        bool follows = true;
        for (int i = 0; i < 6; ++i) {
            const double ratio = std::clamp(gp_Vec(start,poles[i]).Dot(guide)/guide.SquareMagnitude(),0.,1.);
            if (!(poles[i].Distance(start.Translated(guide*ratio)) <= error)) follows = false;
            if (i && gp_Vec(poles[i-1],poles[i]).Dot(guide) <= 0.) follows = false;
        }
        if (follows && certified(poles)) {
            spans.append(span);
            return true;
        }
        gp_Pnt m((p.XYZ()+q.XYZ())*.5);
        if (!solve(m,.49*length)) return false;
        return append(p,m,start,end,error,depth+1) && append(m,q,start,end,error,depth+1);
    }

    TopoDS_Edge build(QVector<gp_Pnt> guide, bool ring, double error) {
        if (guide.size() > 512 || (ring && guide.front().Distance(guide.back()) > trimTolerance)) return {};
        for (int i = 0; i < guide.size(); ++i) {
            if (!solve(guide[i],trimTolerance)) return {};
            for (int j = 0; j < i; ++j)
                if ((j || i+1 < guide.size()) && guide[i].Distance(guide[j]) <= Precision::Confusion()) return {};
        }
        if (ring) {
            if (guide.front().Distance(guide.back()) > Precision::Confusion()) return {};
            guide.back() = guide.front();
        }
        const auto f = frame(guide.front());
        if (!f) return {};
        const bool reverse = f->tangent.Dot(gp_Vec(guide[0],guide[1])) < 0.;
        if (reverse) std::reverse(guide.begin(),guide.end());
        for (int i = 1; i < guide.size(); ++i)
            if (!append(guide[i-1],guide[i],guide[i-1],guide[i],error+trimTolerance)) return {};
        const int n = spans.size();
        // Adjacent spans have the same arc-length derivative at their
        // common endpoint. Use multiplicity four for a C1 quintic.
        TColgp_Array1OfPnt poles(1,4*n+2);
        TColStd_Array1OfReal knots(1,n+1);
        TColStd_Array1OfInteger mult(1,n+1);
        poles(1) = guide.front(); poles(4*n+2) = guide.back();
        knots(1) = 0.; mult(1) = 6;
        for (int i = 0; i < n; ++i) {
            knots(i+2) = knots(i+1) + spans[i].length;
            mult(i+2) = i == n-1 ? 6 : 4;
            for (int j = 1; j <= 4; ++j) poles(4*i+j+1) = spans[i].poles[j];
        }
        Handle(Geom_BSplineCurve) section = new Geom_BSplineCurve(poles,knots,mult,5);
        GeomConvert_BSplineCurveToBezierCurve verify(section);
        if (verify.NbArcs() != n) return {};
        for (int i = 0; i < n; ++i) {
            auto c = verify.Arc(i+1);
            std::array<gp_Pnt,6> actual;
            for (int j = 0; j < 6; ++j) {
                actual[j] = c->Pole(j+1);
                if (!(actual[j].Distance(spans[i].poles[j]) < 1.e-9)) return {};
            }
            if (!certified(actual)) return {};
        }
        auto edge = BRepBuilderAPI_MakeEdge(section).Edge();
        if (reverse) edge.Reverse();
        return edge;
    }
};

inline std::optional<double> parameterOn(const GeomAdaptor_Curve& c, const gp_Pnt& p) {
    switch (c.GetType()) {
    case GeomAbs_Line: return ElCLib::Parameter(c.Line(),p);
    case GeomAbs_Circle: return ElCLib::Parameter(c.Circle(),p);
    case GeomAbs_Ellipse: return ElCLib::Parameter(c.Ellipse(),p);
    case GeomAbs_Parabola: return ElCLib::Parameter(c.Parabola(),p);
    case GeomAbs_Hyperbola: return ElCLib::Parameter(c.Hyperbola(),p);
    case GeomAbs_BSplineCurve: {
        const auto& spline = c.BSpline();
        if (p.Distance(spline->StartPoint()) <= Precision::Confusion()) return c.FirstParameter();
        if (p.Distance(spline->EndPoint()) <= Precision::Confusion()) return c.LastParameter();
        GeomAPI_ProjectPointOnCurve projection(p,spline);
        if (projection.NbPoints()) return projection.LowerDistanceParameter();
        break;
    }
    default: break;
    }
    return {};
}

// Guard against ill-conditioned primitive intersections in the kernel.
// Spline sections already have a construction on their source patch.
inline bool onSupport(const GeomAdaptor_Surface& surface, const gp_Pnt& point) {
    const auto onPrimitive = [&](const auto& primitive) {
        double u,v;
        ElSLib::Parameters(primitive,point,u,v);
        return point.Distance(ElSLib::Value(u,v,primitive)) <= Precision::Confusion();
    };
    switch (surface.GetType()) {
    case GeomAbs_Plane: return onPrimitive(surface.Plane());
    case GeomAbs_Cylinder: return onPrimitive(surface.Cylinder());
    case GeomAbs_Cone: return onPrimitive(surface.Cone());
    case GeomAbs_Sphere: return onPrimitive(surface.Sphere());
    case GeomAbs_Torus: return onPrimitive(surface.Torus());
    case GeomAbs_BSplineSurface: return true;
    default: return false;
    }
}

inline TopoDS_Edge trim(const Handle(Geom_Curve)& section, const QVector<gp_Pnt>& guide,
                        bool ring, double chordError, const GeomAdaptor_Surface& a,
                        const GeomAdaptor_Surface& b) {
    const GeomAdaptor_Curve curve(section);
    const double period = curve.IsPeriodic() ? curve.Period() : 0.;
    if (ring && (!period || guide.front().Distance(guide.back()) > trimTolerance)) return {};
    double first = 0., previous = 0., travel = 0.;
    for (int i = 0; i < guide.size(); ++i) {
        const auto& p = guide.at(i);
        const auto t = parameterOn(curve,p);
        if (!t || !std::isfinite(*t) || !(curve.Value(*t).Distance(p) <= trimTolerance)) return {};
        if (!i) {
            first = previous = *t;
            continue;
        }
        const double diff = *t - previous;
        const double step = period ? std::remainder(diff,period) : diff;
        if (period && std::abs(step) >= period/2. - Precision::PConfusion()) return {};
        if (step == 0. || step*travel < 0.) return {};
        // Reject the complementary arc or a jump between branches.
        const gp_Vec chord(guide[i-1],p);
        if (chord.SquareMagnitude() <= Precision::SquareConfusion()) return {};
        const auto fitsChord = [&](double parameter) {
            const auto point = curve.Value(parameter);
            const auto fraction = std::clamp(gp_Vec(guide[i-1],point).Dot(chord)/
                                             chord.SquareMagnitude(),0.,1.);
            return point.Distance(guide[i-1].Translated(chord*fraction)) <=
                   chordError + trimTolerance;
        };
        const double mid = previous + step/2.;
        if (!fitsChord(mid)) return {};
        if (period && guide.size() == 2 && fitsChord(mid+period/2.)) return {};
        travel += step;
        previous = *t;
    }
    if (std::abs(travel) <= Precision::PConfusion() ||
        (period && std::abs(travel) > period + Precision::PConfusion())) return {};
    if (ring) {
        if (std::abs(std::abs(travel)-period) > Precision::PConfusion()) return {};
        travel = std::copysign(period,travel);
    }
    const double last = period ? first + travel : previous;
    for (int i = 0; i <= 8; ++i) {
        const gp_Pnt p = curve.Value(first + (last-first)*i/8.);
        if (!onSupport(a,p) || !onSupport(b,p)) return {};
    }
    auto edge = BRepBuilderAPI_MakeEdge(section, std::min(first,last), std::max(first,last)).Edge();
    if (travel < 0.) edge.Reverse();
    return edge;
}
}

inline TopoDS_Edge exactIntersection(const Handle(Geom_Surface)& first,
                                     const Handle(Geom_Surface)& second,
                                     const QVector<gp_Pnt>& guide, bool ring,
                                     double chordErrorMm) try {
    if (!first || !second || guide.size() < 2 || guide.size() > 4096 ||
        !std::isfinite(chordErrorMm) || chordErrorMm < 0.) return {};
    for (const auto& p : guide)
        if (!std::isfinite(p.X()) || !std::isfinite(p.Y()) || !std::isfinite(p.Z())) return {};
    TopoDS_Edge result;
    const GeomAdaptor_Surface a(first), b(second);
    auto sections = intersection::sections(a,b,guide.at(guide.size()/2));
    if (sections.isEmpty() && a.GetType() == GeomAbs_Cylinder && b.GetType() == GeomAbs_Cylinder)
        sections = intersection::tangentCylinders(a.Cylinder(),b.Cylinder());
    if (sections.isEmpty()) {
        const auto x = intersection::Implicit::from(a,guide.front());
        const auto y = intersection::Implicit::from(b,guide.front());
        if (!x || !y) {
            if (a.GetType()==GeomAbs_BSplineSurface || b.GetType()==GeomAbs_BSplineSurface ||
                a.GetType()==GeomAbs_OffsetSurface || b.GetType()==GeomAbs_OffsetSurface)
                return parametric::Section{}.build(first,second,guide,ring,chordErrorMm,
                                                    intersection::trimTolerance);
            return {};
        }
        // Implicit::from rejects spindle/horn tori. A ring torus can
        // meet another regular carrier transversely even across a UV
        // seam. The contraction check rejects singular arcs on either.
        if ((x->plane && !y->major) || (y->plane && !x->major)) return {};
        return intersection::TransverseSection{*x,*y,{}}.build(guide,ring,chordErrorMm);
    }
    for (const auto& section : sections) {
        auto edge = intersection::trim(section, guide, ring, chordErrorMm, a,b);
        if (edge.IsNull()) continue;
        if (!result.IsNull()) return {}; // Two plausible branches are ambiguous.
        result = edge;
    }
    return result;
} catch (const Standard_Failure&) {
    return {};
}
}
