// The comparison half of vfpu_quads_test.py, which puts the operations' names (kNames) in front.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <random>

extern "C" void with_neon(int op, float *file, std::uint32_t *control, std::uint8_t *ram);
extern "C" void without_neon(int op, float *file, std::uint32_t *control, std::uint8_t *ram);

int main(int argc, char **argv) {
    const int trials = argc > 1 ? std::atoi(argv[1]) : 1000;
    std::mt19937 random(12);
    // (NaNs and infinities only where no arithmetic makes new NaNs, whose bits are the unit's own.)
    const float odd[4] = {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::nanf("5"), -std::nanf("7")};
    bool any = false;
    const auto number = [&]() -> float {
        if (any && random() % 4u == 0u) return odd[random() % 4u];
        switch (random() % 8u) {
        case 0: return 0.0f;
        case 1: return 1.0f;
        case 2: return -1.0f;
        case 3: return static_cast<float>(static_cast<int>(random() % 2001u) - 1000) * 1.37f;
        default: return static_cast<float>(static_cast<std::int32_t>(random())) / 2147483648.0f * 4.0f;
        }
    };
    int bad = 0;
    for (int op = 0; op < static_cast<int>(std::size(kNames)); ++op) {
        int wrong = 0;
        any = std::strstr(kNames[op], "minmax") != nullptr || std::strstr(kNames[op], "quad_ct") != nullptr ||
              std::strstr(kNames[op], "<'c'") != nullptr || std::strstr(kNames[op], "<' '") != nullptr;
        for (int t = 0; t < trials; ++t) {
            alignas(16) float a[128], b[128];
            alignas(16) std::uint8_t ra[256], rb[256];
            std::uint32_t ca[4]{0xE4u, 0xE4u, 0u, random() & 0x3Fu}, cb[4];
            for (float &v : a) v = number();
            for (int i = 0; i < 64; ++i) {
                const float v = number();
                std::memcpy(ra + i * 4, &v, 4);
            }
            if (t % 16 == 15 && std::strstr(kNames[op], "true>") == nullptr) ca[random() % 2u] = 0xE4u ^ (1u << (16u + random() % 4u));   // a prefix set (not where none can be)
            std::memcpy(b, a, sizeof b);
            std::memcpy(rb, ra, sizeof rb);
            std::memcpy(cb, ca, sizeof cb);
            with_neon(op, a, ca, ra);
            without_neon(op, b, cb, rb);
            if (std::memcmp(a, b, sizeof a) != 0 || std::memcmp(ra, rb, sizeof ra) != 0 || std::memcmp(ca, cb, sizeof ca) != 0) ++wrong;
        }
        if (wrong != 0) {
            std::printf("  differs in %d of %d: %s\n", wrong, trials, kNames[op]);
            ++bad;
        }
    }
    std::printf("vfpu_quads_test: %d of %zu operations differ\n", bad, std::size(kNames));
    return bad != 0 ? 1 : 0;
}
