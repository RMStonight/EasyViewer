#include "core/ImportBudget.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>

namespace rcv {
quint64 memoryReserve(quint64 physical) {
    constexpr quint64 MiB = 1024 * 1024;
    return std::clamp<quint64>(physical / 32, 256 * MiB, 1024 * MiB);
}

quint64 memoryRoom(const MemorySample& memory) {
    if (memory.available > memory.physical) return 0;
    const auto cap = memory.physical - memory.physical / 4;
    const auto reserve = memoryReserve(memory.physical);
    return std::min(memory.available - std::min(memory.available, reserve),
                    cap - std::min(memory.footprint, cap));
}

quint64 warningRoom(quint64 room) {
#ifdef Q_OS_MACOS
    return room - std::min(room, warningHeadroom);
#else
    Q_UNUSED(room);
    return 0;
#endif
}
namespace {
constexpr quint64 MiB = 1024 * 1024;
thread_local ImportCpuWindow cpuWindow;

qint64 nowUs() {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}

int workers(int tasks, int cpus, int ceiling) {
    if (cpus < 3 || ceiling < 2 || tasks < 2) return 1;
    return std::min({tasks, cpus - 1, ceiling});
}

// Saturate estimates rather than wrapping on extreme file or instance counts.
quint64 add(quint64 base, qint64 count, quint64 stride) {
    const auto limit = std::numeric_limits<quint64>::max();
    if (count < 0 || quint64(count) > (limit - base) / stride) return limit;
    return base + quint64(count) * stride;
}

QString check(const MemorySample& memory, quint64 estimate, const QString& operation) {
    if (!memory.physical)
        return QStringLiteral("无法获取系统内存信息，已暂停%1。请稍后重试。").arg(operation);

    // Leave room for other applications, and do not let a collection of
    // models occupy most of RAM even if the OS starts compressing or paging.
    const auto budget = memoryRoom(memory);
    if (estimate <= budget) return {};
    return QStringLiteral("可用内存不足，已跳过%1。预计需要 %2 MiB，当前预算 %3 MiB。请关闭一些模型或其他应用后重试。")
        .arg(operation).arg(estimate / MiB + (estimate % MiB != 0)).arg(budget / MiB);
}
}

#if !defined(Q_OS_MACOS) && !defined(Q_OS_WIN)
ImportCpuSample systemImportCpu() { return {}; }
#endif

bool ImportCpuWindow::due(qint64 now) const {
    return lastUs_ < 0 || now < lastUs_ || now - lastUs_ >= 80000;
}

int ImportCpuWindow::observe(qint64 now, const ImportCpuSample& current) {
    if (!due(now)) return capacity_;
    const auto prior = previous_;
    const auto start = lastUs_;
    previous_ = current;
    lastUs_ = now;
    // Host counters are unsigned and wrap independently.
    const quint32 busy = current.busy - prior.busy;
    const quint32 idle = current.idle - prior.idle;
    const quint64 total = quint64(busy) + idle;
    if (start < 0 || now <= start || current.logical <= 0 || current.logical != prior.logical ||
        !total || current.processUs < prior.processUs) {
        valid_ = false;
        capacity_ = 1;
        return capacity_;
    }
    const double occupied = double(current.logical) * busy / total;
    // Include all of this process's workers. Counting them as competition
    // makes a busy import repeatedly jump from full parallelism to serial.
    const double own = double(current.processUs - prior.processUs) / double(now - start);
    external_ = int(std::round(std::max(0., occupied - own)));
    const int target = std::max(1, current.logical - external_);
    // Back off immediately on contention. Recover by at most one core per
    // fresh sample so repeated short batches cannot drive a rapid rebound.
    capacity_ = valid_ && target > capacity_ ? capacity_ + 1 : target;
    valid_ = true;
    return capacity_;
}

void primeImportCpu() {
    cpuWindow = {};
    cpuWindow.observe(nowUs(), systemImportCpu());
}

int importCpuCapacity() {
    const auto now = nowUs();
    if (cpuWindow.due(now)) cpuWindow.observe(now, systemImportCpu());
    return cpuWindow.capacity();
}

#ifdef Q_OS_WIN
bool tracingImportBudget() {
    static const bool enabled = qgetenv("EASYVIEWER_BUDGET_TRACE") == "1";
    return enabled;
}

void traceImportBudget(const char* stage, int tasks, int ceiling, int limit,
                       quint64 room, Pressure pressure, int active, int arenaPeak) {
    const auto reason = limit == 0 ? "stop" :
        pressure == Pressure::Unknown ? "no-pressure-sample" :
        pressure != Pressure::Normal ? "pressure" :
        cpuWindow.external() < 0 ? "sample" :
        cpuWindow.capacity() < 3 ? "cpu" :
        ceiling == 1 ? "serial" :
        limit < std::min({tasks, ceiling, cpuWindow.capacity()-1}) ? "memory-or-ramp" : "budget";
    std::fprintf(stderr, "budget stage=%s tasks=%d active=%d logical=%d valid=%d external=%d "
                         "capacity=%d ceiling=%d limit=%d room=%llu pressure=%d reason=%s arenaPeak=%d\n",
                 stage, tasks, active, cpuWindow.logical(), int(cpuWindow.external() >= 0),
                 cpuWindow.external(), cpuWindow.capacity(), ceiling, limit, room, int(pressure), reason, arenaPeak);
}
#endif

int importThreadCeiling(const char* variable) {
    const auto value = qgetenv(variable);
    if (value.isEmpty()) return std::numeric_limits<int>::max();
    bool ok = false;
    const int limit = value.toInt(&ok);
    return ok && limit > 0 ? limit : 1;
}

quint64 stepBatchEstimate(StepOperation operation, int faces, quint64 meshBytesPerFace) {
    const auto stride = operation == StepOperation::Check
        ? 8192 : std::max(meshBytesPerFace, defaultMeshBytesPerFace);
    return add(64 * MiB, faces, stride);
}

int stepThreadBudget(int faces, quint64 serialBytes, quint64 room, int cpus, int ceiling) {
    // At least 32 faces per participant. Keep one extra scratch allocation
    // in reserve, in addition to the serial batch's topology or mesh budget.
    if (room <= serialBytes) return 1;
    const auto space = room - serialBytes;
    const auto perThread = std::max(128 * MiB, serialBytes / 8);
    const auto limit = workers(faces / 32, cpus, ceiling);
    return std::max(1, int(std::min<quint64>(limit, space / perThread)));
}

int xtThreadBudget(int jobs, quint64 serialBytes, int activeWorkers, const MemorySample& memory,
                   Pressure pressure, int cpus, int ceiling) {
    if (jobs <= 0 || pressure == Pressure::Critical) return 0;
    if (!memory.physical || memory.available > memory.physical) return 1;
    auto room = memoryRoom(memory);
#ifdef Q_OS_MACOS
    if (pressure == Pressure::Warning) room = warningRoom(room);
#endif
    if (!room || serialBytes > room) return 0;
    if (!serialBytes || pressure != Pressure::Normal) return 1;
    // Charge a full heavy job per slot, including unsettled allocations of
    // running tasks. Recompute after each wave as finished parts stay live.
    const auto perWorker = std::max(64 * MiB, serialBytes);
    int limit = workers(jobs, cpus, ceiling);
    limit = std::max(1, int(std::min<quint64>(limit, room / perWorker)));
    // Allow immediate initial dispatch and smooth subsequent increases.
    if (activeWorkers > 0 && activeWorkers < limit) limit = activeWorkers + 1;
    return limit;
}

int xtThreadBudget(int jobs, quint64 serialBytes, int activeWorkers) {
    if (jobs <= 0) return 0;
    const auto m = systemMemory();
    const auto pressure = systemPressure();
    const auto ceiling = importThreadCeiling("EASYVIEWER_XT_THREADS");
    const int limit = xtThreadBudget(jobs, serialBytes, activeWorkers, m, pressure,
                                     importCpuCapacity(), ceiling);
#ifdef Q_OS_WIN
    if (tracingImportBudget())
        traceImportBudget("xt", jobs, ceiling, limit, memoryRoom(m), pressure, activeWorkers, -1);
#endif
    return limit;
}

quint64 importEstimate(const QString& extension, qint64 bytes) {
    // STEP/IGES require both native topology and display geometry. Mesh
    // sources still expand into doubles, selection data and GPU buffers.
    const auto suffix = extension.toLower();
    const auto factor = suffix == "stl" ? 7 : suffix == "glb" ? 10 : suffix == "x_t" ? 24 : 16;
    auto estimate = add(96 * MiB, bytes, factor);
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    // The X_T decoder holds one text buffer, at most 32M doubles and
    // 2M nodes. Budget 768 MiB for tables, including hash growth. Later
    // geometry jobs recheck memory after releasing the text buffer.
    if (suffix == "x_t") estimate = std::min(estimate, add((96 + 768) * MiB, bytes, 1));
#endif
    return estimate;
}

QString checkImportBudget(const MemorySample& memory, const QString& extension, qint64 bytes) {
    return check(memory, importEstimate(extension, bytes), QStringLiteral("读取"));
}

QString checkDisplayBudget(const MemorySample& memory, qint64 triangles, qint64 faces, qint64 occurrences,
                           Pressure pressure) {
    if (pressure != Pressure::Normal && (pressure != Pressure::Warning || !warningRoom(memoryRoom(memory))))
        return QStringLiteral("显示前内存压力过高或无法评估，已停止本次打开。");
    // The parser's allocation is already reflected in this second sample.
    auto cost = add(64 * MiB + (pressure == Pressure::Warning ? warningHeadroom : 0), triangles, 112);
    cost = add(cost, faces, 1024);
    cost = add(cost, occurrences, 16384);
    return check(memory, cost, QStringLiteral("显示"));
}
}
