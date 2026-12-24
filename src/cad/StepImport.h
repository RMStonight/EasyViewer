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
class ImportPolicy;

// Nanoseconds. X_T shares the cache fields and reports all source work in readNs.
// STEP reports each stage separately. Extraction excludes triangulation.
struct StepDefinitionTime {
    int ordinal = 0, faces = 0;
    qint64 checkNs = 0, meshNs = 0, totalNs = 0;
};

struct StepTimings {
    bool reused = false;
    bool diskHit = false;
    bool limitedTransfer = false;
    bool shuo = false, styles = false, aspects = false;
    qint64 preflightNs = 0, fingerprintNs = 0, cacheReadNs = 0, cacheWriteNs = 0, cacheBytes = 0;
    qint64 parseNs = 0, reparseNs = 0, isolateNs = 0, validationNs = 0;
    qint64 convertNs = 0, bindNs = 0, releaseNs = 0;
    qint64 topologyNs = 0, boundsNs = 0, styleNs = 0, permissionNs = 0, verifyNs = 0;
    qint64 readCpuNs = 0, transferCpuNs = 0, prepareCpuNs = 0;
    int entities = 0, definitions = 0, checkWorkers = 1, meshWorkers = 1;
    int serialBatches = 0, dualBatches = 0, quadBatches = 0;
    quint64 minRoom = 0;
    QVector<StepDefinitionTime> slowest;
    quint64 beforeRelease = 0, afterRelease = 0;
    int batches = 0, largestBatch = 0, recovered = 0, omitted = 0;
    qint64 pausedMs = 0;
    qint64 readNs = 0; // File checks, ReadStream, syntax and units.
    qint64 transferNs = 0; // STEP to XDE.
    qint64 extractNs = 0; // Instance traversal, styles, validation and bounds.
    qint64 meshNs = 0; // BRepMesh for distinct definitions.
};

struct StepRecovery {
    int wrongReferences = 0, missingCurves = 0, badFaces = 0, solids = 0, openShells = 0;
    int candidates = 0, submitted = 0, retained = 0, affectedInstances = 0;
};

enum class StepAccess { Full, Local, Preview };

struct Document {
    std::optional<StepRecovery> recovery;
    quint64 generation = 0;
    QString fileName, sourceUnit;
    QStringList warnings;
    bool guardedDisplay = false;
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
    // STEP only. A missing permission set on a damaged recovery leaf is not
    // evidence that the geometry is original. Parent rows contain no shape.
    StepAccess stepAccess(const Occurrence& node) const {
        if (!canMeasure() || (node.measurementGeometry && node.measurementGeometry->IsEmpty())
            || (recovery && node.geometryOmitted && !node.shape.IsNull() && !node.measurementGeometry))
            return StepAccess::Preview;
        return node.geometryOmitted || node.measurementGeometry ? StepAccess::Local : StepAccess::Full;
    }
    QMap<int, double> contextToMm; // STEP context model index -> mm per source unit.
    std::shared_ptr<const XdeStorage> xde; // Own the source XDE without exposing a mutable handle.
    StepTimings stepTimings;
};

ImportResult importStep(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled = {},
                        const std::function<void(QString)>& progress = {}, ImportPolicy* policy = nullptr);

} // namespace rcv
