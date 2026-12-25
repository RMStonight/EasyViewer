#include "cad/XtImport.h"
#include "core/LocalPath.h"
#include "cad/XtBuild.h"
#include "core/ImportBudget.h"

#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <Standard_OutOfMemory.hxx>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#ifdef Q_OS_MACOS
#include <sys/mman.h>
#endif

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rcv {
namespace {
using xt::Node;

struct Failure { ImportError code; QString message; };

xt::Nodes readText(QFile& file, qint64 bytes, const std::function<bool()>& stop,
                   const QElapsedTimer& timer, qint64& ioNs) {
    const auto read = [&](char* buffer) {
        for (qint64 offset = 0; offset < bytes;) {
            if (stop && stop()) throw Failure{ImportError::Cancelled, {}};
            const auto count = file.read(buffer + offset, std::min<qint64>(bytes - offset, 4ll << 20));
            if (count <= 0) throw Failure{ImportError::InvalidInput, "X_T 文件读取不完整。"};
            offset += count;
        }
        if (file.error() != QFile::NoError || file.size() != bytes)
            throw Failure{ImportError::InvalidInput, "X_T 文件读取不完整。"};
        ioNs = timer.nsecsElapsed();
        return xt::decodeInPlace({buffer, size_t(bytes)}, stop);
    };
#ifdef Q_OS_MACOS
    // Large malloc buffers may stay charged to phys_footprint long after
    // free. Unmap this scratch space before building geometry, also on
    // cancellation. Never map the source file, which may change mid-read.
    if (bytes >= guardedXtBytes) {
        void* block = mmap(nullptr, size_t(bytes), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        if (block == MAP_FAILED) throw std::bad_alloc{};
        const auto release = qScopeGuard([&]{ munmap(block, size_t(bytes)); });
        return read(static_cast<char*>(block));
    }
#endif
    QByteArray buffer(bytes, Qt::Uninitialized);
    return read(buffer.data());
}

void require(bool ok) {
    if (!ok) throw Failure{ImportError::InvalidInput, "X_T 装配或几何引用无效。"};
}
Bounds bounds(const Bnd_Box& box) {
    require(!box.IsVoid() && !box.IsOpen());
    Bounds result;
    auto& [lo, hi] = result;
    box.Get(lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]);
    for (int i = 0; i < 3; ++i)
        require(std::isfinite(lo[i]) && std::isfinite(hi[i]) && lo[i] >= -1.e10 && hi[i] <= 1.e10);
    return result;
}

// Transmit indices are file-local, including when two definitions use the
// same node_id. Build reverse owner lists once and share immutable definitions.
class Assembly {
public:
    Assembly(const xt::Nodes& nodes, double scale, Document& doc,
             const std::function<bool()>& stop, const std::function<void(QString)>& report)
        : geometry(nodes, scale, stop), scale(scale), doc(doc), stop(stop), report(report) {}

    void read(const xt::Nodes& data) {
        QElapsedTimer timer;
        timer.start();
        QVector<int> parts;
        QSet<int> referenced;
        auto keys = data.keys();
        std::sort(keys.begin(), keys.end());
        int checked = 0;
        for (int id : std::as_const(keys)) {
            if (++checked % 4096 == 0 && stop && stop()) throw Failure{ImportError::Cancelled,{}};
            const auto& n = geometry.get(id);
            switch (n.type) {
            case 10: case 12: parts.append(id); break;
            case 11:
                geometry.get(n.ref(5), 10);
                instances[n.ref(5)].append(id);
                referenced.insert(n.ref(3));
                break;
            case 14: {
                const auto& shell = geometry.get(n.ref(6), 13);
                int body = shell.ref(2);
                if (!body) body = geometry.get(shell.ref(7), 19).ref(2);
                geometry.get(body, 12);
                faces[body].append(id);
                ++total;
                break;
            }
            case 81: attribute(n); break;
            }
        }
        // Validate cycles, expansion and all placements before dispatching work.
        for (int id : std::as_const(parts))
            if (!referenced.contains(id)) visit(id, -1, 0, {});
        require(visited.size() == parts.size());
        auto& t = doc.stepTimings.xt;
        t.indexNs = timer.nsecsElapsed();
        xt::buildDefinitions(data,scale,colors,definitions,t,stop,report);
        timer.start();
        const auto omitted = t.omitted, approx = t.approximate, supports = t.supports;
        const auto skipped = std::count_if(definitions.begin(), definitions.end(),
                                          [](const auto& d){return d.result->shape.IsNull();});
        // Full documents still report exact extents in the status bar. On mixed
        // imports even a sound leaf needs only a conservative display box here.
        const auto box = attach(!skipped && !omitted && !approx && !openSolids);
        if (box.IsVoid() || !doc.displayTriangleCount)
            throw Failure{ImportError::UnsupportedGeometry, "X_T 中没有可可靠重建的曲面。请从原软件另存为 STEP。"};
        doc.bounds = bounds(box);
        t.assemblyNs = timer.nsecsElapsed();
        if (skipped || omitted || approx || openSolids) {
            doc.complete = false;
            doc.partialMeasurement = std::any_of(doc.nodes.cbegin(),doc.nodes.cend(),[](const Occurrence& n){
                return (n.measurementGeometry && !n.measurementGeometry->IsEmpty()) ||
                       (n.analyticSupports && !n.analyticSupports->IsEmpty());
            });
            doc.warnings << QStringLiteral("X_T 共 %1 个源面，按定义统计。%2 个面通过精确测量校验，%3 个面仅供近似预览，%4 个面未能重建。")
                .arg(total).arg(total-omitted-approx).arg(approx).arg(omitted);
            if (omitted) doc.warnings << QStringLiteral("未能重建的面保留可读边界。");
            if (skipped) doc.warnings << QStringLiteral("%1 个结构无可用几何。").arg(skipped);
            if (supports) doc.warnings << QStringLiteral("其中 %1 个近似显示的面保留了原始平面或圆柱面。原始平面可用于无限平面测量，近似边界不参与精确测距。").arg(supports);
            if (openSolids) doc.warnings << QStringLiteral("%1 个体仅还原为独立曲面，不提供封闭实体间隙。").arg(openSolids);
            doc.warnings << (doc.partialMeasurement ?
                QStringLiteral("精确测量仅限可核验的原始几何。整模精确包围盒和剖切已停用，世界包围盒可切换「显示估算」。") :
                QStringLiteral("没有可核验的原始几何，已停用测量和剖切。"));
            doc.warnings << QStringLiteral("导出 GLB 包含已读入的几何，包括近似预览和隐藏件。");
        }
    }

private:
    xt::Geometry geometry;
    double scale;
    Document& doc;
    const std::function<bool()>& stop;
    const std::function<void(QString)>& report;
    QHash<int, QVector<int>> instances, faces;
    QHash<int, Quantity_Color> colors;
    QHash<int, QString> names;
    QHash<int,int> indices;
    std::vector<xt::Definition> definitions;
    QVector<int> nodeDefinition;
    QSet<int> visiting, visited;
    int total = 0, openSolids = 0;

    void attribute(const Node& a) {
        if (a.values.size() < 8 || !a.ref(7) || !a.ref(1)) return;
        const int type = geometry.get(a.ref(1), 80).ref(2);
        const auto& v = geometry.get(a.ref(7));
        if (type == 8001 && v.type == 83 && v.values.size() == 3) {
            for (double c : v.values) if (!(c >= 0 && c <= 1)) return;
            colors.insert(a.ref(2), Quantity_Color(v.number(0), v.number(1), v.number(2), Quantity_TOC_sRGB));
        } else if (type == 8017 && v.type == 84 && v.values.size() <= 1024) {
            QByteArray raw;
            for (double c : v.values) if (c > 0 && c <= 255) raw.append(char(int(c)));
            const auto name = QString::fromUtf8(raw).simplified();
            if (!name.isEmpty() && !name.contains(QChar::ReplacementCharacter)) names.insert(a.ref(2), name);
        }
    }

    TopLoc_Location transform(int index) const {
        if (!index) return {};
        const auto& t = geometry.get(index, 100);
        // XT stores (R * p + t) * scale. A TopLoc_Location must be rigid.
        const gp_XYZ translation = geometry.point(t, 13).XYZ();
        const gp_Mat matrix(t.number(4), t.number(5), t.number(6), t.number(7), t.number(8),
                            t.number(9), t.number(10), t.number(11), t.number(12));
        const auto product = matrix.Transposed() * matrix;
        if (std::abs(t.number(16) - 1.) > 1.e-12 || matrix.Determinant() < 0 || (t.ref(17) & ~3))
            throw Failure{ImportError::UnsupportedGeometry, "X_T 暂不支持缩放、镜像或非刚性实例变换。"};
        for (int i = 1; i <= 3; ++i) {
            for (int j = 1; j <= 3; ++j)
                require(std::abs(product.Value(i, j) - (i == j ? 1. : 0.)) < 1.e-10);
            const double p = t.values.at(17 + i);
            require(std::isnan(p) || p == 0.);
        }
        if (t.ref(17) == 0 && translation.SquareModulus() == 0. &&
            matrix.Value(1,1) == 1. && matrix.Value(2,2) == 1. && matrix.Value(3,3) == 1. &&
            matrix.Value(1,2) == 0 && matrix.Value(1,3) == 0 && matrix.Value(2,3) == 0)
            return {};
        gp_Trsf tr;
        tr.SetValues(t.number(4), t.number(5), t.number(6), translation.X(),
                     t.number(7), t.number(8), t.number(9), translation.Y(),
                     t.number(10), t.number(11), t.number(12), translation.Z());
        return TopLoc_Location(tr);
    }

    void visit(int id, int parent, int instance, const TopLoc_Location& world) {
        if (stop && stop()) throw Failure{ImportError::Cancelled, {}};
        require(!visiting.contains(id) && visiting.size() < 100);
        if (doc.nodes.size() >= 100000)
            throw Failure{ImportError::ResourceLimit, "X_T 展开的装配超出本机预览预算。"};
        visiting.insert(id);
        const auto leave = qScopeGuard([&] { visiting.remove(id); });
        visited.insert(id);
        const auto& def = geometry.get(id);
        require(def.type == 10 || def.type == 12);
        const int index = doc.nodes.size();
        Occurrence item;
        item.parent = parent;
        item.definitionId = QString::number(id);
        item.id = parent < 0 ? item.definitionId : doc.nodes.at(parent).id + "/" + QString::number(instance);
        if (instance) item.localToParent = transform(geometry.get(instance, 11).ref(4));
        item.localToWorld = world * item.localToParent;
        const auto label = def.type == 10 ? QStringLiteral("装配") :
                           def.ref(16) == 3 ? QStringLiteral("片体") : QStringLiteral("体");
        item.name = names.value(instance, names.value(id, label + " " + item.definitionId));
        if (colors.contains(instance)) item.color = colors.value(instance);
        else if (colors.contains(id)) item.color = colors.value(id);
        const auto location = item.localToWorld;
        doc.nodes.append(std::move(item));
        if (def.type == 10) {
            nodeDefinition.append(-1);
            const auto children = instances.value(id);
            for (int child : children)
                visit(geometry.get(child, 11).ref(3), index, child, location);
        } else {
            if (!indices.contains(id)) {
                indices.insert(id,int(definitions.size()));
                definitions.push_back({id,0,faces.take(id),{}});
                if (def.ref(16) != 3) ++openSolids;
            }
            const int d = indices.value(id);
            ++definitions[d].instances;
            nodeDefinition.append(d);
        }
    }

    Bnd_Box attach(bool full) {
        // Count expanded permission maps too. A failed surface can leave
        // many verified edges but no triangles, including on repeated bodies.
        const auto instanceBytes = [](const xt::Part& part) -> quint64 {
            const quint64 entries = quint64(part.original.Extent()) + part.analyticSupports.Extent();
            return 512 + entries * 160 + quint64(part.colors.size()) * 128;
        };
        quint64 remaining = 0;
        for (const auto& d : definitions)
            remaining += quint64(d.instances) * instanceBytes(*d.result);
        const auto checkRoom = [&] {
            const auto memory = systemMemory();
            const auto pressure = systemPressure();
            auto room = memoryRoom(memory);
#ifdef Q_OS_MACOS
            if (pressure == Pressure::Warning) room = warningRoom(room);
#endif
            if ((memory.physical && remaining > room) || pressure == Pressure::Critical)
                throw xt::BuildLimit{};
        };
        checkRoom();
        Bnd_Box root;
        QVector<Bnd_Box> boxes(doc.nodes.size());
        QElapsedTimer timer;
        for (int i = 0; i < doc.nodes.size(); ++i) {
            if (stop && stop()) throw Failure{ImportError::Cancelled, {}};
            if (nodeDefinition[i] < 0) continue;
            const auto& d = definitions[nodeDefinition[i]];
            const auto& part = *d.result;
            if (i && i % 256 == 0) checkRoom();
            remaining -= instanceBytes(part);
            if (part.shape.IsNull()) continue;
            auto& item = doc.nodes[i];
            const auto& def = geometry.get(d.id,12);
            item.shape = part.shape.Moved(item.localToWorld);
            item.geometryOmitted = part.omitted || part.approximate || def.ref(16) != 3;
            item.displayTriangleCount = part.triangles;
            for (const auto& style : part.colors)
                item.subshapeColors.append({style.shape.Moved(item.localToWorld), style.color});
            auto allowed = std::make_shared<TopTools_MapOfShape>();
            for (TopTools_MapOfShape::Iterator it(part.original); it.More(); it.Next())
                allowed->Add(it.Key().Moved(item.localToWorld));
            item.measurementGeometry = std::move(allowed);
            if (!part.analyticSupports.IsEmpty()) {
                auto analytic = std::make_shared<TopTools_MapOfShape>();
                for (TopTools_MapOfShape::Iterator it(part.analyticSupports); it.More(); it.Next())
                    analytic->Add(it.Key().Moved(item.localToWorld));
                item.analyticSupports = std::move(analytic);
            }
            timer.start();
            if (full) BRepBndLib::AddOptimal(item.shape,boxes[i],false,false);
            else BRepBndLib::Add(item.shape,boxes[i]);
            doc.stepTimings.xt.boundsNs += timer.nsecsElapsed();
            require(!boxes[i].IsVoid());
            doc.displayFaceCount += part.surfaces;
            doc.displayTriangleCount += part.triangles;
        }
        // Reduce child bounds bottom-up, then remove only the empty subtrees
        // that the original depth-first import skipped. Keep preorder indices.
        for (int i = int(doc.nodes.size())-1; i >= 0; --i) {
            auto& item = doc.nodes[i];
            if (!boxes[i].IsVoid()) item.bounds = bounds(boxes[i]);
            if (item.parent < 0) root.Add(boxes[i]);
            else {
                boxes[item.parent].Add(boxes[i]);
                if (boxes[i].IsVoid() || item.geometryOmitted)
                    doc.nodes[item.parent].geometryOmitted = true;
            }
        }
        int kept = 0;
        for (int i = 0; i < doc.nodes.size(); ++i) {
            if (boxes[i].IsVoid()) continue;
            auto& item = doc.nodes[i];
            if (item.parent >= 0) item.parent = nodeDefinition[item.parent];
            nodeDefinition[i] = kept;
            if (kept != i) doc.nodes[kept] = std::move(item);
            ++kept;
        }
        doc.nodes.resize(kept);
        return root;
    }
};
}

ImportResult importXt(const QString& path, quint64 generation, double factor,
                      const std::function<bool()>& cancelled,
                      const std::function<void(QString)>& progress) try {
    QElapsedTimer timer;
    timer.start();
    primeImportCpu();
    const auto info = QFileInfo(path);
    if (info.suffix().compare("x_t", Qt::CaseInsensitive) != 0)
        throw Failure{ImportError::UnsupportedFormat, "请选择 Parasolid 文本 X_T 文件。"};
    const auto unit = xtSourceUnit(factor);
    if (unit.isEmpty())
        throw Failure{ImportError::UnitUnknown, "请确认 X_T 源单位。"};
    if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
    QFile file(path);
    if (!isLocalPath(path) || !info.isFile() || !file.open(QIODevice::ReadOnly))
        throw Failure{ImportError::InvalidInput, "无法读取本地 X_T 文件。"};
    const auto bytes = file.size();
    if (bytes <= 0) throw Failure{ImportError::InvalidInput, "无法读取 X_T 文件内容。"};
    if (bytes > xt::MaxBytes)
        throw Failure{ImportError::ResourceLimit, "X_T 超过 500 MiB 的预览上限。"};
    if (progress) progress("正在读取 X_T 文本和装配索引…");
    qint64 ioNs = 0;
    auto data = readText(file, bytes, cancelled, timer, ioNs);
    const auto decoded = timer.nsecsElapsed();
    auto doc = std::make_shared<Document>();
    doc->stepTimings.xt.ioNs = ioNs;
    doc->stepTimings.xt.decodeNs = decoded - ioNs;
    doc->generation = generation;
    doc->fileName = info.fileName();
    doc->sourceFormat = "X_T";
    doc->sourceUnit = unit;
    Assembly(data, factor, *doc, cancelled, progress).read(data);
    if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
    doc->stepTimings.readNs = timer.nsecsElapsed();
    return {std::move(doc), {}};
} catch (const Failure& f) {
    return {{}, f.message, f.code == ImportError::Cancelled, f.code};
} catch (const xt::BuildLimit&) {
    return {{}, "X_T 几何超出可用内存或显示预算。", false, ImportError::ResourceLimit};
} catch (const Standard_OutOfMemory&) {
    return {{}, "内存不足，无法还原 X_T 模型。", false, ImportError::ResourceLimit};
} catch (const std::bad_alloc&) {
    return {{}, "内存不足，无法还原 X_T 模型。", false, ImportError::ResourceLimit};
} catch (const std::runtime_error& e) {
    if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
    return {{}, QString::fromUtf8(e.what()), false, ImportError::InvalidInput};
} catch (...) {
    return {{}, "X_T 几何转换失败，请检查源文件。", false, ImportError::ConversionFailed};
}
}
