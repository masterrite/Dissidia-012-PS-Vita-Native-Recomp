#!/usr/bin/env python3
"""Rewrites the VFPU blocks of generated code to whole-quad forms
(include/psprecomp/vfpu_quads.hpp, "Forms the generated code is rewritten to"
in allegrex_context.hpp).

- LV.Q / SV.Q: one 16-byte move instead of four words through an array.
- VADD, VSUB, VMUL, VMOV, VNEG on three or four lanes, default prefixes: one
  NEON operation.
- VIDT, VZERO: the constant quad.
- VROT: rotations about the same angle, with nothing but constants set between
  them, share one sine and cosine.
- VMIDT/VMZERO/VMONE, VMMOV, VMSCL, VMAX, VMIN: the registers as template
  arguments; VMAX and VMIN against one lane of T (a T prefix set just before)
  too.
- VSAT0: a compare and select.
- Prefix checks: a prefix is set right before the operation it is for, so
  everywhere else the prefixes are at their defaults and needn't be looked at.
  Every way a set prefix can go is followed (to the next operation, through
  jumps); the labels it reaches keep the checks, and a file where one is set
  across a call keeps them all.

Run it last, after every tool that matches the generated text. Running it
twice is fine. It changes only text it recognises whole; the rest stays.

usage: vfpu_quads.py <generated dir>
"""
import collections
from pathlib import Path
import re
import sys

LOAD = re.compile(
    r"    \{ const std::uint32_t vfpu_address = ([^;\n]+);\n"
    r"      float vfpu_value\[4\]\{\n"
    r"        std::bit_cast<float>\((\w+)\.aot_load32\(vfpu_address \+ 0u\)\),\n"
    r"        std::bit_cast<float>\(\2\.aot_load32\(vfpu_address \+ 4u\)\),\n"
    r"        std::bit_cast<float>\(\2\.aot_load32\(vfpu_address \+ 8u\)\),\n"
    r"        std::bit_cast<float>\(\2\.aot_load32\(vfpu_address \+ 12u\)\)\};\n"
    r"      ctx\.write_vfpu_vector_ct<(\d+)u, 4u>\(vfpu_value\); \}\n")
STORE = re.compile(
    r"    \{ float vfpu_value\[4\]\{\}; ctx\.read_vfpu_vector_ct<(\d+)u, 4u>\(vfpu_value\);\n"
    r"      const std::uint32_t vfpu_address = ([^;\n]+);\n"
    r"      (\w+)\.aot_store32\(vfpu_address \+ 0u, std::bit_cast<std::uint32_t>\(vfpu_value\[0\]\)\);\n"
    r"      \3\.aot_store32\(vfpu_address \+ 4u, std::bit_cast<std::uint32_t>\(vfpu_value\[1\]\)\);\n"
    r"      \3\.aot_store32\(vfpu_address \+ 8u, std::bit_cast<std::uint32_t>\(vfpu_value\[2\]\)\);\n"
    r"      \3\.aot_store32\(vfpu_address \+ 12u, std::bit_cast<std::uint32_t>\(vfpu_value\[3\]\)\); \}\n")
TWO = re.compile(
    r"    \{ float vfpu_s\[4\]\{\}, vfpu_t\[4\]\{\}, vfpu_d\[4\]\{\};\n"
    r"      ctx\.read_vfpu_vector_ct<(\d+)u, ([34])u>\(vfpu_s\);\n"
    r"      ctx\.read_vfpu_vector_ct<(\d+)u, \2u>\(vfpu_t\);\n"
    r"      for \(std::uint32_t i = 0; i < \2u; \+\+i\) vfpu_d\[i\] = vfpu_s\[i\] ([-+*]) vfpu_t\[i\];\n"
    r"      ctx\.write_vfpu_vector_ct<(\d+)u, \2u>\(vfpu_d\); \}\n")
ONE = re.compile(
    r"    \{ float vfpu_s\[4\]\{\}, vfpu_d\[4\]\{\};\n"
    r"      ctx\.read_vfpu_vector_ct<(\d+)u, ([34])u>\(vfpu_s\);\n"
    r"      for \(std::uint32_t i = 0; i < \2u; \+\+i\) vfpu_d\[i\] = (-?)vfpu_s\[i\];\n"
    r"      ctx\.write_vfpu_vector_ct<(\d+)u, \2u>\(vfpu_d\); \}\n")
UNIT = re.compile(
    r"    \{ float vfpu_value\[4\]\{\};(?: vfpu_value\[([0-3])u\] = 1\.0f;)?\n"
    r"      ctx\.write_vfpu_vector_ct<(\d+)u, ([34])u>\(vfpu_value\); \}\n")
SIMPLE = [
    (re.compile(r"ctx\.execute_vfpu_matrix_init(_known)?\((\d+u, [2-4]u, [367]u)\);"), "ctx.execute_vfpu_matrix_init_ct<%s%s>();", ""),
    (re.compile(r"ctx\.execute_vfpu_vmmov(_known)?\((\d+u, \d+u, [2-4]u)\);"), "ctx.execute_vfpu_vmmov_ct<%s%s>();", ""),
    (re.compile(r"ctx\.execute_vfpu_vmscl(_known)?\((\d+u, \d+u, \d+u, [2-4]u)\);"), "ctx.execute_vfpu_vmscl_ct<%s%s>();", ""),
    (re.compile(r"ctx\.execute_vfpu_vminmax(_known)?\((\d+u, \d+u, \d+u, [1-4]u, (?:true|false))\);"),
     "ctx.execute_vfpu_vminmax_ct<%s%s>();", ", 4u"),
]
CLAMP = re.compile(
    r"    \{ float vfpu_s\[4\]\{\}, vfpu_d\[4\]\{\};\n"
    r"      ctx\.read_vfpu_vector_ct<(\d+)u, ([34])u>\(vfpu_s\);\n"
    r"      for \(std::uint32_t i = 0; i < \2u; \+\+i\) vfpu_d\[i\] = vfpu_s\[i\] <= 0\.0f \? 0\.0f : "
    r"\(vfpu_s\[i\] > 1\.0f \? 1\.0f : vfpu_s\[i\]\);\n"
    r"      ctx\.write_vfpu_vector_ct<(\d+)u, \2u>\(vfpu_d\); \}\n")
ROT = re.compile(r"    ctx\.execute_vfpu_vrot(_known)?\((\d+)u, (\d+)u, ([1-4])u, (\d+)u\);\n")
SET = re.compile(r"    ctx\.set_vfpu_unit_ct<(\d+)u, ([34])u, \d+u>\(\);\n")


def lanes(register, count):
    """Where a vector register's lanes are kept (AllegrexContext::vfpu_vector_lane_index)."""
    if count == 1:
        return {((register >> 2) & 7) * 16 + (register & 3) * 4 + ((register >> 5) & 3)}
    row = (register >> 6) & 1 if count == 3 else (register >> 5) & 2
    base = (register << 2) & 0x70
    if (register >> 5) & 1:
        return {base + (register & 3) + ((row + i) & 3) * 4 for i in range(count)}
    return {base + (register & 3) * 4 + ((row + i) & 3) for i in range(count)}


def turns(text, count):
    """VROTs of one angle that follow each other (constants between them allowed), as one group."""
    out = []
    at = 0
    while True:
        m = ROT.search(text, at)
        if not m:
            out.append(text[at:])
            return "".join(out)
        out.append(text[at:m.start()])
        angle = int(m.group(3))
        source = lanes(angle, 1)
        group, held, end, here = [], [], m.start(), m.start()
        while True:
            r = ROT.match(text, here)
            s = None if r else SET.match(text, here)
            if r:
                d, a, n, imm = (int(x) for x in r.groups()[1:])
                sine, cosine = (imm >> 2) & 3, imm & 3
                if a != angle or lanes(d, n) & source or sine == cosine or sine >= n or cosine >= n:
                    break
                group += held + ["      ctx.execute_vfpu_vrot_ct<%du, %du, %du, %du%s>(vfpu_turn);\n"
                                 % (d, a, n, imm, ", true" if r[1] or group else "")]
                held = []
                here = end = r.end()
                count["vrot"] += 1
            elif s and group and not lanes(int(s.group(1)), int(s.group(2))) & source:
                held.append("  " + s.group(0))
                here = s.end()
            else:
                break
        if group:
            out.append("    { const auto vfpu_turn = ctx.vfpu_turn_ct<%du>();\n" % angle + "".join(group) + "    }\n")
            count["angles"] += 1
            at = end
        else:   # not a form this knows: left as it is
            out.append(m.group(0))
            at = m.end()


PLACE = re.compile(r"(g\d+|0u) \+ static_cast<std::uint32_t>\((-?\d+)\)")


def place(address):
    """An address as base and offset, so that the quads of a matrix share the base's masking."""
    m = PLACE.fullmatch(address)
    return "%s, %s" % (m[1], m[2]) if m else address


SPLAT = re.compile(r"    ctx\.vfpu_ctrl\[1u\] = 0x000000(00|55|AA|FF)u;\n")
MINMAX = re.compile(r"    ctx\.execute_vfpu_vminmax\((\d+)u, (\d+)u, (\d+)u, ([1-4])u, (true|false)\);\n")
# The operations whose rewritten form (SIMPLE, turns) says whether the prefixes are known.
KNOWN = re.compile(r"(ctx\.execute_vfpu_(?:matrix_init|vmmov|vmscl|vminmax|vrot))\(")
# Uses the prefixes up: they are at their defaults after it.
USED_UP = re.compile(r"eat_vfpu_prefixes\(|write_vfpu_vector_with_destination_prefix|write_vfpu_identity_matrix\(|"
                     r"ctx\.execute_vfpu_(?!vt5650)")
# Sets one, or may: an interpreted instruction can do anything to them.
SETS = re.compile(r"ctx\.vfpu_ctrl\[[0-2]u?\] = |set_vfpu_scalar_bits\(|set_vfpu_scalar_bits_ct<1(?:28|29|30)u>|"
                  r"execute_extra_instruction|vfpu_ctrl\.")
LABEL = re.compile(r"(?:^\s*|; |\(\); )(\w+):(?!:)")
GOTO = re.compile(r"\bgoto (\w+);")
LEAVES = re.compile(r"\brt\.(?!execute_extra)|\breturn\b|psprecomp_native|d012::|^\}")
TAKEN = re.compile(r"^(\s*)if \(branch_taken\) \{$")


class Prefixes:
    """Follows whether a prefix may be set, line by line through one file. `marked`: the labels some way in
    reaches with one set; everywhere else a label, a function's start and a call's return have the defaults."""

    def __init__(self, marked):
        self.marked = marked
        self.set = False
        self.branch = None    # inside a taken branch: its closing line, and the state without it
        self.crossed = False  # a prefix set across a call, a return or a jump by address

    def line(self, line):
        """The state before the line's own operations (False: the defaults)."""
        if self.branch and line == self.branch[0]:
            self.set, self.branch = self.branch[1], None
            return self.set
        m = TAKEN.match(line)
        if m:
            self.branch = (m[1] + "}\n", self.set)
            return self.set
        labels = LABEL.findall(line)
        for name in labels:
            if name in ("default", "public", "private"):
                continue
            if self.set:
                self.marked.add(name)
            self.set = name in self.marked
        return self.set

    def after(self, line):
        events = [(m.start(), 0, None) for m in USED_UP.finditer(line)] if "vfpu" in line else []
        if "vfpu" in line or "extra" in line:
            events += [(m.start(), 1, None) for m in SETS.finditer(line)]
        if (self.set or events) and not line.startswith("#"):
            events += [(m.start(), 2, m[1]) for m in GOTO.finditer(line)]
            events += [(m.start(), 3, None) for m in LEAVES.finditer(line)]
        for _, kind, name in sorted(events, key=lambda e: e[0]):
            if kind == 0:
                self.set = False
            elif kind == 1:
                self.set = True
            elif self.set and (kind == 3 or name == "LOCAL_DISPATCH"):
                self.crossed = True
            elif self.set:
                self.marked.add(name)
        if line == "}\n":
            self.set, self.branch = False, None


def reached_with_prefix(lines):
    """The labels a set prefix reaches, or None if one goes where this can't follow it."""
    marked = set()
    while True:
        before = len(marked)
        state = Prefixes(marked)
        for line in lines:
            state.line(line)
            state.after(line)
        if state.crossed:
            return None
        if len(marked) == before:
            return marked


def prefixes(lines, marked, count):
    """Drops the prefix checks where the prefixes are at their defaults."""
    out = []
    state = Prefixes(set(marked))
    i = 0
    while i < len(lines):
        line = lines[i]
        unknown = state.line(line)
        if "vfpu" in line and not unknown:
            splat = SPLAT.fullmatch(line)
            m = MINMAX.fullmatch(lines[i + 1]) if splat and i + 1 < len(lines) else None
            if m:
                out.append("    ctx.execute_vfpu_vminmax_ct<%su, %su, %su, %su, %s, %du>();\n"
                           % (m[1], m[2], m[3], m[4], m[5], ("00", "55", "AA", "FF").index(splat[1])))
                count["min/max of a lane"] += 1
                i += 2
                continue
            old = line
            if not SETS.search(line):
                line = re.sub(r"ctx\.read_vfpu_vector_with_source_prefix_ct<(\d+)u, ([1-4])u, [01]u>\(",
                              r"ctx.read_vfpu_vector_ct<\1u, \2u>(", line)
                line = re.sub(r"ctx\.write_vfpu_vector_with_destination_prefix_ct<(\d+)u, ([1-4])u>\(",
                              r"ctx.write_vfpu_vector_ct<\1u, \2u>(", line)
                line = re.sub(r"ctx\.execute_vfpu_(vdot|vscl)_ct<(\d+u, \d+u, \d+u, [1-4]u)(?:, 4294967295u){0,3}>\(\)",
                              r"ctx.execute_vfpu_\1_ct<\2, 228u, 228u, 0u>()", line)
                line = re.sub(r"ctx\.execute_vfpu_vcmov_ct<(\d+u, \d+u, [1-4]u, \d+u, (?:true|false))(?:, 4294967295u){0,3}>\(\)",
                              r"ctx.execute_vfpu_vcmov_ct<\1, 228u, 228u, 0u>()", line)
                line = KNOWN.sub(r"\1_known(", line)
                line = re.sub(r"ctx\.execute_vfpu_vtfm_ct<((?:\d+u, ){5}\d+u)>\(\)", r"ctx.execute_vfpu_vtfm_ct<\1, true>()", line)
            if line != old:
                count["prefix checks"] += 1
            state.after(old)
        else:
            state.after(line)
        out.append(line)
        i += 1
    return "".join(out)


def rewrite(text, count):
    def named(name, how):
        def f(m):
            count[name] += 1
            return how(m)
        return f
    lines = text.splitlines(keepends=True)
    marked = reached_with_prefix(lines) if "vfpu" in text else None
    if marked is None and "vfpu" in text:
        count["files with a prefix set across a call"] += 1
    if marked is not None:
        text = prefixes(lines, marked, count)
    text = LOAD.sub(named("lv.q", lambda m: "    ctx.load_vfpu_quad_ct<%su>(%s, %s);\n" % (m[3], m[2], place(m[1]))), text)
    text = STORE.sub(named("sv.q", lambda m: "    ctx.store_vfpu_quad_ct<%su>(%s, %s);\n" % (m[1], m[3], place(m[2]))), text)
    text = TWO.sub(named("add/sub/mul", lambda m: "    ctx.execute_vfpu_lanes_ct<'%s', %su, %su, %su, %su>();\n"
                         % (m[4], m[5], m[1], m[3], m[2])), text)
    text = ONE.sub(named("mov/neg", lambda m: "    ctx.execute_vfpu_lanes_ct<'%s', %su, %su, %su, %su>();\n"
                         % ("n" if m[3] else " ", m[4], m[1], m[1], m[2])), text)
    text = UNIT.sub(named("idt/zero", lambda m: "    ctx.set_vfpu_unit_ct<%su, %su, %su>();\n"
                          % (m[2], m[3], m[1] if m[1] is not None else "4")), text)
    text = CLAMP.sub(named("sat", lambda m: "    ctx.execute_vfpu_lanes_ct<'c', %su, %su, %su, %su>();\n"
                          % (m[3], m[1], m[1], m[2])), text)
    for pattern, form, more in SIMPLE:
        text, n = pattern.subn(lambda m: form % (m[2], more + ", true" if m[1] else ""), text)
        count["matrix/minmax"] += n
    return re.sub(r"(ctx\.execute_vfpu_\w+?)_known\(", r"\1(", turns(text, count))


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    files = sorted(Path(sys.argv[1]).glob("generated_unit_*.cpp"))
    if not files:
        sys.exit("vfpu_quads: no generated code in %s" % sys.argv[1])
    count = collections.Counter()
    for path in files:
        old = path.read_text()
        new = rewrite(old, count)
        if new != old:
            path.write_text(new)
    print("vfpu_quads: " + (", ".join("%d %s" % (n, k) for k, n in count.most_common()) or "nothing left to rewrite"))


main()
