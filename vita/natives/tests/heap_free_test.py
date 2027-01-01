# The game's heap free (main 0x0885C538), modelled from its disassembly, run on blocks the port
# took from the extra memory: before test 337 (one header of zeros at pointer - 16) and dressed
# as test 337 dresses them. Reports every word the free writes.
import itertools
def free(mem, writes, heap, ptr, a2):
    ld = lambda a: mem.get(a, 0)
    def st(a, v): mem[a] = v & 0xFFFFFFFF; writes.append((a, v & 0xFFFFFFFF))
    a = a2 if (a2 & 0xFFFFFFFF) and (a2 < 0x80000000) else ld(heap + 12)
    a = (a - 1) & 0xFFFFFFFF
    block = (ptr - (((a + 16) & 0xFFFFFFFF) & (~a & 0xFFFFFFFF))) & 0xFFFFFFFF
    if ld(heap + 16) == block: st(heap + 16, ld(block + 4))
    st(heap + 8, ld(heap + 8) - ld(block + 8))
    nxt, end = ld(block), ld(heap + 4)
    prev = ld(block + 4)
    if nxt != end:
        st(nxt + 4, prev); prev = ld(block + 4); nxt = ld(block)
    st(prev, nxt)

def span(a): return ((16 + a - 1) & ~(a - 1)) & 0xFFFFFFFF
def align_up(v, a): return (v + a - 1) & ~(a - 1)

def take(base, alignment, heap_align, dressed):
    mem = {}
    if not dressed:
        ptr = align_up(base + 16, alignment)
        h = ptr - 16
        mem.update({h: 0, h + 4: 0, h + 8: 0x1000, h + 12: alignment & 0xFF})
        return mem, ptr, None
    spans = []
    for s in (16, span(heap_align), span(alignment)):
        if 16 <= s <= 256 and s % 16 == 0 and s not in spans: spans.append(s)
    lead = max(spans) + 8
    ptr = align_up(base + lead, alignment)
    mem.update({ptr - 16: 0, ptr - 12: 0, ptr - 8: 0x1000, ptr - 4: alignment & 0xFF})   # take's header
    flag = ptr - lead
    mem[flag] = 0; mem[flag + 4] = 0
    for s in spans:
        h = ptr - s
        mem.update({h: flag, h + 4: flag, h + 8: 0, h + 12: 0})
    return mem, ptr, flag

HEAP = 0x09000000
fails = 0
for dressed in (False, True):
    bad = 0
    for alignment, heap_align, a2 in itertools.product((16, 32, 64, 128), (4, 16, 64, 128), ('zero', 'own')):
        mem, ptr, flag = take(0x0A100000, alignment, heap_align, dressed)
        mem.update({HEAP + 4: 0x09400000, HEAP + 8: 0x00300000, HEAP + 12: heap_align, HEAP + 16: 0x09001234})
        writes = []
        free(mem, writes, HEAP, ptr, 0 if a2 == 'zero' else alignment)
        used_ok = mem[HEAP + 8] == 0x00300000
        outside = [(hex(a), hex(v)) for a, v in writes if a != HEAP + 8 and not (flag and a in (flag, flag + 4))]
        marked = flag is not None and mem[flag] == flag and mem[flag + 4] == flag
        ok = used_ok and not outside and (marked if dressed else True)
        if not ok:
            bad += 1
            if bad <= 3:
                print('  ', 'dressed' if dressed else 'before', 'align', alignment, 'heap', heap_align, a2,
                      'used kept' if used_ok else 'used changed', 'writes outside:', outside[:3], 'marked' if marked else '')
    print('dressed' if dressed else 'before (test 336)', ':', bad, 'of 32 cases wrong')
    if dressed: fails = bad
raise SystemExit(1 if fails else 0)
