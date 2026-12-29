// pingpong_amd_z.cpp — HIP/KFD push-push partner for DirectP2P.
// Usage: pingpong_amd_z fdA sizeA fdB N deadline_cycles [bdf] [pollmode] [warm_cycles]
//   pollmode 0 = acquire; 1 = non-temporal; 2 = volatile.
// Linux KFD UAPI declarations are derived from torvalds/linux v6.1.
// Copyright 2014 Advanced Micro Devices, Inc.; the MIT notice is preserved in
// THIRD_PARTY_NOTICES.md.
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <cstdint>
#include <vector>
#include <algorithm>
#include <linux/types.h>
#include <linux/ioctl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <atomic>
#include <thread>
#include <x86intrin.h>
#include <time.h>

#define KMUL 0x9E3779B9u
__host__ __device__ static inline unsigned f_nv(unsigned j){ return 0x5EED0000u ^ (j*KMUL); }
__host__ __device__ static inline unsigned g_amd(unsigned j){ return 0xD00D0000u ^ (j*KMUL); }

struct kfd_import_dmabuf_args { __u64 va_addr; __u64 handle; __u32 gpu_id; __u32 dmabuf_fd; };
#define KFD_IMPORT_DMABUF _IOWR('k', 0x1d, struct kfd_import_dmabuf_args)
struct kfd_map_mem_args { __u64 handle; __u64 device_ids_array_ptr; __u32 n_devices; __u32 n_success; };
#define KFD_MAP_MEM_TO_GPU _IOWR('k', 0x18, struct kfd_map_mem_args)

static __u32 find_gpu_id(int render_minor){
    for (int n = 0; n < 16; n++) {
        char pp[300]; FILE *f;
        snprintf(pp, sizeof pp, "/sys/class/kfd/kfd/topology/nodes/%d/properties", n);
        f = fopen(pp, "r"); if (!f) continue;
        char line[256]; int have = 0, rm = -1;
        while (fgets(line, sizeof line, f)) if (sscanf(line, "drm_render_minor %d", &rm) == 1 && rm == render_minor) have = 1;
        fclose(f); if (!have) continue;
        char gp[300]; snprintf(gp, sizeof gp, "/sys/class/kfd/kfd/topology/nodes/%d/gpu_id", n);
        f = fopen(gp, "r"); if (!f) continue;
        unsigned v = 0; if (fscanf(f, "%u", &v) != 1) v = 0; fclose(f);
        if (v) return v;
    }
    return 0;
}

__device__ __forceinline__ unsigned long long ld_ll(unsigned long long* p, int m){
    if (m == 1) return __builtin_nontemporal_load(p);
    if (m == 2) return *(volatile unsigned long long*)p;
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}

__global__ void ppz(unsigned long long* wa, unsigned long long* base_wb, unsigned int N,
                    unsigned long long deadline, int pollmode, unsigned long long warm,
                    unsigned long long* ts, unsigned long long* calib,
                    volatile unsigned long long* tscp, unsigned int* st,
                    volatile unsigned long long* hwb)
{
    if (threadIdx.x || blockIdx.x) return;
    unsigned long long* wb = base_wb;   // re-localisee par tour (ligne 0..63)
    for (int q = 0; q < 64; q++) __atomic_store_n(&base_wb[q*8], 0ull, __ATOMIC_RELEASE);  // zero 64 lignes W_B
    unsigned long long t0 = clock64();
    if (warm) while ((clock64() - t0) < warm) ;
    calib[0] = t0; calib[1] = *tscp;
    unsigned int tout = 0, err = 0, seq_last = 0;
    for (unsigned j = 1; j <= N; j++) {
        unsigned long long got, it = 0, w = clock64();
        while (1) {
            got = ld_ll(wa, pollmode); it++;
            if (got >> 32 >= j) break;
            if ((clock64() - t0) > deadline) { tout = j; break; }
        }
        if (tout) break;
        unsigned seq = (unsigned)(got >> 32);
        unsigned pay = (unsigned)(got & 0xFFFFFFFFu);
        if (pay != f_nv(seq)) { err = seq; break; }
        ts[2*(j-1)] = clock64();               // TSEQ
        seq_last = seq;
        unsigned long long aw = ((unsigned long long)seq << 32) | g_amd(seq);
        for (int q = 0; q < 64; q++) wb[(size_t)q * 8] = aw;   // broadcast 64 lignes: toute
                                       // ligne vue par le FE NV est fraiche au tour courant (le
                                       // WAIT j se satisfait d'une ligne ecrite au tour j-1)
        if (hwb) *hwb = aw;                   // Diagnostic: chemin GPU->page hote mappee (UC, comme pushbuffer NV)
        else {
            __atomic_store_n(wb, aw, __ATOMIC_RELEASE);   // global_wb SCOPE_SYS + store SCOPE_SYS
            __threadfence_system();   // sans fence SYS, l'ack reste dans le L2 AMD (visible CPU,
                                      // A system fence is required so the acknowledgement is visible to the NVIDIA front-end.
        }
        ts[2*(j-1)+1] = clock64();            // TACK
    }
    calib[2] = clock64(); calib[3] = *tscp;
    st[0] = seq_last; st[1] = err; st[2] = tout; st[3] = 1;
}

static int busid_match(const char*bus,const char*want){
    char a[96],b[96]; int k=0;
    for(const char*c=bus;*c&&k<95;c++) a[k++]=(char)tolower((unsigned char)*c); a[k]=0;
    k=0; for(const char*c=want;*c&&k<95;c++) b[k++]=(char)tolower(*c); b[k]=0;
    return strstr(a,b)?1:0;
}
#define CK(x) do { hipError_t e=(x); if(e!=hipSuccess){ printf("HIP KO %s -> %s\n", #x, hipGetErrorString(e)); fflush(stdout); exit(2);} } while(0)

static double tsc_hz_calib() {
    struct timespec a,b; unsigned long long ta,tb;
    clock_gettime(CLOCK_MONOTONIC,&a); ta=__rdtsc(); double na=a.tv_sec*1e9+a.tv_nsec;
    do { clock_gettime(CLOCK_MONOTONIC,&b); } while ((b.tv_sec*1e9+b.tv_nsec)-na < 3e8);
    tb=__rdtsc();
    return (double)(tb-ta)/((b.tv_sec*1e9+b.tv_nsec)-na);
}

int main(int argc, char**argv){
    if (argc < 6) { fprintf(stderr,"usage: %s fdA sizeA fdB N deadline [bdf] [pollmode] [warm]\n",argv[0]); return 1; }
    int fdA = atoi(argv[1]); unsigned long long sizeA = strtoull(argv[2],0,0);
    int fdB = atoi(argv[3]); unsigned int N = (unsigned)strtoul(argv[4],0,0);
    unsigned long long deadline = strtoull(argv[5],0,0);
    const char* bdf = (argc>6)? argv[6] : getenv("DP2P_AMD_BDF");
    if (!bdf) { printf("DP2P_AMD_BDF or bdf argument required\n"); return 10; }
    int pollmode = (argc>7)? atoi(argv[7]) : 0;
    unsigned long long warm = (argc>8)? strtoull(argv[8],0,0) : 0;

    double tschz = tsc_hz_calib();
    int n=0; CK(hipGetDeviceCount(&n)); int dev=-1;
    for(int i=0;i<n;i++){ char bus[96]=""; if(hipDeviceGetPCIBusId(bus,sizeof bus,i)==hipSuccess && busid_match(bus,bdf)){ dev=i; break; } }
    if(dev<0){ printf("pas de %s cote HIP (n=%d)\n", bdf, n); return 10; }
    CK(hipSetDevice(dev));
    printf("AMD_DEV=%d tschz=%.4f\n", dev, tschz); fflush(stdout);

    // W_A : GEM amd local (vue HIP = VRAM/GTT local de la carte)
    hipExternalMemoryHandleDesc hd; memset(&hd,0,sizeof hd);
    hd.type = hipExternalMemoryHandleTypeOpaqueFd; hd.handle.fd = fdA; hd.size = sizeA;
    hipExternalMemory_t extA;
    CK(hipImportExternalMemory(&extA,&hd));
    hipExternalMemoryBufferDesc bd; memset(&bd,0,sizeof bd); bd.offset=0; bd.size=sizeA;
    unsigned long long* wa=0;
    CK(hipExternalMemoryGetMappedBuffer((void**)&wa,extA,&bd));

    // Map the second buffer through KFD when it is distinct from the first buffer.
    // If both descriptors identify the same allocation, map that allocation instead.
    int same_buf = 0;
    { struct stat sa, sb;
      if (fstat(fdA, &sa) == 0 && fstat(fdB, &sb) == 0 && sa.st_dev == sb.st_dev && sa.st_ino == sb.st_ino) same_buf = 1; }
    size_t mapB = same_buf ? sizeA : (size_t)0x10000;
    const char* render_env = getenv("DP2P_AMD_RENDER_MINOR");
    int render_minor = render_env ? atoi(render_env) : -1;
    if (render_minor < 0) { printf("DP2P_AMD_RENDER_MINOR required\n"); return 4; }
    __u32 gpu_id = find_gpu_id(render_minor);
    if (!gpu_id) { printf("KFD gpu_id introuvable (render minor)\n"); return 4; }
    int kfd = open("/dev/kfd", O_RDWR | O_CLOEXEC);
    if (kfd < 0) { printf("open /dev/kfd errno=%d\n", errno); return 4; }
    void* va = mmap(NULL, mapB, PROT_NONE, MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE, -1, 0);
    if (va == MAP_FAILED) { printf("mmap reserve KO errno=%d\n", errno); return 4; }
    struct kfd_import_dmabuf_args im = { .va_addr = (__u64)(unsigned long)va, .gpu_id = gpu_id, .dmabuf_fd = (__u32)fdB };
    if (ioctl(kfd, KFD_IMPORT_DMABUF, &im) < 0) { printf("KFD IMPORT_DMABUF errno=%d (%s)\n", errno, strerror(errno)); return 3; }
    __u64 devs[1] = { gpu_id };
    struct kfd_map_mem_args mp = { .handle = im.handle, .device_ids_array_ptr = (__u64)devs, .n_devices = 1 };
    if (ioctl(kfd, KFD_MAP_MEM_TO_GPU, &mp) < 0 || mp.n_success != 1) { printf("KFD MAP errno=%d n_success=%u\n", errno, mp.n_success); return 3; }
    unsigned long long* wb = (unsigned long long*)((char*)va + (same_buf ? 0x10000 : 0));
    printf("W_B_KFD imported=1 same=%d\n", same_buf); fflush(stdout);

    // remise a zero: W_A ici, W_B par le kernel (pas de vue CPU du KFD import)
    CK(hipMemset(wa, 0, sizeA));
    CK(hipDeviceSynchronize());

    unsigned long long* ts=0; CK(hipMalloc((void**)&ts, (size_t)2*N*8)); CK(hipMemset(ts,0,(size_t)2*N*8));
    unsigned long long* calib=0; CK(hipMalloc((void**)&calib, 32)); CK(hipMemset(calib,0,32));
    unsigned int* st=0; CK(hipMalloc((void**)&st, 16)); CK(hipMemset(st,0,16));

    volatile unsigned long long* tscp_h;
    CK(hipHostMalloc((void**)&tscp_h,64,hipHostMallocMapped));
    *tscp_h = __rdtsc();
    std::atomic<bool> stop{false};
    std::thread upd([&]{ while(!stop.load()){ *tscp_h=__rdtsc(); _mm_pause(); } });

    unsigned long long* hwb_h = 0;
    if (argc > 9 && !strcmp(argv[9], "1")) { CK(hipHostMalloc((void**)&hwb_h, 64, hipHostMallocMapped)); *hwb_h = 0; }
    struct timespec ws, we; clock_gettime(CLOCK_MONOTONIC, &ws);
    ppz<<<1,1>>>(wa, wb, N, deadline, pollmode, warm, ts, calib, tscp_h, st, hwb_h);
    CK(hipGetLastError());
    if (hwb_h) printf("HWB_VA=%llx\n", (unsigned long long)hwb_h);
    printf("READY\n"); fflush(stdout);
    CK(hipDeviceSynchronize());
    clock_gettime(CLOCK_MONOTONIC, &we);
    stop = true; upd.join();
    double wall_ns = (we.tv_sec-ws.tv_sec)*1e9 + (we.tv_nsec-ws.tv_nsec);

    unsigned int hst[4]={0}; CK(hipMemcpy(hst,st,16,hipMemcpyDeviceToHost));
    unsigned long long hcal[4]={0}; CK(hipMemcpy(hcal,calib,32,hipMemcpyDeviceToHost));
    unsigned long long* hts=(unsigned long long*)malloc((size_t)2*N*8);
    CK(hipMemcpy(hts,ts,(size_t)2*N*8,hipMemcpyDeviceToHost));
    unsigned long long* hwa=(unsigned long long*)malloc(sizeA);
    CK(hipMemcpy(hwa,wa,sizeA,hipMemcpyDeviceToHost));
    double slope = (double)(hcal[2]-hcal[0]) / ((double)(hcal[3]-hcal[1])/tschz);
    printf("AMD_SEQ=%u AMD_ERR=%u AMD_TOUT=%u AMD_ST=%u AMD_SLOPE_CYC_PER_NS=%.4f AMD_WA0=%llx\n",
           hst[0], hst[1], hst[2], hst[3], slope, hwa[0]);
    { // calibration robuste: cycles SM (kernel debut->fin) / wall ns hote (launch->sync)
      double ratio = (hcal[2]>hcal[0]) ? (double)(hcal[2]-hcal[0])/wall_ns : 0.0;
      std::vector<double> v; for(unsigned j=0;j<N;j++) v.push_back(((double)(hts[2*j+1]-hts[2*j]))/ratio);
      std::sort(v.begin(), v.end());
      if (!v.empty()) printf("PPINT p1=%.1f p50=%.1f p95=%.1f min=%.1f max=%.1f ratio=%.4f cycles/TSCns\n",
          v[(size_t)(v.size()*0.01)], v[v.size()/2], v[(size_t)(v.size()*0.95)], v.front(), v.back(), ratio);  // ratio = cycles/ns (SM GHz, wall hote)
    }
    printf("AMD_TSEQ="); for(unsigned j=0;j<N;j++) printf("%llu ", hts[2*j]);
    printf("\nAMD_TACK="); for(unsigned j=0;j<N;j++) printf("%llu ", hts[2*j+1]);
    printf("\n"); fflush(stdout);
    free(hwa); free(hts); hipFree(ts); hipFree(calib); hipFree(st);
    hipDestroyExternalMemory(extA);
    return 0;
}
