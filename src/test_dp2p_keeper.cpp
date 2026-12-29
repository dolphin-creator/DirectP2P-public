// test_dp2p_keeper.cpp — CPU-only keeper lifecycle regression tests.
// Build with DP2P_KEEPER and tests/fake_cuda/cuda_runtime.h; no CUDA/GPU is used.
#include "dp2p_link.hpp"
#include <cuda_runtime.h>

#include <chrono>
#include <cstdio>
#include <mutex>

namespace {
int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { \
  printf("  ECHEC %s (%s:%d)\n", msg, __FILE__, __LINE__); ++failures; } } while (0)

void test_double_start_and_stop() {
  printf("K1 keeper double start and idempotent stop\n");
  fake_cuda::reset();
  {
    dp2p::Link link;
    CHECK(link.keeperStart() == dp2p::Status::OK, "keeper start must succeed with fake CUDA");
    std::unique_lock<std::mutex> lock(fake_cuda::mutex());
    const bool started = fake_cuda::cv().wait_for(lock, std::chrono::seconds(2), [] {
      return fake_cuda::copies().load() > 0;
    });
    lock.unlock();
    CHECK(started, "keeper thread must perform a copy");
    CHECK(link.keeperStart() == dp2p::Status::OK, "keeper start must succeed with fake CUDA");  // must not terminate on a joinable thread
    link.keeperStop();
    link.keeperStop();
    CHECK(fake_cuda::live_allocations().load() == 0, "keeper allocations must be freed");
  }
}

void test_failure_cleanup() {
  printf("K2 keeper cleanup after repeated init failures\n");
  fake_cuda::reset();
  {
    dp2p::LinkParams p;
    p.amdRenderPath = "/dev/null";
    p.amdBdf = "0000:00:00.0";
    p.keepAwake = 1;
    p.partnerBin = nullptr;
    dp2p::Link link;
    for (int i = 0; i < 5; ++i) {
      CHECK(link.init(p) == dp2p::Status::IMPORT_FAILED, "GEM create must fail on /dev/null");
    }
    link.close();
    CHECK(fake_cuda::live_allocations().load() == 0,
          "failed init calls must stop the keeper and free its allocations");
  }
  CHECK(fake_cuda::live_allocations().load() == 0, "destructor must remain idempotent");
}
void test_device_selection_and_error() {
  printf("K3 CUDA device selection and startup error propagation\n");
  fake_cuda::reset();
  {
    dp2p::LinkParams p;
    p.amdRenderPath = "/dev/null";
    p.amdBdf = "0000:00:00.0";
    p.keepAwake = 1;
    p.cudaDevice = 3;
    dp2p::Link link;
    CHECK(link.init(p) == dp2p::Status::IMPORT_FAILED, "GEM failure after keeper startup");
    CHECK(fake_cuda::last_device().load() == 3, "keeper must use its explicit CUDA ordinal");
    CHECK(fake_cuda::device_calls().load() == 1, "cudaSetDevice must be called once");
    CHECK(fake_cuda::live_allocations().load() == 0, "failed init must free keeper allocations");
  }

  fake_cuda::reset();
  fake_cuda::set_device_error().store(1);
  {
    dp2p::LinkParams p;
    p.amdRenderPath = "/dev/null";
    p.amdBdf = "0000:00:00.0";
    p.keepAwake = 1;
    p.cudaDevice = 2;
    dp2p::Link link;
    CHECK(link.init(p) == dp2p::Status::RM_SETUP_FAILED,
          "cudaSetDevice failure must abort init");
    CHECK(fake_cuda::live_allocations().load() == 0, "startup failure must not leak allocations");
  }
}
}  // namespace

int main() {
  test_double_start_and_stop();
  test_failure_cleanup();
  test_device_selection_and_error();
  if (failures) {
    printf("KEEPER_LIFECYCLE_TESTS_FAILED=%d\n", failures);
    return 1;
  }
  printf("KEEPER_LIFECYCLE_TESTS_OK\n");
  return 0;
}
