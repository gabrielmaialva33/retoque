#!/usr/bin/env python3
"""Run XeFG Dynamic MFG's production target and V-Sync signal against host fakes."""
from pathlib import Path
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
XEFG = ROOT / "OptiScaler/framegen/xefg"


def function(source, anchor):
    start = source.index(anchor)
    depth, end = 1, source.index("{", start) + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


target = function((XEFG / "XeFG_DynamicMFG.cpp").read_text(), "float XeFG_DynamicMFG::TargetFps(double nowMs, HWND window)")

# ApplyForcedVsync owns the policy; FGPresent records the resulting interval immediately after calling it.
hooks = (ROOT / "OptiScaler/hooks/FG_Hooks.cpp").read_text()
present = hooks[hooks.index("void FGHooks::ApplyForcedVsync(") :]
start = present.index("    auto config = Config::Instance();")
helper_end = present.index("\n}\n", start) + 2
store = hooks.find("state.fgPresentVsync.store(", helper_end)
signal = ""
missing = []
if store < 0:
    missing.append("FGPresent does not record its final sync interval (State::fgPresentVsync)")
else:
    store_end = hooks.index("\n", store) + 1
    signal = ("bool PresentVsync(UINT SyncInterval, UINT Flags, bool willPresent)\n{\n"
              "    auto* pSwapChain = This;\n    auto& state = State::Instance();\n    auto apply = [&]() {"
              + present[start:helper_end]
              + ";\n    if (willPresent)\n    {\n        apply();\n        "
              + hooks[store:store_end]
              + "    }\n    (void) Flags;\n    return State::Instance().fgPresentVsync.load();\n}\n")

unit = (HERE / "fakes.h").read_text() + "\n" + target + "\n" + signal + (HERE / "cases.cpp").read_text()
with tempfile.TemporaryDirectory(prefix="retoque-xefg-dynamic-target-") as folder:
    cpp, binary = Path(folder) / "cases.cpp", Path(folder) / "cases"
    cpp.write_text(unit)
    flags = ["-DHAVE_PRESENT_SLICE"] if signal else []
    subprocess.run(["g++", "-std=c++20", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", str(XEFG), *flags, str(cpp), "-o",
                    str(binary)], check=True)
    result = subprocess.run([str(binary)])

for line in missing:
    print("FAIL: " + line)
sys.exit(1 if missing or result.returncode != 0 else 0)
