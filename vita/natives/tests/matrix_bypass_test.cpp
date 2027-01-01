// The model matrix bypass (natives/d012_matrix_bypass.hpp), checked in two halves.
//
// 1. The game's side. The two calls apply_hot_natives.py splices into the generated 0x089B2DE8, against the
//    generated statements they stand in front of (written here exactly as the generator writes them; the
//    splice refuses any other text): random matrices (any bits: NaN, infinities, denormals, -0) and addresses.
//    The call must leave t2-t4 as the statements do, write the floats truncated to 24 bits where the
//    statements write the data commands, the marker where they (or the loop before them) write the number
//    command, and nothing else; with an address not 4-aligned, or the switch off, write nothing and decline.
//
// 2. The list reader's side. Random display lists, written twice into two memories: once with every matrix
//    as commands, once with a random share of the bone and world matrices as matrix blocks (marker and
//    floats). Both through GeState, in every combination of merged draws on and off, state versions by change
//    and on every write, every draw's state filled again or not, and the list read in one go or in pieces with
//    the stall address anywhere (inside blocks too). Every draw must come out the same: its state byte for
//    byte, its bone matrices, its versions, its vertices, its merging.
//
// Planted faults (matrix_bypass_test.sh): the build of ge_state.cpp with one thing wrong must fail here.
#include "gpu/ge_state.hpp"
#include "perf/frame_stats.hpp"
#include "profile.hpp"

#include "d012_matrix_bypass.hpp"

#include <psprecomp/guest_memory.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

namespace portablekit {
const char *env(const char *) { return nullptr; }
namespace perf {
bool alternate_off(NewPath) { return false; }
bool split_enabled() noexcept { return false; }
std::uint64_t split_ticks() noexcept { return 0u; }
void add_split(Split, std::uint64_t) noexcept {}
} // namespace perf
} // namespace portablekit

using portablekit::gpu::DrawCall;
using portablekit::gpu::GeState;

namespace {

int g_failures = 0;
void check(bool condition, const char *what) {
    if (!condition) {
        if (g_failures < 20) std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

static_assert(d012::bypass::kMatrixTag == GeState::kMatrixTag);
static_assert(d012::bypass::kBoneRunTag == GeState::kBoneRunTag);

std::uint32_t random_float_bits(std::mt19937 &random) {
    switch (random() % 8u) {
    case 0: return 0x7FC00000u | (random() & 0x3FFFFFu);   // NaN
    case 1: return (random() & 1u) << 31u | 0x7F800000u;    // infinity
    case 2: return (random() & 1u) << 31u | (random() & 0x7FFFFFu);   // denormal, zero, -0
    case 3: return 0x3F800000u;
    default: return random();
    }
}

// ---- 1. the game's side --------------------------------------------------------------------------------------

constexpr std::uint32_t kRam = 0x08800000u;   // where the test's addresses lie

// The generated statements (apply_hot_natives.py's lwr_block): t2-t4 start as the command word, then four rows
// of three lwr-made words stored at target + first.
template <typename View>
void generated_block(const View &m, std::uint32_t source, std::uint32_t target, std::uint32_t first,
                     std::uint32_t g2, std::uint32_t &g10, std::uint32_t &g11, std::uint32_t &g12) {
    std::uint32_t *g[3] = {&g10, &g11, &g12};
    for (unsigned j = 0; j < 3u; ++j) *g[j] = g2 + 0u;
    for (unsigned row = 0; row < 4u; ++row) {
        for (unsigned j = 0; j < 3u; ++j)
            *g[j] = m.aot_load_word_right(source + 16u * row + 4u * j + 1u, *g[j]);
        for (unsigned j = 0; j < 3u; ++j) m.aot_store32(target + first + 12u * row + 4u * j, *g[j]);
    }
}

void game_side(unsigned cases, unsigned seed) {
    std::mt19937 random(seed);
    psprecomp::GuestMemory a, b;
    const psprecomp::AotFastView va = a.aot_fast_view(), vb = b.aot_fast_view();
    unsigned taken = 0u, declined = 0u;
    for (unsigned n = 0; n < cases; ++n) {
        const bool world = (random() & 1u) != 0u;
        // a matrix (16 words, room around it) and a list block (13 words, room around it)
        const std::uint32_t matrix = kRam + 0x100u + ((random() % 8u == 0u) ? (random() % 4u) : 0u);
        const std::uint32_t list = kRam + 0x400u + 4u * (random() % 64u) + ((random() % 8u == 0u) ? (random() % 4u) : 0u);
        for (std::uint32_t at = kRam; at < kRam + 0x800u; at += 4u) {
            const std::uint32_t v = random();
            a.store32(at, v);
            b.store32(at, v);
        }
        for (unsigned k = 0; k < 17u; ++k) {
            const std::uint32_t v = random_float_bits(random);
            a.store32((matrix & ~3u) + 4u * k, v);
            b.store32((matrix & ~3u) + 4u * k, v);
        }
        std::uint32_t t[3] = {random(), random(), random()}, u[3] = {t[0], t[1], t[2]};
        bool done;
        std::uint32_t number = 0u, marker_at = 0u;
        const std::uint32_t sublist = (!world && random() % 8u == 0u) ? 1u + static_cast<std::uint32_t>(random() % 7u) : 0u;
        if (world) {
            const std::uint32_t number_word = random() % 16u == 0u ? 0x3A000000u | (random() & 0xFFFFu) : 0x3A000000u;
            number = number_word & 0xFFFFFFu;
            marker_at = list;
            // generated: the WORLDN store, then the block; g2 is WORLD's command word
            va.aot_store32(list, number_word);
            generated_block(va, matrix, list, 4u, 0x3B000000u, t[0], t[1], t[2]);
            done = d012::bypass::world(vb, list, matrix, number_word, u[0], u[1], u[2]);
            if (!done) {
                vb.aot_store32(list, number_word);
                generated_block(vb, matrix, list, 4u, 0x3B000000u, u[0], u[1], u[2]);
            }
        } else {
            number = random() % 16u == 0u ? (random() & 0xFFFFu) : 12u * (random() % 9u);
            marker_at = list - 4u;
            // generated: the loop's BOFS store (L_089B3E68), the block at the next word
            va.aot_store32(list - 4u, 0x2A000000u | number);
            vb.aot_store32(list - 4u, 0x2A000000u | number);
            generated_block(va, matrix, list, 0u, 0x2B000000u, t[0], t[1], t[2]);
            done = d012::bypass::bones(vb, sublist, list, matrix, number, u[0], u[1], u[2]);
            if (!done) generated_block(vb, matrix, list, 0u, 0x2B000000u, u[0], u[1], u[2]);
        }
        const bool should = ((list | matrix) & 3u) == 0u && (sublist != 0u || number <= 0x7FFFu);
        check(done == should, "the call takes the block exactly when it may");
        (done ? taken : declined) += 1u;
        check(t[0] == u[0] && t[1] == u[1] && t[2] == u[2], "t2-t4 as the generated statements leave them");
        const std::uint32_t data_at = world ? list + 4u : list;
        for (std::uint32_t at = kRam; at < kRam + 0x800u; at += 4u) {
            const std::uint32_t was = a.load32(at), now = b.load32(at);
            if (done && sublist != 0u) {   // a bone run: the marker, 9 packed words, 2 zeros; BOFS untouched
                if (at >= list && at < list + 48u) {
                    const std::uint32_t k = (at - list) / 4u;
                    std::uint32_t expect = 0u;
                    if (k == 0u) {
                        expect = d012::bypass::kBoneRunTag << 16u;
                    } else if (k <= 9u) {
                        for (unsigned byte = 0; byte < 4u; ++byte) {
                            const std::uint32_t i = 4u * (k - 1u) + byte;   // byte i of the 36
                            const std::uint32_t data = a.load32(list + 4u * (i / 3u)) & 0xFFFFFFu;
                            expect |= ((data >> (8u * (i % 3u))) & 0xFFu) << (8u * byte);
                        }
                    }
                    check(now == expect, "the bone run where the 12 BONE words were");
                } else {
                    check(was == now, "nothing else written");
                }
            } else if (done && at == marker_at) {
                check(now == d012::bypass::marker(world ? 1u : 0u, number) &&
                          was == ((world ? 0x3A000000u : 0x2A000000u) | number),
                      "the marker where the number command was");
            } else if (done && at >= data_at && at < data_at + 48u) {
                check((was >> 24u) == (world ? 0x3Bu : 0x2Bu) && now == (was << 8u),
                      "the float, truncated as the data command carries it");
            } else {
                check(was == now, "nothing else written");
            }
        }
    }
    std::printf("game side: %u cases, %u taken, %u declined\n", cases, taken, declined);
}



// ---- 2. the list reader's side ------------------------------------------------------------------------------

constexpr std::uint32_t kList = 0x08200000u, kSub = 0x08300000u, kVertices = 0x08100000u;

struct Captured {
    std::vector<unsigned char> state;
    std::vector<std::uint32_t> bones;
    std::vector<std::uint16_t> indices;
    std::uint64_t state_version{}, program_version{};
    std::int64_t raw_at{};
    std::uint32_t raw_count{}, primitive_count{};
    int primitive{};
    std::size_t vertices{};
};

std::vector<unsigned char> state_bytes(const DrawCall &call) {
    const auto *base = reinterpret_cast<const unsigned char *>(&call);
    const std::size_t at0 = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.through) - base);
    std::vector<unsigned char> bytes(base + at0, base + sizeof(DrawCall));
    const auto zero = [&](const auto &field) {
        const std::size_t at = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&field) - base) - at0;
        std::memset(bytes.data() + at, 0, sizeof field);
    };
    zero(call.raw_vertices);
    zero(call.bone_matrices);
    zero(call.state_version);
    zero(call.program_version);
    return bytes;
}

// Both forms of the lists. `blocks` gives each matrix block's form in b (true: marker and floats).
struct Lists {
    psprecomp::GuestMemory a, b;
    std::uint32_t end{};
    unsigned blocks{}, as_floats{};
};

void build(Lists &l, unsigned seed) {
    std::mt19937 random(seed);
    for (unsigned i = 0; i < 4096u; ++i) {
        const float v = static_cast<float>(i % 97u) * 0.25f;
        std::uint32_t bits;
        std::memcpy(&bits, &v, 4u);
        l.a.store32(kVertices + 4u * i, bits);
        l.b.store32(kVertices + 4u * i, bits);
    }
    std::uint32_t pc = 0u;
    const auto both = [&](std::uint32_t word) {
        l.a.store32(pc, word);
        l.b.store32(pc, word);
        pc += 4u;
    };
    const auto emit = [&](std::uint32_t command, std::uint32_t data) { both(command << 24u | (data & 0xFFFFFFu)); };
    const auto pick = [&](std::initializer_list<std::uint32_t> values) {
        return *(values.begin() + random() % values.size());
    };
    // Matrix values: often repeated (so versions by change are tried), sometimes any bits.
    const auto value = [&]() -> std::uint32_t {
        if (random() % 3u == 0u) return random_float_bits(random);
        return pick({0x3F800000u, 0x00000000u, 0x40000000u, 0xBF800000u, 0x3F000000u, 0x3F8000FFu});
    };
    // A bone or world matrix: as commands in both, or as a block in b.
    const auto matrix = [&](bool world, std::uint32_t number, bool may_float) {
        std::uint32_t f[12];
        for (std::uint32_t &x : f) x = value();
        ++l.blocks;
        if (may_float && random() % 4u != 0u) {
            ++l.as_floats;
            l.a.store32(pc, (world ? 0x3A000000u : 0x2A000000u) | number);
            l.b.store32(pc, d012::bypass::marker(world ? 1u : 0u, number));
            pc += 4u;
            for (const std::uint32_t x : f) {
                l.a.store32(pc, (world ? 0x3B000000u : 0x2B000000u) | (x >> 8u));
                l.b.store32(pc, x & 0xFFFFFF00u);
                pc += 4u;
            }
        } else {
            emit(world ? 0x3A : 0x2A, number);
            for (const std::uint32_t x : f) emit(world ? 0x3B : 0x2B, x >> 8u);
        }
    };
    const std::uint32_t base = 0x080000u;
    // Vertex types: float positions, with 0 or 1-8 float weights.
    const auto vertex_type = [&] {
        const unsigned weights = random() % 3u == 0u ? 0u : 1u + random() % 8u;
        return (3u << 7u) | (weights != 0u ? (3u << 9u) | ((weights - 1u) << 14u) : 0u);
    };
    // Sub-lists (called): a model's draws, strips going on where the last ended (merged draws), with bone
    // matrices and world matrices between them.
    std::vector<std::uint32_t> subs;
    pc = kSub;
    for (unsigned s = 0; s < 64u; ++s) {
        subs.push_back(pc);
        emit(0x10, base);
        const std::uint32_t type = vertex_type();
        emit(0x12, type);
        const std::uint32_t stride = portablekit::gpu::vertex_format(type).stride;
        std::uint32_t at = kVertices + 4u * (random() % 64u);
        emit(0x01, at & 0xFFFFFFu);
        const unsigned draws = 1u + random() % 6u;
        for (unsigned d = 0; d < draws; ++d) {
            switch (random() % 6u) {
            case 0: matrix(false, 12u * (random() % 8u), true); break;
            case 1: matrix(true, 0u, true); break;
            case 2: emit(0x1E, random() & 1u); break;
            case 3: at += stride * 8u; emit(0x01, at & 0xFFFFFFu); break;
            default: break;
            }
            const unsigned count = 3u + random() % 4u;
            emit(0x04, (random() % 2u == 0u ? 4u : 3u) << 16u | count);   // strip or triangles
            at += stride * count;
        }
        emit(0x0B, 0u);   // RET
    }
    // The main list: state, matrices (the drawer's: bones before a model's draws, then its world matrix),
    // calls of the sub-lists, draws of its own; some bone matrices in sub-lists of their own, called (as
    // bone runs in b, mostly).
    pc = kList;
    emit(0x10, base);
    for (unsigned n = 0; n < 1500u; ++n) {
        switch (random() % 9u) {
        case 0: {
            const unsigned bones = 1u + random() % 8u;
            for (unsigned k = 0; k < bones; ++k)
                matrix(false, random() % 16u == 0u ? (random() & 0x7FFFu) : 12u * k, true);
            break;
        }
        case 1: matrix(true, random() % 16u == 0u ? (random() & 0x7FFFu) : 0u, true); break;
        case 2: emit(0x0A, subs[random() % subs.size()] & 0xFFFFFFu); break;
        case 3: emit(0x21, pick({0u, 1u})); break;
        case 4: emit(0x3C, 0u); for (unsigned i = 0; i < 12u; ++i) emit(0x3D, value() >> 8u); break;
        case 5: emit(0x00, (GeState::kMarkerTag << 16u) | (random() & 0xFFFFu)); break;   // a port marker
        case 6: {
            // bone matrices in a sub-list of the drawer's other mode: BOFS here, then CALL to 12 BONE and RET
            emit(0x2A, 12u * (random() % 8u));
            const std::uint32_t jump_over = pc;
            emit(0x08, 0u);   // JUMP (target filled below)
            const std::uint32_t sub = pc;
            std::uint32_t f[12];
            for (std::uint32_t &x : f) x = value();
            ++l.blocks;
            const bool run = random() % 4u != 0u;
            if (run) ++l.as_floats;
            unsigned char bytes[36];
            for (unsigned i = 0; i < 12u; ++i)
                for (unsigned k = 0; k < 3u; ++k) bytes[3u * i + k] = static_cast<unsigned char>(f[i] >> (8u + 8u * k));
            for (unsigned i = 0; i < 12u; ++i) {
                l.a.store32(pc + 4u * i, 0x2B000000u | (f[i] >> 8u));
                std::uint32_t w = 0u;
                if (i == 0u) w = d012::bypass::kBoneRunTag << 16u;
                else if (i <= 9u) std::memcpy(&w, bytes + 4u * (i - 1u), 4u);
                l.b.store32(pc + 4u * i, run ? w : 0x2B000000u | (f[i] >> 8u));
            }
            pc += 48u;
            emit(0x0B, 0u);
            l.a.store32(jump_over, 0x08000000u | (pc & 0xFFFFFFu));
            l.b.store32(jump_over, 0x08000000u | (pc & 0xFFFFFFu));
            emit(0x0A, sub & 0xFFFFFFu);
            break;
        }
        default: {
            const std::uint32_t type = vertex_type();
            emit(0x12, type);
            emit(0x01, (kVertices + 4u * (random() % 256u)) & 0xFFFFFFu);
            emit(0x04, 3u << 16u | 3u);
            break;
        }
        }
    }
    emit(0x0C, 0u);   // END
    l.end = pc;
}

std::vector<Captured> run(const psprecomp::GuestMemory &memory, bool by_change, bool fill, bool merge,
                          unsigned stall_seed, std::uint32_t end) {
    portablekit::gpu::set_merge_draws(merge);
    GeState ge;
    ge.set_raw_vertices(true);
    ge.set_version_by_change(by_change);
    ge.set_fill_every_draw(fill);
    std::vector<Captured> draws;
    const std::uint8_t *vertices = memory.raw_pointer(kVertices, 4u);
    ge.set_draw_sink([&](const DrawCall &call) {
        Captured c;
        c.state = state_bytes(call);
        if (call.bone_matrices != nullptr) {
            c.bones.resize(96u);
            std::memcpy(c.bones.data(), call.bone_matrices, 96u * 4u);
        }
        c.indices.assign(call.indices.begin(), call.indices.end());
        c.state_version = call.state_version;
        c.program_version = call.program_version;
        c.raw_at = call.raw_vertices != nullptr ? call.raw_vertices - vertices : -1;
        c.raw_count = call.raw_count;
        c.primitive_count = call.primitive_count;
        c.primitive = static_cast<int>(call.primitive);
        c.vertices = call.vertices.size();
        draws.push_back(std::move(c));
    });
    bool finished = false;
    std::uint32_t pc = kList;
    if (stall_seed == 0u) {
        ge.execute(memory, pc, 0u, finished);
    } else {
        // The list handed over in pieces: the stall moved on by a random amount each time, anywhere.
        std::mt19937 random(stall_seed);
        std::uint32_t stall = kList;
        for (unsigned guard = 0; !finished && guard < 100000u; ++guard) {
            stall = std::min<std::uint32_t>(end, stall + 4u * (1u + static_cast<std::uint32_t>(random() % 40u)));
            pc = ge.execute(memory, pc, stall == end ? 0u : stall, finished);
        }
    }
    check(finished, "the list runs to its end");
    return draws;
}

bool same(const Captured &x, const Captured &y) {
    return x.state == y.state && x.bones == y.bones && x.indices == y.indices && x.state_version == y.state_version &&
           x.program_version == y.program_version && x.raw_at == y.raw_at && x.raw_count == y.raw_count &&
           x.primitive_count == y.primitive_count && x.primitive == y.primitive && x.vertices == y.vertices;
}

void reader_side(unsigned seeds) {
    unsigned lists = 0u, draws = 0u, blocks = 0u, as_floats = 0u;
    for (unsigned seed = 1; seed <= seeds; ++seed) {
        Lists l;
        build(l, seed);
        blocks += l.blocks;
        as_floats += l.as_floats;
        for (const bool by_change : {true, false})
            for (const bool fill : {false, true})
                for (const bool merge : {true, false})
                    for (const unsigned stalls : {0u, seed * 7u + 1u}) {
                        const std::vector<Captured> a = run(l.a, by_change, fill, merge, stalls, l.end);
                        const std::vector<Captured> b = run(l.b, by_change, fill, merge, stalls, l.end);
                        ++lists;
                        draws += static_cast<unsigned>(a.size());
                        check(a.size() == b.size(), "as many draws");
                        unsigned wrong = 0u;
                        for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
                            if (!same(a[i], b[i])) ++wrong;
                        if (wrong != 0u)
                            std::printf("seed %u (by change %d, fill %d, merge %d, stalls %u): %u of %zu draws differ\n",
                                        seed, by_change, fill, merge, stalls, wrong, a.size());
                        check(wrong == 0u, "every draw the same");
                    }
    }
    std::printf("reader side: %u list runs, %u draws, %u matrices (%u as blocks)\n", lists, draws, blocks,
                as_floats);
}

} // namespace

int main(int argc, char **argv) {
    const unsigned cases = argc > 1 ? static_cast<unsigned>(std::strtoul(argv[1], nullptr, 0)) : 200000u;
    const unsigned seeds = argc > 2 ? static_cast<unsigned>(std::strtoul(argv[2], nullptr, 0)) : 12u;
    game_side(cases, 1u);
    reader_side(seeds);
    if (g_failures != 0) {
        std::printf("%d failures\n", g_failures);
        return 1;
    }
    std::puts("matrix bypass tests passed");
    return 0;
}
