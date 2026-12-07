// Direct tests for the upload-ring decision helpers used by nvn_frames.cpp.
#include <cstdint>
#include <cstdio>
#include "nvn_upload_ring.h"

using nx::nvn::UploadRingDecision;
using nx::nvn::upload_ring_reserve_sync;
using nx::nvn::upload_ring_reserve_pipelined;

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\\n", what); ++failed; }
}

int selftest() {
    uint64_t used = 0, at = UINT64_MAX;
    check(upload_ring_reserve_sync(12, 8, 32, used, &at) == UploadRingDecision::Ring && at == 0 && used == 12,
          "sync first reservation");
    check(upload_ring_reserve_sync(8, 8, 32, used, &at) == UploadRingDecision::Ring && at == 16 && used == 24,
          "sync alignment");
    const uint64_t before = used;
    check(upload_ring_reserve_sync(9, 8, 32, used, &at) == UploadRingDecision::Spill && used == before,
          "sync capacity overflow spills without advancing");
    used = 32;
    check(upload_ring_reserve_sync(1, 2, 32, used, &at) == UploadRingDecision::Spill && used == 32,
          "sync aligned offset past capacity is rejected");
    used = 33;
    check(upload_ring_reserve_sync(1, 1, 32, used, &at) == UploadRingDecision::Spill && used == 33,
          "sync invalid used position is rejected");
    used = UINT64_MAX - 3;
    check(upload_ring_reserve_sync(1, 8, UINT64_MAX, used, &at) == UploadRingDecision::Spill,
          "sync alignment overflow is rejected");

    uint64_t head = 0, tail = 0;
    bool retired = false, waited = false;
    auto no_retire = [&] { return false; };
    auto no_wait = [&] { waited = true; };
    check(upload_ring_reserve_pipelined(12, 4, 16, head, tail, no_retire, no_wait, &at) ==
                  UploadRingDecision::Ring && at == 0 && head == 12 && !waited,
          "pipelined reservation fits without waiting");
    check(upload_ring_reserve_pipelined(8, 4, 16, head, tail, no_retire, no_wait, &at) ==
                  UploadRingDecision::Spill && head == 12 && waited,
          "current un-fenced range is not reclaimed");

    head = 12; tail = 0; waited = false;
    auto retire_one = [&] { if (retired) return false; retired = true; tail = 8; return true; };
    check(upload_ring_reserve_pipelined(8, 4, 16, head, tail, retire_one, no_wait, &at) ==
                  UploadRingDecision::Ring && at == 16 && head == 24 && retired,
          "retired fence advances tail before reuse");

    head = 12; tail = 0; waited = false;
    auto wait_advances_tail = [&] { waited = true; tail = 8; };
    check(upload_ring_reserve_pipelined(8, 4, 16, head, tail, no_retire, wait_advances_tail, &at) ==
                  UploadRingDecision::Ring && at == 16 && head == 24 && waited,
          "waited queued work becomes reusable");

    head = 12; tail = 0; waited = false;
    auto wait_does_not_advance = [&] { waited = true; };
    check(upload_ring_reserve_pipelined(8, 4, 16, head, tail, no_retire, wait_does_not_advance, &at) ==
                  UploadRingDecision::Spill && head == 12 && waited,
          "waiting without a signaled fence spills");
    head = 2; tail = 3;
    check(upload_ring_reserve_pipelined(1, 1, 16, head, tail, no_retire, no_wait) ==
                  UploadRingDecision::Spill,
          "invalid head-tail order is rejected");
    head = 0; tail = 0;
    check(upload_ring_reserve_pipelined(17, 1, 16, head, tail, no_retire, no_wait) ==
                  UploadRingDecision::Spill,
          "allocation larger than ring spills");

    std::printf("upload_ring_test: %s\\n", failed ? "FAILED" : "all passed");
    return failed ? 1 : 0;
}
} // namespace

int main() { return selftest(); }
