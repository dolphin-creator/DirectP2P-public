#!/usr/bin/env python3
"""Analyse appariée des six JSON 092721/092758, sans fusionner les périmètres."""
import json, sys, hashlib
from pathlib import Path

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent
files = sorted(root.glob('RESULTATS_*.json'))
by_tag = {'092721': [], '092758': []}
for f in files:
    j = json.loads(f.read_text())
    for tag in by_tag:
        if f.name.endswith('_' + tag + '.json'):
            by_tag[tag].append((f, j))
if [len(by_tag[t]) for t in by_tag] != [3, 3]:
    raise SystemExit('expected 3 JSON per tag, got %r' % {t: len(v) for t, v in by_tag.items()})

def mixed(j):
    s = j['series']['mixed']
    assert s['n'] == 64 and s['n_eval'] == 64 and s['viol'] == 0 and s['badp_total'] == 0
    assert s['mix_sum']['n'] == 64 and s['mix_sum']['viol'] == 0 and s['mix_sum']['badp'] == 0
    return j['pay'], s

gtt = {pay: s for f, j in by_tag['092721'] for pay, s in [mixed(j)]}
direct = {pay: s for f, j in by_tag['092758'] for pay, s in [mixed(j)]}
sizes = sorted(gtt)
assert sizes == [2640, 5120, 20480] and set(direct) == set(sizes)
rows = []
for pay in sizes:
    g, d = gtt[pay], direct[pay]
    rows.append({
        'pay': pay,
        'gtt_rt_us': g['rt_ack']['med'], 'direct_rt_us': d['rt_ack']['med'],
        'gtt_cadence_us': g['cadence']['med'], 'direct_cadence_us': d['cadence']['med'],
        'rt_ratio': g['rt_ack']['med'] / d['rt_ack']['med'],
        'cadence_ratio': g['cadence']['med'] / d['cadence']['med'],
        'direct_minus_gtt_us': g['rt_ack']['med'] - d['rt_ack']['med'],
        'gtt_n': g['n'], 'direct_n': d['n'], 'viol': g['viol'] + d['viol'],
        'badp': g['badp_total'] + d['badp_total'],
    })

def slope(values):
    # Endpoint slope in bytes/us; the three points are exactly collinear in this baseline.
    return (sizes[-1] - sizes[0]) / (values[-1] - values[0])

gvals = [r['gtt_rt_us'] for r in rows]
dvals = [r['direct_rt_us'] for r in rows]
sg, sd = slope(gvals), slope(dvals)
ig = gvals[0] - sizes[0] / sg
id_ = dvals[0] - sizes[0] / sd
theoretical = 16 * 8 / 8 * 128 / 130  # 16 GT/s, x8, 128b/130b, decimal GB/s
out = {
    'tags': {'gtt': '092721', 'direct': '092758'},
    'rows': rows,
    'slope': {
        'gtt_bytes_per_us': sg, 'direct_bytes_per_us': sd,
        'gtt_GB_s_decimal': sg / 1000, 'direct_GB_s_decimal': sd / 1000,
        'theoretical_128b130b_GB_s': theoretical,
        'fraction_of_theoretical': (sd / 1000) / theoretical,
    },
    'diagnostic_linear_intercept_us': {'gtt': ig, 'direct': id_},
    'caveat': 'rt_ack=source ready->ACK1; cadence includes ACK2/full validation/refill; slope is not pure PCIe bandwidth; intercept is not a physical limit.',
    'sha256': {f.name: hashlib.sha256(f.read_bytes()).hexdigest() for f in files},
}
(root / 'ANALYSIS.json').write_text(json.dumps(out, indent=2, ensure_ascii=False) + '\n')
print(json.dumps(out, indent=2, ensure_ascii=False))
