// X46-style characterization of an NVIDIA-to-AMD P2P channel
// (chaine X44 : rm_direct export + KFD IMPORT_DMABUF/MAP + kernel pull, sans
// libcuda; no kernel-module changes). Modes :
//   timing [LEN] [--forcepcie] : decompose le temps fixe (~23 ms X44).
//   lat                        : chase 8B dependante + independent pipelined,
//                                5000 iters, mediane/p99, sur P2P/VRAM locale/host pinné.
//   bw [maxsize]               : read+write vectorises par taille 64K..128M, best-of-3.
// Userspace pur. Cleanup explicite KFD unmap + RM free + close a chaque sortie.
#define _GNU_SOURCE
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cinttypes>
#include <string>
#include <unistd.h>
#include <time.h>
#include <fcntl.h>
#include <errno.h>
#include <algorithm>
#include <vector>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/types.h>

#define CHK_H(x) do { hipError_t e_=(x); if(e_){printf("NO-GO hip %s=%d (%s)\n",#x,(int)e_,hipGetErrorString(e_));_exit(3);} } while(0)
static double now(){ struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return t.tv_sec+1e-9*t.tv_nsec; }
static int nv_device_index(){ const char* e=getenv("DP2P_NV_DEVICE_INDEX"); return e?atoi(e):0; }
static void STEP(const char* n,double t0,double t1){ printf("STEP %-24s %10.3f ms\n",n,(t1-t0)*1e3); fflush(stdout); }
static void wcfence(){ __builtin_ia32_mfence(); }

// ---------- NVIDIA RM (conforme rm_direct.c X44) ----------
#define NV_IOCTL_MAGIC      'F'
#define NV_IOCTL_BASE       200
#define ESC_REGISTER_FD      (NV_IOCTL_BASE + 1)
#define ESC_CHECK_VERSION   (NV_IOCTL_BASE + 10)
#define ESC_SYS_PARAMS      (NV_IOCTL_BASE + 14)
#define ESC_EXPORT_DMABUF   (NV_IOCTL_BASE + 17)
#define ESC_RM_FREE         0x29
#define ESC_RM_ALLOC        0x2B
#define CL_NV01_ROOT              0x0000
#define CL_NV01_DEVICE_0          0x0080
#define CL_NV20_SUBDEVICE_0       0x2080
#define CL_NV01_MEMORY_LOCAL_USER 0x0040
typedef struct { __u32 hRoot; __u32 hObjectParent; __u32 hObjectOld; } NVOS00;
typedef struct { __u32 hRoot; __u32 hObjectParent; __u32 hObjectNew; __u32 hClass; __u64 pAllocParms; __u32 paramsSize; __u32 status; } NVOS21;
typedef struct { __u32 hClient; __u32 processID; char processName[100]; __u64 pOsPidInfo; } NV0000_ALLOC;
typedef struct { __u32 deviceId; __u32 hClientShare; __u32 hTargetClient; __u32 hTargetDevice; __s32 flags; __u64 vaSpaceSize; __u64 vaStartInternal; __u64 vaLimitInternal; __s32 vaMode; } NV0080_ALLOC;
typedef struct { __u32 owner; __u32 type; __u32 flags; __u32 width; __u32 height; __s32 pitch; __u32 attr; __u32 attr2; __u32 format; __u32 comprCovg; __u32 zcullCovg; __u64 rangeLo; __u64 rangeHi; __u64 size; __u64 alignment; __u64 offset; __u64 limit; __u64 address; __u32 ctagOffset; __u32 hVASpace; __u32 internalflags; __u32 tag; __s32 numaNode; } NV_MEMALLOC;
#define NVOS32_TYPE_VIDEO 3
#define NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE 0x00000100
#define NVOS32_ATTR_PAGE_SIZE_BIG (0x2u << 23)
#define NV_DMABUF_EXPORT_MAX_HANDLES 128
typedef struct { int fd; __u32 hClient,totalObjects,numObjects,index; __u64 totalSize; __u8 mappingType,bAllowMmap,__pad0[2]; __u32 handles[NV_DMABUF_EXPORT_MAX_HANDLES]; __u64 offsets[NV_DMABUF_EXPORT_MAX_HANDLES]; __u64 sizes[NV_DMABUF_EXPORT_MAX_HANDLES]; __u32 status; } NV_EXPORT_DMA;
typedef struct { __u32 cmd; __u32 reply; char versionString[64]; } NV_XVERSION;
typedef struct { __u64 memblock_size; } NV_SYS_PARAMS;
typedef struct { int ctl_fd; } NV_REG_FD;

static int rm_alloc_(int ctl,__u32 hRoot,__u32 hParent,__u32 classId,void* p,__u32 psz,__u32* hOut){
    NVOS21 q={}; q.hRoot=hRoot; q.hObjectParent=hParent; q.hObjectNew=0; q.hClass=classId;
    q.pAllocParms=p?(__u64)(unsigned long)p:0; q.paramsSize=psz;
    if(ioctl(ctl,_IOWR(NV_IOCTL_MAGIC,ESC_RM_ALLOC,NVOS21),&q)<0){printf("alloc 0x%x errno=%d\n",classId,errno);return -1;}
    if(hOut)*hOut=q.hObjectNew; return q.status;
}
static int rm_free_(int ctl,__u32 hClient,__u32 hObj){
    NVOS00 f={hClient,hClient,hObj};
    if(ioctl(ctl,_IOWR(NV_IOCTL_MAGIC,ESC_RM_FREE,NVOS00),&f)<0) return -errno;
    return 0;
}

// ---------- KFD (uapi 7.0.0-44 : AUCUN flag de cache — constat X46-D) ----------
struct kfd_import_dmabuf_args { __u64 va_addr,handle; __u32 gpu_id,dmabuf_fd; };
#define KFD_IMPORT_DMABUF _IOWR('k',0x1d,struct kfd_import_dmabuf_args)
struct kfd_acquire_vm_args { __u32 drm_fd, gpu_id; };
#define KFD_ACQUIRE_VM _IOW('k',0x15,struct kfd_acquire_vm_args)
struct kfd_map_mem_args { __u64 handle,device_ids_array_ptr; __u32 n_devices,n_success; };
#define KFD_MAP_MEM_TO_GPU _IOWR('k',0x18,struct kfd_map_mem_args)
#define KFD_UNMAP_MEM_FROM_GPU _IOWR('k',0x19,struct kfd_map_mem_args)
static __u32 find_gpu_id(int render_minor){
    for(int n=0;n<16;n++){
        char pp[300]; snprintf(pp,sizeof pp,"/sys/class/kfd/kfd/topology/nodes/%d/properties",n);
        FILE* f=fopen(pp,"r"); if(!f)continue; char line[256]; int have=0,rm=-1;
        while(fgets(line,sizeof line,f)) if(sscanf(line,"drm_render_minor %d",&rm)==1&&rm==render_minor) have=1;
        fclose(f); if(!have)continue;
        char gp[300]; snprintf(gp,sizeof gp,"/sys/class/kfd/kfd/topology/nodes/%d/gpu_id",n);
        f=fopen(gp,"r"); if(!f)continue; unsigned v=0; if(fscanf(f,"%u",&v)!=1)v=0; fclose(f);
        if(v)return v;
    }
    return 0;
}

// ---------- kernels ----------
__global__ void read1_k(const volatile __u32* p,__u32* out){ out[0]=p[0]; }
__global__ void pull_byte(unsigned char* dst,const unsigned char* src,size_t n){
    size_t i=blockIdx.x*(size_t)blockDim.x+threadIdx.x, stride=(size_t)gridDim.x*blockDim.x;
    for(;i<n;i+=stride) dst[i]=src[i];
}
__host__ __device__ __forceinline__ uint4 pat(size_t i){ return uint4{(unsigned)i,(unsigned)(i>>1),(unsigned)(i>>2),(unsigned)(i>>3)}; }
__device__ __forceinline__ void pullv_body(const uint4* src,unsigned long long* out,size_t n16);
__global__ void pullv_ts_k(const uint4* src,unsigned long long* gout,size_t n16,unsigned long long* ts){
    pullv_body(src,gout,n16); // timing par evenements HIP cote hote (clock64 multi-SM non fiable)
}
__global__ void pullv_k(const uint4* src,unsigned long long* out,size_t n16){ pullv_body(src,out,n16); }
__device__ __forceinline__ void pullv_body(const uint4* src,unsigned long long* out,size_t n16){
    // lecture vectorisee 16B, grid-stride, 4 accumulateurs independants (MLP)
    size_t nthr=(size_t)gridDim.x*blockDim.x;
    size_t i0=blockIdx.x*(size_t)blockDim.x+threadIdx.x;
    unsigned long long a=0,b=0,c=0,d=0;
    size_t i=i0;
    for(;i+3*nthr<n16;i+=4*nthr){
        uint4 v0=src[i],v1=src[i+nthr],v2=src[i+2*nthr],v3=src[i+3*nthr];
        a^=((unsigned long long)v0.x<<32)|v0.y; a^=((unsigned long long)v0.z<<0)|v0.w;
        b^=((unsigned long long)v1.x<<32)|v1.y; b^=((unsigned long long)v1.z<<0)|v1.w;
        c^=((unsigned long long)v2.x<<32)|v2.y; c^=((unsigned long long)v2.z<<0)|v2.w;
        d^=((unsigned long long)v3.x<<32)|v3.y; d^=((unsigned long long)v3.z<<0)|v3.w;
    }
    for(;i<n16;i+=nthr){ uint4 v=src[i]; a^=((unsigned long long)v.x<<32)|v.y; }
    if(threadIdx.x<64) out[i0%64]=(a^b^c^d);
}
__global__ void fillv_k(uint4* dst,size_t n16,unsigned long long* ts){
    if(threadIdx.x==0) ts[blockIdx.x*2]=clock64();
    size_t nthr=(size_t)gridDim.x*blockDim.x;
    size_t i0=blockIdx.x*(size_t)blockDim.x+threadIdx.x;
    size_t i=i0;
    for(;i+3*nthr<n16;i+=4*nthr){
        dst[i]=pat(i); dst[i+nthr]=pat(i+nthr); dst[i+2*nthr]=pat(i+2*nthr); dst[i+3*nthr]=pat(i+3*nthr);
    }
    for(;i<n16;i+=nthr) dst[i]=pat(i);
    if(threadIdx.x==0) ts[blockIdx.x*2+1]=clock64();
}
__global__ void checksum_v_k(const uint4* src,unsigned long long* mism,size_t n16){
    size_t nthr=(size_t)gridDim.x*blockDim.x; size_t i0=blockIdx.x*(size_t)blockDim.x+threadIdx.x;
    unsigned long long bad=0;
    for(size_t i=i0;i<n16;i+=nthr){
        uint4 v=src[i]; uint4 e=pat(i);
        if(v.x!=e.x||v.y!=e.y||v.z!=e.z||v.w!=e.w) bad++;
    }
    if(bad) atomicAdd(mism,bad);
}
__global__ void chase_k(const volatile __u64* base,long iters,unsigned long long* laps,unsigned long long* out){
    if(threadIdx.x||blockIdx.x)return;
    unsigned long long idx=0;
    for(long i=0;i<iters;i++){
        unsigned long long v=base[idx];   // lecture DEPENDANTE (le next vient de la charge)
        volatile unsigned long long cl=clock64(); // anti-CSE: horloge relue a chaque hop
        laps[i]=cl;
        idx=v;
    }
    out[0]=idx;
}
__global__ void indread_k(const volatile __u64* src,long nwords,long iters,unsigned long long* sums,unsigned long long* t01){
    long tid=blockIdx.x*(long)blockDim.x+threadIdx.x;
    unsigned long long s=0;
    unsigned long long a=clock64();
    for(long i=0;i<iters;i++){
        long off=(tid+(long)i*7919)%nwords; // adresses independantes de la donnee lue
        s+=src[off];
    }
    t01[tid*2]=a; t01[tid*2+1]=clock64();
    sums[tid]=s;
}
__global__ void probe_k(const volatile unsigned char* base,unsigned long long* out,size_t off){
    unsigned v=base[off]; out[0]=v; out[1]=(v==0xA5)?1:0;
}
__global__ void empty_k(unsigned long long* ts){ ts[0]=clock64(); ts[1]=clock64(); }
__global__ void cal_k(unsigned long long nticks,unsigned long long* out){
    unsigned long long a=clock64();
    while(clock64()-a<nticks);
    out[0]=clock64()-a;
}

static double tick_ns=0;
static unsigned long long* ts_h=nullptr; // staging 2*1024 u64
static double kern_us(unsigned long long* ts_d){
    if(!ts_h) ts_h=(unsigned long long*)malloc(2*1024*sizeof(unsigned long long));
    CHK_H(hipMemcpy(ts_h,ts_d,2*1024*8,hipMemcpyDeviceToHost));
    // clock64() est par-SM avec offset inconnu -> melanger min/max entre SMs est FAUX.
    // Span valide = par bloc (meme SM): max_i(ts[i*2+1]-ts[i*2]) ~ duree effective du kernel.
    unsigned long long mx=0;
    for(int i=0;i<1024;i++){ unsigned long long sp=ts_h[i*2+1]-ts_h[i*2]; if(sp<mx+ (1ull<<62) && sp>mx)mx=sp; }
    return (double)mx*tick_ns*1e-3;
}
static long anon_kib(){ FILE* f=fopen("/proc/self/smaps_rollup","r"); long a=-1; char line[256];
    if(f){ while(fgets(line,sizeof line,f)) if(sscanf(line,"Anonymous: %ld kB",&a)==1) break; fclose(f);} return a; }
static double calibrate(){
    if(tick_ns>0)return tick_ns;
    unsigned long long* d=nullptr; CHK_H(hipMalloc(&d,64));
    double t0=now(); cal_k<<<1,1>>>(1000000ULL,d); CHK_H(hipDeviceSynchronize()); double dt=now()-t0;
    unsigned long long h=0; CHK_H(hipMemcpy(&h,d,8,hipMemcpyDeviceToHost)); hipFree(d);
    tick_ns=dt*1e9/(double)h;
    printf("CALIB clock64: %.3f ns/tick (%.2f ms pour %llu ticks)\n",tick_ns,dt*1e3,h);
    return tick_ns;
}

// ---------- fenetre P2P ----------
struct P2P {
    int ctl=-1,d0=-1,kfd=-1,dmaFd=-1,rdf_=-1;
    __u32 hClient=0,hDevice=0,hSub=0,hMem=0,gpu_id=0;
    __u64 handle=0; // handle KFD = (gpu_id<<32)|idr — DOIT etre 64 bits (bug X46 du jour: etait u32, MAP EINVAL)
    void* va=nullptr; void* barMap=nullptr; __u64 allocLen=0;

    int open_nv(int dev){
        ctl=open("/dev/nvidiactl",O_RDWR);
        std::string dp=std::string("/dev/nvidia")+std::to_string(dev);
        d0=open(dp.c_str(),O_RDWR);
        if(ctl<0||d0<0){printf("open nvidia errno=%d\n",errno);return 0;}
        NV_XVERSION v={}; v.cmd=0; strcpy(v.versionString,"615.71.09");
        ioctl(ctl,_IOWR(NV_IOCTL_MAGIC,ESC_CHECK_VERSION,NV_XVERSION),&v);
        NV_SYS_PARAMS sp={}; sp.memblock_size=0x10000000ULL; ioctl(ctl,_IOW(NV_IOCTL_MAGIC,ESC_SYS_PARAMS,NV_SYS_PARAMS),&sp);
        NV0000_ALLOC cp={}; cp.processID=getpid(); strcpy(cp.processName,"x46_bench");
        if(rm_alloc_(ctl,0,0,CL_NV01_ROOT,&cp,sizeof cp,&hClient)){printf("root fail\n");return 0;}
        NV_REG_FD rf={}; rf.ctl_fd=ctl; ioctl(d0,_IOW(NV_IOCTL_MAGIC,ESC_REGISTER_FD,NV_REG_FD),&rf);
        NV0080_ALLOC dp2={}; dp2.deviceId=dev;
        if(rm_alloc_(ctl,hClient,hClient,CL_NV01_DEVICE_0,&dp2,sizeof dp2,&hDevice)){printf("dev fail\n");return 0;}
        if(rm_alloc_(ctl,hClient,hDevice,CL_NV20_SUBDEVICE_0,NULL,0,&hSub)){printf("sub fail\n");return 0;}
        return 1;
    }
    void release_mem(){
        if(barMap){munmap(barMap,allocLen);barMap=nullptr;}
        if(dmaFd>=0){close(dmaFd);dmaFd=-1;}
        if(hMem&&ctl>=0){rm_free_(ctl,hClient,hMem);hMem=0;}
    }
    int alloc_export(__u64 size,int mappingType){
        release_mem();
        allocLen=size;
        NV_MEMALLOC mp={}; mp.owner=hClient; mp.type=NVOS32_TYPE_VIDEO;
        mp.flags=NVOS32_ALLOC_FLAGS_ALIGNMENT_FORCE; mp.attr=NVOS32_ATTR_PAGE_SIZE_BIG;
        mp.size=size; mp.alignment=0x10000;
        __u32 st=rm_alloc_(ctl,hClient,hDevice,CL_NV01_MEMORY_LOCAL_USER,&mp,sizeof mp,&hMem);
        if(st){printf("vidmem alloc st=0x%x size=%llu\n",st,(unsigned long long)size);return 0;}
        NV_EXPORT_DMA ex={}; ex.fd=-1; ex.hClient=hClient; ex.totalObjects=1; ex.numObjects=1;
        ex.totalSize=size; ex.mappingType=(__u8)mappingType; ex.bAllowMmap=1;
        ex.handles[0]=hMem; ex.sizes[0]=size;
        if(ioctl(d0,_IOWR(NV_IOCTL_MAGIC,ESC_EXPORT_DMABUF,NV_EXPORT_DMA),&ex)<0){printf("export errno=%d\n",errno);return 0;}
        if(ex.status){printf("export st=0x%x size=%llu offset=0x%llx\n",ex.status,(unsigned long long)size,(unsigned long long)mp.offset);return 0;}
        dmaFd=ex.fd;
        printf("  export ok dmaFd=%d fbOff=0x%llx\n",dmaFd,(unsigned long long)mp.offset);
        barMap=mmap(nullptr,size,PROT_READ|PROT_WRITE,MAP_SHARED,dmaFd,0);
        if(barMap==MAP_FAILED){printf("mmap dmabuf errno=%d\n",errno);barMap=nullptr;return 0;}
        return 1;
    }
    int kfd_import(int unmap_bar_first=1){
        if(unmap_bar_first&&barMap){printf("  (barMap munmap avant import: bisect X44-fidèle)\n");munmap(barMap,allocLen);barMap=nullptr;}
        const char* render_env=getenv("DP2P_AMD_RENDER_MINOR");
        int render_minor=render_env?atoi(render_env):-1;
        if(render_minor<0){printf("DP2P_AMD_RENDER_MINOR required\n");return 0;}
        gpu_id=find_gpu_id(render_minor); printf("  gpu_id=%u\n",gpu_id); if(!gpu_id){printf("gpu_id fail\n");return 0;}
        kfd=open("/dev/kfd",O_RDWR|O_CLOEXEC); if(kfd<0){printf("kfd open errno=%d\n",errno);return 0;}
        // ACQUIRE_VM explicite (comme rm_direct --kfdtest3) : associe le GPUVM du
        // processus au drm fd utilisateur -> handles import au format drm (0x3986...)
        char render_path[64]; snprintf(render_path,sizeof render_path,"/dev/dri/renderD%d",render_minor);
        { int rdf=open(render_path,O_RDWR);
          if(rdf<0){printf("open %s errno=%d\n",render_path,errno);return 0;}
          kfd_acquire_vm_args av={}; av.drm_fd=(__u32)rdf; av.gpu_id=gpu_id;
          long ar=ioctl(kfd,KFD_ACQUIRE_VM,&av);
          printf("  ACQUIRE_VM drm_fd=%d rc=%ld errno=%d%s\n",rdf,ar,ar<0?errno:0,ar<0&&errno==16?" (EBUSY: VM deja acquise par ROCr — OK)":"");
          if(ar==0){rdf_=rdf;} else if(rdf>=0){close(rdf);}
        }
        va=mmap(nullptr,allocLen,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_NORESERVE,-1,0);
        if(va==MAP_FAILED){printf("va errno=%d\n",errno);return 0;}
        kfd_import_dmabuf_args im={}; im.va_addr=(__u64)(unsigned long)va; im.gpu_id=gpu_id; im.dmabuf_fd=(__u32)dmaFd;
        double ti=now();
        if(ioctl(kfd,KFD_IMPORT_DMABUF,&im)<0){printf("IMPORT errno=%d\n",errno);return 0;}
        double tm=now(); STEP("  KFD IMPORT_DMABUF",ti,tm);
        { unsigned char* bb=(unsigned char*)&im; printf("  im bytes: "); for(int q=0;q<24;q++) printf("%02x",bb[q]); printf("  (sizeof im=%zu)\n",sizeof im); }
        handle=im.handle; printf("  import handle=0x%llx\n",(unsigned long long)handle);
        __u64 devs[1]={gpu_id};
        kfd_map_mem_args mp={}; mp.handle=handle; mp.device_ids_array_ptr=(__u64)devs; mp.n_devices=1;
        { unsigned char* bb=(unsigned char*)&mp; printf("  mp bytes: "); for(int q=0;q<(int)sizeof mp;q++) printf("%02x",bb[q]); printf("  (sizeof mp=%zu)\n",sizeof mp); }
        if(ioctl(kfd,KFD_MAP_MEM_TO_GPU,&mp)<0||mp.n_success!=1){printf("MAP errno=%d ns=%u\n",errno,mp.n_success);return 0;}
        double tmm=now(); STEP("  KFD MAP_MEMORY_TO_GPU",tm,tmm);
        return 1;
    }
    void cleanup(){
        if(kfd>=0&&handle){__u64 devs[1]={gpu_id};kfd_map_mem_args um={}; um.handle=handle; um.device_ids_array_ptr=(__u64)devs; um.n_devices=1;
            if(ioctl(kfd,KFD_UNMAP_MEM_FROM_GPU,&um)<0)printf("warn unmap errno=%d\n",errno);}
        if(va){munmap(va,allocLen);va=nullptr;}
        if(rdf_>=0){close(rdf_);rdf_=-1;}
        if(kfd>=0){close(kfd);kfd=-1;}
        release_mem();
        if(ctl>=0){
            NVOS00 f={hClient,hClient,hSub}; ioctl(ctl,_IOWR(NV_IOCTL_MAGIC,ESC_RM_FREE,NVOS00),&f);
            f={hClient,hClient,hDevice}; ioctl(ctl,_IOWR(NV_IOCTL_MAGIC,ESC_RM_FREE,NVOS00),&f);
            close(ctl);ctl=-1;}
        if(d0>=0){close(d0);d0=-1;}
    }
};

static int pick_amd(){
    const char* bdf=getenv("DP2P_AMD_BDF");
    if(!bdf||!*bdf){fprintf(stderr,"Set DP2P_AMD_BDF before running this bench\n");_exit(7);}
    int nd=0; CHK_H(hipGetDeviceCount(&nd));
    for(int i=0;i<nd;i++){
        char bus[96]={0};
        if(hipDeviceGetPCIBusId(bus,sizeof bus,i)==hipSuccess&&strstr(bus,bdf)){
            CHK_H(hipSetDevice(i));printf("CONSOMMATEUR: bus=%s dev=%d\n",bus,i);return i;
        }
    }
    printf("NO-GO AMD BDF %s\n",bdf);_exit(7);
}

// ================= MODE timing (A) =================
static int mode_timing(__u64 LEN,int forcepcie){
    printf("== MODE timing LEN=%llu forcepcie=%d ==\n",(unsigned long long)LEN,forcepcie);
    P2P P;
    double t0=now(); if(!P.open_nv(nv_device_index())){return 1;} double t1=now(); STEP("nv open+client alloc",t0,t1);
    t0=now(); if(!P.alloc_export(LEN,forcepcie==1?1:0)){return 1;} t1=now(); STEP("nv alloc+export+mmap",t0,t1);
    t0=now(); memset(P.barMap,0xA5,LEN); wcfence(); t1=now(); STEP("fill WC 0xA5",t0,t1);
    { __u8* b=(__u8*)P.barMap; int okh=1; for(int i=0;i<64;i++)if(b[i]!=0xA5)okh=0; if(!okh)printf("WARN fill head!\n"); }
    if(forcepcie==2){ // X44-fidele maximal: le lecteur n'avait plus de client RM ouvert (dup2 avait ferme nvidiactl)
        printf("  close(ctl)+close(d0) APRES export (dma-buf garde la memoire vivant)\\n");
        close(P.ctl); P.ctl=-1; close(P.d0); P.d0=-1;
    }
    if(forcepcie==3){ // KFD-first: import+map avant TOUTE init HIP (comme kfdtest3, puis ROCr doit reagir au GPUVM partage)
        t0=now(); if(!P.kfd_import()){return 1;} t1=now(); STEP("kfd import+map (total)",t0,t1);
        double tA=now(); pick_amd(); double tB=now(); STEP("hip init apres kfd",tA,tB);
    } else {
        double tA=now(); pick_amd(); double tB=now(); STEP("hip init avant kfd",tA,tB);
        t0=now(); if(!P.kfd_import()){return 1;} t1=now(); STEP("kfd import+map (total)",t0,t1);
    }
    __u32* gout=nullptr; CHK_H(hipMalloc(&gout,1024));
    unsigned char* gdst=nullptr; CHK_H(hipMalloc(&gdst,LEN));
    unsigned char* host=(unsigned char*)malloc(LEN);
    t0=now(); read1_k<<<1,1>>>((const volatile __u32*)gout,gout); CHK_H(hipDeviceSynchronize()); t1=now(); STEP("1er kernel local (module)",t0,t1);
    t0=now(); read1_k<<<1,1>>>((const volatile __u32*)gout,gout); CHK_H(hipDeviceSynchronize()); t1=now(); STEP("kernel local warm",t0,t1);
    t0=now(); read1_k<<<1,1>>>((const volatile __u32*)P.va,gout); CHK_H(hipDeviceSynchronize()); t1=now(); STEP("read4B COLD p2p",t0,t1);
    for(int w=0;w<5;w++){double w0=now();read1_k<<<1,1>>>((const volatile __u32*)P.va,gout);CHK_H(hipDeviceSynchronize());double w1=now();char nm2[64];snprintf(nm2,sizeof nm2,"read4B warm%d",w);STEP(nm2,w0,w1);}
    for(int pg=0;pg<16;pg++){double w0=now();read1_k<<<1,1>>>((const volatile __u32*)((char*)P.va+pg*4096),gout);CHK_H(hipDeviceSynchronize());double w1=now();char nm2[64];snprintf(nm2,sizeof nm2,"read4B page0x%x",pg);STEP(nm2,w0,w1);}
    t0=now(); pull_byte<<<(unsigned)((LEN>>10)+1),256>>>(gdst,(const unsigned char*)P.va,LEN); CHK_H(hipDeviceSynchronize()); t1=now();
    STEP("pull byte-wise (X44-like)",t0,t1); printf("  BW byte-wise = %.3f GB/s\n",LEN/(t1-t0)/1e9);
    t0=now(); pull_byte<<<(unsigned)((LEN>>10)+1),256>>>(gdst,(const unsigned char*)P.va,LEN); CHK_H(hipDeviceSynchronize()); t1=now();
    STEP("pull byte-wise warm",t0,t1); printf("  BW byte-wise = %.3f GB/s\n",LEN/(t1-t0)/1e9);
    t0=now(); pullv_k<<<512,256>>>((const uint4*)P.va,(unsigned long long*)gout,LEN/16); CHK_H(hipDeviceSynchronize()); t1=now();
    STEP("pull vec16 cold",t0,t1); printf("  BW vec = %.3f GB/s\n",LEN/(t1-t0)/1e9);
    for(int w=0;w<3;w++){double w0=now();pullv_k<<<512,256>>>((const uint4*)P.va,(unsigned long long*)gout,LEN/16);CHK_H(hipDeviceSynchronize());double w1=now();char nm2[64];snprintf(nm2,sizeof nm2,"pull vec16 warm%d",w);STEP(nm2,w0,w1);printf("  BW vec = %.3f GB/s\n",LEN/(w1-w0)/1e9);}
    t0=now(); CHK_H(hipMemcpy(host,gdst,LEN,hipMemcpyDeviceToHost)); t1=now(); STEP("hipMemcpy D2H (hors dt X44)",t0,t1);
    t0=now(); size_t bad=0; for(size_t i=0;i<LEN;i++)if(host[i]!=0xA5)bad++; t1=now(); STEP("check hote loop (hors dt)",t0,t1);
    printf("RESULT bad=%zu\n",bad);
    hipFree(gout);hipFree(gdst);free(host);P.cleanup();
    printf("MODE timing FINI\n"); return 0;
}

// ================= MODE lat (B) =================
// chaine de pointer-chasing : 65536 slots de 64B, le 1er u64 de chaque slot =
// index u64 du slot suivant (ecart 64B => 1 ligne cache par saut, jamais prechargeable)
static void perm_fill(std::vector<unsigned long long>& buf,size_t nbytes,unsigned seed){
    size_t nslots=nbytes/64;
    std::vector<size_t> idx(nslots); for(size_t i=0;i<nslots;i++)idx[i]=i;
    unsigned s=seed; auto rnd=[&]{s=s*1103515245u+12345u;return (size_t)(((s>>8)&0x7fffffffu)%nslots);};
    for(size_t i=nslots-1;i>0;i--){size_t j=rnd()%i;std::swap(idx[i],idx[j]);}
    buf.assign(nbytes/8,0);
    for(size_t i=0;i<nslots;i++){
        size_t from=idx[i],to=idx[(i+1)%nslots];
        buf[from*8]=to*8;         // index u64 du prochain slot
        for(int k=1;k<8;k++) buf[from*8+k]=from; // remplissage distinctif
    }
}
static void lat_one(const char* label,const void* base){
    const long ITERS=5000;
    unsigned long long* laps=nullptr; CHK_H(hipHostMalloc(&laps,ITERS*sizeof(unsigned long long),0));
    unsigned long long* out=nullptr; CHK_H(hipMalloc(&out,64));
    chase_k<<<1,1>>>((const volatile __u64*)base,200,laps,out); CHK_H(hipDeviceSynchronize()); // warmup
    double t0=now(); chase_k<<<1,1>>>((const volatile __u64*)base,ITERS,laps,out); CHK_H(hipDeviceSynchronize()); double dt=now()-t0;
    std::vector<unsigned long long> L(ITERS); memcpy(L.data(),laps,ITERS*8);
    // calibration du tick POUR CETTE DUREE DE KERNEL (clock64 = horloge coeur, variable) :
    // tick_reel = (wall - plancher_launch) / (ticks totaux). Plancher = empty-kernel ~28-33 us.
    double tick_c=(dt-30e-6)/double(L[ITERS-1]-L[0]);
    std::vector<double> d(ITERS-1); double sum=0;
    for(long i=0;i<ITERS-1;i++){d[i]=(L[i+1]-L[i])*tick_c*1e9;sum+=d[i];} // ns
    std::vector<double> ds=d; std::sort(ds.begin(),ds.end());
    printf("CHASE %-14s wall=%.1f ms  mean=%.0f med=%.0f p99=%.0f min=%.0f max=%.0f ns/saut  (iters=%ld)\n",
        label,dt*1e3,sum/(ITERS-1),ds[ds.size()/2],ds[(size_t)(ds.size()*0.99)],ds.front(),ds.back(),ITERS);
    const long NTHR=256, I2=5000, NWORDS=(4ul<<20)/8;
    unsigned long long* sums=nullptr; unsigned long long* t01=nullptr;
    CHK_H(hipMalloc(&sums,NTHR*sizeof(unsigned long long))); CHK_H(hipMalloc(&t01,2*NTHR*sizeof(unsigned long long)));
    double ti=now();
    indread_k<<<NTHR/64,64>>>((const volatile __u64*)base,NWORDS,I2,sums,t01); CHK_H(hipDeviceSynchronize());
    double tw=now()-ti;
    std::vector<unsigned long long> h01(2*NTHR); CHK_H(hipMemcpy(h01.data(),t01,2*NTHR*8,hipMemcpyDeviceToHost));
    // tick reel de CE kernel : wall (hors launch ~30us) / mediane des spans ticks
    std::vector<double> spans; for(long i2=0;i2<NTHR;i2++) spans.push_back((double)(h01[i2*2+1]-h01[i2*2]));
    std::sort(spans.begin(),spans.end());
    double tick_i=std::max(0.0,(tw-30e-6))/spans[spans.size()/2];
    std::vector<double> per(NTHR);
    for(long i2=0;i2<NTHR;i2++) per[i2]=(h01[i2*2+1]-h01[i2*2])*tick_i*1e9/I2; // ns
    std::sort(per.begin(),per.end());
    printf("INDEP %-14s per-load/thread: min=%.0f med=%.0f p99=%.0f max=%.0f ns  (%ld threads x %ld loads) wall=%.2f ms tick=%.3f ns\n",
        label,per.front(),per[per.size()/2],per[(size_t)(per.size()*0.99)],per.back(),NTHR,I2,tw*1e3,tick_i*1e9);
    hipFree(sums);hipFree(t01);hipFree(out);hipHostFree(laps);
}
static int mode_lat(){
    printf("== MODE lat chase/independent iters=5000 ==\n");
    const size_t SZ=4ul<<20;
    std::vector<unsigned long long> buf; perm_fill(buf,SZ,42);
    P2P P; if(!P.open_nv(nv_device_index()))return 1; if(!P.alloc_export(SZ,0))return 1;
    pick_amd(); calibrate();
    memcpy(P.barMap,buf.data(),SZ); wcfence();
    if(!P.kfd_import())return 1;
    // cout de lancement pur d'un kernel vide (warm) = plancher de la chaine
    unsigned long long* ts=nullptr; CHK_H(hipMalloc(&ts,2*1024*8));
    empty_k<<<1,1>>>(ts); CHK_H(hipDeviceSynchronize());
    double e0=now(); for(int i=0;i<50;i++){ empty_k<<<1,1>>>(ts); CHK_H(hipDeviceSynchronize()); } double e1=now();
    printf("EMPTY-KERNEL launch+sync x50: mean=%.1f us\n",(e1-e0)*1e6/50);
    lat_one("P2P BAR1-NVIDIA",P.va);
    unsigned long long* lv=nullptr; CHK_H(hipMalloc(&lv,SZ)); CHK_H(hipMemcpy(lv,buf.data(),SZ,hipMemcpyHostToDevice));
    lat_one("VRAM-AMD",lv);
    unsigned long long* lp=nullptr; CHK_H(hipHostMalloc(&lp,SZ,0)); memcpy(lp,buf.data(),SZ);
    lat_one("HOST pinned",lp);
    hipFree(ts); hipFree(lv); hipHostFree(lp); P.cleanup();
    printf("MODE lat FINI\n"); return 0;
}

// ================= MODE bw (C) =================
static double time_read(const uint4* src,size_t n16,unsigned long long* gout){
    double best=1e30;
    for(int i=0;i<3;i++){
        double t0=now(); pullv_k<<<1024,256>>>(src,gout,n16); CHK_H(hipDeviceSynchronize()); double dt=now()-t0;
        if(dt<best)best=dt;
    }
    return best;
}
// temps par iteration + duree interne kernel (ts) pour decomposition launch/transfer/sync
struct IterStats { std::vector<double> wall,kern; };
static double median_of(std::vector<double> v){ std::sort(v.begin(),v.end()); return v[v.size()/2]; }
static hipEvent_t ev0=nullptr,ev1=nullptr;
static void ev_ensure(){ if(!ev0){hipEventCreate(&ev0);hipEventCreate(&ev1);} }
static IterStats time_read_iters(const uint4* src,size_t n16,unsigned long long* gout,unsigned long long* ts,unsigned long long tsz,int reps){
    ev_ensure(); IterStats S;
    for(int r=0;r<reps;r++){
        double t0=now(); hipEventRecord(ev0); pullv_ts_k<<<1024,256>>>(src,gout,n16,ts); hipEventRecord(ev1);
        CHK_H(hipDeviceSynchronize()); double t1=now();
        float ms=0; hipEventElapsedTime(&ms,ev0,ev1);
        S.wall.push_back((t1-t0)*1e6); S.kern.push_back(ms*1e3); // kern = duree GPU reelle (evenements)
    }
    return S;
}
static IterStats time_write_iters(uint4* dst,size_t n16,unsigned long long* ts,int reps){
    ev_ensure(); IterStats S;
    for(int r=0;r<reps;r++){
        double t0=now(); hipEventRecord(ev0); fillv_k<<<1024,256>>>(dst,n16,ts); hipEventRecord(ev1);
        CHK_H(hipDeviceSynchronize()); double t1=now();
        float ms=0; hipEventElapsedTime(&ms,ev0,ev1);
        S.wall.push_back((t1-t0)*1e6); S.kern.push_back(ms*1e3);
    }
    return S;
}
// borne basse launch+sync : kernel vide, meme mecanisme
static IterStats time_empty_iters(unsigned long long* ts,int reps){
    ev_ensure(); IterStats S;
    for(int r=0;r<reps;r++){
        double t0=now(); hipEventRecord(ev0); empty_k<<<1,1>>>(ts); hipEventRecord(ev1);
        CHK_H(hipDeviceSynchronize()); double t1=now();
        float ms=0; hipEventElapsedTime(&ms,ev0,ev1);
        S.wall.push_back((t1-t0)*1e6); S.kern.push_back(ms*1e3);
    }
    return S;
}
static void stats_print(const char* lbl,const char* unit,IterStats& S){
    std::vector<double> w=S.wall; std::sort(w.begin(),w.end());
    double med=w[w.size()/2], p99=w[(size_t)(w.size()*0.99)], mn=w.front(), mx=w.back(); double sum=0; for(double x:w)sum+=x;
    std::vector<double> k=S.kern; std::sort(k.begin(),k.end());
    printf("%s n=%zu wall(us): med=%.1f p99=%.1f min=%.1f max=%.1f mean=%.1f | kern_interne(us) med=%.1f | launch+sync(us) med=%.1f  %s\n",
        lbl,w.size(),med,p99,mn,mx,sum/w.size(),k[k.size()/2],med-k[k.size()/2],unit);
}
// sonde RSS active (preuve anti-transit RAM, historical campaign)
static long rss_kib(){ FILE* f=fopen("/proc/self/smaps_rollup","r"); long anon=-1,vmrss=-1; char line[256];
    if(f){ while(fgets(line,sizeof line,f)){ if(sscanf(line,"Anonymous: %ld kB",&anon)==1) {} else if(sscanf(line,"Rss: %ld kB",&vmrss)==1){} }
        rewind(f); while(fgets(line,sizeof line,f)){ if(sscanf(line,"Rss: %ld kB",&vmrss)==1) {} }
        fclose(f);}
    f=fopen("/proc/self/status","r"); long rss=0; if(f){ while(fgets(line,sizeof line,f)) if(sscanf(line,"VmRSS: %ld kB",&rss)==1) break; fclose(f);} return rss; }
static double time_write(uint4* dst,size_t n16){
    double best=1e30; static unsigned long long ts[2*1024];
    for(int i=0;i<3;i++){
        double t0=now(); fillv_k<<<1024,256>>>(dst,n16,ts); CHK_H(hipDeviceSynchronize()); double dt=now()-t0;
        if(dt<best)best=dt;
    }
    return best;
}
// ================= MODE probe: validite du span BAR1 par lectures 4B =================
static int mode_probe(__u64 w){
    printf("== MODE probe w=%llu MiB ==\n",w>>20);
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    if(!P.alloc_export(w,0)){printf("NO-GO alloc %llu\n",w>>20);return 1;}
    pick_amd();
    memset(P.barMap,0xA5,w); wcfence();
    if(!P.kfd_import())return 1;
    unsigned long long* out=nullptr; CHK_H(hipMalloc(&out,16));
    unsigned long long ho[2];
    __u64 step=4ul<<20;
    __u64 lastok=0; int firstbad=-1;
    for(__u64 off=0; off<w; off+=step){
        CHK_H(hipMemset(out,0,16));
        probe_k<<<1,1>>>((const volatile unsigned char*)P.va,out,(size_t)off);
        if(hipDeviceSynchronize()!=hipSuccess){printf("FAULT GPU a off=%llu MiB (contexte mort)\n",off>>20);firstbad=(int)off;break;}
        CHK_H(hipMemcpy(ho,out,16,hipMemcpyDeviceToHost));
        printf("  off=%4llu MiB val=0x%llx %s\n",off>>20,ho[0],ho[1]?"OK":"MAUVAIS");
        if(ho[1])lastok=off; else {firstbad=(int)off;break;}
    }
    if(firstbad<0){ // tester la toute fin
        CHK_H(hipMemset(out,0,16));
        probe_k<<<1,1>>>((const volatile unsigned char*)P.va,out,(size_t)(w-4));
        if(hipDeviceSynchronize()!=hipSuccess){printf("FAULT a off_fin=%llu MiB\n",(w-4)>>20);firstbad=(int)(w-4);}
        else { CHK_H(hipMemcpy(ho,out,16,hipMemcpyDeviceToHost)); printf("  off_fin val=0x%llx %s\n",ho[0],ho[1]?"OK":"MAUVAIS"); if(ho[1])lastok=w-4; else firstbad=(int)(w-4);}
    }
    printf("PROBE w=%llu MiB: dernier offset bon=%llu MiB, premier defaut=%s\n",w>>20,lastok>>20,firstbad<0?"aucun":"voir ci-dessus");
    hipFree(out); P.cleanup(); return 0;
}
static int mode_bw(__u64 want){
    printf("== MODE bw read+write max=%llu ==\n",(unsigned long long)want);
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    pick_amd();
    __u64 sizes[]={64ul<<10,256ul<<10,1ul<<20,4ul<<20,16ul<<20,64ul<<20,128ul<<20};
    __u64 alloc=0;
    for(int i=6;i>=0;i--){
        if(sizes[i]>want)continue;
        if(P.alloc_export(sizes[i],0)){alloc=sizes[i];break;}
    }
    if(!alloc){printf("NO-GO alloc/export — aperture BAR1 saturee?\n");return 1;}
    printf("ALLOC_EXPORT_MAX = %llu MiB (aperture BAR1 sous prod)\n",alloc>>20);
    memset(P.barMap,0xA5,alloc); wcfence();   // fill avant munmap (import fermee plus bas)
    long rss_before=rss_kib();
    if(!P.kfd_import())return 1;
    { long r=rss_kib(); printf("RSS probe: avant_import=%ld kB apres_kfd_import=%ld kB delta=%ld kB (payload max %llu MiB)\n",rss_before,r,r-rss_before,alloc>>20); }
    unsigned long long* ts=nullptr; CHK_H(hipMalloc(&ts,2*1024*8));
    unsigned long long* gout=nullptr; CHK_H(hipMalloc(&gout,4096));
    if(!P.barMap){ P.barMap=mmap(nullptr,P.allocLen,PROT_READ|PROT_WRITE,MAP_SHARED,P.dmaFd,0); if(P.barMap==MAP_FAILED){printf("remap barMap errno=%d\n",errno);P.barMap=nullptr;} else printf("  barMap remap ok (relecture CPU)\n"); }
    unsigned long long* mism=nullptr; CHK_H(hipMalloc(&mism,64));
    __u64 refsiz=std::min<__u64>(alloc,16ul<<20);
    unsigned long long* lp=nullptr; CHK_H(hipHostMalloc(&lp,refsiz,0)); memset(lp,0x5A,refsiz);
    unsigned long long* lv=nullptr; CHK_H(hipMalloc(&lv,refsiz)); CHK_H(hipMemset(lv,0x5A,refsiz));
    { double t=now(); pullv_k<<<1024,256>>>((const uint4*)P.va,gout,alloc/16); CHK_H(hipDeviceSynchronize()); double dt=now()-t;
      printf("WARMUP full-read %.0f us (%.2f GB/s)\n",dt*1e6,alloc/dt/1e9); }
    printf("SIZE_KiB READ_US READ_GB_s WRITE_US WRITE_GB_s HOSTPIN_GB_s LOCVRAM_GB_s cksum_bad cpu_reread\n");
    for(size_t s: sizes){
        if(s>alloc){printf("%zu skipped (fenetre)\n",s>>10);continue;}
        size_t n16=s/16;
        IterStats Sr=time_read_iters((const uint4*)P.va,n16,gout,ts,3,s>=4ul<<20?5:9);
        IterStats Sw=time_write_iters((uint4*)P.va,n16,ts,3);
        double rd=Sr.wall[Sr.wall.size()/2]*1e-6; double wr=Sw.wall[Sw.wall.size()/2]*1e-6;
        stats_print("RD ","",Sr); stats_print("WR","",Sw);
        CHK_H(hipMemset(mism,0,8)); checksum_v_k<<<512,256>>>((const uint4*)P.va,mism,n16); CHK_H(hipDeviceSynchronize());
        unsigned long long m=0; CHK_H(hipMemcpy(&m,mism,8,hipMemcpyDeviceToHost));
        uint4* bm=(uint4*)P.barMap;
        size_t last=n16-1;
        int cpu_ok = (bm[0].x==pat(0).x && bm[1].x==pat(1).x && bm[last].x==pat(last).x && bm[last].w==pat(last).w) ? 1:0;
        double rdh=time_read((const uint4*)lp,n16,gout);
        double rdl=time_read((const uint4*)lv,n16,gout);
        printf("%zu %.1f %.3f %.1f %.3f %.3f %.3f %llu %d\n",
            s>>10, rd*1e6, s/rd/1e9, wr*1e6, s/wr/1e9, s/rdh/1e9, s/rdl/1e9, m, cpu_ok);
    }
    { long r=rss_kib(); printf("RSS probe fin: %ld kB\n",r); }
    hipHostFree(lp);hipFree(lv);hipFree(gout);hipFree(mism);hipFree(ts);P.cleanup();
    printf("MODE bw FINI\n"); return 0;
}


// ================= MODE p230 (historical campaign) : 230 240 octets nommes =================
static int mode_p230(int reps){
    const size_t PAY=230240; // named reference payload size
    printf("== MODE p230 PAY=%zu octets reps=%d ==\n",PAY,reps);
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    if(!P.alloc_export(256u<<10,0))return 1;
    pick_amd(); calibrate();
    memset(P.barMap,0xA5,256u<<10); wcfence();
    long r0=rss_kib(), a0=anon_kib();
    if(!P.kfd_import())return 1;
    long r1=rss_kib(), a1=anon_kib();
    printf("RSS: Rss=%ld->%ld kB  Anon=%ld->%ld kB  (payload %zu o — aucune page anonyme >= payload ne doit apparaitre)\n",r0,r1,a0,a1,PAY);
    unsigned long long* ts=nullptr; CHK_H(hipMalloc(&ts,2*1024*8));
    unsigned long long* gout=nullptr; CHK_H(hipMalloc(&gout,4096));
    size_t n16=PAY/16; // 230240 = 14390 x 16 exactement
    // warmup
    IterStats wu=time_read_iters((const uint4*)P.va,n16,gout,ts,0,3);
    IterStats Se=time_empty_iters(ts,reps);
    IterStats Sr=time_read_iters((const uint4*)P.va,n16,gout,ts,0,reps);
    IterStats Sw=time_write_iters((uint4*)P.va,n16,ts,reps);
    printf("EMPTY kernel "); stats_print("","",Se);
    printf("P230 READ  "); stats_print("","",Sr);
    printf("P230 WRITE "); stats_print("","",Sw);
    { std::vector<double> we=Se.wall; std::sort(we.begin(),we.end());
      std::vector<double> wev=Se.kern; std::sort(wev.begin(),wev.end());
      printf("DECOMPOSITION 230 240 o (us, medianes): launch+sync_borne_basse(kernel_vide wall)=%.1f | gpu_read_pur=%.1f | gpu_write_pur=%.1f | wall_read=%.1f | wall_write=%.1f | overhead_read(wall-gpu)=%.1f | overhead_write=%.1f\n",
        we[we.size()/2], median_of(Sr.kern), median_of(Sw.kern), median_of(Sr.wall), median_of(Sw.wall),
        median_of(Sr.wall)-median_of(Sr.kern), median_of(Sw.wall)-median_of(Sw.kern)); }
    {   // chiffres d'exploitation directs vs 305 us (D2H+transit sysmem actuel)
        std::vector<double> w=Sr.wall; std::sort(w.begin(),w.end());
        std::vector<double> k=Sr.kern; std::sort(k.begin(),k.end());
        printf("EXPLOITATION 230 240 o LECTURE: wall_med=%.1f us vs 305 us (D2H+transit) | debit_pur=%.2f GB/s (kernel_med)\n",
            w[w.size()/2], PAY/(k[k.size()/2]*1e-6)/1e9);
        std::vector<double> w2=Sw.wall; std::sort(w2.begin(),w2.end());
        std::vector<double> k2=Sw.kern; std::sort(k2.begin(),k2.end());
        printf("EXPLOITATION 230 240 o ECRITURE: wall_med=%.1f us | debit_pur=%.2f GB/s\n",
            w2[w2.size()/2], PAY/(k2[k2.size()/2]*1e-6)/1e9);
    }
    CHK_H(hipMemset(gout,0,8)); checksum_v_k<<<512,256>>>((const uint4*)P.va,gout,n16); CHK_H(hipDeviceSynchronize());
    unsigned long long m=0; CHK_H(hipMemcpy(&m,gout,8,hipMemcpyDeviceToHost));
    long r2=rss_kib(), a2=anon_kib();
    printf("FIN p230: cksum_mismatch=%llu  Rss=%ld kB Anon=%ld kB (delta anons sur toute la seance: %ld kB)\n",m,r2,a2,a2-a0);
    hipFree(ts);hipFree(gout);P.cleanup();
    printf("MODE p230 FINI\n"); return 0;
}

// ================= MODE persist : noyau resident + doorbell via BAR1 (squelette X46) =================
// The go flag lives in the NVIDIA BAR1 buffer (CPU WC write, GPU read)
// through the P2P channel; the done flag lives in pinned host RAM.
// AUCUN hipLaunchKernel par transfert : c'est le terrain du canal pour le moteur.
__global__ void persist_k(volatile unsigned long long* mb, volatile unsigned long long* bardb, unsigned char* dst,
                          unsigned long long* done_host, size_t n16, unsigned long long* stat_out,
                          unsigned long long* alive_host, unsigned long long* dbg){
    const unsigned long long FULL_BIT=(1ull<<40);
    unsigned long long last=0,rot=0;
    if(threadIdx.x==0){ alive_host[0]=0xC0FFEEull; __threadfence_system(); } // fence APRES store = visible CPU immediat
    // PORTE ROTATIVE 32 lignes (anti-L2 stale, X46): l'hote ecrit le seq dans 32 lignes
    // distinctes (8KB); le noyau rotate sur ces lignes. Un seq monotone > last = frais.
    for(;;){
        unsigned long long g=0;
        long spins=0;
        while(spins<20000){
            g=mb[8+(rot&31)]; rot++;   // PORTE EN SYSMEM EPINGLE (test X46: cohérence GPU->lecteur via RAM, pas BAR)
            if(g>last)break;
            unsigned long long a=clock64(); while(clock64()-a<100){} spins++; }
        if(spins>=20000){ stat_out[0]=2; return; }
        if(threadIdx.x==0){ stat_out[1]=g; if(stat_out[2]==0)stat_out[2]=g;
            dbg[0]=g; dbg[1]++; __threadfence_system(); } // trace hote: dernier g traite, nb traitements
        last=g;
        if(g==~0ull){ stat_out[0]=1; return; }           // stop
        unsigned long long len=(g&1)?(unsigned long long)n16:0ull; // bit0 = flag full (seq=2*it+full: monotone)
        const uint4* srcp=(const uint4*)((char*)bardb+8192);
        uint4* dp=(uint4*)dst;
        // EXPERIENCE DIAG (X46): notification AVANT le transfert P2P — si visible, le lecteur
        // BAR1 dans le noyau empoisonne les stores sysmem ulterieurs (L2 non vide).
        if(threadIdx.x==0){ done_host[g&255]=g; }
        __threadfence_system();
        for(size_t i=threadIdx.x;i<len;i+=blockDim.x) dp[i]=srcp[i];
        __syncthreads();
        __threadfence_system();                       // donnees transferees visibles
        if(threadIdx.x==0){ stat_out[3]=g; }
        __syncthreads();
    }
}
static int mode_persist(int iters){
    printf("== MODE persist iters=%d (squelette kernel resident) ==\n",iters);
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    const size_t MB=256u<<10;
    if(!P.alloc_export(MB,0))return 1;
    pick_amd(); calibrate();
    memset(P.barMap,0,MB); wcfence();
    if(!P.kfd_import())return 1;
    if(!P.barMap){ P.barMap=mmap(nullptr,MB,PROT_READ|PROT_WRITE,MAP_SHARED,P.dmaFd,0); }
    if(!P.barMap){printf("NO-GO barMap remap\n");return 1;}
    unsigned char* dst=nullptr; CHK_H(hipMalloc(&dst,MB));
    unsigned long long* done=nullptr; CHK_H(hipHostMalloc(&done,4096,0)); done[0]=0; wcfence(); // SINON le 0 WC atterrit APRES le 1 du GPU (course de course observee X46)
    unsigned long long* stat=nullptr; CHK_H(hipMalloc(&stat,64)); CHK_H(hipMemset(stat,0,64));
    unsigned long long* alive=nullptr; CHK_H(hipHostMalloc(&alive,64,0)); *alive=0; wcfence();
    volatile unsigned long long* mb=(volatile unsigned long long*)P.va;
    // porte le noyau resident (1 bloc 256 thr — squelette ; X46b ajustera)
    unsigned long long* dbg=nullptr; CHK_H(hipHostMalloc(&dbg,256,0)); dbg[0]=0;dbg[1]=0; wcfence();
    unsigned long long* mbh=nullptr; CHK_H(hipHostMalloc(&mbh,16384,0)); memset(mbh,0,16384); wcfence(); // porte en sysmem epingle
    volatile unsigned long long* dbh=(volatile unsigned long long*)mbh;
    persist_k<<<1,256>>>((volatile unsigned long long*)dbh,(volatile unsigned long long*)mb,dst,done,MB/16,stat,alive,dbg);
    { long g=0; volatile unsigned long long* av=(volatile unsigned long long*)alive;
      while(*av!=0xC0FFEEull && g<1000000000L) g++; // handshake: noyau reellement lance
      if(*av!=0xC0FFEEull){printf("NO-GO handshake noyau (jamais lance)\n");return 1;} }
    printf("handshake OK — noyau resident en place\n");
    volatile unsigned long long* hmb=(volatile unsigned long long*)P.barMap;   // payload cote BAR1
    const size_t PAYN16=230240/16;
    std::vector<double> rt_door,rt_full;
    for(int it=1;it<=iters;it++){
        int full=(it==iters/2);                   // full AU MILIEU: la porte sysmem doit survivre au lecteur BAR1 massif
        size_t ln=full?PAYN16:0;
        double t0=now();
        unsigned long long expect=(unsigned long long)it*2ull+(full?1ull:0ull);
        for(int l=0;l<32;l++) dbh[8+l]=expect; wcfence(); // porte sysmem: store CPU local, GPU lit via PCIe (cohérent x86)
        long guard=0;
        volatile unsigned long long* dp=(volatile unsigned long long*)done;
        int hit=-1;
        while(hit<0 && guard<200000000L){ for(int s=0;s<256;s++) if(dp[s]==expect){hit=s;break;} guard++; }  // scan des 256 slots
        double t1=now();
        if(guard>=200000000L){ printf("TIMEOUT iter %d (expect=%llx) — noyau: dernier_g=%llx nb_traite=%llu — abandon\n",it,expect,dbg[0],dbg[1]); break; }
        (full?rt_full:rt_door).push_back((t1-t0)*1e6);
        if(it<=8||it%10==0) printf("  iter %d %s RTT=%.1f us\n",it,full?"FULL":"door",(t1-t0)*1e6);
    }
    for(int l=0;l<32;l++) dbh[8+l]=~0ull; wcfence(); CHK_H(hipDeviceSynchronize());
    printf("POST-MORTEM: done[0]=%llu (attendu %d avec full-bit sur iter paires) alive=%llu\n",done[0],iters,alive[0]);
    printf("POST-MORTEM barMap[0]=%llu (le CPU relit sa propre eciture stop)\n",hmb[0]);
    unsigned long long st[3]={0,0,0}; CHK_H(hipMemcpy(st,stat,24,hipMemcpyDeviceToHost));
    auto pr=[&](const char* l,std::vector<double>&v){ if(v.empty()){printf("%s: vide\n",l);return;}
        std::sort(v.begin(),v.end()); printf("%s n=%zu: med=%.1f p99=%.1f min=%.1f max=%.1f us\n",
        l,v.size(),v[v.size()/2],v[(size_t)(v.size()*0.99)],v.front(),v.back()); };
    pr("PERSIST doorbell-seul RTT",rt_door);
    pr("PERSIST doorbell+230240o RTT",rt_full);
    printf("stat noyau=%llu (0 timeout partiel,1 stop propre,2 garde spins) premier_g_aperçu=%llu premier_traité=%llu\n",st[0],st[1],st[2]);
    hipFree(dst);hipHostFree(done);hipHostFree(alive);hipHostFree(dbg);hipHostFree(mbh);hipFree(stat);P.cleanup();
    printf("MODE persist FINI\n"); return 0;
}


// ================= X46b : kernels bande + persist4 (porte/ack P2P) =================
__global__ void pullv8_k(const uint4* src,unsigned long long* out,size_t n16){
    size_t nthr=(size_t)gridDim.x*blockDim.x; size_t i0=blockIdx.x*(size_t)blockDim.x+threadIdx.x;
    unsigned long long a=0,b=0,c=0,d=0; size_t i=i0;
    for(;i+7*nthr<n16;i+=8*nthr){
        uint4 v0=src[i],v1=src[i+nthr],v2=src[i+2*nthr],v3=src[i+3*nthr];
        uint4 v4=src[i+4*nthr],v5=src[i+5*nthr],v6=src[i+6*nthr],v7=src[i+7*nthr];
        a^=((unsigned long long)v0.x<<32)|v0.y; a^=((unsigned long long)v0.z<<0)|v0.w;
        b^=((unsigned long long)v1.x<<32)|v1.y; b^=((unsigned long long)v1.z<<0)|v1.w;
        c^=((unsigned long long)v2.x<<32)|v2.y; c^=((unsigned long long)v2.z<<0)|v2.w;
        d^=((unsigned long long)v3.x<<32)|v3.y; d^=((unsigned long long)v3.z<<0)|v3.w;
        a^=((unsigned long long)v4.x<<32)|v4.y; a^=((unsigned long long)v4.z<<0)|v4.w;
        b^=((unsigned long long)v5.x<<32)|v5.y; b^=((unsigned long long)v5.z<<0)|v5.w;
        c^=((unsigned long long)v6.x<<32)|v6.y; c^=((unsigned long long)v6.z<<0)|v6.w;
        d^=((unsigned long long)v7.x<<32)|v7.y; d^=((unsigned long long)v7.z<<0)|v7.w;
    }
    for(;i<n16;i+=nthr){uint4 v=src[i];a^=((unsigned long long)v.x<<32)|v.y;}
    if(threadIdx.x<64) out[i0%64]=(a^b^c^d);
}
__global__ void pullv_u8_k(const uint4* src,unsigned long long* out,size_t n16){
    size_t nthr=(size_t)gridDim.x*blockDim.x; size_t i=blockIdx.x*(size_t)blockDim.x+threadIdx.x;
    unsigned long long a=0;
    for(;i<n16;i+=nthr){uint4 v=src[i];a^=((unsigned long long)v.x<<32)|v.y;a^=((unsigned long long)v.z<<32)|v.w;}
    if(threadIdx.x<64) out[i%64]=a;
}
__host__ __device__ __forceinline__ uint4 patx(size_t i,unsigned long long s){
    uint4 p=pat(i); unsigned long long k=s*0x9E3779B97F4A7C15ull;
    unsigned a=(unsigned)k,b=(unsigned)(k>>32);
    p.x^=a;p.y^=b;p.z^=a+(unsigned)i;p.w^=b+(unsigned)(i>>3); return p;
}
__device__ __forceinline__ unsigned long long warpxr(unsigned long long v){
    for(int o=16;o>0;o>>=1) v^=__shfl_xor_sync(0xffffffffull,v,o); return v;
}
// persist4 (X46b): porte ∈ {sysmem rotatif 4K, BAR1 rotatif 4K}; ack ∈ {sysmem slots, BAR1 rotatif 4K}.
// Payload: N fenêtres BAR1 rotatives; verification par XOR 64b par noyau (detecte payload perime).
__global__ void persist4_k(volatile unsigned long long* db_s,volatile unsigned long long* db_b,
    volatile unsigned long long* ack_s,volatile unsigned long long* ack_b,
    const uint4* pwin, uint4* dst, unsigned long long* xsum,
    unsigned long long* alive, unsigned long long* dbg,
    size_t n16, unsigned long long payoff, int nwf, int drot, int ackmode, int vfy, int push){
    const unsigned long long FULL_BIT=1ull;
    unsigned long long last=0,rot=0;
    __shared__ unsigned long long sred[8];
    if(threadIdx.x==0){ alive[0]=0xC0FFEEull; __threadfence_system(); }
    for(;;){
        unsigned long long g=0; long spins=0;
        while(spins<200000){
            g=(db_b)?db_b[512*(rot&drot)]:db_s[1024+(rot&drot)]; rot++;
            if(g>last)break;
            unsigned long long a=clock64(); while(clock64()-a<100){} spins++;
        }
        if(spins>=200000){ dbg[2]=2; return; }
        if(threadIdx.x==0){ dbg[0]=g; dbg[1]++; __threadfence_system(); }
        last=g;
        if(g==~0ull){ dbg[2]=1; return; }
        unsigned long long seq=g>>1; int full=(int)(g&1);
        if(threadIdx.x==0){
            if(ack_b) ack_b[512*(seq&31)]=g; else ack_s[seq&255]=g;
            __threadfence_system();
        }
        __syncthreads();
        if(ackmode==2){ // mode X46-fidele: ack2 au MEME slot que ack1 (un seul ack par seq)
            if(threadIdx.x==0){
                if(ack_b) ack_b[512*(seq&31)]=g; else ack_s[seq&255]=g;
                __threadfence_system();
            }
        }
        unsigned long long x=0;
        if(full){
            if(push){ // PUSH: AMD writes the BAR1 window from its VRAM (src=dst), host rereads
                uint4* p=(uint4*)((char*)pwin+0x100000+payoff*(seq%nwf));
                const uint4* ssrc=(const uint4*)dst;
                for(size_t i=threadIdx.x;i<n16;i+=blockDim.x) p[i]=ssrc[i];
            } else {
                const uint4* p=(const uint4*)((char*)pwin+0x100000+payoff*(seq%nwf));
                uint4* d=dst;
                for(size_t i=threadIdx.x;i<n16;i+=blockDim.x){uint4 v=p[i];d[i]=v;
                    x^=((unsigned long long)v.x<<32)^((unsigned long long)v.y)^(((unsigned long long)v.z<<32)^v.w);}
            }
        }
        __syncthreads();
        if(vfy && full && threadIdx.x==0){ // relire VRAM: pattern attendu pour CE seq
            uint4 e0=patx(0,(unsigned long long)(seq>>1)*0x9E3779B97F4A7C15ull);
            uint4 g0=dst[0];
            if(g0.x!=e0.x||g0.w!=e0.w) dbg[3]=seq>>1;  // 1er seq ou le payload etait perime
            dbg[4]=seq>>1; // dernier seq traite avec full
        }
        x=warpxr(x);
        if((threadIdx.x&31)==0) sred[threadIdx.x>>5]=x;
        __syncthreads();
        if(threadIdx.x==0){unsigned long long t=0;for(int q=0;q<8;q++)t^=sred[q];xsum[seq&7]^=t;}
        __threadfence_system();
        __syncthreads();
        if(threadIdx.x==0){
            if(ack_b) ack_b[0x8000+512*(seq&31)]=g; else ack_s[256+(seq&255)]=g;
            __threadfence_system();
        }
        __syncthreads();
    }
}
static int mode_persist4(int iters,int d,int a,int nwf,int every,int drot,int vfy,int push){
    printf("== MODE persist4 iters=%d door=%s ack=%s nwf=%d every=%d drot=%d ==\n",iters,
        d?"BAR1rot4K":"SYSrot4K",a?"BAR1rot4K":"SYSslots",nwf,every,drot);
    const size_t PAY=230240,PAYN16=PAY/16;
    size_t alloc=0x100000ull+(size_t)nwf*0x40000ull;
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    if(!P.alloc_export(alloc,0))return 1;
    pick_amd(); calibrate();
    memset(P.barMap,0,alloc); wcfence();
    if(!P.kfd_import())return 1;
    if(!P.barMap){P.barMap=mmap(nullptr,alloc,PROT_READ|PROT_WRITE,MAP_SHARED,P.dmaFd,0);}
    if(!P.barMap){printf("NO-GO barMap remap\n");return 1;}
    uint4* dst=nullptr; CHK_H(hipMalloc(&dst,PAY));
    if(push){ // src VRAM pre-remplie; pattern constant attendu par l'hote
        uint4* hp=(uint4*)malloc(PAY); unsigned long long s0=0xBEEF0000ull;
        for(size_t i=0;i<PAYN16;i++) hp[i]=patx(i,s0);
        CHK_H(hipMemcpy(dst,hp,PAY,hipMemcpyHostToDevice)); free(hp);
    }
    unsigned long long* xs=nullptr; CHK_H(hipHostMalloc(&xs,64,0)); memset(xs,0,64); wcfence();
    unsigned long long* alive=nullptr; CHK_H(hipHostMalloc(&alive,64,0)); *alive=0; wcfence();
    unsigned long long* dbg=nullptr; CHK_H(hipHostMalloc(&dbg,256,0)); memset(dbg,0,256); wcfence();
    unsigned long long* dbs=nullptr; CHK_H(hipHostMalloc(&dbs,0x10000,0)); memset(dbs,0,0x10000); wcfence();
    unsigned long long* acks=nullptr; CHK_H(hipHostMalloc(&acks,0x10000,0)); memset(acks,0,0x10000); wcfence();
    volatile unsigned long long* db_b=d?(volatile unsigned long long*)P.va:nullptr;
    volatile unsigned long long* ack_b=a?(volatile unsigned long long*)((char*)P.va+0x10000):nullptr;
    persist4_k<<<1,256>>>((volatile unsigned long long*)dbs,db_b,(volatile unsigned long long*)acks,ack_b,
        (const uint4*)P.va,dst,xs,alive,dbg,PAYN16,0x40000ull,nwf,drot,a,vfy,push);
    { long g=0; volatile unsigned long long* av=(volatile unsigned long long*)alive;
      while(*av!=0xC0FFEEull && g<2000000000L) g++;
      if(*av!=0xC0FFEEull){printf("NO-GO handshake noyau\n");return 1;} }
    printf("handshake OK — noyau resident (door=%s ack=%s)\n",d?"BAR1":"SYS",a?"BAR1":"SYS");
    std::vector<double> rt1,rt2,rt1f,rt2f; int failed=-1,pok=0; unsigned long long hacc=0;
    for(int it=1;it<=iters;it++){
        int full=(it%every)==0;
        size_t w=0x100000ull+(size_t)(it%nwf)*0x40000ull;
        if(full && !push){
            unsigned long long s=it*0x9E3779B97F4A7C15ull;
            volatile uint4* wp=(volatile uint4*)((char*)P.barMap+w);
            uint4* hp=(uint4*)malloc(PAY);
            for(size_t i=0;i<PAYN16;i++){uint4 v=patx(i,s);hp[i]=v;hacc^=((unsigned long long)v.x<<32)^((unsigned long long)v.y)^(((unsigned long long)v.z<<32)^v.w);}
            memcpy((void*)wp,(const void*)hp,PAY); free(hp); wcfence();
        }
        double t0=now(); // T0 APRES ecriture hote du payload: RTT porte->ack pur
        unsigned long long expect=(unsigned long long)it*2ull+(full?1ull:0ull);
        if(d){volatile unsigned long long* dl=(volatile unsigned long long*)P.barMap;dl[512*(it&drot)]=expect;}
        else {volatile unsigned long long* dl=(volatile unsigned long long*)dbs;dl[1024+(it&drot)]=expect;}
        wcfence();
        volatile unsigned long long* a1=a?(volatile unsigned long long*)((char*)P.barMap+0x10000+4096*(it&31)):(volatile unsigned long long*)acks+(it&255);
        volatile unsigned long long* a2=a?(volatile unsigned long long*)((char*)P.barMap+0x50000+4096*(it&31)):(volatile unsigned long long*)acks+256+(it&255);
        if(a==2) a2=a1; // mode X46-fidele: un seul ack, le host attend le slot unique
        long guard=0; double ta1=-1,ta2=-1;
        while(ta2<0 && guard<60000000L){
            if(ta1<0 && *a1==expect) ta1=now()-t0;
            if(*a2==expect) ta2=now()-t0;
            guard++;
        }
        if(push && full){
            volatile unsigned* vw=(volatile unsigned*)((char*)P.barMap+w);
            auto ph=[&](size_t i, unsigned f){ uint4 e=patx(i,0xBEEF0000ull); return f==0?e.x:(f==3?e.w:0u); };
            size_t lw=(PAYN16-1)*4;
            if(vw[0]!=ph(0,0)||vw[3]!=ph(0,3)||vw[lw]!=ph(PAYN16-1,0)||vw[lw+3]!=ph(PAYN16-1,3)){printf("PUSHDATA MAUVAIS iter %d\n",it); failed=it; break;}
            pok++;
        }
        if(ta2<0){ printf("TIMEOUT iter %d (expect=%llx) ack1=%s ack2=%s — dbg: last_g=%llx nb=%llu etat=%llu — ARRET\n",
            it,expect,ta1>=0?"recu":"JAMAIS",ta2>=0?"recu":"JAMAIS",dbg[0],dbg[1],dbg[2]); failed=it; break; }
        (full?rt1f:rt1).push_back(ta1*1e6); (full?rt2f:rt2).push_back(ta2*1e6);
        if(it<=6||it%20==0) printf("  iter %d %s ack1=%.1f ack2=%.1f us\n",it,full?"FULL":"door",ta1*1e6,ta2*1e6);
    }
    if(d){volatile unsigned long long* dl=(volatile unsigned long long*)P.barMap;dl[512*((iters+1)&drot)]=~0ull;}
    else {volatile unsigned long long* dl=(volatile unsigned long long*)dbs;dl[1024+((iters+1)&drot)]=~0ull;}
    wcfence(); CHK_H(hipDeviceSynchronize());
    auto pr=[&](const char* l,std::vector<double>&v){ if(v.empty()){printf("%s: vide\n",l);return;}
        std::sort(v.begin(),v.end()); printf("%s n=%zu: med=%.1f p99=%.1f min=%.1f max=%.1f us\n",
        l,v.size(),v[v.size()/2],v[(size_t)(v.size()*0.99)],v.front(),v.back()); };
    pr("ACK1 door-seul     ",rt1); pr("ACK1 avec-full   ",rt1f);
    pr("ACK2 door-seul     ",rt2); pr("ACK2 door+230240o",rt2f);
    unsigned long long xg=0; for(int q=0;q<8;q++)xg^=xs[q];
    const char* verdict = push ? ((pok==((iters+every-1)/every))?"CORRECT":"MAUVAIS") : ((xg==hacc)?"CORRECT":"PERIME");
    printf("VERIF: xor_gpu=%016llx xor_hote=%016llx verdict=%s push=%d pok=%d | iters_ok=%d failed=%d | dbg last_g=%llx nb_traite=%llu etat=%llu\n",
        xg,hacc,verdict,push,pok, failed<0?iters:failed-1,failed,dbg[0],dbg[1],dbg[2]);
    hipFree(dst);hipHostFree(xs);hipHostFree(alive);hipHostFree(dbg);hipHostFree(dbs);hipHostFree(acks);
    P.cleanup(); printf("MODE persist4 FINI\n"); return 0;
}
static int mode_bw2(__u64 sz){
    printf("== MODE bw2 size=%llu ==\n",sz>>20);
    P2P P; if(!P.open_nv(nv_device_index()))return 1;
    if(!P.alloc_export(sz,0))return 1;
    pick_amd(); memset(P.barMap,0xA5,sz); wcfence();
    if(!P.kfd_import())return 1;
    if(!P.barMap){P.barMap=mmap(nullptr,sz,PROT_READ|PROT_WRITE,MAP_SHARED,P.dmaFd,0);}
    unsigned long long* gout=nullptr; CHK_H(hipMalloc(&gout,4096));
    unsigned long long* tsb=nullptr; CHK_H(hipMalloc(&tsb,16384));
    unsigned char* gdst=nullptr; CHK_H(hipMalloc(&gdst,sz));
    size_t n16=sz/16;
    auto bt=[&](const char* lbl,auto&& f,int reps){
        double best=1e30; for(int r=0;r<reps;r++){double t0=now();f();CHK_H(hipDeviceSynchronize());double dt=now()-t0;if(dt<best)best=dt;}
        printf("%-26s best=%8.1f us  %6.3f GB/s\n",lbl,best*1e6,sz/best/1e9); };
    bt("RD uint4 1024x256", [&]{pullv_k<<<1024,256>>>((const uint4*)P.va,gout,n16);},5);
    bt("RD uint4 x8 1024x256", [&]{pullv8_k<<<1024,256>>>((const uint4*)P.va,gout,n16);},5);
    bt("RD uint4 u8 1024x256", [&]{pullv_u8_k<<<1024,256>>>((const uint4*)P.va,gout,n16);},5);
    bt("RD uint4 512x1024", [&]{pullv_k<<<512,1024>>>((const uint4*)P.va,gout,n16);},5);
    bt("RD uint4 4096x256", [&]{pullv_k<<<4096,256>>>((const uint4*)P.va,gout,n16);},5);
    bt("RD uint4 256x256", [&]{pullv_k<<<256,256>>>((const uint4*)P.va,gout,n16);},5);
    if(getenv("X46B_SDMA")) bt("SDMA D2D copy", [&]{hipMemcpyAsync(gdst,P.va,sz,hipMemcpyDeviceToDevice);},5);
    bt("WR uint4 1024x256", [&]{fillv_k<<<1024,256>>>((uint4*)P.va,n16,tsb);},5);
    { unsigned char* hb=(unsigned char*)malloc(sz); double best=1e30;
      volatile unsigned long long* vh=(volatile unsigned long long*)hb; const unsigned long long* vb=(const unsigned long long*)P.barMap;
      for(int r=0;r<3;r++){double t0=now();
        for(size_t j=0;j<sz/8;j++){unsigned long long v=vb[j]; vh[j]=v;}
        double dt=now()-t0;if(dt<best)best=dt;}
      printf("%-26s best=%8.1f us  %6.3f GB/s\n","CPU read BAR1 (memcpy)",best*1e6,sz/best/1e9); free(hb);}
    hipFree(gout);hipFree(tsb);hipFree(gdst);P.cleanup();printf("MODE bw2 FINI\n");return 0;
}

int main(int argc,char** argv){
    setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<2){printf("usage: x46_bench timing|lat|bw [args]\n");return 2;}
    std::string m=argv[1];
    if(m=="timing"){__u64 LEN=argc>2?atoll(argv[2]):(8ul<<20);int fp=0;for(int i=3;i<argc;i++){if(!strcmp(argv[i],"--forcepcie"))fp=1;if(!strcmp(argv[i],"--closectl"))fp=2;if(!strcmp(argv[i],"--kfdfirst"))fp=3;}return mode_timing(LEN,fp);}
    if(m=="lat")return mode_lat();
    if(m=="bw"){__u64 w=argc>2?atoll(argv[2]):(128ul<<20);return mode_bw(w);}
    if(m=="p230"){int r=argc>2?atoi(argv[2]):320;return mode_p230(r);}
    if(m=="probe"){__u64 w=argc>2?atoll(argv[2]):(64ul<<20);return mode_probe(w);}
    if(m=="persist"){int r=argc>2?atoi(argv[2]):300;return mode_persist(r);}
    if(m=="persist4"){int r=argc>2?atoi(argv[2]):120;int d=argc>3?atoi(argv[3]):0;int a=argc>4?atoi(argv[4]):1;int nwf=argc>5?atoi(argv[5]):16;int ev=argc>6?atoi(argv[6]):1;int dr=argc>7?atoi(argv[7]):15;int vf=argc>8?atoi(argv[8]):0;int pu=argc>9?atoi(argv[9]):0;return mode_persist4(r,d,a,nwf,ev,dr,vf,pu);}
    if(m=="bw2"){__u64 s=argc>2?atoll(argv[2]):(16ul<<20);return mode_bw2(s);}
    printf("mode inconnu\n");return 2;
}
