#!/usr/bin/env python3
"""usage: register_summaries.py [generated_dir] [EBOOT.ELF] [out.json]

Interprocedural register summaries for the main executable: for every
generated function body, the guest GPRs it (and everything it calls) may read
and may write. Unknown targets (jalr, HLE imports, hand-written natives,
anything outside the main corpus) count as every register."""
import re, glob, struct, sys, collections

GEN = sys.argv[1] if len(sys.argv) > 1 else 'vita/work/generated'
ELF = sys.argv[2] if len(sys.argv) > 2 else 'game/EBOOT.ELF'
ALL = (1 << 32) - 2  # every GPR but r0

img = open(ELF, 'rb').read()
phoff, = struct.unpack_from('<I', img, 28)
segs = [struct.unpack_from('<8I', img, phoff + 32 * i) for i in range(struct.unpack_from('<H', img, 44)[0])]
def word(a):
    for t, off, va, pa, fsz, msz, fl, al in segs:
        if t == 1 and va <= a < va + fsz:
            return struct.unpack_from('<I', img, off + a - va)[0]
    return None

# bodies: their labels and the addresses registered to them
body_labels = collections.defaultdict(list)
addr_body = {}
for f in glob.glob(GEN + '/generated_unit_*.cpp'):
    t = open(f).read()
    for a, u in re.findall(r'register_function\(0x([0-9A-F]{8})u, &recomp_unit_(\d+),', t):
        addr_body[int(a, 16)] = u
    for m in re.finditer(r'^void recomp_unit_(\d+)_entry\(.*?^}\n', t, re.M | re.S):
        body_labels[m.group(1)] = sorted({int(x, 16) for x in re.findall(r'^L_([0-9A-F]{8}):', m.group(0), re.M)})

def rw(w):
    """(reads, writes, call) of one instruction: GPR bit masks; call is
    ('jal', target) | ('j', target) | ('jalr',) | ('jr', reg) | None."""
    op = w >> 26; rs = (w >> 21) & 31; rt = (w >> 16) & 31; rd = (w >> 11) & 31; fn = w & 63
    b = lambda *r: sum(1 << x for x in r if x)
    if op == 0:  # SPECIAL
        if fn == 8: return b(rs), 0, ('jr', rs)
        if fn == 9: return b(rs), b(rd), ('jalr',)
        if fn in (0, 2, 3): return b(rt), b(rd), None            # sll srl sra
        if fn in (4, 6, 7): return b(rs, rt), b(rd), None        # sllv srlv srav
        if fn in (0x10, 0x12): return 0, b(rd), None             # mfhi mflo
        if fn in (0x11, 0x13): return b(rs), 0, None             # mthi mtlo
        if fn in (0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D): return b(rs, rt), 0, None  # mult div madd
        if fn == 0x0C: return ALL, ALL, ('jalr',)                 # syscall
        if fn in (0x0A, 0x0B): return b(rs, rt, rd), b(rd), None  # movz movn
        if fn in (0x16, 0x17): return b(rs), b(rd), None          # clz clo
        if fn in (0x0D, 0x0F): return 0, 0, None                  # break sync
        if fn in (0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2A, 0x2B, 0x2C, 0x2D):
            return b(rs, rt), b(rd), None                         # add..nor slt sltu max min
        return ALL, ALL, None
    if op == 2: return 0, 0, ('j', ((w & 0x3FFFFFF) << 2) | 0x08000000)
    if op == 3: return 0, b(31), ('jal', ((w & 0x3FFFFFF) << 2) | 0x08000000)
    if op == 1: return b(rs), (b(31) if rt & 0x10 else 0), None   # REGIMM (bltzal sets ra)
    if op in (4, 5, 0x14, 0x15): return b(rs, rt), 0, None
    if op in (6, 7, 0x16, 0x17): return b(rs), 0, None
    if 8 <= op <= 0x0E: return b(rs), b(rt), None                # addi..xori
    if op == 0x0F: return 0, b(rt), None                          # lui
    if op in (0x20, 0x21, 0x23, 0x24, 0x25): return b(rs), b(rt), None  # lb lh lw lbu lhu
    if op in (0x22, 0x26): return b(rs, rt), b(rt), None          # lwl lwr (merge into rt: read it too)
    if op == 0x30: return b(rs), b(rt), None                      # ll
    if op == 0x38: return b(rs, rt), b(rt), None                  # sc (writes its success to rt)
    if op in (0x28, 0x29, 0x2B, 0x2A, 0x2E): return b(rs, rt), 0, None              # stores
    if op in (0x31, 0x35, 0x32, 0x36): return b(rs), 0, None      # lwc1 lv.s lvl lv.q
    if op in (0x39, 0x3D, 0x3A, 0x3E): return b(rs), 0, None      # swc1 svl sv.s sv.q
    if op == 0x11:  # COP1
        sub = rs
        if sub in (0, 2): return 0, b(rt), None                   # mfc1 cfc1
        if sub in (4, 6): return b(rt), 0, None                   # mtc1 ctc1
        if sub in (8, 0x10, 0x14): return 0, 0, None              # bc1 S W (FPU arithmetic, branches)
        return ALL, ALL, None
    if op == 0x12:  # COP2 (VFPU transfers)
        sub = rs
        if sub in (0, 2, 3): return 0, b(rt), None                # mfc2 cfc2 mfv
        if sub in (4, 6, 7): return b(rt), 0, None                # mtc2 ctc2 mtv
        if sub == 8: return 0, 0, None                            # bvf bvt
        return ALL, ALL, None
    if op == 0x1F:  # SPECIAL3 (ext ins seb seh wsbh bitrev)
        if fn == 4: return b(rs, rt), b(rt), None                 # ins
        if fn == 0: return b(rs), b(rt), None                     # ext
        return b(rt), b(rd), None
    if op == 0x1C:  # SPECIAL2 (Allegrex madd etc.)
        return b(rs, rt), b(rd), None
    if op == 0x2F: return b(rs), 0, None                          # cache
    if op in (0x18, 0x19, 0x1B, 0x34, 0x37, 0x3C, 0x3F): return 0, 0, None  # VFPU arithmetic: no GPR
    if op == 0x33: return b(rs), 0, None                          # pref
    # Anything else (COP0, an encoding not listed): every register, both ways.
    return ALL, ALL, None

def block_end(start, labels_set):
    """The addresses of a body's code: from each label to the next."""
    pass

# Hand-written natives (vita/natives) and hooks replace a body's code with
# C++ that need not touch the same registers: such a body counts as every one.
import os
replaced = set()
for path in ('vita/natives/d012_hot_natives.hpp', 'vita/perf/hooks.txt', 'vita/perf/native_functions.txt'):
    if os.path.exists(path):
        for a in re.findall(r'0x([0-9A-Fa-f]{8})', open(path).read()):
            if int(a, 16) in addr_body: replaced.add(addr_body[int(a, 16)])
        if path.endswith('.txt'):
            for line in open(path):
                line = line.split('#')[0].strip()
                if re.fullmatch(r'[0-9A-Fa-f]{8}', line or 'x') and int(line, 16) in addr_body:
                    replaced.add(addr_body[int(line, 16)])

# own reads/writes and callees of each body
own_r = {}; own_w = {}; callees = collections.defaultdict(set); unknown = set()
for u, labels in body_labels.items():
    r = w = 0
    ls = labels
    for i, start in enumerate(ls):
        end = ls[i + 1] if i + 1 < len(ls) else start + 4 * 4000
        a = start
        while a < end:
            x = word(a)
            if x is None: break
            rr, ww, call = rw(x)
            r |= rr; w |= ww
            if call:
                if call[0] in ('jal', 'j'):
                    tb = addr_body.get(call[1])
                    if call[0] == 'jal' or (tb is not None and tb != u and call[1] not in ls):
                        if tb is None: unknown.add(u)
                        elif tb != u: callees[u].add(tb)
                elif call[0] == 'jalr': unknown.add(u)
                elif call[0] == 'jr' and call[1] != 31: pass   # jump table within the body
                if call[0] in ('j', 'jr') and i + 1 == len(ls):
                    # the body's last block ends at its jump (and its delay slot)
                    rr, ww, _ = rw(word(a + 4) or 0); r |= rr; w |= ww
                    break
            a += 4
    own_r[u] = r; own_w[u] = w

# fixed point over the call graph
R = {u: (ALL if u in unknown or u in replaced else own_r[u]) for u in own_r}
W = {u: (ALL if u in unknown or u in replaced else own_w[u]) for u in own_w}
changed = True; rounds = 0
while changed:
    changed = False; rounds += 1
    for u in R:
        nr, nw = R[u], W[u]
        for c in callees[u]:
            nr |= R.get(c, ALL); nw |= W.get(c, ALL)
        if (nr, nw) != (R[u], W[u]):
            R[u], W[u] = nr, nw; changed = True
pc = lambda m: bin(m).count('1')
n = len(R); full_w = sum(1 for u in W if W[u] == ALL)
print(f"bodies: {n}; fixed point after {rounds} rounds; with an unknown call of their own: {len(unknown)}; "
      f"replaced by hand-written code: {len(replaced)}")
print(f"bodies whose summary writes every register: {full_w} ({100*full_w/n:.0f}%)")
ws = sorted(pc(W[u]) for u in W); rs_ = sorted(pc(R[u]) for u in R)
print(f"registers a body may write (with its callees): median {ws[n//2]}, 75th percentile {ws[3*n//4]}, of 31")
print(f"registers a body may read (with its callees): median {rs_[n//2]}, 75th percentile {rs_[3*n//4]}, of 31")
import json
# For the generator (PSPRECOMP_REGISTER_SUMMARIES): one line an address it can
# be called at: "<address> <reads> <writes>", the GPR masks in hex.
out = sys.argv[3] if len(sys.argv) > 3 else 'register_summaries.txt'
with open(out, 'w') as f:
    f.write('# address reads writes (GPR masks, bit n = register n), from tools/register_summaries.py\n')
    for a, u in sorted(addr_body.items()):
        f.write('%08X %08X %08X\n' % (a, R[u], W[u]))
