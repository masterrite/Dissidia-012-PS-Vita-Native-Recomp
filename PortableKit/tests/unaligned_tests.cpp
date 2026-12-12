// LWL/LWR/SWL/SWR: the generated code's inline forms (AotFastView, compiled
// into every unit) against GuestMemory's (the interpreter's and the
// out-of-line AOT path's), for every byte offset and many values.
#include "psprecomp/corpus_abi.hpp"
#include "psprecomp/guest_memory.hpp"

#include <cstdio>
#include <random>

int main() {
    psprecomp::GuestMemory memory;
    const psprecomp::AotFastView view = memory.aot_fast_view();
    std::mt19937 rng(73);
    constexpr std::uint32_t base = 0x08900000u;
    unsigned checks = 0;
    for (int round = 0; round < 20000; ++round) {
        const std::uint32_t word = rng(), value = rng(), address = base + (rng() & 0xFFCu) + (rng() & 3u);
        const std::uint32_t aligned = address & ~3u;
        memory.store32(aligned, word);
        if (view.aot_load_word_left(address, value) != memory.load_word_left(address, value) ||
            view.aot_load_word_left(address, value) != memory.aot_load_word_left(address, value) ||
            view.aot_load_word_right(address, value) != memory.load_word_right(address, value) ||
            view.aot_load_word_right(address, value) != memory.aot_load_word_right(address, value)) {
            std::fprintf(stderr, "unaligned load mismatch at 0x%08X\n", address);
            return 1;
        }
        std::uint32_t results[4];
        for (int form = 0; form < 4; ++form) {
            memory.store32(aligned, word);
            if (form == 0) view.aot_store_word_left(address, value);
            if (form == 1) memory.store_word_left(address, value);
            if (form == 2) view.aot_store_word_right(address, value);
            if (form == 3) memory.store_word_right(address, value);
            results[form] = memory.load32(aligned);
        }
        memory.store32(aligned, word);
        memory.aot_store_word_left(address, value);
        const std::uint32_t aot_left = memory.load32(aligned);
        memory.store32(aligned, word);
        memory.aot_store_word_right(address, value);
        const std::uint32_t aot_right = memory.load32(aligned);
        if (results[0] != results[1] || results[0] != aot_left || results[2] != results[3] || results[2] != aot_right) {
            std::fprintf(stderr, "unaligned store mismatch at 0x%08X\n", address);
            return 2;
        }
        checks += 8;
    }
    std::printf("unaligned access: %u checks agree\n", checks);
}
