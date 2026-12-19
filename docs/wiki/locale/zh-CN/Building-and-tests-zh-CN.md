# 构建与测试

仅限 Windows 的 C++（MSVC、`OptiScaler.sln`、x64）。在 Linux 上，`./build-local.sh` 会在 Wine 下用 MSVC 构建（根目录的包装脚本会调用 [`tools/build-local.sh`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tools/build-local.sh)）。Wine 锁、卡死和子模块的相关说明见[维护手册](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/maintenance.md#build-and-toolchains)；请用 clang-format 22 格式化代码。

> [!WARNING]
> 不要盲目运行 `git submodule update --init --recursive`：旧版的 `external/FidelityFX-SDK` 检出体积很大，并且是有意只保留了部分内容。

```bash
python3 tests/run_all.py            # host tier: Python 3.11+ and g++ or clang++; runtime varies
python3 tests/run_all.py --list     # suites, tiers, and what can run here
python3 tests/run_all.py --tier all # adds the Wine suites
```

host 层级会在 sanitizer 下，用模拟对象（fake）检查决策逻辑、配置往返、桥接层生命周期等内容。它对画质和性能不作任何说明。Wine 层级会构建真实的 DLL，并驱动真实的 D3D12 和 Vulkan。参见 [`tests/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/tests/README.md)。

## 仓库结构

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

代码请从 [`retoque/dlssnr/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/retoque/dlssnr/README.md) 开始看，文档从 [`docs/README.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/README.md) 开始，每次改动都要遵守的规则见 [`docs/dlssnr/design/DEVELOPMENT.md`](https://github.com/gabrielmaialva33/retoque/blob/dlss-neural-rendering/docs/dlssnr/design/DEVELOPMENT.md)。
