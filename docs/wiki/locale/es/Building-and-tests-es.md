# Compilación y pruebas

C++ solo para Windows (MSVC, `OptiScaler.sln`, x64). En Linux, `./build-local.sh` compila con MSVC bajo Wine
(el envoltorio de la raíz ejecuta [`tools/build-local.sh`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/build-local.sh)). Consulta el
[manual de mantenimiento](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/maintenance.md#build-and-toolchains) para el bloqueo de Wine, los cuelgues y los
submódulos; formatea con clang-format 22.

> [!WARNING]
> No ejecutes `git submodule update --init --recursive` a ciegas: la copia heredada de `external/FidelityFX-SDK` es
> muy grande y parcial a propósito.

```bash
python3 tests/run_all.py            # host tier: Python 3.11+ and g++ or clang++; runtime varies
python3 tests/run_all.py --list     # suites, tiers, and what can run here
python3 tests/run_all.py --tier all # adds the Wine suites
```

El nivel host comprueba la lógica de decisión, los ciclos de ida y vuelta de la configuración, el ciclo de vida del
puente y más, contra simulaciones (fakes) y con sanitizers. No dice nada sobre la calidad de imagen ni el rendimiento.
El nivel Wine compila DLL reales y ejercita D3D12 y Vulkan reales. Consulta
[`tests/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tests/README.md).

## Estructura del repositorio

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

Empieza por [`retoque/dlssnr/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/retoque/dlssnr/README.md) para el código,
[`docs/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) para la documentación y
[`docs/dlssnr/design/DEVELOPMENT.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/DEVELOPMENT.md) para las reglas que sigue
cada cambio.
