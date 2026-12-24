#pragma once
#include "cad/Construction.h"

#include <AIS_InteractiveContext.hxx>
#include <AIS_Shape.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <ElCLib.hxx>
#include <gp_Circ.hxx>
#include <Precision.hxx>
#include <Select3D_SensitiveTriangulation.hxx>
#include <Select3D_SensitivePoint.hxx>
#include <SelectMgr_Filter.hxx>
#include <SelectMgr_SelectionManager.hxx>
#include <StdSelect_BRepOwner.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <V3d_View.hxx>
#include <QHash>
#include <QScopeGuard>
#include <QVector>
#include <cmath>
#include <memory>
#include <numbers>

namespace rcv {

// A vertex/edge-only AIS selection does not include the surfaces that hide
// those features. Keep a second, ray-only selector for the visible triangles.
// It has no presentations and never owns or changes the document's geometry.
class MeasurementVisibility final : public SelectMgr_Filter {
    class Surface final : public AIS_Shape {
    public:
        Surface(const TopoDS_Shape& shape, const Bnd_Box& bounds)
            : AIS_Shape(shape), bounds_(bounds) {}

        // There is no presentation for the default BoundingBox() to query.
        void BoundingBox(Bnd_Box& box) override { box = bounds_; }
        using AIS_Shape::BoundingBox;

        void ComputeSelection(const Handle(SelectMgr_Selection)& selection, int) override {
            Handle(SelectMgr_EntityOwner) owner = new SelectMgr_EntityOwner(this);
            for (TopExp_Explorer it(Shape(), TopAbs_FACE); it.More(); it.Next()) {
                TopLoc_Location location;
                const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), location);
                if (mesh && mesh->NbTriangles() > 0)
                    selection->Add(new Select3D_SensitiveTriangulation(owner, mesh, location));
            }
        }

    private:
        Bnd_Box bounds_;
    };

public:
    using Allowed = std::shared_ptr<const TopTools_MapOfShape>;
    void restrictTo(const AIS_Shape* obj, const Document& doc, const Occurrence& node) {
        if (!obj) return;
        if (doc.recovery && doc.stepAccess(node) == StepAccess::Preview) {
            // Retain these objects in the ray depth index. They occlude real
            // targets even when no feature on their surface is selectable.
            static const auto none = std::make_shared<const TopTools_MapOfShape>();
            allowed_.insert(obj,none);
            return;
        }
        if (node.measurementGeometry) allowed_.insert(obj, node.measurementGeometry);
        if (!doc.recovery && node.analyticSupports) supports_.insert(obj, node.analyticSupports);
    }
    MeasurementVisibility(const Handle(SelectMgr_ViewerSelector)& features,
                          const Handle(V3d_View)& view, qsizetype size)
        : features_(features), view_(view), surfaces_(size),
          depth_(new SelectMgr_SelectionManager(new SelectMgr_ViewerSelector)) {}

    bool indexed(int i) const { return !surfaces_.at(i).IsNull(); }
    void add(int i, const TopoDS_Shape& shape, const Bnd_Box& bounds) {
        if (indexed(i)) return;
        Handle(Surface) surface = new Surface(shape, bounds);
        depth_->Load(surface, 0);
        depth_->Activate(surface, 0);
        surfaces_[i] = surface;
    }
    void remove(int i) {
        if (!indexed(i)) return;
        depth_->Remove(surfaces_.at(i));
        surfaces_[i].Nullify();
    }

    const std::optional<Entity>& guide() const { return guide_; }

    void moveTo(const Handle(AIS_InteractiveContext)& context, int x, int y, SnapKind snap, FaceUse use) {
        // Scope the filter to MoveTo. Tree selections and normal picking must
        // still reach transparent objects so users can make them opaque again.
        evaluated_ = false;
        snap_ = snap;
        guide_.reset();
        x_ = x;
        y_ = y;
        tolerance_ = std::abs(view_->Convert(context->PixelTolerance()));
        faceUse_ = use;
        context->AddFilter(this);
        auto cleanup = qScopeGuard([&] { context->RemoveFilter(this); visible_.Nullify(); });
        context->MoveTo(x, y, view_, false);
    }

    bool IsOk(const Handle(SelectMgr_EntityOwner)& owner) const override {
        // Resolve the entire hit list once. In auto mode a nearby discrete
        // feature outranks a rim, with depth breaking projected-distance ties.
        if (!evaluated_) {
            evaluated_ = true;
            const auto towardEye = view_->Camera()->Direction().Reversed();
            const auto clear = [&](const gp_Pnt& witness) {
                const auto origin = witness.Translated(gp_Vec(towardEye) * (10. * Precision::Confusion()));
                depth_->Selector()->Pick(gp_Ax1(origin, towardEye), view_);
                return depth_->Selector()->NbPicked() == 0;
            };
            const bool automatic = snap_ == SnapKind::Auto;
            double best = RealLast();
            for (int rank = 1; rank <= features_->NbPicked(); ++rank) {
                auto hit = features_->Picked(rank);
                const auto obj = Handle(AIS_Shape)::DownCast(hit->Selectable());
                if (!obj || obj->IsTransparent()) continue;
                auto part = Handle(StdSelect_BRepOwner)::DownCast(hit);
                const auto supports = supports_.value(obj.get());
                if (part && part->HasShape() && supports && supports->Contains(part->Shape())) {
                    if (!matchesSupport(part->Shape(), faceUse_)) continue;
                } else if (const auto source = allowed_.value(obj.get())) {
                    if (!part || !part->HasShape() || !source->Contains(part->Shape())) continue;
                }
                auto witness = features_->PickedPoint(rank);
                const bool rim = automatic && part && part->HasShape() && part->Shape().ShapeType()==TopAbs_EDGE
                    && !Handle(Select3D_SensitivePoint)::DownCast(features_->PickedEntity(rank));
                if (rim && visible_) continue;
                if (rim || snap_ == SnapKind::CircleCenter) {
                    // The rim is the visible witness. The derived center can
                    // lie in empty space, behind a cap or outside an arc.
                    if (!part || !part->HasShape() ||
                        !circleRadius(part->Shape())) continue;
                }
                // A circular AIS edge hit can lie on a chord, inside its
                // own part. Check visibility at the corresponding rim
                // position without relaxing the depth test on other parts.
                if (part && part->HasShape() && part->Shape().ShapeType()==TopAbs_EDGE)
                    witness = onRim(TopoDS::Edge(part->Shape()),witness);
                // Cast from the snapped position, not the cursor. Their
                // projections can differ by the full snap radius at a rim.
                // Nudge away from the surface to avoid hitting the point itself.
                double distance = 0.;
                if (automatic && !rim) {
                    int px, py;
                    view_->Convert(witness.X(),witness.Y(),witness.Z(),px,py);
                    distance = std::hypot(px-x_,py-y_);
                    if (distance>=best) continue;
                }
                const bool face = part && part->HasShape() && part->Shape().ShapeType()==TopAbs_FACE;
                const auto visibleAt = [&](const gp_Pnt& p) {
                    if (clear(p)) return true;
                    // The display chords of a concave wall can sit in front
                    // of the actual surface. Accept the wall only when it is
                    // itself the first mesh under this exact projection.
                    return face && frontFace(obj->Shape(),TopoDS::Face(part->Shape()),p);
                };
                if (!visibleAt(witness)) continue;
                if (isGuide(snap_)) {
                    if (!part || !part->HasShape()) continue;
                    double x,y,z;
                    view_->Convert(x_,y_,x,y,z);
                    const gp_Lin ray({x,y,z},view_->Camera()->Direction());
                    guide_ = locateGuide({0,-1,part->Shape()},snap_,ray,witness,tolerance_);
                    if (!guide_) continue;
                    auto checkContact = [&] {
                        auto contact = *guide_;
                        if (face) contact.snap = SnapKind::SurfacePoint;
                        const auto frame = guideFrame(contact);
                        if (!frame || !visibleAt(frame->origin)) return false;
                        if (!contact.aligned || !face) return true;
                        // A folded surface may hide its own aligned point.
                        const auto front = locateGuide(contact,contact.snap,
                            gp_Lin(frame->origin,ray.Direction()),witness,0.);
                        const auto p = front ? snappedPoint(*front) : std::nullopt;
                        return p && p->Distance(frame->origin)<=Precision::Confusion();
                    };
                    if (!checkContact()) {
                        if (!guide_->aligned) continue;
                        guide_ = locateGuide({0,-1,part->Shape()},snap_,ray,witness,0.);
                        if (!guide_ || !checkContact()) continue;
                    }
                }
                visible_ = hit;
                if (!automatic) break;
                if (!rim) {
                    best = distance;
                    if (distance == 0.) break;
                }
            }
        }
        return visible_ == owner;
    }

private:
    bool frontFace(const TopoDS_Shape& occurrence, const TopoDS_Face& face, const gp_Pnt& contact) const {
        const auto& camera = view_->Camera();
        const auto direction = camera->Direction();
        const auto start = contact.Translated(-gp_Vec(direction)*(camera->ZFar()-camera->ZNear()));
        const auto& selector = depth_->Selector();
        selector->Pick(gp_Ax1(start,direction),view_);
        if (!selector->NbPicked()) return false;
        const auto part = Handle(AIS_Shape)::DownCast(selector->Picked(1)->Selectable());
        if (!part || !part->Shape().IsSame(occurrence)) return false;
        const auto mesh = Handle(Select3D_SensitiveTriangulation)::DownCast(selector->PickedEntity(1));
        TopLoc_Location placement;
        return mesh && mesh->Triangulation()==BRep_Tool::Triangulation(face,placement) &&
               mesh->GetInitLocation()==placement;
    }

    static gp_Pnt onRim(const TopoDS_Edge& edge, const gp_Pnt& hit) try {
        if (BRep_Tool::Degenerated(edge) || !BRep_Tool::IsGeometric(edge)) return hit;
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType()!=GeomAbs_Circle) return hit;
        const auto circle = curve.Circle();
        const double lo = curve.FirstParameter(), hi = curve.LastParameter();
        const double a = ElCLib::Parameter(circle,hit);
        constexpr double turn = 2.*std::numbers::pi;
        const auto u = a+turn*std::ceil((lo-a)/turn);
        if (u>=lo && u<=hi) return curve.Value(u);
        const auto first = curve.Value(lo), last = curve.Value(hi);
        return first.SquareDistance(hit)<last.SquareDistance(hit) ? first : last;
    } catch (const Standard_Failure&) {
        return hit;
    }
    Handle(SelectMgr_ViewerSelector) features_;
    QHash<const AIS_Shape*, Allowed> allowed_, supports_;
    Handle(V3d_View) view_;
    QVector<Handle(Surface)> surfaces_;
    Handle(SelectMgr_SelectionManager) depth_;
    SnapKind snap_ = SnapKind::Original;
    int x_ = 0, y_ = 0;
    double tolerance_ = 0.;
    mutable std::optional<Entity> guide_;
    FaceUse faceUse_ = FaceUse::Bounded;
    mutable Handle(SelectMgr_EntityOwner) visible_;
    mutable bool evaluated_ = false;
};
}
