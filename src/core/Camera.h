#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <utility>

namespace rcv {

// Both Qt input and view picking use a top-left origin. Query the picking
// domain after a resize or screen change, independently of the display DPR.
struct PixelMap {
    int logicalWidth{};
    int logicalHeight{};
    int pixelWidth{};
    int pixelHeight{};

    [[nodiscard]] constexpr bool valid() const noexcept {
        return logicalWidth > 0 && logicalHeight > 0 && pixelWidth > 0 && pixelHeight > 0;
    }

    [[nodiscard]] std::pair<int, int> toPixel(double x, double y) const noexcept {
        if (!valid() || !std::isfinite(x) || !std::isfinite(y))
            return {-1, -1};

        const auto index = [](double pos, int logicalSize, int pixels) {
            const double scaled = pos * pixels / logicalSize;
            return static_cast<int>(std::round(std::clamp(scaled, 0.0, pixels - 1.0)));
        };
        return {index(x, logicalWidth, pixelWidth), index(y, logicalHeight, pixelHeight)};
    }

    // Keep off-screen projections off screen so callers can clip annotations.
    [[nodiscard]] std::pair<double, double> toLogical(int x, int y) const noexcept {
        if (!valid())
            return {-1.0, -1.0};
        return {static_cast<double>(x) * logicalWidth / pixelWidth,
                static_cast<double>(y) * logicalHeight / pixelHeight};
    }
};

enum class Orientation { Front, Back, Left, Right, Top, Bottom, Iso };

struct CameraFrame {
    std::array<double, 3> eye; // Unit vector from target to eye.
    std::array<double, 3> up;
};

[[nodiscard]] constexpr CameraFrame frame(Orientation orientation) noexcept {
    // Y-up changes only the camera. A front view looks from +Z and shows
    // +X to the right. Pitch about X to reach the top and bottom views.
    switch (orientation) {
    case Orientation::Front:  return {{ 0,  0,  1}, {0, 1,  0}};
    case Orientation::Back:   return {{ 0,  0, -1}, {0, 1,  0}};
    case Orientation::Left:   return {{-1,  0,  0}, {0, 1,  0}};
    case Orientation::Right:  return {{ 1,  0,  0}, {0, 1,  0}};
    case Orientation::Top:    return {{ 0,  1,  0}, {0, 0, -1}};
    case Orientation::Bottom: return {{ 0, -1,  0}, {0, 0,  1}};
    case Orientation::Iso:    break;
    }

    // Project world +Y into the image plane and normalize it.
    constexpr double e = std::numbers::inv_sqrt3;
    constexpr double u = e / std::numbers::sqrt2;
    return {{e, e, e}, {-u, 2 * u, -u}};
}

} // namespace rcv
