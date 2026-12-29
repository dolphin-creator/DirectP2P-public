// Minimal CUDA runtime stub for CPU-only keeper lifecycle tests.
#ifndef DP2P_TEST_FAKE_CUDA_RUNTIME_H
#define DP2P_TEST_FAKE_CUDA_RUNTIME_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <mutex>

typedef int cudaError_t;
static const cudaError_t cudaSuccess = 0;
static const cudaError_t cudaErrorMemoryAllocation = 2;
static const cudaError_t cudaErrorInvalidDevice = 10;
typedef enum { cudaMemcpyHostToDevice = 1, cudaMemcpyDeviceToHost = 2 } cudaMemcpyKind;

namespace fake_cuda {
inline std::atomic<int>& live_allocations() { static std::atomic<int> v{0}; return v; }
inline std::atomic<int>& copies() { static std::atomic<int> v{0}; return v; }
inline std::atomic<int>& device_calls() { static std::atomic<int> v{0}; return v; }
inline std::atomic<int>& last_device() { static std::atomic<int> v{-1}; return v; }
inline std::atomic<int>& set_device_error() { static std::atomic<int> v{0}; return v; }
inline std::mutex& mutex() { static std::mutex m; return m; }
inline std::condition_variable& cv() { static std::condition_variable cv; return cv; }
inline void reset() {
  live_allocations().store(0);
  copies().store(0);
  device_calls().store(0);
  last_device().store(-1);
  set_device_error().store(0);
}
}  // namespace fake_cuda

inline cudaError_t cudaSetDevice(int device) {
  fake_cuda::device_calls().fetch_add(1);
  fake_cuda::last_device().store(device);
  return fake_cuda::set_device_error().load() ? cudaErrorInvalidDevice : cudaSuccess;
}

inline cudaError_t cudaFree(void* p) {
  if (p) {
    std::free(p);
    fake_cuda::live_allocations().fetch_sub(1);
  }
  return cudaSuccess;
}
inline cudaError_t cudaFreeHost(void* p) { return cudaFree(p); }
inline cudaError_t cudaMallocHost(void** p, std::size_t n) {
  *p = std::malloc(n);
  if (!*p) return cudaErrorMemoryAllocation;
  fake_cuda::live_allocations().fetch_add(1);
  return cudaSuccess;
}
inline cudaError_t cudaMalloc(void** p, std::size_t n) { return cudaMallocHost(p, n); }
inline cudaError_t cudaMemcpy(void* dst, const void* src, std::size_t n, cudaMemcpyKind) {
  if (!dst || !src) return cudaErrorMemoryAllocation;
  std::memcpy(dst, src, n);
  fake_cuda::copies().fetch_add(1);
  fake_cuda::cv().notify_all();
  return cudaSuccess;
}

#endif
