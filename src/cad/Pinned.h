#pragma once

#include "cad/Measure.h"
#include <array>

namespace rcv {

// A live or pinned annotation keeps the original world anchors and unrounded values.
struct Pinned {
    int id = 0; // Zero denotes the live result.
    Measurement result;
    QSet<int> nodes;
    QString label;
    bool visible = true;
    std::array<QString, 3> axisLabels{}; // Optional ΔX, ΔY, ΔZ at the panel's precision.
};

} // namespace rcv
