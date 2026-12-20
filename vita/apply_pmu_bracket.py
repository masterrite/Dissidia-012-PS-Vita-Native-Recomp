#!/usr/bin/env python3
"""Wrap the functions listed in vita/pmu_functions.txt in a performance-counter slot (test 215).

The listed function's body is renamed recomp_unit_N_measured; a wrapper named as the function was
calls d012_pmu_begin(slot, address), the body, d012_pmu_end(slot). Those are weak symbols, defined
by host/bench/pmu.cpp on the Vita (where they call the d012_pmu.skprx plugin when it is loaded);
anywhere else they are null and skipped. A recursive call of a measured function restarts its slot.
Idempotent; run after apply_hot_layout.py. Usage: apply_pmu_bracket.py <generated dir> [--overlay]
(Test 289) --overlay: an overlay's corpus (regenerate.sh runs it on each): a function whose definition is
not found is reported and skipped instead of stopping the regeneration.
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "// apply_pmu_bracket.py v1"
REGISTERED = re.compile(r'register_function\(0x([0-9A-F]{8})u, &([A-Za-z0-9_]*unit_\d+), "')
SIGNATURE = ("(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
             "AotFastView &aot_mem_shared)")


def main(generated: str, overlay: bool = False) -> int:
    # A line is an address, optionally followed by an overlay's name (test 296): that slot is placed only in
    # the overlay whose directory name holds that word ("battle", "menu", ...). Overlays share their load
    # address, so an address can be a function's start in one and a point inside a function in another (the
    # battle overlay's 0x08B37604 is a return point in the menu overlay). Without a name: the main program,
    # and every overlay that has the address as an entry.
    lines = [line.split() for line in open(os.path.join(HERE, "pmu_functions.txt"))
             if line.strip() and not line.startswith("#")]
    where = os.path.basename(os.path.normpath(generated)).lower()
    slot_of = {}
    for slot, fields in enumerate(lines):
        address = int(fields[0], 16)
        only = fields[1].lower() if len(fields) > 1 else None
        if only is not None and not (overlay and only in where):
            continue
        slot_of[address] = slot
    found = 0
    for name in sorted(os.listdir(generated)):
        if not re.match(r"generated_unit_\d+\.cpp$", name):
            continue
        path = os.path.join(generated, name)
        text = open(path).read()
        if MARK in text:
            found += text.count("if (d012_pmu_begin != nullptr)") + text.count("rt.measure_begin(")
            continue
        start = {}
        for address, function in REGISTERED.findall(text):
            start[function] = min(start.get(function, 1 << 32), int(address, 16))
        changed = False
        if overlay:
            # An overlay's unit holds many functions (block mode): its entry is bracketed for the listed
            # addresses only, known by the entry id the runtime passes or, without one, by ctx.pc. A large
            # overlay is a module of its own that imports nothing (PortableKit.cmake), so the brackets call
            # the host's counters through the runtime (CorpusRuntime::measure_begin/measure_end), not
            # through weak symbols, which stay null there (test 289 measured nothing in the overlay).
            units = {}
            for address, function in REGISTERED.findall(text):
                if int(address, 16) in slot_of:
                    units.setdefault(function, []).append(int(address, 16))
            for function, addresses in units.items():
                definition = f"\nvoid {function}_entry{SIGNATURE} {{\n"
                if text.count(definition) != 1:
                    print(f"apply_pmu_bracket: {function}: its definition not found once")
                    continue
                begin = text.index(definition)
                end = text.index("\n}\n", begin) + 3
                cases = []
                for address in sorted(set(addresses)):
                    case = re.search(r"case (\d+)u: goto L_%08X;" % address, text)  # (the body may be wrapped already)
                    if case is None:
                        print(f"apply_pmu_bracket: 0x{address:08X}: no entry id in {function}")
                        continue
                    cases.append((address, int(case.group(1)), slot_of[address]))
                if not cases:
                    continue
                body = ""
                for address, entry, slot in cases:
                    body += (f"    if (direct_entry_id == {entry}u || (direct_entry_id == 0u && ctx.pc == 0x{address:08X}u)) {{\n"
                             f"        rt.measure_begin({slot}u, 0x{address:08X}u);\n"
                             f"        {function}_measured(rt, ctx, direct_entry_id, aot_mem_shared);\n"
                             f"        rt.measure_end({slot}u);\n"
                             f"        return;\n    }}\n")
                wrapper = (f"void {function}_entry{SIGNATURE} {{\n" + body +
                           f"    {function}_measured(rt, ctx, direct_entry_id, aot_mem_shared);\n}}\n")
                text = (text[:begin] + f"\nstatic void {function}_measured{SIGNATURE} {{\n" +
                        text[begin + len(definition):end] + wrapper + text[end:])
                changed = True
                found += len(cases)
        for function, address in ({} if overlay else start).items():
            if address not in slot_of:
                continue
            definition = f"\nvoid {function}_entry{SIGNATURE} {{\n"
            if text.count(definition) != 1:
                print(f"apply_pmu_bracket: {function} (0x{address:08X}): its definition not found once")
                if overlay:
                    continue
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
        if changed and not overlay:
            declarations = ('extern "C" [[gnu::weak]] void d012_pmu_begin(unsigned int, unsigned int);\n'
                            'extern "C" [[gnu::weak]] void d012_pmu_end(unsigned int);\n')
            first = text.find("\nnamespace psprecomp {")
            if first < 0:
                first = text.index("\nnamespace ")
            text = text[:first] + "\n" + declarations + text[first:]
        open(path, "w").write(text + (f"{MARK}\n" if MARK not in text else ""))
    print(f"apply_pmu_bracket: {os.path.basename(os.path.normpath(generated))}: {found} of {len(slot_of)} "
          f"listed function(s) measured")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], "--overlay" in sys.argv[2:]))
