#include "cad/XtSplines.h"

#include <Adaptor3d_CurveOnSurface.hxx>
#include <ElSLib.hxx>
#include <Geom2dAdaptor_Curve.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <GeomAdaptor_Surface.hxx>
#include <GeomLib_CheckCurveOnSurface.hxx>
#include <Geom_Ellipse.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Torus.hxx>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <type_traits>

namespace rcv::xt {
namespace {
void require(bool ok) {
    if (!ok) throw std::runtime_error("X_T 样条控制点、权重或节点向量无效。");
}

const Node& array(const Nodes& nodes, int id, int type) {
    const auto it = nodes.constFind(id);
    require(id > 0 && it != nodes.cend() && it->type == type);
    return it.value();
}

bool flag(const Node& node, int index) {
    const int value = node.ref(index);
    require(value <= 1);
    return value != 0;
}

// Positions of each direction's fields in NURBS_CURVE (136) and NURBS_SURF (126).
struct Direction {
    int degree, poles, count, periodic, closed, mults, knots;
};
constexpr Direction curveAxis{0,1,3,5,6,10,11};
constexpr Direction surfaceU{2,4,8,0,11,16,18};
constexpr Direction surfaceV{3,5,9,1,12,17,19};

struct Basis {
    int degree;
    bool periodic;
    TColStd_Array1OfReal knots;
    TColStd_Array1OfInteger mults;
};

Basis basis(const Nodes& nodes, const Node& nurbs, Direction axis, int maxDegree) {
    const int degree = nurbs.ref(axis.degree), poles = nurbs.ref(axis.poles);
    const int count = nurbs.ref(axis.count);
    const bool periodic = flag(nurbs, axis.periodic), closed = flag(nurbs, axis.closed);
    require(degree >= 1 && degree <= maxDegree && poles > degree);
    require(!periodic || closed);
    const auto& knots = array(nodes, nurbs.ref(axis.knots), 128);
    const auto& mults = array(nodes, nurbs.ref(axis.mults), 127);
    const qint64 expected = qint64(poles) + degree + 1;
    require(expected <= std::numeric_limits<int>::max() && count >= 2 && count <= expected
            && count <= knots.values.size() && count <= mults.values.size());

    // The transmit arrays can have trailing spare entries (including '?').
    // Only the declared distinct knots take part in the B-spline definition.
    Basis result{degree, periodic, TColStd_Array1OfReal(1, count), TColStd_Array1OfInteger(1, count)};
    qint64 total = 0;
    for (int i = 0; i < count; ++i) {
        const int mult = mults.ref(i);
        const double knot = knots.number(i);
        require(mult >= 1 && mult <= degree + (i == 0 || i == count - 1));
        require(i == 0 || knot > result.knots(i));
        total += mult;
        result.knots(i+1) = knot;
        result.mults(i+1) = mult;
    }
    require(total == expected && std::isfinite(result.knots(count) - result.knots(1)));
    return result;
}

class Controls {
public:
    Controls(const Node& data, int dimension, bool rational, int coordinates, int rows, int columns,
             double scale)
        : data_(data), dimension_(dimension), rational_(rational), scale_(scale) {
        require(dimension == coordinates + int(rational) && scale > 0. && std::isfinite(scale));
        require(rows > 0 && columns > 0 && rows <= std::numeric_limits<int>::max() / dimension / columns
                && rows * columns * dimension <= data.values.size());
    }

    template<class Point>
    double read(int pole, Point& point) const {
        // XT stores homogeneous coordinates (wx, wy, [wz], w). OCCT takes
        // Cartesian control points and weights in separate arrays.
        const int offset = pole * dimension_;
        const double weight = rational_ ? data_.number(offset + dimension_ - 1) : 1.;
        require(weight > gp::Resolution());
        for (int j = 0; j < dimension_ - int(rational_); ++j) {
            const double coordinate = data_.number(offset + j) / weight * scale_;
            require(std::isfinite(coordinate) && std::isfinite(coordinate * weight));
            point.SetCoord(j+1, coordinate);
        }
        // Match the coordinate range of the other 3D transmit geometry.
        if constexpr (std::is_same_v<Point, gp_Pnt>) require(point.XYZ().SquareModulus() < 1.e20);
        return weight;
    }

private:
    const Node& data_;
    int dimension_;
    bool rational_;
    double scale_;
};

template<class Curve>
Handle(Curve) readCurve(const Nodes& nodes, const Node& nurbs, double scale) try {
    constexpr bool uv = std::is_same_v<Curve, Geom2d_BSplineCurve>;
    require(nurbs.type == 136);
    const int count = nurbs.ref(curveAxis.poles);
    const bool rational = flag(nurbs, 7);
    const Controls data(array(nodes, nurbs.ref(9), 45), nurbs.ref(2), rational, uv ? 2 : 3,
                        count, 1, scale);
    const auto axis = basis(nodes, nurbs, curveAxis, Curve::MaxDegree());
    std::conditional_t<uv, TColgp_Array1OfPnt2d, TColgp_Array1OfPnt> poles(1, count);
    TColStd_Array1OfReal weights(1, count);
    for (int i = 1; i <= count; ++i) weights(i) = data.read(i-1, poles(i));
    Handle(Curve) result = rational
        ? new Curve(poles, weights, axis.knots, axis.mults, axis.degree)
        : new Curve(poles, axis.knots, axis.mults, axis.degree);
    // XT includes the extension knots and repeated poles even for periodic
    // curves. Let OCCT compact that full knot vector after construction.
    if (axis.periodic) result->SetPeriodic();
    return result;
} catch (const Standard_Failure&) {
    throw std::runtime_error("X_T 样条曲线构造失败。");
}
}

Handle(Geom_BSplineCurve) splineCurve(const Nodes& nodes, const Node& nurbs, double mmPerUnit) {
    return readCurve<Geom_BSplineCurve>(nodes, nurbs, mmPerUnit);
}

Handle(Geom2d_BSplineCurve) parameterCurve(const Nodes& nodes, const Node& nurbs) {
    return readCurve<Geom2d_BSplineCurve>(nodes, nurbs, 1.);
}

// Find the maximum separation over the full trim interval. A failed
// extremum search must never be interpreted as a coincident curve.
double trimDeviation(const Handle(Geom_Curve)& curve, const Handle(Geom2d_Curve)& uv,
                     const Handle(Geom_Surface)& surface, double first, double last) try {
    if (!curve || !uv || !surface || !(first < last)) return Precision::Infinite();
    Handle(GeomAdaptor_Curve) c = new GeomAdaptor_Curve(curve,first,last);
    Handle(Geom2dAdaptor_Curve) p = new Geom2dAdaptor_Curve(uv,first,last);
    Handle(GeomAdaptor_Surface) s = new GeomAdaptor_Surface(surface);
    GeomLib_CheckCurveOnSurface check(c);
    check.SetParallel(false);
    check.Perform(new Adaptor3d_CurveOnSurface(p,s));
    if (!check.IsDone() || !(check.MaxDistance() >= 0.)) return Precision::Infinite();
    return check.MaxDistance();
} catch (const Standard_Failure&) {
    return Precision::Infinite();
}

// A seam may change a pcurve's knot vector or split it. Compare the two
// traces via their common space parameter without extrapolating either one.
bool tracesAgree(const Handle(Geom_Curve)& space, const Handle(Geom2d_Curve)& side,
                 const Handle(Geom_Surface)& carrier, const Handle(Geom2d_Curve)& source,
                 const Handle(Geom_Surface)& original, double first, double last, double tolerance) try {
    const auto covers = [=](const auto& c) {
        return c && (c->IsPeriodic() || (c->FirstParameter() <= first + Precision::PConfusion()
                                     && c->LastParameter() >= last - Precision::PConfusion()));
    };
    if (!carrier || !(first < last) || !(tolerance > 0.) || !std::isfinite(tolerance) ||
        !covers(space) || !covers(side) || (source && (!original || !covers(source)))) return false;
    const double error = trimDeviation(space,side,carrier,first,last);
    if (!(error <= tolerance)) return false;
    return !source || error + trimDeviation(space,source,original,first,last) <= tolerance;
} catch (const Standard_Failure&) {
    return false;
}

// ShapeFix may smooth a speed discontinuity across a knot of a shared
// trim. On orthogonal periodic supports, transfer both one-sided space
// derivatives to UV and keep the source parameter breaks. A candidate
// is used only if the full trace agrees, including through the seam.
Handle(Geom2d_BSplineCurve) sideTrim(const Handle(Geom_Curve)& curve,
                                   const Handle(Geom_Surface)& surface,
                                   double first, double last, double tolerance) try {
    const auto spline = Handle(Geom_BSplineCurve)::DownCast(curve);
    if (!curve || !surface || !(first < last && tolerance > 0.)) return {};
    const GeomAdaptor_Surface target(surface);
    const bool cone = target.GetType() == GeomAbs_Cone;
    const bool cylinder = target.GetType() == GeomAbs_Cylinder;
    int initialDivisions = 1;
    if (cylinder) {
        // Oblique circular-cylinder sections are exact space ellipses.
        // Keep those curves intact when changing the cylinder's seam.
        const auto ellipse = Handle(Geom_Ellipse)::DownCast(curve);
        if (!ellipse || last-first > 2.*std::numbers::pi + Precision::PConfusion()) return {};
        // V is sinusoidal. Estimate cubic Hermite subdivision from the
        // fourth derivative, then independently check the actual 3D trace.
        const gp_Vec axis(target.Cylinder().Axis().Direction());
        const double height = std::hypot(axis.Dot(gp_Vec(ellipse->XAxis().Direction()))*ellipse->MajorRadius(),
                                         axis.Dot(gp_Vec(ellipse->YAxis().Direction()))*ellipse->MinorRadius());
        const double intervals = (last-first)*std::pow(height/(384.*tolerance),.25);
        if (!(intervals <= 256.)) return {};
        initialDivisions = std::max(4,int(std::ceil(intervals)));
    } else if (!spline || (!cone && target.GetType() != GeomAbs_Torus)) return {};
    QVector<double> spans{first};
    for (int i = 1; spline && i <= spline->NbKnots(); ++i) {
        const double t = spline->Knot(i);
        if (first < t && t < last) spans.append(t);
        if (spans.size() > 512) return {};
    }
    spans.append(last);
    for (int div = initialDivisions; div <= (cylinder ? 256 : 64); div *= 2) {
        const int n = (spans.size()-1)*div;
        if (n > 512) return {};
        TColStd_Array1OfReal knots(1,n+1);
        TColStd_Array1OfInteger mult(1,n+1);
        TColgp_Array1OfPnt2d poles(1,3*n+1);
        for (int i = 0; i <= n; ++i) {
            knots(i+1) = i == n ? last :
                std::lerp(spans[i/div],spans[i/div+1],double(i%div)/div);
            mult(i+1) = i == 0 || i == n ? 4 : 3;
            const auto point = curve->Value(knots(i+1));
            double u,v;
            if (cylinder) ElSLib::Parameters(target.Cylinder(),point,u,v);
            else if (cone) ElSLib::Parameters(target.Cone(),point,u,v);
            else ElSLib::Parameters(target.Torus(),point,u,v);
            if (i) {
                const auto& prev = poles(3*i-2);
                u = prev.X()+std::remainder(u-prev.X(),2.*std::numbers::pi);
                if (!cone && !cylinder) v = prev.Y()+std::remainder(v-prev.Y(),2.*std::numbers::pi);
            }
            poles(3*i+1) = gp_Pnt2d(u,v);
        }
        for (int i = 0; i < n; ++i) {
            const double dt = knots(i+2)-knots(i+1);
            int from=0,to=0;
            if (spline) {
                spline->LocateU((knots(i+1)+knots(i+2))*.5,0.,from,to);
                if (from >= to) return {};
            }
            for (int j = 0; j < 2; ++j) {
                const auto& uv = poles(3*(i+j)+1);
                gp_Pnt point;
                gp_Vec tangent,du,dv;
                if (spline) spline->LocalD1(knots(i+j+1),from,to,point,tangent);
                else curve->D1(knots(i+j+1),point,tangent);
                surface->D1(uv.X(),uv.Y(),point,du,dv);
                if (du.SquareMagnitude() < 1.e-16 || dv.SquareMagnitude() < 1.e-16) return {};
                const gp_Vec2d d(tangent.Dot(du)/du.SquareMagnitude(),tangent.Dot(dv)/dv.SquareMagnitude());
                poles(3*i+2+j) = uv.Translated(d*((j ? -dt : dt)/3.));
            }
        }
        Handle(Geom2d_BSplineCurve) side = new Geom2d_BSplineCurve(poles,knots,mult,3);
        if (trimDeviation(curve,side,surface,first,last) <= tolerance) return side;
    }
    return {};
} catch (const Standard_Failure&) {
    return {};
}

Handle(Geom_BSplineSurface) splineSurface(const Nodes& nodes, const Node& nurbs, double mmPerUnit) try {
    require(nurbs.type == 126);
    const int nu = nurbs.ref(surfaceU.poles), nv = nurbs.ref(surfaceV.poles);
    const bool rational = flag(nurbs, 10);
    const Controls data(array(nodes, nurbs.ref(15), 45), nurbs.ref(14), rational, 3,
                        nu, nv, mmPerUnit);
    const auto u = basis(nodes, nurbs, surfaceU, Geom_BSplineSurface::MaxDegree());
    const auto v = basis(nodes, nurbs, surfaceV, Geom_BSplineSurface::MaxDegree());
    TColgp_Array2OfPnt poles(1, nu, 1, nv);
    TColStd_Array2OfReal weights(1, nu, 1, nv);
    for (int i = 1; i <= nu; ++i)
        for (int j = 1; j <= nv; ++j)
            weights(i,j) = data.read((i-1) * nv + j-1, poles(i,j));
    Handle(Geom_BSplineSurface) result = rational
        ? new Geom_BSplineSurface(poles, weights, u.knots, v.knots, u.mults, v.mults, u.degree, v.degree)
        : new Geom_BSplineSurface(poles, u.knots, v.knots, u.mults, v.mults, u.degree, v.degree);
    if (u.periodic) result->SetUPeriodic();
    if (v.periodic) result->SetVPeriodic();
    return result;
} catch (const Standard_Failure&) {
    throw std::runtime_error("X_T 样条曲面构造失败。");
}
}
