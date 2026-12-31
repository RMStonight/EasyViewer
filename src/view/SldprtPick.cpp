#include "view/SldprtPick.h"
#include "cad/CurveExtrema.h"
#include "cad/SldprtIndex.h"
#include "view/PickIndex.h"
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <math_TrigonometricFunctionRoots.hxx>
#include <QHash>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <tuple>

namespace rcv::sldprt {
namespace {
using Point = gp_XYZ;
double distance2(const Point& p) { return p.X()*p.X() + p.Y()*p.Y(); }
double dot2(const Point& a, const Point& b) { return a.X()*b.X() + a.Y()*b.Y(); }
double cross2(const Point& a, const Point& b) { return a.X()*b.Y() - a.Y()*b.X(); }

struct Target {
    int node = -1, face = -1;
    bool operator==(const Target&) const = default;
};
struct Triangle {
    Point a, b, c;
    Target target;

    // Barycentrics in the view plane intersect the whole line, including
    // negative depths relative to the camera's projection plane.
    void intersect(const Point& p, double& nearest, Target& hit) const {
        const Point ab = b-a, ac = c-a, ap = p-a;
        const double area = cross2(ab,ac);
        if (area == 0.) return;
        const double u = cross2(ap,ac) / area, v = cross2(ab,ap) / area;
        if (u < -1.e-10 || v < -1.e-10 || u + v > 1. + 1.e-10) return;
        const double depth = a.Z() + u * ab.Z() + v * ac.Z();
        if (depth < nearest) {
            nearest = depth;
            hit = target;
        }
    }
};

Handle(Poly_Triangulation) displayMesh(const TopoDS_Shape& shape) {
    if (shape.IsNull() || shape.ShapeType() != TopAbs_FACE) return {};
    TopLoc_Location location;
    auto mesh = BRep_Tool::Triangulation(TopoDS::Face(shape), location);
    if (!location.IsIdentity()) return {}; // saved meshes are in part space
    return mesh;
}

bool acceptsSurface(Kind kind, FaceUse use) {
    const bool axis = kind == Kind::Cylinder || kind == Kind::Cone || kind == Kind::Torus;
    switch (use) {
    case FaceUse::Plane: return kind == Kind::Plane;
    case FaceUse::Cylinder: return kind == Kind::Cylinder || kind == Kind::Sphere;
    case FaceUse::SurfaceInfo: return axis || kind == Kind::Sphere;
    case FaceUse::Axis: return axis;
    default: return false;
    }
}

// Minimize distance on the projected, trimmed ellipse. Opposite points may
// coincide in an edge-on projection, so examine every stationary point.
// The rim is the visibility witness, never the (possibly occluded) centre.
template<class Visit>
void visitRim(const Feature& f, const Point& centre, const Point& x, const Point& y, Visit visit) {
    const auto at = [&](double t) { return centre + x * std::cos(t) + y * std::sin(t); };
    visit(at(f.first));
    visit(at(f.last));
    // dot2(at(t), at'(t)) = 0. Solve one period, then lift parameters
    // into the source interval, which can cross the periodic seam.
    constexpr double turn = 2.*std::numbers::pi;
    const double xy = dot2(x,y), b = (distance2(y)-distance2(x))*.5;
    const double c = dot2(centre,y), d = -dot2(centre,x);
    const double scale = std::max({std::abs(xy),std::abs(b),std::abs(c),std::abs(d)});
    if (!(scale > 0.)) return;
    math_TrigonometricFunctionRoots roots(2.*xy/scale,b/scale,c/scale,d/scale,-xy/scale,0.,turn);
    if (!roots.IsDone() || roots.InfiniteRoots()) return;
    for (int i=1; i<=roots.NbSolutions(); ++i) {
        const double angle = roots.Value(i);
        const double t = angle + turn * std::ceil((f.first-angle)/turn);
        if (t >= f.first && t <= f.last) visit(at(t));
    }
}
} // namespace

Entity pickFeature(const Document& doc, const PickIndex& boxes, const gp_Lin& ray, double tolerance,
                   TopAbs_ShapeEnum type, SnapKind snap, FaceUse use,
                   const std::function<bool(int)>& visible, int* candidates) {
    if (!doc.hasSldprtIndex() || !std::isfinite(tolerance) || tolerance <= 0.) return {};
    const auto& nodes = doc.sldprt->index->nodes;
    if (nodes.size() != doc.nodes.size()) return {};
    const bool diameter = type == TopAbs_SHAPE && use == FaceUse::Cylinder;
    const bool surface = type == TopAbs_FACE;
    const double margin = surface ? 0. : tolerance;
    const gp_Ax2 frame(ray.Location(), ray.Direction());
    const auto rotate = [&](const Point& p) {
        return Point(p.Dot(frame.XDirection().XYZ()),p.Dot(frame.YDirection().XYZ()),p.Dot(ray.Direction().XYZ()));
    };
    const auto project = [&](const gp_Pnt& p) { return rotate(p.XYZ() - ray.Location().XYZ()); };
    // Reuse this tiny projected neighbourhood for the extra visibility ray at
    // each snap. Unmapped triangles still hide features of other surfaces.
    QVarLengthArray<Triangle,64> nearby;
    QVarLengthArray<Target,16> targets;
    Target front;
    double depth = RealLast();
    boxes.query(doc,ray,margin,visible,[&](int node, const Bnd_Box&) {
        if (candidates) ++*candidates;
        const auto mesh = displayMesh(doc.nodes[node].shape);
        if (!mesh) return;
        const auto& faces = nodes[node];
        auto face = faces.cbegin();
        for (int i=0; i<mesh->NbTriangles(); ++i) {
            int a,b,c;
            mesh->Triangle(i+1).Get(a,b,c);
            Triangle t{project(mesh->Node(a)),project(mesh->Node(b)),project(mesh->Node(c)),{node,-1}};
            if (std::min({t.a.X(),t.b.X(),t.c.X()}) > margin ||
                std::max({t.a.X(),t.b.X(),t.c.X()}) < -margin ||
                std::min({t.a.Y(),t.b.Y(),t.c.Y()}) > margin ||
                std::max({t.a.Y(),t.b.Y(),t.c.Y()}) < -margin) continue;
            if (face != faces.cend() && face->end <= i)
                face = std::upper_bound(face,faces.cend(),i,[](int n,const Face& f){ return n < f.end; });
            if (face != faces.cend() && face->begin <= i) {
                t.target.face = int(face - faces.cbegin());
                if (!surface && !face->features.isEmpty() && (targets.isEmpty() || targets.back() != t.target))
                    targets.append(t.target);
            }
            t.intersect({}, depth, front);
            if (!surface) nearby.append(t);
        }
    });

    if ((surface || diameter) && front.face >= 0) {
        const auto& features = nodes[front.node][front.face].features;
        for (int i=0; i<features.size(); ++i)
            if (acceptsSurface(features[i].kind,use))
                return entity(doc,front.node,front.face,i,SnapKind::Original);
    }
    if (surface) return {};
    const bool point = type == TopAbs_VERTEX;
    const bool vertex = point && (snap == SnapKind::Original || snap == SnapKind::Auto);
    const bool middle = vertex || (point && snap == SnapKind::Midpoint);
    const bool extrema = point && snap == SnapKind::Extremum;
    const bool finiteEdge = type == TopAbs_EDGE && use == FaceUse::FiniteEdge;
    const bool line = finiteEdge || (type == TopAbs_EDGE && use == FaceUse::Bounded);
    const bool circle = finiteEdge || diameter || (type == TopAbs_EDGE && use == FaceUse::Cylinder) ||
                        (point && (snap == SnapKind::Auto || snap == SnapKind::CircleCenter));
    Target winner;
    int feature = -1;
    SnapKind kind = SnapKind::Original;
    double parameter = 0.;
    auto best = std::tuple{2,RealLast(),RealLast()};
    for (const auto target : targets) {
        const auto& features = nodes[target.node][target.face].features;
        for (int i=0; i<features.size(); ++i) {
            const auto& f = features[i];
            const auto consider = [&](const Point& p, SnapKind k, double curveParameter = 0.) {
                const auto d2 = distance2(p);
                const auto score = std::tuple{int(k == SnapKind::CircleCenter),d2,p.Z()};
                if (d2 > tolerance*tolerance || score >= best) return;
                // Near a silhouette the cursor can miss the actual rim. Never
                // allow a feature behind the face covering the cursor to win.
                if (target != front && p.Z() > depth + Precision::Confusion()) return;
                double nearest = RealLast();
                Target hit;
                for (const auto& t : nearby) t.intersect(p,nearest,hit);
                // Only the target's own display mesh can require allowance for
                // float quantization. An unrelated occluder gets no such gap.
                double epsilon = Precision::Confusion();
                if (hit == target)
                    epsilon += std::numeric_limits<float>::epsilon() * (f.a.XYZ().Modulus() + f.radius);
                if (nearest < p.Z() - epsilon) return;
                winner = target;
                feature = i;
                best = score;
                kind = k;
                parameter = curveParameter;
            };
            if (vertex && f.kind == Kind::Vertex) consider(project(f.a),SnapKind::Original);
            if ((line || middle) && f.kind == Kind::Line) {
                const Point a = project(f.a), ab = project(f.b)-a;
                if (middle) consider(a + ab*.5,SnapKind::Midpoint);
                else if (distance2(ab) > 0.)
                    consider(a + ab * std::clamp(-dot2(a,ab)/distance2(ab),0.,1.),SnapKind::Original);
            }
            if ((circle || extrema) && f.kind == Kind::Circle) {
                const auto centre = project(f.a);
                if (std::sqrt(distance2(centre)) > f.radius + tolerance) continue;
                bool nearRim = false;
                visitRim(f,centre,rotate(f.x.XYZ())*f.radius,rotate(f.axis.XYZ().Crossed(f.x.XYZ()))*f.radius,
                    [&](const Point& p) {
                        if (circle) consider(p,point ? SnapKind::CircleCenter : SnapKind::Original);
                        else if (distance2(p) <= tolerance*tolerance) nearRim = true;
                    });
                // Build only nearby source edges. Extrema are in world XYZ,
                // independent of the view used to narrow the search.
                if (extrema && nearRim) {
                    const auto edge = entity(doc,target.node,target.face,i,SnapKind::Original);
                    for (const auto& hit : curveExtrema(edge.shape))
                        consider(project(hit.point),SnapKind::Extremum,hit.parameter);
                }
            }
        }
    }
    if (feature < 0) return {};
    return entity(doc,winner.node,winner.face,feature,kind,parameter);
}

bool sameHover(const Entity& a, const Entity& b) {
    if (!a.valid() || !b.valid()) return a.valid() == b.valid();
    return a.snap == b.snap && a.parameter == b.parameter && sameSource(a,b);
}

TopoDS_Shape highlightShape(const Document& doc, const Entity& e) {
    if (!owns(doc,e)) return {};
    if (e.shape.ShapeType() != TopAbs_FACE) return e.shape;
    const auto& range = doc.sldprt->index->nodes[e.node][e.sldFace];
    const auto src = displayMesh(doc.nodes[e.node].shape);
    if (!src || range.begin < 0 || range.end > src->NbTriangles() || range.end <= range.begin) return {};
    QHash<int,int> nodes;
    for (int i=range.begin+1; i<=range.end; ++i)
        for (int j=1; j<=3; ++j) {
            const int key = src->Triangle(i).Value(j);
            if (!nodes.contains(key)) nodes.insert(key,int(nodes.size())+1);
        }
    Handle(Poly_Triangulation) copy = new Poly_Triangulation(int(nodes.size()),range.end-range.begin,
                                                            false,src->HasNormals());
    for (auto it=nodes.cbegin(); it!=nodes.cend(); ++it) {
        copy->SetNode(it.value(),src->Node(it.key()));
        if (src->HasNormals()) copy->SetNormal(it.value(),src->Normal(it.key()));
    }
    for (int i=range.begin+1; i<=range.end; ++i) {
        int a,b,c;
        src->Triangle(i).Get(a,b,c);
        copy->SetTriangle(i-range.begin,Poly_Triangle(nodes.value(a),nodes.value(b),nodes.value(c)));
    }
    TopoDS_Face face;
    BRep_Builder().MakeFace(face,copy);
    return face;
}
} // namespace rcv::sldprt
