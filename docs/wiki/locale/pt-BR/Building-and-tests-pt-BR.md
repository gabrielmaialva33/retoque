# Compilação e testes

C++ só para Windows (MSVC, `OptiScaler.sln`, x64). No Linux, `./build-local.sh` compila com o MSVC no Wine
(o wrapper da raiz roda o [`tools/build-local.sh`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/build-local.sh)). Veja o
[runbook de manutenção](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/maintenance.md#build-and-toolchains) sobre o lock do Wine, travamentos e
submódulos; formate com o clang-format 22.

> [!WARNING]
> Não rode `git submodule update --init --recursive` às cegas: o checkout legado de `external/FidelityFX-SDK` é
> muito grande e é parcial de propósito.

```bash
python3 tests/run_all.py            # host tier: Python 3.11+ and g++ or clang++; runtime varies
python3 tests/run_all.py --list     # suites, tiers, and what can run here
python3 tests/run_all.py --tier all # adds the Wine suites
```

A camada host verifica a lógica de decisão, as idas e voltas da configuração, o tempo de vida da ponte e mais coisas
contra fakes, sob sanitizers. Ela não diz nada sobre qualidade de imagem nem desempenho. A camada Wine compila DLLs
reais e exercita D3D12 e Vulkan de verdade. Veja [`tests/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tests/README.md).

## Estrutura do repositório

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

Comece por [`retoque/dlssnr/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/retoque/dlssnr/README.md) para o código,
[`docs/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) para a documentação e
[`docs/dlssnr/design/DEVELOPMENT.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/DEVELOPMENT.md) para as regras que toda mudança
segue.
