#!/usr/bin/env python3
"""Compile the unchanged production handle-assignment slices, without NGX/GPU."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--revision', help='Read production sources from this Git revision (RED evidence).')
args = parser.parse_args()


def read(path):
    if args.revision:
        return subprocess.check_output(['git', 'show', f'{args.revision}:{path}'], cwd=ROOT, text=True)
    return (ROOT / path).read_text()


def between(text, start, end):
    assert text.count(start) == 1, f'ambiguous/missing start: {start}'
    tail = text.split(start, 1)[1]
    assert end in tail, f'missing end: {end}'
    return tail.split(end, 1)[0]


slices = {
    'dx12': between(read('OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp'),
                    '    // Assign handle\n', '    state.autoExposure.reset();'),
    'vulkan': between(read('OptiScaler/inputs/NVNGX_DLSS_Vk.cpp'),
                      '    auto deviceContext = VkContexts[handleId].feature.get();\n',
                      '    State::Instance().autoExposure.reset();'),
}
# Use the SDK's actual public handle layout, not a substitute.
defs = read('external/nvngx_dlss_sdk/nvsdk_ngx_defs.h')
handle = re.search(r'typedef struct NVSDK_NGX_Handle\s*\{[^}]+\}\s*NVSDK_NGX_Handle;', defs)
assert handle, 'SDK handle declaration moved'
preamble = '#include "pch.h"\n' + handle.group() + '\n'
functions = '\n'.join(f'void assign_{api}(NVSDK_NGX_Handle** OutHandle, unsigned int handleId)\n{{\n{body}}}'
                      for api, body in slices.items())
cases = r'''
int main(int argc, char** argv)
{
    assert(argc == 3);
    auto assign = std::string_view(argv[1]) == "dx12" ? assign_dx12 : assign_vulkan;
    std::string_view test = argv[2];
    constexpr unsigned int oldId = 1000001, newId = 1000002;
    if (test == "old-handle")
    {
        NVSDK_NGX_Handle* old = nullptr;
        assign(&old, oldId);
        auto* out = old;
        assign(&out, newId);
        assert(old->Id == oldId && "CreateFeature overwrote the previous feature identity");
        assert(out != old && "CreateFeature reused the previous feature handle");
        assert(out->Id == newId);
        delete old; // Fixture cleanup only: production ReleaseFeature is not exercised.
        assert(out->Id == newId);
        delete out;
    }
    else
    {
        auto* out = test == "garbage" ? reinterpret_cast<NVSDK_NGX_Handle*>(uintptr_t{0x7FA}) : nullptr;
        assign(&out, newId);
        assert(out != nullptr && out->Id == newId);
        delete out;
    }
}
'''
failed = []
artifacts = HERE / 'artifacts'
artifacts.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='build-', dir=artifacts) as directory:
    work = Path(directory)
    (work / 'pch.h').write_text('#include <cassert>\n#include <cstdint>\n#include <string_view>\n')
    source = work / 'fixture.cpp'
    source.write_text(preamble + functions + cases)
    binary = work / 'fixture'
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-omit-frame-pointer',
                    str(source), '-o', str(binary)], check=True)
    for api in slices:
        for case in ('null', 'garbage', 'old-handle'):
            result = subprocess.run([str(binary), api, case], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'))
            print(f'{"PASS" if result.returncode == 0 else "FAIL"} {api}/{case}', flush=True)
            if result.returncode:
                print(result.stderr[-2000:], flush=True)
                failed.append(f'{api}/{case}')
if failed:
    raise SystemExit('Failed: ' + ', '.join(failed))
