// test_dp2p_link_lifecycle.cpp — CPU-only lifecycle regression tests.
// No NVIDIA/AMD device is accessed: Link uses /dev/null and Session uses a fake IoOps.
#include "dp2p_link.hpp"

#include <dirent.h>
#include <linux/ioctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <vector>

namespace {

int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { \
  printf("  ECHEC %s (%s:%d)\n", msg, __FILE__, __LINE__); ++failures; } } while (0)

int count_fds() {
  DIR* d = opendir("/proc/self/fd");
  if (!d) return -1;
  int n = 0;
  while (dirent* e = readdir(d)) if (e->d_name[0] != '.') ++n;
  closedir(d);
  return n;
}

void test_link_dev_null_failures() {
  printf("L1 Link init failure cleanup with /dev/null\n");
  dp2p::LinkParams p;
  p.amdRenderPath = "/dev/null";
  p.amdBdf = "0000:00:00.0";
  p.keepAwake = 0;
  p.partnerBin = nullptr;
  dp2p::Link link;
  const int before = count_fds();
  for (int i = 0; i < 5; ++i) {
    CHECK(link.init(p) == dp2p::Status::IMPORT_FAILED, "GEM create must fail on /dev/null");
  }
  const int after_failures = count_fds();
  link.close();
  const int after_close = count_fds();
  CHECK(after_failures == before, "five failed init calls must not leak fds");
  CHECK(after_close == before, "close must restore the initial fd count");
  printf("  fds_before=%d after_failures=%d after_close=%d\n", before, after_failures, after_close);
  dp2p::LinkParams directMode = p;
  directMode.importMode = 0;
  dp2p::Link directLink;
  CHECK(directLink.init(directMode) == dp2p::Status::INVALID,
        "the GTT facade must reject a Direct VRAM/rBAR request");
}

struct FailureIo : dp2p::IoOps {
  int next_fd = 100;
  int open_calls = 0;
  int fail_open_at = -1;
  bool fail_card_info = false;
  bool fail_root_alloc = false;
  std::vector<int> opened;
  std::vector<int> closed;

  int openFd(const char*) override {
    const int index = open_calls++;
    if (index == fail_open_at) return -1;
    const int fd = next_fd++;
    opened.push_back(fd);
    return fd;
  }
  int closeFd(int fd) override {
    closed.push_back(fd);
    return 0;
  }
  void* mmapFd(int, std::uint64_t) override { return nullptr; }
  int munmapFd(void*, std::uint64_t) override { return 0; }

  int ioctlFd(int, unsigned long req, void* arg) override {
    const unsigned int nr = _IOC_NR(req);
    if (nr == 200) {  // ESC_CARD_INFO
      if (fail_card_info) return -1;
      struct Pci { unsigned int domain; unsigned char bus, slot, fn; unsigned short v, d; };
      struct Card { unsigned char valid; Pci pci; unsigned int gpu_id; unsigned short irq;
                    unsigned long long reg_a, reg_s, fb_a, fb_s; unsigned int minor; char name[10]; };
      struct Arr { Card all[32]; };
      Arr* a = static_cast<Arr*>(arg);
      memset(a, 0, sizeof *a);
      a->all[0].valid = 1;
      a->all[0].gpu_id = 0x1234;
      return 0;
    }
    if (nr == 0x2B && fail_root_alloc) return -1;  // ESC_RM_ALLOC root client
    return 0;
  }
};

void check_all_opened_closed(FailureIo& io) {
  std::vector<int> opened = io.opened;
  std::vector<int> closed = io.closed;
  std::sort(opened.begin(), opened.end());
  std::sort(closed.begin(), closed.end());
  CHECK(opened == closed, "every opened fake fd must be closed exactly once");
}

void run_session_failure(int fail_open_at, bool fail_card_info, bool fail_root_alloc,
                         dp2p::Status expected, const char* label) {
  printf("L2 %s\n", label);
  FailureIo io;
  io.fail_open_at = fail_open_at;
  io.fail_card_info = fail_card_info;
  io.fail_root_alloc = fail_root_alloc;
  dp2p::Session session;
  dp2p::InitParams p;
  p.io = &io;
  p.wantChannels = 1;
  CHECK(session.init(p) == expected, "unexpected Session::init status");
  session.close();
  check_all_opened_closed(io);
}

void test_session_early_failures() {
  run_session_failure(0, false, false, dp2p::Status::NO_DEVICE, "ctl open failure");
  run_session_failure(1, false, false, dp2p::Status::NO_DEVICE, "device open failure");
  run_session_failure(-1, true, false, dp2p::Status::NO_DEVICE, "card-info failure");
  run_session_failure(-1, false, true, dp2p::Status::RM_SETUP_FAILED, "root-client allocation failure");
}

}  // namespace

int main() {
  test_link_dev_null_failures();
  test_session_early_failures();
  if (failures) {
    printf("LINK_LIFECYCLE_TESTS_FAILED=%d\n", failures);
    return 1;
  }
  printf("LINK_LIFECYCLE_TESTS_OK\n");
  return 0;
}
