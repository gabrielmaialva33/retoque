#pragma once

#include <cstdint>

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

// Tell the resolver which adapter the pass records on. Cheap when the adapter has not changed: the GPU
// list is only consulted, and the answer only logged, when it has. D3D12 knows its adapter by LUID and
// notes it every dispatch; Vulkan knows it by PCI id and notes it once per physical device.
void NoteAdapter(const _LUID& luid);
void NoteAdapter(uint32_t pciVendorId, uint32_t pciDeviceId);

// What auto resolves to for the adapter noted last; 1.0 before any.
float AutoWorkingScale();

// [DlssNr] WorkingScale as the pass uses it: the configured value, or AutoWorkingScale() for auto.
// Not clamped -- each route applies its own bounds.
float WorkingScale();

// [DlssNr] RRWorkingScale, the model's scale on the ray-reconstruction route, resolved the same way:
// the configured value, or AutoWorkingScale() for auto.
float RRWorkingScale();

} // namespace DlssNr
