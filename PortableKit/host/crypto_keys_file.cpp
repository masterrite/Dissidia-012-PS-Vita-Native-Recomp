// The console's fixed keys from the player's keys file, for a build without
// crypto_keys_builtin.cpp (a public source tree ships none). The format is the
// desktop app's (docs/DESKTOP_APP.md, "The keys file"): one key a line,
// `name = hex`, `#` starts a comment:
//
//   kirk.aes.5D = <16 bytes>   KIRK command 4/7 key slots, by slot in hex
//   kirk.cmd1   = <16 bytes>   the KIRK command 1 AES key
//   savedata.2  = <16 bytes>   save-data keys 2 to 7
//
// Any other name is kept in CryptoKeys::named (HLE extension keys, tag keys).
// The file is <PREFIX>_KEYS if set, else keys.txt in the port's data folder
// (ux0:data/D012 on the Vita). Without one, crypto_keys() is null and what
// needs a key says so (an encrypted save, an encrypted game file).

#include "crypto_keys.hpp"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>

namespace portablekit {
// getenv("<prefix>_" + name) (host/profile.hpp).
const char *env(const char *name);
namespace {

std::string default_keys_path() {
#if defined(__vita__)
    return "ux0:data/D012/keys.txt";
#else
    return "keys.txt";
#endif
}

std::string lower(std::string text) {
    for (char &c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

std::string trim(const std::string &text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string::npos) return {};
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

// Hex digits of `text` as bytes (spaces ignored); nullopt if anything else.
std::optional<std::vector<std::uint8_t>> hex_bytes(const std::string &text) {
    std::vector<std::uint8_t> out;
    int high = -1;
    for (const char c : text) {
        if (c == ' ' || c == '\t') continue;
        int value;
        if (c >= '0' && c <= '9') value = c - '0';
        else if (c >= 'a' && c <= 'f') value = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') value = c - 'A' + 10;
        else return std::nullopt;
        if (high < 0) {
            high = value;
        } else {
            out.push_back(static_cast<std::uint8_t>(high * 16 + value));
            high = -1;
        }
    }
    if (high >= 0) return std::nullopt;
    return out;
}

std::optional<Key16> key16(const std::vector<std::uint8_t> &bytes) {
    if (bytes.size() != 16u) return std::nullopt;
    Key16 key{};
    for (std::size_t i = 0; i < 16u; ++i) key[i] = bytes[i];
    return key;
}

CryptoKeys *load() {
    const char *configured = env("KEYS");
    const std::string path = configured != nullptr ? configured : default_keys_path();
    std::ifstream in(path);
    if (!in) {
        std::cout << "[keys] no keys file (" << path
                  << "): encrypted saves in the PSP's own format and encrypted game files cannot be read" << std::endl;
        return nullptr;
    }
    auto *keys = new CryptoKeys;
    std::size_t count = 0;
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        if (const auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
        line = trim(line);
        if (line.empty()) continue;
        const auto equals = line.find('=');
        const auto bytes = equals == std::string::npos ? std::nullopt : hex_bytes(trim(line.substr(equals + 1)));
        if (!bytes) {
            std::cout << "[keys] " << path << " line " << number << ": not `name = hex`; ignored" << std::endl;
            continue;
        }
        const std::string name = lower(trim(line.substr(0, equals)));
        keys->named[name] = *bytes;
        ++count;
        const auto bad_length = [&] {
            std::cout << "[keys] " << path << " line " << number << ": " << name << " is not 16 bytes; ignored"
                      << std::endl;
        };
        if (name.rfind("kirk.aes.", 0) == 0) {
            const auto slot = hex_bytes(name.substr(9));
            const auto key = key16(*bytes);
            if (!slot || slot->size() != 1u || !key) bad_length();
            else keys->kirk_aes[(*slot)[0]] = *key;
        } else if (name == "kirk.cmd1") {
            if (const auto key = key16(*bytes)) keys->kirk_cmd1 = *key;
            else bad_length();
        } else if (name.rfind("savedata.", 0) == 0 && name.size() == 10u && std::isdigit(static_cast<unsigned char>(name[9]))) {
            if (const auto key = key16(*bytes)) keys->savedata[name[9] - '0'] = *key;
            else bad_length();
        }
    }
    std::cout << "[keys] " << count << " keys from " << path << std::endl;
    return keys;
}

} // namespace

const CryptoKeys *crypto_keys() {
    static const CryptoKeys *keys = load();
    return keys;
}

bool keys_come_from_keys_file() { return true; }

} // namespace portablekit
