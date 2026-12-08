#include "psprecomp/program_analysis.hpp"

#include "psprecomp/common.hpp"
#include "psprecomp/decoder.hpp"

#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include <array>
#include <deque>
#include <limits>
#include <optional>
#include <unordered_map>

namespace psprecomp {
namespace {

std::vector<ExecutableRange> executable_ranges_for(const Elf32Image &elf, std::uint32_t load_base) {
    constexpr std::uint32_t kShtProgbits = 1u;
    constexpr std::uint32_t kShfExecinstr = 4u;
    std::vector<ExecutableRange> ranges;
    // Commercial PSP executables commonly ship a single RWX PT_LOAD that also
    // holds .rodata/.data. When section headers describe the code, restrict the
    // analysis to SHF_EXECINSTR sections that are backed by a loaded segment so
    // data words are never decoded as instructions. Zero-sized placeholder
    // sections (e.g. overlay descriptors) are ignored.
    for (const auto &section : elf.sections()) {
        if (section.type != kShtProgbits || (section.flags & kShfExecinstr) == 0u || section.size == 0u) continue;
        const std::uint32_t start = elf.section_runtime_address(section, load_base);
        const std::uint64_t end64 = static_cast<std::uint64_t>(start) + section.size;
        if (end64 > std::numeric_limits<std::uint32_t>::max()) continue;
        bool loaded = false;
        for (std::size_t i = 0; i < elf.segments().size() && !loaded; ++i) {
            const auto &segment = elf.segments()[i];
            if (segment.type != 1u || segment.file_size == 0u) continue;
            const std::uint64_t segment_start = elf.segment_runtime_address(i, load_base);
            loaded = start >= segment_start && end64 <= segment_start + segment.file_size;
        }
        if (loaded) ranges.push_back({start, static_cast<std::uint32_t>(end64)});
    }
    if (!ranges.empty()) {
        std::sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
        return ranges;
    }
    for (std::size_t i = 0; i < elf.segments().size(); ++i) {
        const auto &segment = elf.segments()[i];
        if (segment.type != 1u || (segment.flags & 1u) == 0u || segment.file_size == 0u) continue;
        const std::uint32_t start = elf.segment_runtime_address(i, load_base);
        const std::uint64_t end64 = static_cast<std::uint64_t>(start) + segment.file_size;
        if (end64 > std::numeric_limits<std::uint32_t>::max()) continue;
        ranges.push_back({start, static_cast<std::uint32_t>(end64)});
    }
    std::sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    return ranges;
}

std::uint32_t direct_jump_target(std::uint32_t pc, const DecodedInstruction &decoded) {
    return ((pc + 4u) & 0xF0000000u) | (decoded.target << 2u);
}

std::uint32_t branch_target(std::uint32_t pc, const DecodedInstruction &decoded) {
    const auto displacement = static_cast<std::int32_t>(decoded.immediate) * 4;
    return pc + 4u + static_cast<std::uint32_t>(displacement);
}

bool is_conditional_branch(OpcodeKind kind) {
    switch (kind) {
    case OpcodeKind::Beq: case OpcodeKind::Bne: case OpcodeKind::Beql: case OpcodeKind::Bnel:
    case OpcodeKind::Blez: case OpcodeKind::Bgtz: case OpcodeKind::Blezl: case OpcodeKind::Bgtzl:
    case OpcodeKind::Bltz: case OpcodeKind::Bgez: case OpcodeKind::Bltzl: case OpcodeKind::Bgezl:
    case OpcodeKind::Bltzal: case OpcodeKind::Bgezal: case OpcodeKind::Bltzall: case OpcodeKind::Bgezall:
    case OpcodeKind::Bc1f: case OpcodeKind::Bc1t: case OpcodeKind::Bc1fl: case OpcodeKind::Bc1tl:
    case OpcodeKind::Bvf: case OpcodeKind::Bvt: case OpcodeKind::Bvfl: case OpcodeKind::Bvtl:
        return true;
    default:
        return false;
    }
}

void add_seed(std::map<std::uint32_t, std::string> &seeds,
              const std::vector<ExecutableRange> &ranges,
              std::uint32_t address,
              const char *source) {
    if (is_executable_address(ranges, address)) seeds.try_emplace(address, source);
}

std::set<std::uint32_t> collect_global_block_starts(const GuestMemory &memory,
                                                    const std::vector<ExecutableRange> &ranges) {
    std::set<std::uint32_t> starts;
    for (const auto &range : ranges) {
        starts.insert(range.start);
        for (std::uint32_t pc = range.start; pc + 4u <= range.end; pc += 4u) {
            const auto decoded = decode_allegrex(memory.load32(pc));
            if (is_conditional_branch(decoded.kind)) {
                const auto target = branch_target(pc, decoded);
                if (is_executable_address(ranges, target)) starts.insert(target);
                if (is_executable_address(ranges, pc + 8u)) starts.insert(pc + 8u);
            } else if (decoded.kind == OpcodeKind::J) {
                const auto target = direct_jump_target(pc, decoded);
                if (is_executable_address(ranges, target)) starts.insert(target);
            } else if (decoded.kind == OpcodeKind::Jal || decoded.kind == OpcodeKind::Jalr) {
                if (is_executable_address(ranges, pc + 8u)) starts.insert(pc + 8u);
            }
        }
    }
    return starts;
}

using ConstantState = std::array<std::optional<std::uint32_t>, 32>;

void clear_all_constants(ConstantState &constants) {
    for (auto &value : constants) value.reset();
    constants[0] = 0u;
}

void set_constant_and_seed(ConstantState &constants,
                           std::uint32_t reg_index,
                           std::optional<std::uint32_t> value,
                           std::map<std::uint32_t, std::string> &seeds,
                           const std::vector<ExecutableRange> &ranges) {
    if (reg_index == 0u) return;
    constants[reg_index] = value;
    if (value && reg_index != 31u) add_seed(seeds, ranges, *value, "materialized_code_pointer");
}

void propagate_constant(const DecodedInstruction &decoded,
                        std::uint32_t pc,
                        ConstantState &constants,
                        std::map<std::uint32_t, std::string> &seeds,
                        const std::vector<ExecutableRange> &ranges) {
    const auto lhs = constants[decoded.rs];
    const auto rhs = constants[decoded.rt];
    const auto simm = static_cast<std::int32_t>(decoded.immediate);
    const auto uimm = static_cast<std::uint16_t>(decoded.immediate);
    auto binary = [&](auto operation) -> std::optional<std::uint32_t> {
        if (!lhs || !rhs) return std::nullopt;
        return static_cast<std::uint32_t>(operation(*lhs, *rhs));
    };

    switch (decoded.kind) {
    case OpcodeKind::Lui:
        set_constant_and_seed(constants, decoded.rt, uimm << 16u, seeds, ranges);
        break;
    case OpcodeKind::Addiu:
        set_constant_and_seed(constants, decoded.rt,
            lhs ? std::optional<std::uint32_t>(*lhs + static_cast<std::uint32_t>(simm)) : std::nullopt,
            seeds, ranges);
        break;
    case OpcodeKind::Andi:
        set_constant_and_seed(constants, decoded.rt,
            lhs ? std::optional<std::uint32_t>(*lhs & uimm) : std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Ori:
        set_constant_and_seed(constants, decoded.rt,
            lhs ? std::optional<std::uint32_t>(*lhs | uimm) : std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Xori:
        set_constant_and_seed(constants, decoded.rt,
            lhs ? std::optional<std::uint32_t>(*lhs ^ uimm) : std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Slti:
    case OpcodeKind::Sltiu:
        set_constant_and_seed(constants, decoded.rt, std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Addu:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return a + b; }), seeds, ranges);
        break;
    case OpcodeKind::Subu:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return a - b; }), seeds, ranges);
        break;
    case OpcodeKind::And:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return a & b; }), seeds, ranges);
        break;
    case OpcodeKind::Or:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return a | b; }), seeds, ranges);
        break;
    case OpcodeKind::Xor:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return a ^ b; }), seeds, ranges);
        break;
    case OpcodeKind::Nor:
        set_constant_and_seed(constants, decoded.rd, binary([](auto a, auto b) { return ~(a | b); }), seeds, ranges);
        break;
    case OpcodeKind::Sll:
        set_constant_and_seed(constants, decoded.rd,
            rhs ? std::optional<std::uint32_t>(*rhs << decoded.sa) : std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Srl:
        set_constant_and_seed(constants, decoded.rd,
            rhs ? std::optional<std::uint32_t>(*rhs >> decoded.sa) : std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Sra:
        set_constant_and_seed(constants, decoded.rd,
            rhs ? std::optional<std::uint32_t>(static_cast<std::uint32_t>(static_cast<std::int32_t>(*rhs) >> decoded.sa)) : std::nullopt,
            seeds, ranges);
        break;
    case OpcodeKind::Ext: {
        const std::uint32_t size = decoded.rd + 1u;
        const std::uint32_t mask = size == 32u ? 0xFFFFFFFFu : ((1u << size) - 1u);
        set_constant_and_seed(constants, decoded.rt,
            lhs ? std::optional<std::uint32_t>((*lhs >> decoded.sa) & mask) : std::nullopt,
            seeds, ranges);
        break;
    }
    case OpcodeKind::Ins: {
        const std::uint32_t size = decoded.rd >= decoded.sa ? decoded.rd - decoded.sa + 1u : 0u;
        const std::uint32_t source_mask = size == 32u ? 0xFFFFFFFFu : (size == 0u ? 0u : ((1u << size) - 1u));
        const std::uint32_t destination_mask = source_mask << decoded.sa;
        const auto destination = constants[decoded.rt];
        set_constant_and_seed(constants, decoded.rt,
            lhs && destination ? std::optional<std::uint32_t>((*destination & ~destination_mask) | ((*lhs & source_mask) << decoded.sa)) : std::nullopt,
            seeds, ranges);
        break;
    }
    case OpcodeKind::Slt:
    case OpcodeKind::Sltu:
    case OpcodeKind::Mfhi:
    case OpcodeKind::Mflo:
        set_constant_and_seed(constants, decoded.rd, std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Lw: case OpcodeKind::Lwl: case OpcodeKind::Lwr:
    case OpcodeKind::Lh: case OpcodeKind::Lhu:
    case OpcodeKind::Lb: case OpcodeKind::Lbu: case OpcodeKind::Lwc1:
    case OpcodeKind::Mfc1: case OpcodeKind::Cfc1: case OpcodeKind::Mfv:
        set_constant_and_seed(constants, decoded.rt, std::nullopt, seeds, ranges);
        break;
    case OpcodeKind::Jal:
    case OpcodeKind::Bltzal:
    case OpcodeKind::Bgezal:
    case OpcodeKind::Bltzall:
    case OpcodeKind::Bgezall:
        constants[31] = pc + 8u;
        break;
    case OpcodeKind::Jalr:
        if (decoded.rd != 0u) constants[decoded.rd] = pc + 8u;
        break;
    case OpcodeKind::Unsupported:
    case OpcodeKind::Vfpu:
    case OpcodeKind::Extra:
    case OpcodeKind::Syscall:
    case OpcodeKind::Break:
        clear_all_constants(constants);
        break;
    default:
        break;
    }
    constants[0] = 0u;
}

void collect_materialized_code_pointers(const GuestMemory &memory,
                                        const std::vector<ExecutableRange> &ranges,
                                        std::map<std::uint32_t, std::string> &seeds) {
    const auto block_starts = collect_global_block_starts(memory, ranges);
    for (const auto block_start : block_starts) {
        if (!is_executable_address(ranges, block_start)) continue;
        ConstantState constants{};
        clear_all_constants(constants);
        std::uint32_t pc = block_start;
        while (is_executable_address(ranges, pc)) {
            if (pc != block_start && block_starts.contains(pc)) break;
            const auto decoded = decode_allegrex(memory.load32(pc));
            propagate_constant(decoded, pc, constants, seeds, ranges);
            if (decoded.has_delay_slot()) {
                const auto slot = decode_allegrex(memory.load32(pc + 4u));
                propagate_constant(slot, pc + 4u, constants, seeds, ranges);
                break;
            }
            if (decoded.is_control_flow()) break;
            pc += 4u;
        }
    }

    // Function pointers are frequently assembled immediately before an API call,
    // including in the call's delay slot. A global block boundary can split the
    // LUI from that final ADDIU/ORI when the surrounding code has overlapping
    // entry points. Scan a short straight-line window from every LUI as a
    // conservative, architecture-wide supplement. Only values inside executable
    // ranges become seeds, so data addresses and ordinary constants are ignored.
    for (const auto &range : ranges) {
        for (std::uint32_t start = range.start; start + 4u <= range.end; start += 4u) {
            const auto first = decode_allegrex(memory.load32(start));
            if (first.kind != OpcodeKind::Lui || first.rt == 0u) continue;

            ConstantState constants{};
            clear_all_constants(constants);
            std::uint32_t pc = start;
            for (std::size_t count = 0; count < 24u && is_executable_address(ranges, pc); ++count) {
                const auto decoded = decode_allegrex(memory.load32(pc));
                propagate_constant(decoded, pc, constants, seeds, ranges);
                if (decoded.has_delay_slot()) {
                    if (is_executable_address(ranges, pc + 4u)) {
                        const auto slot = decode_allegrex(memory.load32(pc + 4u));
                        propagate_constant(slot, pc + 4u, constants, seeds, ranges);
                    }
                    break;
                }
                if (decoded.is_control_flow()) break;
                pc += 4u;
            }
        }
    }
}

void collect_relocated_data_code_pointers(const Elf32Image &elf,
                                          const GuestMemory &memory,
                                          std::uint32_t load_base,
                                          const std::vector<ExecutableRange> &ranges,
                                          std::map<std::uint32_t, std::string> &seeds) {
    for (std::size_t i = 0; i < elf.segments().size(); ++i) {
        const auto &segment = elf.segments()[i];
        if (segment.type != 1u || (segment.flags & 1u) != 0u || segment.file_size < 4u) continue;
        const std::uint32_t start = elf.segment_runtime_address(i, load_base);
        const std::uint32_t size = segment.file_size & ~3u;
        for (std::uint32_t offset = 0u; offset < size; offset += 4u) {
            add_seed(seeds, ranges, memory.load32(start + offset), "relocated_data_code_pointer");
        }
    }
}

// Absolute (non-relocatable) executables carry no R_MIPS_32 records, so function
// pointers stored in .data/.rodata (vtables, task tables, callbacks) are only
// visible as raw words. Scan allocated non-executable sections and accept a word
// only when its target has a function shape: a stack-frame prologue
// (addiu $sp, $sp, -N) or the instruction pair right after a `jr $ra`. The shape
// filter keeps coincidental mid-function values out of the seed set.
void collect_section_data_code_pointers(const Elf32Image &elf,
                                        const GuestMemory &memory,
                                        std::uint32_t load_base,
                                        const std::vector<ExecutableRange> &ranges,
                                        std::map<std::uint32_t, std::string> &seeds) {
    constexpr std::uint32_t kShtProgbits = 1u;
    constexpr std::uint32_t kShfAlloc = 2u;
    constexpr std::uint32_t kShfExecinstr = 4u;
    const auto function_shaped = [&](std::uint32_t target) {
        const std::uint32_t word = memory.load32(target);
        const bool stack_prologue = (word >> 16u) == 0x27BDu && (word & 0x8000u) != 0u;
        const bool after_return = is_executable_address(ranges, target - 8u) &&
                                  memory.load32(target - 8u) == 0x03E00008u;
        return stack_prologue || after_return;
    };
    for (const auto &section : elf.sections()) {
        if (section.type != kShtProgbits || (section.flags & kShfAlloc) == 0u ||
            (section.flags & kShfExecinstr) != 0u || section.size < 4u) continue;
        const std::uint32_t start = elf.section_runtime_address(section, load_base);
        if (!memory.contains(start, section.size)) continue;
        const std::uint32_t size = section.size & ~3u;
        for (std::uint32_t offset = 0u; offset < size; offset += 4u) {
            const std::uint32_t value = memory.load32(start + offset);
            if (!is_executable_address(ranges, value) || !function_shaped(value)) continue;
            add_seed(seeds, ranges, value, "data_section_code_pointer");
        }
    }
}

std::map<std::uint32_t, std::string> collect_initial_seeds(const Elf32Image &elf,
                                                           const GuestMemory &memory,
                                                           std::uint32_t load_base,
                                                           const std::vector<ExecutableRange> &ranges) {
    std::map<std::uint32_t, std::string> seeds;
    const std::uint32_t entry = elf.runtime_entry(load_base);
    add_seed(seeds, ranges, entry, "elf_entry");

    for (const auto &range : ranges) {
        for (std::uint32_t pc = range.start; pc + 4u <= range.end; pc += 4u) {
            const auto decoded = decode_allegrex(memory.load32(pc));
            if (decoded.kind != OpcodeKind::Jal) continue;
            add_seed(seeds, ranges, direct_jump_target(pc, decoded), "direct_jal_target");
        }
    }
    collect_materialized_code_pointers(memory, ranges, seeds);
    collect_relocated_data_code_pointers(elf, memory, load_base, ranges, seeds);
    if (!elf.is_psp_prx()) collect_section_data_code_pointers(elf, memory, load_base, ranges, seeds);
    // R_MIPS_32 relocations are the authoritative source for function pointers
    // stored in read-only tables embedded in the executable segment (init arrays,
    // vtables, callbacks). Scanning raw RX words would confuse J opcodes with pointers.
    for (const auto &site : elf.relocation_sites(load_base)) {
        if (site.type != 2u || !memory.contains(site.patch_address, 4u)) continue;
        add_seed(seeds, ranges, memory.load32(site.patch_address), "relocated_r_mips32_code_pointer");
    }
    return seeds;
}

FunctionAnalysis analyze_function(std::uint32_t entry,
                                  const GuestMemory &memory,
                                  const std::vector<ExecutableRange> &ranges,
                                  const std::map<std::uint32_t, std::string> &known_seeds,
                                  std::size_t max_instructions) {
    FunctionAnalysis result{};
    result.entry = entry;
    std::deque<std::uint32_t> pending_blocks;
    std::set<std::uint32_t> queued_blocks;
    pending_blocks.push_back(entry);
    queued_blocks.insert(entry);

    while (!pending_blocks.empty()) {
        const std::uint32_t block_start = pending_blocks.front();
        pending_blocks.pop_front();
        if (!is_executable_address(ranges, block_start)) continue;
        const bool new_entry = result.entry_labels.insert(block_start).second;
        if (new_entry) ++result.basic_block_count;
        // A branch target may have already been decoded linearly from another block.
        // It still must remain a dispatcher/basic-block entry.
        if (result.labels.contains(block_start)) continue;

        std::uint32_t pc = block_start;
        while (is_executable_address(ranges, pc)) {
            if (result.labels.size() >= max_instructions) {
                result.truncated = true;
                return result;
            }
            if (result.labels.contains(pc)) break;
            if (pc != entry && known_seeds.contains(pc) && pc != block_start) break;

            result.labels.insert(pc);
            const auto decoded = decode_allegrex(memory.load32(pc));
            if (decoded.kind == OpcodeKind::Unsupported || decoded.kind == OpcodeKind::Vfpu) {
                ++result.unsupported_instruction_count;
            }

            if (is_conditional_branch(decoded.kind)) {
                const std::uint32_t taken = branch_target(pc, decoded);
                const std::uint32_t fallthrough = pc + 8u;
                if (is_executable_address(ranges, taken) && queued_blocks.insert(taken).second) pending_blocks.push_back(taken);
                if (is_executable_address(ranges, fallthrough) && queued_blocks.insert(fallthrough).second) pending_blocks.push_back(fallthrough);
                break;
            }

            if (decoded.kind == OpcodeKind::J) {
                const std::uint32_t target = direct_jump_target(pc, decoded);
                if (is_executable_address(ranges, target)) {
                    if (target == entry || !known_seeds.contains(target)) {
                        if (queued_blocks.insert(target).second) pending_blocks.push_back(target);
                    } else {
                        result.direct_calls.insert(target); // tail call to another known entry.
                    }
                }
                break;
            }

            if (decoded.kind == OpcodeKind::Jal) {
                const std::uint32_t target = direct_jump_target(pc, decoded);
                if (is_executable_address(ranges, target)) result.direct_calls.insert(target);
                const std::uint32_t continuation = pc + 8u;
                if (is_executable_address(ranges, continuation) && queued_blocks.insert(continuation).second) {
                    pending_blocks.push_back(continuation);
                }
                break;
            }

            if (decoded.kind == OpcodeKind::Jalr) {
                result.indirect_call_sites.insert(pc);
                const std::uint32_t continuation = pc + 8u;
                if (is_executable_address(ranges, continuation) && queued_blocks.insert(continuation).second) {
                    pending_blocks.push_back(continuation);
                }
                break;
            }

            if (decoded.kind == OpcodeKind::Jr) break;

            pc += decoded.has_delay_slot() ? 8u : 4u;
        }
    }
    return result;
}

} // namespace

bool is_executable_address(const std::vector<ExecutableRange> &ranges, std::uint32_t address) noexcept {
    const auto it = std::upper_bound(ranges.begin(), ranges.end(), address,
        [](std::uint32_t value, const ExecutableRange &range) { return value < range.start; });
    if (it == ranges.begin()) return false;
    const auto &range = *std::prev(it);
    return address >= range.start && address < range.end && (address & 3u) == 0u;
}

ProgramAnalysis analyze_program(const Elf32Image &elf,
                                const GuestMemory &memory,
                                std::uint32_t load_base,
                                std::size_t max_instructions_per_function,
                                const std::vector<ExecutableRange> &extra_code_ranges) {
    ProgramAnalysis program{};
    program.executable_ranges = executable_ranges_for(elf, load_base);
    if (!extra_code_ranges.empty()) {
        for (const auto &range : extra_code_ranges) {
            if (range.end <= range.start || ((range.start | range.end) & 3u) != 0u)
                throw Error("extra code range must be non-empty and word aligned");
            for (const auto &existing : program.executable_ranges)
                if (range.start < existing.end && existing.start < range.end)
                    throw Error("extra code range overlaps an executable section");
            program.executable_ranges.push_back(range);
        }
        std::sort(program.executable_ranges.begin(), program.executable_ranges.end(),
                  [](const auto &a, const auto &b) { return a.start < b.start; });
    }
    program.seeds = collect_initial_seeds(elf, memory, load_base, program.executable_ranges);
    program.functions.reserve(program.seeds.size());

    std::unordered_map<std::uint32_t, std::size_t> label_owners;
    for (const auto &[entry, source] : program.seeds) {
        (void)source;
        auto function = analyze_function(entry, memory, program.executable_ranges, program.seeds,
                                         max_instructions_per_function);
        for (const auto label : function.labels) program.covered_labels.insert(label);
        for (const auto label : function.entry_labels) {
            const auto [it, inserted] = label_owners.emplace(label, program.functions.size());
            if (!inserted && it->second != program.functions.size()) ++program.overlapping_label_count;
            program.covered_entry_labels.insert(label);
        }
        program.functions.push_back(std::move(function));
    }

    // Code the seeds above do not lead to: functions only ever called through
    // pointers the scans missed. PSPRECOMP_GAP_SEEDS=1 looks for their starts
    // in what is still uncovered, by the two shapes compiled code has:
    //   * a stack-frame prologue (addiu sp, sp, -N);
    //   * the word after a covered function's return (jr ra and its delay
    //     slot), for leaf functions that have no frame.
    // PSPRECOMP_ENTRY_SEEDS_FILE adds addresses a run of the game reached
    // (the interpreter logs them). Each new function is analysed like any
    // other, and the search repeats until it finds nothing more.
    const auto analyze_seed = [&](std::uint32_t entry, const char *source) {
        if (!is_executable_address(program.executable_ranges, entry) || (entry & 3u) != 0u) return false;
        if (program.covered_labels.contains(entry)) return false;
        if (!program.seeds.try_emplace(entry, source).second) return false;
        auto function = analyze_function(entry, memory, program.executable_ranges, program.seeds,
                                         max_instructions_per_function);
        for (const auto label : function.labels) program.covered_labels.insert(label);
        for (const auto label : function.entry_labels) {
            label_owners.emplace(label, program.functions.size());
            program.covered_entry_labels.insert(label);
        }
        program.functions.push_back(std::move(function));
        return true;
    };
    if (const char *file = std::getenv("PSPRECOMP_ENTRY_SEEDS_FILE")) {
        std::ifstream in(file);
        std::string word;
        while (in >> word) {
            if (word[0] == '#') {
                std::getline(in, word);
                continue;
            }
            (void)analyze_seed(static_cast<std::uint32_t>(std::stoul(word, nullptr, 16)), "profiled_entry");
        }
    }
    // Jump tables. A switch compiles to
    //     lui  rB, hi(table)        (or rB set some other way)
    //     addu rB, rB, index * 4
    //     lw   rT, lo(table)(rB)
    //     jr   rT
    // and its cases are reached by nothing else: their addresses are words
    // in the table. For every covered `jr` through a register a `lw` just
    // before it loaded, the table is read from where the lui/lw pair points
    // for as long as its words are code addresses, and each is analysed as
    // code. (On with PSPRECOMP_GAP_SEEDS; a table whose base is not built by
    // a lui in the dozen instructions before is left to the interpreter.)
    const auto jump_table_targets = [&]() {
        std::vector<std::uint32_t> targets;
        for (const auto pc : program.covered_labels) {
            const std::uint32_t jr = memory.load32(pc);
            if ((jr & 0xFC1FFFFFu) != 0x00000008u) continue;  // jr rs
            const std::uint32_t rs = (jr >> 21u) & 31u;
            if (rs == 31u || !is_executable_address(program.executable_ranges, pc - 4u)) continue;
            // The load, in the instruction before or the delay slot.
            std::uint32_t load_pc = 0u, load = 0u;
            for (const std::uint32_t at : {pc - 4u, pc + 4u}) {
                const std::uint32_t word = is_executable_address(program.executable_ranges, at) ? memory.load32(at) : 0u;
                if ((word >> 26u) == 0x23u && ((word >> 16u) & 31u) == rs) {
                    load_pc = at;
                    load = word;
                    break;
                }
            }
            if (load_pc != pc - 4u) continue;  // (a load in the delay slot would be of the next value, not this jump's)
            const std::uint32_t base = (load >> 21u) & 31u;
            const auto low = static_cast<std::int32_t>(static_cast<std::int16_t>(load & 0xFFFFu));
            std::uint32_t table = 0u;
            bool found = false;
            for (std::uint32_t back = 4u; back <= 48u && !found; back += 4u) {
                const std::uint32_t at = load_pc - back;
                if (!is_executable_address(program.executable_ranges, at)) break;
                const std::uint32_t word = memory.load32(at);
                if ((word >> 26u) == 0x0Fu && ((word >> 16u) & 31u) == base) {  // lui base, hi
                    table = ((word & 0xFFFFu) << 16u) + static_cast<std::uint32_t>(low);
                    found = true;
                }
            }
            if (!found || (table & 3u) != 0u) continue;
            for (std::uint32_t entry = 0u; entry < 4096u; ++entry) {
                const std::uint32_t at = table + entry * 4u;
                if (!memory.contains(at, 4u)) break;
                const std::uint32_t target = memory.load32(at);
                if (!is_executable_address(program.executable_ranges, target)) break;
                targets.push_back(target);
            }
        }
        return targets;
    };
    // Tables of code addresses the rule above cannot tie to a jump (the table's
    // base comes from further away, or the table is one of function pointers
    // inside structures): three words in a row, 4 to 16 bytes apart, that
    // each point at something that reads as code. A lone pointer is left to
    // the function-shaped scan in collect_section_data_code_pointers().
    const auto reads_as_code = [&](std::uint32_t target) {
        if (program.covered_labels.contains(target)) return true;
        if (memory.load32(target) == 0u && memory.contains(target + 4u, 4u) && memory.load32(target + 4u) == 0u) return false;
        std::uint32_t pc = target;
        for (unsigned count = 0u; count < 96u; ++count, pc += 4u) {
            if (!is_executable_address(program.executable_ranges, pc)) return false;
            if (count != 0u && program.covered_labels.contains(pc)) return true;
            const std::uint32_t word = memory.load32(pc);
            const auto decoded = decode_allegrex(word);
            if (word != 0u && decoded.kind == OpcodeKind::Unsupported) return false;
            if (decoded.kind == OpcodeKind::Jr || decoded.kind == OpcodeKind::J) {
                // Its delay slot has to be an instruction too.
                if (!is_executable_address(program.executable_ranges, pc + 4u)) return false;
                const std::uint32_t slot = memory.load32(pc + 4u);
                return slot == 0u || decode_allegrex(slot).kind != OpcodeKind::Unsupported;
            }
        }
        return false;
    };
    const auto pointer_table_targets = [&]() {
        constexpr std::uint32_t kShtProgbits = 1u;
        constexpr std::uint32_t kShfAlloc = 2u;
        std::set<std::uint32_t> delay_slots;
        for (const auto pc : program.covered_labels)
            if (decode_allegrex(memory.load32(pc)).has_delay_slot()) delay_slots.insert(pc + 4u);
        std::vector<std::uint32_t> targets;
        for (const auto &section : elf.sections()) {
            if (section.type != kShtProgbits || (section.flags & kShfAlloc) == 0u || section.size < 12u) continue;
            const std::uint32_t start = elf.section_runtime_address(section, load_base);
            if (!memory.contains(start, section.size)) continue;
            const std::uint32_t size = section.size & ~3u;
            const auto candidate = [&](std::uint32_t at) {
                if (at < start || at + 4u > start + size) return false;
                if (program.covered_labels.contains(at) || delay_slots.contains(at)) return false;  // an instruction
                return is_executable_address(program.executable_ranges, memory.load32(at));
            };
            for (std::uint32_t at = start; at + 4u <= start + size; at += 4u) {
                if (!candidate(at)) continue;
                const std::uint32_t first = memory.load32(at);
                if (program.covered_labels.contains(first)) continue;  // nothing to gain
                for (const std::uint32_t stride : {4u, 8u, 12u, 16u}) {
                    // In a run with two neighbours on either side or around it.
                    const bool run = (candidate(at + stride) && candidate(at + 2u * stride)) ||
                                     (candidate(at - stride) && candidate(at + stride)) ||
                                     (candidate(at - stride) && candidate(at - 2u * stride));
                    if (!run) continue;
                    if (reads_as_code(first)) targets.push_back(first);
                    break;
                }
            }
        }
        return targets;
    };
    if (std::getenv("PSPRECOMP_GAP_SEEDS") != nullptr) {
        constexpr std::uint32_t kJrRa = 0x03E00008u;
        for (bool grew = true; grew;) {
            grew = false;
            for (const auto target : jump_table_targets()) grew = analyze_seed(target, "jump_table_target") || grew;
            for (const auto target : pointer_table_targets()) grew = analyze_seed(target, "pointer_table_target") || grew;
            std::set<std::uint32_t> delay_slots;
            for (const auto pc : program.covered_labels)
                if (decode_allegrex(memory.load32(pc)).has_delay_slot()) delay_slots.insert(pc + 4u);
            std::vector<std::uint32_t> found;
            for (const auto &range : program.executable_ranges) {
                for (std::uint32_t pc = range.start; pc + 4u <= range.end; pc += 4u) {
                    if (program.covered_labels.contains(pc) || delay_slots.contains(pc)) continue;
                    const std::uint32_t word = memory.load32(pc);
                    if (word == 0u || decode_allegrex(word).kind == OpcodeKind::Unsupported) continue;
                    const bool prologue = (word & 0xFFFF8000u) == 0x27BD8000u;
                    const bool after_return = pc >= range.start + 8u && memory.load32(pc - 8u) == kJrRa &&
                                              program.covered_labels.contains(pc - 8u);
                    if (prologue || after_return) found.push_back(pc);
                }
            }
            for (const auto pc : found) grew = analyze_seed(pc, "gap_function_start") || grew;
        }
    }
    return program;
}

} // namespace psprecomp
