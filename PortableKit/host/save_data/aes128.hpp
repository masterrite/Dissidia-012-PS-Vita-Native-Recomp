#pragma once

// AES-128 on single blocks, the only form the save-data format needs: it
// builds its own modes on top. Table-driven (four 1 KiB tables each way),
// several times faster than the byte-wise tiny-AES-c it replaced, with the
// same output.

#include <array>
#include <cstdint>

namespace portablekit::savedata {

using Block = std::array<std::uint8_t, 16>;

class Aes128 {
public:
    explicit Aes128(const Block &key);

    [[nodiscard]] Block encrypt(const Block &input) const;
    [[nodiscard]] Block decrypt(const Block &input) const;

private:
    std::array<std::uint32_t, 44> encrypt_keys_{};
    std::array<std::uint32_t, 44> decrypt_keys_{};
};

[[nodiscard]] inline Block xor_blocks(const Block &a, const Block &b) {
    Block out{};
    for (std::size_t i = 0; i < out.size(); ++i) out[i] = static_cast<std::uint8_t>(a[i] ^ b[i]);
    return out;
}

} // namespace portablekit::savedata
