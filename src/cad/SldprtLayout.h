#pragma once

#include <QtGlobal>

namespace rcv::sldprt {

enum class Storage { Compound, Packed };

// Register only tested combinations. A container signature alone cannot
// identify a display grammar, or grant access to a geometry decoder.
struct Layout {
    Storage storage;
    int model;
    int display;
    bool supportsIndex;
    quint32 triangles;
    qint64 displayBytes;
};

inline constexpr Layout layouts[] = {
    {Storage::Compound, 6000, 6000, true, 8'000'000, 640ll << 20},
    {Storage::Packed, 11000, 11000, true, 5'000'000, 384ll << 20},
    {Storage::Packed, 18000, 18000, true, 5'000'000, 384ll << 20}
};

constexpr const Layout* layoutFor(Storage storage, int model, int display) {
    for (const auto& layout : layouts)
        if (layout.storage == storage && layout.model == model && layout.display == display)
            return &layout;
    return nullptr;
}

constexpr const Layout* displayLayout(int version) {
    for (const auto& layout : layouts)
        if (layout.display == version) return &layout;
    return nullptr;
}

} // namespace rcv::sldprt
