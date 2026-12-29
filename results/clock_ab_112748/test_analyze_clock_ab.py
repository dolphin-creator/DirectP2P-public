#!/usr/bin/env python3
"""Test CPU de l'analyseur clock64/globaltimer et de la closure décalée."""
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).parent

def make(timer):
    scale = 2 if timer == "clock64" else 1
    S = [100 * scale, 300 * scale, 500 * scale]
    R1 = [x + 10 * scale for x in S]
    CS = [x + 20 * scale for x in R1]
    R0 = [x + 40 * scale for x in CS]
    RA = [x + 50 * scale for x in R0]
    s = {"n": 3, "n_eval": 3, "rc": 0, "viol": 0, "badp_total": 0, "timer": timer,
         "raw": {"timer": timer, "S": S, "R1": R1, "CS": CS, "R0": R0, "RA": RA}}
    if timer == "clock64":
        s["cal"] = {"cycles_per_ns": 2.0}
    return {"pay": 20480, "mode": "direct", "tagonly": False,
            "decomp": True, "unroll": 1, "membar": 1, "wa_direct": True,
            "series": {"mixed": s}}

with tempfile.TemporaryDirectory() as td:
    for timer, name in (("globaltimer", "gt"), ("clock64", "clk")):
        (Path(td) / f"RESULTATS_{name}.json").write_text(json.dumps(make(timer)))
    out = Path(td) / "CLOCK_AB_ANALYSIS.json"
    p = subprocess.run(["python3", str(ROOT / "analyze_clock_ab.py"), td, str(out)],
                       capture_output=True, text=True)
    assert p.returncode == 0, p.stdout + p.stderr
    result = json.loads(out.read_text())
    assert result["files_analyzed"] == 2 and len(result["pairs"]) == 1, result
    pair = result["pairs"][0]
    assert pair["delta_clock64_minus_globaltimer"]["rt_ack_med_us"] == 0, pair
    assert pair["closure_clock64"]["nonzero_residual_count"] == 0, pair
    assert pair["closure_clock64"]["max_abs_residual_ticks"] == 0, pair
print("ANALYZE_CLOCK_AB_OK files=2 pairs=1 closure_zero=1 clock64_conversion=1")
