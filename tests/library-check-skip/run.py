#!/usr/bin/env python3
"""The LoadLibrary check skipping of State.h and StreamlineProxy::LoadStreamline, as written, under ThreadSanitizer."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def read(path):
    return (ROOT / path).read_text(encoding='utf-8-sig')


def block(text, anchor):
    assert text.count(anchor) == 1, anchor
    start = text.index(anchor)
    depth, end = 1, text.index('{', start) + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end] + '\n'


def line(text, pattern):
    found = re.findall(pattern, text, re.M)
    assert len(found) == 1, pattern
    return found[0] + '\n'


state_h, proxy_h = read('OptiScaler/State.h'), read('OptiScaler/proxies/Streamline_Proxy.h')
state = ''.join(block(state_h, anchor) for anchor in (
    'static UINT GetOwner()', 'static void DisableChecks(UINT owner', 'static void EnableChecks(UINT owner)',
    'static std::optional<std::string> SkipDllName()'))
state += ''.join(line(state_h, r'^    inline static [^\n]*\b' + name + r'\b[^\n]*;$')
                 for name in ('_skipMutex', '_skipDllName', '_lastOwner'))
load = block(proxy_h, 'static bool LoadStreamline()')
assert len(re.findall(r'^    inline static std::recursive_mutex _loadMutex \{\};', proxy_h, re.M)) == 1

# The hooks ask once: a second question can get another thread's answer.
for path, count in (('OptiScaler/hooks/Kernel_Hooks.cpp', 1), ('OptiScaler/hooks/Ntdll_Hooks.h', 2)):
    hooks = read(path)
    assert hooks.count('State::SkipDllName()') == count, path
    assert hooks.count('if (const auto skipName = State::SkipDllName())') == count, path

template = (HERE / 'cases.cpp').read_text()
LOCK = 'std::lock_guard<std::recursive_mutex> loadLock(_loadMutex);'
MUTANTS = {
    'enabling drops the last owner': ('owners', state.replace(
        '_skipDllName.erase(owner);', 'if (owner != 0) _skipDllName.erase(std::prev(_skipDllName.end()));'), load),
    'no lock on the owners': ('threads', state.replace('std::lock_guard lock(_skipMutex);', ''), load),
    'no lock on the load': ('load', state, load.replace(LOCK, '')),
}


def build(folder, name, state, load):
    cpp, binary = folder / f'{name}.cpp', folder / name
    cpp.write_text(template.replace('// @state@', state).replace('// @load@', load))
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=thread', '-pthread',
                    str(cpp), '-o', str(binary)], check=True)
    return binary


def execute(binary, case):
    # TSan needs a fixed layout on kernels with more ASLR entropy than it knows
    return subprocess.run(['setarch', '-R', str(binary), case], capture_output=True, text=True, timeout=60)


with tempfile.TemporaryDirectory(prefix='library-check-skip-') as folder, ThreadPoolExecutor(4) as pool:
    folder = Path(folder)
    for case, mutated_state, mutated_load in MUTANTS.values():
        assert (mutated_state, mutated_load) != (state, load), case
    production = pool.submit(build, folder, 'production', state, load)
    mutants = {name: (case, pool.submit(build, folder, f'mutant{index}', s, l))
               for index, (name, (case, s, l)) in enumerate(MUTANTS.items())}
    for case in ('owners', 'threads', 'load'):
        result = execute(production.result(), case)
        print(result.stdout, end='')
        if result.returncode:
            raise SystemExit(f'FAIL {case}\n{result.stderr[-4000:]}')
    for name, (case, binary) in mutants.items():
        result = execute(binary.result(), case)
        if result.returncode == 0 or not ('Assertion' in result.stderr or 'data race' in result.stderr):
            raise SystemExit(f'FAIL: mutant survived: {name}\n{result.stderr[-2000:]}')
        print('PASS: mutant rejected: ' + name)
