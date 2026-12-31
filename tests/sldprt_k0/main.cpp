#include "Neutral.h"
#include "History.h"
#include "Placement.h"
#include "Rebuild.h"
#include "../SldprtReference.h"
#include "Accuracy.h"
#include "cad/SldprtContainer.h"
#include "cad/SldprtDisplay.h"
#include "cad/SldprtImport.h"
#include "cad/SldprtIndex.h"
#include "core/ImportPolicy.h"

#include <QCoreApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

namespace k0 {
using namespace rcv;
using namespace rcv::sldprt;

using namespace rcv::sldprt::neutral;

struct Display {
    QVector<Body::SavedFace> records;
    QVector<std::array<double, 3>> points;
};

// Compare the selectable, lazily created geometry with a second read of
// the original definitions. Reconstructed face edges never enter this path.
struct IndexAudit {
    DocumentPtr document;
    QHash<quint32, int> nodes;
    int circles = 0, cylinders = 0;

    void load(const QString& path, const Payload& source) {
        const auto preview = importSldprt(path, 1).document;
        check(preview && preview->sldprt && preview->sldprt->source.digest == source.digest,
              "different display source");
        for (const auto& saved : preview->sldprt->saved) nodes.insert(saved.id, saved.node);
        ImportPolicy policy(systemMemory, systemPressure, [] { return false; }, [](QString) {});
        const auto result = indexSldprt(path, *preview, policy);
        if (result.code == ImportError::ResourceLimit)
            throw std::runtime_error("index memory policy unavailable or exceeded");
        document = result.document;
        check(document && document->hasSldprtIndex(), "no verified index");
    }

    void inspect(const xt::Geometry& graph, int face, int node, int row) {
        const auto& features = document->sldprt->index->nodes.at(node).at(row).features;
        QSet<int> visited;
        const auto refs = Rebuild::circleRefs(graph, face, visited);
        for (int i = 0; i < features.size(); ++i) {
            const auto& f = features.at(i);
            if (f.kind != Kind::Circle && f.kind != Kind::Cylinder) continue;
            const auto e = entity(*document, node, row, i, SnapKind::Original);
            check(owns(*document, e), "unbound round feature");
            const auto m = measure(*document, MeasureMode::Diameter, e);
            check(m.ok() && m.category == "analytic", "diameter not measured");
            if (f.kind == Kind::Circle) {
                const int curveId = graph.get(f.source, 16).ref(6);
                const auto& curve = graph.get(curveId);
                const int basis = curve.type == 133 ? curve.ref(7) : curveId;
                const BRepAdaptor_Curve edge(TopoDS::Edge(e.shape));
                check(refs.contains(basis) && edge.GetType() == GeomAbs_Circle &&
                      Rebuild::matches(graph, graph.get(basis, 31), edge.Circle().Axis(), m.value),
                      "indexed circle disagrees with source loop");
                ++circles;
            } else {
                const auto& support = graph.get(graph.get(face, 14).ref(7), 51);
                const BRepAdaptor_Surface surface(TopoDS::Face(e.shape));
                check(f.source == face && surface.GetType() == GeomAbs_Cylinder &&
                      Rebuild::matches(graph, support, surface.Cylinder().Axis(), m.value),
                      "indexed cylinder disagrees with source face");
                ++cylinders;
            }
        }
    }
};

QJsonObject run(const QString& path, bool rebuild, bool verifyRound, bool verifyGeometry,
                const QString& referencePath) {
    const Context ctx{};
    auto src = readContainer(path, ctx);
    IndexAudit audit;
    Accuracy accuracy;
    const bool useIndex = verifyRound || verifyGeometry || !referencePath.isEmpty();
    if (useIndex) audit.load(path, src);
    const auto streams = readGeometryStreams(path, src, ctx);
    checkConfiguration(streams);
    QByteArray version;
    const auto history = inspectHistory(streams.partition, streams.ghost, &version, ctx, src.version);
    QHash<quint32, Display> displays;
    DisplayStats stats;
    readDisplay(src.display, src.version, ctx, stats, [&](Body&& body) {
        check(!displays.contains(body.displayId), "duplicate display identity");
        displays.insert(body.displayId, Display{std::move(body.records), std::move(body.vertices)});
    }, true);
    src.display.clear();
    int bodies = 0, faces = 0, missing = 0;
    qint64 records = 0;
    Rebuild test;
    Placement placement;
    const std::function<bool()> stop;
    forEachBody(streams.localBodies, [&](QByteArrayView, QByteArrayView binary) {
        const auto data = decodeBody(binary, version, ctx, src.version);
        records += data.size();
        const auto id = atomId(data, src.version);
        check(displays.contains(id), "unmatched local body");
        const auto display = displays.take(id);
        const int node = audit.nodes.value(id, -1);
        if (useIndex) {
            check(audit.nodes.contains(id) && (node < 0 ? display.records.constLast().pastTriangle == 0 :
                  audit.document->sldprt->index->nodes.at(node).size() == display.records.size()),
                  "audit display mismatch");
        }
        QHash<quint32,int> nativeFaces;
        for (auto f = data.cbegin(); f != data.cend(); ++f) {
            if (f->type != 14) continue;
            const auto& shell = at(data, f->ref(6), 13);
            const int region = shell.ref(7);
            check((region || shell.ref(2)) && (!shell.ref(2) || shell.ref(2) == 1) &&
                  (!region || at(data, region, 19).ref(2) == 1), "conflicting shell ownership");
            check(f->ref(0) && !nativeFaces.contains(f->ref(0)), "face identity");
            nativeFaces.insert(f->ref(0), f.key());
        }
        const auto gaps = placement.evaluate(data, display.points);
        xt::Geometry graph(data, 1000., stop);
        if (verifyGeometry) accuracy.beginBody(*audit.document, graph);
        QSet<int> visited;
        const int oldCount = test.verified;
        for (int i = 0; i < display.records.size(); ++i) {
            const auto& row = display.records.at(i);
            const int face = nativeFaces.take(row.id);
            const auto& source = at(data, face, 14);
            if (src.version == 6000) {
                check(row.kind == 0 && row.legacyGroup && row.legacyTag, "legacy face metadata");
            } else {
                constexpr int carriers[] = {50,51,52,53,54,124,56,60,67,68};
                check(row.kind >= 4001 && row.kind <= 4010, "display carrier");
                placement.surface(row, at(data, source.ref(7), carriers[row.kind-4001]));
            }
            if (node >= 0 && verifyRound) audit.inspect(graph, face, node, i);
            if (node >= 0 && verifyGeometry) accuracy.inspect(*audit.document, graph, face, node, i, row);
            if (rebuild) test.inspect(data, graph, face, row.empty, visited, gaps.value(face));
            ++faces;
            missing += row.empty;
        }
        check(nativeFaces.empty(), "extra native faces");
        ++bodies;
        if (rebuild) {
            ++test.bodies;
            if (test.verified - oldCount == display.records.size()) ++test.completeTrims;
            if (bodies % 250 == 0) std::fprintf(stderr, "Checked %d local bodies\n", bodies);
        }
    }, ctx, src.version);
    check(displays.empty() && bodies == stats.bodies && faces == stats.faces, "unmatched display record");
    verifySource(path, src, ctx);
    QJsonObject report{{"history",history},{"bodies",bodies},{"faceMatches",faces},{"emptyFaceMatches",missing},{"records",records}};
    report["placement"] = placement.report();
    if (!referencePath.isEmpty()) {
        using namespace sldtest::reference;
        report["referencePassed"] = verify(*audit.document,read(referencePath));
    }
    if (verifyGeometry) report["geometryChecks"] = accuracy.report(*audit.document);
    if (verifyRound) {
        check(audit.circles + audit.cylinders > 0, "no indexed round features");
        report["diameterChecks"] = QJsonObject{{"circleUses",audit.circles},{"cylinderUses",audit.cylinders}};
    }
    if (rebuild) {
        check(test.verified + test.approximate + test.omitted == faces &&
              test.emptyVerified + test.emptyApprox + test.emptyOmitted == missing, "reconstruction totals");
        report["reconstruction"] = test.report();
    }
    return report;
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser flags;
    flags.addHelpOption();
    flags.addOption({"model","SLDPRT local file","path"});
    flags.addOption({"rebuild","Reconstruct individual native faces and check local measurement results"});
    flags.addOption({"verify-round","Check every indexed circle and cylinder diameter against its source"});
    flags.addOption({"verify-geometry","Check indexed primitives, topology and measurements against native geometry"});
    flags.addOption({"reference","Compare exact measurements to a local sheet of independent values","path"});
    flags.process(app);
    try {
        const auto path = flags.value("model");
        k0::check(QFileInfo(path).suffix().compare("sldprt", Qt::CaseInsensitive) == 0, "SLDPRT required");
        k0::check(!flags.isSet("reference") ||
                  (flags.values("reference").size() == 1 && !flags.value("reference").isEmpty()),
                  "one external reference sheet required");
        const auto result = k0::run(path, flags.isSet("rebuild"), flags.isSet("verify-round"),
                                    flags.isSet("verify-geometry"),flags.value("reference"));
        std::puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
        return 0;
    } catch (const rcv::sldprt::Failure&) {
        std::fputs("Invalid or unsupported container/display\n", stderr);
    } catch (const Standard_Failure&) {
        std::fputs("Inconclusive: OCCT reconstruction failure\n", stderr);
    } catch (const rcv::xt::BuildLimit&) {
        std::fputs("Inconclusive: native reconstruction limit\n", stderr);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Inconclusive: %s\n", e.what());
    }
    return 1;
}
