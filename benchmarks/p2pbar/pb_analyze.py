#!/usr/bin/env python3
# pb_analyze.py — analyseur P2PBAR : parse les RESULTATS_P2PBAR*.json (kit gtt +
# seance root direct) et imprime le tableau A(gtt) vs B(direct) :
#  SEQ/PIPE : cadence med/p05/p95 (us), door_obs med, p_out med (us) ;
#  CHAIN    : periode par tour en domaine globaltimer (ns, moyenne fine < quantum)
#             ET en cycles clock64 calibres (ns via ratio calibration noyau).
# Lit aussi les logs partenaire (spin iters median) si presents.
import json, glob, os, sys, statistics

BASE = os.environ.get("DP2P_WORKDIR", ".")
files = sys.argv[1:] or sorted(glob.glob(os.path.join(BASE, "RESULTATS_P2PBAR*.json")))

def fmt(d, keys=("med", "p05", "p95")):
    if not d: return "-"
    return " ".join("%.3f" % d[k] for k in keys if k in d)

rows = []
for f in files:
    try:
        j = json.load(open(f))
    except Exception as e:
        print("PARSE_KO", f, e); continue
    mode = j.get("mode", "?")
    for name, s in (j.get("series") or {}).items():
        if not isinstance(s, dict): continue
        r = dict(fichier=os.path.basename(f), mode=mode, serie=name, n=s.get("n"),
                 rc=s.get("rc"), stn=s.get("stn"), fail=s.get("fail"))
        if name in ("seq", "pipe"):
            r.update(cadence_us=fmt(s.get("cadence")), door_us=fmt(s.get("door_obs")),
                     p_out_us=fmt(s.get("p_out")), ret_us=fmt(s.get("ret_rtt")),
                     guard_iters_med=s.get("guard_iters_med"), badp=s.get("badp"))
        elif name == "mixed":
            r.update(nmix=s.get("n"), membar=s.get("membar"), viol=s.get("viol"),
                     n_eval=s.get("n_eval"), viol_pct=s.get("viol_pct"),
                     badp_total=s.get("badp_total"), badp_max=s.get("badp_max"),
                     skips=s.get("skips"), rt_ack_us=fmt(s.get("rt_ack")), cadence_us=fmt(s.get("cadence")))
        else:
            cal = (s.get("cal") or {}).get("cycles_per_ns")
            r.update(per_echo_gt=fmt(s.get("per_echo_gt_ns"), ("med", "p05", "p95")),
                     cad_gt_ns=fmt(s.get("cad_gt_ns")),
                     per_echo_cyc=fmt(s.get("per_echo_cyc")), cad_cyc=fmt(s.get("cad_cyc")),
                     fine_mean_gt_ns=s.get("fine_mean_gt_ns"),
                     fine_mean_cyc=s.get("fine_mean_cyc"),
                     cycles_per_ns=cal,
                     fine_mean_ns_calib=s.get("fine_mean_ns_calib"),
                     partner_spin_med=s.get("partner_spin_iters_med"))
        rows.append(r)

geom = {}
for f in files:
    try:
        j = json.load(open(f))
        for k, v in (j.get("geometry") or {}).items():
            geom.setdefault(k, []).append("%s:%s g%d b%d" % (j.get("mode", "?"), k, v.get("grid", -1), v.get("bx", -1)))
    except Exception:
        pass

print("== P2PBAR ANALYSE ==")
for r in rows:
    print(json.dumps(r, ensure_ascii=False))
mix = [r for r in rows if r.get("serie") == "mixed" and not r.get("fail")]
if mix:
    print("-- MIXED : TAUX DE VIOLATION par bras (gtt-mixed = controle meme-chemin ; direct-mixed = porte GTT + payload rBAR) --")
    for r in sorted(mix, key=lambda x: (x.get("mode") or "?", x.get("membar") if x.get("membar") is not None else -1)):
        print("BRAS %-7s membar=%s | tours=%s n_eval=%s viol=%s (%s%%) badp_total=%s badp_max=%s skips=%s" % (
            r.get("mode"), r.get("membar"), r.get("nmix"), r.get("n_eval"),
            r.get("viol"), r.get("viol_pct"), r.get("badp_total"), r.get("badp_max"), r.get("skips", 0)))
    if len(mix) > 1 and all(m.get("viol_pct") is not None for m in mix):
        best = min(mix, key=lambda m: m["viol_pct"])
        print("NOTE: bras le moins violeur = %s membar=%s (%s%%). Le MEMBAR=1 doit faire tomber le viol direct vers 0 ; un viol gtt-mixed>0 invaliderait le controle meme-chemin." % (best.get("mode"), best.get("membar"), best.get("viol_pct")))
print("-- geometrie effective --")
for k, v in geom.items():
    print(k, "|", "; ".join(v))
note = None
for f in files:
    try:
        j = json.load(open(f))
        note = j.get("geom_effective_note") or note
    except Exception:
        pass
if note: print("NOTE:", note)
