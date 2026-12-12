#!/usr/bin/env python3
"""Loop-locals and generator-hook check: no game image needed.

Assembles the loops of programs.py into a small executable, recompiles it with
psp_recomp in every register-locals configuration the ports use (with fast
loops on and off at run time, with the hooks of hooks.txt, and with the loop
setting changed inside calls by toggle_hooks.txt), runs each function from a
few hundred random states and compares every final guest state (registers,
FPU, the memory the loops touch) with the interpreter's.

It also checks that loop-locals code with its fast paths taken out is exactly
plain block mode's code: what the SELECT menu's loop A/B runs as "old" is then
the old code itself, plus the tests of the setting.

usage: run.py [--keep DIR] [--cases N] [--psp-recomp PATH] [--only CONFIG ...]

PSPRECOMP_CODEGEN_PATH (or --psp-recomp) names a psp_recomp to test; otherwise
one is built from this tree with $CXX (default g++).
"""
import argparse
import concurrent.futures
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
kit = here.parents[1]
sys.path.insert(0, str(here))
import mips_asm  # noqa: E402
import programs  # noqa: E402

COMMON = {"PSPRECOMP_REAL_ENTRIES": "1", "PSPRECOMP_UNITS": "functions"}
BLOCK = {"PSPRECOMP_GPR_LOCALS": "block"}
LOOPS = dict(BLOCK, PSPRECOMP_LOOP_LOCALS="1")
# What vita/perf/gen_env.sh generates the Vita corpus with (no seeds or game lists).
VITA = dict(LOOPS, PSPRECOMP_FPR_LOCALS="1", PSPRECOMP_INLINE_UNALIGNED="1", PSPRECOMP_FAST_MEMORY="1")
# Fast-only loops (test 76: no run-time switch, no slow path); the Vita's own settings.
ALWAYS = dict(BLOCK, PSPRECOMP_LOOP_LOCALS="always")
VITA_ALWAYS = dict(VITA, PSPRECOMP_LOOP_LOCALS="always")
# Whole-function register retention for the listed functions (test 80): "@all"
# becomes the addresses of every test function.
VITA_FUNCTION = dict(VITA_ALWAYS, PSPRECOMP_FUNCTION_LOCALS="@all")
# Guest-level inlining of short straight-line callees (the build after test 80).
VITA_INLINE = dict(VITA_FUNCTION, PSPRECOMP_INLINE_CALLS="40")
# The masked memory view, as the Vita's corpus uses it (the test runtime's RAM
# is 32 MiB): with it the generator's host addressing (a guest access through a
# base register and an offset as the register's host pointer plus the offset).
VITA_HOST = dict(VITA_INLINE, PSPRECOMP_UNCHECKED_MEMORY="0x01FFFFFF")
HOOKS = ("hooks.txt",)
TOGGLE = ("hooks.txt", "toggle_hooks.txt")
# name: (generator settings, hook files)
CONFIGS = {
    "ctx": ({}, ()),
    "block": (BLOCK, ()),
    "loops": (LOOPS, ()),
    "vita": (VITA, ()),
    "abi": ({"PSPRECOMP_GPR_LOCALS": "abi", "PSPRECOMP_FPR_LOCALS": "1"}, ()),
    "ctx+hooks": ({}, HOOKS),
    "loops+hooks": (LOOPS, HOOKS),
    "vita+hooks": (VITA, HOOKS),
    "loops+toggle": (LOOPS, TOGGLE),
    "vita+toggle": (VITA, TOGGLE),
    "always": (ALWAYS, ()),
    "vita-always": (VITA_ALWAYS, ()),
    "vita-always+hooks": (VITA_ALWAYS, HOOKS),
    "vita-function": (VITA_FUNCTION, ()),
    "vita-function+hooks": (VITA_FUNCTION, HOOKS),
    "vita-inline": (VITA_INLINE, ()),
    "vita-inline+hooks": (VITA_INLINE, HOOKS),
    "vita-host": (VITA_HOST, ()),
    "vita-host+hooks": (VITA_HOST, HOOKS),
}


def render_hooks(files, asm, path):
    """The hook files joined, each @label replaced by its address in programs.py."""
    def address(m):
        if m.group(1) not in asm.labels:
            raise SystemExit("%s: no label %s in programs.py" % (path.name, m.group(1)))
        return "0x%08X" % asm.address(m.group(1))
    lines = []
    for name in files:
        for line in (here / name).read_text().splitlines():
            comment = line.lstrip().startswith(("#", ";"))
            lines.append(line if comment else re.sub(r"@([A-Za-z_]\w*)", address, line))
        lines.append("")
    path.write_text("\n".join(lines))
    return path


def block_mode_text(text):
    """Loop-locals code as it runs with fast_loops_ off: every fast path taken
    out (the fast labels, the jumps to them, the stores made only while fast
    loops are on), so that it can be compared with plain block mode's."""
    text = re.sub(r" FL_[0-9A-F]{8}:", "", text)
    text = re.sub(r"if \(rt\.fast_loops_\) goto FL_[0-9A-F]{8}; ", "", text)
    text = re.sub(r"\{ if \(rt\.fast_loops_\) \{ [^{}]*\} \} ", "", text)
    # Block mode leaves a jump or a return with nothing to store unwrapped
    # (the game's code also has these for LOCAL_DISPATCH and returns).
    text = re.sub(r"\{ (goto [A-Za-z_0-9]+;) \}", r"\1", text)
    text = re.sub(r"\{ (return;) \}", r"\1", text)
    lines = (line.rstrip() for line in text.splitlines())
    return "\n".join(line for line in lines if line.strip())


def check_block_equivalence(recomp, elf, name, env, out, build):
    """With fast_loops_ off, the code `out` holds must be block mode's own."""
    plain = build / (name + "_blockref")
    shutil.rmtree(plain, ignore_errors=True)
    plain_env = dict(os.environ, **COMMON, **env)
    for key in ("PSPRECOMP_LOOP_LOCALS", "PSPRECOMP_SELF_LOOPS", "PSPRECOMP_HOOKS_FILE"):
        plain_env.pop(key, None)
    run([recomp, elf, "--auto", plain, "0x%08X" % programs.BASE, "0x4000"], env=plain_env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    differ = []
    fast_jumps = 0
    for path in sorted(out.glob("generated_unit_*.cpp")):
        text = path.read_text()
        fast_jumps += text.count("goto FL_")
        if block_mode_text(text) != block_mode_text((plain / path.name).read_text()):
            differ.append(path.name)
    if differ:
        print("FAIL %s: with fast loops off the code is not block mode's (%s; compare %s with %s)"
              % (name, ", ".join(differ), out, plain))
        return 1
    if fast_jumps == 0:
        print("FAIL %s: no fast jumps generated, so nothing was compared" % name)
        return 1
    print("ok   %s: with fast loops off, the code is block mode's (%d fast jumps taken out)" % (name, fast_jumps))
    return 0


def cxx():
    return [os.environ.get("CXX", "g++"), "-std=c++20", "-O2", "-I" + str(kit / "include"), "-I" + str(here)]


def run(args, **kw):
    return subprocess.run([str(a) for a in args], check=True, **kw)


def build_core(build):
    objects = []
    jobs = []
    with concurrent.futures.ThreadPoolExecutor() as pool:
        for source in sorted((kit / "src").glob("*.cpp")):
            obj = build / (source.stem + ".o")
            objects.append(obj)
            jobs.append(pool.submit(run, cxx() + ["-c", source, "-o", obj]))
        for job in jobs:
            job.result()
    return objects


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--keep")
    parser.add_argument("--cases", type=int, default=300)
    parser.add_argument("--psp-recomp", default=os.environ.get("PSPRECOMP_CODEGEN_PATH"))
    parser.add_argument("--only", nargs="*")
    args = parser.parse_args()
    build = Path(args.keep) if args.keep else Path(tempfile.mkdtemp(prefix="loop_locals_"))
    build.mkdir(parents=True, exist_ok=True)
    try:
        objects = build_core(build)
        recomp = args.psp_recomp
        if not recomp:
            recomp = build / "psp_recomp"
            run(cxx() + [kit / "tools/codegen_main.cpp", *objects, "-o", recomp])

        asm = programs.build()
        elf = build / "loop_locals.elf"
        elf.write_bytes(mips_asm.elf(asm.words(), programs.BASE))
        specs = ["%s=0x%08X" % (name, asm.address(name)) for name in programs.FUNCTIONS]

        interp = build / "interpreter"
        run(cxx() + ["-DLOOP_TEST_INTERPRETER", here / "driver.cpp", *objects, "-o", interp])
        reference = subprocess.run([interp, elf, str(args.cases), *specs], check=True,
                                   capture_output=True, text=True).stdout.splitlines()

        failures = 0
        for name, (env, hook_files) in CONFIGS.items():
            if args.only and name not in args.only:
                continue
            out = build / name.replace("+", "_")
            shutil.rmtree(out, ignore_errors=True)
            gen_env = dict(os.environ, **COMMON, **env)
            if gen_env.get("PSPRECOMP_FUNCTION_LOCALS") == "@all":
                gen_env["PSPRECOMP_FUNCTION_LOCALS"] = ",".join("%08X" % asm.address(n) for n in programs.FUNCTIONS)
            for key in ("PSPRECOMP_HOOKS_FILE", "PSPRECOMP_SELF_LOOPS"):
                gen_env.pop(key, None)
            hooks = None
            if hook_files:
                hooks = render_hooks(hook_files, asm, build / (name.replace("+", "_") + "_hooks.txt"))
                gen_env["PSPRECOMP_HOOKS_FILE"] = str(hooks)
            run([recomp, elf, "--auto", out, "0x%08X" % programs.BASE, "0x4000"], env=gen_env,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            switchable = env.get("PSPRECOMP_LOOP_LOCALS") not in (None, "always")
            if switchable and not hook_files:
                failures += check_block_equivalence(recomp, elf, name.replace("+", "_"), env, out, build)
            if hooks:
                # tools/apply_hooks.py on the same corpus generated without hooks
                # must write exactly what the generator wrote.
                plain = build / (name.replace("+", "_") + "_applied")
                shutil.rmtree(plain, ignore_errors=True)
                plain_env = dict(gen_env)
                plain_env.pop("PSPRECOMP_HOOKS_FILE")
                run([recomp, elf, "--auto", plain, "0x%08X" % programs.BASE, "0x4000"], env=plain_env,
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                run([sys.executable, kit / "tools/apply_hooks.py", hooks, plain],
                    stdout=subprocess.DEVNULL)
                differ = [p.name for p in sorted(out.glob("generated_unit_*.cpp"))
                          if p.read_text() != (plain / p.name).read_text()]
                if differ:
                    print("FAIL %s: tools/apply_hooks.py wrote other text than psp_recomp in %s"
                          % (name, ", ".join(differ)))
                    failures += 1
                again = subprocess.run([sys.executable, kit / "tools/apply_hooks.py", hooks, plain,
                                        "--check"], capture_output=True, text=True)
                if again.returncode != 0:
                    print("FAIL %s: apply_hooks.py --check after applying: %s" % (name, again.stderr.strip()))
                    failures += 1
            binary = out / "driver"
            defines = (["-DLOOP_TEST_HOOKS"] if hook_files else []) + \
                (["-DLOOP_TEST_TOGGLE"] if "toggle_hooks.txt" in hook_files else [])
            run(cxx() + defines + ["-I" + str(out), here / "driver.cpp",
                *sorted(out.glob("generated_*.cpp")), *objects, "-o", binary])
            settings = ("1", "0") if switchable else ("1",)
            for fast in settings:
                label = name + (" fast_loops=" + fast if len(settings) > 1 else "")
                try:
                    # A register left stale by a missing store can keep a loop counter
                    # from ever reaching zero: a hang is a failure too.
                    result = subprocess.run([binary, elf, str(args.cases), *specs], capture_output=True,
                                            text=True, timeout=60,
                                            env=dict(os.environ, LOOP_TEST_FAST_LOOPS=fast))
                except subprocess.TimeoutExpired:
                    print("FAIL %s: did not finish in 60 seconds (a loop that never ends)" % label)
                    failures += 1
                    continue
                lines = result.stdout.splitlines()
                if result.returncode != 0:
                    print("FAIL %s: exit %d: %s" % (label, result.returncode, result.stderr.strip()))
                    failures += 1
                    continue
                bad = [(want, got) for want, got in zip(reference, lines) if want != got]
                if len(lines) != len(reference) or bad:
                    first = bad[0] if bad else ("%d lines" % len(reference), "%d lines" % len(lines))
                    print("FAIL %s: %d of %d cases differ from the interpreter; first: %s / %s"
                          % (label, len(bad), len(reference), first[0], first[1]))
                    failures += 1
                else:
                    extra = (" (" + result.stderr.strip() + ")") if hooks else ""
                    print("ok   %s: %d cases match the interpreter%s" % (label, len(lines), extra))
        if failures:
            print("%d configuration(s) failed" % failures)
            return 1
        return 0
    finally:
        if not args.keep:
            shutil.rmtree(build, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
