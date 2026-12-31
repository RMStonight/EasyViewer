#include "cad/SldprtIndex.h"
#include "cad/Measure.h"
#include "cad/CurveExtrema.h"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>
#include <gp_Cone.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <cmath>
#include <numbers>

namespace rcv::sldprt {

// Shape identity alone cannot authenticate lazily created, transient OCCT
// objects. Only this translation unit can issue a binding to a saved face.
struct Binding {
    std::shared_ptr<const Index> index;
    quint64 generation;
    int node, face, feature;
    SnapKind snap;
    double parameter;
    TopoDS_Shape owner, shape;
};

Entity entity(const Document& doc, int node, int face, int feature, SnapKind snap, double parameter) try {
    if (!doc.hasSldprtIndex() || node < 0 || node >= doc.nodes.size()) return {};
    const auto& index = doc.sldprt->index;
    if (index->nodes.size() != doc.nodes.size() || face < 0 || face >= index->nodes[node].size()) return {};
    const auto& source = index->nodes[node][face];
    if (feature < 0 || feature >= source.features.size() || source.begin < 0 || source.begin >= source.end) return {};
    const auto& owner = doc.nodes[node].shape;
    if (owner.IsNull() || owner.ShapeType() != TopAbs_FACE) return {};
    TopLoc_Location loc;
    const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(owner),loc);
    if (mesh.IsNull() || !loc.IsIdentity() || source.end > mesh->NbTriangles()) return {};
    const auto& f = source.features[feature];
    if (snap != SnapKind::Original && !(snap == SnapKind::Midpoint && f.kind == Kind::Line)
        && !((snap == SnapKind::CircleCenter || snap == SnapKind::Extremum) && f.kind == Kind::Circle)) return {};
    if (!std::isfinite(parameter) || (snap != SnapKind::Extremum && parameter != 0.)) return {};
    TopoDS_Shape shape;
    constexpr auto turn = 2. * std::numbers::pi;
    switch (f.kind) {
    case Kind::Vertex:
        shape = BRepBuilderAPI_MakeVertex(f.a).Shape();
        break;
    case Kind::Line:
        shape = BRepBuilderAPI_MakeEdge(f.a,f.b).Shape();
        break;
    case Kind::Circle:
        if (!(f.radius > 0. && f.last > f.first && f.last-f.first <= turn + Precision::PConfusion())) return {};
        shape = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(f.a,f.axis,f.x),f.radius),f.first,f.last).Shape();
        if (snap == SnapKind::Extremum && !curveExtremum(shape,parameter)) return {};
        break;
    case Kind::Sphere:
        if (!(f.radius > Precision::Confusion())) return {};
        shape = BRepBuilderAPI_MakeFace(gp_Sphere(gp_Ax3(f.a,f.axis),f.radius)).Shape();
        break;
    case Kind::Torus:
        if (!(f.minorRadius > Precision::Confusion() && f.radius > f.minorRadius + Precision::Confusion())) return {};
        shape = BRepBuilderAPI_MakeFace(gp_Torus(gp_Ax3(f.a,f.axis,f.x),f.radius,f.minorRadius)).Shape();
        break;
    case Kind::Cone: {
        const auto angle = std::abs(f.semiAngle);
        if (!(angle > Precision::Angular() && angle < std::numbers::pi/2. - Precision::Angular() &&
              f.radius >= 0.)) return {};
        const gp_Cone cone(gp_Ax3(f.a,f.axis,f.x),f.semiAngle,f.radius);
        // Keep the auxiliary patch on the positive-radius side of the
        // apex, including when the source reference section is the apex.
        const double side = std::copysign(1.,f.semiAngle);
        const double t = std::max(1.,1.e-4/std::sin(angle));
        shape = BRepBuilderAPI_MakeFace(cone,0.,turn,side*t-.5,side*t+.5).Shape();
        break;
    }
    case Kind::Plane:
    case Kind::Cylinder: {
        // Bounded parameter windows on the original infinite supports are
        // used only for annotation placement. Never expose their boundaries.
        const auto& tri = mesh->Triangle(source.begin+1);
        const auto p = mesh->Node(tri.Value(1));
        const gp_Ax3 frame(f.a,f.axis);
        const gp_Vec offset(f.a,p);
        if (f.kind == Kind::Plane) {
            const double u = offset.Dot(gp_Vec(frame.XDirection())), v = offset.Dot(gp_Vec(frame.YDirection()));
            shape = BRepBuilderAPI_MakeFace(gp_Pln(frame),u-1.,u+1.,v-1.,v+1.).Shape();
        } else {
            if (!(f.radius > 0.)) return {};
            const double v = offset.Dot(gp_Vec(f.axis));
            shape = BRepBuilderAPI_MakeFace(gp_Cylinder(frame,f.radius),0.,turn,v-1.,v+1.).Shape();
        }
        break;
    }
    }
    if (shape.IsNull()) return {};
    Entity e{doc.generation,node,shape,snap,parameter};
    e.sldFace = face;
    e.sldFeature = feature;
    e.sldBinding = std::make_shared<const Binding>(index,doc.generation,node,face,feature,snap,parameter,owner,shape);
    return e;
} catch (const Standard_Failure&) {
    return {};
}

bool owns(const Document& doc, const Entity& e) {
    const auto& b = e.sldBinding;
    return b && doc.hasSldprtIndex() && b->index == doc.sldprt->index &&
        b->generation == doc.generation && b->generation == e.generation &&
        b->node == e.node && e.node >= 0 && e.node < doc.nodes.size() &&
        b->face == e.sldFace && b->feature == e.sldFeature && b->snap == e.snap && b->parameter == e.parameter &&
        b->owner.IsEqual(doc.nodes[e.node].shape) && b->shape.IsEqual(e.shape);
}

bool sameSource(const Entity& a, const Entity& b) {
    const auto& x = a.sldBinding;
    const auto& y = b.sldBinding;
    if (!x || !y || x->index != y->index || x->generation != y->generation || x->node != y->node) return false;
    if (x->face == y->face && x->feature == y->feature) return true;
    const auto& faces = x->index->nodes[x->node];
    const auto& f = faces[x->face].features[x->feature];
    const auto& g = faces[y->face].features[y->feature];
    return f.source && f.source == g.source && f.kind == g.kind;
}

} // namespace rcv::sldprt
