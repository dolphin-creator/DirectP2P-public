// dp2p_partner.cpp — HIP partner for the C2 DirectP2P protocol.
// The window layout and protocol must remain unchanged.
// Usage: dp2p_partner fd size N deadline_cycles [bdf] [lmode] [backoff_ns] [warm_cycles]
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>

#define IDX_SEQ 0
#define IDX_ACK 1
#define IDX_NVPAY 2
#define IDX_ADPAY 258
#define IDX_AERR 514
#define IDX_AST 515
#define IDX_ATOUT 516
#define IDX_ACYC 517
#define KMUL 0x9E3779B9u

__host__ __device__ static inline unsigned int f_nv(unsigned int j){ return 0x5EED0000u ^ (j*KMUL); }
__host__ __device__ static inline unsigned int g_amd(unsigned int j){ return 0xD00D0000u ^ (j*KMUL); }

__global__ void pingpong_amd_w(unsigned int* page, unsigned int N, unsigned long long deadline_cycles,
                               int lmode, unsigned int backoff_ns, unsigned long long* ts,
                               unsigned long long warm_cycles){
  if (threadIdx.x || blockIdx.x) return;
  unsigned long long t0 = clock64();
  if (warm_cycles) { // warm-up DPM : spin pour forcer le boost avant la 1e rounde
    while ((clock64() - t0) < warm_cycles) {}
  }
  unsigned int err = 0;
  for (unsigned int j = 1; j <= N; ++j) {
    unsigned int s;
    int guard = 0;
    while (true) {
      if (lmode==2) s = __atomic_load_n(&page[IDX_SEQ], __ATOMIC_RELAXED);
      else          s = __atomic_load_n(&page[IDX_SEQ], __ATOMIC_ACQUIRE);
      if (s >= j) break;
      if (lmode==0) __threadfence_system();
      if (backoff_ns) { // Use a clock64 busy-wait when the target lacks __nanosleep.
        unsigned long long dline = clock64() + backoff_ns * 3ull; // ~2,3-3 GHz => ordre de grandeur
        while (clock64() < dline) {}
      }
      if (((++guard) & 0xFF) == 0) {
        if ((clock64() - t0) > deadline_cycles) {
          __atomic_store_n(&page[IDX_ATOUT], j, __ATOMIC_RELEASE);
          __atomic_store_n(&page[IDX_ACYC], (unsigned int)(clock64()-t0), __ATOMIC_RELEASE);
          __atomic_store_n(&page[IDX_AERR], err, __ATOMIC_RELEASE);
          __atomic_store_n(&page[IDX_AST], 2, __ATOMIC_RELEASE);
          return;
        }
      }
    }
    ts[j] = clock64();                                   // TSEQ : seq=j observe
    unsigned int got = __atomic_load_n(&page[IDX_NVPAY + (j & 255)], __ATOMIC_ACQUIRE);
    if (got != f_nv(j)) ++err;
    __atomic_store_n(&page[IDX_ADPAY + (j & 255)], g_amd(j), __ATOMIC_RELAXED);
    __threadfence_system();
    __atomic_store_n(&page[IDX_ACK], j, __ATOMIC_RELEASE);
    ts[1000000ull + j] = clock64();                      // TACK : apres ecriture ack=j
  }
  __atomic_store_n(&page[IDX_ACYC], (unsigned int)(clock64()-t0), __ATOMIC_RELEASE);
  __atomic_store_n(&page[IDX_AERR], err, __ATOMIC_RELEASE);
  __threadfence_system();
  __atomic_store_n(&page[IDX_AST], 1, __ATOMIC_RELEASE);
}

static int busid_match(const char*bus,const char*want){
    char a[96],b[96]; int k=0;
    for(const char*c=bus;*c&&k<95;c++){ if(*c==' '||*c=='\t')continue; a[k++]=(char)tolower((unsigned char)*c);} a[k]=0;
    k=0; for(const char*c=want;*c&&k<95;c++) b[k++]=(char)tolower(*c); b[k]=0;
    return strstr(a,b)?1:0;
}
#define CK(x) do { hipError_t e=(x); if(e!=hipSuccess){ printf("HIP KO %s -> %s\n", #x, hipGetErrorString(e)); fflush(stdout); exit(2);} } while(0)

int main(int argc, char**argv){
  if (argc < 5) { fprintf(stderr,"usage: %s fd size N deadline_cycles [bdf|DP2P_AMD_BDF] [lmode] [backoff_ns] [warm_cycles]\n",argv[0]); return 1; }
  int fd = atoi(argv[1]);
  unsigned long long size = strtoull(argv[2],0,0);
  unsigned int N = (unsigned int)strtoul(argv[3],0,0);
  unsigned long long deadline = strtoull(argv[4],0,0);
  const char* bdf = (argc>5)? argv[5] : getenv("DP2P_AMD_BDF");
  if (!bdf) { fprintf(stderr, "DP2P_AMD_BDF or bdf argument required\n"); return 10; }
  int lmode = (argc>6)? atoi(argv[6]) : 0;
  unsigned int backoff = (argc>7)? (unsigned)strtoul(argv[7],0,0) : 0;
  unsigned long long warm = (argc>8)? strtoull(argv[8],0,0) : 0;

  int n=0; CK(hipGetDeviceCount(&n)); int dev=-1;
  for(int i=0;i<n;i++){ char bus[96]=""; if(hipDeviceGetPCIBusId(bus,sizeof bus,i)==hipSuccess && busid_match(bus,bdf)){ dev=i; break; } }
  if(dev<0){ printf("pas de %s cote HIP (n=%d)\n", bdf, n); return 10; }
  CK(hipSetDevice(dev));
  printf("AMD_DEV=%d\n", dev); fflush(stdout);

  hipExternalMemoryHandleDesc hd; memset(&hd,0,sizeof hd);
  hd.type = hipExternalMemoryHandleTypeOpaqueFd; hd.handle.fd = fd; hd.size = size;
  hipExternalMemory_t ext;
  CK(hipImportExternalMemory(&ext,&hd));
  hipExternalMemoryBufferDesc bd; memset(&bd,0,sizeof bd); bd.offset=0; bd.size=size;
  unsigned int* dptr=0;
  CK(hipExternalMemoryGetMappedBuffer((void**)&dptr,ext,&bd));

  CK(hipMemset(dptr,0,size));
  CK(hipDeviceSynchronize());

  unsigned long long* ts=0;
  CK(hipMalloc((void**)&ts, (1000000ull+N+2)*sizeof(unsigned long long)));
  CK(hipMemset(ts,0,(1000000ull+N+2)*sizeof(unsigned long long)));

  pingpong_amd_w<<<1,1>>>(dptr, N, deadline, lmode, backoff, ts, warm);
  CK(hipGetLastError());
  printf("READY\n"); fflush(stdout);

  CK(hipDeviceSynchronize());

  unsigned int* host = (unsigned int*)malloc(size);
  CK(hipMemcpy(host,dptr,size,hipMemcpyDeviceToHost));
  printf("AMD_SEQ=%u AMD_ACK=%u AMD_ERR=%u AMD_ST=%u AMD_TOUT=%u AMD_CYCLES=%u\n",
         host[IDX_SEQ], host[IDX_ACK], host[IDX_AERR], host[IDX_AST], host[IDX_ATOUT], host[IDX_ACYC]);
  printf("AMD_SLOTNV=%08x (attendu %08x) AMD_SLOTAMD=%08x (attendu %08x)\n",
         host[IDX_NVPAY+(N&255)], f_nv(N), host[IDX_ADPAY+(N&255)], g_amd(N));
  unsigned long long* hts=(unsigned long long*)malloc((1000000ull+N+2)*8);
  CK(hipMemcpy(hts,ts,(1000000ull+N+2)*8,hipMemcpyDeviceToHost));
  printf("AMD_TSEQ=");
  for (unsigned int j=1;j<=N;++j) printf("%llu ", hts[j]);
  printf("\nAMD_TACK=");
  for (unsigned int j=1;j<=N;++j) printf("%llu ", hts[1000000ull+j]);
  printf("\n");
  fflush(stdout);
  free(hts); free(host); hipFree(ts);
  hipDestroyExternalMemory(ext);
  return 0;
}
