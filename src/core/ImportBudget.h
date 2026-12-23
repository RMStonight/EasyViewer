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
};

using MemoryReader = std::function<MemorySample()>;
MemorySample systemMemory();

// Empty means the request fits the current budget. Check again for each
// file and for the expanded display geometry before submitting it to AIS.
QString checkImportBudget(const MemorySample&, const QString& extension, qint64 fileBytes);
QString checkDisplayBudget(const MemorySample&, qint64 triangles, qint64 faces, qint64 occurrences);

} // namespace rcv
