#!/usr/bin/env python3
# pb_run.py — kit P2PBAR : bench comparatif GTT vs DirectP2P-BAR, geometrie D1a.
# Adapted from Jonathan Boisson's internal DirectP2P GTT harness and direct-path experiments.
# Private source paths and deployment identifiers are intentionally excluded.
# dans les deux modes : CNTOUT=0x0 DONEW=0x8 PART=0x10000 PSTRIDE=0x11000
# ARMW=0x60000 TAGL=0x60008 CNTIN=0x60080 ACKW=0x600C0 RELAY=0x60100 (nouveau,
# forensique D1B) SRCF=0x70200 ; payload PARTSZ=32768 a PART.
# PB_MODE=gtt    : GEM GTT domains=0x2 + prime + import NV_OSDESC type4 (sans root)
# PB_MODE=direct : GEM VRAM domains=0x4 domain_flags=(1<<1) NO_CPU + prime +
#                  escape220 ioctl 220 (CAP_SYS_ADMIN). SENTINEL absente -> exit 6 ;
#                  status != 0 -> exit 7 PRIVILEGE_REQUIS (0x1b attendu sans root) —
#                  AUCUN REPLI GTT/host (verrou mission). Cleanup atexit complet.
# Series : SEQ (256 tours, ACK, d1a verbatim hors DEC), PIPE (d=1, 256 tours),
#          CHAIN (nouveau) : N tours en dependance via gates TAGL / echoes ACKW,
#          stamps %globaltimer + clock64 par tour, calibration cycles/ns ~200 us,
#          relay C/status a chaque tour dans WA+0x60100 lu+imprime par le partenaire.
# DeadLine PAR TOUR (lecon d1b4) + sortie symetrique + purge des mots de spin par
# ZWIN avant chaque serie. ctrl_t.numpy() APPELE SEULEMENT si le partenaire est sorti
# rc=0 (sinon le watchdog tinygrad 'CPU hang detected' gele tout — forensique via
# le log partenaire, mot relay).
# MIXED (11/12, decret P2PBAR-MIX) : mesure du TAUX DE VIOLATION — porte vue AVANT
# payload visible chez le recepteur. DEUX fenetres : W_A (porte, TOUJOURS GTT meme
# en mode direct : le signal part par la RAM hote) + W_D (payload : GTT en mode gtt
# = controle meme-chemin, VRAM NO_CPU rBAR en mode direct = payload natif).
# PCIe n'ordonne PAS les posted writes entre chemins distincts -> la porte (GTT)
# peut arriver avant le payload (BAR). Layout W_D DEDIE jamais partage avec W_A :
# PAYD=0x0000 (32768 o, mot u32(k)=(t<<16)^k), TAGLINE=0x07FF00 (16 o, derniere
# ecriture payload). Knob PB_MEMBAR=1 : membar.sys entre TAGLINE et porte (devrait
# ramener viol a 0). Knob PB_MIXN : tours (defaut 256). En mode direct, mixed
# tourne SEUL (PB_SERIES=mixed) : W_A y est GTT, incompatible avec chain/seq/pipe.
# Handshake : partenaire émet CNTIN=1 (demarrage) puis, par tour contigu t vu,
# lit TAGLINE+32 mots payload en atomics SYSTEM (HORS chemin de mesure) et akicke
# ACKW>=t ; NV attend l'ack avant le tour t+1 (la metrique est le viol, pas la
# cadence). Sauts de porte = latence de detection, hors metrique, comptes separement.
import os, sys, re, json, time, ctypes, subprocess, statistics
os.environ.setdefault("DEV", "NV")
os.environ["CACHELEVEL"] = "0"   # cache disque tinygrad = cubins d'autrui (VA perimees)
if os.environ.get("DP2P_TINYGRAD_PATH"):
    sys.path.insert(0, os.environ["DP2P_TINYGRAD_PATH"])

BASE = os.environ.get("DP2P_WORKDIR", ".")
PROG = BASE + "/PROGRESS_KIT.log"
RES  = BASE + "/" + os.environ.get("PB_OUT", "RESULTATS_P2PBAR_KIT.json")
NVCC = os.environ.get("NVCC", "nvcc")

MODE   = os.environ.get("PB_MODE", "gtt").strip().lower()
SERIES = os.environ.get("PB_SERIES", "chain,seq,pipe")
NCHAIN = int(os.environ.get("PB_N", "128"))          # CHAIN : 128/256/512/1024
NSEQ   = int(os.environ.get("PB_SEQN", "256"))       # SEQ/PIPE
NMIX   = int(os.environ.get("PB_MIXN", "256"))       # MIXED : tours
MEMBAR = 1 if os.environ.get("PB_MEMBAR", "0").strip() == "1" else 0   # knob membar.sys porte
PAY    = int(os.environ.get("PB_PAY", "32768"))      # payload depot a PART
DL_T   = int(os.environ.get("PB_DL_T_NS", "2000000000"))   # deadline PAR TOUR 2 s
NMAX   = 2048
AMD_BDF = os.environ.get("DP2P_AMD_BDF", "")
NV_BDF = os.environ.get("DP2P_NV_BDF", "")
RENDER  = ("/dev/dri/by-path/pci-%s-render" % AMD_BDF) if AMD_BDF else ""
WA_SZ = 0x80000; WB_SZ = 0x40000; WD_SZ = 0x80000
CNTOUT, DONEW, PART, PSTRIDE = 0x0000, 0x0008, 0x10000, 0x11000
ARMW, TAGL, CNTIN, ACKW, RELAY = 0x60000, 0x60008, 0x60080, 0x600C0, 0x60100
SRCF = 0x70200
ACT  = 0x10000
PAYD, TAGLINE_D = 0x0, 0x7FF00   # layout W_D DEDIE (jamais partage avec W_A)
GEOM_EFF = {}      # geometrie effective observee a l'injection (meta obligatoire)
ORDER  = [s.strip() for s in SERIES.split(",") if s.strip()]
MIXED  = "mixed" in ORDER

if MODE not in ("gtt", "direct"):
    print("PB_MODE=%r invalide (gtt|direct)" % MODE); sys.exit(1)
if not AMD_BDF and "--dumpcu" not in sys.argv and not os.environ.get("PB_DUMPCU_DIR"):
    print("Set DP2P_AMD_BDF to the AMD PCI BDF before running this bench"); sys.exit(2)
if PAY != 32768:
    print("PB_PAY doit rester 32768 (geometry D1a scellee) — recu %d" % PAY); sys.exit(1)
if MIXED and MODE == "direct" and any(s in ("seq", "pipe", "chain") for s in ORDER):
    print("mixed exige la porte W_A en GTT : en mode direct il tourne SEUL "
          "(PB_SERIES=mixed — porte GTT + payload VRAM natif). Sequencer les runs. ABORT.")
    sys.exit(1)
WA_IS_GTT = (MODE == "gtt") or MIXED   # MIXED : porte TOUJOURS GTT (scenario moteur)

def note(msg):
    line = time.strftime("%H:%M:%S ") + msg
    with open(PROG, "a") as f: f.write(line + "\n")
    print(line, flush=True)

HEALTH_URL = os.environ.get("DP2P_HEALTH_URL", "")
def prodcode():
    if not HEALTH_URL:
        return "disabled"
    try:
        return subprocess.run(["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}", HEALTH_URL],
                              capture_output=True, text=True, timeout=10).stdout
    except Exception as e: return "ERR:%s" % e

def nvstate():
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=pstate,clocks.sm,clocks.mem,pcie.link.gen.current,pcie.link.width.current",
                              "--format=csv,noheader"], capture_output=True, text=True, timeout=10).stdout.strip()
    except Exception as e: out = "ERR %s" % e
    try:
        if not NV_BDF: raise OSError("DP2P_NV_BDF is not set")
        ls = open("/sys/bus/pci/devices/%s/current_link_speed" % NV_BDF).read().strip()
        lw = open("/sys/bus/pci/devices/%s/current_link_width" % NV_BDF).read().strip()
    except Exception: ls, lw = "?", "?"
    return "nv[%s] lnkNV=%sx%s" % (out, ls, lw)

note("PB setup MODE=%s SERIES=%s NCHAIN=%d NSEQ=%d PAY=%d DL_T=%dns" % (MODE, SERIES, NCHAIN, NSEQ, PAY, DL_T))

# ---------- corps CUDA (nvcc -ptx sm_86) ----------
CU_COMMON = r"""
typedef unsigned u32; typedef unsigned long long u64; typedef int i32;
__device__ __forceinline__ u64 gt(){ u64 v; asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(v)); return v; }
__device__ __forceinline__ u64 clk(){ u64 v; asm volatile("mov.u64 %0, %%clock64;" : "=l"(v)); return v; }
__device__ __forceinline__ void st_wt8(u64 a, u64 v){ asm volatile("st.global.wt.v2.u32 [%0], {%1, %2};" :: "l"(a),"r"((u32)v),"r"((u32)(v>>32)) : "memory"); }
__device__ __forceinline__ u64 ldcv8(u64 p){ u64 v; asm volatile("ld.global.cv.u64 %0, [%1];" : "=l"(v) : "l"(p) : "memory"); return v; }
__device__ __forceinline__ void st_u64(u64 p, u64 v){ asm volatile("st.global.u64 [%0], %1;" :: "l"(p),"l"(v) : "memory"); }
__device__ __forceinline__ void inv_l2(u64 p){ asm volatile("discard.global.L2 [%0], 128; membar.gl;" :: "l"(p & ~127ull) : "memory"); }
__device__ __forceinline__ u64 poll8(u64 p){ inv_l2(p); return ldcv8(p); }
"""

# SEQ/PIPE : fork CU_CHAIN de d1a (DEC retire ; DL PAR TOUR ; RELAY a chaque tour)
CU_SEQPIPE = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;                 // un seul CTA de travail (E_128_32 scelle)
  const u32 tid = threadIdx.x, T = __BX__;
  const u64 WB=(u64)__WB__, WA=(u64)__WA__, CTRL=(u64)__CTRL__;
  const u64 RS=(u64)__RS__, R0=(u64)__R0__, R1=(u64)__R1__, RA=(u64)__RA__;
  volatile u32* C=(volatile u32*)CTRL;
  if (tid==0){ C[0]=0xC0FFEE53u; C[1]=0u; }
  u64 TAG = ldcv8(WA + __TAGL__);
  __syncthreads();
  if (TAG == 0xFFFFFFFEull){ if (tid==0) C[1]=3u; return; }        // prewarm
  u64 t0=gt();
  if (tid==0){
    for(;;){ if (poll8(WA + __ARMW__)==TAG) break;
      if (gt()-t0 > __DLARM__){ C[1]=5u; st_u64(WA+__RELAY__, (0ull<<32)|(5ull<<8)|5ull); break; } }
  }
  __syncthreads(); if (C[1]) return;
  u64 acc=0;
  const u32 nwu8 = __PARTSZ__ >> 3;
  for (u32 t=1;t<=__N__;t++){
    u64 ta = gt();                                                 // DL PAR TOUR (lecon d1b4)
    if (tid==0){ C[2]=t; C[3]=1u; }
    if (tid==0){
      for(;;){ if (poll8(WA + __CNTIN__) >= (u64)t) break;
        if (gt()-ta > __DL__){ C[1]=2u; C[3]=9u; st_u64(WA+__RELAY__, ((u64)t<<32)|(9ull<<8)|2ull); break; } }
      if (!C[1]){ u64 gs=gt(); C[3]=2u;
        st_u64(RS + 8ull*(t-1), gs); st_wt8(WA + __DONEW__, (u64)t); }
    }
    __syncthreads(); if (C[1]) return;
    { const u64* act=(const u64*)(WA + __SRCFA__);                 // consomme act 10 240 o (protocole d1a)
      for (u32 i=tid;i<1280;i+=T) acc ^= act[i]; }
    if (tid==0) st_u64(R0 + 8ull*(t-1), gt());
    if (tid==0) C[3]=3u;
    { u64 pb = WA + __PART__ + ((t&3)*__PSTRIDE__);
      for (u32 i=tid;i<nwu8;i+=T){ u64 v=0xA500000000000000ull | ((u64)(t&0xFFFFF)<<20) | (u64)(i&0xFFFFF);
        st_u64(pb + 8ull*i, v); } }
    asm volatile("membar.sys;");
    __syncthreads();
    if (tid==0){
      u64 ge=gt(); st_u64(R1 + 8ull*(t-1), ge);
      st_wt8(WA + __CNTOUT__, (u64)t);
      st_u64(WA + __RELAY__, ((u64)t<<32)|((u64)C[3]<<8)|0ull);   // RELAY a chaque tour (D1B)
      if (__SEQ__){
        if (tid==0){ C[3]=5u; u64 ta2=gt();
          for(;;){ if (poll8(WA + __ACKW__) >= (u64)t) break;
            if (gt()-ta2 > __DL__){ C[1]=4u; C[5]=t; st_u64(WA+__RELAY__, ((u64)t<<32)|(5ull<<8)|4ull); break; } }
          if (!C[1]) st_u64(RA + 8ull*(t-1), gt()); }
      }
    }
    __syncthreads(); if (C[1]) return;
  }
  if (tid==0){ C[1]=3u; st_u64(WA+__RELAY__, ((u64)__N__<<32)|(7ull<<8)|3ull); }
  return;
}
"""

# CHAIN (nouveau) : N tours en chaine dependante. gate_i (8 o, TAGL) -> echo_i
# (8 o, ACKW, NON-ATOMIC cote partenaire) -> word_i = echo_i+1 -> gate_{i+1}.
# membar.sys UNIQUEMENT apres gate_1 (une fois par chaine). Lecture echo :
# gtt : discard.global.L2+membar.gl+ld.cv par tour ; direct : ld.global.cv seul.
CU_CHAIN = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;
  const u32 tid = threadIdx.x;
  const u64 WA=(u64)__WA__, CTRL=(u64)__CTRL__;
  const u64 RS=(u64)__RS__, RE=(u64)__RE__, CS=(u64)__CS__, CE=(u64)__CE__, CALR=(u64)__CALR__;
  volatile u32* C=(volatile u32*)CTRL;
  if (tid==0){ C[0]=0xC0FFEE53u; C[1]=0u; }
  u64 G0 = ldcv8(WA + __TAGL__);
  __syncthreads();
  if (G0 == 0xFFFFFFFEull){ if (tid==0) C[1]=3u; return; }          // prewarm
  if (tid==0){                                                      // calibration ~200 us (hors mesure)
    u64 c0=clk(); u64 gA=gt();
    u64 tb=gt(); while (gt()-tb < 200000ull){ }
    u64 c1=clk(); u64 gB=gt();
    st_u64(CALR+0, gA); st_u64(CALR+8, gB); st_u64(CALR+16, c0); st_u64(CALR+24, c1);
    C[4]=(u32)((c1-c0)/200ull);                                     // ~cycles/us (log)
  }
  if (tid != 0) return;                                             // chaine mono-fil CTA0 tid0
  u64 prev=0ull, gv=1ull;
  for (u64 i=1;i<=__N__;i++){
    u64 ta=gt();                                                    // DL PAR TOUR
    st_wt8(WA + __TAGL__, gv);
    if (i==1) asm volatile("membar.sys;");                          // UNE fois par chaine
    C[2]=(u32)i; C[3]=1u;
    st_u64(WA + __RELAY__, (i<<32)|(1ull<<8)|0ull);
    u64 gs=gt(); st_u64(RS + 8ull*(i-1), gs);
    u64 cs=clk(); st_u64(CS + 8ull*(i-1), cs);
    C[3]=2u;
    u64 e=0ull;
    if (__GTT__){
      // backoff discard possible (PB_DISCARD_EVERY) si livelock discard/atomic (S4)
      for(;;){ if ((i % __DEVEVERY__) == 0) inv_l2(WA + __ACKW__); e=ldcv8(WA + __ACKW__);
        if (e > prev) break;
        if (gt()-ta > __DL__){ C[1]=2u; st_u64(WA+__RELAY__, (i<<32)|(2ull<<8)|2ull); return; } }
    } else {
      for(;;){ e=ldcv8(WA + __ACKW__);
        if (e > prev) break;
        if (gt()-ta > __DL__){ C[1]=2u; st_u64(WA+__RELAY__, (i<<32)|(2ull<<8)|2ull); return; } }
    }
    u64 ge=gt(); st_u64(RE + 8ull*(i-1), ge);
    u64 ce=clk(); st_u64(CE + 8ull*(i-1), ce);
    u64 word=e+1ull;                                                // word_i = echo_i+1 (dependance)
    gv = word - 1ull;                                               // gate_{i+1} depend de l'echo
    prev = e;
    C[3]=3u;
    st_u64(WA + __RELAY__, (i<<32)|(3ull<<8)|0ull);
  }
  C[1]=3u;
  st_u64(WA + __RELAY__, ((u64)__N__<<32)|(7ull<<8)|3ull);
  return;
}
"""

# MIXED (decret 11/12) : W_A = porte (GTT dans les deux modes), W_D = payload dedie.
# Par tour t : 8192 mots u32 (t<<16)^k en 2048 st.wt.v4 (32768 o = PAY scelle ; le
# brief disait "8000 vecteurs" — 2048 v4 est l'arithmetique forcee de 32768 o) puis
# TAGLINE 16 o {0xA5A50000|t, t, ~t, t} (DERNIERE ecriture payload, apres syncthreads),
# puis si __MEMBAR__ membar.sys, puis PORTE st.wt8(WA+ARMW, t). tid0 attend ensuite
# ACKW>=t (partenaire evalue puis akicke) avant le tour suivant : la metrique est le
# viol, pas la cadence ; l'serialization evite que le tour t+1 ecrase le payload
# pendant l'evaluation du tour t (faux positifs). DL par tour + RELAY a chaque tour.
CU_MIXED = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;                 // un seul CTA (fork maxntid=32)
  const u32 tid = threadIdx.x, T = __BX__;
  const u64 WA=(u64)__WA__, WD=(u64)__WD__, CTRL=(u64)__CTRL__;
  const u64 RS=(u64)__RS__, R0=(u64)__R0__;
  volatile u32* C=(volatile u32*)CTRL;
  if (tid==0){ C[0]=0xC0FFEE53u; C[1]=0u; }
  u64 TAG = ldcv8(WA + __TAGL__);
  __syncthreads();
  if (TAG == 0xFFFFFFFEull){ if (tid==0) C[1]=3u; return; }         // prewarm
  u64 t0=gt();
  if (tid==0){                                                      // start partenaire (CNTIN=1)
    for(;;){ if (poll8(WA + __CNTIN__) >= 1ull) break;
      if (gt()-t0 > __DLARM__){ C[1]=5u; st_u64(WA+__RELAY__, (5ull<<8)|5ull); break; } }
  }
  __syncthreads(); if (C[1]) return;
  const u32 NV4 = __PARTSZ__ >> 4;                                  // 2048 vecteurs v4.u32 = 32768 o
  for (u32 t=1;t<=__N__;t++){
    u64 ta = gt();                                                  // DL PAR TOUR
    if (tid==0){ C[2]=t; C[3]=1u; st_u64(RS + 8ull*(t-1), ta); }
    { const u32 b=(u32)(t<<16);                                     // payload : mot(k)=(t<<16)^k
      for (u32 i=tid;i<NV4;i+=T){ const u32 k=(i<<2);
        asm volatile("st.global.wt.v4.u32 [%0], {%1,%2,%3,%4};" :: "l"(WD + __PAYD__ + 16ull*i),
          "r"(b^(k+0)),"r"(b^(k+1)),"r"(b^(k+2)),"r"(b^(k+3)) : "memory"); } }
    __syncthreads();                                                // TAGLINE = derniere ecriture payload
    if (tid==0){
      asm volatile("st.global.wt.v4.u32 [%0], {%1,%2,%3,%4};" :: "l"(WD + __TAGLINE__),
        "r"(0xA5A50000u|t),"r"(t),"r"(~t),"r"(t) : "memory");       // TAGLINE 16 o
      if (__MEMBAR__) asm volatile("membar.sys;");                  // knob PB_MEMBAR (avant porte)
      st_wt8(WA + __ARMW__, (u64)t);                                // PORTE (W_A = GTT, autre chemin)
      st_u64(WA + __RELAY__, ((u64)t<<32)|(2ull<<8)|0ull);
      C[3]=2u;
      u64 ta2=gt();
      for(;;){ if (poll8(WA + __ACKW__) >= (u64)t) break;
        if (gt()-ta2 > __DL__){ C[1]=4u; C[5]=t; st_u64(WA+__RELAY__, ((u64)t<<32)|(5ull<<8)|4ull); break; } }
      if (!C[1]){ st_u64(R0 + 8ull*(t-1), gt()); C[3]=3u; }
    }
    __syncthreads(); if (C[1]) return;
  }
  if (tid==0){ C[1]=3u; st_u64(WA+__RELAY__, ((u64)__N__<<32)|(7ull<<8)|3ull); }
  return;
}
"""

# ZWIN : purge/heat de la fenetre + SRC + TAG (fork d1a CU_ZWIN, memes offsets)
CU_ZWIN = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;
  const u32 tid = threadIdx.x, T = __BX__;
  const u64 WA=(u64)__WA__, WD=(u64)__WD__, CTRL=(u64)__CTRL__;
  volatile u32* C=(volatile u32*)CTRL;
  if (tid==0){ C[0]=0xC0FFEE51u; C[1]=0u; }
  __syncthreads();
  for (u32 r=0;r<__ROUNDS__;r++){
    u64 v = (r==0) ? 0ull : (0x5A000000ull + r);
    for (u32 i=tid;i<0x10000ull;i+=T) st_wt8(WA + 8ull*i, v);       // purge/heat W_A entier (reset mots spin)
    asm volatile("membar.sys;");
  }
  if (__WD__ != 0){                                                 // MIXED : purge W_D entiere (PAYD+TAGLINE+queue)
    for (u32 i=tid;i<0x10000ull;i+=T) st_wt8(WD + 8ull*i, 0ull);
    asm volatile("membar.sys;");
  }
  if (__SRC__ != 0){
    for (u32 i=tid;i<1280ull;i+=T){
      u64 v = (i&1) ? (0x71A500000000ull ^ (u64)(i>>1)) : (0x3C150000ull | (u64)(i>>1));
      st_wt8(WA + __SRCF__ + 8ull*i, v); }
    asm volatile("membar.sys;");
  }
  if (tid==0 && __TAG__ != 0){ st_wt8(WA + __TAGLOC__, (u64)__TAG__); }
  asm volatile("membar.sys;");
  __syncthreads();
  if (tid==0) C[1]=3u;
  return;
}
"""

def fill(tpl, kv):
    s = tpl
    for k, v in kv.items(): s = s.replace(k, str(v))
    return s

# ---------- pre-sec PTX (build) : emet les CUs avec VA bidon, nvcc les compile ----------
if "--dumpcu" in sys.argv:
    out = os.environ.get("PB_DUMPCU_DIR", BASE)
    d = {"__BX__": 32, "__WB__": "0xdead0000", "__WA__": "0xbeef0000", "__CTRL__": "0xcafe0000",
         "__RS__": "0x1000", "__R0__": "0x2000", "__R1__": "0x3000", "__RA__": "0x4000",
         "__RE__": "0x5000", "__CS__": "0x6000", "__CE__": "0x7000", "__CALR__": "0x8000",
         "__N__": 256, "__PARTSZ__": PAY, "__SEQ__": 1, "__DL__": DL_T, "__DLARM__": 60000000000,
         "__GTT__": 1, "__SRCFA__": "0x%x" % SRCF, "__CNTIN__": CNTIN, "__ACKW__": ACKW,
         "__ARMW__": ARMW, "__TAGL__": TAGL, "__RELAY__": RELAY, "__PART__": PART,
         "__PSTRIDE__": PSTRIDE, "__DONEW__": DONEW, "__CNTOUT__": CNTOUT,
         "__ROUNDS__": 1, "__TAG__": 1, "__SRC__": 1, "__SRCF__": "0x%x" % SRCF, "__TAGLOC__": TAGL,
         "__DEVEVERY__": 1, "__WD__": "0", "__PAYD__": PAYD, "__TAGLINE__": "0x%x" % TAGLINE_D,
         "__MEMBAR__": 0}
    open(out + "/precheck_seqpipe.cu", "w").write(fill(CU_SEQPIPE, d))
    d2 = dict(d); d2["__N__"] = 128; d2["__GTT__"] = 0
    open(out + "/precheck_chain.cu", "w").write(fill(CU_CHAIN, d2))
    open(out + "/precheck_zwin.cu", "w").write(fill(CU_ZWIN, d))
    dm = dict(d); dm["__WD__"] = "0xf00d0000"; dm["__N__"] = 256; dm["__MEMBAR__"] = 1
    open(out + "/precheck_mixed.cu", "w").write(fill(CU_MIXED, dm))
    print("DUMPCU_OK")
    sys.exit(0)

if os.environ.get("PB_DRY") == "1" and MODE == "gtt":
    print("PB_READY mode=gtt series=%s (dry : aucune fenetre, aucun GPU)" % SERIES, flush=True)
    sys.exit(0)

# ---------- 1) fenetre (mode gtt : sans root ; mode direct : GEM VRAM NO_CPU) ----------
import fcntl
def iowr(size, nr): return (3 << 30) | (size << 16) | (ord("d") << 8) | nr
class GEM_IN(ctypes.Structure):
    _fields_ = [("bo_size", ctypes.c_uint64), ("alignment", ctypes.c_uint64),
                ("domains", ctypes.c_uint64), ("domain_flags", ctypes.c_uint64)]
class GEM_OUT(ctypes.Union): _fields_ = [("handle", ctypes.c_uint32), ("pad", ctypes.c_uint32)]
class GEM(ctypes.Union): _fields_ = [("in_", GEM_IN), ("out", GEM_OUT)]
class PRIME(ctypes.Structure): _fields_ = [("handle", ctypes.c_uint32), ("flags", ctypes.c_uint32), ("fd", ctypes.c_uint32)]
def sysinfo():
    out = {}
    for k in ("mem_info_vram_used", "mem_info_gtt_used"):
        try: out[k] = int(open("/sys/bus/pci/devices/%s/%s" % (AMD_BDF, k)).read().strip())
        except Exception: out[k] = -1
    return out

m0 = sysinfo()
fd_drm = os.open(RENDER, os.O_RDWR | os.O_CLOEXEC)
def gem_prime(size, gtt):
    # gtt : GTT force (d1a/x52) ; sinon VRAM forcee + NO_CPU (r22e). Prime fd des
    # que l'objet existe — le partenaire KFD et l'import NV partagent le meme fd.
    g = GEM()
    g.in_ = GEM_IN(size, 0x1000, 0x2, 0) if gtt else GEM_IN(size, 0x1000, 0x4, (1 << 1))
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(GEM), 0x40), g)
    h = g.out.handle
    pr = PRIME(h, 0, -1)
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(PRIME), 0x2d), pr)
    return h, pr.fd
gem_h, fdA = gem_prime(WA_SZ, WA_IS_GTT)     # W_A : GTT si mode gtt OU mixed (porte GTT)
gem_hD, fdD = -1, -1
if MIXED:
    # W_D payload : GTT en mode gtt (controle meme-chemin), VRAM NO_CPU en direct
    gem_hD, fdD = gem_prime(WD_SZ, MODE == "gtt")
m1 = sysinfo()
note("AMD GEM mode=%s wa_gtt=%s handle=%d prime_fd=%d wd_handle=%d wd_fd=%d delta=%s" %
     (MODE, WA_IS_GTT, gem_h, fdA, gem_hD, fdD, {k: m1[k]-m0[k] for k in m1}))

from tinygrad import Device
import tinygrad.runtime.ops_nv as onv
d = Device["NV"]; ng = onv.nv_gpu; iface = d.iface
# PIEGE : le renderer se choisi a la PREMIERE compilation — rendre PTXRenderer
# unique AVANT tout realize qui compile (sinon CUDACompiler et hook jamais appele).
from tinygrad.renderer.ptx import PTXRenderer
onv.NVDevice.renderers = [PTXRenderer]

def map46(hMem, va_try, length):
    flags = (ng.NVOS46_FLAGS_PAGE_SIZE_4KB << 8) | (ng.NVOS46_FLAGS_CACHE_SNOOP_ENABLE << 4) | (ng.NVOS46_FLAGS_DMA_OFFSET_FIXED_TRUE << 15)
    q = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                             offset=0, length=length, flags=flags, dmaOffset=va_try)
    onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q)
    if q.status != 0: raise RuntimeError("map46 st=0x%x" % q.status)
    return q.dmaOffset
def uvm_map(hMem, va, length):
    iface.uvm(ng.UVM_CREATE_EXTERNAL_RANGE, ng.UVM_CREATE_EXTERNAL_RANGE_PARAMS(base=va, length=length))
    attrs = (ng.UvmGpuMappingAttributes * 256)(ng.UvmGpuMappingAttributes(gpuUuid=iface.gpu_uuid, gpuMappingType=1))
    iface.uvm(ng.UVM_MAP_EXTERNAL_ALLOCATION, ng.UVM_MAP_EXTERNAL_ALLOCATION_PARAMS(base=va, length=length,
        rmCtrlFd=iface.fd_ctl.fd, hClient=iface.root, hMemory=hMem, gpuAttributesCount=1, perGpuAttributes=attrs, mapped_gpu_ids=[iface.gpu_uuid]))

SGT = {}; SGT_D = {}; VROBJS = []     # objets escapes (cleanup loopatif, cf x51v_cleanup)
class NV_OSDESC(ctypes.Structure):
    _fields_ = [("type", ctypes.c_uint32), ("flags", ctypes.c_uint32), ("attr", ctypes.c_uint32), ("attr2", ctypes.c_uint32),
                ("descriptor", ctypes.c_uint64), ("limit", ctypes.c_uint64), ("descriptorType", ctypes.c_uint32), ("tag", ctypes.c_uint32)]
def import_gtt(fdwin, size, who):
    o = NV_OSDESC(); o.attr = (3 << 25) | (1 << 27); o.descriptor = fdwin; o.limit = size - 1; o.descriptorType = 4
    hOsW = iface.rm_alloc(d.nvdevice, 0x0071, o)
    va = map46(hOsW, iface._alloc_gpu_vaddr(size, alignment=0x1000), size); uvm_map(hOsW, va, size)
    note("%s GTT importee (OSDESC type4) VA=0x%x" % (who, va))
    return va
class X51ESC(ctypes.Structure):  # nv_ioctl_x51_import_dmabuf_t (public X51 patch)
    _fields_ = [("fd", ctypes.c_int32), ("op", ctypes.c_uint32), ("deviceId", ctypes.c_uint32),
                ("hClient", ctypes.c_uint32), ("hDevice", ctypes.c_uint32), ("hVaspace", ctypes.c_uint32),
                ("mapOffset", ctypes.c_uint64), ("mapLength", ctypes.c_uint64),
                ("hOsMemKernel", ctypes.c_uint32), ("hOsMemUser", ctypes.c_uint32),
                ("dmaOffset", ctypes.c_uint64), ("importedSize", ctypes.c_uint64),
                ("sgtDma0", ctypes.c_uint64), ("sgtHasPages", ctypes.c_uint32), ("sgtNents", ctypes.c_uint32),
                ("status", ctypes.c_int32)]
SENTINEL = 0x7E7E7E7E
def import_escape(fdwin, size, who):
    # import direct dmabuf AMD -> addresse GPU NVIDIA via escape220 (CAP_SYS_ADMIN).
    # status != 0 -> exit 7 fail-loud (0x1b attendu sans root) ; AUCUN REPLI GTT/host.
    gid = iface.gpus_info[iface.device_id].gpu_id
    xp = X51ESC(); xp.fd = fdwin; xp.op = 0; xp.deviceId = gid; xp.hClient = iface.root
    xp.hDevice = d.nvdevice; xp.hVaspace = 0; xp.mapOffset = 0; xp.mapLength = 0; xp.status = SENTINEL
    note("escape220 %s: fd_dev=/dev/nvidia%d gpu_id=0x%x hClient=0x%x hDevice=0x%x" % (who, iface.gpu_minor, gid, iface.root, d.nvdevice))
    try:
        onv.nv_iowr(iface.fd_dev, 220, xp)
    except OSError as e:
        note("escape ioctl OSError: %s" % e)
    st = xp.status & 0xffffffff
    note("escape rc %s: status=0x%08x (sentinelle 0x%08x) hKern=0x%x sgt0=0x%x hasPages=%d nents=%d" %
         (who, st, SENTINEL, xp.hOsMemKernel, xp.sgtDma0, xp.sgtHasPages, xp.sgtNents))
    if st == SENTINEL:
        print("VERDICT: ESCAPE_ABSENT (struct/pilote non alignes) — AUCUN REPLI", flush=True)
        sys.exit(6)
    if st != 0:
        print("PRIVILEGE_REQUIS: escape220 status=0x%x%s — CAP_SYS_ADMIN requis, AUCUN repli GTT/host. "
              "Seance root reservee (PB_ROOT.sh, voir P2PBAR_ROOT_RUNBOOK.md)." %
              (st, " (0x1b=EACCES/INSUFFICIENT_PERMISSIONS)" if st == 0x1b else ""), flush=True)
        note("SMOKE FAIL-LOUD : PRIVILEGE_REQUIS status=0x%x — le kit ne mesure RIEN sans seance root" % st)
        sys.exit(7)
    hOs, hOsKern = xp.hOsMemUser, xp.hOsMemKernel
    placement = "VRAM_rBAR" if xp.sgtHasPages == 0 else "GTT_pages"
    sgt = dict(who=who, sgtDma0=hex(xp.sgtDma0), sgtHasPages=xp.sgtHasPages, sgtNents=xp.sgtNents, placement=placement)
    print("SGT_DMA0=0x%x PLACEMENT=%s (%s)" % (xp.sgtDma0, placement, who), flush=True)
    reg = None
    try:
        r = subprocess.run(["lspci", "-vv", "-s", AMD_BDF], capture_output=True, text=True, timeout=15)
        m = re.search(r"Region 0: Memory at ([0-9a-f]+).*?\[size=(\d+)([GMK])", r.stdout)
        if m:
            base = int(m.group(1), 16); size_r = int(m.group(2)) * {"G": 1 << 30, "M": 1 << 20, "K": 1 << 10}[m.group(3)]
            reg = (base, size_r)
    except Exception as e:
        note("lspci aperture KO: %s" % e)
    if reg and reg[0] <= xp.sgtDma0 < reg[0] + reg[1] and placement == "VRAM_rBAR":
        print("SGT_CHECK=OK (sgtDma0 dans BAR0 [%x..%x) = VRAM directe prouvee) %s" % (reg[0], reg[1], who), flush=True)
        sgt["aperture_ok"] = True
    else:
        print("SGT_CHECK=KO (placement=%s sgtDma0=0x%x reg=%s) — pas de VRAM directe, ABORT (aucun repli)" %
              (placement, xp.sgtDma0, hex(reg[0]) if reg else "?"), flush=True)
        sys.exit(9)
    va = map46(hOs, iface._alloc_gpu_vaddr(size, alignment=0x1000), size)
    try:
        uvm_map(hOs, va, size); uvm_ok = "+UVM"
    except Exception as e:
        uvm_ok = "(UVM KO %s)" % e
    print("WIN_VA=0x%x VIA=escape220+map46%s (%s)" % (va, uvm_ok, who), flush=True)
    VROBJS.append(dict(hOs=hOs, hOsKern=hOsKern, va=va, size=size, gid=gid))
    return va, sgt

if WA_IS_GTT:
    wa_va = import_gtt(fdA, WA_SZ, "W_A")
else:
    wa_va, SGT = import_escape(fdA, WA_SZ, "W_A")
wd_va = None
if MIXED:
    if MODE == "gtt":
        wd_va = import_gtt(fdD, WD_SZ, "W_D")
    else:
        wd_va, SGT_D = import_escape(fdD, WD_SZ, "W_D")

if MODE == "direct":
    CLEANED = [False]
    def x51v_cleanup():
        # MIXED 11/12 : NVOS47 + FREE + op=1 RELEASE pour CHAQUE objet escape (W_A
        # et/ou W_D — VROBJS est la liste de tous), pas seulement le premier.
        if CLEANED[0]: return
        CLEANED[0] = True
        for ob in VROBJS:
            try:
                q = ng.NVOS47_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem,
                                         hMemory=ob["hOs"], flags=0, dmaOffset=ob["va"], size=ob["size"])
                onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_UNMAP_MEMORY_DMA, q)
                note("cleanup: NVOS47 st=0x%x hOs=0x%x" % (q.status, ob["hOs"]))
            except Exception as e: note("cleanup NVOS47 KO: %s" % e)
            try:
                f = ng.NVOS00_PARAMETERS(hRoot=iface.root, hObjectParent=d.nvdevice, hObjectOld=ob["hOs"])
                onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_FREE, f)
                note("cleanup: FREE dup st=0x%x hOs=0x%x" % (f.status, ob["hOs"]))
            except Exception as e: note("cleanup FREE KO: %s" % e)
            try:
                rp = X51ESC(); rp.fd = -1; rp.op = 1; rp.deviceId = ob["gid"]; rp.hClient = iface.root
                rp.hDevice = d.nvdevice; rp.hOsMemKernel = ob["hOsKern"]; rp.status = SENTINEL
                onv.nv_iowr(iface.fd_dev, 220, rp)
                note("cleanup: RELEASE op=1 status=0x%x hKern=0x%x" % (rp.status & 0xffffffff, ob["hOsKern"]))
            except Exception as e: note("cleanup RELEASE KO: %s" % e)
    def close_prime_fds():
        # piege P2PDUAL : fermer les fd d'import a chaque run (KFD MAP errno=22
        # sur runs consecutifs sinon). MIXED : fermer AUSSI fdD (2e prime AMD).
        for _f in (fdA, globals().get("fdB", -1), fdD):
            try:
                if _f >= 0: os.close(_f)
            except OSError: pass
    import atexit
    atexit.register(x51v_cleanup)
    atexit.register(close_prime_fds)

# W_B FB-NVIDIA (poussee act du partenaire, mode SEQ/PIPE) — d1a verbatim
attr2 = (1 << 2) | 8
fl = ng.NVOS32_ALLOC_FLAGS_MAP_NOT_REQUIRED | ng.NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED \
   | ng.NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE | ng.NVOS32_ALLOC_FLAGS_IGNORE_BANK_PLACEMENT \
   | ng.NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM
ap = ng.NV_MEMORY_ALLOCATION_PARAMS(owner=iface.root, alignment=0x1000, offset=0, limit=WB_SZ - 1,
                                    format=6, size=WB_SZ, type=ng.NVOS32_TYPE_IMAGE, attr=0, attr2=attr2, flags=fl)
hMemB = iface.rm_alloc(d.nvdevice, ng.NV1_MEMORY_USER, ap)
wb_va = map46(hMemB, iface._alloc_gpu_vaddr(WB_SZ, alignment=0x1000), WB_SZ); uvm_map(hMemB, wb_va, WB_SZ)
class NV_EXPORT(ctypes.Structure):
    _fields_ = [("fd", ctypes.c_int32), ("hClient", ctypes.c_uint32), ("totalObjects", ctypes.c_uint32), ("numObjects", ctypes.c_uint32),
                ("index", ctypes.c_uint32), ("totalSize", ctypes.c_uint64), ("mappingType", ctypes.c_uint8), ("bAllowMmap", ctypes.c_uint8),
                ("handles", ctypes.c_uint32 * 128), ("offsets", ctypes.c_uint64 * 128), ("sizes", ctypes.c_uint64 * 128), ("status", ctypes.c_uint32)]
e = NV_EXPORT(); e.fd = -1; e.hClient = iface.root; e.totalObjects = 1; e.numObjects = 1; e.index = 0
e.totalSize = WB_SZ; e.mappingType = 0; e.bAllowMmap = 1
e.handles[0] = hMemB; e.offsets[0] = 0; e.sizes[0] = WB_SZ
onv.nv_iowr(iface.fd_dev, ng.NV_ESC_EXPORT_TO_DMABUF_FD, e)
if e.status != 0 or e.fd < 0:
    note("EXPORT W_B st=0x%x ABANDON" % e.status); sys.exit(5)
fdB = e.fd
note("W_B FB-NVIDIA VA=0x%x fd=%d exportee" % (wb_va, fdB))

# ---------- 2) tenseurs NV ----------
def tva(t): return t.uop.buffer._buf
import numpy as np
from tinygrad import Tensor
ctrl_arr = np.zeros(16384, dtype=np.int32)   # 64 KiB -> E_128_32 (geometrie l1a scellee)
ctrl_t = Tensor(ctrl_arr).realize(); CTRL = tva(ctrl_t)
def ring(name):
    t = Tensor(np.zeros(2 * NMAX, dtype=np.int32)).realize(); return tva(t), t
RS, rS_t = ring("S"); R0, r0_t = ring("D0"); R1, r1_t = ring("D1"); RA, ra_t = ring("A")
CS, cs_t = ring("CS"); CE, ce_t = ring("CE")
cal_t = Tensor(np.zeros(32, dtype=np.int32)).realize(); CALR = tva(cal_t)
note("tenseurs OK CTRL=0x%x RS=0x%x CS=0x%x CALR=0x%x" % (CTRL, RS, CS, CALR))

# ---------- 3) hooks JIT (recette d1a verbatim) ----------
from tinygrad.runtime.support.compiler_cuda import NVPTXCompiler
PID2SPEC = {11: "sp_seq", 12: "sp_pipe", 31: "chain", 33: "mix", 21: "zwin_exit", 22: "heat", 23: "zwin_seq", 24: "zwin_pipe", 32: "zwin_chain", 34: "zwin_mix"}
MK = lambda pid: 0x6E000000 | pid
TAG_SEED = int(time.time() * 1000) & 0xFFFF
TAG_SEQ = 0xBEEF0000 | (0x1000 + TAG_SEED)
TAG_PIPE = 0xBEEF0000 | TAG_SEED
TAG_MIX = 0xBEEF0000 | (0x2000 + TAG_SEED)
EXIT_SENT = 0xFFFFFFFE
CURCHAINN = [NCHAIN]

def build_cu(pid, grid, bx):
    if pid in (11, 12):
        return fill(CU_SEQPIPE, {"__BX__": bx, "__WB__": "0x%x" % wb_va, "__WA__": "0x%x" % wa_va, "__CTRL__": "0x%x" % CTRL,
            "__RS__": "0x%x" % RS, "__R0__": "0x%x" % R0, "__R1__": "0x%x" % R1, "__RA__": "0x%x" % RA,
            "__N__": NSEQ, "__PARTSZ__": PAY, "__SEQ__": 1 if pid == 11 else 0, "__DL__": DL_T, "__DLARM__": 60000000000,
            "__SRCFA__": "0x%x" % SRCF, "__CNTIN__": CNTIN, "__ACKW__": ACKW, "__ARMW__": ARMW, "__TAGL__": TAGL,
            "__RELAY__": RELAY, "__PART__": PART, "__PSTRIDE__": PSTRIDE, "__DONEW__": DONEW, "__CNTOUT__": CNTOUT})
    if pid == 31:
        return fill(CU_CHAIN, {"__BX__": bx, "__WA__": "0x%x" % wa_va, "__CTRL__": "0x%x" % CTRL,
            "__RS__": "0x%x" % RS, "__RE__": "0x%x" % R0, "__CS__": "0x%x" % CS, "__CE__": "0x%x" % CE, "__CALR__": "0x%x" % CALR,
            "__N__": CURCHAINN[0], "__DL__": DL_T, "__TAGL__": TAGL, "__ACKW__": ACKW, "__RELAY__": RELAY,
            "__GTT__": 1 if MODE == "gtt" else 0, "__DEVEVERY__": int(os.environ.get("PB_DISCARD_EVERY", "1"))})
    if pid == 33:
        return fill(CU_MIXED, {"__BX__": bx, "__WA__": "0x%x" % wa_va, "__WD__": "0x%x" % wd_va, "__CTRL__": "0x%x" % CTRL,
            "__RS__": "0x%x" % RS, "__R0__": "0x%x" % R0, "__N__": NMIX, "__PARTSZ__": PAY, "__PAYD__": PAYD,
            "__TAGLINE__": "0x%x" % TAGLINE_D, "__TAGL__": TAGL, "__CNTIN__": CNTIN, "__ACKW__": ACKW,
            "__ARMW__": ARMW, "__RELAY__": RELAY, "__DL__": DL_T, "__DLARM__": 60000000000, "__MEMBAR__": MEMBAR})
    tag = {"21": EXIT_SENT, "22": 0, "23": TAG_SEQ, "24": TAG_PIPE, "32": 0, "34": TAG_MIX}[str(pid)]
    srcf = 1 if pid in (23, 24) else 0
    rounds = 1 if pid != 22 else int(os.environ.get("PB_HEAT_ROUNDS", "192"))
    return fill(CU_ZWIN, {"__BX__": bx, "__WA__": "0x%x" % wa_va, "__CTRL__": "0x%x" % CTRL,
        "__ROUNDS__": rounds, "__TAG__": "0x%x" % tag if tag != 0 else 0, "__SRC__": srcf,
        "__SRCF__": "0x%x" % SRCF, "__TAGLOC__": TAGL, "__WD__": ("0x%x" % wd_va) if (pid == 34 and MIXED) else "0"})

_nvcc = {"n": 0}
def nvcc_ptx(cu, tag):
    p = os.path.join(BASE, "k_%s.cu" % tag); ptx = os.path.join(BASE, "k_%s.ptx" % tag)
    open(p, "w").write(cu)
    r = subprocess.run([NVCC, "-ptx", "-arch=sm_86", "-o", ptx, p], capture_output=True, text=True, timeout=120)
    if r.returncode != 0: raise RuntimeError("nvcc KO %s: %s" % (tag, r.stderr[:800]))
    _nvcc["n"] += 1; note("PTX OK (%d) %s" % (_nvcc["n"], tag))
    return open(ptx).read()
def my_body(myptx):
    m = re.search(r"extern\s*\"C\"\s*\.visible\s+\.entry\s+\w+\s*\((.*?)\)[^{]*\{", myptx, re.S)
    if not m: m = re.search(r"\.visible\s+\.entry\s+\w+\s*\((.*?)\)[^{]*\{", myptx, re.S)
    params = re.findall(r"\.param\s+\.u64\s+(\w+)", m.group(1))
    body = myptx[myptx.index("{", m.end() - 1) + 1:]; body = body[:body.rindex("}")]
    return params, body
NVPTXCompiler._orig_compile = NVPTXCompiler.compile
def compile_patched(self, src):
    m = re.search(r"\.visible\s+\.entry\s+(\w+)\s*\((.*?)\)\s*(?:\.\w+[^\n]*\n\s*)*\{", src, re.S)
    note("COMPILE appelee entry=%s len=%d" % (m.group(1) if m else "?", len(src)))
    if not m: return NVPTXCompiler._orig_compile(self, src)
    entry = m.group(1)
    u64s = re.findall(r"\.param\s+\.u64\s+(\w+)", m.group(2))
    pid = None
    for p in range(1, 64):
        mk = MK(p) + (TAG_SEED & 0x3FF)   # l'AST replie MK+seed en une seule constante
        if str(mk) in src or ("0x%x" % mk) in src: pid = p; break
    if pid is None or pid not in PID2SPEC: return NVPTXCompiler._orig_compile(self, src)
    gm = re.match(r"E_(\d+)_(\d+)(?:_(\d+))?", entry)
    mm = re.search(r"\.maxntid\s+(\d+)", src)
    if gm: grid = int(gm.group(1)); bx = int(mm.group(1)) if mm else int(gm.group(2))
    else: bx = int(mm.group(1)) if mm else 32; grid = 1
    if bx < 8: raise RuntimeError("GEOM bx=%d trop petit" % bx)
    GEOM_EFF[PID2SPEC[pid]] = dict(entry=entry, grid=grid, bx=bx)
    ta = {21: EXIT_SENT, 22: 0, 23: TAG_SEQ, 24: TAG_PIPE, 32: 0, 34: TAG_MIX}.get(pid)
    ntag = ("_n%d" % CURCHAINN[0]) if pid == 31 else (("_n%d" % NSEQ) if pid in (11, 12) else (("_n%d" % NMIX) if pid == 33 else ""))
    tagk = "%s_g%d_b%d_t%s%s" % (PID2SPEC[pid], grid, bx, hex(ta) if ta not in (None, 0) else "-", ntag)
    memo = compile_patched.__dict__.setdefault("memo", {})
    if tagk in memo: return memo[tagk]
    cu = build_cu(pid, grid, bx)
    myptx = nvcc_ptx(cu, tagk)
    params, body = my_body(myptx)
    body = body.replace("[%s]" % params[0], "[%s]" % u64s[0]).replace("[%s]" % params[1], "[%s]" % u64s[1])
    new_src = src[:m.end()] + body + "\n}\n"
    new_src = new_src.replace(".version VERSION", ".version 8.5")
    open(os.path.join(BASE, "inj_%s.txt" % tagk), "w").write(new_src)
    note("INJ pid=%d entry=%s params=%s grid=%d bx=%d" % (pid, entry, u64s, grid, bx))
    cub = NVPTXCompiler._orig_compile(self, new_src)
    memo[tagk] = cub
    return cub
NVPTXCompiler.compile_cached = compile_patched

def launch(pid, sync=False):
    # AST unique par process (TAG_SEED dans l'addition) : sinon le cache tinygrad
    # sert le cubin d'UNE SESSION ANTERIEURE (VA immediates perimees) — injection sautee.
    b = (ctrl_t + MK(pid) + (TAG_SEED & 0x3FF)); b.realize()
    if sync: b[0:1].item()   # force la fin du noyau (copie 1 element, ordonnee sur le stream)

# ---------- 4) prewarm + heat ----------
note("ETAT_AVANT_PREWARM: %s prod=%s" % (nvstate(), prodcode()))
launch(21, sync=True); launch(11); launch(12); launch(31)   # exit TAG pose AVANT les chain prewarm
if MIXED: launch(33)                                        # prewarm noyau MIXED (TAG=EXIT_SENT -> sortieImmediate)
note("prewarm OK nvcc=%d" % _nvcc["n"])
launch(22)   # heat : 192 rounds x 512K ecritures st.wt vers la fenetre
note("heat OK — %s" % nvstate())

# ---------- 5) series ----------
def u64ring(t, i):
    a = t.numpy().astype(np.uint32)
    return int(a[2 * i + 1]) << 32 | int(a[2 * i])
def stats(v, unit=1000.0):
    if not v: return None
    v = sorted(v); n = len(v)
    return dict(n=n, med=round(v[n // 2] / unit, 3), p95=round(v[int(n * 0.95)] / unit, 3),
                p05=round(v[int(n * 0.05)] / unit, 3), mn=round(v[0] / unit, 3), mx=round(v[-1] / unit, 3))

def run_partner(modechain, seq, depth, tag, partsz, npart, dlit):
    logn = BASE + "/pb_amd_%s.log" % modechain
    lfd = open(logn, "w")
    mode_amd = {"sp": 2, "chain": 3, "mixed": 4}[modechain]
    fds = (fdA, fdB) + ((fdD,) if (MIXED and fdD >= 0) else ())
    proc = subprocess.Popen([BASE + "/pb_amd", str(fdA), str(fdB), str(npart), AMD_BDF,
                             str(mode_amd), str(seq), str(depth), str(tag),
                             str(partsz), str(dlit), str(fdD if MIXED else -1)],
                            pass_fds=fds, stdout=lfd, stderr=subprocess.STDOUT, text=True)
    return proc, lfd, logn

def wait_ready(logn, timeout=90):
    dl = time.time() + timeout
    while time.time() < dl:
        try: buf = open(logn).read()
        except Exception: buf = ""
        if "READY" in buf: return True
        if "AMD_KO" in buf: return False
        time.sleep(0.05)
    return False

def partner_forensics(logn, label):
    for line in open(logn):
        if line.startswith(("G ", "BADP", "DUMP", "WD ", "AMD_FINI", "SRCF", "MIX", "KFD_OK", "PB_AMD")):
            note("PL %s %s" % (label, line.strip()))

def run_seqpipe(seq, label):
    pid = 11 if seq else 12
    launch(23 if seq else 24, sync=True)                 # purge + SRC + TAG (attendu)
    tag = TAG_SEQ if seq else TAG_PIPE
    proc, lfd, logn = run_partner("sp", 1 if seq else 0, (0 if seq else 1), tag, PAY, NSEQ, 300000000)
    if not wait_ready(logn):
        note("PARTNER_KO %s\n%s" % (label, open(logn).read()[:800])); proc.kill(); lfd.close(); return dict(label=label, fail="PARTNER_KO")
    t_host0 = time.monotonic()
    launch(pid)                                          # resident, pas de sync ici
    host_dt = time.monotonic() - t_host0
    rc = None; dl = time.time() + 150
    while time.time() < dl:
        if proc.poll() is not None: rc = proc.returncode; break
        time.sleep(0.25)
    if rc is None: proc.kill(); rc = -9
    lfd.close()
    out = dict(label=label, seq=bool(seq), depth=(0 if seq else 1), pay=PAY, n=NSEQ,
               nvcc=_nvcc["n"], host_s=round(host_dt, 2), rc=rc)
    if rc != 0:                                          # NE JAMAIS numpy si noyau pas fini (watchdog d1b4)
        partner_forensics(logn, label)
        out["fail"] = "partner rc=%s — forensique via relay partenaire" % rc
        note("SERIES %s: %s" % (label, json.dumps(out)))
        return out
    ctrl = ctrl_t.numpy().astype(np.uint32)
    magic = int(ctrl[0]); stn = int(ctrl[1])
    out["stn"] = stn
    note("DIAG %s round=%d phase=%d" % (label, int(ctrl[2]), int(ctrl[3])))
    if magic != 0xC0FFEE53:
        note("PTX_NON_LU %s magic=%08x" % (label, magic)); out["fail"] = "PTX_NON_LU"; return out
    S = [u64ring(rS_t, t - 1) for t in range(1, NSEQ + 1)]
    D0 = [u64ring(r0_t, t - 1) for t in range(1, NSEQ + 1)]
    D1 = [u64ring(r1_t, t - 1) for t in range(1, NSEQ + 1)]
    A = [u64ring(ra_t, t - 1) for t in range(1, NSEQ + 1)] if seq else None
    guard = [0] * NSEQ; badp = -1
    for line in open(logn):
        if line.startswith("G "):
            _, t, it = line.split(); guard[int(t) - 1] = int(it)
        elif line.startswith("BADP"): badp = int(line.split()[1])
    cad = [S[i] - S[i - 1] for i in range(1, NSEQ) if S[i] and S[i - 1]]
    work = [D0[i] - S[i] for i in range(NSEQ) if S[i] and D0[i]]
    pout = [D1[i] - D0[i] for i in range(NSEQ) if D0[i] and D1[i]]
    ret = [A[i] - D1[i] for i in range(NSEQ) if A and A[i] and D1[i]]
    doorobs = [S[i] - D1[i - 1] for i in range(1, NSEQ) if S[i] and D1[i - 1]]
    out.update(badp=badp, cadence=stats(cad), work=stats(work), p_out=stats(pout),
               ret_rtt=stats(ret), door_obs=stats(doorobs),
               guard_iters_med=statistics.median(guard) if NSEQ else 0)
    note("SERIES %s: %s" % (label, json.dumps(out)))
    return out

def run_chainpb(n, label):
    CURCHAINN[0] = n
    launch(32, sync=True)                                # purge fenetre entiere (TAGL/ACKW/RELAY/CNTIN a 0)
    proc, lfd, logn = run_partner("chain", 0, 0, 0, 0, n, 150000000)
    if not wait_ready(logn):
        note("PARTNER_KO %s\n%s" % (label, open(logn).read()[:800])); proc.kill(); lfd.close(); return dict(label=label, fail="PARTNER_KO")
    t_host0 = time.monotonic()
    launch(31)
    host_dt = time.monotonic() - t_host0
    rc = None; dl = time.time() + 90 + n * 0.5
    while time.time() < dl:
        if proc.poll() is not None: rc = proc.returncode; break
        time.sleep(0.2)
    if rc is None: proc.kill(); rc = -9
    lfd.close()
    out = dict(label=label, n=n, nvcc=_nvcc["n"], host_s=round(host_dt, 2), rc=rc)
    if rc != 0:
        partner_forensics(logn, label)
        out["fail"] = "partner rc=%s — forensique via relay partenaire (numpy INTERDIT)" % rc
        note("SERIES %s: %s" % (label, json.dumps(out)))
        return out
    ctrl = ctrl_t.numpy().astype(np.uint32)
    magic = int(ctrl[0]); stn = int(ctrl[1])
    out["stn"] = stn
    if magic != 0xC0FFEE53:
        out["fail"] = "PTX_NON_LU magic=%08x" % magic; return out
    S  = [u64ring(rS_t, i - 1) for i in range(1, n + 1)]
    E  = [u64ring(r0_t, i - 1) for i in range(1, n + 1)]
    CS = [u64ring(cs_t, i - 1) for i in range(1, n + 1)]
    CE = [u64ring(ce_t, i - 1) for i in range(1, n + 1)]
    gA = u64ring(cal_t, 0); gB = u64ring(cal_t, 1); c0 = u64ring(cal_t, 2); c1 = u64ring(cal_t, 3)
    ratio = (c1 - c0) / float(gB - gA) if gB > gA and c1 > c0 else None   # cycles/ns (SM clock)
    out["cal"] = dict(gA=gA, gB=gB, c0=c0, c1=c1, cycles_per_ns=round(ratio, 6) if ratio else None)
    per_gt = [E[i] - S[i] for i in range(n) if S[i] and E[i]]                     # attente echo (gt)
    cad_gt = [S[i] - S[i - 1] for i in range(1, n) if S[i] and S[i - 1]]          # periode tour a tour (gt)
    per_cy = [CE[i] - CS[i] for i in range(n) if CS[i] and CE[i]]                 # attente echo (cycles)
    cad_cy = [CS[i] - CS[i - 1] for i in range(1, n) if CS[i] and CS[i - 1]]
    fine_gt = round((E[-1] - S[0]) / n, 1) if S and E else None                   # moyenne fine domaine gt
    fine_cy = round((CE[-1] - CS[0]) / n, 3) if CS and CE else None
    out.update(per_echo_gt_ns=stats(per_gt, 1.0), cad_gt_ns=stats(cad_gt, 1.0),
               per_echo_cyc=stats(per_cy, 1.0), cad_cyc=stats(cad_cy, 1.0),
               fine_mean_gt_ns=fine_gt, fine_mean_cyc=fine_cy,
               fine_mean_ns_calib=round(fine_cy / ratio, 3) if (fine_cy and ratio) else None)
    part_it = []
    for line in open(logn):
        if line.startswith("G "):
            _, t, it = line.split(); part_it.append(int(it))
    out["partner_spin_iters_med"] = statistics.median(part_it) if part_it else None
    note("SERIES %s: %s" % (label, json.dumps(out)))
    return out

def run_mixed(label):
    # MIXED : zwin_mix purifie W_A ET W_D puis pose TAG_MIX ; partenaire mode 4
    # (emission CNTIN=1, eval TAGLINE+payload en atomics SYSTEM par tour contigu,
    # ack ACKW) ; noyau 33 pousse payload/TAGLINE/porte, attend l'ack par tour.
    launch(34, sync=True)
    proc, lfd, logn = run_partner("mixed", 0, 0, 0, PAY, NMIX, 300000000)
    if not wait_ready(logn):
        note("PARTNER_KO %s\n%s" % (label, open(logn).read()[:800])); proc.kill(); lfd.close(); return dict(label=label, fail="PARTNER_KO")
    t_host0 = time.monotonic()
    launch(33)
    host_dt = time.monotonic() - t_host0
    rc = None; dl = time.time() + 150
    while time.time() < dl:
        if proc.poll() is not None: rc = proc.returncode; break
        time.sleep(0.2)
    if rc is None: proc.kill(); rc = -9
    lfd.close()
    out = dict(label=label, n=NMIX, membar=MEMBAR, nvcc=_nvcc["n"], host_s=round(host_dt, 2), rc=rc)
    if rc != 0:                                          # numpy INTERDIT si noyau pas fini (watchdog d1b4)
        partner_forensics(logn, label)
        out["fail"] = "partner rc=%s — forensique via relay/log partenaire (numpy INTERDIT)" % rc
        note("SERIES %s: %s" % (label, json.dumps(out)))
        return out
    ctrl = ctrl_t.numpy().astype(np.uint32)
    magic = int(ctrl[0]); stn = int(ctrl[1])
    out["stn"] = stn
    if magic != 0xC0FFEE53:
        note("PTX_NON_LU %s magic=%08x" % (label, magic)); out["fail"] = "PTX_NON_LU"; return out
    S  = [u64ring(rS_t, t - 1) for t in range(1, NMIX + 1)]
    Ak = [u64ring(r0_t, t - 1) for t in range(1, NMIX + 1)]
    turns = []; viol = 0; badtot = 0; mix_sum = None
    for line in open(logn):
        if line.startswith("MIX t="):
            kv = dict(p.split("=") for p in line.split()[1:])
            tt, v, b = int(kv["t"]), int(kv["viol"]), int(kv["badp"])
            turns.append((tt, v, b)); viol += v; badtot += b
        elif line.startswith("MIX_SUM"):
            kv = dict(p.split("=") for p in line.split()[1:])
            mix_sum = dict(n=int(kv["n"]), viol=int(kv["viol"]), badp=int(kv.get("badp", -1)))
        elif line.startswith("MIX_SKIP"):
            out["skips"] = int(line.split()[1])
    n_eval = len(turns)
    out.update(n_eval=n_eval, viol=viol, viol_pct=round(100.0 * viol / n_eval, 2) if n_eval else None,
               badp_total=badtot, badp_max=max((b for _, _, b in turns), default=0),
               mix_sum=mix_sum,
               rt_ack=stats([Ak[i] - S[i] for i in range(NMIX) if S[i] and Ak[i]]),
               cadence=stats([S[i] - S[i - 1] for i in range(1, NMIX) if S[i] and S[i - 1]]))
    note("SERIES %s: %s" % (label, json.dumps(out)))
    return out

results = dict(ts=time.strftime("%Y-%m-%dT%H:%M:%S"), mode=MODE, series_wanted=SERIES,
               nchain=NCHAIN, nseq=NSEQ, nmix=NMIX, membar=MEMBAR, pay=PAY, dl_t_ns=DL_T,
               wa_is_gtt=bool(WA_IS_GTT), wa_va=hex(wa_va), wd_va=(hex(wd_va) if MIXED else None),
               wb_va=hex(wb_va), sgt=SGT, sgt_wd=SGT_D, geometry=GEOM_EFF, series={})
order = ORDER
if "chain" in order: results["series"]["chain"] = run_chainpb(NCHAIN, "chain_%s_n%d" % (MODE, NCHAIN))
if "seq" in order:  results["series"]["seq"] = run_seqpipe(1, "seq_%s" % MODE)
if "pipe" in order: results["series"]["pipe"] = run_seqpipe(0, "pipe_%s" % MODE)
if "mixed" in order: results["series"]["mixed"] = run_mixed("mixed_%s_m%d_n%d" % (MODE, MEMBAR, NMIX))
results["etat_apres"] = nvstate(); results["prod_apres"] = prodcode()
results["geom_effective_note"] = "fork x51v: maxntid=32 FIXE (probe S1 : E_<grid>_32_4 sur toutes tailles ; E_1_1024/E_4_256 NON ACCEPTES) — CTA0 bx=32 conserve"
json.dump(results, open(RES, "w"), indent=1)
note("RESULTATS ecrit %s — %s" % (RES, nvstate()))
sys.stdout.flush()
if MODE == "direct":
    x51v_cleanup()   # explicite : os._exit court-circuite atexit (piege r22e)
    try: close_prime_fds()
    except NameError: pass
    os._exit(0)
sys.exit(0)
