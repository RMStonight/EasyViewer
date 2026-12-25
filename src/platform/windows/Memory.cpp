#include "platform/windows/ImportSamples.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <windows.h>
#include <psapi.h>

namespace rcv {
namespace {
std::atomic<Pressure> latest{Pressure::Unknown};

quint64 ticks(FILETIME time) {
    return (quint64(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

bool unrestricted(HANDLE process, unsigned groups, unsigned cpus) {
    DWORD_PTR processMask{}, systemMask{};
    GROUP_AFFINITY thread{};
    ULONG count = 0;
    BOOL inJob = FALSE;
    if (!GetProcessAffinityMask(process, &processMask, &systemMask) ||
        !GetThreadGroupAffinity(GetCurrentThread(), &thread) || thread.Group != 0 ||
        !win::fullGroup(groups, cpus, systemMask, processMask, thread.Mask) ||
        !GetProcessDefaultCpuSets(process, nullptr, 0, &count) || count ||
        !GetThreadSelectedCpuSets(GetCurrentThread(), nullptr, 0, &count) || count ||
        !IsProcessInJob(process, nullptr, &inJob)) return false;
    if (!inJob) return true;
    JOBOBJECT_CPU_RATE_CONTROL_INFORMATION rate{};
    return QueryInformationJobObject(nullptr, JobObjectCpuRateControlInformation, &rate,
                                     sizeof(rate), nullptr) &&
           !(rate.ControlFlags & JOB_OBJECT_CPU_RATE_CONTROL_ENABLE);
}

struct LowMemory {
    HANDLE handle = CreateMemoryResourceNotification(LowMemoryResourceNotification);
    ~LowMemory() { if (handle) CloseHandle(handle); }
    std::optional<bool> query() const {
        BOOL low = FALSE;
        if (!handle || !QueryMemoryResourceNotification(handle, &low)) return {};
        return low != FALSE;
    }
};
}

int win::usableProcessors() {
    // GetSystemTimes covers just the calling group. Never extrapolate its
    // busy ratio to other groups or to an affinity-restricted process.
    const auto groups = GetActiveProcessorGroupCount();
    if (groups != 1) return 0;
    const auto logical = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return unrestricted(GetCurrentProcess(), groups, logical) ? int(logical) : 0;
}

ImportCpuSample systemImportCpu() {
    const int logical = win::usableProcessors();
    FILETIME idle{}, kernel{}, user{}, created{}, exited{}, ownKernel{}, ownUser{};
    if (!logical || !GetSystemTimes(&idle, &kernel, &user) ||
        !GetProcessTimes(GetCurrentProcess(), &created, &exited, &ownKernel, &ownUser)) return {};
    return win::cpuSample(logical, ticks(idle), ticks(kernel), ticks(user),
                          ticks(ownKernel), ticks(ownUser));
}

Pressure systemPressure() {
    static LowMemory notification;
    static std::mutex mutex;
    static win::PressureWindow window;
    const std::lock_guard lock(mutex);
    const auto level = window.observe(systemMemory(), notification.query(), GetTickCount64());
    latest.store(level, std::memory_order_relaxed);
    return level;
}

Pressure win::lastPressure() { return latest.load(std::memory_order_relaxed); }

MemorySample systemMemory() {
    MEMORYSTATUSEX machine{};
    machine.dwLength = sizeof(machine);
    PROCESS_MEMORY_COUNTERS_EX process{};
    process.cb = sizeof(process);
    PERFORMANCE_INFORMATION perf{};
    if (!GlobalMemoryStatusEx(&machine) || !GetPerformanceInfo(&perf, sizeof(perf)) ||
        !GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), process.cb))
        return {};

    // Available commit can be lower than free RAM, e.g. with a limited page
    // file. Private commit still counts towards our cap after pages are evicted.
    const auto room = win::commitRoom(perf.CommitLimit, perf.CommitTotal, perf.PageSize);
    if (!room) return {};
    const auto available = std::min({machine.ullAvailPhys, machine.ullAvailPageFile, *room});
    return {machine.ullTotalPhys, available, process.PrivateUsage, process.PeakPagefileUsage,
            process.PeakWorkingSetSize, process.WorkingSetSize};
}
} // namespace rcv
