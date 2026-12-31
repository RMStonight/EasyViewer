#include "cad/SldprtImport.h"

#include "cad/SldprtContainer.h"
#include "cad/SldprtDisplay.h"
#include "cad/SldprtIndex.h"
#include "core/ImportPolicy.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Face.hxx>

#include <algorithm>
#include <cmath>

namespace rcv {
namespace {
using namespace sldprt;

[[noreturn]] void invalid() {
    throw Failure{ImportError::InvalidInput, QStringLiteral("SLDPRT 显示体与网格记录不一致。")};
}

Bounds range(const Bnd_Box& box) {
    Bounds out;
    box.Get(out.min[0], out.min[1], out.min[2], out.max[0], out.max[1], out.max[2]);
    return out;
}

// Compact only referenced vertices. Dropped strip degeneracies must neither
// enlarge the world bounds nor create pickable geometry. Never weld seams.
void appendMesh(Document& doc, Body&& body, Bnd_Box& world, const Context& ctx) {
    auto& info = *doc.sldprt;
    if (body.triangles.isEmpty()) {
        info.emptyOrdinals.append(body.ordinal);
        return;
    }
    if (body.vertices.isEmpty() || body.normals.size() != body.vertices.size()) invalid();
    if (body.emptyFaces) info.partialOrdinals.append(body.ordinal);

    ctx.check(quint64(body.vertices.size()) * 44 + quint64(body.triangles.size()) * 16 + 16384);
    QVector<int> remap(body.vertices.size(), 0);
    int used = 0;
    int index = 0;
    for (const auto& triangle : std::as_const(body.triangles)) {
        if ((index++ & 8191) == 0) ctx.check();
        for (int i : triangle) {
            if (i < 0 || i >= remap.size()) invalid();
            if (!remap[i]) remap[i] = ++used;
        }
    }
    Handle(Poly_Triangulation) mesh = new Poly_Triangulation(used, int(body.triangles.size()), false, true);
    Bnd_Box box;
    for (int i = 0; i < remap.size(); ++i) {
        if ((i & 8191) == 0) ctx.check();
        if (remap[i] == 0) continue;
        const auto& v = body.vertices.at(i);
        const auto& n = body.normals.at(i);
        // The supported layout stores floating point positions in part space
        // in metres, irrespective of the design's dimension display settings.
        const gp_Pnt p(v[0] * 1000., v[1] * 1000., v[2] * 1000.);
        for (int k = 1; k <= 3; ++k)
            if (!(std::abs(p.Coord(k)) < 1.e15)) invalid();
        mesh->SetNode(remap[i], p);
        mesh->SetNormal(remap[i], gp_Dir(n[0], n[1], n[2]));
        box.Add(p);
    }
    for (int i = 0; i < body.triangles.size(); ++i) {
        if ((i & 8191) == 0) ctx.check();
        const auto& t = body.triangles.at(i);
        mesh->SetTriangle(i + 1, Poly_Triangle(remap[t[0]], remap[t[1]], remap[t[2]]));
    }
    mesh->UpdateCachedMinMax();
    TopoDS_Face face;
    BRep_Builder().MakeFace(face, mesh);
    Occurrence node;
    node.parent = 0;
    node.id = node.definitionId = QStringLiteral("sldprt/body/%1").arg(body.ordinal);
    node.name = QStringLiteral("显示体 %1").arg(body.ordinal);
    node.shape = face;
    node.bounds = range(box);
    node.geometryOmitted = body.emptyFaces > 0;
    node.displayTriangleCount = mesh->NbTriangles();
    doc.displayTriangleCount += node.displayTriangleCount;
    ++doc.displayFaceCount; // One presentation face per body, not the source face count.
    doc.nodes.append(std::move(node));
    world.Add(box);
}

QString ordinals(const QVector<int>& ids) {
    QStringList list;
    for (int i = 0; i < std::min<qsizetype>(ids.size(), 24); ++i) list << QString::number(ids.at(i));
    if (ids.size() > list.size()) list << QStringLiteral("…");
    return list.join(QStringLiteral("、"));
}

void finish(Document& doc, const Bnd_Box& box) {
    const auto& info = *doc.sldprt;
    const auto& s = info.stats;
    if (box.IsVoid() || doc.displayTriangleCount == 0)
        throw Failure{ImportError::EmptyModel, QStringLiteral("SLDPRT 没有可显示的三角形。请在源 CAD 中保存细分数据或另存为 STEP。")};
    if (s.bodies != doc.nodes.size() - 1 + info.emptyOrdinals.size() ||
        s.triangles != doc.displayTriangleCount + s.degenerate + s.omittedTriangles ||
        s.emptyBodies != info.emptyOrdinals.size() || s.mixedBodies != info.partialOrdinals.size())
        invalid();
    doc.bounds = doc.nodes.front().bounds = range(box);
    doc.complete = !s.emptyFaces && !s.emptyBodies;
    doc.partialMeasurement = false;
    doc.warnings << QStringLiteral("画面来自保存的三维网格。显示体按文件顺序编号，使用默认外观，不含特征树。网格本身不能精确测量。");
    if (!doc.complete)
        doc.warnings << QStringLiteral("部分模型。%1 个面没有可用网格，整模尺寸和剖切已停用。").arg(s.emptyFaces);
    if (s.omittedFaces)
        doc.warnings << QStringLiteral("其中 %1 个面的网格与保存的面边界冲突，已隔离，显示与导出均不包含这些面。").arg(s.omittedFaces);
    if (!info.emptyOrdinals.isEmpty())
        doc.warnings << QStringLiteral("无可用三角形的显示体（%1 个）　%2").arg(s.emptyBodies).arg(ordinals(info.emptyOrdinals));
    if (!info.partialOrdinals.isEmpty())
        doc.warnings << QStringLiteral("含空面的显示体（%1 个）　%2").arg(s.mixedBodies).arg(ordinals(info.partialOrdinals));
    if (s.degenerate || s.opposed)
        doc.warnings << QStringLiteral("已排除 %1 个零面积三角形。%2 个三角形与顶点法向存在方向差异，保留原绕序。")
                            .arg(s.degenerate).arg(s.opposed);
}
} // namespace

ImportResult indexSldprt(const QString& path, const Document& base, ImportPolicy& policy) try {
    if (!base.sldprt || base.hasSldprtIndex() || !base.sldprt->source.canIndex() || base.sldprt->saved.isEmpty())
        return {{}, {}, false, ImportError::InvalidInput};
    QElapsedTimer timer;
    timer.start();
    if (!policy.begin()) return {{},policy.error(),false,ImportError::ResourceLimit};
    const Context ctx{[&]{ return policy.stopRequested(); }, {}, [&](quint64 extra) {
        if (policy.stopped() || !policy.pauseIfNeeded()) return false;
        if (!extra || (extra < (1ull << 20) && policy.room() > (32ull << 20))) return true;
        return policy.checkpoint(QStringLiteral("核验 SLDPRT 原始几何"),extra);
    }};
    auto index = buildIndex(path,base,ctx);
    ctx.check();
    if (!index || index->nodes.size() != base.nodes.size()) return {{},{},false,ImportError::UnsupportedGeometry};
    auto doc = std::make_shared<Document>(base);
    doc->sldprt->index = std::move(index);
    for (const auto& node : doc->sldprt->index->nodes)
        for (const auto& face : node)
            if (!face.features.empty()) ++doc->sldprt->measurableFaces;
    if (!doc->sldprt->measurableFaces) return {{},{},false,ImportError::UnsupportedGeometry};
    doc->sldprt->saved.clear();
    doc->sldprt->indexNs = timer.nsecsElapsed();
    doc->partialMeasurement = !doc->complete;
    doc->warnings << QStringLiteral("%1 个面有可精测的原始几何。支持已核验的顶点、直边、圆弧、平面、圆柱、圆锥、球和圆环面。最小距离限可测边。透明对象需先恢复不透明。")
                         .arg(doc->sldprt->measurableFaces);
    return {std::move(doc),{}};
} catch (const Failure& e) {
    if (policy.stopped()) return {{},policy.error(),false,ImportError::ResourceLimit};
    return {{},e.message,e.code == ImportError::Cancelled,e.code};
} catch (const std::bad_alloc&) {
    return {{}, {}, false, ImportError::ResourceLimit};
} catch (const Standard_Failure&) {
    return {{}, {}, false, ImportError::ConversionFailed};
}

ImportResult importSldprt(const QString& path, quint64 generation,
                          const std::function<bool()>& cancelled,
                          const std::function<void(QString)>& progress, ImportPolicy* policy) try {
    const Context ctx{cancelled, progress, [&](quint64 extra) {
        if (!policy) return !extra || extra <= memoryRoom(systemMemory());
        if (policy->stopped() || !policy->pauseIfNeeded()) return false;
        if (!extra) return true;
        // The watchdog keeps a live budget. Resample before large allocations
        // and when the last sample is tight, not for every triangle.
        if (extra < (1ull << 20) && policy->room() > (32ull << 20)) return true;
        return policy->checkpoint(QStringLiteral("读取 SLDPRT 网格"), extra);
    }};
    ctx.report(QStringLiteral("正在核对 SLDPRT 零件和显示数据…"));
    QElapsedTimer timer;
    timer.start();
    auto source = readContainer(path, ctx);
    auto doc = std::make_shared<Document>();
    doc->generation = generation;
    doc->sourceFormat = QStringLiteral("SLDPRT");
    doc->sourceUnit = QStringLiteral("m");
    doc->fileName = QFileInfo(path).fileName();
    doc->guardedDisplay = policy != nullptr;
    auto& info = doc->sldprt.emplace();
    info.version = source.version;
    const bool collectFaces = source.canIndex();
    info.containerNs = timer.nsecsElapsed();
    Occurrence root;
    root.id = QStringLiteral("sldprt");
    root.name = QStringLiteral("零件 · 保存的网格");
    doc->nodes.append(std::move(root));
    Bnd_Box box;
    ctx.report(QStringLiteral("正在读取 SLDPRT 显示体…"));
    timer.restart();
    readDisplay(source.display, source.version, ctx, info.stats, [&](Body&& body) {
        const int node = body.triangles.empty() ? -1 : int(doc->nodes.size());
        if (collectFaces) info.saved.append({body.displayId, node, std::move(body.records)});
        QElapsedTimer build;
        build.start();
        appendMesh(*doc, std::move(body), box, ctx);
        info.meshNs += build.nsecsElapsed();
    }, collectFaces);
    info.decodeNs = timer.nsecsElapsed() - info.meshNs;
    source.display.clear();
    info.source = source;
    finish(*doc, box);
    if (!collectFaces)
        doc->warnings << QStringLiteral("SLDPRT 布局 %1 支持网格浏览，暂不支持原始几何精测。").arg(info.version);
    ctx.report(QStringLiteral("正在复核 SLDPRT 原文件…"));
    timer.restart();
    verifySource(path, source, ctx);
    info.verifyNs = timer.nsecsElapsed();
    if (policy) {
        doc->stepTimings.preflightNs = policy->preflightNs;
        doc->stepTimings.pausedMs = policy->waitedMs;
        doc->stepTimings.reducedForPressure = policy->reduced();
    }
    ctx.check();
    return {std::move(doc), {}};
} catch (const Failure& e) {
    if (e.code == ImportError::Cancelled || (cancelled && cancelled()))
        return {{}, {}, true, ImportError::Cancelled};
    if (policy && policy->stopped()) return {{}, policy->error(), false, ImportError::ResourceLimit};
    return {{}, e.message, false, e.code};
} catch (const std::bad_alloc&) {
    return {{}, "SLDPRT 网格内存不足。", false, ImportError::ResourceLimit};
} catch (const Standard_Failure&) {
    return {{}, "SLDPRT 网格转换失败。", false, ImportError::ConversionFailed};
}
} // namespace rcv
