#ifdef RCV_STEP_TBB
// oneTBB has an emit() method. Parse its headers before Qt's emit macro.
#include <oneapi/tbb/task_arena.h>
#include <OSD_Parallel.hxx>
#include <QThread>
#endif

#include "cad/StepParallel.h"
#include "core/ImportPolicy.h"

namespace rcv {
int runStepBatch(ImportPolicy* policy, int faces, StepOperation operation,
                 const std::function<void(bool)>& run) {
#ifdef RCV_STEP_TBB
    // Use an arena scoped to this call. OCCT's alternate internal thread
    // pool ignores TBB limits. Never reconfigure the global pool or change
    // the thread backend while another window may be using it.
    if (faces >= 64 && !OSD_Parallel::ToUseOcctThreads()) {
        const auto setting = qgetenv("EASYVIEWER_STEP_THREADS");
        const int ceiling = setting.isEmpty() || setting == "4" ? 4 : setting == "2" ? 2 : 1;
        const int cpus = QThread::idealThreadCount();
        int limit = 1;
        if (policy) {
            limit = policy->threadLimit(operation, faces, cpus, ceiling);
        } else if (systemPressure() == Pressure::Normal) {
            limit = stepThreadBudget(faces, stepBatchEstimate(operation, faces),
                                     memoryRoom(systemMemory()), cpus, ceiling);
        }
        if (policy && policy->stopRequested()) return 0;
        oneapi::tbb::task_arena arena(limit);
        arena.execute([&] { run(limit > 1); });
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
