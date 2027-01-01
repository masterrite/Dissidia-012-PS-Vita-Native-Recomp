// Model packets (d012_model_packet.hpp) on a captured state: for real models (found as draw_states.py finds
// them) with varied flags, chosen-part lists and list room, the hand-written drawer runs twice from the same
// memory: once writing the game's words, once a packet. Both lists then go through the real GE reader
// (ge_state.cpp), the packet's in one go or in pieces (a stall anywhere, in the packet too), and every draw must
// be the same: state, matrices, bones, indices, versions, where its vertices are. Before the packet's list is
// read, everything the game changes from frame to frame is scribbled over in memory (worked out here, not from
// the packet), and in pieces the words past the stall are garbage. A draw
// without a BASE of its own follows each model (what the model leaves behind counts too).
// Usage: packet_test STATE [cases] [seed]. Built by packet_test.sh, which also plants faults; the state holds
// game RAM and stays local.
#define D012_PACKET_POISON 1
#include "fast_prelude.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
#include <vector>
#include "psprecomp/corpus_abi.hpp"
namespace d012 {
std::atomic<bool> g_natives_on{true};
}
#include "d012_native_draw.hpp"
#include "gpu/ge_state.hpp"
#include "psprecomp/guest_memory.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"
// What the GE reader needs of the host.
namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; }
void add_split(Split, std::uint64_t) noexcept {}
} // namespace perf
} // namespace portablekit
using namespace psprecomp;
using portablekit::gpu::DrawCall;
using portablekit::gpu::GeState;
static_assert(d012::packet::kTag == GeState::kPacketTag && d012::packet::kWindow == GeState::kPacketWindow &&
              d012::packet::kWindowSize == GeState::kPacketWindowSize);

namespace {
constexpr std::uint32_t kBase = 0x08000000u, kSize = 0x04000000u;
std::uint8_t *g_ram = nullptr;
std::uint32_t &w32(std::uint32_t a) { return *reinterpret_cast<std::uint32_t *>(g_ram + ((a & 0x1FFFFFFFu) - kBase)); }
std::uint16_t u16(std::uint32_t a) { std::uint16_t v; std::memcpy(&v, g_ram + ((a & 0x1FFFFFFFu) - kBase), 2); return v; }
std::int16_t s16(std::uint32_t a) { return static_cast<std::int16_t>(u16(a)); }
bool ok(std::uint32_t a) { return a >= kBase && a < kBase + kSize - 0x1000u && (a & 3u) == 0u; }

bool model_like(std::uint32_t m) {
    if (!ok(m) || !ok(m + 96u)) return false;
    const std::uint32_t parts = w32(m + 12u), lists = w32(m + 84u), n = u16(m + 88u);
    if (!(ok(parts) && ok(lists) && n > 0u && n <= 64u && ok(w32(m + 16u)) && u16(m + 34u) > 0u && u16(m + 34u) < 512u))
        return false;
    for (std::uint32_t k = 0; k < n + u16(m + 90u); ++k) {
        const int i = s16(lists + 2u * k);
        if (i < 0 || i >= 128) return false;
        const std::uint32_t rec = parts + (static_cast<std::uint32_t>(i) << 8u);
        if (!ok(rec) || w32(rec + 36u) == 0u || !ok(w32(rec + 8u)) || u16(rec + 24u) > 64u) return false;
    }
    return true;
}

struct Captured {
    std::vector<unsigned char> state;
    std::vector<float> bones;
    std::vector<std::uint16_t> indices;
    std::uint64_t state_version{}, program_version{};
    std::ptrdiff_t raw_at{};
    std::size_t vertices{};
    std::uint32_t raw_count{};
    bool operator==(const Captured &) const = default;
};
std::vector<unsigned char> state_bytes(const DrawCall &call) {   // (as matrix_bypass_test.cpp)
    const auto *base = reinterpret_cast<const unsigned char *>(&call);
    const std::size_t at0 = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.through) - base);
    std::vector<unsigned char> bytes(base + at0, base + sizeof(DrawCall));
    const auto zero = [&](const auto &field) {
        std::memset(bytes.data() + (reinterpret_cast<const unsigned char *>(&field) - base) - at0, 0, sizeof field);
    };
    zero(call.raw_vertices);
    zero(call.bone_matrices);
    zero(call.state_version);
    zero(call.program_version);
    return bytes;
}
std::vector<Captured> run(psprecomp::GuestMemory &memory, std::uint32_t from, std::uint32_t end, unsigned pieces, bool merge,
                          bool garbage) {
    portablekit::gpu::set_merge_draws(merge);
    GeState ge;
    ge.set_raw_vertices(true);
    ge.set_version_by_change(true);
    std::vector<Captured> draws;
    const std::uint8_t *ram = memory.raw_pointer(kBase, 4u), *vram = memory.raw_pointer(0x04000000u, 4u);
    ge.set_draw_sink([&](const DrawCall &call) {
        Captured c;
        c.state = state_bytes(call);
        if (call.bone_matrices != nullptr) c.bones.assign(call.bone_matrices, call.bone_matrices + 96);
        c.indices.assign(call.indices.begin(), call.indices.end());
        c.state_version = call.state_version;
        c.program_version = call.program_version;
        c.raw_at = call.raw_vertices == nullptr ? -1
                   : call.raw_vertices >= ram && call.raw_vertices < ram + kSize ? call.raw_vertices - ram
                                                                                 : call.raw_vertices - vram;
        c.raw_count = call.raw_count;
        c.vertices = call.vertices.size();
        draws.push_back(std::move(c));
    });
    bool finished = false;
    std::uint32_t pc = from;
    if (pieces == 0u) {
        ge.execute(memory, pc, 0u, finished);
    } else {
        std::mt19937 random(pieces);
        std::uint32_t stall = from;
        // What the game hasn't written yet isn't there: garbage past the stall (packets only: the game's words
        // JUMP over the bones' sub-lists, which a stall put anywhere can cut).
        std::uint8_t *list = memory.raw_pointer(from, end - from);
        const std::vector<std::uint8_t> whole(list, list + (end - from));
        if (garbage) std::memset(list, 0x5A, end - from);
        for (unsigned guard = 0; !finished && guard < 100000u; ++guard) {
            stall = std::min<std::uint32_t>(end, stall + 4u * (1u + static_cast<std::uint32_t>(random() % 400u)));
            std::memcpy(list, whole.data(), stall - from);
            pc = ge.execute(memory, pc, stall == end ? 0u : stall, finished);
        }
        for (Captured &c : draws) c.state_version = 0u;   // (moves once a call to execute)
    }
    if (!finished) std::printf("the list did not end\n");
    return draws;
}
}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const int cases = argc > 2 ? std::atoi(argv[2]) : 300;
    std::mt19937 rng(argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 1u);
    std::vector<std::uint8_t> base(kSize);
    {
        std::FILE *file = std::fopen(argv[1], "rb");
        char magic[8];
        if (file == nullptr || std::fread(magic, 1, 8, file) != 8 || std::memcmp(magic, "D012STAT", 8) != 0) return 2;
        std::fseek(file, 20 + 4 * 212 + 8, SEEK_SET);
        if (std::fread(base.data(), 1, kSize, file) != kSize) return 2;
        std::fclose(file);
    }
    static psprecomp::GuestMemory words(kSize), packets(kSize);
    g_ram = words.raw_pointer(kBase, kSize);
    std::memcpy(g_ram, base.data(), kSize);
    // Some models' drawing lists are in video memory, which a state doesn't hold: one triangle and a RET there,
    // at every 32 bytes.
    for (psprecomp::GuestMemory *memory : {&words, &packets})
        for (std::uint32_t a = 0x04000000u; a < 0x04200000u; a += 4u)
            memory->store32(a, (a & 31u) == 0u ? 0x120001C3u : (a & 31u) == 4u ? 0x01000000u | (a & 0xFFFFu)
                               : (a & 31u) == 8u ? 0x04030003u : 0x0B000000u);
    std::vector<std::uint32_t> models;
    for (std::uint32_t a = 0x08800000u; a < kBase + kSize - 0x1000u; a += 4u)
        if (model_like(a)) models.push_back(a);
    if (models.empty()) return 2;
    constexpr std::uint32_t kList = 0x09AF6830u, kSp = 0x09FBF900u, kChosen = 0x09FBE000u;
    int compared = 0, same = 0, none = 0, chosen_lists = 0;
    std::size_t draws = 0;
    for (int i = 0; i < cases; ++i) {
        const std::uint32_t m = models[rng() % models.size()];
        static const std::uint32_t kFlags[] = {0xFFFFu, 0xFFFFu, 0x10Fu, 0x20Fu, 0x30Fu, 0x30Au, 0x305u, 0x100u};
        std::uint32_t flags = kFlags[rng() % 8u];
        if (rng() % 5u == 0u) flags = 0x200u | (rng() % 16u);
        const bool pick = rng() % 5u == 0u, little = rng() % 8u == 0u, no_small_list = rng() % 4u == 0u;
        const std::uint32_t count = pick ? 1u + rng() % 6u : 0u, stride = pick ? (rng() % 3u) * 2u : 0u, chosen = pick ? kChosen : 0u;
        const std::uint32_t room = (rng() % 8000u) * 4u, chosen_seed = rng();
        std::uint32_t from = 0u, end[2]{};
        bool packet = false;
        for (int side = 0; side < 2; ++side) {
            g_ram = (side == 0 ? words : packets).raw_pointer(kBase, kSize);
            std::memcpy(g_ram, base.data(), kSize);
            if (pick) {
                std::mt19937 r(chosen_seed);
                const std::uint32_t lists = w32(m + 84u), n = u16(m + 88u) + u16(m + 90u);
                for (std::uint32_t k = 0; k < count * std::max(stride, 2u); ++k) {
                    const std::int16_t v = s16(lists + 2u * (r() % n));
                    std::memcpy(g_ram + (kChosen + 2u * k - kBase), &v, 2);
                }
            }
            if (no_small_list) w32(0x089DAF8Cu) = 0u;
            const std::uint32_t list = w32(kList);
            // (the room as captured, plenty, or little with packets on: then the game's words)
            w32(list + 12u) = w32(list + 8u) - w32(list + 4u) + (little && side == 1 ? room : 0x80000u);
            from = w32(list + 8u);
            AotFastView view(nullptr, nullptr, g_ram, 0x03FFFFFFu, 0x03FFFFFEu, 0x03FFFFFCu, false);
            AllegrexContext ctx{};
            d012::draw::GuestMem gm{view, g_ram, nullptr};
            d012::draw::Draw d{nullptr, ctx, gm};
            d012::packet::g_model_packets = side == 1;
            d.draw(kSp, m, flags, chosen, count, stride);
            std::uint32_t p = w32(list + 8u);
            w32(p) = 0x12000000u | 0x0001C3u;               // VTYPE, VADDR (whatever BASE was left), PRIM, END
            w32(p + 4u) = 0x01000000u | (m & 0x00FFFFFFu);
            w32(p + 8u) = 0x04000000u | 3u << 16u | 3u;
            w32(p + 12u) = 0x0C000000u;
            end[side] = p + 16u;
        }
        for (std::uint32_t p = from; p < std::min(end[1], from + 0x400u); p += 4u) {
            if (w32(p) != (d012::packet::kTag << 16u)) continue;
            packet = true;
            // The next frame's changes, worked out here and not from the packet's own list: the model's block, its
            // parts' records and matrices (those its lists or the chosen list name, and those their bones name), their
            // weights, the environment block, the stack the chosen list was on.
            std::set<std::uint32_t> at;
            const auto range = [&](std::uint32_t a, std::uint32_t size) {
                for (std::uint32_t o = 0; o < size; o += 4u) at.insert((a & ~3u) + o);
            };
            range(m, 208u);
            range(d012::packet::kModuleBlock + 4u, 0x4Cu);
            range(kChosen, 64u);
            const std::uint32_t lists = w32(m + 84u), n = u16(m + 88u) + u16(m + 90u);
            for (std::uint32_t k = 0; k < n; ++k) {
                const std::uint32_t record = w32(m + 12u) + (static_cast<std::uint32_t>(s16(lists + 2u * k)) << 8u);
                range(record, 48u);
                range(record + 128u, 64u);
                if ((w32(record + 32u) & 0x20000u) != 0u)
                    for (std::uint32_t b = 0; b < u16(record + 28u); ++b)
                        range(w32(m + 12u) + (static_cast<std::uint32_t>(s16(w32(record + 16u) + 2u * b)) << 8u) + 128u, 64u);
                if ((w32(record + 32u) & 0x40000u) != 0u) range(w32(record + 12u), 4u * u16(record + 26u));
            }
            for (const std::uint32_t a : at) w32(a) ^= 0x5A5A5A5Au + (a & 0xFFFu);
            break;
        }
        if (!packet) {
            ++none;
            continue;
        }
        ++compared;
        chosen_lists += pick;
        const unsigned pieces = rng() % 3u == 0u ? 1u + rng() % 1000u : 0u;
        const bool merge = rng() % 2u != 0u;
        std::vector<Captured> x = run(words, from, end[0], pieces, merge, false), y = run(packets, from, end[1], pieces, merge, true);
        // The last draw's vertices (at the model) may be scribbled: only its place and state count.
        if (!x.empty() && !y.empty()) x.back().indices = y.back().indices = {};
        draws += x.size();
        if (x == y) ++same;
        else if (compared - same <= 12)
            {
            std::size_t k = 0;
            while (k < x.size() && k < y.size() && x[k] == y[k]) ++k;
            std::printf("FAIL model %08X flags %X chosen %u stride %u pieces %u merge %d: %zu draws, %zu; draw %zu differs:", m, flags,
                        count, stride, pieces, merge, x.size(), y.size(), k);
            if (k < x.size() && k < y.size()) {
                const Captured &a = x[k], &b = y[k];
                std::printf("%s%s%s%s%s%s", a.state != b.state ? " state" : "", a.bones != b.bones ? " bones" : "",
                            a.indices != b.indices ? " indices" : "", a.raw_at != b.raw_at || a.raw_count != b.raw_count ? " place" : "",
                            a.state_version != b.state_version || a.program_version != b.program_version ? " version" : "",
                            a.vertices != b.vertices ? " vertices" : "");
                std::printf(" (at +%zu; versions %llu %llu, %llu %llu; place %tX %tX)", static_cast<std::size_t>(std::mismatch(a.state.begin(), a.state.end(), b.state.begin()).first - a.state.begin()),
                            (unsigned long long)a.state_version, (unsigned long long)b.state_version, (unsigned long long)a.program_version, (unsigned long long)b.program_version, a.raw_at, b.raw_at);
            }
            std::printf("\n");
        }
    }
    std::printf("%zu models, %d cases: %d with a packet (%d with a chosen-part list), %d the same, %zu draws; %d without (little room or the hook)\n",
                models.size(), cases, compared, chosen_lists, same, draws, none);
    return compared > 0 && same == compared ? 0 : 1;
}
