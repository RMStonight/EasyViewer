#pragma once

#include "core/ImportResult.h"

#include <QMap>
#include <QStringList>
#include <QVector>
#include <Quantity_Color.hxx>
#include <TopLoc_Location.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopoDS_Shape.hxx>

#include <array>
#include <functional>
#include <optional>

namespace rcv {

struct Bounds {
    std::array<double, 3> min{}, max{};
    double span(int axis) const { return max.at(axis) - min.at(axis); }
};

struct ShapeColor {
    TopoDS_Shape shape;
    Quantity_Color color;
};

struct Occurrence {
    QString id, name, definitionId;
    int parent = -1;
    // Non-null for leaves only. Geometry and styles are already in world coordinates.
    TopoDS_Shape shape;
    std::optional<Quantity_Color> color;
    Bounds bounds; // For camera focus. Partial imports may use conservative display bounds.
    TopLoc_Location localToParent, localToWorld;
    QVector<ShapeColor> subshapeColors;
    bool geometryOmitted = false; // A partial display must not stand in for the entire part.
    qint64 displayTriangleCount = 0; // Leaf only, includes the entire occurrence.
    // For mixed reconstructions, only original, verified subshapes may be
    // measured. In particular, meshing seams are not source edges or points.
    std::shared_ptr<const TopTools_MapOfShape> measurementGeometry;
    // Source plane/cylinder confirmed, boundary only approximated. Never
    // eligible for a finite-face measurement or a precise bounding box.
    std::shared_ptr<const TopTools_MapOfShape> analyticSupports;
};

struct XdeStorage;

// Worker timings for STEP, in nanoseconds. Extraction excludes triangulation.
struct StepTimings {
    qint64 readNs = 0; // File checks, ReadStream, syntax and units.
    qint64 transferNs = 0; // STEP to XDE.
    qint64 extractNs = 0; // Instance traversal, styles, validation and bounds.
    qint64 meshNs = 0; // BRepMesh for distinct definitions.
};

struct Document {
    quint64 generation = 0;
    QString fileName, sourceUnit;
    QStringList warnings;
    bool complete = true;
    // Only an importer that verified placement, units and native geometry may
    // opt a partial document into validation of individual measurement targets.
    bool partialMeasurement = false;
    QVector<Occurrence> nodes; // Preorder. A parent's index precedes all its children.
    Bounds bounds; // Reportable as full-model extents only for complete imports.
    int solids = 0;
    // Instance-weighted costs for interactive rendering. Zero if not collected.
    qint64 displayFaceCount = 0;
    qint64 displayTriangleCount = 0;
    QString sourceFormat = QStringLiteral("STEP");
    bool meshOnly() const {
        return sourceFormat.compare("STL", Qt::CaseInsensitive) == 0
            || sourceFormat.compare("GLB", Qt::CaseInsensitive) == 0;
    }
    QString internalUnit = QStringLiteral("mm");
    bool canMeasure() const {
        return internalUnit == "mm" && !sourceUnit.trimmed().isEmpty()
            && (complete || (partialMeasurement && !meshOnly()));
    }
    QMap<int, double> contextToMm; // STEP context model index -> mm per source unit.
    std::shared_ptr<const XdeStorage> xde; // Own the source XDE without exposing a mutable handle.
    StepTimings stepTimings;
};

ImportResult importStep(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled = {},
                        const std::function<void(QString)>& progress = {});

} // namespace rcv
