#include <set>
#include <algorithm>
// difftest: runs two generations of the same recompiled game functions on the
// same random machine states and compares everything they do.
//
//   difftest A.so B.so [options]      (see usage() or README.md)
//
// For each function both libraries hold (by guest address), and for each
// trial: the same registers and the same RAM go in; both generations run;
// then every register, every byte of RAM, and every call they made on the way
// (where to, and the whole register file at that moment) must be the same.
//
// A call out of the function is not followed: the harness answers it as a
// callee would, deterministically and the same way for both sides. It
// overwrites the caller-saved registers, returns a value in v0/v1, may store
// v0 where a0 points, and leaves s0-s7, gp, sp, fp and ra as they were (the
// ABI the generated code may rely on). So a generation that forgets to store
// a register back before a call, or to reload one after, shows up at that call
// or at the end.
//
// RAM writes are found with page protection, so a trial compares and restores
// only the pages either side wrote. A function that never returns is stopped
// by a CPU-time timer; one that crashes is caught. Both are fine as long as
// both sides do the same.

#include "psprecomp/allegrex_context.hpp"
#include "psprecomp/corpus_abi.hpp"

#include <dlfcn.h>
#include <setjmp.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <bit>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <tuple>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using psprecomp::AllegrexContext;
using psprecomp::CorpusEntryFunction;
using psprecomp::CorpusFunction;
using psprecomp::CorpusHostApi;
using psprecomp::CorpusRuntime;
using psprecomp::RuntimeExecutionContextToken;

namespace {

constexpr std::uint32_t kRamSize = 64u << 20u;  // as PSPRECOMP_AOT_RAM_MASK 0x03FFFFFF
constexpr std::uint32_t kRamBase = 0x08000000u;
constexpr std::uint32_t kPage = 4096u;
constexpr std::uint32_t kPages = kRamSize / kPage;
// A masked 16- or 32-bit access at RAM's last bytes reaches a little past it
// (the port's RAM buffer has room after it too).
constexpr std::uint32_t kRamSlack = kPage;
constexpr std::uint32_t kRamGuard = 64u * 1024u;
constexpr std::uint32_t kReturnSentinel = 0x08000010u;  // ra on entry: no function lives there
// Where random pointers point: the game's part of user RAM.
constexpr std::uint32_t kPointerLow = 0x08800000u, kPointerHigh = 0x0A000000u;

// ---- options --------------------------------------------------------------
struct Options {
    std::uint64_t seed = 1;
    unsigned trials = 16;
    unsigned first_trial = 0;
    unsigned timeout_ms = 50;
    unsigned max_events = 200;
    unsigned stop_after = 20;  // differing functions reported before stopping
    bool all_entries = false;
    bool nan_exact = false;
    // --abi: compare only what callers and callees can see under the PSP's
    // calling convention (for hand-written rewrites, which compute results, not
    // the guest's scratch values): at the return v0, v1, s0-s7, gp, sp, fp, pc and
    // f20-f31; at each call the arguments a0-a3, t0-t3 (the EABI's eight),
    // f12-f19, and sp, ra, gp; RAM except below the stack pointer at entry
    // (the dead frame); v0 and v1 at the return as well (a result, or a tail
    // caller's result).
    bool abi = false;
    bool abi_vfpu = false;  // --abi-vfpu: with --abi, also the VFPU, its control registers and the FPU condition at the return
    // --fail-call ADDRESS: on side B, the first call through the runtime to ADDRESS fails (as at the
    // chain's depth limit, or a thread switch): the function under test must hand over a state from
    // which the generated code finishes the job. The harness then dispatches as the runtime does --
    // the pending call answered as side A's was (or run, in chain mode, if the library has it), then
    // the generated code resumed at the return label -- until control is back at the caller.
    std::uint32_t fail_call = 0u;
    bool quiet = false;
    bool list_events = false;  // --events
    bool chain = true;
    unsigned chain_depth = 64;
    std::optional<std::uint32_t> only;
    std::uint32_t from = 0u, to = 0xFFFFFFFFu;
    std::size_t limit = 0;  // functions, 0 = all
    std::string ram_file;
    std::uint32_t ram_file_address = kRamBase;
    // --state FILE: a state captured at a function's entry:
    // its registers start every trial (ra the harness's), its RAM is the RAM; --only is its function.
    std::string state_file;
    // --time N (with --state): after the comparison, each side runs the function N times from the state
    // (RAM restored each time, no page tracking) and reports its time a run: rewrite against generated.
    unsigned time_runs = 0;
} g_opt;

// (--state) The captured registers, in the file's order: gpr[32], hi, lo, pc, fpr[32], fcr31, vfpu[128],
// vfpu_ctrl[16].
std::optional<AllegrexContext> g_state;

// ---- deterministic randomness --------------------------------------------
std::uint64_t mix64(std::uint64_t x) {
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
    x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31u);
}
struct Rng {
    std::uint64_t s;
    std::uint64_t next() { return s = mix64(s); }
    std::uint32_t u32() { return static_cast<std::uint32_t>(next() >> 16u); }
    std::uint32_t below(std::uint32_t n) { return static_cast<std::uint32_t>((next() >> 16u) % n); }
    float real(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(u32() >> 8u) / 16777216.0f; }
};

// A value a guest register or memory word plausibly holds.
std::uint32_t plausible_word(Rng &r) {
    const std::uint32_t kind = r.below(100);
    if (kind < 40) return kPointerLow + (r.below(kPointerHigh - kPointerLow) & ~3u);
    if (kind < 60) return r.below(256);
    if (kind < 75) return std::bit_cast<std::uint32_t>(r.real(-100.0f, 100.0f));
    if (kind < 80) return 0u;
    return r.u32();
}
float plausible_float(Rng &r) {
    const std::uint32_t kind = r.below(100);
    if (kind < 70) return r.real(-1000.0f, 1000.0f);
    if (kind < 85) return r.real(-1.0f, 1.0f);
    if (kind < 92) return 0.0f;
    if (kind < 94) return -0.0f;
    if (kind < 96) return INFINITY;
    if (kind < 98) return std::bit_cast<float>(0x7FC00000u);  // NaN
    return std::bit_cast<float>(r.u32());
}

// ---- one generation ------------------------------------------------------
struct Event {
    enum Kind : std::uint8_t { Call, Unit, Unsupported, Overflow, Extra, Unlabelled } kind;
    std::uint32_t pc;      // target, or the instruction's address
    std::uint32_t detail;  // instruction word, unit index
    AllegrexContext ctx;   // the whole register file at that moment
};

enum class Outcome { Returned, Timeout, Crash, Exception, EventLimit, NotComparable };
const char *outcome_name(Outcome o) {
    switch (o) {
    case Outcome::Returned: return "returned";
    case Outcome::Timeout: return "did not return (timeout)";
    case Outcome::Crash: return "crashed";
    case Outcome::Exception: return "threw";
    case Outcome::EventLimit: return "made too many calls";
    case Outcome::NotComparable: return "left by a jump the harness cannot answer";
    }
    return "?";
}

struct Side {
    std::string path;
    void *library = nullptr;
    void *runtime = nullptr;
    int (*call)(void *, void *, AllegrexContext *) = nullptr;
    void (*chain)(void *, const void *const *, std::uint32_t, std::uint32_t, std::uint32_t) = nullptr;
    std::vector<const void *> chain_table;
    void (*reset)(void *) = nullptr;
    void (*where)(void *, std::uint32_t *, std::uint32_t *) = nullptr;
    std::uint8_t *ram = nullptr;
    // address -> (function, name); and each function's first address (its start)
    std::unordered_map<std::uint32_t, std::pair<void *, std::string>> entries;
    bool failed_once = false;      // (--fail-call: the call already failed in this run)
    bool handover_pending = false; // (and its callee not yet answered)
    std::unordered_map<void *, std::uint32_t> start_of;
    // per trial
    std::vector<Event> events;
    bool stopped = false;
    std::uint32_t calls = 0;
    std::vector<std::uint32_t> dirty;
    std::vector<std::uint8_t> dirty_bit;
};
Side g_side[2];
volatile int g_active = -1;
sigjmp_buf g_jump;

Side &side_of(const CorpusRuntime &rt) {
    return &rt == g_side[0].runtime ? g_side[0] : g_side[1];
}

std::set<std::uint32_t> g_ignore_calls;
void leave(Outcome why);

void record(Side &s, Event::Kind kind, std::uint32_t pc, std::uint32_t detail, const AllegrexContext &ctx) {
    if (s.events.size() >= g_opt.max_events) leave(Outcome::EventLimit);
    s.events.push_back(Event{kind, pc, detail, ctx});
}

// --call-args ADDRESS=N: the callee at ADDRESS reads only a0..a(N-1) (checked by hand: it writes
// the others before reading them); --abi compares just those at calls to it.
std::map<std::uint32_t, int> g_call_args;

// The callee's answer: the same function of (where, how many calls so far,
// a0-a3, sp) for both sides.
void answer_call(Side &s, AllegrexContext &ctx, std::uint32_t target) {
    std::uint64_t h = mix64(target ^ (static_cast<std::uint64_t>(++s.calls) << 32u));
    // (only the arguments the callee reads: --call-args)
    const auto args = g_call_args.find(target);
    const int read = args != g_call_args.end() ? args->second : 4;
    for (const int r : {4, 5, 6, 7, 29})
        if (r == 29 || r - 4 < read) h = mix64(h ^ ctx.gpr[r]);
    Rng r{h};
    const std::uint32_t a0 = ctx.gpr[4];
    ctx.gpr[2] = plausible_word(r);
    ctx.gpr[3] = r.u32();
    for (const int reg : {1, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 24, 25}) ctx.gpr[reg] = plausible_word(r);
    ctx.hi = r.u32();
    ctx.lo = r.u32();
    for (int f = 0; f < 20; ++f) ctx.fpr[f] = plausible_float(r);
    // A callee that writes through its first argument: what the caller loads
    // from there after the call must come from memory, not from before.
    if (r.below(2) == 0 && a0 >= kPointerLow && a0 < kPointerHigh && (a0 & 3u) == 0u)
        psprecomp::AotFastView::write_le32(s.ram + (a0 & (kRamSize - 1u)), ctx.gpr[2]);
    ctx.pc = ctx.gpr[31];
}

// ---- signals: RAM write tracking, timeouts, crashes ------------------------
volatile Outcome g_why = Outcome::Returned;
// Inside the harness's own code (a host API call): a timeout waits until it
// is back in generated code, so that no bookkeeping is left half done.
volatile sig_atomic_t g_in_harness = 0;
volatile sig_atomic_t g_timeout_pending = 0;
volatile int g_crash_signal = 0;
const void *volatile g_crash_address = nullptr;

void leave(Outcome why) {
    g_why = why;
    g_in_harness = 0;
    g_timeout_pending = 0;
    siglongjmp(g_jump, 1);
}

void on_fault(int sig, siginfo_t *info, void *) {
    if (sig == SIGSEGV && g_active >= 0) {
        const auto *at = static_cast<const std::uint8_t *>(info->si_addr);
        for (Side &s : g_side) {
            if (s.ram == nullptr || at < s.ram || at >= s.ram + kRamSize) continue;
            const std::uint32_t page = static_cast<std::uint32_t>(at - s.ram) / kPage;
            if (s.dirty_bit[page]) break;  // already writable: a real fault
            mprotect(s.ram + static_cast<std::size_t>(page) * kPage, kPage, PROT_READ | PROT_WRITE);
            s.dirty_bit[page] = 1u;
            s.dirty.push_back(page);
            return;
        }
    }
    if (g_active < 0) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    g_crash_signal = sig;
    g_crash_address = info->si_addr;
    leave(Outcome::Crash);
}
void arm_timer(unsigned ms);
void on_timer(int) {
    if (g_active < 0) return;
    if (g_in_harness) {
        g_timeout_pending = 1;
        arm_timer(1);  // look again shortly
        return;
    }
    leave(Outcome::Timeout);
}

// Every host API entry point holds one of these.
struct InHarness {
    InHarness() {
        if (g_timeout_pending) leave(Outcome::Timeout);
        g_in_harness = 1;
    }
    ~InHarness() { g_in_harness = 0; }
};

void arm_timer(unsigned ms) {
    itimerval t{};
    t.it_value.tv_sec = ms / 1000u;
    t.it_value.tv_usec = static_cast<suseconds_t>((ms % 1000u) * 1000u);
    setitimer(ITIMER_PROF, &t, nullptr);
}

void install_handlers() {
    static std::vector<char> alt(1u << 16u);
    stack_t ss{};
    ss.ss_sp = alt.data();
    ss.ss_size = alt.size();
    sigaltstack(&ss, nullptr);
    struct sigaction sa{};
    sa.sa_sigaction = on_fault;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaddset(&sa.sa_mask, SIGPROF);  // a page made writable is always recorded
    for (const int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGTRAP}) sigaction(sig, &sa, nullptr);
    struct sigaction st{};
    st.sa_handler = on_timer;
    sigemptyset(&st.sa_mask);
    sigaction(SIGPROF, &st, nullptr);
}

// A call can be answered as a callee would only if it is one. Inside a
// function the harness let run for real, a jump out with ra still pointing
// back into that function's caller is a tail jump (often into a shared
// epilogue that pops the jumping function's stack frame): answering it as a
// call would return with that frame still on the stack, and the two
// generations may then legitimately part ways (one trusts its own sp across
// calls, the other reloads it). Such a run is left uncompared.
void require_answerable(Side &s, const AllegrexContext &ctx) {
    std::uint32_t depth = 0u, function = 0u;
    s.where(s.runtime, &depth, &function);
    if (depth == 0u) return;  // the function under test: its ra is the harness's
    const auto caller = s.entries.find(function);
    const auto back = s.entries.find(ctx.gpr[31]);
    if (caller == s.entries.end() || back == s.entries.end() || back->second.first != caller->second.first)
        leave(Outcome::NotComparable);
}

// ---- the host API the generated code calls --------------------------------
bool api_chained_call(CorpusRuntime &rt, AllegrexContext &ctx, psprecomp::AotFastView *) {
    Side &s = side_of(rt);
    // (Chain mode) A call that comes here rather than through the chain table -- an overlay's call into
    // the main program crosses modules through the host, as does a call through a register -- still runs
    // for real when both sides hold an entry at the callee, as in the port. The callee's unit runs once;
    // if it hands back somewhere other than the return, the caller's code passes that up to run()'s
    // dispatching, as the port's dispatch loop would take it.
    if (g_opt.chain && !g_ignore_calls.contains(ctx.pc) && !(g_opt.fail_call != 0u && ctx.pc == g_opt.fail_call)) {
        if (const auto it = s.entries.find(ctx.pc);
            it != s.entries.end() && g_side[0].entries.contains(ctx.pc) && g_side[1].entries.contains(ctx.pc)) {
            reinterpret_cast<psprecomp::CorpusFunction>(it->second.first)(rt, ctx);
            return true;
        }
    }
    const InHarness guard;
    // A --ignore-call target is a block that only returns (jr $ra; nop):
    // answer it as it behaves, returning with nothing changed.
    if (g_ignore_calls.contains(ctx.pc)) {
        ctx.pc = ctx.gpr[31];
        return true;
    }
    if (g_opt.fail_call != 0u && ctx.pc == g_opt.fail_call && &s == &g_side[1] && !s.failed_once) {
        s.failed_once = true;
        s.handover_pending = true;
        return false;   // (ctx untouched: pc still the callee)
    }
    record(s, Event::Call, ctx.pc, 0u, ctx);
    require_answerable(s, ctx);
    answer_call(s, ctx, ctx.pc);
    return true;
}
bool api_chained_unit(CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t unit, psprecomp::AotFastView *) {
    const InHarness guard;
    Side &s = side_of(rt);
    record(s, Event::Unit, ctx.pc, unit, ctx);
    require_answerable(s, ctx);
    answer_call(s, ctx, ctx.pc);
    return true;
}
bool api_starvation(CorpusRuntime &, AllegrexContext &) { return true; }
void api_unsupported(CorpusRuntime &rt, std::uint32_t pc, std::uint32_t word, const char *) {
    const InHarness guard;
    Side &s = side_of(rt);
    AllegrexContext snapshot{};
    record(s, Event::Unsupported, pc, word, snapshot);
    s.stopped = true;
}
void api_overflow(CorpusRuntime &rt, std::uint32_t pc, std::uint32_t word) {
    const InHarness guard;
    Side &s = side_of(rt);
    AllegrexContext snapshot{};
    record(s, Event::Overflow, pc, word, snapshot);
    s.stopped = true;
}
bool api_stopped(const CorpusRuntime &rt) { return side_of(rt).stopped; }
void api_import(CorpusRuntime &rt, std::uint32_t slot, const char *, std::uint32_t nid, AllegrexContext &ctx) {
    const InHarness guard;
    Side &s = side_of(rt);
    record(s, Event::Call, nid, slot, ctx);
    const std::uint32_t pc = ctx.pc;
    answer_call(s, ctx, nid);
    ctx.pc = pc;
}
RuntimeExecutionContextToken api_capture() { return RuntimeExecutionContextToken{1, 0u}; }
bool api_matches(RuntimeExecutionContextToken) { return true; }
void api_extra(CorpusRuntime &rt, AllegrexContext &ctx, std::uint32_t pc, std::uint32_t word) {
    const InHarness guard;
    Side &s = side_of(rt);
    record(s, Event::Extra, pc, word, ctx);
    s.stopped = true;
}
// LWL/LWR/SWL/SWR as psprecomp::GuestMemory does them.
std::uint32_t ram_load32(Side &s, std::uint32_t a) {
    return psprecomp::AotFastView::read_le32(s.ram + ((a & (kRamSize - 1u)) & ~3u));
}
void ram_store32(Side &s, std::uint32_t a, std::uint32_t v) {
    psprecomp::AotFastView::write_le32(s.ram + ((a & (kRamSize - 1u)) & ~3u), v);
}
std::uint32_t api_lwl(CorpusRuntime &rt, std::uint32_t address, std::uint32_t existing) {
    const InHarness guard;
    const std::uint32_t shift = (address & 3u) * 8u;
    return (existing & (0x00FFFFFFu >> shift)) | (ram_load32(side_of(rt), address) << (24u - shift));
}
std::uint32_t api_lwr(CorpusRuntime &rt, std::uint32_t address, std::uint32_t existing) {
    const InHarness guard;
    const std::uint32_t shift = (address & 3u) * 8u;
    return (existing & (0xFFFFFF00u << (24u - shift))) | (ram_load32(side_of(rt), address) >> shift);
}
void api_swl(CorpusRuntime &rt, std::uint32_t address, std::uint32_t value) {
    const InHarness guard;
    Side &s = side_of(rt);
    const std::uint32_t shift = (address & 3u) * 8u;
    ram_store32(s, address, (value >> (24u - shift)) | (ram_load32(s, address) & (0xFFFFFF00u << shift)));
}
void api_swr(CorpusRuntime &rt, std::uint32_t address, std::uint32_t value) {
    const InHarness guard;
    Side &s = side_of(rt);
    const std::uint32_t shift = (address & 3u) * 8u;
    ram_store32(s, address, (value << shift) | (ram_load32(s, address) & (0x00FFFFFFu >> (24u - shift))));
}
void api_register_function(CorpusRuntime &rt, std::uint32_t address, CorpusFunction function, const char *name) {
    Side &s = side_of(rt);
    void *f = reinterpret_cast<void *>(function);
    s.entries.emplace(address, std::make_pair(f, std::string(name != nullptr ? name : "")));
    s.start_of.emplace(f, address);  // the registry lists a function's start first
}
void api_register_unit(CorpusRuntime &, std::uint32_t, std::uint32_t, std::uint32_t, CorpusFunction,
                       CorpusEntryFunction) {}
void api_unlabelled(CorpusRuntime &rt, AllegrexContext &ctx) {
    const InHarness guard;
    Side &s = side_of(rt);
    record(s, Event::Unlabelled, ctx.pc, 0u, ctx);
    s.stopped = true;
}

const CorpusHostApi g_api{
    psprecomp::kCorpusAbiVersion, api_chained_call, api_chained_unit, api_starvation, api_unsupported, api_overflow,
    api_stopped, api_import, api_capture, api_matches, api_extra, api_lwl, api_lwr, api_swl, api_swr,
    api_register_function, api_register_unit, api_unlabelled};

// ---- loading ----------------------------------------------------------------
bool load(Side &s, const std::string &path) {
    s.path = path;
    const std::string where = path.find('/') == std::string::npos ? "./" + path : path;
    s.library = dlopen(where.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (s.library == nullptr) {
        std::fprintf(stderr, "cannot load %s: %s\n", path.c_str(), dlerror());
        return false;
    }
    auto version = reinterpret_cast<std::uint32_t (*)()>(dlsym(s.library, "difftest_abi_version"));
    auto make = reinterpret_cast<void *(*)(const CorpusHostApi *, std::uint8_t *, std::uint32_t)>(
        dlsym(s.library, "difftest_new"));
    auto reg = reinterpret_cast<void (*)(void *)>(dlsym(s.library, "difftest_register"));
    s.call = reinterpret_cast<int (*)(void *, void *, AllegrexContext *)>(dlsym(s.library, "difftest_call"));
    s.chain = reinterpret_cast<decltype(s.chain)>(dlsym(s.library, "difftest_chain"));
    s.reset = reinterpret_cast<void (*)(void *)>(dlsym(s.library, "difftest_reset"));
    s.where = reinterpret_cast<decltype(s.where)>(dlsym(s.library, "difftest_where"));
    if (s.reset == nullptr || s.where == nullptr) {
        std::fprintf(stderr, "%s was built by an older tools/difftest/build.sh: build it again\n", path.c_str());
        return false;
    }
    if (version == nullptr || make == nullptr || reg == nullptr || s.call == nullptr) {
        std::fprintf(stderr, "%s is not a difftest library (tools/difftest/build.sh)\n", path.c_str());
        return false;
    }
    // 64 KiB reserved before and after RAM, as GuestMemory keeps them: host
    // addressing (corpus_abi.hpp, aot_host) takes a base register's host
    // pointer plus the offset, which near the masked window's edge reaches
    // past it (a random register as a base can be anywhere).
    void *ram = mmap(nullptr, kRamGuard + kRamSize + kRamSlack + kRamGuard, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (ram == MAP_FAILED) return false;
    s.ram = static_cast<std::uint8_t *>(ram) + kRamGuard;
    s.dirty_bit.assign(kPages, 0u);
    s.runtime = make(&g_api, s.ram, kRamSize);
    reg(s.runtime);
    std::printf("%s: corpus ABI %u, %zu entries, %zu functions\n", path.c_str(), version(), s.entries.size(),
                s.start_of.size());
    return true;
}

// ---- comparing ------------------------------------------------------------------
bool is_nan_bits(std::uint32_t b) { return (b & 0x7F800000u) == 0x7F800000u && (b & 0x007FFFFFu) != 0u; }
bool same_float_bits(std::uint32_t a, std::uint32_t b) {
    return a == b || (!g_opt.nan_exact && is_nan_bits(a) && is_nan_bits(b));
}

std::string hex(std::uint32_t v) {
    char t[16];
    std::snprintf(t, sizeof t, "0x%08X", v);
    return t;
}


// The --abi comparison: what a caller sees at the return (at_call false) or a
// callee at a call (at_call true, to `target`).
std::optional<std::string> compare_abi(const AllegrexContext &a, const AllegrexContext &b, bool at_call,
                                       std::uint32_t target = 0u) {
    static const char *const names[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2",
                                          "t3",   "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5",
                                          "s6",   "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
    // (v0 and v1 too: a tail call hands the callee's v0 on as the caller's result)
    static const int at_return[] = {2, 3, 16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30};
    // (a0-a3 only: t0-t3, the 5th-8th arguments, are compared for nobody -- check by hand that the
    // callees take at most four; 0x089B1994's take three)
    static const int at_calls[] = {4, 5, 6, 7, 28, 29, 31};
    const auto args = at_call ? g_call_args.find(target) : g_call_args.end();
    for (const int i : at_call ? std::span<const int>(at_calls) : std::span<const int>(at_return)) {
        if (args != g_call_args.end() && i >= 4 && i <= 7 && i - 4 >= args->second) continue;
        if (a.gpr[i] != b.gpr[i]) return std::string(names[i]) + " " + hex(a.gpr[i]) + " vs " + hex(b.gpr[i]);
    }
    if (!at_call && a.pc != b.pc) return "pc " + hex(a.pc) + " vs " + hex(b.pc);
    if (!at_call && g_opt.abi_vfpu) {
        for (int i = 0; i < 128; ++i) {
            const auto x = std::bit_cast<std::uint32_t>(a.vfpu[i]), y = std::bit_cast<std::uint32_t>(b.vfpu[i]);
            if (!same_float_bits(x, y)) return "vfpu[" + std::to_string(i) + "] " + hex(x) + " vs " + hex(y);
        }
        for (int i = 0; i < 16; ++i)
            if (a.vfpu_ctrl[i] != b.vfpu_ctrl[i])
                return "vfpu_ctrl[" + std::to_string(i) + "] " + hex(a.vfpu_ctrl[i]) + " vs " + hex(b.vfpu_ctrl[i]);
        if (a.fcr31 != b.fcr31) return "fcr31 " + hex(a.fcr31) + " vs " + hex(b.fcr31);
    }
    for (int i = at_call ? 12 : 20; i < (at_call ? 20 : 32); ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.fpr[i]), y = std::bit_cast<std::uint32_t>(b.fpr[i]);
        if (!same_float_bits(x, y)) return "f" + std::to_string(i) + " " + hex(x) + " vs " + hex(y);
    }
    return std::nullopt;
}

// The first difference between two register files, or nothing.
std::optional<std::string> compare(const AllegrexContext &a, const AllegrexContext &b) {
    static const char *const names[32] = {"zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2",
                                          "t3",   "t4", "t5", "t6", "t7", "s0", "s1", "s2", "s3", "s4", "s5",
                                          "s6",   "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};
    for (int i = 0; i < 32; ++i)
        if (a.gpr[i] != b.gpr[i]) return std::string(names[i]) + " " + hex(a.gpr[i]) + " vs " + hex(b.gpr[i]);
    if (a.hi != b.hi) return "hi " + hex(a.hi) + " vs " + hex(b.hi);
    if (a.lo != b.lo) return "lo " + hex(a.lo) + " vs " + hex(b.lo);
    if (a.pc != b.pc) return "pc " + hex(a.pc) + " vs " + hex(b.pc);
    for (int i = 0; i < 32; ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.fpr[i]), y = std::bit_cast<std::uint32_t>(b.fpr[i]);
        if (!same_float_bits(x, y)) return "f" + std::to_string(i) + " " + hex(x) + " vs " + hex(y);
    }
    if (a.fcr31 != b.fcr31) return "fcr31 " + hex(a.fcr31) + " vs " + hex(b.fcr31);
    for (int i = 0; i < 128; ++i) {
        const auto x = std::bit_cast<std::uint32_t>(a.vfpu[i]), y = std::bit_cast<std::uint32_t>(b.vfpu[i]);
        if (!same_float_bits(x, y)) return "vfpu[" + std::to_string(i) + "] " + hex(x) + " vs " + hex(y);
    }
    for (int i = 0; i < 16; ++i)
        if (a.vfpu_ctrl[i] != b.vfpu_ctrl[i])
            return "vfpu_ctrl[" + std::to_string(i) + "] " + hex(a.vfpu_ctrl[i]) + " vs " + hex(b.vfpu_ctrl[i]);
    return std::nullopt;
}

// ---- the trial ------------------------------------------------------------------
std::vector<std::uint8_t> g_base;            // RAM as every trial starts it
std::vector<std::uint32_t> g_trial_pages;    // pages the trial's setup wrote

void protect(Side &s) {
    mprotect(s.ram, kRamSize, PROT_READ);
    for (const std::uint32_t p : s.dirty) s.dirty_bit[p] = 0u;
    s.dirty.clear();
}
void restore_page(std::uint32_t page) {
    const std::size_t at = static_cast<std::size_t>(page) * kPage;
    for (Side &s : g_side) std::memcpy(s.ram + at, g_base.data() + at, kPage);
}

Outcome run(Side &s, void *function, const AllegrexContext &in, AllegrexContext &out, unsigned timeout_ms) {
    s.events.clear();
    s.stopped = false;
    s.calls = 0;
    s.failed_once = false;
    s.handover_pending = false;
    out = in;
    s.reset(s.runtime);
    protect(s);
    g_why = Outcome::Returned;
    g_in_harness = 0;
    g_timeout_pending = 0;
    g_active = static_cast<int>(&s - g_side);
    if (sigsetjmp(g_jump, 1) == 0) {
        arm_timer(timeout_ms);
        int threw = s.call(s.runtime, function, &out);
        // (--fail-call: the runtime's dispatching after a call that did not come back)
        // (and in chain mode, wherever the code hands back to the dispatcher before its return)
        for (int hop = 0; !threw && hop < (1 << 20) && out.pc != kReturnSentinel && (s.failed_once || g_opt.chain);
             ++hop) {
            const auto it = s.entries.find(out.pc);
            if (s.handover_pending && out.pc == g_opt.fail_call) {
                s.handover_pending = false;
                if (g_opt.chain && it != s.entries.end()) {
                    threw = s.call(s.runtime, it->second.first, &out);
                } else {
                    const InHarness guard;
                    record(s, Event::Call, out.pc, 0u, out);
                    answer_call(s, out, out.pc);
                }
                continue;
            }
            if (it == s.entries.end()) break;
            threw = s.call(s.runtime, it->second.first, &out);
        }
        arm_timer(0);
        g_active = -1;
        return threw ? Outcome::Exception : Outcome::Returned;
    }
    arm_timer(0);
    g_active = -1;
    return g_why;
}

// The machine state one trial starts from; RAM near the pointer registers is
// made up for this trial too (written into both sides, undone afterwards).
AllegrexContext make_state(std::uint32_t entry, std::uint64_t trial_seed) {
    if (g_state) {  // (--state: the captured registers; RAM is already the captured RAM)
        AllegrexContext c = *g_state;
        c.pc = entry;
        c.gpr[31] = kReturnSentinel;
        g_trial_pages.clear();
        return c;
    }
    Rng r{trial_seed};
    AllegrexContext c{};
    for (int i = 1; i < 32; ++i) c.gpr[i] = plausible_word(r);
    c.gpr[29] = 0x09F00000u - (r.below(4096) * 16u);  // sp
    c.gpr[31] = kReturnSentinel;                       // ra
    c.hi = r.u32();
    c.lo = r.u32();
    c.pc = entry;
    for (auto &f : c.fpr) f = plausible_float(r);
    c.fcr31 = r.below(2) ? 0x00800000u : 0u;  // the condition bit, round to nearest
    for (auto &v : c.vfpu) v = plausible_float(r);
    c.vfpu_ctrl[0] = 0xE4u;  // S prefix: identity
    c.vfpu_ctrl[1] = 0xE4u;  // T prefix: identity
    c.vfpu_ctrl[2] = 0u;     // D prefix: none
    c.vfpu_ctrl[3] = r.below(64);  // condition codes

    g_trial_pages.clear();
    for (int i = 1; i < 32; ++i) {
        const std::uint32_t p = c.gpr[i];
        if (p < kPointerLow || p >= kPointerHigh || r.below(3) == 0) continue;
        const std::uint32_t start = ((p & (kRamSize - 1u)) & ~3u) - std::min<std::uint32_t>(64u, p & (kRamSize - 1u) & ~3u);
        for (std::uint32_t off = start; off < start + 512u && off + 4u <= kRamSize; off += 4u) {
            const std::uint32_t w = plausible_word(r);
            for (Side &s : g_side) psprecomp::AotFastView::write_le32(s.ram + off, w);
            g_trial_pages.push_back(off / kPage);
        }
    }
    std::sort(g_trial_pages.begin(), g_trial_pages.end());
    g_trial_pages.erase(std::unique(g_trial_pages.begin(), g_trial_pages.end()), g_trial_pages.end());
    return c;
}

std::size_t g_event_diff = ~std::size_t{0};  // the first call that differs, for the detail
struct Result {
    bool differs = false;
    std::string what;
    Outcome a{}, b{};
    std::string detail;  // with --only: where each side ended
};

void undo_trial() {
    std::vector<std::uint32_t> pages = g_side[0].dirty;
    pages.insert(pages.end(), g_side[1].dirty.begin(), g_side[1].dirty.end());
    pages.insert(pages.end(), g_trial_pages.begin(), g_trial_pages.end());
    for (Side &s : g_side) mprotect(s.ram, kRamSize, PROT_READ | PROT_WRITE);
    for (const std::uint32_t p : pages) restore_page(p);
}

Result trial(void *fa, void *fb, std::uint32_t entry, std::uint64_t trial_seed) {
    g_event_diff = ~std::size_t{0};
    for (Side &s : g_side) mprotect(s.ram, kRamSize, PROT_READ | PROT_WRITE);
    AllegrexContext in = make_state(entry, trial_seed);
    AllegrexContext out_a{}, out_b{};
    Result res;
    res.a = run(g_side[0], fa, in, out_a, g_opt.timeout_ms);
    res.b = run(g_side[1], fb, in, out_b, g_opt.timeout_ms);
    // --events: side A's calls the harness answered (not run for real), by target and the return address.
    if (g_opt.list_events) {
        std::map<std::tuple<int, std::uint32_t, std::uint32_t>, unsigned> seen;
        for (const Event &e : g_side[0].events) ++seen[{static_cast<int>(e.kind), e.pc, e.ctx.gpr[31]}];
        std::printf("--events: %zu answered by the harness on side A (kind 0 call, 1 unit, 2+ other)\n",
                    g_side[0].events.size());
        for (const auto &[k, n] : seen)
            std::printf("  kind %d to 0x%08X from 0x%08X: %u\n", std::get<0>(k), std::get<1>(k), std::get<2>(k), n);
    }
    // Only one side out of time: slower, or stuck? Both again, with more time.
    if ((res.a == Outcome::Timeout) != (res.b == Outcome::Timeout)) {
        undo_trial();
        in = make_state(entry, trial_seed);
        res.a = run(g_side[0], fa, in, out_a, g_opt.timeout_ms * 20u);
        res.b = run(g_side[1], fb, in, out_b, g_opt.timeout_ms * 20u);
    }
    for (Side &s : g_side) mprotect(s.ram, kRamSize, PROT_READ | PROT_WRITE);
    // (Where the two generations draw function boundaries differs, so one
    // side may see a tail jump where the other runs the code itself: either
    // one saying so leaves the trial uncompared.)
    if (res.a == Outcome::NotComparable || res.b == Outcome::NotComparable) {
        res.a = res.b = Outcome::NotComparable;
        undo_trial();
        return res;
    }

    const auto fail = [&](std::string what) {
        if (!res.differs) {
            res.differs = true;
            res.what = std::move(what);
        }
    };
    if (res.a != res.b) fail(std::string("A ") + outcome_name(res.a) + ", B " + outcome_name(res.b));
    const bool timed_out = res.a == Outcome::Timeout || res.b == Outcome::Timeout;
    // Calls: same number, same targets, same registers at each (--ignore-call
    // addresses dropped from both sides first).
    if (!timed_out) {
        auto ea = g_side[0].events, eb = g_side[1].events;
        const auto drop = [](auto &v) {
            v.erase(std::remove_if(v.begin(), v.end(), [](const auto &e) { return g_ignore_calls.contains(e.pc); }), v.end());
        };
        drop(ea);
        drop(eb);
        for (std::size_t i = 0; i < std::min(ea.size(), eb.size()) && !res.differs; ++i) {
            if (ea[i].kind != eb[i].kind || ea[i].pc != eb[i].pc || ea[i].detail != eb[i].detail)
                fail("call " + std::to_string(i + 1) + ": to " + hex(ea[i].pc) + " vs " + hex(eb[i].pc));
            else if (const auto d = g_opt.abi ? compare_abi(ea[i].ctx, eb[i].ctx, true, ea[i].pc) : compare(ea[i].ctx, eb[i].ctx))
                fail("at call " + std::to_string(i + 1) + " (to " + hex(ea[i].pc) + "): " + *d);
            if (res.differs && g_event_diff == ~std::size_t{0}) g_event_diff = i;
        }
        if (!res.differs && ea.size() != eb.size())
            fail("A made " + std::to_string(ea.size()) + " calls, B " + std::to_string(eb.size()));
        if (!res.differs && g_side[0].stopped != g_side[1].stopped) fail("only one side stopped");
    }
    // Registers at the end.
    if (!res.differs && res.a == Outcome::Returned && res.b == Outcome::Returned)
        if (const auto d = g_opt.abi ? compare_abi(out_a, out_b, false) : compare(out_a, out_b))
            fail("at return: " + *d);
    // RAM: every page either side wrote.
    std::vector<std::uint32_t> pages = g_side[0].dirty;
    pages.insert(pages.end(), g_side[1].dirty.begin(), g_side[1].dirty.end());
    std::sort(pages.begin(), pages.end());
    pages.erase(std::unique(pages.begin(), pages.end()), pages.end());
    if (!timed_out) {
        for (const std::uint32_t p : pages) {
            if (res.differs) break;
            const std::size_t at = static_cast<std::size_t>(p) * kPage;
            if (std::memcmp(g_side[0].ram + at, g_side[1].ram + at, kPage) == 0) continue;
            for (std::size_t w = 0; w < kPage; w += 4u) {
                std::uint32_t x, y;
                std::memcpy(&x, g_side[0].ram + at + w, 4u);
                std::memcpy(&y, g_side[1].ram + at + w, 4u);
                const std::uint32_t address = kRamBase + static_cast<std::uint32_t>(at + w);
                // (--abi: below the stack pointer at entry is the dead frame)
                if (g_opt.abi && address < in.gpr[29] && address >= in.gpr[29] - 0x10000u) continue;
                if (x != y && !same_float_bits(x, y)) {
                    fail("RAM " + hex(kRamBase + static_cast<std::uint32_t>(at + w)) + ": " + hex(x) + " vs " + hex(y));
                    break;
                }
            }
        }
    }
    if (res.differs && g_opt.only) {
        char t[512];
        std::snprintf(t, sizeof t,
                      "     entry a0 %s a1 %s a2 %s a3 %s sp %s ra %s; A: %s, pc %s sp %s, %zu calls; B: %s, pc %s sp %s, %zu calls\n",
                      hex(in.gpr[4]).c_str(), hex(in.gpr[5]).c_str(), hex(in.gpr[6]).c_str(), hex(in.gpr[7]).c_str(),
                      hex(in.gpr[29]).c_str(), hex(in.gpr[31]).c_str(), outcome_name(res.a), hex(out_a.pc).c_str(),
                      hex(out_a.gpr[29]).c_str(), g_side[0].events.size(), outcome_name(res.b),
                      hex(out_b.pc).c_str(), hex(out_b.gpr[29]).c_str(), g_side[1].events.size());
        res.detail = t;
        if (res.a == Outcome::Crash || res.b == Outcome::Crash) {
            Dl_info where{};
            const bool known = dladdr(const_cast<const void *>(g_crash_address), &where) != 0 && where.dli_sname;
            std::snprintf(t, sizeof t, "     last crash: signal %d (%s) at %p%s%s\n", g_crash_signal,
                          strsignal(g_crash_signal), const_cast<const void *>(g_crash_address), known ? " in " : "",
                          known ? where.dli_sname : "");
            res.detail += t;
        }
        const auto list = [&](const char *who, const Side &side) {
            // The first calls, or the ones just before the first that differs.
            const std::size_t from = g_event_diff != ~std::size_t{0} && g_event_diff > 6u ? g_event_diff - 6u : 0u;
            for (std::size_t i = from; i < side.events.size() && i < from + 8u; ++i)
                res.detail += std::string("     ") + who + " call " + std::to_string(i + 1) + " to " +
                              hex(side.events[i].pc) + " sp " + hex(side.events[i].ctx.gpr[29]) + " ra " +
                              hex(side.events[i].ctx.gpr[31]) + " a0 " + hex(side.events[i].ctx.gpr[4]) + " s0 " +
                              hex(side.events[i].ctx.gpr[16]) + " s1 " + hex(side.events[i].ctx.gpr[17]) + " s5 " +
                              hex(side.events[i].ctx.gpr[21]) + "\n";
        };
        list("A", g_side[0]);
        list("B", g_side[1]);
    }
    undo_trial();
    return res;
}

// ---- main -------------------------------------------------------------------
std::uint32_t number(const char *text) { return static_cast<std::uint32_t>(std::strtoul(text, nullptr, 0)); }

void usage() {
    std::puts(
        "difftest A.so B.so [options]\n"
        "  Runs every function both libraries hold on the same random states and compares\n"
        "  registers, RAM and every call made. Exit status 1 when any function differs.\n"
        "options:\n"
        "  --trials N         states per function (16)\n"
        "  --seed S           base seed (1); a trial's state depends on seed, address and trial number\n"
        "  --first-trial N    start at trial N (to reproduce one: --only ADDR --first-trial N --trials 1)\n"
        "  --only ADDR        just the function at ADDR\n"
        "  --from ADDR --to ADDR   functions in [from, to)\n"
        "  --limit N          at most N functions\n"
        "  --all-entries      every registered entry, not only each function's start\n"
        "  --timeout-ms N     CPU time per run before it counts as not returning (50)\n"
        "  --max-calls N      calls per run before it is stopped (200)\n"
        "  --stop-after N     stop after N differing functions (20; 0 = never)\n"
        "  --nan-exact        NaNs must match bit for bit (default: any NaN equals any NaN)\n"
        "  --abi              compare only what callers and callees see (the PSP calling convention):\n"
        "                     for hand-written rewrites (v0/v1 included at the return)\n"
        "  --call-args A=N    with --abi: the callee at A reads only a0..a(N-1)\n"
        "  --fail-call A      side B's first call to A through the runtime fails: the hand-over to\n"
        "                     the generated code, compared to the end\n"
        "  --ram FILE[@ADDR]  start RAM from a dump (raw bytes loaded at ADDR, default 0x08000000)\n"
        "  --state FILE       a state captured at a function's entry (registers and RAM; one trial)\n"
        "  --no-chain         answer every call in the harness (default: a call into a function both\n"
        "                     libraries hold runs for real, as in the port; inlined leaves run only so)\n"
        "  --chain-depth N    nested real calls before one is cut short (64)\n"
        "  --quiet            only differences and the summary\n"
        "  --events           list side A's calls the harness answered instead of running them");
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 3) {
        usage();
        return 2;
    }
    for (int i = 3; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&]() -> const char * {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--trials") g_opt.trials = number(value());
        else if (a == "--seed") g_opt.seed = std::strtoull(value(), nullptr, 0);
        else if (a == "--first-trial") g_opt.first_trial = number(value());
        else if (a == "--only") g_opt.only = number(value());
        else if (a == "--from") g_opt.from = number(value());
        else if (a == "--to") g_opt.to = number(value());
        else if (a == "--limit") g_opt.limit = number(value());
        else if (a == "--all-entries") g_opt.all_entries = true;
        else if (a == "--timeout-ms") g_opt.timeout_ms = number(value());
        else if (a == "--max-calls") g_opt.max_events = number(value());
        else if (a == "--stop-after") g_opt.stop_after = number(value());
        else if (a == "--nan-exact") g_opt.nan_exact = true;
        else if (a == "--abi") g_opt.abi = true;
        else if (a == "--abi-vfpu") g_opt.abi = g_opt.abi_vfpu = true;
        else if (a == "--events") g_opt.list_events = true;
        else if (a == "--fail-call" && i + 1 < argc) g_opt.fail_call = static_cast<std::uint32_t>(std::stoul(argv[++i], nullptr, 16));
        else if (a == "--call-args" && i + 1 < argc) {
            const std::string v = argv[++i];
            const auto eq = v.find('=');
            g_call_args[static_cast<std::uint32_t>(std::stoul(v.substr(0, eq), nullptr, 16))] = std::stoi(v.substr(eq + 1));
        }
        else if (a == "--ignore-call") g_ignore_calls.insert(static_cast<std::uint32_t>(std::strtoul(value(), nullptr, 0)));
        else if (a == "--quiet") g_opt.quiet = true;
        else if (a == "--no-chain") g_opt.chain = false;
        else if (a == "--chain-depth") g_opt.chain_depth = number(value());
        else if (a == "--state") g_opt.state_file = value();
        else if (a == "--time") g_opt.time_runs = number(value());
        else if (a == "--ram") {
            std::string v = value();
            if (const auto at = v.find('@'); at != std::string::npos) {
                g_opt.ram_file_address = number(v.c_str() + at + 1);
                v.resize(at);
            }
            g_opt.ram_file = v;
        } else {
            usage();
            return 2;
        }
    }

    install_handlers();
    if (!load(g_side[0], argv[1]) || !load(g_side[1], argv[2])) return 2;

    // RAM every trial starts from: made-up words, or a dump laid over them.
    g_base.resize(kRamSize);
    {
        Rng r{mix64(g_opt.seed ^ 0x52414D00ull)};
        for (std::uint32_t off = 0; off < kRamSize; off += 4u)
            psprecomp::AotFastView::write_le32(g_base.data() + off, plausible_word(r));
        if (!g_opt.ram_file.empty()) {
            std::ifstream in(g_opt.ram_file, std::ios::binary);
            std::vector<char> dump((std::istreambuf_iterator<char>(in)), {});
            const std::uint32_t at = (g_opt.ram_file_address - kRamBase) & (kRamSize - 1u);
            const std::size_t n = std::min<std::size_t>(dump.size(), kRamSize - at);
            std::memcpy(g_base.data() + at, dump.data(), n);
            std::printf("RAM: %zu bytes of %s at %s\n", n, g_opt.ram_file.c_str(), hex(g_opt.ram_file_address).c_str());
        }
        if (!g_opt.state_file.empty()) {
            std::ifstream in(g_opt.state_file, std::ios::binary);
            std::vector<char> file((std::istreambuf_iterator<char>(in)), {});
            const auto word = [&](std::size_t at) {
                std::uint32_t v = 0;
                if (at + 4u <= file.size()) std::memcpy(&v, file.data() + at, 4u);
                return v;
            };
            if (file.size() < 20u || std::memcmp(file.data(), "D012STAT", 8u) != 0 || word(8) != 1u || word(16) != 212u) {
                std::printf("%s: not a captured state (version 1, 212 registers)\n", g_opt.state_file.c_str());
                return 2;
            }
            const std::uint32_t function = word(12);
            std::size_t at = 20u;
            AllegrexContext c{};
            for (auto &r : c.gpr) { r = word(at); at += 4u; }
            c.hi = word(at); c.lo = word(at + 4u); c.pc = word(at + 8u); at += 12u;
            for (auto &f : c.fpr) { f = std::bit_cast<float>(word(at)); at += 4u; }
            c.fcr31 = word(at); at += 4u;
            for (auto &v : c.vfpu) { v = std::bit_cast<float>(word(at)); at += 4u; }
            for (auto &v : c.vfpu_ctrl) { v = word(at); at += 4u; }
            const std::uint32_t ram_at = word(at), ram_length = word(at + 4u);
            at += 8u;
            if (ram_at != kRamBase || at + ram_length > file.size()) {
                std::printf("%s: RAM at %s, %u bytes: not as expected\n", g_opt.state_file.c_str(), hex(ram_at).c_str(), ram_length);
                return 2;
            }
            std::memcpy(g_base.data(), file.data() + at, std::min<std::size_t>(ram_length, kRamSize));
            g_state = c;
            if (!g_opt.only) g_opt.only = function;
            g_opt.trials = 1;
            std::printf("state: %s, %s entered with a0 %s a1 %s a2 %s sp %s; %u bytes of RAM\n", g_opt.state_file.c_str(),
                        hex(function).c_str(), hex(c.gpr[4]).c_str(), hex(c.gpr[5]).c_str(), hex(c.gpr[6]).c_str(),
                        hex(c.gpr[29]).c_str(), ram_length);
        }
        for (Side &s : g_side) std::memcpy(s.ram, g_base.data(), kRamSize);
    }

    // Real calls between the functions both sides hold (their starts).
    if (g_opt.chain) {
        std::vector<std::uint32_t> common;
        for (const auto &[function, address] : g_side[0].start_of) {
            (void)function;
            if (const auto other = g_side[1].entries.find(address);
                other != g_side[1].entries.end() && g_side[1].start_of.at(other->second.first) == address)
                common.push_back(address);
        }
        if (!common.empty() && g_side[0].chain != nullptr && g_side[1].chain != nullptr) {
            const auto [lo, hi] = std::minmax_element(common.begin(), common.end());
            const std::uint32_t base = *lo & ~3u, slots = (*hi - base) / 4u + 1u;
            for (Side &s : g_side) {
                s.chain_table.assign(slots, nullptr);
                for (const std::uint32_t a : common) s.chain_table[(a - base) / 4u] = s.entries.at(a).first;
                s.chain(s.runtime, s.chain_table.data(), base, slots, g_opt.chain_depth);
            }
            std::printf("calls into the %zu functions both hold run for real (depth %u)\n", common.size(),
                        g_opt.chain_depth);
        }
    }

    // What to test: addresses both sides registered.
    std::vector<std::uint32_t> addresses;
    if (g_opt.all_entries) {
        for (const auto &[address, entry] : g_side[0].entries)
            if (g_side[1].entries.contains(address)) addresses.push_back(address);
    } else {
        for (const auto &[function, address] : g_side[0].start_of) {
            (void)function;
            if (const auto other = g_side[1].entries.find(address);
                other != g_side[1].entries.end() && g_side[1].start_of.at(other->second.first) == address)
                addresses.push_back(address);
        }
    }
    std::sort(addresses.begin(), addresses.end());
    std::erase_if(addresses, [](std::uint32_t a) {
        return (g_opt.only && a != *g_opt.only) || a < g_opt.from || a >= g_opt.to;
    });
    if (g_opt.limit != 0 && addresses.size() > g_opt.limit) addresses.resize(g_opt.limit);
    std::printf("testing %zu %s, %u trials each\n", addresses.size(),
                g_opt.all_entries ? "entries" : "functions", g_opt.trials);

    std::size_t differing = 0, runs = 0;
    std::map<std::string, std::size_t> outcomes;
    for (const std::uint32_t address : addresses) {
        const auto &[fa, name_a] = g_side[0].entries.at(address);
        const auto &[fb, name_b] = g_side[1].entries.at(address);
        for (unsigned t = g_opt.first_trial; t < g_opt.first_trial + g_opt.trials; ++t) {
            const std::uint64_t trial_seed = mix64(mix64(g_opt.seed) ^ (static_cast<std::uint64_t>(address) << 20u) ^ t);
            const Result r = trial(fa, fb, address, trial_seed);
            ++runs;
            ++outcomes[r.a == r.b ? outcome_name(r.a) : "different outcomes"];
            if (r.differs) {
                ++differing;
                std::printf("DIFF %s (%s / %s) trial %u: %s\n     reproduce: --only %s --first-trial %u --trials 1 --seed %" PRIu64 "\n",
                            hex(address).c_str(), name_a.c_str(), name_b.c_str(), t, r.what.c_str(),
                            hex(address).c_str(), t, g_opt.seed);
                std::fputs(r.detail.c_str(), stdout);
                std::fflush(stdout);
                break;  // one report per function
            }
        }
        if (!g_opt.quiet && !g_opt.only) {
            static std::size_t done = 0;
            if (++done % 200 == 0) {
                std::printf("  %zu/%zu functions, %zu differ\n", done, addresses.size(), differing);
                std::fflush(stdout);
            }
        }
        if (g_opt.stop_after != 0 && differing >= g_opt.stop_after) {
            std::printf("stopping after %zu differing functions (--stop-after)\n", differing);
            break;
        }
    }
    if (g_opt.time_runs != 0 && g_state && !addresses.empty()) {
        const std::uint32_t address = addresses.front();
        for (int k = 0; k < 2; ++k) {
            Side &s = g_side[k];
            void *function = s.entries.at(address).first;
            mprotect(s.ram, kRamSize, PROT_READ | PROT_WRITE);
            double best = 1e30, total = 0.0;
            for (unsigned run = 0; run < g_opt.time_runs; ++run) {
                std::memcpy(s.ram, g_base.data(), kRamSize);
                AllegrexContext c = make_state(address, 0u);
                s.reset(s.runtime);
                            timespec t0{}, t1{};
                clock_gettime(CLOCK_MONOTONIC, &t0);
                s.call(s.runtime, function, &c);
                clock_gettime(CLOCK_MONOTONIC, &t1);
                const double us = (t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3;
                best = std::min(best, us);
                total += us;
            }
            std::printf("time %s: %.1f us a run (best %.1f, %u runs)\n", s.path.c_str(), total / g_opt.time_runs, best,
                        g_opt.time_runs);
        }
    }
    for (Side &side : g_side) if (auto counted = reinterpret_cast<unsigned long long (*)()>(dlsym(side.library, "difftest_counted"))) std::printf("%s: %llu block executions counted\n", side.path.c_str(), counted());
    for (Side &side : g_side) if (auto cb = reinterpret_cast<unsigned (*)(void *)>(dlsym(side.library, "difftest_current_block"))) std::printf("%s: current_block_ after the runs = %u\n", side.path.c_str(), cb(side.runtime));
    std::printf("\n%zu runs:", runs);
    for (const auto &[what, n] : outcomes) std::printf(" %zu %s;", n, what.c_str());
    std::printf("\n%zu of %zu functions differ\n", differing, addresses.size());
    return differing == 0 ? 0 : 1;
}
