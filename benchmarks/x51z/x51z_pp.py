#!/usr/bin/env python3
# X51z_pp.py — ping-pong PUSH-PUSH cross-vendor (chaque cote ecrit dans la memoire
# locale de l'autre, chacun poll SA memoire).
#  W_A = AMD GEM window (GTT or VRAM via the configured escape path): NVIDIA pushes, AMD polls locally.
#  W_B = FB-NVIDIA alloue par tinygrad, exporte NV_ESC_EXPORT_TO_DMABUF_FD (escape 217),
#        importe AMD via KFD (x44) : AMD y pousse l'ack, NV poll local (ld.acquire.sys).
# inspire de x51w_pp.py (recettes identiques), variantes: X51Z_MODE=gtt|escape,
# X51Z_N, X51Z_POLL (mode polling AMD), X51Z_TAG.
import os, sys, json, ctypes, struct, subprocess, time, re
os.environ.setdefault("DEV", "NV")
if os.environ.get("DP2P_TINYGRAD_PATH"):
    sys.path.insert(0, os.environ["DP2P_TINYGRAD_PATH"])

MODE = os.environ.get("X51Z_MODE", "gtt")
BDF = os.environ.get("DP2P_AMD_BDF", "")
RENDER = f"/dev/dri/by-path/pci-{BDF}-render" if BDF else ""
if not BDF:
    print("Set DP2P_AMD_BDF to the AMD PCI BDF before running this bench"); sys.exit(2)
WINSZ = 0x10000
PP_N = int(os.environ.get("X51Z_N", "10000"))
NELEM_A = 16 + 4 * PP_N + 16          # u32 : header 64B + tpush 8N + tack 8N + marge
WORK = os.environ.get("DP2P_WORKDIR", ".")
LOGD = os.path.join(WORK, "logs"); os.makedirs(LOGD, exist_ok=True)
RESULTS = os.path.join(WORK, "RESULTS.json")

def now(): return time.strftime("%H:%M:%S")
def log(*a):
    print(f"[{now()}] " + " ".join(str(x) for x in a), flush=True)
def note(section, **kv):
    try: j = json.load(open(RESULTS))
    except Exception: j = {}
    j.setdefault(section, {}).update(kv); j[section]["ts"] = time.strftime("%Y-%m-%dT%H:%M:%S")
    j["updated"] = time.strftime("%Y-%m-%dT%H:%M:%S")
    tmp = RESULTS + ".tmp"; json.dump(j, open(tmp, "w"), indent=1); os.replace(tmp, RESULTS)
def sysinfo():
    out = {}
    for k in ("mem_info_vram_used", "mem_info_gtt_used"):
        try: out[k] = int(open(f"/sys/bus/pci/devices/{BDF}/{k}").read().strip())
        except Exception: out[k] = -1
    return out

# ---------- 1) W_A : AMD GEM (GTT by default, forced VRAM if escape) ----------
def amd_gem(vram):
    import fcntl
    from ctypes import Structure, c_uint32, c_uint64
    fd_drm = os.open(RENDER, os.O_RDWR | os.O_CLOEXEC)
    class GEM_IN(Structure):
        _fields_ = [("bo_size", c_uint64), ("alignment", c_uint64), ("domains", c_uint64), ("domain_flags", c_uint64)]
    class GEM_OUT(ctypes.Union):
        _fields_ = [("handle", c_uint32), ("pad", c_uint32)]
    class GEM(ctypes.Union):
        _fields_ = [("in_", GEM_IN), ("out", GEM_OUT)]
    def iowr(size, nr): return (3 << 30) | (size << 16) | (ord('d') << 8) | nr
    g = GEM()
    g.in_ = GEM_IN(WINSZ, 0x1000, 0x4 if vram else 0x2, (1 << 1) if vram else 0)
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(GEM), 0x40 + 0x00), g)
    handle = g.out.handle
    class PRIME(Structure):
        _fields_ = [("handle", c_uint32), ("flags", c_uint32), ("fd", c_uint32)]
    pr = PRIME(handle, 0, -1)
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(PRIME), 0x2d), pr)
    log(f"AMD GEM handle={handle} prime_fd={pr.fd} ({BDF}, {'VRAM' if vram else 'GTT'})")
    return fd_drm, handle, pr.fd

m0 = sysinfo()
fd_drm, gem_h, dma_fd = amd_gem(MODE == "escape")
m1 = sysinfo(); d_gem = {k: m1[k] - m0[k] for k in m1}
log("DELTA GEM:", d_gem)

from tinygrad import Device
import tinygrad.runtime.ops_nv as onv
d = Device["NV"]; ng = onv.nv_gpu; iface = d.iface

class X51ESC(ctypes.Structure):
    _fields_ = [("fd", ctypes.c_int32), ("op", ctypes.c_uint32), ("deviceId", ctypes.c_uint32),
                ("hClient", ctypes.c_uint32), ("hDevice", ctypes.c_uint32), ("hVaspace", ctypes.c_uint32),
                ("mapOffset", ctypes.c_uint64), ("mapLength", ctypes.c_uint64),
                ("hOsMemKernel", ctypes.c_uint64), ("hOsMemUser", ctypes.c_uint64),
                ("dmaOffset", ctypes.c_uint64), ("importedSize", ctypes.c_uint64),
                ("sgtDma0", ctypes.c_uint64), ("sgtHasPages", ctypes.c_uint32), ("sgtNents", ctypes.c_uint32),
                ("status", ctypes.c_int32)]

SENTINEL = 0x7E7E7E7E
hOs = None; win_va = None; via = ""; placement = "GTT?"

def map46(hMem, va_try, length=WINSZ):
    flags = (ng.NVOS46_FLAGS_PAGE_SIZE_4KB << 8) | (ng.NVOS46_FLAGS_CACHE_SNOOP_ENABLE << 4) | (ng.NVOS46_FLAGS_DMA_OFFSET_FIXED_TRUE << 15)
    q = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                             offset=0, length=length, flags=flags, dmaOffset=va_try)
    onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q)
    if q.status != 0:
        q2 = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                                  offset=0, length=length,
                                  flags=(ng.NVOS46_FLAGS_PAGE_SIZE_4KB << 8) | (ng.NVOS46_FLAGS_CACHE_SNOOP_ENABLE << 4),
                                  dmaOffset=0)
        onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q2)
        if q2.status != 0: raise RuntimeError(f"map46 st=0x{q.status:x} puis 0x{q2.status:x}")
        return q2.dmaOffset, "auto-VA"
    return q.dmaOffset, "fixed-VA"

def uvm_map(hMem, va, length=WINSZ):
    try:
        iface.uvm(ng.UVM_CREATE_EXTERNAL_RANGE, ng.UVM_CREATE_EXTERNAL_RANGE_PARAMS(base=va, length=length))
        attrs = (ng.UvmGpuMappingAttributes * 256)(ng.UvmGpuMappingAttributes(gpuUuid=iface.gpu_uuid, gpuMappingType=1))
        iface.uvm(ng.UVM_MAP_EXTERNAL_ALLOCATION, ng.UVM_MAP_EXTERNAL_ALLOCATION_PARAMS(base=va, length=length,
                    rmCtrlFd=iface.fd_ctl.fd, hClient=iface.root, hMemory=hMem, gpuAttributesCount=1,
                    perGpuAttributes=attrs, mapped_gpu_ids=[iface.gpu_uuid]))
        return "+UVM"
    except Exception as ex:
        return f"(UVM KO {ex})"

va_try = iface._alloc_gpu_vaddr(WINSZ, alignment=0x1000)
if MODE == "escape":
    gid = iface.gpus_info[iface.device_id].gpu_id
    xp = X51ESC(); xp.fd = dma_fd; xp.op = 0; xp.deviceId = gid; xp.hClient = iface.root
    xp.hDevice = d.nvdevice; xp.hVaspace = 0; xp.mapOffset = 0; xp.mapLength = 0; xp.status = SENTINEL
    try: onv.nv_iowr(iface.fd_dev, 220, xp)
    except OSError as e: log("escape OSError:", e)
    stx = xp.status & 0xffffffff
    log(f"escape220 status=0x{stx:08x} hUser=0x{xp.hOsMemUser:x} sgt0=0x{xp.sgtDma0:x} hasPages={xp.sgtHasPages}")
    if stx != 0:
        log("escape indispo (0x1B=root/patch absent) -> repli GTT")
        note("step1_wa", verdict="ESCAPE_UNAVAIL", status_hex=hex(stx)); MODE = "gtt"
        os.close(fd_drm); os.close(dma_fd)
        fd_drm, gem_h, dma_fd = amd_gem(False)
    else:
        hOs = xp.hOsMemUser
        placement = "VRAM_rBAR" if xp.sgtHasPages == 0 else "GTT_pages"
        win_va, how = map46(hOs, va_try)
        via = f"escape220+map46{how}"
if MODE == "gtt":
    class NV_OSDESC(ctypes.Structure):
        _fields_ = [("type", ctypes.c_uint32), ("flags", ctypes.c_uint32), ("attr", ctypes.c_uint32), ("attr2", ctypes.c_uint32),
                    ("descriptor", ctypes.c_uint64), ("limit", ctypes.c_uint64), ("descriptorType", ctypes.c_uint32), ("tag", ctypes.c_uint32)]
    o = NV_OSDESC(); o.attr = (3 << 25) | (1 << 27); o.descriptor = dma_fd; o.limit = WINSZ - 1; o.descriptorType = 4
    hOs = iface.rm_alloc(d.nvdevice, 0x0071, o)
    win_va, how = map46(hOs, va_try)
    via = f"0x0071+map46{how}"
    placement = "GTT"
m2 = sysinfo(); d_imp = {k: m2[k] - m1[k] for k in m2}
via += uvm_map(hOs, win_va)   # comme x51w: map46 SEUL ne suffit pas pour l'import
log(f"W_A via={via} VA=0x{win_va:x} placement={placement} delta_import:", d_imp)
note("step1_wa", verdict="OK", win_va=hex(win_va), via=via, placement=placement, delta_gem=d_gem, delta_import=d_imp)

# ---------- 2) W_B : FB-NVIDIA -> map dans la vaspace du canal + export dmabuf ----------
attr = (0 << 27) | 0 | 0
attr2 = (1 << 2) | 8            # GPU_CACHEABLE_YES(1)<<2 | ZBC_PREFER_NO_ZBC(8)
fl = ng.NVOS32_ALLOC_FLAGS_MAP_NOT_REQUIRED | ng.NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED \
   | ng.NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE | ng.NVOS32_ALLOC_FLAGS_IGNORE_BANK_PLACEMENT \
   | ng.NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM
ap = ng.NV_MEMORY_ALLOCATION_PARAMS(owner=iface.root, alignment=0x1000, offset=0, limit=WINSZ - 1,
                                    format=6, size=WINSZ, type=ng.NVOS32_TYPE_IMAGE, attr=attr, attr2=attr2, flags=fl)
hMemB = iface.rm_alloc(d.nvdevice, ng.NV1_MEMORY_USER, ap)
wb_va, howb = map46(hMemB, iface._alloc_gpu_vaddr(WINSZ, alignment=0x1000))
howb += uvm_map(hMemB, wb_va)
log(f"W_B hMem=0x{hMemB:x} VA=0x{wb_va:x} ({howb})")

class NV_EXPORT(ctypes.Structure):
    _fields_ = [("fd", ctypes.c_int32), ("hClient", ctypes.c_uint32),
                ("totalObjects", ctypes.c_uint32), ("numObjects", ctypes.c_uint32), ("index", ctypes.c_uint32),
                ("totalSize", ctypes.c_uint64), ("mappingType", ctypes.c_uint8), ("bAllowMmap", ctypes.c_uint8),
                ("handles", ctypes.c_uint32 * 128), ("offsets", ctypes.c_uint64 * 128), ("sizes", ctypes.c_uint64 * 128),
                ("status", ctypes.c_uint32)]
e = NV_EXPORT(); e.fd = -1; e.hClient = iface.root; e.totalObjects = 1; e.numObjects = 1; e.index = 0
e.totalSize = WINSZ; e.mappingType = 0; e.bAllowMmap = 1
e.handles[0] = hMemB; e.offsets[0] = 0; e.sizes[0] = WINSZ
onv.nv_iowr(iface.fd_dev, ng.NV_ESC_EXPORT_TO_DMABUF_FD, e)  # escape enregistre sur /dev/nvidiaN (pas nvidiactl)
if e.status != 0 or e.fd < 0:
    log(f"EXPORT W_B st=0x{e.status:x} fd={e.fd} -> ABANDON")
    note("step2_wb", verdict="EXPORT_KO", status_hex=hex(e.status)); sys.exit(5)
fdB = e.fd
log(f"W_B export dmabuf fd={fdB}")
note("step2_wb", verdict="OK", wb_va=hex(wb_va), hMemB=hex(hMemB))

# ---------- 3) injection PTX push-push ----------
from tinygrad.renderer.ptx import PTXRenderer
onv.NVDevice.renderers = [PTXRenderer]
from tinygrad.runtime.support.compiler_cuda import NVPTXCompiler

BODY = """
  .reg .u32 %r<24>;
  .reg .u64 %rd<24>;
  .reg .pred %p<8>;
  mov.u32 %r0, %tid.x;
  mov.u32 %r1, %ctaid.x;
  or.b32 %r2, %r0, %r1;
  setp.ne.u32 %p7, %r2, 0;
  @%p7 bra $Ldone;
  ld.param.u64 %rd0, [P0];
  mov.u64 %rd7, WABA;
  mov.u64 %rd6, WBVA;
  mov.u64 %rd13, 0xC0FFEE42;
  st.global.u64 [%rd0], %rd13;
  mov.u32 %r3, 0;
  st.global.u32 [%rd0+4], %r3;
  st.global.u32 [%rd0+8], %r3;
  mov.u32 %r1, 1;
  mov.u32 %r20, NVAL;
  mov.u64 %rd2, %globaltimer;
  mov.u64 %rd10, 200000000;
$La:
  cvt.u64.u32 %rd14, %r1;
  sub.u64 %rd14, %rd14, 1;
  shl.b64 %rd14, %rd14, 3;
  add.u64 %rd15, %rd0, %rd14;
  add.u64 %rd15, %rd15, 64;
  mov.u64 %rd16, %globaltimer;
  st.global.u64 [%rd15], %rd16;
  mul.lo.u32 %r5, %r1, 0x9E3779B9;
  mov.u32 %r6, 0x5EED0000;
  xor.b32 %r5, %r5, %r6;
  cvt.u64.u32 %rd8, %r1;
  shl.b64 %rd8, %rd8, 32;
  cvt.u64.u32 %rd9, %r5;
  or.b64 %rd8, %rd8, %rd9;
  st.global.wt.u64 [%rd7], %rd8;
  cvt.u64.u32 %rd17, %r1;
  mov.u32 %r12, 1500000;   // budget iterations ~ deadline 0,6 s a 400 ns/iter
$Lp:
  ld.global.POLLNV.u64 %rd18, [%rd6];
  shr.u64 %rd19, %rd18, 32;
  setp.ge.u64 %p0, %rd19, %rd17;
  @%p0 bra $Lv;
  sub.u32 %r12, %r12, 1;
  setp.eq.u32 %p1, %r12, 0;
  @%p1 bra $Lfail;
  bra $Lp;
$Lfail:
  st.global.u32 [%rd0+4], %r1;
  bra $Lfin;
$Lv:
  cvt.u32.u64 %r7, %rd19;
  cvt.u32.u64 %r10, %rd18;
  mul.lo.u32 %r8, %r7, 0x9E3779B9;
  mov.u32 %r9, 0xD00D0000;
  xor.b32 %r8, %r8, %r9;
  setp.ne.u32 %p2, %r10, %r8;
  @!%p2 bra $Lok;
  ld.global.u32 %r11, [%rd0+8];
  add.u32 %r11, %r11, 1;
  st.global.u32 [%rd0+8], %r11;
$Lok:
  mov.u64 %rd21, %globaltimer;
  cvt.u64.u32 %rd23, %r20;
  shl.b64 %rd23, %rd23, 3;
  add.u64 %rd23, %rd23, %rd14;
  add.u64 %rd22, %rd0, %rd23;
  add.u64 %rd22, %rd22, 64;
  st.global.u64 [%rd22], %rd21;
  add.u32 %r1, %r1, 1;
  setp.le.u32 %p3, %r1, %r20;
  @%p3 bra $La;
$Lfin:
  mov.u64 %rd22, %globaltimer;
  st.global.u64 [%rd0+56], %rd22;
  @%p7 bra $Ldone;
  membar.gl;   // retiree les stores stamps avant depart du CTA (pattern X51V)
$Ldone:
  exit;
"""

def compile_patched(self, src):
    m = re.search(r"\.visible\s+\.entry\s+(\w+)\s*\((.*?)\)\s*(?:\.\w+[^\n]*\n\s*)*\{", src, re.S)
    if not m: raise RuntimeError("no entry")
    u64s = re.findall(r"\.param\s+\.u64\s+(\w+)", m.group(2))
    log("INJ entry=%s params=%s W_A=0x%x W_B=0x%x" % (m.group(1), u64s, win_va, wb_va))
    pollnv = {"0": "acquire.sys", "1": "cg", "2": "cv"}[os.environ.get("X51Z_POLLNV", "0")]
    body = BODY.replace("WABA", "0x%x" % win_va).replace("WBVA", "0x%x" % wb_va) \
               .replace("NVAL", str(PP_N)).replace("POLLNV", pollnv) \
               .replace("[P0]", "[%s]" % u64s[0]).replace("[P1]", "[%s]" % u64s[1])
    new_src = src[:m.end()] + body + "\n}\n"
    open(os.path.join(WORK, "x51z_ptx_%s.txt" % MODE), "w").write(new_src)
    memo = compile_patched.__dict__.setdefault("memo", {})
    if new_src in memo: return memo[new_src]
    cubin = NVPTXCompiler._orig_compile(self, new_src)
    memo[new_src] = cubin
    return cubin
NVPTXCompiler._orig_compile = NVPTXCompiler.compile
NVPTXCompiler.compile_cached = compile_patched

# ---------- 4) run ----------
from tinygrad import Tensor
import numpy as np, statistics

def read_chrono(a2, b2):
    ra = a2.numpy().astype(np.uint32); rb = b2.numpy().astype(np.uint32)
    u32 = rb if int(rb[0]) == 0xC0FFEE42 else ra
    if int(u32[0]) != 0xC0FFEE42:
        return None
    d64 = np.frombuffer(u32.tobytes(), dtype=np.uint64)
    fail = int(u32[1]); perr = int(u32[2])
    tpush = d64[8:8 + PP_N].astype(np.int64)
    tack = d64[8 + PP_N:8 + 2 * PP_N].astype(np.int64)
    tend = int(d64[7])
    return "stamps_in_b" if u32 is rb else "stamps_in_a", fail, perr, tpush, tack, tend

# tentative 1 : prewarm (absorbe compilation; echoue a la deadline 200ms, sans partenaire)
a2 = Tensor([1] * NELEM_A)
b2 = (a2 + 1).realize()
r1 = read_chrono(a2, b2)
log("PREWARM:", "fail attendu" if (r1 and r1[1]) else "bizarre", (r1[1] if r1 else None))

env = dict(os.environ)
partner = subprocess.Popen([os.path.join(WORK, "pingpong_amd_z"), str(dma_fd), str(WINSZ), str(fdB),
                            str(PP_N), os.environ.get("X51Z_DL", "2000000000"), BDF,
                            os.environ.get("X51Z_POLL", "0"), os.environ.get("X51Z_WARM", "0")],
                           pass_fds=(dma_fd, fdB), stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
ready = ""
t_end_hand = time.time() + 90
while time.time() < t_end_hand:
    line = partner.stdout.readline().strip()
    ready = line
    if line == "READY" or line.startswith("HIP KO") or "errno" in line or "pas de 23" in line: break
log("partenaire:", ready)
if ready != "READY":
    log("VERDICT: PARTENAIRE_KO"); note("step3_pp", verdict="PARTENAIRE_KO"); sys.exit(8)

b2 = (a2 + 2).realize()
r = read_chrono(a2, b2)
if not r:
    log("PP: balises absentes"); note("step3_pp", verdict="PTX_NON_LU"); sys.exit(9)
who, fail, perr, tpush, tack, tend = r
if fail or perr: log("PP fail@%d perr=%d" % (fail, perr))

out = partner.communicate(timeout=120)[0]
log("PARTENAIRE:", out.strip()[:300])
import re as _re
m1 = _re.search(r"AMD_TSEQ=([0-9 ]+)", out); m2 = _re.search(r"AMD_TACK=([0-9 ]+)", out)
amd_err = int(_re.search(r"AMD_ERR=(\d+)", out).group(1)) if "AMD_ERR=" in out else -1
amd_tout = int(_re.search(r"AMD_TOUT=(\d+)", out).group(1)) if "AMD_TOUT=" in out else -1
amd_st = int(_re.search(r"AMD_ST=(\d+)", out).group(1)) if "AMD_ST=" in out else 0
amd_seq = int(_re.search(r"AMD_SEQ=(\d+)", out).group(1)) if "AMD_SEQ=" in out else 0
amd_slope = float(_re.search(r"AMD_SLOPE_CYC_PER_NS=([\d.]+)", out).group(1)) if "AMD_SLOPE" in out else 0.0
mPI = _re.search(r"PPINT p1=([\d.]+) p50=([\d.]+) p95=([\d.]+) min=([\d.]+) max=([\d.]+) ratio=([\d.]+)", out)
ppint = None
if mPI:
    ppint = {"p1": float(mPI.group(1)), "p50": float(mPI.group(2)), "p95": float(mPI.group(3)),
             "min": float(mPI.group(4)), "max": float(mPI.group(5)), "ratio_cyc_per_tscns": float(mPI.group(6))}

res = {}
if m1 and m2:
    tseq = np.array([int(v) for v in m1.group(1).split()], dtype=np.int64)
    tck = np.array([int(v) for v in m2.group(1).split()], dtype=np.int64)
    n2 = min(PP_N, len(tseq), len(tack))
    def lin(x_ns, y_cyc, causality):
        x = x_ns[:n2].astype(np.float64); y = tseq[:n2].astype(np.float64) if causality == "push->seq" else y_cyc[:n2].astype(np.float64)
        sf, bf = np.polyfit(x, y, 1)
        return sf, bf
    # pont A: t_push(ns) -> tseq(cycles) : rr = transit NV->AMD + poll AMD (cycles)
    # REBASE obligatoire : x ~1,8e18 -> float64 ULP 256 ns < incr 2,4e3 -> fit sans rebase = poubelle
    x0 = float(tpush[0]); tpb = tpush[:n2].astype(np.float64) - x0
    sfA, bfA = np.polyfit(tpb, tseq[:n2].astype(np.float64), 1)
    halfA = (tseq[:n2] - (sfA * tpb + bfA)) / sfA
    # pont B: tack(cycles) -> t_ack(ns) : sfB cyc/ns; rr = (sfB*tack+bfB) - tackc = transit AMD->NV + poll NV
    y0 = float(tack[0]); tkb = tack[:n2].astype(np.float64) - y0
    sfB, bfB = np.polyfit(tkb, tck[:n2].astype(np.float64) - x0, 1)  # sfB = ns/cycle
    halfB = (sfB * tkb[:n2] + bfB) - (tck[:n2].astype(np.float64) - x0)
    internal = (tck[:n2] - tseq[:n2]) / sfA  # regression croisee (secondaire)
    rtt = (tack - tpush)[:n2]
    fine = (tend - int(tpush[0])) / PP_N
    tag = os.environ.get("X51Z_TAG", "run")
    with open(os.path.join(LOGD, "x51z_pp_%s_%s_%d.csv" % (MODE, tag, int(time.time()))), "w") as fc:
        fc.write("j,tpush_ns,tack_ns,tseq_cyc,tack_cyc,rtt_ns\n")
        for j in range(n2):
            fc.write("%d,%d,%d,%d,%d,%d\n" % (j + 1, tpush[j], tack[j], tseq[j], tck[j], rtt[j]))
    def stats(v):
        return {"p1": float(np.percentile(v, 1)), "p50": float(np.median(v)),
                "p95": float(np.percentile(v, 95)), "min": float(np.min(v)), "max": float(np.max(v))}
    res = dict(rtt=stats(rtt), rtt_fine_mean_ns=float(fine),
               half_nv2amd_ns=stats(halfA), half_amd2nv_ns=stats(halfB),
               amd_internal_ns=(ppint if ppint else stats(internal)),
               slopeA_cyc_per_ns=float(sfA), slopeB_cyc_per_ns=float(sfB), amd_slope_partner=amd_slope)
    log("RTT:", json.dumps(res["rtt"]), "fine=%.1f" % fine)
    log("half NV->AMD:", json.dumps(res["half_nv2amd_ns"]))
    log("half AMD->NV:", json.dumps(res["half_amd2nv_ns"]))
    log("AMD internal:", json.dumps(res["amd_internal_ns"]))

integ = (fail == 0 and perr == 0 and amd_err == 0 and amd_tout == 0 and amd_st == 1 and amd_seq == PP_N)
log("INTEGRITE:", "OK 0 erreur" if integ else "KO", "fail@%s perr=%s amd_err=%s amd_tout=%s seq=%s/%d" %
    (fail, perr, amd_err, amd_tout, amd_seq, PP_N))
note("step3_pp", verdict="RTT_OK" if integ else "INTEGRITE_KO", n=PP_N, mode=MODE,
     nv_fail=fail, nv_perr=perr, amd_err=amd_err, amd_tout=amd_tout, amd_seq=amd_seq,
     placement=placement, win_va=hex(win_va), wb_va=hex(wb_va), **({k: res[k] for k in res} if res else {}))
log("VERDICT_PP:", "RTT_OK" if integ else "INTEGRITE_KO")
sys.exit(0 if integ else 10)
