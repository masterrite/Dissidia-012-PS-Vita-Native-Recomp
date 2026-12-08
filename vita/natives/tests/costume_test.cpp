// d012_costume_resolve on a battle snapshot (rear-touch snap_N.bin): the costume each choice gives
// per character. g++ -std=c++20 -ffunction-sections ... costume_test.cpp costume_test_stubs.cpp
// ../../../port-src/port/host/d012_costume.cpp -Wl,--gc-sections; ./a.out snap_4.bin
#include "psprecomp/allegrex_context.hpp"
#include <cstdio>
#include <cstdint>
#include <vector>
#include <cstring>
extern "C" int d012_costume_choice;
extern "C" int d012_costume_resolve(psprecomp::AllegrexContext *ctx, std::uint8_t *ram);
int main(int argc, char **argv) {
    std::vector<std::uint8_t> ram(64u << 20);
    FILE *f = std::fopen(argv[1], "rb");
    std::fread(ram.data() + 0x00800000, 1, 0x01800000, f);
    std::fclose(f);
    for (int ch : {30, 27, 28, 24, 31, 11}) {
        std::printf("char %d:", ch);
        for (int k = 0; k <= 8; ++k) {
            d012_costume_choice = k;
            psprecomp::AllegrexContext ctx{};
            ctx.gpr[4] = ch; ctx.gpr[5] = 0xFFFFFFFFu; ctx.gpr[6] = 0; ctx.gpr[31] = 0x088F9924u;
            d012_costume_resolve(&ctx, ram.data());
            std::printf(" k%d->%d", k, (int)(std::int32_t)ctx.gpr[5]);
        }
        std::printf("\n");
    }
    // not CPU (explicit costume) and assist: untouched
    d012_costume_choice = 1; psprecomp::AllegrexContext c{}; c.gpr[4]=30; c.gpr[5]=2; d012_costume_resolve(&c, ram.data());
    psprecomp::AllegrexContext a{}; a.gpr[4]=30; a.gpr[5]=0xFFFFFFFFu; a.gpr[6]=1; d012_costume_resolve(&a, ram.data());
    std::printf("explicit 2 -> %d, assist -> %d\n", (int)c.gpr[5], (int)(std::int32_t)a.gpr[5]);
}
