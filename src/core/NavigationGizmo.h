#pragma once
#include "core/Camera.h"
#include <QPointF>
#include <QSize>

namespace rcv {
inline constexpr std::array axes{Orientation::Right, Orientation::Left, Orientation::Top,
                                 Orientation::Bottom, Orientation::Front, Orientation::Back};
struct GizmoLayout {
    static constexpr double radius = 42., arm = 31., nodeRadius = 5.5, hitRadius = 6.5;
    QPointF center;
    std::array<QPointF,6> node{};
    std::array<double,6> depth{};
    std::array<int,6> nearFirst{0,1,2,3,4,5};
    int axialFront = -1;
    int clickTarget(int visible) const;
    static bool labelVisible(int axis, int hover) { return axis%2==0 || axis==hover; }
    bool valid = false;
    int aligned = -1;
    bool contains(QPointF p) const;
    int hit(QPointF p) const;
    bool operator==(const GizmoLayout&) const = default;
};
GizmoLayout gizmoLayout(const CameraFrame&, QSize);
CameraFrame orbitCamera(const CameraFrame&, QPointF movement);
}
