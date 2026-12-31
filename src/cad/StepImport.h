#pragma once

#include "core/ImportResult.h"
#include "core/ImportBudget.h"
#include "cad/SldprtTypes.h"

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
    Bounds bounds; // Camera and pick candidates. Never authorize a measurement from this box.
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
struct StepPreviewSink;
class ImportPolicy;

// Timings are local to one read. Do not serialize them or reuse on cache hits.
struct XtDefinitionTime {
    int ordinal = 0, faces = 0, loops = 0, fins = 0, complexTrims = 0, blends = 0;
    int retries = 0;
    qint64 totalNs = 0;
};

struct XtTimings {
    qint64 ioNs = 0, decodeNs = 0, indexNs = 0, buildNs = 0, assemblyNs = 0, boundsNs = 0;
    // Aggregate worker time. Attempts and stages describe the same work.
    qint64 firstNs = 0, retryNs = 0, boundaryNs = 0, validationNs = 0, meshNs = 0;
    qint64 p95Ns = 0, tailNs = 0;
    int definitions = 0, instances = 0, tasks = 0, peakWorkers = 0;
    int retries = 0, recovered = 0, exact = 0, approximate = 0, omitted = 0, supports = 0;
    QMap<int,int> limits; // Budget samples, not actual simultaneous execution.
    QVector<XtDefinitionTime> slowest; // Anonymous, bounded, in descending work time.
};

// Nanoseconds. X_T reports all source work in readNs, with detail in xt.
// STEP extraction excludes triangulation.
struct StepDefinitionTime {
    int ordinal = 0, faces = 0;
    qint64 checkNs = 0, meshNs = 0, totalNs = 0;
    qint64 initialMeshNs = 0, retryNs = 0;
    int retryFaces = 0, omitted = 0;
};

enum class CacheFallback { None, Budget, Unreadable };

struct StepTimings {
    bool reused = false;
    bool diskHit = false;
    CacheFallback cacheFallback = CacheFallback::None;
    bool reducedForPressure = false;
    quint64 sourceEstimate = 0;
    bool limitedTransfer = false;
    bool shuo = false, styles = false, aspects = false;
    qint64 preflightNs = 0, fingerprintNs = 0, cacheReadNs = 0, cacheWriteNs = 0, cacheBytes = 0;
    qint64 parseNs = 0, reparseNs = 0, isolateNs = 0, validationNs = 0;
    qint64 outlineNs = 0; // optional pre-transfer preview, included in readNs
    qint64 previewScanNs = 0, previewCopyNs = 0; // included in extractNs
    qint64 convertNs = 0, bindNs = 0, releaseNs = 0;
    quint64 preTransferFootprintBytes = 0, convertFootprintBytes = 0;
    quint64 convertPeakBytes = 0, convertRssPeakBytes = 0;
#ifdef Q_OS_WIN
    MemorySample transferStart, transferEnd, releaseStart, releaseEnd, afterMesh;
    // Preserve the Windows 1.0.1 report layout. Upstream OCCT leaves this empty.
    QMap<QString,quint64> kernel;
#endif
    qint64 topologyNs = 0, boundsNs = 0, styleNs = 0, permissionNs = 0, verifyNs = 0;
    qint64 readCpuNs = 0, transferCpuNs = 0, prepareCpuNs = 0;
    int entities = 0, definitions = 0, checkWorkers = 1, meshWorkers = 1;
    QMap<int,int> checkLimits, meshLimits;
    XtTimings xt;
    quint64 minRoom = 0;
    QVector<StepDefinitionTime> slowest;
    quint64 beforeRelease = 0, afterRelease = 0;
    int batches = 0, largestBatch = 0, recovered = 0, omitted = 0;
    // Non-overlapping parts of meshNs. A face may take two attempts.
    qint64 initialMeshNs = 0, retryNs = 0;
    int retryFaces = 0, secondAttempts = 0, failedBatches = 0;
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
    std::optional<rcv::sldprt::Info> sldprt;
    bool hasSldprtIndex() const {
        return sldprt && sldprt->index && sourceFormat == "SLDPRT" && sourceUnit == "m"
            && internalUnit == "mm";
    }
    // Presentation and GLB export still use only the saved triangles. The
    // independently validated native features have a separate permission.
    bool meshOnly() const {
        return sldprt.has_value() || sourceFormat.compare("SLDPRT", Qt::CaseInsensitive) == 0
            || sourceFormat.compare("STL", Qt::CaseInsensitive) == 0
            || sourceFormat.compare("GLB", Qt::CaseInsensitive) == 0;
    }
    QString internalUnit = QStringLiteral("mm");
    bool canMeasure() const {
        return internalUnit == "mm" && !sourceUnit.trimmed().isEmpty()
            && (complete || hasSldprtIndex() || (partialMeasurement && !meshOnly()));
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
                        const std::function<void(QString)>& progress = {}, ImportPolicy* policy = nullptr,
                        const StepPreviewSink* sink = nullptr);

} // namespace rcv
