#!/usr/bin/env python3
"""Drive the Linux/vkd3d-proton D3D12 CuModule bridge suite (retoque/nvapi/NvApiCuModulePolicy.h).

The policy header is std-only and is compiled straight from production, not copied. The suite covers
the SM retarget policy, the fatbin and cubin-ELF rewrites over synthetic binaries, the launch-failure
log throttle, the interface-id table against the vendored NVAPI header, the [DLSSG]
LinuxCuModuleBridge round trip (default off), and the NvApiHooks coexistence wiring as source
guards. Runs no game, no DLL and no GPU.
"""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parent
repo = root.parents[1]

with tempfile.TemporaryDirectory(prefix='optiscaler-cumodule-bridge-') as directory:
    binary = str(Path(directory) / 'test')
    # The header under test is included straight from production (retoque/nvapi/), not copied.
    subprocess.run(['g++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-omit-frame-pointer', '-g',
                    '-I', str(repo / 'retoque'),
                    str(root / 'test.cpp'), '-o', binary], check=True)
    subprocess.run([binary, str(repo)], check=True, timeout=120)
