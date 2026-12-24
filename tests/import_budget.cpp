#include "core/ImportBudget.h"

#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace rcv;
constexpr quint64 MiB = 1024 * 1024;
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
}

int main() try {
    const MemorySample free{16*1024*MiB, 4096*MiB, 1024*MiB};
    const MemorySample loaded{free.physical, 800*MiB, free.footprint};
    require(checkImportBudget(free, "STP", 150*MiB).isEmpty(), "normal STEP");
    require(!checkImportBudget(loaded, "iges", 20*MiB).isEmpty(), "low memory IGES");
    require(checkImportBudget(loaded, "STL", 20*MiB).isEmpty(), "smaller mesh estimate");
    require(!checkImportBudget(loaded, "glb", 20*MiB).isEmpty(), "GLB reserve");
    require(!checkImportBudget({free.physical, free.available, free.physical}, "stp", 12).isEmpty(),
            "high process footprint");
    require(!checkImportBudget({}, "stp", 12).isEmpty(), "unknown memory");
    require(!checkImportBudget({free.physical, 0, free.footprint}, "stp", 1).isEmpty(),
            "no available RAM or commit");
    require(!checkDisplayBudget({}, 1, 1, 1).isEmpty(), "lost memory sample before display");
    require(!checkImportBudget(free, "step", std::numeric_limits<qint64>::max()).isEmpty(), "huge input");
    require(checkDisplayBudget(free, 4000000, 70000, 600).isEmpty(), "normal display");
    require(!checkDisplayBudget(loaded, 4000000, 70000, 600).isEmpty(), "expanded assembly");
    require(!checkDisplayBudget(free, 5, std::numeric_limits<qint64>::max(), 1).isEmpty(), "huge expansion");
    constexpr auto maxBytes = std::numeric_limits<quint64>::max();
    require(stepBatchEstimate(StepOperation::Mesh, 128, maxBytes) == maxBytes, "saturated estimate");
    require(stepBatchEstimate(StepOperation::Check, -1) == maxBytes, "invalid batch");
    require(stepBatchEstimate(StepOperation::Check, 128) == 65*MiB, "topology budget");
    const auto base = stepBatchEstimate(StepOperation::Mesh, 256);
    require(base == 96*MiB, "mesh budget");
    require(stepThreadBudget(256, maxBytes, 100*MiB, 8, 4) == 1, "no wraparound");
    require(stepThreadBudget(256, base, base + 256*MiB - 1, 8, 4) == 1, "serial headroom");
    require(stepThreadBudget(256, base, base + 256*MiB, 8, 4) == 2, "two threads fit");
    require(stepThreadBudget(256, base, base + 512*MiB - 1, 8, 4) == 2, "four too large");
    require(stepThreadBudget(256, base, base + 512*MiB, 8, 4) == 4, "four threads fit");
    require(stepThreadBudget(256, base, free.available, 8, 2) == 2, "configured ceiling");
    require(stepThreadBudget(256, base, free.available, 4, 4) == 2, "reserve CPU for UI");
    require(stepThreadBudget(256, base, free.available, -1, 4) == 1, "unknown CPU count");
    require(stepThreadBudget(63, base, free.available, 8, 4) == 1, "small operation");
    require(stepThreadBudget(64, base, free.available, 8, 4) == 2, "medium operation");
    const auto actual = systemMemory();
    require(actual.physical && actual.available <= actual.physical && actual.footprint,
            "system memory sampling failed");
    std::cout << "memory (MiB) physical " << actual.physical/MiB << " available "
              << actual.available/MiB << " footprint " << actual.footprint/MiB << '\n';
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
