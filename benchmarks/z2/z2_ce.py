#!/usr/bin/env python3
# z2_ce.py — Z2/E2: the NVIDIA copy engine reads/writes the same direct rBAR window
# (escape220, racine seulement) que le banc SM Z1 (3,54 Go/s lecture / 13,03 ecriture).
# CE et SM partagent les memes PTE GMMU : si le CE lit a ~13 Go/s -> le plafond 3,54 est
# cote maitre SM (chemin SM vers PTE VOL=1), pas les PTE ni le repondeur. Si le CE lit a
# ~3,5 -> PTE/repondeur (discrimine ensuite par E3 : lectures CPU des BAR).
# mecanique CE reprise d'un banc NVC6B5 LAUNCH_DMA prouve, et d'une fenetre
# escape220 + map46 + UVM dont l'ABI de 88 octets a ete verifiee.
# Env: Z2_MODE=escape|gtt (def escape) Z2_WINSZ (64MiB) Z2_CHUNK (8MiB) Z2_REPS (8) Z2_TMO_MS.
import os, sys, json, ctypes, time, fcntl, mmap as _mmap
os.environ.setdefault("DEV", "NV")
if os.environ.get("DP2P_TINYGRAD_PATH"):
    sys.path.insert(0, os.environ["DP2P_TINYGRAD_PATH"])
MODE   = os.environ.get("Z2_MODE", "escape")
WINSZ  = int(os.environ.get("Z2_WINSZ", str(64 << 20)))
CHUNK  = int(os.environ.get("Z2_CHUNK", str(8 << 20)))
REPS   = int(os.environ.get("Z2_REPS", "8"))
TMO_MS = float(os.environ.get("Z2_TMO_MS", "120000"))
FLAGS  = 0
ALIGN  = 0x200000
BDF = os.environ.get("DP2P_AMD_BDF", ""); RENDER = f"/dev/dri/by-path/pci-{BDF}-render" if BDF else ""
if not BDF:
    print("Set DP2P_AMD_BDF to the AMD PCI BDF before running this bench"); sys.exit(2)
X = os.environ.get("DP2P_WORKDIR", "."); RESULTS = X + "/RESULTS.json"
def log(*a): print(time.strftime("[%H:%M:%S] "), *a, flush=True)
def note(section, **kv):
    try: j = json.load(open(RESULTS))
    except Exception: j = {}
    j.setdefault(section, {}).update(kv); j[section]["ts"] = time.strftime("%Y-%m-%dT%H:%M:%S")
    j["updated"] = j[section]["ts"]
    tmp = RESULTS + ".tmp"; json.dump(j, open(tmp, "w"), indent=1); os.replace(tmp, RESULTS)
def pattern(o): return 0x5A5A000000000000 - (o * 7919)

# ---------------- fenetre cote exporteur AMD (GEM + prime + mmap CPU) ----------------
def amd_gem():
    from ctypes import Structure, c_uint32, c_uint64
    fd_drm = os.open(RENDER, os.O_RDWR | os.O_CLOEXEC)
    class GEM_IN(Structure):
        _fields_ = [("bo_size", c_uint64), ("alignment", c_uint64), ("domains", c_uint64), ("domain_flags", c_uint64)]
    class GEM_OUT(ctypes.Union):
        _fields_ = [("handle", c_uint32), ("pad", c_uint32)]
    class GEM(ctypes.Union):
        _fields_ = [("in_", GEM_IN), ("out", GEM_OUT)]
    def iowr(size, nr): return (3 << 30) | (size << 16) | (ord("d") << 8) | nr
    g = GEM()
    if MODE == "gtt": g.in_ = GEM_IN(WINSZ, 0x1000, 0x2, 0)
    else:             g.in_ = GEM_IN(WINSZ, ALIGN, 0x4, (1 << 1))
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(GEM), 0x40), g)
    class PRIME(Structure):
        _fields_ = [("handle", c_uint32), ("flags", c_uint32), ("fd", c_uint32)]
    pr = PRIME(g.out.handle, 0, -1)
    fcntl.ioctl(fd_drm, iowr(ctypes.sizeof(PRIME), 0x2d), pr)
    return fd_drm, g.out.handle, pr.fd
fd_drm, gem_h, dma_fd = amd_gem()
try:
    amap = _mmap.mmap(dma_fd, WINSZ)   # vue CPU rw de la fenetre AMD (WC ecritures / UC lectures)
    amv = memoryview(amap).cast("Q")
except PermissionError:
    try:
        amap = _mmap.mmap(dma_fd, WINSZ, prot=_mmap.PROT_READ)  # lecture seule suffit pour les jalons
        amv = memoryview(amap).cast("Q")
    except Exception as ex2:
        amap = None; amv = None
        log("mmap fenetre AMD IMPOSSIBLE (%r) -> jalons ecritures non disponibles; lecture CE quand meme mesuree" % ex2)

from tinygrad import Device
import tinygrad.runtime.ops_nv as onv
d = Device["NV"]; ng = onv.nv_gpu; iface = d.iface
d.wait_timeout_ms = TMO_MS

def map46(hMem, va_try, length=WINSZ):
    q = ng.NVOS46_PARAMETERS(hClient=iface.root, hDevice=d.nvdevice, hDma=d.virtmem, hMemory=hMem,
                             offset=0, length=length, flags=FLAGS, dmaOffset=va_try)
    onv.nv_iowr(iface.fd_ctl, ng.NV_ESC_RM_MAP_MEMORY_DMA, q)
    if q.status != 0: raise RuntimeError(f"map46 st=0x{q.status:x}")
    return q.dmaOffset
def uvm_map(hMem, va, length=WINSZ):
    iface.uvm(ng.UVM_CREATE_EXTERNAL_RANGE, ng.UVM_CREATE_EXTERNAL_RANGE_PARAMS(base=va, length=length))
    attrs = (ng.UvmGpuMappingAttributes * 256)(ng.UvmGpuMappingAttributes(gpuUuid=iface.gpu_uuid, gpuMappingType=1))
    iface.uvm(ng.UVM_MAP_EXTERNAL_ALLOCATION, ng.UVM_MAP_EXTERNAL_ALLOCATION_PARAMS(base=va, length=length,
        rmCtrlFd=iface.fd_ctl.fd, hClient=iface.root, hMemory=hMem, gpuAttributesCount=1,
        perGpuAttributes=attrs, mapped_gpu_ids=[iface.gpu_uuid]))

class X51ESC(ctypes.Structure):
    _fields_ = [("fd", ctypes.c_int32), ("op", ctypes.c_uint32), ("deviceId", ctypes.c_uint32),
                ("hClient", ctypes.c_uint32), ("hDevice", ctypes.c_uint32), ("hVaspace", ctypes.c_uint32),
                ("mapOffset", ctypes.c_uint64), ("mapLength", ctypes.c_uint64),
                ("hOsMemKernel", ctypes.c_uint32), ("hOsMemUser", ctypes.c_uint32),
                ("dmaOffset", ctypes.c_uint64), ("importedSize", ctypes.c_uint64),
                ("sgtDma0", ctypes.c_uint64), ("sgtHasPages", ctypes.c_uint32), ("sgtNents", ctypes.c_uint32),
                ("status", ctypes.c_int32)]
assert ctypes.sizeof(X51ESC) == 88

va_try = iface._alloc_gpu_vaddr(WINSZ, alignment=ALIGN)
if MODE == "escape":
    gid = iface.gpus_info[iface.device_id].gpu_id
    xp = X51ESC(); xp.fd = dma_fd; xp.op = 0; xp.deviceId = gid; xp.hClient = iface.root
    xp.hDevice = d.nvdevice; xp.hVaspace = 0; xp.mapOffset = 0; xp.mapLength = 0; xp.status = 0x7E7E7E7E
    try: onv.nv_iowr(iface.fd_dev, 220, xp)
    except OSError as ex: log("escape OSError:", repr(ex))
    stx = xp.status & 0xffffffff
    log(f"escape220 status=0x{stx:08x} hUser=0x{xp.hOsMemUser:x} sgtHasPages={xp.sgtHasPages}")
    if stx != 0 or xp.sgtHasPages != 0:
        note("ce_rbar", verdict="ESCAPE_KO", status_hex=hex(stx))
        log("VERDICT: escape220 refuse (attendu 0x1b sans root) ou GTT_pages — relancer sous [REMOTE_COMMAND]")
        sys.exit(4)
    hOs = xp.hOsMemUser; placement = "VRAM_rBAR"
else:
    class NV_OSDESC(ctypes.Structure):
        _fields_ = [("type", ctypes.c_uint32), ("flags", ctypes.c_uint32), ("attr", ctypes.c_uint32),
                    ("attr2", ctypes.c_uint32), ("descriptor", ctypes.c_uint64), ("limit", ctypes.c_uint64),
                    ("descriptorType", ctypes.c_uint32), ("tag", ctypes.c_uint32)]
    o = NV_OSDESC(); o.attr = (3 << 25) | (1 << 27); o.descriptor = dma_fd
    o.limit = WINSZ - 1; o.descriptorType = 4
    hOs = iface.rm_alloc(d.nvdevice, 0x0071, o); placement = "GTT"
win_va = map46(hOs, va_try); uvm_map(hOs, win_va)
log(f"fenetre mode={MODE} placement={placement} VA=0x{win_va:x} size=0x{WINSZ:x}")

# ---------------- local NVIDIA FB staging + dma-buf export (CPU witness) ----------------
attr = 0; attr2 = (1 << 2) | 8
fl = ng.NVOS32_ALLOC_FLAGS_MAP_NOT_REQUIRED | ng.NVOS32_ALLOC_FLAGS_MEMORY_HANDLE_PROVIDED \
   | ng.NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE | ng.NVOS32_ALLOC_FLAGS_IGNORE_BANK_PLACEMENT \
   | ng.NVOS32_ALLOC_FLAGS_PERSISTENT_VIDMEM
ap = ng.NV_MEMORY_ALLOCATION_PARAMS(owner=iface.root, alignment=0x1000, offset=0, limit=WINSZ - 1,
                                    format=6, size=WINSZ, type=ng.NVOS32_TYPE_IMAGE, attr=attr, attr2=attr2, flags=fl)
hMemB = iface.rm_alloc(d.nvdevice, ng.NV1_MEMORY_USER, ap)
fb_va = map46(hMemB, iface._alloc_gpu_vaddr(WINSZ, alignment=0x1000)); uvm_map(hMemB, fb_va)
class NV_EXPORT(ctypes.Structure):
    _fields_ = [("fd", ctypes.c_int32), ("hClient", ctypes.c_uint32),
                ("totalObjects", ctypes.c_uint32), ("numObjects", ctypes.c_uint32), ("index", ctypes.c_uint32),
                ("totalSize", ctypes.c_uint64), ("mappingType", ctypes.c_uint8), ("bAllowMmap", ctypes.c_uint8),
                ("handles", ctypes.c_uint32 * 128), ("offsets", ctypes.c_uint64 * 128), ("sizes", ctypes.c_uint64 * 128),
                ("status", ctypes.c_uint32)]
e = NV_EXPORT(); e.fd = -1; e.hClient = iface.root; e.totalObjects = 1; e.numObjects = 1; e.index = 0
e.totalSize = WINSZ; e.mappingType = 0; e.bAllowMmap = 1
e.handles[0] = hMemB; e.offsets[0] = 0; e.sizes[0] = WINSZ
onv.nv_iowr(iface.fd_dev, ng.NV_ESC_EXPORT_TO_DMABUF_FD, e)
if e.status != 0 or e.fd < 0: log("EXPORT W_B st=0x%x -> ABANDON" % e.status); sys.exit(5)
fbmap = _mmap.mmap(e.fd, WINSZ)      # vue CPU du staging FB
fbmv = memoryview(fbmap).cast("Q")

def ce_copy_words(src, dst, nbytes):
    w = list(onv.nvm(4, ng.NVC6B5_OFFSET_IN_UPPER, (src >> 32) & 0xFFFFFFFF, src & 0xFFFFFFFF,
                     (dst >> 32) & 0xFFFFFFFF, dst & 0xFFFFFFFF))
    w += list(onv.nvm(4, ng.NVC6B5_LINE_LENGTH_IN, nbytes))
    w += list(onv.nvm(4, ng.NVC6B5_LAUNCH_DMA, onv.nv_flags("NVC6B5_LAUNCH_DMA",
              data_transfer_type="non_pipelined", src_memory_layout="pitch", dst_memory_layout="pitch")))
    return w

def fill(mv):
    t0 = time.perf_counter()
    for k in range(WINSZ // 8): mv[k] = pattern(k * 8)
    log(f"prefill motif : {(WINSZ/(time.perf_counter()-t0))/1e9:.2f} GB/s (WC)")
def clear(mv):
    for k in range(WINSZ // 8): mv[k] = 0

def run_dir(tag, src_base, dst_base, watch_mv, exact=True):
    words = []
    for k in range(REPS):
        words += ce_copy_words(src_base + k*CHUNK, dst_base + k*CHUNK, CHUNK)
    t0 = time.perf_counter()
    d._submit_cmds("COPY:0", *words)
    marks = []; deadline = t0 + TMO_MS/1000.0
    for k in range(REPS):
        idx = (k*CHUNK + CHUNK - 8) // 8
        want = pattern(k*CHUNK + CHUNK - 8)
        while (watch_mv[idx] != want) if exact else (watch_mv[idx] == 0):
            if time.perf_counter() > deadline:
                log("TIMEOUT jalon", k); note(tag, verdict="TIMEOUT", k=k)
                if exact: sys.exit(6)
                marks.append(time.perf_counter()); break
        marks.append(time.perf_counter())
    durs = [marks[0] - t0] + [marks[k] - marks[k-1] for k in range(1, REPS)]
    gbs = [CHUNK / dt / 1e9 for dt in durs]
    chain_gb = REPS * CHUNK / (marks[-1] - t0) / 1e9
    log(f"{tag}: durs_ms={[round(1000*x,3) for x in durs]}")
    log(f"{tag}: GB/s={[round(x,3) for x in gbs]} median={round(sorted(gbs)[len(gbs)//2],3)} CHAINE={round(chain_gb,3)} Go/s (total/{marks[-1]-t0:.4f}s)")
    return gbs, chain_gb

def verify_samples(tag, mv, n=64):
    bad = 0
    step = WINSZ // n
    for o in range(0, WINSZ, step):
        if mv[o // 8] != pattern(o): bad += 1
    log(f"{tag}: echantillons CPU {n}, mauvais {bad}")
    return bad

for trial in range(2):
    # Ordre qui ne depend PAS de la capacite d'ECRITURE CPU de la fenetre :
    #  1) prefill FB (mmap NV, toujours ecrivable) avec le motif ;
    #  2) CE ECRTIT window <- FB : jalons lus via amap (RO suffit) ; si amap impossible -> WRITE lance
    #     sans jalons (timing perdu) mais la fenetre recoit quand meme le motif ;
    #  3) remise a zero de FB ;
    #  4) CE LIT window -> FB : jalon exact = motif (la fenetre contient le motif du pas 2) ; verification
    #     d'echantillons par l'hote dans FB.
    fill(fbmv)
    if amv is not None:
        gB, chainB = run_dir(f"ceB_t{trial}", fb_va, win_va, amv)
        medB = round(sorted(gB)[REPS//2], 4); allB = [round(x,3) for x in gB]
    else:
        words = []
        for k in range(REPS):
            words += ce_copy_words(fb_va + k*CHUNK, win_va + k*CHUNK, CHUNK)
        d._submit_cmds("COPY:0", *words); time.sleep(2.0)
        log(f"ceB_t{trial}: WRITE lance sans jalon (amap absent) ; sert a prefiller la fenetre")
        medB = None; allB = None; chainB = None
    clear(fbmv)
    gA, chainA = run_dir(f"ceA_t{trial}", win_va, fb_va, fbmv)
    badA = verify_samples(f"ceA_t{trial}", fbmv)
    note(f"ce_{MODE}_trial{trial}", placement=placement, win_va=hex(win_va), chunk=CHUNK, reps=REPS,
         ce_read_gbs_med=round(sorted(gA)[REPS//2],4), ce_read_all=[round(x,3) for x in gA], ce_read_bad=badA,
         ce_read_chain=round(chainA,4), ce_write_chain=(round(chainB,4) if chainB else None),
         ce_write_gbs_med=medB, ce_write_all=allB)
log("FIN z2_ce")
