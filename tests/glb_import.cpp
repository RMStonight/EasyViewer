#include "cad/GlbImport.h"
#include "cad/Measure.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtEndian>

#include <BRep_Tool.hxx>
#include <TopoDS.hxx>

#include <bit>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using namespace rcv;

void check(bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

void box(const Measurement& m, Bounds expected) {
    check(m.ok() && m.category == "mesh_approx", "not a mesh measurement");
    for (int i = 0; i < 3; ++i)
        check(std::abs(m.bounds.min[i] - expected.min[i]) < 0.05
              && std::abs(m.bounds.max[i] - expected.max[i]) < 0.05, "wrong world bounds");
}

void append(QByteArray& data, quint32 value) {
    const auto le = qToLittleEndian(value);
    data.append(reinterpret_cast<const char*>(&le), sizeof(le));
}

QJsonObject scene() {
    return QJsonDocument::fromJson(R"({
        "asset":{"version":"2.0"}, "scene":0, "scenes":[{"nodes":[0,3]}],
        "nodes":[
            {"name":"group", "matrix":[1,0,0,0, 0,1,0,0, 0,0,1,0, 1,2,3,1], "children":[1,2]},
            {"mesh":0,"translation":[0,0,1],"rotation":[0,0,0.70710678,0.70710678],"scale":[2,1,1]},
            {"mesh":1,"translation":[2,0,0],"scale":[-1,1,1]},
            {"mesh":0}
        ],
        "meshes":[
            {"name":"shared","primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]},
            {"primitives":[{"attributes":{"POSITION":2},"material":0},{"attributes":{"POSITION":2},"material":1}]}
        ],
        "materials":[
            {"pbrMetallicRoughness":{"baseColorFactor":[0.2,0.4,0.8,1]}},
            {"pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1]}}
        ],
        "buffers":[{"byteLength":76}],
        "bufferViews":[{"buffer":0,"byteLength":64,"byteStride":16},{"buffer":0,"byteOffset":64,"byteLength":12}],
        "accessors":[
            {"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[5,7,10]},
            {"bufferView":1,"componentType":5125,"count":3,"type":"SCALAR"},
            {"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,2,0]}
        ]
    })").object();
}

QByteArray fixture(const QJsonObject& root, quint32 lastIndex = 2) {
    auto json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    while (json.size() % 4)
        json.append(' ');
    QByteArray data;
    for (quint32 n : {0x46546c67u, 2u, quint32(28 + json.size() + 76), quint32(json.size()), 0x4e4f534au})
        append(data, n);
    data += json;
    append(data, 76);
    append(data, 0x004e4942);
    // Strided POSITION. The distant last point is deliberately unreferenced.
    for (float n : {0,0,0,42, 1,0,0,42, 0,2,0,42, 5,7,10,42})
        append(data, std::bit_cast<quint32>(n));
    append(data, 0);
    append(data, 1);
    append(data, lastIndex);
    return data;
}
} // namespace

int main(int argc, char** argv) try {
    QCoreApplication app(argc, argv);
    check(app.arguments().size() == 2, "expected fixtures directory");
    const auto path = QDir(app.arguments().at(1)).filePath("F07_box.glb");
    const auto result = importGlb(path, 73);
    check(bool(result.document), qPrintable(result.error));
    const auto& doc = *result.document;
    check(doc.generation == 73 && doc.sourceFormat == "GLB" && doc.sourceUnit == "m" && doc.internalUnit == "mm"
          && doc.nodes.size() == 1 && doc.nodes.first().name == "PlainBox", "F07 metadata");
    const auto& leaf = doc.nodes.first();
    TopLoc_Location location;
    const auto tri = BRep_Tool::Triangulation(TopoDS::Face(leaf.shape), location);
    check(!tri.IsNull() && tri->NbTriangles() == 12 && tri->NbNodes() == 8 && location.IsIdentity(), "F07 mesh");
    const auto m = measure(doc, MeasureMode::Bounds);
    box(m, {{0,0,0}, {120,60,8}});
    check(!measure(doc, MeasureMode::Diameter, {doc.generation, 0, leaf.shape}).ok(), "CAD mode on mesh");
    std::cout << "F07 mesh_approx mm";
    for (int i = 0; i < 3; ++i)
        std::cout << " [" << m.bounds.min[i] << ", " << m.bounds.max[i] << "]";
    std::cout << '\n';

    QTemporaryDir temp;
    check(temp.isValid(), "temporary directory");
    const auto sample = temp.filePath("scene.GLB");
    auto load = [&](const QByteArray& content) {
        QFile file(sample);
        check(file.open(QIODevice::WriteOnly) && file.write(content) == content.size(), "temporary GLB");
        file.close();
        return importGlb(sample, 74);
    };
    const auto generated = load(fixture(scene()));
    check(bool(generated.document), qPrintable(generated.error));
    const auto& tree = *generated.document;
    check(tree.nodes.size() == 4 && tree.nodes[1].parent == 0 && tree.nodes[2].parent == 0
          && tree.nodes[3].parent == -1 && tree.nodes[1].id != tree.nodes[3].id
          && tree.nodes[1].definitionId == tree.nodes[3].definitionId, "scene hierarchy or instances");
    const auto style = tree.nodes[1].color;
    check(style && std::abs(style->Blue() - 0.8) < 1e-6 && tree.nodes[2].subshapeColors.size() == 2
          && tree.nodes[2].subshapeColors[1].color.Red() == 1, "base colors");
    box(measureBounds(tree, {1}), {{-1000,-4000,2000}, {1000,-4000,4000}});
    box(measureBounds(tree, {2}), {{2000,-3000,2000}, {3000,-3000,4000}});
    box(measureBounds(tree, {3}), {{0,0,0}, {1000,0,2000}});
    box(measureBounds(tree, {0}), {{-1000,-4000,2000}, {3000,-3000,4000}});
    const auto mirrored = BRep_Tool::Triangulation(TopoDS::Face(tree.nodes[2].subshapeColors[0].shape), location);
    check(!mirrored.IsNull() && mirrored->Normal(1).Y() < -0.99, "mirrored winding");

    auto s = scene();
    s["nodes"] = QJsonArray{QJsonObject{{"mesh", 0}, {"children", QJsonArray{1, 2}}},
                            QJsonObject{{"mesh", 0}}, QJsonObject{{"name", "camera"}}};
    s.remove("scene");
    s.remove("scenes");
    const auto nested = load(fixture(s));
    check(nested.document && nested.document->nodes.size() == 3 && nested.document->nodes[0].shape.IsNull()
          && nested.document->nodes[1].parent == 0 && nested.document->nodes[2].parent == 0,
          "node owning both mesh and children or empty branch");

    auto reject = [&](const QByteArray& bytes, ImportError expected = ImportError::InvalidInput) {
        const auto bad = load(bytes);
        check(!bad.document && !bad.error.isEmpty() && bad.code == expected && !bad.cancelled, "invalid GLB accepted or misclassified");
    };
    s = scene();
    s["images"] = QJsonArray{QJsonObject{{"uri", "https://invalid.example/texture.png"}}};
    reject(fixture(s), ImportError::MissingReference);
    s = scene();
    s["buffers"] = QJsonArray{QJsonObject{{"uri", "../missing.bin"}, {"byteLength", 76}}};
    reject(fixture(s), ImportError::MissingReference);
    s = scene();
    s["extensionsRequired"] = QJsonArray{"UNKNOWN_required"};
    reject(fixture(s), ImportError::UnsupportedFormat);
    s = scene();
    s["nodes"] = QJsonArray{QJsonObject{{"children", QJsonArray{0}}}};
    reject(fixture(s));
    QJsonArray deep;
    for (int i = 0; i < 128; ++i)
        deep.append(QJsonObject{{"children", QJsonArray{i + 1}}});
    deep.append(QJsonObject{{"mesh", 0}});
    s["nodes"] = deep;
    reject(fixture(s), ImportError::ResourceLimit);
    s = scene();
    s["bufferViews"] = QJsonArray{QJsonObject{{"buffer", 0},{"byteOffset", 2147483644},{"byteLength", 64}}};
    reject(fixture(s));
    reject(fixture(scene(), 4));
    reject(fixture(scene(), 1));
    auto bytes = fixture(scene());
    reject(bytes.chopped(1));
    qToLittleEndian<quint32>(0x7f800000u, bytes.data() + bytes.size() - 76);
    reject(bytes);
    auto lineScene = scene();
    lineScene["nodes"] = QJsonArray{QJsonObject{{"mesh", 0}}};
    lineScene["scenes"] = QJsonArray{QJsonObject{{"nodes", QJsonArray{0}}}};
    const auto draw = [](int mode, int position) {
        return QJsonObject{{"mode", mode}, {"attributes", QJsonObject{{"POSITION", position}}}};
    };
    lineScene["meshes"] = QJsonArray{QJsonObject{{"primitives", QJsonArray{draw(0, 2), draw(1, 0)}}}};
    const auto wire = load(fixture(lineScene));
    check(wire.document && wire.document->meshOnly() && wire.document->displayTriangleCount == 0,
          "GLB point and line geometry");
    box(measureBounds(*wire.document, {}), {{0,-10000,0}, {5000,0,7000}});
    lineScene["meshes"] = QJsonArray{QJsonObject{{"primitives", QJsonArray{draw(1, 2)}}}};
    reject(fixture(lineScene)); // An odd number of line vertices.
    lineScene["meshes"] = QJsonArray{QJsonObject{{"primitives", QJsonArray{draw(3, 0)}}}};
    reject(fixture(lineScene), ImportError::UnsupportedGeometry);
    lineScene["meshes"] = QJsonArray{QJsonObject{{"primitives", QJsonArray{draw(4, 2),draw(1,0)}}}};
    auto checkPartial = [&](const QJsonObject& marked, bool nodeOmitted) {
        const auto partial = load(fixture(marked)).document;
        check(partial && !partial->complete && !partial->canMeasure() && !partial->warnings.empty()
              && partial->nodes.size() == 1 && partial->nodes.first().geometryOmitted == nodeOmitted,
              "partial source provenance");
    };
    for (const auto& extras : {QJsonObject{{"easyViewerPartial", true}},
                               QJsonObject{{"ruinapPartial", true}},
                               QJsonObject{{"easyViewerPartial", false}, {"ruinapPartial", true}}}) {
        auto marked = lineScene;
        marked["asset"] = QJsonObject{{"version", "2.0"}, {"extras", extras}};
        checkPartial(marked, false);
        marked = lineScene;
        marked["nodes"] = QJsonArray{QJsonObject{{"mesh", 0}, {"extras", extras}}};
        checkPartial(marked, true);
    }
    bool cancel = false;
    const auto cancelled = importGlb(path, 75, [&] { return cancel; }, [&](QString) { cancel = true; });
    check(cancelled.cancelled && cancelled.code == ImportError::Cancelled && !cancelled.document, "cancel during mesh");
    std::cout << "GLB transforms, instances, range checks, resource policy and cancellation passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
