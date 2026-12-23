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
