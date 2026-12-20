#!/usr/bin/env python3
"""Puts the D012 hand-written code into the generated main corpus:

1. the calls of the hand-written functions (work/generated/d012_hot_natives.hpp)
   at the top of their generated units, and
2. the hooks of perf/hooks.txt, with PortableKit/tools/apply_hooks.py: the same
   text psp_recomp writes when gen_env.sh gives it the file, so this is needed
   only for a corpus generated before that (and is harmless after it).

Run after PortableKit/tools/inline_leaves.py on freshly generated sources; it
can be run again. Hooks inserted by hand by the test 66 version of this script
are taken out first: they called the natives without storing the register
locals, which loop locals (test 73) made unsafe.

Every file is changed in memory first and nothing is written unless all of it
works. --check changes nothing and fails unless the corpus already has all of
it (build.sh runs that).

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

# The guest function's address and the function that stands in for it.
NATIVES = {0x0889DC30: "d012::native_0889DC30", 0x08867FEC: "d012::native_08867FEC",
           # (counters only, test 191: they return false, the generated code runs)
           0x089B1994: "d012::native_089B1994", 0x089B2DE8: "d012::count_089B2DE8",
           0x0889BEB0: "d012::native_0889BEB0", 0x0889C708: "d012::native_0889C708",
           0x0889CF04: "d012::native_0889CF04",
           # (test 279: the model module, batch 1)
           0x089B263C: "d012::native_089B263C", 0x089B296C: "d012::native_089B296C",
           0x089BD534: "d012::native_089BD534", 0x089BD344: "d012::native_089BD344",
           0x089B9150: "d012::native_089B9150", 0x089B86C4: "d012::native_089B86C4",
           0x089B83AC: "d012::native_089B83AC", 0x089B81B4: "d012::native_089B81B4",
           0x089B2974: "d012::native_089B2974", 0x089B2CCC: "d012::native_089B2CCC",
           # (test 285: captured states for the harness; returns false)
           0x0880EA20: "d012::native_0880EA20",
           # (test 286: swing bones by hand, natives/d012_native_swing.hpp)
           0x0880CAB4: "d012::native_0880CAB4", 0x0880D370: "d012::native_0880D370",
           0x0880C838: "d012::native_0880C838"}
# Natives that call other game functions get the runtime first: name(rt, ctx,
# aot_mem_shared) (the reviewer's step 3: 0x089B1994 calls 0x089B9150).
NATIVES_WITH_RUNTIME = {"d012::native_089B1994", "d012::native_089B263C", "d012::native_089B296C",
                        "d012::native_089BD534", "d012::native_089BD344",
                        "d012::native_089B9150", "d012::native_089B86C4",
                        "d012::native_089B83AC", "d012::native_089B81B4",
                        "d012::native_089B2974", "d012::native_089B2CCC"}

UNIT = re.compile(
    # (test 285: also a body apply_pmu_bracket.py renamed recomp_unit_N_measured, behind the [pmu-fn] wrapper)
    r"((?:static )?void (\w+?)_(?:entry|measured)\(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
    r"AotFastView &aot_mem_shared\) \{\n)(.*?\n\}\n)", re.S)
BASE = re.compile(r"local_pc - 0x([0-9A-F]{8})u;")

# What the test 66 script inserted (anchor, insertion), to take out again.
TEST66 = [
    ("#include \"recomp_units.hpp\"\n", "#include \"d012_angle.hpp\"\n#include \"d012_path_profile.hpp\"\n"),
    ("#include \"recomp_units.hpp\"\n", "#include \"d012_path_profile.hpp\"\n#include \"d012_map_record.hpp\"\n"),
    ("L_08867FEC: PSPRECOMP_RELOAD_GPRS();\n", """    {
        if (portablekit::bench::angle().on()) {
            d012::angle_hit();
            if (!d012::angle_body<&recomp_unit_7957_leaf, &recomp_unit_7953_leaf, &recomp_unit_7975_leaf>(
                    rt, ctx, aot_mem_shared)) return;
            goto L_08868078;
        }
    }
"""),
    ("L_089B1994: PSPRECOMP_RELOAD_GPRS();\n", "    if (d012::path_profile()) d012::map_profile.enter(g6);\n"),
    ("    g3 = (aot_mem.aot_load8(g17 + static_cast<std::uint32_t>(-3)));\n", """    if (d012::path_profile()) {
        ++d012::map_profile.record_visits;
        ++d012::map_profile.types[g3];
    }
    {
        if (g3 < 76u && g3 != 72u && portablekit::bench::map_low().on()) {
            d012::map_low_hit();
            d012::map_low_record(ctx, aot_mem);
            goto L_089B1BA8;
        }
    }
"""),
    ("    g3 = (psprecomp::aot_at_load8(psprecomp::aot_host(aot_ram, g17), -3));\n", """    if (d012::path_profile()) {
        ++d012::map_profile.record_visits;
        ++d012::map_profile.types[g3];
    }
    {
        if (g3 < 76u && g3 != 72u && portablekit::bench::map_low().on()) {
            d012::map_low_hit();
            d012::map_low_record(ctx, aot_mem);
            goto L_089B1BA8;
        }
    }
"""),
]


def remove_test66(text):
    for anchor, insertion in TEST66:
        text = text.replace(anchor + insertion, anchor)
    return text


def add_natives(text, counter):
    """The calls of NATIVES at the top of their units (already there: unchanged)."""
    changed = False

    def hook(m):
        nonlocal changed
        if "_leaf" in m.group(2):
            return m.group(0)
        base = BASE.search(m.group(3))
        native = NATIVES.get(int(base.group(1), 16)) if base else None
        # Hooks no longer listed for this address go (test 207: 0x089B1994's counter, test 191, gave
        # way to its hand-written form, which counts itself; both would run, counting twice).
        body = m.group(3)
        stale = re.compile(r"    // Entered at its start \(a direct call, or the dispatcher at that address\): "
                           r"the hand-written form\.\n    if \(\(direct_entry_id == 1u \|\| \(direct_entry_id == 0u && "
                           r"ctx\.pc == 0x[0-9A-F]{8}u\)\) &&\n        (d012::\w+)\([^)]*\)\)\n        return;\n")
        kept = stale.sub(lambda h: h.group(0) if h.group(1) == native else "", body)
        if kept != body:
            changed = True
            body = kept
        # (already there, by its own name: test 191's counters are d012::count_...)
        if native is None or native + "(" in body[:400]:
            return m.group(1) + body if changed else m.group(0)
        changed = True
        counter[0] += 1
        pc = int(base.group(1), 16)
        return (m.group(1) +
                "    // Entered at its start (a direct call, or the dispatcher at that address): the hand-written form.\n"
                "    if ((direct_entry_id == 1u || (direct_entry_id == 0u && ctx.pc == 0x%08Xu)) &&\n"
                "        %s(%sctx, aot_mem_shared))\n        return;\n"
                % (pc, native, "rt, " if native in NATIVES_WITH_RUNTIME else "") + body)

    text = UNIT.sub(hook, text)
    if changed and '#include "d012_hot_natives.hpp"' not in text:
        text = text.replace('#include "recomp_units.hpp"\n', '#include "recomp_units.hpp"\n#include "d012_hot_natives.hpp"\n', 1)
    return text


# Bypass: model matrices (plan.md's main project, test 283; natives/d012_matrix_bypass.hpp says what it
# does). The generated 0x089B2DE8's two matrix blocks -- the bone loop's twelve BONE words (L_089B3E80) and
# the WORLDN word and twelve WORLD words (L_089B3D04) -- go inside a call that writes the floats themselves
# and returns true, or writes nothing and returns false (the switch off, an address not aligned), when the
# generated statements run as before. A hand-written function can take over only at a function's start, and
# these blocks are deep inside a 1,312-instruction function: so the splice, on the generated text, which must
# be exactly what the generator writes for these instructions (the build stops otherwise).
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
    # (label, the generated statements, the condition the call goes in)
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
            # (spliced before: the call brought up to date, should it have changed)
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


# The reviewer's step 3 (test 204): these functions run, when entered at their
# start with "Hand-written functions" on, as a second copy of their generated
# code working on a LOCAL COPY of the context. The generated code works on the
# context through a reference, and guest memory is written through byte
# pointers, so after every guest store the compiler must reload the VFPU
# registers, the FPU condition and the rest from the context; a local copy that
# no guest store can reach lets it keep them in registers. Same guest semantics,
# so the same results: the copy is written back before every call that takes
# the context (and read back after) and before every return.
# (Test 205 measured them: no gain, the map 39.7 ms on against 39.4 off, Replay
# 17 36.5 against 36.4; reverted by the reviewer's rule. The mechanism stays.)
LOCAL_CONTEXT = []
ENTRY = re.compile(r"(void (recomp_unit_\d+)_entry\(CorpusRuntime &rt, AllegrexContext &ctx, std::uint16_t direct_entry_id, "
                   r"AotFastView &aot_mem_shared\) \{\n)(.*?\n\}\n)", re.S)


def local_copy(name, body):
    """The entry function's body, as name_local working on a copy of ctx."""
    # (the hooks at the top -- the counter, this one -- stay in the entry only)
    body = re.sub(r"    // Entered at its start \(a direct call, or the dispatcher at that address\): "
                  r"the hand-written form\.\n    if \(.*?\n        return;\n", "", body, flags=re.S)
    body = re.sub(r"    // A local copy of the context .*?\n    }\n", "", body, flags=re.S)
    # every runtime call that takes the context: write the copy back, call, read it back
    def call(m):
        # (the guard disarmed while the call works on the real context: if the
        # call throws, the real context keeps the callee's state)
        if "unlabelled_entry" in m.group(1):  # (returns nothing)
            return ("[&] { write_back.armed = false; ctx_real = ctx; %s(ctx_real%s); ctx = ctx_real; "
                    "write_back.armed = true; }()" % (m.group(1), m.group(2) or ""))
        return ("[&] { write_back.armed = false; ctx_real = ctx; const auto d012_r = %s(ctx_real%s); ctx = ctx_real; "
                "write_back.armed = true; return d012_r; }()" % (m.group(1), m.group(2) or ""))
    body = re.sub(r"(rt\.(?:invoke_function_direct<[^>]*>|invoke_chained_call|unlabelled_entry))\(ctx(, [^)]*)?\)",
                  call, body)
    # The reviewer's check (test 205): the copy may pass the context to nothing
    # but the wrapped calls above and known pure code (an inlined leaf function:
    # generated code, no system call). Anything else -- an import, an extra
    # instruction, a native, a new kind of runtime call -- would get the local
    # copy while something might reach the thread's real context another way:
    # the build stops here rather than run it.
    allowed = re.compile(r"rt\.invoke_leaf_inline<[^>]*>\(ctx\b")
    for use in re.finditer(r"\bctx\b\s*[,)]|&ctx\b", body):
        line = body[body.rfind("\n", 0, use.start()) + 1:body.find("\n", use.end())]
        start = body.rfind("rt.", 0, use.start())
        if start >= 0 and allowed.match(body, start) and body.find("\n", start) >= use.end():
            continue
        raise SystemExit("apply_hot_natives: %s_local passes the context to something not wrapped "
                         "(test 205's check):\n    %s" % (name, line.strip()[:200]))
    return ("[[gnu::noinline]] static void %s_local(CorpusRuntime &rt, AllegrexContext &ctx_real, std::uint16_t direct_entry_id,\n"
            "                                      AotFastView &aot_mem_shared) {\n"
            "    AllegrexContext ctx = ctx_real;  // the local copy (test 204)\n"
            "    // Written back to the real context when the function is left by any route\n"
            "    // (a return, an exception); disarmed while a call works on the real one.\n"
            "    struct WriteBack {\n"
            "        AllegrexContext &to;\n"
            "        const AllegrexContext &from;\n"
            "        bool armed = true;\n"
            "        ~WriteBack() {\n"
            "            if (armed) to = from;\n"
            "        }\n"
            "    } write_back{ctx_real, ctx};\n" % name) + body


def add_local_context(text):
    changed = False
    for address in LOCAL_CONTEXT:
        if ("register_function(0x%08Xu," % address) not in text:
            continue
        for m in ENTRY.finditer(text):
            base = BASE.search(m.group(3))
            if not base or int(base.group(1), 16) != address or (m.group(2) + "_local(") in text:
                continue
            name = m.group(2)
            hook = ("    // A local copy of the context (test 204): entered at its start, with the hand-written\n"
                    "    // functions on, the copy runs (%s_local); otherwise the generated code below.\n"
                    "    if ((direct_entry_id == 1u || (direct_entry_id == 0u && ctx.pc == 0x%08Xu)) &&\n"
                    "        d012::g_natives_on.load(std::memory_order_relaxed)) {\n"
                    "        %s_local(rt, ctx, direct_entry_id, aot_mem_shared);\n"
                    "        return;\n"
                    "    }\n" % (name, address, name))
            body = m.group(3)
            # after the counter's hook, if there is one
            counter = re.match(r"(    // Entered at its start .*?\n        return;\n)", body, re.S)
            entry = m.group(1) + (counter.group(1) + hook + body[counter.end():] if counter else hook + body)
            text = text[:m.start()] + local_copy(name, body) + "\n" + entry + text[m.end():]
            changed = True
            break
    return text, changed


def plan(directory):
    hooks = apply_hooks.for_corpus(apply_hooks.load(HOOKS), directory)
    changes, placed, counter = {}, set(), [0]
    for path in sorted(Path(directory).glob("generated_unit_*.cpp")):
        text = path.read_text()
        new = add_natives(remove_test66(text), counter)
        new, _ = add_local_context(new)
        new = add_matrix_bypass(new)
        new, used = apply_hooks.apply(new, hooks, path.name)
        placed.update(used)
        if new != text:
            changes[path] = new
    missing = [apply_hooks.hex32(hooks[i]["address"]) for i in range(len(hooks)) if i not in placed]
    if missing:
        raise apply_hooks.HookError("no generated code has the label of hook(s) " + ", ".join(missing))
    texts = [changes.get(p) or p.read_text() for p in Path(directory).glob("generated_unit_*.cpp")]
    # (each entry by its own name: the counters of test 191 are d012::count_...)
    present = sum(1 for name in NATIVES.values() if any(name + "(" in t for t in texts))
    if present < len(NATIVES):
        raise apply_hooks.HookError("a hand-written function's unit was not found")
    if sum(t.count(BYPASS_NOTE) for t in texts) != len(BYPASS_BLOCKS):
        raise apply_hooks.HookError("the bypass's blocks are not each in place once (0x089B2DE8)")
    return hooks, changes, counter[0]


EVALUATE = "d012_native_089B1994_evaluate.inc"


def make_evaluate(directory, natives_dir, check):
    """Writes directory/EVALUATE from 0x089B1994's generated function (the first
    one with its channel block, L_089B1BD0), unless it is there and current."""
    import subprocess, tempfile
    for path in sorted(directory.glob("generated_unit_*.cpp")):
        text = path.read_text()
        at = text.find("L_089B1BD0:")
        if at < 0:
            continue
        starts = [m.start() for m in re.finditer(r"^(static )?void \w+\(", text, re.M)]
        begin = max(x for x in starts if x < at)
        end = min([x for x in starts if x > at] + [len(text)])
        function = text[begin:end]
        function = function[:function.rindex("}") + 1] + "\n"   # (no attribute of the next function)
        with tempfile.NamedTemporaryFile("w", suffix=".cpp", delete=False) as handle:
            handle.write(function)
            temporary = handle.name
        try:
            made = subprocess.run([sys.executable, str(natives_dir / "make_evaluate.py"), temporary],
                                  capture_output=True, text=True)
        finally:
            os.unlink(temporary)
        if made.returncode != 0:
            print("apply_hot_natives: make_evaluate.py failed: " + made.stderr.strip(), file=sys.stderr)
            return 1
        target = directory / EVALUATE
        if target.is_file() and target.read_text() == made.stdout:
            return 0
        if check:
            print("apply_hot_natives: %s is missing or out of date: run\n"
                  "  python3 vita/apply_hot_natives.py %s" % (target, directory), file=sys.stderr)
            return 1
        target.write_text(made.stdout)
        print("apply_hot_natives: %s made from %s" % (EVALUATE, path.name))
        return 0
    print("apply_hot_natives: no generated code has 0x089B1994's channel block (L_089B1BD0)", file=sys.stderr)
    return 1


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 1:
        sys.exit(__doc__)
    # The hand-written functions' header lives in vita/natives (the generated
    # folder is made from the game and is not part of the source tree): put it
    # beside the generated code when it is missing or out of date.
    # (every file of the natives: the header, and the rewrites it includes -- test 207)
    natives_dir = Path(__file__).resolve().parent / "natives"
    # (public tree) 0x089B1994's statements are made from the game's code, so
    # they are not in the source tree: extracted here from the corpus by
    # make_evaluate.py, beside the generated code.
    status = make_evaluate(Path(args[0]), natives_dir, "--check" in sys.argv)
    if status:
        return status
    for source in sorted(natives_dir.glob("d012_*.hpp")) + sorted(natives_dir.glob("d012_*.inc")):
        if source.name == EVALUATE:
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
