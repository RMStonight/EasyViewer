// Developer-only probe. No automatic model discovery, export or path logging.
#include "cad/GlbExport.h"
#include "cad/Import.h"
#include "cad/Measure.h"
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <iostream>

using namespace rcv;

namespace {
int fail(const QString& error) {
    std::cerr << error.toStdString() << '\n';
    return 1;
}

bool same(const Bounds& a, const Bounds& b) {
    for (int k = 0; k < 3; ++k) {
        if (std::abs(a.max[k] - b.max[k]) > .05 || std::abs(a.min[k] - b.min[k]) > .05)
            return false;
    }
    return true;
}

bool roundTrip(const Document& original, const QString& out) {
    const auto result = importModel(out, original.generation + 1);
    if (!result.document) return false;
    const auto& doc = *result.document;
    if (doc.sourceFormat != "GLB" || !doc.meshOnly() || doc.complete != original.complete ||
        doc.canMeasure() != original.canMeasure() || doc.nodes.size() != original.nodes.size() ||
        doc.displayTriangleCount != original.displayTriangleCount || !same(doc.bounds, original.bounds))
        return false;
    for (int i = 1; i < doc.nodes.size(); ++i) {
        const auto& a = original.nodes[i];
        const auto& b = doc.nodes[i];
        if (a.parent != b.parent || a.name != b.name || a.geometryOmitted != b.geometryOmitted ||
            a.displayTriangleCount != b.displayTriangleCount || !same(a.bounds, b.bounds)) return false;
    }
    return true;
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser args;
    args.addHelpOption();
    args.addOption({"model", "Local SLDPRT to inspect", "file"});
    args.addOption({"bodies", "Include ordinal, triangle count and omission flag in local JSON"});
    args.addOption({"glb", "Explicitly export even a partial mesh to a new local GLB and read it back", "file"});
    args.process(app);
    const auto path = args.value("model");
    if (QFileInfo(path).suffix().compare("sldprt", Qt::CaseInsensitive)) return fail("Expected --model <part.sldprt>");
    QElapsedTimer time;
    time.start();
    const auto result = importModel(path, 1);
    if (!result.document) return fail(result.error);
    const auto elapsed = time.nsecsElapsed();
    const auto memory = systemMemory();
    const auto& doc = *result.document;
    if (!doc.sldprt || !doc.meshOnly() || doc.canMeasure() != doc.complete ||
        doc.partialMeasurement || doc.solids || doc.nodes.size() < 2) return fail("Unexpected document");
    const auto& info = *doc.sldprt;
    const auto& s = info.stats;
    const Entity first{doc.generation, 1, doc.nodes.at(1).shape};
    const auto box = measure(doc, MeasureMode::Bounds);
    if (measure(doc, MeasureMode::Minimum, first, first).ok() || box.ok() != doc.complete ||
        (box.ok() && box.category != "mesh_approx")) return fail("Unexpected measurement permission");
    QJsonObject report{
        {"version", info.version}, {"bodies", s.bodies}, {"faces", s.faces}, {"strips", s.strips},
        {"vertices", s.vertices}, {"declared", s.triangles}, {"submitted", doc.displayTriangleCount},
        {"omittedFaces", s.omittedFaces}, {"omittedTriangles", s.omittedTriangles},
        {"degenerate", s.degenerate}, {"opposed", s.opposed}, {"emptyBodies", s.emptyBodies},
        {"emptyFaces", s.emptyFaces}, {"mixedBodies", s.mixedBodies}, {"drawnBodies", doc.displayFaceCount},
        {"complete", doc.complete}, {"boundsAllowed", box.ok()}, {"containerMs", info.containerNs / 1.e6},
        {"decodeMs", info.decodeNs / 1.e6}, {"meshMs", info.meshNs / 1.e6}, {"verifyMs", info.verifyNs / 1.e6},
        {"totalMs", elapsed / 1.e6}, {"footprintPeak", qint64(memory.footprintPeak)}, {"rssPeak", qint64(memory.rssPeak)}
    };
    if (args.isSet("bodies")) {
        QJsonArray rows;
        for (const auto& body : doc.nodes) {
            if (body.shape.IsNull()) continue;
            rows.append(QJsonArray{body.id.section('/', -1).toInt(), body.displayTriangleCount, body.geometryOmitted});
        }
        report["rows"] = rows;
    }
    if (args.isSet("glb")) {
        const auto out = args.value("glb");
        if (QFileInfo(out).suffix().compare("glb", Qt::CaseInsensitive)) return fail("Expected new .glb");
        const auto error = exportGlb(doc, out, false);
        if (!error.isEmpty()) return fail(error);
        if (!roundTrip(doc, out)) return fail("GLB round trip failed");
        report["glbVerified"] = true;
    }
    std::cout << QJsonDocument(report).toJson(QJsonDocument::Compact).toStdString() << '\n';
    return 0;
}
