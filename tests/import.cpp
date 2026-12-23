#include "cad/Import.h"
#include "core/LocalPath.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>

#include <BRepAdaptor_Surface.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCone.hxx>
#include <BRep_Tool.hxx>
#include <Precision.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>
#include <sstream>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <cstdio>
#include <share.h>
#endif

namespace {

using namespace rcv;

void require(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

bool nearlyEqual(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

DocumentPtr load(const QString& path, quint64 generation) {
    QStringList stages;
    const auto result = importStep(path, generation, {}, [&](QString stage) { stages << stage; });
    require(result.document && result.error.isEmpty() && !result.cancelled
            && result.code == ImportError::None, "STEP import failed");
    const auto& doc = *result.document;
    require(doc.generation == generation && doc.complete && doc.xde && !doc.nodes.empty(),
            "incomplete snapshot");
    require(!stages.isEmpty() && doc.internalUnit == "mm" && !doc.contextToMm.isEmpty(),
            "missing progress or length unit evidence");
    return result.document;
}

void reject(const QString& path, ImportError expected) {
    const auto result = importStep(path, 10);
    require(!result.document && !result.error.isEmpty() && !result.cancelled
            && result.code == expected, "invalid input did not produce the expected error");
}

QString writeFile(const QTemporaryDir& dir, const QString& name, const QByteArray& bytes) {
    QFile file(dir.filePath(name));
    require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly) && file.write(bytes) == bytes.size(),
            "temporary input creation");
    return file.fileName();
}

QByteArray writeShape(const TopoDS_Shape& shape, bool external = false) {
    Handle(TDocStd_Document) xde = new TDocStd_Document("BinXCAF");
    XCAFDoc_DocumentTool::Set(xde->Main());
    XCAFDoc_DocumentTool::ShapeTool(xde->Main())->AddShape(shape, false);
    STEPCAFControl_Writer writer;
    require(writer.Transfer(xde, STEPControl_AsIs, external ? "child_" : nullptr),
            "generate STEP control model");
    // In multi-file mode only serialize the root, leaving the child deliberately absent.
    std::ostringstream out;
    require(writer.ChangeWriter().WriteStream(out) == IFSelect_RetDone, "serialize STEP root");
    return QByteArray::fromStdString(out.str());
}

void testDegreeUnits(const QTemporaryDir& dir) {
    // Make the cone's angle depend on the unit conversion as well as testing
    // the length context. Keep the OCCT-generated source in memory.
    auto degrees = writeShape(BRepPrimAPI_MakeCone(20., 10., 10.).Shape());
    const auto cone = degrees.indexOf("CONICAL_SURFACE(");
    const auto end = degrees.indexOf(')', cone);
    const auto comma = degrees.lastIndexOf(',', end);
    const QByteArray radians = "( NAMED_UNIT(*) PLANE_ANGLE_UNIT() SI_UNIT($,.RADIAN.) );";
    require(cone >= 0 && comma > cone && end > comma && degrees.count(radians) == 1,
            "locate generated cone and angle unit");
    degrees.replace(comma + 1, end - comma - 1, "45.");
    degrees.replace(radians,
        "( CONVERSION_BASED_UNIT('DEGREE',#9901) NAMED_UNIT(*) PLANE_ANGLE_UNIT() );\n"
        "#9901 = PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(1.745329251994E-2),#9902);\n"
        "#9902 = " + radians);
    const auto doc = load(writeFile(dir, "degree.step", degrees), 12);
    require(doc->sourceUnit == "mm" && nearlyEqual(doc->bounds.span(0), 40.) && nearlyEqual(doc->bounds.span(2), 10.)
            && doc->warnings.join(" ").contains("弧度"), "degree recovery: units, bounds or warning");
    bool found = false;
    for (TopExp_Explorer it(doc->nodes.front().shape, TopAbs_FACE); it.More(); it.Next()) {
        const BRepAdaptor_Surface surface(TopoDS::Face(it.Current()));
        if (surface.GetType() == GeomAbs_Cone) {
            found = true;
            require(nearlyEqual(std::abs(surface.Cone().SemiAngle()), std::numbers::pi / 4.),
                    "cone angle was not converted from degrees");
        }
    }
    require(found, "cone surface missing");

    reject(writeFile(dir, "factor.step", QByteArray(degrees).replace("1.745329251994E-2", "1.")),
           ImportError::UnitUnknown);
    reject(writeFile(dir, "base.step", QByteArray(degrees).replace(".RADIAN.", ".METRE.")),
           ImportError::UnitUnknown);
    reject(writeFile(dir, "unit-type.step", QByteArray(degrees).replace("PLANE_ANGLE_MEASURE(", "LENGTH_MEASURE(")),
           ImportError::UnitUnknown);
    auto conflict = degrees;
    const auto close = conflict.indexOf("))", conflict.indexOf("GLOBAL_UNIT_ASSIGNED_CONTEXT"));
    require(close > 0, "locate generated units for conflicting angles");
    conflict.insert(close, ",#9902");
    reject(writeFile(dir, "conflict.step", conflict), ImportError::UnitUnknown);
    // A valid angle exception must not relax any coordinate errors.
    degrees.replace("CARTESIAN_POINT('',(0.,0.,0.))", "CARTESIAN_POINT('',(0.,$,0.))");
    reject(writeFile(dir, "coordinate.step", degrees), ImportError::InvalidInput);
}

void testMissingCurve(const QTemporaryDir& dir, const QByteArray& bytes) {
    const auto edge = bytes.indexOf("EDGE_CURVE(");
    const auto end = bytes.indexOf(");", edge);
    const auto sense = bytes.lastIndexOf(',', end);
    const auto curve = bytes.lastIndexOf(',', sense - 1);
    require(edge >= 0 && curve > edge && sense > curve && end > sense, "locate generated edge");
    auto invalid = bytes;
    invalid.replace(curve + 1, end - curve - 1, "$,$");
    reject(writeFile(dir, "missing-direction.step", invalid), ImportError::InvalidInput);

    auto missing = bytes;
    missing.replace(curve + 1, sense - curve - 1, "$");
    int stages = 0;
    const auto result = importStep(writeFile(dir, "missing-curve.step", missing), 13, {},
                                   [&](QString) { ++stages; });
    require(stages >= 2, "a missing curve should reach conversion for partial preview");
    const auto& doc = result.document;
    require(doc && !doc->complete && doc->canMeasure() && doc->warnings.join(" ").contains("缺少曲线"),
            "missing curve must preserve the remaining box faces as a partial model");
    require(doc->nodes.size() == 1 && doc->nodes.front().geometryOmitted,
            "damaged box must not be treated as an intact part");
    int retained = 0;
    for (TopExp_Explorer it(doc->nodes.front().shape, TopAbs_FACE); it.More(); it.Next()) {
        TopLoc_Location loc;
        const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
        require(tri && tri->NbTriangles() > 0, "face without a mesh left in preview");
        ++retained;
    }
    require(retained > 0 && retained < 6, "unexpected number of retained box faces");
    for (int i = 0; i < 3; ++i)
        require(std::isfinite(doc->bounds.span(i)) && !Precision::IsInfinite(doc->bounds.span(i)),
                "missing edge left an infinite face in the preview");
}

void testSessionReuse(const QTemporaryDir& dir, const QByteArray& bytes) {
    SessionImporter importer(1); // Exercise the large-file branch with a generated solid.
    const auto path = writeFile(dir, "reuse.step", bytes);
    const auto first = importer(path, 71).document;
    const auto second = importer(path, 72).document;
    require(first && second && first != second && first->xde == second->xde
            && first->generation == 71 && second->generation == 72
            && second->stepTimings.transferNs == 0 && second->canMeasure(),
            "cache hit must reuse geometry with a fresh generation");
    const auto cancelled = importer(path, 73, [] { return true; });
    require(!cancelled.document && cancelled.cancelled && cancelled.code == ImportError::Cancelled,
            "content check must honor cancellation");
    // Replace a file in place without changing its length. A path/size cache
    // would now return a different physical part, with the wrong unit scale.
    auto changed = bytes;
    changed.replace(".MILLI.", ".CENTI.");
    QFile file(path);
    require(changed != bytes && changed.size() == bytes.size() && file.open(QIODevice::WriteOnly)
            && file.write(changed) == changed.size(), "replace generated STEP");
    file.close();
    auto third = importer(path, 74).document;
    require(third && third->xde != first->xde && third->sourceUnit == "cm"
            && nearlyEqual(third->bounds.span(0), 10 * first->bounds.span(0)), "stale cached geometry");
    const std::weak_ptr<const Document> released = third;
    third.reset();
    require(released.expired(), "the cache kept a closed or rejected document alive");
}

void testGenerated(const QTemporaryDir& dir) {
    const std::array<double, 3> size{13.125, 27.875, 2.625};
    const auto box = BRepPrimAPI_MakeBox(size[0], size[1], size[2]).Shape();
    const auto bytes = writeShape(box);
    const auto doc = load(writeFile(dir, "block.stp", bytes), 1);
    for (int axis = 0; axis < 3; ++axis)
        require(nearlyEqual(doc->bounds.span(axis), size[axis]), "generated box extent");

    auto unknown = bytes;
    const auto context = unknown.indexOf("GLOBAL_UNIT_ASSIGNED_CONTEXT");
    const auto first = unknown.indexOf('#', context);
    const auto comma = unknown.indexOf(',', first);
    require(context >= 0 && first > context && comma > first, "locate generated length unit");
    unknown.remove(first, comma - first + 1);
    reject(writeFile(dir, "unknown.step", unknown), ImportError::UnitUnknown);
    auto wrongDimension = bytes;
    wrongDimension.replace(".METRE.", ".RADIAN.");
    reject(writeFile(dir, "angle.step", wrongDimension), ImportError::UnitUnknown);
    auto centimetres = bytes;
    centimetres.replace(".MILLI.", ".CENTI.");
    const auto cm = load(writeFile(dir, "centimetres.step", centimetres), 11);
    require(cm->sourceUnit == "cm" && nearlyEqual(cm->bounds.span(0), size[0] * 10.),
            "SI centimetres not converted exactly once");
    testSessionReuse(dir, bytes);
    testMissingCurve(dir, bytes);
    reject(writeFile(dir, "external.step", writeShape(box, true)), ImportError::MissingReference);
    reject(writeFile(dir, "wrong.obj", bytes), ImportError::UnsupportedFormat);
    reject(writeFile(dir, "empty.stp", {}), ImportError::EmptyModel);
    reject(writeFile(dir, "fake.step", "solid cube\nendsolid cube"), ImportError::InvalidInput);
    reject(dir.filePath("missing.step"), ImportError::InvalidInput);
}

void testLocalPaths(const QTemporaryDir& dir, const QByteArray& bytes, const Document& original) {
    require(!isLocalPath({}) && !isLocalPath(QStringLiteral("bad\0.stp"))
            && !isLocalPath("//server/share/example.stp"), "invalid path accepted");
#ifdef Q_OS_WIN
    require(!isLocalPath(R"(\\server\share\example.stp)")
            && !isLocalPath(R"(\\?\C:\example.stp)") && !isLocalPath("C:/example:stream.stp"),
            "network, device or alternate stream path accepted");
#endif
    const auto folder = QStringLiteral("组件 folder-0001/").repeated(18);
    require(QDir(dir.path()).mkpath(folder), "create nested STEP folder");
    auto crlf = bytes;
    crlf.replace("\r\n", "\n").replace("\n", "\r\n");
    const auto path = writeFile(dir, folder + "复测 Ω.STP", crlf);
    const auto copy = load(QDir::toNativeSeparators(path), 8);
    require(copy->fileName == "复测 Ω.STP" && copy->sourceUnit == original.sourceUnit,
            "long Unicode STEP path");
    for (int axis = 0; axis < 3; ++axis)
        require(nearlyEqual(copy->bounds.span(axis), original.bounds.span(axis)), "CRLF STEP extent");
#ifdef Q_OS_WIN
    auto* locked = _wfsopen(nativeLocalPath(path).toStdWString().c_str(), L"rb", _SH_DENYRW);
    require(locked, "lock STEP input");
    const auto result = importStep(path, 9);
    std::fclose(locked);
    require(!result.document && result.code == ImportError::InvalidInput, "locked STEP was accepted");
#endif
}

void testFiles(const QDir& fixtures, const QTemporaryDir& dir) {
    QFile source(fixtures.filePath("F01_mount.step"));
    require(source.open(QIODevice::ReadOnly), "read fixture");
    const auto bytes = source.readAll();
    const auto path = writeFile(dir, "测试 安装板.STEP", bytes);
    const auto plate = load(path, 2);
    require(plate->fileName == "测试 安装板.STEP" && plate->sourceUnit == "mm"
            && nearlyEqual(plate->contextToMm.first(), 1.), "Unicode name and mm evidence");
    QFile copy(path);
    require(copy.open(QIODevice::ReadOnly) && copy.readAll() == bytes, "input changed");
    testLocalPaths(dir, bytes, *plate);
    const auto block = load(fixtures.filePath("F03_inch.step"), 3);
    require(block->xde != plate->xde && block->sourceUnit == "inch"
            && nearlyEqual(block->contextToMm.first(), 25.4), "inch evidence or XDE ownership");
    QFile inch(fixtures.filePath("F03_inch.step"));
    require(inch.open(QIODevice::ReadOnly), "read inch fixture");
    auto mismatched = inch.readAll();
    mismatched.replace("'INCH'", "'mm'"); // Keep the original factor, contradict the label.
    reject(writeFile(dir, "mismatched.step", mismatched), ImportError::UnitUnknown);
    reject(fixtures.filePath("F08_invalid.stp"), ImportError::InvalidInput);

    const auto& shape = plate->nodes.front().shape;
    TopExp_Explorer faces(shape, TopAbs_FACE);
    require(faces.More(), "no faces");
    for (; faces.More(); faces.Next()) {
        TopLoc_Location location;
        const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(faces.Current()), location);
        require(!mesh.IsNull() && mesh->NbTriangles() > 0, "unmeshed face in published snapshot");
    }
}

void testInstances(const QDir& fixtures) {
    const auto platform = load(fixtures.filePath("F02_platform.stp"), 4);
    QVector<const Occurrence*> leaves;
    for (const auto& node : platform->nodes)
        if (!node.shape.IsNull())
            leaves.append(&node);
    require(leaves.size() == 3, "assembly leaf count");
    std::sort(leaves.begin(), leaves.end(), [](const auto* a, const auto* b) {
        return a->bounds.min[1] < b->bounds.min[1];
    });
    const auto& base = *leaves[0];
    const auto& a = *leaves[1];
    const auto& b = *leaves[2];
    require(a.parent >= 0 && a.parent == b.parent && a.parent != base.parent
            && a.id != b.id && a.definitionId == b.definitionId && a.shape.IsPartner(b.shape),
            "repeated parts must share a definition but have distinct instance paths");
    require(base.color && a.color && b.color && base.color->IsDifferent(*a.color)
            && a.color->IsEqual(*b.color), "definition colors");
    const auto delta = b.localToWorld.Transformation().TranslationPart()
                       - a.localToWorld.Transformation().TranslationPart();
    require(nearlyEqual(delta.X(), 0.) && nearlyEqual(delta.Y(), b.localToParent.Transformation().TranslationPart().X())
            && nearlyEqual(delta.Y(), b.bounds.min[1] - a.bounds.min[1]), "parent rotation applied incorrectly");
    const auto arrayPath = fixtures.filePath("F09_array.step");
    const auto array = load(arrayPath, 5);
    QSet<QString> ids, definitions;
    qint64 faces = 0, triangles = 0;
    for (const auto& node : array->nodes) {
        if (!node.shape.IsNull()) {
            ids.insert(node.id);
            definitions.insert(node.definitionId);
            qint64 count = 0;
            for (TopExp_Explorer it(node.shape, TopAbs_FACE); it.More(); it.Next()) {
                ++faces;
                TopLoc_Location loc;
                const auto& mesh = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), loc);
                require(!mesh.IsNull(), "missing display mesh");
                count += mesh->NbTriangles();
            }
            require(count > 0 && node.displayTriangleCount == count, "wrong instance cost");
            triangles += count;
        }
    }
    require(ids.size() == 400 && definitions.size() == 1, "array instance expansion");
    require(array->displayFaceCount == faces && array->displayTriangleCount == triangles,
            "display counts must include repeated occurrences");
    const auto cancelled = importStep(arrayPath, 6, [] { return true; });
    require(!cancelled.document && cancelled.cancelled && cancelled.code == ImportError::Cancelled,
            "cancel before read");
    int stages = 0;
    const auto late = importStep(arrayPath, 7, [&] { return stages >= 3; }, [&](QString) { ++stages; });
    require(!late.document && late.cancelled && late.code == ImportError::Cancelled,
            "cancel after transfer");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc == 2, "expected fixtures directory");
        const QDir fixtures(app.arguments().at(1));
        QTemporaryDir tmp;
        require(tmp.isValid(), "temporary directory");
        testFiles(fixtures, tmp);
        testDegreeUnits(tmp);
        testGenerated(tmp);
        testInstances(fixtures);
        std::cout << "STEP/XDE units, meshing, rejection, cancellation and instances passed\n";
    } catch (const std::exception& e) {
        std::cerr << "STEP test failed: " << e.what() << '\n';
        return 1;
    }
}
