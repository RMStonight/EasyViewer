#include "cad/StepMeshPlan.h"
#include <BRep_Builder.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_DataMapOfShapeInteger.hxx>
#include <algorithm>
#include <numeric>
#include <stdexcept>

namespace rcv {
// Only unwrap compounds. Let TopoDS_Iterator compose placements and orientations.
// Ignore location for ownership tests only: two placements can write the same mesh.
std::vector<MeshGroup> meshGroups(const TopoDS_Shape& shape, const std::function<void()>& check) {
    std::vector<TopoDS_Shape> parts, stack{shape};
    while (!stack.empty()) {
        auto part = stack.back();
        stack.pop_back();
        if (part.ShapeType() != TopAbs_COMPOUND) {
            parts.push_back(part);
            continue;
        }
        check();
        const auto start = stack.size();
        for (TopoDS_Iterator it(part); it.More(); it.Next()) stack.push_back(it.Value());
        std::reverse(stack.begin() + start, stack.end());
    }
    std::vector<int> parents(parts.size()), counts(parts.size());
    std::iota(parents.begin(), parents.end(), 0);
    auto root = [&](int i) {
        while (i != parents[i]) {
            parents[i] = parents[parents[i]];
            i = parents[i];
        }
        return i;
    };
    int visits = 0;
    for (auto type : {TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
        TopTools_DataMapOfShapeInteger owners;
        for (int i = 0; i < int(parts.size()); ++i) {
            for (TopExp_Explorer it(parts[i], type); it.More(); it.Next()) {
                if ((++visits & 4095) == 0) check();
                if (type == TopAbs_FACE) ++counts[i];
                const auto key = it.Current().Located(TopLoc_Location{});
                if (auto owner = owners.Seek(key)) parents[root(i)] = root(*owner);
                else owners.Bind(key, i);
            }
        }
    }
    std::vector<MeshGroup> groups;
    std::vector<int> index(parts.size(), -1);
    for (int i = 0; i < int(parts.size()); ++i) {
        auto& id = index[root(i)];
        if (id < 0) {
            id = int(groups.size());
            groups.emplace_back();
        }
        groups[id].faces += counts[i];
        groups[id].parts.push_back(parts[i]);
    }
    return groups;
}

void meshBatches(const std::vector<MeshGroup>& groups, int expected,
                 const std::function<int()>& target,
                 const std::function<void(const TopoDS_Shape&, int)>& run) {
    BRep_Builder builder;
    TopoDS_Compound batch;
    int count = 0, total = 0;
    auto flush = [&] {
        if (!count) return;
        run(batch, count);
        total += count;
        batch.Nullify();
        count = 0;
    };
    for (const auto& group : groups) {
        if (!group.faces) continue;
        if (group.faces > target() - count) flush();
        if (batch.IsNull()) builder.MakeCompound(batch);
        for (const auto& part : group.parts) builder.Add(batch, part);
        count += group.faces;
    }
    flush();
    if (total != expected) throw std::logic_error("mesh batch coverage");
}
}
