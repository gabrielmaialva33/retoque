# Building and tests

Windows-only C++ (MSVC, `OptiScaler.sln`, x64). On Linux, `./build-local.sh` builds with MSVC under Wine
(the root wrapper runs [`tools/build-local.sh`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/build-local.sh)). See the
[maintenance runbook](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/maintenance.md#build-and-toolchains) for Wine locking, stalls and
submodules; format with clang-format 22.

> [!WARNING]
> Do not run `git submodule update --init --recursive` blindly: the legacy `external/FidelityFX-SDK` checkout is
> very large and intentionally partial.

```bash
python3 tests/run_all.py            # host tier: Python 3.11+ and g++ or clang++; runtime varies
python3 tests/run_all.py --list     # suites, tiers, and what can run here
python3 tests/run_all.py --tier all # adds the Wine suites
```

The host tier checks decision logic, configuration round-trips, bridge lifetime and more against fakes,
under sanitizers. It says nothing about image quality or performance. The Wine tier builds real DLLs and
drives real D3D12 and Vulkan. See [`tests/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tests/README.md).

## Repository layout

```text
retoque/          everything this fork adds: the Neural Rendering module (dlssnr/, shaders/dlssnr/),
                  synthesized frame generation (shaders/synth_motion/, inputs/FG/Synth_*), the menu's
                  translations, and smaller pieces, at the same relative paths as in OptiScaler/
docs/             design notes (indexed by topic), Linux/Proton notes, guides, history
tools/            build, deploy (Linux), Windows installer, release and log-summary scripts; the desktop
                  app (app/)
tests/            the test suites and their runner
OptiScaler/       OptiScaler's own tree with our changes, at upstream's paths so merges stay easy
Config.md         selected settings explained (the commented OptiScaler.ini lists every shipped key)
```

Start with [`retoque/dlssnr/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/retoque/dlssnr/README.md) for the code,
[`docs/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) for the documentation, and
[`docs/dlssnr/design/DEVELOPMENT.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/DEVELOPMENT.md) for the rules every change
follows.
