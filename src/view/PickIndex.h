#pragma once

#include "cad/StepImport.h"
#include <Bnd_Box.hxx>
#include <Precision.hxx>
#include <gp_Lin.hxx>
#include <QVarLengthArray>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace rcv {

// World-space occurrence boxes only. This precedes AIS selector registration,
// so even objects with a shared definition have separate, stable indices.
class PickIndex {
public:
    static constexpr int leafThreshold = 512;

    PickIndex() = default;
    explicit PickIndex(const Document& doc) {
        for (int i = 0; i < doc.nodes.size(); ++i) {
            const auto& item = doc.nodes[i];
            if (item.shape.IsNull()) continue;
            (usable(item.bounds) ? order_ : fallback_).push_back(i);
        }
        if (!order_.empty()) split(doc, 0, indexed());
    }

    int indexed() const { return static_cast<int>(order_.size()); }

    static Bnd_Box bounds(const Bounds& b) {
        Bnd_Box box;
        if (usable(b)) extend(box, b);
        return box;
    }

    // A default-constructed index keeps the linear path for small models.
    // An unusable box must never suppress a pick or a possible occluder.
    template<class Needed, class Visitor>
    void query(const Document& doc, const gp_Lin& ray, double margin, Needed needed, Visitor visit) const {
        const bool bounded = std::isfinite(margin) && margin >= 0.;
        const auto consider = [&](int i) {
            const auto& item = doc.nodes[i];
            if (item.shape.IsNull() || !needed(i)) return;
            auto box = bounds(item.bounds);
            if (bounded && !box.IsVoid()) {
                box.Enlarge(margin);
                if (box.IsOut(ray)) return;
            }
            visit(i, box);
        };
        QVarLengthArray<int, 64> nearby;
        if (bounded && !branches_.empty()) {
            for (std::size_t i = 0; i < branches_.size();) {
                const auto& branch = branches_[i];
                auto box = branch.box;
                box.Enlarge(margin);
                if (box.IsOut(ray)) {
                    i = branch.after;
                    continue;
                }
                ++i;
                if (branch.end - branch.begin <= bucketSize)
                    nearby.append(order_.data() + branch.begin, branch.end - branch.begin);
                // Overlapping parts can make sorting more expensive than a
                // direct pass. Limit work and retain document order for ties.
                if (nearby.size() > indexed() / 4) break;
            }
            if (nearby.size() + static_cast<qsizetype>(fallback_.size()) <= indexed() / 4) {
                for (int i : fallback_) nearby.append(i);
                std::sort(nearby.begin(), nearby.end());
                for (int i : nearby) consider(i);
                return;
            }
        }
        for (int i = 0; i < doc.nodes.size(); ++i) consider(i);
    }

private:
    static constexpr int bucketSize = 8;
    struct Branch {
        Bnd_Box box;
        int begin, end;
        std::size_t after; // First branch after this subtree, in preorder.
    };
    std::vector<Branch> branches_;
    std::vector<int> order_, fallback_;

    static bool usable(const Bounds& b) {
        // Flat faces and wires are common. A point-sized box is ambiguous
        // because the default bounds also describe a point at the origin.
        if (b.min == b.max) return false;
        for (int d = 0; d < 3; ++d)
            if (!std::isfinite(b.min[d]) || !std::isfinite(b.max[d]) || b.min[d] > b.max[d]
                || Precision::IsInfinite(b.min[d]) || Precision::IsInfinite(b.max[d]))
                return false;
        return true;
    }
    static void extend(Bnd_Box& box, const Bounds& b) {
        box.Update(b.min[0], b.min[1], b.min[2], b.max[0], b.max[1], b.max[2]);
    }
    void split(const Document& doc, int begin, int end) {
        Bnd_Box box;
        for (int j = begin; j < end; ++j) extend(box, doc.nodes[order_[j]].bounds);
        const auto root = branches_.size();
        branches_.push_back({box, begin, end, 0});
        if (end - begin > bucketSize) {
            const auto span = box.CornerMax().XYZ() - box.CornerMin().XYZ();
            const int axis = span.X() >= span.Y() && span.X() >= span.Z() ? 0 : span.Y() >= span.Z() ? 1 : 2;
            const auto center = [&](int i) {
                const auto& b = doc.nodes[i].bounds;
                return b.min[axis] + b.max[axis];
            };
            const int mid = begin + (end - begin) / 2;
            std::nth_element(order_.begin() + begin, order_.begin() + mid, order_.begin() + end,
                             [&](int a, int b) { return center(a) < center(b); });
            split(doc, begin, mid);
            split(doc, mid, end);
        }
        branches_[root].after = branches_.size();
    }
};
} // namespace rcv
