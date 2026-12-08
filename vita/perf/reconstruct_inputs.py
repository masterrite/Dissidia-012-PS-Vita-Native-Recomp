#!/usr/bin/env python3
"""Rebuilds the recompiler's lost profile inputs from a generated corpus.

The game code in vita/work was generated with three files from an earlier
session that are gone (HANDOFF.md, "Build workflow"):

  entry_seeds.txt       PSPRECOMP_ENTRY_SEEDS_FILE: function entries a run of
                        the game reached, one hex address per line
  native_functions.txt  PSPRECOMP_NATIVE_FUNCTIONS: "address name" lines
  blocks.txt            PSPRECOMP_HOT_BLOCKS: "address count" lines

Everything they decided is visible in the code they produced:

  * every function the generator made (its lowest registered label) is a
    seed; seeds the static analysis finds anyway change nothing, so listing
    all of them gives back at least the same functions;
  * a function whose first block calls psprecomp_native_<name> was native;
  * in a function that was profiled, the blocks that never ran are marked
    PSPRECOMP_COLD_LABEL; listing every other block of such a function with a
    count of 1000 (the generator's "ran often" threshold) marks exactly the
    same blocks cold again. Overlay blocks carry the overlay's slot
    (address + slot * 0x10000000), as the generator keys them.

Overlays share addresses (three load at 0x089DD4C0), so each overlay gets its
own seed file, used when that overlay is generated.

usage: reconstruct_inputs.py <pristine work dir> <output dir>
  The pristine work dir is the generator's output before any post-processing
  (generated/ and overlays/<prefix>/), e.g. the backup work-generated-orig.tgz.
"""
import os
import re
import sys

UNIT = re.compile(r"^void (\w+?)_entry\(CorpusRuntime")
LABEL = re.compile(r"^L_([0-9A-F]{8}):( PSPRECOMP_COLD_LABEL;)?")
NATIVE = re.compile(r"^\s+(psprecomp_native_\w+)\(ctx, rt\)")
REGISTER = re.compile(r"runtime\.register_function\(0x([0-9A-F]{8})u, &(\w+),")


def slot(prefix):
    """codegen_main.cpp block_count_slot()."""
    if prefix == "recomp":
        return 0
    h = 2166136261
    for c in prefix.encode():
        h = ((h ^ c) * 16777619) & 0xFFFFFFFF
    return 1 + h % 7


def read_corpus(folder):
    """{function: {"labels": [(addr, cold)], "native": name}}, {function: lowest registered label}."""
    functions = {}
    lowest = {}
    for name in sorted(os.listdir(folder)):
        if not name.endswith(".cpp"):
            continue
        current = None
        last_label = None
        with open(os.path.join(folder, name), encoding="utf-8") as f:
            for line in f:
                m = UNIT.match(line)
                if m:
                    current = m.group(1)
                    functions.setdefault(current, {"labels": [], "native": None})
                    last_label = None
                    continue
                m = LABEL.match(line)
                if m and current is not None:
                    address = int(m.group(1), 16)
                    functions[current]["labels"].append((address, m.group(2) is not None))
                    last_label = address
                    continue
                m = NATIVE.match(line)
                if m and current is not None and last_label is not None:
                    functions[current]["native"] = (last_label, m.group(1))
                    continue
                for address, unit in REGISTER.findall(line):
                    a = int(address, 16)
                    if unit not in lowest or a < lowest[unit]:
                        lowest[unit] = a
    return functions, lowest


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    work, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    corpora = [("recomp", os.path.join(work, "generated"))]
    overlays = os.path.join(work, "overlays")
    if os.path.isdir(overlays):
        for prefix in sorted(os.listdir(overlays)):
            corpora.append((prefix, os.path.join(overlays, prefix)))

    blocks = []
    natives = []
    summary = []
    for prefix, folder in corpora:
        functions, lowest = read_corpus(folder)
        key = slot(prefix) * 0x10000000
        profiled = 0
        for fn in functions.values():
            if any(cold for _, cold in fn["labels"]):
                profiled += 1
                blocks.extend((a + key, 1000) for a, cold in fn["labels"] if not cold)
            if fn["native"] is not None and prefix == "recomp":
                natives.append(fn["native"])
        seeds = sorted(set(lowest.values()))
        seed_name = "entry_seeds.txt" if prefix == "recomp" else f"entry_seeds_{prefix}.txt"
        with open(os.path.join(out, seed_name), "w") as f:
            f.write(f"# {prefix}: every function in the generated corpus ({len(seeds)})\n")
            f.writelines(f"{a:08X}\n" for a in seeds)
        summary.append(f"{prefix}: {len(functions)} functions, {len(seeds)} seeds, {profiled} profiled")

    with open(os.path.join(out, "blocks.txt"), "w") as f:
        f.writelines(f"{a:08X} {c}\n" for a, c in sorted(blocks))
    with open(os.path.join(out, "native_functions.txt"), "w") as f:
        f.writelines(f"{a:08X} {n}\n" for a, n in sorted(natives))
    print("\n".join(summary))
    print(f"blocks.txt: {len(blocks)} hot blocks; native_functions.txt: {len(natives)}")


if __name__ == "__main__":
    main()
