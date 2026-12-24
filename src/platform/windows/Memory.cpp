#include "core/ImportBudget.h"

#include <algorithm>
#include <windows.h>
#include <psapi.h>

namespace rcv {
Pressure systemPressure() { return Pressure::Unknown; }
MemorySample systemMemory() {
    MEMORYSTATUSEX machine{};
    machine.dwLength = sizeof(machine);
    PROCESS_MEMORY_COUNTERS_EX process{};
    process.cb = sizeof(process);
    if (!GlobalMemoryStatusEx(&machine) ||
        !GetProcessMemoryInfo(GetCurrentProcess(),
                              reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&process), process.cb))
        return {};

    // Available commit can be lower than free RAM, e.g. with a limited page
    // file. Private commit still counts towards our cap after pages are evicted.
    const auto available = (std::min)(machine.ullAvailPhys, machine.ullAvailPageFile);
    return {machine.ullTotalPhys, available, process.PrivateUsage};
}
} // namespace rcv
