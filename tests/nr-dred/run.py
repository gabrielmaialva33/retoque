#!/usr/bin/env python3
"""The DRED crash-path report logic (DlssNr_Dred.cpp) compiled as it is under ASan/UBSan.

The device-removal reporter runs exactly when the device dies, the worst moment for a secondary bug:
bounded walks over driver-owned linked lists, hostile-name sanitization, op/type/state tables and the
breadcrumb context search. The pure functions are sliced out of the live source (a drift changes the
slice, not this runner), compiled against DRED-shaped fakes with the log captured, and driven through
boundary and hostile-input cases. Four mutants must each fail a case. No D3D12 runtime or GPU.
"""
import re
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SOURCE = (ROOT / 'retoque/dlssnr/DlssNr_Dred.cpp').read_text(encoding='utf-8-sig')

failures = []


def require(condition, message):
    if not condition:
        failures.append(message)


def body(text, signature):
    """One function definition, from its signature to the brace that closes it."""
    if text.count(signature) != 1:
        require(False, f'expected one definition of {signature!r}, found {text.count(signature)}')
        return ''
    start = text.index(signature)
    brace = text.index('{', start)
    depth = 0
    for i in range(brace, len(text)):
        depth += (text[i] == '{') - (text[i] == '}')
        if depth == 0:
            return text[start:i + 1]
    raise AssertionError('unterminated: ' + signature)


def constants(text):
    """The sliced functions' constants and the op table, verbatim from the production file."""
    block = re.search(r'constexpr unsigned kMaxListsWalked = .*?constexpr uint32_t kMaxContextsRead = \d+;', text, re.S)
    require(block is not None, 'the DRED bound constants moved or changed shape')
    if block is None or 'constexpr const char* kOps[] = {' not in text:
        return ''
    start = text.index('constexpr const char* kOps[] = {')
    end = text.index('};', start) + 2
    return block.group(0) + '\n\n' + text[start:end]


def harness(text):
    """The production slices, fakes and cases as one translation unit."""
    slices = [
        body(text, 'std::string OpName(uint32_t op)'),
        body(text, 'std::string AllocationTypeName(uint32_t type)'),
        body(text, 'std::string Narrow(const wchar_t* wide, const char* narrow)'),
        body(text, 'const char* DeviceStateName(uint32_t state)'),
        body(text, 'const D3D12_DRED_BREADCRUMB_CONTEXT* ContextAt('),
        body(text, 'template <typename Node> void ReportBreadcrumbNodes(const Node* head)'),
        body(text, 'void ReportAllocations(const char* what, const D3D12_DRED_ALLOCATION_NODE* node)'),
    ]
    combined = constants(text) + '\n' + '\n'.join(slices)
    cases = (HERE / 'cases.cpp').read_text(encoding='utf-8')
    return ('// Sliced from retoque/dlssnr/DlssNr_Dred.cpp by tests/nr-dred/run.py\n'
            '#include <algorithm>\n#include <cstdint>\n#include <format>\n#include <iterator>\n#include <string>\n'
            '#include <string_view>\n#include <vector>\n\n'
            'std::string g_log;\n'
            'template <typename... A> void log_error(std::string_view fmt, A&&... a)\n'
            '{\n    g_log += std::vformat(fmt, std::make_format_args(a...));\n}\n'
            '#define LOG_ERROR(...) log_error(__VA_ARGS__)\n\n'
            'struct D3D12_DRED_BREADCRUMB_CONTEXT { uint32_t BreadcrumbIndex; const wchar_t* pContextString; };\n'
            'struct AutoBreadcrumbNode {\n'
            '    const AutoBreadcrumbNode* pNext = nullptr;\n'
            '    uint32_t BreadcrumbCount = 0;\n'
            '    const uint32_t* pLastBreadcrumbValue = nullptr;\n'
            '    const uint32_t* pCommandHistory = nullptr;\n'
            '    const wchar_t* pCommandQueueDebugNameW = nullptr;\n'
            '    const char* pCommandQueueDebugNameA = nullptr;\n'
            '    const wchar_t* pCommandListDebugNameW = nullptr;\n'
            '    const char* pCommandListDebugNameA = nullptr;\n'
            '};\n'
            'struct AutoBreadcrumbNode1 {\n'
            '    const AutoBreadcrumbNode1* pNext = nullptr;\n'
            '    uint32_t BreadcrumbCount = 0;\n'
            '    const uint32_t* pLastBreadcrumbValue = nullptr;\n'
            '    const uint32_t* pCommandHistory = nullptr;\n'
            '    const wchar_t* pCommandQueueDebugNameW = nullptr;\n'
            '    const char* pCommandQueueDebugNameA = nullptr;\n'
            '    const wchar_t* pCommandListDebugNameW = nullptr;\n'
            '    const char* pCommandListDebugNameA = nullptr;\n'
            '    const D3D12_DRED_BREADCRUMB_CONTEXT* pBreadcrumbContexts = nullptr;\n'
            '    uint32_t BreadcrumbContextsCount = 0;\n'
            '};\n'
            'struct D3D12_DRED_ALLOCATION_NODE {\n'
            '    const D3D12_DRED_ALLOCATION_NODE* pNext;\n'
            '    uint32_t AllocationType;\n'
            '    const wchar_t* ObjectNameW;\n'
            '    const char* ObjectNameA;\n'
            '};\n\n' + combined + '\n\n' + cases)


def compile_and_run(unit, directory):
    binary = directory / 'dred-cases'
    subprocess.run(['g++', '-std=c++20', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-omit-frame-pointer', '-x', 'c++', '-', '-o', str(binary)],
                   input=unit, text=True, check=True)
    return subprocess.run([str(binary)], capture_output=True, text=True)


require(SOURCE.startswith('#include "pch.h"'), 'a translation unit starts with pch.h')
require(SOURCE.count('ReportBreadcrumbNodes(crumbs.pHeadAutoBreadcrumbNode)') == 2,
        'ReportBreadcrumbs instantiates the walker exactly twice')
for constant in ('kMaxListsWalked', 'kMaxListsShown', 'kOpsBefore', 'kOpsAfter', 'kMaxAllocationsShown',
                 'kMaxContextsRead'):
    require(SOURCE.count(constant) >= 2, f'the bound {constant} is not defined and used')

with tempfile.TemporaryDirectory(prefix='retoque-nr-dred-') as folder:
    folder = Path(folder)
    if not failures:
        run = compile_and_run(harness(SOURCE), folder)
        if run.returncode != 0:
            failures.append(run.stdout + run.stderr)
        else:
            mutants = {
                'a finished list reported': ('done >= count', 'done > count'),
                'walk unbounded': ('walked < kMaxListsWalked', 'true'),
                'hostile name unsanitized': ("wide[i] >= 32 && wide[i] < 127 ? static_cast<char>(wide[i]) : '?'",
                                             'static_cast<char>(wide[i])'),
                'context string unchecked': ('contexts[c].BreadcrumbIndex == op && contexts[c].pContextString != nullptr',
                                             'contexts[c].BreadcrumbIndex == op'),
            }
            for name, (old, new) in mutants.items():
                require(SOURCE.count(old) == 1, f'mutant {name!r}: anchor not unique: {old!r}')
                if SOURCE.count(old) != 1:
                    continue
                try:
                    run = compile_and_run(harness(SOURCE.replace(old, new, 1)), folder)
                except subprocess.CalledProcessError as error:
                    failures.append(f'mutant {name!r} stopped the build: the anchor or the code around it moved')
                    continue
                if run.returncode == 0:
                    failures.append(f'mutant {name!r} escaped the cases')

if failures:
    print('\n'.join(f'FAIL: {failure}' for failure in failures))
    sys.exit(1)
print('PASS: DRED report slices hold against boundary, hostile-input and mutant cases')