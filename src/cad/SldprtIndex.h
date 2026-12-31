#pragma once

#include "cad/SldprtTypes.h"
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <memory>

namespace rcv {
struct Document;
struct Entity;
enum class SnapKind;

namespace sldprt {

// Primitive parameters are copied from the source in model space (mm).
// Triangle ranges identify a face for picking only, never a dimension.
enum class Kind { Vertex, Line, Circle, Plane, Cylinder, Cone, Sphere, Torus };
struct Feature {
    Kind kind = Kind::Vertex;
    gp_Pnt a, b; // vertex, line endpoints, circle centre or surface origin
    gp_Dir axis, x; // normal/axis, local X of circle
    double radius = 0., first = 0., last = 0.; // circle trim in radians, increasing
    int source = 0; // original entity within this body, shared by adjacent faces
    double semiAngle = 0., minorRadius = 0.; // signed cone half-angle (rad), torus tube radius (mm)
};
struct Face {
    int begin = 0, end = 0; // zero-based [begin,end) in compact display triangles
    QVector<Feature> features;
};
struct Index {
    QVector<QVector<Face>> nodes; // same numbering as Document::nodes
};

// The input is an immutable display snapshot. Enter only on the serial
// loader. Failure must leave the already published display usable.
std::shared_ptr<const Index> buildIndex(const QString& path, const Document& doc, const Context& ctx);

// Only a single selected primitive is materialized on demand.
Entity entity(const Document& doc, int node, int face, int feature, SnapKind snap, double parameter = 0.);
bool owns(const Document& doc, const Entity& e);
bool sameSource(const Entity& a, const Entity& b);
} // namespace sldprt
} // namespace rcv
