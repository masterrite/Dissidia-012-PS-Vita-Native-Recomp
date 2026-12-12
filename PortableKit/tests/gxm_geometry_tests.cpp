// The GXM renderer's index lists (host/gpu/gxm_geometry.hpp) against the code
// test 80 wrote them with, and the drawer's handoff of a draw
// (gpu::take_draw, host/gpu/draw_geometry_loan.hpp). No GXM, no Vita.
#include "gpu/draw_geometry_loan.hpp"
#include "gpu/gxm_geometry.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <random>
#include <vector>

namespace {

int g_failures = 0;

void check(bool condition, const char *what) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        ++g_failures;
    }
}

using portablekit::gpu::PrimitiveType;

// Test 80's triangle_list, as it was: two-byte stores straight into the buffer.
std::uint32_t reference_triangle_list(PrimitiveType primitive, const std::uint16_t *indices, std::uint32_t count,
                                      std::uint32_t base, std::uint16_t *out) {
    const auto at = [indices, base](std::uint32_t k) {
        return static_cast<std::uint16_t>(base + (indices != nullptr ? indices[k] : k));
    };
    std::uint32_t written = 0u;
    if (primitive == PrimitiveType::TriangleStrip) {
        for (std::uint32_t k = 0; k + 2u < count; ++k) {
            out[written++] = at(k + (k & 1u));
            out[written++] = at(k + 1u - (k & 1u));
            out[written++] = at(k + 2u);
        }
    } else if (primitive == PrimitiveType::TriangleFan) {
        for (std::uint32_t k = 1; k + 1u < count; ++k) {
            out[written++] = at(0u);
            out[written++] = at(k);
            out[written++] = at(k + 1u);
        }
    } else {
        for (std::uint32_t k = 0; k + 2u < count; k += 3u) {
            out[written++] = at(k);
            out[written++] = at(k + 1u);
            out[written++] = at(k + 2u);
        }
    }
    return written;
}

void triangle_lists() {
    std::mt19937 random(81u);
    const PrimitiveType primitives[] = {PrimitiveType::Triangles, PrimitiveType::TriangleStrip,
                                        PrimitiveType::TriangleFan};
    // Counts around the staging block's size (510 indices) and well past it,
    // and starting points at every alignment (a draw joining a batch starts
    // wherever the batch's indices end).
    const std::uint32_t counts[] = {0u, 1u, 2u, 3u, 4u, 5u, 169u, 170u, 171u, 172u, 340u, 511u, 512u, 513u,
                                    1021u, 4000u, 65536u};
    unsigned cases = 0u;
    for (const PrimitiveType primitive : primitives) {
        for (const std::uint32_t count : counts) {
            for (const bool indexed : {false, true}) {
                for (const std::uint32_t start : {0u, 1u, 2u, 3u}) {
                    std::vector<std::uint16_t> indices(count);
                    for (auto &i : indices) i = static_cast<std::uint16_t>(random() % 2000u);
                    const std::uint32_t base = random() % 3000u;
                    const std::size_t room = static_cast<std::size_t>(count) * 3u + 16u;
                    std::vector<std::uint16_t> want(room, 0xBEEFu), got(room, 0xBEEFu);
                    const std::uint32_t n_want = reference_triangle_list(
                        primitive, indexed ? indices.data() : nullptr, count, base, want.data() + start);
                    const std::uint32_t n_got = portablekit::gpu::triangle_list(
                        primitive, indexed ? indices.data() : nullptr, count, base, got.data() + start);
                    check(n_want == n_got, "the same number of indices");
                    check(want == got, "the same indices, and nothing written outside them");
                    check(n_got == portablekit::gpu::triangle_list_size(primitive, count), "triangle_list_size agrees");
                    // Test 87's two-at-a-time lists: the same indices.
                    std::vector<std::uint16_t> fast(room, 0xBEEFu);
                    const std::uint32_t n_fast = portablekit::gpu::triangle_list_fast(
                        primitive, indexed ? indices.data() : nullptr, count, base, fast.data() + start);
                    check(n_fast == n_want && fast == want, "triangle_list_fast: the same indices, nothing outside");
                    ++cases;
                }
            }
        }
    }
    // triangle_list_fast where 16-bit sums wrap: bases up to 0xFFFF and
    // indices anywhere in 0-0xFFFF (a game's index past its draw's vertices),
    // each half of a word wrapping on its own as the one-by-one sum does.
    for (int round = 0; round < 3000; ++round) {
        const PrimitiveType primitive = primitives[random() % 3u];
        const std::uint32_t count = random() % 1200u;
        const bool indexed = (random() & 1u) != 0u;
        const std::uint32_t base = (random() & 1u) ? 0xFFFFu - random() % 64u : random() % 0x10000u;
        std::vector<std::uint16_t> indices(count + 4u);
        for (auto &i : indices) i = static_cast<std::uint16_t>((random() & 3u) ? random() % 0x10000u : 0xFFFFu - random() % 8u);
        const std::uint32_t start = random() % 4u;
        const std::size_t room = static_cast<std::size_t>(count) * 3u + 16u;
        std::vector<std::uint16_t> want(room, 0xBEEFu), fast(room, 0xBEEFu);
        const std::uint32_t n_want = reference_triangle_list(primitive, indexed ? indices.data() : nullptr, count, base,
                                                             want.data() + start);
        const std::uint32_t n_fast = portablekit::gpu::triangle_list_fast(primitive, indexed ? indices.data() : nullptr,
                                                                          count, base, fast.data() + start);
        check(n_fast == n_want && fast == want, "triangle_list_fast with wrapping sums");
        ++cases;
    }
    // lane_add: each half wraps on its own.
    for (std::uint32_t a : {0x0000FFFFu, 0xFFFF0000u, 0xFFFFFFFFu, 0x80008000u, 0x7FFF7FFFu, 0x12345678u})
        for (std::uint32_t b : {0x00000001u, 0x00010000u, 0x00010001u, 0x80008000u, 0xFFFFFFFFu}) {
            const std::uint32_t lo = ((a & 0xFFFFu) + (b & 0xFFFFu)) & 0xFFFFu, hi = ((a >> 16u) + (b >> 16u)) & 0xFFFFu;
            check(portablekit::gpu::lane_add(a, b) == (lo | hi << 16u), "lane_add");
        }
    // One at a time (the renderer's CPU-vertex draws), across several blocks.
    for (const std::uint32_t count : {0u, 1u, 509u, 510u, 511u, 1530u, 3001u}) {
        std::vector<std::uint16_t> got(count + 8u, 0xBEEFu), want(count + 8u, 0xBEEFu);
        portablekit::gpu::IndexOut out(got.data() + 1);
        for (std::uint32_t i = 0; i < count; ++i) {
            out.one(static_cast<std::uint16_t>(i * 7u));
            want[i + 1u] = static_cast<std::uint16_t>(i * 7u);
        }
        check(out.finish() == count, "IndexOut::one counts what it wrote");
        check(got == want, "IndexOut::one writes each index once, in order");
        ++cases;
    }
    std::printf("index lists: %u cases\n", cases);
}

portablekit::gpu::DrawCall a_draw(std::uint32_t seed, std::size_t vertices, std::size_t indices) {
    portablekit::gpu::DrawCall call;
    call.primitive = PrimitiveType::TriangleStrip;
    call.vertex_type = seed;
    call.state_version = seed * 3u;
    call.world[5] = static_cast<float>(seed);
    call.texture.address = 0x04000000u + seed;
    call.vertices.resize(vertices);
    for (std::size_t i = 0; i < vertices; ++i) call.vertices[i].position[0] = static_cast<float>(seed + i);
    call.indices.resize(indices);
    for (std::size_t i = 0; i < indices; ++i) call.indices[i] = static_cast<std::uint16_t>(seed + i);
    return call;
}

void handoff() {
    using portablekit::gpu::DrawCall;
    DrawCall current = a_draw(1u, 300u, 900u);  // the drawer's last draw: big buffers
    DrawCall slot = a_draw(2u, 10u, 24u);        // the next one, as the reader left it
    const DrawCall expected = slot;
    const auto *slot_vertices = slot.vertices.data();
    const auto *slot_indices = slot.indices.data();
    const auto *old_vertices = current.vertices.data();
    portablekit::gpu::take_draw(current, slot);
    check(current.vertex_type == expected.vertex_type && current.state_version == expected.state_version &&
              current.world == expected.world && current.texture.address == expected.texture.address &&
              current.primitive == expected.primitive,
          "the state is copied");
    check(current.vertices.size() == 10u && current.indices.size() == 24u, "the geometry is the slot's");
    check(current.vertices.data() == slot_vertices && current.indices.data() == slot_indices,
          "the geometry changes hands, not copied");
    bool same = true;
    for (std::size_t i = 0; i < 10u; ++i) same = same && current.vertices[i].position[0] == expected.vertices[i].position[0];
    for (std::size_t i = 0; i < 24u; ++i) same = same && current.indices[i] == expected.indices[i];
    check(same, "the geometry's values");
    check(slot.vertices.empty() && slot.indices.empty(), "the slot is left with empty geometry");
    check(slot.vertices.data() == old_vertices && slot.vertices.capacity() >= 300u,
          "the slot keeps the drawer's old buffers for the reader to fill");
    // The reader fills the slot again as it does (copy assignment), the
    // drawer takes it again: still the same values.
    slot = a_draw(5u, 400u, 3u);
    portablekit::gpu::take_draw(current, slot);
    check(current.vertex_type == 5u && current.vertices.size() == 400u && current.indices.size() == 3u &&
              current.vertices[399].position[0] == 404.0f && current.indices[2] == 7u,
          "a second handoff");
    // Without geometry (a GPU-vertex draw's vertices stay in guest memory).
    slot = a_draw(9u, 0u, 0u);
    portablekit::gpu::take_draw(current, slot);
    check(current.vertices.empty() && current.indices.empty() && current.vertex_type == 9u, "a draw without geometry");
    std::puts("handoff: checked");
}


// Test 89's handoff of a full draw's state in pieces (send_state, take_state)
// through a ring of three reused slots, so a slot always holds an older
// draw's pieces: full draws that change a few fields, repeated draws
// (DrawLite: only the fields every draw carries), and flips (the reader's
// copy marked invalid). After every draw the drawer's state must be the
// reader's, byte for byte (the bones pointer is the slot's: left out).
void state_delta() {
    using portablekit::gpu::DrawCall;
    using portablekit::gpu::StateDelta;
    std::mt19937 random(89u);
    DrawCall call;           // the reader's state, changed in place as the GE's is
    DrawCall slots[3];
    std::array<float, 96> bones[3]{};
    DrawCall current;        // the drawer's
    portablekit::gpu::DeltaMirror mirror;
    const std::size_t at0 = StateDelta::offset(), n = StateDelta::size();
    const std::size_t bone_at = static_cast<std::size_t>(reinterpret_cast<const unsigned char *>(&call.bone_matrices) -
                                                         reinterpret_cast<const unsigned char *>(&call)) - at0;
    unsigned full = 0u, lite = 0u, flips = 0u, pieces_sent = 0u, mismatches = 0u;
    std::uint64_t version = 1u;
    bool sent_valid = false;
    for (unsigned i = 0; i < 20000u; ++i) {
        const unsigned roll = random() % 100u;
        if (roll < 3u) {  // a flip
            mirror.valid = false;
            sent_valid = false;
            ++flips;
            continue;
        }
        const bool repeat = sent_valid && roll < 50u;
        if (!repeat) {
            // A few of the state's fields change, as between two of a game's draws.
            switch (random() % 6u) {
            case 0: call.texture.address = 0x04000000u + (random() % 64u) * 0x1000u; break;
            case 1: call.world[random() % 16u] = static_cast<float>(random() % 1000u); break;
            case 2: call.lighting_enabled = !call.lighting_enabled; break;
            case 3: call.blend.enabled = !call.blend.enabled; break;
            case 4: call.vertex_type = random() % 0x20000u; break;
            default: call.material_color = random(); break;
            }
            call.state_version = ++version;
            call.program_version = version;
        }
        call.primitive = static_cast<portablekit::gpu::PrimitiveType>(3u + random() % 3u);
        call.vertex_address = random();
        call.raw_count = random() % 300u;
        call.raw_stride = 20u + random() % 4u * 4u;
        call.raw_vertices = reinterpret_cast<const std::uint8_t *>(static_cast<std::uintptr_t>(0x1000u + random() % 0x1000u));
        call.bone_matrices = random() % 2u ? reinterpret_cast<const float *>(&call) : nullptr;
        call.indices.assign(random() % 5u, static_cast<std::uint16_t>(i));
        DrawCall &slot = slots[i % 3u];
        std::uint64_t pieces = 0u;
        if (repeat) {
            portablekit::gpu::copy_draw_fields(slot, call);
            ++lite;
        } else {
            pieces = portablekit::gpu::send_state(call, slot, mirror);
            sent_valid = true;
            ++full;
            pieces_sent += static_cast<unsigned>(__builtin_popcountll(pieces));
        }
        slot.indices = call.indices;
        if (call.bone_matrices != nullptr) slot.bone_matrices = bones[i % 3u].data();  // (as hle_media: the slot's own)
        // The drawer.
        if (repeat) {
            portablekit::gpu::copy_draw_fields(current, slot);
            current.indices.swap(slot.indices);
        } else {
            portablekit::gpu::take_state(current, slot, pieces);
        }
        unsigned char a[StateDelta::kMaxBytes], b[StateDelta::kMaxBytes];
        std::memcpy(a, reinterpret_cast<const unsigned char *>(&current) + at0, n);
        std::memcpy(b, reinterpret_cast<const unsigned char *>(&call) + at0, n);
        std::memset(a + bone_at, 0, sizeof(const float *));
        std::memset(b + bone_at, 0, sizeof(const float *));
        const bool same = std::memcmp(a, b, n) == 0 && current.primitive == call.primitive &&
                          current.indices == call.indices &&
                          (current.bone_matrices != nullptr) == (call.bone_matrices != nullptr);
        if (!same) ++mismatches;
    }
    check(mismatches == 0u, "the drawer's state is the reader's after every draw");
    check(full > 1000u && lite > 1000u && flips > 100u, "every kind of item ran");
    const double per_draw = static_cast<double>(pieces_sent) / full;
    check(per_draw < 0.5 * static_cast<double>((n + 31u) / 32u), "a full draw sends fewer than half the pieces");
    std::printf("state in pieces: %u full draws, %u repeated, %u flips; %.1f of %zu pieces a full draw\n", full, lite,
                flips, per_draw, (n + 31u) / 32u);
}

// Test 89's vertex copy against memcpy: every size to 1,100 bytes, at every
// misalignment of source and destination, nothing written past the end.
void vertex_copy() {
    std::vector<unsigned char> source(1200u), want(1300u), got(1300u);
    for (std::size_t i = 0; i < source.size(); ++i) source[i] = static_cast<unsigned char>(i * 37u + 11u);
    unsigned cases = 0u;
    for (std::size_t n = 0; n <= 1100u; ++n) {
        for (std::size_t from = 0; from < 4u; ++from) {
            for (std::size_t to = 0; to < 4u; ++to) {
                std::fill(want.begin(), want.end(), 0xA5u);
                std::fill(got.begin(), got.end(), 0xA5u);
                std::memcpy(want.data() + to, source.data() + from, n);
                portablekit::gpu::copy_vertices(got.data() + to, source.data() + from, n);
                if (want != got) {
                    check(false, "copy_vertices copies as memcpy, and nothing more");
                    return;
                }
                ++cases;
            }
        }
    }
    std::printf("vertex copy: %u cases\n", cases);
}

// Test 94's compact handoff: a repeated draw's own fields through the front
// of its slot (take_draw_fields, give_draw_fields) land in the drawer's state
// as copy_draw_fields put them, every field, and nothing else changes.
void draw_fields() {
    using portablekit::gpu::DrawCall;
    std::mt19937 random(94u);
    unsigned mismatches = 0u;
    for (unsigned i = 0; i < 5000u; ++i) {
        DrawCall call;
        call.primitive = static_cast<portablekit::gpu::PrimitiveType>(random() % 8u);
        call.vertex_address = random();
        call.index_address = random();
        call.primitive_count = random();
        call.raw_count = random();
        call.raw_stride = random();
        call.raw_vertices = reinterpret_cast<const std::uint8_t *>(static_cast<std::uintptr_t>(random()));
        call.bone_matrices = random() % 2u ? reinterpret_cast<const float *>(static_cast<std::uintptr_t>(random() | 4u)) : nullptr;
        call.texture.address = random();  // (state: must not move)
        DrawCall old_way, new_way;
        old_way.texture.address = new_way.texture.address = 0x1234u;
        portablekit::gpu::copy_draw_fields(old_way, call);
        portablekit::gpu::DrawFields fields;
        portablekit::gpu::take_draw_fields(fields, call);
        portablekit::gpu::give_draw_fields(new_way, fields);
        const bool same = old_way.primitive == new_way.primitive && old_way.vertex_address == new_way.vertex_address &&
                          old_way.index_address == new_way.index_address &&
                          old_way.primitive_count == new_way.primitive_count && old_way.raw_count == new_way.raw_count &&
                          old_way.raw_stride == new_way.raw_stride && old_way.raw_vertices == new_way.raw_vertices &&
                          old_way.bone_matrices == new_way.bone_matrices && new_way.texture.address == 0x1234u &&
                          new_way.primitive == call.primitive && new_way.raw_vertices == call.raw_vertices;
        if (!same) ++mismatches;
    }
    check(mismatches == 0u, "a repeated draw's fields through the slot's front, as copy_draw_fields");
    std::printf("draw fields: 5000 checked\n");
}

// The ring's room for a draw (test 132): its first build worked out a resident
// draw's place in the ring from a batch whose vertices were in a slab, and
// every resident draw that joined a batch was dropped as if the frame were
// full.
void ring_room() {
    using namespace portablekit::gpu;
    std::vector<std::uint8_t> ring(6u << 20u), slab(1u << 20u);
    const std::size_t at = ring_vertex_at(true, true, slab.data(), 40u, 20u, ring.data(), 1000u);
    if (at != 0u || !ring_fits(true, at, 2000u, ring.size())) {
        std::printf("FAIL: a resident draw joining a resident batch does not fit\n");
        ++g_failures;
    }
    const std::size_t joined = ring_vertex_at(false, true, ring.data() + 4096u, 10u, 20u, ring.data(), 4296u);
    if (joined != 4296u || !ring_fits(false, joined, 2000u, ring.size())) {
        std::printf("FAIL: a ring draw joining a ring batch goes at %zu\n", joined);
        ++g_failures;
    }
    if (ring_fits(false, ring.size() - 100u, 2000u, ring.size())) {
        std::printf("FAIL: a ring draw past the end fits\n");
        ++g_failures;
    }
    if (ring_vertex_at(false, false, nullptr, 0u, 20u, ring.data(), 1001u) != 1024u) {
        std::printf("FAIL: a new ring batch not at the next 32-byte boundary\n");
        ++g_failures;
    }
}

// Whether a draw may read a drawn buffer as its texture (test 139): test
// 138 left out every palette read of a 16-bit buffer (EX Revenge's stage).
void render_reads() {
    using namespace portablekit::gpu;
    struct Case {
        std::uint32_t texture, buffer;
        bool palette, ok;
        const char *what;
    };
    const Case cases[] = {
        {6u, 1u, true, true, "a 16-bit palette read of a 5551 buffer (EX Revenge)"},
        {6u, 0u, true, true, "a palette read of a 5650 buffer"},
        {6u, 2u, true, true, "a palette read of a 4444 buffer"},
        {6u, 3u, true, false, "a palette read of an 8888 buffer: not done"},
        {3u, 1u, false, false, "8888 read from a 5551 buffer: another size"},
        {6u, 1u, false, false, "a palette format not read as a palette"},
        {1u, 1u, false, true, "5551 from 5551"},
        {0u, 2u, false, true, "5650 from 4444: the same size"},
        {3u, 3u, false, true, "8888 from 8888"},
    };
    for (const Case &c : cases)
        if (render_read_size_ok(c.texture, c.buffer, c.palette) != c.ok) {
            std::printf("FAIL: %s\n", c.what);
            ++g_failures;
        }
}

} // namespace

int main() {
    render_reads();
    ring_room();
    triangle_lists();
    handoff();
    state_delta();
    vertex_copy();
    draw_fields();
    if (g_failures != 0) {
        std::printf("%d failures\n", g_failures);
        return 1;
    }
    std::puts("gxm geometry tests passed");
    return 0;
}
