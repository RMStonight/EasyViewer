#pragma once

#include "cad/Measure.h"
#include <gp_Lin.hxx>
#include <functional>

namespace rcv {
class PickIndex;

namespace sldprt {
// Orthographic ray in the direction from the camera into the scene. The
// tolerance is a pixel radius converted to model space, never a depth margin.
Entity pickFeature(const Document&, const PickIndex&, const gp_Lin&, double tolerance,
                   TopAbs_ShapeEnum, SnapKind, FaceUse, const std::function<bool(int)>& visible,
                   int* candidates = nullptr);

// Distinguish different snapped points on the same source edge.
bool sameHover(const Entity&, const Entity&);

// For a surface return only the corresponding trimmed display triangles.
// The source support in Entity::shape is for the measurement service only.
TopoDS_Shape highlightShape(const Document&, const Entity&);
} // namespace sldprt
} // namespace rcv
