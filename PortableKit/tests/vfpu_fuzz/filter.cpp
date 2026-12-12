// The VFPU fuzz test's instruction filter: reads instruction words (hex, one a
// line) and prints those the decoder takes for a supported VFPU instruction
// that is not a branch, each with its mnemonic: "<word> <mnemonic>".
#include "psprecomp/decoder.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

int main() {
    using psprecomp::OpcodeKind;
    for (std::string line; std::getline(std::cin, line);) {
        if (line.empty()) continue;
        const auto word = static_cast<std::uint32_t>(std::strtoul(line.c_str(), nullptr, 16));
        const auto d = psprecomp::decode_allegrex(word);
        if (d.is_control_flow() || d.kind == OpcodeKind::Unsupported || d.kind == OpcodeKind::Syscall ||
            d.kind == OpcodeKind::Vfpu || d.mnemonic.empty())
            continue;
        std::printf("%08X %s\n", word, d.mnemonic.c_str());
    }
}
