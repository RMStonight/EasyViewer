#pragma once
#include "cad/Measure.h"
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>

namespace rcv {

// Guides live in the measuring session. Only the source occurrence and
// parameters are retained. Re-evaluate on the located, trimmed B-Rep.
struct GuideFrame {
    gp_Pnt origin;
    gp_Dir direction; // line direction or tangent-plane normal
};

std::optional<GuideFrame> guideFrame(const Entity& guide);
QString validateGuide(const Document& doc, const Entity& guide);

// The ray points from the viewer towards the model. A triangulation hit
// only seeds the edge projection. A face is intersected independently.
std::optional<Entity> locateGuide(Entity source, SnapKind kind, const gp_Lin& ray,
                                  const gp_Pnt& edgeHit, double snapDistance);
}
