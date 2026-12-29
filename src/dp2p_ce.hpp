// dp2p_ce.hpp — DirectP2P Copy-Engine transport (NVIDIA-initiated peer dma-buf window)
//
// API: init -> importWindow -> allocBuf -> copy_async -> wait -> close
//
// The RM/ioctl contract is fixed for compatibility:
//  * NVIDIA side: raw RM client, virtual address space, CE channels, pushbuffers,
//    doorbell, and completion semaphore.
//  * Peer import uses the X51 kernel escape where required; without privilege the API
//    returns PRIVILEGE_REQUIS, and without the patched driver ESCAPE_ABSENT.
//  * AMD peer export does not require root.
//
// Thread-safety: one session per initiating process; concurrent copies use separate
// CE channels rather than threads.
#ifndef DP2P_CE_HPP
#define DP2P_CE_HPP

#include <cstdint>
#include <memory>
#include <vector>

namespace dp2p {

enum class Status : int {
  OK = 0,
  PRIVILEGE_REQUIS = 1,   // escape 220 present mais status noyau 0x1B (CAP_SYS_ADMIN requis)
  ESCAPE_ABSENT = 2,      // pilote NVIDIA non patche X51 (sentinelle 0x7E7E7E7E non ecrasee)
  NO_DEVICE = 3,          // /dev/nvidia* inaccessible
  RM_SETUP_FAILED = 4,    // client/device/vaspace RM
  IMPORT_FAILED = 5,      // import 220 a echoue (autre que privilege)
  APERTURE = 6,           // sgt hors fenetre BAR attendue du peer
  MAP_DMA_FAILED = 7,     // NVOS46 (fenetre ou buffers)
  CHANNEL_FAILED = 8,     // canal CE indisponible
  TIMEOUT = 9,            // semaphore de completion non atteint
  CLOSED = 10,
  INVALID = 11,
};
const char* statusName(Status s);

// Couche ioctl/mmap injectable (autotests HORS GPU : backend mock ; prod : backend reel).
struct IoOps {
  virtual ~IoOps() = default;
  virtual int openFd(const char* path) = 0;                 // -1 -> errno pose
  virtual int ioctlFd(int fd, unsigned long req, void* arg) = 0; // -1 -> errno pose
  virtual void* mmapFd(int fd, std::uint64_t len) = 0;      // nullptr -> errno pose
  virtual int munmapFd(void* p, std::uint64_t len) = 0;
  virtual int closeFd(int fd) = 0;
};
IoOps* realIoOps();  // ioctl(2)/mmap(2)/open(2)/close(2)

struct InitParams {
  std::uint32_t deviceId = 0;              // instance RM pour CL_DEVICE_0 ; devPath sélectionne le minor XCARD_INFO
  const char* ctlPath = "/dev/nvidiactl";
  const char* devPath = "/dev/nvidia0";
  const char* amdResourceSysfs = nullptr;  // ex. /sys/bus/pci/devices/<AMD_PCI>/resource
                                           // -> verif aperture (sgtDma0 dans rBAR du peer) ; null = saut
  std::uint64_t vaBase = 0x10000;          // contrat X51 fige
  std::uint64_t vaLimit = 0xFFFFFFFFull;
  int wantChannels = 1;                    // 1..3 : 0xb, puis 0xa, puis 0x9 (tolerance de carence)
  // Mode d'import de la fenetre :
  //   0 = privileged X51 escape (220) first, fallback 0x0071 (direct VRAM)
  //   1 = GTT import without root: direct 0x0071+NVOS46, no escape ioctl
  int importMode = 0;
  std::uint32_t windowMapFlags = 0xFFFFFFFF;  // fenetre NVOS46 : 0xFFFFFFFF = balayage (0x14, 4K, 64K, 2MB)
  IoOps* io = nullptr;                     // null = realIoOps()
};

struct BufInfo {
  std::uint64_t devVa = 0;   // VA dans la vaspace de la session (pour copy_async)
  void* host = nullptr;      // vue hote (null si sans vue)
  std::uint64_t size = 0;
};

enum class BufKind { Vidmem, Sysmem };

struct CopyReq {
  std::uint64_t srcVa = 0;
  std::uint64_t dstVa = 0;
  std::uint64_t len = 0;     // <= 0x7FFFFF*4 dwords... le banc plafonne via decoupage appele ; 128 Mo ok
  int channel = 0;           // index < channels()
};

class Session {
 public:
  Session();
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  // Phases C du banc : ouvres /dev/nvidia*, client RM, device, subdevice, vaspace, canaux CE.
  Status init(const InitParams& p = {});

  // Phase B cote appelant : le dma-buf du peer est deja exporte (ex. HIP/HSA cote AMD).
  // Phases C(import 220)+D(NVOS46) : mappe la fenetre dans la vaspace de la session.
  Status importWindow(int dmabufFd, std::uint64_t size, BufInfo* out);

  // Exporte un buffer local (allocBuf) en dma-buf fd reel (escape 217). Le fd est
  // la propriete de l'appelant (a fermer). W_B cote AMD (import KFD partenaire).
  Status exportDmabuf(const BufInfo& b, int* fdOut);

  // Helpers chaine front-end — a empiler dans l'ordre puis submitFeChain.
  static std::vector<std::uint32_t> semWait(std::uint64_t va, std::uint64_t payload);
  static std::vector<std::uint32_t> semRelease(std::uint64_t va, std::uint64_t payload,
                                               bool timestamp = false);

  // Buffers locaux de la session (source/destination cote NVIDIA), maps NVOS46.
  Status allocBuf(BufKind kind, std::uint64_t size, BufInfo* out);

  // Emulation d'une copie CE (pushbuffer MEM_TO_MEM + semaphore), N slots par canal.
  // En vol > 12/canal : pompe automatiquement l'entree la plus ancienne.
  Status copyAsync(const CopyReq& r, std::uint32_t* seqOut);

  // Attente du semaphore (payload) emis par copyAsync sur ce canal.
  Status wait(std::uint32_t seq, int channel = 0, int timeoutMs = 10000);
  Status waitAll(int timeoutMs = 10000);

  // Chaine front-end custom : dwords pushbuffer bruts (methods host C56F
  // SEM_* subcanal 0 + CE), submitted as ONE GPFIFO entry (1 doorbell), with an
  // auto-appended RELEASE on the channel semaphore so wait(seq) works as usual.
  // Region pushbuffer separee (slot geant 48 KiB) pour les grosses chaines
  // (plafond connu ~480 Kio avant hang CE). Limit: <= 11000 dwords.
  Status submitFeChain(int channel, const std::uint32_t* dwords, int count,
                       std::uint32_t* seqOut);

  // Verif non bloquante : le payload 'seq' du semaphore canal est-il atteint ?
  bool feDone(std::uint32_t seq, int channel) const;

  int channels() const;
  Status lastError() const { return lastErr_; }
  // Metadonnees de l'import (debug/bench) :
  std::uint64_t importedSize() const { return win_.size; }
  std::uint64_t sgtDma0() const { return sgtDma0_; }
  std::uint32_t winMapFlags() const { return winMapFlagsUsed_; }

  // Acces debug pour autotests mock (visualiser pushbuffer/semaphore cote hote) :
  void* dbgPushbufHost(int channel) const;
  std::uint32_t* dbgSemHost(int channel) const;
  void* dbgUserdHost(int channel) const;

  // Contractual teardown order: channels -> unmaps -> frees -> X51 RELEASE -> RM.
  void close();

 private:
  struct Impl;
  std::unique_ptr<Impl> im_;
  Status lastErr_ = Status::OK;
  BufInfo win_{};
  std::uint64_t sgtDma0_ = 0;
  std::uint32_t winMapFlagsUsed_ = 0;
};

}  // namespace dp2p
#endif
