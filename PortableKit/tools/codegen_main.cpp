#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"
#include "psprecomp/codegen_policy.hpp"
#include "psprecomp/elf32.hpp"
#include "psprecomp/program_analysis.hpp"
#include "psprecomp/sha256.hpp"

#include <bitset>
#include <algorithm>
#include <optional>
#include <unordered_map>
#include <array>
#include <bit>
#include <chrono>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <cmath>
#include <limits>
#include <fstream>
#include <iostream>
#include <iomanip>
#include <map>
#include <regex>
#include <string_view>
#include <set>
#include <sstream>
#include <vector>

namespace {
struct Function {
    std::string name;
    std::uint32_t address{};
    std::uint32_t size{};
};

std::uint32_t parse_hex(std::string text) {
    if (text.starts_with("0x") || text.starts_with("0X")) text.erase(0, 2);
    std::uint32_t value{};
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, 16);
    if (result.ec != std::errc{}) throw psprecomp::Error("Invalid hex value: " + text);
    return value;
}

std::vector<Function> load_functions(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in) throw psprecomp::Error("Cannot open function CSV: " + path.string());
    std::vector<Function> out;
    std::string line;
    std::size_t line_number = 0;
    while (std::getline(in, line)) {
        ++line_number;
        if (line.empty() || line[0] == '#' || line.starts_with("name,")) continue;
        std::stringstream stream(line);
        std::string name, address, size;
        if (!std::getline(stream, name, ',') || !std::getline(stream, address, ',') || !std::getline(stream, size)) {
            throw psprecomp::Error("Invalid function CSV line " + std::to_string(line_number));
        }
        out.push_back({name, parse_hex(address), parse_hex(size)});
    }
    return out;
}

std::string safe_name(const std::string &name, std::uint32_t address) {
    std::string out;
    for (char c : name) out += (std::isalnum(static_cast<unsigned char>(c)) || c == '_') ? c : '_';
    if (out.empty() || std::isdigit(static_cast<unsigned char>(out.front()))) {
        out = "fn_" + psprecomp::hex32(address).substr(2) + "_" + out;
    }
    return out;
}

std::string cpp_escape(const std::string &text) {
    std::string out;
    for (char c : text) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else out += c;
    }
    return out;
}

std::string reg(std::uint32_t index) {
    // Allegrex/MIPS $zero is immutable. Emitting a literal lets the host
    // compiler fold branches/arithmetic instead of materializing a load from
    // AllegrexContext for every source-register use of r0.
    if (index == 0u) return "0u";
    return "ctx.gpr[" + std::to_string(index) + "]";
}

// PSPRECOMP_INLINE_UNALIGNED: LWL, LWR, SWL and SWR on the generated code's
// own memory view, inline (AotFastView), instead of calls into the host that
// store and reload every register around them. Off by default for now, so it
// is measured on its own.
bool g_inline_unaligned = false;
// PSPRECOMP_FAST_CALLS: test 78's direct entry and early return. Off: slower.
bool g_fast_calls = false;

std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc) {
    const auto imm = static_cast<std::int32_t>(d.immediate);
    const auto uimm = static_cast<std::uint16_t>(d.immediate);
    std::ostringstream out;
    switch (d.kind) {
    case psprecomp::OpcodeKind::Nop: out << "    // nop\n"; break;
    case psprecomp::OpcodeKind::Sync:
    case psprecomp::OpcodeKind::Cache:
        out << psprecomp::codegen::memory_ordering_statement(d.kind);
        break;
    case psprecomp::OpcodeKind::Addiu: out << "    ctx.set_gpr(" << d.rt << ", " << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "));\n"; break;
    case psprecomp::OpcodeKind::Slti: out << "    ctx.set_gpr(" << d.rt << ", static_cast<std::int32_t>(" << reg(d.rs) << ") < " << imm << " ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Sltiu: out << "    ctx.set_gpr(" << d.rt << ", " << reg(d.rs) << " < static_cast<std::uint32_t>(" << imm << ") ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Andi: out << "    ctx.set_gpr(" << d.rt << ", " << reg(d.rs) << " & " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Ori: out << "    ctx.set_gpr(" << d.rt << ", " << reg(d.rs) << " | " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Xori: out << "    ctx.set_gpr(" << d.rt << ", " << reg(d.rs) << " ^ " << uimm << "u);\n"; break;
    case psprecomp::OpcodeKind::Lui: out << "    ctx.set_gpr(" << d.rt << ", " << uimm << "u << 16u);\n"; break;
    case psprecomp::OpcodeKind::Add:
        out << "    { const bool signed_ok = ctx.execute_signed_add(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u);\n"
            << "      if (!signed_ok) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; } }\n";
        break;
    case psprecomp::OpcodeKind::Addu: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " + " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Sub:
        out << "    { const bool signed_ok = ctx.execute_signed_sub(" << d.rd << "u, " << d.rs << "u, " << d.rt
            << "u);\n"
            << "      if (!signed_ok) { rt.arithmetic_overflow(" << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u); return; } }\n";
        break;
    case psprecomp::OpcodeKind::Subu: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " - " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::And: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " & " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Or: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " | " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Xor: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " ^ " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Nor: out << "    ctx.set_gpr(" << d.rd << ", ~(" << reg(d.rs) << " | " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Slt: out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::int32_t>(" << reg(d.rs) << ") < static_cast<std::int32_t>(" << reg(d.rt) << ") ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Sltu: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << " < " << reg(d.rt) << " ? 1u : 0u);\n"; break;
    case psprecomp::OpcodeKind::Max: out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::int32_t>(" << reg(d.rs) << ") > static_cast<std::int32_t>(" << reg(d.rt) << ") ? " << reg(d.rs) << " : " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Min: out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::int32_t>(" << reg(d.rs) << ") < static_cast<std::int32_t>(" << reg(d.rt) << ") ? " << reg(d.rs) << " : " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Movz:
        out << "    if (" << reg(d.rt) << " == 0u) ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << ");\n";
        break;
    case psprecomp::OpcodeKind::Movn:
        out << "    if (" << reg(d.rt) << " != 0u) ctx.set_gpr(" << d.rd << ", " << reg(d.rs) << ");\n";
        break;
    case psprecomp::OpcodeKind::Sll: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rt) << " << " << d.sa << "u);\n"; break;
    case psprecomp::OpcodeKind::Srl: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rt) << " >> " << d.sa << "u);\n"; break;
    case psprecomp::OpcodeKind::Sra: out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(" << reg(d.rt) << ") >> " << d.sa << "u));\n"; break;
    case psprecomp::OpcodeKind::Rotr: out << "    ctx.set_gpr(" << d.rd << ", std::rotr(" << reg(d.rt) << ", " << d.sa << "));\n"; break;
    case psprecomp::OpcodeKind::Sllv: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rt) << " << (" << reg(d.rs) << " & 31u));\n"; break;
    case psprecomp::OpcodeKind::Srlv: out << "    ctx.set_gpr(" << d.rd << ", " << reg(d.rt) << " >> (" << reg(d.rs) << " & 31u));\n"; break;
    case psprecomp::OpcodeKind::Srav: out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(" << reg(d.rt) << ") >> (" << reg(d.rs) << " & 31u)));\n"; break;
    case psprecomp::OpcodeKind::Rotrv: out << "    ctx.set_gpr(" << d.rd << ", std::rotr(" << reg(d.rt) << ", static_cast<int>(" << reg(d.rs) << " & 31u)));\n"; break;
    case psprecomp::OpcodeKind::Clz:
        out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(std::countl_zero(" << reg(d.rs) << ")));\n";
        break;
    case psprecomp::OpcodeKind::Clo:
        out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(std::countl_one(" << reg(d.rs) << ")));\n";
        break;
    case psprecomp::OpcodeKind::Ext: {
        const std::uint32_t size = d.rd + 1u;
        const std::uint32_t mask = size == 32u ? 0xFFFFFFFFu : ((1u << size) - 1u);
        out << "    ctx.set_gpr(" << d.rt << ", (" << reg(d.rs) << " >> " << d.sa << "u) & " << psprecomp::hex32(mask) << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Ins: {
        const std::uint32_t size = d.rd >= d.sa ? d.rd - d.sa + 1u : 0u;
        const std::uint32_t source_mask = size == 32u ? 0xFFFFFFFFu : (size == 0u ? 0u : ((1u << size) - 1u));
        const std::uint32_t destination_mask = source_mask << d.sa;
        out << "    ctx.set_gpr(" << d.rt << ", (" << reg(d.rt) << " & ~" << psprecomp::hex32(destination_mask)
            << "u) | ((" << reg(d.rs) << " & " << psprecomp::hex32(source_mask) << "u) << " << d.sa << "u));\n";
        break;
    }
    case psprecomp::OpcodeKind::Seb:
        out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(" << reg(d.rt) << "))));\n";
        break;
    case psprecomp::OpcodeKind::Seh:
        out << "    ctx.set_gpr(" << d.rd << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(" << reg(d.rt) << "))));\n";
        break;
    case psprecomp::OpcodeKind::Bitrev:
        out << "    ctx.set_gpr(" << d.rd << ", [](std::uint32_t value) { "
               "value = ((value >> 1u) & 0x55555555u) | ((value & 0x55555555u) << 1u); "
               "value = ((value >> 2u) & 0x33333333u) | ((value & 0x33333333u) << 2u); "
               "value = ((value >> 4u) & 0x0F0F0F0Fu) | ((value & 0x0F0F0F0Fu) << 4u); "
               "value = ((value >> 8u) & 0x00FF00FFu) | ((value & 0x00FF00FFu) << 8u); "
               "return (value >> 16u) | (value << 16u); }(" << reg(d.rt) << "));\n";
        break;
    case psprecomp::OpcodeKind::Wsbh:
        out << "    ctx.set_gpr(" << d.rd << ", ((" << reg(d.rt) << " & 0x00FF00FFu) << 8u) | ((" << reg(d.rt) << " & 0xFF00FF00u) >> 8u));\n";
        break;
    case psprecomp::OpcodeKind::Wsbw:
        out << "    ctx.set_gpr(" << d.rd << ", ((" << reg(d.rt) << " & 0x000000FFu) << 24u) | ((" << reg(d.rt) << " & 0x0000FF00u) << 8u) | ((" << reg(d.rt) << " & 0x00FF0000u) >> 8u) | ((" << reg(d.rt) << " & 0xFF000000u) >> 24u));\n";
        break;
    case psprecomp::OpcodeKind::Lw: out << "    ctx.set_gpr(" << d.rt << ", rt.memory().aot_load32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Lwl: out << "    ctx.set_gpr(" << d.rt << ", " << (g_inline_unaligned ? "aot_mem" : "rt.memory()") << ".aot_load_word_left(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lwr: out << "    ctx.set_gpr(" << d.rt << ", " << (g_inline_unaligned ? "aot_mem" : "rt.memory()") << ".aot_load_word_right(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Sw: out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Swl: out << "    " << (g_inline_unaligned ? "aot_mem" : "rt.memory()") << ".aot_store_word_left(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Swr: out << "    " << (g_inline_unaligned ? "aot_mem" : "rt.memory()") << ".aot_store_word_right(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), " << reg(d.rt) << ");\n"; break;
    case psprecomp::OpcodeKind::Lh: out << "    ctx.set_gpr(" << d.rt << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(rt.memory().aot_load16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "))))));\n"; break;
    case psprecomp::OpcodeKind::Lhu: out << "    ctx.set_gpr(" << d.rt << ", rt.memory().aot_load16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Sh: out << "    rt.memory().aot_store16(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), static_cast<std::uint16_t>(" << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lb: out << "    ctx.set_gpr(" << d.rt << ", static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(rt.memory().aot_load8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "))))));\n"; break;
    case psprecomp::OpcodeKind::Lbu: out << "    ctx.set_gpr(" << d.rt << ", rt.memory().aot_load8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Sb: out << "    rt.memory().aot_store8(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), static_cast<std::uint8_t>(" << reg(d.rt) << "));\n"; break;
    case psprecomp::OpcodeKind::Lwc1: out << "    ctx.fpr[" << d.rt << "] = std::bit_cast<float>(rt.memory().aot_load32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << ")));\n"; break;
    case psprecomp::OpcodeKind::Swc1: out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << imm << "), std::bit_cast<std::uint32_t>(ctx.fpr[" << d.rt << "]));\n"; break;
    case psprecomp::OpcodeKind::Mfhi: out << "    ctx.set_gpr(" << d.rd << ", ctx.hi);\n"; break;
    case psprecomp::OpcodeKind::Mflo: out << "    ctx.set_gpr(" << d.rd << ", ctx.lo);\n"; break;
    case psprecomp::OpcodeKind::Mthi: out << "    ctx.hi = " << reg(d.rs) << ";\n"; break;
    case psprecomp::OpcodeKind::Mtlo: out << "    ctx.lo = " << reg(d.rs) << ";\n"; break;
    case psprecomp::OpcodeKind::Mult:
        out << "    { const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rs) << ")) * "
            << "static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rt) << ")); "
            << "ctx.lo = static_cast<std::uint32_t>(product); ctx.hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(product) >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Multu:
        out << "    { const std::uint64_t product = static_cast<std::uint64_t>(" << reg(d.rs) << ") * static_cast<std::uint64_t>(" << reg(d.rt) << "); "
            << "ctx.lo = static_cast<std::uint32_t>(product); ctx.hi = static_cast<std::uint32_t>(product >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Madd:
    case psprecomp::OpcodeKind::Msub:
        out << "    { const std::int64_t product = static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rs) << ")) * "
            << "static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rt) << ")); "
            << "const std::uint64_t accumulator = (static_cast<std::uint64_t>(ctx.hi) << 32u) | ctx.lo; "
            << "const std::uint64_t result = accumulator " << (d.kind == psprecomp::OpcodeKind::Madd ? '+' : '-')
            << " static_cast<std::uint64_t>(product); "
            << "ctx.lo = static_cast<std::uint32_t>(result); ctx.hi = static_cast<std::uint32_t>(result >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Maddu:
    case psprecomp::OpcodeKind::Msubu:
        out << "    { const std::uint64_t product = static_cast<std::uint64_t>(" << reg(d.rs) << ") * static_cast<std::uint64_t>(" << reg(d.rt) << "); "
            << "const std::uint64_t accumulator = (static_cast<std::uint64_t>(ctx.hi) << 32u) | ctx.lo; "
            << "const std::uint64_t result = accumulator " << (d.kind == psprecomp::OpcodeKind::Maddu ? '+' : '-')
            << " product; "
            << "ctx.lo = static_cast<std::uint32_t>(result); ctx.hi = static_cast<std::uint32_t>(result >> 32u); }\n";
        break;
    case psprecomp::OpcodeKind::Div:
        // $zero is emitted as a literal 0u.  If it is also the divisor, do not
        // emit a syntactically present / or % expression at all: MSVC diagnoses
        // division by a compile-time zero even when it sits behind an ordinary
        // `if (divisor == 0)` guard.  This is also cheaper and exactly matches
        // Allegrex/MIPS divide-by-zero HI/LO semantics.
        if (d.rt == 0u) {
            out << "    { const std::int32_t dividend = static_cast<std::int32_t>(" << reg(d.rs) << "); "
                << "ctx.lo = dividend >= 0 ? 0xFFFFFFFFu : 1u; "
                << "ctx.hi = static_cast<std::uint32_t>(dividend); }\n";
        } else {
            out << "    { const std::int32_t dividend = static_cast<std::int32_t>(" << reg(d.rs) << "); "
                << "const std::int32_t divisor = static_cast<std::int32_t>(" << reg(d.rt) << "); "
                << "if (divisor == 0) { ctx.lo = dividend >= 0 ? 0xFFFFFFFFu : 1u; ctx.hi = static_cast<std::uint32_t>(dividend); } "
                << "else if (dividend == static_cast<std::int32_t>(0x80000000u) && divisor == -1) { ctx.lo = 0x80000000u; ctx.hi = 0u; } "
                << "else { ctx.lo = static_cast<std::uint32_t>(dividend / divisor); ctx.hi = static_cast<std::uint32_t>(dividend % divisor); } }\n";
        }
        break;
    case psprecomp::OpcodeKind::Divu:
        if (d.rt == 0u) {
            out << "    { const std::uint32_t dividend = " << reg(d.rs) << "; "
                << "ctx.lo = 0xFFFFFFFFu; ctx.hi = dividend; }\n";
        } else {
            out << "    { const std::uint32_t dividend = " << reg(d.rs) << "; const std::uint32_t divisor = " << reg(d.rt) << "; "
                << "if (divisor == 0u) { ctx.lo = 0xFFFFFFFFu; ctx.hi = dividend; } "
                << "else { ctx.lo = dividend / divisor; ctx.hi = dividend % divisor; } }\n";
        }
        break;
    case psprecomp::OpcodeKind::Mfc1:
        out << "    ctx.set_gpr(" << d.rt << ", std::bit_cast<std::uint32_t>(ctx.fpr[" << d.rd << "]));\n";
        break;
    case psprecomp::OpcodeKind::Mtc1:
        out << "    ctx.fpr[" << d.rd << "] = std::bit_cast<float>(" << reg(d.rt) << ");\n";
        break;
    case psprecomp::OpcodeKind::Cfc1:
        if (d.rd == 31u) out << "    ctx.set_gpr(" << d.rt << ", ctx.fcr31);\n";
        else out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word) << "u, \"unsupported CFC1 control register\"); return;\n";
        break;
    case psprecomp::OpcodeKind::Ctc1:
        if (d.rd == 31u) out << "    ctx.fcr31 = " << reg(d.rt) << " & 0x0181FFFFu;\n";
        else out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word) << "u, \"unsupported CTC1 control register\"); return;\n";
        break;
    case psprecomp::OpcodeKind::AddS:
        out << "    ctx.fpr[" << d.sa << "] = ctx.fpr[" << d.rd << "] + ctx.fpr[" << d.rt << "];\n";
        break;
    case psprecomp::OpcodeKind::SubS:
        out << "    ctx.fpr[" << d.sa << "] = ctx.fpr[" << d.rd << "] - ctx.fpr[" << d.rt << "];\n";
        break;
    case psprecomp::OpcodeKind::MulS:
        out << "    ctx.fpr[" << d.sa << "] = psprecomp_mul_s(ctx.fpr[" << d.rd << "], ctx.fpr[" << d.rt << "]);\n";
        break;
    case psprecomp::OpcodeKind::DivS:
        out << "    ctx.fpr[" << d.sa << "] = ctx.fpr[" << d.rd << "] / ctx.fpr[" << d.rt << "];\n";
        break;
    case psprecomp::OpcodeKind::SqrtS:
        out << "    ctx.fpr[" << d.sa << "] = std::sqrt(ctx.fpr[" << d.rd << "]);\n";
        break;
    case psprecomp::OpcodeKind::AbsS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << ") & 0x7FFFFFFFu);\n";
        break;
    case psprecomp::OpcodeKind::MovS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << "));\n";
        break;
    case psprecomp::OpcodeKind::NegS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpr_bits(" << d.rd << ") ^ 0x80000000u);\n";
        break;
    case psprecomp::OpcodeKind::RoundWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 0u));\n";
        break;
    case psprecomp::OpcodeKind::TruncWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 1u));\n";
        break;
    case psprecomp::OpcodeKind::CeilWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 2u));\n";
        break;
    case psprecomp::OpcodeKind::FloorWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 3u));\n";
        break;
    case psprecomp::OpcodeKind::CvtWS:
        out << "    ctx.set_fpr_bits(" << d.sa << ", ctx.fpu_float_to_word(ctx.fpr[" << d.rd << "], 4u));\n";
        break;
    case psprecomp::OpcodeKind::CvtSW:
        out << "    ctx.fpr[" << d.sa << "] = static_cast<float>(static_cast<std::int32_t>(ctx.fpr_bits(" << d.rd << ")));\n";
        break;
    case psprecomp::OpcodeKind::FpuCompare: {
        const std::uint32_t condition = d.word & 0xFu;
        const std::string fs = "ctx.fpr[" + std::to_string(d.rd) + "]";
        const std::string ft = "ctx.fpr[" + std::to_string(d.rt) + "]";
        const std::string unordered = "(std::isnan(" + fs + ") || std::isnan(" + ft + "))";
        std::string expression;
        switch (condition) {
        case 0u: case 8u: expression = "false"; break;
        case 1u: case 9u: expression = unordered; break;
        case 2u: case 10u: expression = "(!" + unordered + " && " + fs + " == " + ft + ")"; break;
        case 3u: case 11u: expression = "(" + unordered + " || " + fs + " == " + ft + ")"; break;
        case 4u: case 12u: expression = "(" + fs + " < " + ft + ")"; break;
        case 5u: case 13u: expression = "(" + unordered + " || " + fs + " < " + ft + ")"; break;
        case 6u: case 14u: expression = "(" + fs + " <= " + ft + ")"; break;
        default: expression = "(" + unordered + " || " + fs + " <= " + ft + ")"; break;
        }
        out << "    ctx.set_fpu_condition(" << expression << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::Vflush:
        if ((d.word & 0xFFFF0000u) == 0xFFFF0000u) {
            out << "    // vflush: architectural no-op that retains VFPU prefixes\n";
        } else {
            out << "    ctx.eat_vfpu_prefixes(); // VFPU sync/no-op consumes prefixes\n";
        }
        break;
    case psprecomp::OpcodeKind::Vpfx: {
        const std::uint32_t control = (d.word >> 24u) & 3u;
        std::uint32_t data = d.word & 0x000FFFFFu;
        if (control == 2u) data &= 0x00000FFFu;
        out << "    ctx.vfpu_ctrl[" << control << "u] = " << psprecomp::hex32(data) << "u;\n";
        break;
    }
    case psprecomp::OpcodeKind::Viim: {
        const std::uint32_t destination = (d.word >> 16u) & 0x7Fu;
        const std::int32_t immediate = static_cast<std::int16_t>(d.word & 0xFFFFu);
        out << "    { const float vfpu_value[1]{static_cast<float>(" << immediate << ")};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination << "u, 1u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vfim: {
        const std::uint32_t destination = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t half = d.word & 0xFFFFu;
        out << "    { const std::uint16_t vfpu_half = " << half << "u;\n"
            << "      const std::uint32_t vfpu_sign = static_cast<std::uint32_t>(vfpu_half & 0x8000u) << 16u;\n"
            << "      std::uint32_t vfpu_exponent = (vfpu_half >> 10u) & 0x1Fu;\n"
            << "      std::uint32_t vfpu_mantissa = vfpu_half & 0x03FFu;\n"
            << "      std::uint32_t vfpu_bits = 0u;\n"
            << "      if (vfpu_exponent == 0u) {\n"
            << "        if (vfpu_mantissa == 0u) vfpu_bits = vfpu_sign;\n"
            << "        else {\n"
            << "          std::uint32_t shift = 0u;\n"
            << "          while ((vfpu_mantissa & 0x0400u) == 0u) { vfpu_mantissa <<= 1u; ++shift; }\n"
            << "          vfpu_mantissa &= 0x03FFu;\n"
            << "          vfpu_bits = vfpu_sign | ((113u - shift) << 23u) | (vfpu_mantissa << 13u);\n"
            << "        }\n"
            << "      } else if (vfpu_exponent == 31u) {\n"
            << "        vfpu_bits = vfpu_sign | 0x7F800000u | (vfpu_mantissa << 13u);\n"
            << "      } else {\n"
            << "        vfpu_bits = vfpu_sign | ((vfpu_exponent + 112u) << 23u) | (vfpu_mantissa << 13u);\n"
            << "      }\n"
            << "      const float vfpu_value[1]{std::bit_cast<float>(vfpu_bits)};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination << "u, 1u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vf2h: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vf2h(" << destination << "u, " << source << "u, "
            << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vh2f: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t source_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vh2f(" << destination << "u, " << source << "u, "
            << source_length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vf2i: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        const std::uint32_t mode = (d.word >> 21u) & 31u;
        out << "    { float vfpu_s[4]{}; std::int32_t vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector(vfpu_s, " << source << "u, " << length << "u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_s, " << length << "u, 0u);\n"
            << "      const float vfpu_scale = std::ldexp(1.0f, static_cast<int>(" << immediate << "u));\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        if (std::isnan(vfpu_s[vfpu_i])) { vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::max(); continue; }\n"
            << "        const double vfpu_scaled = static_cast<double>(vfpu_s[vfpu_i] * vfpu_scale);\n"
            << "        if (vfpu_scaled > static_cast<double>(std::numeric_limits<std::int32_t>::max())) vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::max();\n"
            << "        else if (vfpu_scaled <= static_cast<double>(std::numeric_limits<std::int32_t>::min())) vfpu_d[vfpu_i] = std::numeric_limits<std::int32_t>::min();\n"
            << "        else { double vfpu_rounded = 0.0;\n"
            << "          switch (" << mode << "u) {\n"
            << "          case 16u: vfpu_rounded = psprecomp::AllegrexContext::round_ties_to_even(vfpu_scaled); break;\n"
            << "          case 17u: vfpu_rounded = std::trunc(vfpu_scaled); break;\n"
            << "          case 18u: vfpu_rounded = std::ceil(vfpu_scaled); break;\n"
            << "          default: vfpu_rounded = std::floor(vfpu_scaled); break;\n"
            << "          }\n"
            << "          vfpu_d[vfpu_i] = static_cast<std::int32_t>(vfpu_rounded);\n"
            << "        }\n"
            << "      }\n"
            << "      const std::uint32_t vfpu_destination_prefix = ctx.vfpu_ctrl[2];\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        if (((vfpu_destination_prefix >> (8u + vfpu_i)) & 1u) == 0u)\n"
            << "          ctx.vfpu[psprecomp::AllegrexContext::vfpu_vector_lane_index(" << destination << "u, " << length << "u, vfpu_i)] = std::bit_cast<float>(static_cast<std::uint32_t>(vfpu_d[vfpu_i]));\n"
            << "      }\n"
            << "      ctx.eat_vfpu_prefixes(); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vi2f: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector(vfpu_s, " << source << "u, " << length << "u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_s, " << length << "u, 0u);\n"
            << "      const float vfpu_scale = std::ldexp(1.0f, -static_cast<int>(" << immediate << "u));\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\n"
            << "        const auto vfpu_integer = static_cast<std::int32_t>(std::bit_cast<std::uint32_t>(vfpu_s[vfpu_i]));\n"
            << "        vfpu_d[vfpu_i] = static_cast<float>(vfpu_integer) * vfpu_scale;\n"
            << "      }\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vi2x: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t source_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const char *name = ((d.word >> 16u) & 31u) == 28u ? "execute_vfpu_vi2uc" : "execute_vfpu_vi2s";
        out << "    ctx." << name << "(" << destination << "u, " << source << "u, " << source_length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vt5650: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        out << "    ctx.execute_vfpu_vt5650(" << (d.word & 0x7Fu) << "u, " << ((d.word >> 8u) & 0x7Fu) << "u, "
            << (size_code + 1u) << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vrnd: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        out << "    ctx.execute_vfpu_vrnd(" << (d.word & 0x7Fu) << "u, " << (size_code + 1u) << "u, "
            << ((d.word >> 16u) & 31u) << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vx2i: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t source_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 3u;
        out << "    ctx.execute_vfpu_vx2i(" << destination << "u, " << source << "u, "
            << source_length << "u, " << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Mtv:
        // (Register numbers from 144 up name nothing: writing one does
        // nothing, as set_vfpu_scalar_bits does at run time.)
        if ((d.word & 0xFFu) >= 144u)
            out << "    // mtv to register " << (d.word & 0xFFu) << ": no such register, no effect\n";
        else
            out << "    ctx.set_vfpu_scalar_bits(" << (d.word & 0xFFu) << "u, " << reg(d.rt) << ");\n";
        break;
    case psprecomp::OpcodeKind::Mfv:
        // (Reading a register number from 144 up gives 0, as vfpu_scalar_bits
        // does at run time; as a literal it is no VFPU call in an expression.)
        if ((d.word & 0xFFu) >= 144u)
            out << "    ctx.set_gpr(" << d.rt << ", 0u);\n";
        else
            out << "    ctx.set_gpr(" << d.rt << ", ctx.vfpu_scalar_bits(" << (d.word & 0xFFu) << "u));\n";
        break;
    case psprecomp::OpcodeKind::VmidT: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        out << "    ctx.execute_vfpu_matrix_init(" << (d.word & 0x7Fu) << "u, " << side << "u, 3u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmmov: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vmmov(" << destination << "u, " << source << "u, "
            << side << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuMatrixInit: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 15u;
        out << "    ctx.execute_vfpu_matrix_init(" << destination << "u, " << side << "u, "
            << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vidt: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t offset_mask = length >= 3u ? 3u : 1u;
        const std::uint32_t one_lane = destination & offset_mask;
        out << "    { float vfpu_value[4]{}; vfpu_value[" << one_lane << "u] = 1.0f;\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vtfm: {
        const std::uint32_t side = ((d.word >> 23u) & 3u) + 1u;
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t input_length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    { float vfpu_matrix[16]{}, vfpu_target_raw[4]{}, vfpu_target[4]{}, vfpu_result[4]{};\n"
            << "      ctx.read_vfpu_matrix(vfpu_matrix, " << source << "u, " << side << "u);\n"
            << "      ctx.read_vfpu_vector(vfpu_target_raw, " << target << "u, " << side << "u);\n"
            << "      constexpr std::uint32_t vfpu_side = " << side << "u;\n"
            << "      constexpr std::uint32_t vfpu_input_length = " << input_length << "u;\n"
            << "      for (std::uint32_t i = 0; i < 4u; ++i) vfpu_target[i] = i < vfpu_input_length ? vfpu_target_raw[i] : 0.0f;\n"
            << "      if (vfpu_side - 1u >= vfpu_input_length) vfpu_target[vfpu_side - 1u] = 1.0f;\n"
            << "      for (std::uint32_t row = 0; row + 1u < vfpu_side; ++row) {\n"
            << "        float sum = 0.0f;\n"
            << "        for (std::uint32_t column = 0; column < vfpu_side; ++column) sum += vfpu_matrix[row * 4u + column] * vfpu_target[column];\n"
            << "        vfpu_result[row] = sum;\n"
            << "      }\n"
            << "      float vfpu_final_row[4]{vfpu_matrix[(vfpu_side - 1u) * 4u + 0u], vfpu_matrix[(vfpu_side - 1u) * 4u + 1u],\n"
            << "                              vfpu_matrix[(vfpu_side - 1u) * 4u + 2u], vfpu_matrix[(vfpu_side - 1u) * 4u + 3u]};\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_final_row, 4u, 0u);\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_target, 4u, 1u);\n"
            << "      for (std::uint32_t column = 0; column < 4u; ++column) vfpu_result[vfpu_side - 1u] += vfpu_final_row[column] * vfpu_target[column];\n"
            << "      const std::uint32_t vfpu_destination_prefix = ctx.vfpu_ctrl[2];\n"
            << "      const std::uint32_t vfpu_last_lane = vfpu_side - 1u;\n"
            << "      ctx.vfpu_ctrl[2] = ((vfpu_destination_prefix & (1u << 8u)) << vfpu_last_lane) |\n"
            << "                         ((vfpu_destination_prefix & 3u) << (vfpu_last_lane * 2u));\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_result, " << destination << "u, vfpu_side); }\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuVectorInit: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const bool one = (((d.word >> 16u) & 31u) == 7u);
        out << "    { float vfpu_value[4]{" << (one ? "1.0f, 1.0f, 1.0f, 1.0f" : "") << "};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmmul: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    { float vfpu_s[16]{}, vfpu_t[16]{}, vfpu_d[16]{};\n"
            << "      ctx.read_vfpu_matrix(vfpu_s, " << source << "u, " << side << "u);\n"
            << "      ctx.read_vfpu_matrix(vfpu_t, " << target << "u, " << side << "u);\n"
            << "      for (std::uint32_t a = 0; a < " << side << "u; ++a) {\n"
            << "        for (std::uint32_t b = 0; b < " << side << "u; ++b) {\n"
            << "          float sum = 0.0f;\n"
            << "          for (std::uint32_t c = 0; c < " << side << "u; ++c) sum += vfpu_s[b * 4u + c] * vfpu_t[a * 4u + c];\n"
            << "          vfpu_d[a * 4u + b] = sum;\n"
            << "        }\n"
            << "      }\n"
            << "      ctx.write_vfpu_matrix(vfpu_d, " << destination << "u, " << side << "u);\n"
            << "      ctx.eat_vfpu_prefixes(); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vmscl: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t side = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vmscl(" << destination << "u, " << source << "u, "
            << target << "u, " << side << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vrot: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t immediate = (d.word >> 16u) & 31u;
        out << "    ctx.execute_vfpu_vrot(" << destination << "u, " << source << "u, "
            << length << "u, " << immediate << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vocp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vocp(" << destination << "u, " << source << "u, "
            << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vsgn: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) vfpu_d[i] = vfpu_s[i] > 0.0f ? 1.0f : (vfpu_s[i] < 0.0f ? -1.0f : 0.0f);\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vbfy1: {
        // VBFY1: (a, b) -> (a + b, a - b) over neighbouring lanes, for a pair
        // or both halves of a quad. Single and triple are undefined.
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        if (length != 2u && length != 4u) {
            out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
                << "u, \"vbfy1 with single/triple source\"); return;\n";
            break;
        }
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; i += 2u) {\n"
            << "        vfpu_d[i] = vfpu_s[i] + vfpu_s[i + 1u];\n"
            << "        vfpu_d[i + 1u] = vfpu_s[i] - vfpu_s[i + 1u];\n"
            << "      }\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vsocp: {
        // VSOCP widens each source lane x into the saturated pair (1 - x, x):
        // single -> pair, pair -> quad. Larger inputs are undefined on hardware.
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        if (length > 2u) {
            out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
                << "u, \"vsocp with triple/quad source\"); return;\n";
            break;
        }
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) {\n"
            << "        const float vfpu_inverse = 1.0f - vfpu_s[i];\n"
            << "        vfpu_d[i * 2u] = vfpu_inverse < 0.0f ? 0.0f : (vfpu_inverse > 1.0f ? 1.0f : vfpu_inverse);\n"
            << "        vfpu_d[i * 2u + 1u] = vfpu_s[i] < 0.0f ? 0.0f : (vfpu_s[i] > 1.0f ? 1.0f : vfpu_s[i]);\n"
            << "      }\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << (length * 2u) << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Break:
        out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
            << "u, \"guest break trap\"); return;\n";
        break;
    case psprecomp::OpcodeKind::VfpuHorizontal: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const bool average = ((d.word >> 16u) & 31u) == 7u;
        out << "    ctx.execute_vfpu_horizontal(" << destination << "u, " << source << "u, "
            << length << "u, " << (average ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuVec3: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t major = d.word >> 26u;
        const std::uint32_t operation = major == 0x19u ? 2u : ((d.word >> 23u) & 7u);
        const char *expression = operation == 0u ? "vfpu_s[i] + vfpu_t[i]"
                               : operation == 1u ? "vfpu_s[i] - vfpu_t[i]"
                               : operation == 2u ? "vfpu_s[i] * vfpu_t[i]"
                                                 : "vfpu_s[i] / vfpu_t[i]";
        out << "    { float vfpu_s[4]{}, vfpu_t[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_t, " << target << "u, " << length << "u, 1u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) vfpu_d[i] = " << expression << ";\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vdot: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vdot(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vhdp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vhdp(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Extra:
        // UNVERIFIED: not yet exercised by a real game (docs/INSTRUCTION_COVERAGE.md).
        // The interpreter runs the same function, so the two agree.
        out << "    rt.execute_extra_instruction(ctx, " << psprecomp::hex32(pc) << "u, "
            << psprecomp::hex32(d.word) << "u);\n";
        break;
    case psprecomp::OpcodeKind::Vcrs: {
        // VCRS.T: (s.y*t.z, s.z*t.x, s.x*t.y), with the usual prefixes.
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    { float s[4]{}; float t[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(s, " << source << "u, 3u, 0u);\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(t, " << target << "u, 3u, 1u);\n"
            << "      const float r[4]{s[1] * t[2], s[2] * t[0], s[0] * t[1], 0.0f};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(r, " << destination << "u, 3u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::VcrossQuat: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_cross_quat(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vminmax: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const bool maximum = ((d.word >> 23u) & 7u) == 3u;
        out << "    ctx.execute_vfpu_vminmax(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u, " << (maximum ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuCompare3: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 23u) & 7u;
        out << "    ctx.execute_vfpu_compare3(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u, " << operation << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcmp: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        const std::uint32_t condition = d.word & 15u;
        out << "    ctx.execute_vfpu_vcmp(" << source << "u, " << target << "u, "
            << length << "u, " << condition << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcmov: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t condition_index = (d.word >> 16u) & 7u;
        const bool move_if_false = ((d.word >> 19u) & 1u) != 0u;
        out << "    ctx.execute_vfpu_vcmov(" << destination << "u, " << source << "u, "
            << length << "u, " << condition_index << "u, "
            << (move_if_false ? "true" : "false") << ");\n";
        break;
    }
    case psprecomp::OpcodeKind::Vscl: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t target = (d.word >> 16u) & 0x7Fu;
        out << "    ctx.execute_vfpu_vscl(" << destination << "u, " << source << "u, "
            << target << "u, " << length << "u);\n";
        break;
    }
    case psprecomp::OpcodeKind::VfpuUnary: {
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t destination = d.word & 0x7Fu;
        const std::uint32_t source = (d.word >> 8u) & 0x7Fu;
        const std::uint32_t operation = (d.word >> 16u) & 31u;
        std::string expression;
        switch (operation) {
        case 0u: expression = "vfpu_s[i]"; break;
        case 1u: expression = "std::fabs(vfpu_s[i])"; break;
        case 2u: expression = "-vfpu_s[i]"; break;
        case 4u: expression = "vfpu_s[i] <= 0.0f ? 0.0f : (vfpu_s[i] > 1.0f ? 1.0f : vfpu_s[i])"; break;
        case 5u: expression = "vfpu_s[i] < -1.0f ? -1.0f : (vfpu_s[i] > 1.0f ? 1.0f : vfpu_s[i])"; break;
        case 16u: expression = "1.0f / vfpu_s[i]"; break;
        case 17u: expression = "1.0f / std::sqrt(vfpu_s[i])"; break;
        case 18u: expression = "std::sin(vfpu_s[i] * 1.57079632679489661923f)"; break;
        case 19u: expression = "std::cos(vfpu_s[i] * 1.57079632679489661923f)"; break;
        case 20u: expression = "std::exp2(vfpu_s[i])"; break;
        case 21u: expression = "std::log2(vfpu_s[i])"; break;
        case 22u: expression = "std::fabs(std::sqrt(vfpu_s[i]))"; break;
        case 23u: expression = "std::asin(vfpu_s[i]) * 0.63661977236758134308f"; break;
        case 24u: expression = "-1.0f / vfpu_s[i]"; break;
        case 26u: expression = "-std::sin(vfpu_s[i] * 1.57079632679489661923f)"; break;
        default: expression = "1.0f / std::exp2(vfpu_s[i])"; break;
        }
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\n"
            << "      ctx.read_vfpu_vector_with_source_prefix(vfpu_s, " << source << "u, " << length << "u, 0u);\n"
            << "      for (std::uint32_t i = 0; i < " << length << "u; ++i) vfpu_d[i] = " << expression << ";\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << destination << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Vcst: {
        static constexpr std::uint32_t constant_bits[32] = {
            0x00000000u, 0x7F7FFFFFu, 0x3FB504F3u, 0x3F3504F3u,
            0x3F906EBAu, 0x3F22F983u, 0x3EA2F983u, 0x3F490FDBu,
            0x3FC90FDBu, 0x40490FDBu, 0x402DF854u, 0x3FB8AA3Bu,
            0x3EDE5BD9u, 0x3F317218u, 0x40135D8Eu, 0x40C90FDBu,
            0x3F060A92u, 0x3E9A209Bu, 0x40549A78u, 0x3F5DB3D7u,
            0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u,
        };
        const std::uint32_t size_code = ((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u);
        const std::uint32_t length = size_code + 1u;
        const std::uint32_t selector = (d.word >> 16u) & 31u;
        const std::uint32_t destination = d.word & 0x7Fu;
        out << "    { const float vfpu_constant = std::bit_cast<float>("
            << psprecomp::hex32(constant_bits[selector]) << "u);\n"
            << "      const float vfpu_value[4]{vfpu_constant, vfpu_constant, vfpu_constant, vfpu_constant};\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_value, " << destination
            << "u, " << length << "u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Lvs: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t scalar_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 3u) << 5u);
        out << "    ctx.set_vfpu_scalar_bits(" << scalar_register << "u, rt.memory().aot_load32("
            << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ")));\n";
        break;
    }
    case psprecomp::OpcodeKind::Svs: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t scalar_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 3u) << 5u);
        out << "    rt.memory().aot_store32(" << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset
            << "), ctx.vfpu_scalar_bits(" << scalar_register << "u));\n";
        break;
    }
    case psprecomp::OpcodeKind::Lvq: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t vector_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 1u) << 5u);
        out << "    { const std::uint32_t vfpu_address = " << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ");\n"
            << "      float vfpu_value[4]{\n"
            << "        std::bit_cast<float>(rt.memory().aot_load32(vfpu_address + 0u)),\n"
            << "        std::bit_cast<float>(rt.memory().aot_load32(vfpu_address + 4u)),\n"
            << "        std::bit_cast<float>(rt.memory().aot_load32(vfpu_address + 8u)),\n"
            << "        std::bit_cast<float>(rt.memory().aot_load32(vfpu_address + 12u))};\n"
            << "      ctx.write_vfpu_vector(vfpu_value, " << vector_register << "u, 4u); }\n";
        break;
    }
    case psprecomp::OpcodeKind::Svq: {
        const std::int32_t offset = static_cast<std::int16_t>(d.word & 0xFFFCu);
        const std::uint32_t vector_register = ((d.word >> 16u) & 0x1Fu) | ((d.word & 1u) << 5u);
        out << "    { float vfpu_value[4]{}; ctx.read_vfpu_vector(vfpu_value, " << vector_register << "u, 4u);\n"
            << "      const std::uint32_t vfpu_address = " << reg(d.rs) << " + static_cast<std::uint32_t>(" << offset << ");\n"
            << "      rt.memory().aot_store32(vfpu_address + 0u, std::bit_cast<std::uint32_t>(vfpu_value[0]));\n"
            << "      rt.memory().aot_store32(vfpu_address + 4u, std::bit_cast<std::uint32_t>(vfpu_value[1]));\n"
            << "      rt.memory().aot_store32(vfpu_address + 8u, std::bit_cast<std::uint32_t>(vfpu_value[2]));\n"
            << "      rt.memory().aot_store32(vfpu_address + 12u, std::bit_cast<std::uint32_t>(vfpu_value[3])); }\n";
        break;
    }
    default:
        out << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, " << psprecomp::hex32(d.word)
            << "u, \"" << cpp_escape(d.mnemonic) << " not lowered yet\"); return;\n";
        break;
    }
    return out.str();
}

bool is_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    switch (kind) {
    case K::Beq: case K::Bne: case K::Beql: case K::Bnel:
    case K::Blez: case K::Bgtz: case K::Blezl: case K::Bgtzl:
    case K::Bltz: case K::Bgez: case K::Bltzl: case K::Bgezl:
    case K::Bltzal: case K::Bgezal: case K::Bltzall: case K::Bgezall:
    case K::Bc1f: case K::Bc1t: case K::Bc1fl: case K::Bc1tl:
    case K::Bvf: case K::Bvt: case K::Bvfl: case K::Bvtl:
        return true;
    default:
        return false;
    }
}

bool is_likely_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    return kind == K::Beql || kind == K::Bnel || kind == K::Blezl || kind == K::Bgtzl ||
           kind == K::Bltzl || kind == K::Bgezl || kind == K::Bltzall || kind == K::Bgezall ||
           kind == K::Bc1fl || kind == K::Bc1tl || kind == K::Bvfl || kind == K::Bvtl;
}

bool is_link_branch(psprecomp::OpcodeKind kind) {
    using K = psprecomp::OpcodeKind;
    return kind == K::Bltzal || kind == K::Bgezal || kind == K::Bltzall || kind == K::Bgezall;
}

bool is_branch_kind(psprecomp::OpcodeKind kind) { return is_branch(kind); }
bool is_link_branch_kind(psprecomp::OpcodeKind kind) { return is_link_branch(kind); }

std::string branch_condition(const psprecomp::DecodedInstruction &d) {
    using K = psprecomp::OpcodeKind;
    switch (d.kind) {
    case K::Beq: case K::Beql: return reg(d.rs) + " == " + reg(d.rt);
    case K::Bne: case K::Bnel: return reg(d.rs) + " != " + reg(d.rt);
    case K::Blez: case K::Blezl: return "static_cast<std::int32_t>(" + reg(d.rs) + ") <= 0";
    case K::Bgtz: case K::Bgtzl: return "static_cast<std::int32_t>(" + reg(d.rs) + ") > 0";
    case K::Bltz: case K::Bltzl: case K::Bltzal: case K::Bltzall:
        return "static_cast<std::int32_t>(" + reg(d.rs) + ") < 0";
    case K::Bgez: case K::Bgezl: case K::Bgezal: case K::Bgezall:
        return "static_cast<std::int32_t>(" + reg(d.rs) + ") >= 0";
    case K::Bc1f: case K::Bc1fl: return "!ctx.fpu_condition()";
    case K::Bc1t: case K::Bc1tl: return "ctx.fpu_condition()";
    case K::Bvf: case K::Bvfl: {
        const std::uint32_t condition_index = (d.word >> 18u) & 7u;
        return "((ctx.vfpu_ctrl[3] >> " + std::to_string(condition_index) + "u) & 1u) == 0u";
    }
    case K::Bvt: case K::Bvtl: {
        const std::uint32_t condition_index = (d.word >> 18u) & 7u;
        return "((ctx.vfpu_ctrl[3] >> " + std::to_string(condition_index) + "u) & 1u) != 0u";
    }
    default: return "false";
    }
}

// Corpus symbol prefix. The main executable keeps the historical names; an
// overlay corpus passes its own prefix, which names both its registration entry
// point and its units, so corpora stay distinguishable in one process.
std::string g_symbol_prefix = "recomp";

// Functions whose fixed calls always leave through the runtime's lookup
// (--dispatch-call). A call to a function in the same unit is otherwise a
// plain goto, so a host function registered at that address with
// Runtime::register_function (a port's replacement of a game function) would
// only take the calls that come from other units. Listed here, every JAL to
// the address goes through Runtime::invoke_chained_call as a cross-unit call
// does, and reaches whatever is registered there. J, branches and computed
// jumps to it are unchanged.
std::set<std::uint32_t> g_dispatch_calls;

// PSPRECOMP_REAL_ENTRIES: make only real entry points dispatcher labels
// (analysed block starts, static branch/jump targets, call continuations,
// seeds, import stubs, PSPRECOMP_ENTRY_SEEDS_FILE) instead of every word.
// Straight-line code then compiles as straight-line code.  A computed jump
// that lands between labels leaves the unit with ctx.pc unchanged; the
// runtime's exact per-PC lookup misses and the interpreter runs to the next
// label.  Words the analysis never reached keep a label each, as before.
bool g_real_entries = false;

// PSPRECOMP_UNITS=functions: one C++ function per guest function (address
// range from one function start to the next) instead of one per fixed 16 KB
// bucket. Fixed edges into another unit call it directly through
// CorpusRuntime::invoke_function_direct. Source files still group units by
// bucket, so the file count does not change.
bool g_function_units = false;

// PSPRECOMP_FAST_MEMORY=1: generated files define PSPRECOMP_AOT_UNIFIED_LIMIT and
// PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH (write watching is a debug feature,
// PSPRECOMP_WATCH_WRITE; a corpus built this way ignores it).
// PSPRECOMP_FAST_MEMORY=nomirror: also PSPRECOMP_AOT_NO_MIRROR_FASTPATH.
// Guest accesses through a base register and an offset as the register's host
// pointer plus the offset (lower_host_addressing; needs the masked view).
bool g_host_addressing = false;
std::string g_fast_memory_defines;
std::vector<std::uint32_t> g_function_unit_starts; // sorted; index = unit number
std::uint32_t g_function_unit_end = 0u;            // one past the last emitted word

std::optional<std::uint32_t> function_unit_of(std::uint32_t pc) {
    if (g_function_unit_starts.empty() || pc < g_function_unit_starts.front() || pc >= g_function_unit_end)
        return std::nullopt;
    const auto it = std::upper_bound(g_function_unit_starts.begin(), g_function_unit_starts.end(), pc);
    return static_cast<std::uint32_t>(std::distance(g_function_unit_starts.begin(), it) - 1);
}

std::string generated_unit_cpp_name(std::uint32_t unit) {
    std::ostringstream name;
    name << g_symbol_prefix << "_unit_" << std::setfill('0') << std::setw(4) << unit;
    return name.str();
}

std::string generated_unit_cpp_entry_name(std::uint32_t unit) {
    return generated_unit_cpp_name(unit) + "_entry";
}

std::string direct_unit_chain_expression(
    std::uint32_t unit, std::uint32_t target,
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids) {
    if (g_function_units) {
        const auto found = direct_entry_ids != nullptr ? direct_entry_ids->find(target) : decltype(direct_entry_ids->end()){};
        if (direct_entry_ids != nullptr && found != direct_entry_ids->end() && found->second != 0u)
            return "rt.invoke_function_direct<&" + generated_unit_cpp_entry_name(unit) + ", " +
                std::to_string(found->second) + "u, " + psprecomp::hex32(target) + "u>(ctx, &aot_mem)";
        return "(ctx.pc = " + psprecomp::hex32(target) + "u, rt.invoke_chained_call(ctx, &aot_mem))";
    }
    if (direct_entry_ids != nullptr) {
        const auto found = direct_entry_ids->find(target);
        if (found != direct_entry_ids->end() && found->second != 0u) {
            return "rt.invoke_chained_direct<&" + generated_unit_cpp_entry_name(unit) + ", " +
                std::to_string(unit) + "u, " + std::to_string(found->second) + "u, " +
                psprecomp::hex32(target) + "u>(ctx, &aot_mem)";
        }
    }
    // No entry id: the target is not a label of its unit, so this form of the
    // chain carries no PC. Materialize it, or the unit dispatches on a stale one.
    return "(ctx.pc = " + psprecomp::hex32(target) + "u, rt.invoke_chained_direct<&" +
        generated_unit_cpp_name(unit) + ", " + std::to_string(unit) + "u>(ctx, &aot_mem))";
}

// A block that only returns (`jr $ra; nop`): a fixed jump to it IS a return,
// and a call to it does nothing. The function analysis takes such a block for
// a function of its own when it is only reached by jumps (a switch's shared
// exit: 0x089A12FC's 22 cases each `j 0x089A1500`), so each pass became a
// cross-function call and return (~470 Vita cycles; 1,661 a frame on the map,
// 1.5 ms). Set by emit_function_source from the image.
const psprecomp::GuestMemory *g_image = nullptr;
bool is_return_only(std::uint32_t address) {
    if (g_image == nullptr || std::getenv("PSPRECOMP_NO_RETURN_BLOCKS") != nullptr) return false;
    try {
        return g_image->load32(address) == 0x03E00008u && g_image->load32(address + 4u) == 0u;
    } catch (...) {
        return false;
    }
}

// Guest-level inlining (PSPRECOMP_INLINE_CALLS, up to N instructions): a call
// of a short straight-line function that calls nothing and leaves $ra alone
// is emitted as that function's own instructions, on the caller's registers,
// then a jump to the return address: no call, no store or reload around it.
// Test 77's block samples: a call and its return cost ~470 Vita cycles; the
// map's most-called functions are such helpers (vector loads, copies).
std::uint32_t g_inline_calls = 0u;  // the longest function inlined; 0: off
std::set<std::uint32_t> g_hook_addresses;  // (a function with a hook in it is never inlined)
std::size_t g_inlined_sites = 0u;
std::set<std::uint32_t> g_inlined_targets;
// What can be inlined: the function's instructions from its start, in order,
// each with its address; branches only forward and within it (so the lowering's
// straight-line register bookkeeping stays a superset on every path), every
// exit a `jr $ra`. Nothing that calls, links, writes $ra, or holds a hook.
std::string emit_regular(const psprecomp::DecodedInstruction &d, std::uint32_t pc);
struct InlineCode {
    std::vector<std::pair<std::uint32_t, psprecomp::DecodedInstruction>> code;
    std::set<std::uint32_t> targets;  // addresses branched to inside it
    std::set<std::uint32_t> exits;    // `j` to a return-only block: an exit, as `jr $ra`
    bool branches = false;
};
bool is_return_only(std::uint32_t address);
bool is_branch_kind(psprecomp::OpcodeKind kind);
bool is_link_branch_kind(psprecomp::OpcodeKind kind);
std::optional<InlineCode> inlinable(std::uint32_t target) {
    if (g_inline_calls == 0u || g_image == nullptr) return std::nullopt;
    InlineCode out;
    std::uint32_t furthest = target;  // the furthest branch target so far
    std::set<std::uint32_t> delay_slots;
    // An instruction writes $ra exactly when the code emitted for it does.
    // (The decoded rd/rt fields are not destinations for every format:
    // `addiu sp, sp, -16` decodes with rd = 31 from its immediate.)
    const auto plain = [](const psprecomp::DecodedInstruction &d, std::uint32_t at) {
        if (d.is_control_flow() || d.kind == psprecomp::OpcodeKind::Syscall ||
            d.kind == psprecomp::OpcodeKind::Vfpu || d.kind == psprecomp::OpcodeKind::Unsupported)
            return false;
        std::string text = emit_regular(d, at);
        // (Guest memory accesses are written rt.memory().aot_* here and become
        // the fast view's later; any other rt. is a call into the runtime.)
        for (std::size_t m; (m = text.find("rt.memory().aot_")) != std::string::npos;) text.erase(m, 12u);
        return text.find("set_gpr(31,") == std::string::npos && text.find("gpr[31] =") == std::string::npos &&
               text.find("rt.") == std::string::npos;
    };
    try {
        for (std::uint32_t at = target; out.code.size() < g_inline_calls; at += 4u) {
            if (g_hook_addresses.contains(at)) return std::nullopt;
            const auto d = psprecomp::decode_allegrex(g_image->load32(at));
            if (!d.is_control_flow()) {
                if (!plain(d, at)) return std::nullopt;
                out.code.emplace_back(at, d);
                continue;
            }
            // Control flow: its delay slot must be plain.
            if (g_hook_addresses.contains(at + 4u)) return std::nullopt;
            const auto slot = psprecomp::decode_allegrex(g_image->load32(at + 4u));
            if (!plain(slot, at + 4u)) return std::nullopt;
            std::uint32_t to = 0u;
            if (d.kind == psprecomp::OpcodeKind::Jr) {
                if (d.rs != 31u) return std::nullopt;
            } else if (d.kind == psprecomp::OpcodeKind::J) {
                to = ((at + 4u) & 0xF0000000u) | (d.target << 2u);
                // A jump to a block that only returns (a shared exit, as
                // 0x089A12FC's cases end): an exit, as `jr $ra`.
                if ((to < target || to > at + 4u + 4u * g_inline_calls) && is_return_only(to)) {
                    out.exits.insert(at);
                    out.code.emplace_back(at, d);
                    out.code.emplace_back(at + 4u, slot);
                    delay_slots.insert(at + 4u);
                    at += 4u;
                    if (at + 4u > furthest) {
                        for (const std::uint32_t t : out.targets)
                            if (t > at || delay_slots.contains(t)) return std::nullopt;
                        return out;
                    }
                    continue;
                }
            } else if (is_branch_kind(d.kind) && !is_link_branch_kind(d.kind)) {
                to = at + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
            } else {
                return std::nullopt;  // calls, links, anything else
            }
            if (d.kind != psprecomp::OpcodeKind::Jr) {
                if (to <= at + 4u) return std::nullopt;  // forward only (and not into its own slot)
                out.targets.insert(to);
                furthest = std::max(furthest, to);
                out.branches = true;
            }
            out.code.emplace_back(at, d);
            out.code.emplace_back(at + 4u, slot);
            delay_slots.insert(at + 4u);
            at += 4u;
            // A `jr $ra` past every branch target ends the function.
            if (d.kind == psprecomp::OpcodeKind::Jr && at + 4u > furthest) {
                for (const std::uint32_t t : out.targets)
                    if (t > at || delay_slots.contains(t)) return std::nullopt;
                return out;
            }
        }
    } catch (...) {
    }
    return std::nullopt;
}

void emit_target(std::ostringstream &body, std::uint32_t target,
                 const std::set<std::uint32_t> &labels, const char *indent,
                 std::uint32_t executable_base = 0u,
                 std::uint32_t unit_span_bytes = 0u,
                 const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids = nullptr,
                 const std::set<std::uint32_t> *import_stubs = nullptr,
                 const std::set<std::uint32_t> *unit_indices = nullptr) {
    // A jump to a return-only block (not one of this unit's labels, not an
    // import): the return itself.
    if (!labels.contains(target) && (import_stubs == nullptr || !import_stubs->contains(target)) &&
        !g_dispatch_calls.contains(target) && is_return_only(target)) {
        body << indent << "ctx.pc = " << reg(31) << "; return;\n";
        return;
    }
    // A fixed J/JAL to a PSP import must return to the outer dispatcher.
    // Trying the generated-unit chain first is guaranteed to fail because import
    // registration deliberately poisons/replaces that exact PC, and these stubs
    // are frequently hot in real titles. Emit the minimal correct handoff directly.
    // This comes before the local labels: every word of an executable section
    // is a label, the stubs included when they share a unit with their caller,
    // and the stub's words on disc are only a placeholder (jr ra) that the
    // loader replaces, so jumping to the label would skip the import.
    if (import_stubs != nullptr && import_stubs->contains(target)) {
        body << indent << "ctx.pc = " << psprecomp::hex32(target) << "u; return;\n";
        return;
    }

    if (labels.contains(target)) {
        body << indent << "goto L_" << psprecomp::hex32(target).substr(2) << ";\n";
        return;
    }

    // A fixed-span AOT partition can split one guest CFG across neighbouring
    // C++ translation units. knows the destination bucket for every
    // fixed direct edge, so the common case bypasses Runtime's large per-PC
    // chain table and indexes the tiny unit table instead. A bucket containing
    // an import/HLE/host replacement is marked overridden at registration time
    // and invoke_chained_unit() falls back to the exact per-PC lookup there.
    // Only chain directly into units that were actually emitted. A fixed jump
    // outside the analyzed code (e.g. into a runtime-loaded overlay slot) has
    // no generated symbol and must go through the runtime lookup instead.
    const std::optional<std::uint32_t> function_unit = g_function_units ? function_unit_of(target) : std::nullopt;
    const bool direct_unit = g_function_units ? function_unit.has_value() :
        unit_span_bytes != 0u && target >= executable_base &&
        (unit_indices == nullptr || unit_indices->contains((target - executable_base) / unit_span_bytes));
    if (direct_unit) {
        const std::uint32_t unit = g_function_units ? *function_unit : (target - executable_base) / unit_span_bytes;
        body << indent << "(void)" << direct_unit_chain_expression(unit, target, direct_entry_ids)
             << "; return;\n";
    } else {
        body << indent << "ctx.pc = " << psprecomp::hex32(target)
             << "u; (void)rt.invoke_chained_call(ctx, &aot_mem); return;\n";
    }
}


struct GeneratedFunctionInput {
    std::string name;
    std::uint32_t address{};
    std::set<std::uint32_t> instructions;
    std::set<std::uint32_t> entry_labels;
    std::uint32_t executable_base{};
    std::uint32_t unit_span_bytes{};
    const std::map<std::uint32_t, std::uint16_t> *direct_entry_ids{};
    const std::set<std::uint32_t> *import_stubs{};
    const std::set<std::uint32_t> *unit_indices{};
};

// PSPRECOMP_BLOCK_COUNTS=1: every block counts its executions in
// psprecomp_block_counts (indexed by (address - 0x08800000) / 4), which the
// host writes out for PSPRECOMP_HOT_BLOCKS.
bool block_counts_enabled() {
    static const bool enabled = std::getenv("PSPRECOMP_BLOCK_COUNTS") != nullptr;
    return enabled;
}

// Overlays share guest addresses, so each corpus counts in its own slot; a
// profile key is the address plus slot * 0x10000000.
std::uint32_t block_count_slot() {
    if (g_symbol_prefix == "recomp") return 0u;
    std::uint32_t hash = 2166136261u;
    for (const char c : g_symbol_prefix) hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    return 1u + hash % 7u;
}

// PSPRECOMP_NATIVE_FUNCTIONS=file: "address name" lines. The main program's
// function at each address runs the host's native `name(ctx, rt)` instead
// (same results in memory and registers) and returns to its caller.
const std::map<std::uint32_t, std::string> &native_functions() {
    static const std::map<std::uint32_t, std::string> loaded = [] {
        std::map<std::uint32_t, std::string> out;
        if (g_symbol_prefix != "recomp") return out;  // overlays reach the host only through its table
        if (const char *path = std::getenv("PSPRECOMP_NATIVE_FUNCTIONS")) {
            std::ifstream in(path);
            if (!in) throw psprecomp::Error(std::string("Cannot read PSPRECOMP_NATIVE_FUNCTIONS file: ") + path);
            std::uint32_t address = 0;
            std::string name;
            while (in >> std::hex >> address >> name) out[address] = name;
        }
        return out;
    }();
    return loaded;
}

// PSPRECOMP_HOT_BLOCKS=file: "address count" lines (hex, decimal) from a
// counting run. In a function that ran often, the blocks that never ran are
// marked cold; functions the run did not exercise are left alone.
const std::map<std::uint32_t, std::uint32_t> *hot_blocks() {
    static const auto loaded = []() -> std::optional<std::map<std::uint32_t, std::uint32_t>> {
        const char *path = std::getenv("PSPRECOMP_HOT_BLOCKS");
        if (path == nullptr) return std::nullopt;
        std::ifstream in(path);
        if (!in) throw psprecomp::Error(std::string("Cannot read PSPRECOMP_HOT_BLOCKS file: ") + path);
        std::map<std::uint32_t, std::uint32_t> counts;
        std::uint32_t address = 0, count = 0;
        while (in >> std::hex >> address >> std::dec >> count) counts[address] = count;
        return counts;
    }();
    return loaded ? &*loaded : nullptr;
}

// Straight-line VFPU prefix knowledge (from the Burnout Legends port of this
// recompiler). control[0..2] are the S, T and D prefixes when known.
struct VfpuPrefixState {
    std::array<std::optional<std::uint32_t>, 3> control{};
    // (test 211) May a known value become a constant: set by a prefix write or a consuming operation,
    // cleared by an interpreted instruction; the old lowerings use the values as before.
    std::array<bool, 3> trusted{};
    [[nodiscard]] bool all_default() const {
        return control[0] == 0xE4u && control[1] == 0xE4u && control[2] == 0u;
    }
    void set_default() { control = {0xE4u, 0xE4u, 0u}; trusted = {true, true, true}; }
    void forget() { control = {}; trusted = {}; }
};
std::string lower_constant_vfpu_accesses(std::string text);
std::string lower_known_vfpu_prefixes(std::string text, VfpuPrefixState &state);

// With assume_default_vfpu_prefixes, every block starts with the prefixes at
// their defaults: compilers put vpfx right before the instruction it modifies,
// so none stays pending across a branch target or a call.
// *vfpu_prefixes_consistent is cleared when a block of this unit ends with one
// pending, and the caller then emits the unit again without the assumption.
// A jr the generator can tell is a jump table's (test 200, the reviewer's
// rule): jr rs (not $ra), the instruction before it `lw rs, ...`, and within
// the dozen-odd instructions before that both a bounds check (sltiu, or sltu)
// and a lui (the table's address). 0x089A12FC: sltiu v1, a1, 22 ... lui a1,
// 0x089D ... lw v1, 0(a0); jr v1. Only these leave their unit by a direct
// call (tail_chain_on); every other jump that leaves goes to the dispatcher as
// before -- a return through another register (move t0, ra ... jr t0) must
// never be called as a jump (test 198).
bool is_jump_table_jr(const psprecomp::GuestMemory &memory, std::uint32_t pc) {
    if (!memory.contains(pc - 4u, 8u)) return false;
    const std::uint32_t jr = memory.load32(pc);
    if ((jr & 0xFC1FFFFFu) != 0x00000008u) return false;
    const std::uint32_t rs = (jr >> 21u) & 31u;
    if (rs == 31u) return false;
    const std::uint32_t load = memory.load32(pc - 4u);
    if ((load >> 26u) != 0x23u || ((load >> 16u) & 31u) != rs) return false;
    bool bounds = false, table = false;
    for (std::uint32_t back = 8u; back <= 64u; back += 4u) {
        if (!memory.contains(pc - back, 4u)) break;
        const std::uint32_t word = memory.load32(pc - back);
        const std::uint32_t op = word >> 26u;
        if (op == 0x0Bu || (op == 0u && (word & 0x3Fu) == 0x2Bu)) bounds = true;  // sltiu, sltu
        if (op == 0x0Fu) table = true;                                           // lui
    }
    return bounds && table;
}

std::string emit_function_source(const GeneratedFunctionInput &function,
                                 const psprecomp::GuestMemory &memory,
                                 const std::string &cpp_name,
                                 bool assume_default_vfpu_prefixes = false,
                                 bool *vfpu_prefixes_consistent = nullptr) {
    std::ostringstream body;
    g_image = &memory;

    // Unit entry dispatch.  A `switch (ctx.pc)` over several hundred sparse
    // guest addresses compiles to a branch tree, and every outer dispatch pays
    // for it.  When the entries fit a bounded window we emit a dense
    // offset -> contiguous id table instead, so the switch covers 1..N with no
    // holes and lowers to a single jump table: two loads and one indirect jump.
    // The guarded offset/alignment test keeps the accepted PC set identical to
    // the exact comparisons it replaces.
    constexpr std::uint64_t kMaximumDenseSlots = 8192u;
    const bool dense_dispatch = !function.entry_labels.empty() &&
        (static_cast<std::uint64_t>(*function.entry_labels.rbegin() - *function.entry_labels.begin()) / 4u + 1u)
            <= kMaximumDenseSlots;
    const std::uint32_t dense_base = function.entry_labels.empty() ? 0u : *function.entry_labels.begin();
    const std::uint32_t dense_span = function.entry_labels.empty()
        ? 0u
        : (*function.entry_labels.rbegin() - dense_base) + 4u;
    const std::string table_name = "kEntryIds_" + cpp_name;

    if (dense_dispatch) {
        std::map<std::uint32_t, std::uint32_t> id_by_label;
        std::uint32_t next_id = 1u;
        for (const auto label : function.entry_labels) id_by_label[label] = next_id++;

        body << "static const std::uint16_t " << table_name << "[" << (dense_span / 4u) << "] = {";
        for (std::uint32_t offset = 0u; offset < dense_span; offset += 4u) {
            const auto found = id_by_label.find(dense_base + offset);
            if ((offset / 4u) % 32u == 0u) body << "\n   ";
            body << ' ' << (found != id_by_label.end() ? found->second : 0u) << ',';
        }
        body << "\n};\n";

        body << "void " << cpp_name << "_entry(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, AotFastView &aot_mem) {\n"
             << "    std::uint32_t jump_target = 0u;\n"
             << "    bool table_jump = false;\n"
             << "    std::uint32_t local_transfers = 0u;\n"
             << "    std::uint32_t local_pc = ctx.pc;\n"
             << "    std::uint32_t entry_id = direct_entry_id;\n";
        // A direct call enters at the unit's first entry (id 1): straight to
        // it, not through LOCAL_DISPATCH's reload of every register and its
        // switch (block-sampling measurement, test 77: a call's block cost
        // ~250 cycles on the Vita, the dispatch at every entry among it).
        // (PSPRECOMP_FAST_CALLS only: measured slower on the map in test 78,
        // 65.6-65.9 ms a frame against test 76's 63.1-63.9; the extra paths
        // raised register pressure in small hot functions, e.g. 0x089A4520's
        // stack spills went from 3 to 15.)
        if (g_fast_calls && !function.entry_labels.empty())
            body << "    if (entry_id == 1u) goto L_" << psprecomp::hex32(*function.entry_labels.begin()).substr(2) << ";\n";
        body << "LOCAL_DISPATCH:\n"
             << "    {\n"
             << "    if (entry_id == 0u) {\n"
             << "        const std::uint32_t entry_delta = local_pc - " << psprecomp::hex32(dense_base) << "u;\n"
             << "        entry_id = (entry_delta < " << dense_span
             << "u && (entry_delta & 3u) == 0u) ? " << table_name << "[entry_delta >> 2u] : 0u;\n"
             << "    }\n"
             << "    switch (entry_id) {\n";
        for (const auto label : function.entry_labels) {
            body << "    case " << id_by_label[label] << "u: goto L_"
                 << psprecomp::hex32(label).substr(2) << ";\n";
        }
        body << "    default:\n"
             << (g_real_entries ? "        if (local_transfers == 0u) { rt.unlabelled_entry(ctx); return; }\n"
                                : "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n")
             // Local transfers advance local_pc without touching AllegrexContext.
             // Leaving the unit through this default arm hands control back to the
             // outer dispatcher, for which ctx.pc is the only statement of where to
             // resume -- so it must be materialized here.  Without this store the
             // dispatcher re-enters at the unit's original entry PC and executes
             // the wrong code.  local_transfers == 0u needs no store because no
             // local jump has happened yet and ctx.pc is still current.
             << "        else {\n"
             << "            ctx.pc = local_pc;\n"
             // A jump that left the unit (a jump table's case code elsewhere):
             // its target is called through the runtime's table, a tail call, so
             // the callers' native chain stays whole; it ends returning to our
             // caller (ctx.pc = $ra), as it would from the dispatcher. Over the
             // depth limit, unknown, or off, it returns to the dispatcher as before.
             // (Only a jump: a return -- the address in $ra -- stays a return to
             // the caller. Test 198 called returns too, running the caller's
             // rest as a nested call: wrong, and the battle's models vanished.)
             // (Only after a jump the generator recognised as a jump table's
             // (table_jump, is_jump_table_jr), and never to the current $ra.)
             << "            if (rt.tail_chain_on() && table_jump && local_pc != ctx.gpr[31]) (void)rt.invoke_chained_call(ctx, &aot_mem_shared);\n"
             << "        }\n"
             << "        return;\n"
             << "    }\n"
             << "    }\n";
    } else {
        body << "void " << cpp_name << "_entry(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, AotFastView &aot_mem) {\n"
             << "    (void)direct_entry_id;\n"
             << "    std::uint32_t jump_target = 0u;\n"
             << "    bool table_jump = false;\n"
             << "    std::uint32_t local_transfers = 0u;\n"
             << "LOCAL_DISPATCH:\n"
             << "    switch (ctx.pc) {\n";
        for (const auto label : function.entry_labels) {
            body << "    case " << psprecomp::hex32(label) << "u: goto L_"
                 << psprecomp::hex32(label).substr(2) << ";\n";
        }
        body << "    default:\n"
             << (g_real_entries ? "        if (local_transfers == 0u) { rt.unlabelled_entry(ctx); return; }\n"
                                : "        if (local_transfers == 0u) rt.unsupported(ctx.pc, 0u, \"invalid internal function entry\");\n")
             // Local transfers advance local_pc without touching AllegrexContext.
             // Leaving the unit through this default arm hands control back to the
             // outer dispatcher, for which ctx.pc is the only statement of where to
             // resume -- so it must be materialized here.  Without this store the
             // dispatcher re-enters at the unit's original entry PC and executes
             // the wrong code.  local_transfers == 0u needs no store because no
             // local jump has happened yet and ctx.pc is still current.
             << "        else {\n"
             << "            ctx.pc = local_pc;\n"
             // A jump that left the unit (a jump table's case code elsewhere):
             // its target is called through the runtime's table, a tail call, so
             // the callers' native chain stays whole; it ends returning to our
             // caller (ctx.pc = $ra), as it would from the dispatcher. Over the
             // depth limit, unknown, or off, it returns to the dispatcher as before.
             // (Only a jump: a return -- the address in $ra -- stays a return to
             // the caller. Test 198 called returns too, running the caller's
             // rest as a nested call: wrong, and the battle's models vanished.)
             // (Only after a jump the generator recognised as a jump table's
             // (table_jump, is_jump_table_jr), and never to the current $ra.)
             << "            if (rt.tail_chain_on() && table_jump && local_pc != ctx.gpr[31]) (void)rt.invoke_chained_call(ctx, &aot_mem_shared);\n"
             << "        }\n"
             << "        return;\n"
             << "    }\n";
    }

    bool function_profiled = false;
    if (const auto *hot = hot_blocks()) {
        for (const auto label : function.entry_labels)
            if (const auto it = hot->find(label + block_count_slot() * 0x10000000u); it != hot->end() && it->second >= 1000u)
                function_profiled = true;
    }
    for (const auto block_start : function.entry_labels) {
        VfpuPrefixState vfpu_prefixes;
        if (assume_default_vfpu_prefixes) {
            vfpu_prefixes.set_default();
            vfpu_prefixes.trusted = {};  // (assumed, not established: a caller can leave one pending)
        }
        const auto emit_regular = [&](const psprecomp::DecodedInstruction &instruction, std::uint32_t at) {
            static const bool tracking = std::getenv("PSPRECOMP_NO_VFPU_PREFIX_TRACKING") == nullptr;
            if (!tracking) return ::emit_regular(instruction, at);
            return lower_known_vfpu_prefixes(::emit_regular(instruction, at), vfpu_prefixes);
        };
        body << "L_" << psprecomp::hex32(block_start).substr(2) << ":";
        if (function_profiled && !hot_blocks()->contains(block_start + block_count_slot() * 0x10000000u)) body << " PSPRECOMP_COLD_LABEL;";
        body << "\n";
        if (const auto native = native_functions().find(block_start);
            native != native_functions().end() && block_start == function.address)
            body << "    " << native->second << "(ctx, rt);\n    ctx.pc = ctx.gpr[31];\n    return;\n";
        if (block_counts_enabled())
            body << "    ++psprecomp_block_counts[" << block_count_slot() * 0x600000u << "u + (("
                 << psprecomp::hex32(block_start) << "u - 0x08800000u) >> 2u)];\n";
        std::uint32_t pc = block_start;
        while (function.instructions.contains(pc)) {
            if (pc != block_start && function.entry_labels.contains(pc)) {
                body << "    goto L_" << psprecomp::hex32(pc).substr(2) << ";\n";
                break;
            }

            const auto decoded = psprecomp::decode_allegrex(memory.load32(pc));
            if (decoded.has_delay_slot()) {
                const auto slot = psprecomp::decode_allegrex(memory.load32(pc + 4u));
                if (slot.is_control_flow()) {
                    body << "    rt.unsupported(" << psprecomp::hex32(pc + 4u) << "u, "
                         << psprecomp::hex32(slot.word)
                         << "u, \"control flow in delay slot\"); return;\n";
                    break;
                }

                if (is_branch(decoded.kind)) {
                    const std::uint32_t target = pc + 4u + static_cast<std::uint32_t>(
                        static_cast<std::int32_t>(decoded.immediate) * 4);
                    const std::uint32_t fallthrough = pc + 8u;
                    const bool likely_branch = is_likely_branch(decoded.kind);
                    const std::string condition = branch_condition(decoded);
                    if (is_link_branch(decoded.kind)) {
                        body << "    ctx.set_gpr(31, " << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    if (likely_branch) {
                        body << "    if (" << condition << ") {\n"
                             << emit_regular(slot, pc + 4u);
                        emit_target(body, target, function.entry_labels, "        ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, function.unit_indices);
                        body << "    }\n";
                        emit_target(body, fallthrough, function.entry_labels, "    ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, function.unit_indices);
                    } else {
                        body << "    { const bool branch_taken = " << condition << ";\n"
                             << emit_regular(slot, pc + 4u)
                             << "      if (branch_taken) {\n";
                        emit_target(body, target, function.entry_labels, "          ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, function.unit_indices);
                        body << "      }\n";
                        emit_target(body, fallthrough, function.entry_labels, "      ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, function.unit_indices);
                        body << "    }\n";
                    }
                } else if (decoded.kind == psprecomp::OpcodeKind::J ||
                           decoded.kind == psprecomp::OpcodeKind::Jal) {
                    const std::uint32_t target = ((pc + 4u) & 0xF0000000u) | (decoded.target << 2u);
                    if (decoded.kind == psprecomp::OpcodeKind::Jal) {
                        body << "    ctx.set_gpr(31, " << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    body << emit_regular(slot, pc + 4u);
                    // Inline the callee at this jal (exits go on at the return
                    // address) or this tail jump (exits return to the caller's
                    // caller, which is what the tail jump amounts to).
                    const auto emit_inlined = [&](const InlineCode &inline_code, bool tail) {
                        const auto *inlined = &inline_code;
                        const std::string exit_inner =
                            tail ? "{ ctx.pc = " + reg(31) + "; return; }" : "goto L_" + psprecomp::hex32(pc + 8u).substr(2) + ";";
                        // The callee's own instructions, its labels named for
                        // this call site; each `jr $ra` and the end go on at the
                        // return address. Jumps are written `{ if (true) goto }`
                        // so that the lowering keeps the code after them.
                        body << "    // inlined call of " << psprecomp::hex32(target) << "\n";
                        const std::string site = "IL" + std::to_string(g_inlined_sites) + "_";
                                                const auto &code = inlined->code;
                        for (std::size_t k = 0; k < code.size(); ++k) {
                            const auto &[at, d] = code[k];
                            if (inlined->targets.contains(at))
                                body << site << psprecomp::hex32(at).substr(2) << ": ;\n";
                            if (!d.is_control_flow()) {
                                body << emit_regular(d, at);
                                continue;
                            }
                            const auto &slot = code[k + 1u].second;
                            ++k;  // (the delay slot, emitted with its jump)
                            if (d.kind == psprecomp::OpcodeKind::Jr) {
                                body << emit_regular(slot, at + 4u) << "    { if (true) " << exit_inner << " }\n";
                            } else if (d.kind == psprecomp::OpcodeKind::J && inlined->exits.contains(at)) {
                                body << emit_regular(slot, at + 4u) << "    { if (true) " << exit_inner << " }\n";
                            } else if (d.kind == psprecomp::OpcodeKind::J) {
                                const std::uint32_t to = ((at + 4u) & 0xF0000000u) | (d.target << 2u);
                                body << emit_regular(slot, at + 4u) << "    { if (true) goto " << site
                                     << psprecomp::hex32(to).substr(2) << "; }\n";
                            } else {
                                const std::uint32_t to = at + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(d.immediate) * 4);
                                const std::string label = site + psprecomp::hex32(to).substr(2);
                                if (is_likely_branch(d.kind))
                                    body << "    if (" << branch_condition(d) << ") {\n" << emit_regular(slot, at + 4u)
                                         << "      goto " << label << ";\n    }\n";
                                else
                                    body << "    { const bool branch_taken = " << branch_condition(d) << ";\n"
                                         << emit_regular(slot, at + 4u) << "      if (branch_taken) goto " << label << "; }\n";
                            }
                        }
                        if (tail) body << "    ctx.pc = " << reg(31) << ";\n    return;\n";
                        else body << "    " << exit_inner << "\n";
                        ++g_inlined_sites;
                        g_inlined_targets.insert(target);
                    };
                    const bool inline_ok = !function.entry_labels.contains(target) &&
                                           (function.import_stubs == nullptr || !function.import_stubs->contains(target)) &&
                                           !g_dispatch_calls.contains(target) && !native_functions().contains(target) &&
                                           function_unit_of(target).has_value();
                    if (decoded.kind == psprecomp::OpcodeKind::J) {
                        if (const auto inlined = inline_ok && !is_return_only(target) ? inlinable(target) : std::nullopt)
                            emit_inlined(*inlined, true);
                        else
                            emit_target(body, target, function.entry_labels, "    ", function.executable_base, function.unit_span_bytes, function.direct_entry_ids, function.import_stubs, function.unit_indices);
                    } else if (const auto inlined = inline_ok && function.entry_labels.contains(pc + 8u) ? inlinable(target) : std::nullopt) {
                        emit_inlined(*inlined, false);
                    } else if (!function.entry_labels.contains(target) &&
                               (function.import_stubs == nullptr || !function.import_stubs->contains(target)) &&
                               !g_dispatch_calls.contains(target) && is_return_only(target)) {
                        // A call that only returns: $ra and the delay slot have
                        // run; carry on at the return address.
                        const std::uint32_t return_pc = pc + 8u;
                        if (function.entry_labels.contains(return_pc))
                            body << "    goto L_" << psprecomp::hex32(return_pc).substr(2) << ";\n";
                        else
                            body << "    ctx.pc = " << psprecomp::hex32(return_pc) << "u;\n    return;\n";
                    } else if (function.entry_labels.contains(target) &&
                               (function.import_stubs == nullptr || !function.import_stubs->contains(target)) &&
                               !g_dispatch_calls.contains(target)) {
                        // Fixed same-unit JAL: the destination is already a C++
                        // label. Going through ctx.pc + LOCAL_DISPATCH needlessly
                        // re-decodes a dense entry id and burns the local-transfer
                        // counter. The delay slot and $ra write have already run.
                        body << "    goto L_" << psprecomp::hex32(target).substr(2) << ";\n";
                    } else {
                        // Cross-unit call. PSP import stubs are deliberate outer-
                        // dispatcher boundaries; do not pay a guaranteed-failing
                        // generated-unit chain attempt before reaching them.
                        const std::uint32_t return_pc = pc + 8u;
                        const bool target_is_import = function.import_stubs != nullptr &&
                            function.import_stubs->contains(target);
                        if (target_is_import) {
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n"
                                 << "    return;\n";
                            break;
                        }
                        // Otherwise run the callee inline and resume locally only
                        // if it came back to our return address.
                        // A --dispatch-call target takes the runtime's lookup, never a
                        // direct unit chain.
                        const std::optional<std::uint32_t> function_unit =
                            g_function_units ? function_unit_of(target) : std::nullopt;
                        const bool direct_unit = !g_dispatch_calls.contains(target) &&
                            (g_function_units ? function_unit.has_value() :
                            function.unit_span_bytes != 0u &&
                            target >= function.executable_base &&
                            (function.unit_indices == nullptr || function.unit_indices->contains(
                                (target - function.executable_base) / function.unit_span_bytes)));
                        const std::uint32_t target_unit = !direct_unit ? 0u : g_function_units ? *function_unit
                            : (target - function.executable_base) / function.unit_span_bytes;
                        if (!direct_unit)
                            body << "    ctx.pc = " << psprecomp::hex32(target) << "u;\n";
                        if (function.entry_labels.contains(return_pc)) {
                            body << "    if (";
                            if (direct_unit)
                                body << direct_unit_chain_expression(target_unit, target, function.direct_entry_ids);
                            else
                                body << "rt.invoke_chained_call(ctx, &aot_mem)";
                            body << " && ctx.pc == " << psprecomp::hex32(return_pc)
                                 << "u) goto L_" << psprecomp::hex32(return_pc).substr(2) << ";\n";
                        } else {
                            if (direct_unit)
                                body << "    (void)" << direct_unit_chain_expression(target_unit, target, function.direct_entry_ids) << ";\n";
                            else
                                body << "    (void)rt.invoke_chained_call(ctx, &aot_mem);\n";
                        }
                        body << "    return;\n";
                    }
                } else {
                    const std::uint32_t link = decoded.rd == 0u ? 31u : decoded.rd;
                    body << "    jump_target = " << reg(decoded.rs) << ";\n";
                    if (decoded.kind == psprecomp::OpcodeKind::Jalr) {
                        body << "    ctx.set_gpr(" << link << ", " << psprecomp::hex32(pc + 8u) << "u);\n";
                    }
                    body << emit_regular(slot, pc + 4u);
                    if (decoded.kind == psprecomp::OpcodeKind::Jalr) {
                        // Indirect call: same bounded chaining as a direct one.
                        // The runtime rejects import wrappers, so a JALR into
                        // the kernel still leaves through the dispatcher.
                        const std::uint32_t return_pc = pc + 8u;
                        body << "    ctx.pc = jump_target;\n";
                        if (function.entry_labels.contains(return_pc)) {
                            body << "    if (rt.invoke_chained_call(ctx, &aot_mem) && ctx.pc == "
                                 << psprecomp::hex32(return_pc) << "u) goto L_"
                                 << psprecomp::hex32(return_pc).substr(2) << ";\n";
                        } else {
                            body << "    (void)rt.invoke_chained_call(ctx, &aot_mem);\n";
                        }
                        body << "    return;\n";
                    } else {
                        // Plain JR, including `jr $ra`.  A return that lands in
                        // this unit continues locally; otherwise the chained
                        // caller one frame up recognizes its return address.
                        // A target outside this unit's entries (a return to the
                        // caller, nearly always) leaves at once: LOCAL_DISPATCH
                        // would reload every register and find no entry, then
                        // do the same. Test 77 measured returns at ~227 cycles
                        // each, 30% of the map's game code time.
                        const bool table = is_jump_table_jr(memory, pc);
                        if (dense_dispatch && g_fast_calls)
                            body << "    if (jump_target - " << psprecomp::hex32(dense_base) << "u >= " << dense_span
                                 << "u) { ctx.pc = jump_target; "
                                 << (table ? "if (rt.tail_chain_on()) (void)rt.invoke_chained_call(ctx, &aot_mem); " : "")
                                 << "return; }\n";
                        body << "    table_jump = " << (table ? "true" : "false") << ";\n";
                        body << "    local_pc = jump_target;\n"
                             << "    if (++local_transfers < 2048u) { entry_id = 0u; goto LOCAL_DISPATCH; }\n"
                             << "    ctx.pc = jump_target;\n"
                             << "    return;\n";
                    }
                }
                break;
            }

            if (decoded.kind == psprecomp::OpcodeKind::Syscall ||
                decoded.kind == psprecomp::OpcodeKind::Vfpu ||
                decoded.kind == psprecomp::OpcodeKind::Unsupported) {
                body << "    rt.unsupported(" << psprecomp::hex32(pc) << "u, "
                     << psprecomp::hex32(decoded.word) << "u, \""
                     << cpp_escape(decoded.mnemonic) << " not lowered yet\"); return;\n";
                break;
            }

            body << emit_regular(decoded, pc);
            const std::uint32_t next = pc + 4u;
            if (!function.instructions.contains(next)) {
                body << "    ctx.pc = " << psprecomp::hex32(next) << "u; return;\n";
                break;
            }
            if (function.entry_labels.contains(next)) {
                body << "    goto L_" << psprecomp::hex32(next).substr(2) << ";\n";
                break;
            }
            pc = next;
        }
        if (assume_default_vfpu_prefixes && !vfpu_prefixes.all_default() && vfpu_prefixes_consistent != nullptr)
            *vfpu_prefixes_consistent = false;
    }
    body << "}\n\n";
    body << "void " << cpp_name << "(CorpusRuntime &rt, AllegrexContext &ctx) {\n"
         << "    auto aot_mem = rt.memory().aot_fast_view();\n"
         << "    " << cpp_name << "_entry(rt, ctx, 0u, aot_mem);\n}\n\n";
    return body.str();
}

// The import slot a prefixed corpus's wrappers pass. Slots index the
// runtime's cache of the executable's import bindings; a corpus loaded at run
// time with imports of its own (a module recompiled as an overlay library)
// would otherwise reuse the executable's binding for the same index.
// Runtime::invoke_import_cached looks this slot up by name on every call.
constexpr std::uint32_t kUncachedImportSlot = 0xFFFFFFFFu;

void write_import_wrappers(std::ostream &out, const std::vector<psprecomp::PspImport> &imports) {
    const bool own_slots = g_symbol_prefix == "recomp";
    for (std::size_t i = 0; i < imports.size(); ++i) {
        const std::string slot = own_slots ? std::to_string(i) + "u" : psprecomp::hex32(kUncachedImportSlot) + "u";
        out << "static void import_" << i << "(CorpusRuntime &rt, AllegrexContext &ctx) {\n"
            << "    const RuntimeExecutionContextToken caller_context = rt.capture_execution_context();\n"
            << "    const std::uint32_t import_pc = ctx.pc;\n"
            << "    const std::uint32_t return_address = ctx.gpr[31];\n"
            << "    rt.invoke_import_cached(" << slot << ", \"" << cpp_escape(imports[i].library) << "\", "
            << psprecomp::hex32(imports[i].nid) << "u, ctx);\n"
            << "    if (!rt.stopped() && rt.execution_context_matches(caller_context) &&\n"
            << "        ctx.pc == import_pc) ctx.pc = return_address;\n"
            << "}\n\n";
    }
}

int generate_manual(const std::filesystem::path &elf_path,
                    const std::filesystem::path &csv_path,
                    const std::filesystem::path &output_path) {
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    auto functions = load_functions(csv_path);
    const std::uint32_t load_base = psprecomp::kDefaultPspUserLoadBase;
    if (elf.is_psp_prx()) {
        for (auto &function : functions) if (function.address < load_base) function.address += load_base;
    }

    psprecomp::GuestMemory memory(elf.required_ram_size(load_base));
    (void)elf.load_and_relocate(memory, load_base);
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);

    std::ofstream out(output_path);
    if (!out) throw psprecomp::Error("Cannot create generated source");
    out << "#include \"psprecomp/corpus_abi.hpp\"\n#include <atomic>\n#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n\nnamespace psprecomp {\n";

    std::vector<GeneratedFunctionInput> generated;
    for (const auto &function : functions) {
        GeneratedFunctionInput input{function.name, function.address, {}, {}};
        const std::uint32_t end = function.address + function.size;
        for (std::uint32_t pc = function.address; pc < end;) {
            input.instructions.insert(pc);
            input.entry_labels.insert(pc);
            const auto decoded = psprecomp::decode_allegrex(memory.load32(pc));
            pc += decoded.has_delay_slot() ? 8u : 4u;
        }
        const std::string function_source = emit_function_source(input, memory, safe_name(input.name, input.address));
        out << function_source;
        generated.push_back(std::move(input));
    }

    write_import_wrappers(out, imports);
    out << "void register_generated_functions(CorpusRuntime &runtime) {\n";
    for (const auto &function : generated) {
        const auto cpp_name = safe_name(function.name, function.address);
        for (const auto label : function.entry_labels) {
            out << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &"
                << cpp_name << ", \"" << cpp_escape(function.name) << "\");\n";
        }
    }
    for (std::size_t i = 0; i < imports.size(); ++i) {
        out << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
            << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
            << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    out << "}\n} // namespace psprecomp\n";
    std::cout << "Generated " << functions.size() << " manual functions, " << imports.size()
              << " import wrappers into " << output_path.string() << "\n";
    return 0;
}


// The generated corpus uses architectural register numbers known
// at code-generation time.  Keeping those writes behind AllegrexContext::set_gpr()
// leaves a call/branch-shaped abstraction at more than half a million static
// sites.  MSVC cannot reliably inline a tiny helper into the enormous AOT unit
// functions even under LTCG, so lower constant writes in the emitted source:
//   ctx.set_gpr(8, expr) -> ctx.gpr[8] = (expr)
//   ctx.set_gpr(0, expr) -> (void)(expr)
// The second form preserves source/memory evaluation (including any guest
// fault/side effect) while discarding only the architectural write to $zero.
// This pass is deliberately limited to --auto output; manual fixtures retain the
// readable helper form used by their source-level tests.
// Units that run an extra instruction declare the one function they call,
// instead of every unit including extra_instructions.hpp: a unit's text then
// changes only when it uses one.
std::string extra_instruction_declaration(const std::string &source) {
    // Extra instructions are a member of CorpusRuntime (corpus_abi.hpp), so a
    // unit that runs one needs no declaration of its own.
    (void)source;
    return {};
}

std::string lower_constant_gpr_writes(std::string text) {
    constexpr std::string_view needle = "ctx.set_gpr(";
    std::size_t search = 0u;
    while ((search = text.find(needle, search)) != std::string::npos) {
        const std::size_t open = search + needle.size() - 1u;
        std::size_t cursor = open + 1u;
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        const std::size_t index_begin = cursor;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor == index_begin) { search += needle.size(); continue; }
        const std::uint32_t index = static_cast<std::uint32_t>(
            std::strtoul(text.substr(index_begin, cursor - index_begin).c_str(), nullptr, 10));
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor >= text.size() || text[cursor] != ',') { search += needle.size(); continue; }
        const std::size_t expression_begin = cursor + 1u;

        int paren_depth = 1;
        bool in_string = false;
        bool in_char = false;
        bool escaped = false;
        std::size_t close = std::string::npos;
        for (cursor = expression_begin; cursor < text.size(); ++cursor) {
            const char ch = text[cursor];
            if (escaped) { escaped = false; continue; }
            if ((in_string || in_char) && ch == '\\') { escaped = true; continue; }
            if (!in_char && ch == '"') { in_string = !in_string; continue; }
            if (!in_string && ch == '\'') { in_char = !in_char; continue; }
            if (in_string || in_char) continue;
            if (ch == '(') ++paren_depth;
            else if (ch == ')' && --paren_depth == 0) { close = cursor; break; }
        }
        if (close == std::string::npos) { search += needle.size(); continue; }

        std::size_t first = expression_begin;
        std::size_t last = close;
        while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) --last;
        const std::string expression = text.substr(first, last - first);
        std::string replacement;
        if (index == 0u) {
            replacement = "(void)(" + expression + ")";
        } else if (index < 32u) {
            replacement = "ctx.gpr[" + std::to_string(index) + "] = (" + expression + ")";
        } else {
            // Defensive fallback.  Automatic Allegrex decoding should never emit
            // an out-of-range architectural GPR, but preserve validation if it does.
            search = close + 1u;
            continue;
        }
        text.replace(search, close - search + 1u, replacement);
        search += replacement.size();
    }
    return text;
}

// Replaces each match of `pattern` in `text` with on_match(match). Every
// pattern of the lowering passes below starts with fixed text, `literal`, and
// never runs past the end of its line, so the pattern is tried only where the
// literal starts, anchored there (match_continuous) and up to the line's end.
// The result is the same as std::regex_replace's over the whole unit, which
// tries a match at each of its ~650,000 positions: libc++'s engine
// (llvm-mingw, macOS) took about six seconds a unit for these passes that way.
template <typename OnMatch>
std::string rewrite_matches(const std::string &text, std::string_view literal, const std::regex &pattern,
                            OnMatch on_match) {
    std::string result;
    result.reserve(text.size() + text.size() / 8u);
    std::size_t copied = 0u;
    std::size_t search = 0u;
    for (std::size_t hit; (hit = text.find(literal, search)) != std::string::npos;) {
        const std::size_t newline = text.find('\n', hit);
        const auto line_end = text.cbegin() + static_cast<std::ptrdiff_t>(newline == std::string::npos ? text.size() : newline);
        std::smatch match;
        if (std::regex_search(text.cbegin() + static_cast<std::ptrdiff_t>(hit), line_end, match, pattern,
                              std::regex_constants::match_continuous)) {
            result.append(text, copied, hit - copied);
            result += on_match(match);
            copied = search = hit + static_cast<std::size_t>(match.length(0));
        } else {
            search = hit + 1u;
        }
    }
    result.append(text, copied, std::string::npos);
    return result;
}

std::string regex_replace_anchored(const std::string &text, std::string_view literal, const std::regex &pattern,
                                const char *format) {
    return rewrite_matches(text, literal, pattern, [&](const std::smatch &match) { return match.format(format); });
}

// ---- PSPRECOMP_GPR_LOCALS: guest GPRs as C++ locals -------------------------
//
// Every ctx.gpr[N] in a unit's entry function becomes a local gN, so the host
// compiler can keep guest registers in host registers instead of reloading
// them from AllegrexContext around every guest memory access (the host byte
// pointer behind aot_mem may alias ctx, so it never could).
//
// ctx stays authoritative at every point where something else can see it:
//   * before a runtime call, a ctx method that reads GPRs, or a return, the
//     locals written since ctx was last in step ("dirty") are stored back;
//   * after a call that comes back here, every local is reloaded (the
//     compiler drops reloads nobody reads).
// Which locals are dirty is a forward dataflow over the function's labels and
// gotos, so a store-back only writes the registers that changed.
bool g_gpr_locals = false;
// PSPRECOMP_GPR_LOCALS=block: every label is a sync point (locals live within
// one block only).  Any other value: locals live across the whole function.
bool g_gpr_locals_block = false;
// PSPRECOMP_FUNCTION_LOCALS=addr,addr,...: these functions (and their leaf
// copies) keep guest registers in locals across ALL their blocks (the
// whole-function data flow: stored back only at calls, exits, syncs and the
// dispatcher) while the rest of the game stays in block mode. A function is
// matched by a listed address among its labels.
std::set<std::uint32_t> g_function_locals;
// PSPRECOMP_FUNCTION_LOCALS=@all: every function body kept whole in locals.
bool g_function_locals_all = false;
// PSPRECOMP_REGISTER_SUMMARIES=<file> (tools/register_summaries.py): for each
// address a function can be called at, the GPRs it and its callees may read
// and may write. A call to a function with a summary (in a body kept whole in
// locals) stores only the dirty registers it may read and, when it returns to
// its return address, reloads only those it may write (docs/GENERATOR2.md).
std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> g_register_summaries;
std::size_t g_summary_calls = 0u;
// The entry stubs: in a body kept whole in locals, each case of the dispatch
// reloads the locals itself just before it jumps to its label, so that no
// value loaded at the top is live into every label (docs/GENERATOR2.md).
std::size_t g_entry_stub_bodies = 0u;
std::size_t g_function_locals_lowered = 0u;
// PSPRECOMP_SELF_LOOPS (block mode): a block that jumps back to its own label
// keeps its registers in locals across that jump (no store and reload of the
// whole register file each iteration) while CorpusRuntime::fast_loops_ is on.
bool g_self_loops = false;
// PSPRECOMP_LOOP_LOCALS=always: loop regions with no run-time switch. Every
// jump within a region takes the fast path (no fast_loops_ check, no slow
// path compiled beside it) and every way out stores the whole loop-carried
// set. Test 75's switchable code ran its slow path 17 ms a frame slower than
// plain block mode on the map, though it stored no more: compiling both paths
// into one function cost more than the stores. This is the fast path alone.
bool g_loops_always = false;
// What the loop-region analysis found over the whole run, for the summary and
// auto_codegen_report.json: how many regions, and the most rounds the fixed
// point of any function needed (the bound it is checked against is far above).
struct LoopRegionStats {
    std::size_t regions{};
    std::size_t region_segments{};
    std::size_t max_rounds{};
};
LoopRegionStats g_loop_stats;


// PSPRECOMP_GPR_LOCALS=view: only the private memory-view copy, GPRs stay in ctx.
bool g_gpr_locals_view_only = false;
// PSPRECOMP_GPR_LOCALS=abi: as "function", but a guest call that returns to
// its return address is trusted to follow the MIPS calling convention: s0-s7,
// gp, sp and fp come back unchanged, so their locals are not reloaded.
// PSPRECOMP_GPR_LOCALS_CHECK=1 makes every such return verify that instead.
bool g_gpr_locals_abi = false;
bool g_gpr_locals_check = false;
// PSPRECOMP_FPR_LOCALS=1 (with PSPRECOMP_GPR_LOCALS): the FPU registers are
// locals too (fr0..fr31), stored back and reloaded where the GPRs are. All of
// them are reloaded after a call: no callee-saved set is assumed.
bool g_fpr_locals = false;
// PSPRECOMP_VFPU_LOCALS=1 (with PSPRECOMP_FPR_LOCALS): the VFPU registers a
// function names are locals too (vf0..vf127, one per float of ctx.vfpu).
// Before that pass, lower_vfpu_elements turns the compile-time lane accessors
// into plain ctx.vfpu[K] element accesses, and tags each VFPU method call
// with the elements it may touch and write: those are stored back before it
// and reloaded after it (the methods are inlined, so the compiler forwards
// the reloads). Any other VFPU call stores back and reloads all of them.
bool g_vfpu_locals = false;
// PSPRECOMP_VFPU_LOCALS_FUNCTIONS=addr,...: the same, for these functions only
// (matched by a label at a listed address): their body gets the matrix-block
// and lane-to-element passes and their VFPU registers become locals; every
// other function is lowered as without it.
std::set<std::uint32_t> g_vfpu_local_functions;
// PSPRECOMP_VFPU_SYNC_ALL=1: in those functions every VFPU method call stores
// back and reloads all of the function's VFPU locals, instead of what its tag
// names. (Not needed: 0x08867FEC's wrong value, first blamed on the tags, was
// a sync below an inlined callee's forward jump marking locals clean; the tags
// now name whole source matrices, which covers swizzles. Measured cost of
// reloading everything: up to 4,800 element reloads in one function.)
bool g_vfpu_sync_all = false;
const bool g_vfpu_sync_all_wanted = std::getenv("PSPRECOMP_VFPU_SYNC_ALL") != nullptr;
std::size_t g_vfpu_locals_lowered = 0u;

// PSPRECOMP_HOOKS_FILE: host code the generator puts at a guest label, so a
// port's hand-written replacement survives regeneration (docs/generator-hooks.md).
// The file is a list of sections:
//
//   [hook 0x089B1B30]
//   kind = replace          ; or observe
//   resume = 0x089B1BA8     ; replace only: where a result of 1 continues
//   include = d012_map_record.hpp
//   guard = <C++ condition>  ; checked first, with registers wherever they are
//   call = <C++ expression>
//   installed = <C++ expression>  ; optional, run once at start-up
//   corpus = recomp         ; optional: the --prefix of the corpus it is for
//
// An observe hook only runs `call` (it may read registers through
// PSPRECOMP_HOOK_GPR(n), never write them). A replace hook first stores every
// register local back to ctx, so the call sees and may change the complete
// guest state; its int result is 0 to go on with the generated code (the
// locals are reloaded), 1 to continue at `resume` and 2 to return (ctx.pc
// set by the call). Either kind is placed just after the label's reload and,
// in a loop region, its fast entry, so it runs however the label is reached.
struct Hook {
    std::uint32_t address{};
    bool replace{};
    std::optional<std::uint32_t> resume;
    std::vector<std::string> includes;
    std::string guard;
    std::string call;
    std::string installed;
    std::string corpus = "recomp";  // the main executable's prefix
};
std::vector<Hook> g_hooks;
std::size_t g_hooks_inserted = 0u;

std::vector<Hook> load_hooks(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in) throw psprecomp::Error("Cannot open PSPRECOMP_HOOKS_FILE: " + path.string());
    std::vector<Hook> hooks;
    std::string line;
    std::size_t number = 0u;
    const auto fail = [&](const std::string &why) {
        throw psprecomp::Error(path.string() + ":" + std::to_string(number) + ": " + why);
    };
    const auto trim = [](std::string text) {
        const auto first = text.find_first_not_of(" \t\r");
        if (first == std::string::npos) return std::string();
        return text.substr(first, text.find_last_not_of(" \t\r") - first + 1u);
    };
    std::set<std::string> kinds;
    while (std::getline(in, line)) {
        ++number;
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line.front() == '[') {
            if (!line.starts_with("[hook ") || line.back() != ']') fail("expected [hook 0xADDRESS]");
            hooks.push_back({});
            hooks.back().address = parse_hex(trim(line.substr(6u, line.size() - 7u)));
            kinds.clear();
            continue;
        }
        if (hooks.empty()) fail("a setting before the first [hook] section");
        const auto equals = line.find('=');
        if (equals == std::string::npos) fail("expected key = value");
        const std::string key = trim(line.substr(0u, equals)), value = trim(line.substr(equals + 1u));
        Hook &hook = hooks.back();
        if (key != "include" && !kinds.insert(key).second) fail("'" + key + "' given twice");
        if (key == "kind") {
            if (value != "replace" && value != "observe") fail("kind is replace or observe");
            hook.replace = value == "replace";
        } else if (key == "resume") {
            hook.resume = parse_hex(value);
        } else if (key == "include") {
            hook.includes.push_back(value);
        } else if (key == "guard") {
            hook.guard = value;
        } else if (key == "call") {
            hook.call = value;
        } else if (key == "installed") {
            hook.installed = value;
        } else if (key == "corpus") {
            hook.corpus = value;
        } else {
            fail("unknown key '" + key + "'");
        }
    }
    for (const Hook &hook : hooks) {
        const std::string where = "hook " + psprecomp::hex32(hook.address) + ": ";
        if (hook.call.empty()) throw psprecomp::Error(where + "no call");
        if (hook.guard.empty()) throw psprecomp::Error(where + "no guard (write guard = true for always)");
        if (hook.resume && !hook.replace) throw psprecomp::Error(where + "resume is for replace hooks");
    }
    // Only the hooks for the corpus being generated (an overlay's run with the
    // same file leaves the main executable's alone).
    std::erase_if(hooks, [](const Hook &hook) { return hook.corpus != g_symbol_prefix; });
    return hooks;
}

std::string hook_label(std::uint32_t address) {
    std::ostringstream text;
    text << "L_" << std::uppercase << std::hex << std::setw(8) << std::setfill('0') << address;
    return text.str();
}

// The statement placed after the hooked label's line. vita/apply_hot_natives.py
// writes the same text into a corpus generated before hooks existed: change
// both together.
std::string hook_statement(const Hook &hook) {
    std::string store, reload;
    if (g_gpr_locals) {
        for (int i = 1; i < 32; ++i) store += "ctx.gpr[" + std::to_string(i) + "] = g" + std::to_string(i) + "; ";
        if (g_fpr_locals)
            for (int i = 0; i < 32; ++i) store += "ctx.fpr[" + std::to_string(i) + "] = fr" + std::to_string(i) + "; ";
        reload = " PSPRECOMP_RELOAD_GPRS();";
    }
    std::string text = "    /* hook " + psprecomp::hex32(hook.address) + (hook.replace ? " replace" : " observe") +
                       " */ if (" + hook.guard + ") { ";
    // (With whole-function locals, ctx may lag the locals at a label and a
    // label does not reload: an observing hook stores them first, and a
    // replacing one reloads before it resumes at a label. Both are redundant
    // but harmless in block mode.)
    if (!hook.replace) return text + store + hook.call + "; }\n";
    text += store + "const int hook_result = " + hook.call + "; ";
    if (hook.resume) text += "if (hook_result == 1) {" + reload + " goto " + hook_label(*hook.resume) + "; } ";
    return text + "if (hook_result == 2) return;" + reload + " }\n";
}

// Puts each hook after every line that defines its label in `source` (one
// unit's lowered code). Returns the hooks used, by index into g_hooks.
std::set<std::size_t> insert_hooks(std::string &source) {
    std::set<std::size_t> used;
    if (g_hooks.empty()) return used;
    std::map<std::string, std::vector<std::size_t>> by_label;
    for (std::size_t i = 0; i < g_hooks.size(); ++i) by_label[hook_label(g_hooks[i].address)].push_back(i);
    std::vector<std::string> lines;
    {
        std::istringstream in(source);
        for (std::string line; std::getline(in, line);) lines.push_back(line);
    }
    std::string out;
    out.reserve(source.size() + 1024u);
    for (std::size_t n = 0; n < lines.size(); ++n) {
        out += lines[n];
        out += '\n';
        if (!lines[n].starts_with("L_") || lines[n].size() < 11u || lines[n][10] != ':') continue;
        const auto found = by_label.find(lines[n].substr(0u, 10u));
        if (found == by_label.end()) continue;
        // The function around the label: from its signature to its closing
        // brace, where a replace hook's resume label has to be.
        std::size_t begin = n, end = n;
        while (begin > 0u && !(lines[begin].starts_with("void ") || lines[begin].starts_with("static "))) --begin;
        while (end < lines.size() && lines[end] != "}") ++end;
        for (const std::size_t index : found->second) {
            const Hook &hook = g_hooks[index];
            if (hook.resume) {
                const std::string resume = hook_label(*hook.resume) + ":";
                bool present = false;
                for (std::size_t k = begin; k < end && !present; ++k) present = lines[k].starts_with(resume);
                if (!present)
                    throw psprecomp::Error("hook " + psprecomp::hex32(hook.address) + ": its resume label " +
                                           psprecomp::hex32(*hook.resume) + " is not in the same function");
            }
            out += hook_statement(hook);
            used.insert(index);
            ++g_hooks_inserted;
        }
    }
    if (!source.ends_with('\n')) out.pop_back();
    source = std::move(out);
    return used;
}

namespace gpr_locals {

// bits 0-31 the GPRs, 32-63 the FPRs, 64-191 the VFPU floats
using Mask = std::bitset<192>;
constexpr std::size_t kVfpuBit = 64u;

bool is_label_line(const std::string &full, std::string *name) {
    static const std::string cold = " PSPRECOMP_COLD_LABEL;";
    const std::string line = full.ends_with(cold) ? full.substr(0, full.size() - cold.size()) : full;
    if (line.size() < 3u || line.back() != ':' || line.find(' ') != std::string::npos) return false;
    if (name) *name = line.substr(0, line.size() - 1u);
    return true;
}

std::string trim(const std::string &s) {
    const auto b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return {};
    const auto e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1u);
}

// Lines that hand ctx to code outside this function, or call a ctx method that
// reads or writes GPRs.
bool is_sync(const std::string &line) {
    return line.find("rt.") != std::string::npos || line.find("(ctx,") != std::string::npos ||
           line.find("(ctx)") != std::string::npos || line.find("ctx.execute_signed_") != std::string::npos;
}

Mask writes_of(const std::string &line) {
    Mask mask;
    std::size_t at = 0u;
    while ((at = line.find("ctx.gpr[", at)) != std::string::npos) {
        std::size_t cursor = at + 8u;
        std::uint32_t index = 0u;
        while (cursor < line.size() && std::isdigit(static_cast<unsigned char>(line[cursor])))
            index = index * 10u + static_cast<std::uint32_t>(line[cursor++] - '0');
        if (line.compare(cursor, 4u, "] = ") == 0) mask.set(index & 31u);
        at = cursor;
    }
    at = 0u;
    while (g_fpr_locals && (at = line.find("ctx.fpr[", at)) != std::string::npos) {
        std::size_t cursor = at + 8u;
        std::uint32_t index = 0u;
        while (cursor < line.size() && std::isdigit(static_cast<unsigned char>(line[cursor])))
            index = index * 10u + static_cast<std::uint32_t>(line[cursor++] - '0');
        if (line.compare(cursor, 4u, "] = ") == 0) mask.set(32u + (index & 31u));
        at = cursor;
    }
    at = 0u;
    while (g_vfpu_locals && (at = line.find("ctx.vfpu[", at)) != std::string::npos) {
        std::size_t cursor = at + 9u;
        std::uint32_t index = 0u;
        while (cursor < line.size() && std::isdigit(static_cast<unsigned char>(line[cursor])))
            index = index * 10u + static_cast<std::uint32_t>(line[cursor++] - '0');
        if (line.compare(cursor, 4u, "] = ") == 0) mask.set(kVfpuBit + (index & 127u));
        at = cursor;
    }
    return mask;
}

std::vector<std::string> goto_targets(const std::string &line) {
    std::vector<std::string> out;
    std::size_t at = 0u;
    while ((at = line.find("goto ", at)) != std::string::npos) {
        std::size_t cursor = at + 5u;
        const std::size_t begin = cursor;
        while (cursor < line.size() && (std::isalnum(static_cast<unsigned char>(line[cursor])) || line[cursor] == '_')) ++cursor;
        out.push_back(line.substr(begin, cursor - begin));
        at = cursor;
    }
    return out;
}

// A statement after which control never reaches the next line.
bool is_unconditional_exit(const std::string &line) {
    const std::string t = trim(line);
    if (t.empty()) return false;
    if (t.rfind("if ", 0u) == 0u || t.rfind("if(", 0u) == 0u || t.rfind("else", 0u) == 0u ||
        t.rfind("case ", 0u) == 0u || t.front() == '{' || t.front() == '}')
        return false;
    return t.ends_with("return;") || (t.rfind("goto ", 0u) == 0u && t.ends_with(";"));
}

bool is_chain_if(const std::string &t) {
    return t.rfind("if (", 0u) == 0u && t.ends_with(";") && t.find(" && ctx.pc == ") != std::string::npos &&
           t.find("return;") == std::string::npos;
}

// The summary of the function a chain-if line calls directly, as Masks (GPR
// bits from the summary; every FPR and VFPU bit, which have no summary), in a
// body kept whole in locals; none for anything else.
std::optional<std::pair<Mask, Mask>> call_summary(const std::string &line) {
    if (g_register_summaries.empty() || g_gpr_locals_block || g_gpr_locals_abi) return std::nullopt;
    const std::string t = trim(line);
    if (!is_chain_if(t)) return std::nullopt;
    static const std::regex direct(R"(invoke_function_direct<&[A-Za-z0-9_]+_entry, [0-9]+u, 0x([0-9A-F]{8})u>\()");
    std::smatch m;
    if (!std::regex_search(t, m, direct)) return std::nullopt;
    const auto found = g_register_summaries.find(static_cast<std::uint32_t>(std::stoul(m[1].str(), nullptr, 16)));
    if (found == g_register_summaries.end()) return std::nullopt;
    Mask reads, writes;
    for (std::uint32_t i = 1u; i < 32u; ++i) {
        if ((found->second.first >> i) & 1u) reads.set(i);
        if ((found->second.second >> i) & 1u) writes.set(i);
    }
    for (std::uint32_t i = 32u; i < reads.size(); ++i) {
        reads.set(i);
        writes.set(i);
    }
    return std::make_pair(reads, writes);
}

// After a sync line at brace depth `depth_before` (relative to its label),
// is ctx in step with the locals on every path that reaches the next line?
// Only when the line runs unconditionally: a call nested in an if-block (or
// in an if-condition that also returns) leaves the other path dirty.
bool sync_clears(const std::string &line, int depth_before) {
    if (depth_before != 0) return false;
    const std::string t = trim(line);
    if (is_chain_if(t)) return true;
    return !(t.rfind("if ", 0u) == 0u || t.rfind("if(", 0u) == 0u || t.rfind("else", 0u) == 0u);
}

std::string spill(Mask dirty) {
    std::string out;
    for (std::uint32_t i = 0u; i < 32u; ++i)
        if (dirty.test(i)) out += "ctx.gpr[" + std::to_string(i) + "] = g" + std::to_string(i) + "; ";
    for (std::uint32_t i = 0u; i < 32u; ++i)
        if (dirty.test(32u + i)) out += "ctx.fpr[" + std::to_string(i) + "] = fr" + std::to_string(i) + "; ";
    for (std::uint32_t i = 0u; i < 128u; ++i)
        if (dirty.test(kVfpuBit + i)) out += "ctx.vfpu[" + std::to_string(i) + "] = vf" + std::to_string(i) + "; ";
    return out;
}

std::string rename(const std::string &line) {
    static const std::regex pattern(R"(ctx\.gpr\[([0-9]+)\])");
    std::string renamed = std::regex_replace(line, pattern, "g$1");
    if (g_fpr_locals) {
        static const std::regex fpr_pattern(R"(ctx\.fpr\[([0-9]+)\])");
        renamed = std::regex_replace(renamed, fpr_pattern, "fr$1");
    }
    if (g_vfpu_locals && renamed.find("ctx.vfpu[") != std::string::npos) {
        static const std::regex vfpu_pattern(R"(ctx\.vfpu\[([0-9]+)\])");
        renamed = std::regex_replace(renamed, vfpu_pattern, "vf$1");
    }
    return renamed;
}

std::string replace_returns(const std::string &line, const std::string &spill_text) {
    if (spill_text.empty()) return line;
    std::string out;
    std::size_t at = 0u, last = 0u;
    while ((at = line.find("return;", at)) != std::string::npos) {
        out += line.substr(last, at - last) + "{ " + spill_text + "return; }";
        at += 7u;
        last = at;
    }
    return out + line.substr(last);
}

// A VFPU method line tagged by lower_vfpu_elements: "/*vfsync T:a,b W:c*/" or
// "/*vfsync all*/" at the start of the statement. `all` is the function's whole
// VFPU set.
struct VfpuSync {
    Mask touched, written;
};
std::optional<VfpuSync> vfpu_sync_of(const std::string &line, const Mask &all) {
    if (!g_vfpu_locals) return std::nullopt;
    const std::size_t at = line.find("/*vfsync ");
    if (at == std::string::npos) return std::nullopt;
    const std::size_t end = line.find("*/", at);
    const std::string tag = line.substr(at + 9u, end - at - 9u);
    VfpuSync sync;
    if (tag == "all" || g_vfpu_sync_all) {
        sync.touched = sync.written = all;
        return sync;
    }
    Mask *into = nullptr;
    std::uint32_t value = 0u;
    bool number = false;
    for (std::size_t i = 0u; i <= tag.size(); ++i) {
        const char c = i < tag.size() ? tag[i] : ' ';
        if (c == 'T' || c == 'W') {
            into = c == 'T' ? &sync.touched : &sync.written;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            value = value * 10u + static_cast<std::uint32_t>(c - '0');
            number = true;
        } else {
            if (number && into) into->set(kVfpuBit + (value & 127u));
            value = 0u;
            number = false;
        }
    }
    sync.touched |= sync.written;
    return sync;
}

std::string vfpu_reload(const Mask &mask) {
    std::string out;
    for (std::uint32_t i = 0u; i < 128u; ++i)
        if (mask.test(kVfpuBit + i)) out += "vf" + std::to_string(i) + " = ctx.vfpu[" + std::to_string(i) + "]; ";
    return out;
}

// Where the tagged VFPU call starts in a tag-stripped line, and where its
// statement ends (after the ';').
std::pair<std::size_t, std::size_t> vfpu_call_span(const std::string &line) {
    static const char *const starts[] = {"ctx.execute_vfpu_", "ctx.write_vfpu_", "ctx.read_vfpu_",
                                         "ctx.set_vfpu_scalar_bits(", "ctx.vfpu_scalar_bits("};
    std::size_t begin = std::string::npos;
    for (const char *start : starts) begin = std::min(begin, line.find(start));
    if (begin == std::string::npos) return {0u, line.size()};
    int depth = 0;
    std::size_t end = begin;
    for (; end < line.size(); ++end) {
        if (line[end] == '(') ++depth;
        if (line[end] == ')') --depth;
        if (line[end] == ';' && depth == 0) break;
    }
    return {begin, end < line.size() ? end + 1u : line.size()};
}

std::string strip_vfpu_tag(const std::string &line) {
    const std::size_t at = line.find("/*vfsync ");
    if (at == std::string::npos) return line;
    return line.substr(0u, at) + line.substr(line.find("*/", at) + 2u);
}

// The VFPU floats a function's body names, as Mask bits.
Mask vfpu_used(const std::vector<std::string> &body) {
    Mask used;
    if (!g_vfpu_locals) return used;
    for (const std::string &line : body) {
        for (std::size_t at = 0u; (at = line.find("ctx.vfpu[", at)) != std::string::npos;) {
            std::size_t cursor = at + 9u;
            std::uint32_t index = 0u;
            while (cursor < line.size() && std::isdigit(static_cast<unsigned char>(line[cursor])))
                index = index * 10u + static_cast<std::uint32_t>(line[cursor++] - '0');
            used.set(kVfpuBit + (index & 127u));
            at = cursor;
        }
        if (const auto sync = vfpu_sync_of(line, Mask{})) used |= sync->touched;
    }
    return used;
}

std::string lower_function(const std::vector<std::string> &body, const Mask &vfpu_all) {
    // Segments: [start line, end line) between labels; label -> segment index.
    std::vector<std::size_t> seg_start{0u};
    std::map<std::string, std::size_t> label_segment;
    for (std::size_t i = 0u; i < body.size(); ++i) {
        std::string name;
        if (is_label_line(body[i], &name)) {
            if (i != 0u) seg_start.push_back(i);
            label_segment[name] = seg_start.size() - 1u;
        }
    }
    const std::size_t segments = seg_start.size();
    // A segment holding an inlined callee's labels (`IL<n>_<address>: ;`) has
    // forward jumps inside it: a sync line the jump skips did not run on that
    // path, so a sync never marks the locals clean there (the stores may
    // repeat; none is missed). 0x08867FEC with VFPU locals: the inlined
    // 0x089A4520 wrote vf1, a vcmp's store-back below a forward jump cleared
    // it, and the jump's path returned the stale ctx value.
    std::vector<bool> seg_inlined(segments, false);
    for (std::size_t s = 0; s < segments; ++s) {
        const std::size_t to = s + 1u < segments ? seg_start[s + 1u] : body.size();
        for (std::size_t i = seg_start[s]; i < to && !seg_inlined[s]; ++i)
            if (body[i].rfind("IL", 0) == 0 && body[i].find(": ;") != std::string::npos) seg_inlined[s] = true;
    }
    const auto seg_end = [&](std::size_t s) { return s + 1u < segments ? seg_start[s + 1u] : body.size(); };

    std::vector<Mask> in(segments, Mask{});
    std::vector<bool> reached(segments, false);
    reached[0] = true;
    // Walk a segment from its entry state; report edges through `edge`.
    const auto walk = [&](std::size_t s, Mask dirty, auto &&edge) {
        bool live = true;
        int depth = 0; // braces opened since the label; exits only count at 0
        for (std::size_t i = seg_start[s]; i < seg_end(s); ++i) {
            const std::string &line = body[i];
            if (!live) continue;
            const int depth_before = depth;
            for (const char c : line) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
            if (const auto vsync = vfpu_sync_of(line, vfpu_all)) {
                const std::string plain = strip_vfpu_tag(line);
                const auto [begin, end] = vfpu_call_span(plain);
                dirty |= writes_of(plain.substr(0u, begin));
                if (!seg_inlined[s] && sync_clears(plain, depth_before)) dirty &= ~vsync->touched;
                dirty |= writes_of(plain.substr(end));
            } else if (const auto summary = vfpu_all.none() ? call_summary(line) : std::nullopt) {
                // A call with a summary: what it may read was stored, what it
                // may write reloaded; the rest stays as it was.
                if (!seg_inlined[s] && sync_clears(line, depth_before)) dirty &= ~(summary->first | summary->second);
            } else if (is_sync(line)) {
                // stored back first; the line's own GPR writes land in ctx
                if (!seg_inlined[s] && sync_clears(line, depth_before)) dirty.reset();
            } else {
                dirty |= writes_of(line);
            }
            for (const auto &target : goto_targets(line)) {
                const auto found = label_segment.find(target);
                // The dispatcher joins every computed jump; storing back before
                // it keeps the union of all of them out of every label.
                if (found != label_segment.end()) edge(found->second, target == "LOCAL_DISPATCH" ? Mask{} : dirty);
            }
            if (depth_before == 0 && depth == 0 && is_unconditional_exit(line)) live = false;
        }
        if (live && s + 1u < segments) edge(s + 1u, dirty);
    };
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t s = 0u; s < segments; ++s) {
            if (!reached[s]) continue;
            walk(s, in[s], [&](std::size_t to, Mask dirty) {
                if (!reached[to] || (in[to] | dirty) != in[to]) {
                    reached[to] = true;
                    in[to] |= dirty;
                    changed = true;
                }
            });
        }
    }

    // Loop regions (block mode, PSPRECOMP_LOOP_LOCALS): the segments from a
    // loop's header to its furthest jump back (overlapping loops merged).
    // Inside a region, a jump or a fall-through to another of its segments
    // keeps the registers in locals: it enters the target just after its
    // label's reload (a second label, F<label>), while fast_loops_ is on. So
    // every segment of a region starts with whatever its in-region
    // predecessors may leave unstored (a fixed point of the walk above), and
    // every way out of the region (a jump elsewhere, a return, a call, the
    // dispatcher) stores it. Entry from outside the region still goes through
    // the label and its reload.
    //
    // With fast_loops_ off, the same code stores exactly what plain block mode
    // stores. CorpusRuntime::fast_loops_ only changes inside a call (the host
    // applies it at an HLE call, and every call is a sync point: everything
    // stored before it, reloaded after it). So between two sync points the
    // setting is constant, and a stretch of code run with it off was entered
    // through a label's reload or a call's: what it leaves unstored is only
    // what it wrote itself, the block-mode set (`block` below), never the
    // loop-carried set (`dirty`). Its slow jumps store `block`; its ways out
    // store `block`, plus the rest of `dirty` only while fast_loops_ is on.
    // tests/loop_locals checks both that this text, with its fast paths taken
    // out, is plain block mode's, and that a setting changed inside a call
    // gives the interpreter's results.
    std::vector<std::string> seg_label(segments);
    for (const auto &[name, seg] : label_segment)
        if (seg < segments && is_label_line(body[seg_start[seg]], nullptr) && seg_label[seg].empty()) seg_label[seg] = name;
    std::vector<int> region(segments, -1);  // region number of each segment, -1 for none
    std::vector<bool> self_loop(segments, false);  // (in a region: its label has the fast entry)
    std::vector<Mask> loop_dirty(segments, Mask{});
    if (g_gpr_locals_block && g_self_loops) {
        std::vector<std::pair<std::size_t, std::size_t>> spans;  // [header, last] segment
        for (std::size_t s = 0u; s < segments; ++s)
            for (std::size_t i = seg_start[s]; i < seg_end(s); ++i)
                for (const auto &target : goto_targets(body[i])) {
                    if (target == "LOCAL_DISPATCH") continue;
                    const auto found = label_segment.find(target);
                    if (found == label_segment.end() || found->second > s) continue;
                    if (seg_label[found->second] != target) continue;  // (a label that is not a segment's first line)
                    spans.emplace_back(found->second, s);
                }
        std::sort(spans.begin(), spans.end());
        int regions = 0;
        for (std::size_t k = 0u; k < spans.size();) {
            std::size_t first = spans[k].first, last = spans[k].second;
            std::size_t j = k + 1u;
            while (j < spans.size() && spans[j].first <= last) last = std::max(last, spans[j++].second);
            bool clean = true;  // no LOCAL_DISPATCH segment inside
            for (std::size_t s = first; s <= last; ++s)
                if (seg_label[s] == "LOCAL_DISPATCH" || seg_label[s].empty()) clean = false;
            if (clean) {
                for (std::size_t s = first; s <= last; ++s) {
                    region[s] = regions;
                    self_loop[s] = true;
                }
                ++regions;
            }
            k = j;
        }
        // What each region segment may start with unstored: a fixed point,
        // run to the end. Every round that changes anything adds at least one
        // bit to one segment's mask, and the masks only grow, so it ends
        // within (region segments x mask bits) rounds. A shorter cap would
        // leave a mask too small, and every way out of that segment would
        // then skip storing registers the loop changed: so there is none,
        // and passing the bound (which cannot happen) is an error rather
        // than a fast loop built on an unfinished analysis.
        std::size_t region_segments = 0u;
        for (std::size_t s = 0u; s < segments; ++s) region_segments += region[s] >= 0 ? 1u : 0u;
        const std::size_t round_bound = region_segments * Mask{}.size() + 1u;
        std::size_t rounds = 0u;
        bool grew = true;
        while (grew) {
            if (++rounds > round_bound)
                throw std::runtime_error("PSPRECOMP_LOOP_LOCALS: the loop-region analysis did not converge");
            grew = false;
            for (std::size_t s = 0u; s < segments; ++s) {
                if (region[s] < 0) continue;
                walk(s, loop_dirty[s], [&](std::size_t to, Mask dirty) {
                    if (to < segments && region[to] == region[s] && (loop_dirty[to] | dirty) != loop_dirty[to]) {
                        loop_dirty[to] |= dirty;
                        grew = true;
                    }
                });
            }
        }
        g_loop_stats.regions += static_cast<std::size_t>(regions);
        g_loop_stats.region_segments += region_segments;
        g_loop_stats.max_rounds = std::max(g_loop_stats.max_rounds, rounds);
    }
    const auto fast_target = [&](std::size_t s, const std::string &target) {
        if (region[s] < 0) return false;
        const auto found = label_segment.find(target);
        return found != label_segment.end() && region[found->second] == region[s] && seg_label[found->second] == target;
    };

    if (const char *probe = std::getenv("PSPRECOMP_GPR_LOCALS_DEBUG")) {
        for (const auto &[name, seg] : label_segment)
            if (name == probe) std::cerr << "[gpr-locals] " << name << " reached=" << reached[seg] << " in=" << in[seg] << "\n";
    }
    std::string out;
    out.reserve(body.size() * 64u);
    if (g_gpr_locals_block) {
        for (auto &mask : in) mask.reset();
    }
    for (std::size_t s = 0u; s < segments; ++s) {
        Mask dirty = self_loop[s] ? loop_dirty[s] : in[s];
        // What this segment wrote since its label or its last sync point: all
        // that is unstored while fast_loops_ is off (see above). Always a
        // subset of `dirty`; outside a region, the same set.
        Mask block = in[s];
        // The store before a way out of the segment (a jump out of its
        // region, a return, a call, the dispatcher).
        const auto exit_spill = [&]() {
            const Mask extra = dirty & ~block;
            if (g_loops_always || region[s] < 0 || extra.none()) return spill(dirty);
            // (In braces of its own, so that it can never take an `else`
            // that follows it on the line.)
            return spill(block) + "{ if (rt.fast_loops_) { " + spill(extra) + "} } ";
        };
        bool live = true;
        int block_depth = 0;
        for (std::size_t i = seg_start[s]; i < seg_end(s); ++i) {
            const std::string &line = body[i];
            const int depth_before_line = block_depth;
            for (const char c : line) block_depth += c == '{' ? 1 : c == '}' ? -1 : 0;
            if (const auto vsync = vfpu_sync_of(line, vfpu_all)) {
                // A VFPU method: what it may read goes back to ctx first, what
                // it may write comes back after it.
                // The rest of the line is lowered as any other; the spill and
                // reload go right around the call itself.
                const std::string plain = strip_vfpu_tag(line);
                const auto [begin, end] = vfpu_call_span(plain);
                dirty |= writes_of(plain.substr(0u, begin));
                block |= writes_of(plain.substr(0u, begin));
                const std::string around = spill(dirty & vsync->touched);
                if (!seg_inlined[s] && sync_clears(plain, depth_before_line)) {
                    dirty &= ~vsync->touched;
                    block &= ~vsync->touched;
                }
                dirty |= writes_of(plain.substr(end));
                block |= writes_of(plain.substr(end));
                // The spill, the call and the reload as one statement: the
                // call may be the body of an if without braces. It must start
                // a statement (a call inside an expression would take the
                // spill into the expression).
                {
                    const std::string before = trim(plain.substr(0u, begin));
                    const bool at_statement = before.empty() || before.back() == ';' || before.back() == '{' ||
                                              before.back() == '}' || before.back() == ')' ||
                                              before.ends_with("else");
                    if (!at_statement)
                        throw std::runtime_error("PSPRECOMP_VFPU_LOCALS: a VFPU call inside an expression: " + plain);
                }
                out += rename(plain.substr(0u, begin)) + "{ " + around + plain.substr(begin, end - begin) + " " +
                       vfpu_reload(vsync->written) + "}" + rename(plain.substr(end)) + "\n";
                continue;
            }
            if (g_gpr_locals_block && i == seg_start[s] && is_label_line(line, nullptr)) {
                out += line + " PSPRECOMP_RELOAD_GPRS();" + (self_loop[s] ? " F" + seg_label[s] + ":" : std::string()) + "\n";
                continue;
            }
            if (g_gpr_locals_block && !is_sync(line)) {
                dirty |= writes_of(line);
                block |= writes_of(line);
                const std::string text = exit_spill();
                std::string lowered = replace_returns(rename(line), text);
                // Every goto leaves the block: store back first. A jump within
                // a loop region skips that (and the label's reload) while
                // fast_loops_ is on; with it off, only `block` is unstored.
                if (!text.empty() || region[s] >= 0) {
                    const std::string slow = spill(block);
                    std::string rewritten;
                    std::size_t at = 0u, last = 0u;
                    while ((at = lowered.find("goto ", at)) != std::string::npos) {
                        const std::size_t end = lowered.find(';', at);
                        const std::string target = trim(lowered.substr(at + 5u, end - at - 5u));
                        if (target.rfind("IL", 0) == 0)  // (an inlined callee's own label: same block)
                            rewritten += lowered.substr(last, end + 1u - last);
                        else if (fast_target(s, target) && g_loops_always)
                            rewritten += lowered.substr(last, at - last) + "goto F" + target + ";";
                        else if (fast_target(s, target))
                            rewritten += lowered.substr(last, at - last) + "{ if (rt.fast_loops_) goto F" + target + "; " + slow +
                                         lowered.substr(at, end + 1u - at) + " }";
                        else
                            rewritten += lowered.substr(last, at - last) + "{ " + text + lowered.substr(at, end + 1u - at) + " }";
                        at = last = end + 1u;
                    }
                    lowered = rewritten + lowered.substr(last);
                }
                out += lowered + "\n";
                if (block_depth == 0 && is_unconditional_exit(line)) live = false;
                continue;
            }
            if (!is_sync(line)) {
                dirty |= writes_of(line);
                std::string lowered = replace_returns(rename(line), spill(dirty));
                const std::string dispatch = "goto LOCAL_DISPATCH;";
                if (const auto at = lowered.find(dispatch); at != std::string::npos && dirty.any())
                    lowered.replace(at, dispatch.size(), "{ " + spill(dirty) + dispatch + " }");
                out += lowered + "\n";
                continue;
            }
            const std::string spill_text = g_gpr_locals_block ? exit_spill() : spill(dirty);
            const Mask dirty_before = dirty;
            const auto summary = vfpu_all.none() ? call_summary(line) : std::nullopt;
            if (!seg_inlined[s] && sync_clears(line, depth_before_line)) {
                if (summary) {
                    dirty &= ~(summary->first | summary->second);
                } else {
                    dirty.reset();
                    block.reset();
                }
            }
            const std::string t = trim(line);
            const std::string indent = line.substr(0u, line.find_first_not_of(" \t"));
            // if (CALL && ctx.pc == X) goto L;
            if (is_chain_if(t)) {
                const std::size_t and_at = t.rfind(" && ctx.pc == ");
                const std::string call = t.substr(4u, and_at - 4u);
                const std::string rest = t.substr(and_at + 4u); // "ctx.pc == X) goto L;"
                if (summary) {
                    // Stored: the dirty registers the callee may read. Back at
                    // the return address: reloaded, those it may write. Not
                    // back there: the dirty ones not stored and not written go
                    // to ctx too, and everything is reloaded (as without it).
                    const std::string pc_test = rest.substr(0u, rest.find(')'));  // "ctx.pc == X"
                    const std::string target = rest.substr(rest.find(')') + 1u);  // " goto L;"
                    std::string reload;
                    for (std::uint32_t i = 1u; i < 32u; ++i)
                        if (summary->second.test(i)) reload += " g" + std::to_string(i) + " = ctx.gpr[" + std::to_string(i) + "];";
                    if (g_fpr_locals)
                        for (std::uint32_t i = 0u; i < 32u; ++i) reload += " fr" + std::to_string(i) + " = ctx.fpr[" + std::to_string(i) + "];";
                    out += indent + spill(dirty_before & summary->first) + "{ const bool chain_ok = " + call +
                           "; if (chain_ok && " + pc_test + ") {" + reload + target + " } " +
                           spill(dirty_before & ~summary->first & ~summary->second) + "PSPRECOMP_RELOAD_GPRS(); }\n";
                    ++g_summary_calls;
                    continue;
                }
                if (g_gpr_locals_abi) {
                    // Callee-saved locals stay valid only on the path that
                    // returns to the return address; any other path reloads all.
                    const std::string pc_test = rest.substr(0u, rest.find(')'));  // "ctx.pc == X"
                    const std::string target = rest.substr(rest.find(')') + 1u);  // " goto L;"
                    out += indent + spill_text + "{ const bool chain_ok = " + call + "; if (chain_ok && " + pc_test +
                           ") { PSPRECOMP_RELOAD_CALLER_SAVED_GPRS(); PSPRECOMP_CHECK_CALLEE_SAVED_GPRS(" +
                           pc_test.substr(pc_test.find("== ") + 3u) + ");" + target + " } PSPRECOMP_RELOAD_GPRS(); }\n";
                } else {
                    out += indent + spill_text + "{ const bool chain_ok = " + call + "; PSPRECOMP_RELOAD_GPRS(); if (chain_ok && " + rest + " }\n";
                }
                continue;
            }
            if (line.find("return;") != std::string::npos) {
                out += indent + spill_text + t + "\n";
                continue;
            }
            out += indent + spill_text + t + " PSPRECOMP_RELOAD_GPRS();\n";
        }
        if (g_gpr_locals_block && live) {
            // Falling into the next segment: within a region, past its reload.
            if (s + 1u < segments && region[s] >= 0 && region[s + 1u] == region[s] && g_loops_always)
                out += "    goto F" + seg_label[s + 1u] + ";\n";
            else if (s + 1u < segments && region[s] >= 0 && region[s + 1u] == region[s])
                out += "    if (rt.fast_loops_) goto F" + seg_label[s + 1u] + "; " + spill(block) + "\n";
            else if (dirty.any())
                out += "    " + exit_spill() + "\n";
        }
    }
    if (vfpu_all.any()) {
        // Every full reload takes the VFPU floats too (none survives a call).
        const std::string vf = " " + vfpu_reload(vfpu_all);
        for (const std::string macro : {"PSPRECOMP_RELOAD_GPRS();", "PSPRECOMP_RELOAD_CALLER_SAVED_GPRS();"})
            for (std::size_t at = 0u; (at = out.find(macro, at)) != std::string::npos;) {
                at += macro.size();
                out.insert(at, vf);
                at += vf.size();
            }
    }
    return out;
}

} // namespace gpr_locals

// ---- PSPRECOMP_VFPU_LOCALS: VFPU lane accessors to plain elements ----------
namespace vfpu_elements {

std::uint32_t scalar_index(std::uint32_t r) {
    return ((r >> 2u) & 7u) * 16u + (r & 3u) * 4u + ((r >> 5u) & 3u);
}

// The ctx.vfpu indices of vector register `r` at `length`, in lane order (as
// AllegrexContext::read_vfpu_vector_ct lays them out).
std::vector<std::uint32_t> lanes(std::uint32_t r, std::uint32_t length) {
    if (length == 1u) return {scalar_index(r & 0x7Fu)};
    const std::uint32_t row = length == 3u ? ((r >> 6u) & 1u) : ((r >> 5u) & 2u);
    const bool transpose = ((r >> 5u) & 1u) != 0u;
    const std::uint32_t matrix_base = (r << 2u) & 0x70u;
    const std::uint32_t column = r & 3u;
    std::vector<std::uint32_t> out;
    for (std::uint32_t i = 0u; i < length; ++i)
        out.push_back(transpose ? matrix_base + column + ((row + i) & 3u) * 4u
                                : matrix_base + column * 4u + ((row + i) & 3u));
    return out;
}

std::vector<std::uint32_t> matrix(std::uint32_t r) {
    std::vector<std::uint32_t> out;
    const std::uint32_t base = ((r >> 2u) & 7u) * 16u;
    for (std::uint32_t i = 0u; i < 16u; ++i) out.push_back(base + i);
    return out;
}

std::vector<std::uint32_t> numbers(const std::string &list) {
    std::vector<std::uint32_t> out;
    std::uint32_t value = 0u;
    bool number = false;
    for (std::size_t i = 0u; i <= list.size(); ++i) {
        const char c = i < list.size() ? list[i] : ',';
        if (std::isdigit(static_cast<unsigned char>(c))) {
            value = value * 10u + static_cast<std::uint32_t>(c - '0');
            number = true;
        } else if (c == ',') {
            if (number) out.push_back(value);
            value = 0u;
            number = false;
        }
    }
    return out;
}

std::string tag(const std::vector<std::uint32_t> &touched, const std::vector<std::uint32_t> &written) {
    std::string out = "/*vfsync T:";
    for (std::size_t i = 0u; i < touched.size(); ++i) out += (i ? "," : "") + std::to_string(touched[i]);
    out += " W:";
    for (std::size_t i = 0u; i < written.size(); ++i) out += (i ? "," : "") + std::to_string(written[i]);
    return out + "*/";
}

void add(std::vector<std::uint32_t> &to, const std::vector<std::uint32_t> &more) { to.insert(to.end(), more.begin(), more.end()); }

std::string lower_line(const std::string &line) {
    if (line.find("vfpu") == std::string::npos) return line;
    std::string out = line;
    // Lane reads and writes.
    static const std::regex read_ct(R"(ctx\.read_vfpu_vector_ct<([0-9]+)u, ([1-4])u>\(([A-Za-z0-9_]+)\);)");
    static const std::regex write_ct(R"(ctx\.write_vfpu_vector_ct<([0-9]+)u, ([1-4])u>\(([A-Za-z0-9_]+)\);)");
    static const std::regex read_prefix(
        R"(ctx\.read_vfpu_vector_with_source_prefix_ct<([0-9]+)u, ([1-4])u, ([01])u>\(([A-Za-z0-9_]+)\);)");
    static const std::regex get_scalar(R"(ctx\.vfpu_scalar_bits_ct<([0-9]+)u>\(\))");
    const auto each = [&](const std::regex &pattern, auto &&make) {
        std::string result;
        auto begin = out.cbegin();
        std::smatch m;
        bool any = false;
        while (std::regex_search(begin, out.cend(), m, pattern)) {
            result.append(begin, m[0].first);
            result += make(m);
            begin = m[0].second;
            any = true;
        }
        if (any) {
            result.append(begin, out.cend());
            out = result;
        }
    };
    each(read_ct, [](const std::smatch &m) {
        const auto idx = lanes(std::stoul(m[1]), std::stoul(m[2]));
        std::string t;
        for (std::size_t i = 0u; i < idx.size(); ++i)
            t += m[3].str() + "[" + std::to_string(i) + "] = ctx.vfpu[" + std::to_string(idx[i]) + "]; ";
        return t;
    });
    each(write_ct, [](const std::smatch &m) {
        const auto idx = lanes(std::stoul(m[1]), std::stoul(m[2]));
        std::string t;
        for (std::size_t i = 0u; i < idx.size(); ++i)
            t += "ctx.vfpu[" + std::to_string(idx[i]) + "] = " + m[3].str() + "[" + std::to_string(i) + "]; ";
        return t;
    });
    each(read_prefix, [](const std::smatch &m) {
        const auto idx = lanes(std::stoul(m[1]), std::stoul(m[2]));
        std::string t;
        for (std::size_t i = 0u; i < idx.size(); ++i)
            t += m[4].str() + "[" + std::to_string(i) + "] = ctx.vfpu[" + std::to_string(idx[i]) + "]; ";
        return t + "ctx.apply_vfpu_source_prefix_ct<" + m[2].str() + "u, " + m[3].str() + "u>(" + m[4].str() + ");";
    });
    each(get_scalar, [](const std::smatch &m) {
        const std::uint32_t r = static_cast<std::uint32_t>(std::stoul(m[1]));
        if (r >= 128u) return m[0].str();
        return "std::bit_cast<std::uint32_t>(ctx.vfpu[" + std::to_string(scalar_index(r)) + "])";
    });
    // set_vfpu_scalar_bits_ct<N>(EXPR): EXPR with balanced parentheses.
    for (std::size_t at = 0u; (at = out.find("ctx.set_vfpu_scalar_bits_ct<", at)) != std::string::npos;) {
        const std::size_t close = out.find(">(", at);
        const std::uint32_t r = static_cast<std::uint32_t>(std::stoul(out.substr(at + 28u, close - at - 28u)));
        std::size_t cursor = close + 2u;
        int depth = 1;
        while (cursor < out.size() && depth > 0) {
            if (out[cursor] == '(') ++depth;
            if (out[cursor] == ')') --depth;
            ++cursor;
        }
        if (r >= 128u || depth != 0) {
            at = cursor;
            continue;
        }
        const std::string expression = out.substr(close + 2u, cursor - 1u - (close + 2u));
        const std::string replacement = "ctx.vfpu[" + std::to_string(scalar_index(r)) +
                                        "] = std::bit_cast<float>(static_cast<std::uint32_t>(" + expression + "))";
        out.replace(at, cursor - at, replacement);
        at += replacement.size();
    }
    // Methods: tag with what they may touch and write.
    static const std::regex method(R"(ctx\.(execute_vfpu_[a-z_0-9]+_ct|write_vfpu_vector_with_destination_prefix_ct)<([^>]*)>)");
    std::smatch m;
    std::string tagged;
    if (std::regex_search(out, m, method)) {
        const std::string name = m[1];
        std::vector<std::uint32_t> a = numbers(m[2]);
        std::vector<std::uint32_t> touched, written;
        bool known = true;
        // What a call reads is every element of the matrix each source
        // register lies in: with a prefix pending, a source swizzle reads any
        // of a register's four lanes, not only its first Length (a register's
        // lanes always lie within its matrix). What it writes is exactly the
        // destination's lanes (a destination prefix only masks some off).
        // (vdot, vscl: 4 numbers, or 7 with known prefixes; the destination write 2 or 3)
        if (name == "execute_vfpu_vscl_ct" && (a.size() == 4u || a.size() == 7u)) {
            add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = lanes(a[0], a[3]);
        } else if (name == "execute_vfpu_vdot_ct" && (a.size() == 4u || a.size() == 7u)) {
            add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = lanes(a[0], 1u);
        } else if (name == "execute_vfpu_vcmp_ct" && a.size() == 4u) {
            add(touched, matrix(a[0])); add(touched, matrix(a[1]));
        } else if (name == "execute_vfpu_vcmov_ct" && a.size() >= 4u) {
            add(touched, matrix(a[1])); add(touched, matrix(a[0])); written = lanes(a[0], a[2]);
        } else if (name == "execute_vfpu_vmmul_ct" && a.size() == 4u) {
            add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = matrix(a[0]);
        } else if (name == "execute_vfpu_vtfm_ct" && a.size() == 6u) {
            add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = lanes(a[0], a[4]);
        } else if (name == "execute_vfpu_cross_quat_ct" && a.size() == 4u) {
            add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = lanes(a[0], a[3]);
        } else if (name == "write_vfpu_vector_with_destination_prefix_ct" && (a.size() == 2u || a.size() == 3u)) {
            written = lanes(a[0], a[1]);
        } else {
            known = false;
        }
        static const bool all_tags = std::getenv("PSPRECOMP_VFPU_TAG_ALL") != nullptr;
        if (known && !all_tags) {
            add(touched, written);
            tagged = tag(touched, written);
        }
    }
    // The out-of-line helpers with register numbers for arguments (as the
    // generator writes them: d, s[, t], length...): tagged the same way,
    // whole matrices read, the destination's lanes (or matrix) written.
    if (tagged.empty()) {
        static const std::regex helper(R"(ctx\.execute_vfpu_(vx2i|vocp|vh2f|vrot|vminmax|vi2uc|vmmov)\(([^)]*)\))");
        std::smatch h;
        if (std::regex_search(out, h, helper)) {
            const std::string which = h[1];
            const std::vector<std::uint32_t> a = numbers(h[2]);
            std::vector<std::uint32_t> touched, written;
            bool known = a.size() >= 3u;
            if (!known) {
            } else if (which == "vocp" || which == "vrot") {
                add(touched, matrix(a[1])); written = lanes(a[0], std::min(a[2], 4u));
            } else if (which == "vminmax" && a.size() >= 4u) {
                add(touched, matrix(a[1])); add(touched, matrix(a[2])); written = lanes(a[0], std::min(a[3], 4u));
            } else if (which == "vh2f") {
                add(touched, matrix(a[1])); written = lanes(a[0], std::min(2u * a[2], 4u));
            } else if (which == "vi2uc") {
                add(touched, matrix(a[1])); written = lanes(a[0], 1u);
            } else if (which == "vx2i" || which == "vmmov") {
                add(touched, matrix(a[1])); written = matrix(a[0]);
            } else {
                known = false;
            }
            static const bool all_tags = std::getenv("PSPRECOMP_VFPU_TAG_ALL") != nullptr;
            if (known && !all_tags && a[0] < 128u && a[1] < 128u) {
                add(touched, written);
                tagged = tag(touched, written);
            }
        }
    }
    if (tagged.empty()) {
        // Anything else that reaches ctx.vfpu: all of the function's floats.
        // That includes an element picked at run time (ctx.vfpu[expression],
        // as the general prefix paths write lanes in a loop).
        static const std::regex other(
            R"(ctx\.(execute_vfpu_|read_vfpu_|write_vfpu_|set_vfpu_scalar_bits\(|vfpu_scalar_bits\()|ctx\.vfpu\[[^0-9])");
        if (std::regex_search(out, other)) tagged = "/*vfsync all*/";
    }
    if (!tagged.empty()) {
        const std::size_t first = out.find_first_not_of(" \t");
        out.insert(first == std::string::npos ? 0u : first, tagged);
    }
    return out;
}

} // namespace vfpu_elements

// PSPRECOMP_VFPU_LOCALS: the generic VMMUL and VTFM blocks to
// ctx.execute_vfpu_vmmul_ct / _vtfm_ct and matrix reads and writes to their
// _ct forms, exactly as tools/inline_leaves.py does afterwards for a corpus
// without VFPU locals (its patterns, line for line). Done here because once
// the VFPU floats are locals, the blocks no longer have the text it matches.
std::string lower_matrix_blocks(const std::string &text) {
    std::vector<std::string> lines;
    {
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) lines.push_back(line);
    }
    const auto number_after = [](const std::string &line, const std::string &prefix, std::size_t &at,
                                 std::uint32_t &value) {
        if (line.compare(at, prefix.size(), prefix) != 0) return false;
        at += prefix.size();
        const std::size_t start = at;
        value = 0u;
        while (at < line.size() && std::isdigit(static_cast<unsigned char>(line[at])))
            value = value * 10u + static_cast<std::uint32_t>(line[at++] - '0');
        return at > start && at < line.size() && line[at++] == 'u';
    };
    const auto parse = [&](const std::string &line, const std::vector<std::string> &pieces, std::vector<std::uint32_t> &out) {
        // pieces: literal, (number), literal, (number), ..., literal
        std::size_t at = 0u;
        out.clear();
        for (std::size_t i = 0u; i < pieces.size(); ++i) {
            if (i + 1u < pieces.size()) {
                std::uint32_t v = 0u;
                if (!number_after(line, pieces[i], at, v)) return false;
                out.push_back(v);
            } else if (line.compare(at, std::string::npos, pieces[i]) != 0) {
                return false;
            }
        }
        return true;
    };
    std::string out;
    out.reserve(text.size());
    const std::string L = "u";
    for (std::size_t i = 0u; i < lines.size(); ++i) {
        std::vector<std::uint32_t> a, b, c;
        if (lines[i] == "    { float vfpu_s[16]{}, vfpu_t[16]{}, vfpu_d[16]{};" && i + 11u < lines.size() &&
            parse(lines[i + 1u], {"      ctx.read_vfpu_matrix(vfpu_s, ", ", ", ");"}, a) &&
            parse(lines[i + 2u], {"      ctx.read_vfpu_matrix(vfpu_t, ", ", ", ");"}, b) && b[1] == a[1] &&
            parse(lines[i + 10u], {"      ctx.write_vfpu_matrix(vfpu_d, ", ", ", ");"}, c) && c[1] == a[1]) {
            const std::string n = std::to_string(a[1]);
            const std::vector<std::string> body = {
                "      for (std::uint32_t a = 0; a < " + n + "u; ++a) {",
                "        for (std::uint32_t b = 0; b < " + n + "u; ++b) {",
                "          float sum = 0.0f;",
                "          for (std::uint32_t c = 0; c < " + n + "u; ++c) sum += vfpu_s[b * 4u + c] * vfpu_t[a * 4u + c];",
                "          vfpu_d[a * 4u + b] = sum;",
                "        }",
                "      }"};
            bool same = lines[i + 11u] == "      ctx.eat_vfpu_prefixes(); }";
            for (std::size_t k = 0u; same && k < body.size(); ++k) same = lines[i + 3u + k] == body[k];
            if (same) {
                out += "    ctx.execute_vfpu_vmmul_ct<" + std::to_string(c[0]) + "u, " + std::to_string(a[0]) + "u, " +
                       std::to_string(b[0]) + "u, " + n + "u>();\n";
                i += 11u;
                continue;
            }
        }
        if (lines[i] == "    { float vfpu_matrix[16]{}, vfpu_target_raw[4]{}, vfpu_target[4]{}, vfpu_result[4]{};" &&
            i + 21u < lines.size() &&
            parse(lines[i + 1u], {"      ctx.read_vfpu_matrix(vfpu_matrix, ", ", ", ");"}, a) &&
            parse(lines[i + 2u], {"      ctx.read_vfpu_vector_ct<", ", ", ">(vfpu_target_raw);"}, b) &&
            lines[i + 3u] == "      constexpr std::uint32_t vfpu_side = " + std::to_string(a[1]) + "u;" &&
            parse(lines[i + 4u], {"      constexpr std::uint32_t vfpu_input_length = ", ";"}, c)) {
            std::vector<std::uint32_t> d;
            const std::vector<std::string> body = {
                "      for (std::uint32_t i = 0; i < 4u; ++i) vfpu_target[i] = i < vfpu_input_length ? vfpu_target_raw[i] : 0.0f;",
                "      if (vfpu_side - 1u >= vfpu_input_length) vfpu_target[vfpu_side - 1u] = 1.0f;",
                "      for (std::uint32_t row = 0; row + 1u < vfpu_side; ++row) {",
                "        float sum = 0.0f;",
                "        for (std::uint32_t column = 0; column < vfpu_side; ++column) sum += vfpu_matrix[row * 4u + column] * vfpu_target[column];",
                "        vfpu_result[row] = sum;",
                "      }",
                "      float vfpu_final_row[4]{vfpu_matrix[(vfpu_side - 1u) * 4u + 0u], vfpu_matrix[(vfpu_side - 1u) * 4u + 1u],",
                "                              vfpu_matrix[(vfpu_side - 1u) * 4u + 2u], vfpu_matrix[(vfpu_side - 1u) * 4u + 3u]};",
                "      ctx.apply_vfpu_source_prefix_ct<4u, 0u>(vfpu_final_row);",
                "      ctx.apply_vfpu_source_prefix_ct<4u, 1u>(vfpu_target);",
                "      for (std::uint32_t column = 0; column < 4u; ++column) vfpu_result[vfpu_side - 1u] += vfpu_final_row[column] * vfpu_target[column];",
                "      const std::uint32_t vfpu_destination_prefix = ctx.vfpu_ctrl[2];",
                "      const std::uint32_t vfpu_last_lane = vfpu_side - 1u;",
                "      ctx.vfpu_ctrl[2] = ((vfpu_destination_prefix & (1u << 8u)) << vfpu_last_lane) |",
                "                         ((vfpu_destination_prefix & 3u) << (vfpu_last_lane * 2u));"};
            bool same = true;
            for (std::size_t k = 0u; same && k < body.size(); ++k) same = lines[i + 5u + k] == body[k];
            if (same && parse(lines[i + 21u],
                              {"      ctx.write_vfpu_vector_with_destination_prefix(vfpu_result, ", ", vfpu_side); }"}, d)) {
                out += "    ctx.execute_vfpu_vtfm_ct<" + std::to_string(d[0]) + "u, " + std::to_string(a[0]) + "u, " +
                       std::to_string(b[0]) + "u, " + std::to_string(b[1]) + "u, " + std::to_string(a[1]) + "u, " +
                       std::to_string(c[0]) + "u>();\n";
                i += 21u;
                continue;
            }
        }
        std::string line = lines[i];
        if (line.find("_vfpu_matrix(") != std::string::npos) {
            static const std::regex read(R"(ctx\.read_vfpu_matrix\((\w+), (\d+)u, ([1-4])u\);)");
            static const std::regex write(R"(ctx\.write_vfpu_matrix\((\w+), (\d+)u, ([1-4])u\);)");
            line = std::regex_replace(line, read, "ctx.read_vfpu_matrix_ct<$2u, $3u>($1);");
            line = std::regex_replace(line, write, "ctx.write_vfpu_matrix_ct<$2u, $3u>($1);");
        }
        out += line + "\n";
    }
    (void)L;
    return out;
}

std::string lower_vfpu_elements(const std::string &text) {
    std::istringstream in(text);
    std::string line, out;
    out.reserve(text.size() + text.size() / 4u);
    bool inside = false;
    while (std::getline(in, line)) {
        if (!inside && line.rfind("void ", 0u) == 0u && line.find("_entry(CorpusRuntime &rt, AllegrexContext &ctx") != std::string::npos &&
            line.ends_with("{")) {
            inside = true;
            out += line + "\n";
            continue;
        }
        if (inside && line == "}") inside = false;
        out += (inside ? vfpu_elements::lower_line(line) : line) + "\n";
    }
    return out;
}

std::string lower_gpr_locals(const std::string &text) {
    std::istringstream in(text);
    std::string line, out;
    out.reserve(text.size() + text.size() / 4u);
    std::vector<std::string> body;
    bool inside = false;
    while (std::getline(in, line)) {
        if (!inside) {
            if (line.rfind("void ", 0u) == 0u && line.find("_entry(CorpusRuntime &rt, AllegrexContext &ctx") != std::string::npos &&
                line.ends_with("{") && line.find("AotFastView &aot_mem)") != std::string::npos) {
                inside = true;
                body.clear();
                // A private copy of the memory view: its fields can then stay in
                // registers, where a reference's fields are reloaded after every
                // guest store (guest RAM is bytes, which may alias anything).
                // Chained calls still share the caller's view.
                std::string head = line;
                head.replace(head.find("AotFastView &aot_mem)"), 21u, "AotFastView &aot_mem_shared)");
                out += head + "\n    AotFastView aot_mem = aot_mem_shared;\n";
                // Main RAM's host pointer in a local of its own: nothing can
                // alias it, so it stays in a register (lower_host_addressing).
                if (g_host_addressing) out += "    std::uint8_t *const aot_ram = aot_mem.ram_base();\n";
            } else {
                out += line + "\n";
                continue;
            }
            if (!g_gpr_locals_view_only) {
                out += "    std::uint32_t";
                for (int i = 0; i < 32; ++i)
                    out += std::string(i ? "," : "") + " g" + std::to_string(i) + " = ctx.gpr[" + std::to_string(i) + "]";
                out += ";\n";
                if (g_fpr_locals) {
                    out += "    float";
                    for (int i = 0; i < 32; ++i)
                        out += std::string(i ? "," : "") + " fr" + std::to_string(i) + " = ctx.fpr[" + std::to_string(i) + "]";
                    out += ";\n";
                }
            }
            continue;
        }
        if (line == "}") {
            std::string lowered;
            if (g_gpr_locals_view_only) {
                for (const auto &body_line : body) lowered += body_line + "\n";
            } else {
                // VFPU locals for a listed function: its own body through the
                // element passes, with the VFPU lowering on while it is lowered.
                bool vfpu_listed = false;
                if (!g_vfpu_locals && g_fpr_locals && !g_vfpu_local_functions.empty()) {
                    for (const auto &body_line : body)
                        if (body_line.size() >= 11u && body_line.compare(0, 2, "L_") == 0 && body_line[10] == ':' &&
                            g_vfpu_local_functions.contains(static_cast<std::uint32_t>(std::stoul(body_line.substr(2, 8), nullptr, 16)))) {
                            vfpu_listed = true;
                            break;
                        }
                }
                if (vfpu_listed) {
                    g_vfpu_locals = true;
                    // (The passes work inside a function they recognise by its
                    // header line: the body goes through them wrapped in one.)
                    const std::string header =
                        "void vfpu_locals_body_entry(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, AotFastView &aot_mem) {";
                    std::string joined = header + "\n";
                    for (const auto &body_line : body) joined += body_line + "\n";
                    joined += "}\n";
                    joined = lower_vfpu_elements(lower_matrix_blocks(joined));
                    std::vector<std::string> lowered_lines;
                    std::istringstream lines(joined);
                    for (std::string piece; std::getline(lines, piece);) lowered_lines.push_back(piece);
                    if (lowered_lines.size() < 2u || lowered_lines.front() != header || lowered_lines.back() != "}")
                        throw std::runtime_error("PSPRECOMP_VFPU_LOCALS_FUNCTIONS: the element passes changed a function's frame");
                    body.assign(lowered_lines.begin() + 1, lowered_lines.end() - 1);
                    ++g_vfpu_locals_lowered;
                }
                g_vfpu_sync_all = vfpu_listed && g_vfpu_sync_all_wanted;
                struct VfpuOff {
                    bool on;
                    ~VfpuOff() {
                        if (on) g_vfpu_locals = false;
                        g_vfpu_sync_all = false;
                    }
                } vfpu_off{vfpu_listed};
                const gpr_locals::Mask vfpu_all = gpr_locals::vfpu_used(body);
                std::string declare;
                for (std::uint32_t i = 0u; i < 128u; ++i)
                    if (vfpu_all.test(gpr_locals::kVfpuBit + i))
                        declare += std::string(declare.empty() ? "    float" : ",") + " vf" + std::to_string(i) +
                                   " = ctx.vfpu[" + std::to_string(i) + "]";
                if (!declare.empty()) declare += ";\n";
                // Whole-function retention for a listed function.
                bool whole_function = false;
                if (g_function_locals_all && g_gpr_locals_block) whole_function = true;
                if (!g_function_locals.empty() && g_gpr_locals_block) {
                    for (const auto &body_line : body) {
                        if (body_line.size() >= 11u && body_line.compare(0, 2, "L_") == 0 && body_line[10] == ':') {
                            const std::uint32_t label = static_cast<std::uint32_t>(std::stoul(body_line.substr(2, 8), nullptr, 16));
                            if (g_function_locals.contains(label)) { whole_function = true; break; }
                        }
                    }
                }
                if (whole_function) {
                    g_gpr_locals_block = false;
                    lowered = declare + gpr_locals::lower_function(body, vfpu_all);
                    g_gpr_locals_block = true;
                    ++g_function_locals_lowered;
                    // The entry stubs (with summaries, without VFPU locals):
                    // each case of the dispatch reloads the locals before its
                    // jump; what is not live at its label the compiler drops,
                    // and the loads at the top die.
                    static const bool stubs = std::getenv("PSPRECOMP_ENTRY_STUBS") == nullptr ||
                                              std::string_view(std::getenv("PSPRECOMP_ENTRY_STUBS")) != "0";
                    if (stubs && !g_register_summaries.empty() && vfpu_all.none()) {
                        const std::size_t dispatch = lowered.find("LOCAL_DISPATCH:\n");
                        const std::size_t sw = dispatch == std::string::npos ? dispatch : lowered.find("    switch (entry_id) {\n", dispatch);
                        const std::size_t def = sw == std::string::npos ? sw : lowered.find("    default:\n", sw);
                        if (def != std::string::npos) {
                            std::string cases = lowered.substr(sw, def - sw);
                            static const std::regex entry_case(R"((\n    case [0-9]+u: )(goto L_[0-9A-F]{8};))");
                            cases = std::regex_replace(cases, entry_case, "$1PSPRECOMP_RELOAD_GPRS(); $2");
                            lowered = lowered.substr(0u, sw) + cases + lowered.substr(def);
                            ++g_entry_stub_bodies;
                        }
                    }
                } else {
                    lowered = declare + gpr_locals::lower_function(body, vfpu_all);
                }
            }
            for (std::size_t at = 0u; (at = lowered.find("&aot_mem)", at)) != std::string::npos; at += 16u)
                lowered.replace(at, 9u, "&aot_mem_shared)");
            out += lowered + "}\n";
            inside = false;
            continue;
        }
        body.push_back(line);
    }
    static const std::string reload = [] {
        std::string r = "#define PSPRECOMP_RELOAD_GPRS() do {";
        for (int i = 0; i < 32; ++i) r += " g" + std::to_string(i) + " = ctx.gpr[" + std::to_string(i) + "];";
        std::string fprs;
        if (g_fpr_locals)
            for (int i = 0; i < 32; ++i) fprs += " fr" + std::to_string(i) + " = ctx.fpr[" + std::to_string(i) + "];";
        r += fprs + " } while (0)\n#define PSPRECOMP_RELOAD_CALLER_SAVED_GPRS() do {" + fprs;
        for (int i = 0; i < 32; ++i)
            if (!((i >= 16 && i <= 23) || (i >= 28 && i <= 30))) r += " g" + std::to_string(i) + " = ctx.gpr[" + std::to_string(i) + "];";
        r += " } while (0)\n#define PSPRECOMP_CHECK_CALLEE_SAVED_GPRS(pc) do {";
        if (g_gpr_locals_check) {
            r += " if (";
            bool first = true;
            for (int i = 0; i < 32; ++i)
                if ((i >= 16 && i <= 23) || (i >= 28 && i <= 30)) {
                    r += std::string(first ? "" : " || ") + "ctx.gpr[" + std::to_string(i) + "] != g" + std::to_string(i);
                    first = false;
                }
            r += ") rt.unsupported(pc, 0u, \"guest call returned with a callee-saved register changed\");";
        }
        return r + " } while (0)\n";
    }();
    return reload + out;
}

// A guest access through a base register and an offset, once the registers
// are locals: aot_mem.aot_load32(g17 + static_cast<std::uint32_t>(-2)) becomes
// psprecomp::aot_at_load32(psprecomp::aot_host(aot_ram, g17), -2). The host
// pointer (main RAM + the masked register) is then the same expression for every
// access through g17 until g17 changes, so the compiler computes it once and
// each access is one load or store with the offset in it. (It differs from
// masking g17 + offset only across the masked window's edge, within 32 KiB of
// it: kernel space on the PSP; GuestMemory keeps 64 KiB reserved around RAM.)
std::string lower_host_addressing(std::string text) {
    static const std::regex access_pattern(
        R"(aot_mem\.aot_(load|store)(8|16|32|f)\(g(\d+) \+ static_cast<std::uint32_t>\((-?\d+)\))");
    text = regex_replace_anchored(text, "aot_mem.aot_", access_pattern,
                                  "psprecomp::aot_at_$1$2(psprecomp::aot_host(aot_ram, g$3), $4");
    // A guest float (lwc1, swc1) through the host pointer: straight between
    // memory and the float register (vldr/vstr [host, #offset] on the Vita,
    // where ldr + vmov and vmov + str took two each: the integer word and the
    // bit_cast). Its address is word-aligned (the PSP raises an address error
    // otherwise), as vldr/vstr need.
    static const std::regex float_load(
        R"(std::bit_cast<float>\(psprecomp::aot_at_load32\((psprecomp::aot_host\(aot_ram, g\d+\)), (-?\d+)\)\))");
    text = regex_replace_anchored(text, "std::bit_cast<float>(psprecomp::aot_at_load32(", float_load,
                                  "psprecomp::aot_at_loadf($1, $2)");
    static const std::regex float_store(
        R"(psprecomp::aot_at_store32\((psprecomp::aot_host\(aot_ram, g\d+\)), (-?\d+), std::bit_cast<std::uint32_t>\((fr\d+)\)\))");
    return regex_replace_anchored(text, "psprecomp::aot_at_store32(", float_store,
                                  "psprecomp::aot_at_storef($1, $2, $3)");
}

std::string lower_aot_memory_accesses(std::string text) {
    // the outer generated-unit wrapper creates one AotFastView and
    // compile-time direct chains pass it by reference across unit boundaries.
    // Lower ordinary aligned byte/half/word accesses to that shared view.
    static const std::regex access_pattern(
        R"(rt\.memory\(\)\.aot_(load|store)(8|16|32|f)\()" );
    return regex_replace_anchored(text, "rt.memory().aot_", access_pattern, "aot_mem.aot_$1$2(");
}

std::string lower_constant_fpr_accesses(std::string text) {
    // All Allegrex FPR operands emitted by the decoder are architectural
    // constants in [0,31]. Avoid helper calls/bounds branches in enormous AOT
    // functions so MSVC can keep float lanes in registers across basic blocks.
    const std::regex read_pattern(R"(ctx\.fpr_bits\(([0-9]+)\))");
    text = rewrite_matches(text, "ctx.fpr_bits(", read_pattern, [](const std::smatch &match) {
        const auto index = static_cast<std::uint32_t>(std::strtoul(match[1].str().c_str(), nullptr, 10));
        return index < 32u ? "std::bit_cast<std::uint32_t>(ctx.fpr[" + std::to_string(index) + "])" : match.str(0);
    });

    constexpr std::string_view needle = "ctx.set_fpr_bits(";
    std::size_t search = 0u;
    while ((search = text.find(needle, search)) != std::string::npos) {
        std::size_t cursor = search + needle.size();
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        const std::size_t index_begin = cursor;
        while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (cursor == index_begin) { search += needle.size(); continue; }
        const auto index = static_cast<std::uint32_t>(
            std::strtoul(text.substr(index_begin, cursor - index_begin).c_str(), nullptr, 10));
        while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) ++cursor;
        if (index >= 32u || cursor >= text.size() || text[cursor] != ',') {
            search += needle.size(); continue;
        }
        const std::size_t expression_begin = cursor + 1u;
        int depth = 1;
        bool in_string = false, in_char = false, escaped = false;
        std::size_t close = std::string::npos;
        for (cursor = expression_begin; cursor < text.size(); ++cursor) {
            const char ch = text[cursor];
            if (escaped) { escaped = false; continue; }
            if ((in_string || in_char) && ch == '\\') { escaped = true; continue; }
            if (!in_char && ch == '"') { in_string = !in_string; continue; }
            if (!in_string && ch == '\'') { in_char = !in_char; continue; }
            if (in_string || in_char) continue;
            if (ch == '(') ++depth;
            else if (ch == ')' && --depth == 0) { close = cursor; break; }
        }
        if (close == std::string::npos) { search += needle.size(); continue; }
        std::size_t first = expression_begin, last = close;
        while (first < last && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
        while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1u]))) --last;
        const std::string expression = text.substr(first, last - first);
        const std::string replacement = "ctx.fpr[" + std::to_string(index) +
            "] = std::bit_cast<float>(" + expression + ")";
        text.replace(search, close - search + 1u, replacement);
        search += replacement.size();
    }
    return text;
}

// VFPU operands in automatic AOT are encoded literals. Convert the
// generic lane/prefix helpers into compile-time templates so row/column mapping,
// scalar-vs-control selection and 1..4-lane loops disappear before MSVC sees the
// giant translation units. Dynamic-size matrix helpers remain untouched.
std::string lower_constant_vfpu_accesses(std::string text) {
    const std::regex read_prefix(
        R"(ctx\.read_vfpu_vector_with_source_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u, ([01])u\);)" );
    text = regex_replace_anchored(text, "ctx.read_vfpu_vector_with_source_prefix(", read_prefix,
        "ctx.read_vfpu_vector_with_source_prefix_ct<$2u, $3u, $4u>($1);");

    const std::regex read_plain(
        R"(ctx\.read_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = regex_replace_anchored(text, "ctx.read_vfpu_vector(", read_plain,
        "ctx.read_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex write_prefix(
        R"(ctx\.write_vfpu_vector_with_destination_prefix\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = regex_replace_anchored(text, "ctx.write_vfpu_vector_with_destination_prefix(", write_prefix,
        "ctx.write_vfpu_vector_with_destination_prefix_ct<$2u, $3u>($1);");

    const std::regex write_plain(
        R"(ctx\.write_vfpu_vector\(([A-Za-z0-9_]+), ([0-9]+)u, ([1-4])u\);)" );
    text = regex_replace_anchored(text, "ctx.write_vfpu_vector(", write_plain,
        "ctx.write_vfpu_vector_ct<$2u, $3u>($1);");

    const std::regex source_prefix_plain(
        R"(ctx\.apply_vfpu_source_prefix\(([A-Za-z0-9_]+), ([1-4])u, ([01])u\);)" );
    text = regex_replace_anchored(text, "ctx.apply_vfpu_source_prefix(", source_prefix_plain,
        "ctx.apply_vfpu_source_prefix_ct<$2u, $3u>($1);");

    const std::regex fpu_to_word(
        R"(ctx\.fpu_float_to_word\(([^,\n]+), ([0-3])u\))" );
    text = regex_replace_anchored(text, "ctx.fpu_float_to_word(", fpu_to_word,
        "ctx.fpu_float_to_word_ct<$2u>($1)");

    const std::regex vcmp(
        R"(ctx\.execute_vfpu_vcmp\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-9]+)u\);)" );
    text = regex_replace_anchored(text, "ctx.execute_vfpu_vcmp(", vcmp,
        "ctx.execute_vfpu_vcmp_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vcmov(
        R"(ctx\.execute_vfpu_vcmov\(([0-9]+)u, ([0-9]+)u, ([1-4])u, ([0-7])u, (true|false)\);)" );
    text = regex_replace_anchored(text, "ctx.execute_vfpu_vcmov(", vcmov,
        "ctx.execute_vfpu_vcmov_ct<$1u, $2u, $3u, $4u, $5>();");

    const std::regex vdot(
        R"(ctx\.execute_vfpu_vdot\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = regex_replace_anchored(text, "ctx.execute_vfpu_vdot(", vdot,
        "ctx.execute_vfpu_vdot_ct<$1u, $2u, $3u, $4u>();");

    const std::regex vscl(
        R"(ctx\.execute_vfpu_vscl\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([1-4])u\);)" );
    text = regex_replace_anchored(text, "ctx.execute_vfpu_vscl(", vscl,
        "ctx.execute_vfpu_vscl_ct<$1u, $2u, $3u, $4u>();");

    // Only real registers can be specialised: there are 128 scalar and 16
    // control registers, and the compile-time form asserts that. Data decoded as
    // an MTV can name any of 256, and the runtime form ignores those the way the
    // hardware does, so leave them as calls rather than failing the build.
    const auto specialise_scalar = [&text](std::string_view literal, const std::regex &pattern,
                                           const std::string &replacement) {
        text = rewrite_matches(text, literal, pattern, [&](const std::smatch &match) {
            return std::stoul(match[1].str()) < 144u ? match.format(replacement) : match.str(0);
        });
    };

    specialise_scalar("ctx.vfpu_scalar_bits(", std::regex(R"(ctx\.vfpu_scalar_bits\(([0-9]+)u\))"), "ctx.vfpu_scalar_bits_ct<$1u>()");
    // set_vfpu_scalar_bits second arguments in generated code stay on one line.
    specialise_scalar("ctx.set_vfpu_scalar_bits(", std::regex(R"(ctx\.set_vfpu_scalar_bits\(([0-9]+)u, ([^;\n]+)\);)"),
                      "ctx.set_vfpu_scalar_bits_ct<$1u>($2);");
    return text;
}

// Inside a block the prefixes are usually known: every consuming instruction
// resets S/T to 0xE4 and D to 0. ctx.vfpu_ctrl stays in sync; only checks and
// consume stores proven redundant are removed.
std::string lower_known_vfpu_prefixes(std::string text, VfpuPrefixState &state) {
    if (text.find("vfpu") == std::string::npos) {
        // An interpreted instruction may consume, keep or set the prefixes: none is a constant after it
        // (test 211; the fuzz test's f002). The values stay, for the old lowerings.
        if (text.find("execute_extra_instruction") != std::string::npos) state.trusted = {};
        return text;
    }
    text = lower_constant_vfpu_accesses(std::move(text));

    static const std::regex literal_prefix(
        R"(^    ctx\.vfpu_ctrl\[([0-3])u\] = 0x([0-9A-Fa-f]{8})u;\n$)");
    std::smatch match;
    if (std::regex_match(text, match, literal_prefix)) {
        const auto index = static_cast<std::size_t>(std::stoul(match[1].str()));
        if (index < state.control.size()) {
            state.control[index] = static_cast<std::uint32_t>(std::stoul(match[2].str(), nullptr, 16));
            state.trusted[index] = true;
        }
        return text;
    }

    static const std::regex raw_control_write(
        R"(vfpu_ctrl\[[0-2]u?\] *=[^=]|set_vfpu_scalar_bits\(|set_vfpu_scalar_bits_ct<1(28|29|30)u>|execute_extra_instruction|vfpu_ctrl\.|vfpu_ctrl[,)])");
    static const std::regex consume(
        R"(eat_vfpu_prefixes\(|write_vfpu_vector_with_destination_prefix|execute_vfpu_|write_vfpu_identity_matrix\()");
    std::ptrdiff_t last_raw_write = -1, last_consume = -1;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), raw_control_write); it != std::sregex_iterator(); ++it)
        last_raw_write = it->position();
    for (auto it = std::sregex_iterator(text.begin(), text.end(), consume); it != std::sregex_iterator(); ++it)
        last_consume = it->position();

    std::string lowered = text;
    if (last_raw_write < 0) {
        static const std::regex read_s(R"(ctx\.read_vfpu_vector_with_source_prefix_ct<([0-9]+)u, ([1-4])u, 0u>\()");
        static const std::regex read_t(R"(ctx\.read_vfpu_vector_with_source_prefix_ct<([0-9]+)u, ([1-4])u, 1u>\()");
        static const std::regex apply_s(R"(ctx\.apply_vfpu_source_prefix_ct<[1-4]u, 0u>\([A-Za-z0-9_]+\);)");
        static const std::regex apply_t(R"(ctx\.apply_vfpu_source_prefix_ct<[1-4]u, 1u>\([A-Za-z0-9_]+\);)");
        static const std::regex write_d(
            R"(ctx\.write_vfpu_vector_with_destination_prefix_ct<([0-9]+)u, ([1-4])u>\(([A-Za-z0-9_]+)\);)");
        if (state.control[0] == 0xE4u) {
            lowered = std::regex_replace(lowered, read_s, "ctx.read_vfpu_vector_ct<$1u, $2u>(");
            lowered = std::regex_replace(lowered, apply_s, "");
        }
        if (state.control[1] == 0xE4u) {
            lowered = std::regex_replace(lowered, read_t, "ctx.read_vfpu_vector_ct<$1u, $2u>(");
            lowered = std::regex_replace(lowered, apply_t, "");
        }
        if (state.all_default()) {
            lowered = std::regex_replace(lowered, write_d, "ctx.write_vfpu_vector_ct<$1u, $2u>($3);");
            // PSPRECOMP_NO_CROSS_QUAT_CT=1 keeps the general helper.
            static const bool cross_quat_ct = std::getenv("PSPRECOMP_NO_CROSS_QUAT_CT") == nullptr;
            static const std::regex cross_quat(R"(ctx\.execute_vfpu_cross_quat\(([0-9]+)u, ([0-9]+)u, ([0-9]+)u, ([34])u\);)");
            if (cross_quat_ct)
                lowered = std::regex_replace(lowered, cross_quat, "ctx.execute_vfpu_cross_quat_ct<$1u, $2u, $3u, $4u>();");
        }
        else if (state.control[2] == 0u)
            lowered = std::regex_replace(lowered, write_d,
                                         "ctx.write_vfpu_vector_ct<$1u, $2u>($3); ctx.eat_vfpu_prefixes();");

        // (test 211) Prefixes established in this block go in as template arguments, so their decoding
        // folds away. Decimal, for numbers() below; 4294967295 (kRuntimePrefix) reads at run time.
        static const bool known_prefixes = std::getenv("PSPRECOMP_NO_KNOWN_VFPU_PREFIXES") == nullptr;
        const auto known = [&](std::size_t i) { return state.control[i].has_value() && state.trusted[i]; };
        const auto value = [&](std::size_t i) { return std::to_string(known(i) ? *state.control[i] : 0xFFFFFFFFu) + "u"; };
        static const std::regex read_known[2] = {
            std::regex(R"(ctx\.read_vfpu_vector_with_source_prefix_ct<([0-9]+)u, ([1-4])u, 0u>\()"),
            std::regex(R"(ctx\.read_vfpu_vector_with_source_prefix_ct<([0-9]+)u, ([1-4])u, 1u>\()")};
        static const std::regex write_known(
            R"(ctx\.write_vfpu_vector_with_destination_prefix_ct<([0-9]+)u, ([1-4])u>\(([A-Za-z0-9_]+)\);)");
        static const std::regex operation(R"(ctx\.execute_vfpu_(vdot|vscl|vcmov)_ct<([^>]*)>\(\))");
        if (known_prefixes) {
            for (const std::size_t i : {0u, 1u})
                if (known(i) && *state.control[i] != 0xE4u)
                    lowered = std::regex_replace(lowered, read_known[i], "ctx.read_vfpu_vector_with_source_prefix_ct<$1u, $2u, " +
                                                                             std::to_string(i) + "u, " + value(i) + ">(");
            if (known(2) && *state.control[2] != 0u)
                lowered = std::regex_replace(lowered, write_known,
                                             "ctx.write_vfpu_vector_with_destination_prefix_ct<$1u, $2u, " + value(2) + ">($3);");
            if (known(0) || known(1) || known(2))
                lowered = std::regex_replace(lowered, operation, "ctx.execute_vfpu_$1_ct<$2, " + value(0) + ", " +
                                                                     value(1) + ", " + value(2) + ">()");
        }
    }

    // vt5650 and plain matrix writes leave the prefixes as they were.
    if (text.find("execute_vfpu_vt5650") != std::string::npos || text.find("write_vfpu_matrix") != std::string::npos)
        state.forget();
    else if (last_consume >= 0 && last_consume > last_raw_write) state.set_default();
    else if (last_raw_write >= 0) state.forget();
    return lowered;
}

bool write_text_if_changed(const std::filesystem::path &path, const std::string &text) {
    if (std::ifstream existing(path, std::ios::binary); existing) {
        const std::string old((std::istreambuf_iterator<char>(existing)), std::istreambuf_iterator<char>());
        if (old == text) return false;
    }
    const auto temporary = path.string() + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) throw psprecomp::Error("Cannot create generated file: " + path.string());
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    std::filesystem::rename(temporary, path);
    return true;
}

int generate_auto(const std::filesystem::path &elf_path,
                  const std::filesystem::path &output_dir,
                  std::uint32_t load_base,
                  std::uint32_t unit_span_bytes,
                  bool chain_units = true,
                  const std::vector<psprecomp::ExecutableRange> &extra_code_ranges = {}) {
    const auto started = std::chrono::steady_clock::now();
    // Progress goes to stderr and is flushed per line so `tail -f` on a log
    // shows how far a long generation has advanced.
    const auto progress = [&](const std::string &message) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - started).count();
        std::cerr << "[psp_recomp " << elapsed << "s] " << message << std::endl;
    };
    const auto elf = psprecomp::Elf32Image::from_file(elf_path);
    psprecomp::GuestMemory memory(elf.required_ram_size(load_base));
    (void)elf.load_and_relocate(memory, load_base);
    progress("analyzing executable");
    std::vector<psprecomp::PspImport> imports;
    if (const auto module = elf.find_module_info(memory, load_base)) imports = elf.scan_imports(memory, *module);
    std::set<std::uint32_t> import_stubs;
    for (const auto &import : imports) import_stubs.insert(import.stub_address);
    const auto program = psprecomp::analyze_program(elf, memory, load_base, 131072u, extra_code_ranges);
    if (program.executable_ranges.empty()) throw psprecomp::Error("ELF has no executable ranges");

    progress("analysis done: " + std::to_string(program.functions.size()) + " functions, " +
             std::to_string(program.covered_labels.size()) + " instructions");
    std::filesystem::create_directories(output_dir);
    const std::uint32_t executable_base = program.executable_ranges.front().start;

    // Emit every instruction word of the executable sections, and make every one
    // of them a dispatcher entry. Static analysis cannot resolve every computed
    // jump (switch tables, virtual calls, overlay trampolines), so control can
    // arrive at an address the CFG walk never reached; anything not emitted
    // would stop the runtime. Words that are data decode to a trap instead.
    std::set<std::uint32_t> emitted_pcs;
    for (const auto &range : program.executable_ranges) {
        for (std::uint32_t pc = range.start; pc + 4u <= range.end; pc += 4u) emitted_pcs.insert(pc);
    }
    // PSPRECOMP_SKIP_UNREACHED=1 (with PSPRECOMP_REAL_ENTRIES): compile only
    // what the analysis reached, delay slots and import stubs included. Words
    // it never reached are mostly data that decodes as instructions; if one
    // is code after all, the interpreter runs it and logs its address, which
    // PSPRECOMP_ENTRY_SEEDS_FILE then feeds back into the analysis' reach.
    if (g_real_entries && std::getenv("PSPRECOMP_SKIP_UNREACHED") != nullptr) {
        std::set<std::uint32_t> reached;
        for (const auto pc : program.covered_labels) {
            if (!emitted_pcs.contains(pc)) continue;
            reached.insert(pc);
            if (psprecomp::decode_allegrex(memory.load32(pc)).has_delay_slot() && emitted_pcs.contains(pc + 4u))
                reached.insert(pc + 4u);
        }
        for (const auto stub : import_stubs)
            if (emitted_pcs.contains(stub)) reached.insert(stub);
        progress("skipping " + std::to_string(emitted_pcs.size() - reached.size()) + " unreached words of " +
                 std::to_string(emitted_pcs.size()));
        emitted_pcs = std::move(reached);
    }
    std::set<std::uint32_t> real_entries;
    if (g_real_entries) {
        real_entries = program.covered_entry_labels;
        for (const auto &[seed, name] : program.seeds) { (void)name; real_entries.insert(seed); }
        for (const auto stub : import_stubs) real_entries.insert(stub);
        std::set<std::uint32_t> delay_slots;
        // Static targets of every word, analysed or not: unanalysed code keeps
        // a label per word, but its branches may land in analysed code.
        for (const auto pc : emitted_pcs) {
            const auto decoded = psprecomp::decode_allegrex(memory.load32(pc));
            if (!decoded.has_delay_slot()) continue;
            if (program.covered_labels.contains(pc)) delay_slots.insert(pc + 4u);
            real_entries.insert(pc + 8u); // call continuation / fallthrough
            if (is_branch(decoded.kind))
                real_entries.insert(pc + 4u + static_cast<std::uint32_t>(static_cast<std::int32_t>(decoded.immediate) * 4));
            else if (decoded.kind == psprecomp::OpcodeKind::J || decoded.kind == psprecomp::OpcodeKind::Jal)
                real_entries.insert(((pc + 4u) & 0xF0000000u) | (decoded.target << 2u));
        }
        // A unit's last instruction falls through into the next unit by
        // leaving with ctx.pc at the next unit's first word.
        for (const auto pc : emitted_pcs)
            if ((pc - executable_base) % unit_span_bytes == 0u) real_entries.insert(pc);
        // Code the analysis never reached: unknown structure, keep every word.
        for (const auto pc : emitted_pcs)
            if (!program.covered_labels.contains(pc) && !delay_slots.contains(pc)) real_entries.insert(pc);
        if (const char *file = std::getenv("PSPRECOMP_ENTRY_SEEDS_FILE")) {
            std::ifstream in(file);
            std::string word;
            std::size_t added = 0u;
            while (in >> word) {
                if (word.empty() || word[0] == '#') { std::getline(in, word); continue; }
                const auto value = static_cast<std::uint32_t>(std::stoul(word, nullptr, 16));
                added += real_entries.insert(value).second ? 1u : 0u;
            }
            progress("entry seeds file added " + std::to_string(added) + " entries");
        }
        std::erase_if(real_entries, [&](std::uint32_t pc) { return !emitted_pcs.contains(pc); });
        progress("real entries: " + std::to_string(real_entries.size()) + " of " +
                 std::to_string(emitted_pcs.size()) + " words");
    }
    if (g_function_units) {
        // Unit starts: every analysed function entry and seed, and the first
        // word of each executable range. A unit runs to the next start.
        // An address a run of the game reached (PSPRECOMP_ENTRY_SEEDS_FILE) is
        // usually the middle of a function the analysis had not reached, not
        // its start: it extends what is compiled and becomes a label, but it
        // must not cut a unit in two, or a hot loop turns into calls.
        std::set<std::uint32_t> starts;
        for (const auto &[seed, name] : program.seeds) {
            if (name == "profiled_entry" || name == "jump_table_target" || name == "pointer_table_target") continue;
            if (emitted_pcs.contains(seed)) starts.insert(seed);
        }
        for (const auto &range : program.executable_ranges) {
            const auto first = emitted_pcs.lower_bound(range.start);
            if (first != emitted_pcs.end() && *first < range.end) starts.insert(*first);
        }
        g_function_unit_starts.assign(starts.begin(), starts.end());
        g_function_unit_end = emitted_pcs.empty() ? 0u : *emitted_pcs.rbegin() + 4u;
        // Every unit start is entered from outside the unit, by a call or by
        // fallthrough out of the previous unit.
        if (g_real_entries) real_entries.insert(starts.begin(), starts.end());
        progress("function units: " + std::to_string(starts.size()));
    }
    const std::set<std::uint32_t> &global_entries = g_real_entries ? real_entries : emitted_pcs;

    struct Unit {
        std::uint32_t bucket{};  // unit number (bucket in fixed-span mode)
        std::uint32_t file{};    // source file the unit is written to
        std::set<std::uint32_t> instructions;
        std::set<std::uint32_t> entries;
    };
    std::map<std::uint32_t, Unit> units_by_bucket;
    const auto unit_number_of = [&](std::uint32_t pc) {
        return g_function_units ? *function_unit_of(pc) : (pc - executable_base) / unit_span_bytes;
    };
    for (const auto pc : emitted_pcs) {
        const std::uint32_t bucket = unit_number_of(pc);
        auto &unit = units_by_bucket[bucket];
        unit.bucket = bucket;
        if (unit.instructions.empty()) unit.file = (pc - executable_base) / unit_span_bytes;
        unit.instructions.insert(pc);
    }
    for (const auto entry : global_entries) {
        const std::uint32_t bucket = unit_number_of(entry);
        auto it = units_by_bucket.find(bucket);
        if (it != units_by_bucket.end() && it->second.instructions.contains(entry)) it->second.entries.insert(entry);
    }

    std::vector<Unit> units;
    units.reserve(units_by_bucket.size());
    for (auto &[bucket, unit] : units_by_bucket) {
        (void)bucket;
        if (!unit.entries.empty()) units.push_back(std::move(unit));
    }
    std::set<std::uint32_t> unit_indices;
    for (const auto &unit : units) unit_indices.insert(unit.bucket);

    // assign the same compact entry ids used by each unit's dense
    // dispatcher globally before emission. Fixed cross-unit edges can pass the
    // destination id directly and skip the target unit's PC->entry table lookup.
    std::map<std::uint32_t, std::uint16_t> direct_entry_ids;
    for (const auto &unit : units) {
        std::uint16_t id = 1u;
        for (const auto label : unit.entries) direct_entry_ids[label] = id++;
    }

    // External declarations let fixed cross-unit edges become native direct
    // calls. Under MSVC /GL + /LTCG the linker can optimize across these TUs
    // instead of forcing every known edge through a function-pointer branch.
    const std::string units_header_name = g_symbol_prefix + "_units.hpp";
    const auto units_header_path = output_dir / units_header_name;
    std::ostringstream units_header;
    units_header << "#pragma once\n\n#include <cstdint>\n#include \"psprecomp/corpus_abi.hpp\"\n\n";
    if (block_counts_enabled()) units_header << "extern \"C\" std::uint32_t psprecomp_block_counts[];\n";
    for (const auto &[address, name] : native_functions())
        units_header << "extern \"C\" void " << name << "(psprecomp::AllegrexContext &, psprecomp::CorpusRuntime &);\n";
    units_header << "#if defined(__GNUC__)\n#define PSPRECOMP_COLD_LABEL __attribute__((cold))\n#else\n"
                    "#define PSPRECOMP_COLD_LABEL\n#endif\n";
    units_header << "namespace psprecomp {\n";
    for (const auto &unit : units) {
        units_header << "void " << generated_unit_cpp_name(unit.bucket)
                     << "(CorpusRuntime &, AllegrexContext &);\n";
        units_header << "void " << generated_unit_cpp_entry_name(unit.bucket)
                     << "(CorpusRuntime &, AllegrexContext &, std::uint16_t, AotFastView &);\n";
    }
    units_header << "} // namespace psprecomp\n";
    (void)write_text_if_changed(units_header_path, units_header.str());

    std::set<std::filesystem::path> expected_cpp;
    std::size_t rewritten_units = 0u;
    std::size_t registered_entries = 0u;
    std::size_t unit_number = 0u;
    // Source text per file; in function-unit mode many units share a file.
    std::map<std::filesystem::path, std::string> file_text;
    std::map<std::filesystem::path, std::set<std::size_t>> file_hooks;  // PSPRECOMP_HOOKS_FILE
    for (const auto &unit : units) {
        ++unit_number;
        std::ostringstream suffix;
        suffix << std::setfill('0') << std::setw(4) << (g_function_units ? unit.file : unit.bucket);
        const std::string suffix_text = suffix.str();
        const auto path = output_dir / ("generated_unit_" + suffix_text + ".cpp");
        expected_cpp.insert(path.filename());

        const GeneratedFunctionInput generated_unit{
            generated_unit_cpp_name(unit.bucket),
            g_function_units ? *unit.instructions.begin() : executable_base + unit.bucket * unit_span_bytes,
            unit.instructions,
            unit.entries,
            executable_base,
            chain_units ? unit_span_bytes : 0u,
            chain_units || g_function_units ? &direct_entry_ids : nullptr,
            &import_stubs,
            chain_units ? &unit_indices : nullptr,
        };

        progress("unit " + std::to_string(unit_number) + "/" + std::to_string(units.size()) + " " +
                 path.filename().string() + ": " + std::to_string(unit.instructions.size()) +
                 " instructions, " + std::to_string(unit.entries.size()) + " entries");
        std::ostringstream out;
        if (!file_text.contains(path))
            out << g_fast_memory_defines << "#include \"psprecomp/corpus_abi.hpp\"\n#include \"" << units_header_name << "\"\n#include <atomic>\n#include <bit>\n#include <cmath>\n#include <cstdint>\n#include <limits>\n\n";
        out << "namespace psprecomp {\n";
        // The register-cache lowering passes (per-basic-block GPR/FPR caches and
        // the cross-unit hot-register cache) are deliberately absent.  They kept
        // large numbers of guest registers live in C++ locals and in a second
        // long-lived object alongside AllegrexContext; inside the ~10,000-line
        // single functions emitted here, that drove MSVC's optimizer past the
        // point where it converges.  Affected units never finished compiling and
        // each grew past 2 GB, exhausting system memory during a normal build.
        // This pipeline matches the last configuration observed booting on
        // hardware.
        const std::string unit_label = "unit " + std::to_string(unit_number) + "/" + std::to_string(units.size());
        static const bool unit_prefixes_enabled = std::getenv("PSPRECOMP_NO_UNIT_VFPU_PREFIXES") == nullptr;
        bool prefixes_consistent = unit_prefixes_enabled;
        std::string source;
        if (unit_prefixes_enabled)
            source = emit_function_source(generated_unit, memory, generated_unit.name, true, &prefixes_consistent);
        if (!prefixes_consistent) source = emit_function_source(generated_unit, memory, generated_unit.name);
        progress(unit_label + " emitted " + std::to_string(source.size() / 1024u) + " KiB, lowering GPR writes");
        source = lower_constant_gpr_writes(source);
        progress(unit_label + " lowering FPR accesses");
        source = lower_constant_fpr_accesses(source);
        progress(unit_label + " lowering memory accesses");
        source = lower_aot_memory_accesses(source);
        progress(unit_label + " lowering VFPU accesses");
        source = lower_constant_vfpu_accesses(source);
        if (g_gpr_locals) {
            if (g_vfpu_locals) {
                progress(unit_label + " lowering matrix blocks");
                source = lower_matrix_blocks(source);
                progress(unit_label + " lowering VFPU lanes to elements");
                source = lower_vfpu_elements(source);
            }
            progress(unit_label + " lowering GPRs to locals");
            source = lower_gpr_locals(source);
            if (g_host_addressing) {
                progress(unit_label + " lowering memory accesses to host addresses");
                source = lower_host_addressing(source);
            }
        }
        for (const std::size_t hook : insert_hooks(source)) file_hooks[path].insert(hook);
        out << extra_instruction_declaration(source) << source;
        out << "void register_" << g_symbol_prefix << "_unit_" << unit.bucket << "(CorpusRuntime &runtime) {\n";
        // The fast unit table describes one contiguous corpus, so only the main
        // executable installs itself there; overlay corpora rely on per-address
        // registration and the generic chain path.
        if (chain_units && !g_function_units) {
            out << "    runtime.register_generated_unit(" << unit.bucket << "u, "
                << psprecomp::hex32(generated_unit.address) << "u, " << unit_span_bytes
                << "u, &" << generated_unit.name << ", &"
                << generated_unit_cpp_entry_name(unit.bucket) << ");\n";
        }
        for (const auto label : unit.entries) {
            // The runtime treats names starting with recomp_unit_ as chainable.
            out << "    runtime.register_function(" << psprecomp::hex32(label) << "u, &"
                << generated_unit.name << ", \"recomp_unit_" << generated_unit.name << "\");\n";
            ++registered_entries;
        }
        out << "}\n} // namespace psprecomp\n";
        file_text[path] += out.str();
        progress("unit " + std::to_string(unit_number) + "/" + std::to_string(units.size()) + " written");
    }
    // Hooked files: the hooks' headers and register spelling go after the
    // file's own includes, their start-up statements at its end.
    std::set<std::size_t> hooks_placed;
    for (const auto &[path, used] : file_hooks) {
        std::string &text = file_text[path];
        std::set<std::string> includes;
        std::string installed;
        for (const std::size_t index : used) {
            const Hook &hook = g_hooks[index];
            includes.insert(hook.includes.begin(), hook.includes.end());
            if (!hook.installed.empty())
                installed += "static const bool hook_installed_" + psprecomp::hex32(hook.address).substr(2u) + "_" +
                             std::to_string(index) + " = (" + hook.installed + ", true);\n";
            hooks_placed.insert(index);
        }
        // (The markers let tools/apply_hooks.py find and replace both blocks.)
        std::string head = "// hooks (PSPRECOMP_HOOKS_FILE)\n#undef PSPRECOMP_HOOK_GPR\n#define PSPRECOMP_HOOK_GPR(n) ";
        head += g_gpr_locals ? "g##n\n" : "ctx.gpr[n]\n";
        for (const std::string &include : includes) head += "#include \"" + include + "\"\n";
        head += "// end of hooks\n";
        const std::string anchor = "#include \"" + units_header_name + "\"\n";
        const auto at = text.find(anchor);
        if (at == std::string::npos) throw psprecomp::Error("hooks: no include block in " + path.string());
        text.insert(at + anchor.size(), head);
        if (!installed.empty())
            text += "namespace psprecomp {  // hooks: start-up statements\n" + installed + "}  // end of hooks\n";
    }
    // A hook that went nowhere is an error, not a silent no-op: its label is
    // not in this corpus (another overlay's, or the code moved).
    for (std::size_t i = 0; i < g_hooks.size(); ++i)
        if (!hooks_placed.contains(i))
            throw psprecomp::Error("hook " + psprecomp::hex32(g_hooks[i].address) +
                                   ": no generated code has that label");
    for (const auto &[path, text] : file_text) rewritten_units += write_text_if_changed(path, text) ? 1u : 0u;

    const std::string registry_function =
        g_symbol_prefix == "recomp" ? "register_generated_functions" : "register_" + g_symbol_prefix + "_functions";
    const auto registry_path = output_dir / (g_symbol_prefix == "recomp" ? "generated_registry.cpp"
                                                                        : g_symbol_prefix + "_registry.cpp");
    expected_cpp.insert(registry_path.filename());
    std::ostringstream registry;
    registry << "#include \"psprecomp/corpus_abi.hpp\"\n#include <cstdint>\n\nnamespace psprecomp {\n";
    for (const auto &unit : units)
        registry << "void register_" << g_symbol_prefix << "_unit_" << unit.bucket << "(CorpusRuntime &runtime);\n";
    registry << "\n";
    write_import_wrappers(registry, imports);
    // Which executable this corpus was generated from, so a loader can refuse
    // a corpus library that belongs to another edition of the game.
    registry << "const char *" << (g_symbol_prefix == "recomp" ? std::string("generated_corpus")
                                                               : g_symbol_prefix + "_corpus")
             << "_source_sha256() { return \"" << psprecomp::sha256_file(elf_path) << "\"; }\n\n";
    registry << "void " << registry_function << "(CorpusRuntime &runtime) {\n";
    for (const auto &unit : units) registry << "    register_" << g_symbol_prefix << "_unit_" << unit.bucket << "(runtime);\n";
    for (std::size_t i = 0; i < imports.size(); ++i) {
        registry << "    runtime.register_function(" << psprecomp::hex32(imports[i].stub_address)
                 << "u, &import_" << i << ", \"" << cpp_escape(imports[i].library)
                 << "::" << psprecomp::hex32(imports[i].nid) << "\");\n";
    }
    registry << "}\n} // namespace psprecomp\n";
    const bool registry_rewritten = write_text_if_changed(registry_path, registry.str());

    for (const auto &entry : std::filesystem::directory_iterator(output_dir)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".cpp" ||
            !entry.path().filename().string().starts_with("generated_")) continue;
        if (!expected_cpp.contains(entry.path().filename())) std::filesystem::remove(entry.path());
    }

    std::ostringstream report;
    report << "{\n"
           << "  \"mode\": \"automatic_global_cfg\",\n"
           << "  \"emission\": \"single_copy_basic_blocks\",\n"
           << "  \"partitioning\": \"fixed_executable_address_span\",\n"
           << "  \"discovered_function_seeds\": " << program.seeds.size() << ",\n"
           << "  \"unique_emitted_instructions\": " << program.covered_labels.size() << ",\n"
           << "  \"unique_registered_block_entries\": " << registered_entries << ",\n"
           << "  \"translation_units\": " << units.size() << ",\n"
           << "  \"rewritten_translation_units\": " << rewritten_units << ",\n"
           << "  \"registry_rewritten\": " << (registry_rewritten ? "true" : "false") << ",\n"
           << "  \"import_wrappers\": " << imports.size() << ",\n"
           << "  \"unit_span_bytes\": " << unit_span_bytes << ",\n"
           << "  \"loop_regions\": " << g_loop_stats.regions << ",\n"
           << "  \"loop_region_segments\": " << g_loop_stats.region_segments << ",\n"
           << "  \"loop_region_max_rounds\": " << g_loop_stats.max_rounds << ",\n"
           << "  \"hooks_inserted\": " << g_hooks_inserted << "\n"
           << "}\n";
    write_text_if_changed(output_dir / "auto_codegen_report.json", report.str());

    std::cout << "Automatic global codegen completed\n"
              << "  function seeds:    " << program.seeds.size() << "\n"
              << "  emitted code PCs:  " << program.covered_labels.size() << "\n"
              << "  registered blocks: " << registered_entries << "\n"
              << "  source units:      " << units.size() << "\n"
              << "  rewritten units:   " << rewritten_units << "\n"
              << "  import wrappers:   " << imports.size() << "\n";
    if (!g_register_summaries.empty())
        std::cout << "  register summaries: " << g_summary_calls << " calls with a callee's summary, " << g_entry_stub_bodies
                  << " bodies with entry stubs\n";
    if (!g_vfpu_local_functions.empty())
        std::cout << "  VFPU locals:       " << g_vfpu_locals_lowered << " bodies (of " << g_vfpu_local_functions.size()
                  << " listed functions)\n";
    if (g_inline_calls != 0u)
        std::cout << "  inlined calls:     " << g_inlined_sites << " call sites of " << g_inlined_targets.size()
                  << " functions (straight-line, up to " << g_inline_calls << " instructions)\n";
    if (!g_function_locals.empty())
        std::cout << "  whole-function locals: " << g_function_locals_lowered << " bodies (of "
                  << g_function_locals.size() << " listed functions, leaf copies included)\n";
    if (g_self_loops)
        std::cout << "  loop regions:      " << g_loop_stats.regions << " (" << g_loop_stats.region_segments
                  << " blocks; the analysis needed at most " << g_loop_stats.max_rounds << " rounds)\n";
    if (!g_hooks.empty()) std::cout << "  hooks inserted:    " << g_hooks_inserted << "\n";
    std::cout << "  output:            " << output_dir.string() << "\n";
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    g_real_entries = std::getenv("PSPRECOMP_REAL_ENTRIES") != nullptr;
    if (const char *fast_memory = std::getenv("PSPRECOMP_FAST_MEMORY")) {
        g_fast_memory_defines = "#define PSPRECOMP_AOT_UNIFIED_LIMIT 1\n#define PSPRECOMP_AOT_ASSUME_NO_WRITE_WATCH 1\n#define PSPRECOMP_AOT_PRODUCTION_FASTPATHS 1\n";
        if (std::string_view(fast_memory) == "nomirror")
            g_fast_memory_defines += "#define PSPRECOMP_AOT_NO_MIRROR_FASTPATH 1\n";
    }
    // PSPRECOMP_UNCHECKED_MEMORY=<mask>: memory accesses mask the address into
    // RAM with no range check. The host must run with PSPRECOMP_VRAM_IN_RAM.
    if (const char *mask = std::getenv("PSPRECOMP_UNCHECKED_MEMORY")) {
        g_fast_memory_defines += std::string("#define PSPRECOMP_AOT_RAM_MASK ") + mask + "u\n";
        // Host addressing (on by default with the masked view; =0 turns it off):
        // see lower_host_addressing.
        const char *host = std::getenv("PSPRECOMP_AOT_HOST_ADDRESSING");
        g_host_addressing = host == nullptr || std::string_view(host) != "0";
    }
    if (const char *units_mode = std::getenv("PSPRECOMP_UNITS"))
        g_function_units = std::string_view(units_mode) == "functions";
    if (g_function_units && !g_real_entries) {
        std::cerr << "PSPRECOMP_UNITS=functions needs PSPRECOMP_REAL_ENTRIES=1\n";
        return 2;
    }
    g_gpr_locals = std::getenv("PSPRECOMP_GPR_LOCALS") != nullptr;
    g_gpr_locals_block = g_gpr_locals && std::string_view(std::getenv("PSPRECOMP_GPR_LOCALS")) == "block";
    g_gpr_locals_view_only = g_gpr_locals && std::string_view(std::getenv("PSPRECOMP_GPR_LOCALS")) == "view";
    g_gpr_locals_abi = g_gpr_locals && std::string_view(std::getenv("PSPRECOMP_GPR_LOCALS")) == "abi";
    g_inline_unaligned = std::getenv("PSPRECOMP_INLINE_UNALIGNED") != nullptr;
    g_fast_calls = std::getenv("PSPRECOMP_FAST_CALLS") != nullptr;
    if (const char *n = std::getenv("PSPRECOMP_INLINE_CALLS")) g_inline_calls = static_cast<std::uint32_t>(std::strtoul(n, nullptr, 10));
    g_self_loops = g_gpr_locals_block && (std::getenv("PSPRECOMP_LOOP_LOCALS") != nullptr || std::getenv("PSPRECOMP_SELF_LOOPS") != nullptr);
    if (const char *list = std::getenv("PSPRECOMP_FUNCTION_LOCALS"); list != nullptr && std::string_view(list) == "@all")
        g_function_locals_all = true;
    else if (const char *list = std::getenv("PSPRECOMP_FUNCTION_LOCALS")) {
        std::string text(list);
        for (std::size_t at = 0u; at < text.size();) {
            const std::size_t end = std::min(text.find(',', at), text.size());
            const std::string item = text.substr(at, end - at);
            if (!item.empty()) g_function_locals.insert(static_cast<std::uint32_t>(std::stoul(item, nullptr, 16)));
            at = end + 1u;
        }
    }
    if (const char *path = std::getenv("PSPRECOMP_REGISTER_SUMMARIES")) {
        std::ifstream in(path);
        if (!in) throw std::runtime_error(std::string("PSPRECOMP_REGISTER_SUMMARIES: cannot read ") + path);
        for (std::string line; std::getline(in, line);) {
            if (line.empty() || line[0] == '#') continue;
            std::istringstream fields(line);
            std::string address, reads, writes;
            if (!(fields >> address >> reads >> writes)) continue;
            g_register_summaries[static_cast<std::uint32_t>(std::stoul(address, nullptr, 16))] = {
                static_cast<std::uint32_t>(std::stoul(reads, nullptr, 16)),
                static_cast<std::uint32_t>(std::stoul(writes, nullptr, 16))};
        }
    }
    if (const char *mode = std::getenv("PSPRECOMP_LOOP_LOCALS"); mode != nullptr && std::string_view(mode) == "always")
        g_loops_always = g_self_loops;
    g_gpr_locals_check = std::getenv("PSPRECOMP_GPR_LOCALS_CHECK") != nullptr;
    g_fpr_locals = g_gpr_locals && !g_gpr_locals_view_only && std::getenv("PSPRECOMP_FPR_LOCALS") != nullptr;
    g_vfpu_locals = g_fpr_locals && std::getenv("PSPRECOMP_VFPU_LOCALS") != nullptr;
    if (const char *list = std::getenv("PSPRECOMP_VFPU_LOCALS_FUNCTIONS")) {
        std::string text(list);
        for (std::size_t at = 0u; at < text.size();) {
            const std::size_t end = std::min(text.find(',', at), text.size());
            const std::string item = text.substr(at, end - at);
            if (!item.empty()) g_vfpu_local_functions.insert(static_cast<std::uint32_t>(std::stoul(item, nullptr, 16)));
            at = end + 1u;
        }
    }
    try {
        if (argc >= 4 && std::string_view(argv[2]) == "--auto") {
            std::vector<std::string> positional;
            std::vector<psprecomp::ExecutableRange> extra_code;
            for (int i = 4; i < argc; ++i) {
                const std::string_view option(argv[i]);
                // A prefixed corpus (an overlay) gets its own symbol names and
                // stays out of the main executable's fast unit table.
                if (option == "--prefix" && i + 1 < argc) {
                    g_symbol_prefix = argv[++i];
                    continue;
                }
                // Code outside the executable sections, as START-END (end
                // exclusive), for an executable whose linker put code in data.
                if (option == "--code" && i + 1 < argc) {
                    const std::string range(argv[++i]);
                    const auto dash = range.find('-');
                    if (dash == std::string::npos) throw psprecomp::Error("--code takes START-END");
                    extra_code.push_back({static_cast<std::uint32_t>(std::stoul(range.substr(0, dash), nullptr, 0)),
                                          static_cast<std::uint32_t>(std::stoul(range.substr(dash + 1), nullptr, 0))});
                    continue;
                }
                // A function whose calls must all reach the runtime's lookup,
                // for a host replacement (g_dispatch_calls). Repeatable.
                if (option == "--dispatch-call" && i + 1 < argc) {
                    g_dispatch_calls.insert(static_cast<std::uint32_t>(std::stoul(argv[++i], nullptr, 0)));
                    continue;
                }
                positional.emplace_back(option);
            }
            const std::uint32_t load_base = !positional.empty()
                ? static_cast<std::uint32_t>(std::stoul(positional[0], nullptr, 0))
                : psprecomp::kDefaultPspUserLoadBase;
            const std::uint32_t unit_span = positional.size() > 1u
                ? static_cast<std::uint32_t>(std::stoul(positional[1], nullptr, 0))
                : 0x4000u;
            if (positional.size() > 2u) {
                std::cerr << "Usage: psp_recomp <ELF> --auto <generated_dir> [load_base_hex] [unit_span_bytes]"
                          << " [--prefix <symbol_prefix>] [--code START-END ...]\n";
                return 2;
            }
            if (unit_span == 0u || (unit_span & 3u) != 0u) throw psprecomp::Error("unit_span_bytes must be non-zero and 4-byte aligned");
            if (const char *hooks = std::getenv("PSPRECOMP_HOOKS_FILE"); hooks != nullptr && *hooks != '\0') {
                g_hooks = load_hooks(hooks);
                for (const auto &hook : g_hooks) g_hook_addresses.insert(hook.address);
                // A replace hook stores the GPR and FPR locals; VFPU locals would
                // need their own store and reload, which it does not write.
                if (g_vfpu_locals && !g_hooks.empty())
                    throw psprecomp::Error("PSPRECOMP_HOOKS_FILE does not support PSPRECOMP_VFPU_LOCALS");
            }
            return generate_auto(argv[1], argv[3], load_base, unit_span, g_symbol_prefix == "recomp", extra_code);
        }
        if (argc == 4) {
            if (const char *hooks = std::getenv("PSPRECOMP_HOOKS_FILE"); hooks != nullptr && *hooks != '\0')
                throw psprecomp::Error("PSPRECOMP_HOOKS_FILE needs --auto generation");
            return generate_manual(argv[1], argv[2], argv[3]);
        }
        std::cerr << "Usage:\n"
                  << "  psp_recomp <ELF> <functions.csv> <generated_manifest.cpp>\n"
                  << "  psp_recomp <ELF> --auto <generated_dir> [load_base_hex] [unit_span_bytes]"
                  << " [--prefix <symbol_prefix>] [--code START-END ...]\n";
        return 2;
    } catch (const std::exception &e) {
        std::cerr << "psp_recomp error: " << e.what() << "\n";
        return 1;
    }
}
