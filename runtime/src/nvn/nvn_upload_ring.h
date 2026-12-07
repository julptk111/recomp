#pragma once

#include <cstdint>

namespace nx::nvn {

enum class UploadRingDecision : uint8_t {
    Ring,
    Spill,
    Failed,
};

inline uint64_t upload_ring_align(uint64_t value, uint64_t align) {
    if (!align) align = 1;
    const uint64_t aligned = (value + align - 1) & ~(align - 1);
    return aligned < value ? UINT64_MAX : aligned;
}

inline UploadRingDecision upload_ring_reserve_sync(uint64_t size, uint64_t align, uint64_t capacity,
                                                   uint64_t& used, uint64_t* reserved_at = nullptr) {
    if (!capacity || used > capacity) return UploadRingDecision::Spill;
    const uint64_t at = upload_ring_align(used, align);
    if (at == UINT64_MAX || at > capacity || size > capacity - at) return UploadRingDecision::Spill;
    if (reserved_at) *reserved_at = at;
    used = at + size;
    return UploadRingDecision::Ring;
}

template <typename RetireFn, typename WaitCurrentFn>
UploadRingDecision upload_ring_reserve_pipelined(uint64_t size, uint64_t align, uint64_t capacity,
                                                 uint64_t& head, uint64_t& tail, RetireFn&& retire_oldest,
                                                 WaitCurrentFn&& wait_current, uint64_t* reserved_at = nullptr) {
    if (!capacity || size > capacity || head < tail) return UploadRingDecision::Spill;

    uint64_t at = upload_ring_align(head, align);
    if (at == UINT64_MAX) return UploadRingDecision::Spill;
    const uint64_t in_lap = at % capacity;
    if (size > capacity - in_lap) {
        const uint64_t next = at + (capacity - in_lap);
        if (next < at) return UploadRingDecision::Spill;
        at = next;
    }

    for (;;) {
        const uint64_t limit = tail + capacity;
        if (limit < tail) return UploadRingDecision::Spill;
        if (at <= limit && size <= limit - at) {
            const uint64_t end = at + size;
            if (end < at) return UploadRingDecision::Spill;
            if (reserved_at) *reserved_at = at;
            head = end;
            return UploadRingDecision::Ring;
        }

        if (retire_oldest()) continue;

        // Waiting for queued parts of the current submit is allowed, but the currently-recorded
        // part has no fence yet. Never reclaim its ring range here; spill or fail instead.
        wait_current();
        const uint64_t after_wait_limit = tail + capacity;
        if (after_wait_limit >= tail && at <= after_wait_limit && size <= after_wait_limit - at) {
            const uint64_t end = at + size;
            if (end < at) return UploadRingDecision::Spill;
            if (reserved_at) *reserved_at = at;
            head = end;
            return UploadRingDecision::Ring;
        }
        return UploadRingDecision::Spill;
    }
}

}  // namespace nx::nvn
