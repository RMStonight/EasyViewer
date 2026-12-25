#pragma once

#include "core/Camera.h"
#include "view/PinLayer.h"
#include <AIS_Shape.hxx>
#include <Graphic3d_Camera.hxx>
#include <Prs3d_LineAspect.hxx>
#include <StdSelect_BRepOwner.hxx>

namespace rcv {

using BoundaryLines = QVector<Handle(Prs3d_LineAspect)>;

// The viewport and display-free selection tests use the same AIS objects.
Handle(AIS_Shape) makePresentation(const Occurrence&, BoundaryLines&, bool mesh);
void orientCamera(Graphic3d_Camera&, const CameraFrame&);
inline void orientCamera(Graphic3d_Camera& camera, Orientation orientation) {
    orientCamera(camera, frame(orientation));
}
int pickTolerance(const PixelMap&);

// 0..8 are reserved for standard AIS_Shape selections.
constexpr int extremaMode = 9;
inline int pickMode(TopAbs_ShapeEnum type, SnapKind snap = SnapKind::Original) {
    if (type == TopAbs_VERTEX && snap == SnapKind::Extremum) return extremaMode;
    if (type == TopAbs_VERTEX && snap == SnapKind::CircleCenter) type = TopAbs_EDGE;
    return type == TopAbs_SHAPE ? 0 : AIS_Shape::SelectionMode(type);
}

class SnapOwner final : public StdSelect_BRepOwner {
public:
    SnapOwner(const TopoDS_Shape& edge, const Handle(SelectMgr_SelectableObject)& obj,
              const gp_Pnt& p, SnapKind kind, double t = 0.)
        : StdSelect_BRepOwner(edge, obj, 0, true), anchor{p,kind}, parameter(t) {}

    // PinLayer draws a screen-facing symbol. The default owner would
    // highlight the entire source edge rather than the point being picked.
    void HilightWithColor(const Handle(PrsMgr_PresentationManager)&,
                          const Handle(Prs3d_Drawer)&, int) override {}
    const InputAnchor anchor;
    const double parameter;
};

} // namespace rcv
