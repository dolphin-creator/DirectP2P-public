#!/usr/bin/env python3
# r22e_run.py — R22e J1-DIRECT: resident NVIDIA SM pushes into an AMD Direct VRAM window.
# Passager tinygrad (vaspace + PTX injecte, recette L1a/X51v), import via ESCAPE 220
# (CAP_SYS_ADMIN : SANS ROOT = PRIVILEGE_REQUIS BRUYANT, exit 7 — AUCUN repli GTT/host).
# Chemin chaud : noyau NV (CTA0) st.wt de PAY octets depuis vidmem SRCV vers
# win.devVa+P1 + membar.sys + CALW + drapeau FL=t ; le partenaire AMD (r22e_amd)
# poll FL dans SA VRAM (import KFD local), stamps hote A1 ; SEQ : acquit D3A dans
# la fenetre, relu par le noyau NV (direction prouvee x51v escape pp RTT_OK VRAM_rBAR).
# Zero CE sur le payload, zero RAM hebergeep sur le chemin chaud (GEM NO_CPU).
# Sorties (run_main.log) : CHEMIN, SGT_DMA0, WIN_VA, V1 <t> <gs> <ge>, NV_DONE.
import os, sys, re, json, time, ctypes, subprocess, statistics
os.environ["DEV"] = "NV"
if os.environ.get("DP2P_TINYGRAD_PATH"):
    sys.path.insert(0, os.environ["DP2P_TINYGRAD_PATH"])

BASE = os.environ.get("DP2P_WORKDIR", ".")
PROG = BASE + "/PROGRESS.log"
RES = BASE + "/RESULTATS_R22E_meta.json"
NVCC = os.environ.get("NVCC", "nvcc")

PER = int(os.environ.get("R22E_PER", "70"))
NB  = int(os.environ.get("R22E_NB", "20"))
PAY = int(os.environ.get("R22E_PAY", "8000"))
N = PER * NB; BURST = PER
NMAX = 4000
if N > NMAX:
    print("N_TROP_GRAND"); sys.exit(1)
BDF = os.environ.get("DP2P_AMD_BDF", "")
NV_BDF = os.environ.get("DP2P_NV_BDF", "")
RENDER = ("/dev/dri/by-path/pci-%s-render" % BDF) if BDF else ""
if not BDF and "--dumpcu" not in sys.argv:
    print("Set DP2P_AMD_BDF to the AMD PCI BDF before running this bench"); sys.exit(2)
WINSZ = 0x40000
# layout fenetre (commun avec r22e_amd) :
P1, FL, D3A, W1, TAGLOC, CALW = 0x10000, 0x15000, 0x16000, 0x17000, 0x17010, 0x17008
DL_NS = 60_000_000_000          # deadline noyau 60 s (globaltimer), comme r22d
EXIT_SENT = 0xFFFFFFFE
TAG_SEED = int(time.time() * 1000) & 0xFFFF

def note(msg):
    line = time.strftime("%H:%M:%S ") + msg
    with open(PROG, "a") as f:
        f.write(line + "\n")
    print(line, flush=True)

HEALTH_URL = os.environ.get("DP2P_HEALTH_URL", "")
def prodcode():
    if not HEALTH_URL:
        return "disabled"
    try:
        return subprocess.run(["curl", "-s", "-o", "/dev/null", "-w", "%{http_code}", HEALTH_URL],
                              capture_output=True, text=True, timeout=10).stdout
    except Exception as e:
        return "ERR:%s" % e

def nvstate():
    try:
        out = subprocess.run(["nvidia-smi", "--query-gpu=pstate,clocks.sm,clocks.mem,pcie.link.gen.current,pcie.link.width.current",
                              "--format=csv,noheader"], capture_output=True, text=True, timeout=10).stdout.strip()
    except Exception as e:
        out = "ERR %s" % e
    try:
        if not NV_BDF: raise OSError("DP2P_NV_BDF is not set")
        ls = open("/sys/bus/pci/devices/%s/current_link_speed" % NV_BDF).read().strip()
        lw = open("/sys/bus/pci/devices/%s/current_link_width" % NV_BDF).read().strip()
    except Exception:
        ls, lw = "?", "?"
    return "nvidia-smi[%s] sysfs_link=%sx%s" % (out, ls, lw)

note("setup PER=%d NB=%d N=%d BURST=%d PAY=%d — CHEMIN=J1_DIRECT_VRAM_ESC220 (aucun repli)" % (PER, NB, N, BURST, PAY))
print("CHEMIN=J1_DIRECT_VRAM_ESC220", flush=True)

# ---------- 1) GEM VRAM 256 KiB window with NO_CPU: no host mapping ----------
import fcntl

def iowr(size, nr):
    return (3 << 30) | (size << 16) | (ord("d") << 8) | nr

class GEM_IN(ctypes.Structure):
    _fields_ = [("bo_size", ctypes.c_uint64), ("alignment", ctypes.c_uint64),
                ("domains", ctypes.c_uint64), ("domain_flags", ctypes.c_uint64)]
class GEM_OUT(ctypes.Union):
    _fields_ = [("handle", ctypes.c_uint32), ("pad", ctypes.c_uint32)]
class GEM(ctypes.Union):
    _fields_ = [("in_", GEM_IN), ("out", GEM_OUT)]
class PRIME(ctypes.Structure):
    _fields_ = [("handle", ctypes.c_uint32), ("flags", ctypes.c_uint32), ("fd", ctypes.c_uint32)]

def sysinfo():
    out = {}
    for k in ("mem_info_vram_used", "mem_info_gtt_used"):
        try:
            out[k] = int(open("/sys/bus/pci/devices/%s/%s" % (BDF, k)).read().strip())
        except Exception:
            out[k] = -1
    return out

m0 = sysinfo()
fd_drm = os.open(RENDER, os.O_RDWR | os.O_CLOEXEC)
g = GEM()
g.in_ = GEM_IN(WINSZ, 0x1000, 0x4, (1 << 1))   # VRAM forcee + NO_CPU
fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(GEM), 0x40 + 0x00), g)
gem_handle = g.out.handle
pr = PRIME(gem_handle, 0, -1)
fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(PRIME), 0x2d), pr)
dma_fd = pr.fd
m1 = sysinfo()
note("GEM VRAM handle=%d prime_fd=%d delta=%s (attendu vram_used +%d)" %
     (gem_handle, dma_fd, {k: m1[k] - m0[k] for k in m1}, WINSZ))

# ---------- 2) pile tinygrad + ESCAPE 220 (root requis, sinon exit 7 BRUYANT) ----------
from tinygrad import Device
import tinygrad.runtime.ops_nv as onv
d = Device["NV"]
ng = onv.nv_gpu
iface = d.iface

class X51ESC(ctypes.Structure):  # nv_ioctl_x51_import_dmabuf_t (public X51 patch)
    _fields_ = [("fd", ctypes.c_int32), ("op", ctypes.c_uint32), ("deviceId", ctypes.c_uint32),
                ("hClient", ctypes.c_uint32), ("hDevice", ctypes.c_uint32), ("hVaspace", ctypes.c_uint32),
                ("mapOffset", ctypes.c_uint64), ("mapLength", ctypes.c_uint64),
                ("hOsMemKernel", ctypes.c_uint32), ("hOsMemUser", ctypes.c_uint32),
                ("dmaOffset", ctypes.c_uint64), ("importedSize", ctypes.c_uint64),
                ("sgtDma0", ctypes.c_uint64), ("sgtHasPages", ctypes.c_uint32), ("sgtNents", ctypes.c_uint32),
                ("status", ctypes.c_int32)]

SENTINEL = 0x7E7E7E7E
gid = iface.gpus_info[iface.device_id].gpu_id
xp = X51ESC(); xp.fd = dma_fd; xp.op = 0; xp.deviceId = gid; xp.hClient = iface.root
xp.hDevice = d.nvdevice; xp.hVaspace = 0; xp.mapOffset = 0; xp.mapLength = 0; xp.status = SENTINEL
note("escape220: fd_dev=/dev/nvidia%d gpu_id=0x%x hClient=0x%x hDevice=0x%x" %
     (iface.gpu_minor, gid, iface.root, d.nvdevice))
try:
    onv.nv_iowr(iface.fd_dev, 220, xp)
except OSError as e:
    note("escape ioctl OSError: %s" % e)
st = xp.status & 0xffffffff
note("escape rc: status=0x%08x (sentinelle 0x%08x) hKern=0x%x sgt0=0x%x hasPages=%d nents=%d" %
     (st, SENTINEL, xp.hOsMemKernel, xp.sgtDma0, xp.sgtHasPages, xp.sgtNents))
if st == SENTINEL:
    print("VERDICT: ESCAPE_ABSENT (struct/pilote non alignes) — AUCUN REPLI", flush=True)
    sys.exit(6)
if st != 0:
    print("PRIVILEGE_REQUIS: escape220 status=0x%x%s — CAP_SYS_ADMIN requis, AUCUN repli GTT/host. "
          "Seance [REMOTE_COMMAND] reservee (R22E_ROOT.sh)." %
          (st, " (0x1b=INSUFFICIENT_PERMISSIONS)" if st == 0x1b else ""), flush=True)
    note("SMOKE FAIL-LOUD : PRIVILEGE_REQUIS status=0x%x — le kit ne mesure RIEN sans seance root" % st)
    sys.exit(7)
hOs, hOsKern = xp.hOsMemUser, xp.hOsMemKernel
placement = "VRAM_rBAR" if xp.sgtHasPages == 0 else "GTT_pages"
print("SGT_DMA0=0x%x PLACEMENT=%s" % (xp.sgtDma0, placement), flush=True)

# FIE aperture BAR0 de 23 via vrai lspci (resource0 = EIO avec driver) :
reg = None
try:
    r = subprocess.run(["lspci", "-vv", "-s", BDF], capture_output=True, text=True, timeout=15)
    m = re.search(r"Region 0: Memory at ([0-9a-f]+).*?\[size=(\d+)([GMK])", r.stdout)
    if m:
        base = int(m.group(1), 16); size = int(m.group(2)) * {"G": 1 << 30, "M": 1 << 20, "K": 1 << 10}[m.group(3)]
        reg = (base, size)
except Exception as e:
    note("lspci aperture KO: %s" % e)
if reg and reg[0] <= xp.sgtDma0 < reg[0] + reg[1] and placement == "VRAM_rBAR":
    print("SGT_CHECK=OK (sgtDma0 dans BAR0 [%x..%x) = VRAM directe prouvee)" % reg, flush=True)
else:
    print("SGT_CHECK=KO (placement=%s sgtDma0=0x%x reg=%s) — pas de VRAM directe, ABORT (aucun repli)" %
          (placement, xp.sgtDma0, hex(reg[0]) if reg else "?"), flush=True)
    sys.exit(9)

def map46(hMem, va_try):
    flags = ((ng.NVOS46_FLAGS_PAGE_SIZE_4KB << 8) | (ng.NVOS46_FLAGS_CACHE_SNOOP_ENABLE << 4)
             | (ng.NVOS46_FLAGS_DMA_OFFSET_FIXED_TRUE << 15))
    q = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                             offset=0, length=WINSZ, flags=flags, dmaOffset=va_try)
    onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q)
    if q.status != 0:
        q2 = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                                  offset=0, length=WINSZ,
                                  flags=(ng.NVOS46_FLAGS_PAGE_SIZE_4KB << 8) | (ng.NVOS46_FLAGS_CACHE_SNOOP_ENABLE << 4),
                                  dmaOffset=0)
        onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q2)
        if q2.status != 0:
            raise RuntimeError("map46 st=0x%x puis 0x%x" % (q.status, q2.status))
        return q2.dmaOffset, "auto-VA"
    return q.dmaOffset, "fixed-VA"

win_va, how = map46(hOs, iface._alloc_gpu_vaddr(WINSZ, alignment=0x1000))
try:
    iface.uvm(ng.UVM_CREATE_EXTERNAL_RANGE, ng.UVM_CREATE_EXTERNAL_RANGE_PARAMS(base=win_va, length=WINSZ))
    attrs = (ng.UvmGpuMappingAttributes * 256)(ng.UvmGpuMappingAttributes(gpuUuid=iface.gpu_uuid, gpuMappingType=1))
    iface.uvm(ng.UVM_MAP_EXTERNAL_ALLOCATION, ng.UVM_MAP_EXTERNAL_ALLOCATION_PARAMS(
        base=win_va, length=WINSZ, rmCtrlFd=iface.fd_ctl.fd, hClient=iface.root, hMemory=hOs,
        gpuAttributesCount=1, perGpuAttributes=attrs, mapped_gpu_ids=[iface.gpu_uuid]))
    uvm_ok = "+UVM"
except Exception as e:
    uvm_ok = "(UVM KO %s)" % e
m2 = sysinfo()
print("WIN_VA=0x%x VIA=escape220+map46%s%s" % (win_va, how, uvm_ok), flush=True)
note("import OK — fenetre VA=0x%x via=%s%s delta=%s" % (win_va, how, uvm_ok, {k: m2[k] - m1[k] for k in m2}))

def x51v_cleanup():
    try:
        q = ng.NVOS47_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem,
                                 hMemory=hOs, flags=0, dmaOffset=win_va, size=WINSZ)
        onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_UNMAP_MEMORY_DMA, q)
        note("cleanup: NVOS47 st=0x%x" % q.status)
    except Exception as e:
        note("cleanup NVOS47 KO: %s" % e)
    try:
        f = ng.NVOS00_PARAMETERS(hRoot=iface.root, hObjectParent=d.nvdevice, hObjectOld=hOs)
        onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_FREE, f)
        note("cleanup: FREE dup st=0x%x" % f.status)
    except Exception as e:
        note("cleanup FREE KO: %s" % e)
    try:
        rp = X51ESC(); rp.fd = -1; rp.op = 1; rp.deviceId = gid; rp.hClient = iface.root
        rp.hDevice = d.nvdevice; rp.hOsMemKernel = hOsKern; rp.status = SENTINEL
        onv.nv_iowr(iface.fd_dev, 220, rp)
        note("cleanup: RELEASE op=1 status=0x%x" % (rp.status & 0xffffffff))
    except Exception as e:
        note("cleanup RELEASE KO: %s" % e)

import atexit
atexit.register(x51v_cleanup)

# ---------- 3) tenseurs : controle, rings, SRCV ----------
def tva(t):
    return t.uop.buffer._buf

import numpy as np
from tinygrad import Tensor
ctrl_arr = np.zeros(16384, dtype=np.int32)     # 64 KiB : E_128_32 attendu (l1a)
ctrl_t = Tensor(ctrl_arr).realize()
CTRL = tva(ctrl_t)
rS_t = Tensor(np.zeros(2 * NMAX, dtype=np.int32)).realize()
rE_t = Tensor(np.zeros(2 * NMAX, dtype=np.int32)).realize()
RS, RE = tva(rS_t), tva(rE_t)
# motif identique r22d (pat k : float lo/hi alternes) :
pat = np.zeros(2000, dtype=np.uint32)
for k in range(2000 // 2):
    a = np.float32(1.0 + (k % 16) * 0.25); b = np.float32(2.0 + (k % 8) * 0.125)
    pat[2 * k] = a.view(np.uint32); pat[2 * k + 1] = b.view(np.uint32)
src_t = Tensor(pat.astype(np.int32)).realize()
SRCV = tva(src_t)
note("tenseurs OK CTRL=0x%x RS=0x%x RE=0x%x SRCV=0x%x" % (CTRL, RS, RE, SRCV))

# ---------- 4) templates CUDA standalone (nvcc -ptx sm_86, sans libcudart) ----------
CU_COMMON = r"""
typedef unsigned u32; typedef unsigned long long u64; typedef int i32;
__device__ __forceinline__ u64 gt(){ u64 v; asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(v)); return v; }
__device__ __forceinline__ void st_wt8(u64 a, u64 v){ asm volatile("st.global.wt.v2.u32 [%0], {%1, %2};" :: "l"(a),"r"((u32)v),"r"((u32)(v>>32)) : "memory"); }
__device__ __forceinline__ void st_wt16(u64 a, u32 x, u32 y, u32 z, u32 w){ asm volatile("st.global.wt.v4.u32 [%0], {%1, %2, %3, %4};" :: "l"(a),"r"(x),"r"(y),"r"(z),"r"(w) : "memory"); }
__device__ __forceinline__ u64 ldcv8(u64 p){ u64 v; asm volatile("ld.global.cv.u64 %0, [%1];" : "=l"(v) : "l"(p) : "memory"); return v; }
__device__ __forceinline__ void st_u64(u64 p, u64 v){ asm volatile("st.global.u64 [%0], %1;" :: "l"(p),"l"(v) : "memory"); }
"""

# PUSH (SEQ/PIPE identiques, SEQ=1 active l'attente D3A) :
CU_PUSH = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;              // un seul CTA de travail (grid tinygrad peu importe)
  const u32 tid = threadIdx.x, T = __BX__;
  const u64 WIN = (u64)__WIN__, CTRL = (u64)__CTRL__, SRC = (u64)__SRC__;
  const u64 RS = (u64)__RS__, RE = (u64)__RE__;
  volatile u32* C = (volatile u32*)CTRL;
  if (tid == 0){ C[0] = 0xC0FFEE52u; C[1] = 0u; }
  u64 TAG = ldcv8(WIN + 0x17010ull);        // TAG depose par ZWIN dans la fenetre
  __syncthreads();
  if (TAG == 0xFFFFFFFEull){ if (tid == 0) C[1] = 3u; return; }   // prewarm (cubin memoise)
  u64 t0 = gt();
  if (tid == 0){
    for(;;){ if (ldcv8(WIN + 0x17000ull) == TAG) break;           // arme du recepteur AMD
      if (gt() - t0 > __DL__){ C[1] = 5u; break; } }
  }
  __syncthreads();
  if (C[1]) return;
  for (u32 t = 1; t <= __N__; t++){
    if (__SEQ__ && tid == 0){
      u64 nx = gt();
      for(;;){ if (ldcv8(WIN + 0x16000ull) >= (u64)(t-1)) break;  // acquit AMD (fenetre directe)
        u64 nw = gt(); if (nw < nx) continue; nx = nw + 1000ull;
        if (gt() - t0 > __DL__){ C[1] = 2u; break; } }
    }
    __syncthreads();
    if (C[1]) return;
    if (tid == 0){ u64 gs = gt(); st_u64(RS + 8ull*(t-1), gs); }
    const uint4* s4 = (const uint4*)SRC;
    for (u32 i = tid; i < __PAYV__; i += T){ uint4 v = s4[i]; st_wt16(WIN + 0x10000ull + 16ull*i, v.x, v.y, v.z, v.w); }
    asm volatile("membar.sys;");
    __syncthreads();
    if (tid == 0){
      if (t % __BURST__ == 0){ u64 gc = gt(); st_wt8(WIN + 0x17008ull, gc); }
      st_wt8(WIN + 0x15000ull, (u64)t);
      u64 ge = gt(); st_u64(RE + 8ull*(t-1), ge);
    }
    __syncthreads();
  }
  if (tid == 0) C[1] = 3u;
  return;
}
"""

# ZWIN : remise a zero de la fenetre + depot du TAG ; ROUNDS pour le rechauffeur lien
CU_ZWIN = CU_COMMON + r"""
extern "C" __global__ void kg(u32* B, u32* Z){
  if (blockIdx.x != 0) return;
  const u32 tid = threadIdx.x, T = __BX__;
  const u64 WIN = (u64)__WIN__;
  volatile u32* C = (volatile u32*)CTRL0;
  if (tid == 0){ C[0] = 0xC0FFEE51u; C[1] = 0u; }
  __syncthreads();
  for (u32 r = 0; r < __ROUNDS__; r++){
    u64 v = (r == 0) ? 0ull : (0x5A000000ull + r);
    for (u32 i = tid; i < 0x8000ull; i += T) st_wt8(WIN + 8ull*i, v);
    asm volatile("membar.sys;");
  }
  if (tid == 0){ st_wt8(WIN + 0x17010ull, __TAG__); }
  asm volatile("membar.sys;");
  __syncthreads();
  if (tid == 0) C[1] = 3u;
  return;
}
""".replace("CTRL0", "__CTRL__")

def fill(tpl, kv):
    s = tpl
    for k, v in kv.items():
        s = s.replace(k, str(v))
    return s

# ---------- 5) hooks JIT : injection corps nvcc + court-circuit compile_cached ----------
from tinygrad.renderer.ptx import PTXRenderer
onv.NVDevice.renderers = [PTXRenderer]
from tinygrad.runtime.support.compiler_cuda import NVPTXCompiler

# PIEGE cache tinygrad : cle = AST. Un ZWIN avec TAG immediat different doit etre un
# AST different -> un PID par TAG (21=prewarm EXIT, 22=heat, 23=zwin@tagSEQ, 24=zwin@tagPIPE).
# Les push (11/12) sont TAG-agnostiques (TAG lu dans la fenetre a l'entree du noyau).
PID2SPEC = {11: "push_seq", 12: "push_pipe", 21: "zwin_exit", 22: "heat", 23: "zwin_seq", 24: "zwin_pipe"}
MK = lambda pid: 0x6E000000 | pid
TAG_SEED = int(time.time() * 1000) & 0xFFFF
TAG_SEQ = 0xBEEF0000 | (0x1000 + TAG_SEED)
TAG_PIPE = 0xBEEF0000 | TAG_SEED
TAGARGS = {21: EXIT_SENT, 22: 0, 23: TAG_SEQ, 24: TAG_PIPE}

def build_cu(pid, grid, bx):
    if pid in (11, 12):
        kv = {"__GRID__": grid, "__BX__": bx, "__WIN__": "0x%x" % win_va, "__CTRL__": "0x%x" % CTRL,
              "__SRC__": "0x%x" % SRCV, "__RS__": "0x%x" % RS, "__RE__": "0x%x" % RE,
              "__N__": N, "__BURST__": BURST, "__PAYW__": PAY // 8, "__PAYV__": PAY // 16,
              "__SEQ__": 1 if pid == 11 else 0, "__DL__": DL_NS}
        return fill(CU_PUSH, kv)
    tag = TAGARGS[pid]
    kv = {"__GRID__": grid, "__BX__": bx, "__WIN__": "0x%x" % win_va, "__CTRL__": "0x%x" % CTRL,
          "__ROUNDS__": 1 if pid == 21 else 192, "__TAG__": "0x%x" % tag}
    return fill(CU_ZWIN, kv)

_nvcc_count = {"n": 0}

def nvcc_ptx(cu, tag):
    p = os.path.join(BASE, "k_%s.cu" % tag)
    ptx = os.path.join(BASE, "k_%s.ptx" % tag)
    with open(p, "w") as f:
        f.write(cu)
    r = subprocess.run([NVCC, "-ptx", "-arch=sm_86", "-o", ptx, p], capture_output=True, text=True, timeout=120)
    if r.returncode != 0:
        raise RuntimeError("nvcc KO %s: %s" % (tag, r.stderr[:600]))
    _nvcc_count["n"] += 1
    note("PTX OK (%d) %s" % (_nvcc_count["n"], tag))
    return open(ptx).read()

def my_body(myptx):
    m = re.search(r"extern\s*\"C\"\s*\.visible\s+\.entry\s+\w+\s*\((.*?)\)[^{]*\{", myptx, re.S)
    if not m:
        m = re.search(r"\.visible\s+\.entry\s+\w+\s*\((.*?)\)[^{]*\{", myptx, re.S)
    params = re.findall(r"\.param\s+\.u64\s+(\w+)", m.group(1))
    body = myptx[myptx.index("{", m.end() - 1) + 1:]
    body = body[:body.rindex("}")]
    return params, body

NVPTXCompiler._orig_compile = NVPTXCompiler.compile

def compile_patched(self, src):
    m = re.search(r"\.visible\s+\.entry\s+(\w+)\s*\((.*?)\)\s*(?:\.\w+[^\n]*\n\s*)*\{", src, re.S)
    if not m:
        note("INJ: pas d'entry — compile originale")
        return NVPTXCompiler._orig_compile(self, src)
    entry = m.group(1)
    u64s = re.findall(r"\.param\s+\.u64\s+(\w+)", m.group(2))
    pid = None
    for p in range(1, 64):
        mk = MK(p)
        if str(mk) in src or ("0x%x" % mk) in src:
            pid = p
            break
    if pid is None or pid not in PID2SPEC:
        return NVPTXCompiler._orig_compile(self, src)
    gm = re.match(r"E_(\d+)_(\d+)(?:_(\d+))?", entry)
    mm = re.search(r"\.maxntid\s+(\d+)", src)
    if gm:
        grid = int(gm.group(1))
        bx = int(mm.group(1)) if mm else int(gm.group(2))
    else:
        bx = int(mm.group(1)) if mm else 32
        grid = 1
        note("INJ: entree %s sans E_g_bx — fallback bx=%d" % (entry, bx))
    if bx < 8:
        raise RuntimeError("GEOM bx=%d trop petit pour pousser PAY (entry=%s) — echec bruyant" % (bx, entry))
    tagk = "%s_g%d_b%d_t%s" % (PID2SPEC[pid], grid, bx, hex(TAGARGS[pid]) if pid in TAGARGS else "-")
    memo = compile_patched.__dict__.setdefault("memo", {})
    if tagk in memo:
        return memo[tagk]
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

# ---------- 6) prewarm (cubin memoise AVANT tout partenaire, piege X51v) ----------
def launch(pid):
    b = (ctrl_t + MK(pid))
    b.realize()

note("ETAT_GPU_AVANT_PREWARM: %s prod=%s" % (nvstate(), prodcode()))
launch(21)                          # compile + charge zwin/exit (partenaire absent)
launch(11); launch(12)              # prewarm push seq/pipe (TAG sentinel -> sortie immediates)
note("prewarm OK — cubins memoises (nvcc=%d)" % _nvcc_count["n"])

# rechauffeur lien : ZWIN-heat 192 rounds x 256 KiB = 48 MiB de poussees st.wt
launch(22)
note("heat OK — %s" % nvstate())

# ---------- 7) bancs J1 SEQ puis PIPE ----------
def run_bench(seq):
    mode = "SEQ" if seq else "PIPE"
    pid = 11 if seq else 12
    TAG = TAG_SEQ if seq else TAG_PIPE
    print("=== BENCH J1 %s ===" % mode, flush=True)
    launch(23 if seq else 24)       # purge fenetre + depot TAG (AST unique par tag)
    logn = "r22e_amd_j1_%s.log" % mode.lower()
    lfd = open(os.path.join(BASE, logn), "w")
    partner = subprocess.Popen([os.path.join(BASE, "r22e_amd"), str(dma_fd), str(WINSZ), str(N),
                                BDF, str(BURST), str(1 if seq else 0), str(TAG)],
                               pass_fds=(dma_fd,), stdout=lfd, stderr=subprocess.STDOUT)
    ready = False
    dl = time.time() + 120
    while time.time() < dl and not ready:
        try:
            buf = open(os.path.join(BASE, logn)).read()
        except Exception:
            buf = ""
        if "READY" in buf:
            ready = True
        if "AMD_KO" in buf:
            print("PARTNER_KO\n%s" % buf, flush=True)
            partner.kill(); lfd.close(); sys.exit(8)
        if not ready:
            time.sleep(0.05)
    if not ready:
        print("PARTNER_TIMEOUT", flush=True)
        partner.terminate(); lfd.close(); sys.exit(8)
    print("PARTNER_READY bench=J1 mode=%s TAG=0x%x" % (mode, TAG), flush=True)
    launch(pid)                     # bloquant jusqu'a sortie du resident (N echanges)
    rc = partner.wait(timeout=180)
    lfd.close()
    ctrl = ctrl_t.numpy().astype(np.uint32)
    magic, stn = int(ctrl[0]), int(ctrl[1])
    if magic != 0xC0FFEE52:
        print("PTX_NON_LU magic=%08x" % magic, flush=True)
        sys.exit(9)
    rS = rS_t.numpy().astype(np.uint32); rE = rE_t.numpy().astype(np.uint32)
    for t in range(1, N + 1):
        gs = int(rS[2 * t - 1]) << 32 | int(rS[2 * t - 2])
        ge = int(rE[2 * t - 1]) << 32 | int(rE[2 * t - 2])
        print("V1 %d %d %d" % (t, gs, ge), flush=True)
    print("NV_DONE bench=1 mode=%s done=%d stn=%d rc_partner=%d" % (mode, 1 if stn == 3 else 0, stn, rc), flush=True)
    if stn != 3:
        note("BENCH %s : STN=%d (sentinelle non 3) — donnees suspectes" % (mode, stn))

note("ETAT_GPU_AVANT_BANC: %s prod=%s" % (nvstate(), prodcode()))
run_bench(1)
run_bench(0)
note("ETAT_GPU_APRES_BANC: %s prod=%s" % (nvstate(), prodcode()))

with open(RES, "w") as f:
    json.dump(dict(ts=time.strftime("%Y-%m-%dT%H:%M:%S"),
                   machine="NVIDIA initiator + AMD partner; deployment identifiers supplied by environment",
                   chemin="J1_DIRECT_VRAM_ESC220", win_va=hex(win_va), winsz=WINSZ,
                   gem_domain="VRAM(0x4)+NO_CPU", sgtDma0=hex(xp.sgtDma0), sgtHasPages=xp.sgtHasPages,
                   placement=placement, per=PER, nb=NB, n=N, burst=BURST, pay=PAY,
                   nvcc_compiles=_nvcc_count["n"]), f, indent=1)
note("RESULTATS_R22E_meta.json ecrit. nvcc=%d" % _nvcc_count["n"])
sys.stdout.flush()
os._exit(0)
