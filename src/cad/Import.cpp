#include "cad/Import.h"
#include "cad/StepCache.h"
#include "cad/StepPreview.h"
#include "core/ImportPolicy.h"
#include "core/LocalPath.h"
#include "cad/GlbImport.h"
#include "cad/OtherImport.h"
#ifdef RCV_ENABLE_SLDPRT
#include "cad/SldprtImport.h"
#endif
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSysInfo>
#include <Standard_Version.hxx>
#ifdef Q_OS_MACOS
#include <malloc/malloc.h>
#endif

namespace rcv {
ImportResult importModel(const QString& path, quint64 generation,
                         const std::function<bool()>& cancelled,
                         const std::function<void(QString)>& progress) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    if (suffix == "step" || suffix == "stp") return importStep(path,generation,cancelled,progress);
    if (suffix == "iges" || suffix == "igs") return importIges(path,generation,cancelled,progress);
    if (suffix == "glb") return importGlb(path,generation,cancelled,progress);
    if (suffix == "stl") return {{}, "请先选择 STL 的长度单位。", false, ImportError::UnitUnknown};
    if (suffix == "x_t") return importXt(path,generation,XtDefaultMmPerUnit,cancelled,progress);
#ifdef RCV_ENABLE_SLDPRT
    if (suffix == "sldprt") return importSldprt(path, generation, cancelled, progress);
    return {{}, "暂不支持此格式。请提供 STEP、X_T、IGES、STL、自包含 GLB 或带三维网格的 SLDPRT。", false,
            ImportError::UnsupportedFormat};
#else
    return {{}, "暂不支持此格式。请提供 STEP、X_T、IGES、STL 或自包含 GLB。", false,
            ImportError::UnsupportedFormat};
#endif
}

namespace {
// Bump the schema for changes to topology, permissions, mesh settings or the
// serialized layout. A policy mismatch must never elevate a partial model.
QByteArray cacheKey(const QByteArray& digest, bool guarded, const QString& xtUnit) {
    if (digest.isEmpty()) return {};
    // Keep the original STEP key byte-for-byte compatible with 0.1.13.
    const auto runtime = QByteArray(OCC_VERSION_STRING_EXT "/" QT_VERSION_STR "/")
        + QSysInfo::buildAbi().toUtf8();
    auto profile = xtUnit.isEmpty()
        ? "easyviewer-step-v3/" + runtime + (guarded ? "/guarded/" : "/standard/")
            + qgetenv("EASYVIEWER_STEP_RECOVERY")
        : "easyviewer-xt-v1/" + runtime + "/" + xtUnit.toLatin1();
    return QCryptographicHash::hash(digest + profile, QCryptographicHash::Sha256);
}

QByteArray fingerprint(const QString& path, const std::function<bool()>& stop) {
    QFile input(path);
    if (!input.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    QByteArray chunk(1024 * 1024, Qt::Uninitialized);
    while (!input.atEnd()) {
        if (stop && stop()) return {};
        const auto n = input.read(chunk.data(), chunk.size());
        if (n <= 0) return {};
        hash.addData(QByteArrayView(chunk.constData(), n));
    }
    return input.error() == QFile::NoError ? hash.result() : QByteArray{};
}
}

ImportResult SessionImporter::operator()(const QString& path, quint64 generation,
                                         const std::function<bool()>& cancelled,
                                         const std::function<void(QString)>& progress) {
    return read(path, generation, cancelled, progress, nullptr);
}

ImportResult SessionImporter::read(const QString& path, quint64 generation,
                                   const std::function<bool()>& cancelled,
                                   const std::function<void(QString)>& progress, ImportPolicy* policy,
                                   double xtMmPerUnit, const StepPreviewSink* preview) {
    const QFileInfo info(path);
    const auto suffix = info.suffix().toLower();
#ifdef RCV_ENABLE_SLDPRT
    // A saved display list is not a STEP or X_T cache entry.
    if (suffix == "sldprt") return importSldprt(path, generation, cancelled, progress, policy);
#endif
    const bool isXt = suffix == "x_t";
    if (!isXt && suffix != "step" && suffix != "stp")
        return importModel(path, generation, cancelled, progress);

    const QString format = isXt ? QStringLiteral("X_T") : QStringLiteral("STEP");
    const QString xtUnit = isXt ? xtSourceUnit(xtMmPerUnit) : QString{};
    const auto stopped = [&] { return (cancelled && cancelled()) || (policy && policy->stopped()); };
    const auto fromSource = [&](const StepPreviewSink* sink) -> ImportResult {
        if (policy && !policy->admitSource(path)) {
            if (cancelled && cancelled()) return {{}, {}, true, ImportError::Cancelled};
            return {{}, policy->error(), false, ImportError::ResourceLimit};
        }
        if (!isXt) return importStep(path, generation, cancelled, progress, policy, sink);
        return importXt(path, generation, xtMmPerUnit, stopped, progress);
    };
    if (!isLocalPath(path) || !info.isFile() || info.size() < minimumBytes_ || (isXt && xtUnit.isEmpty()))
        return fromSource(preview);
    if (!StepCache::acceptsSource(isXt, info.size())) {
        cached_.reset();
        // The X_T reader rejects oversized input before allocating a buffer.
        if (isXt) return importXt(path, generation, xtMmPerUnit, stopped, progress);
        return fromSource(preview);
    }
    const auto ticket = disk_ ? disk_->begin() : StepCache::Ticket{};
    const auto abort = [&]() -> ImportResult {
        if (policy && policy->stopped()) return {{}, policy->error(), false, ImportError::ResourceLimit};
        return {{}, {}, true, ImportError::Cancelled};
    };
    const auto changed = [&]() -> ImportResult {
        return {{}, QStringLiteral("加载期间 %1 文件已变化，请重新打开。").arg(format), false, ImportError::InvalidInput};
    };
    QElapsedTimer timer;
    const auto stamp = info.lastModified();
    const auto stable = [&] {
        const QFileInfo now(path);
        return info.size() == now.size() && stamp == now.lastModified();
    };
    qint64 fingerprintNs = 0;
    const auto hashSource = [&] {
        timer.start();
        auto hash = fingerprint(path, stopped);
        fingerprintNs += timer.nsecsElapsed();
        return hash;
    };
    if (progress) progress(QStringLiteral("正在核对 %1 文件内容…").arg(format));
    const auto digest = hashSource();
    if (stopped()) return abort();
    if (!stable()) return changed();
    const auto key = cacheKey(digest, policy != nullptr, xtUnit);
    if (auto previous = cached_.lock(); previous && !key.isEmpty() && key == key_
        && cacheSession_ == ticket.session) {
        // Do not access or modify OCCT topology here. Only copy the immutable
        // snapshot handles and give the replacement a fresh selection identity.
        auto next = std::make_shared<Document>(*previous);
        next->generation = generation;
        next->fileName = info.fileName();
        next->stepTimings = {};
        next->stepTimings.reused = true;
        next->stepTimings.fingerprintNs = fingerprintNs;
        if (policy) {
            next->stepTimings.preflightNs = policy->preflightNs;
            next->stepTimings.pausedMs = policy->waitedMs;
            next->stepTimings.reducedForPressure = policy->reduced();
        }
        next->stepTimings.recovered = previous->stepTimings.recovered;
        next->stepTimings.omitted = previous->stepTimings.omitted;
        if (progress) progress("内容未改变，正在复用本次会话的几何…");
        if (stopped()) return abort();
        if (!stable()) return changed();
        cached_ = next;
        return {std::move(next), {}};
    }
    cached_.reset();
    std::shared_ptr<Document> next;
    StepPreviewPtr lastMesh;
    StepPreviewSink relay;
    const auto* sink = preview;
    if (ticket.active && !key.isEmpty() && !isXt && preview && preview->publish) {
        relay.upstream = preview;
        relay.publish = [&](StepPreviewPtr frame) {
            if (frame->stage == StepPreview::Stage::Mesh && frame->finalized) lastMesh = frame;
            if (!stopped() && stable()) preview->publish(std::move(frame));
        };
        sink = &relay;
    }
    qint64 cacheReadNs = 0;
    auto fallback = CacheFallback::None;
    if (ticket.active && !key.isEmpty()) {
        if (progress) progress(QStringLiteral("正在检查本地 %1 缓存…").arg(format));
        timer.start();
        next = disk_->load(ticket, key, stopped, policy, isXt, generation, sink, fallback);
        cacheReadNs = timer.nsecsElapsed();
        if (next && (next->sourceFormat != format || (isXt && next->sourceUnit != xtUnit))) {
            next.reset();
            fallback = CacheFallback::Unreadable;
        }
        if (stopped()) return abort();
    }
    if (next) {
        next->generation = generation;
        next->fileName = info.fileName();
        if (progress) progress(QStringLiteral("已读取本地 %1 缓存，正在核对源文件…").arg(format));
    } else {
        auto result = fromSource(sink);
        if (!result.document) return result;
        // Only ref-counted handles are copied. Complete all cache work before
        // publishing the immutable snapshot to the main thread.
        next = std::make_shared<Document>(*result.document);
    }
    auto& stats = next->stepTimings;
    stats.cacheFallback = fallback;
    stats.cacheReadNs = cacheReadNs;
    if (!key.isEmpty() && next->displayTriangleCount <= 8'000'000) {
        const auto confirmed = hashSource();
        if (stopped()) return abort();
        if (confirmed != digest || !stable()) return changed();
        if (!stats.diskHit && fallback != CacheFallback::Budget && ticket.active && disk_->enabled()) {
            if (progress) progress(QStringLiteral("正在保存本地 %1 缓存…").arg(format));
            timer.start();
            stats.cacheBytes = disk_->save(ticket, key, *next, stopped, policy, lastMesh.get());
            stats.cacheWriteNs = timer.nsecsElapsed();
        }
        if (stopped()) return abort();
        if (!stable()) return changed();
        key_ = key;
        cacheSession_ = ticket.session;
        cached_ = next;
    }
    if (stopped()) return abort();
    stats.fingerprintNs = fingerprintNs;
    if (policy) {
#ifdef Q_OS_MACOS
        // Drop serializer tables and preview scratch pages before the GUI
        // budgets for an additional presentation of the model.
        lastMesh.reset();
        if (info.size() >= guardedStepBytes || policy->reduced()) malloc_zone_pressure_relief(nullptr, 0);
#endif
        stats.preflightNs = policy->preflightNs;
        stats.pausedMs = policy->waitedMs;
        stats.sourceEstimate = policy->sourceEstimate;
        stats.reducedForPressure = policy->reduced();
    }
    return {std::move(next), {}};
}
}
