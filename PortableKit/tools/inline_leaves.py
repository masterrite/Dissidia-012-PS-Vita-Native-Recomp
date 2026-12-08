#!/usr/bin/env python3
"""Post-processes generated corpora (the main one and the overlays') in place.

1. Leaf inlining. A guest function that calls nothing ("leaf") and is short
   is copied, as a static always-inline function, into every generated file
   that calls it at its start address, and those calls become
   rt.invoke_leaf_inline<&copy, pc>(...): no depth guard, no starvation count,
   no cross-module hop. The host compiler then forwards the argument registers
   through the context and folds the return check. An overlay's calls into the
   main executable (rt.invoke_chained_call with a constant ctx.pc) get the
   same treatment when the target is a main-executable leaf, and otherwise
   become rt.invoke_far_direct<pc>(...), the direct call's path through the
   exact chain table.

2. Matrix blocks. The generated VMMUL and VTFM/VHTFM blocks (generic matrix
   reads, nested loops, run-time prefix handling) become
   ctx.execute_vfpu_vmmul_ct / _vtfm_ct, and the remaining matrix reads and
   writes their _ct forms: fixed loads, NEON sums.

usage: inline_leaves.py <main generated dir> [<overlay generated dir> ...]
Run once on freshly generated sources; a file already processed is skipped.
"""
import collections
import glob
import os
import re
import sys

MARK = "// post-processed by inline_leaves.py v1\n"
LEAF_MAX_LINES = 130

UNIT = re.compile(
    r"static const std::uint16_t kEntryIds_(\w+)\[\d+\] = \{.*?\};\n"
    r"void \1_entry\(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
    r"AotFastView &aot_mem_shared\) \{\n.*?\n\}\n",
    re.S,
)
BASE = re.compile(r"local_pc - 0x([0-9A-F]{8})u;")
DIRECT = re.compile(r"rt\.invoke_function_direct<&(\w+)_entry, 1u, (0x[0-9A-F]{8}u)>\(ctx, &aot_mem_shared\)")
FAR = re.compile(
    r"(    ctx\.pc = 0x([0-9A-F]{8})u;\n    [^\n]*?)rt\.invoke_chained_call\(ctx, &aot_mem_shared\)"
)
NOT_LEAF = ("PSPRECOMP_", "psprecomp_native", "rt.invoke", "rt.execute_extra", "rt.unsupported", "rt.arithmetic_overflow", "invoke_import",
            "execute_extra_instruction")


class Unit:
    __slots__ = ("name", "base", "text", "leaf", "defines")


def read_units(directory):
    units = {}
    for path in sorted(glob.glob(os.path.join(directory, "generated_unit_*.cpp"))):
        text = open(path).read()
        # PSPRECOMP_GPR_LOCALS=block: labels reload the registers through
        # macros #defined before each function (the same text in every file).
        defines = "".join(re.findall(r"^#define PSPRECOMP_(?:RELOAD_GPRS|RELOAD_CALLER_SAVED_GPRS|CHECK_CALLEE_SAVED_GPRS)\(.*\n", text, re.M)[:3])
        for m in UNIT.finditer(text):
            u = Unit()
            u.name = m.group(1)
            u.text = m.group(0)
            u.defines = defines
            base = BASE.search(u.text)
            if base is None:
                continue
            u.base = int(base.group(1), 16)
            # (A label's register reload is not a way out of the function.)
            body = u.text[u.text.index("LOCAL_DISPATCH:"):].replace(" PSPRECOMP_RELOAD_GPRS();", "")
            # Its first entry is its start, and nothing in it leaves through the runtime.
            first_is_start = re.search(r"\{\s*1,|\{\s*1\s*\}", u.text[: u.text.index("void ")]) is not None
            u.leaf = (first_is_start and not any(word in body for word in NOT_LEAF)
                      and body.count("\n") <= LEAF_MAX_LINES)
            units[u.name] = u
    return units


def leaf_copy(u):
    text = u.text.replace("kEntryIds_" + u.name, "kEntryIds_" + u.name + "_leaf")
    return text.replace("void " + u.name + "_entry(", "[[gnu::always_inline]] static inline void " + u.name + "_leaf(", 1)


N = r"(\d+)u"
VMMUL = re.compile(
    r"    \{ float vfpu_s\[16\]\{\}, vfpu_t\[16\]\{\}, vfpu_d\[16\]\{\};\n"
    r"      ctx\.read_vfpu_matrix\(vfpu_s, " + N + ", " + N + r"\);\n"
    r"      ctx\.read_vfpu_matrix\(vfpu_t, " + N + r", \2u\);\n"
    r"      for \(std::uint32_t a = 0; a < \2u; \+\+a\) \{\n"
    r"        for \(std::uint32_t b = 0; b < \2u; \+\+b\) \{\n"
    r"          float sum = 0\.0f;\n"
    r"          for \(std::uint32_t c = 0; c < \2u; \+\+c\) sum \+= vfpu_s\[b \* 4u \+ c\] \* vfpu_t\[a \* 4u \+ c\];\n"
    r"          vfpu_d\[a \* 4u \+ b\] = sum;\n"
    r"        \}\n"
    r"      \}\n"
    r"      ctx\.write_vfpu_matrix\(vfpu_d, " + N + r", \2u\);\n"
    r"      ctx\.eat_vfpu_prefixes\(\); \}\n"
)
VTFM = re.compile(
    r"    \{ float vfpu_matrix\[16\]\{\}, vfpu_target_raw\[4\]\{\}, vfpu_target\[4\]\{\}, vfpu_result\[4\]\{\};\n"
    r"      ctx\.read_vfpu_matrix\(vfpu_matrix, " + N + ", " + N + r"\);\n"
    r"      ctx\.read_vfpu_vector_ct<" + N + ", " + N + r">\(vfpu_target_raw\);\n"
    r"      constexpr std::uint32_t vfpu_side = \2u;\n"
    r"      constexpr std::uint32_t vfpu_input_length = " + N + r";\n"
    r"      for \(std::uint32_t i = 0; i < 4u; \+\+i\) vfpu_target\[i\] = i < vfpu_input_length \? vfpu_target_raw\[i\] : 0\.0f;\n"
    r"      if \(vfpu_side - 1u >= vfpu_input_length\) vfpu_target\[vfpu_side - 1u\] = 1\.0f;\n"
    r"      for \(std::uint32_t row = 0; row \+ 1u < vfpu_side; \+\+row\) \{\n"
    r"        float sum = 0\.0f;\n"
    r"        for \(std::uint32_t column = 0; column < vfpu_side; \+\+column\) sum \+= vfpu_matrix\[row \* 4u \+ column\] \* vfpu_target\[column\];\n"
    r"        vfpu_result\[row\] = sum;\n"
    r"      \}\n"
    r"      float vfpu_final_row\[4\]\{vfpu_matrix\[\(vfpu_side - 1u\) \* 4u \+ 0u\], vfpu_matrix\[\(vfpu_side - 1u\) \* 4u \+ 1u\],\n"
    r"                              vfpu_matrix\[\(vfpu_side - 1u\) \* 4u \+ 2u\], vfpu_matrix\[\(vfpu_side - 1u\) \* 4u \+ 3u\]\};\n"
    r"      ctx\.apply_vfpu_source_prefix_ct<4u, 0u>\(vfpu_final_row\);\n"
    r"      ctx\.apply_vfpu_source_prefix_ct<4u, 1u>\(vfpu_target\);\n"
    r"      for \(std::uint32_t column = 0; column < 4u; \+\+column\) vfpu_result\[vfpu_side - 1u\] \+= vfpu_final_row\[column\] \* vfpu_target\[column\];\n"
    r"      const std::uint32_t vfpu_destination_prefix = ctx\.vfpu_ctrl\[2\];\n"
    r"      const std::uint32_t vfpu_last_lane = vfpu_side - 1u;\n"
    r"      ctx\.vfpu_ctrl\[2\] = \(\(vfpu_destination_prefix & \(1u << 8u\)\) << vfpu_last_lane\) \|\n"
    r"                         \(\(vfpu_destination_prefix & 3u\) << \(vfpu_last_lane \* 2u\)\);\n"
    r"      ctx\.write_vfpu_vector_with_destination_prefix\(vfpu_result, " + N + r", vfpu_side\); \}\n"
)
MATRIX_READ = re.compile(r"ctx\.read_vfpu_matrix\((\w+), (\d+)u, ([1-4])u\);")
MATRIX_WRITE = re.compile(r"ctx\.write_vfpu_matrix\((\w+), (\d+)u, ([1-4])u\);")


def lower_matrices(text, counts):
    """Matrix blocks to the context's compile-time forms (same arithmetic, see allegrex_context.hpp)."""
    def vmmul(m):
        counts["vmmul"] += 1
        return "    ctx.execute_vfpu_vmmul_ct<%su, %su, %su, %su>();\n" % (m.group(4), m.group(1), m.group(3), m.group(2))

    def vtfm(m):
        counts["vtfm"] += 1
        return "    ctx.execute_vfpu_vtfm_ct<%su, %su, %su, %su, %su, %su>();\n" % (
            m.group(6), m.group(1), m.group(3), m.group(4), m.group(2), m.group(5))

    text = VMMUL.sub(vmmul, text)
    text = VTFM.sub(vtfm, text)
    text, n = MATRIX_READ.subn(r"ctx.read_vfpu_matrix_ct<\2u, \3u>(\1);", text)
    counts["matrix reads"] += n
    text, n = MATRIX_WRITE.subn(r"ctx.write_vfpu_matrix_ct<\2u, \3u>(\1);", text)
    counts["matrix writes"] += n
    return text


def process(directory, own, main, counts):
    for path in sorted(glob.glob(os.path.join(directory, "generated_unit_*.cpp"))):
        text = open(path).read()
        if MARK in text:
            continue
        needed = collections.OrderedDict()

        def direct(m):
            u = own.get(m.group(1))
            if u is None or not u.leaf or int(m.group(2)[2:-1], 16) != u.base:
                return m.group(0)
            needed[u.name] = u
            counts["direct"] += 1
            return "rt.invoke_leaf_inline<&%s_leaf, %s>(ctx, &aot_mem_shared)" % (u.name, m.group(2))

        def far(m):
            pc = int(m.group(2), 16)
            u = main["by_base"].get(pc) or own_by_base.get(pc)
            if u is None or not u.leaf:
                counts["far, not a leaf"] += 1
                return "%srt.invoke_far_direct<0x%08Xu>(ctx, &aot_mem_shared)" % (m.group(1), pc)
            needed[u.name] = u
            counts["far"] += 1
            return "%srt.invoke_leaf_inline<&%s_leaf, 0x%08Xu>(ctx, &aot_mem_shared)" % (m.group(1), u.name, pc)

        own_by_base = {u.base: u for u in own.values()}
        text = DIRECT.sub(direct, text)
        if own is not main["units"]:  # (the main executable's own such calls stay as generated)
            text = FAR.sub(far, text)
        copies = "".join(leaf_copy(u) for u in needed.values())
        if "PSPRECOMP_RELOAD_GPRS()" in copies:
            copies = next(u.defines for u in needed.values() if u.defines) + copies
        if copies:
            anchor = text.index("namespace psprecomp {")
            text = (text[:anchor] + "namespace psprecomp {\n// Leaf functions this file calls, inlined at the calls "
                    "(inline_leaves.py).\n" + copies + "} // namespace psprecomp\n\n" + text[anchor:])
        text = lower_matrices(text, counts)
        counts["files"] += 1
        counts["copies"] += len(needed)
        open(path, "w").write(MARK + text)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main_dir, overlay_dirs = sys.argv[1], sys.argv[2:]
    main_units = read_units(main_dir)
    main_info = {"by_base": {u.base: u for u in main_units.values()}, "units": main_units}
    counts = collections.Counter()
    counts["leaves in main"] = sum(1 for u in main_units.values() if u.leaf)
    overlays = [(d, read_units(d)) for d in overlay_dirs]
    process(main_dir, main_units, main_info, counts)
    for directory, units in overlays:
        process(directory, units, main_info, counts)
    print(dict(counts))


if __name__ == "__main__":
    main()
