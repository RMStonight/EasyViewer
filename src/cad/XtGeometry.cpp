#include "cad/XtGeometry.h"
#include "cad/XtBlend.h"
#include "cad/XtIntersection.h"
#include "cad/XtOffsetTrim.h"
#include "cad/XtPolar.h"
#include "cad/XtSplines.h"

#include <QElapsedTimer>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAPI.hxx>
#include <GeomConvert.hxx>
#include <GeomFill_BSplineCurves.hxx>
#include <GeomFill_Pipe.hxx>
#include <GeomTools.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <Geom_Circle.hxx>
#include <gp_Lin.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <Geom_Ellipse.hxx>
#include <Geom_Line.hxx>
#include <Geom_OffsetSurface.hxx>
#include <Geom_Plane.hxx>
#include <Geom_RectangularTrimmedSurface.hxx>
#include <Geom_SphericalSurface.hxx>
#include <Geom_SurfaceOfLinearExtrusion.hxx>
#include <Geom_SurfaceOfRevolution.hxx>
#include <Geom_ToroidalSurface.hxx>
#include <ShapeFix_Face.hxx>
#include <ShapeFix_Wire.hxx>
#include <Standard_ConstructionError.hxx>
#include <Standard_OutOfMemory.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <array>
#include <utility>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace rcv::xt {
namespace {
constexpr double match = 1.e-5; // mm. Do not use display deflection as a snap tolerance.
// One clock per attempt, including rejected faces and early returns. Charge
// each interval to just one stage even when OCCT throws during triangulation.
class FaceClock {
    QElapsedTimer timer_;
    qint64& round_;
    qint64* stage_;
    qint64 last_ = 0;
public:
    FaceClock(BuildStats& stats, bool retry)
        : round_(retry ? stats.retryNs : stats.firstNs), stage_(&stats.boundaryNs) {
        timer_.start();
    }
    void enter(qint64& next) {
        const qint64 now = timer_.nsecsElapsed();
        *stage_ += now - last_;
        last_ = now;
        stage_ = &next;
    }
    ~FaceClock() {
        const qint64 now = timer_.nsecsElapsed();
        *stage_ += now - last_;
        round_ += now;
    }
};
struct Unsupported {};
void check(bool ok) { if (!ok) throw Unsupported{}; }
gp_Dir direction(const Node& n, int i) {
    const gp_Vec v(n.number(i), n.number(i+1), n.number(i+2));
    check(std::abs(v.SquareMagnitude()-1.) < 1.e-7);
    return gp_Dir(v);
}
gp_Ax2 axes(const gp_Pnt& o, const Node& n, int axis, int x) {
    const auto a = direction(n,axis), b = direction(n,x);
    check(std::abs(a.Dot(b)) < 1.e-7);
    return {o, a, b};
}
Handle(Geom_BSplineCurve) interpolate(const QVector<gp_Pnt>& guide) {
    Handle(TColgp_HArray1OfPnt) samples = new TColgp_HArray1OfPnt(1,guide.size());
    for (int i = 0; i < guide.size(); ++i) samples->SetValue(i+1,guide.at(i));
    GeomAPI_Interpolate fit(samples,false,Precision::Confusion());
    fit.Perform();
    check(fit.IsDone());
    return fit.Curve();
}
QVector<gp_Pnt> chartGuide(const Geometry& geometry, const Node& chart, double scale,
                           const gp_Pnt& start, const gp_Pnt& end, bool clip,
                           bool* requireSection = nullptr) {
    int count = chart.ref(2);
    check(count >= 2 && count <= 4096 && 7+3*count <= chart.values.size());
    QVector<gp_Pnt> guide;
    guide.reserve(count);
    for (int i = 0; i < count; ++i) guide.append(geometry.point(chart,7+3*i));
    if (clip) {
        // A fin can span only part of an intersection. Clip the chart in
        // its own order, respecting the recorded chordal error. Keep the
        // true trim endpoints, even if they fall between chart samples.
        auto locate = [&](const gp_Pnt& p) {
            double best = Precision::Infinite(), position = -1.;
            for (int i = 1; i < count; ++i) {
                const auto& from = guide.at(i-1);
                const gp_Vec v(from,guide.at(i));
                if (v.SquareMagnitude() <= Precision::SquareConfusion()) continue;
                const double t = std::clamp(gp_Vec(from,p).Dot(v)/v.SquareMagnitude(),0.,1.);
                const double d = p.Distance(from.Translated(v*t));
                if (d < best) {
                    best = d;
                    position = i-1+t;
                }
            }
            const auto error = chart.values.at(3);
            check(best <= .025 + (std::isnan(error) ? 0. : error*scale));
            return position;
        };
        double a = start.Distance(guide.front()) <= match ? 0. : locate(start);
        double b = end.Distance(guide.back()) <= match ? count-1. : locate(end);
        // A closed chart's origin is arbitrary. A valid directed trim
        // may cross the origin, so unwrap by one period at most.
        if (b <= a && guide.front().Distance(guide.back()) <= match && count > 2)
            b += count - 1;
        // On a nearly closed chart, the opposite end can be closer than
        // the directed start. Accept the forward candidate only if it can
        // subsequently be reconstructed from both original surfaces.
        if (b <= a && requireSection && count > 2 && a == count-1 &&
            start.Distance(guide.front()) <= .025 && b > 0.) {
            a = 0.;
            *requireSection = true;
        }
        check(b > a && b-a <= count-1);
        QVector<gp_Pnt> segment{start};
        for (int i = int(a)+1; i < b; ++i) {
            const auto& p = guide.at(i % (count-1));
            if (segment.back().Distance(p) > match && end.Distance(p) > match)
                segment.append(p);
        }
        segment.append(end);
        guide = std::move(segment);
    }
    return guide;
}

bool positive(const Node& n, int i) {
    const int sense = n.ref(i);
    check(sense == '+' || sense == '-');
    return sense == '+';
}

// ShapeFix_Face keeps the carrier, but can wrap a copy in a rectangular
// domain when it inserts a seam. Only trust a primitive for independent
// support measurements if the defining plane or cylinder still agrees.
bool sameSupport(const Handle(Geom_Surface)& source, const TopoDS_Face& result) {
    auto after = BRep_Tool::Surface(result);
    if (!source || !after) return false;
    if (after == source) return true;
    const auto trimmed = Handle(Geom_RectangularTrimmedSurface)::DownCast(after);
    if (!trimmed) return false;
    after = trimmed->BasisSurface();
    if (source->DynamicType() != after->DynamicType()) return false;
    if (auto cylinder = Handle(Geom_CylindricalSurface)::DownCast(source)) {
        auto target = Handle(Geom_CylindricalSurface)::DownCast(after);
        return cylinder->Radius() == target->Radius() &&
               cylinder->Axis().IsCoaxial(target->Axis(),Precision::Angular(),Precision::Confusion());
    }
    if (auto plane = Handle(Geom_Plane)::DownCast(source)) {
        auto target = Handle(Geom_Plane)::DownCast(after);
        return plane->Axis().Direction().IsParallel(target->Axis().Direction(),Precision::Angular()) &&
               plane->Pln().Distance(target->Location()) <= Precision::Confusion();
    }
    // The other surface types are only eligible if the two full geometric
    // descriptions (including all spline poles, knots and weights) agree.
    std::ostringstream a,b;
    a.precision(17);
    b.precision(17);
    GeomTools::Write(source,a);
    GeomTools::Write(after,b);
    return a && b && a.tellp() > 0 && a.str() == b.str();
}

bool withinTolerance(const TopoDS_Shape& shape, double limit) {
    for (TopExp_Explorer it(shape,TopAbs_EDGE); it.More(); it.Next())
        if (!(BRep_Tool::Tolerance(TopoDS::Edge(it.Current())) <= limit)) return false;
    for (TopExp_Explorer it(shape,TopAbs_VERTEX); it.More(); it.Next())
        if (!(BRep_Tool::Tolerance(TopoDS::Vertex(it.Current())) <= limit)) return false;
    return true;
}

// Large faces may have thousands of trims. Narrow the candidates along
// the widest axis after all ordered uses of the loop points are complete.
// Only the original 3D distance predicate can grant measurement access.
void markSourceVertices(const TopoDS_Shape& shown, QVector<gp_Pnt>& vertices,
                        TopTools_MapOfShape& original) {
    if (vertices.isEmpty()) return;
    int axis = 0;
    if (vertices.size() >= 32) {
        double widest = 0.;
        for (int i = 1; i <= 3; ++i) {
            const auto [lo,hi] = std::minmax_element(vertices.cbegin(),vertices.cend(),
                [i](const gp_Pnt& a, const gp_Pnt& b) { return a.Coord(i) < b.Coord(i); });
            const double span = hi->Coord(i)-lo->Coord(i);
            if (span > widest) { widest = span; axis = i; }
        }
        if (axis) std::sort(vertices.begin(),vertices.end(),[axis](const gp_Pnt& a, const gp_Pnt& b) {
            return a.Coord(axis) < b.Coord(axis);
        });
    }
    for (TopExp_Explorer it(shown,TopAbs_VERTEX); it.More(); it.Next()) {
        const auto& vertex = it.Current();
        if (axis && original.Contains(vertex)) continue;
        const auto p = BRep_Tool::Pnt(TopoDS::Vertex(vertex));
        auto first = vertices.cbegin(), last = vertices.cend();
        if (axis) {
            // Use a deliberately wider window to absorb rounding at its limits.
            const double x = p.Coord(axis);
            first = std::lower_bound(first,last,x-2.*match,[axis](const gp_Pnt& v, double x) {
                return v.Coord(axis) < x;
            });
            last = std::upper_bound(first,last,x+2.*match,[axis](double x, const gp_Pnt& v) {
                return x < v.Coord(axis);
            });
        }
        if (std::any_of(first,last,[&](const gp_Pnt& v) { return v.Distance(p)<match; }))
            original.Add(vertex);
    }
}

// OCCT can accumulate a few ULPs when propagating a seam's edge tolerance
// to its vertices. Do not round the model tolerance up. In that narrow
// case independently check the space curve, its pcurve and both end points,
// on each side of the seam, against the original budget.
bool checkedTolerance(const TopoDS_Face& face) {
    if (withinTolerance(face,match)) return true;
    constexpr double roundoff = match * 4. * std::numeric_limits<double>::epsilon();
    if (!withinTolerance(face,match + roundoff)) return false;
    for (TopExp_Explorer it(face,TopAbs_EDGE); it.More(); it.Next()) {
        const auto& edge = TopoDS::Edge(it.Current());
        if (withinTolerance(edge,match)) continue;
        double a,b,u,v;
        const auto& c = BRep_Tool::Curve(edge,a,b);
        const auto side = BRep_Tool::CurveOnSurface(edge,face,u,v);
        if (!c || !side || !BRep_Tool::SameRange(edge) || !BRep_Tool::SameParameter(edge) ||
            a != u || b != v) return false;
        const auto first = TopExp::FirstVertex(edge);
        const auto last = TopExp::LastVertex(edge);
        if (first.IsNull() || last.IsNull()) return false;
        const double error = std::max(c->Value(a).Distance(BRep_Tool::Pnt(first)),
                                      c->Value(b).Distance(BRep_Tool::Pnt(last)));
        if (!(error + trimDeviation(c,side,BRep_Tool::Surface(face),a,b) <= match)) return false;
    }
    return true;
}

// A valid OCCT face can still omit a loop or a section of a corrugated rim
// when a seam was inserted. Do not display a face if a whole trim vanished.
bool containsEdges(const TopoDS_Face& face, const QVector<TopoDS_Edge>& edges) {
    QSet<const Geom_Curve*> present;
    double a,b;
    for (TopExp_Explorer it(face,TopAbs_EDGE); it.More(); it.Next())
        present.insert(BRep_Tool::Curve(TopoDS::Edge(it.Current()),a,b).get());
    // A loop can go out and back along a zero-width slit. The two
    // opposing straight trims cancel, but their removal still precludes
    // measuring the healed face as a finite patch.
    QVector<TopoDS_Edge> absent;
    for (const auto& edge : edges) {
        const auto& c = BRep_Tool::Curve(edge,a,b);
        if (present.contains(c.get())) continue;
        if (!c || !c->IsKind(STANDARD_TYPE(Geom_Line)) || absent.size() >= 2) return false;
        absent.append(edge);
    }
    if (absent.isEmpty()) return true;
    if (absent.size() != 2) return false;
    for (int i = 0; i < 2; ++i)
        if (BRep_Tool::Pnt(TopExp::FirstVertex(absent.at(i),true)).Distance(
                BRep_Tool::Pnt(TopExp::LastVertex(absent.at(1-i),true))) > match) return false;
    return true;
}

// ShapeFix can retain a periodic cut as two distinct edges on one
// generator. They must cancel in 3D and differ by one turn in UV.
struct BandCut {
    TopoDS_Edge generator;
    std::optional<double> u[2];
    bool record(const TopoDS_Edge& edge, const TopoDS_Face& face,
                const Handle(Geom_Curve)& curve, double a, double b) {
        if (generator.IsNull() || edge.Orientation() > TopAbs_REVERSED) return false;
        auto& slot = u[edge.Orientation() == TopAbs_FORWARD ? 0 : 1];
        double first,last;
        if (slot || BRep_Tool::Curve(generator,first,last)!=curve ||
            std::abs(a-first)>Precision::PConfusion() || std::abs(b-last)>Precision::PConfusion()) return false;
        auto line = Handle(Geom2d_Line)::DownCast(BRep_Tool::CurveOnSurface(edge,face,first,last));
        if (!line || std::abs(line->Direction().X())>Precision::Angular() ||
            std::abs(a-first)>Precision::PConfusion() || std::abs(b-last)>Precision::PConfusion() ||
            !(trimDeviation(curve,line,BRep_Tool::Surface(face),a,b)<=match)) return false;
        slot = line->Value(a).X();
        return true;
    }
    bool complete() const {
        return generator.IsNull() || (u[0] && u[1] &&
            std::abs(std::abs(*u[0]-*u[1])-2.*std::numbers::pi)<Precision::PConfusion());
    }
};

// Join a contoured cylindrical end to its circular rim along a generator
// starting at a source circular arc. This avoids cutting across backtracking
// elliptical sections when automatic seam placement loses part of the loop.
TopoDS_Wire cylinderBand(const Handle(Geom_CylindricalSurface)& cylinder,
                         const QVector<TopoDS_Wire>& wires, BandCut& cut) {
    check(cylinder && wires.size() == 2);
    const int i = wires.front().NbChildren() == 1 ? 0 : 1;
    check(wires.at(i).NbChildren() == 1 && wires.at(1-i).NbChildren() > 1);
    const auto& contour = wires.at(1-i);
    const auto rim = TopoDS::Edge(TopoDS_Iterator(wires.at(i)).Value());
    double a,b;
    const auto circle = Handle(Geom_Circle)::DownCast(BRep_Tool::Curve(rim,a,b));
    check(circle && std::abs(b-a-circle->Period()) < Precision::PConfusion() &&
          std::abs(circle->Radius()-cylinder->Radius()) < match &&
          gp_Lin(cylinder->Axis()).Distance(circle->Location()) < match &&
          cylinder->Axis().Direction().IsParallel(circle->Axis().Direction(),Precision::Angular()));
    QVector<TopoDS_Edge> chain;
    for (TopoDS_Iterator it(contour); it.More(); it.Next()) chain.append(TopoDS::Edge(it.Value()));
    if (contour.Orientation() == TopAbs_REVERSED) std::reverse(chain.begin(),chain.end());
    auto arc = std::find_if(chain.begin(),chain.end(),[&](const auto& edge) {
        const auto& curve = BRep_Tool::Curve(edge,a,b);
        return curve && curve->IsKind(STANDARD_TYPE(Geom_Circle));
    });
    check(arc != chain.end());
    std::rotate(chain.begin(),std::next(arc),chain.end());
    const auto p = BRep_Tool::Pnt(TopExp::FirstVertex(chain.front(),true));
    auto frame = cylinder->Position();
    const gp_Vec axis(frame.Direction()), radius(frame.Location(),p);
    const auto radial = radius - axis * radius.Dot(axis);
    check(std::abs(radial.Magnitude()-circle->Radius()) < match);
    frame.SetXDirection(gp_Dir(radial));
    cylinder->SetPosition(frame);
    const auto q = circle->Location().Translated(radial);
    const double u = ElCLib::Parameter(circle->Circ(),q);
    auto ring = BRepBuilderAPI_MakeEdge(circle,u,u+circle->Period()).Edge();
    ring.Orientation(rim.Orientation());
    cut.generator = BRepBuilderAPI_MakeEdge(p,q).Edge();
    TopoDS_Wire wire;
    BRep_Builder builder;
    builder.MakeWire(wire);
    for (const auto& edge : std::as_const(chain)) builder.Add(wire,edge);
    builder.Add(wire,cut.generator);
    builder.Add(wire,ring);
    builder.Add(wire,cut.generator.Reversed());
    return wire;
}

// A periodic seam can move or split a circular trim. Compare the
// covered parameter intervals of the *same* source curve after ShapeFix,
// without exposing a split at the artificial seam as a new measuring edge.
struct SourceTrim {
    double first, last;
    Handle(Geom2d_BSplineCurve) uv;
    Handle(Geom_Surface) otherSupport;
    QVector<std::pair<double,double>> covered;

    bool matches(double a, double b) const {
        return std::abs(a-first) < Precision::PConfusion() &&
               std::abs(b-last) < Precision::PConfusion();
    }
    bool record(const TopoDS_Edge& edge, const TopoDS_Face& face,
                const Handle(Geom_Curve)& curve, double a, double b, bool reframed) {
        const double eps = Precision::PConfusion();
        if (!curve || !(a < b)) return false;
        // ShapeFix may bisect a non-periodic section at a periodic surface's
        // seam. A split is only safe on the original space curve, with a
        // checked pcurve for each fragment and complete interval coverage.
        if (!curve->IsPeriodic() && !matches(a,b)) {
            if (a < first-eps || b > last+eps || (reframed && uv) ||
                !BRep_Tool::SameParameter(edge) || !BRep_Tool::SameRange(edge)) return false;
            double u,v;
            const auto side = BRep_Tool::CurveOnSurface(edge,face,u,v);
            if (!side || std::abs(u-a)>eps || std::abs(v-b)>eps) return false;
            const auto carrier = BRep_Tool::Surface(face);
            if (!tracesAgree(curve,side,carrier,uv,otherSupport ? otherSupport : carrier,a,b,match))
                return false;
            covered.append({a,b});
            return true;
        }
        if (reframed) {
            // Changing a cylinder or sphere's UV axes leaves the 3D surface
            // invariant. Verify each surviving trim in the new chart. A
            // source pcurve tied to the previous parameterization is unsafe.
            if (uv || !BRep_Tool::SameParameter(edge) || !BRep_Tool::SameRange(edge)) return false;
            double lo,hi;
            const auto side = BRep_Tool::CurveOnSurface(edge,face,lo,hi);
            if (!side || std::abs(lo-a)>eps || std::abs(hi-b)>eps ||
                !(trimDeviation(curve,side,BRep_Tool::Surface(face),a,b) <= match)) return false;
        }
        if (uv) {
            // A fitted 3D companion is only for rendering. The original
            // parametric curve on its original carrier defines the trim.
            double u,v;
            auto after = Handle(Geom2d_BSplineCurve)::DownCast(otherSupport ?
                BRep_Tool::CurveOnSurface(edge,otherSupport,TopLoc_Location(),u,v) :
                BRep_Tool::CurveOnSurface(edge,face,u,v));
            if (!matches(a,b) || BRep_Tool::Tolerance(edge) > match) return false;
            const auto surf = otherSupport ? otherSupport : BRep_Tool::Surface(face);
            auto unchanged = [&] {
                if (!after || !matches(u,v) || after->Degree() != uv->Degree() ||
                    after->IsPeriodic() != uv->IsPeriodic() ||
                    after->NbPoles() != uv->NbPoles() || after->NbKnots() != uv->NbKnots()) return false;
                for (int i = 1; i <= uv->NbKnots(); ++i)
                    if (uv->Knot(i) != after->Knot(i) ||
                        uv->Multiplicity(i) != after->Multiplicity(i)) return false;
                const gp_Vec2d delta(uv->Pole(1),after->Pole(1));
                auto same = [eps](double change, double period) {
                    return std::abs(period ? std::remainder(change,period) : change) < eps;
                };
                if (!same(delta.X(),surf->IsUPeriodic()?surf->UPeriod():0.) ||
                    !same(delta.Y(),surf->IsVPeriodic()?surf->VPeriod():0.)) return false;
                for (int i = 1; i <= uv->NbPoles(); ++i)
                    if (uv->Weight(i) != after->Weight(i) ||
                        uv->Pole(i).Translated(delta).Distance(after->Pole(i)) > eps) return false;
                return true;
            };
            if (otherSupport || !unchanged()) {
                // A neighbour may reuse this trim. Require a common parameter
                // range and bound the distance between the two surface traces
                // via their shared space curve, with one combined error budget.
                const auto side = BRep_Tool::CurveOnSurface(edge,face,u,v);
                if (!side || !matches(u,v) || !BRep_Tool::SameParameter(edge) ||
                    !BRep_Tool::SameRange(edge)) return false;
                if (!tracesAgree(curve,side,BRep_Tool::Surface(face),uv,surf,a,b,match)) return false;
            }
        }
        if (matches(a,b)) {
            covered.append({first,last});
            return true;
        }
        if (!curve->IsPeriodic() || b <= a || b-a > last-first+eps) return false;
        const double length = b-a;
        a -= curve->Period()*std::floor((a-first+eps)/curve->Period());
        b = a+length;
        if (b > last+eps && std::abs(last-first-curve->Period()) >= eps) return false;
        covered.append({a,std::min(b,last)});
        if (b > last+eps) covered.append({first,first+b-last});
        return true;
    }
    bool complete() {
        std::sort(covered.begin(),covered.end());
        double end = first;
        for (const auto& [a,b] : std::as_const(covered)) {
            if (std::abs(a-end) > Precision::PConfusion()) return false;
            end = b;
        }
        return !covered.isEmpty() && std::abs(end-last) < Precision::PConfusion();
    }
};
}

const Node& Geometry::get(int index, int type) const {
    const auto n = nodes_.constFind(index);
    if (!index || n == nodes_.cend() || (type && n->type != type)) {
        throw std::runtime_error("X_T 拓扑引用类型不符。");
    }
    return n.value();
}

gp_Pnt Geometry::point(const Node& n, int offset) const {
    const gp_XYZ p(n.number(offset), n.number(offset+1), n.number(offset+2));
    if (!(p.SquareModulus()*scale_*scale_ < 1.e20))
        throw std::runtime_error("X_T 坐标超出可用范围。");
    return gp_Pnt(p * scale_);
}
gp_Pnt Geometry::vertex(int index) const {
    return point(get(get(index,18).ref(5),29),5);
}

// Geometry fields follow the XT Format Reference. Curves and surfaces
// are in definition space until the instance traversal applies placement.
Handle(Geom_Curve) Geometry::curve(const Node& n) const {
    if (n.type == 134) return splineCurve(nodes_, get(n.ref(7),136), scale_);
    check(n.type == 30 || n.type == 31 || n.type == 32);
    const auto p = point(n,7);
    if (n.type == 30) return new Geom_Line(p, direction(n,10));
    if (n.type == 31) return new Geom_Circle(axes(p,n,10,13), n.number(16)*scale_);
    return new Geom_Ellipse(axes(p,n,10,13), n.number(16)*scale_, n.number(17)*scale_);
}
Handle(Geom_Surface) Geometry::support(const Node& n, int depth) const {
    check(depth < 5);
    switch (n.type) {
    case 50: return new Geom_Plane(axes(point(n,7),n,10,13));
    case 51: return new Geom_CylindricalSurface(axes(point(n,7),n,10,14), n.number(13)*scale_);
    case 52: {
        const double angle = std::atan2(n.number(14), n.number(15));
        check(angle > 0. && angle < std::numbers::pi/2.);
        // For this schema the increasing V direction follows the axis.
        return new Geom_ConicalSurface(axes(point(n,7),n,10,16), angle, n.number(13)*scale_);
    }
    case 53: return new Geom_SphericalSurface(axes(point(n,7),n,11,14), n.number(10)*scale_);
    case 54: return new Geom_ToroidalSurface(axes(point(n,7),n,10,15),
                                            n.number(13)*scale_, n.number(14)*scale_);
    case 60: {
        const auto& base = get(n.ref(9));
        // U denotes an unchecked offset. Its formula is still defined,
        // but it is not eligible as a verified support (see build()).
        check((n.ref(7) == 'V' || n.ref(7) == 'U') && positive(n,6) == positive(base,6));
        check(base.type != 60);
        const double sign = positive(base,6) != (base.type == 68) ? 1. : -1.;
        return new Geom_OffsetSurface(support(base,depth+1),sign*n.number(10)*scale_);
    }
    case 67: return new Geom_SurfaceOfLinearExtrusion(curve(get(n.ref(7))), direction(n,8));
    case 68: return new Geom_SurfaceOfRevolution(curve(get(n.ref(7))), gp_Ax1(point(n,8),direction(n,11)));
    case 124: return splineSurface(nodes_,get(n.ref(7),126),scale_);
    default: throw Unsupported{};
    }
}

TopoDS_Edge Geometry::boundary(const Node& fin, const Handle(Geom_Surface)& surface,
                              int surfaceId, bool keepParametric, bool& approximate,
                              Handle(Geom2d_BSplineCurve)& sourceUV, bool& tolerantVertex,
                              Handle(Geom_Surface)& otherSupport) const {
    check(fin.ref(6) != 0);
    const auto& edge = get(fin.ref(6),16);
    check(edge.ref(6) || fin.ref(7));
    const auto& source = get(edge.ref(6) ? edge.ref(6) : fin.ref(7));
    const bool trim = source.type == 133;
    const auto& basis = trim ? get(source.ref(7)) : source;
    bool forward = positive(fin,9) == positive(source,6);
    const bool ring = !fin.ref(4);
    gp_Pnt start, end;
    if (trim) {
        const auto sourceStart = point(source,8);
        start = sourceStart;
        end = point(source,11);
        if (edge.ref(6)) {
            if (!forward) std::swap(start,end);
        } else if (!ring) {
            // Tolerant edges attach a separate directed curve to each fin.
            const auto finish = vertex(fin.ref(4));
            if (finish.Distance(start) < finish.Distance(end)) std::swap(start,end);
        }
        forward = source.number(15) > source.number(14);
        if (start.Distance(sourceStart) > match) forward = !forward;
    } else if (!ring) {
        start = vertex(get(fin.ref(3),17).ref(4));
        end = vertex(fin.ref(4));
    }
    if (!ring && trim) {
        // A tolerant vertex may be away from either trim endpoint. Use
        // the source curve's endpoints and never promote them to vertices.
        auto agrees = [&](int v, const gp_Pnt& p) {
            const auto tolerance = get(v,18).values.at(6);
            const double gap = p.Distance(vertex(v));
            if (gap > match) tolerantVertex = true;
            return gap <= match + (std::isnan(tolerance) ? 0. : tolerance*scale_);
        };
        check(agrees(get(fin.ref(3),17).ref(4),start) && agrees(fin.ref(4),end));
    }
    if (!forward) std::swap(start,end);
    TopoDS_Edge result;
    const auto previewOffset = [&](const Node& offset) {
        check(trim && !ring && offset.type==60 && offset.ref(7)=='V' &&
              surface && surface->IsKind(STANDARD_TYPE(Geom_Plane)));
        const auto& base = get(offset.ref(9));
        check(base.type==124 && positive(offset,6)==positive(base,6));
        const auto spline=Handle(Geom_BSplineSurface)::DownCast(support(base));
        check(spline && spline->Continuity()==GeomAbs_C0 &&
              double(spline->NbUPoles())*spline->NbVPoles()<=4096.);
        approximate=true;
        const double d=(positive(base,6) ? 1. : -1.)*offset.number(10)*scale_;
        // Evaluate only the local, independently checked planar trace.
        return Handle(Geom_OffsetSurface)(new Geom_OffsetSurface(spline,d,true));
    };
    if (basis.type==137 && basis.ref(7)==surfaceId && get(surfaceId).type==56) {
        check(trim && !ring);
        const auto uv = parameterCurve(nodes_,get(get(basis.ref(8),134).ref(7),136));
        check(uv->Degree()==1 && uv->NbPoles()==2 && uv->Pole(1).X()==uv->Pole(2).X());
        const double a = source.number(14), b = source.number(15);
        check(std::min(a,b)>=uv->FirstParameter() && std::max(a,b)<=uv->LastParameter());
        const double p=uv->Value(a).Y(), q=uv->Value(b).Y();
        check(std::min(p,q)==0. && std::max(p,q)==1.);
        try {
            result=envelope(get(surfaceId)).endArc(start,end);
        } catch (const rolling::Rejected&) {
            throw Unsupported{};
        }
        approximate=true;
    } else if (basis.type == 137) {
        const auto& carrier = get(basis.ref(7));
        const auto& s = carrier.type == 60 ? get(carrier.ref(9)) : carrier;
        auto uv = parameterCurve(nodes_, get(get(basis.ref(8),134).ref(7),136));
        // Map XT parameter coordinates to OCCT. Only lengths change unit.
        for (int i = 1; i <= uv->NbPoles(); ++i) {
            auto p = uv->Pole(i);
            if (s.type == 50) p.SetX(p.X()*scale_);
            if (s.type == 50 || s.type == 51 || s.type == 67) p.SetY(p.Y()*scale_);
            if (s.type == 52) p.SetY(p.Y()*scale_/s.number(15));
            if (s.type == 68) p.SetCoord(p.Y(), p.X() * (get(s.ref(7)).type == 30 ? scale_ : 1.));
            uv->SetPole(i,p);
        }
        double a = uv->FirstParameter(), b = uv->LastParameter();
        if (trim) {
            a = std::min(source.number(14),source.number(15));
            b = std::max(source.number(14),source.number(15));
        }
        if (uv->IsPeriodic()) {
            check(a < b && b - a <= uv->Period()+1.e-9);
        } else {
            // Trim parameters may extend just beyond a non-periodic spline.
            // Its actual 3D endpoints are checked below after clamping.
            a = std::max(a,uv->FirstParameter());
            b = std::min(b,uv->LastParameter());
            check(a < b);
        }
        if (carrier.type == 60 && carrier.ref(7) != 'V') approximate = true;
        const bool linear = uv->Degree() == 1 && uv->NbPoles() == 2;
        const bool isoU = linear && uv->Pole(1).X() == uv->Pole(2).X();
        const bool isoV = linear && uv->Pole(1).Y() == uv->Pole(2).Y();
        Handle(Geom_Surface) surf;
        bool temporaryOffset = false;
        try {
            surf = basis.ref(7) == surfaceId ? surface : support(carrier);
        } catch (const Standard_ConstructionError&) {
            check(isoU || isoV);
            const auto offset=previewOffset(carrier);
            check(preview::planarRim(Handle(Geom_BSplineSurface)::DownCast(offset->BasisSurface()),
                  Handle(Geom_Plane)::DownCast(surface)->Pln(),offset->Offset(),uv->Value(a),uv->Value(b)));
            surf=offset;
            temporaryOffset = true;
        }
        check(!surf.IsNull());
        const auto plane = Handle(Geom_Plane)::DownCast(surf);
        if (!keepParametric && carrier.type != 60 && (isoU || isoV)) {
            // A constant-parameter trace is an exact isoparametric curve.
            const auto p = uv->Value(a), q = uv->Value(b);
            auto c = isoU ? surf->UIso(p.X()) : surf->VIso(p.Y());
            const double lo = isoU ? p.Y() : p.X(), hi = isoU ? q.Y() : q.X();
            result = BRepBuilderAPI_MakeEdge(c,std::min(lo,hi),std::max(lo,hi)).Edge();
            if (hi < lo) result.Reverse();
        } else if (!keepParametric && plane) {
            // The plane map is affine. Lift the original control points
            // with their weights and knots, without a fitted 3-D curve.
            if (linear) {
                const auto p = uv->Value(a), q = uv->Value(b);
                result = BRepBuilderAPI_MakeEdge(surf->Value(p.X(),p.Y()),surf->Value(q.X(),q.Y())).Edge();
            } else result = BRepBuilderAPI_MakeEdge(GeomAPI::To3d(uv,plane->Pln()),a,b).Edge();
        } else {
            sourceUV = Handle(Geom2d_BSplineCurve)::DownCast(uv->Copy());
            if (basis.ref(7) != surfaceId) otherSupport = surf;
            result = BRepBuilderAPI_MakeEdge(uv,surf,a,b).Edge();
            check(BRepLib::BuildCurve3d(result, 1.e-6));
            if (otherSupport && surface) {
                double first,last;
                const auto& c = BRep_Tool::Curve(result,first,last);
                if (auto side = sideTrim(c,surface,first,last,1.e-6))
                    BRep_Builder().UpdateEdge(result,side,surface,TopLoc_Location(),1.e-6);
            }
            // Only this preview trace used a locally checked C0 offset.
            // Keep the lifted 3D curve and the real plane's trim. BinTools
            // cannot reconstruct the temporary, globally non-C1 support.
            if (temporaryOffset)
                BRep_Builder().UpdateEdge(result,Handle(Geom2d_Curve){},surf,
                                          TopLoc_Location(),BRep_Tool::Tolerance(result));
        }
    } else if (basis.type == 38) {
        // CHART samples are a chordal approximation to an intersection,
        // not an analytic edge. Only use a span identified by its endpoints.
        const auto& chart = get(basis.ref(9),40);
        bool requireSection=false;
        QVector<gp_Pnt> guide;
        try {
            guide = chartGuide(*this,chart,scale_,start,end,!ring || trim,&requireSection);
        } catch (const Unsupported&) {
            check(basis.ref(7)==surfaceId || basis.ref(8)==surfaceId);
            const int other = basis.ref(7)==surfaceId ? basis.ref(8) : basis.ref(7);
            check(other!=0);
            const auto offset=previewOffset(get(other));
            guide=chartGuide(*this,chart,scale_,start,end,false);
            check(guide.size()<=256 && guide.front().Distance(start)<=match &&
                  preview::followsOffset(offset,Handle(Geom_Plane)::DownCast(surface)->Pln(),
                                         guide.at(guide.size()-2),guide.last(),end));
            guide.first()=start;
            guide.append(end);
        }
        const double error = chart.values.at(3);
        try {
            check(basis.ref(7) && basis.ref(8));
            const auto sectionSupport = [&](int id) {
                const auto& s = get(id);
                check(s.type != 60 || s.ref(7) == 'V');
                return id == surfaceId && surface ? surface : support(s);
            };
            result = exactIntersection(sectionSupport(basis.ref(7)), sectionSupport(basis.ref(8)),
                                       guide, ring, std::isnan(error) ? 0. : error*scale_);
        } catch (const Unsupported&) {
            // A blend boundary need not have an explicit second surface.
        } catch (const Standard_OutOfMemory&) {
            throw;
        } catch (const Standard_Failure&) {
            // Kernel intersection failed. Preserve the preview below.
        }
        if (requireSection) check(!result.IsNull());
        // Reuse the rolling-ball contact trace on its neighbouring support.
        // Straight interpolation of a sparse CHART can leave a visible gap.
        if (result.IsNull() && basis.ref(7) && basis.ref(8) && get(surfaceId).type!=56) {
            const int pos = get(basis.ref(7)).type==59 ? 7 : 8;
            const auto& rail = get(basis.ref(pos));
            if (rail.type==59 && rail.ref(8) && basis.ref(15-pos)==surfaceId) {
                try {
                    const int side = rail.ref(7) ? 0 : 1;
                    const auto& blend = get(rail.ref(8));
                    check(blend.type==56 && blend.ref(8+side)==surfaceId);
                    const auto path = envelope(blend).trace(guide,side);
                    // For a planar rail the vector from contact to the ball
                    // centre is constant. Translate the opposite signed offset
                    // back by this vector and solve its intersection with the
                    // source plane. The sampled envelope only selects a branch.
                    if (surface && surface->IsKind(STANDARD_TYPE(Geom_Plane)) && !path.isEmpty()) {
                        const auto& other=get(blend.ref(9-side));
                        if (other.type==124 || other.type==67 || other.type==54) {
                            try {
                                const auto& plane=get(surfaceId);
                                const gp_Vec n(Handle(Geom_Plane)::DownCast(surface)->Axis().Direction());
                                const auto radius = [&](int i,const Node& s) {
                                    return (positive(s,6) ? 1. : -1.)*blend.number(11+i)*scale_;
                                };
                                const gp_Vec shift=n*radius(side,plane);
                                const auto& first=path.first();
                                if (first.contact[side].Translated(shift).Distance(first.center)<=match) {
                                    Handle(Geom_OffsetSurface) offset=
                                        new Geom_OffsetSurface(support(other),radius(1-side,other));
                                    offset->Translate(-shift);
                                    result=exactIntersection(surface,offset,guide,ring,
                                                             std::isnan(error)?0.:error*scale_);
                                }
                            } catch (const Standard_OutOfMemory&) {
                                throw;
                            } catch (const Standard_Failure&) {
                                // A non-smooth offset is not a verified contact.
                            }
                        }
                    }
                    if (result.IsNull()) {
                        QVector<gp_Pnt> refined;
                        for (const auto& section : path) refined.append(section.contact[side]);
                        refined.first()=guide.first();
                        refined.last()=guide.last();
                        result = BRepBuilderAPI_MakeEdge(interpolate(refined)).Edge();
                        approximate = true;
                    }
                } catch (const rolling::Rejected&) {
                    // Unsupported or singular contacts retain the source chart.
                } catch (const Unsupported&) {
                } catch (const Standard_OutOfMemory&) {
                    throw;
                } catch (const Standard_Failure&) {
                }
            }
        }
        if (result.IsNull()) {
            result = BRepBuilderAPI_MakeEdge(interpolate(guide)).Edge();
            approximate = true;
        }
    } else {
        auto c = curve(basis);
        if (ring && !trim) {
            check(c->IsClosed());
            result = BRepBuilderAPI_MakeEdge(c).Edge();
        } else {
            // Reuse the curve adaptor only within this trim. Project and
            // validate each endpoint independently over the entire curve.
            GeomAPI_ProjectPointOnCurve projection;
            projection.Init(c,c->FirstParameter(),c->LastParameter());
            const auto parameter = [&](const gp_Pnt& p) {
                projection.Perform(p);
                check(projection.NbPoints() && projection.LowerDistance() < .01);
                return projection.LowerDistanceParameter();
            };
            const double a = parameter(start);
            double b = parameter(end);
            if (c->IsPeriodic() && b <= a + Precision::PConfusion()) b += c->Period();
            check(b > a && (b-a) < 1.e10);
            result = BRepBuilderAPI_MakeEdge(c,a,b).Edge();
        }
    }
    if (!forward) result.Reverse();
    if (ring) {
        // Without a topological endpoint the edge must close by itself.
        double a,b;
        const auto& c = BRep_Tool::Curve(result,a,b);
        check(c && c->Value(a).Distance(c->Value(b)) <= match);
        if (c->IsPeriodic()) check(std::abs(b-a-c->Period()) <= Precision::PConfusion());
    }
    if (!ring || trim) {
        const auto a = TopExp::FirstVertex(result,true), b = TopExp::LastVertex(result,true);
        check(!a.IsNull() && !b.IsNull());
        const double gap = std::max(BRep_Tool::Pnt(a).Distance(forward ? start : end),
                                    BRep_Tool::Pnt(b).Distance(forward ? end : start));
        check(gap < .01);
        if (gap > match) approximate = true;
    }
    return result;
}

rolling::Envelope Geometry::envelope(const Node& surface, int depth) const {
    check(depth<=1 && surface.type==56 && surface.ref(7)=='R');
    const double radius=std::abs(surface.number(11))*scale_;
    check(radius>match && std::abs(radius-std::abs(surface.number(12))*scale_)<match);
    const auto& a=get(surface.ref(8));
    const auto& b=get(surface.ref(9));
    const auto sign = [&](const Node& support, int offset) {
        return ((surface.number(offset)>0.) == positive(support,6)) != (support.type==68);
    };
    std::array<rolling::Envelope::Projection,2> parents;
    std::array<Handle(Geom_Surface),2> supports;
    for (int i : {0,1}) {
        const auto& base = i ? b : a;
        if (base.type!=56) {
            supports[i]=support(base);
            continue;
        }
        const auto& spine = get(base.ref(10));
        check(spine.type==38 && base.number(11)*base.number(12)>0.);
        const auto& chart = get(spine.ref(9),40);
        const int count = chart.ref(2);
        check(count>=2 && count<=256 && 7+3*count<=chart.values.size());
        QVector<gp_Pnt> guide;
        for (int j=0;j<count;++j) guide.append(point(chart,7+j*3));
        // The OCCT projection state in Envelope is non-copyable.
        auto parent=std::shared_ptr<rolling::Envelope>(new rolling::Envelope(envelope(base,depth+1)));
        parents[i]=[parent,guide,inward=base.number(11)>0.](const gp_Pnt& p) {
            return parent->project(p,guide,inward);
        };
    }
    return rolling::Envelope(supports[0],supports[1],sign(a,11),sign(b,12),radius,cancel_,parents);
}

// An XT rolling ball blend is a bounded strip at a specified radius
// from its spine. Require a closed source boundary and reject any patch
// that departs from the constant-radius envelope. Always preview only.
TopoDS_Face Geometry::blend(const Node& face, const QVector<TopoDS_Edge>& edges, bool sweep) const {
    const auto& surface = get(face.ref(7),56);
    const bool twoLoops = get(face.ref(5),15).ref(4)!=0;
    if (!sweep && edges.size()>=2 && edges.size()<=16) {
        try {
            auto ball = envelope(surface);
            std::array<QVector<gp_Pnt>,2> contacts;
            QVector<TopoDS_Edge> caps;
            QVector<rolling::Trim> trims;
            bool clipped=false;
            int index=0;
            for (int l=face.ref(5); l; l=get(l,15).ref(4)) {
                const auto& loop = get(l,15);
                int f=loop.ref(2);
                const int first=index;
                QVector<int> endVertices;
                do {
                    check(index < edges.size());
                    const auto& edge = edges[index++];
                    const auto& fin = get(f,17);
                    const auto& e = get(fin.ref(6),16);
                    const auto& source = get(e.ref(6) ? e.ref(6) : fin.ref(7));
                    const auto& basis = source.type==133 ? get(source.ref(7)) : source;
                    endVertices.append(fin.ref(4));
                    f=fin.ref(2);
                    if (basis.type==31 || basis.type==137) {
                        caps.append(edge);
                        trims.append({{BRep_Tool::Pnt(TopExp::FirstVertex(edge,true)),
                                       BRep_Tool::Pnt(TopExp::LastVertex(edge,true))},-1,0.,edge});
                        continue;
                    }
                    if (basis.type==32 && surface.ref(10) && get(surface.ref(10)).type==32) {
                        auto [side,span]=ball.ellipticContact(edge);
                        check(contacts[side].isEmpty());
                        trims.append({span,side,0.,{}});
                        contacts[side]=std::move(span);
                        continue;
                    }
                    check(basis.type==38 && basis.ref(7) && basis.ref(8));
                    const int pos = get(basis.ref(7)).type==59 ? 7 : 8;
                    const auto& rail = get(basis.ref(pos));
                    const bool contact = rail.type==59 && rail.ref(8)==face.ref(7);
                    const int side = contact ? (rail.ref(7) ? 0 : 1) : -1;
                    if (contact) check(basis.ref(15-pos)==surface.ref(8+side));
                    else check(basis.ref(7)==face.ref(7) || basis.ref(8)==face.ref(7));
                    // Replay the same source trim. A three-point inter-
                    // polation need not have an interior knot in OCCT.
                    const auto& chart = get(basis.ref(9),40);
                    double lo,hi;
                    const auto c = BRep_Tool::Curve(edge,lo,hi);
                    check(!c.IsNull());
                    auto span=chartGuide(*this,chart,scale_,c->Value(lo),c->Value(hi),
                                         fin.ref(4) || source.type==133);
                    if (edge.Orientation()==TopAbs_REVERSED) std::reverse(span.begin(),span.end());
                    const auto error = chart.values.at(3);
                    trims.append({span,side,std::isnan(error) ? 0. : error*scale_,{}});
                    if (!contact) {
                        clipped=true;
                        const auto& other=get(basis.ref(7)==face.ref(7) ? basis.ref(8) : basis.ref(7));
                        if (other.type==51) {
                            const auto cylinder=Handle(Geom_CylindricalSurface)::DownCast(support(other));
                            trims.last().cut=[axis=cylinder->Axis(),r=cylinder->Radius()](const gp_Pnt& p) {
                                const gp_Vec delta(axis.Location(),p), n(axis.Direction());
                                const auto radial=delta-n*delta.Dot(n);
                                const double length=radial.Magnitude();
                                return std::pair{length-r,length>1.e-8 ? radial/length : gp_Vec{}};
                            };
                        } else if (other.type==50) {
                            const auto plane=Handle(Geom_Plane)::DownCast(support(other));
                            trims.last().cut=[axis=plane->Axis()](const gp_Pnt& p) {
                                const gp_Vec normal(axis.Direction());
                                return std::pair{gp_Vec(axis.Location(),p).Dot(normal),normal};
                            };
                        }
                        continue;
                    }
                    auto& chain=contacts[side];
                    if (chain.isEmpty()) chain=std::move(span);
                    else if (chain.last().Distance(span.first())<=match) chain.append(span.sliced(1));
                    else {
                        check(span.last().Distance(chain.first())<=match);
                        span.removeLast();
                        chain=span+chain;
                    }
                } while (f!=loop.ref(2));
                for (int j=first;j<index;++j) {
                    auto& end=trims[j];
                    auto& next=trims[j+1<index ? j+1 : first];
                    if (end.points.last().Distance(next.points.first())<=match) continue;
                    const int id=endVertices[j-first];
                    check(id!=0);
                    rolling::meetRail(end,next,vertex(id),get(id,18).values.at(6)*scale_);
                }
            }
            check(index==edges.size() && (clipped ? !twoLoops : twoLoops ? caps.isEmpty() : caps.size()==2));
            auto result = clipped ? rolling::trimmed(ball,trims) : rolling::patch(ball,contacts,caps);
            if (positive(face,8)!=positive(surface,6)) result.Reverse();
            return result;
        } catch (const rolling::Rejected&) {
            // The full source rails must match. Try the trimmed pipe below.
        } catch (const Unsupported&) {
        } catch (const Standard_OutOfMemory&) {
            throw;
        } catch (const Standard_Failure&) {
        }
    }
    check(!twoLoops);
    check(surface.ref(7) == 'R' && (sweep ? edges.size() >= 3 && edges.size() <= 16 : edges.size() == 4));
    const double radius = std::abs(surface.number(11))*scale_;
    check(radius > match && std::abs(radius-std::abs(surface.number(12))*scale_) < match);
    check(surface.ref(10)!=0);
    const auto& source = get(surface.ref(10));
    Handle(Geom_Curve) spine;
    if (source.type == 38) {
        const auto& chart = get(source.ref(9),40);
        const int count = chart.ref(2);
        check(count >= 2 && count <= 4096 && 7+3*count <= chart.values.size());
        QVector<gp_Pnt> guide;
        for (int i = 0; i < count; ++i) guide.append(point(chart,7+3*i));
        spine = interpolate(guide);
    } else {
        spine = curve(source);
    }
    const auto first = spine->FirstParameter(), last = spine->LastParameter();
    GeomAPI_ProjectPointOnCurve projection;
    projection.Init(spine,first,last);
    const bool bounded = !Precision::IsInfinite(first) && !Precision::IsInfinite(last);
    const auto start = bounded ? spine->Value(first) : gp_Pnt();
    const auto end = bounded ? spine->Value(last) : gp_Pnt();
    auto onEnvelope = [&](const gp_Pnt& p) {
        projection.Perform(p);
        double d = projection.NbPoints() ? projection.LowerDistance() : Precision::Infinite();
        if (bounded) d = std::min({d,p.Distance(start),p.Distance(end)});
        check(std::abs(d-radius) < .08);
    };
    std::array<Handle(Geom_BSplineCurve),4> c;
    for (int i = 0; i < edges.size(); ++i) {
        const auto& edge = edges.at(i);
        const auto a = TopExp::LastVertex(edge,true);
        const auto b = TopExp::FirstVertex(edges.at((i+1)%edges.size()),true);
        check(BRep_Tool::Pnt(a).Distance(BRep_Tool::Pnt(b)) < match);
        double lo,hi;
        auto basis = BRep_Tool::Curve(edge,lo,hi);
        if (sweep) {
            for (int j = 0; j <= 12; ++j) onEnvelope(basis->Value(lo+(hi-lo)*j/12.));
            continue;
        }
        Handle(Geom_TrimmedCurve) trimmed = new Geom_TrimmedCurve(basis,lo,hi);
        if (edge.Orientation() == TopAbs_REVERSED) trimmed->Reverse();
        c[i] = GeomConvert::CurveToBSplineCurve(trimmed);
    }
    if (sweep) {
        // For non-quadrilateral trims or a rejected transfinite patch,
        // project the *original loop* onto a tube about the source spine.
        GeomFill_Pipe pipe(spine,radius);
        pipe.Perform(.001,false,GeomAbs_C1,11,96);
        check(pipe.IsDone() && pipe.Surface() && pipe.ErrorOnSurf() <= .08);
        BRep_Builder builder;
        TopoDS_Wire wire;
        builder.MakeWire(wire);
        for (const auto& edge : edges) builder.Add(wire,edge);
        ShapeFix_Face fix;
        fix.Init(pipe.Surface(),match);
        fix.SetMaxTolerance(.01);
        fix.FixAddNaturalBoundMode() = 0;
        fix.FixSplitFaceMode() = 0;
        fix.FixIntersectingWiresMode() = 0;
        fix.FixWireTool()->FixLackingMode() = 0;
        fix.FixWireTool()->FixSelfIntersectionMode() = 0;
        fix.Add(wire);
        fix.Perform();
        auto result = fix.Face();
        check(!result.IsNull() && containsEdges(result,edges) && withinTolerance(result,.08));
        // Reject the complementary (long) side of the tube. Verify that
        // U really traverses a circular section before checking its span.
        double u0,u1,v0,v1,a,b,c0,c1;
        pipe.Surface()->Bounds(u0,u1,v0,v1);
        BRepTools::UVBounds(result,a,b,c0,c1);
        const auto p = pipe.Surface()->Value(u0,v0);
        const auto q = pipe.Surface()->Value((u0+u1)*.5,v0);
        check(pipe.Surface()->IsUClosed() && std::abs(p.Distance(q)-2.*radius) < .01 &&
              b-a <= (u1-u0)*.5+Precision::PConfusion());
        return result;
    }
    GeomFill_BSplineCurves fill(c[0],c[1],c[2],c[3],GeomFill_StretchStyle);
    const auto& patch = fill.Surface();
    check(!patch.IsNull());
    double u1,u2,v1,v2;
    patch->Bounds(u1,u2,v1,v2);
    for (int i = 0; i <= 4; ++i) {
        for (int j = 0; j <= 4; ++j) {
            const auto p = patch->Value(u1+(u2-u1)*i/4.,v1+(v2-v1)*j/4.);
            onEnvelope(p);
        }
    }
    return BRepBuilderAPI_MakeFace(patch,match).Face();
}

Part Geometry::build(const QVector<int>& faces, const QHash<int,Quantity_Color>& colors) const {
    Part out;
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    auto addFace = [&](int id, bool retry) {
        if (cancel_ && cancel_()) throw std::runtime_error("已取消读取。");
        if (out.triangles > 20000000)
            throw BuildLimit{};
        FaceClock clock(out.stats,retry);
        const auto& face = get(id,14);
        const auto& surface = get(face.ref(7));
        bool approx = false, valid = true;
        QVector<gp_Pnt> vertices;
        QVector<TopoDS_Edge> edges;
        QHash<const Geom_Curve*,SourceTrim> original;
        Handle(Geom_Surface) carrier;
        try {
            if (surface.type != 56) carrier = support(surface);
        } catch (const Standard_OutOfMemory&) {
            throw;
        } catch (const Standard_Failure&) {
            valid = false;
        } catch (const Unsupported&) {
            valid = false;
        }
        TopoDS_Shape shown;
        double largestGap = 0.;
        bool usedFaceEndpoints = false;
        try {
            QSet<int> seen;
            QVector<TopoDS_Wire> wires;
            // OCCT expects the outer loop of a forward face to be CCW.
            const bool reverse = (positive(face,8) != positive(surface,6)) != (surface.type == 68);
            const bool whole = !face.ref(5);
            if (whole) {
                // A face without loops can be a complete torus or a closed
                // profile of revolution. Never fill an unbounded support.
                check(valid && carrier && carrier->IsUClosed() && carrier->IsVClosed());
                double u1,u2,v1,v2;
                carrier->Bounds(u1,u2,v1,v2);
                check(u1<u2 && v1<v2 && !Precision::IsInfinite(u1) && !Precision::IsInfinite(u2)
                      && !Precision::IsInfinite(v1) && !Precision::IsInfinite(v2));
            }
            if (surface.type == 60 && surface.ref(7) != 'V') approx = true;
            bool isolated = false;
            // A tolerant vertex can be shared by distinct face-side trims.
            // Its representative point need not be the common endpoint of
            // the two curves on this face. Test the original loop before
            // widening any vertex tolerance for a preview.
            struct Endpoint { TopoDS_Vertex vertex; int source; };
            QVector<Endpoint> endpoints;
            QHash<int,gp_Pnt> witnessedVertices;
            QVector<polar::RimVertex> coneEnds;
            bool closedTrims = true;
            QVector<const Geom_Curve*> tolerantCurves;
            for (int l = face.ref(5); l; l = get(l,15).ref(4)) {
                const auto& loop = get(l,15);
                if (loop.ref(3) != id || seen.contains(l))
                    throw std::runtime_error("X_T 面的边界环引用无效。");
                seen.insert(l);
                TopoDS_Wire wire;
                builder.MakeWire(wire);
                const int firstEdge = edges.size();
                int f = loop.ref(2);
                do {
                    const auto& fin = get(f,17);
                    if (fin.ref(1) != l || seen.contains(f) || seen.size() >= 50000 ||
                        get(fin.ref(2),17).ref(3) != f)
                        throw std::runtime_error("X_T 环路引用无效或规模超限。");
                    if (seen.size()%256 == 0 && cancel_ && cancel_())
                        throw std::runtime_error("已取消读取。");
                    seen.insert(f);
                    if (fin.ref(4)) vertices.append(vertex(fin.ref(4)));
                    if (!fin.ref(6) && fin.ref(4) && f == fin.ref(2)) {
                        isolated = true;
                        break;
                    }
                    try {
                        bool sampled = false, tolerantVertex = false;
                        Handle(Geom2d_BSplineCurve) uv;
                        Handle(Geom_Surface) otherSupport;
                        // If a lifted planar loop failed to close, let OCCT
                        // use its native 2D trims instead of refitting them.
                        auto edge = boundary(fin,carrier,face.ref(7),retry && surface.type == 50,
                                             sampled,uv,tolerantVertex,otherSupport);
                        if (!sampled) {
                            double a,b;
                            const auto& c = BRep_Tool::Curve(edge,a,b);
                            // On a cone an automatically projected section can
                            // jump at the angular seam. Retry with an unwrapped
                            // pcurve verified over the complete source range.
                            if (retry && surface.type==52 && !uv) {
                                if (auto side=sideTrim(c,carrier,a,b,1.e-6))
                                    builder.UpdateEdge(edge,side,carrier,TopLoc_Location(),1.e-6);
                            }
                            original.insert(c.get(),{a,b,uv,otherSupport,{}});
                            if (tolerantVertex) tolerantCurves.append(c.get());
                            if (fin.ref(4)) {
                                const auto record = [&](int index,const TopoDS_Vertex& end) {
                                    const double tol=get(index,18).values.at(6)*scale_;
                                    if (!(tol>match && tol<=1.) || end.IsNull()) return;
                                    const auto p=vertex(index);
                                    if (p.Distance(BRep_Tool::Pnt(end))<match)
                                        witnessedVertices.insert(index,p);
                                };
                                record(get(fin.ref(3),17).ref(4),TopExp::FirstVertex(edge,true));
                                record(fin.ref(4),TopExp::LastVertex(edge,true));
                            }
                        }
                        if ((sampled || tolerantVertex) && fin.ref(4)) {
                            endpoints.append({TopExp::FirstVertex(edge,true),get(fin.ref(3),17).ref(4)});
                            endpoints.append({TopExp::LastVertex(edge,true),fin.ref(4)});
                        }
                        if (surface.type==52 && fin.ref(4))
                            coneEnds.append({vertices.back(),get(fin.ref(4),18).values.at(6)*scale_});
                        edges.append(edge);
                        builder.Add(wire,edge);
                        approx |= sampled;
                    } catch (const Standard_OutOfMemory&) {
                        throw;
                    } catch (const Standard_Failure&) {
                        valid = false;
                    } catch (const Unsupported&) {
                        valid = false;
                    }
                    f = fin.ref(2);
                } while (f != loop.ref(2));
                if (!endpoints.isEmpty()) {
                    for (int i = firstEdge; i < edges.size(); ++i) {
                        const int next = i+1 == edges.size() ? firstEdge : i+1;
                        const auto a = TopExp::LastVertex(edges.at(i),true);
                        const auto b = TopExp::FirstVertex(edges.at(next),true);
                        if (a.IsNull() || b.IsNull() || BRep_Tool::Pnt(a).Distance(BRep_Tool::Pnt(b)) > match)
                            closedTrims = false;
                    }
                }
                if (reverse) wire.Reverse();
                if (wire.NbChildren()) wires.append(wire);
            }
            TopoDS_Face previewCap;
            if (surface.type==52 && isolated && valid && !approx && !closedTrims && wires.size()==1) {
                auto rim=polar::previewRim(edges,coneEnds);
                if (!rim.IsNull()) {
                    if (reverse) rim.Reverse();
                    previewCap=polar::conicalCap(Handle(Geom_ConicalSurface)::DownCast(carrier),rim,vertices);
                    approx = !previewCap.IsNull();
                }
            }
            usedFaceEndpoints = !endpoints.isEmpty() && valid && !approx && closedTrims
                             && !isolated && !retry && surface.type != 56;
            if (!endpoints.isEmpty() && !usedFaceEndpoints) {
                approx = true;
                for (auto curve : std::as_const(tolerantCurves)) original.remove(curve);
                for (const auto& [v, index] : std::as_const(endpoints)) {
                    const double gap = BRep_Tool::Pnt(v).Distance(vertex(index));
                    if (gap <= match || gap > 1.) continue;
                    largestGap = std::max(gap,largestGap);
                    builder.UpdateVertex(v,gap+match);
                }
            }
            check(valid && (whole || !wires.isEmpty()));
            bool reframed = false;
            BandCut cut;
            auto result = previewCap.IsNull() ? polarFace(surface,scale_,carrier,wires,vertices,isolated,approx)
                                              : previewCap;
            const bool polar = !result.IsNull();
            if (polar) {
                // A new parametrization avoids singular seams. A cap with
                // extended sections always remains a preview.
            } else if (whole) {
                result = BRepBuilderAPI_MakeFace(carrier,match).Face();
            } else if (surface.type == 56) {
                check(!isolated && wires.size() <= 2);
                result = blend(face,edges,retry);
                approx = true;
            } else if (isolated) {
                // A full conical tip has a one-vertex loop and a circular rim.
                check(surface.type == 52 && edges.size() == 1 && vertices.size() == 1);
                const auto cone = Handle(Geom_ConicalSurface)::DownCast(carrier);
                double a,b;
                const auto rim = Handle(Geom_Circle)::DownCast(BRep_Tool::Curve(edges.front(),a,b));
                check(rim && std::abs(b-a-2.*std::numbers::pi) < 1.e-8);
                const auto axis = cone->Axis();
                const double h = gp_Vec(axis.Location(),rim->Location()).Dot(gp_Vec(axis.Direction()));
                const double angle = cone->SemiAngle();
                check(cone->Apex().Distance(vertices.front()) < match &&
                      gp_Lin(axis).Distance(rim->Location()) < match &&
                      rim->Axis().Direction().IsParallel(axis.Direction(),1.e-8) &&
                      std::abs(rim->Radius() - cone->RefRadius() - h*std::tan(angle)) < match);
                result = BRepBuilderAPI_MakeFace(carrier,0.,2.*std::numbers::pi,
                    -cone->RefRadius()/std::sin(angle),h/std::cos(angle),match).Face();
            } else {
                const bool explicitSeam = retry && surface.type == 51 && wires.size() == 2;
                if (explicitSeam) {
                    // Leave any existing pcurves on their original frame.
                    carrier = Handle(Geom_Surface)::DownCast(carrier->Copy());
                    wires = {cylinderBand(Handle(Geom_CylindricalSurface)::DownCast(carrier),wires,cut)};
                    reframed = true;
                    if (!approx && edges.size() <= 512) {
                        for (const auto& edge : std::as_const(edges)) {
                            if (cancel_ && cancel_()) throw std::runtime_error("已取消读取。");
                            double a,b;
                            const auto& curve = BRep_Tool::Curve(edge,a,b);
                            if (auto uv = sideTrim(curve,carrier,a,b,1.e-6))
                                builder.UpdateEdge(edge,uv,carrier,TopLoc_Location(),1.e-6);
                        }
                    }
                }
                if (surface.type == 53 && retry) {
                    check(rcv::xt::polar::alignSphere(carrier,wires));
                    reframed = true;
                }
                if (surface.type == 68 && retry && wires.size()>1 &&
                    rcv::xt::polar::alignSpunPatch(surface,scale_,carrier,wires)) approx = true;
                ShapeFix_Face fix;
                fix.Init(carrier,match);
                fix.SetMaxTolerance(std::max(.01,largestGap*2.+match));
                fix.FixAddNaturalBoundMode() = 0;
                fix.FixSplitFaceMode() = 0;
                fix.FixIntersectingWiresMode() = 0;
                fix.FixWireTool()->FixLackingMode() = 0;
                fix.FixWireTool()->FixSelfIntersectionMode() = retry ? 1 : 0;
                if (explicitSeam) fix.FixMissingSeamMode() = 0;
                for (const auto& wire : std::as_const(wires)) fix.Add(wire);
                fix.Perform();
                result = fix.Face();
            }
            clock.enter(out.stats.validationNs);
            check(!result.IsNull() && result.NbChildren());
            if (!BRepCheck_Analyzer(result).IsValid()) {
                BRepLib::SameParameter(result,match,false);
                if (!BRepCheck_Analyzer(result).IsValid()) {
                    // Disregard an inconsistent SameParameter flag. This can
                    // enlarge OCCT tolerances, so recheck after regeneration.
                    BRepLib::SameParameter(result,match,true);
                    check(withinTolerance(result,.08) && BRepCheck_Analyzer(result).IsValid());
                    approx = true;
                }
            }
            if (!polar && !whole && !isolated && surface.type != 56) check(containsEdges(result,edges));
            if (!approx && !checkedTolerance(result)) approx = true;
            if (reverse) result.Reverse();
            clock.enter(out.stats.meshNs);
            TopLoc_Location loc;
            const auto triangulate = [&](double deflection, double angle) {
                BRepMesh_IncrementalMesh mesh(result,deflection,false,angle,false);
                const auto& tri = BRep_Tool::Triangulation(result,loc);
                return mesh.IsDone() && tri && tri->NbTriangles() > 0;
            };
            // A fine discretization can expose a gap between tolerant trims
            // in a preview. Retry the original display settings on that face
            // alone, without increasing its geometric tolerances.
            if (!triangulate(.04,.24)) {
                check(approx);
                BRepTools::Clean(result);
                check(triangulate(.08,.32));
            }
            const auto& tri = BRep_Tool::Triangulation(result,loc);
            clock.enter(out.stats.validationNs);
            // A face is eligible only if all of its source trims survived.
            if (!approx && !isolated && !whole && !polar) {
                if (!sameSupport(carrier,result)) approx = true;
                for (TopExp_Explorer it(result,TopAbs_EDGE); it.More(); it.Next()) {
                    double a,b;
                    const auto& edge = TopoDS::Edge(it.Current());
                    const auto& c = BRep_Tool::Curve(edge,a,b);
                    const auto ref = original.find(c.get());
                    if (ref == original.end()) {
                        if (!cut.generator.IsNull()) {
                            if (!cut.record(edge,result,c,a,b)) approx = true;
                        } else if (!BRep_Tool::IsClosed(edge,result) && !BRep_Tool::Degenerated(edge))
                            approx = true;
                    } else if (!ref->record(edge,result,c,a,b,reframed)) approx = true;
                }
                if (!cut.complete()) approx = true;
                for (auto& trim : original)
                    if (!trim.complete()) approx = true;
            }
            // Meshing also installs polygon-on-triangulation data. A face
            // invalidated by that operation remains visual only.
            const bool sound = BRepCheck_Analyzer(result).IsValid();
            if (!sound) approx = true;
            // Joining tolerant trims may replace a real endpoint with the
            // other side's nearby vertex. Preserve the actual source point
            // independently of the preview, never the displaced endpoint.
            if (approx && !closedTrims && !witnessedVertices.isEmpty()) {
                for (auto it=witnessedVertices.cbegin(); it!=witnessedVertices.cend(); ++it) {
                    const auto& p=it.value();
                    const double tol=get(it.key(),18).values.at(6)*scale_;
                    bool merged=false;
                    for (TopExp_Explorer v(result,TopAbs_VERTEX); v.More(); v.Next()) {
                        const auto& point=TopoDS::Vertex(v.Current());
                        const double d=p.Distance(BRep_Tool::Pnt(point));
                        if (d<match) { merged=false; break; }
                        if (d<=tol && d<=BRep_Tool::Tolerance(point)) merged=true;
                    }
                    if (merged) {
                        const auto anchor=BRepBuilderAPI_MakeVertex(p).Vertex();
                        builder.Add(compound,anchor);
                        out.original.Add(anchor);
                    }
                }
            }
            if (!approx) out.original.Add(result);
            else if (sound && (surface.type == 50 || surface.type == 51) &&
                     sameSupport(carrier,result)) out.analyticSupports.Add(result);
            if (polar && !approx) {
                for (TopExp_Explorer it(result,TopAbs_EDGE); it.More(); it.Next()) {
                    const auto& edge = TopoDS::Edge(it.Current());
                    double a,b;
                    const auto& c = BRep_Tool::Curve(edge,a,b);
                    if (!BRep_Tool::IsClosed(edge,result) && !BRep_Tool::Degenerated(edge) &&
                        c && c->IsKind(STANDARD_TYPE(Geom_Circle))) out.original.Add(edge);
                }
            }
            shown = result;
            out.triangles += tri->NbTriangles();
            ++out.surfaces;
            if (retry) ++out.stats.recovered;
            if (approx) ++out.approximate;
        } catch (const Standard_OutOfMemory&) {
            throw;
        } catch (const Standard_Failure&) {
            // OCCT rejected the face. Fall back to its boundaries below.
        } catch (const Unsupported&) {
            // A failed topology or trim check must not produce a filled face.
        }
        if (shown.IsNull()) {
            clock.enter(out.stats.validationNs);
            if (!retry && valid && (usedFaceEndpoints || surface.type == 50 || surface.type == 51 ||
                                   surface.type == 52 || surface.type == 53 ||
                                   surface.type == 56 || surface.type == 68)) return false;
            // Do not bridge gaps or invent a surface over a missing hole. Keep
            // source boundaries in place even if their carrier is unsupported.
            ++out.omitted;
            TopoDS_Compound outline;
            builder.MakeCompound(outline);
            for (const auto& edge : std::as_const(edges)) builder.Add(outline,edge);
            if (edges.isEmpty()) {
                for (const auto& p : std::as_const(vertices))
                    builder.Add(outline,BRepBuilderAPI_MakeVertex(p).Vertex());
            }
            if (!outline.NbChildren()) return true;
            shown = outline;
        }
        builder.Add(compound,shown);
        if (colors.contains(id)) out.colors.append({shown,colors.value(id)});
        // ShapeFix can copy topology, split a curve or add a seam. Accept the
        // original curve only with its original range, never generated seams.
        for (TopExp_Explorer it(shown,TopAbs_EDGE); it.More(); it.Next()) {
            double a,b;
            const auto& c = BRep_Tool::Curve(TopoDS::Edge(it.Current()),a,b);
            const auto source = original.constFind(c.get());
            if (source != original.cend() && !source->uv && source->matches(a,b) &&
                BRep_Tool::Tolerance(TopoDS::Edge(it.Current())) <= match && withinTolerance(it.Current(),match))
                out.original.Add(it.Current());
        }
        markSourceVertices(shown,vertices,out.original);
        return true;
    };
    for (int id : faces) {
        if (!addFace(id,false)) {
            ++out.stats.retries;
            addFace(id,true);
        }
    }
    if (compound.NbChildren()) out.shape = compound;
    return out;
}
}
