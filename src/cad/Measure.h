#pragma once

#include "cad/StepImport.h"
#include <QSet>
#include <gp_Pnt.hxx>

#include <cmath>
#include <limits>
#include <optional>

namespace rcv {
namespace sldprt { struct Binding; }

enum class MeasureMode {
    VertexDistance, EdgeLength, Diameter, CenterDistance, PointPlane,
    PlaneDistance, PlaneAngle, Bounds, Minimum, PointLine,
    ArcLength, SurfaceInfo, AxisDistance
};

constexpr bool singleInput(MeasureMode mode) {
    return mode == MeasureMode::EdgeLength || mode == MeasureMode::Diameter ||
           mode == MeasureMode::ArcLength || mode == MeasureMode::SurfaceInfo;
}

// Keep the original shape and instance for every derived point. The curve
// parameter identifies a particular extremum, never a free 3D coordinate.
// Auto is a selector policy only. A committed input always has a concrete kind.
enum class SnapKind { Original, Midpoint, CircleCenter, Extremum, Auto,
                      SurfacePoint, TangentPlane, NormalLine, TangentLine, AxisLine };

constexpr bool isGuideLine(SnapKind kind) {
    return kind == SnapKind::NormalLine || kind == SnapKind::TangentLine || kind == SnapKind::AxisLine;
}
constexpr bool isGuide(SnapKind kind) {
    return isGuideLine(kind) || kind == SnapKind::SurfacePoint || kind == SnapKind::TangentPlane;
}
constexpr bool pointProjection(MeasureMode mode) {
    return mode == MeasureMode::PointPlane || mode == MeasureMode::PointLine;
}

enum class FaceUse { Bounded, Plane, Cylinder, FiniteEdge, SurfaceInfo, Axis };
constexpr FaceUse faceUse(MeasureMode mode) {
    if (mode == MeasureMode::Diameter) return FaceUse::Cylinder;
    if (mode == MeasureMode::SurfaceInfo) return FaceUse::SurfaceInfo;
    if (mode == MeasureMode::AxisDistance) return FaceUse::Axis;
    if (mode == MeasureMode::PointPlane || mode == MeasureMode::PlaneDistance ||
        mode == MeasureMode::PlaneAngle) return FaceUse::Plane;
    return FaceUse::Bounded;
}
bool matchesSupport(const TopoDS_Shape& face, FaceUse use);

struct Entity {
    quint64 generation = 0;
    int node = -1;
    TopoDS_Shape shape; // World geometry belonging to this occurrence.
    SnapKind snap = SnapKind::Original;
    double parameter = 0.; // curve parameter or face U
    double v = 0.;
    int guideId = 0; // per-window display ID, never a source of geometry
    bool aligned = false; // preview snapped to an exact directional extremum
    int sldFace = -1, sldFeature = -1;
    std::shared_ptr<const sldprt::Binding> sldBinding = {};
    bool valid() const { return node >= 0 && !shape.IsNull(); }
    bool isMidpoint() const { return snap == SnapKind::Midpoint; }
    bool isPoint() const {
        return !shape.IsNull() && (snap == SnapKind::Midpoint || snap == SnapKind::CircleCenter ||
               snap == SnapKind::Extremum || snap == SnapKind::SurfacePoint ||
               (snap == SnapKind::Original && shape.ShapeType() == TopAbs_VERTEX));
    }
};

// World-space snap point for a finite, non-degenerate straight edge.
std::optional<gp_Pnt> segmentMidpoint(const TopoDS_Shape& edge);
// Geometry lookup for a preview. measure() also checks ownership, generation
// and eligibility in the original document before using the same calculation.
std::optional<gp_Pnt> snappedPoint(const Entity& entity);
std::optional<double> circleRadius(const TopoDS_Shape& edge);

struct Measurement {
    static constexpr double absent = std::numeric_limits<double>::quiet_NaN();
    QString error;
    double value = absent; // mm or degrees (angular()), unused for Bounds
    double radius = absent;
    double diameterA = absent, diameterB = absent;
    std::array<double, 3> delta{}; // World-space b - a, before display rounding.
    Bounds bounds;
    gp_Pnt a, b; // World-space annotation anchors.
    QString note;
    QString category; // analytic, brep or mesh_approx
    MeasureMode mode = MeasureMode::VertexDistance;
    quint64 generation = 0;
    double majorRadius = absent; // torus, in mm
    double semiAngle = absent; // cone, absolute degrees
    double sweep = absent; // finite arc, degrees
    bool angular() const { return mode == MeasureMode::PlaneAngle ||
                                  (mode == MeasureMode::SurfaceInfo && std::isfinite(semiAngle)); }
    bool ok() const { return error.isEmpty() && !category.isEmpty(); }
    // Reverse the same pair of witness points even if several solutions exist.
    bool swapInputs();
};

// Bounds accepts no argument (entire document) or a node with optional shape.
// For Minimum, pass two finite edges/faces, or two solids.
Measurement measure(const Document& document, MeasureMode mode,
                    const Entity& first = {}, const Entity& second = {});

// Empty means the whole document. Partial imports only accept a verified
// subset of their leaves, including when selections are expanded from parents.
Measurement measureBounds(const Document& document, const QSet<int>& leafIndices);
// Explicit display-only estimate. Pass visible leaves, never implicit whole-document scope.
Measurement estimateDisplayBounds(const Document& document, const QSet<int>& visibleLeaves);
QString validateInput(const Document& document, MeasureMode mode, const Entity& entity, bool second);

} // namespace rcv
