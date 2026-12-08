#include "save_data/aes128.hpp"

namespace portablekit::savedata {
namespace {

struct Tables {
    std::uint8_t sbox[256];
    std::uint8_t inverse[256];
    std::uint32_t te[4][256];
    std::uint32_t td[4][256];

    Tables() {
        // The S-box from GF(2^8) inverses and the affine map.
        std::uint8_t p = 1u, q = 1u;
        do {
            p = static_cast<std::uint8_t>(p ^ (p << 1u) ^ ((p & 0x80u) ? 0x1Bu : 0u));
            q ^= static_cast<std::uint8_t>(q << 1u);
            q ^= static_cast<std::uint8_t>(q << 2u);
            q ^= static_cast<std::uint8_t>(q << 4u);
            if (q & 0x80u) q ^= 0x09u;
            const auto rotl = [](std::uint8_t x, unsigned n) {
                return static_cast<std::uint8_t>((x << n) | (x >> (8u - n)));
            };
            const auto value = static_cast<std::uint8_t>(q ^ rotl(q, 1) ^ rotl(q, 2) ^ rotl(q, 3) ^ rotl(q, 4) ^ 0x63u);
            sbox[p] = value;
        } while (p != 1u);
        sbox[0] = 0x63u;
        for (unsigned i = 0; i < 256u; ++i) inverse[sbox[i]] = static_cast<std::uint8_t>(i);

        for (unsigned i = 0; i < 256u; ++i) {
            const std::uint32_t s = sbox[i];
            const std::uint32_t s2 = mul(sbox[i], 2u), s3 = mul(sbox[i], 3u);
            const std::uint32_t e = (s2 << 24u) | (s << 16u) | (s << 8u) | s3;
            const std::uint8_t v = inverse[i];
            const std::uint32_t d = (std::uint32_t{mul(v, 14u)} << 24u) | (std::uint32_t{mul(v, 9u)} << 16u) |
                                    (std::uint32_t{mul(v, 13u)} << 8u) | mul(v, 11u);
            for (unsigned t = 0; t < 4u; ++t) {
                te[t][i] = t == 0u ? e : (e >> (8u * t)) | (e << (32u - 8u * t));
                td[t][i] = t == 0u ? d : (d >> (8u * t)) | (d << (32u - 8u * t));
            }
        }
    }

    static std::uint8_t mul(std::uint8_t a, unsigned b) {
        std::uint8_t result = 0u;
        while (b != 0u) {
            if (b & 1u) result ^= a;
            a = static_cast<std::uint8_t>((a << 1u) ^ ((a & 0x80u) ? 0x1Bu : 0u));
            b >>= 1u;
        }
        return result;
    }
};

const Tables &tables() {
    static const Tables t;
    return t;
}

std::uint32_t load(const std::uint8_t *p) {
    return (std::uint32_t{p[0]} << 24u) | (std::uint32_t{p[1]} << 16u) | (std::uint32_t{p[2]} << 8u) | p[3];
}

void store(std::uint8_t *p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v >> 24u);
    p[1] = static_cast<std::uint8_t>(v >> 16u);
    p[2] = static_cast<std::uint8_t>(v >> 8u);
    p[3] = static_cast<std::uint8_t>(v);
}

} // namespace

Aes128::Aes128(const Block &key) {
    const Tables &t = tables();
    auto &rk = encrypt_keys_;
    for (unsigned i = 0; i < 4u; ++i) rk[i] = load(key.data() + 4u * i);
    std::uint32_t rcon = 0x01u;
    for (unsigned i = 4; i < 44u; ++i) {
        std::uint32_t w = rk[i - 1u];
        if (i % 4u == 0u) {
            w = (std::uint32_t{t.sbox[(w >> 16u) & 0xFFu]} << 24u) | (std::uint32_t{t.sbox[(w >> 8u) & 0xFFu]} << 16u) |
                (std::uint32_t{t.sbox[w & 0xFFu]} << 8u) | t.sbox[w >> 24u];
            w ^= rcon << 24u;
            rcon = Tables::mul(static_cast<std::uint8_t>(rcon), 2u);
        }
        rk[i] = rk[i - 4u] ^ w;
    }
    // The equivalent inverse cipher: rounds in reverse, the middle ones
    // through InvMixColumns.
    auto &dk = decrypt_keys_;
    for (unsigned round = 0; round <= 10u; ++round)
        for (unsigned c = 0; c < 4u; ++c) {
            const std::uint32_t w = rk[4u * (10u - round) + c];
            if (round == 0u || round == 10u) {
                dk[4u * round + c] = w;
                continue;
            }
            dk[4u * round + c] = t.td[0][t.sbox[w >> 24u]] ^ t.td[1][t.sbox[(w >> 16u) & 0xFFu]] ^
                                 t.td[2][t.sbox[(w >> 8u) & 0xFFu]] ^ t.td[3][t.sbox[w & 0xFFu]];
        }
}

Block Aes128::encrypt(const Block &input) const {
    const Tables &t = tables();
    const auto &rk = encrypt_keys_;
    std::uint32_t s0 = load(input.data()) ^ rk[0], s1 = load(input.data() + 4) ^ rk[1];
    std::uint32_t s2 = load(input.data() + 8) ^ rk[2], s3 = load(input.data() + 12) ^ rk[3];
    for (unsigned r = 1; r < 10u; ++r) {
        const std::uint32_t *k = rk.data() + 4u * r;
        const std::uint32_t t0 = t.te[0][s0 >> 24] ^ t.te[1][(s1 >> 16) & 0xFF] ^ t.te[2][(s2 >> 8) & 0xFF] ^ t.te[3][s3 & 0xFF] ^ k[0];
        const std::uint32_t t1 = t.te[0][s1 >> 24] ^ t.te[1][(s2 >> 16) & 0xFF] ^ t.te[2][(s3 >> 8) & 0xFF] ^ t.te[3][s0 & 0xFF] ^ k[1];
        const std::uint32_t t2 = t.te[0][s2 >> 24] ^ t.te[1][(s3 >> 16) & 0xFF] ^ t.te[2][(s0 >> 8) & 0xFF] ^ t.te[3][s1 & 0xFF] ^ k[2];
        const std::uint32_t t3 = t.te[0][s3 >> 24] ^ t.te[1][(s0 >> 16) & 0xFF] ^ t.te[2][(s1 >> 8) & 0xFF] ^ t.te[3][s2 & 0xFF] ^ k[3];
        s0 = t0; s1 = t1; s2 = t2; s3 = t3;
    }
    const auto last = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d, std::uint32_t k) {
        return ((std::uint32_t{t.sbox[a >> 24]} << 24) | (std::uint32_t{t.sbox[(b >> 16) & 0xFF]} << 16) |
                (std::uint32_t{t.sbox[(c >> 8) & 0xFF]} << 8) | t.sbox[d & 0xFF]) ^ k;
    };
    Block out{};
    store(out.data(), last(s0, s1, s2, s3, rk[40]));
    store(out.data() + 4, last(s1, s2, s3, s0, rk[41]));
    store(out.data() + 8, last(s2, s3, s0, s1, rk[42]));
    store(out.data() + 12, last(s3, s0, s1, s2, rk[43]));
    return out;
}

Block Aes128::decrypt(const Block &input) const {
    const Tables &t = tables();
    const auto &dk = decrypt_keys_;
    std::uint32_t s0 = load(input.data()) ^ dk[0], s1 = load(input.data() + 4) ^ dk[1];
    std::uint32_t s2 = load(input.data() + 8) ^ dk[2], s3 = load(input.data() + 12) ^ dk[3];
    for (unsigned r = 1; r < 10u; ++r) {
        const std::uint32_t *k = dk.data() + 4u * r;
        const std::uint32_t t0 = t.td[0][s0 >> 24] ^ t.td[1][(s3 >> 16) & 0xFF] ^ t.td[2][(s2 >> 8) & 0xFF] ^ t.td[3][s1 & 0xFF] ^ k[0];
        const std::uint32_t t1 = t.td[0][s1 >> 24] ^ t.td[1][(s0 >> 16) & 0xFF] ^ t.td[2][(s3 >> 8) & 0xFF] ^ t.td[3][s2 & 0xFF] ^ k[1];
        const std::uint32_t t2 = t.td[0][s2 >> 24] ^ t.td[1][(s1 >> 16) & 0xFF] ^ t.td[2][(s0 >> 8) & 0xFF] ^ t.td[3][s3 & 0xFF] ^ k[2];
        const std::uint32_t t3 = t.td[0][s3 >> 24] ^ t.td[1][(s2 >> 16) & 0xFF] ^ t.td[2][(s1 >> 8) & 0xFF] ^ t.td[3][s0 & 0xFF] ^ k[3];
        s0 = t0; s1 = t1; s2 = t2; s3 = t3;
    }
    const auto last = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d, std::uint32_t k) {
        return ((std::uint32_t{t.inverse[a >> 24]} << 24) | (std::uint32_t{t.inverse[(b >> 16) & 0xFF]} << 16) |
                (std::uint32_t{t.inverse[(c >> 8) & 0xFF]} << 8) | t.inverse[d & 0xFF]) ^ k;
    };
    Block out{};
    store(out.data(), last(s0, s3, s2, s1, dk[40]));
    store(out.data() + 4, last(s1, s0, s3, s2, dk[41]));
    store(out.data() + 8, last(s2, s1, s0, s3, dk[42]));
    store(out.data() + 12, last(s3, s2, s1, s0, dk[43]));
    return out;
}

} // namespace portablekit::savedata
