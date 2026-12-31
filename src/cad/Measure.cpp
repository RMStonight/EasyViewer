#include "cad/Measure.h"
#include "cad/CurveExtrema.h"
#include "cad/Construction.h"
#ifdef RCV_ENABLE_SLDPRT
#include "cad/SldprtIndex.h"
#endif

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>

#include <cmath>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace rcv {
namespace {

constexpr double parallelToleranceRad = 1e-7;
struct Invalid { QString reason; };

bool finite(double x) {
    return std::isfinite(x) && !Precision::IsInfinite(x);
}

bool finite(const gp_Pnt& p) {
    return finite(p.X()) && finite(p.Y()) && finite(p.Z());
}

bool empty(const Entity& e) {
    return e.node == -1 && e.generation == 0 && e.shape.IsNull() && e.snap == SnapKind::Original;
}

bool sameTarget(const Entity& a, const Entity& b) {
    if (a.node != b.node) return false;
#ifdef RCV_ENABLE_SLDPRT
    if (a.sldBinding || b.sldBinding) return sldprt::sameSource(a,b);
#endif
    return a.shape.IsSame(b.shape);
}

void validateOwner(const Document& doc, const Entity& e, MeasureMode mode) {
    if (e.generation != doc.generation || e.node < 0 || e.node >= doc.nodes.size())
        throw Invalid{"选择已失效，请从当前模型重新选择。"};
    const bool bounds = mode == MeasureMode::Bounds;
    if (bounds && e.shape.IsNull())
        return;
    const auto& node = doc.nodes[e.node];
    const auto& owner = node.shape;
    if (owner.IsNull() || e.shape.IsNull())
        throw Invalid{"请选择有效几何。"};
#ifdef RCV_ENABLE_SLDPRT
    if (doc.hasSldprtIndex() && !bounds) {
        if (!sldprt::owns(doc,e))
            throw Invalid{"请选择当前零件中已核验的原始几何。"};
        if (mode == MeasureMode::Minimum && e.shape.ShapeType() != TopAbs_EDGE)
            throw Invalid{"最小距离仅支持已核验的有限直边、圆边和圆弧。"};
        if (e.shape.ShapeType() == TopAbs_FACE && !matchesSupport(e.shape,faceUse(mode))) {
            const bool ball = mode == MeasureMode::Diameter &&
                BRepAdaptor_Surface(TopoDS::Face(e.shape),false).GetType() == GeomAbs_Sphere;
            if (!ball) throw Invalid{"此工具不支持所选原始曲面。"};
        }
        return;
    }
#endif
    if (doc.sourceFormat == "STEP" && doc.stepAccess(node) == StepAccess::Preview)
        throw Invalid{"此处仅供预览，不能用于精确测量或辅助构造。"};
    const auto& allowed = node.measurementGeometry;
    const auto& supports = node.analyticSupports;
    if (!doc.recovery && supports && supports->Contains(e.shape)) {
        if (e.snap != SnapKind::Original || !matchesSupport(e.shape, faceUse(mode)))
            throw Invalid{"此面的裁剪边界仅供预览，只可量测原始平面或圆柱直径。"};
    } else if (!bounds && allowed && !allowed->Contains(e.shape))
        throw Invalid{"这部分几何仅供预览，请选择可核验的原始几何。"};
    // IsSame includes the instance location, but ignores orientation.
    if (owner.IsSame(e.shape))
        return;
    for (TopExp_Explorer it(owner, e.shape.ShapeType()); it.More(); it.Next())
        if (it.Current().IsSame(e.shape))
            return;
    throw Invalid{"选取几何不属于该实例，请重新选择。"};
}

void checkLocalShape(const TopoDS_Shape& shape) {
    if (!BRepCheck_Analyzer(shape).IsValid())
        throw Invalid{"所选对象的几何或拓扑异常，请选择其他有效对象。"};
}

void validate(const Document& doc, const Entity& e, MeasureMode mode) {
    validateOwner(doc, e, mode);
    if (isGuide(e.snap)) {
        const bool usable = e.snap == SnapKind::SurfacePoint ? mode == MeasureMode::VertexDistance || pointProjection(mode)
            : isGuideLine(e.snap) ? mode == MeasureMode::PointLine : faceUse(mode)==FaceUse::Plane;
        if (!usable || !guideFrame(e)) throw Invalid{"辅助几何无效或与测量方式不符。"};
    } else if (e.snap != SnapKind::Original && (e.snap == SnapKind::Auto ||
               (mode != MeasureMode::VertexDistance && !pointProjection(mode)) ||
               e.shape.IsNull() || e.shape.ShapeType() != TopAbs_EDGE))
        throw Invalid{"由边取得的辅助点仅可用作测量点。"};
    // Check just the geometry being measured. Bounds and minimum distance
    // validate after expanding the selection or unwrapping a single solid.
    if (!doc.complete && mode != MeasureMode::Bounds && mode != MeasureMode::Minimum)
        checkLocalShape(e.shape);
}

BRepAdaptor_Curve edgeCurve(const TopoDS_Shape& shape) {
    if (shape.IsNull() || shape.ShapeType() != TopAbs_EDGE)
        throw Invalid{"请选择有限边。"};
    const auto& edge = TopoDS::Edge(shape);
    if (BRep_Tool::Degenerated(edge) || !BRep_Tool::IsGeometric(edge))
        throw Invalid{"退化边或无曲线的边不能测量。"};
    BRepAdaptor_Curve curve(edge);
    if (!finite(curve.FirstParameter()) || !finite(curve.LastParameter())
        || curve.LastParameter() <= curve.FirstParameter())
        throw Invalid{"边的参数范围无效或无界。"};
    return curve;
}

struct Segment { gp_Pnt start, end; };

std::optional<Segment> straightSegment(const TopoDS_Shape& shape) {
    const auto curve = edgeCurve(shape);
    if (curve.GetType() != GeomAbs_Line) return std::nullopt;
    // The adaptor evaluates the trimmed edge in its occurrence's world location.
    const auto start = curve.Value(curve.FirstParameter());
    const auto end = curve.Value(curve.LastParameter());
    const auto tolerance = BRep_Tool::Tolerance(TopoDS::Edge(shape));
    if (!finite(start) || !finite(end) || !finite(tolerance))
        throw Invalid{"直线边的几何或公差无效。"};
    if (start.Distance(end) <= tolerance)
        throw Invalid{"直线边长度小于模型公差。"};
    return Segment{start, end};
}

BRepAdaptor_Surface faceSurface(const TopoDS_Shape& shape) {
    if (shape.ShapeType() != TopAbs_FACE || !BRep_Tool::IsGeometric(TopoDS::Face(shape)))
        throw Invalid{"请选择带原始曲面的面。"};
    return BRepAdaptor_Surface(TopoDS::Face(shape), true);
}

struct Round {
    gp_Pnt center, rim;
    double radius;
    bool arc;
};

Round roundFeature(const TopoDS_Shape& shape, bool allowCylinder) {
    if (allowCylinder && shape.ShapeType() == TopAbs_FACE) {
        const auto surface = faceSurface(shape);
        if (surface.GetType() != GeomAbs_Cylinder)
            throw Invalid{"请选择解析圆柱面或圆边。"};
        const auto cylinder = surface.Cylinder();
        const double radius = cylinder.Radius();
        if (!finite(radius) || radius <= BRep_Tool::Tolerance(TopoDS::Face(shape)))
            throw Invalid{"圆柱半径无效或小于模型公差。"};
        // An axial midpoint is an annotation aid only. Cylinders are never
        // accepted as circles for a center-distance measurement.
        const auto rim = surface.Value(std::midpoint(surface.FirstUParameter(), surface.LastUParameter()),
                                       std::midpoint(surface.FirstVParameter(), surface.LastVParameter()));
        const gp_Vec axis(cylinder.Axis().Direction());
        const auto origin = cylinder.Location();
        return {origin.Translated(axis * gp_Vec(origin, rim).Dot(axis)), rim, radius, false};
    }
    if (shape.ShapeType() != TopAbs_EDGE && allowCylinder)
        throw Invalid{"请选择解析圆柱面或圆边。"};
    if (shape.ShapeType() != TopAbs_EDGE)
        throw Invalid{"圆心距需要两条圆边，请选择孔口圆边。"};
    const auto curve = edgeCurve(shape);
    if (curve.GetType() != GeomAbs_Circle)
        throw Invalid{"无法识别解析圆，请选择圆边或圆弧。"};
    const auto circle = curve.Circle();
    const auto first = curve.FirstParameter(), last = curve.LastParameter();
    if (!finite(circle.Radius()) || circle.Radius() <= BRep_Tool::Tolerance(TopoDS::Edge(shape)))
        throw Invalid{"圆半径无效或小于模型公差。"};
    return {circle.Location(), curve.Value(std::midpoint(first, last)), circle.Radius(),
            last - first < 2 * std::numbers::pi - Precision::PConfusion()};
}

gp_Pnt measurementPoint(const Entity& e) {
    if (e.shape.IsNull()) throw Invalid{"请选择有效几何。"};
    switch (e.snap) {
    case SnapKind::Original:
        if (e.shape.ShapeType() == TopAbs_VERTEX) return BRep_Tool::Pnt(TopoDS::Vertex(e.shape));
        throw Invalid{"请选择模型顶点或切换取点方式。"};
    case SnapKind::Midpoint:
        if (const auto p = segmentMidpoint(e.shape)) return *p;
        throw Invalid{"无法确定线段中点，请选择有效直边。"};
    case SnapKind::CircleCenter: {
        const auto p = roundFeature(e.shape, false).center;
        if (finite(p)) return p;
        throw Invalid{"无法确定圆心。"};
    }
    case SnapKind::Extremum:
        if (const auto p = curveExtremum(e.shape, e.parameter)) return *p;
        throw Invalid{"请选择有效曲边上的轴向极点。"};
    case SnapKind::SurfacePoint:
        if (const auto g = guideFrame(e)) return g->origin;
        throw Invalid{"该点不在所选曲面的有效范围内。"};
    default: break;
    }
    throw Invalid{"取点方式无效。"};
}

struct Plane {
    gp_Pnt point;
    gp_Vec normal;

    double project(const gp_Pnt& p, gp_Pnt& foot) const {
        const auto offset = gp_Vec(p, point).Dot(normal);
        foot = p.Translated(normal * offset);
        return std::abs(offset);
    }
};

Plane plane(const Entity& e) {
    if (e.snap == SnapKind::TangentPlane) {
        if (const auto g = guideFrame(e)) return {g->origin,gp_Vec(g->direction)};
        throw Invalid{"无法确定该处切平面。"};
    }
    if (e.snap != SnapKind::Original) throw Invalid{"请选择平面或辅助切平面。"};
    const auto& shape = e.shape;
    const auto surface = faceSurface(shape);
    if (surface.GetType() != GeomAbs_Plane)
        throw Invalid{"请选择解析平面。"};
    const auto pln = surface.Plane();
    gp_Vec normal(pln.Axis().Direction());
    if (shape.Orientation() == TopAbs_REVERSED)
        normal.Reverse();
    const auto u = std::midpoint(surface.FirstUParameter(), surface.LastUParameter());
    const auto v = std::midpoint(surface.FirstVParameter(), surface.LastVParameter());
    return {finite(u) && finite(v) ? surface.Value(u, v) : pln.Location(), normal};
}

GuideFrame line(const Entity& e) {
    if (isGuideLine(e.snap)) {
        if (const auto g = guideFrame(e)) return *g;
    } else if (e.snap == SnapKind::Original) {
        if (const auto segment = straightSegment(e.shape))
            return {segment->start,gp_Dir(gp_Vec(segment->start,segment->end))};
    }
    throw Invalid{"请选择直线边或辅助线。"};
}

void checkDocument(const Document& doc, MeasureMode mode) {
    if (!doc.canMeasure()) {
        if (doc.sourceUnit.trimmed().isEmpty() || doc.internalUnit != "mm")
            throw Invalid{"长度单位未确认，已停用测量。"};
        throw Invalid{"模型不完整，未能确认可测量的几何。"};
    }
    if (doc.hasSldprtIndex() && mode == MeasureMode::Bounds && !doc.complete)
        throw Invalid{"当前零件仅支持已核验的局部解析几何测量。"};
    if (!doc.hasSldprtIndex() && (mode == MeasureMode::ArcLength || mode == MeasureMode::SurfaceInfo ||
                                 mode == MeasureMode::AxisDistance))
        throw Invalid{"此工具需要已核验的 SLDPRT 原始几何。"};
    if (mode != MeasureMode::Bounds && doc.meshOnly() && !doc.hasSldprtIndex())
        throw Invalid{"网格仅支持近似外形尺寸。"};
}

void worldBounds(Measurement& m, const Document& doc, const QSet<int>& indices, bool displayOnly = false) {
    if (displayOnly && indices.isEmpty())
        throw Invalid{"当前范围没有可见零件。"};
    Bnd_Box box;
    QVector<bool> selected(doc.nodes.size(), indices.isEmpty());
    for (const auto index : indices) {
        if (index < 0 || index >= doc.nodes.size())
            throw Invalid{"选取的实例已失效。"};
        selected[index] = true;
    }
    bool whole = true;
    for (int i = 0; i < doc.nodes.size(); ++i) {
        const auto& node = doc.nodes[i];
        if (node.parent < -1 || node.parent >= i)
            throw Invalid{"装配层级无效。"};
        if (!displayOnly && node.parent >= 0 && selected[node.parent])
            selected[i] = true;
        if (!selected[i] && !node.shape.IsNull())
            whole = false;
    }
    if (!doc.complete && whole && !displayOnly)
        throw Invalid{"整模不完整，请选完整零件或切换到「显示估算」。"};
    const bool mesh = doc.meshOnly() || displayOnly;
    for (int i = 0; i < doc.nodes.size(); ++i) {
        const auto& node = doc.nodes[i];
        if (!selected[i])
            continue;
        if (!displayOnly && (node.geometryOmitted ||
                (doc.sourceFormat == "STEP" && doc.stepAccess(node) != StepAccess::Full)))
            throw Invalid{"所选范围包含缺失或未经核验的几何，无法计算精确包围盒。请改选完整零件。"};
        if (node.shape.IsNull())
            continue;
        if (!doc.complete && !displayOnly)
            checkLocalShape(node.shape);
        Bnd_Box part;
        for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
            const auto& face = TopoDS::Face(it.Current());
            if (!mesh) {
                if (!BRep_Tool::IsGeometric(face))
                    throw Invalid{"模型包含无原始曲面的面，无法获取精确外形。"};
                continue;
            }
            TopLoc_Location loc;
            const auto& tri = BRep_Tool::Triangulation(face, loc);
            if (tri.IsNull() || !tri->NbTriangles()) {
                if (displayOnly) continue;
                throw Invalid{"网格面没有有效三角形。"};
            }
            for (int n = 1; n <= tri->NbNodes(); ++n) {
                const auto p = tri->Node(n).Transformed(loc.Transformation());
                if (!finite(p))
                    throw Invalid{"网格包含无效顶点。"};
                part.Add(p);
            }
        }
        if (!mesh) {
            BRepBndLib::AddOptimal(node.shape, part, false, false);
        } else if (!displayOnly) {
            // Include free POINTS and the endpoints of LINES in a GLB,
            // without adding topology tolerances to the mesh bounds.
            for (TopExp_Explorer it(node.shape, TopAbs_VERTEX, TopAbs_FACE); it.More(); it.Next()) {
                const auto p = BRep_Tool::Pnt(TopoDS::Vertex(it.Current()));
                if (!finite(p)) throw Invalid{"网格包含无效顶点。"};
                part.Add(p);
            }
        }
        if (displayOnly && part.IsVoid()) continue;
        if (part.IsVoid() || part.IsOpen())
            throw Invalid{"选中实例为空或无界。"};
        box.Add(part);
    }
    if (box.IsVoid())
        throw Invalid{"没有可测量的几何。"};
    auto& [lo, hi] = m.bounds;
    box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    m.a = {lo[0], lo[1], lo[2]};
    m.b = {hi[0], hi[1], hi[2]};
    if (displayOnly) {
        m.category = "display_approx";
        m.note = "按可见零件的显示三角网格估算，含近似面，忽略缺面、独立轮廓和隐藏件。不能作为精确外形。";
        return;
    }
    m.category = mesh ? "mesh_approx" : "brep";
    m.note = "世界轴对齐包围盒";
    if (indices.isEmpty())
        m.note += "，包含隐藏件";
    if (mesh)
        m.note += "，网格近似";
}

TopoDS_Shape finiteShape(TopoDS_Shape shape, bool partial) {
    // Some STEP leaves wrap a single solid. Never choose one among many.
    const bool wrapped = shape.ShapeType() == TopAbs_COMPOUND || shape.ShapeType() == TopAbs_COMPSOLID;
    while (shape.ShapeType() == TopAbs_COMPOUND || shape.ShapeType() == TopAbs_COMPSOLID) {
        TopoDS_Iterator it(shape);
        if (!it.More())
            throw Invalid{"实体为空。"};
        shape = it.Value();
        it.Next();
        if (it.More())
            throw Invalid{"请选择单个实体。"};
    }
    if (wrapped && shape.ShapeType() != TopAbs_SOLID)
        throw Invalid{"所选零件不包含单个实体。请切换到有限边或面。"};
    if (shape.ShapeType() == TopAbs_EDGE) {
        edgeCurve(shape);
        if (partial)
            checkLocalShape(shape);
    } else if (shape.ShapeType() == TopAbs_FACE || shape.ShapeType() == TopAbs_SOLID) {
        TopExp_Explorer faces(shape, TopAbs_FACE);
        if (!faces.More() || !BRepCheck_Analyzer(shape, partial).IsValid())
            throw Invalid{"面或实体的几何或拓扑无效。"};
        for (; faces.More(); faces.Next())
            if (!BRep_Tool::IsGeometric(TopoDS::Face(faces.Current())))
                throw Invalid{"网格面不能计算精确最小距离。"};
        Bnd_Box box;
        BRepBndLib::AddOptimal(shape, box, false, false);
        if (box.IsVoid() || box.IsOpen())
            throw Invalid{"请选择有限面或实体。"};
    } else {
        throw Invalid{"请选择有限边、面或实体。"};
    }
    return shape;
}

void minimum(Measurement& m, const Entity& first, const Entity& second, bool partial) {
    const auto a = finiteShape(first.shape, partial), b = finiteShape(second.shape, partial);
    if ((a.ShapeType() == TopAbs_SOLID) != (b.ShapeType() == TopAbs_SOLID))
        throw Invalid{"实体间隙需要选择两个实体。"};
    if (sameTarget(first,second) || (first.node == second.node && a.IsSame(b)))
        throw Invalid{"请重新选择两个不同对象。"};
    const BRepExtrema_DistShapeShape solver(a, b);
    if (!solver.IsDone() || !solver.NbSolution() || !finite(solver.Value()) || solver.Value() < 0)
        throw Invalid{"最小距离计算未收敛。"};
    m.value = solver.Value();
    m.category = "brep";
    m.note = first.sldBinding ? "两条有限边的最小距离" :
             a.ShapeType() == TopAbs_SOLID ? "实体最小距离" : "有限边界最小距离";
    if (solver.InnerSolution() || m.value <= Precision::Confusion())
        m.note += "，公差内无正间隔，不能据此判断干涉或穿透量。";
    for (int i = 1; i <= solver.NbSolution(); ++i) {
        m.a = solver.PointOnShape1(i);
        m.b = solver.PointOnShape2(i);
        if (finite(m.a) && finite(m.b)
            && std::abs(m.a.Distance(m.b) - m.value) <= Precision::Confusion())
            return;
    }
    throw Invalid{"未得到与最小距离一致的见证点。"};
}

gp_Ax1 revolutionAxis(const Entity& e) {
    const auto surface = faceSurface(e.shape);
    switch (surface.GetType()) {
    case GeomAbs_Cylinder: return surface.Cylinder().Axis();
    case GeomAbs_Cone: return surface.Cone().Axis();
    case GeomAbs_Torus: return surface.Torus().Axis();
    default: throw Invalid{"请选择具有唯一回转轴的圆柱面、圆锥面或圆环面。"};
    }
}

void axisDistance(Measurement& m, const Entity& first, const Entity& second) {
    const auto a = revolutionAxis(first), b = revolutionAxis(second);
    const gp_Vec u(a.Direction()), v(b.Direction()), w(a.Location(),b.Location());
    const gp_Vec n = u.Crossed(v);
    const double sinAngle = n.Magnitude();
    if (sinAngle <= Precision::Angular()) {
        m.a = a.Location();
        m.b = b.Location().Translated(v * -w.Dot(v));
        m.value = w.Crossed(v).Magnitude();
    } else {
        // Outside OCCT's parallel tolerance, never silently round to parallel.
        // The two-axis system has determinant sin²(theta). Below machine
        // epsilon its intersection can jump far beyond the part.
        if (n.SquareMagnitude() <= std::numeric_limits<double>::epsilon())
            throw Invalid{"两条轴线接近平行，无法稳定确定公垂线。请选择其他曲面。"};
        // Solve the common perpendicular of skew axes, then check the
        // witnesses independently against both directions and the distance.
        const double t = w.Crossed(v).Dot(n) / n.SquareMagnitude();
        const double s = w.Crossed(u).Dot(n) / n.SquareMagnitude();
        m.a = a.Location().Translated(u*t);
        m.b = b.Location().Translated(v*s);
        m.value = std::abs(w.Dot(n)) / sinAngle;
    }
    const gp_Vec segment(m.a,m.b);
    if (std::abs(segment.Magnitude()-m.value) > Precision::Confusion() ||
        std::abs(segment.Dot(u)) > Precision::Confusion() || std::abs(segment.Dot(v)) > Precision::Confusion())
        throw Invalid{"无法稳定确定轴线公垂线，请检查所选曲面。"};
    m.note = "无限延伸轴线的最短距离";
}

void surfaceInfo(Measurement& m, const Entity& e) {
    const auto surface = faceSurface(e.shape);
    switch (surface.GetType()) {
    case GeomAbs_Cone: {
        const auto cone = surface.Cone();
        m.value = m.semiAngle = std::abs(cone.SemiAngle()) * 180. / std::numbers::pi;
        m.a = cone.Apex();
        m.b = surface.Value(0.,std::midpoint(surface.FirstVParameter(),surface.LastVParameter()));
        m.note = "圆锥半角（母线与轴线的夹角）";
        return;
    }
    case GeomAbs_Torus: {
        const auto torus = surface.Torus();
        m.majorRadius = torus.MajorRadius();
        m.value = m.radius = torus.MinorRadius();
        m.a = torus.Location().Translated(gp_Vec(torus.XAxis().Direction())*m.majorRadius);
        m.b = surface.Value(0.,0.);
        m.note = "圆环面小半径";
        return;
    }
    case GeomAbs_Sphere: {
        const auto ball = surface.Sphere();
        m.value = m.radius = ball.Radius();
        m.a = ball.Location();
        m.b = surface.Value(0.,0.);
        m.note = "球面半径";
        return;
    }
    case GeomAbs_Cylinder: {
        const auto section = roundFeature(e.shape,true);
        m.value = m.radius = section.radius;
        m.a = section.center;
        m.b = section.rim;
        m.note = "圆柱半径";
        return;
    }
    default: throw Invalid{"请选择圆柱面、圆锥面、球面或圆环面。"};
    }
}

void computeAnalytic(Measurement& m, const Entity& first, const Entity& second) {
    const auto& a = first.shape;
    m.category = "analytic";
    switch (m.mode) {
    case MeasureMode::SurfaceInfo:
        return surfaceInfo(m,first);
    case MeasureMode::AxisDistance:
        return axisDistance(m,first,second);
    case MeasureMode::ArcLength: {
        const auto curve = edgeCurve(a);
        if (curve.GetType() != GeomAbs_Circle) throw Invalid{"弧长需要原始圆边或圆弧。"};
        const auto arc = roundFeature(a,false);
        const auto start = curve.FirstParameter(), end = curve.LastParameter();
        if (end-start > 2.*std::numbers::pi + Precision::PConfusion())
            throw Invalid{"圆弧参数超出一周。"};
        m.a = curve.Value(start);
        m.b = arc.arc ? curve.Value(end) : arc.rim;
        m.radius = arc.radius;
        m.value = (end-start)*m.radius;
        m.sweep = (end-start)*180./std::numbers::pi;
        m.note = arc.arc ? "圆弧长度" : "整圆周长";
        return;
    }
    case MeasureMode::VertexDistance:
        m.a = measurementPoint(first);
        m.b = measurementPoint(second);
        m.note = first.snap != SnapKind::Original || second.snap != SnapKind::Original
            ? "两点空间距离" : "顶点空间距离";
        break;
    case MeasureMode::EdgeLength: {
        const auto segment = straightSegment(a);
        if (!segment)
            throw Invalid{"请选择有限直线边，不能测量曲线弧长。"};
        m.a = segment->start;
        m.b = segment->end;
        m.note = "有限直边长度";
        break;
    }
    case MeasureMode::Diameter: {
        if (first.sldBinding && a.ShapeType()==TopAbs_FACE && faceSurface(a).GetType()==GeomAbs_Sphere) {
            surfaceInfo(m,first);
            m.a = m.b.Mirrored(m.a);
            m.value = m.diameterA = 2.*m.radius;
            m.note = "球面所在球的直径";
            return;
        }
        const auto feature = roundFeature(a, true);
        m.a = feature.rim.Mirrored(feature.center);
        m.b = feature.rim;
        m.radius = feature.radius;
        m.value = m.diameterA = 2 * m.radius;
        m.note = a.ShapeType() == TopAbs_FACE ? "圆柱直径" : feature.arc ? "圆弧所在圆直径" : "圆直径";
        return;
    }
    case MeasureMode::CenterDistance: {
        const auto x = roundFeature(a, false), y = roundFeature(second.shape, false);
        m.a = x.center;
        m.b = y.center;
        m.diameterA = 2 * x.radius;
        m.diameterB = 2 * y.radius;
        m.note = x.arc || y.arc ? "所在圆的空间圆心距" : "空间圆心距";
        break;
    }
    case MeasureMode::PointPlane:
    case MeasureMode::PointLine: {
        if (first.isPoint() == second.isPoint()) throw Invalid{"请选择一个点和一个目标。"};
        const auto& target = first.isPoint() ? second : first;
        auto& foot = first.isPoint() ? m.b : m.a;
        auto& point = first.isPoint() ? m.a : m.b;
        point = measurementPoint(first.isPoint() ? first : second);
        if (m.mode == MeasureMode::PointPlane) {
            m.value = plane(target).project(point,foot);
            m.note = target.snap == SnapKind::TangentPlane ? "点至无限延伸切平面的垂距" : "点至无限延伸平面的垂距";
        } else {
            const auto axis = line(target);
            const gp_Vec d(axis.direction);
            foot = axis.origin.Translated(d * gp_Vec(axis.origin,point).Dot(d));
            m.value = point.Distance(foot);
            m.note = "点至无限延伸直线的垂距";
        }
        return;
    }
    case MeasureMode::PlaneDistance:
    case MeasureMode::PlaneAngle: {
        const auto x = plane(first), y = plane(second);
        const auto angle = std::atan2(x.normal.Crossed(y.normal).Magnitude(),
                                      std::abs(x.normal.Dot(y.normal)));
        m.a = x.point;
        if (m.mode == MeasureMode::PlaneAngle) {
            m.b = y.point;
            m.value = angle * 180. / std::numbers::pi;
            m.note = "平面小夹角（0°–90°）";
            return;
        }
        if (angle > parallelToleranceRad)
            throw Invalid{"两平面不平行，请改用平面夹角或最小距离。"};
        // Choose the same reference point after A/B swap, even for planes
        // whose normals differ slightly within the parallel tolerance.
        const auto xyz = [](const gp_Pnt& p) { return std::array{p.X(), p.Y(), p.Z()}; };
        if (xyz(x.point) < xyz(y.point)) {
            m.value = y.project(x.point, m.b);
        } else {
            m.b = y.point;
            m.value = x.project(y.point, m.a);
        }
        m.note = "无限延伸平面的垂直间距";
        return;
    }
    default:
        throw Invalid{"不支持该测量模式。"};
    }
    m.value = m.a.Distance(m.b);
}

template<class Evaluate>
Measurement checked(const Document& doc, MeasureMode mode, Evaluate evaluate) {
    Measurement result;
    result.mode = mode;
    result.generation = doc.generation;
    try {
        checkDocument(doc, mode);
        evaluate(result);
        if (!finite(result.a) || !finite(result.b) || (mode != MeasureMode::Bounds && !finite(result.value)))
            throw Invalid{"几何计算得到无效结果。"};
        const gp_Vec delta(result.a, result.b);
        result.delta = {delta.X(), delta.Y(), delta.Z()};
        if (!doc.complete)
            result.note.prepend("局部测量（模型不完整） · ");
        return result;
    } catch (const Invalid& e) {
        result = {};
        result.error = e.reason;
    } catch (const Standard_Failure&) {
        result = {};
        result.error = "几何计算失败，请检查原始几何。";
    } catch (const std::exception&) {
        result = {};
        result.error = "测量失败，请重新选择。";
    }
    result.mode = mode;
    result.generation = doc.generation;
    return result;
}

} // namespace

bool matchesSupport(const TopoDS_Shape& face, FaceUse use) {
    if (use == FaceUse::Bounded || face.IsNull() || face.ShapeType() != TopAbs_FACE) return false;
    try {
        const auto type = BRepAdaptor_Surface(TopoDS::Face(face), false).GetType();
        if (use == FaceUse::SurfaceInfo && type == GeomAbs_Sphere) return true;
        if (use == FaceUse::SurfaceInfo || use == FaceUse::Axis)
            return type == GeomAbs_Cylinder || type == GeomAbs_Cone || type == GeomAbs_Torus;
        return (use == FaceUse::Plane && type == GeomAbs_Plane) ||
               (use == FaceUse::Cylinder && type == GeomAbs_Cylinder);
    } catch (const Standard_Failure&) {
        return false;
    }
}

std::optional<gp_Pnt> snappedPoint(const Entity& entity) {
    try {
        return measurementPoint(entity);
    } catch (const Invalid&) {
        return std::nullopt;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

std::optional<double> circleRadius(const TopoDS_Shape& edge) try {
    if (!edge.IsNull()) return roundFeature(edge,false).radius;
    return {};
} catch (const Invalid&) {
    return {};
} catch (const Standard_Failure&) {
    return {};
}

QString validateGuide(const Document& doc, const Entity& e) {
    if (!isGuide(e.snap)) return "请选择辅助几何类型。";
    const auto mode = isGuideLine(e.snap) ? MeasureMode::PointLine :
        e.isPoint() ? MeasureMode::VertexDistance : MeasureMode::PointPlane;
    try {
        checkDocument(doc,mode);
        validate(doc,e,mode);
        return {};
    } catch (const Invalid& invalid) {
        return invalid.reason;
    } catch (const Standard_Failure&) {
        return "无法验证辅助几何。";
    }
}

std::optional<gp_Pnt> segmentMidpoint(const TopoDS_Shape& edge) {
    try {
        const auto segment = straightSegment(edge);
        if (!segment) return std::nullopt;
        const auto& [a, b] = *segment;
        return gp_Pnt(std::midpoint(a.X(), b.X()), std::midpoint(a.Y(), b.Y()),
                      std::midpoint(a.Z(), b.Z()));
    } catch (const Invalid&) {
        return std::nullopt;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

bool Measurement::swapInputs() {
    if (!ok() || singleInput(mode) || mode == MeasureMode::Bounds)
        return false;
    std::swap(a, b);
    std::swap(diameterA, diameterB);
    for (auto& component : delta) component = -component;
    return true;
}

QString validateInput(const Document& doc, MeasureMode mode, const Entity& e, bool second) {
    try {
        checkDocument(doc, mode);
        validate(doc, e, mode);
        switch (mode) {
        case MeasureMode::Bounds:
            if (!doc.complete)
                return measureBounds(doc, {e.node}).error;
            break;
        case MeasureMode::EdgeLength:
        case MeasureMode::Diameter:
        case MeasureMode::ArcLength:
        case MeasureMode::SurfaceInfo:
            if (second)
                return "该测量只需要一个对象。";
            return measure(doc, mode, e).error;
        case MeasureMode::CenterDistance:
            roundFeature(e.shape, false);
            break;
        case MeasureMode::AxisDistance:
            revolutionAxis(e);
            break;
        case MeasureMode::PointPlane:
        case MeasureMode::PointLine:
            if (!second) measurementPoint(e);
            else if (mode == MeasureMode::PointPlane) plane(e);
            else line(e);
            break;
        case MeasureMode::VertexDistance:
            measurementPoint(e);
            break;
        case MeasureMode::PlaneAngle:
        case MeasureMode::PlaneDistance:
            plane(e);
            break;
        case MeasureMode::Minimum:
            finiteShape(e.shape, !doc.complete);
            break;
        }
        return {};
    } catch (const Invalid& e) {
        return e.reason;
    } catch (const Standard_Failure&) {
        return "无法识别此几何，请重新选择。";
    } catch (const std::exception&) {
        return "无法验证选择，请重试。";
    }
}

Measurement measureBounds(const Document& doc, const QSet<int>& leafIndices) {
    return checked(doc, MeasureMode::Bounds, [&](Measurement& m) { worldBounds(m, doc, leafIndices); });
}

Measurement estimateDisplayBounds(const Document& doc, const QSet<int>& visibleLeaves) {
    return checked(doc, MeasureMode::Bounds, [&](Measurement& m) { worldBounds(m, doc, visibleLeaves, true); });
}

Measurement measure(const Document& doc, MeasureMode mode, const Entity& first, const Entity& second) {
    return checked(doc, mode, [&](Measurement& result) {
        const bool bounds = mode == MeasureMode::Bounds;
        const bool unary = singleInput(mode);
        if (!bounds || !empty(first))
            validate(doc, first, mode);
        if (!empty(second)) {
            if (unary || empty(first))
                throw Invalid{"选择对象数目与测量模式不符。"};
            validate(doc, second, mode);
        } else if (!unary && !bounds) {
            throw Invalid{"请选择第二个对象。"};
        }
        if (bounds) {
            QSet<int> selected;
            if (!empty(first))
                selected.insert(first.node);
            if (!empty(second))
                selected.insert(second.node);
            worldBounds(result, doc, selected);
        } else if (mode == MeasureMode::Minimum) {
            minimum(result, first, second, !doc.complete);
        } else {
            if (!unary && sameTarget(first,second) && !pointProjection(mode)) {
                // The center and the two opposite extrema of one rim are
                // distinct inputs. Treat periodic copies of one point as one.
                const bool distinctPlanes = first.snap==SnapKind::TangentPlane && second.snap==SnapKind::TangentPlane &&
                    plane(first).point.Distance(plane(second).point)>Precision::Confusion();
                if (!distinctPlanes && (mode != MeasureMode::VertexDistance ||
                    measurementPoint(first).Distance(measurementPoint(second)) <= Precision::Confusion()))
                    throw Invalid{"重复选择，请重新选择另一个对象。"};
            }
            computeAnalytic(result, first, second);
            if (first.snap == SnapKind::CircleCenter) result.diameterA = 2.*roundFeature(first.shape,false).radius;
            if (second.snap == SnapKind::CircleCenter) result.diameterB = 2.*roundFeature(second.shape,false).radius;
            if (isGuide(first.snap) || isGuide(second.snap)) result.note += " · 辅助几何";
            const auto supportOnly = [&](const Entity& e) {
                if (!e.valid()) return false;
                const auto& supports = doc.nodes[e.node].analyticSupports;
                return supports && supports->Contains(e.shape);
            };
            if (supportOnly(first) || supportOnly(second))
                result.note += " · 原始解析曲面，边界仅预览";
        }
    });
}

} // namespace rcv
