#!/usr/bin/env python3
"""Checks the NEON forms of the VFPU operations (include/psprecomp/vfpu_quads.hpp)
against the portable ones, for exactly the register combinations the generated
code uses.

It collects every ctx.<operation>_ct<...>() of the given generated folders,
compiles them twice for ARM (with NEON; without, PSPRECOMP_VFPU_NO_NEON) and
compares the 128 registers and the control registers after each, on random
register files. Run on the PC with arm-linux-gnueabihf-g++ and qemu-arm.

usage: vfpu_quads_test.py <generated dir>... [--trials N] [--work DIR] [--psp-maths]
"""
import argparse
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
OPS = re.compile(r"ctx\.((?:execute_vfpu_(?:vmmul|vtfm|vscl|vdot|vmscl|vmmov|matrix_init|vminmax|lanes)|set_vfpu_unit)_ct<[^>\n]*>)\(\);")
QUADS = re.compile(r"ctx\.((?:load|store)_vfpu_quad_ct<\d+u>)\(")
TURNS = re.compile(r"ctx\.(execute_vfpu_vrot_ct<(\d+)u, (\d+)u, [^>]*>)\(vfpu_turn\);")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("dirs", nargs="+")
    p.add_argument("--trials", type=int, default=2000)
    p.add_argument("--work", default="/tmp/vfpu_quads_test")
    p.add_argument("--psp-maths", action="store_true", help="with the PSP's own maths on (psp_maths.hpp)")
    a = p.parse_args()
    ops = set()
    for d in a.dirs:
        for f in Path(d).glob("generated_unit_*.cpp"):
            text = f.read_text()
            ops |= {"ctx.%s();" % m for m in OPS.findall(text)}
            ops |= {"ctx.%s(memory, 64u, 32);" % m for m in QUADS.findall(text)}
            ops |= {"ctx.%s(ctx.vfpu_turn_ct<%su>());" % (m[0], m[2]) for m in TURNS.findall(text)}
    ops = sorted(ops)
    if not ops:
        sys.exit("vfpu_quads_test: no operations found (run tools/vfpu_quads.py on the code first)")
    work = Path(a.work)
    work.mkdir(parents=True, exist_ok=True)
    side = '#include "psprecomp/corpus_abi.hpp"\n#include <cstdio>\n'
    side += "struct Memory { std::uint8_t *p; std::uint8_t *ram_base() const { return p; }\n"
    side += "  std::uint32_t aot_load32(std::uint32_t a) const { std::uint32_t v; std::memcpy(&v, p + a, 4); return v; }\n"
    side += "  void aot_store32(std::uint32_t a, std::uint32_t v) const { std::memcpy(p + a, &v, 4); } };\n"
    side += "using C = psprecomp::AllegrexContext;\n"
    for i, op in enumerate(ops):
        side += "static void op%d(C &ctx, Memory &memory) { (void)memory; %s }\n" % (i, op)
    side += "static void (*const kOps[])(C &, Memory &) = {%s};\n" % ", ".join("op%d" % i for i in range(len(ops)))
    side += ("extern \"C\" void NAME(int op, float *file, std::uint32_t *control, std::uint8_t *ram) {\n"
             "    static C ctx; Memory memory{ram}; psprecomp::psp_maths::g_alone = PSP_MATHS;\n"
             "    std::memcpy(ctx.vfpu.data(), file, 512); std::memcpy(ctx.vfpu_ctrl.data(), control, 16);\n"
             "    kOps[op](ctx, memory);\n"
             "    std::memcpy(file, ctx.vfpu.data(), 512); std::memcpy(control, ctx.vfpu_ctrl.data(), 16);\n}\n")
    (work / "side.cpp").write_text(side)
    names = "static const char *const kNames[] = {%s};\n" % ", ".join('"%s"' % o.replace('"', '\\"') for o in ops)
    (work / "main.cpp").write_text(names + (HERE / "vfpu_quads_test.cpp").read_text())
    cxx = ["arm-linux-gnueabihf-g++", "-std=gnu++20", "-O3", "-marm", "-mcpu=cortex-a9", "-mfpu=neon", "-mfloat-abi=hard",
           "-fno-math-errno", "-ffp-contract=off", "-w", "-I", str(HERE.parent / "include"), "-DPSPRECOMP_AOT_RAM_MASK=0xFFFu",
           "-DPSP_MATHS=%s" % ("true" if a.psp_maths else "false")]
    for name, extra in (("with", ["-DNAME=with_neon", "-Dpsprecomp=ps_with"]),
                        ("without", ["-DNAME=without_neon", "-Dpsprecomp=ps_without", "-DPSPRECOMP_VFPU_NO_NEON", "-fno-tree-vectorize",
                                     "-fno-tree-slp-vectorize"])):
        subprocess.run(cxx + extra + ["-c", str(work / "side.cpp"), "-o", str(work / (name + ".o"))], check=True)
    subprocess.run(cxx + [str(work / "main.cpp"), str(work / "with.o"), str(work / "without.o"), "-static", "-o",
                          str(work / "test")], check=True)
    print("vfpu_quads_test: %d operations" % len(ops), flush=True)
    sys.exit(subprocess.run(["qemu-arm", "-cpu", "cortex-a9", str(work / "test"), str(a.trials)]).returncode)


main()
