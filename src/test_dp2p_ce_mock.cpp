// test_dp2p_ce_mock.cpp — autotest HORS GPU du module dp2p_ce (backend IoOps mock).
//
// Verifie (sans aucun pilote) :
//  T1 backend reel sans /dev/nvidia*  -> NO_DEVICE propre
//  T2 escape 220 absent (sentinelle non ecrasee) -> ESCAPE_ABSENT
//  T3 garde CAP_SYS_ADMIN (status noyau 0x1B)   -> PRIVILEGE_REQUIS
//  T4 chemin complet : fenetre mappee, pushbuffer CE byte-conforme, GPPUT avance,
//     completion par semaphore, teardown contractuel (unmaps + RELEASE X51 + frees)
//  T5 absence de completion -> TIMEOUT (sans crash, session utilisable apres)
//  T6 selection multi-GPU par /dev/nvidiaN et refus d'un minor absent
#include "dp2p_ce.hpp"

#include <assert.h>
#include <linux/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace {

struct Region { void* p; unsigned long long len; };

struct MockIo : dp2p::IoOps {
  // scenario
  int x51Mode = 0;  // 0=sentinelle intacte, 1=0x1B, 2=succes
  std::vector<unsigned int> cardGpuIds = {0x1234};
  std::vector<unsigned int> cardMinors = {0};
  int nextFd = 900;
  unsigned int nextHandle = 0x1000;
  unsigned long long nextVa = 0x20000;
  std::vector<Region> regions;                 // toutes les vues mmap
  std::vector<std::pair<unsigned int, unsigned int>> allocs;  // (parent,class)
  std::vector<unsigned int> frees;
  std::vector<unsigned int> unmaps;
  int x51Imports = 0, x51Releases = 0;
  std::vector<unsigned int> x51DeviceIds;

  int openFd(const char*) override { return nextFd++; }
  int closeFd(int) override { return 0; }
  void* mmapFd(int, std::uint64_t len) override {
    void* p = calloc(1, (size_t)len);
    regions.push_back({ p, len });
    return p;
  }
  int munmapFd(void*, std::uint64_t) override { return 0; }

  int ioctlFd(int fd, unsigned long req, void* arg) override {
    unsigned int nr = _IOC_NR(req);
    switch (nr) {
      case 200: {  // CARD_INFO : une carte, gpu_id 0x1234
        struct Pci { unsigned int domain; unsigned char bus, slot, fn; unsigned short v, d; };
        struct Card { unsigned char valid; Pci pci; unsigned int gpu_id; unsigned short irq;
                      unsigned long long reg_a, reg_s, fb_a, fb_s; unsigned int minor; char name[10]; };
        struct Arr { Card all[32]; };
        Arr* a = (Arr*)arg; memset(a, 0, sizeof *a);
        for (size_t i = 0; i < cardGpuIds.size() && i < 32; ++i) {
          a->all[i].valid = 1;
          a->all[i].gpu_id = cardGpuIds[i];
          a->all[i].minor = i < cardMinors.size() ? cardMinors[i] : (unsigned int)i;
        }
        return 0; }
      case 0x2B: {  // RM_ALLOC (NVOS21)
        struct NVOS21 { unsigned int hRoot, hParent, hNew, hClass;
                        unsigned long long pParms; unsigned int psz, status; };
        NVOS21* q = (NVOS21*)arg;
        allocs.push_back({ q->hParent, q->hClass });
        q->hNew = nextHandle++;
        q->status = 0;
        return 0; }
      case 0x29: {  // RM_FREE
        struct NVOS00 { unsigned int hRoot, hParent, hOld, status; };
        NVOS00* f = (NVOS00*)arg; frees.push_back(f->hOld); f->status = 0; return 0; }
      case 0x2A: {  // RM_CONTROL
        struct NVOS54 { unsigned int hClient, hObject, cmd; unsigned long long pParms;
                        unsigned int psz, status; };
        NVOS54* q = (NVOS54*)arg;
        if (q->cmd == 0xc36f0108u && q->pParms) {   // GET_WORK_SUBMIT_TOKEN
          unsigned int* tok = (unsigned int*)(unsigned long long)q->pParms; tok[0] = 0xABCD; }
        q->status = 0; return 0; }
      case 0x57: {  // RM_MAP_MEMORY_DMA (NVOS46)
        struct NVOS46 { unsigned int hClient, hDevice, hDma, hMemory; unsigned long long offset, length;
                        unsigned int flags, flags2, kindOverride; unsigned long long dmaOffset;
                        unsigned int status; };
        NVOS46* q = (NVOS46*)arg; q->dmaOffset = nextVa; nextVa += 0x40000; q->status = 0; return 0; }
      case 0x58: {  // RM_UNMAP_DMA (NVOS47)
        struct NVOS47 { unsigned int hClient, hDevice, hDma, hMemory, flags, pad0;
                        unsigned long long dmaOffset, size; unsigned int status, pad1; };
        NVOS47* q = (NVOS47*)arg; unmaps.push_back(q->hMemory); q->status = 0; return 0; }
      case 0x4E: {  // RM_MAP_MEMORY (struct { NVOS33; int fd; int pad; })
        struct NVOS33 { unsigned int hClient, hDevice, hMemory; unsigned long long offset, length;
                        unsigned long long pLinearAddress; unsigned int status, flags; };
        struct W { NVOS33 p; int fd; int pad; };
        W* w = (W*)arg; w->p.pLinearAddress = 0x1234000; w->p.status = 0; return 0; }
      case 217: {   // EXPORT_DMABUF (sysmem)
        struct NV_EXPORT { int fd; unsigned int hClient, tot, num, index; unsigned long long totalSize;
                           unsigned char mt, mm; unsigned int handles[128];
                           unsigned long long off[128], sz[128]; unsigned int status; };
        NV_EXPORT* e = (NV_EXPORT*)arg; e->fd = nextFd++; e->status = 0; return 0; }
      case 220: {   // X51 IMPORT/RELEASE
        struct X51 { int fd; unsigned int op, deviceId, hClient, hDevice, hVaspace;
                     unsigned long long mapOffset, mapLength; unsigned int hOsMemKernel, hOsMemUser;
                     unsigned long long dmaOffset, importedSize, sgtDma0;
                     unsigned int sgtHasPages, sgtNents; int status; };
        X51* x = (X51*)arg;
        if (x->op == 0) x51DeviceIds.push_back(x->deviceId);
        if (x->op == 1) { x51Releases++; x->status = 0; return 0; }
        x51Imports++;
        if (x51Mode == 0) return 0;                       // sentinelle intacte -> ESCAPE_ABSENT
        if (x51Mode == 1) { x->status = (int)0x1Bu; return 0; }  // -> PRIVILEGE_REQUIS
        x->hOsMemKernel = 0x2001; x->hOsMemUser = 0x2000;
        x->importedSize = 0x100000; x->sgtDma0 = 0xE0000000ull;
        x->sgtHasPages = 0; x->sgtNents = 1; x->status = 0;
        return 0; }
      default: return 0;   // REGISTER_FD, CHECK_VERSION, SYS_PARAMS...
    }
  }
};

int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { printf("  ECHEC %s (%s:%d)\n", msg, __FILE__, __LINE__); failures++; } } while (0)

// attend la fin d'un payload en l'ecrivant dans le semaphore cote hote (emulation GPU)
void complete(dp2p::Session& s, int chan, unsigned int seq) {
  volatile unsigned int* sem = (volatile unsigned int*)s.dbgSemHost(chan);
  *sem = seq;
}

void t_real_no_device() {
  printf("T1 backend reel sans nvidia -> NO_DEVICE\n");
  dp2p::Session s;
  dp2p::InitParams p; p.io = nullptr;   // reel
  // sur une machine sans GPU, open KO ; si un GPU existe, on saute le test
  FILE* probe = fopen("/dev/nvidiactl", "r");
  if (probe) { fclose(probe); printf("  (machine avec /dev/nvidiactl : T1 saute)\n"); return; }
  dp2p::Status st = s.init(p);
  CHECK(st == dp2p::Status::NO_DEVICE, "NO_DEVICE attendu");
}

void t_escape_absent() {
  printf("T2 escape absent -> ESCAPE_ABSENT\n");
  MockIo m; m.x51Mode = 0;
  dp2p::Session s; dp2p::InitParams p; p.io = &m; p.wantChannels = 1;
  CHECK(s.init(p) == dp2p::Status::OK, "init");
  dp2p::BufInfo win;
  dp2p::Status st = s.importWindow(5, 0x100000, &win);
  CHECK(st == dp2p::Status::ESCAPE_ABSENT, "ESCAPE_ABSENT attendu");
  CHECK(m.x51Imports == 1, "1 import tente");
}

void t_privilege() {
  printf("T3 status 0x1B -> PRIVILEGE_REQUIS\n");
  MockIo m; m.x51Mode = 1;
  dp2p::Session s; dp2p::InitParams p; p.io = &m;
  CHECK(s.init(p) == dp2p::Status::OK, "init");
  dp2p::BufInfo win;
  dp2p::Status st = s.importWindow(5, 0x100000, &win);
  CHECK(st == dp2p::Status::PRIVILEGE_REQUIS, "PRIVILEGE_REQUIS attendu");
}

void t_full_path() {
  printf("T4 chemin complet (fenetre, CE push, completion, teardown)\n");
  MockIo m; m.x51Mode = 2;
  dp2p::Session s; dp2p::InitParams p; p.io = &m; p.wantChannels = 2;
  CHECK(s.init(p) == dp2p::Status::OK, "init");
  CHECK(s.channels() >= 1, "au moins 1 canal");
  dp2p::BufInfo win;
  CHECK(s.importWindow(5, 0x100000, &win) == dp2p::Status::OK, "importWindow");
  CHECK(win.devVa != 0 && win.size == 0x100000, "fenetre mappee");
  dp2p::BufInfo src;
  CHECK(s.allocBuf(dp2p::BufKind::Sysmem, 0x40000, &src) == dp2p::Status::OK, "allocBuf sysmem");

  // copie 4 KiB src -> fenetre
  unsigned int seq = 0;
  dp2p::CopyReq r{ src.devVa, win.devVa, 4096, 0 };
  CHECK(s.copyAsync(r, &seq) == dp2p::Status::OK, "copyAsync");
  CHECK(seq == 0x10000001u, "payload attendu 0x10000001");

  // pushbuffer conforme : slot 0, methode stream CE (mem_ceset + offset 0x300=0x18E)
  volatile unsigned int* pb = (volatile unsigned int*)s.dbgPushbufHost(0);
  CHECK(pb[0] == 0x20010000u, "hdr SET_OBJECT (count=1)");
  CHECK(pb[1] == 0xC7B5u, "objet CE_CLASS");
  CHECK(pb[3] == 0u && pb[4] == (unsigned int)src.devVa, "srcVA dans le pushbuffer");
  CHECK(pb[5] == 0u && pb[6] == (unsigned int)win.devVa, "dstVA dans le pushbuffer");
  CHECK(pb[7] == 4096u && pb[8] == 4096u, "longueurs");
  CHECK(pb[18] == 0x18Eu, "semaphore release (0x300=0x18E)");

  // GPPUT utilisateur avance dans userd (0x8c)
  volatile unsigned int* userd = (volatile unsigned int*)s.dbgUserdHost(0);
  CHECK(userd[0x8c / 4] == 1u, "GPPUT = 1 apres 1 soumission");

  // completion emulee puis wait OK
  complete(s, 0, seq);
  CHECK(s.wait(seq, 0, 1000) == dp2p::Status::OK, "wait apres completion");

  // burst 12 en vol ne doit pas bloquer sans completion (anneau atteint, pompe -> timeout)
  unsigned int lastSeq = 0;
  for (int i = 0; i < 12; i++) { dp2p::CopyReq b{ src.devVa, win.devVa + (unsigned long long)i * 4096, 4096, 0 };
    CHECK(s.copyAsync(b, &lastSeq) == dp2p::Status::OK, "burst 12"); }
  CHECK(s.copyAsync(dp2p::CopyReq{ src.devVa, win.devVa + 0x10000, 4096, 0 }, &lastSeq)
          == dp2p::Status::TIMEOUT, "13e sans completion -> TIMEOUT (pompage)");
  complete(s, 0, lastSeq);

  CHECK(s.waitAll(1000) == dp2p::Status::OK, "waitAll");
  s.close();
  CHECK(m.x51Releases == 1, "X51 RELEASE emis");
  CHECK((int)m.unmaps.size() >= 4, "unmaps NVOS47 emis (userd/pb/sem/fenetre/buf)");
  CHECK((int)m.frees.size() >= 6, "RM_FREE emis en teardown");
}

void t_multi_gpu_selection() {
  printf("T6 selection multi-GPU par /dev/nvidiaN, instance RM distincte\n");
  MockIo m;
  m.x51Mode = 2;
  m.cardGpuIds = {0x1111, 0x2222};
  m.cardMinors = {0, 1};
  dp2p::Session s;
  dp2p::InitParams p;
  p.io = &m;
  p.wantChannels = 1;
  p.deviceId = 7;  // instance RM distincte du minor du chemin
  p.devPath = "/dev/nvidia0";
  CHECK(s.init(p) == dp2p::Status::OK, "init multi-GPU");
  dp2p::BufInfo win;
  CHECK(s.importWindow(5, 0x100000, &win) == dp2p::Status::OK, "import multi-GPU");
  CHECK(m.x51DeviceIds.size() == 1 && m.x51DeviceIds[0] == 0x1111,
        "le gpu_id doit correspondre a /dev/nvidia0");
  s.close();

  MockIo second;
  second.x51Mode = 2;
  second.cardGpuIds = {0x1111, 0x2222};
  second.cardMinors = {0, 1};
  dp2p::Session secondSession;
  dp2p::InitParams secondParams;
  secondParams.io = &second;
  secondParams.deviceId = 0;
  secondParams.devPath = "/dev/nvidia1";
  CHECK(secondSession.init(secondParams) == dp2p::Status::OK, "init second GPU");
  dp2p::BufInfo secondWin;
  CHECK(secondSession.importWindow(5, 0x100000, &secondWin) == dp2p::Status::OK,
        "import second GPU");
  CHECK(second.x51DeviceIds.size() == 1 && second.x51DeviceIds[0] == 0x2222,
        "le gpu_id doit correspondre a /dev/nvidia1");
  secondSession.close();

  MockIo singleMismatch;
  singleMismatch.x51Mode = 2;
  singleMismatch.cardGpuIds = {0x3333};
  singleMismatch.cardMinors = {0};
  dp2p::Session singleSession;
  dp2p::InitParams singleParams;
  singleParams.io = &singleMismatch;
  singleParams.deviceId = 7;
  singleParams.devPath = "/dev/nvidia1";
  CHECK(singleSession.init(singleParams) == dp2p::Status::NO_DEVICE,
        "a mono-GPU fallback must not ignore a mismatched requested minor");
  CHECK(singleMismatch.x51DeviceIds.empty(), "no import after a minor mismatch");

  MockIo missing;
  missing.x51Mode = 2;
  missing.cardGpuIds = {0x1111, 0x2222};
  missing.cardMinors = {0, 1};
  dp2p::Session missingSession;
  dp2p::InitParams missingParams;
  missingParams.io = &missing;
  missingParams.deviceId = 0;
  missingParams.devPath = "/dev/nvidia7";
  CHECK(missingSession.init(missingParams) == dp2p::Status::NO_DEVICE,
        "un device absent du chemin doit etre refuse");
  CHECK(missing.x51DeviceIds.empty(), "aucun import ne doit etre tente");
}

void t_timeout() {
  printf("T5 pas de completion -> TIMEOUT propre\n");
  MockIo m; m.x51Mode = 2;
  dp2p::Session s; dp2p::InitParams p; p.io = &m;
  CHECK(s.init(p) == dp2p::Status::OK, "init");
  dp2p::BufInfo win;
  CHECK(s.importWindow(5, 0x100000, &win) == dp2p::Status::OK, "import");
  dp2p::BufInfo src;
  CHECK(s.allocBuf(dp2p::BufKind::Sysmem, 0x4000, &src) == dp2p::Status::OK, "alloc");
  unsigned int seq = 0;
  CHECK(s.copyAsync(dp2p::CopyReq{ src.devVa, win.devVa, 64, 0 }, &seq) == dp2p::Status::OK, "copy");
  CHECK(s.wait(seq, 0, 100) == dp2p::Status::TIMEOUT, "TIMEOUT attendu");
  // session toujours utilisable : completion tardive puis wait OK
  complete(s, 0, seq);
  CHECK(s.wait(seq, 0, 1000) == dp2p::Status::OK, "reprise apres TIMEOUT");
}

}  // namespace

int main() {
  t_real_no_device();
  t_escape_absent();
  t_privilege();
  t_full_path();
  t_multi_gpu_selection();
  t_timeout();
  if (failures) { printf("RESULTAT: %d ECHEC(S)\n", failures); return 1; }
  printf("RESULTAT: AUTOTEST_MOCK_OK\n");
  return 0;
}
