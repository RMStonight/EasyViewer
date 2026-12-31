#include "SldprtFixture.h"
#include "SldprtMeshFixture.h"
#include "cad/Construction.h"
#include "cad/GlbExport.h"
#include "cad/Import.h"
#include "core/ImportPolicy.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <BRep_Tool.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace rcv;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

void closeTo(double value, double target) {
    require(std::abs(value - target) < .05, "mesh bounds (mm)");
}

void permissions(const Document& doc, bool partial) {
    require(doc.meshOnly() && !doc.partialMeasurement && doc.complete != partial &&
            doc.canMeasure() != partial, "mesh permissions");
    const Entity face{doc.generation, 1, doc.nodes.at(1).shape};
    for (auto mode : {MeasureMode::VertexDistance, MeasureMode::EdgeLength, MeasureMode::Diameter,
                      MeasureMode::CenterDistance, MeasureMode::PointPlane, MeasureMode::PlaneDistance,
                      MeasureMode::PlaneAngle, MeasureMode::Minimum, MeasureMode::PointLine}) {
        require(!validateInput(doc, mode, face, false).isEmpty() && !measure(doc, mode, face, face).ok(),
                "mesh unlocked an exact tool");
    }
    auto guide = face;
    guide.snap = SnapKind::TangentPlane;
    require(!validateGuide(doc, guide).isEmpty(), "guide allowed");
    const auto whole = measure(doc, MeasureMode::Bounds);
    const auto part = measureBounds(doc, {1});
    const auto estimate = estimateDisplayBounds(doc, {1,2});
    if (partial) {
        require(!whole.ok() && !part.ok() && !estimate.ok(), "partial mesh reported dimensions");
    } else {
        require(whole.ok() && whole.category == "mesh_approx" && part.ok() &&
                part.category == "mesh_approx", "missing approximate bounds");
        closeTo(whole.bounds.span(0), 95);
        closeTo(whole.bounds.span(1), 37);
        closeTo(whole.bounds.span(2), 35);
        closeTo(part.bounds.span(0), 40);
    }
}

void rejectUnusable(const QTemporaryDir& dir) {
    using namespace sldtest::mesh_detail;
    const auto check = [&](const QString& name, const QByteArray& display, ImportError code) {
        QFile file(dir.filePath(name + ".sldprt"));
        const auto data = sldtest::container(display);
        require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(data) == data.size(),
                "write rejected fixture");
        file.close();
        const auto result = importModel(file.fileName(), 70);
        require(!result.document && !result.cancelled && result.code == code && !result.error.isEmpty(),
                "invalid mesh was published or classified incorrectly");
    };
    check("empty", Writer{}.write({Group{Face{}}}), ImportError::EmptyModel);
    // Valid container and CRC. The trailing table fails after all bodies were built.
    check("trailing", sldtest::mesh() + "extra", ImportError::InvalidInput);
    auto unknown = sldtest::mesh();
    qToLittleEndian<quint64>(0, unknown.data() + 88);
    check("scale", unknown, ImportError::UnitUnknown);
}

void testDocument(const QTemporaryDir& dir, bool partial, int version) {
    const auto path = dir.filePath(QString::number(version) + (partial ? "空组 测试.sLdPrT" : "三维 零件.SLDPRT"));
    const auto bytes = sldtest::container(sldtest::mesh(partial, version), version);
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size(), "input");
    file.close();
    const auto loaded = importModel(path, 71);
    if (!loaded.document) throw std::runtime_error(loaded.error.toStdString());
    const auto& doc = *loaded.document;
    require(doc.sldprt && doc.sldprt->version == version && !doc.hasSldprtIndex() &&
            !doc.sldprt->saved.isEmpty(), "geometry verification gate");
    require(doc.sldprt && doc.generation == 71 && doc.sourceFormat == "SLDPRT" &&
            doc.sourceUnit == "m" && doc.internalUnit == "mm" && !doc.solids && !doc.xde, "identity");
    const auto& info = *doc.sldprt;
    require(info.stats.bodies == (partial ? 3 : 2) && info.stats.faces == (partial ? 14 : 12) &&
            info.stats.emptyFaces == (partial ? 2 : 0) && doc.nodes.size() == 3 &&
            doc.displayTriangleCount == 24 && doc.displayFaceCount == 2, "coverage");
    require(doc.nodes.at(0).shape.IsNull() && doc.nodes.at(0).parent == -1 &&
            doc.nodes.at(2).geometryOmitted == partial && !doc.nodes.at(1).geometryOmitted, "empty ownership");
    if (partial)
        require(info.emptyOrdinals == QVector<int>{2} && info.partialOrdinals == QVector<int>{3} &&
                doc.nodes.at(2).id.endsWith("/3"), "lost source ordinal");
    for (int i : {1, 2}) {
        const auto& leaf = doc.nodes.at(i);
        require(leaf.parent == 0 && leaf.localToWorld.IsIdentity() && leaf.localToParent.IsIdentity() &&
                !leaf.measurementGeometry && !leaf.analyticSupports && leaf.shape.ShapeType() == TopAbs_FACE,
                "placement or topology");
        const auto& face = TopoDS::Face(leaf.shape);
        TopLoc_Location loc;
        const auto& tri = BRep_Tool::Triangulation(face, loc);
        require(!BRep_Tool::IsGeometric(face) && loc.IsIdentity() && !tri.IsNull() && tri->HasNormals() &&
                tri->NbTriangles() == 12 && leaf.displayTriangleCount == 12, "mesh missing");
    }
    closeTo(doc.bounds.min[0], -60);
    closeTo(doc.bounds.max[0], 35);
    closeTo(doc.nodes.at(2).bounds.min[2], 20);
    permissions(doc, partial);

    // Test both public dispatches, including the serial queue's monitored path.
    SessionImporter session(0);
    auto room = [] { return MemorySample{16ull<<30, 10ull<<30, 128ull<<20}; };
    auto stop = [] { return false; };
    auto pressure = [] { return Pressure::Normal; };
    auto report = [](QString) {};
    ImportPolicy policy(room, pressure, stop, report);
    require(policy.begin(), "test budget");
    const auto next = session.read(path, 72, stop, report, &policy);
    require(next.document && next.document->guardedDisplay && !next.document->stepTimings.reused &&
            !next.document->stepTimings.diskHit && next.document->generation == 72, "session published stale cache");
    bool cancel = false;
    const auto cancelled = session(path, 73, [&] { return cancel; },
                                   [&](QString stage) { cancel = stage.contains("复核"); });
    require(!cancelled.document && cancelled.cancelled && cancelled.code == ImportError::Cancelled,
            "cancel during final verification");
    ImportPolicy blocked(room, [] { return Pressure::Critical; }, stop, report);
    require(!blocked.begin(), "critical pressure");
    const auto refused = session.read(path, 74, stop, report, &blocked);
    require(!refused.document && refused.code == ImportError::ResourceLimit && !refused.cancelled, "budget rejection");

    const auto out = dir.filePath(QString::number(version) + (partial ? "部分.glb" : "完整.glb"));
    require(exportGlb(doc, out, false).isEmpty(), "export");
    require(!exportGlb(doc, out, false).isEmpty() && !exportGlb(doc, dir.path(), false).isEmpty(),
            "overwrite or directory allowed");
    const auto result = importModel(out, 75);
    require(result.document && result.document->sourceFormat == "GLB" && !result.document->sldprt &&
            result.document->displayTriangleCount == doc.displayTriangleCount &&
            result.document->nodes.size() == doc.nodes.size() &&
            result.document->nodes.at(2).geometryOmitted == partial, "round trip lost partial flag");
    permissions(*result.document, partial);
    if (partial) require(result.document->warnings.join(' ').contains("2 个空面"), "omission summary missing");
    require(file.open(QIODevice::ReadOnly) && file.readAll() == bytes, "input changed");
}
} // namespace

int main(int argc, char** argv) try {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    require(dir.isValid(), "temp directory");
    rejectUnusable(dir);
    for (const auto version : {11000, 18000}) {
        testDocument(dir, false, version);
        testDocument(dir, true, version);
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
