#include "cad/GlbImport.h"
#include "core/LocalPath.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

#include <BRep_Builder.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Quaternion.hxx>

#include <bit>
#include <cmath>

namespace rcv {
namespace {

struct Failure {
    ImportError code;
    QString message;
};

void require(bool ok, const char* reason = "GLB 结构或索引无效。",
             ImportError code = ImportError::InvalidInput) {
    if (!ok)
        throw Failure{code, QString::fromUtf8(reason)};
}

void limit(bool ok) {
    require(ok, "GLB 超出预览的文件、层级或网格规模限制。", ImportError::ResourceLimit);
}

int indexOf(const QJsonValue& value, int fallback = -1) {
    const int n = value.isUndefined() ? fallback : value.toInt(-1);
    require(n >= 0);
    return n;
}

QJsonObject item(const QJsonArray& array, int i) {
    require(i >= 0 && i < array.size() && array.at(i).isObject());
    return array.at(i).toObject();
}

bool hasPartialMarker(const QJsonObject& object) {
    const auto extras = object.value("extras").toObject();
    // A legacy omission flag must survive even when both keys are present.
    return extras.value("easyViewerPartial").toBool() || extras.value("ruinapPartial").toBool();
}

template<size_t N>
std::array<double, N> vectorOf(const QJsonValue& value, std::array<double, N> fallback = {}) {
    if (!value.isUndefined()) {
        const auto a = value.toArray();
        require(a.size() == N);
        for (size_t i = 0; i < N; ++i) {
            require(a.at(i).isDouble());
            fallback[i] = a.at(i).toDouble();
        }
    }
    return fallback;
}

// glTF matrices use column vectors. Keep non-uniform scale until the final bake.
struct Transform {
    gp_Mat linear{1, 0, 0, 0, 1, 0, 0, 0, 1};
    gp_XYZ origin;

    Transform child(const QJsonObject& node) const {
        gp_Mat basis;
        gp_XYZ translation;
        if (node.contains("matrix")) {
            require(!node.contains("translation") && !node.contains("rotation") && !node.contains("scale"));
            const auto m = vectorOf<16>(node.value("matrix"));
            require(m[3] == 0 && m[7] == 0 && m[11] == 0 && m[15] == 1);
            basis = gp_Mat(m[0], m[4], m[8], m[1], m[5], m[9], m[2], m[6], m[10]);
            translation.SetCoord(m[12], m[13], m[14]);
        } else {
            const auto t = vectorOf<3>(node.value("translation"));
            const auto s = vectorOf<3>(node.value("scale"), {1, 1, 1});
            const auto q = vectorOf<4>(node.value("rotation"), {0, 0, 0, 1});
            gp_Quaternion rotation(q[0], q[1], q[2], q[3]);
            require(std::abs(rotation.Norm() - 1) < 0.001, "GLB 旋转四元数无效。");
            basis = rotation.Normalized().GetMatrix() * gp_Mat(s[0], 0, 0, 0, s[1], 0, 0, 0, s[2]);
            translation.SetCoord(t[0], t[1], t[2]);
        }
        return {linear * basis, linear * translation + origin};
    }

    gp_Pnt point(const char* xyz) const {
        const auto read = [](const char* p) { return std::bit_cast<float>(qFromLittleEndian<quint32>(p)); };
        const auto p = linear * gp_XYZ(read(xyz), read(xyz + 4), read(xyz + 8)) + origin;
        const gp_Pnt mm(p.X() * 1000, -p.Z() * 1000, p.Y() * 1000);
        require(std::abs(mm.X()) < 1e15 && std::abs(mm.Y()) < 1e15 && std::abs(mm.Z()) < 1e15,
                "GLB 包含无效或超出范围的坐标。");
        return mm;
    }
};

Bounds bounds(const Bnd_Box& box) {
    Bounds b;
    box.Get(b.min[0], b.min[1], b.min[2], b.max[0], b.max[1], b.max[2]);
    return b;
}

struct Stream {
    const char* data = nullptr;
    int count = 0, stride = 0;

    quint32 index(int i) const {
        if (!data)
            return i; // Non-indexed primitive.
        const char* p = data + i * stride;
        if (stride == 1)
            return quint8(*p);
        if (stride == 2)
            return qFromLittleEndian<quint16>(p);
        return qFromLittleEndian<quint32>(p);
    }
};

class Reader {
public:
    Reader(Document& out, const std::function<bool()>& cancelled) : doc(out), stop(cancelled) {}

    void read(const QString& path, const std::function<void(QString)>& progress) {
        check();
        QFile file(path);
        require(QFileInfo(path).suffix().compare("glb", Qt::CaseInsensitive) == 0,
                "请选择自包含的 GLB 文件。", ImportError::UnsupportedFormat);
        require(isLocalPath(path)
                && QFileInfo(path).isFile() && file.open(QIODevice::ReadOnly), "请选择可读取的本地 GLB 文件。");
        const auto length = file.size();
        limit(length <= 512 * 1024 * 1024);
        auto word = [&]() {
            char bytes[4];
            require(file.read(bytes, 4) == 4, "GLB 文件截断。");
            return qFromLittleEndian<quint32>(bytes);
        };
        require(word() == 0x46546c67 && word() == 2 && word() == length, "GLB 2.0 文件头或长度无效。");
        const auto jsonLength = word();
        limit(jsonLength <= 16 * 1024 * 1024);
        require(word() == 0x4e4f534a && jsonLength % 4 == 0 && jsonLength <= length - file.pos());
        const auto json = QJsonDocument::fromJson(file.read(jsonLength));
        require(json.isObject(), "GLB JSON 数据损坏。");
        const auto root = json.object();
        const auto asset = root.value("asset").toObject();
        require(asset.value("version") == "2.0" && (!asset.contains("minVersion") || asset.value("minVersion") == "2.0"),
                "仅支持 glTF 2.0。", ImportError::UnsupportedFormat);
        if (hasPartialMarker(asset))
            doc.complete = false;
        for (const char* name : {"extensionsRequired", "animations", "skins", "images", "materials", "scenes"})
            require(!root.contains(name) || root.value(name).isArray());
        require(root.value("extensionsRequired").toArray().isEmpty(),
                "GLB 含不支持的必需扩展。", ImportError::UnsupportedFormat);
        require(root.value("animations").toArray().isEmpty() && root.value("skins").toArray().isEmpty(),
                "仅支持静态 GLB 网格。", ImportError::UnsupportedGeometry);
        const auto buffers = root.value("buffers").toArray();
        const auto images = root.value("images").toArray();
        for (const auto& array : {buffers, images})
            for (const auto value : array)
                require(value.isObject() && !value.toObject().contains("uri"),
                        "GLB 含外链或 URI 资源，仅支持自包含的二进制文件。", ImportError::MissingReference);
        require(buffers.size() == 1, "GLB 必须包含一个内嵌缓冲区。");
        const int size = indexOf(item(buffers, 0).value("byteLength"));
        const auto binLength = word();
        require(word() == 0x004e4942 && binLength % 4 == 0 && binLength == length - file.pos()
                && size > 0 && binLength >= quint32(size) && binLength - size <= 3, "GLB 二进制块无效。");
        check();
        bin.resize(size);
        for (qint64 offset = 0; offset < size;) {
            check();
            const auto n = file.read(bin.data() + offset, qMin<qint64>(size - offset, 4 * 1024 * 1024));
            require(n > 0, "GLB 二进制块截断。");
            offset += n;
        }
        views = root.value("bufferViews").toArray();
        accessors = root.value("accessors").toArray();
        materials = root.value("materials").toArray();
        meshes = root.value("meshes").toArray();
        nodes = root.value("nodes").toArray();
        if (!images.isEmpty())
            doc.warnings << "GLB 预览仅显示基础材质颜色，省略贴图。";
        if (progress)
            progress("读取 GLB 几何…");
        buildScene(root);
        if (!doc.complete) {
            doc.warnings << "此 GLB 由部分模型导出，不包含缺失几何。整模外形和剖切已停用。";
            const auto summary = asset.value("extras").toObject().value("easyViewerSldprt").toObject();
            const int empty = summary.value("emptyBodies").toInt(-1);
            const int mixed = summary.value("mixedBodies").toInt(-1);
            const int faces = summary.value("emptyFaces").toInt(-1);
            if (empty >= 0 && mixed >= 0 && qint64(empty) + mixed > 0 &&
                qint64(empty) + mixed <= faces && faces <= 500000)
                doc.warnings << QStringLiteral("导出时记录的 SLDPRT 缺失范围为 %1 个空显示体、%2 个含空面的显示体，共 %3 个空面。")
                                    .arg(empty).arg(mixed).arg(faces);
        }
        check();
    }

private:
    void check() const {
        if (stop && stop())
            throw Failure{ImportError::Cancelled, {}};
    }

    Stream stream(const QJsonValue& id, bool position) const {
        const auto a = item(accessors, indexOf(id));
        require(!a.contains("sparse") && (!a.contains("normalized") || a.value("normalized") == false),
                "不支持稀疏或归一化 GLB 数据。", ImportError::UnsupportedGeometry);
        const auto view = item(views, indexOf(a.value("bufferView")));
        require(!view.value("extensions").toObject().contains("EXT_meshopt_compression"),
                "不支持压缩 GLB 网格。", ImportError::UnsupportedGeometry);
        require(indexOf(view.value("buffer")) == 0);
        const int type = indexOf(a.value("componentType"));
        if (position)
            require(a.value("type") == "VEC3" && type == 5126, "GLB 顶点必须使用 float32 VEC3。");
        else
            require(a.value("type") == "SCALAR" && (type == 5121 || type == 5123 || type == 5125)
                    && !view.contains("byteStride"), "GLB 索引格式无效。");
        const int width = position ? 12 : type == 5121 ? 1 : type == 5123 ? 2 : 4;
        const int stride = indexOf(view.value("byteStride"), width);
        const int count = indexOf(a.value("count"));
        const qint64 start = indexOf(view.value("byteOffset"), 0);
        const qint64 offset = indexOf(a.value("byteOffset"), 0);
        const qint64 length = indexOf(view.value("byteLength"));
        const int alignment = position ? 4 : width;
        require(count > 0 && stride >= width && stride <= 252 && stride % alignment == 0
                && start % alignment == 0 && offset % alignment == 0 && start + length <= bin.size()
                && offset + qint64(count - 1) * stride + width <= length, "GLB 缓冲区越界或对齐无效。");
        return {bin.constData() + start + offset, count, stride};
    }

    TopoDS_Shape geometry(const QJsonObject& primitive, const Transform& transform, Bnd_Box& box) {
        const auto mode = indexOf(primitive.value("mode"), 4);
        require((mode == 0 || mode == 1 || mode == 4) && !primitive.contains("targets")
                && !primitive.value("extensions").toObject().contains("KHR_draco_mesh_compression"),
                "仅支持未压缩的静态 GLB 三角形、独立线段和点。", ImportError::UnsupportedGeometry);
        const auto vertices = stream(primitive.value("attributes").toObject().value("POSITION"), true);
        const auto indices = primitive.contains("indices") ? stream(primitive.value("indices"), false)
                                                           : Stream{nullptr, vertices.count, 0};
        // Budget expanded instances, not just unique meshes in the input.
        limit(vertices.count <= vertexBudget && --faceBudget >= 0);
        vertexBudget -= vertices.count;
        if (mode != 4) {
            const int stride = mode == 0 ? 1 : 2;
            require(indices.count % stride == 0, "GLB 线段顶点数无效。");
            limit(indices.count / stride <= elementBudget);
            elementBudget -= indices.count / stride;
            TopoDS_Compound elements;
            builder.MakeCompound(elements);
            const auto point = [&](int i) {
                const auto index = indices.index(i);
                require(index < quint32(vertices.count), "GLB 点或线段索引越界。");
                const auto p = transform.point(vertices.data + index * vertices.stride);
                box.Add(p);
                return p;
            };
            for (int i = 0; i < indices.count; i += stride) {
                if (i % 1024 == 0) check();
                const auto a = point(i);
                if (mode == 0) {
                    builder.Add(elements, BRepBuilderAPI_MakeVertex(a).Vertex());
                } else {
                    const auto b = point(i + 1);
                    BRepBuilderAPI_MakeEdge edge(a, b);
                    require(edge.IsDone(), "GLB 线段退化或超出可表示的精度。");
                    builder.Add(elements, edge.Edge());
                }
            }
            return elements;
        }
        require(indices.count % 3 == 0, "GLB 三角形顶点数无效。");
        const int triangles = indices.count / 3;
        limit(triangles <= triangleBudget);
        triangleBudget -= triangles;
        doc.displayTriangleCount += triangles;
        ++doc.displayFaceCount;
        // Unreferenced POSITION entries must not enlarge the measured bounds.
        QVector<int> used(vertices.count);
        int count = 0;
        for (int i = 0; i < indices.count; ++i) {
            if (i % 16384 == 0)
                check();
            const auto index = indices.index(i);
            require(index < quint32(vertices.count), "GLB 三角形索引越界。");
            if (!used[index])
                used[index] = ++count;
        }
        Handle(Poly_Triangulation) tri = new Poly_Triangulation(count, triangles, false);
        for (int i = 0; i < vertices.count; ++i) {
            if (i % 8192 == 0)
                check();
            const auto p = transform.point(vertices.data + i * vertices.stride);
            if (used[i]) {
                tri->SetNode(used[i], p);
                box.Add(p);
            }
        }
        const bool mirrored = transform.linear.Determinant() < 0;
        bool hasArea = false;
        for (int i = 0; i < triangles; ++i) {
            if (i % 8192 == 0)
                check();
            const int a = used[indices.index(3 * i)];
            const int b = used[indices.index(3 * i + 1)];
            const int c = used[indices.index(3 * i + 2)];
            if (!hasArea) {
                const gp_Vec ab(tri->Node(a), tri->Node(b)), ac(tri->Node(a), tri->Node(c));
                hasArea = ab.Crossed(ac).SquareMagnitude() > 0;
            }
            tri->SetTriangle(i + 1, mirrored ? Poly_Triangle(a, c, b) : Poly_Triangle(a, b, c));
        }
        require(hasArea, "GLB 网格仅含退化三角形。");
        tri->ComputeNormals();
        tri->UpdateCachedMinMax();
        TopoDS_Face result;
        builder.MakeFace(result, tri);
        return result;
    }

    std::optional<Quantity_Color> color(const QJsonObject& primitive) const {
        if (!primitive.contains("material"))
            return {};
        const auto material = item(materials, indexOf(primitive.value("material")));
        const auto pbr = material.value("pbrMetallicRoughness").toObject();
        const auto rgba = vectorOf<4>(pbr.value("baseColorFactor"), {1, 1, 1, 1});
        for (const double channel : rgba)
            require(channel >= 0 && channel <= 1, "GLB 材质颜色无效。");
        return Quantity_Color(rgba[0], rgba[1], rgba[2], Quantity_TOC_RGB);
    }

    Bnd_Box addMesh(int meshId, const Transform& transform, Occurrence node) {
        const auto mesh = item(meshes, meshId);
        const auto primitives = mesh.value("primitives").toArray();
        require(!primitives.isEmpty(), "GLB 网格为空。", ImportError::EmptyModel);
        node.definitionId = QStringLiteral("glb/mesh/%1").arg(meshId);
        if (node.name.isEmpty())
            node.name = mesh.value("name").toString().trimmed();
        if (node.name.isEmpty())
            node.name = QStringLiteral("网格 %1").arg(meshId + 1);
        TopoDS_Compound compound;
        if (primitives.size() > 1)
            builder.MakeCompound(compound);
        Bnd_Box box;
        const auto before = doc.displayTriangleCount;
        for (int i = 0; i < primitives.size(); ++i) {
            const auto primitive = item(primitives, i);
            const auto style = color(primitive);
            const auto shape = geometry(primitive, transform, box);
            if (primitives.size() == 1) {
                node.shape = shape;
                node.color = style;
            } else {
                builder.Add(compound, shape);
                if (style)
                    node.subshapeColors.push_back({shape, *style});
            }
        }
        if (primitives.size() > 1)
            node.shape = compound;
        node.displayTriangleCount = doc.displayTriangleCount - before;
        node.bounds = bounds(box);
        doc.nodes.push_back(std::move(node));
        return box;
    }

    Bnd_Box visit(int id, int parent, const Transform& transform) {
        check();
        const auto node = item(nodes, id);
        require(!node.contains("skin") && !node.contains("weights")
                && !node.value("extensions").toObject().contains("EXT_mesh_gpu_instancing"),
                "不支持蒙皮、变形或扩展实例。", ImportError::UnsupportedGeometry);
        const auto world = transform.child(node);
        const auto children = node.value("children").toArray();
        Occurrence occurrence;
        occurrence.id = QStringLiteral("glb/node/%1").arg(id);
        occurrence.parent = parent;
        occurrence.geometryOmitted = hasPartialMarker(node);
        if (occurrence.geometryOmitted) doc.complete = false;
        occurrence.name = node.value("name").toString().trimmed();
        if (children.isEmpty())
            return node.contains("mesh") ? addMesh(indexOf(node.value("mesh")), world, occurrence) : Bnd_Box{};

        const int group = doc.nodes.size();
        if (occurrence.name.isEmpty())
            occurrence.name = QStringLiteral("节点 %1").arg(id + 1);
        doc.nodes.push_back(occurrence);
        Bnd_Box box;
        if (node.contains("mesh")) {
            // In our tree only leaves own geometry. A glTF parent can also own a mesh.
            occurrence.id += "/mesh";
            occurrence.parent = group;
            occurrence.name.clear();
            box.Add(addMesh(indexOf(node.value("mesh")), world, occurrence));
        }
        for (const auto child : children)
            box.Add(visit(indexOf(child), group, world));
        if (box.IsVoid())
            doc.nodes.removeLast(); // Skip empty branches, e.g. camera nodes.
        else
            doc.nodes[group].bounds = bounds(box);
        return box;
    }

    void buildScene(const QJsonObject& root) {
        limit(nodes.size() <= 100000);
        QVector<int> parents(nodes.size(), -1);
        for (int id = 0; id < nodes.size(); ++id) {
            const auto children = item(nodes, id).value("children");
            require(children.isUndefined() || children.isArray());
            for (const auto child : children.toArray()) {
                const int i = indexOf(child);
                require(i < nodes.size() && parents[i] < 0, "GLB 节点重复或越界。");
                parents[i] = id;
            }
        }
        QJsonArray roots;
        for (int i = 0; i < nodes.size(); ++i) {
            if (parents[i] < 0)
                roots.append(i);
            int depth = 0;
            for (int p = parents[i]; p >= 0; p = parents[p]) {
                require(p != i, "GLB 节点层级存在循环。");
                limit(++depth < 128);
            }
        }
        if (root.contains("scenes") || root.contains("scene")) {
            const auto scene = item(root.value("scenes").toArray(), indexOf(root.value("scene"), 0));
            roots = scene.value("nodes").toArray();
        }
        Bnd_Box box;
        for (const auto id : roots) {
            const int i = indexOf(id);
            require(i < nodes.size() && parents[i] == -1, "GLB 场景根节点无效或重复。");
            parents[i] = -2;
            box.Add(visit(i, -1, Transform{}));
        }
        require(!box.IsVoid(), "GLB 场景中没有可显示的几何。", ImportError::EmptyModel);
        doc.bounds = bounds(box);
    }

    Document& doc;
    const std::function<bool()>& stop;
    QByteArray bin;
    QJsonArray views, accessors, materials, meshes, nodes;
    BRep_Builder builder;
    // A non-indexed STL converted to GLB has three vertices per triangle.
    int vertexBudget = 15'000'000, triangleBudget = 5'000'000, faceBudget = 100'000;
    int elementBudget = 200'000; // Individually represented point/line topology.
};

} // namespace

ImportResult importGlb(const QString& path, quint64 generation,
                       const std::function<bool()>& cancelled,
                       const std::function<void(QString)>& progress) {
    try {
        auto doc = std::make_shared<Document>();
        doc->fileName = QFileInfo(path).fileName();
        doc->generation = generation;
        doc->sourceFormat = "GLB";
        doc->sourceUnit = "m";
        Reader(*doc, cancelled).read(path, progress);
        return {doc, {}, false, ImportError::None};
    } catch (const Failure& failure) {
        return {{}, failure.message, failure.code == ImportError::Cancelled, failure.code};
    } catch (const std::bad_alloc&) {
        return {{}, "GLB 预览内存不足。", false, ImportError::ResourceLimit};
    } catch (const Standard_Failure&) {
        return {{}, "GLB 三角网格转换失败。", false, ImportError::ConversionFailed};
    }
}

} // namespace rcv
