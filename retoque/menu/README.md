# Retoque menu additions

Fork-owned helpers used by the upstream overlay at its existing paths.

- `MenuWindowOwnerPolicy.h`: which window keeps the DX menu (frame generation, parent, lease), asked under the overlay's mutex.
- `NrStatusRules.h`: read-only NR Status labels from copied configuration and diagnostic state.
- `overlay_telemetry.h/.cpp`, `overlay_sensor_parsers.h`: the FPS overlay's optional GPU/CPU hardware rows (temperature,
  hot spot, GPU power and usage), read on a worker thread and copied to the render thread. Every row is off by default
  and hides itself when its sensor source is unavailable (never zero, including under Proton). Ported from janblade's
  OptiScaler-F5-DLSSNR-Multipass (GPL-3.0), commits `d8bf9f97..54021f5a` plus the review fixes `5e5a3bab` / `7ca98389` /
  `16e1d964`; that work took the readers from dacampsss's PR #368 (Optiscaler-Venom telemetry). Host contracts in
  [overlay-sensor-parsers](../../tests/overlay-sensor-parsers/README.md).
- `input/`: physical key-state and game-specific input helpers.

See [menu ownership and Status design](../../docs/dlssnr/design/menu-status-owner.md) and
[host contracts](../../tests/menu-status-owner/README.md). These additions do not own GPU resources.
