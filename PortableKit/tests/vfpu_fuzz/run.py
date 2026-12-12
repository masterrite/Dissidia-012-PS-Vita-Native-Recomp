#!/usr/bin/env python3
"""The VFPU fuzz test: random VFPU code, the generated code against the interpreter.

Random instruction words from the VFPU's encodings, kept when the decoder takes
them for a supported VFPU instruction that is not a branch (filter.cpp), are
chosen evenly by mnemonic into short functions: arithmetic, prefixes, matrix
and transposed operands, conversions, loads and stores through a0 into a data
area, transfers to and from integer registers. An encoding the interpreter
refuses (a size the instruction has not) is replaced until every function runs
to its end. Each function is run from the same seeded states (driver.cpp:
random VFPU values, special ones among them) by the interpreter and by the
code each configuration generates; the digests (every register, the VFPU
control registers, the data area) must be equal.

Half the functions are callers: VFPU work, a jal to a leaf of their own, more
VFPU work (keeping $ra on the stack); each leaf has VFPU work, a forward
branch on a random bit of a1 and two exits, the shape of the game's inlined
0x089A4520. The configurations vita+inline and vita+inline+vfpu-locals use
the game's settings (whole functions in locals, calls inlined), without and
with VFPU locals. As the generator assumes (and the game's 543 prefixes in
code all do), a prefix is always followed by a VFPU instruction before any
call, jump, return or branch.

--minimize CONFIG shrinks every function that differs in CONFIG: its
instructions are turned into nops one at a time, keeping each nop that leaves
the function still differing, until taking out any remaining instruction makes
it agree (each round tries every candidate of every function at once, as
separate functions of one program). --game-dir DIR counts how often each
mnemonic occurs in the game's own code (EBOOT.ELF and the overlay files there),
to tell differences the game can reach from those it cannot.

usage: run.py [--keep DIR] [--seed N] [--functions N] [--length N] [--cases N]
              [--psp-recomp PATH] [--only CONFIG ...] [--minimize CONFIG]
              [--game-dir DIR]
"""
import argparse
import collections
import json
import os
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
kit = here.parent.parent
sys.path.insert(0, str(here.parent / "loop_locals"))
import mips_asm  # noqa: E402
import run as loop_locals  # noqa: E402  (its configurations and build helpers)

BASE = 0x08804000
COMMON = loop_locals.COMMON
CONFIGS = {
    "block": loop_locals.BLOCK,
    "vita": loop_locals.VITA_ALWAYS,
    "vita+vfpu-locals": dict(loop_locals.VITA_ALWAYS, PSPRECOMP_VFPU_LOCALS_FUNCTIONS="@all"),
    "vfpu-locals-global": dict(loop_locals.VITA_ALWAYS, PSPRECOMP_VFPU_LOCALS="1"),
    # The game's settings: whole functions in locals and calls inlined (the
    # callers' leaves, branches and two exits, go into them), without and with
    # VFPU locals.
    "vita+inline": loop_locals.VITA_INLINE,
    # The masked memory view, as the Vita's corpus uses it: host addressing.
    "vita+host": loop_locals.VITA_HOST,
    "vita+inline+vfpu-locals": dict(loop_locals.VITA_INLINE, PSPRECOMP_VFPU_LOCALS_FUNCTIONS="@all"),
}
# Opcode spaces: arithmetic (VFPU0/1/3), single-operand and conversions
# (VFPU4), prefixes and immediates (VFPU5), matrix and other (VFPU6), VFPU7,
# transfers (COP2); loads and stores are made apart (their base must be a0).
SPACES = (0x18, 0x19, 0x1B, 0x34, 0x37, 0x3C, 0x3F, 0x12)
LOADS_STORES = (0x32, 0x36, 0x3A, 0x3E, 0x35, 0x3D)  # lv.s lv.q sv.s sv.q lvl/lvr svl/svr
NOP = 0
# A body is a list of items: an int is a random VFPU instruction (the
# minimizer and the legalizer may change it); ("fix", word) is a structural
# word (a branch, its delay slot, a return); ("jal", leaf) calls another
# function of the program.
T8, A1 = 24, 5
ANDI_T8_A1_1 = (0x0C << 26) | (A1 << 21) | (T8 << 16) | 1
JR_RA = 0x03E00008
SP, RA = 29, 31
FRAME = [(0x09 << 26) | (SP << 21) | (SP << 16) | 0xFFF0,  # addiu sp, sp, -16
         (0x2B << 26) | (SP << 21) | (RA << 16) | 12]      # sw ra, 12(sp)
UNFRAME = [(0x23 << 26) | (SP << 21) | (RA << 16) | 12,    # lw ra, 12(sp)
           (0x09 << 26) | (SP << 21) | (SP << 16) | 16]    # addiu sp, sp, 16


def beq_t8_zero(skip):
    """beq t8, zero over `skip` instructions after its delay slot."""
    return (0x04 << 26) | (T8 << 21) | (skip & 0xFFFF)


def is_prefix(item):
    return isinstance(item, int) and (item >> 24) in (0xDC, 0xDD, 0xDE)  # vpfxs vpfxt vpfxd


def prefixes_consumed(code):
    """The generator assumes no VFPU prefix is pending at a function's start
    (the game's code never leaves one pending at a call, jump, return or
    branch: its 543 prefixes are each consumed first, 7 in a branch's delay
    slot): every prefix is followed, nops aside, by a VFPU instruction before
    any structural word and before the end."""
    for i, item in enumerate(code):
        if not is_prefix(item):
            continue
        following = next((x for x in code[i + 1:] if x != NOP), None)
        if not isinstance(following, int):
            return False
    return True


def encode(item, addresses):
    if isinstance(item, int):
        return item
    kind, value = item
    if kind == "jal":
        return 0x0C000000 | ((addresses[value] >> 2) & 0x3FFFFFF)
    return value
cxx = loop_locals.cxx
run = loop_locals.run


class GenerationFailed(Exception):
    pass


def pool(rng, filter_exe):
    """Words by mnemonic (the filter's verdict on many random words)."""
    words = []
    for op in SPACES:
        for _ in range(60000 if op in (0x34, 0x3C) else 6000):
            word = (op << 26) | rng.getrandbits(26)
            if op == 0x12:
                word = (word & ~(0x1F << 16)) | (rng.randrange(8, 16) << 16)  # rt: a temporary
            words.append(word)
    for op in LOADS_STORES:
        for _ in range(3000):
            quad = op in (0x36, 0x3E)
            offset = rng.randrange(0, 0x3F0, 16 if quad else 4)
            # base a0; the two low bits of the offset field carry the register's
            # high bits (and for lv.q/sv.q bit 1 is write-back, left clear)
            word = (op << 26) | (4 << 21) | (rng.getrandbits(5) << 16) | (offset & 0xFFFC) | rng.getrandbits(2)
            if quad:
                word &= ~0x2
            words.append(word)
    text = "".join("%08X\n" % w for w in words)
    out = subprocess.run([str(filter_exe)], input=text, capture_output=True, text=True, check=True).stdout
    by_mnemonic = {}
    for line in out.splitlines():
        word, mnemonic = line.split(None, 1)
        if mnemonic in ("vflush", "vnop", "vsync"):
            continue
        by_mnemonic.setdefault(mnemonic, []).append(int(word, 16))
    return by_mnemonic


def layout(bodies):
    """The program's words (main calls every function once, so that the
    analyser finds them as functions) and each function's address."""
    address = BASE + 4 * (4 * len(bodies) + 2)
    addresses = {}
    for name, code in bodies.items():
        addresses[name] = address
        address += 4 * (len(code) + 2)
    words = []
    for name in bodies:
        words += [0x0C000000 | ((addresses[name] >> 2) & 0x3FFFFFF), 0, 0, 0]
    words += [JR_RA, 0]
    for code in bodies.values():
        words += [encode(item, addresses) for item in code] + [JR_RA, 0]
    return words, addresses


class Harness:
    def __init__(self, build, recomp, cases):
        self.build = build
        self.cases = cases
        # (A kept build folder reuses what it has: a run can be continued.)
        sources = sorted((kit / "src").glob("*.cpp"))
        self.objects = [build / (source.stem + ".o") for source in sources]
        if not all(o.exists() for o in self.objects):
            self.objects = loop_locals.build_core(build)
        self.recomp = recomp
        if not self.recomp:
            self.recomp = build / "psp_recomp"
            if not self.recomp.exists():
                run(cxx() + [kit / "tools/codegen_main.cpp", *self.objects, "-o", self.recomp])
        self.filter = build / "filter"
        if not self.filter.exists():
            run(cxx() + [here / "filter.cpp", *self.objects, "-o", self.filter])
        self.interp = build / "interpreter"
        if not self.interp.exists():
            run(cxx() + ["-DVFPU_FUZZ_INTERPRETER", here / "driver.cpp", *self.objects, "-o", self.interp])
        self.serial = 0

    def elf(self, bodies, tag):
        words, addresses = layout(bodies)
        path = self.build / ("%s.elf" % tag)
        path.write_bytes(mips_asm.elf(words, BASE))
        return path, addresses

    def interpreter_stop(self, elf, name, address):
        """Where the interpreter stops in one function, or None if it returns."""
        # (8 cases: a leaf's branch goes on a random bit of a1, and an encoding
        # the interpreter refuses on either path must be found)
        result = subprocess.run([self.interp, elf, "8", "%s=0x%08X" % (name, address)], capture_output=True, text=True)
        if result.returncode == 0:
            return None
        m = re.search(r"stopped at 0x([0-9A-F]{8})", result.stderr)
        if not m:
            raise SystemExit("the interpreter failed on %s: %s" % (name, result.stderr.strip()))
        return int(m.group(1), 16)

    def digests(self, binary, elf, addresses, dump=False):
        specs = ["%s=0x%08X" % (n, a) for n, a in addresses.items()]
        env = dict(os.environ, VFPU_FUZZ_DUMP="1") if dump else None
        result = subprocess.run([binary, elf, str(self.cases), *specs], capture_output=True, text=True, timeout=600,
                                env=env)
        if result.returncode != 0:
            raise SystemExit("%s failed (exit %d): %s" % (binary, result.returncode, result.stderr.strip()[-400:]))
        out = collections.defaultdict(list)
        for line in result.stdout.splitlines():
            name, _, rest = line.split(None, 2)
            out[name].append(dict(f.split("=") for f in rest.split()) if dump else rest)
        return out

    def differing(self, config, bodies, dump=False):
        """The functions whose generated code (in config) differs from the
        interpreter, of `bodies` (with dump: each one's values, interpreter's
        and generated, by case)."""
        self.serial += 1
        tag = "%s_%d" % (config.replace("+", "_"), self.serial)
        elf, addresses = self.elf(bodies, tag)
        reference = self.digests(self.interp, elf, addresses, dump)
        out = self.build / tag
        shutil.rmtree(out, ignore_errors=True)
        env = dict(os.environ, **COMMON, **CONFIGS[config])
        for key in ("PSPRECOMP_VFPU_LOCALS_FUNCTIONS", "PSPRECOMP_FUNCTION_LOCALS"):
            if env.get(key) == "@all":
                env[key] = ",".join("%08X" % a for a in addresses.values())
        for key in ("PSPRECOMP_HOOKS_FILE", "PSPRECOMP_SELF_LOOPS"):
            env.pop(key, None)
        generated = subprocess.run([str(self.recomp), str(elf), "--auto", str(out), "0x%08X" % BASE, "0x4000"],
                                   env=env, capture_output=True, text=True)
        if generated.returncode != 0:
            raise GenerationFailed((generated.stderr or generated.stdout).strip().splitlines()[-1:] or ["?"])
        binary = out / "driver"
        run(cxx() + ["-I" + str(out), here / "driver.cpp", *sorted(out.glob("generated_*.cpp")), *self.objects,
                     "-o", binary])
        mine = self.digests(binary, elf, addresses, dump)
        shutil.rmtree(out, ignore_errors=True)
        if dump:
            return reference, mine
        return {name for name in bodies if mine.get(name) != reference.get(name)}


def random_bodies(rng, by_mnemonic, functions, length):
    """Half plain functions; the other half callers, each with its leaf: VFPU
    work, a forward branch on a random bit of a1, two exits (the shape of the
    game's 0x089A4520, inlined into its callers)."""
    names = sorted(by_mnemonic)

    def pick(n):
        # (a run of random instructions never ends in a prefix: the run is
        # followed by a structural word or the function's end)
        out = [rng.choice(by_mnemonic[rng.choice(names)]) for _ in range(n)]
        while out and is_prefix(out[-1]):
            out[-1] = rng.choice(by_mnemonic[rng.choice(names)])
        return out
    bodies = {}
    for f in range(functions):
        if f % 2 == 0:
            bodies["f%03d" % f] = pick(length)
            continue
        third = max(2, length // 3)
        leaf = "g%03d" % f
        after_branch = pick(third)
        # the leaf: work; t8 = a1 & 1; beq t8, zero, over (the first exit);
        # work; return; (over:) work; (the body's own return ends it)
        bodies[leaf] = (pick(third) + [("fix", ANDI_T8_A1_1), ("fix", beq_t8_zero(len(after_branch) + 2)), ("fix", NOP)]
                        + after_branch + [("fix", JR_RA), ("fix", NOP)] + pick(third))
        # the caller keeps its return address on the stack around the call
        bodies["f%03d" % f] = ([("fix", w) for w in FRAME] + pick(third) + [("jal", leaf), ("fix", NOP)] + pick(third)
                               + [("fix", w) for w in UNFRAME])
    return bodies


def legalize(harness, rng, by_mnemonic, bodies):
    """Replace instructions the interpreter refuses until every function returns."""
    names = sorted(by_mnemonic)
    for _ in range(400):
        elf, addresses = harness.elf(bodies, "legalize")
        stopped = None
        for name, address in addresses.items():
            at = harness.interpreter_stop(elf, name, address)
            if at is not None:
                stopped = (name, (at - address) // 4)
                break
        if stopped is None:
            return bodies
        name, index = stopped
        if not 0 <= index < len(bodies[name]):
            # A caller stopped in its leaf: the instruction is the leaf's.
            at = addresses[name] + 4 * index
            owner = next((n for n, a in addresses.items() if a <= at < a + 4 * len(bodies[n])), None)
            if owner is None:
                raise SystemExit("%s stopped at 0x%08X, in no function's body" % (name, at))
            name, index = owner, (at - addresses[owner]) // 4
        if not isinstance(bodies[name][index], int):
            raise SystemExit("%s stopped at a structural word (%d)" % (name, index))
        while True:
            bodies[name][index] = rng.choice(by_mnemonic[rng.choice(names)])
            if prefixes_consumed(bodies[name]):
                break
    raise SystemExit("400 replacements and a function still stops in the interpreter")


def minimize(harness, config, bodies, failing, state_path):
    """Each failing function shrunk until no instruction can be taken out. The
    state is saved after every round (state_path), and a run with the same
    kept build folder continues from it."""
    if state_path.exists():
        state = json.loads(state_path.read_text())
        current, active, rounds = state["current"], set(state["active"]), state["rounds"]
        current = {name: as_items(code) for name, code in current.items()}
        print("     continuing after round %d, %d functions still shrinking" % (rounds, len(active)), flush=True)
    else:
        current = {name: list(bodies[name]) for name in failing}
        active = set(failing)
        rounds = 0
    while active:
        rounds += 1
        variants = {}
        for name in sorted(active):
            for p, word in enumerate(current[name]):
                if isinstance(word, int) and word != NOP:
                    trial = list(current[name])
                    trial[p] = NOP
                    if prefixes_consumed(trial):  # (a removal may not leave a prefix pending)
                        variants["%s_x%02d" % (name, p)] = trial
            # (a caller's variants call its leaf as it stands)
            for item in current[name]:
                if isinstance(item, list) and item[0] == "jal" or isinstance(item, tuple) and item[0] == "jal":
                    variants.setdefault(item[1], bodies[item[1]])
        if not variants:
            break
        still = harness.differing(config, variants)
        progressed = set()
        for name in sorted(active):
            for p in range(len(current[name])):
                if "%s_x%02d" % (name, p) in still:
                    current[name][p] = NOP
                    progressed.add(name)
                    break
        print("     round %d: %d candidates, %d functions shrank" % (rounds, len(variants), len(progressed)),
              flush=True)
        active = progressed
        state_path.write_text(json.dumps({"config": config, "current": current, "active": sorted(active),
                                          "rounds": rounds}))
    return {name: [w for w in code if w != NOP] for name, code in current.items()}


def as_items(code):
    """A body back from JSON: its structural items as tuples again."""
    return [tuple(item) if isinstance(item, list) else item for item in code]


def explain(harness, config, minimal, groups, describe, bodies):
    """For one function of each minimal difference: the values that differ in
    its first differing case, the interpreter's and the generated code's."""
    chosen = {names[0]: minimal[names[0]] for names in groups.values()}
    # (a caller brings its leaf: as minimized if it was, else as it is)
    for code in list(chosen.values()):
        for item in code:
            if isinstance(item, tuple) and item[0] == "jal":
                chosen.setdefault(item[1], minimal.get(item[1], bodies[item[1]]))
    reference, mine = harness.differing(config, chosen, dump=True)
    print("values that differ (first differing case; interpreter -> generated code):")
    for name, code in chosen.items():
        for case, (a, b) in enumerate(zip(reference[name], mine[name])):
            fields = [k for k in a if a[k] != b.get(k)]
            if not fields:
                continue
            def show(k, v):
                if k.startswith(("v", "f")) and k[1:].isdigit():
                    x = struct.unpack("<f", struct.pack("<I", int(v, 16)))[0]
                    return "%s(%.9g)" % (v, x)
                return v
            print("  %s (case %d): %s" % (describe(code), case,
                                          "; ".join("%s %s -> %s" % (k, show(k, a[k]), show(k, b.get(k, "?")))
                                                    for k in fields[:6])))
            break


def game_mnemonics(game_dir, filter_exe):
    """How often each VFPU mnemonic occurs in the game's executable segments."""
    counts = collections.Counter()
    files = [p for p in sorted(Path(game_dir).iterdir())
             if p.name.upper() in ("EBOOT.ELF", "LIBSUPPREACC.PRX") or re.match(r"OVL_.*\.ELF$", p.name.upper())]
    words = []
    for path in files:
        data = path.read_bytes()
        if data[:4] != b"\x7fELF":
            continue
        phoff, = struct.unpack_from("<I", data, 28)
        phnum, = struct.unpack_from("<H", data, 44)
        for i in range(phnum):
            p_type, offset, vaddr, paddr, filesz, memsz, flags, align = struct.unpack_from("<8I", data, phoff + 32 * i)
            if p_type == 1 and flags & 1:  # loadable and executable
                words += struct.unpack_from("<%dI" % (filesz // 4), data, offset)
    text = "".join("%08X\n" % w for w in words)
    out = subprocess.run([str(filter_exe)], input=text, capture_output=True, text=True, check=True).stdout
    for line in out.splitlines():
        counts[line.split(None, 1)[1]] += 1
    return counts, [p.name for p in files]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--keep")
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--functions", type=int, default=40)
    parser.add_argument("--length", type=int, default=20)
    parser.add_argument("--cases", type=int, default=40)
    parser.add_argument("--psp-recomp", default=os.environ.get("PSPRECOMP_CODEGEN_PATH"))
    parser.add_argument("--only", nargs="*")
    parser.add_argument("--minimize")
    parser.add_argument("--game-dir")
    parser.add_argument("--nan-canonical", action="store_true",
                        help="every NaN counts as one NaN (sign and payload aside)")
    parser.add_argument("--explain", action="store_true",
                        help="after --minimize: for each minimal difference, the values that differ in its first "
                             "differing case, interpreter against generated code")
    args = parser.parse_args()
    if args.nan_canonical:
        os.environ["VFPU_FUZZ_CANON_NAN"] = "1"
    build = Path(args.keep) if args.keep else Path(tempfile.mkdtemp(prefix="vfpu_fuzz_"))
    build.mkdir(parents=True, exist_ok=True)
    try:
        harness = Harness(build, args.psp_recomp, args.cases)
        rng = random.Random(args.seed)
        by_mnemonic = pool(rng, harness.filter)
        mnemonic_of = {w: m for m, ws in by_mnemonic.items() for w in ws}
        def describe(code):
            out = []
            for w in code:
                if isinstance(w, int):
                    out.append(mnemonic_of.get(w, "nop" if w == NOP else "%08X" % w))
                elif w[0] == "jal":
                    out.append("jal " + w[1])
                else:
                    out.append({ANDI_T8_A1_1: "andi t8,a1,1", JR_RA: "jr ra", NOP: "nop", FRAME[0]: "addiu sp,-16",
                                FRAME[1]: "sw ra", UNFRAME[0]: "lw ra", UNFRAME[1]: "addiu sp,16"}.get(w[1], "beq t8,zero"))
            return "; ".join(out)
        bodies = legalize(harness, rng, by_mnemonic, random_bodies(rng, by_mnemonic, args.functions, args.length))
        print("seed %d: %d functions of %d instructions from %d mnemonics, %d cases each"
              % (args.seed, args.functions, args.length, len(by_mnemonic), args.cases), flush=True)
        failures = 0
        failing_in = {}
        resuming = args.minimize and (build / ("minimize_%s.json" % args.minimize.replace("+", "_"))).exists()
        for config in CONFIGS:
            if resuming or (args.only and config not in args.only):
                continue
            try:
                differ = harness.differing(config, bodies)
            except GenerationFailed as e:
                print("FAIL %s: psp_recomp failed: %s" % (config, " ".join(e.args[0])), flush=True)
                failures += 1
                continue
            failing_in[config] = differ
            if not differ:
                print("ok   %s: %d functions x %d cases match the interpreter" % (config, len(bodies), args.cases),
                      flush=True)
                continue
            failures += 1
            first = sorted(differ)[0]
            print("FAIL %s: %d of %d functions differ from the interpreter (%s); the first, %s: %s"
                  % (config, len(differ), len(bodies), " ".join(sorted(differ)), first, describe(bodies[first])),
                  flush=True)
        state_path = build / ("minimize_%s.json" % (args.minimize or "").replace("+", "_"))
        if args.minimize and (failing_in.get(args.minimize) or state_path.exists()):
            failing = sorted(failing_in.get(args.minimize, ()))
            print("minimizing %d functions in %s" % (len(failing), args.minimize), flush=True)
            minimal = minimize(harness, args.minimize, bodies, failing, state_path)
            game, files = (game_mnemonics(args.game_dir, harness.filter) if args.game_dir else ({}, []))
            if files:
                print("game code read: %s" % ", ".join(files))
            groups = collections.defaultdict(list)
            for name, code in sorted(minimal.items()):
                groups[describe(code)].append(name)
            print("%d minimal differences (instructions that alone make the generated code differ):" % len(groups))
            for text, names in sorted(groups.items(), key=lambda kv: -len(kv[1])):
                used = ""
                if files:
                    used = " | in the game: " + ", ".join("%s %d" % (m, game.get(m, 0))
                                                         for m in dict.fromkeys(text.split("; ")))
                print("  %-60s x%d%s" % (text, len(names), used))
            if args.explain:
                explain(harness, args.minimize, minimal, groups, describe, bodies)
        return 1 if failures else 0
    finally:
        if not args.keep:
            shutil.rmtree(build, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
