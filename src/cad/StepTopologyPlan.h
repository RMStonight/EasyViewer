#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>

namespace rcv {
enum class StepIssue { EdgeElement, LoopMember, MissingCurve };
using StepIssues = std::map<int, StepIssue>; // Part 21 labels, never session indices.
struct StepTopologyPlan {
    std::string stream;
    std::set<int> sheets, affectedItems;
    int badFaces = 0, solids = 0, openShells = 0, candidates = 0;
};
struct UnsafeTopology {};
StepTopologyPlan isolateTopology(std::string source, const StepIssues& issues,
                                 const std::function<void()>& check, bool allowSheets = true);
}
