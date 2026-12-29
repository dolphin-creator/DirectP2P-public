// r22e_amd — AMD partner for the resident R22e J1-DIRECT bench.
// R22e: the window is a VRAM GEM (domains=0x4, NO_CPU) created by the NVIDIA Python runner
// (escape220 on the NVIDIA side); the prime fd is passed as argv[1]. Local KFD import
// (pingpong_amd, x51v) -> the FL flag is polled in our card's VRAM
// (hot path 100% VRAM<->VRAM, zero hosted RAM, zero CE).
// Role: receiver of the NVIDIA SM push: writes W1=TAG (armed), polls win+FL>=t,
//   compteur epingle VIS -> stamps hote A1 ; SEQ : ecrit acquit win+D3A=t.
//   Calibration : aux frontieres de burst, relit win+CALW (gt emetteur, ecrit
//   st.wt par le noyau NV) et le pousse dans pin[CALN]/pin[CALK] -> le log hote
//   emet CAL <b> <gt> <hns> ; biais de detection epinglee identique a A1
//   (annulation dans T, mecanisme exact de r22d v2).
// Sorties : READY ; A1 <t> <hns> ; CAL <b> <gt> <hns> ; AMD_FINI st=<n>.
// Usage : r22e_amd <fdWin> <taille> <N> <bdf> <BURST> <SEQ> <TAG>
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <cstdint>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#include <linux/types.h>
#include <linux/ioctl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <cctype>
#include <thread>

#define CK(x) do { hipError_t e__=(x); if(e__!=hipSuccess){printf("AMD_KO %s @%d: %s\n",#x,__LINE__,hipGetErrorString(e__));fflush(stdout);exit(2);} } while(0)

struct KfdImportDmabufArgs { __u64 va_addr, handle; __u32 gpu_id, dmabuf_fd; };
#define KFD_IMPORT_DMABUF _IOWR('k', 0x1d, struct KfdImportDmabufArgs)
struct KfdMapMemArgs { __u64 handle, device_ids_array_ptr; __u32 n_devices, n_success; };
#define KFD_MAP_MEM_TO_GPU _IOWR('k', 0x18, struct KfdMapMemArgs)

typedef unsigned long long u64;
// layout fenetre (identique r22d + CALW) :
constexpr u64 P1=0x10000, FL=0x15000, D3A=0x16000, W1=0x17000, TAGLOC=0x17010, CALW=0x17008;
// layout pinned (comme r22d v2) :
constexpr u64 C_VIS=0x0000, STA=0x18080, CALN=0x18100, CALK=0x18108, GO=0x19000;
constexpr u64 PINZ=0x40000;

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

// J1-DIRECT : recepteur. wa = fenetre VRAM locale via GPUVM (import KFD).
// v3 (10/12) : (a) polls/écrits fenêtre avec garanties de cohérence SYSTEM
//     (le poll volatile ordinaire relisait le cache L1 périmé : drapeaux invisibles
//     jusqu'à l'éviction, 24-60 ms mesurés seance 10:41) ; (b) arme le TAG seulement
//     quand l'hôte est entré dans sa boucle de guet (pin GO) — sinon les stamps A1
//     sont périmés par l'émarrage du processus (34 ms de retard seance 10:41).
__global__ void j1_recv(unsigned long long* wa, unsigned N, unsigned SEQ, unsigned BURST,
                        volatile unsigned long long* pin, u64 DLC, u64 TAG){
  u64 t0=clock64();
  if (threadIdx.x==0){
    for(;;){ if (__hip_atomic_load((u64*)(pin+GO/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM)==1ull) break;
      if (clock64()-t0 > DLC){ pin[STA/8]=9u; return; } }
    __hip_atomic_store((u64*)(wa + W1/8), TAG, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM); // arme (vu par le poll NV)
  }
  for (unsigned t=1;t<=N;t++){
    if (threadIdx.x==0){
      u64 s;
      for(;;){ s = __hip_atomic_load((u64*)(wa + FL/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM); // poll LOCAL VRAM coherent
        if (s >= (u64)t) break;
        if (clock64() - t0 > DLC){ pin[STA/8]=2u; return; } }
      pin[C_VIS/8]=t;
      if (SEQ) __hip_atomic_store((u64*)(wa + D3A/8), (u64)t, __ATOMIC_RELEASE, __HIP_MEMORY_SCOPE_SYSTEM);
      if (t%BURST==0){
        u64 cv = __hip_atomic_load((u64*)(wa + CALW/8), __ATOMIC_ACQUIRE, __HIP_MEMORY_SCOPE_SYSTEM); // gt emetteur (ecrit st.wt par NV)
        pin[CALN/8]=cv; pin[CALK/8]=t/BURST;
      }
    }
  }
  if (threadIdx.x==0) pin[STA/8]=3u;
}

int main(int argc, char** argv){
  setvbuf(stdout,nullptr,_IONBF,0);
  if (argc < 8){ fprintf(stderr,"usage: %s fdWin size N bdf BURST SEQ TAG\n",argv[0]); return 1; }
  int fdWin = atoi(argv[1]);
  unsigned long long sizeWin = strtoull(argv[2],0,0);
  unsigned N = (unsigned)strtoul(argv[3],0,0);
  const char* bdf = argv[4];
  unsigned BURST = (unsigned)atoi(argv[5]);
  unsigned SEQ = (unsigned)atoi(argv[6]);
  u64 TAG = strtoull(argv[7],0,0);
  printf("R22E_AMD seq=%u N=%u BURST=%u TAG=0x%llx win=%llu\n",SEQ,N,BURST,(unsigned long long)TAG,sizeWin);
  const u64 DLC = 80000000000ull; // deadline cycles (garde-fou ~40-70 s)

  int n=0; CK(hipGetDeviceCount(&n)); int dev=-1;
  for(int i=0;i<n;i++){ char bus[96]=""; if(hipDeviceGetPCIBusId(bus,sizeof bus,i)==hipSuccess && busid_match(bus,bdf)){ dev=i; break; } }
  if(dev<0){ printf("AMD_KO pas de %s cote HIP (n=%d)\n",bdf,n); return 10; }
  CK(hipSetDevice(dev));

  // render minor of the caller-supplied AMD card for the KFD gpu_id
  char rp[256]; snprintf(rp,sizeof rp,"/dev/dri/by-path/pci-%s-render",bdf);
  char rps[256]; ssize_t rl=readlink(rp,rps,sizeof rps-1); int minor=-1;
  if(rl>0){ rps[rl]=0; const char*q=strstr(rps,"renderD"); if(q) minor=atoi(q+7); }
  __u32 gpu_id = minor>=0 ? find_gpu_id(minor) : 0;
  if(!gpu_id){ printf("AMD_KO gpu_id KFD (render=%s minor=%d)\n", rl>0?rps:"?", minor); return 4; }

  int kfd = open("/dev/kfd", O_RDWR|O_CLOEXEC);
  if(kfd<0){ printf("AMD_KO open /dev/kfd errno=%d\n",errno); return 4; }
  void* va = mmap(nullptr, (size_t)sizeWin, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE, -1, 0);
  if (va==MAP_FAILED){ printf("AMD_KO mmap reserve errno=%d\n",errno); return 4; }
  KfdImportDmabufArgs im = { (__u64)(unsigned long)va, 0, gpu_id, (__u32)fdWin };
  if (ioctl(kfd, KFD_IMPORT_DMABUF, &im) < 0){ printf("AMD_KO KFD_IMPORT errno=%d\n",errno); return 3; }
  __u64 devs[1]={gpu_id};
  KfdMapMemArgs mp = { im.handle, (__u64)devs, 1, 0 };
  if (ioctl(kfd, KFD_MAP_MEM_TO_GPU, &mp)<0 || mp.n_success!=1){ printf("AMD_KO KFD_MAP errno=%d ns=%u\n",errno,mp.n_success); return 3; }
  unsigned long long* wa=(unsigned long long*)va;
  printf("KFD_OK local gpu_id=%u handle=0x%llx va=%p (AMD VRAM window in GPUVM)\n",gpu_id,(unsigned long long)im.handle,va);

  unsigned long long* pin=nullptr;
  CK(hipHostMalloc((void**)&pin,PINZ,hipHostMallocMapped));
  memset((void*)pin,0,PINZ);

  j1_recv<<<1,256>>>(wa, N, SEQ, BURST, pin, DLC, TAG);
  CK(hipGetLastError());
  *(volatile unsigned long long*)(pin+GO/8) = 1ull;   // GO : le noyau n'arme le TAG qu'à partir d'ici
  printf("READY\n"); fflush(stdout);

  auto ns_now=[&](){ struct timespec q; clock_gettime(CLOCK_MONOTONIC,&q);
                     return (unsigned long long)q.tv_sec*1000000000ull+q.tv_nsec; };
  // thread calibration : detection epinglee des paires (gt,hote) comme r22d v2
  std::thread cal([&]{ u64 lastb=0;
    while(true){ u64 b=*(volatile u64*)(pin+CALK/8);
      if(b>lastb){ lastb=b; u64 gt=*(volatile u64*)(pin+CALN/8); uint64_t h=ns_now();
        printf("CAL %llu %llu %llu\n",(unsigned long long)lastb,(unsigned long long)gt,(unsigned long long)h);
        if(lastb*BURST>=N) return; }
      if(*(volatile u64*)(pin+STA/8)==2u) return; } });

  // v3 : stamps hotes stockes dans un tableau (AUCUNE impression dans la boucle —
  // l'impression etait la source des derives ; le retard d'entree de processus est
  // neutralise par le GO qui retarde l'arme du TAG cote noyau).
  unsigned long long* HS = (unsigned long long*)calloc(N+1,sizeof(u64));
  for (unsigned t=1;t<=N;t++){
    u64 dl=ns_now()+120000000000ull;
    for(;;){ u64 v=*(volatile u64*)(pin+C_VIS/8);
      if (v>=t){ HS[t]=ns_now(); break; }
      u64 st=*(volatile u64*)(pin+STA/8);
      if(st==2){printf("AMD_TOUT recv j=%u\n",t);goto fin;}
      if (ns_now()>dl){printf("AMD_TOUT_HOTE j=%u\n",t);goto fin;} }
  }
fin:
  for (unsigned t=1;t<=N;t++) if (HS[t]) printf("A1 %u %llu\n",t,HS[t]);
  free(HS);
  cal.join();
  CK(hipDeviceSynchronize());
  printf("AMD_FINI st=%llu\n",(unsigned long long)*(volatile u64*)(pin+STA/8));
  return 0;
}
