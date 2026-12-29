// pb_amd.cpp v1 — AMD partner for the P2PBAR kit (amd v3 fork).
// Fenetre = 512 KiB, layout D1a IDENTIQUE dans les deux modes :
//   gtt    : GEM GTT on the AMD card (prime fd) -> local KFD import (as in d1a)
//   direct : GEM VRAM NO_CPU imported by NVIDIA via escape220 (prime fd also
//            exportable cote AMD)           -> import KFD local (comme r22e)
// MODES :
//   2 = SEQ/PIPE (recopié d1a_amd : stage_k + guard_k + payload + ACK atomique)
//   3 = CHAIN (echo resident) : attend gate_i (mot 8o TAGL, atomic SYSTEM ACQUIRE —
//       AUTORISE car HORS chemin de mesure, l'horloge maitre est le globaltimer NV),
//       ecrit echo_i = gate_i+1 en NON-ATOMIC sur la ligne ACKW dediee
//       (__builtin_nontemporal_store si dispo, sinon volatile+threadfence_system —
//       anti-livelock : le noyau NV storm-discard n'interdit que les lignes qu'il
//       discarde, et le partenaire n'y fait AUCUN atomic store).
// Forensique D1B : le relay (WA+0x60100, ecrit par le noyau NV a chaque tour) est
// copie en vidmem par rel_k et imprime par le watchdog hote — si tinygrad gele
// cote python (ctrl_t numpy interdit), le log partenaire reste la seule trace.
// MODE 4 (MIXED, decret 11/12) : DEUX fenetres — W_A = porte ARMW (GTT dans les
// DEUX modes : le signal part par la RAM hote), W_D = payload PAYD + TAGLINE a des
// offsets DEDIES (0x0 / 0x07FF00) qui ne chevauchent jamais le layout W_A. En mode
// direct: the payload travels over rBAR (AMD VRAM): PCIe does NOT order the posted writes
// entre les deux chemins -> la porte t peut etre vue avant TAGLINE(t)/payload(t).
// Le noyau mix_k attend la porte (atomic SYSTEM ACQUIRE — seuls les loads
// atomiques scope-system sont frais cote AMD, D1a), ne traite QUE les tours
// contigus t==tvu+1 (saut = latence de detection 10-46 us, HORS metrique, compte
// dans st[4]), puis IMMEDIATEMENT : TAGLINE 4 mots u32 {0xA5A50000|t, t, ~t, t}
// -> viol=1 si differents de l'attendu pour t ; 32 mots payload echantillonnes
// (k=0,256,...,7936 ; motif u32(k)=(t<<16)^k) -> badp ; puis ack ACKW=t (le NV
// n'attaque le tour t+1 qu'apres l'ack : l'evaluation ne peut pas etre ecrasee).
// Ces atomics sont HORS chemin de mesure : la metrique de MIXED est le VIOL, pas
// la cadence.
// PIEGES conserves : pas de pinned dans les noyaux (faulte 700 avec imports KFD) ;
// mmap hote du prime = EACCES ; pas d'impression dans les boucles chaudes.
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/types.h>
#include <thread>
#include <atomic>

#define CK(x) do { hipError_t e__=(x); if(e__!=hipSuccess){printf("AMD_KO %s @%d: %s\n",#x,__LINE__,hipGetErrorString(e__));fflush(stdout);exit(2);} } while(0)

struct KfdImportDmabufArgs { __u64 va_addr, handle; __u32 gpu_id, dmabuf_fd; };
#define KFD_IMPORT_DMABUF _IOWR('k', 0x1d, struct KfdImportDmabufArgs)
struct KfdMapMemArgs { __u64 handle, device_ids_array_ptr; __u32 n_devices, n_success; };
#define KFD_MAP_MEM_TO_GPU _IOWR('k', 0x18, struct KfdMapMemArgs)

typedef unsigned long long u64;
typedef unsigned u32;

// layout commun avec pb_run.py (D1a + RELAY) :
constexpr u64 ACT=0x10000;  // W_B (FB-NVIDIA): partner push only
constexpr u64 CNTOUT=0x0000, DONEW=0x0008, PART=0x10000, PSTRIDE=0x11000, SRCF=0x70200;
constexpr u64 ARMW=0x60000, TAGL=0x60008, CNTIN=0x60080, ACKW=0x600C0, RELAY=0x60100;
// layout W_D (MIXED, mode 4) : offsets DEDIES, jamais partages avec W_A :
constexpr u64 PAYD_D=0x0, TAGLINE_D=0x7FF00;   // payload 32768 o + TAGLINE 16 o

static __u32 find_gpu_id(int render_minor){
  for (int n=0;n<16;n++){ char pp[300]; FILE* f;
    snprintf(pp,sizeof pp,"/sys/class/kfd/kfd/topology/nodes/%d/properties",n);
    f=fopen(pp,"r"); if(!f) continue; char line[256]; int have=0, rm=-1;
    while(fgets(line,sizeof line,f)) if(sscanf(line,"drm_render_minor %d",&rm)==1 && rm==render_minor) have=1;
    fclose(f); if(!have) continue;
    char gp[300]; snprintf(gp,sizeof gp,"/sys/class/kfd/kfd/topology/nodes/%d/gpu_id",n);
    f=fopen(gp,"r"); if(!f) continue; unsigned v=0; if(fscanf(f,"%u",&v)!=1) v=0; fclose(f);
    if(v) return v; }
  return 0;
}
static int busid_match(const char*bus,const char*want){
  char a[96],b[96]; int k=0;
  for(const char*c=bus;*c&&k<95;c++) a[k++]=(char)tolower((unsigned char)*c); a[k]=0;
  k=0; for(const char*c=want;*c&&k<95;c++) b[k++]=(char)tolower(*c); b[k]=0;
  return strstr(a,b)?1:0;
}

// ---- MODE 2 : stage_k (porte DONE -> push act GTT->FB -> doorbell CNT_IN) ----
__global__ void stage_k(u64* wb, u64* wa, u64 N, u64 depth, u64 PUSH, u64 TAG, u64 DL_IT, u64* sit, volatile u64* st, const u64* stop){
  if (TAG==0xFFFFFFFEull) return;
  if (threadIdx.x==0)
    __hip_atomic_store((u64*)(wa+ARMW/8), TAG, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
  __shared__ u64 go;
  for (u64 t=1;t<=N;t++){
    long need=(long)t-1L-(long)depth;
    if (threadIdx.x==0){
      go=1;
      for(u64 it=0;;it++){
        long d=(long)__hip_atomic_load((u64*)(wa+DONEW/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
        if (d >= need) break;
        if (it>=DL_IT){ st[1]=2u; go=0; break; }
        if ((it&4095)==0 && __hip_atomic_load((u64*)stop, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)){ st[1]=7u; go=0; break; }
      }
    }
    __syncthreads();
    if (!go) return;
    if (PUSH){
      uint4* dst=(uint4*)(wb + ACT/8);
      const uint4* src=(const uint4*)(wa + SRCF/8);
      for (u64 i=threadIdx.x;i<640;i+=256) dst[i]=src[i];
      __threadfence_system();
      __syncthreads();
    }
    if (threadIdx.x==0){
      __hip_atomic_store((u64*)(wa+CNTIN/8), t, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
      sit[t-1]=t;
    }
    __syncthreads();
  }
  if (threadIdx.x==0) st[1]=3u;
}

// ---- MODE 2 : guard_k (verif payload + ACK) ----
__global__ void guard_k(u64* wb, u64* wa, u64 N, u64 ACK, u64 PARTSZ, u64 DL_IT, u64* iters, u64* badp, volatile u64* st, const u64* stop){
  if (threadIdx.x!=0) return;
  for (u64 t=1;t<=N;t++){
    u64 it=0, s;
    for(;;it++){
      s = __hip_atomic_load((u64*)(wa+CNTOUT/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
      if (s >= t) break;
      if (it>=DL_IT){ st[2]=2u; return; }
      if ((it&4095)==0 && __hip_atomic_load((u64*)stop, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)){ st[2]=7u; return; }
    }
    iters[t-1]=it;
    if (PARTSZ){
      const volatile u64* p=(const volatile u64*)(wa + (PART + ((t&3)*PSTRIDE))/8);
      u64 nwd=PARTSZ/8; if(nwd>32) nwd=32;
      u64 bad=0;
      for(u64 i=0;i<nwd;i++){ u64 want=0xA500000000000000ull|((t&0xFFFFF)<<20)|(i&0xFFFFF);
        if (__hip_atomic_load((const u64*)(p+i), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)!=want) bad++; }
      if (bad){ atomicAdd(badp,bad); st[3]=1u; }
    }
    if (ACK) __hip_atomic_store((u64*)(wa+ACKW/8), t, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
  }
  st[2]=3u;
}

// ---- MODE 3 : echo_k (CHAIN resident, partenaire = echo pur) ----
__global__ void echo_k(u64* wa, u64 N, u64 DL_IT, u64* iters, volatile u64* st, const u64* stop){
  if (threadIdx.x!=0) return;
  u64 last=0;
  for (u64 i=1;i<=N;i++){
    u64 gate=0, it=0;
    for(;;){
      gate = __hip_atomic_load((u64*)(wa+TAGL/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
      if (gate > last) break;                                     // gate STRICTEMENT nouveau
      it++;
      if (it>=DL_IT){ st[2]=2u; return; }
      if ((it&4095)==0 && __hip_atomic_load((u64*)stop, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)){ st[2]=7u; return; }
    }
    last=gate; iters[i-1]=it;
    u64 echo=gate+1;
#ifdef USE_NONTMP
    __builtin_nontemporal_store(echo, (u64*)(wa+ACKW/8));
#else
    *(volatile u64*)(wa+ACKW/8) = echo; __threadfence_system();
#endif
  }
  st[2]=3u;
}

// ---- MODE 3 : rel_k copie le relay NV (WA+0x60100) en vidmem pour le watchdog ----
__global__ void rel_k(u64* wa, u64 N, volatile u64* st, const u64* stop){
  if (threadIdx.x!=0) return;
  for (u64 it=0;;it++){
    u64 r=__hip_atomic_load((u64*)(wa+RELAY/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
    st[0]=r;
    u32 status=(u32)(r&0xFFull);
    if (status==2 || status==3 || status==7) break;               // noyau NV sorti (fin ou timeout)
    if ((it&8191)==0 && __hip_atomic_load((u64*)stop, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)) break;
  }
}

// ---- MODE 4 : mix_k (MIXED : porte GTT dans W_A, payload+TAGLINE dans W_D) ----
// La porte arrive par la RAM hote (W_A GTT), le payload par rBAR direct (W_D VRAM
// en mode direct). PCIe n'ordonne PAS entre chemins distincts -> mesurer le taux
// de tours ou la porte t est vue alors que TAGLINE(t) n'est PAS encore visible.
// SEULS les loads ATOMIQUES scope-system sont frais cote AMD (D1a : les lectures
// simples resteraient peers dans le L2 AMD) -> tout en __hip_atomic_load ACQUIRE
// SYSTEM. Ces atomics sont HORS chemin de mesure (la metrique est le viol).
// Handshake : CNTIN=1 emis au demarrage (le NV attend ce signal avant le tour 1) ;
// ack ACKW=t apres evaluation (le NV n'emet la porte t+1 qu'apres l'ack : le
// payload du tour t ne peut pas etre ecrase pendant l'evaluation -> pas de faux
// positifs par ecrasement). Tours non contigus = latence de detection, HORS
// metrique, comptes dans st[4] (le saut est akicke quand meme pour ne pas figer).
__global__ void mix_k(u64* wa, u64* wd, u64 N, u64 DL_IT, u64* tvv, u64* vio, u64* badv, u64* tgv, volatile u64* st, const u64* stop){
  if (threadIdx.x!=0) return;
  __hip_atomic_store((u64*)(wa+CNTIN/8), 1ull, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);  // start
  u64 tvu=0, skip=0;
  for(;;){
    u64 it=0, t=0;
    for(;;){
      t = __hip_atomic_load((u64*)(wa+ARMW/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
      if (t > tvu) break;
      if (++it >= DL_IT){ st[2]=2u; return; }
      if ((it&4095)==0 && __hip_atomic_load((u64*)stop, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)){ st[2]=7u; return; }
    }
    if (t != tvu+1){                        // saut : hors metrique, mais akicke
      skip++; st[4]=skip;
      __hip_atomic_store((u64*)(wa+ACKW/8), t, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
      tvu=t;
      if (tvu>=N) break;
      continue;
    }
    tvu=t;
    const u32 e0=0xA5A50000u|(u32)t, e1=(u32)t, e2=~(u32)t, e3=(u32)t;
    const u32* tg=(const u32*)(wd + TAGLINE_D/8);           // wd est u64* : /8 pour offset OCTETS (fix 11/12)
    u32 w0=__hip_atomic_load(tg+0, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
    u32 w1=__hip_atomic_load(tg+1, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
    u32 w2=__hip_atomic_load(tg+2, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
    u32 w3=__hip_atomic_load(tg+3, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
    u64 vt=(w0!=e0||w1!=e1||w2!=e2||w3!=e3)?1ull:0ull;
    const u32* pd=(const u32*)(wd + PAYD_D/4);
    u64 bad=0;
    for (int i=0;i<32;i++){ u64 kk=(u64)i*256ull;                 // 32 mots echantillonnes
      u32 want=(u32)((t<<16)^kk);
      if (__hip_atomic_load(pd+kk, __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)!=want) bad++; }
    tvv[tvu-1]=tvu; vio[tvu-1]=vt; badv[tvu-1]=bad;
    tgv[4ull*(tvu-1)+0]=w0; tgv[4ull*(tvu-1)+1]=w1;          // diagnostic : TAGLINE vu (retard vs porte)
    tgv[4ull*(tvu-1)+2]=w2; tgv[4ull*(tvu-1)+3]=w3;
    __hip_atomic_store((u64*)(wa+ACKW/8), tvu, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
    if (tvu>=N) break;
  }
  st[2]=3u;
}

// verif SRC pose par le NV (mode 2)
__global__ void chk_k(u64* wa, u64* okf){
  const volatile u64* s=(const volatile u64*)(wa+SRCF/8);
  u64 bad=0;
  for (int i=0;i<16;i++){ u64 want = (i&1)? (0x71A500000000ull^(u64)(i>>1)) : (0x3C150000ull|(u64)(i>>1));
    if (s[i]!=want) bad++; }
  *okf = bad? 0xDEADull:1ull;
}

__global__ void dump_k(u64* wa, u64* outv){
  outv[0] = __hip_atomic_load((u64*)(wa+CNTOUT/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
  outv[1] = __hip_atomic_load((u64*)(wa+DONEW/8),  __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
  outv[2] = __hip_atomic_load((u64*)(wa+CNTIN/8),  __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
  outv[3] = __hip_atomic_load((u64*)(wa+ACKW/8),   __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
  outv[4] = __hip_atomic_load((u64*)(wa+TAGL/8),   __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
  outv[5] = __hip_atomic_load((u64*)(wa+RELAY/8),  __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM);
}

int main(int argc,char**argv){
  setvbuf(stdout,nullptr,_IONBF,0);
  if (argc<9){ fprintf(stderr,"usage: %s fdWin fdB N bdf mode seq depth TAG [PARTSZ] [DL_IT] [fdD]\n",argv[0]); return 1; }
  int fdWin=atoi(argv[1]), fdB=atoi(argv[2]);
  u64 N=strtoull(argv[3],0,0);
  const char* bdf=argv[4];
  int mode=atoi(argv[5]); int seq=atoi(argv[6]); u64 depth=strtoull(argv[7],0,0);
  u64 TAG=strtoull(argv[8],0,0);
  u64 PARTSZ = argc>9?strtoull(argv[9],0,0):32768;
  const u64 DL_IT = argc>10?strtoull(argv[10],0,0):300000000ull;
  const int fdD = argc>11?atoi(argv[11]):-1;      // MIXED : prime fd de W_D (payload)
  printf("PB_AMD mode=%d seq=%d depth=%llu N=%llu TAG=0x%llx PARTSZ=%llu DL_IT=%llu nontmp=%d\n",
         mode,seq,(unsigned long long)depth,(unsigned long long)N,(unsigned long long)TAG,(unsigned long long)PARTSZ,(unsigned long long)DL_IT,
#ifdef USE_NONTMP
         1
#else
         0
#endif
        );

  int n=0; CK(hipGetDeviceCount(&n)); int dev=-1;
  for(int i=0;i<n;i++){ char bus[96]=""; if(hipDeviceGetPCIBusId(bus,sizeof bus,i)==hipSuccess && busid_match(bus,bdf)){ dev=i; break; } }
  if(dev<0){ printf("AMD_KO pas de %s cote HIP (n=%d)\n",bdf,n); return 10; }
  CK(hipSetDevice(dev));

  char rp[256]; snprintf(rp,sizeof rp,"/dev/dri/by-path/pci-%s-render",bdf);
  char rps[256]; ssize_t rl=readlink(rp,rps,sizeof rps-1); int minor=-1;
  if(rl>0){ rps[rl]=0; const char*q=strstr(rps,"renderD"); if(q) minor=atoi(q+7); }
  __u32 gpu_id = minor>=0 ? find_gpu_id(minor) : 0;
  if(!gpu_id){ printf("AMD_KO gpu_id KFD (render=%s minor=%d)\n", rl>0?rps:"?", minor); return 4; }

  int kfd = open("/dev/kfd", O_RDWR|O_CLOEXEC);
  if(kfd<0){ printf("AMD_KO open /dev/kfd errno=%d\n",errno); return 4; }
  auto kfd_import=[&](int fd,u64 sz,const char*who)->u64*{
    void* va = mmap(nullptr,(size_t)sz,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
    if (va==MAP_FAILED){ printf("AMD_KO mmap reserve %s errno=%d\n",who,errno); return nullptr; }
    KfdImportDmabufArgs im = { (__u64)(unsigned long)va, 0, gpu_id, (__u32)fd };
    if (ioctl(kfd,KFD_IMPORT_DMABUF,&im)<0){ printf("AMD_KO KFD_IMPORT %s errno=%d\n",who,errno); return nullptr; }
    __u64 devs[1]={gpu_id};
    KfdMapMemArgs mp = { im.handle, (__u64)devs, 1, 0 };
    if (ioctl(kfd,KFD_MAP_MEM_TO_GPU,&mp)<0 || mp.n_success!=1){ printf("AMD_KO KFD_MAP %s errno=%d ns=%u\n",who,errno,mp.n_success); return nullptr; }
    printf("KFD_OK %s gpu_id=%u handle=0x%llx va=%p\n",who,gpu_id,(unsigned long long)im.handle,va);
    return (u64*)va;
  };
  u64* wa = kfd_import(fdWin, 0x80000, "W_A(512KiB)");
  u64* wb = nullptr;
  u64* wdp = nullptr;   // W_D payload (MIXED) — nom wdp : NE PAS 'wd', reserve pour le thread watchdog
  if (mode==2){ wb = kfd_import(fdB, 0x40000, "W_B(FB-NVIDIA)"); }
  if (mode==4){ wdp = kfd_import(fdD, 0x80000, "W_D(512KiB-payload)"); }
  if(!wa||(mode==2&&!wb)||(mode==4&&!wdp)){ printf("AMD_KO import\n"); return 3; }
  // Piege P2PDUAL 11/12 : fd d'import non fermes -> KFD MAP errno=22 sur runs
  // consecutifs. Le noyaux garde le buffer via le map, plus besoin du fd ici.
  // MIXED : fermer AUSSI fdD (2e prime) et fdB si inutilise.
  close(fdWin); if (mode==2) close(fdB);
  if (mode==4){ if (fdB>=0) close(fdB); close(fdD); }

  u64* iters=nullptr; CK(hipMalloc((void**)&iters,(N?N:1)*sizeof(u64)));
  u64* badp=nullptr;  CK(hipMalloc((void**)&badp,8)); CK(hipMemset(badp,0,8));
  u64* sit=nullptr;   CK(hipMalloc((void**)&sit,(N?N:1)*sizeof(u64)));
  u64* st=nullptr;    CK(hipMalloc((void**)&st,64)); CK(hipMemset(st,0,64)); // st[0]=relay st[1]=PS st[2]=PG st[3]=BAD
  u64* stopv=nullptr; CK(hipMalloc((void**)&stopv,8)); CK(hipMemset(stopv,0,8));
  u64* okf=nullptr;   CK(hipMalloc((void**)&okf,8));
  u64* dumpv=nullptr; CK(hipMalloc((void**)&dumpv,48));
  u64* tvv=nullptr;   CK(hipMalloc((void**)&tvv,(N?N:1)*sizeof(u64)));   // MIXED : t vus / viol / badp par tour
  u64* vio=nullptr;   CK(hipMalloc((void**)&vio,(N?N:1)*sizeof(u64)));
  u64* badv=nullptr;  CK(hipMalloc((void**)&badv,(N?N:1)*sizeof(u64)));
  u64* tgv=nullptr;   CK(hipMalloc((void**)&tgv,4ull*(N?N:1)*sizeof(u64)));  // MIXED diag : 4 mots TAGLINE vus
  CK(hipMemset(iters,0,(N?N:1)*sizeof(u64))); CK(hipMemset(sit,0,(N?N:1)*sizeof(u64)));
  CK(hipMemset(tvv,0,(N?N:1)*sizeof(u64))); CK(hipMemset(vio,0,(N?N:1)*sizeof(u64))); CK(hipMemset(badv,0,(N?N:1)*sizeof(u64)));
  CK(hipMemset(tgv,0,4ull*(N?N:1)*sizeof(u64)));

  auto ns_now=[&](){ struct timespec q; clock_gettime(CLOCK_MONOTONIC,&q);
                     return (u64)q.tv_sec*1000000000ull+u64(q.tv_nsec); };

  if (mode==2){
    chk_k<<<1,1>>>(wa, okf); CK(hipGetLastError()); CK(hipDeviceSynchronize());
    u64 okv=0; CK(hipMemcpy(&okv,okf,8,hipMemcpyDeviceToHost));
    printf("SRCF_CHK %llu\n",(unsigned long long)okv);
    if (okv!=1){ printf("AMD_KO SRCF non pose par le NV\n"); return 7; }
  }

  std::atomic<bool> wd_done{false};
  u64 rly_last=0;
  std::thread wd([&]{
    hipStream_t s2; hipStreamCreateWithFlags(&s2, hipStreamNonBlocking);
    u64 wall_cap = ns_now()+ (u64)(20000ull + N*300ull) * 1000000ull;   // 20 s + 300 ms/tour
    u64 hst[8]={0}; u64 one=1;
    while(!wd_done.load()){
      if (hipMemcpyAsync(hst,st,64,hipMemcpyDeviceToHost,s2)==hipSuccess &&
          hipStreamQuery(s2)==hipSuccess){
        if (hst[0]!=rly_last){ rly_last=hst[0];
          printf("WD RLY=0x%016llx round=%llu ph=%llu st=%llu\n",(unsigned long long)hst[0],
                 (unsigned long long)(hst[0]>>32),(unsigned long long)((hst[0]>>8)&0xFFull),(unsigned long long)(hst[0]&0xFFull)); }
        if (hst[1]==2||hst[2]==2){ printf("WD STATUT ps=%llu pg=%llu TIMEOUT\n",(unsigned long long)hst[1],(unsigned long long)hst[2]); fflush(stdout); hipMemcpyAsync(stopv,&one,8,hipMemcpyHostToDevice,s2); break; }
        if (hst[1]==7||hst[2]==7){ printf("WD STATUT STOP\n"); fflush(stdout); break; }
      }
      if (ns_now()>wall_cap){ printf("WD WALL STOP\n"); fflush(stdout); hipMemcpyAsync(stopv,&one,8,hipMemcpyHostToDevice,s2); hipStreamSynchronize(s2); break; }
      usleep(500000);
    }
    hipStreamDestroy(s2); });

  int rc=0;
  if (mode==2){
    stage_k<<<1,256>>>(wb,wa,N,depth,u64(1),TAG,DL_IT,sit,st,stopv);
    guard_k<<<1,1>>>(wb,wa,N,u64(seq?1:0),PARTSZ,DL_IT,iters,badp,st,stopv);
    CK(hipGetLastError());
    printf("READY\n");
    CK(hipDeviceSynchronize());
    u64* hs=(u64*)calloc(N,sizeof(u64)); CK(hipMemcpy(hs,iters,N*sizeof(u64),hipMemcpyDeviceToHost));
    for (u64 t=1;t<=N;t++) printf("G %llu %llu\n",(unsigned long long)t,(unsigned long long)hs[t-1]);
    u64 bad=0; CK(hipMemcpy(&bad,badp,8,hipMemcpyDeviceToHost));
    printf("BADP %llu\n",(unsigned long long)bad);
    dump_k<<<1,1>>>(wa,dumpv); CK(hipGetLastError()); CK(hipDeviceSynchronize());
    u64 hv[6]; CK(hipMemcpy(hv,dumpv,48,hipMemcpyDeviceToHost));
    printf("DUMP cntout=%llu done=%llu cntin=%llu ack=%llu gate=%llu relay=0x%llx\n",
      (unsigned long long)hv[0],(unsigned long long)hv[1],(unsigned long long)hv[2],(unsigned long long)hv[3],
      (unsigned long long)hv[4],(unsigned long long)hv[5]);
    free(hs);
  } else if (mode==4){
    mix_k<<<1,1>>>(wa,wdp,N,DL_IT,tvv,vio,badv,tgv,st,stopv);
    rel_k<<<1,1>>>(wa,N,st,stopv);          // relay NV copie en vidmem (forensique D1B)
    CK(hipGetLastError());
    printf("READY\n");
    CK(hipDeviceSynchronize());
    u64 *ht=(u64*)calloc(N,sizeof(u64)),*hv=(u64*)calloc(N,sizeof(u64)),*hb=(u64*)calloc(N,sizeof(u64));
    u64 *h4=(u64*)calloc(4*N,sizeof(u64));
    CK(hipMemcpy(ht,tvv,N*sizeof(u64),hipMemcpyDeviceToHost));
    CK(hipMemcpy(hv,vio,N*sizeof(u64),hipMemcpyDeviceToHost));
    CK(hipMemcpy(hb,badv,N*sizeof(u64),hipMemcpyDeviceToHost));
    CK(hipMemcpy(h4,tgv,4*N*sizeof(u64),hipMemcpyDeviceToHost));
    u64 vsum=0,nseen=0,bsum=0;
    for (u64 t=1;t<=N;t++) if (ht[t-1]){
      printf("MIX t=%llu viol=%llu badp=%llu tg0=0x%08x tg1=0x%08x tg2=0x%08x tg3=0x%08x\n",(unsigned long long)ht[t-1],
             (unsigned long long)hv[t-1],(unsigned long long)hb[t-1],
             (unsigned)h4[4*(t-1)+0],(unsigned)h4[4*(t-1)+1],(unsigned)h4[4*(t-1)+2],(unsigned)h4[4*(t-1)+3]);
      vsum+=hv[t-1]; bsum+=hb[t-1]; nseen++; }
    printf("MIX_SUM viol=%llu n=%llu badp=%llu\n",(unsigned long long)vsum,
           (unsigned long long)nseen,(unsigned long long)bsum);
    free(ht); free(hv); free(hb); free(h4);
    dump_k<<<1,1>>>(wa,dumpv); CK(hipGetLastError()); CK(hipDeviceSynchronize());
    u64 hv6[6]; CK(hipMemcpy(hv6,dumpv,48,hipMemcpyDeviceToHost));
    printf("DUMP cntout=%llu done=%llu cntin=%llu ack=%llu gate=%llu relay=0x%llx\n",
      (unsigned long long)hv6[0],(unsigned long long)hv6[1],(unsigned long long)hv6[2],(unsigned long long)hv6[3],
      (unsigned long long)hv6[4],(unsigned long long)hv6[5]);
  } else {
    echo_k<<<1,1>>>(wa,N,DL_IT,iters,st,stopv);
    rel_k<<<1,1>>>(wa,N,st,stopv);
    CK(hipGetLastError());
    printf("READY\n");
    CK(hipDeviceSynchronize());
    u64* hs=(u64*)calloc(N,sizeof(u64)); CK(hipMemcpy(hs,iters,N*sizeof(u64),hipMemcpyDeviceToHost));
    for (u64 t=1;t<=N;t++) printf("G %llu %llu\n",(unsigned long long)t,(unsigned long long)hs[t-1]);
    free(hs);
    dump_k<<<1,1>>>(wa,dumpv); CK(hipGetLastError()); CK(hipDeviceSynchronize());
    u64 hv[6]; CK(hipMemcpy(hv,dumpv,48,hipMemcpyDeviceToHost));
    printf("DUMP cntout=%llu done=%llu cntin=%llu ack=%llu gate=%llu relay=0x%llx\n",
      (unsigned long long)hv[0],(unsigned long long)hv[1],(unsigned long long)hv[2],(unsigned long long)hv[3],
      (unsigned long long)hv[4],(unsigned long long)hv[5]);
  }
  wd_done=true; wd.join();
  u64 hst[8]={0}; CK(hipMemcpy(hst,st,64,hipMemcpyDeviceToHost));
  printf("AMD_FINI pg=%llu ps=%llu badh=%llu relay=0x%llx\n",(unsigned long long)hst[2],(unsigned long long)hst[1],(unsigned long long)hst[3],(unsigned long long)hst[0]);
  if (mode==4 && hst[4]) printf("MIX_SKIP %llu\n",(unsigned long long)hst[4]);   // sauts hors metrique
  if (mode==2 && (hst[1]==2||hst[2]==2)) rc=6;
  if ((mode==3||mode==4) && hst[2]!=3) rc=6;
  return rc;
}
