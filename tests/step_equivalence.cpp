// Run the same verifier with both builds. Only ordinals, counts and digests
// leave this process. Never serialize source labels, paths, points or errors.
#include "cad/Measure.h"
#include "core/ImportPolicy.h"
#include "core/LocalPath.h"

#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_CurveOnClosedSurface.hxx>
#include <BRep_PointRepresentation.hxx>
#include <BRep_TEdge.hxx>
#include <BRep_TFace.hxx>
#include <BRep_TVertex.hxx>
#include <BRep_Tool.hxx>
#include <BinTools_Curve2dSet.hxx>
#include <BinTools_CurveSet.hxx>
#include <BinTools_OStream.hxx>
#include <BinTools_SurfaceSet.hxx>
#include <Geom2d_Curve.hxx>
#include <Geom_Curve.hxx>
#include <Geom_Surface.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Precision.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Iterator.hxx>
#include <gp_Vec2d.hxx>

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <iostream>
#include <sstream>
#include <type_traits>

namespace {
using namespace rcv;
using Members = TopTools_IndexedMapOfShape;

struct Failure { const char* reason; };
void require(bool condition, const char* reason) {
    if (!condition) throw Failure{reason};
}

// An ordered, length-prefixed binary stream. Preserve doubles without
// display rounding. The format targets two builds of the same OCCT SDK.
class Digest {
    QCryptographicHash hash_{QCryptographicHash::Sha256};
public:
    void word(quint64 value) {
        value = qToLittleEndian(value);
        hash_.addData(QByteArrayView(reinterpret_cast<const char*>(&value), sizeof(value)));
    }
    void real(double x) {
        require(std::isfinite(x), "nonfinite_geometry");
        word(std::bit_cast<quint64>(x));
    }
    void bytes(QByteArrayView b) { word(b.size()); hash_.addData(b); }
    void string(const QString& s) { bytes(s.toUtf8()); }
    void point(const gp_Pnt& p) { real(p.X()); real(p.Y()); real(p.Z()); }
    void uv(const gp_Pnt2d& p) { real(p.X()); real(p.Y()); }
    void location(const TopLoc_Location& l) {
        const auto& t = l.Transformation();
        for (int i=1; i<=3; ++i)
            for (int j=1; j<=4; ++j) real(t.Value(i,j));
    }
    void color(const Quantity_Color& c) { real(c.Red()); real(c.Green()); real(c.Blue()); }
    QByteArray raw() const { return hash_.result(); }
    QString hex() const { return QString::fromLatin1(raw().toHex()); }
};

// Serialize one precise primitive, including all knots, weights, control
// points and basis curves. No triangulations or transient shape flags.
template<class T> QByteArray primitive(const Handle(T)& value) {
    require(!value.IsNull(), "missing_primitive");
    std::ostringstream buffer(std::ios::binary);
    BinTools_OStream stream(buffer);
    if constexpr (std::is_same_v<T, Geom_Surface>)
        BinTools_SurfaceSet::WriteSurface(value, stream);
    else if constexpr (std::is_same_v<T, Geom_Curve>)
        BinTools_CurveSet::WriteCurve(value, stream);
    else
        BinTools_Curve2dSet::WriteCurve2d(value, stream);
    require(buffer.good() && buffer.tellp()>0, "unsupported_primitive");
    return QCryptographicHash::hash(QByteArrayView(buffer.str()), QCryptographicHash::Sha256);
}

struct Counts {
    qint64 leaves=0, shapes=0, faces=0, edges=0, vertices=0;
    qint64 pcurves=0, seams=0, projected=0, missing=0, sampled=0, unsampled=0;
    qint64 accepted=0, rejected=0, allowed=0, denied=0;
    qint64 deniedProbes=0;
    QMap<QString,qint64> successes, failures;
    QJsonObject json() const {
        QJsonObject ok, failed;
        for (auto i=successes.begin(); i!=successes.end(); ++i) ok.insert(i.key(),i.value());
        for (auto i=failures.begin(); i!=failures.end(); ++i) failed.insert(i.key(),i.value());
        return {{"leaves",leaves},{"shapes",shapes},{"faces",faces},{"edges",edges},
            {"vertices",vertices},{"storedPCurves",pcurves},{"seams",seams},
            {"projectedPCurves",projected},{"missingPCurves",missing},
            {"sampledSides",sampled},{"unsampledSides",unsampled},
            {"successfulProbes",accepted},{"rejectedProbes",rejected},
            {"successfulByMode",ok},{"rejectedByMode",failed},{"permissionRejections",deniedProbes},
            {"authorizedMembers",allowed},{"unauthorizedMembers",denied}};
    }
};

// Sample both ends and 15 interior points. This is a reproducible diagnostic,
// not an upper bound on geometric deviation. For different ranges compare
// corresponding fractions and retain the actual ranges independently.
void deviation(Digest& digest, Counts& counts, const TopoDS_Edge& edge,
               const Handle(Geom2d_Curve)& pc, const Handle(Geom_Surface)& surface,
               const TopLoc_Location& location, double first, double last) {
    TopLoc_Location curveLocation;
    double start=0, end=0;
    const auto& curve = BRep_Tool::Curve(edge, curveLocation, start, end);
    if (curve.IsNull() || Precision::IsInfinite(start) || Precision::IsInfinite(end)
        || Precision::IsInfinite(first) || Precision::IsInfinite(last)) {
        digest.word(0);
        ++counts.unsampled;
        return;
    }
    digest.word(1);
    ++counts.sampled;
    for (int n=0; n<=16; ++n) {
        const double fraction = n / 16.;
        const auto uv = pc->Value(std::lerp(first, last, fraction));
        const auto p = surface->Value(uv.X(), uv.Y()).Transformed(location.Transformation());
        const auto q = curve->Value(std::lerp(start, end, fraction)).Transformed(curveLocation.Transformation());
        digest.real(p.Distance(q));
    }
}

struct ShapeData {
    Digest topology, tolerance, geometry, pcurves, deviations;
    std::array<QByteArray,5> values() const {
        return {topology.raw(), tolerance.raw(), geometry.raw(), pcurves.raw(), deviations.raw()};
    }
};

class Definition {
    Counts& counts_;
    Members shapes_, identities_;
    // Address lookup is private to a live definition. The report uses only
    // first-encounter ordinals and the serialized content of each surface.
    QHash<const Geom_Surface*,QByteArray> surfaces_;
    QHash<const Geom_Surface*,int> surfaceIds_;
    void surface(Digest& digest, const Handle(Geom_Surface)& s) {
        if (!surfaces_.contains(s.get())) {
            surfaces_.insert(s.get(), primitive(s));
            surfaceIds_.insert(s.get(), surfaceIds_.size()+1);
        }
        digest.word(surfaceIds_.value(s.get()));
        digest.bytes(surfaces_.value(s.get()));
    }

    void vertex(ShapeData& data, const TopoDS_Shape& shape) {
        ++counts_.vertices;
        const auto v = Handle(BRep_TVertex)::DownCast(shape.TShape());
        data.tolerance.real(v->Tolerance());
        auto& g = data.geometry;
        g.point(v->Pnt());
        for (const auto& r : v->Points()) {
            g.location(r->Location());
            g.real(r->Parameter());
            if (r->IsPointOnCurve()) {
                g.word(1);
                g.bytes(primitive(r->Curve()));
            } else {
                surface(g, r->Surface());
                if (r->IsPointOnCurveOnSurface()) {
                    g.word(2);
                    g.bytes(primitive(r->PCurve()));
                } else {
                    require(r->IsPointOnSurface(), "unknown_point");
                    g.word(3);
                    g.real(r->Parameter2());
                }
            }
        }
    }

    void edge(ShapeData& data, const TopoDS_Edge& e) {
        ++counts_.edges;
        const auto edge = Handle(BRep_TEdge)::DownCast(e.TShape());
        data.tolerance.real(edge->Tolerance());
        auto& g = data.geometry;
        g.word(edge->SameParameter());
        g.word(edge->SameRange());
        g.word(edge->Degenerated());
        auto& p = data.pcurves;
        for (const auto& r : edge->Curves()) {
            if (r->IsCurve3D()) {
                const auto c = Handle(BRep_GCurve)::DownCast(r);
                g.location(r->Location());
                g.real(c->First());
                g.real(c->Last());
                g.word(!r->Curve3D().IsNull());
                if (!r->Curve3D().IsNull()) g.bytes(primitive(r->Curve3D()));
            } else if (r->IsCurveOnSurface()) {
                const auto c = Handle(BRep_CurveOnSurface)::DownCast(r);
                const auto seam = Handle(BRep_CurveOnClosedSurface)::DownCast(r);
                p.word(seam ? 2 : 1);
                surface(p, c->Surface());
                p.location(c->Location());
                p.real(c->First());
                p.real(c->Last());
                auto side = [&](const Handle(Geom2d_Curve)& pc, gp_Pnt2d a, gp_Pnt2d b) {
                    ++counts_.pcurves;
                    p.bytes(primitive(pc));
                    p.uv(a);
                    p.uv(b);
                    deviation(data.deviations, counts_, e, pc, c->Surface(),
                              e.Location()*c->Location(), c->First(), c->Last());
                };
                gp_Pnt2d a, b;
                c->UVPoints(a,b);
                side(c->PCurve(),a,b);
                if (seam) {
                    ++counts_.seams;
                    p.word(seam->Continuity());
                    seam->UVPoints2(a,b);
                    side(seam->PCurve2(),a,b);
                }
            } else if (r->IsRegularity()) {
                p.word(3);
                p.word(r->Continuity());
                surface(p, r->Surface());
                surface(p, r->Surface2());
                p.location(r->Location());
                p.location(r->Location2());
            }
        }
    }

    void face(ShapeData& data, const TopoDS_Face& f) {
        ++counts_.faces;
        const auto tf = Handle(BRep_TFace)::DownCast(f.TShape());
        data.tolerance.real(tf->Tolerance());
        data.geometry.word(tf->NaturalRestriction());
        data.geometry.location(tf->Location());
        surface(data.geometry, tf->Surface());
        auto& p = data.pcurves;
        for (TopExp_Explorer it(f,TopAbs_EDGE); it.More(); it.Next()) {
            const auto& e = TopoDS::Edge(it.Current());
            double first=0, last=0;
            bool stored=false;
            const auto pc = BRep_Tool::CurveOnSurface(e, f, first, last, &stored);
            p.word(shapes_.FindIndex(e));
            p.word(e.Orientation());
            p.word(pc.IsNull() ? 0 : stored ? 1 : 2);
            if (pc.IsNull()) {
                ++counts_.missing;
                continue;
            }
            p.real(first);
            p.real(last);
            if (stored && BRep_Tool::IsClosed(e,f)) {
                // Also check which of the two stored sides a directed edge
                // resolves to in its actual face context.
                p.bytes(primitive(pc));
            } else if (!stored) {
                // Planes can have a projected curve absent from TEdge::Curves.
                ++counts_.projected;
                p.bytes(primitive(pc));
                deviation(data.deviations, counts_, e, pc, tf->Surface(),
                          f.Location()*tf->Location(), first, last);
            }
        }
    }
public:
    explicit Definition(Counts& counts) : counts_(counts) {}
    QJsonObject inspect(const TopoDS_Shape& root) {
        TopExp::MapShapes(root,shapes_);
        constexpr std::array names{"topology","tolerances","geometry","pcurves","deviations"};
        std::array<Digest,names.size()> groups;
        QByteArray fingerprints;
        fingerprints.reserve(qsizetype(shapes_.Extent())*32);
        counts_.shapes += shapes_.Extent();
        for (int i=1; i<=shapes_.Extent(); ++i) {
            const auto& s = shapes_(i);
            ShapeData data;
            auto& t = data.topology;
            t.word(s.ShapeType());
            t.word(identities_.Add(s.Located({})));
            t.word(s.Orientation());
            t.location(s.Location());
            t.word(s.Closed());
            t.word(s.Infinite());
            t.word(s.Convex());
            t.word(s.Orientable());
            for (TopoDS_Iterator child(s); child.More(); child.Next()) {
                const int index = shapes_.FindIndex(child.Value());
                require(index>0, "unmapped_member");
                t.word(index);
                t.word(child.Value().Orientation());
            }
            switch (s.ShapeType()) {
            case TopAbs_VERTEX: vertex(data,s); break;
            case TopAbs_EDGE: edge(data,TopoDS::Edge(s)); break;
            case TopAbs_FACE: face(data,TopoDS::Face(s)); break;
            default: break;
            }
            Digest row;
            const auto values = data.values();
            for (size_t k=0; k<names.size(); ++k) {
                groups[k].bytes(values[k]);
                row.bytes(values[k]);
            }
            fingerprints += row.raw();
        }
        QJsonObject result{{"size", shapes_.Extent()},
                           {"members",QString::fromLatin1(fingerprints.toBase64())}};
        for (size_t k=0; k<names.size(); ++k)
            result.insert(QLatin1String(names[k]), groups[k].hex());
        return result;
    }
};

QString modeName(MeasureMode mode) {
    switch (mode) {
    case MeasureMode::VertexDistance: return "vertexDistance";
    case MeasureMode::EdgeLength: return "edgeLength";
    case MeasureMode::Diameter: return "diameter";
    case MeasureMode::CenterDistance: return "centerDistance";
    case MeasureMode::PointPlane: return "pointPlane";
    case MeasureMode::PlaneDistance: return "planeDistance";
    case MeasureMode::PlaneAngle: return "planeAngle";
    case MeasureMode::Bounds: return "bounds";
    case MeasureMode::Minimum: return "minimum";
    case MeasureMode::PointLine: return "pointLine";
    case MeasureMode::ArcLength: return "arcLength";
    case MeasureMode::SurfaceInfo: return "surfaceInfo";
    case MeasureMode::AxisDistance: return "axisDistance";
    }
    throw Failure{"unknown_mode"};
}

void record(Digest& hash, Counts& counts, const Measurement& m) {
    hash.word(int(m.mode));
    hash.word(m.ok());
    hash.string(m.category);
    hash.string(m.error);
    hash.string(m.note);
    if (!m.ok()) {
        ++counts.rejected;
        ++counts.failures[modeName(m.mode)];
        return;
    }
    ++counts.accepted;
    ++counts.successes[modeName(m.mode)];
    for (double value : {m.value,m.radius,m.diameterA,m.diameterB}) {
        hash.word(!std::isnan(value));
        if (!std::isnan(value)) hash.real(value);
    }
    for (double value : m.delta) hash.real(value);
    for (double value : m.bounds.min) hash.real(value);
    for (double value : m.bounds.max) hash.real(value);
    hash.point(m.a);
    hash.point(m.b);
}

// Membership is exhaustive. Exercise the production measurement path on
// deterministic representatives, avoiding a quadratic owner search per part.
struct Selection {
    int point=0, nextPoint=0, edge=0, nextEdge=0, line=0;
    int circle=0, nextCircle=0, cylinder=0, plane=0, nextPlane=0;
    int deniedPoint=0, deniedEdge=0, deniedFace=0;
    void consider(const TopoDS_Shape& s, int i, bool usable) {
        auto pair = [i](int& first, int& second) {
            if (!first) first=i;
            else if (!second) second=i;
        };
        if (!usable) {
            if (s.ShapeType()==TopAbs_VERTEX && !deniedPoint) deniedPoint=i;
            if (s.ShapeType()==TopAbs_EDGE && !deniedEdge) deniedEdge=i;
            if (s.ShapeType()==TopAbs_FACE && !deniedFace) deniedFace=i;
            return;
        }
        if (s.ShapeType()==TopAbs_VERTEX) pair(point,nextPoint);
        if (s.ShapeType()==TopAbs_FACE) {
            if (!nextPlane && matchesSupport(s, FaceUse::Plane)) pair(plane,nextPlane);
            if (!cylinder && matchesSupport(s, FaceUse::Cylinder)) cylinder=i;
        }
        if (s.ShapeType()==TopAbs_EDGE && !BRep_Tool::Degenerated(TopoDS::Edge(s))) {
            pair(edge,nextEdge);
            if (!nextCircle && circleRadius(s)) pair(circle,nextCircle);
            if (!line && segmentMidpoint(s)) line=i;
        }
    }
    QString exercise(const Document& doc, int node, const Members& members,
                     Counts& counts, Entity& previous) const {
        using M = MeasureMode;
        Digest h;
        auto entity = [&](int i) {
            return i ? Entity{doc.generation,node,members(i)} : Entity{};
        };
        auto probe = [&](M mode, int a, int b=0) {
            if (!a) return;
            h.word(a);
            h.word(b);
            record(h,counts,measure(doc,mode,entity(a),entity(b)));
        };
        record(h,counts,measureBounds(doc,{node}));
        probe(M::EdgeLength,line ? line : edge);
        probe(M::Diameter,circle);
        probe(M::Diameter,cylinder);
        if (nextPoint) probe(M::VertexDistance,point,nextPoint);
        if (nextCircle) probe(M::CenterDistance,circle,nextCircle);
        if (point && plane) probe(M::PointPlane,point,plane);
        if (point && line) probe(M::PointLine,point,line);
        if (nextPlane) {
            probe(M::PlaneAngle,plane,nextPlane);
            probe(M::PlaneDistance,plane,nextPlane);
        }
        if (nextEdge) probe(M::Minimum,edge,nextEdge);
        if (point) {
            if (previous.valid()) {
                h.word(previous.node);
                h.word(point);
                record(h,counts,measure(doc,M::VertexDistance,previous,entity(point)));
            }
            previous = entity(point);
        }
        // Use type-compatible operations even for denied targets to detect
        // accidentally permitting the geometry in an incomplete document.
        for (auto [index,mode] : {std::pair{deniedPoint,M::VertexDistance},
                                  std::pair{deniedEdge,M::EdgeLength},
                                  std::pair{deniedFace,M::Minimum}}) {
            if (!index) continue;
            h.word(index);
            h.word(int(mode));
            const auto error = validateInput(doc,mode,entity(index),false);
            h.string(error);
            require(!error.isEmpty(), "permission_bypass");
            ++counts.deniedProbes;
        }
        return h.hex();
    }
};

QJsonObject snapshot(const Document& doc) {
    Counts counts;
    Digest units, state, warnings, bounds;
    units.string(doc.sourceFormat);
    units.string(doc.sourceUnit);
    units.string(doc.internalUnit);
    for (auto it=doc.contextToMm.cbegin(); it!=doc.contextToMm.cend(); ++it) {
        units.word(it.key());
        units.real(it.value());
    }
    state.word(doc.complete);
    state.word(doc.partialMeasurement);
    state.word(doc.canMeasure());
    state.word(doc.solids);
    state.word(bool(doc.recovery));
    if (doc.recovery) {
        const auto& r = *doc.recovery;
        for (int n : {r.wrongReferences,r.missingCurves,r.badFaces,r.solids,r.openShells,
                      r.candidates,r.submitted,r.retained,r.affectedInstances}) state.word(n);
    }
    for (const auto& message : doc.warnings) warnings.string(message);

    Members roots;
    QJsonArray graphs, nodes;
    QSet<QString> leafDefinitions;
    Entity previous;
    for (int i=0; i<doc.nodes.size(); ++i) {
        const auto& node = doc.nodes[i];
        Digest tree, transforms, access, styles;
        tree.word(node.parent);
        tree.string(node.id);
        tree.string(node.definitionId);
        tree.string(node.name);
        transforms.location(node.localToParent);
        transforms.location(node.localToWorld);
        styles.word(bool(node.color));
        if (node.color) styles.color(*node.color);
        access.word(node.geometryOmitted);
        access.word(int(doc.stepAccess(node)));
        QJsonObject instance{{"assembly",tree.hex()},{"parent",node.parent}};
        if (!node.shape.IsNull()) {
            ++counts.leaves;
            leafDefinitions.insert(node.definitionId);
            // Compare each actual TShape graph once, and each placement
            // separately. Do not assume identical definition labels imply
            // identical geometry, particularly for split preview bodies.
            const auto root = node.shape.Located({});
            const int graph = roots.Add(root);
            if (graph>graphs.size()) graphs.append(Definition(counts).inspect(root));
            instance.insert("graph",graph);
            transforms.word(node.shape.Orientation());
            transforms.location(node.shape.Location());
            Members members;
            TopExp::MapShapes(node.shape,members);
            require(graphs[graph-1].toObject()["size"].toInt()==members.Extent(), "placement_alias");
            for (const auto& style : node.subshapeColors) {
                const int index = members.FindIndex(style.shape);
                require(index>0, "unmapped_style");
                styles.word(index);
                styles.word(style.shape.Orientation());
                styles.color(style.color);
            }
            const auto& allowed = node.measurementGeometry;
            const auto& supports = node.analyticSupports;
            access.word(bool(allowed));
            access.word(bool(supports));
            Selection selection;
            int listed=0, supportCount=0;
            for (int n=1; n<=members.Extent(); ++n) {
                const auto& s = members(n);
                const bool permitted = !allowed || allowed->Contains(s);
                const bool support = supports && supports->Contains(s);
                if (permitted) ++listed;
                if (support) ++supportCount;
                access.word(permitted);
                access.word(support);
                if (s.ShapeType()!=TopAbs_VERTEX && s.ShapeType()!=TopAbs_EDGE &&
                    s.ShapeType()!=TopAbs_FACE && s.ShapeType()!=TopAbs_SOLID) continue;
                const bool usable = doc.stepAccess(node)!=StepAccess::Preview && permitted;
                if (usable) ++counts.allowed;
                else ++counts.denied;
                selection.consider(s,n,usable);
            }
            require((!allowed || listed==allowed->Extent()) &&
                    (!supports || supportCount==supports->Extent()), "unmapped_permission");
            instance.insert("measurements",selection.exercise(doc,i,members,counts,previous));
        }
        instance.insert("placement",transforms.hex());
        instance.insert("permissions",access.hex());
        instance.insert("style",styles.hex());
        nodes.append(instance);
    }
    require(counts.leaves>0, "empty_document");
    record(bounds,counts,measure(doc,MeasureMode::Bounds));
    QJsonObject summary = counts.json();
    summary.insert("leafDefinitions",leafDefinitions.size());
    summary.insert("graphs",graphs.size());
    summary.insert("nodes",nodes.size());
    summary.insert("complete",doc.complete);
    summary.insert("partialMeasurement",doc.partialMeasurement);
    return {{"schema",1},{"summary",summary},{"units",units.hex()},{"state",state.hex()},
            {"diagnostics",warnings.hex()},{"bounds",bounds.hex()},
            {"nodes",nodes},{"graphs",graphs}};
}

QString sourceHash(const QString& path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    require(file.open(QIODevice::ReadOnly) && hash.addData(&file), "read_failed");
    return QString::fromLatin1(hash.result().toHex());
}

QJsonObject capture(const QString& path) {
    require(isLocalPath(path) && QFileInfo(path).isFile(), "invalid_file");
    const QFileInfo info(path);
    const auto ext = info.suffix().toLower();
    require(ext=="step" || ext=="stp", "not_step");
    const auto budget = checkImportBudget(systemMemory(),ext,info.size());
    const auto digest = sourceHash(path);
    // Follow ModelWindows' admission thresholds without SessionImporter,
    // excluding both process-local snapshots and the disk cache.
    ImportResult result;
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    if (info.size() >= guardedStepBytes) {
        ImportPolicy policy(systemMemory,systemPressure,[]{return false;},[](QString){});
        require(policy.admit(path,!budget.isEmpty()),"budget_rejected");
        result = importStep(path,1,{}, {},&policy);
        require(!policy.stopped(),"budget_stopped");
    } else
#endif
    {
        require(budget.isEmpty(),"budget_rejected");
        result = importStep(path,1);
    }
    require(result.document!=nullptr, "import_failed");
#ifdef Q_OS_WIN
    const auto& doc = *result.document;
    require(doc.guardedDisplay == (info.size() >= guardedStepBytes), "guard_mismatch");
    require(checkDisplayBudget(systemMemory(),doc.displayTriangleCount,doc.displayFaceCount,
                               doc.nodes.size()).isEmpty(), "display_budget_rejected");
    require(!doc.guardedDisplay || systemPressure() == Pressure::Normal, "display_pressure");
#endif
    const auto& stats = result.document->stepTimings;
    require(!stats.reused && !stats.diskHit, "cache_hit");
    require(digest==sourceHash(path), "source_changed");
    auto report = snapshot(*result.document);
    report.insert("source",digest);
    return report;
}

// Omit all report values and untrusted baseline keys from the diff.
// Nodes, graphs and topology members are one-based in diagnostics.
QJsonObject compare(const QJsonObject& before, const QJsonObject& after) {
    QJsonObject changes;
    if (before==after) return changes;
    for (const auto& group : {"source","summary","units","state","diagnostics","bounds"}) {
        if (before[group]!=after[group]) changes.insert(group,true);
    }
    for (const auto& table : {"nodes","graphs"}) {
        const auto a=before[table].toArray(), b=after[table].toArray();
        QJsonArray examples;
        int changed=0;
        for (int i=0; i<std::max(a.size(),b.size()); ++i) {
            if (a.at(i)==b.at(i)) continue;
            ++changed;
            if (examples.size()==12) continue;
            QJsonObject row{{"index",i+1}};
            const auto old=a.at(i).toObject(), now=b.at(i).toObject();
            if (old.isEmpty() || now.isEmpty()) {
                row.insert("missing",true);
            } else {
                for (auto it=now.begin(); it!=now.end(); ++it) {
                    if (old[it.key()]==it.value()) continue;
                    if (it.key()!="members") {
                        row.insert(it.key(),true);
                        continue;
                    }
                    const auto left=QByteArray::fromBase64(old["members"].toString().toLatin1());
                    const auto right=QByteArray::fromBase64(now["members"].toString().toLatin1());
                    QJsonArray indices;
                    int different=0;
                    for (qsizetype offset=0; offset<std::max(left.size(),right.size()); offset+=32) {
                        if (QByteArrayView(left).mid(offset,32)==QByteArrayView(right).mid(offset,32))
                            continue;
                        ++different;
                        if (indices.size()<12) indices.append(offset/32+1);
                    }
                    row.insert("changedMembers",different);
                    row.insert("firstMembers",indices);
                }
            }
            examples.append(row);
        }
        if (changed) changes.insert(table,QJsonObject{{"changed",changed},{"examples",examples}});
    }
    if (changes.isEmpty()) changes.insert("format",true);
    return changes;
}

void selfTest(const QString& dir) {
    const auto f01 = QDir(dir).filePath("F01_mount.step");
    const auto a = capture(f01);
    const auto b = QJsonDocument::fromJson(QJsonDocument(capture(f01)).toJson()).object();
    require(compare(a,b).isEmpty() && a["summary"].toObject()["successfulProbes"].toInt()>1,
            "unstable_import");
    const auto platform = capture(QDir(dir).filePath("F02_platform.stp"));
    const auto summary = platform["summary"].toObject();
    require(summary["graphs"].toInt()==2 && summary["leaves"].toInt()==3, "instances");

    // Mutate only an independent synthetic shape, never the imported document.
    Document doc;
    doc.sourceUnit = "mm";
    doc.nodes.resize(1);
    auto& n=doc.nodes[0];
    n.shape=BRepPrimAPI_MakeCylinder(5,12).Shape();
    n.name="do-not-print";
    const auto baseline=snapshot(doc);
    require(!QJsonDocument(baseline).toJson().contains("do-not-print"),"identifier_leak");
    BRepMesh_IncrementalMesh mesh(n.shape,0.08);
    require(mesh.IsDone() && compare(baseline,snapshot(doc)).isEmpty(),"mesh_sensitive");
    const auto detected = [&](const char* table,const char* group) {
        return compare(baseline,snapshot(doc))[table].toObject()["examples"].toArray()
            .at(0).toObject()[group].toBool();
    };
    gp_Trsf translation;
    translation.SetTranslation(gp_Vec(0,0,1));
    n.localToParent=TopLoc_Location(translation);
    require(detected("nodes","placement"),"missed_placement");
    n.localToParent={};
    n.measurementGeometry=std::make_shared<TopTools_MapOfShape>();
    require(detected("nodes","permissions") && detected("nodes","measurements"),"missed_permissions");
    n.measurementGeometry.reset();
    for (TopExp_Explorer it(n.shape,TopAbs_EDGE); it.More(); it.Next()) {
        const auto e=Handle(BRep_TEdge)::DownCast(it.Current().TShape());
        for (const auto& r : e->Curves()) {
            const auto seam=Handle(BRep_CurveOnClosedSurface)::DownCast(r);
            if (!seam) continue;
            const double tol=e->Tolerance();
            e->Tolerance(std::nextafter(tol,1.));
            require(detected("graphs","tolerances"),"missed_tolerance");
            e->Tolerance(tol);
            auto pc=Handle(Geom2d_Curve)::DownCast(seam->PCurve2()->Copy());
            pc->Translate(gp_Vec2d(1.e-5,0));
            seam->PCurve2(pc);
            require(detected("graphs","pcurves") && detected("graphs","deviations"),
                    "missed_second_side");
            return;
        }
    }
    throw Failure{"no_seam"};
}

int report(const QJsonObject& json, int code) {
    const auto data=QJsonDocument(json).toJson(QJsonDocument::Compact);
    std::cout << data.constData() << std::endl;
    return code;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc,argv);
    Message::DefaultMessenger()->ChangePrinters().Clear();
    QCommandLineParser p;
    p.addHelpOption();
    p.addOptions({{"model","Import a STEP file without reading or populating caches.","path"},
                  {"out","Write an anonymous JSON snapshot.","report.json"},
                  {"compare","Compare against a snapshot from the same source.","baseline.json"},
                  {"self-test","Run synthetic regression checks.","fixtures"}});
    try {
        require(p.parse(app.arguments()) && p.positionalArguments().isEmpty(),"usage");
        if (p.isSet("help")) p.showHelp();
        if (p.isSet("self-test")) {
            require(!p.isSet("model") && !p.isSet("out") && !p.isSet("compare"),"usage");
            selfTest(p.value("self-test"));
            return report({{"selfTest",true}},0);
        }
        const auto path=p.value("model"), output=p.value("out"), baseline=p.value("compare");
        require(!path.isEmpty() && (!output.isEmpty() || !baseline.isEmpty()),"usage");
        if (!output.isEmpty())
            require(isLocalPath(output) && QFileInfo(output).suffix().toLower()=="json" &&
                    QFileInfo(output)!=QFileInfo(path) &&
                    (baseline.isEmpty() || QFileInfo(output)!=QFileInfo(baseline)),"invalid_output");
        QJsonObject reference;
        if (!baseline.isEmpty()) {
            QFile file(baseline);
            require(isLocalPath(baseline) && file.open(QIODevice::ReadOnly),"read_baseline");
            reference=QJsonDocument::fromJson(file.readAll()).object();
            require(reference["schema"].toInt()==1 && reference["source"].toString().size()==64 &&
                    !reference["graphs"].toArray().isEmpty() && !reference["nodes"].toArray().isEmpty(),
                    "invalid_baseline");
        }
        const auto current=capture(path);
        if (!output.isEmpty()) {
            QSaveFile file(output);
            const auto data=QJsonDocument(current).toJson(QJsonDocument::Compact);
            require(file.open(QIODevice::WriteOnly) &&
                    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) &&
                    file.write(data)==data.size() && file.commit(),"write_failed");
        }
        QJsonObject result{{"summary",current["summary"]},{"cached",false}};
        if (!reference.isEmpty()) {
            const auto changes=compare(reference,current);
            result.insert("equivalent",changes.isEmpty());
            result.insert("differences",changes);
            return report(result,changes.isEmpty()?0:1);
        }
        return report(result,0);
    } catch (const Failure& error) {
        return report({{"error",error.reason}},2);
    } catch (const Standard_Failure&) {
        return report({{"error","kernel_exception"}},2);
    } catch (const std::exception&) {
        return report({{"error","verification_failed"}},2);
    }
}
