#pragma once

#include <cstdint>

// How an upscaler's output relates to the picture presented. A game set below the screen's resolution may keep a
// full-size swapchain and stretch the smaller output over it: the same shape at another size.
namespace DlssNr
{
enum class Fit : uint8_t
{
    Same,
    Stretched,
    Different, // another shape (letterboxed, cropped), or a size nobody stated
};

inline Fit FitOf(uint32_t outputWidth, uint32_t outputHeight, uint32_t width, uint32_t height)
{
    if (outputWidth == 0 || outputHeight == 0 || width == 0 || height == 0)
        return Fit::Different;

    if (outputWidth == width && outputHeight == height)
        return Fit::Same;

    // Sizes are whole pixels, so one shape can be a pixel off at another size (1366x768 on 1920x1080).
    const uint64_t a = static_cast<uint64_t>(outputWidth) * height;
    const uint64_t b = static_cast<uint64_t>(width) * outputHeight;
    return (a > b ? a - b : b - a) <= (width > height ? width : height) ? Fit::Stretched : Fit::Different;
}
} // namespace DlssNr
