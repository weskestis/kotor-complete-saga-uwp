// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "GraphicsSettings.hpp"
#include <cstdint>

namespace kotor::video {
struct OutputSize {
    std::uint32_t width, height;
    constexpr bool operator==(OutputSize other) const noexcept {
        return width==other.width && height==other.height;
    }
};
inline constexpr OutputSize fullHD{1920,1080};
inline constexpr OutputSize fallbackHD{1280,720};

// Never derive Xbox presentation pixels from window bounds or render scale.
// Allow the menu's higher 16:9 targets, keeping the UI at least 1080p normally.
inline OutputSize presentationSize(const GraphicsSettings& settings) noexcept {
    const int w=settings.renderWidth,h=settings.renderHeight;
    if((w==2560 && h==1440) || (w==3200 && h==1800) || (w==3840 && h==2160))
        return {static_cast<std::uint32_t>(w),static_cast<std::uint32_t>(h)};
    return fullHD;
}

// The callback returns the actual texture size, including after a failed
// resize where the original buffer may still be usable. Never accept an
// Xbox placeholder as the surface for the UI. Limit retries per change.
template<class Acquire>
OutputSize acquireOutput(OutputSize wanted, bool resize, Acquire acquire) {
    auto actual=acquire(wanted,resize);
    if(actual==wanted)return actual;
    actual=acquire(fullHD,true);
    if(actual.width>=fullHD.width && actual.height>=fullHD.height)return actual;
    actual=acquire(fallbackHD,true);
    if(actual.width>=fallbackHD.width && actual.height>=fallbackHD.height)return actual;
    return {0,0};
}
}
