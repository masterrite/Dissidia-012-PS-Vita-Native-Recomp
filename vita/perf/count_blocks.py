#!/usr/bin/env python3
"""Turns vita/work into the COUNTING build: every block of the generated game
code (main executable and overlays) counts its own executions, so the game
can report how many PSP instructions it runs a frame.

    count_blocks.py <vita/work>

Run on a copy of a normal tree, after inline_leaves.py and apply_hot_natives.py
(the tree as it is built). It:

  - adds `++rt.block_counts_[N];` (when the program set the counters up) after every block label (`L_XXXXXXXX:`) of
    every generated unit, N a block number unique across main and overlays
    (the inlined copies of leaf functions count as blocks of their own);
  - writes generated/d012_block_table.cpp, compiled into the main program:
    each block's guest address, its length in instructions (the distance to
    the next block of the same code, at most 64) and which code it belongs to;
  - writes block_table.txt beside it, the same as text, for reading the
    counts the game saves (ux0:data/D012/block_counts_*.bin) off the Vita.

The counters slow the game (a memory increment a block), so this build is for
counting only: its frame times are not comparable with the normal build's.
A tree already counted is refused.
"""
import os
import re
import sys

LABEL = re.compile(r'^(L_([0-9A-F]{8}):)', re.M)
MARK = '// count_blocks.py: block counters added'
SAMPLE_MARK = '// count_blocks.py: block sampling added'
MAX_LENGTH = 64


def unit_files(work):
    main = os.path.join(work, 'generated')
    corpora = [('main', main, sorted(f for f in os.listdir(main) if re.match(r'generated_unit_\d+\.cpp$', f)))]
    overlays = os.path.join(work, 'overlays')
    if os.path.isdir(overlays):
        for name in sorted(os.listdir(overlays)):
            d = os.path.join(overlays, name)
            if os.path.isdir(d):
                corpora.append((name, d, sorted(f for f in os.listdir(d) if re.match(r'generated_unit_\d+\.cpp$', f))))
    return corpora


# --sample: the BLOCK-SAMPLING build instead. Each block stores its own number
# (rt.current_block_ = N, a volatile store) as it starts, and again after any
# line that makes a call (the rest of the block is its own time, not the
# callee's); the sampler reads it every millisecond during the map test.
CALL = re.compile(r'\brt\.(invoke_|unlabelled_entry)|\bpsprecomp_native_|\(ctx, rt\)')


def main(argv):
    sample = '--sample' in argv
    argv = [a for a in argv if a != '--sample']
    if len(argv) != 2:
        sys.exit(__doc__)
    work = argv[1]
    corpora = unit_files(work)
    index = 0
    table = []  # (corpus number, address)
    for corpus_number, (name, directory, files) in enumerate(corpora):
        for f in files:
            path = os.path.join(directory, f)
            text = open(path).read()
            if MARK in text or SAMPLE_MARK in text:
                sys.exit(f'{path} already has block counters: run on a normal tree')

            def add(match):
                nonlocal index
                table.append((corpus_number, int(match.group(2), 16)))
                index += 1
                if sample:
                    return f'{match.group(1)} rt.current_block_ = {index - 1}u;'
                # (No counters when the program found no table: the code counts
                # nothing rather than writing through a null pointer.)
                return f'{match.group(1)} if (rt.block_counts_ != nullptr) ++rt.block_counts_[{index - 1}u];'

            text = LABEL.sub(add, text)
            # A loop's blocks are also entered at their fast label (F<label>,
            # the end of the label's line, past its reload): the store or the
            # counter goes there too, or every fast iteration would be charged
            # to the block that stored last (and go uncounted).
            def fast(match):
                statement = match.group(2)
                return match.group(1) + ' ' + statement

            text = re.sub(r'^(L_[0-9A-F]{8}: (rt\.current_block_ = \d+u;|if \(rt\.block_counts_ != nullptr\) '
                          r'\+\+rt\.block_counts_\[\d+u\];).* FL_[0-9A-F]{8}:)$',
                          lambda m: m.group(1) + ' ' + m.group(2), text, flags=re.M)
            if sample:
                # After a call, the block is its own again.
                lines = text.split('\n')
                current = None
                for k, line in enumerate(lines):
                    m = re.match(r'^L_[0-9A-F]{8}: rt\.current_block_ = (\d+)u;', line)
                    if m:
                        current = m.group(1)
                        continue
                    if line.startswith('}'):
                        current = None  # (a function's end)
                        continue
                    if current is not None and CALL.search(line) and line.rstrip().endswith((';', '}')):
                        lines[k] = line + f' rt.current_block_ = {current}u;'
                text = '\n'.join(lines)
            open(path, 'w').write((SAMPLE_MARK if sample else MARK) + '\n' + text)
    # Lengths: to the next block of the same code.
    lengths = []
    starts = {}
    for corpus_number, address in table:
        starts.setdefault(corpus_number, set()).add(address)
    ordered = {c: sorted(s) for c, s in starts.items()}
    following = {}
    for c, addresses in ordered.items():
        for a, b in zip(addresses, addresses[1:]):
            following[(c, a)] = b
    for corpus_number, address in table:
        nxt = following.get((corpus_number, address))
        n = (nxt - address) // 4 if nxt is not None else 1
        lengths.append(max(1, min(MAX_LENGTH, n)))
    out = os.path.join(work, 'generated', 'd012_block_table.cpp')
    with open(out, 'w') as f:
        f.write('// count_blocks.py: the counting build\'s block table (see vita/perf/count_blocks.py).\n')
        f.write('// It hands itself to the program as the program starts (a plain call, so the\n')
        f.write('// linker cannot leave it out), before any game code runs.\n')
        f.write('#include <cstdint>\n')
        f.write('namespace portablekit::stall_watchdog {\n')
        f.write('void mark_block_sampling();\n')
        f.write('void register_block_table(std::uint32_t count, const std::uint8_t *lengths, const std::uint8_t *corpus,\n')
        f.write('                          const std::uint32_t *addresses, const char *const *corpora, std::uint32_t corpus_count);\n')
        f.write('}\nnamespace {\n')
        f.write('const char *const corpora[] = {' + ', '.join(f'"{c[0]}"' for c in corpora) + '};\n')
        for name, values in (("lengths", lengths), ("corpus", [c for c, _ in table])):
            f.write(f'const std::uint8_t {name}[] = {{\n')
            for i in range(0, len(values), 32):
                f.write(','.join(str(v) for v in values[i:i + 32]) + ',\n')
            f.write('};\n')
        f.write('const std::uint32_t addresses[] = {\n')
        for i in range(0, len(table), 16):
            f.write(','.join(f'0x{a:08X}u' for _, a in table[i:i + 16]) + ',\n')
        f.write('};\n')
        f.write('struct Register {\n    Register() {\n')
        f.write(f'        portablekit::stall_watchdog::register_block_table({len(table)}u, lengths, corpus, addresses, corpora, {len(corpora)}u);\n')
        if sample:
            # (No counters in this code: the menu must not offer counting.)
            f.write('        portablekit::stall_watchdog::mark_block_sampling();\n')
        f.write('    }\n} const register_table;\n}\n')
    with open(os.path.join(work, 'block_table.txt'), 'w') as f:
        f.write('# block corpus address length\n')
        for i, ((c, a), n) in enumerate(zip(table, lengths)):
            f.write(f'{i} {corpora[c][0]} 0x{a:08X} {n}\n')
    print(f'{len(table)} blocks in {sum(len(c[2]) for c in corpora)} files of {len(corpora)} corpora; '
          f'table in {out}')


if __name__ == '__main__':
    main(sys.argv)
