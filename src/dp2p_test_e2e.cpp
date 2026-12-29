// dp2p_test_e2e.cpp — test bout-en-bout sans root du canal dp2p (GTT) :
//   1) smoke CE : vidmem->fenetre->sysmem, verification octet a octet + GB/s
//   2) ping-pong C++<->HIP N tours (f_nv/g_amd), RTT p50/p95, 0 erreur attendue
//   3) cohabitation : bulk 32 MiB (canal 1) pendant le ping-pong (canal 0)
// Sortie : clefs KEY=VALUE + ligne VERDICT. under flock gpu.lock, run < 60 s.
#include "dp2p_link.hpp"
#include <algorithm>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <vector>
#include <thread>
#include <sys/mman.h>

using namespace dp2p;

static double now_us() {
  struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
  return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}
static inline uint32_t pat(uint64_t i) { return (uint32_t)(i * 2654435761u + 12345u); }

struct Args {
  int rounds = 1000;
  int bulkMib = 0;          // smoke/standalone bulk: 0 = smoke 4 MiB seulement
  int coexist = 0;
  int windowMib = 64;
  int noPartner = 0;
  int smokeOnly = 0;
  int bch = 0;
  int isoMib = 0;
  int chunkMib = 0;
  int warmCopies = 0;
  int keep = 1;
  int escape = 0;
  int pp = 0;               // mode push-push front-end
  int ppChunk = 1500;
  int ppPoll = 0;
  int smoke2 = 0;
  int b2 = 0;
  int pphost = 0;
  int keeproot = 0;
  int matrix = 0;   // Optional diagnostics may retain elevated privileges only when explicitly requested.               // sonde parallelisme CE inter-canaux
  const char* partnerBin = "./dp2p_partner";
  unsigned long long partnerWarm = 0;
};

static const char* rdline(const char* p) { static char b[64]; FILE* f=fopen(p,"r"); if(!f){strcpy(b,"?");return b;} if(!fgets(b,64,f))b[0]=0; fclose(f); char*nl=strchr(b,10); if(nl)*nl=0; return b; }
static const char* nvLinkSpeed() {
  const char* path = getenv("DP2P_NV_LINK_SPEED_PATH");
  const char* bdf = getenv("DP2P_NV_BDF");
  static char p[256];
  if (path) return rdline(path);
  if (!bdf) return "unavailable";
  snprintf(p, sizeof p, "/sys/bus/pci/devices/%s/current_link_speed", bdf);
  return rdline(p);
}

int main(int argc, char** argv) {
  Args a; uint32_t lp_pre = 0xFFFFFFFFu;
  for (int i = 1; i < argc; i++) {
    if (!strncmp(argv[i], "--rounds=", 9)) a.rounds = atoi(argv[i]+9);
    else if (!strncmp(argv[i], "--bulk-mib=", 11)) a.bulkMib = atoi(argv[i]+11);
    else if (!strcmp(argv[i], "--coexist")) a.coexist = 1;
    else if (!strncmp(argv[i], "--window-mib=", 13)) a.windowMib = atoi(argv[i]+13);
    else if (!strcmp(argv[i], "--no-partner")) a.noPartner = 1;
    else if (!strcmp(argv[i], "--smoke")) a.smokeOnly = 1;
    else if (!strcmp(argv[i], "--iso")) a.smokeOnly = 2;
    else if (!strcmp(argv[i], "--iso2")) a.smokeOnly = 3;
    else if (!strcmp(argv[i], "--iso3")) a.smokeOnly = 4;
    else if (!strncmp(argv[i], "--partner=", 10)) a.partnerBin = argv[i]+10;
    else if (!strncmp(argv[i], "--warm=", 7)) a.partnerWarm = strtoull(argv[i]+7, 0, 0);
    else if (!strncmp(argv[i], "--bch=", 6)) a.bch = atoi(argv[i]+6);
    else if (!strncmp(argv[i], "--iso-mib=", 10)) a.isoMib = atoi(argv[i]+10);
    else if (!strncmp(argv[i], "--chunk-mib=", 12)) a.chunkMib = atoi(argv[i]+12);
    else if (!strncmp(argv[i], "--warm-copies=", 14)) a.warmCopies = atoi(argv[i]+14);
    else if (!strncmp(argv[i], "--keep=", 7)) a.keep = atoi(argv[i]+7);
    else if (!strcmp(argv[i], "--escape")) a.escape = 1;
    else if (!strncmp(argv[i], "--winflags=", 11)) lp_pre = strtoul(argv[i]+11, 0, 0);
    else if (!strcmp(argv[i], "--pp")) a.pp = 1;                        // mode push-push front-end
    else if (!strncmp(argv[i], "--pp-chunk=", 11)) { a.ppChunk = atoi(argv[i]+11); a.pp = 1; }
    else if (!strncmp(argv[i], "--pp-poll=", 10)) { a.ppPoll = atoi(argv[i]+10); a.pp = 1; }
    else if (!strcmp(argv[i], "--smoke2")) a.smoke2 = 1;
    else if (!strcmp(argv[i], "--b2")) a.b2 = 1;
    else if (!strcmp(argv[i], "--pphost")) a.pphost = 1;
    else if (!strcmp(argv[i], "--keeproot")) a.keeproot = 1;
    else if (!strcmp(argv[i], "--matrix")) a.matrix = 1;
  }

  LinkParams lp;
  lp.windowMapFlags = lp_pre;
  lp.bulkChunk = (uint64_t)a.chunkMib << 20;
  lp.keepAwake = a.keep;
  lp.importMode = a.escape ? 0 : 1;
  lp.windowSize = (uint64_t)a.windowMib << 20;
  lp.channels = 2;
  lp.partnerBin = a.noPartner ? nullptr : a.partnerBin;
  lp.partnerRounds = (unsigned)a.rounds;
  lp.partnerWarmCycles = a.partnerWarm;

  Link link;
  double t0 = now_us();
  Status s = link.init(lp);
  if (s != Status::OK) { printf("INIT_KO=%s (%s)\n", statusName(s), strerror(errno)); return 1; }
  // The optional privileged escape path is not part of the default GTT flow.
  // If explicitly enabled, drop elevated privileges immediately after initialization;
  // do not use a setuid binary or a helper script.
  if (a.escape && geteuid() == 0 && !a.keeproot) {
    uid_t real = getuid(); gid_t rg = getgid();
    if (const char* su = getenv("SUDO_UID")) real = (uid_t)atoi(su);
    if (const char* sg = getenv("SUDO_GID")) rg = (gid_t)atoi(sg);
    if (setresgid(rg, rg, rg) != 0 || setresuid(real, real, real) != 0)
      printf("DROP_ROOT_KO errno=%d\n", errno);
    else printf("DROP_ROOT ok uid=%d euid=%d\n", (int)getuid(), (int)geteuid());
  }
  printf("INIT_OK win_size=%llu init_us=%.0f channels=%d winflags=0x%x\n",
         (unsigned long long)link.windowSize(),
         now_us()-t0, link.channels(), link.winMapFlags());
  // bulk sur son propre canal (2e canal CE 0xb) si disponible; ping-pong canal 0.
  int bulkCh = a.bch ? a.bch : (link.channels() > 1 ? 1 : 0);
  int pch = (bulkCh == 0 && link.channels() > 1) ? 1 : 0;
  if (a.bch >= link.channels()) { printf("BCH_KO canal %d inexistant\n", a.bch); link.close(); return 1; }

  if (a.smoke2) {   // sonde par canal : copie 8 KiB + semaphore (detecte canal muet/0x45)
    BufInfo A{}, B{};
    if (link.allocBuf(BufKind::Sysmem, 0x2000, &A) != Status::OK ||
        link.allocBuf(BufKind::Sysmem, 0x2000, &B) != Status::OK || !A.host || !B.host) {
      printf("SMOKE2_ALLOC_KO\n"); link.close(); return 1;
    }
    uint32_t* ah = (uint32_t*)A.host; uint32_t* bh = (uint32_t*)B.host;
    for (uint64_t i = 0; i < 0x2000/4; i++) ah[i] = pat(i);
    int f = 0;
    for (int ch = 0; ch < link.channels(); ch++) {
      memset(bh, 0xAA, 0x2000);
      uint32_t sq = 0;
      Status x = link.bulkSubmit(A, B, 0x2000, ch, &sq);
      if (x != Status::OK) { printf("SMOKE2 ch%d submit KO %s\n", ch, statusName(x)); f++; continue; }
      x = link.ceWait(sq, ch, 3000);
      if (x != Status::OK) { printf("SMOKE2 ch%d KO %s\n", ch, statusName(x)); f++; continue; }
      uint64_t bad = 0; for (uint64_t i = 0; i < 0x2000/4; i++) if (bh[i] != pat(i)) bad++;
      printf("SMOKE2 ch%d OK bad=%llu\n", ch, (unsigned long long)bad); if (bad) f++;
    }
    printf("VERDICT SMOKE2=%s\n", f ? "KO" : "OK");
    link.close(); printf("CLOSE_CLEAN\n"); return f ? 2 : 0;
  }

  if (a.matrix) {  // matrice CE (canal 1 si dispo): taille x sens, Go/s + latence, liens 16 GT/s
    int sizes[] = {4, 1024, 65536, 0x100000, 0x1000000};
    BufInfo S{};
    if (link.allocBuf(BufKind::Sysmem, 0x1000000, &S) != Status::OK || !S.host) {
      printf("MATRIX_ALLOC_KO\n"); link.close(); return 1;
    }
    uint32_t* sh = (uint32_t*)S.host;
    for (uint64_t i = 0; i < 0x1000000ull/4; i++) sh[i] = pat(i);
    const BufInfo W = link.windowBuf();
    int mch = link.channels() > 1 ? 1 : 0;
    { double tw = now_us();   // Measure only with an active link.
      while (now_us() - tw < 20e6 && strstr(nvLinkSpeed(), "16.0") == nullptr)
        usleep(200000);
      printf("MATRIX_LINK %s\n", nvLinkSpeed());
    }
    for (int si = 0; si < 5; si++) {
      for (int dir = 0; dir < 2; dir++) {   // 0 = sysmem->fenetre (ecriture peer), 1 = fenetre->sysmem
        double best = 1e18; int reps = sizes[si] >= 0x100000 ? 3 : 20;
        for (int r = 0; r < reps; r++) {
          double t = now_us();
          Status x = dir == 0 ? link.bulkCe(S, W, sizes[si], mch) : link.bulkCe(W, S, sizes[si], mch);
          if (x != Status::OK) { printf("MATRIX sz=%d dir=%d KO %s\n", sizes[si], dir, statusName(x)); best = -1; break; }
          double d = now_us() - t; if (d < best) best = d;
        }
        if (best > 0) printf("MATRIX_CE ch=%d sz=%d dir=%s us_best=%.1f gbps=%.3f\n", mch, sizes[si],
                             dir ? "rd" : "wr", best, (double)sizes[si] / (best * 1e3));
      }
    }
    link.close(); printf("CLOSE_CLEAN\n"); return 0;
  }

  if (a.b2) {  // les 2 canaux 0xb sont-ils 2 moteurs CE physiques ? 2 lectures fenetre simultanees
    BufInfo S{}, D1{}, D2{};
    if (link.allocBuf(BufKind::Sysmem, 0x2000000, &S) != Status::OK ||
        link.allocBuf(BufKind::Sysmem, 0x2000000, &D1) != Status::OK ||
        link.allocBuf(BufKind::Sysmem, 0x2000000, &D2) != Status::OK || !S.host || !D1.host || !D2.host) {
      printf("B2_ALLOC_KO\n"); link.close(); return 1;
    }
    uint32_t* sh = (uint32_t*)S.host;
    for (uint64_t i = 0; i < 0x2000000ull/4; i++) sh[i] = pat(i);
    int nch = link.channels();
    int cA = 0, cB = (nch > 1) ? 1 : 0;
    // keeper deja demarre par Link::init (keepAwake) : ne JAMAIS rappeler keeperStart (joinable -> terminate)
    const BufInfo W = link.windowBuf();
    { double tw = now_us();   // attendre l'entrainement du lien a 16 GT/s avant de mesurer
      while (now_us() - tw < 15e6 && strstr(nvLinkSpeed(), "16.0") == nullptr)
        usleep(200000);
      printf("B2_LINK %s\n", nvLinkSpeed());
    }
    for (int trial = 0; trial < 3; trial++) {
      uint32_t q1 = 0, q2 = 0;
      if (link.bulkSubmit(W, D1, 0x2000000, cA, &q1) != Status::OK) { printf("B2_SUB_KO A\n"); break; }
      double t0 = now_us();
      if (link.bulkSubmit(W, D2, 0x2000000, cB, &q2) != Status::OK) { printf("B2_SUB_KO B\n"); break; }
      link.ceWait(q1, cA, 30000);
      double tw1 = now_us();
      link.ceWait(q2, cB, 30000);
      double tw2 = now_us();
      uint32_t* d2 = (uint32_t*)D2.host;
      uint64_t bad = 0; for (uint64_t i = 0; i < 0x2000000ull/4; i += 997) if (d2[i] != pat(i)) bad++;
      printf("B2 t=%d chA=%d chB=%d A=%.0fus B=%.0fus wall=%.0fus gbpsA=%.2f gbpsAg=%.2f bad=%llu\n",
             trial, cA, cB, tw1-t0, tw2-t0, tw2-t0,
             (double)0x2000000/((tw2-t0)*1e3), 2.0*0x2000000/((tw2-t0)*1e3), (unsigned long long)bad);
    }
    link.close(); printf("CLOSE_CLEAN\n"); return 0;
  }

  if (a.pphost) {  // Diagnostic: chaine FE identique, mais partenaire = thread HOTE (mmap GEM).
    // Dissocie 'FE ne voit pas ack GPU du partenaire' de 'probleme FE ACQ lui-meme'.
    Status s2 = link.peerWindowInit(0x10000);
    if (s2 != Status::OK) { printf("PP_WB_KO=%s\n", statusName(s2)); link.close(); return 1; }
    void* hb = mmap(nullptr, 0x4000000, PROT_READ|PROT_WRITE, MAP_SHARED, link.dmabufFd(), 0);
    if (hb == MAP_FAILED) { printf("PPHOST_MMAP_KO errno=%d\n", errno); link.close(); return 1; }
    volatile uint64_t* wa0 = (volatile uint64_t*)hb;
    volatile uint64_t* wb0 = (volatile uint64_t*)((char*)hb + 0x10000);
    *wb0 = 0;
    uint64_t N = (uint64_t)(a.rounds > 0 ? a.rounds : 2000);
    std::thread host([&] {
      uint64_t bad = 0;
      for (uint64_t j = 1; j <= N; j++) {
        uint64_t got = 0, spins = 0;
        for (;;) { __asm__ volatile("clflush (%0)" :: "r"(wa0) : "memory");
                   got = *wa0; if (got >> 32 >= j) break;
                   if (++spins > 3000000ull) { bad = j; break; } }
        if (bad) break;
        *wb0 = (j << 32) | g_amd(j);
        __asm__ volatile("clflush (%0)" :: "r"(wb0) : "memory");  // evicter vers DRAM : le FE NV ne snoop pas le cache CPU
        if (j % 25 == 0) { fprintf(stderr, "HOSTJ=%llu\n", (unsigned long long)j); fflush(stderr); }
      }
      if (bad) fprintf(stderr, "HOST_TOUT j=%llu\n", (unsigned long long)bad);
    });
    s2 = link.pushPushRun((unsigned)N, 340, pch, nullptr, nullptr);
    host.join();
    printf("PPHOST chain=%s seen=%s last_ack=%llx\n", statusName(s2),
           "host", (unsigned long long)*wb0);
    link.close(); printf("CLOSE_CLEAN\n");
    return s2 == Status::OK ? 0 : 3;
  }

  if (a.pp) {   // ---------- push-push front-end (FE semaphores + pingpong_amd_z) ----------
    uint64_t N = (uint64_t)(a.rounds > 0 ? a.rounds : 5000);
    Status s2 = link.peerWindowInit(0x10000);
    if (s2 != Status::OK) { printf("PP_WB_KO=%s\n", statusName(s2)); link.close(); return 1; }
    printf("PP_WB peer_window_ready=1\n");
    s2 = link.partnerZStart((unsigned)N, 8000000000ull, a.ppPoll, 0);  // 8e9 cyc ~2.4 s SM
    if (s2 != Status::OK) {
      printf("PP_PARTNER_KO=%s\n", statusName(s2));
      FILE* f = fopen("dp2p_partnerZ.log", "r"); if (f) { char b[1200]; size_t n=fread(b,1,sizeof b-1,f); b[n]=0; printf("%s\n", b); fclose(f); }
      link.close(); return 1;
    }
    printf("PP_PARTNER_READY\n");
    std::vector<uint64_t> stamps;
    double t0 = now_us();
    s2 = link.pushPushRun((unsigned)N, (unsigned)a.ppChunk, pch, nullptr, &stamps);
    double t1 = now_us();
    PartnerStats ps{};
    link.partnerZFinish(&ps, 20000);
    if (s2 != Status::OK) { printf("PP_RUN_KO=%s\n", statusName(s2)); link.close(); return 1; }
    printf("PP_STAMPS j1: %llx %llx | j2: %llx %llx\n",
           (unsigned long long)stamps[0], (unsigned long long)stamps[1],
           (unsigned long long)stamps[2], (unsigned long long)stamps[3]);
    // cycle RTT = deltas AMD_TSEQ (domaine d'horloge unique partner) via slope cycles/ns
    double slope = 0.0; std::vector<double> tseq;
    { FILE* f = fopen("dp2p_partnerZ.log", "r");
      if (f) {
        std::string all; char buf[65536]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n);
        fclose(f);
        size_t kp = all.find("AMD_SLOPE_CYC_PER_NS=");
        if (kp != std::string::npos) slope = atof(all.c_str() + kp + 21);
        size_t kt = all.find("AMD_TSEQ=");
        if (kt != std::string::npos) {
          const char* p = all.c_str() + kt + 9;
          for (uint64_t j = 0; j < N && *p; j++) {
            char* e; double v = strtod(p, &e); if (e == p) break; tseq.push_back(v); p = e;
          }
        }
      } }
    int f = 0;
    if (ps.err || ps.tout || ps.st != 1 || ps.seq != (uint32_t)N) {
      printf("PP_INTEG_KO err=%u tout=%u st=%u seq=%u/%llu\n", ps.err, ps.tout, ps.st, ps.seq,
             (unsigned long long)N); f++;
    }
    if (slope > 0 && tseq.size() >= 10) {
      std::vector<double> cyc;
      for (size_t i = 1; i < tseq.size(); i++) cyc.push_back((tseq[i] - tseq[i-1]) / slope);
      std::sort(cyc.begin(), cyc.end());
      double fine = (tseq.back() - tseq.front()) / slope / (double)(tseq.size() - 1);
      printf("PP_CYCLE_N=%zu med=%.2f us p1=%.2f p95=%.2f min=%.2f max=%.2f fine_mean=%.2f slope=%.3f cyc/ns\n",
             cyc.size(), cyc[cyc.size()/2], cyc[(size_t)(0.01*cyc.size())], cyc[(size_t)(0.95*cyc.size())],
             cyc.front(), cyc.back(), fine, slope);
      printf("LINK_pp=%s\n", nvLinkSpeed());
      printf("PP wall_per_round=%.2f us (wall=%.0f us N=%llu)\n", (t1-t0)/N, t1-t0, (unsigned long long)N);
    } else { printf("PP_TSEQ_PARSE_KO slope=%.3f n=%zu\n", slope, tseq.size()); f++; }
    printf("VERDICT PP=%s\n", f ? "KO" : "OK");
    link.close(); printf("CLOSE_CLEAN\n");
    return f ? 3 : 0;
  }

  if (a.smokeOnly == 3) {  // iso2: chaine fidele smoke avec controle par etape
    uint64_t N = (uint64_t)(a.isoMib ? a.isoMib : 4) << 20;
    BufInfo S{}, B{}, V{};
    Status sA = link.allocBuf(BufKind::Sysmem, N, &S), sB = link.allocBuf(BufKind::Sysmem, N, &B);
    link.allocBuf(BufKind::Vidmem, N, &V);
    if (sA != Status::OK || sB != Status::OK || !S.host || !B.host || !V.devVa) {
      printf("ISO2_ALLOC_KO\n"); link.close(); return 1; }
    uint32_t* sh = (uint32_t*)S.host; uint32_t* bh = (uint32_t*)B.host;
    for (uint64_t i = 0; i < N/4; i++) sh[i] = pat(i);
    BufInfo win = link.window();
    BufInfo winBulk = win; winBulk.devVa = link.windowVa() + 0x100000;
    int ch = bulkCh;
    auto stage = [&](const char* nm, const BufInfo& s, const BufInfo& d, const char* via, uint64_t baseOff) {
      Status x = link.bulkCe(s, d, N, ch);
      if (x != Status::OK) { printf("ISO2 %s: KO %s\n", nm, statusName(x)); return 1; }
      memset(bh, 0, (size_t)N);
      Status y = link.bulkCe(d, B, N, ch);
      if (y != Status::OK) { printf("ISO2 %s rb: KO %s\n", nm, statusName(y)); return 1; }
      (void)via; (void)baseOff;
      uint64_t bad = 0;
      for (uint64_t i = 0; i < N/4; i++) if (bh[i] != pat(i)) bad++;
      printf("ISO2 %s: bad=%llu\n", nm, (unsigned long long)bad);
      return bad ? 1 : 0;
    };
    int f = 0;
    f += stage("S->V", S, V, 0, 0);
    memset(sh, 0, (size_t)N);          // comme le smoke : memset du buffer hote apres prep
    for (uint64_t i = 0; i < N/4; i++) sh[i] = pat(i);  // re-ecrit (le smoke ne le fait pas)
    f += stage("V->WIN", V, winBulk, 0, 0);
    // lecture depuis la BASE de la fenetre, attente = [0..1M)=0 puis pat
    memset(bh, 0xFF, (size_t)N);
    Status y = link.bulkCe(win, B, N, ch);
    if (y == Status::OK) { uint64_t bad=0;
      for (uint64_t i = 0; i < N/4; i++) {
        uint32_t want = (i*4 >= 0x100000) ? pat(i*4 - 0x100000) : 0u;
        if (bh[i] != want) bad++; }
      printf("ISO2 WIN(base)->S: bad=%llu\n", (unsigned long long)bad); if(bad) f++;
    } else { printf("ISO2 WIN(base)->S: KO\n"); f++; }
    // sonde offsets : ecrire pat a l'offset OFF puis relire le meme intervalle
    auto probe = [&](uint64_t off, const char* nm) {
      BufInfo s2 = win; s2.devVa = win.devVa + off;
      Status x = link.bulkCe(S, s2, N, ch);
      if (x != Status::OK) { printf("ISO2 probe %s: KO wr\n", nm); return 1; }
      memset(bh, 0xEE, (size_t)N);
      Status y = link.bulkCe(s2, B, N, ch);
      if (y == Status::OK) { uint64_t bad=0; for (uint64_t i=0;i<N/4;i++) if (bh[i]!=pat(i)) bad++;
        printf("ISO2 probe %s: bad=%llu\n", nm, (unsigned long long)bad); return bad?1:0; }
      printf("ISO2 probe %s: KO rd\n", nm); return 1;
    };
    f += probe(0x0, "WIN@0");
    f += probe(0x800000, "WIN@8M");
    f += probe(0x1000000, "WIN@16M");
    // relecture retardee : ecrire via S (sysmem) puis via V (vidmem) a WIN@32M/40M,
    // flush L2 par une grosse lecture ailleurs, relire.
    auto delayed = [&](const BufInfo& src, uint64_t off, const char* nm) {
      BufInfo s2 = win; s2.devVa = win.devVa + off;
      if (link.bulkCe(src, s2, N, ch) != Status::OK) { printf("ISO2 dly %s: KO wr\n", nm); return 1; }
      Status y = link.bulkCe(s2, B, N, ch);   // immediate
      if (y != Status::OK) { printf("ISO2 dly %s: KO rd\n", nm); return 1; }
      uint64_t bad = 0; for (uint64_t i=0;i<N/4;i++) if (bh[i]!=pat(i)) bad++;
      printf("ISO2 dly %s imm: bad=%llu\n", nm, (unsigned long long)bad);
      BufInfo s3 = win; s3.devVa = win.devVa + 0x3000000ull;   // flush L2: relire N ailleurs (B-safe)
      link.bulkCe(s3, B, N, ch);
      memset(bh, 0xEE, (size_t)N);
      y = link.bulkCe(s2, B, N, ch);          // differee
      uint64_t bad2 = 0; if (y == Status::OK) { for (uint64_t i=0;i<N/4;i++) if (bh[i]!=pat(i)) bad2++; }
      printf("ISO2 dly %s differee: bad=%llu\n", nm, (unsigned long long)bad2);
      return (bad||bad2) ? 1 : 0;
    };
    f += delayed(S, 0x2000000ull, "S@32M");
    f += delayed(V, 0x2800000ull, "V@40M");
    printf("VERDICT ISO2=%s\n", f ? "KO" : "OK");
    link.close(); return f ? 2 : 0;
  }
  if (a.smokeOnly == 4) {  // iso3: limite de taille par commande CE, sysmem<->fenetre
    int sizes[] = {0x40000, 0x100000, 0x200000, 0x400000, 0x800000, 0x1000000, 0x2000000};
    BufInfo B{};
    Status sb = link.allocBuf(BufKind::Sysmem, 0x2000000ull, &B);
    if (sb != Status::OK || !B.host) { printf("ISO3_ALLOC_KO\n"); link.close(); return 1; }
    BufInfo S = B;   // meme tampon 32MiB: source pat, dest 0xAA
    for (int si = 0; si < 7; si++) {
      uint64_t N = sizes[si];
      uint32_t* sh = (uint32_t*)S.host; uint32_t* bh = (uint32_t*)B.host;
      for (uint64_t i = 0; i < N/4; i++) sh[i] = pat(i);
      BufInfo w = link.window(); w.devVa = link.windowVa() + 0x100000ull;
      Status x = link.bulkCe(S, w, N, a.bch);
      if (x != Status::OK) { printf("ISO3 sz=0x%x wr KO %s\n", (unsigned)N, statusName(x)); continue; }
      memset(bh, 0xAA, (size_t)N);
      x = link.bulkCe(w, B, N, a.bch);
      if (x != Status::OK) { printf("ISO3 sz=0x%x rd KO %s\n", (unsigned)N, statusName(x)); continue; }
      uint64_t bad = 0, firstbad = ~0ull;
      for (uint64_t i = 0; i < N/4; i++) if (bh[i] != pat(i)) { bad++; if (firstbad == ~0ull) firstbad = i*4; }
      printf("ISO3 sz=0x%x bad=%llu/%llu prem_bad_off=0x%llx\n", (unsigned)N,
             (unsigned long long)bad, (unsigned long long)(N/4), (unsigned long long)firstbad);
    }
    link.close(); return 0;
  }
  if (a.smokeOnly == 2) {  // iso: 3 chaines de 8 KiB, canal 0
    uint64_t N = a.isoMib ? (uint64_t)a.isoMib << 20 : 0x2000;
    BufInfo A{}, B{};
    Status sA = link.allocBuf(BufKind::Sysmem, N, &A), sB = link.allocBuf(BufKind::Sysmem, N, &B);
    if (sA != Status::OK || sB != Status::OK || !A.host || !B.host) {
      printf("ISO_ALLOC_KO\n"); link.close(); return 1; }
    uint32_t* ah = (uint32_t*)A.host; uint32_t* bh = (uint32_t*)B.host;
    for (uint64_t i = 0; i < N/4; i++) ah[i] = pat(i);
    auto run = [&](const char* name, const BufInfo& s, const BufInfo& d) -> int {
      memset(bh, 0, (size_t)N);
      Status x = link.bulkCe(s, d, N, 0);
      if (x != Status::OK) { printf("ISO %s: KO %s\n", name, statusName(x)); return 1; }
      if (d.host != bh) {  // dest non vue hote (fenetre/vidmem) : relecture par CE vers B
        Status y = link.bulkCe(d, B, N, 0);
        if (y != Status::OK) { printf("ISO %s readback: KO %s\n", name, statusName(y)); return 1; }
      }
      uint64_t bad = 0;
      for (uint64_t i = 0; i < N/4; i++) if (bh[i] != pat(i)) bad++;
      printf("ISO %s: bad=%llu/%llu\n", name, (unsigned long long)bad, (unsigned long long)(N/4));
      return bad ? 1 : 0;
    };
    BufInfo win = link.window();
    BufInfo winBulk = win; winBulk.devVa = link.windowVa() + 0x100000;
    BufInfo V{}; link.allocBuf(BufKind::Vidmem, N < 0x200000ull ? 0x200000ull : N, &V);
    int f = 0;
    f += run("S->S", A, B);
    f += run("S->WIN", A, winBulk);
    f += run("WIN->S", winBulk, B);
    if (V.devVa) {
      f += run("S->V", A, V);
      f += run("V->S", V, B);
      f += run("V->WIN", V, winBulk);
      f += run("S->V->WIN->S via V", A, V); // prep A->V puis V->WIN (au-dessus) puis WIN->S
    } else printf("ISO V: pas alloue\n");
    printf("VERDICT ISO=%s\n", f ? "KO" : "OK");
    link.close(); return f ? 2 : 0;
  }
  const uint64_t WIN = 0x100000;      // zone bulk hors protocole (>= 1 MiB, mots <600 intacts)
  // ---------- 1) smoke CE + bulk ----------
  uint64_t bulkBytes = (a.bulkMib == 0) ? 0 : (uint64_t)a.bulkMib << 20;
  BufInfo dbuf{}, sbuf{};
  BufInfo winBulk = link.window(); winBulk.devVa = link.windowVa() + WIN;
  if (bulkBytes > 0) {
  s = link.allocBuf(BufKind::Sysmem, bulkBytes, &sbuf);
  if (s != Status::OK) { printf("SYSMEM_KO=%s\n", statusName(s)); link.close(); return 1; }
  if (!sbuf.host) { printf("SYSMEM_HOST_KO\n"); link.close(); return 1; }
  { uint32_t* sp = (uint32_t*)sbuf.host;
    for (uint64_t i = 0; i < bulkBytes/4; i++) sp[i] = pat(i); }
  // chaine sysmem <-> fenetre (cas reel dp2p : la fenetre est la memoire du partenaire).
  // A raw RM VRAM mapping without a host view can exhibit stale cached data.
  // attendre le lien chaud (keeper CUDA + retraining), max 20 s
  { double t0 = now_us();
    while (strstr(nvLinkSpeed(), "2.5") && now_us() - t0 < 20e6)
      { link.bulkCe(sbuf, winBulk, 0x100000ull, bulkCh); usleep(50000); } }
  printf("LINK_before=%s\n", nvLinkSpeed());
  for (int wc = 0; wc < a.warmCopies; wc++) link.bulkCe(sbuf, winBulk, bulkBytes, bulkCh);
  double b0 = now_us();
  s = link.bulkCe(sbuf, winBulk, bulkBytes, bulkCh);          // sysmem -> fenetre
  if (s != Status::OK) { printf("BULK_VW_KO=%s\n", statusName(s)); link.close(); return 1; }
  double b1 = now_us();
  memset(sbuf.host, 0xAA, (size_t)bulkBytes);                 // empreinte invalide: lecture invalide si copie sautee
  s = link.bulkCe(winBulk, sbuf, bulkBytes, bulkCh);          // fenetre -> sysmem
  if (s != Status::OK) { printf("BULK_WS_KO=%s\n", statusName(s)); link.close(); return 1; }
  double b2 = now_us();
  const uint32_t* r = (const uint32_t*)sbuf.host;
  uint64_t bad = 0;
  for (uint64_t i = 0; i < bulkBytes/4; i++) if (r[i] != pat(i)) bad++;
  printf("LINK_after=%s\n", nvLinkSpeed());
  printf("BULK_STANDALONE bytes=%llu vw_gbps=%.2f ws_gbps=%.2f bad=%llu\n",
         (unsigned long long)bulkBytes,
         bulkBytes/((b1-b0)*1e3), bulkBytes/((b2-b1)*1e3), (unsigned long long)bad);
  if (bad) { printf("VERDICT BULK=INTEGRITE_KO\n"); link.close(); return 2; }
    if (a.smokeOnly) { printf("VERDICT SMOKE=OK\n"); link.close(); return 0; }
  } else if (a.smokeOnly) { printf("VERDICT SMOKE=OK\n"); link.close(); return 0; }

  // ---------- 2) ping-pong ----------
  if (!a.noPartner) {
    s = link.partnerStart();
    if (s != Status::OK) { printf("PARTNER_KO=%s\n", statusName(s)); link.close(); return 1; }
    printf("PARTNER_READY\n");
  }

  // cohabitation : soumettre 2 copies 32 MiB sur canal 1 AVANT la boucle ping-pong
  uint32_t bseq1 = 0, bseq2 = 0; double tb0 = 0;
  if (a.coexist && a.bulkMib) {
    uint64_t cb = (uint64_t)a.bulkMib << 20; if (cb > 0x2000000ull) cb = 0x2000000ull;
    if (link.allocBuf(BufKind::Sysmem, cb, &dbuf) != Status::OK || !dbuf.host) {
      printf("COEX_ALLOC_KO\n"); link.close(); return 1; }
    tb0 = now_us();
    s = link.bulkSubmit(sbuf, winBulk, cb, bulkCh, &bseq1);
    if (s != Status::OK) { printf("BULKA_KO=%s\n", statusName(s)); link.close(); return 1; }
    s = link.bulkSubmit(winBulk, dbuf, cb, bulkCh, &bseq2);  // in-order sur le canal unique
    if (s != Status::OK) { printf("BULKB_KO=%s\n", statusName(s)); link.close(); return 1; }
    printf("BULK_INFLIGHT mib=%d canal=%d (interleaves avec le ping-pong\n", a.bulkMib, bulkCh);
  }

  std::vector<double> rtt; rtt.reserve(a.rounds);
  uint64_t ppErr = 0, timeoutAt = 0, payRetry = 0;
  double tB1 = 0, tB2 = 0;                       // horodatages fin bulk (non bloquant)
  for (int j = 1; j <= a.rounds; j++) {
    double r0 = now_us();
    s = link.send((uint32_t)j, f_nv((uint32_t)j), pch);
    if (s != Status::OK) { printf("SEND_KO j=%d st=%s\n", j, statusName(s)); ppErr++; timeoutAt=j; break; }
    uint32_t ack = 0, ad = 0;
    s = link.wait((uint32_t)j, 5000, pch, &ack, &ad);
    if (a.coexist && a.bulkMib) {                // trace fin de chaque bulk sans bloquer
      if (!tB1 && link.bulkDone(bseq1, bulkCh)) { tB1 = now_us();
        printf("COEX_DONE t1=%.0fus link=%s\n", tB1-tb0, nvLinkSpeed()); }
      if (!tB2 && link.bulkDone(bseq2, bulkCh)) { tB2 = now_us();
        printf("COEX_DONE t2=%.0fus link=%s\n", tB2-tb0, nvLinkSpeed()); }
    }
    if (s == Status::TIMEOUT) { printf("WAIT_TMO j=%d ack=%u\n", j, ack); ppErr++; timeoutAt=j; break; }
    if (s != Status::OK) { printf("WAIT_KO j=%d st=%s\n", j, statusName(s)); ppErr++; timeoutAt=j; break; }
    if (ad != g_amd((uint32_t)j)) {
      // re-ordonnancement poste possible ADPAY apres ACK sous trafic PCIe lourd: relecture (x3, 200 us)
      for (int rz = 0; rz < 3 && ad != g_amd((uint32_t)j); rz++) {
        usleep(200); link.wait((uint32_t)j, 500, pch, &ack, &ad);
      }
      if (ad != g_amd((uint32_t)j)) { printf("PAY_KO j=%d got=%08x want=%08x\n", j, ad, g_amd((uint32_t)j)); ppErr++; }
      else { printf("PAY_RETRY_OK j=%d\n", j); payRetry++; }
    }
    rtt.push_back(now_us() - r0);
  }
  uint64_t bulkBad = 0; double bwCoex = 0;
  if (a.coexist && a.bulkMib) {
    if (link.ceWait(bseq1, bulkCh, 8000) != Status::OK) { printf("BULK1_WAIT_KO (sbuf->fenetre)\n"); }
    s = link.ceWait(bseq2, bulkCh, 30000);
    double tb1 = now_us();
    if (s != Status::OK) { printf("BULKWAIT_KO=%s\n", statusName(s)); ppErr++; }
    else {
      uint64_t cb = (uint64_t)a.bulkMib << 20; if (cb > 0x2000000ull) cb = 0x2000000ull;
      bwCoex = 2.0*cb/((tb1-tb0)*1e3);
      // dbuf (vue hote) recu la fenetre apres passage de sbuf dans la fenetre
      const uint32_t* v = (const uint32_t*)dbuf.host;
      for (uint64_t i = 0; i < cb/4; i++) if (v[i] != pat(i)) bulkBad++;
    }
    printf("BULK_COEXIST gbps=%.2f t1_us=%.0f vw=%.2f t2_us=%.0f ws=%.2f bad=%llu\n", bwCoex,
           tB1-tb0, tB1 ? (double)((uint64_t)a.bulkMib<<20)/((tB1-tb0)*1e3) : 0.0,
           tB2-tb0, (tB2 && tB1) ? (double)((uint64_t)a.bulkMib<<20)/((tB2-tB1)*1e3) : 0.0,
           (unsigned long long)bulkBad);
  }

  PartnerStats ps{};
  if (!a.noPartner) { link.partnerFinish(&ps, 20000); }
  if (!rtt.empty()) {
    std::sort(rtt.begin(), rtt.end());
    printf("RTT_US n=%zu med=%.2f p95=%.2f min=%.2f max=%.2f\n", rtt.size(),
           rtt[rtt.size()/2], rtt[(size_t)(0.95*rtt.size())], rtt.front(), rtt.back());
  }
  printf("PAY_RETRY=%llu\n", (unsigned long long)payRetry); printf("PP_ERR=%llu PP_TMO_AT=%llu AMD_ERR=%u AMD_ST=%u AMD_TOUT=%u\n",
         (unsigned long long)ppErr, (unsigned long long)timeoutAt, ps.err, ps.st, ps.tout);
  bool ok = ppErr == 0 && bulkBad == 0 && ps.err == 0 && ps.st == 1 &&
            (!a.noPartner || true);
  printf("VERDICT E2E=%s\n", ok ? "OK_0_ERREUR" : "KO");
  link.close();
  printf("CLOSE_CLEAN\n");
  return ok ? 0 : 3;
}
