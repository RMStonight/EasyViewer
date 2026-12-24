#include "core/ImportBudget.h"

#include <algorithm>
#include <limits>

namespace rcv {
quint64 memoryRoom(const MemorySample& memory) {
    constexpr quint64 MiB = 1024 * 1024;
    if (memory.available > memory.physical) return 0;
    const auto cap = memory.physical - memory.physical / 4;
    const auto reserve = std::clamp<quint64>(memory.physical / 32, 256 * MiB, 1024 * MiB);
    return std::min(memory.available - std::min(memory.available, reserve),
                    cap - std::min(memory.footprint, cap));
}
namespace {
constexpr quint64 MiB = 1024 * 1024;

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

quint64 stepBatchEstimate(StepOperation operation, int faces, quint64 meshBytesPerFace) {
    const auto stride = operation == StepOperation::Check
        ? 8192 : std::max(meshBytesPerFace, defaultMeshBytesPerFace);
    return add(64 * MiB, faces, stride);
}

int stepThreadBudget(int faces, quint64 serialBytes, quint64 room, int cpus, int ceiling) {
    // Reserve one logical processor for interaction. Budget scratch space for
    // each extra worker plus a margin, in addition to the serial estimate.
    if (faces < 64 || cpus < 3 || ceiling < 2 || room <= serialBytes) return 1;
    const auto space = room - serialBytes;
    const auto perThread = std::max(128 * MiB, serialBytes / 8);
    if (faces >= 256 && cpus >= 5 && ceiling >= 4 && space / perThread >= 4) return 4;
    return space / perThread >= 2 ? 2 : 1;
}

QString checkImportBudget(const MemorySample& memory, const QString& extension, qint64 bytes) {
    // STEP/IGES require both native topology and display geometry. Mesh
    // sources still expand into doubles, selection data and GPU buffers.
    const auto suffix = extension.toLower();
    const auto factor = suffix == "stl" ? 7 : suffix == "glb" ? 10 : suffix == "x_t" ? 24 : 16;
    return check(memory, add(96 * MiB, bytes, factor), QStringLiteral("读取"));
}

QString checkDisplayBudget(const MemorySample& memory, qint64 triangles, qint64 faces, qint64 occurrences) {
    // The parser's allocation is already reflected in this second sample.
    auto cost = add(64 * MiB, triangles, 112);
    cost = add(cost, faces, 1024);
    cost = add(cost, occurrences, 16384);
    return check(memory, cost, QStringLiteral("显示"));
}
}
