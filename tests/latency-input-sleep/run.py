#!/usr/bin/env python3
"""The production set_marker/sleep of the XeLL and LatencyFleX 2 outputs over fake sleeps. No GPU, no XeLL."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = Path(__file__).resolve().parents[2]
HERE = Path(__file__).resolve().parent
TECH = ROOT / 'OptiScaler/low_latency/low_latency_tech'


def block(source, anchor):
    assert source.count(anchor) == 1, anchor
    start = source.index(anchor)
    depth, end = 1, source.index('{', start) + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


rule = (ROOT / 'retoque/misc/LatencyInputSleep.h').read_text()
xell = (TECH / 'll_xell.cpp').read_text()
lfx2 = (TECH / 'll_latencyflex2.cpp').read_text()
xell_header = (TECH / 'll_xell.h').read_text()
defer_members = xell_header[xell_header.index('    static constexpr uint32_t defer_switch_threshold'):
                            xell_header.index('    decltype(&xellDestroyContext)')]
marker_types = block((TECH / 'low_latency_tech.h').read_text(), 'enum class MarkerType') + ';'

FAKES = '''#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
struct IUnknown;
%s
struct MarkerParams { uint64_t frame_id; MarkerType marker_type; };
inline uint32_t g_thread = 1;
inline int g_sleeps = 0;
inline uint32_t GetCurrentThreadId() { return g_thread; }
#define LOG_ERROR(...) ((void) 0)
#define LOG_INFO(...) ((void) 0)
inline std::string g_trace; // XeLL only: 'Z' = slept, 'R' = render submit start, 'r' = its end
struct Option { bool value = false; bool value_or_default() const { return value; } };
struct Config { Option LowLatencySleepBeforeInput; static Config* Instance() { static Config c; return &c; } };
enum class GameQuirk { XeLLSleepInRenderSubmit };
struct Quirks { bool set = true; bool operator&(GameQuirk) const { return set; } };
struct State { Quirks gameQuirks; static State& Instance() { static State s; return s; } };
enum xell_latency_marker_type_t { XELL_SIMULATION_START, XELL_SIMULATION_END, XELL_RENDERSUBMIT_START,
    XELL_RENDERSUBMIT_END, XELL_PRESENT_START, XELL_PRESENT_END, XELL_INPUT_SAMPLE };
struct XeLL
{
    uint64_t simulation_start_last_id {}, sleep_last_id {};
    LatencyInputSleep input_sleep;
    bool markers_only = false;
%s
    void xell_sleep(uint32_t) { ++g_sleeps; g_trace += 'Z'; }
    void add_marker(uint32_t, xell_latency_marker_type_t type)
    {
        if (type == XELL_RENDERSUBMIT_START || type == XELL_RENDERSUBMIT_END)
            g_trace += type == XELL_RENDERSUBMIT_START ? 'R' : 'r';
    }
    void note_sleep_in_rendersubmit();
    void flush_deferred_rendersubmit_same_thread();
    void finish_rendersubmit(uint32_t);
    void set_marker(IUnknown*, const MarkerParams&);
    void sleep(std::optional<uint32_t>);
};
struct LatencyFlex2
{
    static constexpr uint64_t call_spot_switch_threshold = %s;
    std::atomic_uint64_t simulation_framecount = 0, last_sleep_framecount = 0;
    LatencyInputSleep input_sleep;
    void lfx2_sleep() { ++g_sleeps; }
    void send_marker(uint64_t, MarkerType) {}
    void set_marker(IUnknown*, const MarkerParams&);
    void sleep(std::optional<uint32_t>);
};
'''
threshold = re.search(r'call_spot_switch_threshold = (\d+);', (TECH / 'll_latencyflex2.h').read_text())[1]


def run(folder, rule_text, xell_text, lfx2_text):
    folder.mkdir()
    slices = [block(xell_text, 'void XeLL::set_marker('), block(xell_text, 'void XeLL::sleep('),
              block(xell_text, 'void XeLL::note_sleep_in_rendersubmit('),
              block(xell_text, 'void XeLL::flush_deferred_rendersubmit_same_thread('),
              block(xell_text, 'void XeLL::finish_rendersubmit('),
              block(lfx2_text, 'void LatencyFlex2::set_marker('), block(lfx2_text, 'void LatencyFlex2::sleep(')]
    (folder / 'slices.h').write_text(rule_text + FAKES % (marker_types, defer_members, threshold) + '\n'.join(slices))
    built = subprocess.run(['g++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                            '-Wno-switch', '-Wno-unused-variable', '-fsanitize=address,undefined', f'-I{folder}', str(HERE / 'cases.cpp'),
                            '-o', str(folder / 'cases')], capture_output=True, text=True)
    assert built.returncode == 0, built.stderr
    return subprocess.run([str(folder / 'cases')], capture_output=True, text=True, timeout=60)


MUTANTS = [  # (source index, text, replacement)
    (0, '!enabled || ', ''),
    (0, '!game_never_sleeps || ', ''),
    (0, 'id <= simulation_id || ', ''),
    (0, 'thread != simulation_thread || ', ''),
    (0, 'ordered < ordered_frames || ', ''),
    (0, ' || !last_frame_left(thread)', ''),
    (0, 'if (sends_ends && simulation_end_id < simulation_id)', 'if (sends_ends && false)'),
    (0, 'if (sends_ends && ', 'if ('),
    (0, 'return present_thread != thread || present_id >= simulation_id;', 'return true;'),
    (0, 'present_thread != thread || ', ''),
    (0, 'slept_id = id;', ''),
    (0, 'return slept_id.exchange(0) == id;', 'return slept_id.exchange(0) != 0;'),
    (0, 'return slept_id.exchange(0) == 0;', 'return slept_id == 0;'),
    (0, 'return slept_id.exchange(0) == 0;', 'return true;'),
    (1, '!slept && ', ''),
    (1, 'if (input_sleep.on_sleep())\n    {', '{'),
    (1, '            note_sleep_in_rendersubmit();\n            xell_sleep(frame_id);\n            flush_deferred',
     '            xell_sleep(frame_id);\n            flush_deferred'),
    (1, '            xell_sleep(frame_id);\n            flush_deferred_rendersubmit_same_thread();',
     '            xell_sleep(frame_id);'),
    (1, '        note_sleep_in_rendersubmit();\n        xell_sleep((uint32_t) sleep_last_id);',
     '        xell_sleep((uint32_t) sleep_last_id);'),
    (1, ' || !(State::Instance().gameQuirks & GameQuirk::XeLLSleepInRenderSubmit)', ''),
    (2, ' && !slept', ''),
    (2, 'if (input_sleep.on_sleep())\n        ', ''),
    (2, 'simulation_framecount + 1)', 'simulation_framecount)'),
]

with tempfile.TemporaryDirectory(prefix='retoque-latency-input-') as temporary:
    temporary = Path(temporary)
    result = run(temporary / 'production', rule, xell, lfx2)
    print(result.stdout, end='')
    assert result.returncode == 0, result.stderr

    def mutate(numbered):
        number, (index, old, new) = numbered
        sources = [rule, xell, lfx2]
        assert sources[index].count(old) == 1, old
        sources[index] = sources[index].replace(old, new)
        return old, run(temporary / f'mutant{number}', *sources).returncode

    with ThreadPoolExecutor(4) as pool:
        survived = [old for old, code in pool.map(mutate, enumerate(MUTANTS)) if code == 0]
    assert not survived, f'mutants survived: {survived}'
    print(f'PASS: {len(MUTANTS)} mutants rejected')

config = (ROOT / 'OptiScaler/Config.cpp').read_text()
assert 'CustomOptional<bool> LowLatencySleepBeforeInput { false };' in (ROOT / 'OptiScaler/Config.h').read_text()
assert 'LowLatencySleepBeforeInput.set_from_config(readBool("fakenvapi", "SleepBeforeInput"));' in config
assert re.search(r'ini\.SetValue\("fakenvapi", "SleepBeforeInput",\s*GetBoolValue\(Instance\(\)->'
                 r'LowLatencySleepBeforeInput\.value_for_config\(\)\)', config)
ini = (ROOT / 'OptiScaler.ini').read_text()
section = ini[ini.index('\n[fakenvapi]'):]
assert '\nSleepBeforeInput=auto' in section[:section.index('\n[', 1)]
for project in ('OptiScaler/OptiScaler.vcxproj', 'OptiScaler/OptiScaler.vcxproj.filters'):
    assert '..\\retoque\\misc\\LatencyInputSleep.h' in (ROOT / project).read_text(encoding='utf-8-sig')
print('PASS: off by default, read, saved, documented and in the project')
