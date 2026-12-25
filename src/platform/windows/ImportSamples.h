#pragma once

#include "core/ImportBudget.h"
#include <bit>
#include <limits>
#include <optional>

namespace rcv::win {
int usableProcessors();

// Diagnostics only. Never use a previous sample for admission.
Pressure lastPressure();

// Keep the counter arithmetic independent of the OS so overflow and low
// commit can be tested without constraining the machine running the tests.
inline bool fullGroup(unsigned groups, unsigned cpus, quint64 system, quint64 process, quint64 thread) {
    return groups == 1 && cpus && cpus == unsigned(std::popcount(system)) &&
           process == system && thread == system;
}

inline ImportCpuSample cpuSample(int logical, quint64 idle, quint64 kernel, quint64 user,
                                 quint64 processKernel, quint64 processUser) {
    constexpr auto max = std::numeric_limits<quint64>::max();
    if (logical < 1 || logical > 64 || idle > kernel || kernel > max - user ||
        processKernel > max - processUser) return {};
    // Windows counts 100 ns units. Scale to 10 ms ticks BEFORE narrowing.
    return {logical, quint32((kernel + user - idle) / 100000), quint32(idle / 100000),
            (processKernel + processUser) / 10};
}

inline std::optional<quint64> commitRoom(quint64 limit, quint64 total, quint64 pageSize) {
    if (!pageSize || total > limit ||
        limit - total > std::numeric_limits<quint64>::max() / pageSize) return {};
    return (limit - total) * pageSize;
}

class PressureWindow {
public:
    Pressure observe(const MemorySample& m, std::optional<bool> low, quint64 nowMs) {
        const bool valid = m.physical && m.available <= m.physical;
        const auto room = memoryRoom(m);
        if (low.value_or(false) || (valid && !room)) {
            recovery_ = 3;
            return Pressure::Critical;
        }
        if (!low || !valid) {
            recovery_ = 3;
            return Pressure::Unknown;
        }
        // Start reducing concurrency with one reserve left above the hard
        // stop. Worker, watchdog and UI queries must not fake rapid recovery.
        if (room <= memoryReserve(m.physical)) {
            recovery_ = 3;
            return Pressure::Warning;
        }
        if (recovery_ && (recovery_ == 3 || nowMs - lastMs_ >= 100)) {
            --recovery_;
            lastMs_ = nowMs;
        }
        return recovery_ ? Pressure::Warning : Pressure::Normal;
    }
private:
    int recovery_ = 0;
    quint64 lastMs_ = 0;
};
}
