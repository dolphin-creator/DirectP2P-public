// dp2p_ce.cpp — DirectP2P Copy-Engine transport implementation.
//
// Original DirectP2P userspace code. Copies and ports of the owner's internal work are
// covered by the Existing Works Grant to the extent those rights are held.
// The RM/ioctl contract is fixed for compatibility; do not change flags or sequences
// without replaying the corresponding reproduction tests.
//
// Third-party declarations in this file are derived from NVIDIA open-gpu-kernel-modules
// tag 615.71.09 (nv-ioctl.h and nvos.h). Upstream copyright and MIT notices are preserved
// in THIRD_PARTY_NOTICES.md and licenses/NVIDIA-COPYING-615.71.09.txt. X51-specific
// modifications are separate from the upstream notices.
#include "dp2p_ce.hpp"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <linux/ioctl.h>

namespace dp2p {

const char* statusName(Status s) {
  switch (s) {
    case Status::OK: return "OK";
    case Status::PRIVILEGE_REQUIS: return "PRIVILEGE_REQUIS";
    case Status::ESCAPE_ABSENT: return "ESCAPE_ABSENT";
    case Status::NO_DEVICE: return "NO_DEVICE";
    case Status::RM_SETUP_FAILED: return "RM_SETUP_FAILED";
    case Status::IMPORT_FAILED: return "IMPORT_FAILED";
    case Status::APERTURE: return "APERTURE";
    case Status::MAP_DMA_FAILED: return "MAP_DMA_FAILED";
    case Status::CHANNEL_FAILED: return "CHANNEL_FAILED";
    case Status::TIMEOUT: return "TIMEOUT";
    case Status::CLOSED: return "CLOSED";
    case Status::INVALID: return "INVALID";
  }
  return "?";
}

// ---------- backend reel ----------
namespace {
struct RealIo : IoOps {
  int openFd(const char* p) override { return ::open(p, O_RDWR); }
  int ioctlFd(int fd, unsigned long req, void* arg) override { return ::ioctl(fd, req, arg); }
  void* mmapFd(int fd, uint64_t len) override {
    void* p = ::mmap(nullptr, (size_t)len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    return p == MAP_FAILED ? nullptr : p;
  }
  int munmapFd(void* p, uint64_t len) override { return ::munmap(p, (size_t)len); }
  int closeFd(int fd) override { return ::close(fd); }
};
}  // namespace
IoOps* realIoOps() { static RealIo r; return &r; }

// ---------- fixed RM/X51 contract constants ----------
namespace {
constexpr int ESC_REGISTER_FD = 200 + 1;
constexpr int ESC_CHECK_VERSION = 200 + 10;
constexpr int ESC_SYS_PARAMS = 200 + 14;
constexpr int ESC_RM_CONTROL = 0x2A;
constexpr int ESC_RM_ALLOC = 0x2B;
constexpr int ESC_RM_FREE = 0x29;
constexpr int ESC_RM_UNMAP_DMA = 0x58;
constexpr int ESC_RM_MAP_MEMORY = 0x4E;
constexpr int ESC_RM_MAP_MEMORY_DMA = 0x57;
constexpr int ESC_EXPORT_DMABUF = 200 + 17;
constexpr int ESC_CARD_INFO = 200 + 0;
constexpr int NV_IOCTL_BASE = 200;
constexpr int NV_ESC_X51_IMPORT_DMABUF = NV_IOCTL_BASE + 20;  // = 220
constexpr uint32_t NV_X51_OP_IMPORT = 0u;
constexpr uint32_t NV_X51_OP_RELEASE = 1u;
constexpr uint32_t X51_SENTINEL = 0x7E7E7E7Eu;
constexpr uint32_t NV_ERR_INSUFFICIENT = 0x1Bu;

constexpr uint32_t CL_ROOT = 0x0000;
constexpr uint32_t CL_DEVICE_0 = 0x0080;
constexpr uint32_t CL_SUBDEVICE_0 = 0x2080;
constexpr uint32_t CL_MEM_VIRTUAL = 0x0070;
constexpr uint32_t CL_MEM_OSDESC = 0x0071;
constexpr uint32_t CL_MEM_LOCAL_USER = 0x0040;
constexpr uint32_t CL_MEM_SYSMEM = 0x003E;
constexpr uint32_t CL_TSG = 0xA06C;
constexpr uint32_t CL_CHAN_GPFIFO = 0xC56F;
constexpr uint32_t CL_UM_VOLTA = 0xC361;
constexpr uint32_t CL_UM_TURING = 0xC461;
constexpr uint32_t CE_CLASS = 0xC7B5;
constexpr uint32_t F46 = 0x14u;
constexpr uint32_t DESC_FILE_HANDLE = 4;
constexpr uint32_t FL_ALIGNMENT_FORCE = 0x100u;
constexpr uint32_t CTRL_GET_WORK_SUBMIT_TOKEN = 0xc36f0108u;
constexpr int USERD_GP_GET = 0x88;
constexpr int USERD_GP_PUT = 0x8c;
constexpr int RAMIN_SIZE = 4096;
constexpr int PB_SLOT = 128;            // octets par pushbuffer de slot
constexpr int RING = 16;               // entrees GPFIFO
constexpr int MAX_INFLIGHT = 12;       // plafond prudent du banc (burst <= 12/canal)
constexpr uint32_t HDR_SET_OBJECT = 0x000;
inline uint32_t HDR_INC(uint32_t m, uint32_t c) { return (1u << 29) | (c << 16) | (m >> 2); }
inline uint32_t HDR_ONE(uint32_t m) { return HDR_INC(m, 1); }

typedef struct { __u32 domain; __u8 bus, slot, function; __u16 vendor_id, device_id; } XPCI_INFO;
typedef struct {
  __u8 valid; XPCI_INFO pci; __u32 gpu_id; __u16 interrupt_line;
  __u64 reg_address, reg_size, fb_address, fb_size; __u32 minor_number; __u8 dev_name[10];
} XCARD_INFO;
typedef struct { XCARD_INFO all[32]; } XCARD_ARRAY;
typedef struct { int fd; } XRF;
struct XVER { uint32_t cmd, reply; char vs[64]; };
struct XSP { uint64_t mb; };
struct XCP { uint32_t owner, pid; char name[100]; uint64_t info; };
struct XDV { uint32_t deviceId, hCS, hTC, hTD; int32_t flags; uint64_t vaSize, vaStart, vaLimit; int32_t vaMode; };

typedef struct {
  int32_t fd; uint32_t op, deviceId, hClient, hDevice, hVaspace;
  uint64_t mapOffset, mapLength; uint32_t hOsMemKernel, hOsMemUser;
  uint64_t dmaOffset, importedSize, sgtDma0; uint32_t sgtHasPages, sgtNents; int32_t status;
} nv_ioctl_x51_import_dmabuf_t;

typedef struct { uint32_t hRoot, hParent, hNew, hClass; uint64_t pParms; uint32_t psz, status; } NVOS21;
typedef struct { uint32_t hRoot, hParent, hOld, status; } NVOS00;
typedef struct { uint32_t hClient, hObject, cmd; uint64_t pParms; uint32_t psz, status; } NVOS54;
typedef struct { uint64_t offset, limit; uint32_t hVASpace; } NV_VIRTALLOC;
typedef struct { uint32_t type, flags, attr, attr2; uint64_t descriptor, limit;
                 uint32_t descriptorType, tag; } NV_OSDESC;
typedef struct { uint32_t hClient, hDevice, hDma, hMemory; uint64_t offset, length;
                 uint32_t flags, flags2, kindOverride; uint64_t dmaOffset; uint32_t status; } NVOS46;
typedef struct { uint32_t hClient, hDevice, hDma, hMemory, flags, pad0;
                 uint64_t dmaOffset, size; uint32_t status, pad1; } NVOS47;
typedef struct { uint32_t hClient, hDevice, hMemory; uint64_t offset, length;
                 uint64_t pLinearAddress; uint32_t status, flags; } NVOS33;
typedef struct { uint32_t owner, type, flags, width, height; int32_t pitch;
                 uint32_t attr, attr2, format, comprCovg, zcullCovg;
                 uint64_t rangeLo, rangeHi, size, alignment, offset, limit, address;
                 uint32_t ctagOffset, hVASpace, internalflags, tag; int32_t numaNode; } NV_MEMALLOC;
typedef struct { int fd; uint32_t hClient, totalObjects, numObjects, index;
                 uint64_t totalSize; uint8_t mappingType, bAllowMmap;
                 uint32_t handles[128]; uint64_t offsets[128]; uint64_t sizes[128]; uint32_t status; } NV_EXPORT;
typedef struct { uint32_t hObjectError, hObjectEccError, hVASpace, engineType;
                 uint32_t bIsCallingContextVgpuPlugin, reserved, internalFlags; } NV_TSG_ALLOC;
typedef struct { uint32_t hObjectError, hObjectBuffer; uint64_t gpFifoOffset;
                 uint32_t gpFifoEntries, flags, hContextShare, hVASpace, hHandleVASpace;
                 uint32_t hUserdMemory[8]; uint64_t userdOffset[8];
                 uint32_t engineType, cid, subDeviceId, hObjectEccError;
                 struct { uint64_t base, size; uint32_t addressSpace, cacheAttrib; }
                   instanceMem, userdMem, ramfcMem, mthdbufMem;
                 uint32_t hPhysChannelGroup, internalFlags;
                 struct { uint64_t base, size; uint32_t addressSpace, cacheAttrib; }
                   errorNotifierMem, eccErrorNotifierMem;
                 uint32_t ProcessID, SubProcessID; uint32_t encryptIv[3], decryptIv[3],
                   hmacNonce[8]; uint32_t tpcConfigID; } NV_CHAN_ALLOC;

inline void mfence() { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
inline void clflush(void* p) { __asm__ __volatile__("clflush (%0)" ::"r"(p) : "memory"); }
inline double now_us() {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}

// /dev/nvidiaN identifie le minor XCARD_INFO ; deviceId reste l'instance RM.
inline bool nvidiaMinorFromPath(const char* path, uint32_t* minor) {
  if (!path || !minor) return false;
  const char* base = strrchr(path, '/');
  base = base ? base + 1 : path;
  if (strncmp(base, "nvidia", 6) != 0 || base[6] < '0' || base[6] > '9') return false;
  char* end = nullptr;
  unsigned long value = strtoul(base + 6, &end, 10);
  if (!end || *end != '\0' || value > 0xFFFFFFFFull) return false;
  *minor = (uint32_t)value;
  return true;
}

struct Chan {
  uint32_t engineType = 0;
  uint32_t hTsg = 0, hCh = 0, hUm = 0, hCeObj = 0;   // hUm : unused (usermode GLOBAL par subdevice, pit 0x63)
  uint32_t hUserd = 0, hPb = 0, hSem = 0;
  bool ownsTsg = false;                              // 2e canal peut partager le TSG du 1er
  void *uh = nullptr, *ph = nullptr, *sh = nullptr, *umh = nullptr;  // umh = pointer vers l'umh global
  uint64_t uVa = 0, pVa = 0, sVa = 0;
  uint64_t uLen = 0, pLen = 0, sLen = 0;   // pour munmap
  uint32_t token = 0, gpPut = 0, payload = 0x10000000u;
  uint64_t fePut = 0;   // compteur NON modulaire pour l'indice de region chaines
                  // (gpPut wrappe a 16; a 15 regions, la 16e chaine ecrasait la 15e en vol)
  uint32_t inflight[RING] = {};            // payload attendu par slot, 0 = vide
  int inflightN = 0, oldest = 0;
};

struct LocalBuf {
  uint32_t hMem = 0; uint64_t va = 0; uint64_t len = 0; void* host = nullptr;
  bool isSysmem = false; bool mapped33 = false;
};

struct Unmap { uint32_t hMem; uint64_t va; uint64_t size; };
}  // namespace

struct Session::Impl {
  IoOps* io = realIoOps();
  InitParams p;
  int ctl = -1, d0 = -1, d1 = -1, d2 = -1;
  uint32_t hClient = 0, hDevice = 0, hSub = 0, hVirt = 0;
  uint32_t gpuId = 0;
  uint32_t hUmGlobal = 0; void* umhGlobal = nullptr;   // usermode/doorbell = 1 PAR SUBDEVICE (0x63 sinon)
  uint32_t hOsKern = 0, hOsUser = 0, hOsDup = 0;   // fenetre importee
  uint64_t winVa = 0, winLen = 0; uint32_t hWinMem = 0;
  std::vector<std::unique_ptr<Chan>> owned;
  std::vector<Chan*> chans;
  std::vector<LocalBuf*> bufs;
  std::vector<Unmap> unmaps;
  std::vector<uint32_t> freeDev;
  bool inited = false;

  ~Impl() { teardown(); }

  int rmAlloc(uint32_t parent, uint32_t cls, void* prm, uint32_t psz, uint32_t* hOut) {
    NVOS21 q; memset(&q, 0, sizeof q);
    q.hRoot = hClient; q.hParent = parent; q.hClass = cls;
    q.pParms = prm ? (uint64_t)(unsigned long)prm : 0; q.psz = psz;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_ALLOC, NVOS21), &q) < 0) return -1;
    if (hOut) *hOut = q.hNew;
    return (int)q.status;
  }
  int rmFree(uint32_t parent, uint32_t obj, const char* what) {
    if (!obj || !hClient) return 0;
    NVOS00 f; memset(&f, 0, sizeof f);
    f.hRoot = hClient; f.hParent = parent; f.hOld = obj;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_FREE, NVOS00), &f) < 0) return -1;
    (void)what;
    return (int)f.status;
  }
  int rmCtrl(uint32_t obj, uint32_t cmd, void* prm, uint32_t psz) {
    NVOS54 q; memset(&q, 0, sizeof q);
    q.hClient = hClient; q.hObject = obj; q.cmd = cmd;
    q.pParms = (uint64_t)(unsigned long)prm; q.psz = psz;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_CONTROL, NVOS54), &q) < 0) return -1;
    return (int)q.status;
  }
  int rmMapDma(uint32_t hMem, uint64_t len, uint64_t* va, uint32_t flags = F46) {
    NVOS46 q; memset(&q, 0, sizeof q);
    q.hClient = hClient; q.hDevice = hDevice; q.hDma = hVirt; q.hMemory = hMem;
    q.offset = 0; q.length = len; q.flags = flags; q.dmaOffset = 0;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_MAP_MEMORY_DMA, NVOS46), &q) < 0) return -1;
    if (q.status) return (int)q.status;
    *va = q.dmaOffset;
    return 0;
  }
  int rmUnmapDma(uint32_t hMem, uint64_t va, uint64_t size) {
    if (!hMem || !va) return 0;
    NVOS47 q; memset(&q, 0, sizeof q);
    q.hClient = hClient; q.hDevice = hDevice; q.hDma = hVirt; q.hMemory = hMem;
    q.dmaOffset = va; q.size = size;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_UNMAP_DMA, NVOS47), &q) < 0) return -1;
    return (int)q.status;
  }

  // buffer VRAM (0x0040) ; vue hote si hostOut != nullptr (MAP33 WC puis cache, puis mmap d1)
  bool vidmemBuf(uint64_t size, void** hostOut, uint32_t* hOut) {
    NV_MEMALLOC m; memset(&m, 0, sizeof m);
    uint32_t allocSize = (uint32_t)((size + 0x1FFFFF) & ~0x1FFFFFull);
    if (allocSize < 0x200000u) allocSize = 0x200000u;
    m.owner = hClient; m.type = 0; m.flags = 0x1c101; m.attr = 0x18000000;
    m.size = allocSize; m.alignment = 0x200000;
    if (rmAlloc(hDevice, CL_MEM_LOCAL_USER, &m, sizeof m, hOut) || !*hOut) return false;
    if (!hostOut) return true;   // sans vue hote (contrat banc wantHost=0)
    struct { NVOS33 p; int fd; int pad33; } w; memset(&w, 0, sizeof w);
    w.p.hClient = hClient; w.p.hDevice = hDevice; w.p.hMemory = *hOut;
    w.p.length = size; w.p.flags = 0xc0000 | (2u << 23); w.fd = d1;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_MAP_MEMORY, w), &w) < 0 || w.p.status) {
      memset(&w, 0, sizeof w);
      w.p.hClient = hClient; w.p.hDevice = hDevice; w.p.hMemory = *hOut;
      w.p.length = size; w.p.flags = 0xc0000; w.fd = d1;
      if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_MAP_MEMORY, w), &w) < 0 || w.p.status) return false;
    }
    if (!w.p.pLinearAddress) return false;
    void* hp = io->mmapFd(d1, size);
    if (!hp) return false;
    *hostOut = hp;
    return true;
  }
  // buffer systeme (0x003E) + export dmabuf + mmap (vue hote)
  bool sysmemBuf(uint64_t size, void** hostOut, uint32_t* hOut) {
    NV_MEMALLOC m; memset(&m, 0, sizeof m);
    m.owner = hSub; m.flags = FL_ALIGNMENT_FORCE;
    m.attr = (1u << 25) | (3u << 27) | (1u << 29);
    m.size = size; m.alignment = 0x1000;
    if (rmAlloc(hDevice, CL_MEM_SYSMEM, &m, sizeof m, hOut)) return false;
    if (!hostOut) return true;
    NV_EXPORT e; memset(&e, 0, sizeof e);
    e.fd = -1; e.hClient = hClient; e.totalObjects = 1; e.numObjects = 1; e.index = 0;
    e.totalSize = size; e.mappingType = 0; e.bAllowMmap = 1;
    e.handles[0] = *hOut; e.offsets[0] = 0; e.sizes[0] = size;
    if (io->ioctlFd(d0, _IOWR('F', ESC_EXPORT_DMABUF, NV_EXPORT), &e) < 0) return false;
    if (e.status) return false;
    void* p = io->mmapFd(e.fd, size);
    io->closeFd(e.fd);
    if (!p) return false;
    memset(p, 0, (size_t)size);
    *hostOut = p;
    return true;
  }

  bool allocChan(Chan& c, uint32_t engineType, uint32_t shareTsg = 0) {
    c.engineType = engineType;
    chans.push_back(&c);
    void* uhv = nullptr;
    if (!vidmemBuf(0x2000, &uhv, &c.hUserd)) {
      uhv = nullptr;
      if (!sysmemBuf(0x2000, &uhv, &c.hUserd)) return false;
    }
    c.uh = uhv; c.uLen = 0x2000;
    freeDev.push_back(c.hUserd);
    if (rmMapDma(c.hUserd, 0x2000, &c.uVa)) return false;
    unmaps.push_back({c.hUserd, c.uVa, 0x2000});
    if (!sysmemBuf(0x10000, &c.ph, &c.hPb)) return false;
    c.pLen = 0x10000; freeDev.push_back(c.hPb);
    if (rmMapDma(c.hPb, 0x10000, &c.pVa)) return false;
    unmaps.push_back({c.hPb, c.pVa, 0x10000});
    if (!sysmemBuf(0x1000, &c.sh, &c.hSem)) return false;
    c.sLen = 0x1000; freeDev.push_back(c.hSem);
    if (rmMapDma(c.hSem, 0x1000, &c.sVa)) return false;
    unmaps.push_back({c.hSem, c.sVa, 0x1000});
    if (shareTsg) { c.hTsg = shareTsg; c.ownsTsg = false; }
    else {
      NV_TSG_ALLOC t; memset(&t, 0, sizeof t); t.engineType = engineType; t.hVASpace = 0;
      if (rmAlloc(hDevice, CL_TSG, &t, sizeof t, &c.hTsg)) return false;
      c.ownsTsg = true;
    }
    { NV_CHAN_ALLOC ca; memset(&ca, 0, sizeof ca);
      ca.gpFifoOffset = c.uVa + RAMIN_SIZE; ca.gpFifoEntries = RING; ca.hVASpace = 0;
      ca.hUserdMemory[0] = c.hUserd; ca.userdOffset[0] = 0;
      ca.engineType = engineType; ca.cid = 1; ca.subDeviceId = 1;
      if (rmAlloc(c.hTsg, CL_CHAN_GPFIFO, &ca, sizeof ca, &c.hCh)) return false; }
    { uint32_t tok[1] = {0};
      if (rmCtrl(c.hCh, CTRL_GET_WORK_SUBMIT_TOKEN, tok, sizeof tok)) return false;
      c.token = tok[0]; }
    if (rmAlloc(c.hCh, CE_CLASS, nullptr, 0, &c.hCeObj)) return false;
    { struct { uint32_t engineType; } bp = { engineType };
      rmCtrl(c.hCh, 0xa06f0104u, &bp, sizeof bp); }   // BIND
    { struct { uint8_t en, skipSubmit, skipEnable; } sp = { 1, 0, 0 };
      if (rmCtrl(c.hCh, 0xa06f0103u, &sp, sizeof sp)) return false; }  // SCHEDULE
    if (!ensureUsermode()) return false;
    c.umh = umhGlobal;
    return true;
  }

  // usermode/doorbell: one per subdevice; a second allocation returns STATE_IN_USE.
  // Contrat mmap 615 : MAP33(q.fd = d2 NEUF, REGISTER_FD fait) PUIS mmap(d2, 0x10000, 0), sequentiel.
  bool ensureUsermode() {
    if (hUmGlobal) return umhGlobal != nullptr;
    int st = rmAlloc(hSub, CL_UM_TURING, nullptr, 0, &hUmGlobal);
    if (st) st = rmAlloc(hSub, CL_UM_VOLTA, nullptr, 0, &hUmGlobal);
    if (st) { hUmGlobal = 0; return false; }
    struct { NVOS33 p; int fd; int pad33; } q; memset(&q, 0, sizeof q);
    q.p.hClient = hClient; q.p.hDevice = hSub; q.p.hMemory = hUmGlobal; q.p.length = 65536;
    q.p.flags = 0x80002; q.fd = d2;
    if (io->ioctlFd(ctl, _IOWR('F', ESC_RM_MAP_MEMORY, q), &q) < 0) return false;
    if (q.p.status || !q.p.pLinearAddress) return false;
    umhGlobal = io->mmapFd(d2, 65536);
    return umhGlobal != nullptr;
  }

  void teardown() {
    for (Chan* c : chans) if (c->hCh) { rmFree(c->hTsg ? c->hTsg : hDevice, c->hCh, "C56F"); c->hCh = 0; }
    for (Chan* c : chans) {
      if (c->hTsg && c->ownsTsg) { rmFree(hDevice, c->hTsg, "A06C"); c->hTsg = 0; } }
    if (hUmGlobal) { rmFree(hSub, hUmGlobal, "usermode"); hUmGlobal = 0; umhGlobal = nullptr; }
    chans.clear();
    rmUnmapDma(hWinMem, winVa, winLen); winVa = 0; hWinMem = 0; winLen = 0;
    for (Unmap& u : unmaps) rmUnmapDma(u.hMem, u.va, u.size);
    unmaps.clear();
    for (uint32_t h : freeDev) rmFree(hDevice, h, "buffer");
    freeDev.clear();
    bufs.clear();
    if (hOsDup)  { rmFree(hDevice, hOsDup, "OSDESC dup"); hOsDup = 0; }
    if (hOsUser) { rmFree(hDevice, hOsUser, "OSDESC user"); hOsUser = 0; }
    if (hOsKern && d0 >= 0) {
      nv_ioctl_x51_import_dmabuf_t rp; memset(&rp, 0, sizeof rp);
      rp.op = NV_X51_OP_RELEASE; rp.deviceId = gpuId; rp.hOsMemKernel = hOsKern;
      rp.status = (int32_t)X51_SENTINEL;
      io->ioctlFd(d0, _IOWR('F', NV_ESC_X51_IMPORT_DMABUF, nv_ioctl_x51_import_dmabuf_t), &rp);
      hOsKern = 0;
    }
    if (hVirt) { rmFree(hDevice, hVirt, "vaspace"); hVirt = 0; }
    if (hSub)  { rmFree(hDevice, hSub, "subdevice"); hSub = 0; }
    if (hDevice) { rmFree(0, hDevice, "device"); hDevice = 0; }
    if (d2 >= 0)  { io->closeFd(d2);  d2 = -1; }
    if (d1 >= 0)  { io->closeFd(d1);  d1 = -1; }
    if (d0 >= 0)  { io->closeFd(d0);  d0 = -1; }
    if (ctl >= 0) { io->closeFd(ctl); ctl = -1; }
    inited = false;
  }
};

// ---------- API publique ----------
Session::Session() : im_(new Impl()) {}
Session::~Session() { close(); }

int Session::channels() const { return (int)im_->chans.size(); }
void* Session::dbgPushbufHost(int ch) const {
  return (ch >= 0 && ch < (int)im_->chans.size()) ? im_->chans[ch]->ph : nullptr; }
uint32_t* Session::dbgSemHost(int ch) const {
  return (ch >= 0 && ch < (int)im_->chans.size()) ? (uint32_t*)im_->chans[ch]->sh : nullptr; }
void* Session::dbgUserdHost(int ch) const {
  return (ch >= 0 && ch < (int)im_->chans.size()) ? im_->chans[ch]->uh : nullptr; }

Status Session::init(const InitParams& p0) {
  // Une réinitialisation doit fermer l'état précédent avant de remplacer les handles.
  close();
  Impl& I = *im_;
  I.p = p0;
  I.io = p0.io ? p0.io : realIoOps();
  I.ctl = I.io->openFd(p0.ctlPath);
  I.d0 = I.io->openFd(p0.devPath);
  if (I.ctl < 0 || I.d0 < 0) { close(); lastErr_ = Status::NO_DEVICE; return lastErr_; }
  { struct XVER v; memset(&v, 0, sizeof v); strcpy(v.vs, "615.71.09");
    I.io->ioctlFd(I.ctl, _IOWR('F', ESC_CHECK_VERSION, XVER), &v); }
  { struct XSP sp = { 0x10000000ULL };
    I.io->ioctlFd(I.ctl, _IOW('F', ESC_SYS_PARAMS, XSP), &sp); }
  { XCARD_ARRAY cards; memset(&cards, 0, sizeof cards);
    if (I.io->ioctlFd(I.ctl, _IOWR('F', ESC_CARD_INFO, XCARD_ARRAY), &cards) < 0) {
      close(); lastErr_ = Status::NO_DEVICE; return lastErr_; }
    int n = 0, matching = 0;
    uint32_t requestedMinor = 0, soleGpuId = 0, selectedGpuId = 0;
    const bool hasRequestedMinor = nvidiaMinorFromPath(p0.devPath, &requestedMinor);
    for (int i = 0; i < 32; ++i) {
      if (!cards.all[i].valid || !cards.all[i].gpu_id) continue;
      ++n;
      soleGpuId = cards.all[i].gpu_id;
      if (hasRequestedMinor && cards.all[i].minor_number == requestedMinor) {
        selectedGpuId = cards.all[i].gpu_id;
        ++matching;
      }
    }
    // Compatibilité mono-GPU ; en multi-GPU, /dev/nvidiaN doit désigner
    // exactement une carte, jamais la dernière entrée arbitraire.
    if (hasRequestedMinor) {
      if (matching == 1) I.gpuId = selectedGpuId;
      else { close(); lastErr_ = Status::NO_DEVICE; return lastErr_; }
    } else if (n == 1) I.gpuId = soleGpuId;
    else { close(); lastErr_ = Status::NO_DEVICE; return lastErr_; } }
  { struct XCP cp; memset(&cp, 0, sizeof cp);
    cp.pid = getpid(); strcpy(cp.name, "dp2p_ce");
    if (I.rmAlloc(0, CL_ROOT, &cp, sizeof cp, &I.hClient)) { close(); lastErr_ = Status::RM_SETUP_FAILED; return lastErr_; } }
  { XRF rf = { I.ctl };
    I.io->ioctlFd(I.d0, _IOW('F', ESC_REGISTER_FD, XRF), &rf); }
  I.d1 = I.io->openFd(p0.devPath);
  if (I.d1 >= 0) { XRF r1 = { I.ctl }; I.io->ioctlFd(I.d1, _IOW('F', ESC_REGISTER_FD, XRF), &r1); }
  I.d2 = I.io->openFd(p0.devPath);
  if (I.d2 >= 0) { XRF r2 = { I.ctl }; I.io->ioctlFd(I.d2, _IOW('F', ESC_REGISTER_FD, XRF), &r2); }
  { struct XDV dv; memset(&dv, 0, sizeof dv); dv.deviceId = p0.deviceId;
    if (I.rmAlloc(I.hClient, CL_DEVICE_0, &dv, sizeof dv, &I.hDevice)) { close(); lastErr_ = Status::RM_SETUP_FAILED; return lastErr_; } }
  if (I.rmAlloc(I.hDevice, CL_SUBDEVICE_0, nullptr, 0, &I.hSub)) { close(); lastErr_ = Status::RM_SETUP_FAILED; return lastErr_; }
  { NV_VIRTALLOC vv = { p0.vaBase, p0.vaLimit, 0 };
    if (I.rmAlloc(I.hDevice, CL_MEM_VIRTUAL, &vv, sizeof vv, &I.hVirt)) { close(); lastErr_ = Status::RM_SETUP_FAILED; return lastErr_; } }
  const uint32_t ets[3] = { 0xb, 0xb, 0xb };  // Second/third channels use the same CE engine class 0xb:
                                              // TSG distinct d'abord, sinon partage du TSG du canal 0.
  int want = p0.wantChannels < 1 ? 1 : (p0.wantChannels > 3 ? 3 : p0.wantChannels);
  for (int i = 0; i < want; i++) {
    std::unique_ptr<Chan> up(new Chan());
    Chan* c = up.get();
    bool ok = I.allocChan(*c, ets[i]);
    if (!ok && i > 0 && !I.chans.empty()) {   // repli: rejoindre le TSG du canal precedent
      I.chans.pop_back();   // allocChan a deja repousse; les buffers partiels restent
                            // registers dans freeDev/unmaps (teardown les libere proprement)
      c->hTsg = 0; c->ownsTsg = false; c->hCh = 0;
      uint32_t share = I.chans.back() ? I.chans.back()->hTsg : 0;
      ok = share && I.allocChan(*c, ets[i], share);
    }
    if (!ok) {
      if (i == 0) { close(); lastErr_ = Status::CHANNEL_FAILED; return lastErr_; }
      I.chans.pop_back();   // carence toleree — retirer le canal avorte du service
    }
    I.owned.push_back(std::move(up));
  }
  I.inited = true;
  lastErr_ = Status::OK;
  return Status::OK;
}

Status Session::importWindow(int dmabufFd, uint64_t size, BufInfo* out) {
  Impl& I = *im_;
  if (!I.inited) { lastErr_ = Status::INVALID; return lastErr_; }
  uint64_t importedSize0 = 0;
  uint32_t sgtHasPages = 1;
  if (I.p.importMode == 1) {
    // GTT import without root: no escape ioctl. The aperture check is skipped because
    // no escape-specific sgtDma0 structure is present in this mode.
    importedSize0 = 0; sgtDma0_ = 0;
  } else {
  nv_ioctl_x51_import_dmabuf_t xp; memset(&xp, 0, sizeof xp);
  xp.fd = dmabufFd; xp.op = NV_X51_OP_IMPORT; xp.deviceId = I.gpuId;
  xp.hClient = I.hClient; xp.hDevice = I.hDevice; xp.hVaspace = 0;
  xp.mapOffset = 0; xp.mapLength = 0;
  xp.status = (int32_t)X51_SENTINEL;
  int rc = I.io->ioctlFd(I.d0, _IOWR('F', NV_ESC_X51_IMPORT_DMABUF, nv_ioctl_x51_import_dmabuf_t), &xp);
  if ((uint32_t)xp.status == X51_SENTINEL) { lastErr_ = Status::ESCAPE_ABSENT; return lastErr_; }
  if (xp.status == (int32_t)NV_ERR_INSUFFICIENT) { lastErr_ = Status::PRIVILEGE_REQUIS; return lastErr_; }
  if (rc < 0 || xp.status != 0) { lastErr_ = Status::IMPORT_FAILED; return lastErr_; }
  I.hOsKern = xp.hOsMemKernel; I.hOsUser = xp.hOsMemUser;
  sgtDma0_ = xp.sgtDma0; sgtHasPages = xp.sgtHasPages;
  importedSize0 = xp.importedSize;
  }
  if (I.p.amdResourceSysfs && I.p.importMode != 1) {   // verif aperture (contrat banc : sgtDma0 dans la 1re rangee sysfs du peer)
    uint64_t abase = 0, aend = 0;
    FILE* f = fopen(I.p.amdResourceSysfs, "r");
    if (f) { char line[256];
      if (fgets(line, sizeof line, f))
        if (sscanf(line, "%llx %llx", (unsigned long long*)&abase, (unsigned long long*)&aend) != 2) abase = 0;
      fclose(f); }
    if (!abase || sgtHasPages || sgtDma0_ < abase || sgtDma0_ > aend) {
      lastErr_ = Status::APERTURE; return lastErr_; } }
  uint64_t mapVa = 0;
  uint64_t winLen = importedSize0 ? importedSize0 : size;
  if (I.hOsUser && I.rmMapDma(I.hOsUser, winLen, &mapVa) == 0) {
    I.hWinMem = I.hOsUser;             // libere au teardown via le slot hOsUser
  } else {
    NV_OSDESC o; memset(&o, 0, sizeof o);
    o.attr = (3u << 25) | (1u << 27);
    o.descriptor = (uint64_t)(int64_t)dmabufFd; o.limit = size - 1;
    o.descriptorType = DESC_FILE_HANDLE;
    if (I.rmAlloc(I.hDevice, CL_MEM_OSDESC, &o, sizeof o, &I.hOsDup)) I.hOsDup = 0;
    // Try the supported NVOS46 mapping flags in order. The first mapping that succeeds
    // is retained; integrity must be verified by the reproduction test.
    uint32_t cand[5]; int nc = 0;
    if (I.p.windowMapFlags != 0xFFFFFFFFu) cand[nc++] = I.p.windowMapFlags;
    else { cand[nc++] = 0x14u; cand[nc++] = (1u<<8)|(1u<<4); cand[nc++] = (2u<<8)|(1u<<4); cand[nc++] = (3u<<8)|(1u<<4); }
    bool mapped = false;
    for (int fi = 0; fi < nc && !mapped; fi++)
      if (I.hOsDup && I.rmMapDma(I.hOsDup, size, &mapVa, cand[fi]) == 0) { mapped = true; winMapFlagsUsed_ = cand[fi]; }
    if (!mapped) { lastErr_ = Status::MAP_DMA_FAILED; return lastErr_; }
    I.hWinMem = I.hOsDup; winLen = size;
  }
  I.winVa = mapVa; I.winLen = winLen;
  win_ = BufInfo{ mapVa, nullptr, winLen };
  if (out) *out = win_;
  lastErr_ = Status::OK;
  return Status::OK;
}

Status Session::allocBuf(BufKind kind, uint64_t size, BufInfo* out) {
  Impl& I = *im_;
  if (!I.inited) { lastErr_ = Status::INVALID; return lastErr_; }
  LocalBuf* b = new LocalBuf();
  b->len = size; b->isSysmem = (kind == BufKind::Sysmem);
  void* host = nullptr;
  bool ok = b->isSysmem ? I.sysmemBuf(size, &host, &b->hMem)
                        : I.vidmemBuf(size, &host, &b->hMem);
  if (!ok && !b->isSysmem && b->hMem) {
    // objet VRAM alloue mais vue hote refusee (MAP33/mmap sans root) : on garde l'objet
    // SANS vue (contrat banc wantHost=0), remplissage/lecture par CE depuis sysmem.
    ok = true; host = nullptr;
  }
  if (!ok || !b->hMem) { delete b; lastErr_ = Status::RM_SETUP_FAILED; return lastErr_; }
  I.freeDev.push_back(b->hMem);
  I.bufs.push_back(b);
  if (I.rmMapDma(b->hMem, size, &b->va)) { lastErr_ = Status::MAP_DMA_FAILED; return lastErr_; }
  I.unmaps.push_back({ b->hMem, b->va, size });
  b->host = host;
  if (out) *out = BufInfo{ b->va, host, size };
  lastErr_ = Status::OK;
  return Status::OK;
}

namespace {
void buildCe(Chan& c, int slot, uint64_t src, uint64_t dst, uint32_t len, uint32_t payload) {
  volatile uint32_t* pb = (volatile uint32_t*)((char*)c.ph + (size_t)slot * PB_SLOT);
  uint32_t k = 0;
  pb[k++] = HDR_ONE(HDR_SET_OBJECT); pb[k++] = CE_CLASS;
  pb[k++] = HDR_INC(0x400, 6);
  pb[k++] = (uint32_t)(src >> 32); pb[k++] = (uint32_t)src;
  pb[k++] = (uint32_t)(dst >> 32); pb[k++] = (uint32_t)dst;
  pb[k++] = len; pb[k++] = len;
  pb[k++] = HDR_INC(0x418, 2);
  pb[k++] = len; pb[k++] = 0;
  pb[k++] = HDR_INC(0x240, 4);
  pb[k++] = (uint32_t)(c.sVa >> 32); pb[k++] = (uint32_t)c.sVa;
  pb[k++] = payload; pb[k++] = 0;
  pb[k++] = HDR_ONE(0x300);
  pb[k++] = 0x18Eu;
}
void submitSlot(Chan& c, int slot, uint32_t lenDwords, uint64_t offBytes) {
  volatile uint32_t* userd = (volatile uint32_t*)c.uh;
  volatile uint32_t* ring = (volatile uint32_t*)((char*)c.uh + RAMIN_SIZE);
  volatile uint32_t* e = (volatile uint32_t*)&ring[(c.gpPut & (RING - 1)) * 2];
  uint64_t pbVa = c.pVa + offBytes;   // offset explicite (chaines FE hors region slots)
  e[0] = (uint32_t)(pbVa & ~3ull);
  e[1] = (uint32_t)((pbVa >> 32) & 0xFFull) | ((lenDwords & 0x7FFFFFu) << 10);
  clflush((void*)e); clflush((void*)((char*)e + 4));
  clflush((void*)((char*)userd + USERD_GP_PUT));
  mfence();
  c.gpPut = (c.gpPut + 1) & (RING - 1);
  userd[USERD_GP_PUT / 4] = c.gpPut;
  clflush((void*)((char*)userd + USERD_GP_PUT));
  mfence();
  *(volatile uint32_t*)((char*)c.umh + 0x90) = c.token;   // UNE doorbell, sans sommeil
  mfence();
}
bool waitPayload(Chan& c, uint32_t val, int tmoMs) {
  volatile uint32_t* semp = (volatile uint32_t*)c.sh;
  struct timespec t0; clock_gettime(CLOCK_MONOTONIC, &t0);
  for (;;) {
    if ((int32_t)(semp[0] - val) >= 0) return true;   // Wrap-aware comparison; an older payload is valid during coexistence.
    struct timespec t1; clock_gettime(CLOCK_MONOTONIC, &t1);
    if ((t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L > tmoMs) return false;
  }
}
}  // namespace

Status Session::copyAsync(const CopyReq& r, uint32_t* seqOut) {
  Impl& I = *im_;
  if (!I.inited) { lastErr_ = Status::INVALID; return lastErr_; }
  if (r.channel < 0 || r.channel >= (int)I.chans.size() || !r.len || r.len > 0xFFFFFFFFu) {
    lastErr_ = Status::INVALID; return lastErr_; }
  Chan& c = *I.chans[r.channel];
  // pompe si anneau plein (12 en vol max, contrat banc)
  while (c.inflightN >= MAX_INFLIGHT) {
    uint32_t old = c.inflight[c.oldest];
    if (!waitPayload(c, old, 100)) { lastErr_ = Status::TIMEOUT; return lastErr_; }
    c.inflight[c.oldest] = 0; c.inflightN--; c.oldest = (c.oldest + 1) % RING;
  }
  int slot = c.gpPut & (RING - 1);
  uint32_t payload = ++c.payload;
  buildCe(c, slot, r.srcVa, r.dstVa, (uint32_t)r.len, payload);
  mfence();
  c.inflight[slot] = payload; c.inflightN++;
  submitSlot(c, slot, 19, (uint64_t)slot * PB_SLOT);
  if (seqOut) *seqOut = payload;
  lastErr_ = Status::OK;
  return Status::OK;
}

Status Session::wait(uint32_t seq, int channel, int timeoutMs) {
  Impl& I = *im_;
  if (!I.inited) { lastErr_ = Status::INVALID; return lastErr_; }
  if (channel < 0 || channel >= (int)I.chans.size()) { lastErr_ = Status::INVALID; return lastErr_; }
  Chan& c = *I.chans[channel];
  if (!waitPayload(c, seq, timeoutMs)) { lastErr_ = Status::TIMEOUT; return lastErr_; }
  for (int i = 0; i < RING; i++) if (c.inflight[i] == seq) { c.inflight[i] = 0; c.inflightN--; if (i == c.oldest) { c.oldest = (c.oldest + 1) % RING; } break; }
  lastErr_ = Status::OK;
  return Status::OK;
}

Status Session::waitAll(int timeoutMs) {
  Impl& I = *im_;
  for (int ch = 0; ch < (int)I.chans.size(); ch++) {
    Chan* c = I.chans[ch];
    if (c->inflightN) {
      uint32_t want = 0;
      for (int i = 0; i < RING; i++) if (c->inflight[i] > want) want = c->inflight[i];
      Status s = wait(want, ch, timeoutMs);
      if (s != Status::OK) return s;
    }
  }
  return Status::OK;
}

// ---------- front-end chains (NVC56F SEM_*) and dma-buf export ----------
namespace {
// Host method C56F (subchannel 0, SEM_* block 0x5c-0x6c).
constexpr uint32_t SEM_ADDR_LO = 0x05c;   // increment 4 dwords -> ADDR_HI/PAYLOAD_LO/PAYLOAD_HI
constexpr uint32_t SEM_EXECUTE = 0x06c;
constexpr uint32_t EXEC_WAIT  = 0x01000003u;  // acquire-circular-geq with 64-bit payload
constexpr uint32_t EXEC_REL   = 0x01000001u;  // release with 64-bit payload, WFI disabled
constexpr uint32_t EXEC_REL_TS = 0x03000001u; // release with timestamp (bit 25)
constexpr int FE_REGION_OFF = 0x1000;    // pushbuffer chain region
constexpr int FE_REGION_CAP = 0xF000;    // bounded chain region
constexpr int FE_SLOT_BYTES = 3648;      // one slot per GPFIFO entry; keep chains within the fetch region
constexpr int FE_NSLOTS = 16;   // ring capacity; PUT-GET=15 leaves one slot unused to avoid wraparound loss
constexpr int FE_MAX_DWORDS = FE_SLOT_BYTES/4 - 8;         // <= 1016 dwords par chaine
}  // namespace

std::vector<uint32_t> Session::semWait(uint64_t va, uint64_t payload) {
  return { HDR_INC(SEM_ADDR_LO, 5), (uint32_t)va, (uint32_t)(va >> 32),
           (uint32_t)payload, (uint32_t)(payload >> 32), EXEC_WAIT };
}
std::vector<uint32_t> Session::semRelease(uint64_t va, uint64_t payload, bool timestamp) {
  return { HDR_INC(SEM_ADDR_LO, 5), (uint32_t)va, (uint32_t)(va >> 32),
           (uint32_t)payload, (uint32_t)(payload >> 32), timestamp ? EXEC_REL_TS : EXEC_REL };
}

Status Session::submitFeChain(int ch, const uint32_t* dwords, int count, uint32_t* seqOut) {
  Impl& I = *im_;
  if (!I.inited) { lastErr_ = Status::INVALID; return lastErr_; }
  if (ch < 0 || ch >= (int)I.chans.size() || count < 0 || count > FE_MAX_DWORDS) {
    lastErr_ = Status::INVALID; return lastErr_;
  }
  Chan& c = *I.chans[ch];
  while (c.inflightN >= FE_NSLOTS) {              // pompe: au plus FE_NSLOTS chaines en vol
    uint32_t old = c.inflight[c.oldest];
    if (!waitPayload(c, old, 100)) {
      fprintf(stderr, "FE_PUMP_TMO ch=%d oldest_payload=%u sem=%u inflightN=%d\n",
              ch, old, *(volatile uint32_t*)c.sh, c.inflightN);
      lastErr_ = Status::TIMEOUT; return lastErr_; }
    c.inflight[c.oldest] = 0; c.inflightN--; c.oldest = (c.oldest + 1) % RING;
  }
  int slot = c.gpPut & (RING - 1);
  uint32_t payload = ++c.payload;
  volatile uint32_t* pb = (volatile uint32_t*)((char*)c.ph + FE_REGION_OFF +
                                                (c.gpPut % FE_NSLOTS) * FE_SLOT_BYTES);
  for (int i = 0; i < count; i++) pb[i] = dwords[i];
  {   // RELEASE final sur le semaphore du canal -> wait(seq) usual fonctionne
    uint32_t rel[6] = { HDR_INC(SEM_ADDR_LO, 5), (uint32_t)c.sVa, (uint32_t)(c.sVa >> 32),
                        payload, 0u, EXEC_REL };
    for (int i = 0; i < 6; i++) pb[count + i] = rel[i];
  }
  mfence();
  c.inflight[slot] = payload; c.inflightN++;
  submitSlot(c, slot, (uint32_t)count + 6,
             (uint64_t)FE_REGION_OFF + (c.fePut++ % (uint64_t)FE_NSLOTS) * FE_SLOT_BYTES);
  if (seqOut) *seqOut = payload;
  lastErr_ = Status::OK;
  return Status::OK;
}

bool Session::feDone(uint32_t seq, int channel) const {
  const Impl& I = *im_;
  if (channel < 0 || channel >= (int)I.chans.size()) return false;
  volatile uint32_t* semp = (volatile uint32_t*)I.chans[channel]->sh;
  return (int32_t)(semp[0] - seq) >= 0;
}

Status Session::exportDmabuf(const BufInfo& b, int* fdOut) {
  Impl& I = *im_;
  if (!I.inited || !b.devVa) { lastErr_ = Status::INVALID; return lastErr_; }
  LocalBuf* hit = nullptr;
  for (LocalBuf* x : I.bufs) if (x->va == b.devVa && x->len == b.size) { hit = x; break; }
  if (!hit) { lastErr_ = Status::INVALID; return lastErr_; }
  NV_EXPORT e; memset(&e, 0, sizeof e);
  e.fd = -1; e.hClient = I.hClient; e.totalObjects = 1; e.numObjects = 1; e.index = 0;
  e.totalSize = b.size; e.mappingType = 0; e.bAllowMmap = 1;
  e.handles[0] = hit->hMem; e.offsets[0] = 0; e.sizes[0] = b.size;   // PIT sm_probe_v3: sizes[0] doit etre rempli
  if (I.io->ioctlFd(I.d0, _IOWR('F', ESC_EXPORT_DMABUF, NV_EXPORT), &e) < 0 || e.status || e.fd < 0) {
    lastErr_ = Status::IMPORT_FAILED; return lastErr_;
  }
  *fdOut = e.fd;
  lastErr_ = Status::OK;
  return Status::OK;
}

void Session::close() {
  im_->teardown();
  win_ = BufInfo{}; sgtDma0_ = 0;
  lastErr_ = Status::OK;
}

}  // namespace dp2p
