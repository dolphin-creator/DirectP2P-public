#!/usr/bin/env python3
# r22e_analyze.py — tableau final R22e J1-DIRECT depuis run_main.log + r22e_amd_j1_*.log.
# Horodatage : NV = %globaltimer (ns reels) calibre par paires CAL (gt,hote) émises
# par le PARTENAIRE (biais de detection epinglee identique a A1, annulation dans T —
# mecanisme r22d v2 ; la fenetre VRAM directe n'a aucune vue hote : GEM NO_CPU).
# T (us) = (instant recepteur hote A1) - (instant emetteur S converti en hote).
import re, sys, json, glob, os, statistics as st

def pctl(v,q):
    v=sorted(v)
    if not v: return None
    i=min(len(v)-1,int(len(v)*q)); return v[i]

def parse_nv(path):
    rings={}; cur=None
    for ln in open(path, errors='ignore'):
        m=re.match(r'=== BENCH J1 (SEQ|PIPE) ===',ln)
        if m: cur=m.group(1); rings.setdefault(cur,{'S':{},'E':{}}); continue
        m=re.match(r'V1 (\d+) (\d+) (\d+)',ln)
        if m and cur:
            t=int(m.group(1)); rings[cur]['S'][t]=int(m.group(2)); rings[cur]['E'][t]=int(m.group(3)); continue
    return rings

def parse_amd(path):
    f=open(path,errors='ignore'); first=f.readline()
    m0=re.search(r'seq=(\d)',first)
    if not m0: return None
    mode='SEQ' if m0.group(1)=='1' else 'PIPE'
    R={}; CAL=[]
    for ln in f:
        m=re.match(r'A1 (\d+) (\d+)',ln)
        if m: R[int(m.group(1))]=int(m.group(2)); continue
        m=re.match(r'CAL (\d+) (\d+) (\d+)',ln)
        if m: CAL.append((int(m.group(2)),int(m.group(3)))); continue
    return mode,CAL,R

def offN(cals):
    if not cals: return None
    offs=sorted(gt-hh for gt,hh in cals)
    return offs[len(offs)//2]

def main():
    pay=int(os.environ.get('R22E_PAY','8000'))
    per,nb=(70,20)
    if len(sys.argv)>2: per,nb=int(sys.argv[1]),int(sys.argv[2])
    burst=per; n_arg=per*nb
    rings=parse_nv('run_main.log')
    amd={}
    for p in glob.glob('r22e_amd_j1_*.log'):
        mode,CAL,R=parse_amd(p)
        amd[mode]=(CAL,R)
    rows=[]; js={}
    for mode in ('SEQ','PIPE'):
        rs=rings.get(mode)
        if not rs: continue
        CAL,R=amd.get(mode,([],{}))
        oN=offN(CAL)
        T=[]
        for t in sorted(set(rs['S'])&set(R)):
            if oN is None or rs['S'][t]==0: continue
            T.append((R[t]-(rs['S'][t]-oN))/1e3)   # A1 hote - poussee NV (hote)
        gbs=None
        if mode=='PIPE' and rs['E']:
            tt=sorted(rs['S']); span=rs['E'][tt[-1]]-rs['S'][tt[0]]
            if span>0: gbs=pay*len(tt)/span
        push=None
        if rs['E']:
            d=[(rs['E'][t]-rs['S'][t])/1e3 for t in rs['S'] if rs['E'][t]]
            push=round(st.median(d),2) if d else None
        rec={'jambe':'NVIDIA_to_AMD_DIRECT_VRAM','mode':mode,'n':len(T),
             'med_us':round(st.median(T),2) if T else None,
             'p05_us':round(pctl(T,0.05),2) if T else None,
             'p95_us':round(pctl(T,0.95),2) if T else None,
             'push_med_us':push,
             'n_cal':len(CAL),
             'gbs_wall':round(gbs,2) if gbs else None}
        rows.append(rec); js['J1_'+mode]=rec
    meta={}
    try: meta=json.load(open('RESULTATS_R22E_meta.json'))
    except Exception: pass
    safe_meta={k:v for k,v in meta.items() if k not in ('sgtDma0','win_va')}
    print("R22e J1-DIRECT  PAY=%d octets  N=%d BURST=%d  CHEMIN=%s placement=%s" %
          (pay,n_arg,burst,meta.get('chemin','?'),meta.get('placement','?')))
    print(f"{'jambe':16} {'mode':5} {'n':>5} {'med us':>8} {'p05':>7} {'p95':>7} {'push':>6} {'GB/s':>7}")
    for r in rows:
        print(f"{r['jambe']:16} {r['mode']:5} {r['n']:5} {str(r['med_us']):>8} {str(r['p05_us']):>7} {str(r['p95_us']):>7} {str(r['push_med_us']):>6} {str(r['gbs_wall']):>7}")
    print("Comparisons require caller-supplied historical metadata; no comparison values are baked into this analyzer.")
    with open('RESULTATS_R22E.json','w') as f:
        json.dump({'pay':pay,'n':n_arg,'burst':burst,'meta':safe_meta,'rows':rows},f,indent=1)
    print("ECRIT RESULTATS_R22E.json")

if __name__=='__main__': main()
