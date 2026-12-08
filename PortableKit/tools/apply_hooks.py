#!/usr/bin/env python3
"""Applies a hooks file (the PSPRECOMP_HOOKS_FILE format, docs/generator-hooks.md)
to a corpus psp_recomp has already generated, writing exactly what psp_recomp
writes when it is given the file itself. For corpora generated before the
generator knew hooks, or to change hooks without regenerating.

usage: apply_hooks.py <hooks file> <generated dir> [--check] [--dry-run]

Any hooks already in the corpus are taken out first, so running it again, or
with a changed file, leaves exactly the file's hooks. Every file is changed in
memory first: if any hook cannot be placed, nothing is written.
--check writes nothing and fails unless every hook of the file is in place.

Change this together with hook_statement() and insert_hooks() in
codegen_main.cpp: tests/loop_locals/run.py compares the two byte for byte.
"""
import os
from pathlib import Path
import re
import sys

HEADER_BLOCK = re.compile(r"// hooks \(PSPRECOMP_HOOKS_FILE\)\n.*?// end of hooks\n", re.S)
INSTALLED_BLOCK = re.compile(r"namespace psprecomp \{  // hooks: start-up statements\n.*?\}  // end of hooks\n", re.S)
HOOK_LINE = re.compile(r"^    /\* hook 0x[0-9A-F]{8} (?:replace|observe) \*/ .*\n", re.M)
RELOAD = re.compile(r"#define PSPRECOMP_RELOAD_GPRS\(\) do \{([^\n]*)\} while \(0\)")


class HookError(Exception):
    pass


def hex32(value):
    return "0x%08X" % value


def load(path):
    """The hooks of a file, as dicts, in file order."""
    hooks = []
    keys = set()
    for number, raw in enumerate(Path(path).read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line[0] in "#;":
            continue
        where = "%s:%d: " % (path, number)
        if line.startswith("["):
            if not line.startswith("[hook ") or not line.endswith("]"):
                raise HookError(where + "expected [hook 0xADDRESS]")
            hooks.append({"address": int(line[6:-1].strip(), 16), "replace": False, "resume": None,
                          "includes": [], "guard": "", "call": "", "installed": "", "corpus": "recomp"})
            keys = set()
            continue
        if not hooks:
            raise HookError(where + "a setting before the first [hook] section")
        if "=" not in line:
            raise HookError(where + "expected key = value")
        key, value = (part.strip() for part in line.split("=", 1))
        if key != "include":
            if key in keys:
                raise HookError(where + "'%s' given twice" % key)
            keys.add(key)
        hook = hooks[-1]
        if key == "kind":
            if value not in ("replace", "observe"):
                raise HookError(where + "kind is replace or observe")
            hook["replace"] = value == "replace"
        elif key == "resume":
            hook["resume"] = int(value, 16)
        elif key == "include":
            hook["includes"].append(value)
        elif key in ("guard", "call", "installed", "corpus"):
            hook[key] = value
        else:
            raise HookError(where + "unknown key '%s'" % key)
    for hook in hooks:
        where = "hook %s: " % hex32(hook["address"])
        if not hook["call"]:
            raise HookError(where + "no call")
        if not hook["guard"]:
            raise HookError(where + "no guard (write guard = true for always)")
        if hook["resume"] is not None and not hook["replace"]:
            raise HookError(where + "resume is for replace hooks")
    return hooks


def label(address):
    return "L_%08X" % address


def locals_of(text):
    """(GPRs in locals, FPRs in locals), from the file's reload macro."""
    match = RELOAD.search(text)
    if not match:
        return False, False
    return "g1 = ctx.gpr[1];" in match.group(1), "fr0 = ctx.fpr[0];" in match.group(1)


def statement(hook, gprs, fprs):
    head = "    /* hook %s %s */ if (%s) { " % (hex32(hook["address"]), "replace" if hook["replace"] else "observe",
                                              hook["guard"])
    store = "".join("ctx.gpr[%d] = g%d; " % (i, i) for i in range(1, 32)) if gprs else ""
    if gprs and fprs:
        store += "".join("ctx.fpr[%d] = fr%d; " % (i, i) for i in range(32))
    # (As psp_recomp: an observing hook stores the locals first, and a
    # replacing one reloads before it resumes at a label.)
    if not hook["replace"]:
        return head + store + hook["call"] + "; }\n"
    text = head + store + "const int hook_result = " + hook["call"] + "; "
    if hook["resume"] is not None:
        text += "if (hook_result == 1) {%s goto %s; } " % (" PSPRECOMP_RELOAD_GPRS();" if gprs else "", label(hook["resume"]))
    return text + "if (hook_result == 2) return;" + (" PSPRECOMP_RELOAD_GPRS();" if gprs else "") + " }\n"


def strip(text):
    """The file without any hooks a generator or an earlier run put in."""
    return INSTALLED_BLOCK.sub("", HOOK_LINE.sub("", HEADER_BLOCK.sub("", text)))


def apply(text, hooks, name="?"):
    """(new text, indices of the hooks placed) for one generated file."""
    text = strip(text)
    gprs, fprs = locals_of(text)
    if gprs and "fr0 = ctx.fpr[0]" not in text and "vf0" in text:
        raise HookError(name + ": hooks do not support VFPU locals")
    by_label = {}
    for index, hook in enumerate(hooks):
        by_label.setdefault(label(hook["address"]), []).append(index)
    lines = text.split("\n")
    out = []
    used = []
    for n, line in enumerate(lines):
        out.append(line)
        if not (line.startswith("L_") and len(line) >= 11 and line[10] == ":"):
            continue
        indices = by_label.get(line[:10])
        if not indices:
            continue
        begin, end = n, n
        while begin > 0 and not (lines[begin].startswith("void ") or lines[begin].startswith("static ")):
            begin -= 1
        while end < len(lines) and lines[end] != "}":
            end += 1
        for index in indices:
            hook = hooks[index]
            if hook["resume"] is not None:
                resume = label(hook["resume"]) + ":"
                if not any(lines[k].startswith(resume) for k in range(begin, end)):
                    raise HookError("%s: hook %s: its resume label %s is not in the same function"
                                    % (name, hex32(hook["address"]), hex32(hook["resume"])))
            out.append(statement(hook, gprs, fprs).rstrip("\n"))
            if index not in used:
                used.append(index)
    text = "\n".join(out)
    if not used:
        return text, used
    includes = sorted({include for index in used for include in hooks[index]["includes"]})
    head = "// hooks (PSPRECOMP_HOOKS_FILE)\n#undef PSPRECOMP_HOOK_GPR\n#define PSPRECOMP_HOOK_GPR(n) "
    head += "g##n\n" if gprs else "ctx.gpr[n]\n"
    head += "".join('#include "%s"\n' % include for include in includes) + "// end of hooks\n"
    anchor = re.search(r'#include "\w+_units\.hpp"\n', text)
    if not anchor:
        raise HookError(name + ": no include block")
    text = text[:anchor.end()] + head + text[anchor.end():]
    installed = "".join("static const bool hook_installed_%08X_%d = (%s, true);\n"
                        % (hooks[i]["address"], i, hooks[i]["installed"])
                        for i in sorted(used) if hooks[i]["installed"])
    if installed:
        text += "namespace psprecomp {  // hooks: start-up statements\n" + installed + "}  // end of hooks\n"
    return text, used


def corpus_of(directory):
    """The corpus prefix of a generated directory, from its declaration header."""
    headers = sorted(Path(directory).glob("*_units.hpp"))
    return headers[0].name[:-len("_units.hpp")] if headers else "recomp"


def for_corpus(hooks, directory):
    """The hooks for this directory's corpus (an overlay's leaves the main's alone)."""
    prefix = corpus_of(directory)
    return [hook for hook in hooks if hook["corpus"] == prefix]


def plan(hooks_path, directory):
    """{path: new text} for the files the hooks change, and the hooks placed."""
    hooks = for_corpus(load(hooks_path), directory)
    changes = {}
    placed = set()
    for path in sorted(Path(directory).glob("generated_*.cpp")):
        text = path.read_text()
        new, used = apply(text, hooks, path.name)
        placed.update(used)
        if new != text:
            changes[path] = new
    missing = [hex32(hooks[i]["address"]) for i in range(len(hooks)) if i not in placed]
    if missing:
        raise HookError("no generated code has the label of hook(s) " + ", ".join(missing))
    return hooks, changes


def write_all(changes):
    """Each file through a temporary beside it, replaced only after all are written."""
    temporary = {}
    try:
        for path, text in changes.items():
            temporary[path] = path.with_suffix(path.suffix + ".hooks-tmp")
            temporary[path].write_text(text)
        for path, tmp in temporary.items():
            os.replace(tmp, path)
    finally:
        for tmp in temporary.values():
            if tmp.exists():
                tmp.unlink()


def main(argv):
    args = [a for a in argv[1:] if not a.startswith("--")]
    if len(args) != 2:
        sys.exit(__doc__)
    try:
        hooks, changes = plan(args[0], args[1])
    except HookError as error:
        print("apply_hooks: " + str(error), file=sys.stderr)
        return 1
    if "--check" in argv:
        if changes:
            print("apply_hooks: %d file(s) lack the hooks of %s or have others: run tools/apply_hooks.py"
                  % (len(changes), args[0]), file=sys.stderr)
            for path in changes:
                print("  " + path.name, file=sys.stderr)
            return 1
        print("apply_hooks: all %d hook(s) in place" % len(hooks))
        return 0
    if "--dry-run" not in argv:
        write_all(changes)
    print("apply_hooks: %d hook(s), %d file(s) %s" % (len(hooks), len(changes),
                                                      "would change" if "--dry-run" in argv else "changed"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
