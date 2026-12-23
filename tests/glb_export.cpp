#include "cad/GlbExport.h"
#include "ExportChecks.h"
#include "cad/GlbImport.h"
#include "cad/Measure.h"
#include "cad/OtherImport.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtEndian>

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <IGESControl_Writer.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

using namespace rcv;

void require(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

QByteArray bytes(const QString& path) {
    QFile f(path);
    require(f.open(QIODevice::ReadOnly), "read test data");
    return f.readAll();
}

QJsonObject metadata(const QString& path) {
    const auto file = bytes(path);
    require(file.size() > 28 && file.startsWith("glTF") && file.sliced(16, 4) == "JSON"
            && qFromLittleEndian<quint32>(file.data() + 4) == 2
            && qFromLittleEndian<quint32>(file.data() + 8) == file.size(), "GLB header");
    const auto size = qFromLittleEndian<quint32>(file.data() + 12);
    require(size < file.size() - 28 && size % 4 == 0, "JSON size");
    const auto json = QJsonDocument::fromJson(file.sliced(20, size)).object();
    require(json["asset"].toObject()["generator"].toString() == "EasyViewer", "GLB generator");
    return json;
}

void save(const Document& doc, const QString& path, bool replace) {
    const auto error = exportGlb(doc, path, replace);
    if (!error.isEmpty())
        throw std::runtime_error(error.toStdString());
}

void sameBounds(const Bounds& a, const Bounds& b) {
    for (int axis = 0; axis < 3; ++axis) {
        require(std::abs(a.min[axis] - b.min[axis]) < .1 && std::abs(a.max[axis] - b.max[axis]) < .1,
                "round-trip world extent");
    }
}

DocumentPtr roundTrip(const Document& source, const QString& path) {
    const auto loaded = importGlb(path, 99);
    if (!loaded.document)
        throw std::runtime_error(loaded.error.toStdString());
    const auto& result = *loaded.document;
    require(result.sourceFormat == "GLB" && result.nodes.size() == source.nodes.size(),
            "node count or format");
    sameBounds(source.bounds, result.bounds);
    return loaded.document;
}

TopoDS_Shape rectangle(double x, double width) {
    // Give the geometry the large coordinate itself, not a node translation.
    const auto shape = BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()), x, x + width, 0., 7.).Shape();
    BRepMesh_IncrementalMesh mesher(shape, .001);
    TopLoc_Location loc;
    const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(shape), loc);
    require(mesher.IsDone() && !tri.IsNull() && tri->NbTriangles() == 2, "generated plane has no mesh");
    return shape;
}

void geometryFailures(const QString& path) {
    Document doc;
    doc.sourceUnit = "mm";
    doc.nodes.resize(1);
    auto& leaf = doc.nodes.first();
    const auto original = bytes(path);
    const auto reject = [&](const TopoDS_Shape& shape, const char* reason) {
        leaf.shape = shape;
        require(!exportGlb(doc, path, true).isEmpty(), reason);
        require(bytes(path) == original, "failed export damaged existing GLB");
    };

    const auto plane = rectangle(0., 4.);
    reject(rectangle(1.e9, 100.), "visible float32 dimension loss accepted");
    reject(rectangle(1.e9, 5.), "float32 collapse accepted");
    // The second face shares a material with one that survives quantization.
    // Its entire width disappears even though the point error is only .003 mm.
    BRep_Builder builder;
    TopoDS_Compound pair;
    builder.MakeCompound(pair);
    builder.Add(pair, plane);
    builder.Add(pair, rectangle(1.e6, .003));
    reject(pair, "narrow plane collapsed within absolute rounding budget");
}

void geometrySuccesses(const QString& path) {
    Document doc;
    doc.sourceUnit = "mm";
    doc.nodes.resize(1);
    // A displacement of .02 mm at this offset is inside the export budget.
    doc.nodes[0].shape = rectangle(1.e6 + .02, 10.);
    doc.bounds = {{1.e6 + .02, 0, 0}, {1.e6 + 10.02, 7, 0}};
    save(doc, path, false);
    roundTrip(doc, path);

    // A legitimate spherical surface has singularities at its poles.
    doc.nodes[0].shape = BRepPrimAPI_MakeSphere(13.).Shape();
    BRepMesh_IncrementalMesh mesher(doc.nodes[0].shape, .01);
    require(mesher.IsDone(), "mesh sphere");
    doc.bounds = {{-13,-13,-13}, {13,13,13}};
    save(doc, path, true);
    roundTrip(doc, path);
}

void meshExports(const QDir& fixtures, const QString& input, const QString& output) {
    // F02 uses a shared definition at two different world positions. Its
    // overall bounds alone would not detect the second block collapsing.
    const auto assembly = importGlb(input, 10).document;
    require(assembly && assembly->nodes.size() > 1, "reopen shared mesh");
    save(*assembly, output, false);
    const auto copy = roundTrip(*assembly, output);
    for (int i = 0; i < assembly->nodes.size(); ++i) {
        const auto& a = assembly->nodes[i];
        const auto& b = copy->nodes[i];
        require(a.parent == b.parent && a.name == b.name, "GLB hierarchy or names changed");
        sameBounds(a.bounds, b.bounds);
        require(!a.color || (b.color && b.color->IsEqual(*a.color)), "GLB color changed");
    }
    for (double scale : {1., 25.4, 1000.}) {
        const auto stl = importStl(fixtures.filePath("F06_mount.stl"), 11, scale).document;
        require(stl && stl->meshOnly(), "import STL for export");
        save(*stl, output, true);
        roundTrip(*stl, output);
    }
    const auto glb = importGlb(fixtures.filePath("F07_box.glb"), 12).document;
    require(glb && glb->meshOnly(), "import GLB for export");
    save(*glb, output, true);
    roundTrip(*glb, output);

    // Import bakes even very distant translations into world coordinates.
    // Storing those directly in float32 would collapse this narrow surface.
    Document distantDoc;
    distantDoc.sourceUnit = "mm";
    distantDoc.nodes.resize(1);
    auto& leaf = distantDoc.nodes.first();
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(1.e9, -2.e9, 3.e9));
    leaf.localToParent = leaf.localToWorld = TopLoc_Location(shift);
    leaf.shape = rectangle(0., .003).Moved(leaf.localToWorld);
    distantDoc.bounds = {{1.e9, -2.e9, 3.e9}, {1.e9 + .003, -2.e9 + 7., 3.e9}};
    save(distantDoc, output, true);
    const auto distant = roundTrip(distantDoc, output);
    save(*distant, output, true);
    const auto restored = roundTrip(*distant, output);
    require(std::abs(restored->bounds.span(0) - distantDoc.bounds.span(0)) < 1.e-6, "distant mesh collapsed");
}

void partialExport(const QDir& fixtures, const QDir& dir) {
    auto data = bytes(fixtures.filePath("F01_mount.step"));
    const auto edge = data.indexOf("EDGE_CURVE(");
    const auto end = data.indexOf(");", edge);
    const auto sense = data.lastIndexOf(',', end);
    const auto curve = data.lastIndexOf(',', sense - 1);
    require(edge >= 0 && curve > edge && sense > curve && end > sense, "missing source edge");
    data.replace(curve + 1, sense - curve - 1, "$");
    QFile f(dir.filePath("missing.step"));
    require(f.open(QIODevice::WriteOnly | QIODevice::NewOnly) && f.write(data) == data.size(),
            "prepare temporary partial STEP");
    f.close();
    const auto source = importStep(f.fileName(), 13).document;
    require(source && !source->complete && source->nodes.first().geometryOmitted, "partial STEP import");
    const auto output = dir.filePath("partial.glb");
    save(*source, output, false);
    const auto json = metadata(output);
    const auto assetExtras = json["asset"].toObject()["extras"].toObject();
    const auto nodeExtras = json["nodes"].toArray()[0].toObject()["extras"].toObject();
    for (const auto& extras : {assetExtras, nodeExtras})
        require(extras["easyViewerPartial"].toBool() && !extras.contains("ruinapPartial"),
                "missing or obsolete partial geometry marker");
    const auto copy = importGlb(output, 14).document;
    require(copy && copy->meshOnly() && !copy->complete && !copy->canMeasure()
            && !copy->nodes.isEmpty() && copy->nodes.first().geometryOmitted,
            "partial GLB misreported as a complete model");
    qint64 triangles = 0;
    for (TopExp_Explorer it(copy->nodes.first().shape, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location location;
        triangles += BRep_Tool::Triangulation(TopoDS::Face(it.Current()), location)->NbTriangles();
    }
    require(triangles > 0 && triangles == source->displayTriangleCount, "missing or invented triangles");
    Document extra = *source;
    extra.nodes.append(Occurrence{});
    save(extra, output, true);
    const auto empty = importGlb(output, 15).document;
    require(empty && empty->nodes.size() == source->nodes.size(), "empty leaf not ignored");
    save(*copy, output, true);
    const auto second = importGlb(output, 16).document;
    require(second && !second->complete && second->displayTriangleCount == triangles,
            "GLB re-export lost partial status");
}

void looseGeometry(const QString& path) {
    Document doc;
    doc.sourceUnit = "mm";
    doc.nodes.resize(1);
    const auto line = BRepBuilderAPI_MakeEdge(gp_Pnt(), gp_Pnt(83, 2, 3)).Shape();
    const auto point = BRepBuilderAPI_MakeVertex(gp_Pnt(45, 7, 20)).Shape();
    const auto circle = BRepBuilderAPI_MakeEdge(gp_Circ(gp::XOY(), 10.)).Shape();
    auto primitives = [&] {
        save(doc, path, true);
        return metadata(path)["meshes"].toArray()[0].toObject()["primitives"].toArray();
    };
    auto& item = doc.nodes.first();
    item.shape = point;
    doc.bounds = {{45., 7., 20.}, {45., 7., 20.}};
    require(primitives()[0].toObject()["mode"].toInt(-1) == 0, "isolated point");
    roundTrip(doc, path);
    item.shape = line;
    doc.bounds = {{0., 0., 0.}, {83., 2., 3.}};
    require(primitives()[0].toObject()["mode"].toInt(-1) == 1, "isolated line");
    roundTrip(doc, path);
    BRep_Builder builder;
    TopoDS_Compound compound;
    builder.MakeCompound(compound);
    for (const auto& s : {rectangle(0., 4.), line, point, circle})
        builder.Add(compound, s);
    item.shape = compound;
    item.subshapeColors.push_back({point, Quantity_Color(Quantity_NOC_RED)});
    const auto parts = primitives();
    require(parts.size() == 3, "mixed geometry missing");
    const auto accessors = metadata(path)["accessors"].toArray();
    int counts[5]{};
    for (const auto p : parts) {
        const auto primitive = p.toObject();
        const auto mode = primitive["mode"].toInt(-1);
        const auto pos = primitive["attributes"].toObject()["POSITION"].toInt(-1);
        require(mode >= 0 && mode <= 4 && pos >= 0 && pos < accessors.size(), "mixed accessors");
        counts[mode] = accessors[pos].toObject()["count"].toInt();
    }
    require(counts[0] == 1 && counts[1] > 8 && counts[1] % 2 == 0 && counts[4] == 4,
            "point, circle segments or face positions");
    doc.bounds = {{-10., -10., 0.}, {83., 10., 20.}};
    const auto mixed = roundTrip(doc, path);
    const auto measured = measure(*mixed, MeasureMode::Bounds);
    require(measured.ok() && measured.category == "mesh_approx", "mixed GLB not measured as a mesh");
    sameBounds(doc.bounds, measured.bounds);
    save(*mixed, path, true);
    const auto copy = roundTrip(*mixed, path);
    require(copy->nodes.first().subshapeColors.size() == 3
            && copy->nodes.first().subshapeColors.first().color.IsEqual(Quantity_Color(Quantity_NOC_RED)),
            "point material lost on re-export");

    IGESControl_Writer writer("IN", 0);
    std::ostringstream stream;
    require(writer.AddShape(circle) && writer.AddShape(line) && writer.Write(stream),
            "generate wire-only IGES");
    const auto data = QByteArray::fromStdString(stream.str());
    QFile f(path + ".igs");
    require(f.open(QFile::WriteOnly | QFile::NewOnly) && f.write(data) == data.size(), "write wire IGES");
    f.close();
    const auto wire = importIges(f.fileName(), 17).document;
    require(wire && !TopExp_Explorer(wire->nodes.first().shape, TopAbs_FACE).More(),
            "open wire-only IGES");
    save(*wire, path, true);
    roundTrip(*wire, path);
}

void largeExport(const QString& output) {
    // Exercise multiple staged blocks and instance counts beyond the GLB
    // preview budget without allocating an expanded scene.
    constexpr int n = 60000;
    Handle(Poly_Triangulation) tri = new Poly_Triangulation(3 * n, n, false);
    for (int i = 0; i < n; ++i) {
        const double x = i % 300, y = i / 300;
        tri->SetNode(3 * i + 1, {x, y, 0.});
        tri->SetNode(3 * i + 2, {x + 1., y, 0.});
        tri->SetNode(3 * i + 3, {x, y + 1., 0.});
        tri->SetTriangle(i + 1, {3 * i + 1, 3 * i + 2, 3 * i + 3});
    }
    Document doc;
    doc.sourceUnit = "mm";
    doc.bounds = {{0, 0, 0}, {300, 200, 0}};
    Occurrence leaf;
    leaf.definitionId = "part";
    leaf.shape = BRepBuilderAPI_MakeFace(gp_Pln(gp::XOY()), 0., 300., 0., 200.).Shape();
    BRep_Builder().UpdateFace(TopoDS::Face(leaf.shape), tri);
    doc.nodes.append(leaf);
    save(doc, output, false);
    const auto copy = roundTrip(doc, output);
    TopLoc_Location location;
    const auto check = BRep_Tool::Triangulation(TopoDS::Face(copy->nodes.first().shape), location);
    require(check && check->NbTriangles() == n && check->NbNodes() == 3 * n, "multi-block mesh");
    for (int j = 1; j <= 3 * n; ++j)
        require(check->Node(j).Distance(tri->Node(j)) < .001, "position data moved incorrectly");
    doc.nodes.fill(leaf, 90);
    save(doc, output, true);
    const auto json = metadata(output);
    require(json["nodes"].toArray().size() == 90 && json["meshes"].toArray().size() == 1,
            "large shared assembly not reused");
}

void failureCases(const QDir& dir, const Document& source, const QString& path) {
    const auto original = bytes(path);
    const auto sourcePath = dir.filePath("input.step");
    QFile input(sourcePath);
    require(input.open(QIODevice::WriteOnly | QIODevice::NewOnly) && input.write("source") == 6,
            "create temporary input");
    input.close();
    const auto link = dir.filePath("alias.glb");
    const bool hasLink = export_checks::makeSymlink(sourcePath, link);
    require(dir.mkdir("folder.glb") && dir.mkdir("locked"),
            "create invalid destinations");
    const auto entries = [&] {
        return dir.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    };
    const auto before = entries();
    QStringList invalidPaths{sourcePath, dir.filePath("folder.glb"), dir.filePath("no/parent.glb"),
                            sourcePath + QChar::Null + ".glb", dir.filePath(QString(300, 'x') + ".glb")};
    if (hasLink) invalidPaths << link;
    for (const auto& bad : invalidPaths)
        require(!exportGlb(source, bad, true).isEmpty(), "unsafe output accepted");
    require(bytes(sourcePath) == "source" && (!hasLink || QFileInfo(link).isSymLink()), "damaged source");
    require(!exportGlb(source, path, false).isEmpty(), "overwrite without confirmation");
    for (const auto& locked : {path, dir.filePath("locked")}) {
        const bool folder = QFileInfo(locked).isDir();
#ifdef Q_OS_WIN
        if (folder) continue; // replaced by the sharing violation test below
#endif
        const auto permissions = QFile::permissions(locked);
        require(QFile::setPermissions(locked, folder ? QFile::ReadOwner | QFile::ExeOwner
                                                     : QFile::ReadOwner), "set read-only");
        const auto result = exportGlb(source, folder ? QDir(locked).filePath("test.glb") : path, true);
        require(QFile::setPermissions(locked, permissions), "restore permissions");
        require(!result.isEmpty(), "write to read-only output");
    }

    Document invalid = source;
    invalid.nodes.back().shape.Nullify();
    require(!exportGlb(invalid, path, true).isEmpty(), "missing geometry in complete model");
    invalid.complete = false;
    invalid.nodes = {Occurrence{}};
    require(!exportGlb(invalid, path, true).isEmpty(), "empty partial model exported");
    invalid = source;
    invalid.sourceUnit.clear();
    require(!exportGlb(invalid, path, true).isEmpty(), "unknown unit exported");
    invalid = source;
    invalid.nodes.back().shape = BRepPrimAPI_MakeBox(1., 3., 2.).Shape();
    require(!exportGlb(invalid, path, true).isEmpty(), "unmeshed part exported");
    geometryFailures(path);
    require(entries() == before && bytes(path) == original, "temporary files or damaged target");
}

void run(const QDir& fixtures, const QString& output) {
    const auto path = fixtures.filePath("F02_platform.stp");
    const auto source = bytes(path);
    const auto platform = importStep(path, 1).document;
    require(bool(platform), "load platform");
    const auto face = TopExp_Explorer(platform->nodes.back().shape, TopAbs_FACE).Current();
    TopLoc_Location location;
    const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(face), location);
    require(!mesh.IsNull(), "source triangulation missing");
    const auto vertex = mesh->Node(1);

    QTemporaryDir temp;
    require(temp.isValid(), "temporary project");
    const QDir dir(temp.path());
    const auto test = dir.filePath("装配 视图.GLB");
    save(*platform, test, false);
    const auto json = metadata(test);
    require(json["nodes"].toArray().size() == platform->nodes.size()
            && json["meshes"].toArray().size() == 2, "preserve hierarchy and reuse mesh");
    roundTrip(*platform, test);
    failureCases(dir, *platform, test);
    geometrySuccesses(dir.filePath("generated.glb"));
    meshExports(fixtures, test, dir.filePath("mesh.glb"));
    partialExport(fixtures, dir);
    looseGeometry(dir.filePath("mixed.glb"));
    largeExport(dir.filePath("large.glb"));

    // An instance override on one face must leave its sibling untouched.
    Document colored = *platform;
    colored.nodes.back().subshapeColors.append({face, Quantity_Color(Quantity_NOC_RED)});
    const auto original = bytes(test);
#ifdef Q_OS_WIN
    export_checks::checkLocked(test, [&] { return exportGlb(colored, test, true); });
    require(bytes(test) == original, "locked GLB changed");
    save(colored, test, true);
#else
    QFile previous(test);
    require(previous.open(QIODevice::ReadOnly), "old version");
    save(colored, test, true);
    require(previous.readAll() == original, "replacement not atomic");
#endif
    require(metadata(test)["meshes"].toArray().size() == 3, "lost face material override");
    roundTrip(colored, test);

    const auto mount = importStep(fixtures.filePath("F01_mount.step"), 3).document;
    require(bool(mount), "load curved CAD");
    save(*mount, test, true);
    roundTrip(*mount, test);

    const auto surfaces = importIges(fixtures.filePath("F05_mount.igs"), 2).document;
    require(surfaces && !surfaces->solids, "load open surfaces");
    save(*surfaces, test, true);
    roundTrip(*surfaces, test);
    require(bytes(path) == source && BRep_Tool::Triangulation(TopoDS::Face(face), location) == mesh
            && mesh->Node(1).Distance(vertex) == 0, "source modified by export");

    // Only permit CTest to replace a previous generated report outside fixtures.
    require(QFileInfo(output).absoluteDir().canonicalPath() != fixtures.canonicalPath(),
            "write test output outside fixtures");
    const bool replace = QFileInfo::exists(output);
    if (replace)
        metadata(output);
    save(*platform, output, replace);
    require(bytes(output) == original, "inconsistent repeat export");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc == 3, "expected fixtures directory and F02.glb output");
        run(QDir(app.arguments().at(1)), app.arguments().at(2));
        std::cout << "GLB export: partial CAD, mesh re-export, loose geometry, large assemblies and safe output passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
