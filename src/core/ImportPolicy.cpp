#include "core/ImportPolicy.h"
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QElapsedTimer>
#include <QScopeGuard>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#ifdef Q_OS_MACOS
#include <malloc/malloc.h>
#endif

namespace rcv {
using namespace std::chrono_literals;
static constexpr quint64 MiB = 1ull << 20;

// Guarded source read only. Transfer, meshing and display have separate
// incremental checks once their actual work sizes are known.
quint64 StepProfile::forecast(qint64 bytes) const {
    if (bytes < guardedStepBytes || bytes > maxCachedStepSourceBytes || !records || !faces ||
        records > quint64(bytes) || faces > quint64(bytes) || splines > quint64(bytes))
        return 0;
#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
    if (bytes > qint64(320 * MiB) || records > 3200000 || faces > 80000 || splines > 60000) return 0;
#endif
    return 256 * MiB + std::max(quint64(bytes) * 7,
        records * 640 + faces * 4096 + splines * 4096);
}

int ImportPolicy::batchTarget() const {
    const auto free = room();
    // Keep most available memory for accumulated triangulations and display.
    return int(std::clamp<quint64>(free / 12 / bytesPerFace_, 1, warning_ ? 256 : 850));
}

quint64 ImportPolicy::meshEstimate(int faces) const {
    // A single connected shell may exceed the soft target.
    return stepBatchEstimate(StepOperation::Mesh, faces, bytesPerFace_);
}

ImportPolicy::Reading ImportPolicy::sample() {
    // Serialize the two readers so a delayed watchdog sample cannot replace
    // a more recent checkpoint. Never keep this lock while processing CAD.
    const std::lock_guard lock(sampling_);
    const auto m = memory_();
    const auto level = pressure_();
    // Even if other apps free memory later, a new batch must fit under
    // the same per-request high-water mark enforced by the sampler.
    auto available = memoryRoom(m);
    if (bound_) available = std::min(available, bound_ - std::min(bound_, m.footprint));
    warning_ = level == Pressure::Warning;
    if (warning_) throttle_ = true;
    // macOS warnings can span the entire import. Charge the extra cushion
    // once, even on repeated samples, and let each gate check its own cost.
#ifdef Q_OS_MACOS
    room_ = warning_ ? warningRoom(available) : available;
    if (warning_ && room_) reduced_ = true;
    return {m.physical - m.physical / 4, available, level, false};
#else
    // A paused conversion retains the entire source graph. When there is
    // ample *additional* room, constrain this phase to 384 MiB of growth
    // from the first warning, as well as the original request ceiling.
    if (!warning_ || !transferring_) warningCap_ = 0;
    else if (!warningCap_ && bound_) warningCap_ = std::min(bound_, m.footprint + 384 * MiB);
    if (warningCap_ && m.footprint >= warningCap_) available = 0;
    const bool canFinish = warningCap_ > m.footprint && available >= 2048 * MiB &&
                           warningCap_ - m.footprint >= 64 * MiB;
    if (!canFinish) finishing_ = false;
    room_ = available;
    return {m.physical - m.physical / 4, available, level, canFinish};
#endif
}

void ImportPolicy::setTransferring(bool active) {
    const std::lock_guard lock(sampling_);
    transferring_ = active;
    warningCap_ = 0;
    finishing_ = false;
}

int ImportPolicy::threadLimit(StepOperation operation, int faces, int cpus, int ceiling) {
    if (faces < 64 || stopRequested() || warning_) return 1;
    // After a pause ramp back up over eligible calls, never by interrupting
    // or resizing an in-flight kernel operation.
    if (throttle_.exchange(false)) recoveryLimit_ = 1;
    if (recoveryLimit_) {
        ceiling = std::min(ceiling, recoveryLimit_);
        if (cpus > 1 && recoveryLimit_ < cpus - 1) ++recoveryLimit_;
        else recoveryLimit_ = 0;
    }
    return stepThreadBudget(faces, stepBatchEstimate(operation, faces, bytesPerFace_),
                            room(), cpus, ceiling);
}

void ImportPolicy::observeBatch(int faces, quint64 triangles, quint64 extra) {
    if (faces < 64) return;
    // A batch's retained memory is a lower bound. Raise the estimate for dense
    // surfaces, never reinterpret freed pages as negative allocation.
    auto density = triangles / quint64(faces);
    const auto cost = std::max(extra / quint64(faces), std::min<quint64>(density, 65536) * 128);
    bytesPerFace_ = std::max(bytesPerFace_, cost);
}

ImportPolicy::ImportPolicy(MemoryReader m, std::function<Pressure()> pressure, Stop stop, Report report)
    : memory_(std::move(m)), pressure_(std::move(pressure)), cancel_(std::move(stop)),
      report_(std::move(report)) {}
ImportPolicy::~ImportPolicy() = default;

QString ImportPolicy::error() const {
    if (!detail_.isEmpty() && !stopped()) return detail_;
    auto message = QStringLiteral("%1时内存余量不足、压力持续或无法安全评估，已停止本次打开。").arg(stage_);
    if (requested_ && requested_ > room())
        message += QStringLiteral("此阶段预计新增 %1 MiB，当前预算 %2 MiB。")
            .arg(requested_/MiB + (requested_%MiB != 0)).arg(room()/MiB);
    if (waitedMs)
        message += QStringLiteral("累计等待内存恢复 %1 秒。").arg(waitedMs / 1000., 0, 'f', 1);
    return message + QStringLiteral("请释放内存后重试。");
}

bool ImportPolicy::pauseIfNeeded() {
    return !stopped() && (!warning_ || finishing_ || (reduced_ && room()) || checkpoint(stage_,0));
}

bool ImportPolicy::checkpoint(QString stage, quint64 extra) {
    const auto resume=qScopeGuard([this]{paused_=false;});
    stage_ = std::move(stage);
    requested_ = extra;
    int stable = 0, safeSamples = 0;
    bool paused = false;
    QElapsedTimer timer;
    timer.start();
    while (!failed_ && !cancel_()) {
        const auto [cap, available, level, canFinish] = sample();
        if (!available || level == Pressure::Critical || level == Pressure::Unknown || extra > cap) break;
        if (canFinish && extra <= 32 * MiB) {
            if (finishing_ || ++safeSamples >= 5) {
                if (paused) waitedMs += timer.elapsed();
                finishing_ = true;
                wasLimited_ = true;
                report_(QStringLiteral("内存压力较高，正在限额完成当前转换并释放读取器…"));
                return true;
            }
        } else safeSamples = 0;
        const auto usable = level == Pressure::Warning ? warningRoom(available) : available;
        if (usable && usable >= extra) {
            if (!paused || ++stable >= 4) {
                if (paused) {
                    waitedMs += timer.elapsed();
                    report_(QStringLiteral("正在恢复%1…").arg(stage_));
                }
                return true;
            }
        } else stable = 0;
        // While actually paused we can use the remaining cumulative wait
        // budget. Critical pressure and process limits still stop immediately.
        paused_=true;
        throttle_=true;
        if (!paused) {
            report_(QStringLiteral("系统内存紧张，正在等待恢复…"));
#ifdef Q_OS_MACOS
            // Release allocator slack from the last reader or mesh batch.
            // No live topology is touched.
            if (bound_) malloc_zone_pressure_relief(nullptr, 0);
#endif
        }
        paused = true;
        if (waitedMs + timer.elapsed() >= 30000 ||
            (room()<extra && timer.elapsed()>=10000)) break;
        std::this_thread::sleep_for(250ms);
    }
    if (paused) waitedMs += timer.elapsed();
    if (!cancel_()) failed_ = true;
    return false;
}

bool ImportPolicy::admitSource(const QString& path, bool forceProfile) {
    if (!watch_.joinable() || stopped() || cancel_()) return false;
    QElapsedTimer timer;
    timer.start();
    const auto elapsed = qScopeGuard([&]{preflightNs += timer.nsecsElapsed();});
    const QFileInfo before(path);
    const auto bytes = before.size();
    sourceEstimate = importEstimate(before.suffix(), bytes);
    if (before.suffix().compare("x_t", Qt::CaseInsensitive) == 0)
        return checkpoint("读取 X_T", sourceEstimate);
    if (forceProfile || sourceEstimate > room()) {
        if (bytes > maxCachedStepSourceBytes
#ifdef Q_OS_WIN
            // Keep the Windows RAM floor. The streaming scan does not
            // allocate the full input, unlike topology recovery (320 MiB).
            || memory_().physical < 16 * 1024 * MiB
#elif !defined(Q_OS_MACOS)
            || bytes > qint64(320 * MiB) || memory_().physical < 16 * 1024 * MiB
#endif
        ) {
            detail_ = checkImportBudget(memory_(), before.suffix(), bytes);
            return false;
        }
        detail_ = QStringLiteral("未能安全评估 STEP 结构，请检查源文件是否完整或在读取时发生变化。");
        report_("正在评估大型 STEP 的内存需求…");
        const auto modified = before.lastModified();
        QFile input(path);
        if (!input.open(QIODevice::ReadOnly)) return false;
        StepProfile p;
        QByteArray word;
        bool quoted = false, comment = false;
        char prev = 0;
        int depth = 0, length = 0;
        QByteArray chunk(256 * 1024, Qt::Uninitialized);
        qint64 scanned = 0;
        while (!input.atEnd()) {
            if (stopRequested()) return false;
            if ((scanned % (8 * MiB)) == 0 && !checkpoint("扫描 STEP", 64 * MiB)) return false;
            auto count = input.read(chunk.data(), chunk.size());
            if (count <= 0 || (scanned += count) > bytes) return false;
            for (int i = 0; i < count; ++i) {
                const char c = chunk.at(i);
                if (++length > 8 * 1024 * 1024) return false;
                if (comment) {
                    if (prev == '*' && c == '/') comment = false;
                } else if (c == 39) quoted = !quoted;
                else if (!quoted) {
                    if (prev == '/' && c == '*') comment = true;
                    else if (c == ';') { ++p.records; length = 0; }
                    else if (c == '(') {
                        if (++depth > 256) return false;
                        p.faces += word == "ADVANCED_FACE" || word == "FACE_SURFACE";
                        p.splines += word.startsWith("B_SPLINE_SURFACE");
                    } else if (c == ')' && --depth < 0) return false;
                    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_') {
                        if (word.size() < 64) word.append(c >= 'a' ? char(c - 'a' + 'A') : c);
                    } else if (c > ' ') word.resize(0);
                }
                prev = c;
            }
        }
        QFileInfo after(path);
        sourceEstimate = p.forecast(bytes);
        if (!sourceEstimate || quoted || comment || depth || scanned != bytes || after.size() != bytes ||
            after.lastModified() != modified) return false;
        detail_.clear();
        report_("正在以低内存方式读取 STEP…");
    }
    return checkpoint("读取 STEP", sourceEstimate);
}

bool ImportPolicy::begin() {
    if (watch_.joinable()) return false;
    QElapsedTimer timer;
    timer.start();
    if (!checkpoint("评估模型", 64 * MiB)) return false;
    const auto m = memory_();
    const auto available = memoryRoom(m);
    if (available < 64 * MiB) {
        failed_ = true;
        return false;
    }
    bound_ = m.footprint + available;
    if (!checkpoint("核对模型", 64 * MiB)) return false;
    preflightNs = timer.nsecsElapsed();
    // Only sample independent system counters here. OCCT callbacks read the latch.
    watch_ = std::jthread([this](std::stop_token token) {
        int warnings = 0, outsideTransfer = 0;
        std::condition_variable_any delay;
        while (!token.stop_requested() && !failed_) {
            const auto reading = sample();
            const bool activeWarning = reading.level == Pressure::Warning && !paused_
                && !warningRoom(reading.room);
            warnings = activeWarning ? warnings + 1 : 0;
            // Do not count time spent safely finishing the transfer against
            // the next phase's shorter deadline while it reaches its gate.
            outsideTransfer = activeWarning && !reading.canFinish ? outsideTransfer + 1 : 0;
            if (!reading.room || reading.level == Pressure::Critical ||
                reading.level == Pressure::Unknown || warnings > 200 || outsideTransfer > 50) {
                failed_ = true;
                break;
            }
            // Release the sampler immediately on completion, including cache hits.
            std::unique_lock lock(sampling_);
            delay.wait_for(lock, token, 200ms, [] { return false; });
        }
    });
    return true;
}
}
