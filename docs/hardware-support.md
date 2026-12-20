# Choosing a GPU and checking Neural Rendering

Neural Rendering (NR) is **off by default**. It needs an NVIDIA RTX **render** device, a compatible
driver and a compatible model you supply. It is not a prerequisite for using OptiScaler. A GPU name
shown to a game, a file found by setup, a DLSS input or a frame-generation toggle is not evidence
that the model runs. See [capabilities](capabilities.md) for route-specific evidence.

## Adapter policy

The startup worker checks the system NVIDIA driver even if another vendor owns the desktop. A known
Windows version below 610.88 disables NR for the session, not in the INI. Prefer 616.64 or newer.
Do not compare a Linux driver number reported by dxvk-nvapi to a Windows release number. An unknown
version proves neither support nor incompatibility. See the [driver gate](dlssnr/design/driver-gate.md).

At NR entry, use the D3D device's adapter LUID or the Vulkan physical device's real properties.
Do not substitute the first GPU or a lone NVIDIA GPU for a failed lookup. A PCI vendor/device pair
can describe two cards; use the physical device's own name rather than borrowing one card's architecture.
Refuse an unsupported adapter before model setup. This refusal belongs to the adapter, not to the
process: a later eligible device can try. It must not disable another upscaler, change saved settings,
retain the wrong D3D device or require a Retry click.

The scale is a cost decision, not a capability test. Resolve it on the rendering path and keep explicit
normal and ray-reconstruction scales independent. The menu reports the last observation; no menu draw
enumerates hardware, opens a model or creates a probe device. The resolver owns no GPU resources and
must do no new work per frame when NR is off. Tests must cover mixed adapters, refusal and recovery,
ambiguous or missing identity, driver thresholds, Linux numbering and explicit overrides. A host test
cannot qualify a real driver, model, game or GPU.
