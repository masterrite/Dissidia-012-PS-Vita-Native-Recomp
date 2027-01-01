#!/usr/bin/env python3
"""Adds D012's hand-written code to the generated main program:

1. a call to each hand-written function (vita/natives) at the top of its
   generated function,
2. the matrix bypass spliced into 0x089B2DE8,
3. the port's own maths kept in OWN_MATHS,
4. the hooks in perf/hooks.txt, via PortableKit/tools/apply_hooks.py. psp_recomp
   already writes these when gen_env.sh passes it the file, so this step only
   matters for code generated without it.

It also copies vita/natives next to the generated code and extracts the game's
statements some of them use (make_evaluate.py, make_sprite_quads.py).

Run it after PortableKit/tools/inline_leaves.py; running it twice is fine. All
changes are made in memory first, and nothing is written unless everything
works. --check changes nothing and fails unless everything is already in place
(build.sh runs that).

usage: apply_hot_natives.py <main generated dir> [--check]
"""
import os
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "PortableKit" / "tools"))
import apply_hooks  # noqa: E402

HOOKS = HERE / "perf" / "hooks.txt"

# Guest function address -> the hand-written function that replaces it. Collision and the animation
# evaluator first, then the model module, swing bones, the ground queries, the graphics state setter, the
# key lookup, object points, the wall-contact callback's triangle test and nearest point, the battle's
# sprite lists.
NATIVES = {0x0889DC30: "d012::native_0889DC30", 0x08867FEC: "d012::native_08867FEC",
           0x089B1994: "d012::native_089B1994",
           0x0889BEB0: "d012::native_0889BEB0", 0x0889C708: "d012::native_0889C708",
           0x0889CF04: "d012::native_0889CF04",
           0x089B263C: "d012::native_089B263C", 0x089B296C: "d012::native_089B296C",
           0x089BD534: "d012::native_089BD534", 0x089BD344: "d012::native_089BD344",
           0x089B9150: "d012::native_089B9150", 0x089B86C4: "d012::native_089B86C4",
           0x089B83AC: "d012::native_089B83AC", 0x089B81B4: "d012::native_089B81B4",
           0x0880EA20: "d012::native_0880EA20",
           0x0880CAB4: "d012::native_0880CAB4", 0x0880D370: "d012::native_0880D370",
           0x0880C838: "d012::native_0880C838",
           0x08896CBC: "d012::native_08896CBC", 0x088976E4: "d012::native_088976E4",
           0x089A12FC: "d012::native_089A12FC",
           0x088BF4CC: "d012::native_088BF4CC",
           0x08831994: "d012::native_08831994",
           0x08860230: "d012::native_08860230", 0x0886871C: "d012::native_0886871C",
           0x088D16F4: "d012::native_088D16F4", 0x088DBE64: "d012::native_088DBE64",
           0x089B46F8: "d012::native_089B46F8", 0x088CBDFC: "d012::native_088CBDFC"}
# Hand-written functions that call other game functions also take the runtime: name(rt, ctx, aot_mem_shared).
NATIVES_WITH_RUNTIME = {"d012::native_089B1994", "d012::native_089B263C", "d012::native_089B296C",
                        "d012::native_089BD534", "d012::native_089BD344",
                        "d012::native_089B9150", "d012::native_089B86C4",
                        "d012::native_089B83AC", "d012::native_089B81B4", "d012::native_088D16F4",
                        "d012::native_089B46F8", "d012::native_088CBDFC"}

UNIT = re.compile(
    r"((?:static )?void (\w+?)_entry\(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
    r"AotFastView &aot_mem_shared\) \{\n)(.*?\n\}\n)", re.S)
BASE = re.compile(r"local_pc - 0x([0-9A-F]{8})u;")

def add_natives(text, counter):
    """Puts the NATIVES calls at the top of their units (leaving ones already there alone)."""
    changed = False

    def hook(m):
        nonlocal changed
        if "_leaf" in m.group(2):
            return m.group(0)
        body = m.group(3)
        # The natives this unit holds: the one at its start (entry 1), and any at another of its entries (a
        # function the generator put in one unit with the code before it, like 0x089B46F8 after 0x089B46E8).
        wanted = {}   # native -> (address, entry id)
        base = BASE.search(body)
        if base and int(base.group(1), 16) in NATIVES:
            wanted[NATIVES[int(base.group(1), 16)]] = (int(base.group(1), 16), 1)
        for address, native in NATIVES.items():
            entry = re.search(r"    case (\d+)u: goto L_%08X;\n" % address, body[:20000])
            if entry and native not in wanted:
                wanted[native] = (address, int(entry.group(1)))
        def arguments(native):   # the runtime for NATIVES_WITH_RUNTIME
            return ("rt, " if native in NATIVES_WITH_RUNTIME else "") + "ctx, aot_mem_shared"
        # Drop hooks for natives no longer listed here (kept only as written now).
        stale = re.compile(r"    // Entered at its start \(a direct call, or the dispatcher at that address\): "
                           r"the hand-written form\.\n    if \(\(direct_entry_id == (\d+)u \|\| \(direct_entry_id == 0u && "
                           r"ctx\.pc == 0x([0-9A-F]{8})u\)\) &&\n        (d012::\w+)\(([^)]*)\)\)\n        return;\n")
        def keep(h):
            w = wanted.get(h.group(3))
            ok = (w is not None and int(h.group(1)) == w[1] and int(h.group(2), 16) == w[0] and
                  h.group(4) == arguments(h.group(3)))
            return h.group(0) if ok else ""
        kept = stale.sub(keep, body)
        if kept != body:
            changed = True
            body = kept
        added = ""
        for native, (pc, entry) in sorted(wanted.items(), key=lambda x: x[1][1]):
            if native + "(" in body[:400 * (len(wanted) + 1)]:
                continue   # already hooked
            counter[0] += 1
            added += ("    // Entered at its start (a direct call, or the dispatcher at that address): the hand-written form.\n"
                      "    if ((direct_entry_id == %du || (direct_entry_id == 0u && ctx.pc == 0x%08Xu)) &&\n"
                      "        %s(%s))\n        return;\n" % (entry, pc, native, arguments(native)))
        if added:
            changed = True
        if not added and kept == m.group(3):
            return m.group(0)
        return m.group(1) + added + body

    text = UNIT.sub(hook, text)
    if changed and '#include "d012_hot_natives.hpp"' not in text:
        text = text.replace('#include "recomp_units.hpp"\n', '#include "recomp_units.hpp"\n#include "d012_hot_natives.hpp"\n', 1)
    return text


# Functions left on the port's own maths in a PSP's replay too: their last bits decide nothing in a fight.
# 0x08894B64 says whether the camera sees a piece of the stage, about 5,000 dot products a frame.
OWN_MATHS = (0x08894B64,)


def keep_own_maths(text):
    for address in OWN_MATHS:
        label = "\nL_%08X:" % address
        at = text.find(label)
        if at < 0:
            continue
        end = text.find("\n}\n", at)
        text = text[:at] + text[at:end].replace("execute_vfpu_vdot_ct<", "execute_vfpu_vdot_own_ct<") + text[end:]
    return text


# The matrix bypass (natives/d012_matrix_bypass.hpp). In the generated 0x089B2DE8, the two matrix blocks (the
# bone loop's twelve BONE words at L_089B3E80, and the WORLDN word plus twelve WORLD words at L_089B3D04) are
# wrapped in a call that either writes the floats directly and returns true, or writes nothing and returns
# false so the generated statements run as before. Hand-written functions can only take over at a function's
# start and these blocks are deep inside a 1,312-instruction function, so this splices the generated text.
# The text has to match what the generator writes exactly, or the build stops.
BYPASS_NOTE = "    // Bypass: model matrices (d012_matrix_bypass.hpp): the floats themselves, or the commands below.\n"


def lwr_block(source, target, first):
    """The generator's text for twelve lwr-made data words from `source`'s 4x4 to `target` + first."""
    lines = ["    g1%d = (g2 + 0u);\n" % j for j in range(3)]
    for row in range(4):
        lines += ["    g1%d = (aot_mem.aot_load_word_right(%s + static_cast<std::uint32_t>(%d), g1%d));\n"
                  % (j, source, 16 * row + 4 * j + 1, j) for j in range(3)]
        lines += ["    psprecomp::aot_at_store32(psprecomp::aot_host(aot_ram, %s), %d, g1%d);\n"
                  % (target, first + 12 * row + 4 * j, j) for j in range(3)]
    return "".join(lines)


BYPASS_BLOCKS = [
    # (label, the generated statements, the call that wraps them)
    ("L_089B3E80:\n", lwr_block("g4", "g3", 0),
     "d012::bypass::bones(aot_mem, g18, g3, g4, g19, g10, g11, g12)"),
    ("L_089B3D04:\n", "    psprecomp::aot_at_store32(psprecomp::aot_host(aot_ram, g4), 0, g3);\n" + lwr_block("g5", "g4", 4),
     "d012::bypass::world(aot_mem, g4, g5, g3, g10, g11, g12)"),
]


def add_matrix_bypass(text):
    if "register_function(0x089B2DE8u," not in text:
        return text
    for label, statements, condition in BYPASS_BLOCKS:
        at = text.find(label)
        end_of_block = text.find("\nL_", at + len(label)) if at >= 0 else -1
        if at < 0 or end_of_block < 0:
            raise apply_hooks.HookError("0x089B2DE8's unit has no %s (the bypass)" % label.strip())
        block = text[at:end_of_block]
        if BYPASS_NOTE in block:
            # Already spliced: just update the call if it changed.
            line_at = block.index(BYPASS_NOTE) + len(BYPASS_NOTE)
            line_end = block.index("\n", line_at) + 1
            wanted = "    if (!(%s)) {\n" % condition
            if block[line_at:line_end] != wanted:
                if not block[line_at:line_end].startswith("    if (!("):
                    raise apply_hooks.HookError("0x089B2DE8's spliced block %s is not as written" % label.strip())
                text = text[:at] + block[:line_at] + wanted + block[line_end:] + text[end_of_block:]
            continue
        where = block.find(statements)
        if where < 0:
            raise apply_hooks.HookError("0x089B2DE8's block %s is not what the bypass expects (the generator's "
                                        "text changed?): see natives/d012_matrix_bypass.hpp" % label.strip())
        spliced = (block[:where] + BYPASS_NOTE + "    if (!(%s)) {\n" % condition + statements + "    }\n" +
                   block[where + len(statements):])
        text = text[:at] + spliced + text[end_of_block:]
    return text


def plan(directory):
    hooks = apply_hooks.for_corpus(apply_hooks.load(HOOKS), directory)
    changes, placed, counter = {}, set(), [0]
    for path in sorted(Path(directory).glob("generated_unit_*.cpp")):
        text = path.read_text()
        new = add_natives(text, counter)
        new = add_matrix_bypass(new)
        new = keep_own_maths(new)
        new, used = apply_hooks.apply(new, hooks, path.name)
        placed.update(used)
        if new != text:
            changes[path] = new
    missing = [apply_hooks.hex32(hooks[i]["address"]) for i in range(len(hooks)) if i not in placed]
    if missing:
        raise apply_hooks.HookError("no generated code has the label of hook(s) " + ", ".join(missing))
    texts = [changes.get(p) or p.read_text() for p in Path(directory).glob("generated_unit_*.cpp")]
    present = sum(1 for name in NATIVES.values() if any(name + "(" in t for t in texts))
    if not all(any("\nL_%08X:" % a in t and "execute_vfpu_vdot_own_ct<" in t for t in texts) for a in OWN_MATHS):
        raise apply_hooks.HookError("a function that keeps the port's maths was not found")
    if present < len(NATIVES):
        raise apply_hooks.HookError("a hand-written function's unit was not found")
    if sum(t.count(BYPASS_NOTE) for t in texts) != len(BYPASS_BLOCKS):
        raise apply_hooks.HookError("the bypass's blocks are not each in place once (0x089B2DE8)")
    return hooks, changes, counter[0]


# Game statements the natives run in rare cases (or to check themselves against), extracted from the generated
# code at build time: (file, script, a label in the function, the function's address).
EXTRACTS = [("d012_native_089B1994_evaluate.inc", "make_evaluate.py", "L_089B1BD0:", "0x089B1994"),
            ("d012_native_088D16F4_quads.inc", "make_sprite_quads.py", "L_088D1F20:", "0x088D16F4")]


def make_extract(directory, natives_dir, check, name, script, label, address):
    """Writes directory/name from the generated function containing `label`, unless it's already current."""
    import subprocess, tempfile
    for path in sorted(directory.glob("generated_unit_*.cpp")):
        text = path.read_text()
        at = text.find(label)
        if at < 0:
            continue
        starts = [m.start() for m in re.finditer(r"^(static )?void \w+\(", text, re.M)]
        begin = max(x for x in starts if x < at)
        end = min([x for x in starts if x > at] + [len(text)])
        function = text[begin:end]
        function = function[:function.rindex("}") + 1] + "\n"   # drop the next function's attributes
        with tempfile.NamedTemporaryFile("w", suffix=".cpp", delete=False) as handle:
            handle.write(function)
            temporary = handle.name
        try:
            made = subprocess.run([sys.executable, str(natives_dir / script), temporary],
                                  capture_output=True, text=True)
        finally:
            os.unlink(temporary)
        if made.returncode != 0:
            print("apply_hot_natives: %s failed: %s" % (script, made.stderr.strip()), file=sys.stderr)
            return 1
        target = directory / name
        if target.is_file() and target.read_text() == made.stdout:
            return 0
        if check:
            print("apply_hot_natives: %s is missing or out of date: run\n"
                  "  python3 vita/apply_hot_natives.py %s" % (target, directory), file=sys.stderr)
            return 1
        target.write_text(made.stdout)
        print("apply_hot_natives: %s made from %s" % (name, path.name))
        return 0
    print("apply_hot_natives: no generated code has %s's block %s" % (address, label[:-1]), file=sys.stderr)
    return 1


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 1:
        sys.exit(__doc__)
    # The hand-written functions live in vita/natives; the generated folder comes from the game and isn't
    # part of the source tree. Copy them next to the generated code when missing or out of date.
    natives_dir = Path(__file__).resolve().parent / "natives"
    # The extracted statements come from the game's code, so they can't ship in the source tree.
    for name, script, label, address in EXTRACTS:
        status = make_extract(Path(args[0]), natives_dir, "--check" in sys.argv, name, script, label, address)
        if status:
            return status
    for source in sorted(natives_dir.glob("d012_*.hpp")) + sorted(natives_dir.glob("d012_*.inc")):
        if source.name in [e[0] for e in EXTRACTS]:
            continue
        target = Path(args[0]) / source.name
        if source.is_file() and (not target.is_file() or target.read_bytes() != source.read_bytes()):
            if "--check" in sys.argv:
                print("apply_hot_natives: %s is missing or out of date: run\n"
                      "  python3 vita/apply_hot_natives.py %s" % (target, args[0]), file=sys.stderr)
                return 1
            target.write_bytes(source.read_bytes())
            print("apply_hot_natives: %s copied from vita/natives" % target.name)
    try:
        hooks, changes, natives = plan(args[0])
    except (apply_hooks.HookError, OSError) as error:
        print("apply_hot_natives: " + str(error), file=sys.stderr)
        return 1
    if "--check" in sys.argv:
        if changes:
            print("apply_hot_natives: the corpus lacks D012 hand-written code (%s): run\n"
                  "  python3 vita/apply_hot_natives.py %s" % (", ".join(p.name for p in changes), args[0]),
                  file=sys.stderr)
            return 1
        print("apply_hot_natives: %d hand-written function(s) and %d hook(s) in place" % (len(NATIVES), len(hooks)))
        return 0
    apply_hooks.write_all(changes)
    print("apply_hot_natives: %d function(s) newly hooked, %d hook(s), %d file(s) changed"
          % (natives, len(hooks), len(changes)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
