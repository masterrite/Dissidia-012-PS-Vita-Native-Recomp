#!/usr/bin/env python3
"""Mark the functions that run (vita/hot_functions.txt) [[gnu::hot]] (test 213).

GCC puts a hot function in a .text.hot section, and the linker places all of them together: the
machine code the game core runs (about 1.6 MB on the map, in some 2,000 functions) then sits in under
3 MB instead of spread over the game code's 13 MB. Test 212's counters: 14% of the game core's cycles
stall on the instruction cache. Only where the code sits changes, not what it does.

The attribute goes on a line of its own, so tools that look for '^void recomp_unit_N_entry(' still
find every function. Idempotent (a marker at each unit's end). Run after apply_hot_natives.py.
Usage: apply_hot_layout.py <generated dir>
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
MARK = "// apply_hot_layout.py v1"
DEFINITION = re.compile(r"^void (recomp_unit_\d+)_entry\(CorpusRuntime", re.M)
REGISTERED = re.compile(r'register_function\(0x([0-9A-F]{8})u, &(recomp_unit_\d+), "')


def main(generated: str) -> int:
    hot = {int(line, 16) for line in open(os.path.join(HERE, "hot_functions.txt"))
           if line.strip() and not line.startswith("#")}
    marked = units = 0
    for name in sorted(os.listdir(generated)):
        if not re.match(r"generated_unit_\d+\.cpp$", name):
            continue
        path = os.path.join(generated, name)
        text = open(path).read()
        if MARK in text:
            marked += text.count("[[gnu::hot]]\nvoid recomp_unit_")
            continue
        start = {}  # a function's start: the lowest address registered for it
        for address, function in REGISTERED.findall(text):
            start[function] = min(start.get(function, 1 << 32), int(address, 16))
        count = 0

        def mark(match: re.Match) -> str:
            nonlocal count
            if start.get(match.group(1)) in hot:
                count += 1
                return "[[gnu::hot]]\n" + match.group(0)
            return match.group(0)

        text = DEFINITION.sub(mark, text)
        open(path, "w").write(text + f"{MARK}: {count} function(s) marked hot\n")
        marked += count
        units += 1
    print(f"apply_hot_layout: {marked} of {len(hot)} listed function(s) marked hot ({units} unit(s) changed)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
