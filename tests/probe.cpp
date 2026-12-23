#include "cad/Measure.h"
#include "cad/Import.h"
#include "cad/GlbExport.h"
#include "cad/OtherImport.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QTemporaryDir>

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Tool.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Vertex.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>

#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace {

using namespace rcv;

struct Metrics {
    QJsonObject values;

    void add(const QString& key, double value) {
        if (values.contains(key) || !std::isfinite(value))
            throw std::runtime_error(("无效或重复的指标 " + key).toStdString());
        values.insert(key, value);
    }

    void xyz(const QString& prefix, const std::array<double, 3>& data) {
        add(prefix + "_x", data[0]);
        add(prefix + "_y", data[1]);
        add(prefix + "_z", data[2]);
    }

    void spans(const QString& id, const Bounds& b) {
        xyz(id + ".span", {b.span(0), b.span(1), b.span(2)});
    }
};

// An occurrence path identifies one placement. A definition can supply many.
struct Leaves {
    QSet<QString> paths;
    QMap<QString, QList<int>> byDefinition;

    explicit Leaves(const Document& doc) {
        for (int i = 0; i < doc.nodes.size(); ++i) {
            const auto& node = doc.nodes.at(i);
            if (node.shape.IsNull())
                continue;
            if (node.id.isEmpty() || paths.contains(node.id) || node.definitionId.isEmpty())
                throw std::runtime_error("叶实例路径重复或缺少标识");
            paths.insert(node.id);
            byDefinition[node.definitionId].append(i);
        }
        if (paths.isEmpty())
            throw std::runtime_error("未找到叶实例");
    }
};

struct Platform {
    int base = -1;
    int lowY = -1;
    int highY = -1;
};

Platform selectPlatform(const Document& doc, const Leaves& leaves) {
    Platform parts;
    for (const auto& group : leaves.byDefinition) {
        if (group.size() == 1 && parts.base < 0) {
            parts.base = group.front();
        } else if (group.size() == 2 && parts.lowY < 0) {
            parts.lowY = group.front();
            parts.highY = group.back();
        } else {
            throw std::runtime_error("F02 底板或重复块的定义不唯一");
        }
    }
    if (parts.base < 0 || parts.lowY < 0)
        throw std::runtime_error("F02 缺少底板或重复块");
    const auto y = [&](int index) {
        const auto& b = doc.nodes.at(index).bounds;
        return std::midpoint(b.min[1], b.max[1]);
    };
    if (y(parts.lowY) > y(parts.highY))
        std::swap(parts.lowY, parts.highY);
    if (!(y(parts.lowY) < y(parts.highY)))
        throw std::runtime_error("F02 无法按世界 Y 区分两个块");
    return parts;
}

Measurement checked(const Document& doc, MeasureMode mode, const Entity& a = {}, const Entity& b = {}) {
    auto result = measure(doc, mode, a, b);
    if (!result.ok())
        throw std::runtime_error((doc.fileName + " 测量失败 " + result.error).toStdString());
    return result;
}

// Only identify topology here. The UI and this probe use the same measurement code.
struct Part {
    const Document& doc;
    int node;

    static Part single(const Document& doc) {
        const Leaves leaves(doc);
        if (leaves.paths.size() != 1)
            throw std::runtime_error((doc.fileName + " 需要唯一叶实例").toStdString());
        return {doc, leaves.byDefinition.first().front()};
    }

    const Bounds& bounds() const { return doc.nodes.at(node).bounds; }

    QList<Entity> find(TopAbs_ShapeEnum type, auto matches) const {
        TopTools_IndexedMapOfShape shapes;
        TopExp::MapShapes(doc.nodes.at(node).shape, type, shapes);
        QList<Entity> hits;
        for (int i = 1; i <= shapes.Extent(); ++i) {
            const auto& shape = shapes(i);
            if (matches(shape))
                hits.append(Entity{doc.generation, node, shape});
        }
        return hits;
    }

    Entity one(TopAbs_ShapeEnum type, const QString& label, auto matches) const {
        const auto hits = find(type, matches);
        if (hits.size() != 1)
            throw std::runtime_error((doc.fileName + " 无法唯一选取" + label).toStdString());
        return hits.front();
    }

    Entity horizontal(double z) const {
        return one(TopAbs_FACE, "水平面", [z](const TopoDS_Shape& shape) {
            const BRepAdaptor_Surface surface(TopoDS::Face(shape));
            if (surface.GetType() != GeomAbs_Plane)
                return false;
            const auto plane = surface.Plane();
            return plane.Axis().Direction().IsParallel(gp::DZ(), Precision::Angular())
                && std::abs(plane.Location().Z() - z) <= Precision::Confusion();
        });
    }

    Entity solid() const {
        return one(TopAbs_SOLID, "实体", [](const auto&) { return true; });
    }
};

std::pair<Entity, Entity> rims(const Part& plate, double z) {
    auto rings = plate.find(TopAbs_EDGE, [z](const TopoDS_Shape& shape) {
        const BRepAdaptor_Curve edge(TopoDS::Edge(shape));
        return edge.GetType() == GeomAbs_Circle
            && std::abs(edge.Circle().Location().Z() - z) <= Precision::Confusion();
    });
    if (rings.size() != 2)
        throw std::runtime_error("F01 每侧需要两条圆边");
    const auto x = [](const Entity& e) {
        return BRepAdaptor_Curve(TopoDS::Edge(e.shape)).Circle().Location().X();
    };
    if (x(rings.front()) > x(rings.back()))
        std::swap(rings.front(), rings.back());
    if (!(x(rings.front()) < x(rings.back())))
        throw std::runtime_error("F01 无法按世界 X 区分左右圆边");
    return {rings.front(), rings.back()};
}

void measureMount(Metrics& metrics, const Document& doc) {
    const auto plate = Part::single(doc);
    const auto& box = plate.bounds();
    const auto corner = [&](const std::array<double, 3>& xyz) {
        const gp_Pnt target(xyz[0], xyz[1], xyz[2]);
        return plate.one(TopAbs_VERTEX, "外角点", [&](const TopoDS_Shape& shape) {
            return BRep_Tool::Pnt(TopoDS::Vertex(shape)).IsEqual(target, Precision::Confusion());
        });
    };
    const auto start = corner(box.min);
    const auto end = corner(box.max);
    const auto xEnd = corner({box.max[0], box.min[1], box.min[2]});
    const auto edge = plate.one(TopAbs_EDGE, "底部外侧 X 直边", [&](const TopoDS_Shape& shape) {
        const auto& e = TopoDS::Edge(shape);
        if (BRepAdaptor_Curve(e).GetType() != GeomAbs_Line)
            return false;
        TopoDS_Vertex a, b;
        TopExp::Vertices(e, a, b);
        return (a.IsSame(start.shape) && b.IsSame(xEnd.shape))
            || (a.IsSame(xEnd.shape) && b.IsSame(start.shape));
    });
    metrics.add("F01.diagonal", checked(doc, MeasureMode::VertexDistance, start, end).value);
    metrics.add("F01.edge", checked(doc, MeasureMode::EdgeLength, edge).value);

    const auto [left, right] = rims(plate, box.max[2]);
    const auto lowerRight = rims(plate, box.min[2]).second;
    const auto axis = BRepAdaptor_Curve(TopoDS::Edge(right.shape)).Circle().Axis();
    const auto cylinder = plate.one(TopAbs_FACE, "右圆柱面", [&](const TopoDS_Shape& shape) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        return surface.GetType() == GeomAbs_Cylinder
            && axis.IsCoaxial(surface.Cylinder().Axis(), Precision::Angular(), Precision::Confusion());
    });
    metrics.add("F01.radius", checked(doc, MeasureMode::Diameter, left).radius);
    metrics.add("F01.diameter", checked(doc, MeasureMode::Diameter, cylinder).value);
    const auto pitch = checked(doc, MeasureMode::CenterDistance, left, right);
    metrics.add("F01.pitch", pitch.value);
    metrics.xyz("F01.delta", pitch.delta);
    const auto cross = checked(doc, MeasureMode::CenterDistance, left, lowerRight);
    metrics.add("F01.cross_pitch", cross.value);
    metrics.add("F01.cross_dz", cross.delta[2]);
    const auto reverse = checked(doc, MeasureMode::CenterDistance, lowerRight, left);
    if (!(std::abs(cross.value - reverse.value) <= Precision::Confusion()))
        throw std::runtime_error("F01 交换圆边后圆心距发生变化");
    for (int i = 0; i < 3; ++i)
        if (!(std::abs(cross.delta[i] + reverse.delta[i]) <= Precision::Confusion()))
            throw std::runtime_error("F01 交换圆边后分量未反向");
    const auto bottom = plate.horizontal(box.min[2]);
    metrics.add("F01.point_plane", checked(doc, MeasureMode::PointPlane, end, bottom).value);
    metrics.add("F01.rim_gap", checked(doc, MeasureMode::Minimum, left, right).value);
}

void measurePlatform(Metrics& metrics, const Document& doc, const Platform& parts) {
    const Part base{doc, parts.base}, low{doc, parts.lowY}, high{doc, parts.highY};
    const auto lowerFace = low.horizontal(low.bounds().min[2]);
    const auto baseTop = base.horizontal(base.bounds().max[2]);
    metrics.add("F02.parallel_gap", checked(doc, MeasureMode::PlaneDistance, lowerFace, baseTop).value);
    metrics.add("F02.block_gap", checked(doc, MeasureMode::Minimum, low.solid(), high.solid()).value);
}

void measureWedge(Metrics& metrics, const Document& doc) {
    const auto wedge = Part::single(doc);
    const auto bottom = wedge.horizontal(wedge.bounds().min[2]);
    const auto slope = wedge.one(TopAbs_FACE, "斜面", [](const TopoDS_Shape& shape) {
        const BRepAdaptor_Surface surface(TopoDS::Face(shape));
        if (surface.GetType() != GeomAbs_Plane)
            return false;
        const auto normal = surface.Plane().Axis().Direction();
        return !normal.IsParallel(gp::DZ(), Precision::Angular())
            && !normal.IsNormal(gp::DZ(), Precision::Angular());
    });
    metrics.add("F04.angle", checked(doc, MeasureMode::PlaneAngle, slope, bottom).value);
    if (measure(doc, MeasureMode::PlaneDistance, slope, bottom).ok())
        throw std::runtime_error("F04 非平行面不应返回平行面间距");
}

Metrics collect(const QDir& fixtures, const QString& through) {
    quint64 generation = 0;
    const auto load = [&](const QString& name) {
        auto result = importModel(fixtures.filePath(name), ++generation);
        if (!result.document)
            throw std::runtime_error((name + " " + result.error).toStdString());
        if (!result.document->complete || result.document->internalUnit != "mm")
            throw std::runtime_error((name + " 几何不完整或内部单位异常").toStdString());
        return result.document;
    };

    Metrics metrics;
    const auto mount = load("F01_mount.step");
    metrics.add("F01.solids", mount->solids);
    metrics.spans("F01", checked(*mount, MeasureMode::Bounds).bounds);
    metrics.spans("F03", checked(*load("F03_inch.step"), MeasureMode::Bounds).bounds);
    if (through == "M2")
        return metrics;

    const auto platform = load("F02_platform.stp");
    const Leaves leaves(*platform);
    const auto parts = selectPlatform(*platform, leaves);
    metrics.add("F02.leaves", leaves.paths.size());
    metrics.add("F02.leaf_definitions", leaves.byDefinition.size());
    const auto blockBounds = [&](int index) {
        return checked(*platform, MeasureMode::Bounds, {platform->generation, index, {}}).bounds;
    };
    metrics.xyz("F02.block_a_min", blockBounds(parts.lowY).min);
    metrics.xyz("F02.block_b_max", blockBounds(parts.highY).max);
    const auto array = load("F09_array.step");
    metrics.add("F09.leaves", Leaves(*array).paths.size());
    metrics.spans("F09", checked(*array, MeasureMode::Bounds).bounds);
    if (through == "M3")
        return metrics;

    measureMount(metrics, *mount);
    measurePlatform(metrics, *platform, parts);
    measureWedge(metrics, *load("F04_wedge.step"));
    if (through == "M4" || through == "M5") return metrics;

    const auto surfaces = load("F05_mount.igs");
    metrics.spans("F05", checked(*surfaces, MeasureMode::Bounds).bounds);
    const auto stl = importStl(fixtures.filePath("F06_mount.stl"), ++generation, 1.);
    if (!stl.document) throw std::runtime_error(stl.error.toStdString());
    metrics.spans("F06", checked(*stl.document, MeasureMode::Bounds).bounds);
    const auto box = checked(*load("F07_box.glb"), MeasureMode::Bounds);
    metrics.xyz("F07.min", box.bounds.min);
    metrics.xyz("F07.max", box.bounds.max);

    QTemporaryDir output;
    if (!output.isValid()) throw std::runtime_error("无法创建 GLB 验证目录");
    const auto path = output.filePath("assembly.glb");
    const auto error = exportGlb(*platform,path,false);
    if (!error.isEmpty()) throw std::runtime_error(error.toStdString());
    const auto reloaded = load(path);
    metrics.add("F02.glb_leaves", Leaves(*reloaded).paths.size());
    const auto b = checked(*reloaded, MeasureMode::Bounds).bounds;
    metrics.xyz("F02.glb_span", {b.span(0),b.span(1),b.span(2)});
    return metrics;
}

void writeReport(const QString& path, const Metrics& metrics) {
    const QString build = QStringLiteral(RCV_BUILD_ID);
    if (build.trimmed().isEmpty())
        throw std::runtime_error("构建标识为空");

    // Permit reruns, but protect the source fixtures and unrelated files.
    const QFileInfo target(path);
    if (target.isSymLink() || (target.exists() && !target.isFile()))
        throw std::runtime_error("请选择普通文件作为报告目标");
    if (target.size() > 0) {
        QFile previous(path);
        if (!previous.open(QIODevice::ReadOnly))
            throw std::runtime_error("无法检查已有报告");
        const auto old = QJsonDocument::fromJson(previous.read(1024 * 1024)).object();
        if (!old["build"].isString() || !old["metrics"].isObject() || old["schema"].toInt() != 1)
            throw std::runtime_error("拒绝覆盖已有的非报告文件");
    }
    const QJsonObject report{{"schema", 1}, {"build", build}, {"metrics", metrics.values}};
    const auto data = QJsonDocument(report).toJson();
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly) || output.write(data) != data.size() || !output.commit())
        throw std::runtime_error("报告写入失败，请检查输出目录与权限");
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.setApplicationDescription("生成 EasyViewer 的无界面数值报告");
    parser.addHelpOption();
    parser.addOption({"fixtures", "样件目录", "dir"});
    parser.addOption({"through", "累计到指定阶段", "M2|M3|M4|M5|M6|M7"});
    parser.addOption({"out", "输出 JSON 报告", "file"});
    parser.process(app);
    const auto stage = parser.value("through");
    if (!parser.positionalArguments().isEmpty() || parser.value("fixtures").isEmpty()
        || parser.value("out").isEmpty() || !QStringList{"M2","M3","M4","M5","M6","M7"}.contains(stage))
        parser.showHelp(2);

    try {
        const auto metrics = collect(QDir(parser.value("fixtures")), stage);
        writeReport(parser.value("out"), metrics);
        QTextStream(stdout) << stage << " 已写入 " << metrics.values.size() << " 个指标\n";
        return 0;
    } catch (const Standard_Failure&) {
        QTextStream(stderr) << "rcv_probe 无法解析选取对象的几何\n";
        return 1;
    } catch (const std::exception& error) {
        QTextStream(stderr) << "rcv_probe " << QString::fromUtf8(error.what()) << '\n';
        return 1;
    }
}
