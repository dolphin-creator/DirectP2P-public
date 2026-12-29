// NVIDIA-A2 v2: SM<->SM ping-pong within one NVIDIA GPU, without PCIe.
// Protocole ALTERNÉ strict: A=initiateur pousse mot(i) dans ligne de B puis poll
// sa ligne (ack de B) -> RTT mesuré dans le domaine de A. B=répondeur: poll,
// pousse ack dans la ligne de A. Mot LL 8B (seq:32|payload:32), ligne 64B dédiée
// par sens, poll local. Calibration in-run clock64 vs %globaltimer (ns).
// Env: PP_N, PP_MODE (0 st.release.sys/ld.acquire.sys, 1 st.cg/ld.cg, 2 st.wt/ld.cv),
//      PP_XC (1 = 2 kernels 2 streams), PP_CAP.
#include <cuda_runtime.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <vector>
#include <algorithm>

#define CK(x) do{ auto e=(x); if(e){printf("CUDA err %d line %d\n",(int)e,__LINE__);fflush(stdout);exit(2);} }while(0)

__device__ __forceinline__ unsigned long long gt() {
    unsigned long long t; asm volatile("mov.u64 %0, %%globaltimer;" : "=l"(t)); return t;
}
__device__ __forceinline__ unsigned long long ld_poll(unsigned long long* p, int mode) {
    unsigned long long v;
    if (mode == 0)      asm volatile("ld.global.acquire.sys.u64 %0, [%1];" : "=l"(v) : "l"(p) : "memory");
    else if (mode == 1) asm volatile("ld.global.cg.u64 %0, [%1];"         : "=l"(v) : "l"(p) : "memory");
    else                asm volatile("ld.global.cv.u64 %0, [%1];"         : "=l"(v) : "l"(p) : "memory");
    return v;
}
__device__ __forceinline__ void st_push(unsigned long long* p, unsigned long long v, int mode) {
    if (mode == 0)      asm volatile("st.global.release.sys.u64 [%0], %1;" :: "l"(p), "l"(v) : "memory");
    else if (mode == 1) asm volatile("st.global.cg.u64 [%0], %1;"         :: "l"(p), "l"(v) : "memory");
    else                asm volatile("st.global.wt.u64 [%0], %1;"         :: "l"(p), "l"(v) : "memory");
}

__global__ void pp_spin(unsigned long long cap_cycles) {
    unsigned long long c0 = clock64();
    while (clock64() - c0 < cap_cycles) ;
}

// lineA = flags+0 : ecrite par A, pollée par B. lineB = flags+16 : ecrite par B, pollée par A.
__global__ void pp_kern(unsigned long long* __restrict__ flags,
                        unsigned long long* __restrict__ outA,
                        unsigned long long* __restrict__ outB,
                        unsigned long long* __restrict__ iters,
                        unsigned long long* __restrict__ calib,
                        unsigned long long* __restrict__ perB,
                        int N, int mode, unsigned long long cap,
                        int* __restrict__ st, int role)
{
    if (threadIdx.x) return;
    if (role < 0) role = (blockIdx.x == 0) ? 0 : 1;
    unsigned long long* wline  = flags + (role == 0 ? 0 : 16);   // ligne que JE remplis
    unsigned long long* rline  = flags + (role == 0 ? 16 : 0);   // ligne que je poll
    unsigned long long* out    = (role == 0) ? outA : outB;
    int err = 0, tout = 0;

    unsigned long long c0 = clock64(), g0 = gt();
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
            unsigned int seq = (unsigned)(got >> 32);
            unsigned int pay = (unsigned)(got & 0xFFFFFFFFu);
            if (pay != (0xA5A50000u ^ seq)) { err = (int)seq; break; }
            out[i - 1] = clock64() - w;               // delai de detection
            iters[2 * (i - 1) + 1] = it;
            unsigned long long cur = clock64();
            perB[i - 1] = last ? (cur - last) : 0;    // periode entre arrivees
            last = cur;
            unsigned long long aw = ((unsigned long long)seq << 32) | (0x5A5A0000u ^ seq);
            st_push(wline, aw, mode);                 // ack -> ligne de A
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
                if (got >> 32 >= (unsigned)i) break;  // ack de B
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
    unsigned long long c1 = clock64(), g1 = gt();
    calib[4 * role + 0] = c0; calib[4 * role + 1] = g0;
    calib[4 * role + 2] = c1; calib[4 * role + 3] = g1;
    st[role] = (tout ? 1 : 0) | (err ? (err << 1) : 0);
}

int main() {
    const char* bdf = getenv("DP2P_NV_BDF");
    int N    = getenv("PP_N")    ? atoi(getenv("PP_N"))    : 20000;
    int mode = getenv("PP_MODE") ? atoi(getenv("PP_MODE")) : 0;
    int xc   = getenv("PP_XC")   ? atoi(getenv("PP_XC"))   : 0;
    unsigned long long cap = getenv("PP_CAP") ? strtoull(getenv("PP_CAP"), 0, 0) : 2000000ull;

    int dc = 0; CK(cudaGetDeviceCount(&dc)); int dev = -1; char bus[256] = {0};
    for (int i = 0; i < dc; i++) {
        cudaDeviceGetPCIBusId(bus, sizeof bus, i);
        if (bdf && *bdf && strstr(bus, bdf)) { dev = i; break; }
    }
    if (dev < 0) {
        if (bdf && *bdf) { printf("%s not found on the CUDA device list\n", bdf); return 3; }
        dev = 0;
    }
    CK(cudaSetDevice(dev));
    printf("CUDA dev=%d bus=%s N=%d mode=%d xc=%d\n", dev, bus, N, mode, xc); fflush(stdout);

    unsigned long long *flags, *outA, *outB, *iters, *calib, *perB; int* st;
    CK(cudaMalloc(&flags, 4096)); CK(cudaMemset(flags, 0, 4096));
    CK(cudaMalloc(&outA, (size_t)N * 8)); CK(cudaMalloc(&outB, (size_t)N * 8));
    CK(cudaMalloc(&perB, (size_t)N * 8)); CK(cudaMemset(perB, 0, (size_t)N * 8));
    CK(cudaMalloc(&iters, (size_t)N * 16)); CK(cudaMalloc(&calib, 64)); CK(cudaMemset(calib, 0, 64));
    CK(cudaMalloc(&st, 8)); CK(cudaMemset(st, 0, 8));

    pp_spin<<<1, 1>>>(3500000000ull);          // prewarm ~2 s pour sortir du P8
    CK(cudaDeviceSynchronize());

    cudaStream_t s1, s2;
    CK(cudaStreamCreateWithFlags(&s1, cudaStreamNonBlocking));
    CK(cudaStreamCreateWithFlags(&s2, cudaStreamNonBlocking));

    if (xc) {
        pp_kern<<<1, 64, 0, s1>>>(flags, outA, outB, iters, calib, perB, N, mode, cap, st, 0);
        pp_kern<<<1, 64, 0, s2>>>(flags, outA, outB, iters, calib, perB, N, mode, cap, st, 1);
        CK(cudaStreamSynchronize(s1)); CK(cudaStreamSynchronize(s2));
    } else {
        pp_kern<<<2, 64, 0, s1>>>(flags, outA, outB, iters, calib, perB, N, mode, cap, st, -1);
        CK(cudaStreamSynchronize(s1));
    }

    std::vector<unsigned long long> hA(N), hB(N), hP(N), hIt(2 * N), hCal(8);
    std::vector<int> hst(2);
    CK(cudaMemcpy(hA.data(), outA, (size_t)N * 8, cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(hB.data(), outB, (size_t)N * 8, cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(hP.data(), perB, (size_t)N * 8, cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(hIt.data(), iters, (size_t)N * 16, cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(hCal.data(), calib, 64, cudaMemcpyDeviceToHost));
    CK(cudaMemcpy(hst.data(), st, 8, cudaMemcpyDeviceToHost));

    double cycns0 = (double)(hCal[2] - hCal[0]) / (double)(hCal[3] - hCal[1]);
    double cycns1 = (double)(hCal[6] - hCal[4]) / (double)(hCal[7] - hCal[5]);
    double cycns = 0.5 * (cycns0 + cycns1);

    auto pct = [&](std::vector<unsigned long long> v, double p) -> double {
        std::sort(v.begin(), v.end());
        return (double)v[(size_t)(p * (v.size() - 1))] / cycns;
    };
    double sumA = 0; for (auto x : hA) sumA += x;
    printf("RESULT gpu=%s xc=%d mode=%d N=%d st0=%d st1=%d\n", (bdf&&*bdf)?bdf:"default", xc, mode, N, hst[0], hst[1]);
    printf("clock MHz=%.0f/%.0f wall=%.3f ms\n", cycns0 * 1000, cycns1 * 1000, (double)(hCal[3] - hCal[1]) / 1e6);
    printf("RTT_A ns p1=%.1f p50=%.1f p95=%.1f mean=%.1f\n", pct(hA, 0.01), pct(hA, 0.5), pct(hA, 0.95), sumA / N / cycns);
    printf("detect_B ns p50=%.1f | period_B ns p50=%.1f\n", pct(hB, 0.5), pct(hP, 0.5));
    printf("st0=%d st1=%d\n", hst[0], hst[1]);
    return 0;
}
