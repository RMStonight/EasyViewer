#include "core/Camera.h"

#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace {

void check(bool ok, const char* message) {
    if (!ok)
        throw std::runtime_error(message);
}

void testOrientations() {
    using enum rcv::Orientation;
    using Axis = std::array<double, 3>;
    struct Case {
        rcv::Orientation view;
        Axis sight; // Eye to target, as specified in docs/02-interaction.md.
        Axis vertical;
    };
    const Case cases[] = {
        {Front,  { 0,  0, -1}, {0, 1,  0}},
        {Back,   { 0,  0,  1}, {0, 1,  0}},
        {Left,   { 1,  0,  0}, {0, 1,  0}},
        {Right,  {-1,  0,  0}, {0, 1,  0}},
        {Top,    { 0, -1,  0}, {0, 0, -1}},
        {Bottom, { 0,  1,  0}, {0, 0,  1}},
        {Iso,    {-1, -1, -1}, {0, 1,  0}},
    };
    const auto dot = [](Axis a, Axis b) {
        return std::inner_product(a.begin(), a.end(), b.begin(), 0.0);
    };
    for (const auto& [view, sight, vertical] : cases) {
        const auto [eye, up] = rcv::frame(view);
        check(std::abs(dot(eye, eye) - 1) < 1e-12, "eye must be a unit vector");
        check(std::abs(dot(up, up) - 1) < 1e-12, "up must be a unit vector");
        check(std::abs(dot(eye, up)) < 1e-12, "camera axes must be orthogonal");
        check(std::abs(dot(eye, sight) + std::sqrt(dot(sight, sight))) < 1e-12,
              "incorrect viewing direction");
        const auto depth = dot(vertical, eye);
        check(std::abs(dot(up, vertical) - std::sqrt(1.0 - depth * depth)) < 1e-12,
              "screen up must follow the projected world axis");
    }
}

void testCoordinates() {
    using rcv::PixelMap;
    check(!PixelMap{}.valid() && !PixelMap{800, 600, 0, 900}.valid()
          && !PixelMap{800, -1, 800, 600}.valid(), "invalid window size");
    check(PixelMap{}.toPixel(1, 1) == std::pair{-1, -1}, "unavailable picking domain");
    const PixelMap nonUniform{800, 600, 1200, 1200};
    check(nonUniform.toPixel(100.5, 200) == std::pair{151, 400}, "axis-specific scale");
    check(nonUniform.toLogical(-3, 1220) == std::pair{-2.0, 610.0}, "projection clipping");
    check(nonUniform.toPixel(std::numeric_limits<double>::quiet_NaN(), 0)
          == std::pair{-1, -1}, "non-finite input");

    const PixelMap maps[] = {{800, 600, 800, 600}, {800, 600, 1600, 1200},
                             {801, 603, 1001, 754}, {801, 603, 1202, 905},
                             {801, 603, 1402, 1055}, nonUniform};
    for (const auto& map : maps) {
        const int w = map.pixelWidth;
        const int h = map.pixelHeight;
        check(map.toPixel(-1, 0) == std::pair{0, 0}, "top-left clamp");
        check(map.toPixel(map.logicalWidth, map.logicalHeight) == std::pair{w - 1, h - 1},
              "bottom-right clamp");
        for (int x : {0, w / 4, w / 2, 3 * w / 4, w - 1}) {
            for (int y : {0, h / 4, h / 2, 3 * h / 4, h - 1}) {
                const auto [lx, ly] = map.toLogical(x, y);
                check(map.toPixel(lx, ly) == std::pair{x, y}, "pixel round trip");
                const auto [px, py] = map.toPixel(std::round(lx), std::round(ly));
                const auto [rx, ry] = map.toLogical(px, py);
                check(std::hypot(rx - lx, ry - ly) <= 2.0, "integer input round trip");
            }
        }
    }
}

} // namespace

int main() {
    try {
        testOrientations();
        testCoordinates();
        std::cout << "Passed camera orientation and logical/picking coordinate tests\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
