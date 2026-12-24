#pragma once
#include <TopoDS_Shape.hxx>
#include <functional>
#include <vector>
namespace rcv {
struct MeshGroup {
    std::vector<TopoDS_Shape> parts;
    int faces = 0;
};
std::vector<MeshGroup> meshGroups(const TopoDS_Shape&, const std::function<void()>& checkpoint);
void meshBatches(const std::vector<MeshGroup>&, int expected,
                 const std::function<int()>& target,
                 const std::function<void(const TopoDS_Shape&, int)>& run);
}
