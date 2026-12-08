#!/usr/bin/env python3
"""Writes the generated bodies native_tests.cpp compares against, from the game
code generated from your own EBOOT.ELF (vita/work/generated): they are made
from the game, so they are not part of the source tree.

usage: python3 vita/natives/tests/extract_references.py [vita/work/generated]
"""
import pathlib, re, sys

here = pathlib.Path(__file__).resolve().parent
generated = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else here.parent.parent / "work" / "generated")
# 0x08867FEC: from its start to its return
for text_path in sorted(generated.glob("generated_unit_*.cpp")):
    text = text_path.read_text()
    m = re.search(r"register_function\(0x08867FECu, &recomp_unit_(\d+),", text)
    if not m:
        continue
    start = text.index("void recomp_unit_%s_entry(" % m.group(1))
    body = text[start:text.index("\n}\n", start)]
    a = body.index("L_08867FEC:")
    b = body.index("    jump_target = g31;", body.index("L_08868078:"))
    raw = body[a:b]
    (here / "raw_08867FEC.inc").write_text(raw)
    # the reference: the guest semantics, without the block stores and reloads
    ref = raw.replace("PSPRECOMP_RELOAD_GPRS();", "")
    ref = re.sub(r"\{ (?:ctx\.(?:gpr|fpr)\[\d+\] = (?:g|fr)\d+; )+goto (L_[0-9A-F]{8}); \}", r"goto \1;", ref)
    ref = re.sub(r"(?:ctx\.(?:gpr|fpr)\[\d+\] = (?:g|fr)\d+; )+", "", ref)
    (here / "reference_08867FEC.inc").write_text(ref)
    print("0x08867FEC: from %s" % text_path.name)
    break
else:
    sys.exit("0x08867FEC not found in %s" % generated)
