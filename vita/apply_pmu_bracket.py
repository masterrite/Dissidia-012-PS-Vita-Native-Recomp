#!/usr/bin/env python3
"""Wrap the functions listed in vita/pmu_functions.txt in a performance-counter slot (test 215).

The listed function's body is renamed recomp_unit_N_measured; a wrapper named as the function was
calls d012_pmu_begin(slot, address), the body, d012_pmu_end(slot). Those are weak symbols, defined
by host/bench/pmu.cpp on the Vita (where they call the d012_pmu.skprx plugin when it is loaded);
anywhere else they are null and skipped. A recursive call of a measured function restarts its slot.
Idempotent; run after apply_hot_layout.py. Usage: apply_pmu_bracket.py <generated dir>
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "// apply_pmu_bracket.py v1"
REGISTERED = re.compile(r'register_function\(0x([0-9A-F]{8})u, &(recomp_unit_\d+), "')
SIGNATURE = ("(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
             "AotFastView &aot_mem_shared)")


def main(generated: str) -> int:
    wanted = [int(line, 16) for line in open(os.path.join(HERE, "pmu_functions.txt"))
              if line.strip() and not line.startswith("#")]
    slot_of = {address: slot for slot, address in enumerate(wanted)}
    found = 0
    for name in sorted(os.listdir(generated)):
        if not re.match(r"generated_unit_\d+\.cpp$", name):
            continue
        path = os.path.join(generated, name)
        text = open(path).read()
        if MARK in text:
            found += text.count("if (d012_pmu_begin != nullptr)")
            continue
        start = {}
        for address, function in REGISTERED.findall(text):
            start[function] = min(start.get(function, 1 << 32), int(address, 16))
        changed = False
        for function, address in start.items():
            if address not in slot_of:
                continue
            definition = f"\nvoid {function}_entry{SIGNATURE} {{\n"
            if text.count(definition) != 1:
                print(f"apply_pmu_bracket: {function} (0x{address:08X}): its definition not found once")
                return 1
            slot = slot_of[address]
            begin = text.index(definition)
            end = text.index("\n}\n", begin) + 3
            wrapper = (f"[[gnu::hot]]\nvoid {function}_entry{SIGNATURE} {{\n"
                       f"    if (d012_pmu_begin != nullptr) d012_pmu_begin({slot}u, 0x{address:08X}u);\n"
                       f"    {function}_measured(rt, ctx, direct_entry_id, aot_mem_shared);\n"
                       f"    if (d012_pmu_end != nullptr) d012_pmu_end({slot}u);\n}}\n")
            text = (text[:begin] + f"\nstatic void {function}_measured{SIGNATURE} {{\n" +
                    text[begin + len(definition):end] + wrapper + text[end:])
            changed = True
            found += 1
        if changed:
            declarations = ('extern "C" [[gnu::weak]] void d012_pmu_begin(unsigned int, unsigned int);\n'
                            'extern "C" [[gnu::weak]] void d012_pmu_end(unsigned int);\n')
            first = text.index("\nnamespace psprecomp {")
            text = text[:first] + "\n" + declarations + text[first:]
        open(path, "w").write(text + (f"{MARK}\n" if MARK not in text else ""))
    print(f"apply_pmu_bracket: {found} of {len(wanted)} listed function(s) measured")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
