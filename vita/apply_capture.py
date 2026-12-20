#!/usr/bin/env python3
"""Capture an overlay function's state at its entry for the rewrites' harness (test 297).

For each line of vita/capture_functions.txt ("ADDRESS OVERLAY", e.g. "0x08A64400 battle"), the overlay whose
directory name holds that word gets a call to rt.capture_state(ctx, ADDRESS) at that function's entry, known
by the entry id the runtime passes or, without one, by ctx.pc (as apply_pmu_bracket.py --overlay). The host
decides which calls it writes (stall_watchdog.cpp, d012_capture_context): ux0:data/D012/state_<address>_<n>.bin,
the file difftest --state reads. An overlay is a module that imports nothing, so the call goes through the
runtime (CorpusHostApi::capture_state). Idempotent. Usage: apply_capture.py <overlay's generated dir>
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "// apply_capture.py v1"
sys.path.insert(0, HERE)
from apply_pmu_bracket import REGISTERED, SIGNATURE  # noqa: E402  (the same entry functions)


def main(generated: str) -> int:
    where = os.path.basename(os.path.normpath(generated)).lower()
    wanted = set()
    listing = os.path.join(HERE, "capture_functions.txt")
    for line in open(listing):
        fields = line.split()
        if fields and not fields[0].startswith("#") and len(fields) > 1 and fields[1].lower() in where:
            wanted.add(int(fields[0], 16))
    placed = 0
    for name in sorted(os.listdir(generated)):
        if not re.match(r"generated_unit_\d+\.cpp$", name):
            continue
        path = os.path.join(generated, name)
        text = open(path).read()
        if MARK in text:
            placed += text.count("rt.capture_state(")
            continue
        units = {}
        for address, function in REGISTERED.findall(text):
            if int(address, 16) in wanted:
                units.setdefault(function, []).append(int(address, 16))
        changed = False
        for function, addresses in units.items():
            definition = f"\nvoid {function}_entry{SIGNATURE} {{\n"
            if text.count(definition) != 1:
                print(f"apply_capture: {function}: its definition not found once")
                continue
            begin = text.index(definition)
            end = text.index("\n}\n", begin) + 3
            body = ""
            for address in sorted(set(addresses)):
                case = re.search(r"case (\d+)u: goto L_%08X;" % address, text)  # (the body may be wrapped already)
                if case is None:
                    print(f"apply_capture: 0x{address:08X}: no entry id in {function}")
                    continue
                body += (f"    if (direct_entry_id == {case.group(1)}u || (direct_entry_id == 0u && "
                         f"ctx.pc == 0x{address:08X}u)) rt.capture_state(ctx, 0x{address:08X}u);\n")
                placed += 1
            if not body:
                continue
            wrapper = (f"void {function}_entry{SIGNATURE} {{\n" + body +
                       f"    {function}_uncaptured(rt, ctx, direct_entry_id, aot_mem_shared);\n}}\n")
            text = (text[:begin] + f"\nstatic void {function}_uncaptured{SIGNATURE} {{\n" +
                    text[begin + len(definition):end] + wrapper + text[end:])
            changed = True
        if changed:
            open(path, "w").write(text + f"{MARK}\n")
    print(f"apply_capture: {os.path.basename(os.path.normpath(generated))}: {placed} of {len(wanted)} placed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
