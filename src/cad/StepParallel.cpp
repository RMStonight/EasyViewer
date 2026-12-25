#ifdef RCV_STEP_TBB
// oneTBB has an emit() method. Parse its headers before Qt's emit macro.
#include <oneapi/tbb/task_arena.h>
#ifdef _WIN32
#include <oneapi/tbb/task_scheduler_observer.h>
#endif
#include <OSD_Parallel.hxx>
#endif

#include "cad/StepParallel.h"
#include "core/ImportPolicy.h"
#if defined(Q_OS_WIN) && defined(RCV_STEP_TBB)
#include "platform/windows/ImportSamples.h"
#include <QScopeGuard>

namespace {
// Concurrent participants in this arena, including the caller. This is
// distinct from the number of parallel iterations executing user code.
class ArenaActivity final : public oneapi::tbb::task_scheduler_observer {
public:
    explicit ArenaActivity(oneapi::tbb::task_arena& arena) : task_scheduler_observer(arena) {}
    void on_scheduler_entry(bool) override {
        const int current = ++active_;
        int seen = peak_;
        while (seen < current && !peak_.compare_exchange_weak(seen, current)) {}
    }
    void on_scheduler_exit(bool) override { --active_; }
    int peak() const { return peak_.load(); }
private:
    std::atomic<int> active_ = 0, peak_ = 0;
};
}
#endif

namespace rcv {
int runStepBatch(ImportPolicy* policy, int faces, StepOperation operation,
                 const std::function<void(bool)>& run) {
#ifdef RCV_STEP_TBB
    // Use an arena scoped to this call. OCCT's alternate internal thread
    // pool ignores TBB limits. Never reconfigure the global pool or change
    // the thread backend while another window may be using it.
    if (faces >= 64 && !OSD_Parallel::ToUseOcctThreads()) {
        int ceiling = importThreadCeiling("EASYVIEWER_STEP_THREADS");
#ifdef Q_OS_MACOS
        // Short, synchronized checks can stall on the slowest participant.
        // Size the arena from this machine's fast cluster, without affinity.
        if (operation == StepOperation::Check) {
            const int preferred = performanceCpuCount();
            if (preferred > 0 && preferred < ceiling) ceiling = preferred;
        }
#endif
        const int cpus = importCpuCapacity();
        int limit = 1;
        quint64 room = 0;
        if (policy) {
            limit = policy->threadLimit(operation, faces, cpus, ceiling);
            room = policy->room();
        } else {
            room = memoryRoom(systemMemory());
            if (systemPressure() == Pressure::Normal)
                limit = stepThreadBudget(faces, stepBatchEstimate(operation, faces), room, cpus, ceiling);
        }
        if (policy && policy->stopRequested()) return 0;
        oneapi::tbb::task_arena arena(limit);
        const auto execute = [&] { arena.execute([&] { run(limit > 1); }); };
#ifdef Q_OS_WIN
        if (tracingImportBudget()) {
            const auto pressure = win::lastPressure();
            arena.initialize();
            ArenaActivity activity(arena);
            activity.observe(true);
            {
                const auto stop = qScopeGuard([&] { activity.observe(false); });
                execute();
            }
            traceImportBudget(operation == StepOperation::Check ? "check" : "mesh",
                              faces / 32, ceiling, limit, room, pressure, -1, activity.peak());
            return limit;
        }
#endif
        execute();
        return limit;
    }
#else
    Q_UNUSED(policy)
    Q_UNUSED(faces)
    Q_UNUSED(operation)
#endif
    if (policy && policy->stopRequested()) return 0;
    run(false);
    return 1;
}
}
