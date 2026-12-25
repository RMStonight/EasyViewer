#pragma once

#include <QString>
#include <functional>

namespace rcv {

// Byte counts from a single sample, not reservations. A zero total means
// that the machine could not supply sufficiently reliable statistics.
struct MemorySample {
    quint64 physical = 0;
    quint64 available = 0;
    quint64 footprint = 0;
    // Process high-water marks as of this sample. Zero if unavailable.
    quint64 footprintPeak = 0;
    quint64 rssPeak = 0;
    quint64 rss = 0; // Working set on Windows.
};

using MemoryReader = std::function<MemorySample()>;
MemorySample systemMemory();
quint64 memoryReserve(quint64 physical);
quint64 memoryRoom(const MemorySample&);
inline constexpr qint64 guardedStepBytes = 64ll << 20;
inline constexpr qint64 maxCachedStepSourceBytes = 1ll << 30;
enum class Pressure { Normal, Warning, Critical, Unknown };
Pressure systemPressure();
// Extra headroom for a guarded operation under macOS memory pressure.
inline constexpr quint64 warningHeadroom = 256ull << 20;
quint64 warningRoom(quint64 room);

// Cumulative host ticks and process CPU time sampled together. A zero
// processor count means no reliable sample was available.
struct ImportCpuSample {
    int logical = 0;
    quint32 busy = 0, idle = 0;
    quint64 processUs = 0;
};
ImportCpuSample systemImportCpu();
#ifdef Q_OS_MACOS
int performanceCpuCount(); // 0 on homogeneous or unrecognized machines
#endif
class ImportCpuWindow {
public:
    // Logical CPUs available to this process before reserving one for UI.
    // 'nowUs' is a monotonic timestamp. Early queries reuse the last result.
    bool due(qint64 nowUs) const;
    int observe(qint64 nowUs, const ImportCpuSample&);
    int capacity() const { return capacity_; }
    int logical() const { return previous_.logical; }
    int external() const { return valid_ ? external_ : -1; }
private:
    ImportCpuSample previous_;
    qint64 lastUs_ = -1;
    int capacity_ = 1;
    int external_ = 0;
    bool valid_ = false;
};
// Prime and sample on the same serial import thread. Neither call waits.
void primeImportCpu();
int importCpuCapacity();
int importThreadCeiling(const char* variable);
#ifdef Q_OS_WIN
// Anonymous per-dispatch stderr diagnostics. Enabled at process launch only.
bool tracingImportBudget();
void traceImportBudget(const char* stage, int tasks, int ceiling, int limit,
                       quint64 room, Pressure pressure, int active, int arenaPeak);
#endif

enum class StepOperation { Check, Mesh };
inline constexpr quint64 defaultMeshBytesPerFace = 128 * 1024;
quint64 stepBatchEstimate(StepOperation, int faces, quint64 meshBytesPerFace = defaultMeshBytesPerFace);
// A ceiling on participating threads, including the serial import worker.
// The caller must pass the serial budget gate before considering parallelism.
int stepThreadBudget(int faces, quint64 serialBytes, quint64 room, int cpus, int ceiling);

// Jobs and the returned limit both include tasks currently running. A zero
// limit blocks new work. Let active tasks finish before retrying admission.
int xtThreadBudget(int jobs, quint64 serialBytes, int activeWorkers = 0);
int xtThreadBudget(int jobs, quint64 serialBytes, int activeWorkers, const MemorySample&,
                   Pressure, int cpus, int ceiling);

// Empty means the request fits the current budget. Check again for each
// file and for the expanded display geometry before submitting it to AIS.
quint64 importEstimate(const QString& extension, qint64 fileBytes);
QString checkImportBudget(const MemorySample&, const QString& extension, qint64 fileBytes);
QString checkDisplayBudget(const MemorySample&, qint64 triangles, qint64 faces, qint64 occurrences,
                           Pressure pressure = Pressure::Normal);

} // namespace rcv
