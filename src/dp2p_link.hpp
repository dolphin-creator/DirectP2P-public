// dp2p_link.hpp — high-level DirectP2P GTT façade without root
//
//   init(window_spec) -> window_va() / send(seq,payload) / wait(seq,timeout) /
//   bulk_ce(src,dst,len) / close()
//
// Architecture:
//  * AMD GEM allocation in the GTT domain, exported with PRIME and imported by the
//    NVIDIA Session with importMode=1 (no escape ioctl).
//  * Fixed C2 window layout: IDX_SEQ=0, IDX_ACK=1, NVPAY=2..257, ADPAY=258..513,
//    AERR=514, AST=515, ATOUT=516, ACYC=517. Words >=600 are reserved.
//  * Ping-pong and bulk CE transfers use separate channels on the same ordered queue.
//  * close() performs graceful teardown; the partner also has a cycle deadline.
#ifndef DP2P_LINK_HPP
#define DP2P_LINK_HPP
#include "dp2p_ce.hpp"
#include <sys/types.h>
#include <memory>
#include <thread>
#include <atomic>

namespace dp2p {

// layout fenetre C2 (mots u32) — identique pingpong_amd_w.cpp, NE PAS TOUCHER
constexpr unsigned IDX_SEQ = 0, IDX_ACK = 1, IDX_NVPAY = 2, IDX_ADPAY = 258;
constexpr unsigned IDX_AERR = 514, IDX_AST = 515, IDX_ATOUT = 516, IDX_ACYC = 517;
constexpr unsigned IDX_NVSEM_REQ = 600, IDX_NVSEM_ACKW = 601;  // zone libre (passager NV)
constexpr unsigned KMUL = 0x9E3779B9u;
inline uint32_t f_nv(uint32_t j)  { return 0x5EED0000u ^ (j * KMUL); }
inline uint32_t g_amd(uint32_t j) { return 0xD00D0000u ^ (j * KMUL); }

struct LinkParams {
  const char* amdRenderPath = nullptr;      // DP2P_AMD_RENDER_PATH or explicit
  const char* partnerBin = nullptr;      // null = pas de partenaire (CE seul)
  const char* partnerZBin = "./pingpong_amd_z";  // optional push-push partner
  const char* amdBdf = nullptr;          // DP2P_AMD_BDF or explicit
  uint32_t nvDeviceId = 0;               // instance RM pour CL_DEVICE_0 ; devPath sélectionne /dev/nvidiaN
  int cudaDevice = 0;                    // ordinal CUDA du keeper, indépendant de l'instance RM
  uint64_t windowSize = 0x10000;         // 64 KiB (contrat C2)
  uint32_t windowMapFlags = 0xFFFFFFFF;  // NVOS46 flags fenetre (0xFFFFFFFF = auto/sweep)
  uint64_t bulkChunk = 0;                // 0 = 32 MiB (defaut)
  int importMode = 1;                    // 1 = GTT sans root ; la facade Link refuse les autres modes (bancs Direct séparés)
  int keepAwake = 1;                     // 1 = optional CUDA keeper thread for small pinned copies:
                                         //   deployment-specific link behavior; not validated here.
  int channels = 2;                      // canal 0 = ping-pong, canal 1 = bulk
  // partenaire :
  unsigned partnerRounds = 1000;         // N rounds attendus (sinon deadline)
  unsigned long long partnerDeadlineCycles = 900000000ull;  // ~5 min @ ~3 GHz
  int partnerLmode = 0;                  // 0 = C2 exact (acquire+fence)
  unsigned partnerBackoffNs = 0;
  unsigned long long partnerWarmCycles = 0;
  // session NV :
  const char* ctlPath = "/dev/nvidiactl";
  const char* devPath = "/dev/nvidia0";
};

struct PartnerStats { uint32_t seq=0, ack=0, err=0, st=0, tout=0, cycles=0; };

class Link {
 public:
  Link();
  ~Link();
  Link(const Link&) = delete;
  Link& operator=(const Link&) = delete;

  // 1) GEM GTT + prime fd + session RM + canaux CE + import 0x0071 + buffers staging
  Status init(const LinkParams& p = {});
  // 2) (optionnel) demarre le partenaire HIP resident (exec, fd herite en 3)
  Status partnerStart();
  Status keeperStart();
  void keeperStop();
  uint64_t windowVa() const { return win_.devVa; }
  const BufInfo& windowBuf() const { return win_; }
  uint64_t windowSize() const { return win_.size; }
  int dmabufFd() const { return gemFd_; }   // a dupliquer (SCM_RIGHTS) pour passager python
  int channels() const { return sess_.channels(); }
  uint32_t winMapFlags() const { return sess_.winMapFlags(); }
  void* dbgUserd(int ch) const { return sess_.dbgPushbufHost(ch) ? sess_.dbgUserdHost(ch) : nullptr; }
  const BufInfo& window() const { return win_; }

  // ping-pong (role NV) : payload attendu = f_nv(j) cote partenaire C2
  Status send(uint32_t j, uint32_t payload, int ch = 0);
  // attend ack>=j ; si ok, verifie aussi ADPAY slot j&255 (attendu g_amd(j))
  Status wait(uint32_t j, int timeoutMs = 2000, int ch = 0,
              uint32_t* ackOut = nullptr, uint32_t* adpayOut = nullptr);

  // volumetrique : copie CE synchrone (decoupee en tranches 32 MiB)
  Status bulkCe(const BufInfo& src, const BufInfo& dst, uint64_t nbytes, int ch = 1);
  // variante asynchrone (1 tranche <= 32 MiB) pour cohabitation monothread :
  Status bulkSubmit(const BufInfo& src, const BufInfo& dst, uint64_t nbytes, int ch, uint32_t* seq);
  Status ceWait(uint32_t seq, int ch, int timeoutMs = 30000);
  Status allocBuf(BufKind k, uint64_t size, BufInfo* out) { return sess_.allocBuf(k, size, out); }
  bool bulkDone(uint32_t seq, int ch) const { return sess_.feDone(seq, ch); }

  // ---------- front-end / push-push / chaine DMA autonome ----------
  // W_B : vidmem locale exportee en dma-buf (import KFD cote partenaire AMD).
  Status peerWindowInit(uint64_t size = 0x10000);
  uint64_t peerWindowVa() const { return wbVa_; }
  int peerWindowFd() const { return wbFd_; }
  // Peer protocol: LL_nv j:pay in W_A word 0, LL_amd in W_B word 0.
  Status partnerZStart(unsigned N, unsigned long long deadlineCycles, int pollmode = 0,
                       unsigned long long warm = 0);
  // push-push front-end : N tours, chaine [WAIT wb(LL_amd(j-1)), REL wa(LL_nv(j)), REL stamp(ts)]
  // 1 doorbell par tranche de chunkRounds. RTT = periode fine des timestamps FE.
  Status pushPushRun(unsigned N, unsigned chunkRounds, int ch, PartnerStats* ps,
                     std::vector<std::uint64_t>* stampsOut = nullptr);
  Status partnerZFinish(PartnerStats* ps, int timeoutMs = 30000);
  // attente front-end (pas de kernel, pas de CE) : WAIT wb >= LL_amd(j) puis ceWait(seq)
  Status feWaitPeer(unsigned j, int ch, uint32_t* seqOut);
  // chaine DMA autonome : nChunks copies gatees par semaphore hote (1 doorbell total,
  // ensuite chaque *door=k+1 declenche la copie k sans nouvelle soumission).
  Status bulkChain(const BufInfo& src, const BufInfo& dst, uint64_t chunk, unsigned nChunks,
                   int ch, std::uint64_t** doorHost, uint32_t* lastSeq);

  // lit le statut fenetre (AERR/AST) + attend la fin partenaire (gracieux)
  Status partnerFinish(PartnerStats* out, int timeoutMs = 30000);
  void close();

 private:
  Session sess_;
  LinkParams p_;
  int drmFd_ = -1, gemFd_ = -1; uint32_t gemHandle_ = 0;
  BufInfo win_{}, stgSeq_{}, stgPay_{}, stgAck_{}, stgSlot_{};
  BufInfo wb_{}, doorBuf_{};            // optional peer window and doorbell buffers
  uint64_t wbVa_ = 0;
  int wbFd_ = -1;
  pid_t partnerZPid_ = -1;
  pid_t partnerPid_ = -1;
  int partnerPipe_ = -1;
  std::atomic<int> keepStop_{0};
  std::thread keepThr_;
  bool closed_ = true;
};

}  // namespace dp2p
#endif
