# Working on Retoque

`AGENTS.md` points here. This is the current entrypoint for all agents, not a release-status report.
Retoque extends OptiScaler with NR, presentation and Proton integrations. The default branch is
`dlss-neural-rendering`; the upstream we integrate is `optiscaler/master`, not the older Dagherbou fork.


## Read by task

| Task | Read first |
|---|---|
| Find responsibilities | [Architecture](docs/architecture.md), then the code-adjacent README |
| Contribute or review | [Contributing](docs/contributing.md), [NR rules](docs/dlssnr/design/DEVELOPMENT.md) |
| Determine what works | [Capabilities and evidence](docs/capabilities.md); never infer support from a toggle |
| Plan next work | [Roadmap](docs/dlssnr/roadmap.md); proposals are not implementation authorization |
| Build, shaders, upstream integration | [Maintenance](docs/maintenance.md), [tools](tools/README.md) |
| Choose tests | [Tests](tests/README.md), generated [catalog](tests/CATALOG.md) |
| Package or publish | [Release validation](docs/releases/VALIDATION.md); publication remains manual |
| Investigate old merge decisions or Wine stalls | Dated [maintainer notes](docs/history/maintainer-notes-20261029.md) |

## Build

Windows DLL, MSVC, x64; Linux uses MSVC under Wine, not a native Linux build.
`./build-local.sh [Release|Debug]` owns the shared compiler-prefix lock. Never run other Wine/compiler work
against that prefix concurrently or wrap the script in the same lock. Never reset/kill the shared prefix
as automatic recovery; preserve evidence and establish process ownership. Redirect logs to a file, not a pipe.
Do not deploy a failed build. See [maintenance](docs/maintenance.md#build-and-toolchains).

Do not run `git submodule update --init --recursive` blindly. The old FidelityFX SDK is deliberately partial.
Host CI checks out only `external/simpleini`, `external/spdlog`, `external/vulkan` and `external/nvapi`.
Use clang-format **22**, not whichever version happens to be on PATH. Every C++ translation unit starts
with `pch.h`; headers never include it. See upstream [CONTRIBUTING.md](CONTRIBUTING.md).

## Tests

```bash
python3 tests/run_all.py --list --group-by domain
python3 tests/run_all.py --domain tooling --strict
python3 tests/run_all.py --tier host --jobs 4 --strict
python3 tools/check_docs.py
```

Wine/GPU suites are serial and require their own prerequisites. A SKIP is not a PASS. Record exact commands,
commit/dirty state and binary hashes, with the limits of each result. New D3D12 passes require native Windows
validation; Proton accepting a call is not a D3D12 correctness oracle.

## Precompiled shaders

HLSL edits do nothing until bytecode headers are regenerated. Rebuild both DX12 and Vulkan for the common
NR shader (`dxc cs_6_0`, plus `-spirv -D VK_MODE`); use the code-adjacent [recipe](retoque/dlssnr/README.md).
Keep generated headers out of formatting. Review passthrough and constant-buffer invariants before deployment.

## Linux / Proton patches

Retain the fork's hook/overlay, device ownership and frame-generation protections during upstream merges.
Resolve toward upstream structure, then reapply required behavior and test it. Current merge records are indexed
in [maintenance](docs/maintenance.md#upstream-integration); the detailed historical patch table remains archived.

## Test target

Use the [route validation matrix](docs/maintenance.md#validation-route-matrix), not a single game's success.
Game-specific settings and model versions belong in their design notes and user-owned installations.

## Documentation

[docs/README.md](docs/README.md) defines document authority. Keep current instructions short, dated observations
in evidence records, and history explicitly historical. Regenerate `tests/CATALOG.md` after registry edits with
`python3 tools/check_docs.py --write-catalog`. Never promote a historical run to current-build qualification.
