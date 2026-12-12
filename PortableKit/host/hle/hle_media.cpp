// sceDisplay, sceCtrl, sceGe_user, sceAudio and sceSasCore. These keep guest
// timing and callbacks behaving like hardware (vblank-paced input reads, GE
// list completion callbacks, blocking audio output); the drawing and the
// mixing themselves live under gpu/ and audio/.
#if defined(__vita__)
#include "psprecomp/log_printf.hpp"
#include "platform/vita_platform.hpp"
#include "platform/vita_settings.hpp"
#include <thread>
#include "cheats/cheats.hpp"
#endif
#include "gpu/soft_raster.hpp"
#include "bench/pmu.hpp"  // (all platforms: on_game_flip is empty but on the Vita)
#if defined(__vita__)
#include "gpu/gxm_renderer.hpp"
#include "gpu/draw_geometry_loan.hpp"
#include "portablekit/benchmark_switches.hpp"
#include "bench/timed_tests.hpp"
#include <cstdlib>
#include <cstring>
#endif
#include "../profile.hpp"
#include "hle_common.hpp"
#include "kernel/stall_watchdog.hpp"
#include "kernel/fast_loading.hpp"
#include "kernel/load_trace.hpp"

#include "overlays.hpp"
#include "system.hpp"

#include "audio/audio_sink.hpp"
#include "audio/sas_core.hpp"

#include "psprecomp/common.hpp"

#include "camera_probe.hpp"
#include "camera/camera_input.hpp"
#include "camera/camera_driver.hpp"
#include "input/bindings.hpp"
#include "settings/settings.hpp"
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <utility>
#include <vector>
#if defined(__vita__)
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <pthread.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#endif

namespace portablekit {
namespace {

// <prefix>_TRACE_PACING=N prints the calls that pace a game's frames -- the
// flip, the vblank waits, the controller reads and the vcount -- with the
// emulated time, the vblank count, how far into the vblank period the call
// came and the calling thread, N lines of them (3000 when N is not a
// number), from vblank <prefix>_TRACE_PACING_FROM on (0 by default). It is
// what a question like "how many vblanks does this game's frame take, and
// which call waits them" is answered with.
void trace_pacing(const char *call, std::int64_t value = -1) {
    static const long limit = [] {
        const char *text = portablekit::env("TRACE_PACING");
        if (text == nullptr) return 0L;
        const long n = std::strtol(text, nullptr, 10);
        return n > 1 ? n : 3000L;
    }();
    static const std::uint64_t from = [] {
        const char *text = portablekit::env("TRACE_PACING_FROM");
        return text != nullptr ? std::strtoull(text, nullptr, 10) : 0ull;
    }();
    static long lines = 0;
    if (lines >= limit || kernel().vblank_count() < from) return;
    ++lines;
    const std::uint64_t now = kernel().now_us();
    const Thread *thread = kernel().current_thread();
    ::portablekit::log_printf("[pacing] %12.3f ms v%-7llu +%5llu us %-20s %s", static_cast<double>(now) / 1000.0,
                static_cast<unsigned long long>(kernel().vblank_count()),
                static_cast<unsigned long long>(now - kernel().last_vblank_us()),
                thread != nullptr ? thread->name.c_str() : "?", call);
    if (value >= 0) ::portablekit::log_printf(" %lld", static_cast<long long>(value));
    ::portablekit::log_printf("\n");
    if (lines == limit) std::fflush(stdout);
}

constexpr std::uint32_t kEdramBase = 0x04000000u;
constexpr std::uint32_t kEdramSize = 0x00200000u;
constexpr std::uint32_t kAudioSampleRate = 44'100u;

struct DisplayState {
    std::uint32_t mode{};
    std::uint32_t width{480u};
    std::uint32_t height{272u};
    std::uint32_t framebuffer{};
    std::uint32_t buffer_width{};
    std::uint32_t pixel_format{};
};

struct GeCallback {
    std::uint32_t signal_function{};
    std::uint32_t signal_argument{};
    std::uint32_t finish_function{};
    std::uint32_t finish_argument{};
};

struct GeList {
    std::uint32_t pc{};
    std::uint32_t stall{};
    std::int32_t callback{-1};
    bool done{};
};

struct AudioChannel {
    bool reserved{};
    std::uint32_t samples{};
    std::uint32_t format{};
    // Virtual time at which everything handed to this channel has finished
    // playing, and the host ring position its next frames are mixed at.
    std::uint64_t queued_until_us{};
    std::uint64_t cursor{};
};

struct MediaState {
    DisplayState display;
    std::uint32_t ctrl_cycle{};
    std::uint32_t ctrl_mode{};
    std::map<std::int32_t, GeCallback> ge_callbacks;
    std::int32_t next_ge_callback{};
    std::map<std::uint32_t, GeList> ge_lists;
    std::uint32_t next_ge_list{1u};
    std::array<AudioChannel, 8> audio{};
    // The Output2 channel, reserved through sceAudioOutput2Reserve rather than
    // chosen by the guest. -1 when it has not been reserved.
    std::int32_t output2_channel{-1};
    gpu::GeState ge;
};

MediaState &media() {
    static MediaState state;
    return state;
}

// Runs a display list: the GE state machine produces draw calls for the
// renderer and raises the guest's signal/finish callbacks in interrupt context.
// A GE block transfer, row by row. A source in a framebuffer the renderer drew
// is written back to guest memory first: the game copies the last frame of a
// hunt this way and textures the quest reward screen's background from it.
void block_transfer(Runtime &rt, const gpu::BlockTransfer &transfer) {
    psprecomp::GuestMemory &memory = rt.memory();
    const std::size_t row_bytes = static_cast<std::size_t>(transfer.width) * transfer.bytes_per_pixel;
    for (std::uint32_t row = 0; row < transfer.height; ++row) {
        const std::uint32_t from =
            transfer.source +
            ((transfer.source_y + row) * transfer.source_stride + transfer.source_x) * transfer.bytes_per_pixel;
        const std::uint32_t to = transfer.destination + ((transfer.destination_y + row) * transfer.destination_stride +
                                                          transfer.destination_x) *
                                                             transfer.bytes_per_pixel;
        const std::uint8_t *source = memory.raw_pointer(from, row_bytes);
        std::uint8_t *destination = memory.raw_pointer(to, row_bytes);
        if (source == nullptr || destination == nullptr) {
            log_once("ge-transfer-range", "[ge] block transfer outside guest memory skipped");
            return;
        }
        std::memmove(destination, source, row_bytes);
    }
#if defined(__vita__)
    if (gpu::gxm::available()) gpu::gxm::block_transfer(transfer);
#endif
}

// A finish or signal interrupt for the guest, as a callback asks.
void queue_ge_signal(const GeCallback *callback, std::uint32_t signal, std::uint32_t pc) {
    static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
    if (trace_ge)
        ::portablekit::log_printf("[ge-trace] signal %08x cb %s\n", signal,
                    callback == nullptr ? "none"
                                        : ((signal & 0x10000u) ? (callback->finish_function ? "finish-fn" : "no-fn")
                                                               : (callback->signal_function ? "signal-fn" : "no-fn")));
    if (callback == nullptr) return;
    const bool finish = (signal & 0x10000u) != 0u;
    const std::uint32_t function = finish ? callback->finish_function : callback->signal_function;
    if (function == 0u) return;
    InterruptCall call{};
    call.function = function;
    call.arguments = {signal & 0xFFFFu, finish ? callback->finish_argument : callback->signal_argument, pc, 0u};
    kernel().queue_interrupt(std::move(call));
}

#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
// The renderer's worker is two threads: one reads the display lists (the
// GE's state, the draws it makes), the other draws them with GXM. True on
// the first.
thread_local bool tl_ge_reader = false;
void ge_pipe_draw(gpu::DrawCall &call);
void ge_pipe_transfer(const gpu::BlockTransfer &transfer);
void ge_pipe_close();
#endif

// Runs a display list from `pc` to its end or its stall address. `signal`
// gets the list's signal and finish commands.
template <typename Signal>
std::uint32_t execute_ge_list(Runtime &rt, std::uint32_t pc, std::uint32_t stall, bool &finished, Signal signal) {
    media().ge.set_signal_sink([&signal](std::uint32_t value, std::uint32_t at) { signal(value, at); });
#if defined(__vita__)
    if (tl_ge_reader) {
        // The worker reading lists hands draws and copies to the one drawing.
        media().ge.set_draw_sink([](gpu::DrawCall &call) { ge_pipe_draw(call); });
        media().ge.set_transfer_sink([](const gpu::BlockTransfer &transfer) { ge_pipe_transfer(transfer); });
    } else if (gpu::gxm::available()) {
        const psprecomp::GuestMemory &memory = rt.memory();
        media().ge.set_draw_sink([&memory](const gpu::DrawCall &call) { gpu::gxm::submit(call, memory); });
    }
    if (!tl_ge_reader)
#endif
    media().ge.set_transfer_sink([&rt](const gpu::BlockTransfer &transfer) { block_transfer(rt, transfer); });
    finished = false;
    try {
        const perf::SplitScope split(perf::Split::Lists);
        pc = media().ge.execute(rt.memory(), pc, stall, finished);
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        // (Draws held for followers go now: the reader may wait for the game.)
        if (tl_ge_reader) ge_pipe_close();
#endif
    } catch (const psprecomp::Error &error) {
        // A malformed list must not take the whole run down: drop it and carry on.
        log_once("ge-list-error", std::string("[ge] display list aborted: ") + error.what());
        finished = true;
    }
    media().ge.set_draw_sink(nullptr);
    media().ge.set_transfer_sink(nullptr);
    media().ge.set_signal_sink(nullptr);
    return pc;
}

#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
// ---- The renderer on a core of its own -------------------------------------
//
// On a PSP the GE draws a display list while the CPU goes on with the game:
// the game hands it a list (sceGeListEnQueue) and later waits for it
// (sceGeListSync / sceGeDrawSync) before it touches what the list reads or
// shows the picture. Dissidia hands over the frame's list just after a flip
// and waits for it just before the next, so a whole frame of the game's code
// runs while the list is drawn. Here the lists and the flips go to a thread
// on the Vita's second core in the order the game gave them, and the game's
// thread waits only where the game itself waits for the GE. The signal and
// finish interrupts the lists raise reach the game when it next waits or
// hands over a list (Dissidia waits right after each list in any case).
struct GeWorker {
    struct Job {
        bool flip{};
        std::uint32_t list{};        // flip == false: the list to run
        GeCallback callback{};       // its callbacks, as they were when it was handed over
        bool has_callback{};
        std::uint32_t framebuffer{};  // flip == true: the guest's framebuffer
        std::uint64_t pad_us{};       // when the pad was read for the picture this flip shows
    };
    struct Signal {
        GeCallback callback;
        bool has_callback;
        std::uint32_t signal, pc;
    };
    std::mutex mutex;
    std::condition_variable wake;  // a job came
    std::condition_variable idle;  // a job ended
    std::deque<Job> jobs;
    // Jobs taken by the reading thread and not yet all drawn.
    unsigned busy{};
    bool started{};
    bool threaded{};
    std::vector<Signal> signals;
    Runtime *rt{};
};

GeWorker &ge_worker() {
    static GeWorker *worker = new GeWorker;  // never destroyed: the thread may outlive main's statics
    return *worker;
}

std::uint64_t vita_now_us() { return gpu::gxm::clock_us(); }

// When the game read the pad for the frame being built, and for the one
// before (whose list the next flip shows).
std::uint64_t g_frame_pad_us = 0u, g_previous_frame_pad_us = 0u;
bool g_pad_read_this_frame = false;

// ---- From the reading thread to the drawing one ----------------------------
//
// A ring of items in the order the lists made them: draws (a copy of the
// GE's state for each, with its bones), block transfers, flips, the lists'
// signals, and the end of each job. A job counts as done (sceGeListSync,
// the list's finish signal) only when the drawing thread has reached its
// end, so nothing the game rewrites afterwards is still to be read.
struct PipeItem {
    // DrawLite: a draw made with the same state as the draw before it (equal
    // DrawCall::state_version): only what a prim changes is filled in.
    enum class Kind : std::uint8_t { Draw, DrawLite, Transfer, Flip, Signal, Done } kind{};
    // DrawLite: its own fields are in `fields`, next to the kind, rather than
    // in call (gpu::DrawFields, test 94).
    gpu::DrawFields fields;
    // Draw: the pieces of call's state the reader wrote (gpu::send_state, test
    // 89); the rest is what the drawer already has.
    std::uint64_t pieces{};
    // Draw or DrawLite: the repeated draws after it, drawn with the same state
    // (test 96, the renderer's new design, part 1: the pipe carries a draw and
    // the draws that repeat its state as one item, not one item a draw). A
    // follower is what the renderer reads of a repeated GPU-vertex draw that
    // has no indices and no bones: its vertices, their count and size, its
    // primitive (gpu::gxm never reads its addresses or prim count).
    struct Follower {
        const std::uint8_t *raw_vertices;
        std::uint32_t raw_count;
        std::uint16_t raw_stride;
        gpu::PrimitiveType primitive;
    };
    static constexpr std::uint32_t kFollowers = 32u;  // (16 up to test 111: fewer items to hand over)
    std::uint32_t followers{};
    Follower follow[kFollowers]{};
    gpu::DrawCall call;
    std::array<float, 96> bones{};
    gpu::BlockTransfer transfer{};
    std::uint32_t framebuffer{};
    std::uint64_t pad_us{};
    GeWorker::Signal signal{};
    std::uint32_t list{};
    bool finished{};
    std::uint64_t start_us{};
};

struct GePipe {
    // Room for a whole frame (an overworld frame is some 1,300 items): with
    // 256 the reader waited on the drawer after the 256th, item by item, and
    // each item drawn was a lock and a wake across cores.
    static constexpr std::uint32_t kSlots = 2048u;
    // A full ring waits until this many slots are free again.
    static constexpr std::uint32_t kWakeFree = 512u;
    std::unique_ptr<PipeItem[]> slots{new PipeItem[kSlots]};
    std::mutex mutex;
    std::condition_variable ready, space;
    // Each on a cache line of its own (test 96): until then the four shared
    // one, and with every draw the reader wrote head and read tail while the
    // drawer wrote tail and read head, so the line crossed between the two
    // cores several times a draw (in test 95's battles, handing a draw over
    // was 39% of the list reader's busy time). The gaps are wider than a
    // cache line (32 bytes on the Cortex-A9), whatever the allocation's
    // alignment.
    char gap0[64]{};
    std::atomic<std::uint32_t> head{0u};  // written by the reader
    char gap1[64]{};
    std::atomic<std::uint32_t> tail{0u};  // written by the drawer
    char gap2[64]{};
    std::atomic<bool> drawer_waiting{false};  // written by the drawer, rarely
    char gap3[64]{};
    std::atomic<bool> reader_waiting{false};  // written by the reader, rarely
    char gap4[64]{};
};

// Test 96: each side's copy of the other's index, read again only when it
// says the ring is full (the reader) or empty (the drawer); fresh at every
// item when switched off (gpu::gxm::pipe_index_cache). Reader thread only:
std::uint32_t g_tail_seen = 0u;

GePipe &ge_pipe() {
    static GePipe *pipe = new GePipe;  // never destroyed, as the worker
    return *pipe;
}

// Time the reader spends waiting for room in the ring (the drawer behind),
// apart from its work (gpu::gxm::note_reader_blocked).
struct ReaderBlocked {
    std::uint64_t start{vita_now_us()};
    gpu::ReaderStage before{static_cast<gpu::ReaderStage>(gpu::g_reader_stage.load(std::memory_order_relaxed))};
    ReaderBlocked() { gpu::reader_stage(gpu::ReaderStage::Waiting); }
    ~ReaderBlocked() {
        gpu::gxm::note_reader_blocked(vita_now_us() - start);
        gpu::reader_stage(before);
    }
};

// The next free slot (waits while the ring is full); publish() hands it over.
void publish(bool urgent = false);

// The last draw item written, not yet handed over: repeated draws after it
// join it as followers (ge_pipe_draw) until anything else comes (reader
// thread only). Every new item, and the reader stopping, hand it over.
PipeItem *g_open = nullptr;
// The list reader's frames (at its flips): test 104's contention test drops
// its odd ones' draws.
std::uint32_t g_reader_frames = 0u;
void ge_pipe_close() {
    if (g_open == nullptr) return;
    g_open = nullptr;
    publish();
}

PipeItem &pipe_slot() {
    ge_pipe_close();
    GePipe &p = ge_pipe();
    const std::uint32_t h = p.head.load(std::memory_order_relaxed);
    // (Slots before the tail seen are free: the acquire that read it orders
    // the drawer's last use of them before this one.)
    if (h - g_tail_seen != GePipe::kSlots && gpu::gxm::pipe_index_cache()) return p.slots[h % GePipe::kSlots];
    while (h - (g_tail_seen = p.tail.load(std::memory_order_acquire)) == GePipe::kSlots) {
        const ReaderBlocked blocked;
        std::unique_lock lock(p.mutex);
        p.reader_waiting.store(true, std::memory_order_seq_cst);
        p.space.wait_for(lock, std::chrono::milliseconds(2), [&] {
            return GePipe::kSlots - (h - p.tail.load(std::memory_order_seq_cst)) >= GePipe::kWakeFree;
        });
        p.reader_waiting.store(false, std::memory_order_relaxed);
    }
    return p.slots[h % GePipe::kSlots];
}

// Hands the slot over. A drawer that has caught up and sleeps is woken for
// an item the game may be waiting on (a flip, a signal, a transfer, the end of
// a list) or once a few dozen draws are waiting, not for every draw: waking it
// for each one (a lock, a notify and a thread switch, thousands of times a
// frame) took the reader most of a frame whenever the drawer kept up (the
// drawing-off test of test 68). Draws left over are taken within the
// drawer's 2 ms timed wait at the latest.
constexpr std::uint32_t kWakeEveryDraws = 32u;
std::uint32_t g_published_since_wake = 0u;  // reader thread only
void publish(bool urgent) {
    GePipe &p = ge_pipe();
    p.head.store(p.head.load(std::memory_order_relaxed) + 1u, std::memory_order_seq_cst);
    ++g_published_since_wake;
    if (p.drawer_waiting.load(std::memory_order_seq_cst) && (urgent || g_published_since_wake >= kWakeEveryDraws)) {
        g_published_since_wake = 0u;
        gpu::gxm::note_drawer_wake();
        std::lock_guard lock(p.mutex);
        p.ready.notify_one();
    }
}

// The state version of the last draw handed over, while the drawer still has
// that draw's state (reader thread only).
std::uint64_t g_sent_version = 0u;
bool g_sent_valid = false;
// The state the drawer holds, as far as full draws' pieces go (gpu::send_state;
// reader thread only). Marked invalid where g_sent_valid is: every piece goes.
gpu::DeltaMirror g_sent_state;

// A slot's vectors keep the largest size they ever held; with 2,048 slots, a
// few huge draws passing through would pin a lot of memory. Large leftover
// capacity is given back before the slot is reused.
// What a pipe slot may keep between uses: 2,048 slots x (64 vertices x 40
// bytes + 384 indices x 2 bytes) is at most about 6.5 MiB.
constexpr std::size_t kSlotKeepVertices = 64u;
constexpr std::size_t kSlotKeepIndices = 384u;

template <typename T> void trim_capacity(std::vector<T> &v, std::size_t next) {
    if (v.capacity() > 16384u && next < v.capacity() / 4u) std::vector<T>().swap(v);
}

void ge_pipe_draw(gpu::DrawCall &call) {
    // (Test 104's contention test, its phase D: on the list reader's odd
    // frames the lists are read and their draws go nowhere. What the drawing
    // thread holds stays what was last sent.)
    if (gpu::gxm::cpu_work() == 3u && (g_reader_frames & 1u) != 0u) return;
    // A repeated draw (the state of the draw before, so the drawer has it)
    // follows the open item if the renderer needs nothing of it but its
    // vertices: GPU vertices, no indices, no bones.
    if (g_open != nullptr && g_open->followers < PipeItem::kFollowers && g_sent_valid &&
        call.state_version == g_sent_version && call.raw_vertices != nullptr && call.vertices.empty() &&
        call.indices.empty() && ((call.vertex_type >> 9u) & 3u) == 0u && call.raw_stride <= 0xFFFFu) {
        g_open->follow[g_open->followers++] = {call.raw_vertices, call.raw_count,
                                               static_cast<std::uint16_t>(call.raw_stride), call.primitive};
        return;
    }
    PipeItem &item = pipe_slot();
    item.followers = 0u;
    trim_capacity(item.call.vertices, call.vertices.size());
    trim_capacity(item.call.indices, call.indices.size());
    if (g_sent_valid && call.state_version == g_sent_version) {
        // The drawer keeps the state of the draw before: about a tenth of the
        // bytes cross from this core to that one.
        item.kind = PipeItem::Kind::DrawLite;
        gpu::DrawCall &c = item.call;
        gpu::take_draw_fields(item.fields, call);
        c.vertices.swap(call.vertices);  // (the reader clears its own at its next draw)
        c.indices.swap(call.indices);
    } else {
        item.kind = PipeItem::Kind::Draw;
        item.pieces = gpu::send_state(call, item.call, g_sent_state);
        item.call.vertices.swap(call.vertices);  // (the reader clears its own at its next draw)
        item.call.indices.swap(call.indices);
        g_sent_version = call.state_version;
        g_sent_valid = call.state_version != 0u;
    }
    // The GE's bones change with the next draw: the draw keeps its own, as
    // many as its vertices weigh (1-8 of 8; 48 bytes each).
    // (Only a skinned draw's: the reader gives every GPU-vertex draw a bones
    // pointer, but both renderers read bones only when the vertex type has
    // weights. Until test 96 every draw copied at least one, 48 bytes and a
    // cache line more for the drawer to fetch.)
    if (call.bone_matrices != nullptr && ((call.vertex_type >> 9u) & 3u) != 0u) {
        const std::size_t bones = ((call.vertex_type >> 14u) & 7u) + 1u;
        std::memcpy(item.bones.data(), call.bone_matrices, bones * 12u * sizeof(float));
        if (item.kind == PipeItem::Kind::DrawLite) item.fields.bone_matrices = item.bones.data();
        else item.call.bone_matrices = item.bones.data();
    } else if (item.kind == PipeItem::Kind::DrawLite) {
        item.fields.bone_matrices = nullptr;  // (not skinned: no bones read)
    }
    // Held for the repeated draws that may follow (handed over by the next
    // item, or when the reader stops); at once with the switch off.
    if (gpu::gxm::grouped_draws()) g_open = &item;
    else publish();
}

void ge_pipe_transfer(const gpu::BlockTransfer &transfer) {
    PipeItem &item = pipe_slot();
    item.kind = PipeItem::Kind::Transfer;
    item.transfer = transfer;
    publish(true);
}

void ge_pipe_signal(const GeWorker::Signal &signal) {
    PipeItem &item = pipe_slot();
    item.kind = PipeItem::Kind::Signal;
    item.signal = signal;
    publish(true);
}

void ge_pipe_flip(std::uint32_t framebuffer, std::uint64_t pad_us, std::uint64_t start_us) {
    ++g_reader_frames;
    g_sent_valid = false;
    g_sent_state.valid = false;
    PipeItem &item = pipe_slot();
    item.kind = PipeItem::Kind::Flip;
    item.framebuffer = framebuffer;
    item.pad_us = pad_us;
    item.start_us = start_us;
    publish(true);
}

void ge_pipe_done(std::uint32_t list, bool finished, std::uint64_t start_us) {
    g_sent_valid = false;
    g_sent_state.valid = false;
    PipeItem &item = pipe_slot();
    item.kind = PipeItem::Kind::Done;
    item.list = list;
    item.finished = finished;
    item.start_us = start_us;
    publish(true);
}

// The end of a job: the game may go on.
void job_drawn(GeWorker &w, std::uint64_t start_us) {
    gpu::gxm::note_worker_busy(vita_now_us() - start_us);
    {
        std::lock_guard guard(w.mutex);
        if (w.busy != 0u) --w.busy;
    }
    w.idle.notify_all();
}

// Out of memory on a renderer thread: the draw is dropped, its memory given
// back, and the thread goes on. Before, the exception ended the program.
void renderer_out_of_memory(const char *thread, gpu::DrawCall &call) {
    static unsigned said = 0u;
    if (said++ < 8u)
        std::cout << "[ge] " << thread << " out of memory on a draw: vertex type "
                  << psprecomp::hex32(call.vertex_type) << ", " << call.vertices.size() << " vertices, "
                  << call.indices.size() << " indices; draw dropped" << std::endl;
    std::vector<gpu::Vertex>().swap(call.vertices);
    std::vector<std::uint16_t>().swap(call.indices);
}

// An item's followers (test 96): each drawn as the repeated draw it was, with
// the state the item left in `current`. A follower has no indices and no
// bones; current's indices (the item's own) are emptied first.
void draw_followers(const PipeItem &item, gpu::DrawCall &current, const psprecomp::GuestMemory &memory) {
    if (item.followers == 0u) return;
    current.indices.clear();
    current.vertices.clear();
    current.bone_matrices = nullptr;
    for (std::uint32_t i = 0; i < item.followers; ++i) {
        const PipeItem::Follower &f = item.follow[i];
        current.raw_vertices = f.raw_vertices;
        current.raw_count = f.raw_count;
        current.raw_stride = f.raw_stride;
        current.primitive = f.primitive;
        gpu::gxm::submit_repeat(current, memory);
    }
    gpu::gxm::note_handoff_bytes(item.followers * sizeof(PipeItem::Follower));
    gpu::gxm::note_followers(item.followers);
}

void *ge_drawer_main(void *) {
    // Cores 1 and 2 are the renderer's two threads', either on either (core 2
    // also has the audio threads, so neither is pinned).
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
    perf::set_present_thread();
    GeWorker &w = ge_worker();
    GePipe &p = ge_pipe();
    std::uint32_t t = p.tail.load(std::memory_order_relaxed);
    // The last full draw's state, which DrawLite items are drawn with.
    static gpu::DrawCall current;
    // False after a full draw ran out of memory while its state was being
    // copied: `current` may then hold part of that draw's state and part of
    // the one before, so the DrawLite items that lean on it are dropped too,
    // until the next full draw.
    bool current_valid = true;
    // The head seen (test 96): items before it are published, the acquire that
    // read it ordering the reader's writes to them first. Read again only when
    // the drawer reaches it (or at every item with the switch off).
    std::uint32_t head_seen = t;
    for (;;) {
        if (head_seen == t || !gpu::gxm::pipe_index_cache()) head_seen = p.head.load(std::memory_order_acquire);
        if (head_seen == t) {
            gpu::gxm::set_stage(gpu::gxm::Stage::Idle);
            std::unique_lock lock(p.mutex);
            p.drawer_waiting.store(true, std::memory_order_seq_cst);
            p.ready.wait_for(lock, std::chrono::milliseconds(2),
                             [&] { return p.head.load(std::memory_order_seq_cst) != t; });
            p.drawer_waiting.store(false, std::memory_order_relaxed);
            continue;
        }
        gpu::gxm::set_stage(gpu::gxm::Stage::Queue);
        PipeItem &item = p.slots[t % GePipe::kSlots];
        // (Test 66's geometry loan, measured: it changed nothing, and is gone:
        // a slot no longer holds a draw's whole state, test 89.)
        switch (item.kind) {
        case PipeItem::Kind::Draw:
            // (Test 104's contention test, its phase C: every draw of the
            // drawing thread's odd frames dropped here. It changes only at a
            // flip, and the list reader sends a frame's first draw whole, so
            // the frame after is drawn right.)
            if (gpu::gxm::cpu_work() == 2u && gpu::gxm::odd_frame()) break;
            gpu::gxm::set_stage(gpu::gxm::Stage::Handoff);
            gpu::gxm::note_handoff_bytes(64u + static_cast<std::size_t>(__builtin_popcountll(item.pieces)) *
                                                   gpu::StateDelta::kPiece +
                                         item.call.vertices.size() * sizeof(gpu::Vertex) +
                                         item.call.indices.size() * sizeof(std::uint16_t));
            try {
                // Its state's changed pieces into the drawer's, and its geometry
                // (gpu::take_state): the rest of the state is the draw before's.
                gpu::take_state(current, item.call, item.pieces);
                current_valid = true;
                gpu::gxm::submit(current, w.rt->memory());
                draw_followers(item, current, w.rt->memory());
            } catch (const std::bad_alloc &) {
                renderer_out_of_memory("drawer", current);
            }
            break;
        case PipeItem::Kind::DrawLite: try {
            if (!current_valid || (gpu::gxm::cpu_work() == 2u && gpu::gxm::odd_frame())) break;
            gpu::gxm::set_stage(gpu::gxm::Stage::Handoff);
            gpu::DrawCall &c = item.call;
            gpu::gxm::note_handoff_bytes(64u + c.vertices.size() * sizeof(gpu::Vertex) +
                                         c.indices.size() * sizeof(std::uint16_t));
            gpu::give_draw_fields(current, item.fields);
            // The geometry changes hands; the slot keeps current's old buffers
            // for the reader to overwrite.
            current.vertices.swap(c.vertices);
            current.indices.swap(c.indices);
            gpu::gxm::submit_repeat(current, w.rt->memory());
            draw_followers(item, current, w.rt->memory());
            break;
        } catch (const std::bad_alloc &) {
            renderer_out_of_memory("drawer", current);
            break;
        }
        // Out of memory in the items below ended the drawer thread (an
        // exception leaving a thread's function is std::terminate). The
        // flip's job_drawn must run whatever happens: without it w.busy never
        // falls and the game waits in ge_worker_wait() for good.
        case PipeItem::Kind::Transfer:
            gpu::gxm::set_stage(gpu::gxm::Stage::List);
            try {
                block_transfer(*w.rt, item.transfer);
            } catch (const std::bad_alloc &) {
                std::cout << "[ge] drawer out of memory on a block transfer; dropped" << std::endl;
            }
            break;
        case PipeItem::Kind::Flip:
            try {
                gpu::gxm::flip(item.framebuffer, item.pad_us);
            } catch (const std::bad_alloc &) {
                std::cout << "[ge] drawer out of memory on a flip" << std::endl;
            }
            job_drawn(w, item.start_us);
            break;
        case PipeItem::Kind::Signal: try {
            std::lock_guard guard(w.mutex);
            w.signals.push_back(item.signal);
            break;
        } catch (const std::bad_alloc &) {
            std::cout << "[ge] drawer out of memory on a list signal; dropped" << std::endl;
            break;
        }
        case PipeItem::Kind::Done:
            {
                std::lock_guard guard(w.mutex);
                if (const auto found = media().ge_lists.find(item.list); found != media().ge_lists.end())
                    found->second.done = item.finished;
            }
            job_drawn(w, item.start_us);
            break;
        }
        gpu::gxm::set_stage(gpu::gxm::Stage::Recycle);
        // A drawn slot gives back any sizeable vertex or index memory. Each of
        // the 2,048 slots otherwise kept the largest draw that ever passed
        // through it: in long battles that grew to the whole 200 MiB heap
        // (test 56: the list reader, then the game, out of memory).
        if (item.kind == PipeItem::Kind::Draw || item.kind == PipeItem::Kind::DrawLite) {
            if (item.call.vertices.capacity() > kSlotKeepVertices) std::vector<gpu::Vertex>().swap(item.call.vertices);
            if (item.call.indices.capacity() > kSlotKeepIndices) std::vector<std::uint16_t>().swap(item.call.indices);
        }
        gpu::gxm::set_stage(gpu::gxm::Stage::Queue);
        ++t;
        p.tail.store(t, std::memory_order_seq_cst);
        if (p.reader_waiting.load(std::memory_order_seq_cst) &&
            GePipe::kSlots - (p.head.load(std::memory_order_acquire) - t) >= GePipe::kWakeFree) {
            std::lock_guard lock(p.mutex);
            p.space.notify_one();
        }
    }
    return nullptr;
}

void ge_worker_run_job(GeWorker &w, const GeWorker::Job &job, std::uint64_t start_us) {
    Runtime &rt = *w.rt;
    if (job.flip) {
        ge_pipe_flip(job.framebuffer, job.pad_us, start_us);
        media().ge.set_raw_vertices(gpu::gxm::gpu_vertices());
        return;
    }
    std::uint32_t pc = 0u, stall = 0u;
    bool known = false;
    {
        std::lock_guard guard(w.mutex);
        if (const auto found = media().ge_lists.find(job.list); found != media().ge_lists.end()) {
            pc = found->second.pc;
            stall = found->second.stall;
            known = true;
        }
    }
    bool finished = false;
    if (known) {
        pc = execute_ge_list(rt, pc, stall, finished, [&job](std::uint32_t signal, std::uint32_t at) {
            ge_pipe_signal(GeWorker::Signal{job.callback, job.has_callback, signal, at});
        });
        // Where the list goes on from (a later job for it starts here); whether
        // it is done is said when its draws are drawn.
        std::lock_guard guard(w.mutex);
        if (const auto found = media().ge_lists.find(job.list); found != media().ge_lists.end()) {
            found->second.pc = pc;
            if (!finished) found->second.done = false;
        }
    }
    ge_pipe_done(job.list, known ? finished : true, start_us);
}

void *ge_worker_main(void *) {
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2);
    perf::set_present_thread();  // its time is not the game thread's
    tl_ge_reader = true;
    GeWorker &w = ge_worker();
    for (;;) {
        GeWorker::Job job;
        {
            std::unique_lock lock(w.mutex);
            if (w.jobs.empty()) gpu::gxm::set_reader_busy(false);
            w.wake.wait(lock, [&w] { return !w.jobs.empty(); });
            job = w.jobs.front();
            w.jobs.pop_front();
            ++w.busy;
        }
        gpu::gxm::set_reader_busy(true);
        const std::uint64_t start_us = vita_now_us();
        struct JobTime {
            std::uint64_t start;
            ~JobTime() { gpu::gxm::note_reader_job(vita_now_us() - start); }
        } const job_time{start_us};
        try {
            ge_worker_run_job(w, job, start_us);
        } catch (const std::bad_alloc &) {
            static unsigned said = 0u;
            if (said++ < 8u)
                std::cout << "[ge] list reader out of memory in list " << psprecomp::hex32(job.list)
                          << "; the rest of the list is dropped" << std::endl;
            // The game waits on this list: it ends here.
            if (!job.flip) ge_pipe_done(job.list, true, start_us);
        }
    }
    return nullptr;
}

// Whether lists and flips go to the worker. Changed only between frames,
// with the worker idle.
bool ge_threaded() { return ge_worker().threaded; }

void ge_worker_post(Runtime &rt, GeWorker::Job job) {
    GeWorker &w = ge_worker();
    if (!w.started) {
        w.rt = &rt;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setstacksize(&attributes, 1u << 20u);
        pthread_t drawer, reader;
        // The drawing thread first: the reading one hands it everything.
        if (pthread_create(&drawer, &attributes, ge_drawer_main, nullptr) != 0 ||
            (pthread_detach(drawer), pthread_create(&reader, &attributes, ge_worker_main, nullptr) != 0)) {
            pthread_attr_destroy(&attributes);
            std::cout << "[gxm] the renderer's threads did not start; drawing on the game's thread" << std::endl;
            w.threaded = false;
            gpu::gxm::set_render_thread(false);
            return;
        }
        pthread_attr_destroy(&attributes);
        pthread_detach(reader);
        w.started = true;
    }
    {
        std::lock_guard guard(w.mutex);
        w.jobs.push_back(job);
    }
    w.wake.notify_one();
}

// The game's interrupts from lists the worker ran. Game thread only.
void deliver_ge_signals() {
    GeWorker &w = ge_worker();
    std::vector<GeWorker::Signal> signals;
    {
        std::lock_guard guard(w.mutex);
        if (w.signals.empty()) return;
        signals.swap(w.signals);
    }
    for (const GeWorker::Signal &signal : signals)
        queue_ge_signal(signal.has_callback ? &signal.callback : nullptr, signal.signal, signal.pc);
}

// Waits until the worker has nothing left, or (list != 0) until that list
// is done. The wait is the game's time spent on the renderer.
// Whether the worker has finished `list` (0: everything). Called with w.mutex held.
bool ge_list_finished(GeWorker &w, std::uint32_t list) {
    if (w.jobs.empty() && !w.busy) return true;
    if (list == 0u) return false;
    const auto found = media().ge_lists.find(list);
    if (found == media().ge_lists.end() || found->second.done) {
        // Done, unless a later job (a stall update) still runs it.
        for (const GeWorker::Job &job : w.jobs)
            if (!job.flip && job.list == list) return false;
        return true;
    }
    return false;
}

// As ge_worker_wait, for at most `limit`: false when the list is not finished by then (test 218).
bool ge_worker_wait_for(std::uint32_t list, std::chrono::milliseconds limit) {
    GeWorker &w = ge_worker();
    if (!w.started) return true;
    const perf::Clock::time_point start = perf::Clock::now();
    bool finished;
    {
        std::unique_lock lock(w.mutex);
        finished = w.idle.wait_for(lock, limit, [&w, list] { return ge_list_finished(w, list); });
    }
    const perf::Clock::duration waited = perf::Clock::now() - start;
    perf::add_render_time(waited);
    gpu::gxm::note_game_wait(
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(waited).count()));
    return finished;
}

void ge_worker_wait(std::uint32_t list = 0u) {
    GeWorker &w = ge_worker();
    if (!w.started) return;
    const perf::Clock::time_point start = perf::Clock::now();
    {
        std::unique_lock lock(w.mutex);
        w.idle.wait(lock, [&w, list] { return ge_list_finished(w, list); });
    }
    const perf::Clock::duration waited = perf::Clock::now() - start;
    perf::add_render_time(waited);
    gpu::gxm::note_game_wait(
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(waited).count()));
    deliver_ge_signals();
}

void note_pad_read() {
    if (!g_pad_read_this_frame) {
        g_pad_read_this_frame = true;
        g_frame_pad_us = vita_now_us();
    }
}
#endif

void run_ge_list(Runtime &rt, std::uint32_t id) {
    auto found = media().ge_lists.find(id);
    if (found == media().ge_lists.end()) return;
    GeList &list = found->second;
    const GeCallback *callback = nullptr;
    if (const auto cb = media().ge_callbacks.find(list.callback); cb != media().ge_callbacks.end())
        callback = &cb->second;
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
    if (ge_threaded()) {
        GeWorker::Job job;
        job.list = id;
        if (callback != nullptr) {
            job.callback = *callback;
            job.has_callback = true;
        }
        deliver_ge_signals();
        ge_worker_post(rt, job);
        if (ge_threaded()) return;
    }
#endif
    const perf::Clock::time_point start = perf::Clock::now();
    bool finished = false;
    list.pc = execute_ge_list(rt, list.pc, list.stall, finished, [callback](std::uint32_t signal, std::uint32_t pc) {
        queue_ge_signal(callback, signal, pc);
    });
    list.done = finished;
    perf::add_render_time(perf::Clock::now() - start);
}


// The emulated time of the vblank the frame being flipped started from. A
// game at 30 frames a second starts a frame every other vblank, when its
// vblank handler has counted two since the last one; the flip comes when the
// frame's code has run, and on a slower machine that is often after the
// vblank between, so the latest vblank is not the frame's own. Frames are
// kept on a grid of the game's frame (GameProfile::frame_vblanks) from the
// one before: the latest start on that grid not after the latest vblank. A
// flip that comes before a whole step, or two steps late, starts the grid
// again at its latest vblank.
std::uint64_t frame_start_us(std::uint64_t latest_vblank_us) {
    static std::uint64_t previous = 0u;
    static bool known = false;
    static const std::uint64_t kStep = std::max<std::uint64_t>(portablekit::game().frame_vblanks, 1u) * kVBlankPeriodUs;
    std::uint64_t start = latest_vblank_us;
    if (known && latest_vblank_us >= previous + kStep && latest_vblank_us < previous + 3u * kStep)
        start = previous + kStep * ((latest_vblank_us - previous) / kStep);
    previous = start;
    known = true;
    return start;
}

void present_frame(Runtime &rt) {
    static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
    if (trace_ge) ::portablekit::log_printf("[ge-trace] flip %08x\n", media().display.framebuffer);
    load_trace::note_flip();
    if (gpu::soft::active()) gpu::soft::flip(media().display.framebuffer);
    // Overlays are swapped between frames; re-check before drawing the next one.
    revalidate_overlays(rt);
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
    vita::note_flip();
    {
        // The list drawn since the last flip was built in the frame before
        // this one: its pad read is the one the picture answers.
        const std::uint64_t pad_us = g_previous_frame_pad_us;
        g_previous_frame_pad_us = g_pad_read_this_frame ? g_frame_pad_us : 0u;
        g_pad_read_this_frame = false;
        if (ge_threaded()) {
            GeWorker::Job job;
            job.flip = true;
            job.framebuffer = media().display.framebuffer;
            job.pad_us = pad_us;
            ge_worker_post(rt, job);
        } else {
            gpu::gxm::flip(media().display.framebuffer, pad_us);
            media().ge.set_raw_vertices(gpu::gxm::gpu_vertices());
        }
        // Between frames: the place to change where the renderer runs.
        if (gpu::gxm::render_thread() != ge_threaded()) {
            ge_worker_wait();
            ge_worker().threaded = gpu::gxm::render_thread();
            std::cout << "[gxm] rendering " << (ge_threaded() ? "on its own core" : "on the game's thread")
                      << std::endl;
        }
    }
#endif
    (void)rt;
    perf::end_frame(kernel().now_us());
}

// One sample of the pad, as the game reads it.
struct CtrlSample {
    std::uint32_t buttons = 0u;
    std::uint8_t analog_x = 0x80u;
    std::uint8_t analog_y = 0x80u;
    std::uint8_t right_x = 0x80u;
    std::uint8_t right_y = 0x80u;
};

// The extra buttons of the last sample the game took.
std::uint32_t &sampled_extra() {
    static std::uint32_t extra = 0u;
    return extra;
}

#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
// SELECT held for most of a second opens the Settings page: Cheats (the
// cheat file's cheats, on and off), then the switches that vita_platform.cpp
// and the port register (kept in ux0:data/D012/vita_settings.ini) on three
// pages by their keys: Game, Display and system, Developer (with the
// measurements).
// The game waits while it is up. Enter turns the row under the cursor on or
// off, back goes up a page and closes the menu from the top one.
// Opened only from the game's own pad reads (may_open): the latch is sampled
// at vblank, inside whatever system call is waiting then, and the menu held
// that call (and with it the whole game) without ever reaching the screen.

// Shows a list and waits for its answer: a row, or -1 for back (also when
// the list never reaches the screen: the game is given back after a second
// rather than frozen).
int vita_menu_list(const std::string &title, std::vector<vita::ListRow> rows, int cursor) {
    const unsigned draws = vita::dialog_draws();
    vita::open_list(title, std::move(rows), cursor);
    const auto opened = std::chrono::steady_clock::now();
    int answer = -1;
    while ((answer = vita::take_dialog_answer()) == -1) {
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        if (vita::dialog_draws() == draws && std::chrono::steady_clock::now() - opened > std::chrono::seconds(1)) {
            std::cout << "[settings] the menu was not drawn; closed it" << std::endl;
            return -1;
        }
    }
    return answer < 0 ? -1 : answer;
}

void vita_cheats_page() {
    int cursor = 0;
    for (;;) {
        const cheats::Overview overview = cheats::overview();
        // Only the cheats that can work here; `index` is each row's place in the file.
        std::vector<vita::ListRow> rows;
        std::vector<std::size_t> index;
        for (std::size_t i = 0; i < overview.cheats.size(); ++i) {
            const cheats::CheatRow &cheat = overview.cheats[i];
            if (cheat.changes_code || cheat.action_replay) continue;
            vita::ListRow row;
            row.title = cheat.name;
            row.detail = cheat.enabled ? "On" : "Off";
            rows.push_back(std::move(row));
            index.push_back(i);
        }
        if (rows.empty()) {
            vita::ListRow row;
            row.title = "No cheats";
            row.detail = overview.file.string();
            row.selectable = false;
            rows.push_back(std::move(row));
        }
        const int answer = vita_menu_list("Settings - Cheats", std::move(rows), cursor);
        if (answer < 0 || static_cast<std::size_t>(answer) >= index.size()) return;
        cursor = answer;
        const std::size_t chosen = index[static_cast<std::size_t>(answer)];
        cheats::set_enabled(chosen, !overview.cheats[chosen].enabled);
    }
}

// Which page a toggle is on, by its key.
enum class Page { game, display, developer };
Page page_of(const std::string &key) {
    if (key.rfind("camera.", 0) == 0 || key.rfind("game.", 0) == 0 || key == "system.cross_confirms") return Page::game;
    if (key.rfind("render.", 0) == 0 || key.rfind("system.", 0) == 0) return Page::display;
    return Page::developer;
}

// One page of toggles; the developer page also has the measurements, which
// close the menu (true) when chosen.
bool vita_toggle_page(const std::string &title, Page page) {
    namespace settings = vita::settings;
    int cursor = 0;
    for (;;) {
        std::vector<settings::Toggle> toggles;
        for (settings::Toggle &t : settings::toggles())
            if (page_of(t.key) == page) toggles.push_back(std::move(t));
        std::vector<vita::ListRow> rows;
        // The developer page's measurements come first.
        int actions = 0;
        if (page == Page::developer) {
            const bool counting = stall_watchdog::counting_build();
            const std::vector<std::pair<std::string, std::string>> measure = {
                {"Record CPU profile (30 s)", "Keep playing; do not open this menu for 30 s"},
                {"Record GPU profile (40 s)", "In a heavy scene; keep playing for 40 s"},
                {"Test world map drawing", "On the world map; drawing comes back by itself"},
                {"Test renderer changes", "On the world map, about 2 minutes; settings come back by themselves"},
            };
            for (const auto &[name, help] : measure) {
                vita::ListRow row;
                row.title = name;
                row.detail = help;
                rows.push_back(std::move(row));
            }
            if (counting) {
                vita::ListRow row;
                row.title = "Count guest instructions (30 s)";
                row.detail = "Counts what the game runs here";
                rows.push_back(std::move(row));
            }
            actions = static_cast<int>(rows.size());
        }
        for (const settings::Toggle &t : toggles) {
            vita::ListRow row;
            // An option of another toggle: indented under it.
            const std::string indent = t.parent.empty() ? "" : "      ";
            row.title = indent + t.label + ":  " + (t.get() ? "On" : "Off");
            row.detail = indent + t.help;
            rows.push_back(std::move(row));
        }
        if (rows.empty()) {
            vita::ListRow row;
            row.title = "Nothing here yet";
            row.selectable = false;
            rows.push_back(std::move(row));
        }
        const int answer = vita_menu_list(title, std::move(rows), cursor);
        if (answer < 0) return false;
        cursor = answer;
        if (answer < actions) {
            if (answer == 0) portablekit::bench::request_cpu_profile_here();
            else if (answer == 1) gpu::gxm::request_gpu_profile();
            else if (answer == 2) portablekit::bench::request_map_draw_test();
            else if (answer == 3) portablekit::bench::request_render_memory_test();
            else stall_watchdog::count_instructions("counted here", 30u);
            return true;
        }
        const std::size_t chosen = static_cast<std::size_t>(answer - actions);
        if (chosen >= toggles.size()) return false;
        settings::set(toggles[chosen].key, !toggles[chosen].get());
    }
}

void vita_settings_menu(vita::Pad &pad, bool may_open) {
    constexpr std::uint32_t kSelect = 0x000001u;
    static std::chrono::steady_clock::time_point since{};
    static bool held = false, muted = false;
    // After the menu the game gets no button until all of them are let go.
    if (muted) {
        if (pad.buttons == 0u) muted = false;
        pad.buttons = 0u;
        return;
    }
    if ((pad.buttons & kSelect) == 0u) {
        held = false;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!held) {
        held = true;
        since = now;
    }
    if (!may_open || now - since < std::chrono::milliseconds(700) || vita::dialog_is_open()) return;
    held = false;
    std::cout << "[settings] menu opened" << std::endl;
    // (The game is stopped while the menu is open: no freeze reports for it.)
    stall_watchdog::note_menu(true);
    int cursor = 0;
    for (;;) {
        std::vector<vita::ListRow> rows(4);
        rows[0].title = "Cheats";
        rows[0].detail = "Turn the cheat file's cheats on and off";
        rows[1].title = "Game";
        rows[1].detail = "Camera, costumes, buttons";
        rows[2].title = "Display and system";
        rows[2].detail = "Anti-aliasing, clocks";
        rows[3].title = "Developer";
        rows[3].detail = "Measurements, and engine switches for comparing";
        const int answer = vita_menu_list("Settings", std::move(rows), cursor);
        if (answer < 0) break;
        cursor = answer;
        if (answer == 0) vita_cheats_page();
        else if (answer == 1) vita_toggle_page("Settings - Game", Page::game);
        else if (answer == 2) vita_toggle_page("Settings - Display and system", Page::display);
        else if (vita_toggle_page("Settings - Developer", Page::developer)) break;
    }
    vita::close_dialog();
    stall_watchdog::note_menu(false);
    muted = true;
    pad.buttons = 0u;
}
#endif

CtrlSample sample_ctrl(bool from_game = true) {
    CtrlSample sample;
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
    {
        vita::Pad pad = vita::read_pad();
        vita_settings_menu(pad, from_game);
        note_pad_read();
        sample.buttons = pad.buttons;
        stall_watchdog::note_pad(sample.buttons);
        fast_loading::note_buttons(sample.buttons != 0u);
        sample.analog_x = pad.lx;
        sample.analog_y = pad.ly;
        sample.right_x = pad.rx;
        sample.right_y = pad.ry;
    }
#endif
    return sample;
}

// Writes `count` SceCtrlData entries of the same sample.
void write_ctrl_buffer(psprecomp::GuestMemory &memory, std::uint32_t address, std::uint32_t count,
                       const CtrlSample &sample) {
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t entry = address + i * 16u;
        memory.store32(entry, static_cast<std::uint32_t>(kernel().now_us()));
        memory.store32(entry + 4u, sample.buttons);
        memory.store8(entry + 8u, sample.analog_x);
        memory.store8(entry + 9u, sample.analog_y);
        // Bytes 10 and 11 are the HD release's second stick, not padding.
        // Leaving them zero reads as a full diagonal deflection and turns
        // the camera every frame; 0x80 is the centre the guest tests for.
        memory.store8(entry + 10u, sample.right_x);
        memory.store8(entry + 11u, sample.right_y);
        for (std::uint32_t j = 12u; j < 16u; ++j) memory.store8(entry + j, 0u);
    }
}

// The latch: which buttons went down and which came up since the game last
// read it. The PSP samples the pad once a vblank and accumulates the edges
// between reads, so a press shorter than the game's frame is still seen.
struct CtrlLatch {
    bool sampling = false;
    std::uint32_t previous = 0u;
    std::uint32_t make = 0u;
    std::uint32_t release = 0u;
    std::uint32_t samples = 0u;
};

CtrlLatch &ctrl_latch() {
    static CtrlLatch latch;
    return latch;
}

void sample_latch() {
    CtrlLatch &latch = ctrl_latch();
    const std::uint32_t now = sample_ctrl(false).buttons;
    latch.make |= now & ~latch.previous;
    latch.release |= latch.previous & ~now;
    latch.previous = now;
    ++latch.samples;
}

// SceCtrlLatch: make, break, press, release. Reading it starts the next
// accumulation. Returns the number of samples since the last read.
std::uint32_t read_latch(psprecomp::GuestMemory &memory, std::uint32_t address) {
    CtrlLatch &latch = ctrl_latch();
    if (!latch.sampling) {
        // Start sampling the first time a game asks; until then there were
        // no edges to see.
        latch.sampling = true;
        latch.previous = sample_ctrl().buttons;
        kernel().add_vblank_hook(sample_latch);
    }
    if (address != 0u) {
        memory.store32(address, latch.make);
        memory.store32(address + 4u, latch.release);
        memory.store32(address + 8u, latch.previous);
        memory.store32(address + 12u, ~latch.previous);
    }
    const std::uint32_t samples = latch.samples;
    latch.make = 0u;
    latch.release = 0u;
    latch.samples = 0u;
    return samples;
}

bool ctrl_reads_wait() {
    static const bool value = portablekit::env("CTRL_READ_WAITS") != nullptr;
    return value;
}

// Samples the pad has taken since the game last read the buffer: one a
// vblank, at most the 64 the PSP's ring holds.
std::uint32_t &ctrl_unread() {
    static std::uint32_t unread = 0u;
    return unread;
}

// Set while a read waits for the next sample: that sample is the read's.
bool &ctrl_read_waiting() {
    static bool waiting = false;
    return waiting;
}

// Takes up to `count` of the samples not read yet, and returns how many.
// Counting starts at the first read, as sampling does on the PSP once a game
// asks for it; until then a read waits for the next vblank.
std::uint32_t take_ctrl_samples(std::uint32_t count) {
    static bool counting = false;
    if (!counting) {
        counting = true;
        kernel().add_vblank_hook([] {
            if (std::exchange(ctrl_read_waiting(), false)) return;
            ctrl_unread() = std::min<std::uint32_t>(ctrl_unread() + 1u, 64u);
        });
    }
    if (ctrl_reads_wait()) return 0u;
    const std::uint32_t taken = std::min(ctrl_unread(), count);
    ctrl_unread() = 0u;
    return taken;
}

void register_display_ctrl(HleRegistrar &hle) {
    hle.add("sceDisplay", "sceDisplaySetMode", [](Runtime &, AllegrexContext &ctx) {
        media().display.mode = arg(ctx, 0);
        media().display.width = arg(ctx, 1);
        media().display.height = arg(ctx, 2);
        kernel().finish(ctx, 0u);
    });
    // The guest flipping the framebuffer is the end of a frame.
    hle.add("sceDisplay", "sceDisplaySetFrameBuf", [](Runtime &rt, AllegrexContext &ctx) {
        media().display.framebuffer = arg(ctx, 0);
        media().display.buffer_width = arg(ctx, 1);
        media().display.pixel_format = arg(ctx, 2);
        trace_pacing("sceDisplaySetFrameBuf");
        portablekit::pmu::on_game_flip();  // (test 212: the performance counters, with d012_pmu.skprx)
        stall_watchdog::note_frame();
        present_frame(rt);
        kernel().finish(ctx, 0u);
    });

    // When pad input cancels the console's idle timer: there is none here.
    hle.add("sceCtrl", "sceCtrlSetIdleCancelThreshold", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, 0u);
    });
    hle.add("sceCtrl", "sceCtrlSetSamplingCycle", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t previous = media().ctrl_cycle;
        media().ctrl_cycle = arg(ctx, 0);
        kernel().finish(ctx, previous);
    });
    hle.add("sceCtrl", "sceCtrlSetSamplingMode", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t previous = media().ctrl_mode;
        media().ctrl_mode = arg(ctx, 0);
        // The mode is recorded but not acted on: the game subtracts 128 from Lx
        // unconditionally, so reporting the neutral 0x80 is right in both modes.
        if (portablekit::env("TRACE_PAD") != nullptr && media().ctrl_mode != previous)
            std::cout << "[pad] sceCtrlSetSamplingMode " << media().ctrl_mode << "\n";
        kernel().finish(ctx, previous);
    });
    // Reading the controller buffer returns the samples taken since the last
    // read, and waits for the next one only when there are none. The PSP
    // samples the pad once a vblank into a ring the read drains, so a game
    // that reads once a frame, after a vblank has passed, is not held up by
    // it: Purun's main loop reads it straight after the flip, and waiting
    // there cost it a vblank a frame. <prefix>_CTRL_READ_WAITS=1 always
    // waits for the next vblank, as the framework did before.
    hle.add("sceCtrl", "sceCtrlReadBufferPositive", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t count = std::clamp<std::uint32_t>(arg(ctx, 1), 1u, 64u);
        const std::uint32_t unread = take_ctrl_samples(count);
        trace_pacing("sceCtrlReadBufferPositive", unread);
        if (unread != 0u) {
            write_ctrl_buffer(rt.memory(), arg(ctx, 0), unread, sample_ctrl());
            kernel().finish(ctx, unread);
            return;
        }
        write_ctrl_buffer(rt.memory(), arg(ctx, 0), count, sample_ctrl());
        ctrl_read_waiting() = true;
        WaitState wait{};
        wait.type = WaitType::VBlank;
        kernel().block(ctx, wait, count);
    });
    // Peeking returns the latest sample at once.
    hle.add("sceCtrl", "sceCtrlPeekBufferPositive", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t count = std::clamp<std::uint32_t>(arg(ctx, 1), 1u, 64u);
        write_ctrl_buffer(rt.memory(), arg(ctx, 0), count, sample_ctrl());
        kernel().finish(ctx, count);
    });
    hle.add("sceCtrl", "sceCtrlPeekLatch", [](Runtime &rt, AllegrexContext &ctx) {
        kernel().finish(ctx, read_latch(rt.memory(), arg(ctx, 0)));
    });
    // Reading the latch returns the edges gathered since the last read and
    // starts gathering again; unlike reading the buffer it never waits.
    // Waiting here cost Purun, which reads the latch once a frame after the
    // buffer, a second vblank a frame (20 frames a second where its loop
    // allows 60). <prefix>_CTRL_READ_WAITS=1 waits for the next vblank, as
    // the framework did before.
    hle.add("sceCtrl", "sceCtrlReadLatch", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t samples = read_latch(rt.memory(), arg(ctx, 0));
        trace_pacing("sceCtrlReadLatch", samples);
        if (!ctrl_reads_wait()) {
            kernel().finish(ctx, samples);
            return;
        }
        WaitState wait{};
        wait.type = WaitType::VBlank;
        kernel().block(ctx, wait, std::max(samples, 1u));
    });
}

// How long the display's vertical blank lasts at the start of each 16.683 ms
// period: 14 of its 286 lines.
constexpr std::uint64_t kVBlankDurationUs = kVBlankPeriodUs * 14u / 286u;

// Waiting for the display to start its vertical blank, which is how a game
// paces its frame loop. Without these the loop spins: a stub returns at once,
// the game draws again, and nothing else ever gets the processor.
void register_vblank_waits(HleRegistrar &hle) {
    const auto wait_for_vblank = [](Runtime &, AllegrexContext &ctx) {
        trace_pacing("sceDisplayWaitVblankStart");
        WaitState wait{};
        wait.type = WaitType::VBlank;
        kernel().block(ctx, wait, 0u);
    };
    hle.add("sceDisplay", "sceDisplayWaitVblankStart", wait_for_vblank);
    // The CB forms also run the thread's notified callbacks first, as every
    // other *CB wait does: the kernel runs callbacks only there. A game whose
    // only such wait is this one, once a frame on its main thread, otherwise
    // never sees its callbacks: one waited for good on its asynchronous-seek
    // callback after sceIoLseekAsync. <prefix>_NO_VBLANK_CALLBACKS=1 waits
    // without running them, as before.
    static const bool no_vblank_callbacks = portablekit::env("NO_VBLANK_CALLBACKS") != nullptr;
    hle.add("sceDisplay", "sceDisplayWaitVblankStartCB", [wait_for_vblank](Runtime &rt, AllegrexContext &ctx) {
        if (!no_vblank_callbacks) (void)kernel().deliver_callbacks();
        wait_for_vblank(rt, ctx);
    });
    // MultiCB waits for that many vblanks: the wait's object counts them
    // down (Kernel::on_vblank). Tenkawa waits two at a time while it loads a
    // fight.
    hle.add("sceDisplay", "sceDisplayWaitVblankStartMultiCB", [](Runtime &, AllegrexContext &ctx) {
        trace_pacing("sceDisplayWaitVblankStartMultiCB", arg(ctx, 0));
        if (!no_vblank_callbacks) (void)kernel().deliver_callbacks();
        WaitState wait{};
        wait.type = WaitType::VBlank;
        wait.object = static_cast<SceUID>(std::max<std::uint32_t>(arg(ctx, 0), 1u));
        kernel().block(ctx, wait, 0u);
    });
    hle.add("sceDisplay", "sceDisplayWaitVblank", [](Runtime &, AllegrexContext &ctx) {
        trace_pacing("sceDisplayWaitVblank");
        static const bool returns = portablekit::env("VBLANK_WAIT_RETURNS") != nullptr;
        if (returns || kernel().now_us() - kernel().last_vblank_us() < kVBlankDurationUs) {
            kernel().finish(ctx, 1u);
            return;
        }
        WaitState wait{};
        wait.type = WaitType::VBlank;
        kernel().block(ctx, wait, 0u);
    });
    // sceDisplayGetFramePerSec() -> float in $f0: the refresh rate, 60000/1001
    // (59.94) on a PSP. God of War (UCES00842) and Patapon (UCES00995) ask.
    hle.add("sceDisplay", "sceDisplayGetFramePerSec", [](Runtime &, AllegrexContext &ctx) {
        ctx.fpr[0] = 60000.0f / 1001.0f;
        kernel().finish(ctx, 0u);
    });
    // sceDisplayGetFrameBuf(void **top, int *width, int *format, sync): what
    // sceDisplaySetFrameBuf was last given.
    hle.add("sceDisplay", "sceDisplayGetFrameBuf", [](Runtime &rt, AllegrexContext &ctx) {
        auto &memory = rt.memory();
        if (arg(ctx, 0) != 0u) memory.store32(arg(ctx, 0), media().display.framebuffer);
        if (arg(ctx, 1) != 0u) memory.store32(arg(ctx, 1), media().display.buffer_width);
        if (arg(ctx, 2) != 0u) memory.store32(arg(ctx, 2), media().display.pixel_format);
        kernel().finish(ctx, 0u);
    });
    // The display's position in its frame, from emulated time since the last
    // vblank: 286 lines a frame, the last 14 of them the vertical blank.
    // Chinatown Wars and Vice City Stories import these; no game has been
    // seen calling them yet.
    hle.add("sceDisplay", "sceDisplayGetCurrentHcount", [](Runtime &, AllegrexContext &ctx) {
        log_once("display-hcount", "[display] sceDisplayGetCurrentHcount (UNVERIFIED: no game traced yet)");
        const std::uint64_t since = kernel().now_us() - kernel().last_vblank_us();
        kernel().finish(ctx, static_cast<std::uint32_t>(since * 286u / 16683u % 286u));
    });
    hle.add("sceDisplay", "sceDisplayIsVblank", [](Runtime &, AllegrexContext &ctx) {
        log_once("display-isvblank", "[display] sceDisplayIsVblank (UNVERIFIED: no game traced yet)");
        const std::uint64_t since = kernel().now_us() - kernel().last_vblank_us();
        kernel().finish(ctx, since * 286u / 16683u % 286u >= 272u ? 1u : 0u);
    });
    hle.add("sceDisplay", "sceDisplayGetVcount", [](Runtime &, AllegrexContext &ctx) {
        trace_pacing("sceDisplayGetVcount", static_cast<std::int64_t>(kernel().vblank_count()));
        kernel().finish(ctx, static_cast<std::uint32_t>(kernel().vblank_count()));
    });
}

void register_ge(HleRegistrar &hle) {
    hle.add("sceGe_user", "sceGeEdramGetAddr", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, kEdramBase); });
    hle.add("sceGe_user", "sceGeEdramGetSize", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, kEdramSize); });
    hle.add("sceGe_user", "sceGeEdramSetAddrTranslation", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    hle.add("sceGe_user", "sceGeSetCallback", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t data = arg(ctx, 0);
        auto &memory = rt.memory();
        const std::int32_t id = media().next_ge_callback++;
        static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
        if (trace_ge)
            ::portablekit::log_printf("[ge-trace] callback %d signal %08x/%08x finish %08x/%08x\n", id, memory.load32(data),
                        memory.load32(data + 4u), memory.load32(data + 8u), memory.load32(data + 12u));
        media().ge_callbacks[id] = GeCallback{memory.load32(data), memory.load32(data + 4u), memory.load32(data + 8u),
                                              memory.load32(data + 12u)};
        kernel().finish(ctx, static_cast<std::uint32_t>(id));
    });
    hle.add("sceGe_user", "sceGeUnsetCallback", [](Runtime &, AllegrexContext &ctx) {
        media().ge_callbacks.erase(static_cast<std::int32_t>(arg(ctx, 0)));
        kernel().finish(ctx, 0u);
    });
    const auto enqueue = [](Runtime &rt, AllegrexContext &ctx) {
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        // The loop A/B's setting, applied here on the game's own thread
        // (generated code reads it at every jump within a loop); the phase is
        // timed from the flip after this.
        portablekit::bench::apply_game_thread_requests(rt);
#endif
        const std::uint32_t id = media().next_ge_list++;
        GeList list{};
        list.pc = arg(ctx, 0) & 0x0FFFFFFFu;
        list.stall = arg(ctx, 1) & 0x0FFFFFFFu;
        list.callback = static_cast<std::int32_t>(arg(ctx, 2));
        perf::count_display_list();
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        std::unique_lock<std::mutex> lock(ge_worker().mutex, std::defer_lock);
        if (ge_threaded()) lock.lock();
#endif
        static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
        if (trace_ge)
            ::portablekit::log_printf("[ge-trace] enqueue %u pc %08x stall %08x cb %d vblank %llu\n", id, list.pc, list.stall,
                        list.callback, static_cast<unsigned long long>(kernel().vblank_count()));
        media().ge_lists[id] = std::move(list);
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        if (lock.owns_lock()) lock.unlock();
#endif
        run_ge_list(rt, id);
        kernel().finish(ctx, id);
    };
    hle.add("sceGe_user", "sceGeListEnQueue", enqueue);
    hle.add("sceGe_user", "sceGeListEnQueueHead", enqueue);
    hle.add("sceGe_user", "sceGeListUpdateStallAddr", [](Runtime &rt, AllegrexContext &ctx) {
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        std::unique_lock<std::mutex> lock(ge_worker().mutex, std::defer_lock);
        if (ge_threaded()) lock.lock();
#endif
        auto found = media().ge_lists.find(arg(ctx, 0));
        if (found == media().ge_lists.end()) {
            kernel().finish(ctx, error::kIllegalArgument);
            return;
        }
        found->second.stall = arg(ctx, 1) & 0x0FFFFFFFu;
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        if (lock.owns_lock()) lock.unlock();
#endif
        static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
        if (trace_ge) ::portablekit::log_printf("[ge-trace] stall %u -> %08x\n", arg(ctx, 0), found->second.stall);
        run_ge_list(rt, arg(ctx, 0));
        kernel().finish(ctx, 0u);
    });
    hle.add("sceGe_user", "sceGeListSync", [](Runtime &, AllegrexContext &ctx) {
        static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
        if (trace_ge) ::portablekit::log_printf("[ge-trace] listsync %u mode %u\n", arg(ctx, 0), arg(ctx, 1));
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        // Mode 0 waits for the list; mode 1 only asks.
        if (ge_threaded() && arg(ctx, 1) == 0u) {
            // A wait past 20 ms is a stall (a normal frame waits at most ~11 ms): the rest of it is
            // the kernel's, so the game's other threads run meanwhile -- the audio thread, whose
            // output ran dry while the game thread blocked here (test 217: 334 ms, 186 ms of
            // silence). The result is the same as waiting here (test 218).
            const std::uint32_t list = arg(ctx, 0);
            if (!ge_worker_wait_for(list, std::chrono::milliseconds(20))) {
                const perf::Clock::time_point start = perf::Clock::now();
                kernel().wait_host(ctx, std::nullopt, [list, start](bool) -> std::optional<std::uint32_t> {
                    GeWorker &w = ge_worker();
                    std::unique_lock lock(w.mutex);
                    if (!ge_list_finished(w, list)) return std::nullopt;
                    const perf::Clock::duration waited = perf::Clock::now() - start;
                    perf::add_render_time(waited);
                    gpu::gxm::note_game_wait(static_cast<std::uint64_t>(
                        std::chrono::duration_cast<std::chrono::microseconds>(waited).count()));
                    const auto found = media().ge_lists.find(list);
                    return found == media().ge_lists.end() || found->second.done ? 0u : 2u;
                });
                return;
            }
        } else {
            deliver_ge_signals();
        }
        std::unique_lock<std::mutex> lock(ge_worker().mutex, std::defer_lock);
        if (ge_threaded()) lock.lock();
#endif
        auto found = media().ge_lists.find(arg(ctx, 0));
        // 0 = completed, 2 = still stalled (drawing).
        const std::uint32_t state = found == media().ge_lists.end() || found->second.done ? 0u : 2u;
        kernel().finish(ctx, state);
    });
    hle.add("sceGe_user", "sceGeDrawSync", [](Runtime &, AllegrexContext &ctx) {
        static const bool trace_ge = portablekit::env("TRACE_GE") != nullptr;
        if (trace_ge) ::portablekit::log_printf("[ge-trace] drawsync mode %u\n", arg(ctx, 0));
#if defined(__vita__) && !defined(PORTABLEKIT_HAS_RENDERER)
        if (ge_threaded()) {
            if (arg(ctx, 0) == 0u) ge_worker_wait();
            else deliver_ge_signals();
            // Mode 1 only asks: 0 when everything has been drawn, 2 while drawing.
            std::lock_guard guard(ge_worker().mutex);
            const bool drawing = !ge_worker().jobs.empty() || ge_worker().busy;
            if (!drawing) std::erase_if(media().ge_lists, [](const auto &item) { return item.second.done; });
            kernel().finish(ctx, drawing ? 2u : 0u);
            return;
        }
#endif
        std::erase_if(media().ge_lists, [](const auto &item) { return item.second.done; });
        kernel().finish(ctx, 0u);
    });
    hle.add("sceGe_user", "sceGeBreak", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    hle.add("sceGe_user", "sceGeContinue", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
}

// sceAudioOutput*Blocking returns once the previously submitted buffer has
// drained, which is what paces the guest's audio thread: the channel's queue
// is tracked in virtual time and the thread waits on the kernel clock, never
// on the host. The samples themselves go straight to the sink.
void audio_output(Runtime &rt, AllegrexContext &ctx) {
    const std::uint32_t channel = arg(ctx, 0);
    if (channel >= media().audio.size()) {
        kernel().finish(ctx, 0x80260002u);
        return;
    }
    AudioChannel &state = media().audio[channel];
    const std::uint32_t left = arg(ctx, 1);
    const std::uint32_t right = arg(ctx, 2);
    const std::uint32_t buffer = arg(ctx, 3);
    const std::uint32_t frames = state.samples;
    // Format 0x10 is mono: one sample per frame instead of a stereo pair.
    const bool mono = (state.format & 0x10u) != 0u;
    const std::size_t words = frames * (mono ? 1u : 2u);

    bool mixed = false;
    if (buffer != 0u && frames != 0u) {
        static std::vector<std::int16_t> staging;
        staging.resize(frames * 2u);
        if (const std::uint8_t *source = rt.memory().raw_pointer(buffer, words * 2u)) {
            for (std::uint32_t frame = 0; frame < frames; ++frame) {
                const std::size_t index = mono ? frame : frame * 2u;
                const auto sample = static_cast<std::int16_t>(source[index * 2u] | (source[index * 2u + 1u] << 8));
                staging[frame * 2u] = sample;
                staging[frame * 2u + 1u] = mono ? sample
                                                : static_cast<std::int16_t>(source[(index + 1u) * 2u] |
                                                                            (source[(index + 1u) * 2u + 1u] << 8));
            }
            // How loud the buffer is after the channel's volume, worked out
            // as the sink mixes it (0x8000 is full volume): 0 means the sink
            // would add nothing but zeros.
            const std::int32_t gains[2] = {static_cast<std::int32_t>(std::min<std::uint32_t>(left, 0x8000u)),
                                           static_cast<std::int32_t>(std::min<std::uint32_t>(right, 0x8000u))};
            int peak = 0;
            for (std::size_t i = 0; i < frames * 2u; ++i)
                peak = std::max(peak, std::abs((static_cast<std::int32_t>(staging[i]) * gains[i & 1u]) >> 15));
            load_trace::note_audio_peak(peak);
            // While a load runs faster than real time its silence is dropped:
            // played, it would pile up faster than the device plays it. The
            // channel's cursor stays where it was and catches up with the
            // device when sound comes back.
            if (!fast_loading::note_audio(peak)) {
                audio::AudioSink::instance().mix(state.cursor, staging.data(), frames, left, right);
                mixed = true;
            }
        } else {
            log_once("audio-buffer", "[audio] output buffer is not a single mapped range; dropping it");
        }
    }

    const std::uint64_t now = kernel().now_us();
    if (state.queued_until_us < now) state.queued_until_us = now;
    const std::uint64_t previous_end = state.queued_until_us;
    state.queued_until_us += static_cast<std::uint64_t>(frames) * 1'000'000u / kAudioSampleRate;
    audio::AudioSink &sink = audio::AudioSink::instance();
    if (sink.has_device() && mixed) {
        // Paced on what the device has really taken, not on the clock: the
        // call blocks only while more than the target is queued ahead, so a
        // mixer that ran late catches up at once and the two clocks cannot
        // drift apart.
        const std::uint64_t ahead = sink.frames_ahead(state.cursor);
        const std::uint64_t target = audio::AudioSink::target_frames();
        if (ahead > target)
            kernel().delay_current(ctx, (ahead - target) * 1'000'000u / kAudioSampleRate, frames);
        else
            kernel().finish(ctx, frames);
        return;
    }
    if (previous_end > now)
        kernel().delay_current(ctx, previous_end - now, frames);
    else
        kernel().finish(ctx, frames);
}

// __sceSasCore renders one grain into a guest buffer; the guest then hands that
// buffer to a sceAudio channel itself, so nothing here reaches the sink.
void sas_render(Runtime &rt, std::uint32_t core, std::uint32_t output, bool mix,
                std::uint32_t left_volume, std::uint32_t right_volume) {
    const std::size_t frames = audio::sas_answers(core).grain;
    static std::vector<std::int16_t> staging;
    staging.resize(frames * 2u);
    audio::sas_render_grain(rt.memory(), core, staging.data(), frames);

    std::uint8_t *destination = rt.memory().raw_pointer(output, frames * 4u);
    if (destination == nullptr) {
        log_once("sas-output", "[sas] output buffer is not a single mapped range; dropping the grain");
        return;
    }
    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t side = 0; side < 2u; ++side) {
            const std::size_t index = frame * 2u + side;
            std::int32_t value = staging[index];
            if (mix) {
                const std::uint32_t gain = side == 0u ? left_volume : right_volume;
                value = (value * static_cast<std::int32_t>(std::min(gain, 0x1000u))) >> 12;
                value += static_cast<std::int16_t>(destination[index * 2u] | (destination[index * 2u + 1u] << 8));
                value = std::clamp(value, -32768, 32767);
            }
            destination[index * 2u] = static_cast<std::uint8_t>(value);
            destination[index * 2u + 1u] = static_cast<std::uint8_t>(static_cast<std::uint32_t>(value) >> 8u);
        }
    }
}

// <prefix>_TRACE_SAS: voices set, keyed on and off, and each change of the
// end flags the game polls.
bool trace_sas() {
    static const bool enabled = portablekit::env("TRACE_SAS") != nullptr;
    return enabled;
}

void register_audio(HleRegistrar &hle) {
    audio::AudioSink::instance().initialize();

    hle.add("sceAudio", "sceAudioChReserve", [](Runtime &, AllegrexContext &ctx) {
        auto channel = static_cast<std::int32_t>(arg(ctx, 0));
        auto &channels = media().audio;
        if (channel < 0) {
            channel = -1;
            for (std::size_t i = 0; i < channels.size(); ++i) {
                if (!channels[i].reserved) {
                    channel = static_cast<std::int32_t>(i);
                    break;
                }
            }
        }
        if (channel < 0 || channel >= static_cast<std::int32_t>(channels.size()) || channels[static_cast<std::size_t>(channel)].reserved) {
            kernel().finish(ctx, 0x80260002u);
            return;
        }
        channels[static_cast<std::size_t>(channel)] = AudioChannel{true, arg(ctx, 1), arg(ctx, 2), 0u, 0u};
        kernel().finish(ctx, static_cast<std::uint32_t>(channel));
    });
    hle.add("sceAudio", "sceAudioChRelease", [](Runtime &, AllegrexContext &ctx) {
        if (arg(ctx, 0) < media().audio.size()) media().audio[arg(ctx, 0)].reserved = false;
        kernel().finish(ctx, 0u);
    });
    hle.add("sceAudio", "sceAudioSetChannelDataLen", [](Runtime &, AllegrexContext &ctx) {
        if (arg(ctx, 0) < media().audio.size()) media().audio[arg(ctx, 0)].samples = arg(ctx, 1);
        kernel().finish(ctx, 0u);
    });
    hle.add("sceAudio", "sceAudioChangeChannelConfig", [](Runtime &, AllegrexContext &ctx) {
        if (arg(ctx, 0) < media().audio.size()) media().audio[arg(ctx, 0)].format = arg(ctx, 1);
        kernel().finish(ctx, 0u);
    });
    hle.add("sceAudio", "sceAudioChangeChannelVolume", [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    // How much of what the channel was given is still to play, in samples.
    hle.add("sceAudio", "sceAudioGetChannelRestLength", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t channel = arg(ctx, 0);
        if (channel >= media().audio.size()) {
            kernel().finish(ctx, 0x80260002u);
            return;
        }
        const std::uint64_t now = kernel().now_us();
        const AudioChannel &state = media().audio[channel];
        const std::uint64_t remaining = state.queued_until_us > now ? state.queued_until_us - now : 0u;
        kernel().finish(ctx, static_cast<std::uint32_t>(remaining * kAudioSampleRate / 1'000'000u));
    });
    hle.add("sceAudio", "sceAudioOutputPannedBlocking", audio_output);
    hle.try_add("sceAudio", "sceAudioOutputPanned", audio_output);
    // sceAudioOutputBlocking(channel, volume, buffer): the same output with one
    // volume for both sides.
    hle.add("sceAudio", "sceAudioOutputBlocking", [](Runtime &rt, AllegrexContext &ctx) {
        const std::uint32_t channel = arg(ctx, 0);
        const std::uint32_t volume = arg(ctx, 1);
        const std::uint32_t buffer = arg(ctx, 2);
        ctx.set_gpr(4, channel);
        ctx.set_gpr(5, volume);
        ctx.set_gpr(6, volume);
        ctx.set_gpr(7, buffer);
        audio_output(rt, ctx);
    });

    // Output2 is a single stereo channel a game reserves once and then feeds,
    // instead of picking a channel of its own. It is the same output
    // underneath, and the same pacing: the blocking form returns once the
    // previous buffer has drained, which is what stops a game's audio thread
    // from spinning at a priority above everything else.
    hle.add("sceAudio", "sceAudioOutput2Reserve", [](Runtime &, AllegrexContext &ctx) {
        auto &channels = media().audio;
        std::int32_t channel = media().output2_channel;
        if (channel < 0) {
            for (std::size_t i = 0; i < channels.size(); ++i) {
                if (!channels[i].reserved) {
                    channel = static_cast<std::int32_t>(i);
                    break;
                }
            }
        }
        if (channel < 0) {
            kernel().finish(ctx, 0x80260002u);
            return;
        }
        // Output2 is always stereo 16-bit; format 0 is the stereo pair.
        channels[static_cast<std::size_t>(channel)] = AudioChannel{true, arg(ctx, 0), 0u, 0u, 0u};
        media().output2_channel = channel;
        kernel().finish(ctx, 0u);
    });
    // sceAudioOutput2ChangeLength(samples): the output's block size.
    hle.add("sceAudio", "sceAudioOutput2ChangeLength", [](Runtime &, AllegrexContext &ctx) {
        if (media().output2_channel < 0) {
            kernel().finish(ctx, 0x80260002u);
            return;
        }
        log_once("audio-output2-length", "[audio] sceAudioOutput2ChangeLength (UNVERIFIED: no game traced yet)");
        media().audio[static_cast<std::size_t>(media().output2_channel)].samples = arg(ctx, 0);
        kernel().finish(ctx, 0u);
    });
    hle.add("sceAudio", "sceAudioOutput2Release", [](Runtime &, AllegrexContext &ctx) {
        if (media().output2_channel >= 0) {
            media().audio[static_cast<std::size_t>(media().output2_channel)].reserved = false;
            media().output2_channel = -1;
        }
        kernel().finish(ctx, 0u);
    });
    // sceAudioOutput2OutputBlocking(volume, buffer).
    hle.add("sceAudio", "sceAudioOutput2OutputBlocking", [](Runtime &rt, AllegrexContext &ctx) {
        if (media().output2_channel < 0) {
            kernel().finish(ctx, 0x80260002u);
            return;
        }
        const std::uint32_t volume = arg(ctx, 0);
        const std::uint32_t buffer = arg(ctx, 1);
        ctx.set_gpr(4, static_cast<std::uint32_t>(media().output2_channel));
        ctx.set_gpr(5, volume);
        ctx.set_gpr(6, volume);
        ctx.set_gpr(7, buffer);
        audio_output(rt, ctx);
    });

    hle.add("sceSasCore", "__sceSasInit", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_core(arg(ctx, 0)).init(arg(ctx, 1), arg(ctx, 2), arg(ctx, 3));
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetVoice", [](Runtime &, AllegrexContext &ctx) {
        if (trace_sas())
            std::cerr << "[sas] voice " << arg(ctx, 1) << " vag=" << psprecomp::hex32(arg(ctx, 2)) << " size=" << arg(ctx, 3)
                      << " loop=" << arg(ctx, 4) << "\n";
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), a = arg(ctx, 2), n = arg(ctx, 3), l = arg(ctx, 4) != 0u](audio::SasCore &c) { c.set_voice(v, a, n, l); });
        kernel().finish(ctx, 0u);
    });
    hle.try_add("sceSasCore", "__sceSasSetVoicePCM", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), a = arg(ctx, 2), n = arg(ctx, 3), l = static_cast<std::int32_t>(arg(ctx, 4))](audio::SasCore &c) { c.set_voice_pcm(v, a, n, l); });
        kernel().finish(ctx, 0u);
    });
    // __sceSasSetNoise(core, voice, clock): the voice plays the noise
    // generator at that clock instead of a sample, from its next key on.
    hle.try_add("sceSasCore", "__sceSasSetNoise", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), k = arg(ctx, 2)](audio::SasCore &c) { c.set_noise(v, k); });
        if (portablekit::env("TRACE_AUDIO") != nullptr)
            std::cout << "[sas] noise voice " << arg(ctx, 1) << " clock " << arg(ctx, 2) << "\n";
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetPitch", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), p = arg(ctx, 2)](audio::SasCore &c) { c.set_pitch(v, p); });
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetVolume", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), l = static_cast<std::int32_t>(arg(ctx, 2)), r = static_cast<std::int32_t>(arg(ctx, 3))](audio::SasCore &c) { c.set_volume(v, l, r); });
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetSimpleADSR", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1), e1 = arg(ctx, 2), e2 = arg(ctx, 3)](audio::SasCore &c) { c.set_simple_adsr(v, e1, e2); });
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetKeyOn", [](Runtime &, AllegrexContext &ctx) {
        if (trace_sas()) std::cerr << "[sas] key on " << arg(ctx, 1) << "\n";
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1)](audio::SasCore &c) { c.key_on(v); });
        kernel().finish(ctx, 0u);
    });
    hle.add("sceSasCore", "__sceSasSetKeyOff", [](Runtime &, AllegrexContext &ctx) {
        if (trace_sas()) std::cerr << "[sas] key off " << arg(ctx, 1) << "\n";
        audio::sas_change(arg(ctx, 0), [v = arg(ctx, 1)](audio::SasCore &c) { c.key_off(v); });
        kernel().finish(ctx, 0u);
    });
    hle.try_add("sceSasCore", "__sceSasSetPause", [](Runtime &, AllegrexContext &ctx) {
        audio::sas_change(arg(ctx, 0), [m = arg(ctx, 1), p = arg(ctx, 2) != 0u](audio::SasCore &c) { c.set_pause(m, p); });
        kernel().finish(ctx, 0u);
    });
    // __sceSasSetADSR(core, voice, flag, attack, decay, sustain, release) and
    // __sceSasSetADSRmode with the same arguments: the explicit envelope's
    // rates and curves, the stages `flag` names. __sceSasSetSL(core, voice,
    // level): its sustain level.
    hle.try_add("sceSasCore", "__sceSasSetADSR", [](Runtime &, AllegrexContext &ctx) {
        const std::array<std::int32_t, 4> rates{static_cast<std::int32_t>(arg(ctx, 3)), static_cast<std::int32_t>(arg(ctx, 4)),
                                                static_cast<std::int32_t>(arg(ctx, 5)), static_cast<std::int32_t>(arg(ctx, 6))};
        kernel().finish(ctx, audio::sas_core(arg(ctx, 0)).set_adsr_rates(arg(ctx, 1), arg(ctx, 2), rates));
    });
    hle.try_add("sceSasCore", "__sceSasSetADSRmode", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_core(arg(ctx, 0)).set_adsr_curves(
                                 arg(ctx, 1), arg(ctx, 2), {arg(ctx, 3), arg(ctx, 4), arg(ctx, 5), arg(ctx, 6)}));
    });
    hle.try_add("sceSasCore", "__sceSasSetSL", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_core(arg(ctx, 0)).set_sustain_level(arg(ctx, 1), static_cast<std::int32_t>(arg(ctx, 2))));
    });
    // __sceSasGetAllEnvelopeHeights(core, heights): 32 words, one per voice.
    hle.try_add("sceSasCore", "__sceSasGetAllEnvelopeHeights", [](Runtime &rt, AllegrexContext &ctx) {
        auto &core = audio::sas_core(arg(ctx, 0));
        for (std::uint32_t voice = 0; voice < audio::kSasMaxVoices; ++voice)
            rt.memory().store32(arg(ctx, 1) + voice * 4u, static_cast<std::uint32_t>(core.envelope_height(voice)));
        kernel().finish(ctx, 0u);
    });
    hle.try_add("sceSasCore", "__sceSasGetGrain", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_answers(arg(ctx, 0)).grain);
    });
    hle.try_add("sceSasCore", "__sceSasSetGrain", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_core(arg(ctx, 0)).set_grain(arg(ctx, 1)));
    });
    hle.try_add("sceSasCore", "__sceSasSetOutputmode", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_core(arg(ctx, 0)).set_output_mode(arg(ctx, 1)));
    });
    hle.try_add("sceSasCore", "__sceSasGetPauseFlag", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_answers(arg(ctx, 0)).pause_flag);
    });
    hle.try_add("sceSasCore", "__sceSasGetEnvelopeHeight", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t voice = arg(ctx, 1);
        kernel().finish(ctx, voice < audio::kSasMaxVoices
                                 ? static_cast<std::uint32_t>(audio::sas_answers(arg(ctx, 0)).envelope_height[voice])
                                 : static_cast<std::uint32_t>(audio::sas_core(arg(ctx, 0)).envelope_height(voice)));
    });
    // __sceSasGetAllEnvelopeHeights(core, heights): every voice's envelope
    // height, 32 words. Stubbed, the game read back whatever the buffer held.
    hle.try_add("sceSasCore", "__sceSasGetAllEnvelopeHeights", [](Runtime &rt, AllegrexContext &ctx) {
        const audio::SasAnswers sas = audio::sas_answers(arg(ctx, 0));
        const std::uint32_t heights = arg(ctx, 1);
        auto &memory = rt.memory();
        if (memory.contains(heights, audio::kSasMaxVoices * 4u))
            for (std::uint32_t voice = 0; voice < audio::kSasMaxVoices; ++voice)
                memory.store32(heights + voice * 4u, static_cast<std::uint32_t>(sas.envelope_height[voice]));
        kernel().finish(ctx, 0u);
    });
    hle.try_add("sceSasCore", "__sceSasGetPauseFlag", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_answers(arg(ctx, 0)).pause_flags);
    });
    // Reverb is not modelled, so the sends are accepted and dropped.
    for (const char *name : {"__sceSasRevType", "__sceSasRevParam", "__sceSasRevEVOL", "__sceSasRevVON"})
        hle.add("sceSasCore", name, [](Runtime &, AllegrexContext &ctx) { kernel().finish(ctx, 0u); });
    hle.add("sceSasCore", "__sceSasGetOutputmode", [](Runtime &, AllegrexContext &ctx) {
        kernel().finish(ctx, audio::sas_answers(arg(ctx, 0)).output_mode);
    });
    hle.add("sceSasCore", "__sceSasGetEndFlag", [](Runtime &, AllegrexContext &ctx) {
        const std::uint32_t flags = audio::sas_answers(arg(ctx, 0)).end_flag;
        static std::uint32_t last = 0u;
        if (trace_sas() && flags != last) std::cerr << "[sas] end flags " << psprecomp::hex32(flags) << "\n";
        last = flags;
        kernel().finish(ctx, flags);
    });
    hle.add("sceSasCore", "__sceSasCore", [](Runtime &rt, AllegrexContext &ctx) {
        sas_render(rt, arg(ctx, 0), arg(ctx, 1), false, 0u, 0u);
        kernel().finish(ctx, 0u);
    });
    hle.try_add("sceSasCore", "__sceSasCoreWithMix", [](Runtime &rt, AllegrexContext &ctx) {
        sas_render(rt, arg(ctx, 0), arg(ctx, 1), true, arg(ctx, 2), arg(ctx, 3));
        kernel().finish(ctx, 0u);
    });
}

} // namespace

std::uint32_t pad_extra_buttons() { return sampled_extra(); }

void want_second_pad(bool wanted) {
    (void)wanted;
}

SecondPadSample second_pad_sample() {
    SecondPadSample sample;
    return sample;
}

SecondPadSample first_pad_sample_now() {
    const CtrlSample now = sample_ctrl(false);
    SecondPadSample sample;
    sample.connected = first_pad_connected();
    sample.buttons = now.buttons;
    sample.extra = sampled_extra();
    sample.analog_x = now.analog_x;
    sample.analog_y = now.analog_y;
    sample.right_x = now.right_x;
    sample.right_y = now.right_y;
    return sample;
}

bool first_pad_connected() {
    return false;
}

void initialize_renderer() {
    std::cout << "Renderer: not built\n";
}

// A picture the CPU wrote straight into a VRAM framebuffer (the movie
// player decoding into the display buffers, as God of War's does): the
// renderer keeps each framebuffer on the GPU, so the pixels go to that
// framebuffer's target, and what the GE draws afterwards (subtitles) lands
// on top. 32-bit pixels only. <prefix>_NO_VRAM_UPLOAD turns it off.
void show_cpu_picture_in_vram(Runtime &rt, std::uint32_t address, std::uint32_t width, std::uint32_t height,
                              std::uint32_t stride, std::uint32_t pixel_mode) {
    (void)rt, (void)address, (void)width, (void)height, (void)stride, (void)pixel_mode;
}

void stop_presenting() {
}

void register_media(HleRegistrar &hle) {
    initialize_renderer();
    register_display_ctrl(hle);
    register_vblank_waits(hle);
    register_ge(hle);
    register_audio(hle);
}


} // namespace portablekit
