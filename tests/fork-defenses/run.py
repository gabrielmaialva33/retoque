#!/usr/bin/env python3
"""Small defenses taken from the forks, compiled from the production sources over fakes. No GPU, no game."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def read(path):
    return (ROOT / path).read_bytes().decode("utf-8-sig").replace("\r\n", "\n")


def block(source, anchor):
    assert source.count(anchor) == 1, anchor
    start = source.index(anchor)
    depth, end = 1, source.index("{", start) + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


problems = []


def require(ok, what):
    if not ok:
        problems.append(what)


system = read("OptiScaler/menu/input/input_system.cpp")
messages = read("OptiScaler/menu/input/input_system_messages.cpp")
proxy = read("OptiScaler/proxies/Streamline_Proxy.h")
common = read("OptiScaler/low_latency/input/input_common.cpp")
menu = read("OptiScaler/menu/menu_common.cpp")

# Wiring the fakes can't show
for anchor in ("static bool InitStreamline(sl::RenderAPI renderApi)", "static bool InitWithD3D11(ID3D11Device* device)"):
    body = block(proxy, anchor)
    hook, load = body.find("HookNvApiForOwnStreamline()"), body.find("LoadStreamline()")
    require(0 <= hook < load, anchor + " doesn't hook nvapi before Streamline is loaded")
sleep = block(common, "InputResult InputCommon::sleep(")
require(sleep.find("current_tech->sleep(") < sleep.find("notice.on_sleep(current_tech->is_enabled() &&"),
        "the sleep isn't reported to the notice")
reason = block(common, "const char* InputCommon::low_latency_off_reason()")
require("activeFgOutput != FGOutput::DLSSG" in reason and "IsGenerating()" in reason, "the notice's frame generation rule")
require("InputCommon::low_latency_off_reason()" in menu, "the overlay doesn't ask for the notice")
feed = block(system, "void FeedImGui(bool menuVisible)")
require(feed.count("ClearUnconsumedPressesLocked();") == 3 and
        feed.rindex("ClearUnconsumedPressesLocked();") > feed.index("io.AddMouseButtonEvent(4"), "a press is kept too long")
require(re.search(r"SetMouseDown\(button, GetMessageTime\(\), blockMouse\);\s+if \(button >= 0[^;]+MessageDownUnconsumed = true;",
                  messages), "a message press isn't marked")
require("MessageDownUnconsumed = false" in block(messages, "bool SetMouseUp(int button, DWORD messageTime)"),
        "a message release keeps the mark")
require(re.search(r'\.exes = \{ "acs\.exe" \},\s+\.quirks = \{ PolledMenuInput \}', read("OptiScaler/misc/GameConfigs.cpp")),
        "Assetto Corsa's quirk")

# The fakes must not invent settings the real Config lacks
polled = block(system, "bool IsPolledByGameLocked(int vk)")
for name in re.findall(r"Config::Instance\(\)->(\w+)", polled + reason):
    require(re.search(rf"\b{name} \{{", read("OptiScaler/Config.h")), f"Config has no {name}")

notice = read("retoque/misc/LowLatencyNotice.h").replace("#pragma once", "")
unit = "\n\n".join([
    block(messages, "bool IsMouseVirtualKey(int vk)"),
    block(system, "bool IsPolledByGameLocked(int vk)"),
    block(system, "static void ClearUnconsumedPressesLocked()"),
    block(system, "bool PollMouseButtonLocked(int vk, int button, DWORD time)"),
    block(system, "bool ShouldBlockVirtualKey(int vk)"),
    block(messages, "BOOL WINAPI hkGetKeyboardState(PBYTE keyState)")])
nvapi = block(read("OptiScaler/hooks/LibraryLoad_Hooks.cpp"), "void LibraryLoadHooks::HookNvApiForOwnStreamline()")
source = notice + (HERE / "cases.cpp").read_text().replace("/*INPUT*/", unit).replace("/*NVAPI*/", nvapi)

MUTANTS = {
    "time alone": (" || now_ms - slept_ms < quiet_ms", ""),
    "presents alone": ("present - slept_present < quiet_presents || ", ""),
    "DLSSG too": ("!state.fg_generating || ", ""),
    "native XeLL": (" || state.native_xell", ""),
    "a call with low latency off counts": ("if (lowers_latency)", "if (true)"),
    "stale off call": ("off == 0 || present + 1 - off >= quiet_presents", "off == 0"),
    "any vendor": (" || IdentifyGpu::getPrimaryGpu().vendorId != VendorId::Nvidia", ""),
    "hooked again": ("NvApiHooks::o_NvAPI_QueryInterface != nullptr || ", ""),
    "every game": ("if (!(State::Instance().gameQuirks & GameQuirk::PolledMenuInput))\n        return false;", ""),
    "fixed shortcut": ("vk == Config::Instance()->ShortcutKey.value_or_default()", "vk == VK_INSERT"),
    "keyboard state": (" && !IsPolledByGameLocked(vk)", ""),
    "mouse state": (" && !IsPolledByGameLocked(VK_LBUTTON)", ""),
    "lost click": ("_state.MenuVisible && _state.MouseButtons[button].MessageDownUnconsumed", "false"),
    "held without the menu": ("_state.MenuVisible && _state.MouseButtons", "_state.MouseButtons"),
}


def run(name, text, folder):
    cpp, binary = folder / f"{name}.cpp", folder / name
    cpp.write_text(text)
    build = subprocess.run(["g++", "-std=c++20", "-O0", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-unused-function",
                            "-Wno-missing-field-initializers", str(cpp), "-o", str(binary)], capture_output=True, text=True)
    if build.returncode:
        return None, build.stderr
    done = subprocess.run([str(binary)], capture_output=True, text=True)
    return done.returncode, done.stdout


with tempfile.TemporaryDirectory(prefix="retoque-fork-defenses-") as temp, ThreadPoolExecutor(4) as pool:
    folder = Path(temp)
    jobs = {}
    for index, (name, (old, new)) in enumerate(MUTANTS.items()):
        require(source.count(old) == 1, f"mutant '{name}' no longer matches the source")
        jobs[name] = pool.submit(run, f"m{index}", source.replace(old, new), folder)
    code, output = run("cases", source, folder)
    require(code == 0, "cases:\n" + output)
    for name, job in jobs.items():
        code, output = job.result()
        require(code is not None and code != 0, f"mutant '{name}' " + ("did not build:\n" + output if code is None else "survived"))

for problem in problems:
    print("FAIL: " + problem)
print(f"{len(MUTANTS)} mutants" if not problems else f"{len(problems)} problems")
sys.exit(bool(problems))
