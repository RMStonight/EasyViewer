#include "cad/CurveExtrema.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <Precision.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace rcv {
namespace {
bool finite(double value) {
    return std::isfinite(value) && !Precision::IsInfinite(value);
}
}

std::vector<CurveExtremum> curveExtrema(const TopoDS_Shape& shape) try {
    if (shape.IsNull() || shape.ShapeType() != TopAbs_EDGE) return {};
    const auto& edge = TopoDS::Edge(shape);
    if (BRep_Tool::Degenerated(edge) || !BRep_Tool::IsGeometric(edge)) return {};
    const BRepAdaptor_Curve curve(edge);
    if (!curve.Is3DCurve()) return {};
    gp_Ax2 frame;
    double a, b;
    if (curve.GetType() == GeomAbs_Circle) {
        const auto c = curve.Circle();
        frame = c.Position();
        a = b = c.Radius();
    } else if (curve.GetType() == GeomAbs_Ellipse) {
        const auto c = curve.Ellipse();
        frame = c.Position();
        a = c.MajorRadius();
        b = c.MinorRadius();
    } else return {};
    constexpr double turn = 2. * std::numbers::pi;
    const auto first = curve.FirstParameter(), last = curve.LastParameter();
    const auto tol = BRep_Tool::Tolerance(edge);
    if (!finite(tol) || !finite(a) || !finite(b) || b <= tol ||
        !finite(first) || !finite(last) || first >= last ||
        last - first > turn + Precision::PConfusion()) return {};
    const auto start = curve.Value(first), end = curve.Value(last);
    const bool closed = last - first >= turn - Precision::PConfusion() &&
                        start.Distance(end) <= tol;
    std::vector<CurveExtremum> result;
    for (int i = 1; i <= 3; ++i) {
        // Coordinate i is c + u cos(t) + v sin(t) in the occurrence frame.
        const double u = a * frame.XDirection().Coord(i);
        const double v = b * frame.YDirection().Coord(i);
        if (std::hypot(u,v) <= tol) continue;
        const double high = std::atan2(v,u);
        for (double root : {high, high + std::numbers::pi}) {
            double t = root + turn * std::ceil((first - root) / turn);
            if (closed && ((t > last && t - last <= Precision::PConfusion()) ||
                           (t < first && first - t <= Precision::PConfusion()))) t = first;
            if (t < first || t > last) continue;
            const auto p = curve.Value(t);
            if (!finite(p.X()) || !finite(p.Y()) || !finite(p.Z())) return {};
            if (!closed && (p.Distance(start) <= tol || p.Distance(end) <= tol)) continue;
            if (std::none_of(result.begin(),result.end(),[&](const auto& hit){
                    return hit.point.Distance(p) <= tol;
                })) result.push_back({p,t});
        }
    }
    return result;
} catch (const Standard_Failure&) {
    return {};
}

std::optional<gp_Pnt> curveExtremum(const TopoDS_Shape& edge, double parameter) {
    if (finite(parameter)) {
        for (const auto& hit : curveExtrema(edge))
            if (std::abs(hit.parameter - parameter) <= Precision::PConfusion()) return hit.point;
    }
    return std::nullopt;
}
}
