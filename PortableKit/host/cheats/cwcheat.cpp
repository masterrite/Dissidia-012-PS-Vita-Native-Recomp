#include "cheats/cwcheat.hpp"

#include <cstdio>

#include <algorithm>
#include <cctype>
#include <optional>

namespace portablekit::cheats {
namespace {

// --- Reading the file --------------------------------------------------------

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}

// A disc id as it compares: no dashes, upper case.
std::string id_key(std::string_view id) {
    std::string key;
    for (const char c : id)
        if (c != '-' && !std::isspace(static_cast<unsigned char>(c)))
            key.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    return key;
}

// A hex word, "0x" optional; the rest of `s` after it.
std::optional<std::uint32_t> hex_word(std::string_view &s) {
    s = trim(s);
    if (s.size() >= 2u && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    std::uint32_t value = 0u;
    std::size_t digits = 0u;
    while (digits < s.size() && std::isxdigit(static_cast<unsigned char>(s[digits]))) {
        const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[digits])));
        value = value << 4u | static_cast<std::uint32_t>(c <= '9' ? c - '0' : c - 'a' + 10);
        ++digits;
    }
    if (digits == 0u || digits > 8u) return std::nullopt;
    s.remove_prefix(digits);
    return value;
}

// "_L a b", with an optional comment after it.
std::optional<CodeLine> code_line(std::string_view rest) {
    const auto a = hex_word(rest);
    if (!a) return std::nullopt;
    const auto b = hex_word(rest);
    if (!b) return std::nullopt;
    rest = trim(rest);
    if (!rest.empty() && rest[0] != '#' && rest.substr(0, 2) != "//") return std::nullopt;
    return CodeLine{*a, *b};
}

// --- Running a cheat ---------------------------------------------------------

constexpr std::uint32_t kUserBase = 0x08800000u;

// A code's address field: an offset from the game's memory.
std::uint32_t address_of(std::uint32_t field) { return (kUserBase + (field & 0x0FFFFFFFu)) & 0x3FFFFFFFu; }

class Pass {
public:
    Pass(Memory &memory, RunResult &result) : memory_(memory), result_(result) {}

    [[nodiscard]] bool valid(std::uint32_t address, std::uint32_t size) const {
        return memory_.valid(address & 0x3FFFFFFFu, size);
    }

    // Little-endian, byte by byte, so an unaligned address works as on PPSSPP.
    [[nodiscard]] std::uint32_t read(std::uint32_t address, std::uint32_t size) const {
        std::uint32_t value = 0u;
        for (std::uint32_t i = 0; i < size; ++i)
            value |= static_cast<std::uint32_t>(memory_.read8((address + i) & 0x3FFFFFFFu)) << (8u * i);
        return value;
    }

    // Reads `size` bytes when they are valid.
    [[nodiscard]] std::optional<std::uint32_t> try_read(std::uint32_t address, std::uint32_t size) const {
        if (!valid(address, size)) return std::nullopt;
        return read(address, size);
    }

    void note(const char *format, std::uint32_t x, std::uint32_t y = 0u, const char *z = "") {
        if (result_.trail.size() > 400u) return;
        char text[48];
        std::snprintf(text, sizeof text, format, static_cast<unsigned>(x), static_cast<unsigned>(y), z);
        result_.trail += text;
    }

    void write(std::uint32_t address, std::uint32_t value, std::uint32_t size) {
        if (!valid(address, size)) {
            note(" w%08X:bad", address);
            return;
        }
        note(" w%08X", address);
        if (memory_.code(address & 0x3FFFFFFFu, size)) {
            result_.wrote_code = true;
            return;
        }
        for (std::uint32_t i = 0; i < size; ++i)
            memory_.write8((address + i) & 0x3FFFFFFFu, static_cast<std::uint8_t>(value >> (8u * i)));
    }

    void copy(std::uint32_t from, std::uint32_t to, std::uint32_t length) {
        if (length == 0u || !valid(from, length) || !valid(to, length)) return;
        if (memory_.code(to & 0x3FFFFFFFu, length)) {
            result_.wrote_code = true;
            return;
        }
        std::vector<std::uint8_t> bytes(length);
        for (std::uint32_t i = 0; i < length; ++i) bytes[i] = memory_.read8((from + i) & 0x3FFFFFFFu);
        for (std::uint32_t i = 0; i < length; ++i) memory_.write8((to + i) & 0x3FFFFFFFu, bytes[i]);
    }

private:
    Memory &memory_;
    RunResult &result_;
};

// The comparisons: 0 equal, 1 not equal, 2 less, 3 greater, on signed values
// as PPSSPP compares them (which matters only for 32-bit ones).
std::optional<bool> compare(std::uint32_t condition, std::int64_t memory, std::int64_t value) {
    switch (condition) {
    case 0: return memory == value;
    case 1: return memory != value;
    case 2: return memory < value;
    case 3: return memory > value;
    default: return std::nullopt;
    }
}

std::int64_t signed_value(std::uint32_t value, std::uint32_t size) {
    return size == 4u ? static_cast<std::int64_t>(static_cast<std::int32_t>(value)) : static_cast<std::int64_t>(value);
}

std::int32_t sign_extend12(std::uint32_t value) {
    return static_cast<std::int32_t>(value << 20u) >> 20;
}

} // namespace

CheatFile parse(std::string_view text, std::string_view disc_id) {
    CheatFile file;
    if (text.size() >= 3u && static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu && static_cast<unsigned char>(text[2]) == 0xBFu) {
        file.byte_order_mark = true;
        text.remove_prefix(3);
    }
    file.crlf = text.find("\r\n") != std::string_view::npos;
    for (std::size_t start = 0u; start <= text.size();) {
        std::size_t end = text.find('\n', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(start, end - start);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        file.text.emplace_back(line);
        start = end + 1u;
    }
    if (!file.text.empty() && file.text.back().empty()) file.text.pop_back();

    // Each cheat with the game its section names.
    struct Found {
        Cheat cheat;
        std::string section;
    };
    std::vector<Found> found;
    std::size_t sections = 0u;
    std::string section;
    bool in_cheat = false;
    for (std::size_t i = 0; i < file.text.size(); ++i) {
        const std::string_view line = trim(file.text[i]);
        if (line.empty() || line[0] == '#' || line.substr(0, 2) == "//") continue;
        if (line[0] != '_' || line.size() < 2u) {
            ++file.problems;
            continue;
        }
        const char kind = static_cast<char>(std::toupper(static_cast<unsigned char>(line[1])));
        const std::string_view rest = line.substr(2);
        switch (kind) {
        case 'S':
            ++sections;
            section = id_key(trim(rest));
            in_cheat = false;
            break;
        case 'G': break;
        case 'C': {
            if (rest.empty() || !std::isdigit(static_cast<unsigned char>(rest[0]))) {
                ++file.problems;
                in_cheat = false;
                break;
            }
            Found f;
            f.cheat.enabled = rest[0] != '0';
            f.cheat.name = std::string(trim(rest.substr(1)));
            f.cheat.header_line = i;
            f.section = section;
            found.push_back(std::move(f));
            in_cheat = true;
            break;
        }
        case 'L':
            if (!in_cheat) {
                ++file.problems;
                break;
            }
            if (const auto code = code_line(rest)) found.back().cheat.lines.push_back(*code);
            else ++file.problems;
            break;
        case 'M':
            if (in_cheat) found.back().cheat.action_replay = true;
            else ++file.problems;
            break;
        default: ++file.problems; break;
        }
    }
    const std::string game = id_key(disc_id);
    for (Found &f : found)
        if (sections <= 1u || f.section == game) file.cheats.push_back(std::move(f.cheat));
    return file;
}

void set_enabled(CheatFile &file, std::size_t index, bool enabled) {
    if (index >= file.cheats.size()) return;
    Cheat &cheat = file.cheats[index];
    cheat.enabled = enabled;
    std::string &line = file.text[cheat.header_line];
    const std::size_t at = line.find_first_not_of(" \t");
    if (at != std::string::npos && at + 2u < line.size()) line[at + 2u] = enabled ? '1' : '0';
}

std::string text_of(const CheatFile &file) {
    std::string out = file.byte_order_mark ? "\xEF\xBB\xBF" : "";
    for (const std::string &line : file.text) {
        out += line;
        out += file.crlf ? "\r\n" : "\n";
    }
    return out;
}

std::string missing_from(std::string_view card, std::string_view before, std::string_view packed) {
    const CheatFile there[2] = {parse(card, ""), parse(before, "")}, from = parse(packed, "");
    const auto known = [&](const Cheat &cheat) {
        for (const CheatFile &file : there)
            for (const Cheat &other : file.cheats)
                if (other.name == cheat.name ||
                    std::equal(other.lines.begin(), other.lines.end(), cheat.lines.begin(), cheat.lines.end(),
                               [](const CodeLine &x, const CodeLine &y) { return x.a == y.a && x.b == y.b; }))
                    return true;
        return false;
    };
    const char *const end = there[0].crlf ? "\r\n" : "\n";
    std::string out;
    for (const Cheat &cheat : from.cheats) {
        if (cheat.lines.empty() || cheat.action_replay || known(cheat)) continue;
        if (out.empty() && !card.empty() && card.back() != '\n') out += end;
        out += "_C0 " + cheat.name + end;
        for (const CodeLine &line : cheat.lines) {
            char text[32];
            std::snprintf(text, sizeof text, "_L 0x%08X 0x%08X", static_cast<unsigned>(line.a), static_cast<unsigned>(line.b));
            out += std::string(text) + end;
        }
    }
    return out;
}

RunResult run(const Cheat &cheat, Memory &memory, std::uint32_t buttons) {
    RunResult result;
    if (!cheat.enabled || cheat.action_replay) return result;
    Pass pass(memory, result);
    const std::vector<CodeLine> &lines = cheat.lines;
    const std::size_t n = lines.size();
    const auto end_invalid = [&result] { result.invalid = true; };
    std::size_t i = 0u;
    while (i < n) {
        const std::uint32_t a = lines[i].a, b = lines[i].b;
        const CodeLine *next = i + 1u < n ? &lines[i + 1u] : nullptr;
        switch (a >> 28) {
        case 0x0: {
            // Written as wide as the value is.
            const std::uint32_t size = (b & 0xFFFF0000u) != 0u ? 4u : (b & 0xFF00u) != 0u ? 2u : 1u;
            pass.write(address_of(a), b, size);
            i += 1u;
            break;
        }
        case 0x1:
            pass.write(address_of(a), b & 0xFFFFu, 2u);
            i += 1u;
            break;
        case 0x2:
            pass.write(address_of(a), b, 4u);
            i += 1u;
            break;
        case 0x3: {
            // Add or subtract at the address in the second word.
            const std::uint32_t form = (a >> 20) & 0xFu;
            const std::uint32_t target = address_of(b);
            std::uint32_t size = 0u, amount = 0u;
            bool add = true;
            switch (form) {
            case 1: case 2: size = 1u; amount = a & 0xFFu; add = form == 1u; break;
            case 3: case 4: size = 2u; amount = a & 0xFFFFu; add = form == 3u; break;
            case 5: case 6:
                if (next == nullptr) return end_invalid(), result;
                size = 4u;
                amount = next->a;
                add = form == 5u;
                break;
            default: return end_invalid(), result;
            }
            if (const auto value = pass.try_read(target, size))
                pass.write(target, add ? *value + amount : *value - amount, size);
            i += size == 4u ? 2u : 1u;
            break;
        }
        case 0x4:
        case 0x8: {
            // A run of writes: count and step on this line, the first value and
            // how much it grows on the next.
            if (next == nullptr) return end_invalid(), result;
            const std::uint32_t start = address_of(a);
            const std::uint32_t count = b >> 16;
            std::uint32_t size = 4u, value = next->a;
            if (a >> 28 == 0x8u) {
                size = (next->a >> 16) == 0u ? 1u : 2u;
                value = size == 1u ? next->a & 0xFFu : next->a & 0xFFFFu;
            }
            const std::uint64_t step = static_cast<std::uint64_t>(b & 0xFFFFu) * size;
            const std::uint64_t span = count * step + size;  // as PPSSPP measures it
            if (count != 0u && span < 24u * 1024u * 1024u && pass.valid(start, static_cast<std::uint32_t>(span)))
                for (std::uint32_t k = 0; k < count; ++k)
                    pass.write(start + static_cast<std::uint32_t>(k * step), value + k * next->b, size);
            i += 2u;
            break;
        }
        case 0x5:
            if (next == nullptr) return end_invalid(), result;
            pass.copy(address_of(a), address_of(next->a), b);
            i += 2u;
            break;
        case 0x6: {
            // Through a pointer: the second line says how far from it, how to
            // write, and how many more lines of steps follow.
            if (next == nullptr) return end_invalid(), result;
            const std::uint32_t location = address_of(a);
            std::uint32_t value = b;
            const std::uint32_t c = next->a;
            const std::int32_t offset = static_cast<std::int32_t>(next->b);
            const std::uint32_t type = (c >> 16) & 0xFu;
            const std::uint32_t base_offset = static_cast<std::uint32_t>(sign_extend12(c >> 20) * 4);
            const std::uint32_t listed = c & 0xFFFFu;
            const auto first = pass.try_read(location + base_offset, 4u);
            if (first) pass.note(" p%08X=%08X", location + base_offset, *first);
            else pass.note(" p%08X=bad", location + base_offset);
            if (!first) {
                // The extra lines then run as codes of their own.
                i += 2u;
                break;
            }
            std::uint32_t base = *first;
            bool write = true;
            const std::size_t extras = listed > 0u ? listed - 1u : 0u;
            for (std::size_t k = 0; k < extras && i + 2u + k < n; ++k) {
                const CodeLine &e = lines[i + 2u + k];
                switch (e.a >> 28) {
                case 0x1: {
                    const auto from = pass.try_read(location, 4u);
                    const auto to = pass.try_read(location + base_offset, 4u);
                    if (from && to)
                        pass.copy(*from + static_cast<std::uint32_t>(offset), *to + (e.a & 0x0FFFFFFFu), value);
                    write = false;
                    break;
                }
                case 0x2:
                case 0x3: {
                    const auto step = [&pass, &base](std::uint32_t field, bool subtract) {
                        const std::uint32_t delta = field & 0x0FFFFFFFu;
                        const std::uint32_t at = subtract ? base - delta : base + delta;
                        const auto pointer = pass.try_read(at, 4u);
                        if (pointer) pass.note(" p%08X=%08X", at, *pointer);
                        else pass.note(" p%08X=bad", at);
                        if (pointer) base = *pointer;
                        return pointer.has_value();
                    };
                    if (step(e.a, e.a >> 28 == 0x3u) && (e.b >> 28 == 0x2u || e.b >> 28 == 0x3u))
                        (void)step(e.b, e.b >> 28 == 0x3u);
                    break;
                }
                case 0x9:
                    base += e.a & 0x0FFFFFFFu;
                    value += e.b;
                    break;
                default: break;
                }
            }
            if (write && type <= 5u) {
                const std::uint32_t size = type % 3u == 0u ? 1u : type % 3u == 1u ? 2u : 4u;
                const std::uint32_t at = type < 3u ? base + static_cast<std::uint32_t>(offset)
                                                   : base - static_cast<std::uint32_t>(offset);
                pass.write(at, value, size);
            }
            i += std::max<std::size_t>(2u, static_cast<std::size_t>(listed) + 1u);
            break;
        }
        case 0x7: {
            const std::uint32_t target = address_of(a);
            const std::uint32_t op = b >> 16;
            if (op > 5u) return end_invalid(), result;
            const std::uint32_t size = op % 2u == 0u ? 1u : 2u;
            const std::uint32_t operand = size == 1u ? b & 0xFFu : b & 0xFFFFu;
            if (const auto value = pass.try_read(target, size)) {
                const std::uint32_t v = op < 2u ? *value | operand : op < 4u ? *value & operand : *value ^ operand;
                pass.write(target, v, size);
            }
            i += 1u;
            break;
        }
        case 0xA:  // PPSSPP's own (rumble, shader settings): nothing to do here
        case 0xB:  // a delay, which PPSSPP does not do either
            i += 1u;
            break;
        case 0xC:
            // The rest of the cheat runs only while memory holds the value.
            if (const auto value = pass.try_read(address_of(a), 4u); value && *value != b) return result;
            i += 1u;
            break;
        case 0xD: {
            const std::uint32_t form = b >> 28;
            if (form == 0u || form == 2u) {
                // The next line runs only if the test holds.
                const std::uint32_t size = form == 0u ? 2u : 1u;
                const std::uint32_t value = form == 0u ? b & 0xFFFFu : b & 0xFFu;
                const auto memory_value = pass.try_read(address_of(a), size);
                const auto holds = compare((b >> 20) & 0xFu, memory_value.value_or(0u), value);
                pass.note(" t%08X=%X:%s", address_of(a), memory_value.value_or(0u),
                          !memory_value ? "bad" : holds && *holds ? "yes" : "no");
                if (!holds) return end_invalid(), result;
                i += 1u;
                if (!memory_value || !*holds) i += 1u;
            } else if (form == 1u || form == 3u) {
                // Buttons: the next lines run only while they are held (1) or
                // not all held (3).
                const std::uint32_t mask = b & 0x0FFFFFFFu;
                const bool held = (buttons & mask) == mask;
                i += 1u;
                if (form == 1u ? !held : held) i += (a & 0xFFu) + 1u;
            } else if (form >= 4u && form <= 7u) {
                // Two addresses compared; the next line has the size and how
                // many lines a failed test skips.
                if (next == nullptr) return end_invalid(), result;
                const std::uint32_t size_code = next->b & 0xFu;
                const std::uint32_t size = size_code < 3u ? 1u << size_code : 0u;
                const std::uint32_t first = address_of(a), second = address_of(b);
                std::optional<bool> holds;
                if (size == 0u) {
                    holds = compare(form - 4u, 0, 0);
                } else if (const auto x = pass.try_read(first, size), y = pass.try_read(second, size); x && y) {
                    holds = compare(form - 4u, signed_value(*x, size), signed_value(*y, size));
                } else {
                    holds = false;
                }
                i += 2u;
                if (!*holds) i += next->a;
            } else {
                return end_invalid(), result;
            }
            break;
        }
        case 0xE: {
            // The next lines run only if the test holds: 8-bit for E1, else 16-bit.
            const bool byte = a >> 24 == 0xE1u;
            const std::uint32_t size = byte ? 1u : 2u;
            const std::uint32_t value = byte ? a & 0xFFu : a & 0xFFFFu;
            const std::uint32_t skip = byte ? (a >> 16) & 0xFFu : (a >> 16) & 0xFFFu;
            const auto memory_value = pass.try_read(address_of(b), size);
            const auto holds = compare(b >> 28, memory_value.value_or(0u), value);
            pass.note(" t%08X=%X:%s", address_of(b), memory_value.value_or(0u),
                      !memory_value ? "bad" : holds && *holds ? "yes" : "no");
            if (!holds) return end_invalid(), result;
            i += 1u;
            if (!memory_value || !*holds) i += skip;
            break;
        }
        default: return end_invalid(), result;
        }
    }
    return result;
}

} // namespace portablekit::cheats
