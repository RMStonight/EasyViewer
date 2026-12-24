#pragma once

#include "core/ImportBudget.h"

namespace rcv {
class ImportPolicy;

// Run exactly one synchronous, exclusively owned OCCT operation after its
// serial memory gate. Return the effective concurrency ceiling, or zero
// when a stop was requested before dispatch. Recheck the caller's indicator.
int runStepBatch(ImportPolicy* policy, int faces, StepOperation operation,
                 const std::function<void(bool parallel)>& run);
}
