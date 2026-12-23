#include "cad/Measure.h"
#include "cad/OtherImport.h"
#include "core/LocalPath.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <IGESBasic_ExternalRefFile.hxx>
#include <IGESControl_Writer.hxx>
#include <IGESData_IGESModel.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <cmath>
#include <iostream>
#include <sstream>
#include <stdexcept>
#ifdef Q_OS_WIN
#include <cstdio>
#include <share.h>
#endif

namespace {
using namespace rcv;

void require(bool success, const char* message) {
    if (!success) throw std::runtime_error(message);
}

QString write(const QTemporaryDir& temp, const QString& name, const QByteArray& input) {
    QFile file(temp.filePath(name));
    require(file.open(QFile::WriteOnly | QFile::NewOnly) && file.write(input) == input.size(),
            "cannot create test input");
    return file.fileName();
}

DocumentPtr loaded(const ImportResult& result, const QString& format, quint64 generation) {
    if (!result.document) std::cerr << result.error.toStdString() << '\n';
    require(result.document && result.error.isEmpty() && !result.cancelled
            && result.code == ImportError::None, "unexpected import failure");
    const auto& doc = *result.document;
    require(doc.generation == generation && doc.complete && doc.nodes.size() == 1
            && doc.sourceFormat == format && doc.internalUnit == "mm", "document attributes");
    const auto& root = doc.nodes.first();
    require(!root.id.isEmpty() && !root.definitionId.isEmpty() && root.parent == -1
            && !root.shape.IsNull(), "missing occurrence");
    const auto measured = measure(doc, MeasureMode::Bounds);
    require(measured.ok() && measured.category == (format == "STL" ? "mesh_approx" : "brep"),
            "incorrect bounds category");
    for (int axis = 0; axis < 3; ++axis)
        require(std::abs(measured.bounds.span(axis) - root.bounds.span(axis)) < 1e-6,
                "measured extent differs from imported extent");
    return result.document;
}

void reject(const ImportResult& result, ImportError code) {
    require(!result.document && result.code == code && result.cancelled == (code == ImportError::Cancelled)
            && (result.cancelled || !result.error.isEmpty()), "invalid import result");
}

void testIgesPath(const QTemporaryDir& temp, QByteArray bytes, const Document& original) {
    const auto folder = QStringLiteral("零件 folder-0002/").repeated(18);
    require(QDir(temp.path()).mkpath(folder), "create nested IGES folder");
    bytes.replace("\r\n", "\n").replace("\n", "\r\n");
    const auto path = write(temp, folder + "英制 Ω.igs", bytes);
    const auto copy = loaded(importIges(QDir::toNativeSeparators(path), 20), "IGES", 20);
    require(copy->fileName == "英制 Ω.igs" && copy->sourceUnit == original.sourceUnit,
            "long Unicode IGES path");
    for (int axis = 0; axis < 3; ++axis)
        require(std::abs(copy->bounds.span(axis) - original.bounds.span(axis)) < 1e-5,
                "CRLF IGES extent");
#ifdef Q_OS_WIN
    auto* locked = _wfsopen(nativeLocalPath(path).toStdWString().c_str(), L"rb", _SH_DENYRW);
    require(locked, "lock IGES input");
    const auto result = importIges(path, 20);
    std::fclose(locked);
    reject(result, ImportError::InvalidInput);
#endif
    QFile input(path);
    require(input.open(QFile::ReadOnly) && input.readAll() == bytes, "IGES source changed");
}

DocumentPtr iges(const QDir& fixtures, const QTemporaryDir& temp) {
    const auto path = fixtures.filePath("F05_mount.igs");
    QStringList progress;
    auto doc = loaded(importIges(path, 17, {}, [&](QString s) { progress << s; }), "IGES", 17);
    require(!progress.isEmpty() && doc->sourceUnit == "mm" && doc->solids == 0
            && !doc->warnings.isEmpty(), "open IGES surfaces misidentified");
    int faces = 0;
    for (TopExp_Explorer it(doc->nodes.first().shape, TopAbs_FACE); it.More(); it.Next()) {
        const auto& f = TopoDS::Face(it.Current());
        TopLoc_Location location;
        const auto& tri = BRep_Tool::Triangulation(f, location);
        require(BRep_Tool::IsGeometric(f) && !tri.IsNull() && tri->NbTriangles() > 0,
                "IGES missing original geometry or display mesh");
        ++faces;
    }
    require(faces > 0, "empty IGES");
    std::cout << "F05 faces=" << faces << " solids=" << doc->solids << " mm="
              << doc->bounds.span(0) << ',' << doc->bounds.span(1) << ',' << doc->bounds.span(2) << '\n';

    const std::array<double, 3> extents{17.375, 9.625, 41.125};
    IGESControl_Writer writer("IN", 1);
    std::ostringstream out;
    require(writer.AddShape(BRepPrimAPI_MakeBox(extents[0], extents[1], extents[2]).Shape())
            && writer.Write(out), "generate inch IGES solid");
    auto bytes = QByteArray::fromStdString(out.str());
    const auto inch = loaded(importIges(write(temp, "英制 块.IGES", bytes), 18), "IGES", 18);
    require(inch->sourceUnit == "in" && inch->solids == 1 && inch->fileName == "英制 块.IGES",
            "inch IGES metadata");
    for (int axis = 0; axis < 3; ++axis)
        require(std::abs(inch->bounds.span(axis) - extents[axis]) < 1e-5, "IGES unit conversion");
    testIgesPath(temp, bytes, *inch);
    reject(importIges(write(temp, "short.igs", bytes.chopped(90)), 19), ImportError::InvalidInput);
    writer.Model()->ChangeGlobalSection().SetUnitName(new TCollection_HAsciiString("UNKNOWN"));
    std::ostringstream unknown;
    require(writer.Write(unknown), "generate unknown IGES unit");
    reject(importIges(write(temp, "wrong.igs", QByteArray::fromStdString(unknown.str())), 19),
           ImportError::UnitUnknown);
    IGESControl_Writer linked;
    Handle(IGESBasic_ExternalRefFile) reference = new IGESBasic_ExternalRefFile;
    reference->Init(new TCollection_HAsciiString("unavailable.igs"));
    std::ostringstream external;
    require(linked.AddEntity(reference) && linked.Write(external), "generate external IGES reference");
    reject(importIges(write(temp, "external.igs", QByteArray::fromStdString(external.str())), 19),
           ImportError::MissingReference);
    reject(importIges(write(temp, "empty.igs", {}), 19), ImportError::EmptyModel);
    reject(importIges(path, 19, [] { return true; }), ImportError::Cancelled);
    return doc;
}

void stl(const QDir& fixtures, const QTemporaryDir& temp, const Document& plate) {
    const auto path = fixtures.filePath("F06_mount.stl");
    auto mesh = loaded(importStl(path, 21, 1.), "STL", 21);
    require(mesh->solids == 0 && mesh->sourceUnit.contains("用户选择")
            && !mesh->warnings.isEmpty(), "STL unit provenance");
    const auto& face = TopoDS::Face(mesh->nodes.first().shape);
    TopLoc_Location location;
    const auto& tri = BRep_Tool::Triangulation(face, location);
    require(!BRep_Tool::IsGeometric(face) && !tri.IsNull() && tri->HasNormals(), "STL topology");
    const Entity e{mesh->generation, 0, face};
    require(!measure(*mesh, MeasureMode::Diameter, e).ok(), "analytic mesh measurement enabled");
    for (int axis = 0; axis < 3; ++axis)
        require(std::abs(mesh->bounds.span(axis) - plate.bounds.span(axis)) < .05,
                "STL extent differs from IGES");
    std::cout << "F06 triangles=" << tri->NbTriangles() << " mm=" << mesh->bounds.span(0) << ','
              << mesh->bounds.span(1) << ',' << mesh->bounds.span(2) << '\n';

    QFile binary(path);
    require(binary.open(QFile::ReadOnly), "read F06");
    auto bytes = binary.readAll();
    bytes.replace(0, 5, "solid");
    loaded(importStl(write(temp, "solid.stl", bytes), 21, 1.), "STL", 21);
    reject(importStl(write(temp, "short.stl", bytes.chopped(1)), 22, 1.), ImportError::InvalidInput);
    qToLittleEndian<quint32>(0x7fc00000, bytes.data() + 96);
    reject(importStl(write(temp, "nan.stl", bytes), 22, 1.), ImportError::InvalidInput);

    const QByteArray ascii =
        "solid triangle\n  facet normal 0 0 1\n    outer loop\n"
        "    vertex -2.5 1 0\n    vertex 1e0 1 0\n    vertex 1 4 2\n"
        "    endloop\n  endfacet\nendsolid triangle\n";
    const auto triangle = write(temp, "三角 形.STL", ascii);
    for (double scale : {1., 25.4, 1000.}) {
        const auto d = loaded(importStl(triangle, 23, scale), "STL", 23);
        require(std::abs(d->bounds.min[0] + 2.5 * scale) < 1e-6
                && std::abs(d->bounds.span(0) - 3.5 * scale) < 1e-6
                && d->bounds.span(2) == 2. * scale, "STL scaling or orientation");
    }
    for (double bad : {0., 10., -1., std::numeric_limits<double>::quiet_NaN()})
        reject(importStl(triangle, 24, bad), ImportError::UnitUnknown);
    reject(importStl(write(temp, "truncated.stl", ascii.chopped(19)), 24, 1.), ImportError::InvalidInput);
    reject(importStl(write(temp, "partial.stl", ascii + "garbage"), 24, 1.), ImportError::InvalidInput);
    auto bad = ascii;
    bad.replace("vertex 1 4 2", "vertex 1 4 nan");
    reject(importStl(write(temp, "bad.stl", bad), 24, 1.), ImportError::InvalidInput);
    reject(importStl(write(temp, "empty.stl", "solid\nendsolid"), 24, 1.), ImportError::EmptyModel);
    reject(importStl(write(temp, "fake.step", ascii), 24, 1.), ImportError::UnsupportedFormat);
    int stages = 0;
    reject(importStl(path, 24, 1., [&] { return stages == 2; }, [&](QString) { ++stages; }),
           ImportError::Cancelled);
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc == 2, "expected fixtures directory");
        QTemporaryDir temp;
        require(temp.isValid(), "temporary test directory");
        const QDir fixtures(app.arguments().at(1));
        const auto plate = iges(fixtures, temp);
        stl(fixtures, temp, *plate);
    } catch (const Standard_Failure& error) {
        std::cerr << error.GetMessageString() << '\n';
        return 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
