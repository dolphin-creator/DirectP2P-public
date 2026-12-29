// dp2p_link.cpp — GTT façade without root (AMD GEM + NVIDIA session import + C2 protocol).
// Deployment identifiers are supplied by the caller. The optional CUDA keeper is compiled
// only when DP2P_KEEPER is defined.
#include "dp2p_link.hpp"

#ifdef DP2P_KEEPER
#include <cuda_runtime.h>
#endif

#include <errno.h>
#include <fcntl.h>
#include <future>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/ioctl.h>

namespace dp2p {

namespace {
// encodage pushbuffer identique a dp2p_ce.cpp (header Ampere, typ=2 subcanal 0)
constexpr uint32_t HDR_ONE_L = 0;  // placeholder (macro inline ci-dessous)
#define HDR_ONE_LOCAL(m)   ((1u << 29) | (1u << 16) | ((m) >> 2))
#define HDR_INC_LOCAL(m,c) ((1u << 29) | ((uint32_t)(c) << 16) | ((m) >> 2))
#define HDR_SET_OBJECT_LOCAL 0x000u
#define CE_CLASS_LOCAL 0xC7B5u

// Linux UAPI DRM declarations derived from torvalds/linux v6.1 (drm.h).
// Copyright 1999 Precision Insight, Inc. and Copyright 2000 VA Linux Systems, Inc.
// The AMD/MIT notices are preserved in THIRD_PARTY_NOTICES.md.
constexpr int DRM_IOC_GEM_CREATE = 0x40;          // amdgpu (DRM_COMMAND_BASE+0)
constexpr int DRM_IOC_PRIME_H2F  = 0x2d;          // DRM_PRIME_HANDLE_TO_FD (uapi moderne)
struct DrmGemIn { uint64_t bo_size, alignment, domains, domain_flags; };
union DrmGem { DrmGemIn in_; struct { uint32_t handle; uint32_t pad; } out; };
struct DrmPrime { uint32_t handle, flags, fd; };

inline double now_us() {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}
}  // namespace

Link::Link() {}
Link::~Link() { close(); }

Status Link::init(const LinkParams& p) {
  // Nettoie un éventuel état partiel ou une initialisation précédente. close()
  // est idempotent et doit toujours être appelé avant de réutiliser l'objet.
  close();
  closed_ = false;
  p_ = p;
  // Deployment identifiers are supplied by the caller, not baked into public copies.
  if (!p_.amdRenderPath) p_.amdRenderPath = getenv("DP2P_AMD_RENDER_PATH");
  if (!p_.amdBdf) p_.amdBdf = getenv("DP2P_AMD_BDF");
  if (!p_.amdRenderPath || !p_.amdBdf) {
    fprintf(stderr, "DP2P configuration: set DP2P_AMD_RENDER_PATH and DP2P_AMD_BDF\n");
    close();
    return Status::INVALID;
  }
  if (p_.importMode != 1) {
    fprintf(stderr, "Link facade is GTT-only; use the dedicated Direct VRAM/rBAR benches for importMode=0\n");
    close();
    return Status::INVALID;
  }
  if (p_.keepAwake) {
    Status keeperStatus = keeperStart();
    if (keeperStatus != Status::OK) { close(); return keeperStatus; }
  }   // reveil lien en parallele (context CUDA ~1 s)
  // 1) GEM GTT (0x2) + prime fd
  drmFd_ = ::open(p_.amdRenderPath, O_RDWR | O_CLOEXEC);
  if (drmFd_ < 0) { close(); return Status::NO_DEVICE; }
  { DrmGem g; memset(&g, 0, sizeof g);
    g.in_ = { p.windowSize, 0x1000, 0x2 /*GTT*/, 0 };
    if (::ioctl(drmFd_, _IOWR('d', DRM_IOC_GEM_CREATE, DrmGem), &g) < 0 || !g.out.handle) {
      close();
      return Status::IMPORT_FAILED;
    }
    gemHandle_ = g.out.handle; }
  { DrmPrime pr; memset(&pr, 0, sizeof pr); pr.handle = gemHandle_; pr.flags = 0; pr.fd = ~0u;
    if (::ioctl(drmFd_, _IOWR('d', DRM_IOC_PRIME_H2F, DrmPrime), &pr) < 0 || (int)pr.fd < 0) {
      close();
      return Status::IMPORT_FAILED;
    }
    gemFd_ = (int)pr.fd; }
  // 2) session NV + canaux CE
  InitParams ip; ip.deviceId = p.nvDeviceId; ip.importMode = p_.importMode; ip.wantChannels = p.channels;
  ip.windowMapFlags = p.windowMapFlags;
  ip.ctlPath = p.ctlPath; ip.devPath = p.devPath;
  Status s = sess_.init(ip);
  if (s != Status::OK) { close(); return s; }
  // 3) import fenetre 0x0071 (sans escape, sans root)
  s = sess_.importWindow(gemFd_, p.windowSize, &win_);
  if (s != Status::OK) { close(); return s; }
  // 4) buffers staging systeme (4 KiB chacun, vus cote hote + vus cote NV)
  for (BufInfo* b : { &stgSeq_, &stgPay_, &stgAck_, &stgSlot_ }) {
    s = sess_.allocBuf(BufKind::Sysmem, 0x1000, b);
    if (s != Status::OK || !b->host) { close(); return Status::RM_SETUP_FAILED; }
  }
  return Status::OK;
}

#ifdef DP2P_KEEPER
Status Link::keeperStart() {
  if (keepThr_.joinable()) return Status::OK;  // idempotent, jamais de thread joinable écrasé
  keepStop_ = 0;
  auto started = std::make_shared<std::promise<Status>>();
  std::future<Status> future = started->get_future();
  try {
    keepThr_ = std::thread([this, started] {
      Status startup = Status::OK;
      char* h = nullptr; char* d = nullptr;
      // Le device CUDA est thread-local : ne pas confondre avec nvDeviceId/devPath RM.
      if (cudaSetDevice(p_.cudaDevice) != cudaSuccess) startup = Status::RM_SETUP_FAILED;
      if (startup == Status::OK && cudaFree(0) != cudaSuccess)
        startup = Status::RM_SETUP_FAILED;  // init context après sélection du device
      if (startup == Status::OK && cudaMallocHost((void**)&h, 16384) != cudaSuccess)
        startup = Status::RM_SETUP_FAILED;
      if (startup == Status::OK && cudaMalloc((void**)&d, 16384) != cudaSuccess)
        startup = Status::RM_SETUP_FAILED;
      if (startup != Status::OK) {
        if (d) cudaFree(d);
        if (h) cudaFreeHost(h);
        started->set_value(startup);
        return;
      }
      memset(h, 1, 16384);
      started->set_value(Status::OK);
      while (!keepStop_.load()) {
        if (cudaMemcpy(d, h, 16384, cudaMemcpyHostToDevice) != cudaSuccess) break;
        if (cudaMemcpy(h, d, 16384, cudaMemcpyDeviceToHost) != cudaSuccess) break;
        usleep(20000);
      }
      cudaFree(d); cudaFreeHost(h);
    });
  } catch (...) {
    return Status::RM_SETUP_FAILED;
  }
  return future.get();
}
void Link::keeperStop() {
  keepStop_ = 1;
  if (keepThr_.joinable()) keepThr_.join();
}
#else
Status Link::keeperStart() { return Status::OK; }
void Link::keeperStop() {}
#endif

Status Link::partnerStart() {
  if (!p_.partnerBin) return Status::INVALID;
  // handshake via fichier log (le pipe + fork se fait bouffer des lignes par le runtime HIP)
  int logfd = ::open("dp2p_partner.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (logfd < 0) return Status::INVALID;
  pid_t pid = fork();
  if (pid < 0) { ::close(logfd); return Status::INVALID; }
  if (pid == 0) {
    // enfant : fd fenetre en 3 (sans CLOEXEC via dup2), stdout+stderr vers le log
    if (dup2(gemFd_, 3) < 0) _exit(126);
    if (dup2(logfd, 1) < 0) _exit(126);
    dup2(logfd, 2);
    ::close(logfd);
    char afd[8], asz[24], aN[16], aDl[24], aLm[8], aBo[16], aWm[24];
    snprintf(afd, sizeof afd, "3");
    snprintf(asz, sizeof asz, "%llu", (unsigned long long)p_.windowSize);
    snprintf(aN, sizeof aN, "%u", p_.partnerRounds);
    snprintf(aDl, sizeof aDl, "%llu", p_.partnerDeadlineCycles);
    snprintf(aLm, sizeof aLm, "%d", p_.partnerLmode);
    snprintf(aBo, sizeof aBo, "%u", p_.partnerBackoffNs);
    snprintf(aWm, sizeof aWm, "%llu", p_.partnerWarmCycles);
    execl(p_.partnerBin, p_.partnerBin, afd, asz, aN, aDl, p_.amdBdf, aLm, aBo, aWm, (char*)nullptr);
    _exit(127);
  }
  ::close(logfd);
  partnerPid_ = pid;
  // poll du log jusqu'a READY (attente technique de demarrage, max 60 s)
  double t0 = now_us();
  for (;;) {
    FILE* f = fopen("dp2p_partner.log", "r");
    if (f) {
      char buf[4096]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
      if (strstr(buf, "READY")) return Status::OK;
      if (strstr(buf, "pas de")) return Status::CHANNEL_FAILED;
    }
    int st; if (waitpid(pid, &st, WNOHANG) == pid) { partnerPid_ = -1; return Status::CHANNEL_FAILED; }
    if (now_us() - t0 > 60e6) return Status::TIMEOUT;
    usleep(50000);
  }
}

Status Link::send(uint32_t j, uint32_t payload, int ch) {
  if (closed_) return Status::CLOSED;
  uint32_t slot = j & 255;
  volatile uint32_t* payHost = (volatile uint32_t*)stgPay_.host;
  payHost[slot] = payload;
  CopyReq r; r.channel = ch;
  r.srcVa = stgPay_.devVa + slot * 4; r.dstVa = win_.devVa + (IDX_NVPAY + slot) * 4; r.len = 4;
  uint32_t s1; Status s = sess_.copyAsync(r, &s1); if (s != Status::OK) return s;
  s = sess_.wait(s1, ch, 5000); if (s != Status::OK) return s;
  volatile uint32_t* seqHost = (volatile uint32_t*)stgSeq_.host;
  seqHost[0] = j;
  r.srcVa = stgSeq_.devVa; r.dstVa = win_.devVa + IDX_SEQ * 4; r.len = 4;
  uint32_t s2; s = sess_.copyAsync(r, &s2); if (s != Status::OK) return s;
  return sess_.wait(s2, ch, 5000);
}

Status Link::wait(uint32_t j, int timeoutMs, int ch, uint32_t* ackOut, uint32_t* adpayOut) {
  if (closed_) return Status::CLOSED;
  uint32_t slot = j & 255;
  double t0 = now_us();
  for (;;) {
    CopyReq r; r.channel = ch;
    r.srcVa = win_.devVa + IDX_ACK * 4; r.dstVa = stgAck_.devVa; r.len = 4;
    uint32_t s1; Status s = sess_.copyAsync(r, &s1); if (s != Status::OK) return s;
    s = sess_.wait(s1, ch, 5000); if (s != Status::OK) return s;
    uint32_t ack = ((volatile uint32_t*)stgAck_.host)[0];
    if (ackOut) *ackOut = ack;
    if (ack >= j) break;
    if (now_us() - t0 > (double)timeoutMs * 1e3) return Status::TIMEOUT;
  }
  CopyReq r; r.channel = ch;
  r.srcVa = win_.devVa + (IDX_ADPAY + slot) * 4; r.dstVa = stgSlot_.devVa; r.len = 4;
  uint32_t s2; Status s = sess_.copyAsync(r, &s2); if (s != Status::OK) return s;
  s = sess_.wait(s2, ch, 5000); if (s != Status::OK) return s;
  uint32_t ad = ((volatile uint32_t*)stgSlot_.host)[0];
  if (adpayOut) *adpayOut = ad;
  return Status::OK;
}

Status Link::bulkCe(const BufInfo& src, const BufInfo& dst, uint64_t nbytes, int ch) {
  if (closed_) return Status::CLOSED;
  uint64_t off = 0;
  while (off < nbytes) {
    uint64_t maxc = p_.bulkChunk ? p_.bulkChunk : 0x2000000ull;
    uint64_t chunk = nbytes - off; if (chunk > maxc) chunk = maxc;
    CopyReq r; r.channel = ch; r.srcVa = src.devVa + off; r.dstVa = dst.devVa + off; r.len = chunk;
    uint32_t sq; Status s = sess_.copyAsync(r, &sq); if (s != Status::OK) return s;
    s = sess_.wait(sq, ch, 30000); if (s != Status::OK) return s;
    off += chunk;
  }
  return Status::OK;
}

Status Link::bulkSubmit(const BufInfo& src, const BufInfo& dst, uint64_t nbytes, int ch, uint32_t* seq) {
  if (closed_) return Status::CLOSED;
  if (!nbytes || nbytes > 0x2000000ull) return Status::INVALID;
  CopyReq r; r.channel = ch; r.srcVa = src.devVa; r.dstVa = dst.devVa; r.len = nbytes;
  return sess_.copyAsync(r, seq);
}

Status Link::ceWait(uint32_t seq, int ch, int timeoutMs) {
  if (closed_) return Status::CLOSED;
  return sess_.wait(seq, ch, timeoutMs);
}

// ---------- peer window, push-push front-end, waitFrontend, and autonomous DMA chain ----------

Status Link::peerWindowInit(uint64_t) {
  if (closed_) return Status::CLOSED;
  if (wbFd_ >= 0) return Status::OK;
  // Use the AMD GEM window itself for the peer mapping. The partner maps the same
  // allocation through KFD; a duplicated descriptor is detected with fstat.
  int fd = ::fcntl(gemFd_, F_DUPFD_CLOEXEC, 0);
  if (fd < 0) return Status::RM_SETUP_FAILED;
  wbFd_ = fd;
  wbVa_ = win_.devVa + 0x10000;
  return Status::OK;
}

Status Link::partnerZStart(unsigned N, unsigned long long deadlineCycles, int pollmode,
                           unsigned long long warm) {
  if (closed_ || wbFd_ < 0) return Status::INVALID;
  int logfd = ::open("dp2p_partnerZ.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (logfd < 0) return Status::INVALID;
  pid_t pid = fork();
  if (pid < 0) { ::close(logfd); return Status::INVALID; }
  if (pid == 0) {
    if (dup2(gemFd_, 3) < 0) _exit(126);
    if (dup2(wbFd_, 4) < 0) _exit(126);
    if (dup2(logfd, 1) < 0) _exit(126);
    dup2(logfd, 2);
    ::close(logfd);
    const char* bin = p_.partnerZBin ? p_.partnerZBin : "./pingpong_amd_z";
    char aN[16], aDl[24], aPol[8], aWm[24], aSz[24];
    snprintf(aSz, sizeof aSz, "%llu", (unsigned long long)p_.windowSize);
    snprintf(aN, sizeof aN, "%u", N);
    snprintf(aDl, sizeof aDl, "%llu", deadlineCycles);
    snprintf(aPol, sizeof aPol, "%d", pollmode);
    snprintf(aWm, sizeof aWm, "%llu", warm);
    execl(bin, bin, "3", aSz, "4", aN, aDl, p_.amdBdf, aPol, aWm, (char*)nullptr);
    _exit(127);
  }
  ::close(logfd);
  partnerZPid_ = pid;
  double t0 = now_us();
  for (;;) {
    FILE* f = fopen("dp2p_partnerZ.log", "r");
    if (f) {
      char buf[4096]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
      if (strstr(buf, "READY")) return Status::OK;
      if (strstr(buf, "KO") || strstr(buf, "errno") || strstr(buf, "pas de")) {
        partnerZPid_ = -1; waitpid(pid, nullptr, 0); return Status::CHANNEL_FAILED;
      }
    }
    int st; if (waitpid(pid, &st, WNOHANG) == pid) { partnerZPid_ = -1; return Status::CHANNEL_FAILED; }
    if (now_us() - t0 > 60e6) return Status::TIMEOUT;
    usleep(50000);
  }
}

Status Link::feWaitPeer(unsigned j, int ch, uint32_t* seqOut) {
  if (closed_) return Status::CLOSED;
  auto w = Session::semWait(wbVa_ + ((j & 63) << 6), ((uint64_t)j << 32) | g_amd(j));  // 64 lignes cache
  return sess_.submitFeChain(ch, w.data(), (int)w.size(), seqOut);
}

Status Link::pushPushRun(unsigned N, unsigned chunkRounds, int ch, PartnerStats* ps,
                         std::vector<uint64_t>* stampsOut) {
  if (closed_ || wbFd_ < 0 || !N) return Status::INVALID;
  if (!chunkRounds || chunkRounds > 30) chunkRounds = 30;   // keep each GPFIFO chain within the supported fetch region
  BufInfo stamps{};
  uint64_t sbytes = ((uint64_t)N * 16 + 0xFFF) & ~0xFFFull;   // arrondi page : sinon map cote NV echoue
  Status s = sess_.allocBuf(BufKind::Sysmem, sbytes, &stamps);
  if (s != Status::OK || !stamps.host || !stamps.devVa) {
    fprintf(stderr, "PP_STAMPS_ALLOC s=%d host=%d\n", (int)s, stamps.host != nullptr);
    return s == Status::OK ? Status::RM_SETUP_FAILED : s;
  }
  const uint64_t wa = win_.devVa;                    // mot 0 = LL_nv (zone protocole, run dedie)
  uint32_t lastSeq = 0;
  for (unsigned base = 1; base <= N; base += chunkRounds) {
    unsigned hi = base + chunkRounds - 1; if (hi > N) hi = N;
    std::vector<uint32_t> d;
    d.reserve((hi - base + 1) * 18);
    for (unsigned j = base; j <= hi; j++) {
      if (j > 1) { auto w = Session::semWait(wbVa_ + (((j - 1) & 63) << 6), ((uint64_t)(j - 1) << 32) | g_amd(j - 1));
                   d.insert(d.end(), w.begin(), w.end()); }
      auto r = Session::semRelease(wa, ((uint64_t)j << 32) | f_nv(j));
      d.insert(d.end(), r.begin(), r.end());
      auto ts = Session::semRelease(stamps.devVa + (uint64_t)(j - 1) * 16, (uint64_t)j, true);
      d.insert(d.end(), ts.begin(), ts.end());
    }
    s = sess_.submitFeChain(ch, d.data(), (int)d.size(), &lastSeq);
    if (s != Status::OK) return s;
  }
  s = sess_.wait(lastSeq, ch, (int)(10000ull + N / 2));
  if (s != Status::OK) { fprintf(stderr, "PP_LASTWAIT_TMO seq=%u\n", lastSeq); return s; }
  if (stampsOut) {
    const uint64_t* sh = (const uint64_t*)stamps.host;
    stampsOut->assign(sh, sh + (size_t)N * 2);
  }
  (void)ps;
  return Status::OK;
}

Status Link::partnerZFinish(PartnerStats* ps, int timeoutMs) {
  if (partnerZPid_ > 0) {
    double t0 = now_us();
    int status = 0; pid_t got; bool signaled = false;
    while ((got = waitpid(partnerZPid_, &status, WNOHANG)) == 0) {
      if (!signaled && now_us() - t0 > (double)timeoutMs * 1e3 * 0.7) {
        kill(partnerZPid_, SIGTERM); signaled = true;
      }
      if (now_us() - t0 > (double)timeoutMs * 1e3) break;
      usleep(20000);
    }
    if (got == partnerZPid_) partnerZPid_ = -1;
  }
  // parsing du log (AMD_SEQ/ERR/TOUT/ST uniquement; TSEQ/TACK restent dans le fichier)
  if (ps) {
    FILE* f = fopen("dp2p_partnerZ.log", "r");
    if (f) {
      char buf[65536]; size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f);
      auto num = [&](const char* key) -> uint32_t {
        char* p = strstr(buf, key); if (!p) return 0;
        return (uint32_t)strtoul(p + strlen(key), nullptr, 10);
      };
      ps->err = num("AMD_ERR="); ps->tout = num("AMD_TOUT=");
      ps->st = num("AMD_ST="); ps->seq = num("AMD_SEQ=");
    }
  }
  return Status::OK;
}

Status Link::bulkChain(const BufInfo& src, const BufInfo& dst, uint64_t chunk,
                       unsigned nChunks, int ch, uint64_t** doorHost, uint32_t* lastSeq) {
  if (closed_ || !chunk || chunk > 0x2000000ull || !nChunks) return Status::INVALID;
  if (!doorBuf_.host) {
    Status s = sess_.allocBuf(BufKind::Sysmem, 0x100, &doorBuf_);
    if (s != Status::OK || !doorBuf_.host) return s == Status::OK ? Status::RM_SETUP_FAILED : s;
    memset(doorBuf_.host, 0, 0x100);
  }
  std::vector<uint32_t> d;
  d.reserve(nChunks * 32 + 2);
  d.push_back(HDR_ONE_LOCAL(HDR_SET_OBJECT_LOCAL)); d.push_back(CE_CLASS_LOCAL);
  for (unsigned k = 0; k < nChunks; k++) {
    auto w = Session::semWait(doorBuf_.devVa, (uint64_t)k + 1);
    d.insert(d.end(), w.begin(), w.end());
    uint64_t off = (uint64_t)k * chunk;
    d.push_back(HDR_INC_LOCAL(0x400, 6));
    d.push_back((uint32_t)((src.devVa + off) >> 32)); d.push_back((uint32_t)(src.devVa + off));
    d.push_back((uint32_t)((dst.devVa + off) >> 32)); d.push_back((uint32_t)(dst.devVa + off));
    d.push_back((uint32_t)chunk); d.push_back((uint32_t)chunk);
    d.push_back(HDR_INC_LOCAL(0x418, 2));
    d.push_back((uint32_t)chunk); d.push_back(0);
    d.push_back(HDR_INC_LOCAL(0x240, 4));
    d.push_back((uint32_t)((doorBuf_.devVa + 0x40) >> 32)); d.push_back((uint32_t)(doorBuf_.devVa + 0x40));
    d.push_back(k + 1); d.push_back(0);   // release vers zone sparee du door (jamais VA 0)
    d.push_back(HDR_ONE_LOCAL(0x300));
    d.push_back(0x18Eu);
  }
  uint32_t seq = 0;
  Status s = sess_.submitFeChain(ch, d.data(), (int)d.size(), &seq);
  if (s != Status::OK) return s;
  *doorHost = (uint64_t*)doorBuf_.host;
  if (lastSeq) *lastSeq = seq;
  return Status::OK;
}

Status Link::partnerFinish(PartnerStats* out, int timeoutMs) {
  // 1) lit le statut fenetre via CE (mots 514..517 d'un coup)
  BufInfo st; Status s = sess_.allocBuf(BufKind::Sysmem, 0x1000, &st);
  if (s != Status::OK) return s;
  if (!st.host) return Status::RM_SETUP_FAILED;
  CopyReq r; r.channel = 0;
  r.srcVa = win_.devVa + IDX_AERR * 4; r.dstVa = st.devVa; r.len = 16;
  uint32_t sq; s = sess_.copyAsync(r, &sq); if (s != Status::OK) return s;
  s = sess_.wait(sq, 0, 5000); if (s != Status::OK) return s;
  uint32_t* w = (uint32_t*)st.host;
  if (out) { out->err = w[0]; out->st = w[1]; out->tout = w[2]; out->cycles = w[3]; }
  // 2) waitpid gracieux (le partenaire sort par N ou deadline ; JAMAIS SIGKILL direct)
  if (partnerPid_ > 0) {
    double t0 = now_us();
    int status = 0; pid_t got;
    bool signaled = false;
    while ((got = waitpid(partnerPid_, &status, WNOHANG)) == 0) {
      if (!signaled && now_us() - t0 > (double)timeoutMs * 1e3 * 0.7) {
        kill(partnerPid_, SIGTERM); signaled = true;   // TERM seulement
      }
      if (now_us() - t0 > (double)timeoutMs * 1e3) break;
      usleep(20000);
    }
    if (got == partnerPid_) partnerPid_ = -1;
  }
  return Status::OK;
}

void Link::close() {
  // Toujours nettoyer, même si closed_ était resté true après un init échoué.
  // Les descripteurs et les threads sont réinitialisés pour rendre close() idempotent.
  keeperStop();
  if (partnerPid_ > 0) {
    kill(partnerPid_, SIGTERM);              // gracieux ; jamais SIGKILL apres import actif
    int st; double t0 = now_us();
    while (waitpid(partnerPid_, &st, WNOHANG) == 0 && now_us() - t0 < 3e6) usleep(20000);
    partnerPid_ = -1;
  }
  if (partnerZPid_ > 0) {                    // partenaire push-push, pareil gracieux
    kill(partnerZPid_, SIGTERM);
    int st; double t0 = now_us();
    while (waitpid(partnerZPid_, &st, WNOHANG) == 0 && now_us() - t0 < 3e6) usleep(20000);
    partnerZPid_ = -1;
  }
  if (partnerPipe_ >= 0) { ::close(partnerPipe_); partnerPipe_ = -1; }
  if (wbFd_ >= 0) { ::close(wbFd_); wbFd_ = -1; }   // fd dmabuf W_B (l'objet vit dans la session)
  sess_.close();
  if (gemFd_ >= 0) { ::close(gemFd_); gemFd_ = -1; }
  if (drmFd_ >= 0) { ::close(drmFd_); drmFd_ = -1; }
  gemHandle_ = 0;
  closed_ = true;
}

}  // namespace dp2p
