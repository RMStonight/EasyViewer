#include "cad/GlbExport.h"
#include "core/LocalPath.h"
#include "cad/StepImport.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryFile>
#include <QtEndian>

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_TangentialDeflection.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopTools_DataMapOfShapeInteger.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>

namespace rcv {
namespace {

struct Failure { QString reason; };

void word(QByteArray& data, quint32 value) {
    const auto little = qToLittleEndian(value);
    data.append(reinterpret_cast<const char*>(&little), sizeof(little));
}

// The JSON header depends on the encoded positions' extrema. Stream the BIN
// chunk to the staged file first, then make room for the header by moving
// blocks from the end backwards. Neither RAM nor disk needs a second GLB.
class Payload {
public:
    explicit Payload(QTemporaryFile& staged) : file(staged) { block.reserve(blockSize); }
    qint64 size() const { return stored + block.size(); }

    void append(quint32 value) {
        word(block, value);
        if (block.size() == blockSize) {
            checkSize(size());
            writeVerified(stored, block);
            stored += block.size();
            block.resize(0);
        }
    }

    void finish(const QByteArray& json) {
        const auto length = 28 + json.size() + size();
        checkSize(length);
        QByteArray header("glTF");
        word(header, 2);
        word(header, length);
        word(header, json.size());
        header.append("JSON");
        header.append(json);
        word(header, size());
        header.append("BIN\0", 4);

        if (!block.isEmpty())
            writeVerified(header.size() + stored, block);
        while (stored > 0) {
            stored -= blockSize;
            if (!file.seek(stored))
                fail();
            block = file.read(blockSize);
            if (block.size() != blockSize)
                fail();
            writeVerified(header.size() + stored, block);
        }
        writeVerified(0, header);
        if (file.size() != length)
            fail();
    }

private:
    static constexpr qint64 blockSize = 1024 * 1024;
    QTemporaryFile& file;
    QByteArray block;
    qint64 stored = 0;

    static void checkSize(qint64 length) {
        if (length > std::numeric_limits<quint32>::max())
            throw Failure{"模型超出 GLB 的 32 位文件长度限制，请拆分后导出。"};
    }

    [[noreturn]] static void fail() {
        throw Failure{"GLB 写入或校验失败，请检查磁盘空间。"};
    }

    void writeVerified(qint64 offset, const QByteArray& bytes) {
        if (!file.seek(offset) || file.write(bytes) != bytes.size()
            || !file.flush() || !file.seek(offset) || file.read(bytes.size()) != bytes)
            fail();
    }
};

// Basis change C(x,y,z) = (x,z,-y). Store C R C^-1 and C t / 1000 in
// glTF column-major order, so child translations follow their parent's axes.
QJsonArray matrix(const TopLoc_Location& placement) {
    const auto& t = placement.Transformation();
    constexpr int axis[] = {1, 3, 2};
    constexpr double sign[] = {1., 1., -1.};
    QJsonArray values;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 3; ++row) {
            const double v = sign[row] * (col == 3 ? t.Value(axis[row], 4) / 1000.
                                                   : sign[col] * t.Value(axis[row], axis[col]));
            if (!std::isfinite(v))
                throw Failure{"装配位置无效，无法导出 GLB。"};
            values.append(v);
        }
        values.append(col == 3 ? 1 : 0);
    }
    return values;
}

// Mesh imports bake vertices into world millimetres. Keep their origin
// when it lies inside the mesh. X_T definitions may have thin features far
// from the origin, so centre each part before rounding coordinates to float32.
TopLoc_Location meshOrigin(const Occurrence& item, bool baked) {
    gp_Pnt anchor;
    for (int i = 0; i < 3; ++i) {
        const double lo = item.bounds.min[i], hi = item.bounds.max[i];
        anchor.SetCoord(i + 1, baked ? std::clamp(0., lo, hi) : std::midpoint(lo, hi));
    }
    if (!baked)
        anchor.Transform(item.localToWorld.Transformation().Inverted());
    const gp_Vec offset(anchor.XYZ());
    if (offset.SquareMagnitude() == 0.)
        return {};
    gp_Trsf shift;
    shift.SetTranslation(offset);
    return TopLoc_Location(shift);
}

// Emit only independent curves and points. Face boundary wires and wire
// endpoints are represented by the containing primitive.
enum Mode { Points = 0, Lines = 1, Triangles = 4 };
template<class Visitor>
void visitGeometry(const TopoDS_Shape& shape, const Visitor& visit) {
    switch (shape.ShapeType()) {
        case TopAbs_FACE: visit(Triangles, shape); return;
        case TopAbs_EDGE:
            if (!BRep_Tool::Degenerated(TopoDS::Edge(shape))) {
                visit(Lines, shape);
                return;
            }
            break;
        case TopAbs_VERTEX: visit(Points, shape); return;
        default: break;
    }
    for (TopoDS_Iterator it(shape); it.More(); it.Next())
        visitGeometry(it.Value(), visit);
}

struct Encoder {
    explicit Encoder(QTemporaryFile& staged) : binary(staged) {}
    Payload binary;
    QJsonArray meshes, materials, views, accessors;
    QMap<std::array<double, 3>, int> palette;
    QMap<std::pair<QString, QList<int>>, int> variants;

    int material(const Quantity_Color& color) {
        // Quantity_Color's RGB components and glTF baseColorFactor are linear.
        const std::array<double, 3> rgb{color.Red(), color.Green(), color.Blue()};
        for (double v : rgb)
            if (!(v >= 0. && v <= 1.))
                throw Failure{"基础色无效，无法导出 GLB。"};
        if (const auto it = palette.constFind(rgb); it != palette.cend())
            return it.value();
        const int index = materials.size();
        const QJsonObject pbr{{"baseColorFactor", QJsonArray{rgb[0], rgb[1], rgb[2], 1.}},
                              {"metallicFactor", 0.}, {"roughnessFactor", .7}};
        materials.append(QJsonObject{{"pbrMetallicRoughness", pbr}, {"doubleSided", true}});
        palette.insert(rgb, index);
        return index;
    }

    int accessor(qint64 start, int count, bool positions, QJsonObject spec = {}) {
        spec.insert("bufferView", int(views.size()));
        spec.insert("count", count);
        spec.insert("componentType", positions ? 5126 : 5125); // FLOAT or UNSIGNED_INT
        spec.insert("type", positions ? "VEC3" : "SCALAR");
        views.append(QJsonObject{{"buffer", 0}, {"byteOffset", start},
                                 {"byteLength", binary.size() - start},
                                 {"target", positions ? 34962 : 34963}});
        accessors.append(spec);
        return int(accessors.size()) - 1;
    }

    // Convert to the exact float32 values that a GLB reader will see.
    static gp_Pnt packed(const gp_Pnt& p) {
        return {float(p.X() / 1000.), float(p.Z() / 1000.), float(-p.Y() / 1000.)};
    }

    int positions(Mode mode, const QList<TopoDS_Shape>& shapes, const gp_Trsf& worldToPart) {
        const auto start = binary.size();
        std::array<double, 3> lo, hi;
        lo.fill(std::numeric_limits<double>::max());
        hi.fill(std::numeric_limits<double>::lowest());
        auto vertex = [&](const gp_Pnt& p) {
            for (int i = 1; i <= 3; ++i)
                if (!(std::abs(p.Coord(i) / 1000.) <= std::numeric_limits<float>::max()))
                    throw Failure{"顶点坐标无效或超过 GLB 数值范围。"};
            const auto v = packed(p);
            const gp_Pnt decoded(v.X() * 1000., -v.Z() * 1000., v.Y() * 1000.);
            // Two extrema contribute to a span (docs/07: 0.1 mm).
            if (!(p.SquareDistance(decoded) <= .05 * .05))
                throw Failure{"GLB 顶点无效或浮点偏差超过 0.05 mm。请将零件局部原点移近模型。"};
            for (int j = 0; j < 3; ++j) {
                const auto x = v.Coord(j + 1);
                lo[j] = std::min(lo[j], x);
                hi[j] = std::max(hi[j], x);
                binary.append(std::bit_cast<quint32>(float(x)));
            }
            return v;
        };
        for (const auto& shape : shapes) {
            if (mode == Points) {
                vertex(BRep_Tool::Pnt(TopoDS::Vertex(shape)).Transformed(worldToPart));
            } else if (mode == Lines) {
                BRepAdaptor_Curve curve(TopoDS::Edge(shape));
                GCPnts_TangentialDeflection samples(curve, .2, .02);
                if (samples.NbPoints() < 2)
                    throw Failure{"独立曲线无法离散为 GLB 线段。"};
                for (int i = 2; i <= samples.NbPoints(); ++i) {
                    const auto a = vertex(samples.Value(i - 1).Transformed(worldToPart));
                    const auto b = vertex(samples.Value(i).Transformed(worldToPart));
                    if (a.SquareDistance(b) == 0.)
                        throw Failure{"GLB 浮点转换会使独立线段退化。"};
                }
            } else {
                TopLoc_Location location;
                const auto& tri = BRep_Tool::Triangulation(TopoDS::Face(shape), location);
                // Remove just the occurrence placement, keeping any transform
                // intrinsic to the definition. Mesh inputs already use world mm.
                const auto local = worldToPart * location.Transformation();
                for (int i = 1; i <= tri->NbNodes(); ++i)
                    vertex(tri->Node(i).Transformed(local));
            }
        }
        return accessor(start, (binary.size() - start) / 12, true,
            {{"min", QJsonArray{lo[0], lo[1], lo[2]}}, {"max", QJsonArray{hi[0], hi[1], hi[2]}}});
    }

    int indices(const QList<TopoDS_Shape>& shapes, const gp_Trsf& worldToPart) {
        const auto start = binary.size();
        bool hasArea = false;
        int count = 0;
        for (const auto& shape : shapes) {
            const auto& face = TopoDS::Face(shape);
            TopLoc_Location location;
            const auto& tri = BRep_Tool::Triangulation(face, location);
            const auto local = worldToPart * location.Transformation();
            const bool reverse = (face.Orientation() == TopAbs_REVERSED) != local.IsNegative();
            for (int i = 1; i <= tri->NbTriangles(); ++i) {
                int a, b, c;
                tri->Triangle(i).Get(a, b, c);
                if (reverse)
                    std::swap(b, c);
                for (int index : {a, b, c}) {
                    if (index < 1 || index > tri->NbNodes())
                        throw Failure{"三角形索引无效，无法导出 GLB。"};
                    binary.append(count + index - 1);
                }
                // Recompute the rounded points instead of retaining millions
                // of vertices. A thin face may vanish within the error budget.
                const auto pa = packed(tri->Node(a).Transformed(local));
                const auto pb = packed(tri->Node(b).Transformed(local));
                const auto pc = packed(tri->Node(c).Transformed(local));
                if (gp_Vec(pa, pb).Crossed(gp_Vec(pa, pc)).SquareMagnitude() > 0.) {
                    hasArea = true;
                } else {
                    const gp_Vec ab(tri->Node(a), tri->Node(b)), ac(tri->Node(a), tri->Node(c));
                    const double longest2 = std::max({ab.SquareMagnitude(), ac.SquareMagnitude(),
                                                      (ac - ab).SquareMagnitude()});
                    const double tol = BRep_Tool::Tolerance(face);
                    if (ab.Crossed(ac).SquareMagnitude() > longest2 * tol * tol)
                        throw Failure{"GLB 浮点转换会使三角形退化。请将零件局部原点移近模型。"};
                }
            }
            count += tri->NbNodes();
        }
        if (!hasArea)
            throw Failure{"GLB 分色网格仅含退化三角形。"};
        return accessor(start, (binary.size() - start) / 4, false);
    }

    int mesh(const Occurrence& node, bool baked, const TopLoc_Location& origin) {
        TopTools_DataMapOfShapeInteger overrides;
        for (const auto& style : node.subshapeColors)
            visitGeometry(style.shape, [&](Mode, const TopoDS_Shape& shape) {
                overrides.Bind(shape, material(style.color));
            });
        const int base = material(node.color.value_or(Quantity_Color(.54, .68, .80, Quantity_TOC_sRGB)));
        QMap<std::pair<Mode, int>, QList<TopoDS_Shape>> groups;
        QList<int> colors;
        visitGeometry(node.shape, [&](Mode mode, const TopoDS_Shape& shape) {
            if (mode == Triangles) {
                TopLoc_Location loc;
                const auto& face = TopoDS::Face(shape);
                const auto& tri = BRep_Tool::Triangulation(face, loc);
                if ((!baked && !BRep_Tool::IsGeometric(face)) || tri.IsNull()
                    || tri->NbNodes() < 3 || tri->NbTriangles() < 1)
                    throw Failure{"曲面缺少有效三角化，请检查原始模型。"};
            }
            const int* custom = overrides.Seek(shape);
            const int color = custom ? *custom : base;
            groups[{mode, color}].append(shape);
            colors.append(color);
        });
        if (groups.isEmpty())
            return -1;

        // GLB import bakes each occurrence's complete affine transform into
        // its own vertices. A shared source mesh ID no longer means the
        // re-exported positions are identical. STEP definitions stay reusable.
        const bool reuse = !baked && !node.definitionId.isEmpty();
        const auto key = std::make_pair(node.definitionId, colors);
        if (reuse) {
            if (const auto it = variants.constFind(key); it != variants.cend())
                return it.value();
        }
        QJsonArray parts;
        const auto inverse = (node.localToWorld * origin).Transformation().Inverted();
        for (auto it = groups.cbegin(); it != groups.cend(); ++it) {
            const auto [mode, color] = it.key();
            const auto pos = positions(mode, it.value(), inverse);
            QJsonObject primitive{{"attributes", QJsonObject{{"POSITION", pos}}},
                                  {"material", color}, {"mode", int(mode)}};
            if (mode == Triangles)
                primitive.insert("indices", indices(it.value(), inverse));
            parts.append(primitive);
        }
        const int index = meshes.size();
        meshes.append(QJsonObject{{"primitives", parts}});
        if (reuse)
            variants.insert(key, index);
        return index;
    }

    QByteArray encode(const Document& doc) {
        if (doc.nodes.isEmpty() || doc.nodes.size() > std::numeric_limits<int>::max())
            throw Failure{"没有可导出节点或节点数量超出限制。"};
        QJsonArray roots, nodes;
        QList<QJsonArray> children(doc.nodes.size());
        QList<int> depth(doc.nodes.size(), 1);
        for (int i = 0; i < doc.nodes.size(); ++i) {
            const int parent = doc.nodes.at(i).parent;
            if (parent == -1) {
                roots.append(i);
            } else {
                if (parent < 0 || parent >= i || depth[parent] >= 128)
                    throw Failure{"装配层级无效或过深。"};
                depth[i] = depth[parent] + 1;
                children[parent].append(i);
            }
        }
        const QJsonObject partialExtras{{"easyViewerPartial", true}};
        const bool baked = doc.meshOnly();
        // Repeated X_T instances share POSITION data. Even if their rotated
        // world boxes have different centres, use one origin per definition.
        QMap<QString, TopLoc_Location> origins;
        const auto originFor = [&](const Occurrence& item) {
            if (item.shape.IsNull() || (!baked && doc.sourceFormat != "X_T"))
                return TopLoc_Location{};
            if (baked || item.definitionId.isEmpty())
                return meshOrigin(item, baked);
            if (const auto it = origins.constFind(item.definitionId); it != origins.cend())
                return it.value();
            return origins.insert(item.definitionId, meshOrigin(item, baked)).value();
        };
        for (int i = 0; i < doc.nodes.size(); ++i) {
            const auto& item = doc.nodes.at(i);
            const auto origin = originFor(item);
            QJsonObject node{{"name", item.name}, {"matrix", matrix(item.localToParent * origin)}};
            if (!children[i].isEmpty()) {
                if (!item.shape.IsNull())
                    throw Failure{"装配节点同时含几何和子零件，无法导出。"};
                node.insert("children", children[i]);
            } else {
                const int id = item.shape.IsNull() ? -1 : mesh(item, baked, origin);
                if (id >= 0)
                    node.insert("mesh", id);
                else if (doc.complete)
                    throw Failure{"装配节点缺件，无法完整导出。"};
            }
            if (item.geometryOmitted)
                node.insert("extras", partialExtras);
            nodes.append(node);
        }
        if (meshes.isEmpty())
            throw Failure{"没有可导出的面、独立曲线或顶点。"};
        QJsonObject asset{{"version", "2.0"}, {"generator", "EasyViewer"}};
        if (!doc.complete) {
            auto extras = partialExtras;
            if (doc.sldprt) {
                // Missing bodies have no node. Preserve an anonymous coverage
                // summary without fabricating empty scene objects.
                const auto& s = doc.sldprt->stats;
                extras.insert("easyViewerSldprt", QJsonObject{{"emptyBodies", s.emptyBodies},
                    {"mixedBodies", s.mixedBodies}, {"emptyFaces", s.emptyFaces}});
            }
            asset.insert("extras", extras);
        }
        const QJsonObject json{
            {"asset", asset},
            {"scene", 0}, {"scenes", QJsonArray{QJsonObject{{"nodes", roots}}}},
            {"nodes", nodes}, {"meshes", meshes}, {"materials", materials},
            {"accessors", accessors}, {"bufferViews", views},
            {"buffers", QJsonArray{QJsonObject{{"byteLength", binary.size()}}}}
        };
        auto text = QJsonDocument(json).toJson(QJsonDocument::Compact);
        while (text.size() % 4)
            text.append(' ');
        return text;
    }
};

} // namespace

QString exportGlb(const Document& doc, const QString& path, bool overwrite) try {
    if (doc.sourceFormat != "STEP" && doc.sourceFormat != "IGES" && doc.sourceFormat != "X_T"
        && doc.sourceFormat != "B-Rep" && !doc.meshOnly())
        return "不支持从此类型的模型导出 GLB。";
    if (doc.internalUnit != "mm" || doc.sourceUnit.trimmed().isEmpty())
        return "长度单位未确认，已停用 GLB 导出。";
    if (!isLocalPath(path) || !path.endsWith(".glb", Qt::CaseInsensitive))
        return "请选择扩展名为 .glb 的本地文件。";
    QFileInfo target(path);
    if (target.isSymLink() || target.isAlias() || (target.exists() && !target.isFile()))
        return "不能写入目录、链接或别名，请选择普通 GLB 文件。";
    const bool replace = target.exists();
    if (replace && !overwrite)
        return "同名文件已存在，尚未确认覆盖。";
    if (replace && !target.isWritable())
        return "目标文件为只读，请更换文件名。";
    QTemporaryFile staged(target.absoluteDir().filePath(".rcv-glb-XXXXXX"));
    if (!staged.open())
        return "无法在目标目录创建 GLB，请检查目录与写入权限。";
    Encoder encoder(staged);
    encoder.binary.finish(encoder.encode(doc));
    staged.close();
    target.refresh();
    if (target.isSymLink() || target.isAlias() || (replace && (!target.isFile() || !target.isWritable())))
        return "保存期间目标文件发生变化，请重新选择。";
    const auto dest = target.absoluteFilePath();
    if (!(replace ? staged.renameOverwrite(dest) : staged.rename(dest)))
        return "无法提交 GLB，请检查目标文件名、写入权限和同名文件。";
    staged.setAutoRemove(false);
    return {};
} catch (const Failure& error) {
    return error.reason;
} catch (const Standard_Failure&) {
    return "几何转换失败，请检查模型。";
} catch (const std::bad_alloc&) {
    return "导出 GLB 的内存不足，请尝试较小的模型。";
} catch (const std::exception&) {
    return "GLB 导出失败，请检查模型和目标位置。";
}

} // namespace rcv
