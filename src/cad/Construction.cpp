#include "cad/Construction.h"
#include "cad/CurveExtrema.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRep_Tool.hxx>
#include <GeomAPI_ProjectPointOnCurve.hxx>
#include <IntCurvesFace_Intersector.hxx>
#include <Precision.hxx>
#include <TopoDS.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Sphere.hxx>
#include <cmath>
#include <numbers>

namespace rcv {
namespace {
bool finite(double x) { return std::isfinite(x) && !Precision::IsInfinite(x); }
bool finite(const gp_Pnt& p) { return finite(p.X()) && finite(p.Y()) && finite(p.Z()); }

bool inside(const BRepAdaptor_Surface& s, double u, double v) {
    const auto eps = Precision::PConfusion();
    if (!finite(u) || !finite(v) || u < s.FirstUParameter()-eps || u > s.LastUParameter()+eps ||
        v < s.FirstVParameter()-eps || v > s.LastVParameter()+eps) return false;
    const BRepClass_FaceClassifier check(s.Face(), gp_Pnt2d(u,v), eps, true);
    return check.State() == TopAbs_IN || check.State() == TopAbs_ON;
}

// A cylinder has a family of contacts for each radial extremum. Preserve
// the axial coordinate the user pointed to. Never extrapolate a trimmed face.
void alignRound(Entity& e, const BRepAdaptor_Surface& s, const gp_Pnt& hit, double tolerance) {
    if (tolerance <= 0. || e.snap == SnapKind::AxisLine) return;
    const bool sphere = s.GetType() == GeomAbs_Sphere;
    if (!sphere && s.GetType() != GeomAbs_Cylinder) return;
    const auto frame = sphere ? s.Sphere().Position() : s.Cylinder().Position();
    double best = tolerance;
    const auto originalV = e.v;
    constexpr double turn = 2.*std::numbers::pi;
    for (int i=1; i<=3; ++i) {
        const auto x = frame.XDirection().Coord(i), y = frame.YDirection().Coord(i);
        const double radial = std::hypot(x,y);
        if (!sphere && radial < Precision::Angular()) continue;
        for (int sign : {-1,1}) {
            const double root = std::atan2(sign*y,sign*x);
            const double u = radial<Precision::Angular() ? e.parameter :
                root + turn*std::ceil((s.FirstUParameter()-root-Precision::PConfusion())/turn);
            const double v = sphere ? std::atan2(sign*frame.Direction().Coord(i),radial) : originalV;
            const auto p = s.Value(u,v);
            const double distance = hit.Distance(p);
            // A tiny feature must not jump to the far side.
            if (distance > best || distance > .35 * (sphere ? s.Sphere().Radius() : s.Cylinder().Radius())
                || !inside(s,u,v)) continue;
            best = distance;
            e.parameter = u;
            e.v = v;
            e.aligned = true;
        }
    }
}
} // namespace

std::optional<GuideFrame> guideFrame(const Entity& e) try {
    if (!isGuide(e.snap) || e.shape.IsNull() || !finite(e.parameter)) return {};
    GuideFrame frame;
    if (e.snap == SnapKind::TangentLine) {
        if (e.shape.ShapeType()!=TopAbs_EDGE) return {};
        const auto& edge = TopoDS::Edge(e.shape);
        if (!BRep_Tool::IsGeometric(edge) || BRep_Tool::Degenerated(edge)) return {};
        const BRepAdaptor_Curve curve(edge);
        if (!curve.Is3DCurve() || curve.GetType()==GeomAbs_Line || e.parameter < curve.FirstParameter() ||
            e.parameter > curve.LastParameter() || curve.Continuity() < GeomAbs_C1) return {};
        gp_Vec tangent;
        curve.D1(e.parameter, frame.origin, tangent);
        if (!(tangent.Magnitude() > gp::Resolution())) return {};
        frame.direction = gp_Dir(tangent);
    } else {
        if (e.shape.ShapeType()!=TopAbs_FACE || !BRep_Tool::IsGeometric(TopoDS::Face(e.shape))) return {};
        const BRepAdaptor_Surface s(TopoDS::Face(e.shape),true);
        if (!inside(s,e.parameter,e.v)) return {};
        frame.origin = s.Value(e.parameter,e.v);
        if (e.snap == SnapKind::AxisLine) {
            if (s.GetType()!=GeomAbs_Cylinder && s.GetType()!=GeomAbs_Cone) return {};
            const auto axis = s.GetType()==GeomAbs_Cylinder ? s.Cylinder().Axis() : s.Cone().Axis();
            frame.direction = axis.Direction();
            const gp_Vec dir(frame.direction);
            frame.origin = axis.Location().Translated(dir * gp_Vec(axis.Location(),frame.origin).Dot(dir));
        } else if (e.snap != SnapKind::SurfacePoint && s.GetType()==GeomAbs_Sphere) {
            // A sphere has a normal at its poles even though dS/du vanishes.
            frame.direction = gp_Dir(gp_Vec(s.Sphere().Location(),frame.origin));
            if (e.shape.Orientation()==TopAbs_REVERSED) frame.direction.Reverse();
        } else if (e.snap != SnapKind::SurfacePoint) {
            if (s.UContinuity() < GeomAbs_C1 || s.VContinuity() < GeomAbs_C1) return {};
            gp_Vec du, dv;
            s.D1(e.parameter,e.v,frame.origin,du,dv);
            if (!(du.Magnitude() > Precision::Confusion() && dv.Magnitude() > Precision::Confusion())) return {};
            const auto normal = du.Normalized().Crossed(dv.Normalized());
            if (!(normal.Magnitude() > Precision::Angular())) return {};
            frame.direction = gp_Dir(normal);
            if (e.shape.Orientation()==TopAbs_REVERSED) frame.direction.Reverse();
        }
    }
    if (!finite(frame.origin) || !finite(frame.direction.X()) || !finite(frame.direction.Y()) ||
        !finite(frame.direction.Z())) return {};
    return frame;
} catch (const Standard_Failure&) {
    return {};
}

std::optional<Entity> locateGuide(Entity e, SnapKind kind, const gp_Lin& ray,
                                   const gp_Pnt& edgeHit, double snapDistance) try {
    if (!isGuide(kind) || e.shape.IsNull()) return {};
    e.snap = kind;
    e.aligned = false;
    if (kind == SnapKind::TangentLine) {
        if (e.shape.ShapeType()!=TopAbs_EDGE || !finite(edgeHit)) return {};
        const auto& edge = TopoDS::Edge(e.shape);
        double lo, hi;
        const auto curve = BRep_Tool::Curve(edge,lo,hi);
        if (!curve || !finite(lo) || !finite(hi) || hi<=lo) return {};
        GeomAPI_ProjectPointOnCurve project(edgeHit,curve,lo,hi);
        if (!project.NbPoints()) return {};
        e.parameter = project.LowerDistanceParameter();
        const auto p = curve->Value(e.parameter);
        double best = snapDistance;
        for (const auto& extreme : curveExtrema(edge)) {
            const double d = p.Distance(extreme.point);
            if (d <= best) {
                best = d;
                e.parameter = extreme.parameter;
                e.aligned = true;
            }
        }
    } else {
        if (e.shape.ShapeType()!=TopAbs_FACE) return {};
        const auto& face = TopoDS::Face(e.shape);
        if (!BRep_Tool::IsGeometric(face)) return {};
        IntCurvesFace_Intersector intersection(face,Precision::Confusion());
        intersection.Perform(ray,-RealLast(),RealLast());
        if (!intersection.IsDone() || !intersection.NbPnt()) return {};
        int front = 1;
        for (int i=2; i<=intersection.NbPnt(); ++i)
            if (intersection.WParameter(i)<intersection.WParameter(front)) front = i;
        e.parameter = intersection.UParameter(front);
        e.v = intersection.VParameter(front);
        alignRound(e,BRepAdaptor_Surface(face,true),intersection.Pnt(front),snapDistance);
    }
    if (!guideFrame(e)) return {};
    return e;
} catch (const Standard_Failure&) {
    return {};
}
} // namespace rcv
