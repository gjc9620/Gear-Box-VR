#pragma once

#include <algorithm>
#include <cmath>

namespace cogboxvr {
// COGBox 0.6.9 exposes whole-number multiples of the game's 1280x720 scene.
// Match the linear scale for the requested pixel count, including portrait
// headset targets whose aspect ratio differs from the game's render target.
inline unsigned NativeSceneTier(double targetWidth, double targetHeight) {
    const double linear = std::sqrt(targetWidth * targetHeight / (1280.0 * 720.0));
    return static_cast<unsigned>(std::clamp(std::round(linear), 1.0, 4.0));
}
}
