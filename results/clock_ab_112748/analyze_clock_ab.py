#!/usr/bin/env python3
"""Analyse CPU des runs clock64/globaltimer avec bruts par tour et closure décalée."""
from __future__ import annotations

import glob
import hashlib
import json
import math
import os
import sys


def stats(values):
    """Mêmes conventions que pb_run.stats, mais calculé depuis les stamps bruts."""
    values = sorted(values)
    n = len(values)
    if not n:
        return None
    return {
        "n": n,
        "med_ns": values[n // 2],
        "p95_ns": values[int(n * 0.95)],
        "p05_ns": values[int(n * 0.05)],
        "mn_ns": values[0],
        "mx_ns": values[-1],
        "med_us": round(values[n // 2] / 1000.0, 3),
        "p95_us": round(values[int(n * 0.95)] / 1000.0, 3),
        "p05_us": round(values[int(n * 0.05)] / 1000.0, 3),
        "mn_us": round(values[0] / 1000.0, 3),
        "mx_us": round(values[-1] / 1000.0, 3),
    }


def analyze_file(path):
    data = json.load(open(path, encoding="utf-8"))
    s = (data.get("series") or {}).get("mixed") or {}
    raw = s.get("raw") or {}
    if not raw or not s.get("timer"):
        return None
    timer = s["timer"]
    n = int(s["n"])
    keys = ("S", "R1", "CS", "R0", "RA")
    arrays = {k: raw.get(k) for k in keys}
    lengths = {k: len(v) if v is not None else None for k, v in arrays.items()}
    required = ("S", "R0") if not data.get("decomp") else keys
    lengths_ok = all(lengths[k] == n for k in required)
    if not lengths_ok:
        raise ValueError(f"{path}: longueurs bruts {lengths}, attendu {n}")
    ratio = 1.0
    if timer == "clock64":
        ratio = float((s.get("cal") or {}).get("cycles_per_ns", 0))
        if ratio <= 0:
            raise ValueError(f"{path}: calibration clock64 invalide")
    elif timer != "globaltimer":
        raise ValueError(f"{path}: timer inconnu {timer}")
    # clock64 compte des cycles ; globaltimer est lu en comptes ns dans ce protocole.
    scale = (1.0 / ratio) if timer == "clock64" else 1.0
    S, R1, CS, R0, RA = (arrays[k] for k in keys)
    rt_ticks = [R0[i] - S[i] for i in range(n)]
    cadence_ticks = [S[i] - S[i - 1] for i in range(1, n)]
    row = {
        "file": os.path.basename(path),
        "sha256": hashlib.sha256(open(path, "rb").read()).hexdigest(),
        "pay": int(data["pay"]), "mode": data["mode"],
        "timer": timer, "n": n, "unroll": data.get("unroll"),
        "tagonly": data.get("tagonly"), "decomp": data.get("decomp"),
        "membar": data.get("membar"), "wa_direct": data.get("wa_direct"),
        "calibration_cycles_per_ns": ratio if timer == "clock64" else None,
        "raw_lengths": lengths,
        "rt_ack": stats([v * scale for v in rt_ticks]),
        "cadence": stats([v * scale for v in cadence_ticks]),
        "integrity": {
            "rc": s.get("rc"), "viol": s.get("viol"), "badp_total": s.get("badp_total"),
            "n_eval": s.get("n_eval"), "negative_rt_ack_count": sum(v < 0 for v in rt_ticks),
            "negative_cadence_count": sum(v < 0 for v in cadence_ticks),
        },
    }
    if data.get("decomp"):
        segments = {
            "source_to_copy_end": [R1[i] - S[i] for i in range(n)],
            "copy_end_to_notify": [CS[i] - R1[i] for i in range(n)],
            "notify_to_ack1": [R0[i] - CS[i] for i in range(n)],
            "ack1_to_ack2": [RA[i] - R0[i] for i in range(n)],
        }
        row["segments"] = {k: stats([v * scale for v in vals]) for k, vals in segments.items()}
        idx = list(range(1, n))
        row["cadence_decomp"] = {
            "previous_rt_ack": stats([(R0[i - 1] - S[i - 1]) * scale for i in idx]),
            "previous_ack1_to_ack2": stats([(RA[i - 1] - R0[i - 1]) * scale for i in idx]),
            "refill_after_ack2": stats([(S[i] - RA[i - 1]) * scale for i in idx]),
        }
        residuals = []
        for i in idx:
            d = S[i] - S[i - 1]
            rt_prev = R0[i - 1] - S[i - 1]
            ack2_prev = RA[i - 1] - R0[i - 1]
            refill = S[i] - RA[i - 1]
            residuals.append(d - rt_prev - ack2_prev - refill)
        row["closure_decalee"] = {
            "formula": "D_t = rt_(t-1) + ack2_(t-1) + (S_t - RA_(t-1))",
            "nonzero_residual_count": sum(v != 0 for v in residuals),
            "max_abs_residual_ticks": max((abs(v) for v in residuals), default=0),
            "samples": len(residuals),
        }
    return row


def pair_deltas(rows):
    groups = {}
    for r in rows:
        key = (r["pay"], r["mode"], r["tagonly"], r["decomp"], r["unroll"], r["membar"], r["wa_direct"])
        groups.setdefault(key, {})[r["timer"]] = r
    pairs = []
    for key, group in sorted(groups.items(), key=lambda kv: str(kv[0])):
        if set(group) != {"globaltimer", "clock64"}:
            continue
        gt, clk = group["globaltimer"], group["clock64"]
        delta = {
            "rt_ack_med_us": clk["rt_ack"]["med_us"] - gt["rt_ack"]["med_us"],
            "rt_ack_p95_us": clk["rt_ack"]["p95_us"] - gt["rt_ack"]["p95_us"],
            "cadence_med_us": clk["cadence"]["med_us"] - gt["cadence"]["med_us"],
        }
        if gt.get("segments"):
            for name in gt["segments"]:
                delta[name + "_med_us"] = clk["segments"][name]["med_us"] - gt["segments"][name]["med_us"]
        if gt.get("cadence_decomp"):
            for name in gt["cadence_decomp"]:
                delta["cadence_" + name + "_med_us"] = (
                    clk["cadence_decomp"][name]["med_us"] - gt["cadence_decomp"][name]["med_us"])
        pairs.append({"pay": key[0], "mode": key[1], "tagonly": key[2], "unroll": key[4],
                      "globaltimer_file": gt["file"], "clock64_file": clk["file"],
                      "delta_clock64_minus_globaltimer": delta,
                      "closure_globaltimer": gt.get("closure_decalee"),
                      "closure_clock64": clk.get("closure_decalee")})
    return pairs


def main():
    directory = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "clock_ab")
    output = sys.argv[2] if len(sys.argv) > 2 else os.path.join(directory, "CLOCK_AB_ANALYSIS.json")
    rows = []
    skipped = []
    for path in sorted(glob.glob(os.path.join(directory, "RESULTATS_*.json"))):
        try:
            row = analyze_file(path)
        except Exception as exc:
            skipped.append({"file": os.path.basename(path), "error": str(exc)})
            continue
        if row is None:
            skipped.append({"file": os.path.basename(path), "error": "pas de raw/timer MIXED"})
        else:
            rows.append(row)
    result = {"directory": "clock_ab_112748", "files_analyzed": len(rows), "rows": rows,
              "pairs": pair_deltas(rows), "skipped": skipped}
    json.dump(result, open(output, "w", encoding="utf-8"), indent=1, ensure_ascii=False)
    print(f"ANALYZED={len(rows)} PAIRS={len(result['pairs'])} SKIPPED={len(skipped)} WROTE={output}")
    for p in result["pairs"]:
        print("PAIR", p["pay"], p["mode"], json.dumps(p["delta_clock64_minus_globaltimer"], ensure_ascii=False))
    for r in rows:
        if r.get("closure_decalee"):
            print("CLOSURE", r["file"], json.dumps(r["closure_decalee"], ensure_ascii=False))


if __name__ == "__main__":
    main()
