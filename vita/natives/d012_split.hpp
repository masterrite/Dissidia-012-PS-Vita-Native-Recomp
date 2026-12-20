// d012_split.hpp - one call's independent work shared between the game thread and a worker on another core
// (vita/natives/PLAN_CORES.md). The game thread publishes a job of numbered groups, takes groups itself
// and waits for the last one; the worker takes groups while the job is open. Each group is taken by
// whoever reaches it first (one atomic counter), so with the worker asleep, busy or preempted the game
// thread does every group itself: never slower than the sequential run by more than the counter's cost,
// and nothing waits on a stalled worker.
//
// The worker: one std::thread, made at first use, on core 3 (SCE_KERNEL_CPU_MASK_SYSTEM; the user core 2
// where that is refused), priority 0x70, below audio (0x40, 0x60, 0x61) and file I/O (0x58), which share
// that core. After a job it waits for the next by spinning up to g_spin_micros (the jobs come in bursts during
// the game's update; g_spin_micros), then sleeps on a condition variable; the game thread wakes it only when it sleeps.
// Its FPSCR is set to the game thread's with each job (flush-to-zero and rounding as there).
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#endif

namespace d012 {
[[gnu::weak]] std::atomic<bool> g_anim_split_on{false};   // "Second core: animation" (d012_camera.cpp holds the real one; weak, off, for the tests and the difftest)
}
// The [split] line's counts (PortableKit/host/bench/pmu.cpp prints and clears them each window): 0 calls split,
// 1 their groups, 2 groups the worker took, 3 calls run in order because a channel could call out, 4 because of
// a channel's interpolation type, 5 because too few channels or bones to share.
extern "C" [[gnu::weak]] unsigned int d012_split_counts[6];

namespace d012::split {

struct Job {
    // Runs group `group` on the calling thread; `worker` says which thread (the worker has its own context).
    void (*run)(const void *data, std::uint32_t group, bool worker) = nullptr;
    const void *data = nullptr;
    std::uint32_t groups = 0;
    std::uint32_t fpscr = 0;
};

inline int g_spin_micros = 4000;   // (test 281: 400 in 280, shorter than the gaps between the update's calls)
inline bool g_solo = false;   // (tests: the game thread takes every group)

struct Pool {
    // (each on its own cache line: the worker spins reading `generation` while the game thread takes chunks;
    // sharing a line would move it between the cores at every write)
    alignas(64) Job job;
    alignas(64) std::atomic<std::uint32_t> generation{0};
    alignas(64) std::atomic<std::uint32_t> next{0};
    alignas(64) std::atomic<bool> open{false};
    std::atomic<std::uint32_t> users{0};
    alignas(64) std::atomic<bool> sleeping{false};
    std::atomic<std::uint32_t> worker_groups{0};   // (tests)
    std::atomic<std::uint32_t> jobs{0};
    std::mutex lock;
    std::condition_variable wake;
    bool started = false;
};

inline Pool &pool() {
    static Pool &p = *new Pool;   // (aligned new: C++17)   // (never destroyed: the worker may be waiting on it at exit)
    return p;
}

inline void tally(int which, unsigned int n = 1u) {
    if (d012_split_counts != nullptr) __atomic_fetch_add(&d012_split_counts[which], n, __ATOMIC_RELAXED);
}

inline std::uint32_t read_fpscr() {
#if defined(__arm__)
    std::uint32_t v;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(v));
    return v;
#else
    return 0u;
#endif
}
inline void write_fpscr([[maybe_unused]] std::uint32_t v) {
#if defined(__arm__)
    __asm__ volatile("vmsr fpscr, %0" : : "r"(v));
#endif
}

// Takes and runs groups until none is left, a chunk at a time (test 281: test 280 took one group at a time,
// about 54 a call, each with two atomic operations on lines both cores write; on the Vita those cost more
// than the small groups saved). The caller holds a place in `users`. The game thread knows all groups are
// done when no worker is inside (`users`), so there is no count of finished groups.
inline std::uint32_t chunk_size(std::uint32_t groups) { return groups < 16u ? 2u : groups / 8u; }
inline void take_groups(Pool &p, bool worker) {
    const Job job = p.job;
    const std::uint32_t k = chunk_size(job.groups);
    std::uint32_t taken = 0;
    for (;;) {
        const std::uint32_t g = p.next.fetch_add(k, std::memory_order_relaxed);
        if (g >= job.groups) break;
        const std::uint32_t end = g + k < job.groups ? g + k : job.groups;
        for (std::uint32_t i = g; i < end; ++i) job.run(job.data, i, worker);
        taken += end - g;
    }
    if (worker && taken != 0u) {
        p.worker_groups.fetch_add(taken, std::memory_order_relaxed);
        tally(2, taken);
    }
}

inline void worker_main() {
#if defined(__vita__)
    if (sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_SYSTEM) < 0)
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    sceKernelChangeThreadPriority(0, 0x70);
#endif
    Pool &p = pool();
    std::uint32_t seen = p.generation.load(std::memory_order_acquire);
    for (;;) {
        // Wait for a new job: spin a while, then sleep.
        const auto spin_until = std::chrono::steady_clock::now() + std::chrono::microseconds(g_spin_micros);
        while (p.generation.load(std::memory_order_acquire) == seen) {
            if (std::chrono::steady_clock::now() < spin_until) continue;
            std::unique_lock guard(p.lock);
            p.sleeping.store(true, std::memory_order_seq_cst);
            p.wake.wait(guard, [&] { return p.generation.load(std::memory_order_acquire) != seen; });
            p.sleeping.store(false, std::memory_order_relaxed);
        }
        seen = p.generation.load(std::memory_order_acquire);
        p.users.fetch_add(1u, std::memory_order_seq_cst);
        if (p.open.load(std::memory_order_seq_cst) && !g_solo) {
            write_fpscr(p.job.fpscr);
            take_groups(p, true);
        }
        p.users.fetch_sub(1u, std::memory_order_seq_cst);
    }
}

// Runs the job's groups on the game thread and the worker; returns when all are done (memory written by the
// worker visible here).
inline void run(const Job &job) {
    Pool &p = pool();
    if (!p.started) {
        p.started = true;
        std::thread(worker_main).detach();
    }
    p.job = job;
    p.job.fpscr = read_fpscr();
    p.next.store(0u, std::memory_order_relaxed);
    p.open.store(true, std::memory_order_seq_cst);
    p.generation.fetch_add(1u, std::memory_order_release);
    p.jobs.fetch_add(1u, std::memory_order_relaxed);
    tally(0);
    tally(1, job.groups);
    if (p.sleeping.load(std::memory_order_seq_cst)) {
        std::lock_guard guard(p.lock);
        p.wake.notify_one();
    }
    take_groups(p, false);
    // Every group is taken; close the job (a worker that comes late sees it closed) and wait for a worker
    // still inside: when none is, all groups are done and their writes visible here.
    p.open.store(false, std::memory_order_seq_cst);
    while (p.users.load(std::memory_order_seq_cst) != 0u) {
    }
}

}  // namespace d012::split
