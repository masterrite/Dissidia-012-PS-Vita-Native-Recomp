#!/usr/bin/env python3
"""Graphics test 158: the Vita's C library (newlib in VitaSDK) does not take
the C99 length modifiers z, j and t in printf formats (%zu, %zd, %ju, %td...):
each argument after one is read a place off, and a later %s reads a number as
a string's address. Tests 141 and 157 crashed in strlen inside printf for a
%zu. This scans the sources the Vita build compiles (PortableKit's host/,
src/ and include/, and port-src/) for such a conversion in a string literal,
and fails if it finds one. Not scanned: tests/ and tools/, which run on a PC,
where these conversions work.
Graphics test 166: it also fails on printing through C's stdout or stderr
(printf, puts, fprintf or fputs to stdout or stderr): on the Vita the log is
std::cout and std::cerr, and C's streams go nowhere (35 printf calls and three
fprintf(stderr) were never seen). Use portablekit::log_printf or log_eprintf
(include/psprecomp/log_printf.hpp). port-src/tools (PC tools) is not scanned.
Run from the archive's top folder: python3 PortableKit/tools/vita_format_check.py
(exit status 1 on a find)."""
import pathlib, re, sys

root = pathlib.Path(__file__).resolve().parents[2]
folders = ("PortableKit/host", "PortableKit/src", "PortableKit/include", "port-src")
# A printf conversion with a z, j or t length modifier. (No space flag: in
# "100% to", text rather than a format, it would match.)
conversion = re.compile(r"%[-+#0]*\d*(?:\.\d+)?[zjt][diouxXn]")
string = re.compile(r'"(?:[^"\\\n]|\\.)*"')
c_stdio = re.compile(r"(?:^|[^A-Za-z0-9_:.>])(?:std::)?(?:printf|puts)\(|(?:std::)?fprintf\(\s*(?:stdout|stderr)\b|"
                     r"(?:std::)?fputs\([^;]*,\s*(?:stdout|stderr)\s*\)")
found = scanned = 0
for folder in folders:
    base = root / folder
    if not base.is_dir():
        print(f"vita format check: {folder} is missing")
        sys.exit(1)
    for path in sorted(base.rglob("*")):
        if path.suffix not in (".cpp", ".hpp", ".h", ".c", ".inc", ".in") or not path.is_file():
            continue
        if "port-src/tools/" in path.as_posix():
            continue
        scanned += 1
        for number, line in enumerate(path.read_text(errors="replace").splitlines(), 1):
            code = line.split("//")[0]
            if c_stdio.search(string.sub('""', code)):
                print(f"{path.relative_to(root)}:{number}: prints through C's stdout or stderr (nowhere on the Vita: "
                      f"use portablekit::log_printf or log_eprintf)")
                found += 1
            for literal in string.findall(code):
                for hit in conversion.findall(literal):
                    print(f"{path.relative_to(root)}:{number}: {hit} (the Vita's printf does not take it)")
                    found += 1
print(f"vita format check: {found} found in {scanned} files" if found else
      f"vita format check passed ({scanned} files)")
sys.exit(1 if found else 0)
