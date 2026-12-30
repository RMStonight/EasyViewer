#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace rcv {
struct StepIssue {
    enum Kind { EdgeElement, LoopMember, MissingCurve, ShellMember };
    StepIssue(Kind value) : kind(value) {}
    Kind kind;
    // One-based null positions in OCCT's CLOSED_SHELL.cfs_faces. Cross-check
    // them against the original Part 21 references before editing any list.
    std::vector<int> badFaceSlots;
};
using StepIssues = std::map<int, StepIssue>; // Part 21 labels, never session indices.
struct StepTopologyPlan {
    std::string stream;
    std::set<int> sheets, affectedItems;
    int badFaces = 0, solids = 0, openShells = 0, closedShells = 0, candidates = 0;
    int nestedEdges = 0, detachedFaces = 0;
};
struct UnsafeTopology {};
StepTopologyPlan isolateTopology(std::string source, const StepIssues& issues,
                                 const std::function<void()>& check, bool allowSheets = true);
}
