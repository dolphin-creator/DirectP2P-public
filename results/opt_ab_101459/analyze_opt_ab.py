#!/usr/bin/env python3
"""Analyse hors GPU de la campagne opt_ab_101459 : validations, A/B et decomposition."""
from __future__ import annotations

import glob
import hashlib
import json
import math
import os
from collections import defaultdict
from decimal import Decimal
from functools import reduce

HERE = os.path.dirname(os.path.abspath(__file__))
PATTERN = os.path.join(HERE, "RESULTATS_*opt_ab_101459.json")


def ns(value: float) -> int:
    """Les JSON ont trois decimales en us : conversion exacte en ns."""
    return int(round(float(value) * 1000.0))


def stats(block: dict) -> dict:
    return {k: block[k] for k in ("n", "med", "p95", "p05", "mn", "mx")}


def linear_fit(points: list[tuple[float, float]]) -> dict:
    # Pente de bout en bout, comme dans ANALYSIS.json de la baseline.
    # y = intercept + slope*x, x=octets, y=us ; pente en us/octet puis inverse.
    (x0, y0), (x1, y1) = points[0], points[-1]
    slope_us_per_byte = (y1 - y0) / (x1 - x0) if x1 != x0 else float("nan")
    intercept = y0 - slope_us_per_byte * x0
    bytes_per_us = 1.0 / slope_us_per_byte if slope_us_per_byte else float("nan")
    return {"slope_us_per_byte": slope_us_per_byte,
            "bytes_per_us": bytes_per_us,
            "intercept_us": intercept,
            "GB_s_decimal": bytes_per_us / 1000.0 if math.isfinite(bytes_per_us) else None}


def main() -> None:
    files = sorted(glob.glob(PATTERN))
    rows = []
    all_metric_values = []
    for path in files:
        with open(path, encoding="utf-8") as fh:
            data = json.load(fh)
        series = data["series"]["mixed"]
        pay = int(data["pay"])
        mode = data["mode"]
        tag = bool(data["tagonly"])
        variant = "tagonly" if tag else "base"
        n = int(series["n"])
        checks = {
            "rc0": series["rc"] == 0,
            "n_eval": series["n_eval"] == n,
            "viol0": series["viol"] == 0,
            "badp0": series["badp_total"] == 0,
            "mix_n": series["mix_sum"]["n"] == n,
            "mix_viol0": series["mix_sum"]["viol"] == 0,
            "mix_badp0": series["mix_sum"]["badp"] == 0,
            "placement": True,
        }
        if mode == "direct":
            checks["placement"] = (
                data["sgt"].get("placement") == "VRAM_rBAR"
                and data["sgt_wd"].get("placement") == "VRAM_rBAR"
                and data["sgt"].get("aperture_ok") is True
                and data["sgt_wd"].get("aperture_ok") is True
            )
        row = {
            "file": os.path.basename(path),
            "sha256": hashlib.sha256(open(path, "rb").read()).hexdigest(),
            "mode": mode, "variant": variant, "pay": pay,
            "n": n, "unroll": data["unroll"], "membar": data["membar"],
            "checks": checks, "valid": all(checks.values()),
            "rt_ack": stats(series["rt_ack"]),
            "cadence": stats(series["cadence"]),
            "decomp": {k: stats(v) for k, v in series["decomp"].items()},
            }
        rows.append(row)
        for block in (series["rt_ack"], series["cadence"], *series["decomp"].values()):
            for key in ("med", "p95", "p05", "mn", "mx"):
                all_metric_values.append(ns(block[key]))

    rows.sort(key=lambda r: (r["pay"], r["mode"], r["variant"]))
    total_exchanges = sum(r["n"] for r in rows)
    valid_count = sum(r["valid"] for r in rows)

    pairs = []
    grouped = defaultdict(dict)
    for r in rows:
        grouped[(r["mode"], r["pay"])][r["variant"]] = r
    for (mode, pay), variants in sorted(grouped.items()):
        if "base" not in variants or "tagonly" not in variants:
            continue
        base, tag = variants["base"], variants["tagonly"]
        deltas = {
            "rt_ack_med_us": tag["rt_ack"]["med"] - base["rt_ack"]["med"],
            "rt_ack_p95_us": tag["rt_ack"]["p95"] - base["rt_ack"]["p95"],
            "cadence_med_us": tag["cadence"]["med"] - base["cadence"]["med"],
        }
        for name in base["decomp"]:
            deltas[name + "_med_us"] = (
                tag["decomp"][name]["med"] - base["decomp"][name]["med"]
            )
        pairs.append({
            "mode": mode, "pay": pay,
            "base": {"rt_ack_med_us": base["rt_ack"]["med"],
                     "cadence_med_us": base["cadence"]["med"]},
            "tagonly": {"rt_ack_med_us": tag["rt_ack"]["med"],
                        "cadence_med_us": tag["cadence"]["med"]},
            "delta_tagonly_minus_base": deltas,
        })

    fits = {}
    for mode in ("gtt", "direct"):
        for variant in ("base", "tagonly"):
            pts = [(r["pay"], r["rt_ack"]["med"]) for r in rows
                   if r["mode"] == mode and r["variant"] == variant and r["pay"] > 4]
            if len(pts) >= 2:
                fits[f"{mode}_{variant}"] = linear_fit(pts)

    # Identity de decomposition : rt_ack = source->copy + copy->notify + notify->ACK1.
    closure = []
    for r in rows:
        d = r["decomp"]
        parts = sum(d[k]["med"] for k in (
            "source_to_copy_end", "copy_end_to_notify", "notify_to_ack1"))
        cadence_parts = r["rt_ack"]["med"] + d["ack1_to_ack2"]["med"]
        closure.append({
            "file": r["file"], "mode": r["mode"], "variant": r["variant"], "pay": r["pay"],
            "rt_ack_med_us": r["rt_ack"]["med"], "decomp_sum_us": parts,
            "rt_closure_delta_us": parts - r["rt_ack"]["med"],
            "cadence_med_us": r["cadence"]["med"],
            "rt_plus_ack2_us": cadence_parts,
            "cadence_minus_rt_plus_ack2_us": r["cadence"]["med"] - cadence_parts,
        })

    gcd_ns = reduce(math.gcd, all_metric_values) if all_metric_values else None
    quantum_violations = [v for v in all_metric_values if v % 1024 != 0]
    pcie_bytes_per_us = 16e9 * 8 * (128 / 130) / 8 / 1e6
    theoretical = {str(pay): {"serialization_us": pay / pcie_bytes_per_us}
                   for pay in (4, 2640, 5120, 20480)}

    result = {
        "campaign": "opt_ab_101459",
        "files": len(rows), "valid_files": valid_count,
        "total_exchanges": total_exchanges,
        "expected_exchanges": 12 * 64 + 2 * 32,
        "rows": rows, "tagonly_pairs": pairs, "linear_fits": fits,
        "decomposition_closure": closure,
        "instrumentation_quantum": {
            "gcd_of_metric_values_ns": gcd_ns,
            "all_values_multiple_of_1024_ns": not quantum_violations,
            "non_multiple_count": len(quantum_violations),
            "note": "GCD calcule sur med/p95/p05/min/max de rt_ack, cadence et les quatre segments.",
        },
        "theoretical_pcie4_x8": {
            "useful_bytes_per_us_128b130b": pcie_bytes_per_us,
            "sizes": theoretical,
        },
    }
    out = os.path.join(HERE, "ANALYSIS.json")
    with open(out, "w", encoding="utf-8") as fh:
        json.dump(result, fh, indent=2, ensure_ascii=False)
        fh.write("\n")

    print(f"files={len(rows)} valid={valid_count} exchanges={total_exchanges} expected={result['expected_exchanges']}")
    print(f"quantum_gcd_ns={gcd_ns} all_multiple_1024={not quantum_violations}")
    print("TAGONLY DELTAS (tag-base; negatif = gain)")
    for p in pairs:
        print(p["mode"], p["pay"], json.dumps(p["delta_tagonly_minus_base"], ensure_ascii=False))
    print("FITS")
    for k, v in fits.items():
        print(k, json.dumps(v))
    print("CLOSURE")
    for c in closure:
        if c["pay"] in (2640, 5120, 20480):
            print(c["mode"], c["variant"], c["pay"],
                  "rt", c["rt_ack_med_us"], "parts", c["decomp_sum_us"],
                  "cadence", c["cadence_med_us"], "rt+ack2", c["rt_plus_ack2_us"],
                  "extra", c["cadence_minus_rt_plus_ack2_us"])
    print("WROTE", out)


if __name__ == "__main__":
    main()
