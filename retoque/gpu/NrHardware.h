#pragma once

#include <cstdint>
#include <string_view>

namespace Retoque::NrHardware
{
inline constexpr uint32_t kNvidia = 0x10de;
inline constexpr uint32_t kTuring = 0x160;
inline constexpr uint32_t kTu116 = 8;
inline constexpr uint32_t kTu117 = 7;
inline constexpr const char* kUnverified = "could not verify NVIDIA RTX hardware on the render adapter";

// A candidate for the model, not proof that the user's model and driver support it.
// Keep this usable by the standalone probe, which has adapter properties but no NVAPI.
constexpr const char* Refusal(uint32_t vendor, std::string_view name, uint32_t arch = 0, uint32_t implementation = 0)
{
    if (vendor != kNvidia)
        return "Neural Rendering needs an NVIDIA RTX render GPU; this adapter is not NVIDIA";

    // OptiScaler's dlssCapable includes GTX 16 for input translation, not model execution.
    if (name.find("GTX") != std::string_view::npos ||
        (arch == kTuring && (implementation == kTu116 || implementation == kTu117)))
        return "Neural Rendering needs RTX hardware; GTX adapters cannot run the model";
    if (arch != 0 && arch < kTuring)
        return "this NVIDIA architecture predates RTX and cannot run Neural Rendering";
    if ((arch == 0 || (arch == kTuring && implementation == 0)) && name.substr(0, 4) != "RTX " &&
        name.find(" RTX ") == std::string_view::npos)
        return kUnverified;
    return nullptr;
}
} // namespace Retoque::NrHardware
