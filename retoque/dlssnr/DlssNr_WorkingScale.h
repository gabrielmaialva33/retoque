#pragma once

#include <cstdint>
#include <string_view>

struct _LUID;

namespace DlssNr
{

// Use exact architecture IDs, not "below Ada": Hopper (0x180) also falls in that range.
// The .cpp checks these constants against NVAPI.
inline constexpr uint32_t kArchTuring = 0x160;
inline constexpr uint32_t kArchAmpere = 0x170;

// Cost policy, not a capability test. See docs/dlssnr/design/working-scale-auto.md.
constexpr float AutoWorkingScaleFor(uint32_t architectureId)
{
    return architectureId == kArchTuring || architectureId == kArchAmpere ? 0.5f : 1.0f;
}

struct RenderAdapter
{
    float automatic = 1.0f;
    const char* refusal = nullptr;

    // Publish the observation for the menu, and recheck the process gate even on a cache hit.
    // A non-null reason declines this attempt, without pinning a device or changing settings.
    const char* Activate() const;
};

RenderAdapter ResolveAdapter(const _LUID& luid);
RenderAdapter ResolveAdapter(uint32_t vendorId, uint32_t deviceId, std::string_view name);

// The last observation is for diagnostics only. Renderers pass their own adapter's scale.
const char* AdapterRefusal();
float AutoWorkingScale();

// [DlssNr] WorkingScale as the pass uses it: the configured value, or AutoWorkingScale() for auto.
// Not clamped -- each route applies its own bounds.
float WorkingScale(float automatic = AutoWorkingScale());

// [DlssNr] RRWorkingScale, the model's scale on the ray-reconstruction route, resolved the same way:
// the configured value, or AutoWorkingScale() for auto.
float RRWorkingScale(float automatic = AutoWorkingScale());

} // namespace DlssNr
