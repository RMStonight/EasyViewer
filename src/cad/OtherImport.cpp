#include "cad/OtherImport.h"
#include "cad/BodySelection.h"
#include "core/LocalPath.h"

#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <BRepBndLib.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <IGESControl_Reader.hxx>
#include <IGESData_BasicEditor.hxx>
#include <IGESData_IGESEntity.hxx>
#include <IGESData_IGESModel.hxx>
#include <Message_ProgressIndicator.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <UnitsMethods.hxx>
#include <XSControl_TransferReader.hxx>
#include <XSControl_WorkSession.hxx>

#include <bit>
#include <cmath>
#ifdef Q_OS_WIN
#include <IGESFile_Read.hxx>
#include <cstdio>
#include <share.h>
#endif

namespace rcv {
namespace {
struct Failure {
    ImportError code;
    QString message;
};

class Progress final : public Message_ProgressIndicator {
public:
    Progress(const std::function<bool()>& stop, const std::function<void(QString)>& report)
        : stop_(stop), report_(report) {}

    void check() {
        if (UserBreak()) throw Failure{ImportError::Cancelled, {}};
    }
    void stage(const QString& name) {
        check();
        if (report_) report_(name);
        check();
    }

private:
    bool UserBreak() override { return stop_ && stop_(); }
    void Show(const Message_ProgressScope&, bool) override {}
    const std::function<bool()>& stop_;
    const std::function<void(QString)>& report_;
};

QString igesUnit(const IGESData_GlobalSection& header) {
    // OCCT defaults some unrecognized flags to a positive length. Require the
    // IGES flag and symbol to agree and verify the target before transfer.
    const auto flag = header.UnitFlag();
    const auto name = header.UnitName().IsNull() ? QByteArray()
        : QByteArray(header.UnitName()->ToCString()).trimmed().toUpper();
    if (flag < 1 || flag > 11 || flag == 3 || name.isEmpty()
        || IGESData_BasicEditor::UnitNameFlag(name.constData()) != flag
        || header.CascadeUnit() != 1. || header.UnitValue() != UnitsMethods::GetLengthFactorValue(flag))
        throw Failure{ImportError::UnitUnknown, "无法确认 IGES 长度单位，请以毫米重新导出。"};
    if (header.Scale() != 1.)
        throw Failure{ImportError::UnitUnknown, "请将 IGES 模型比例设为 1:1 后重新导出。"};
    return QString::fromLatin1(UnitsMethods::DumpLengthUnit(static_cast<UnitsMethods_LengthUnit>(flag)));
}

// OCCT 7.9.3's IGES parser reopens its input by name. Keep a read handle
// throughout validation and transfer, without writing a temporary model.
bool openIges(QFile& file, QByteArray& source) {
    constexpr auto mode = QIODevice::ReadOnly | QIODevice::Unbuffered;
#ifdef Q_OS_WIN
    const auto path = nativeLocalPath(file.fileName());
    auto* input = _wfsopen(path.toStdWString().c_str(), L"rb", _SH_DENYWR);
    if (!input) return false;
    if (!file.open(input, mode, QFileDevice::AutoCloseHandle)) {
        std::fclose(input);
        return false;
    }
    source = path.toUtf8(); // OSD_OpenFile converts UTF-8 to UTF-16 on Windows.
#else
    if (!file.open(mode)) return false;
    source = QByteArray("/dev/fd/") + QByteArray::number(file.handle());
#endif
    return true;
}

bool loadIgesModel(IGESControl_Reader& reader, QByteArray& source) {
#ifdef Q_OS_WIN
    // IGESSelect_WorkLibrary::ReadFile logs the source path on errors.
    // Call its parser and initialise the same session under a neutral name.
    const auto session = reader.WS();
    const auto protocol = Handle(IGESData_Protocol)::DownCast(session->Protocol());
    Handle(IGESData_IGESModel) model = new IGESData_IGESModel;
    if (protocol.IsNull() || IGESFile_Read(source.data(), model, protocol) != 0) return false;
    session->SetModel(model);
    session->SetLoadedFile("model.igs");
    session->InitTransferReader(4);
    return true;
#else
    return reader.ReadFile(source.constData()) == IFSelect_RetDone;
#endif
}

TopoDS_Shape readIges(QFile& file, QByteArray& source, Document& doc, Progress& job, Bnd_Box& box) {
    const auto first = file.read(80);
    if (first.size() != 80 || first.at(72) != 'S' || file.size() < 160 || !file.seek(file.size() - 96)
        || !file.readAll().trimmed().right(8).startsWith('T') || !file.seek(0))
        throw Failure{ImportError::InvalidInput, "IGES 缺少起始或终止记录，请检查文件。"};

    IGESControl_Reader reader;
    reader.SetReadVisible(false);
    if (!loadIgesModel(reader, source) || reader.IGESModel().IsNull())
        throw Failure{ImportError::InvalidInput, "IGES 解析失败，请检查源文件。"};
    job.check();
    const auto model = reader.IGESModel();
    doc.sourceUnit = igesUnit(model->GlobalSection());
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (i % 1024 == 0) job.check();
        const auto item = model->Entity(i);
        if (item.IsNull())
            throw Failure{ImportError::InvalidInput, "IGES 数据记录不完整。"};
        const auto type = item->TypeNumber();
        if (type == 416 || ((type == 402 || type == 406) && item->FormNumber() == 12))
            throw Failure{ImportError::MissingReference, "不读取 IGES 外部引用，请合并为单个文件。"};
        if (model->IsUnknownEntity(i))
            doc.complete = false;
    }
    const auto syntax = reader.WS()->ModelCheckList(false).Status();
    if (syntax == Interface_CheckFail)
        throw Failure{ImportError::InvalidInput, "IGES 记录损坏，请重新导出。"};
    if (syntax == Interface_CheckWarning)
        doc.warnings.append("IGES 解析存在警告，请核对源文件。");
    job.stage("正在转换 IGES 几何到毫米…");
    const int roots = reader.NbRootsForTransfer();
    const auto transferred = reader.TransferRoots(job.Start());
    job.check();
    const auto shape = reader.OneShape();
    if (!roots || !transferred || shape.IsNull())
        throw Failure{ImportError::EmptyModel, "没有可显示的 IGES 几何。"};
    const auto status = reader.WS()->TransferReader()->LastCheckList().Status();
    if (status == Interface_CheckWarning)
        doc.warnings.append("IGES 转换存在警告，请核对原始几何。");
    if (!doc.complete || status == Interface_CheckFail || transferred < roots
        || !BRepCheck_Analyzer(shape).IsValid()) {
        doc.complete = false;
        doc.warnings.append("IGES 存在未转换记录或拓扑异常，当前模型仅供预览。");
    }

    TopExp_Explorer faces(shape, TopAbs_FACE), edges(shape, TopAbs_EDGE);
    if (!faces.More() && !edges.More())
        throw Failure{ImportError::EmptyModel, "没有可识别的 IGES 面或边。"};
    for (; edges.More(); edges.Next()) {
        const auto& edge = TopoDS::Edge(edges.Current());
        if (!BRep_Tool::Degenerated(edge) && !BRep_Tool::IsGeometric(edge))
            throw Failure{ImportError::UnsupportedGeometry, "IGES 边缺少原始曲线。"};
    }
    for (TopExp_Explorer solids(shape, TopAbs_SOLID); solids.More(); solids.Next())
        ++doc.solids;
    if (doc.solids == 0)
        doc.warnings.append("IGES 未包含实体，按原始曲面或曲线显示。");
    job.stage("正在准备 IGES 显示网格…");
    if (faces.More()) {
        IMeshTools_Parameters params;
        params.Relative = true;
        params.Deflection = 0.001;
        params.Angle = 0.35;
        BRepMesh_IncrementalMesh mesh(shape, params, job.Start());
        job.check();
        for (; faces.More(); faces.Next()) {
            const auto& face = TopoDS::Face(faces.Current());
            TopLoc_Location location;
            const auto& tri = BRep_Tool::Triangulation(face, location);
            if (!mesh.IsDone() || !BRep_Tool::IsGeometric(face) || tri.IsNull() || !tri->NbTriangles())
                throw Failure{ImportError::ConversionFailed, "无法生成 IGES 曲面显示网格。"};
            ++doc.displayFaceCount;
            doc.displayTriangleCount += tri->NbTriangles();
        }
    }
    BRepBndLib::AddOptimal(shape, box, false, false);
    return shape;
}

using Facet = std::array<gp_Pnt, 3>;

[[noreturn]] void invalidStl() {
    throw Failure{ImportError::InvalidInput, "STL 三角形损坏或文件不完整，请重新导出。"};
}

// Reserve at most about 600 MB for unshared vertices, triangles and normals.
constexpr int maxFacets = 5'000'000;
void checkCount(qint64 count) {
    if (count > maxFacets)
        throw Failure{ImportError::ResourceLimit, "STL 三角形过多，请降低网格精度后重试。"};
}

QVector<Facet> readAscii(QFile& file, Progress& job) {
    auto line = [&]() -> QByteArray {
        while (!file.atEnd()) {
            auto raw = file.readLine(16384);
            if (raw.isEmpty() || raw.contains('\0') || (!raw.endsWith('\n') && !file.atEnd()))
                invalidStl();
            raw = raw.simplified().toLower();
            if (!raw.isEmpty()) return raw;
        }
        return {};
    };
    auto xyz = [](const QByteArray& record) {
        const auto words = record.split(' ');
        if (words.size() != 3) invalidStl();
        gp_Pnt p;
        for (int i = 0; i < 3; ++i) {
            bool ok = false;
            const double x = words.at(i).toDouble(&ok);
            if (!ok || !std::isfinite(x)) invalidStl();
            p.SetCoord(i + 1, x);
        }
        return p;
    };
    QVector<Facet> facets;
    auto row = line();
    if (row.startsWith("\xEF\xBB\xBF")) row.remove(0, 3);
    do {
        if (row != "solid" && !row.startsWith("solid ")) invalidStl();
        for (;;) {
            if (facets.size() % 1024 == 0) job.check();
            row = line();
            if (row == "endsolid" || row.startsWith("endsolid ")) break;
            if (!row.startsWith("facet normal ")) invalidStl();
            xyz(row.sliced(13));
            if (line() != "outer loop") invalidStl();
            Facet facet;
            for (auto& p : facet) {
                row = line();
                if (!row.startsWith("vertex ")) invalidStl();
                p = xyz(row.sliced(7));
            }
            if (line() != "endloop" || line() != "endfacet") invalidStl();
            checkCount(facets.size() + 1);
            facets.append(facet);
        }
        row = line();
    } while (!row.isEmpty());
    return facets;
}

TopoDS_Shape readStl(QFile& file, Document& doc, Progress& job, Bnd_Box& box, double scale) {
    if (scale == 1.) doc.sourceUnit = "mm（用户选择）";
    else if (scale == 25.4) doc.sourceUnit = "in（用户选择）";
    else if (scale == 1000.) doc.sourceUnit = "m（用户选择）";
    else throw Failure{ImportError::UnitUnknown, "STL 不含单位，请确认毫米、英寸或米。"};

    // Binary headers are opaque and can begin with "solid". Match the full
    // record size instead. Never publish a partial parse of a damaged mesh.
    const auto header = file.peek(84);
    const qint64 n = header.size() == 84 ? qFromLittleEndian<quint32>(header.constData() + 80) : 0;
    const bool binary = file.size() == 84 + n * 50;
    QVector<Facet> ascii;
    if (!binary) ascii = readAscii(file, job);
    const qint64 count = binary ? n : ascii.size();
    checkCount(count);
    if (!count) throw Failure{ImportError::EmptyModel, "STL 未包含三角形。"};
    if (binary && !file.seek(84)) invalidStl();
    job.stage("正在生成毫米三角网格…");
    Handle(Poly_Triangulation) mesh = new Poly_Triangulation(3 * count, count, false);
    for (int i = 0; i < count; ++i) {
        if (i % 1024 == 0) job.check();
        Facet facet;
        if (binary) {
            char data[50];
            if (file.read(data, sizeof(data)) != sizeof(data)) invalidStl();
            auto number = [&](int index) {
                const float x = std::bit_cast<float>(qFromLittleEndian<quint32>(data + index * 4));
                if (!std::isfinite(x)) invalidStl();
                return x;
            };
            for (int j = 0; j < 3; ++j) {
                number(j); // Facet normals are validated, then recomputed from winding.
                const int k = 3 + j * 3;
                facet[j] = gp_Pnt(number(k), number(k + 1), number(k + 2));
            }
        } else {
            facet = ascii.at(i);
        }
        const int start = i * 3 + 1;
        for (int j = 0; j < 3; ++j) {
            auto& p = facet[j];
            p.Scale(gp::Origin(), scale);
            for (int axis = 1; axis <= 3; ++axis)
                if (!std::isfinite(p.Coord(axis)) || std::abs(p.Coord(axis)) >= 1e15)
                    invalidStl();
            box.Add(p);
            mesh->SetNode(start + j, p);
        }
        if (gp_Vec(facet[0], facet[1]).Crossed(gp_Vec(facet[0], facet[2])).SquareMagnitude() == 0.)
            invalidStl();
        mesh->SetTriangle(i + 1, Poly_Triangle(start, start + 1, start + 2));
    }
    doc.displayFaceCount = 1;
    doc.displayTriangleCount = count;
    mesh->ComputeNormals();
    mesh->UpdateCachedMinMax();
    TopoDS_Face face;
    BRep_Builder().MakeFace(face, mesh);
    doc.warnings.append("STL 单位由用户指定，三角网格仅支持近似外形尺寸。");
    return face;
}

ImportResult load(const QString& path, quint64 generation, std::optional<double> stlScale,
                  const std::function<bool()>& cancelled, const std::function<void(QString)>& progress) {
    try {
        Handle(Progress) job = new Progress(cancelled, progress);
        job->stage(stlScale ? "正在读取 STL…" : "正在读取 IGES…");
        const QFileInfo info(path);
        const auto ext = info.suffix().toLower();
        if (stlScale ? ext != "stl" : (ext != "igs" && ext != "iges"))
            throw Failure{ImportError::UnsupportedFormat, "文件后缀与导入类型不符。"};
        QFile file(path);
        QByteArray igesSource;
        if (!isLocalPath(path) || !info.isFile()
            || !(stlScale ? file.open(QIODevice::ReadOnly) : openIges(file, igesSource)))
            throw Failure{ImportError::InvalidInput, "无法读取文件，请检查本地路径与权限。"};
        if (!file.size()) throw Failure{ImportError::EmptyModel, "文件为空，请重新导出。"};
        auto doc = std::make_shared<Document>();
        doc->generation = generation;
        doc->fileName = info.fileName();
        doc->sourceFormat = stlScale ? "STL" : "IGES";
        Bnd_Box box;
        Occurrence root;
        root.id = root.definitionId = "1";
        root.name = info.completeBaseName();
        root.shape = stlScale ? readStl(file, *doc, *job, box, *stlScale)
                              : readIges(file, igesSource, *doc, *job, box);
        job->check();
        if (box.IsVoid() || box.IsOpen())
            throw Failure{ImportError::UnsupportedGeometry, "模型为空或无界。"};
        auto& [lo, hi] = doc->bounds;
        box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
        for (int i = 0; i < 3; ++i)
            if (!std::isfinite(lo[i]) || !std::isfinite(hi[i]))
                throw Failure{ImportError::InvalidInput, "模型坐标无效。"};
        root.bounds = doc->bounds;
        root.displayTriangleCount = doc->displayTriangleCount;
        if (stlScale) doc->nodes.append(std::move(root));
        else appendSelectableBodies(*doc, std::move(root));
        return {std::move(doc), {}};
    } catch (const Failure& e) {
        return {{}, e.message, e.code == ImportError::Cancelled, e.code};
    } catch (const std::bad_alloc&) {
        return {{}, "内存不足，请尝试较小的模型。", false, ImportError::ResourceLimit};
    } catch (const Standard_Failure&) {
        return {{}, "几何转换失败，请检查原文件。", false, ImportError::ConversionFailed};
    } catch (const std::exception&) {
        return {{}, "读取异常，请检查文件后重试。", false, ImportError::ConversionFailed};
    }
}
}

ImportResult importIges(const QString& path, quint64 generation,
                        const std::function<bool()>& cancelled,
                        const std::function<void(QString)>& progress) {
    return load(path, generation, {}, cancelled, progress);
}

ImportResult importStl(const QString& path, quint64 generation, double mmPerUnit,
                       const std::function<bool()>& cancelled,
                       const std::function<void(QString)>& progress) {
    return load(path, generation, mmPerUnit, cancelled, progress);
}

} // namespace rcv
