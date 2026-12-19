"""Build the portable report fixture and consume its JSON as the field runner would."""
import json
from pathlib import Path
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
HOST = HERE.parents[1] / "retoque/window_host"

with tempfile.TemporaryDirectory() as scratch:
    binary = Path(scratch) / "self-test"
    subprocess.run(["g++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-I", HOST, HERE / "cases.cpp", "-o", binary], check=True)
    rows = subprocess.check_output([binary], text=True).splitlines()
    empty, ok, degraded, failed = map(json.loads, rows)

assert empty["reason"] == "no-capture" and empty["age_samples"] == 0 and empty["age_max_ms"] is None
assert (ok["event"], ok["schema"], ok["output"], ok["result"], ok["exit"]) == ("self-test", 1, "overlay", "pass", 0)
assert [ok[k] for k in ("captured", "processed", "presented", "visible", "dropped", "nr_visible")] == [
    106, 101, 100, 99, 6, 97]
assert [ok[k] for k in ("age_samples", "age_p50_ms", "age_p95_ms", "age_max_ms")] == [100, 50, 95, 100]
assert [ok["gpu_local_" + k + "_bytes"] for k in ("baseline", "peak", "budget")] == [100, 500, 950]
assert (degraded["result"], degraded["exit"], degraded["model_unavailable"]) == ("degraded", 8, True)
assert (failed["result"], failed["exit"], failed["host_exit"]) == ("fail", 1, 7)
assert failed["error"] == 'device "lost"\nreason' and failed["d3d12_removed_hr"] == -1
print("PASS: portable self-test policy and report; no Windows execution")
