// AMD-A1 v2: CU<->CU ping-pong within one AMD GPU, without PCIe.
// Protocole ALTERNÉ: A=initiateur: pousse mot(i) ds ligne de B, poll sa ligne
// (ack B) -> RTT domaine A. B=répondeur: poll, pousse ack ds ligne de A.
// Mot LL 8B (seq:32|payload:32), 1 ligne 128B par sens, poll local (VRAM locale).
// Calibration cycles->ns: page TSC hote lue par GPU en debut/fin (pente in-run).
// Env: PP_N, PP_MODE (0 __atomic ACQ/REL, 1 volatile, 2 nontemporal, 3 atomicExch),
//      PP_XC (1 = 2 kernels 2 streams), PP_CAP.
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <x86intrin.h>
#include <time.h>
#include <atomic>
#include <thread>

#define CK(x) do{ auto e=(x); if(e){printf("HIP err %d line %d\n",(int)e,__LINE__);fflush(stdout);exit(2);} }while(0)

__global__ void pp_spin(unsigned long long cap_cycles) {
    unsigned long long c0 = clock64();
    while (clock64() - c0 < cap_cycles) ;
}

__device__ __forceinline__ unsigned long long ld_poll(unsigned long long* p, int mode) {
    if (mode == 1)      return *(volatile unsigned long long*)p;
    if (mode == 2)      return __builtin_nontemporal_load(p);
    if (mode == 3)      return atomicExch(p, *p);
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
__device__ __forceinline__ void st_push(unsigned long long* p, unsigned long long v, int mode) {
    if (mode == 1)      *(volatile unsigned long long*)p = v;
    else if (mode == 2) __builtin_nontemporal_store(v, p);
    else if (mode == 3) atomicExch(p, v);
    else                __atomic_store_n(p, v, __ATOMIC_RELEASE);
}

// lineA = flags+0 : remplie par A, pollée par B. lineB = flags+16 : remplie par B, pollée par A.
__global__ void pp_kern(unsigned long long* __restrict__ flags,
                        unsigned long long* __restrict__ outA,
                        unsigned long long* __restrict__ outB,
                        unsigned long long* __restrict__ iters,
                        unsigned long long* __restrict__ calib,
                        unsigned long long* __restrict__ perB,
                        volatile unsigned long long* __restrict__ tscp,
                        int N, int mode, unsigned long long cap,
                        int* __restrict__ st, int role)
{
    if (threadIdx.x) return;
    if (role < 0) role = (blockIdx.x == 0) ? 0 : 1;
    unsigned long long* wline = flags + (role == 0 ? 0 : 16);
    unsigned long long* rline = flags + (role == 0 ? 16 : 0);
    unsigned long long* out   = (role == 0) ? outA : outB;
    int err = 0, tout = 0;

    unsigned long long c0 = clock64();
    unsigned long long t0 = *tscp;                    // PCIe read 1x
    if (role == 1) {
        unsigned long long last = 0;
        for (int i = 1; i <= N; i++) {
            unsigned long long got = 0, it = 0, w = clock64();
            while (1) {
                got = ld_poll(rline, mode);
                it++;
                if (got >> 32 >= (unsigned)i) break;
                if (clock64() - w > cap) { tout = 1; break; }
            }
            if (tout) break;
            unsigned int seq = (unsigned)(got >> 32), pay = (unsigned)(got & 0xFFFFFFFFu);
            if (pay != (0xA5A50000u ^ seq)) { err = (int)seq; break; }
            out[i - 1] = clock64() - w;               // delai de detection (domaine local)
            iters[2 * (i - 1) + 1] = it;
            unsigned long long cur = clock64();
            perB[i - 1] = last ? (cur - last) : 0;    // periode entre arrivees
            last = cur;
            unsigned long long aw = ((unsigned long long)seq << 32) | (0x5A5A0000u ^ seq);
            st_push(wline, aw, mode);
        }
    } else {
        for (int i = 1; i <= N; i++) {
            unsigned long long word = ((unsigned long long)(unsigned)i << 32) | (0xA5A50000u ^ (unsigned)i);
            unsigned long long w = clock64();
            st_push(wline, word, mode);
            unsigned long long got = 0, it = 0;
            while (1) {
                got = ld_poll(rline, mode);
                it++;
                if (got >> 32 >= (unsigned)i) break;
                if (clock64() - w > cap) { tout = 1; break; }
            }
            if (tout) break;
            unsigned long long r = clock64();
            out[i - 1] = r - w;                       // RTT domaine A
            iters[2 * (i - 1)] = it;
            unsigned int seq = (unsigned)(got >> 32), pay = (unsigned)(got & 0xFFFFFFFFu);
            if (pay != (0x5A5A0000u ^ seq)) { err = (int)seq; break; }
        }
    }
    unsigned long long c1 = clock64();
    unsigned long long t1 = *tscp;
    calib[4 * role + 0] = c0; calib[4 * role + 1] = t0;
    calib[4 * role + 2] = c1; calib[4 * role + 3] = t1;
    st[role] = (tout ? 1 : 0) | (err ? (err << 1) : 0);
}

static inline double tsc_hz_calib() {
    struct timespec a, b; unsigned long long ta, tb;
    clock_gettime(CLOCK_MONOTONIC, &a); ta = __rdtsc();
    double ns_a = a.tv_sec * 1e9 + a.tv_nsec;
    do { clock_gettime(CLOCK_MONOTONIC, &b); }
    while ((b.tv_sec * 1e9 + b.tv_nsec) - ns_a < 3e8);
    tb = __rdtsc();
    double dt = (b.tv_sec * 1e9 + b.tv_nsec) - ns_a;
    return (double)(tb - ta) / dt;
}

int main() {
    const char* bdf = getenv("DP2P_AMD_BDF");
    if (!bdf || !*bdf) { fprintf(stderr, "Set DP2P_AMD_BDF before running this bench\n"); return 2; }
    int N    = getenv("PP_N")    ? atoi(getenv("PP_N"))    : 20000;
    int mode = getenv("PP_MODE") ? atoi(getenv("PP_MODE")) : 0;
    int xc   = getenv("PP_XC")   ? atoi(getenv("PP_XC"))   : 0;
    unsigned long long cap = getenv("PP_CAP") ? strtoull(getenv("PP_CAP"), 0, 0) : 3000000ull;

    int dc = 0; CK(hipGetDeviceCount(&dc)); int dev = -1;
    for (int i = 0; i < dc; i++) {
        char bus[96] = {0};
        if (hipDeviceGetPCIBusId(bus, sizeof bus, i) == 0 && strstr(bus, bdf)) { dev = i; break; }
    }
    if (dev < 0) { printf("%s not found on the HIP device list (dc=%d)\n", bdf, dc); return 3; }
    CK(hipSetDevice(dev));
    double tschz = tsc_hz_calib();

    unsigned long long *flags, *outA, *outB, *iters, *calib, *perB; int* st;
    CK(hipMalloc(&flags, 4096)); CK(hipMemset(flags, 0, 4096));
    CK(hipMalloc(&outA, (size_t)N * 8)); CK(hipMalloc(&outB, (size_t)N * 8));
    CK(hipMalloc(&perB, (size_t)N * 8)); CK(hipMemset(perB, 0, (size_t)N * 8));
    CK(hipMalloc(&iters, (size_t)N * 16)); CK(hipMalloc(&calib, 64)); CK(hipMemset(calib, 0, 64));
    CK(hipMalloc(&st, 8)); CK(hipMemset(st, 0, 8));

    volatile unsigned long long *tscp_h;
    CK(hipHostMalloc((void**)&tscp_h, 64, hipHostMallocMapped));
    *tscp_h = __rdtsc();

    pp_spin<<<1, 1>>>(3000000000ull);                 // prewarm DPM
    CK(hipDeviceSynchronize());

    std::atomic<bool> stop{false};
    std::thread upd([&]{ while (!stop.load()) { *tscp_h = __rdtsc(); _mm_pause(); } });

    hipStream_t s1, s2;
    CK(hipStreamCreateWithFlags(&s1, hipStreamNonBlocking));
    CK(hipStreamCreateWithFlags(&s2, hipStreamNonBlocking));

    if (xc) {
        pp_kern<<<1, 64, 0, s1>>>(flags, outA, outB, iters, calib, perB, tscp_h, N, mode, cap, st, 0);
        pp_kern<<<1, 64, 0, s2>>>(flags, outA, outB, iters, calib, perB, tscp_h, N, mode, cap, st, 1);
        CK(hipStreamSynchronize(s1)); CK(hipStreamSynchronize(s2));
    } else {
        pp_kern<<<2, 64, 0, s1>>>(flags, outA, outB, iters, calib, perB, tscp_h, N, mode, cap, st, -1);
        CK(hipStreamSynchronize(s1));
    }
    stop = true; upd.join();

    std::vector<unsigned long long> hA(N), hB(N), hP(N), hIt(2 * N), hCal(8);
    std::vector<int> hst(2);
    CK(hipMemcpy(hA.data(), outA, (size_t)N * 8, hipMemcpyDeviceToHost));
    CK(hipMemcpy(hB.data(), outB, (size_t)N * 8, hipMemcpyDeviceToHost));
    CK(hipMemcpy(hP.data(), perB, (size_t)N * 8, hipMemcpyDeviceToHost));
    CK(hipMemcpy(hIt.data(), iters, (size_t)N * 16, hipMemcpyDeviceToHost));
    CK(hipMemcpy(hCal.data(), calib, 64, hipMemcpyDeviceToHost));
    CK(hipMemcpy(hst.data(), st, 8, hipMemcpyDeviceToHost));

    double cycns0 = (double)(hCal[2] - hCal[0]) / ((double)(hCal[3] - hCal[1]) / tschz);
    double cycns1 = (double)(hCal[6] - hCal[4]) / ((double)(hCal[7] - hCal[5]) / tschz);
    double cycns = 0.5 * (cycns0 + cycns1);

    auto pct = [&](std::vector<unsigned long long> v, double p) -> double {
        std::sort(v.begin(), v.end());
        return (double)v[(size_t)(p * (v.size() - 1))] / cycns;
    };
    double sumA = 0, sumI = 0; for (auto x : hA) sumA += x; for (auto x : hIt) sumI += x;
    printf("RESULT gpu=%s xc=%d mode=%d N=%d st0=%d st1=%d\n", bdf, xc, mode, N, hst[0], hst[1]);
    printf("clock MHz=%.0f/%.0f wall=%.3f ms (tsc_hz=%.3f/ns)\n", cycns0 * 1000, cycns1 * 1000,
           (double)(hCal[3] - hCal[1]) / tschz / 1e6, tschz);
    printf("RTT_A ns p1=%.1f p50=%.1f p95=%.1f mean=%.1f\n", pct(hA, 0.01), pct(hA, 0.5), pct(hA, 0.95), sumA / N / cycns);
    printf("detect_B ns p50=%.1f | period_B ns p50=%.1f\n", pct(hB, 0.5), pct(hP, 0.5));
    printf("poll_iters mean=%.2f max=%llu\n", sumI / (2.0 * N), *std::max_element(hIt.begin(), hIt.end()));
    return 0;
}
