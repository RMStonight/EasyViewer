#include "view/Presentation.h"
#include "cad/CurveExtrema.h"
#include <AIS_ColoredShape.hxx>
#include <Select3D_SensitivePoint.hxx>
#include <SelectMgr_Selection.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <algorithm>
#include <map>

namespace rcv {

void orientCamera(Graphic3d_Camera& camera, const CameraFrame& pose) {
    const auto [eye, up] = pose;
    camera.SetDirection(gp_Dir(-eye[0], -eye[1], -eye[2]));
    camera.SetUp(gp_Dir(up[0], up[1], up[2]));
}

int pickTolerance(const PixelMap& map) {
    if (!map.valid()) return 0;
    return std::max(1, qRound(5. * map.pixelWidth / map.logicalWidth));
}

// Share the native vertex selector and its depth, visibility and instance
// handling. OCCT builds this index on activation, never on each mouse move.
template<class Base>
class PointSelectable final : public Base {
public:
    using Base::Base;

private:
    void ComputeSelection(const Handle(SelectMgr_Selection)& selection, int selectionMode) override {
        if (selectionMode != extremaMode) {
            Base::ComputeSelection(selection, selectionMode);
            if (selectionMode != pickMode(TopAbs_VERTEX)) return;
        }
        TopTools_IndexedMapOfShape edges;
        TopExp::MapShapes(this->Shape(), TopAbs_EDGE, edges);
        for (int i = 1; i <= edges.Extent(); ++i) {
            const auto& edge = edges(i);
            if (selectionMode == extremaMode) {
                for (const auto& hit : curveExtrema(edge)) {
                    Handle(SnapOwner) owner = new SnapOwner(edge, this, hit.point, SnapKind::Extremum, hit.parameter);
                    selection->Add(new Select3D_SensitivePoint(owner, hit.point));
                }
            } else if (const auto center = segmentMidpoint(edge)) {
                Handle(SnapOwner) owner = new SnapOwner(edge, this, *center, SnapKind::Midpoint);
                selection->Add(new Select3D_SensitivePoint(owner, *center));
            }
        }
    }
};

Handle(AIS_Shape) makePresentation(const Occurrence& item, BoundaryLines& boundaries, bool mesh) {
    if (boundaries.isEmpty())
        boundaries.append(new Prs3d_LineAspect(Quantity_Color(.12,.19,.25, Quantity_TOC_sRGB),
                                              Aspect_TOL_SOLID, 1.));
    Handle(AIS_Shape) obj;
    Handle(AIS_ColoredShape) colored;
    if (item.subshapeColors.isEmpty()) {
        obj = mesh ? new AIS_Shape(item.shape) : new PointSelectable<AIS_Shape>(item.shape);
    } else {
        colored = mesh ? new AIS_ColoredShape(item.shape) : new PointSelectable<AIS_ColoredShape>(item.shape);
        obj = colored;
    }
    obj->Attributes()->SetAutoTriangulation(false);
    obj->SetMaterial(Graphic3d_NameOfMaterial_Satin);
    obj->SetColor(item.color.value_or(Quantity_Color(.54,.68,.80, Quantity_TOC_sRGB)));
    // AIS batches shaded geometry by drawer identity. Keep one drawer per
    // exact color within an occurrence, never across independent instances.
    std::map<std::array<double, 3>, Handle(AIS_ColoredDrawer)> drawers;
    for (const auto& style : item.subshapeColors) {
        const auto& c = style.color;
        auto& drawer = drawers[{c.Red(), c.Green(), c.Blue()}];
        if (!drawer) {
            colored->ChangeCustomAspectsMap().UnBind(style.shape);
            colored->SetCustomColor(style.shape, c);
            drawer = colored->CustomAspectsMap().Find(style.shape);
            if (drawer->HasOwnFaceBoundaryAspect()) boundaries.append(drawer->FaceBoundaryAspect());
        } else {
            colored->ChangeCustomAspectsMap().Bind(style.shape, drawer);
        }
    }
    obj->Attributes()->SetFaceBoundaryAspect(boundaries.front());
    obj->Attributes()->SetFaceBoundaryDraw(true);
    return obj;
}

} // namespace rcv
