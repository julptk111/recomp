// Android memory guard: sample every 100 ms for the first 5 s, then every 2.5 s; persist early samples.
// The low-RAM profile uses a 60% startup ceiling and keeps the 60% limit when Android
// reports at least 512 MB available. Without it, the limit is NX_MEM_LIMIT_GB or 60% of RAM.
//
// What it reads (NX_MEMGUARD, docs/nvn/android-perf/PHASE4.md H0/H1):
//   statm (default)  resident pages from /proc/self/statm: the kernel's counters, no page-table walk. Resident >= Pss,
//                    so the guard stays on the safe side.
//   smaps            Pss from /proc/self/smaps_rollup, as before. That read walks every page-table entry of the
//                    multi-GB guest heap under the mm lock: 38-63 ms on a Galaxy S23, and every mprotect, mmap,
//                    munmap and page fault of the game waits behind it. It was the course's 45-60 ms main-thread
//                    hitch every ~300 ms. Never read it periodically on Android; this mode is for memory studies.
//   ab               alternates smaps and statm every 160 reads (~40 s), for an A/B inside one run.
//   off              no guard.
// Each read is timed; memguard_overlap_ns tells how much of a time window a read covered (the hitch lines).
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <sys/mman.h>
#include <vector>

#include <nx/runtime.h>

#include "platform.h"

namespace nx::plat {

namespace {

uint64_t smaps_pss_bytes() {
    FILE* f = std::fopen("/proc/self/smaps_rollup", "r");
    if (!f) return 0;
    char line[256];
    uint64_t kb = 0;
    while (std::fgets(line, sizeof line, f))
        if (std::strncmp(line, "Pss:", 4) == 0) {
            kb = std::strtoull(line + 4, nullptr, 10);
            break;
        }
    std::fclose(f);
    return kb << 10;
}

uint64_t statm_resident_bytes() {
    FILE* f = std::fopen("/proc/self/statm", "r");
    if (!f) return 0;
    unsigned long long size = 0, resident = 0;
    if (std::fscanf(f, "%llu %llu", &size, &resident) != 2) resident = 0;
    std::fclose(f);
    return uint64_t(resident) * uint64_t(sysconf(_SC_PAGESIZE));
}

// Cheap counters (no page-table walk): VmSwap/RssAnon/RssFile from /proc/self/status, MemAvailable/SwapFree from
// /proc/meminfo. Logged every 30 s next to the resident figure (MEMORY.md item 11).
uint64_t kb_field(const char* path, const char* key) {
    FILE* f = std::fopen(path, "r");
    if (!f) return 0;
    char line[256];
    size_t n = std::strlen(key);
    uint64_t kb = 0;
    while (std::fgets(line, sizeof line, f))
        if (std::strncmp(line, key, n) == 0) {
            kb = std::strtoull(line + n, nullptr, 10);
            break;
        }
    std::fclose(f);
    return kb;
}

struct Read {
    std::atomic<uint64_t> begin{0}, end{0};
};
Read g_reads[16];
std::atomic<uint32_t> g_read_next{0};

struct TrackedBss {
    std::atomic<uint64_t> addr{0};
    std::atomic<uint64_t> size{0};
};
TrackedBss g_tracked_bss[8];
std::atomic<uint32_t> g_tracked_bss_count{0};
std::atomic<uint64_t> g_tracked_heap_addr{0};
std::atomic<uint64_t> g_tracked_heap_size{0};

uint64_t range_resident_bytes(uint64_t addr, uint64_t size) {
    const long page_long = sysconf(_SC_PAGESIZE);
    if (page_long <= 0 || !addr || !size) return 0;
    const uint64_t page = uint64_t(page_long);
    if (addr > UINT64_MAX - size) return 0;
    const uint64_t last = addr + size;
    if (last > UINT64_MAX - (page - 1)) return 0;
    const uint64_t begin = addr & ~(page - 1);
    const uint64_t end = (last + page - 1) & ~(page - 1);
    if (end <= begin) return 0;
    const size_t pages = size_t((end - begin) / page);
    if (!pages || pages > (1u << 20)) return 0;
    try {
        std::vector<unsigned char> residency(pages);
        if (::mincore(reinterpret_cast<void*>(begin), end - begin, residency.data()) != 0) return 0;
        uint64_t total = 0;
        for (unsigned char state : residency)
            if (state & 1) total += page;
        return total;
    } catch (...) {
        return 0;
    }
}

uint64_t tracked_bss_resident_bytes() {
    const uint32_t count = std::min<uint32_t>(g_tracked_bss_count.load(std::memory_order_acquire), 8);
    uint64_t total = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint64_t addr = g_tracked_bss[i].addr.load(std::memory_order_relaxed);
        const uint64_t size = g_tracked_bss[i].size.load(std::memory_order_acquire);
        total += range_resident_bytes(addr, size);
    }
    return total;
}

uint64_t tracked_heap_resident_bytes() {
    const uint64_t addr = g_tracked_heap_addr.load(std::memory_order_relaxed);
    const uint64_t size = g_tracked_heap_size.load(std::memory_order_acquire);
    return range_resident_bytes(addr, size);
}

}  // namespace

void memguard_track_bss(uint64_t addr, uint64_t size) {
    if (!addr || !size) return;
    const uint32_t index = g_tracked_bss_count.fetch_add(1, std::memory_order_acq_rel);
    if (index >= 8) return;
    g_tracked_bss[index].addr.store(addr, std::memory_order_relaxed);
    g_tracked_bss[index].size.store(size, std::memory_order_release);
}

void memguard_track_heap(uint64_t addr, uint64_t size) {
    g_tracked_heap_addr.store(addr, std::memory_order_relaxed);
    g_tracked_heap_size.store(size, std::memory_order_release);
}

uint64_t memguard_overlap_ns(uint64_t from, uint64_t to) {
    uint64_t total = 0;
    for (Read& r : g_reads) {
        uint64_t b = r.begin.load(std::memory_order_relaxed), e = r.end.load(std::memory_order_relaxed);
        if (!e || e <= from || b >= to) continue;
        total += (e < to ? e : to) - (b > from ? b : from);
    }
    return total;
}

void start_memory_guard() {
    const char* e = std::getenv("NX_MEM_LIMIT_GB");
    double ram = double(sysconf(_SC_PHYS_PAGES)) * double(sysconf(_SC_PAGESIZE)) / double(1ull << 30);
    double gb = e ? std::atof(e) : 0.0;
    if (gb <= 0) gb = ram > 0 ? ram * 0.6 : 6.0;
    const bool low_ram_start = [] {
        const char* v = std::getenv("NX_LOW_RAM_START");
        return v && v[0] == '1';
    }();
    int start_seconds = 120;
    if (const char* s = std::getenv("NX_MEM_START_S")) {
        const int n = std::atoi(s);
        if (n > 0) start_seconds = std::clamp(n, 30, 300);
    }
    const uint64_t normal_limit = uint64_t(gb * double(1ull << 30));
    const uint64_t startup_limit = low_ram_start && ram > 0
        ? uint64_t(ram * 0.60 * double(1ull << 30)) : normal_limit;
    const uint64_t final_limit = low_ram_start && ram > 0
        ? uint64_t(ram * 0.60 * double(1ull << 30)) : normal_limit;
    const char* m = std::getenv("NX_MEMGUARD");
    const std::string mode = m ? m : "statm";
    if (mode == "off") {
        log("memory: guard off (NX_MEMGUARD=off)");
        return;
    }
    log("memory: guard at %.1f GB (the phone has %.1f GB), source %s%s",
        double(startup_limit) / double(1ull << 30), ram, mode.c_str(),
        low_ram_start ? " (Low-RAM start enabled)" : "");
    const std::string sample_path = data_root() + "/memory-boot.csv";
    std::thread([startup_limit, final_limit, start_seconds, low_ram_start, mode, sample_path] {
        FILE* sample_file = std::fopen(sample_path.c_str(), "w");
        if (sample_file) {
            std::fprintf(sample_file, "elapsed_ms,resident_mb,VmSize_mb,VmRSS_mb,RssAnon_mb,RssFile_mb,VmSwap_mb,MemAvailable_mb,SwapFree_mb,BssResident_mb,HeapResident_mb\n");
            std::fflush(sample_file);
            ::fsync(::fileno(sample_file));
        }
        uint64_t ticks = 0, peak = 0, read_ns = 0, read_max = 0;
        uint64_t bss_resident_sample = 0, heap_resident_sample = 0;
        uint64_t limit = startup_limit;
        const uint64_t started = monotonic_ns();
        bool startup_done = !low_ram_start;
        bool smaps = mode == "smaps" || mode == "ab";
        bool waiting_for_headroom = false;
        for (;;) {
            const uint64_t before_sample = monotonic_ns() - started;
            const bool rapid_sample = before_sample < 5'000'000'000ull;
            std::this_thread::sleep_for(std::chrono::milliseconds(rapid_sample ? 100 : 2500));
            if (low_ram_start && !startup_done) {
                const uint64_t elapsed = monotonic_ns() - started;
                if (elapsed >= uint64_t(start_seconds) * 1000000000ull) {
                    const uint64_t available = kb_field("/proc/meminfo", "MemAvailable:") << 10;
                    if (available >= (512ull << 20)) {
                        limit = final_limit;
                        startup_done = true;
                        log("memory: Low-RAM start complete after %d s; limit raised to %.2f GB (60%% RAM; MemAvailable %.0f MB)",
                            start_seconds, double(limit) / double(1ull << 30), double(available) / double(1ull << 20));
                    } else if (!waiting_for_headroom) {
                        waiting_for_headroom = true;
                        log("memory: keeping startup ceiling %.2f GB; only %.0f MB system memory available (need 512 MB to raise it)",
                            double(limit) / double(1ull << 30), double(available) / double(1ull << 20));
                    }
                }
            }
            if (mode == "ab" && ticks && ticks % 16 == 0) {
                smaps = !smaps;
                log("memory: guard source %s -> %s", smaps ? "statm" : "smaps", smaps ? "smaps" : "statm");
            }
            Read& r = g_reads[g_read_next.fetch_add(1) % 16];
            uint64_t t0 = monotonic_ns();
            r.end = 0, r.begin = t0;
            uint64_t f = smaps ? smaps_pss_bytes() : statm_resident_bytes();
            uint64_t t1 = monotonic_ns();
            r.end = t1;
            read_ns += t1 - t0, read_max = std::max(read_max, t1 - t0);
            if (f > peak) peak = f;
            ++ticks;
            // mincore samples BSS twice per second and the (multi-GB) guest heap once per second.
            // Unlike smaps, it does not walk every mapping or hold the process mmap lock for a long scan.
            if (ticks % 5 == 0) bss_resident_sample = tracked_bss_resident_bytes();
            if (ticks % 10 == 0) heap_resident_sample = tracked_heap_resident_bytes();
            const uint64_t elapsed_ns = t1 - started;
            const uint64_t vm_size_sample = kb_field("/proc/self/status", "VmSize:") >> 10;
            const uint64_t vm_rss_sample = kb_field("/proc/self/status", "VmRSS:") >> 10;
            const uint64_t anon_sample = kb_field("/proc/self/status", "RssAnon:") >> 10;
            const uint64_t file_sample = kb_field("/proc/self/status", "RssFile:") >> 10;
            const uint64_t swap_sample = kb_field("/proc/self/status", "VmSwap:") >> 10;
            const uint64_t available_sample = kb_field("/proc/meminfo", "MemAvailable:") >> 10;
            const uint64_t swap_free_sample = kb_field("/proc/meminfo", "SwapFree:") >> 10;
            if (sample_file && elapsed_ns <= 5'000'000'000ull) {
                std::fprintf(sample_file, "%llu,%.1f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%.1f,%.1f\n",
                    (unsigned long long)(elapsed_ns / 1'000'000ull),
                    double(f) / 1048576.0,
                    (unsigned long long)vm_size_sample, (unsigned long long)vm_rss_sample,
                    (unsigned long long)anon_sample, (unsigned long long)file_sample,
                    (unsigned long long)swap_sample, (unsigned long long)available_sample,
                    (unsigned long long)swap_free_sample, double(bss_resident_sample) / 1048576.0,
                    double(heap_resident_sample) / 1048576.0);
                std::fflush(sample_file);
                ::fsync(::fileno(sample_file));
            }
            // During Low-RAM startup, log every 2.5 s so a short boot failure still
            // leaves a useful memory timeline in nx.log. After startup, keep 30 s cadence.
            if ((low_ram_start && monotonic_ns() - started < uint64_t(start_seconds) * 1000000000ull) || ticks % 12 == 0) {
                const uint64_t vm_size = vm_size_sample;
                const uint64_t vm_rss = vm_rss_sample;
                const uint64_t anon = anon_sample;
                const uint64_t file = file_sample;
                const uint64_t swapped = swap_sample;
                const uint64_t available = available_sample;
                const uint64_t swap_free = swap_free_sample;
                log("memory: %.2f GB %s (peak %.2f GB, limit %.2f GB), read %.2f ms",
                    double(f) / double(1ull << 30), smaps ? "Pss (smaps)" : "resident (statm)",
                    double(peak) / double(1ull << 30), double(limit) / double(1ull << 30),
                    double(t1 - t0) / 1e6);
                log("memory detail: VmSize %llu MB, VmRSS %llu MB, anon %llu MB, file %llu MB, VmSwap %llu MB | system: MemAvailable %llu MB, SwapFree %llu MB",
                    (unsigned long long)vm_size, (unsigned long long)vm_rss,
                    (unsigned long long)anon, (unsigned long long)file,
                    (unsigned long long)swapped, (unsigned long long)available,
                    (unsigned long long)swap_free);
                read_ns = read_max = 0;
            }
            if (f > limit) {
                log("memory: %.2f GB is over the %.2f GB limit%s: stopping",
                    double(f) / double(1ull << 30), double(limit) / double(1ull << 30),
                    low_ram_start && !startup_done ? " (Low-RAM startup)" : "");
                if (sample_file) {
                    std::fprintf(sample_file, "# guard_exit,%.2f GB over %.2f GB\n",
                        double(f) / double(1ull << 30), double(limit) / double(1ull << 30));
                    std::fflush(sample_file);
                    ::fsync(::fileno(sample_file));
                    std::fclose(sample_file);
                    sample_file = nullptr;
                }
                _exit(3);
            }
        }
    }).detach();
}

}  // namespace nx::plat
