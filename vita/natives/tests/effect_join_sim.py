# The effect allocator (main 0x088673CC alloc, 0x088674AC free, 0x08867590 compaction, 0x088676B4 lock,
# 0x08867718 unlock, 0x0886734C init), modelled from its disassembly, over the port's joined layout.
import random, sys
M = {}
def ld(a): return M.get(a, 0)
def st(a, v): M[a] = v & 0xFFFFFFFF
def rnd(v, a): return -(-v // a) * a
OBJ = 0x09B4CF80
def init(base, size, align):
    st(OBJ, base); st(OBJ+4, size); st(OBJ+8, align)
    first = rnd(base, align); st(OBJ+12, first); st(first, 0)
    h = rnd(0x14, align); st(first+4, base+size-(first+h)); st(first+8, 0); st(first+12, 0); st(first+16, 0)
    st(OBJ+16, 1)
def H(): return rnd(0x14, ld(OBJ+8))
def find(i):
    b = ld(OBJ+12)
    while b:
        if ld(b) == i: return b
        b = ld(b+16)
    return 0
def alloc(size):
    if size == 0: return 0
    a3 = rnd(size, ld(OBJ+8)); h = H(); a1 = ld(OBJ+12)
    while a1:
        if ld(a1) == 0 and not (ld(a1+4) < a3):
            i = ld(OBJ+16); st(a1, i); st(OBJ+16, i+1)
            rem = ld(a1+4) - (h + a3)
            if rem > 0:
                a2 = a1 + h + a3
                st(a2, 0); st(a2+4, rem); st(a2+8, 0); st(a2+12, a1); st(a2+16, ld(a1+16))
                if ld(a2+16): st(ld(a2+16)+12, a2)
                st(a1+4, a3); st(a1+16, a2)
            return i
        a1 = ld(a1+16)
    return 0
def free(i):
    if i == 0: return
    h = H(); a0 = find(i)
    if not a0: return
    a3 = ld(a0+16); a2 = ld(a0+12); st(a0, 0); st(a0+8, 0)
    if a3 and ld(a3) == 0:
        st(a0+4, h + ld(a3+4) + ld(a0+4)); st(a0+16, ld(a3+16))
        if ld(a3+16): st(ld(a3+16)+12, a0)
    if a2 and ld(a2) == 0:
        st(a2+4, h + ld(a0+4) + ld(a2+4)); st(a2+16, ld(a0+16))
        if ld(a0+16): st(ld(a0+16)+12, a2)
DATA = {}   # bytes of block data, by address (sparse: first and last word)
def compact():
    h = H(); a0 = ld(OBJ+12)
    while a0:
        s1 = ld(a0+12)
        if s1 and ld(s1) == 0 and ld(a0+8) == 0:
            st(s1, ld(a0)); st(s1+8, 0); st(s1+4, ld(a0+4)); st(s1+16, ld(a0+16))
            if ld(a0+16): st(ld(a0+16)+12, s1)
            n = ld(a0+4); src, dst = a0+h, s1+h
            words = {k - src: v for k, v in DATA.items() if src <= k < src+n}
            for k in list(DATA):
                if src <= k < src+n: del DATA[k]
            for k, v in words.items(): DATA[dst+k] = v
            a0 = s1
            s1 = a0 + h + ld(a0+4)
            st(s1, 0); st(s1+4, (ld(a0+16) - (s1+h))); st(s1+8, 0); st(s1+12, a0); st(s1+16, ld(a0+16))
            st(a0+16, s1)
            if ld(s1+16): st(ld(s1+16)+12, s1)
            nx = ld(s1+16)
            if nx and ld(nx) == 0:
                st(s1+4, h + ld(nx+4) + ld(s1+4)); st(s1+16, ld(nx+16))
                if ld(nx+16): st(ld(nx+16)+12, s1)
        a0 = ld(a0+16)
def lock(i):
    a0 = find(i)
    if not a0: return 0
    st(a0+8, 1); return a0 + H()
def unlock(i):
    a0 = find(i)
    if a0: st(a0+8, 0)
# The port's join (d012_heap_overflow.cpp run_effect_set_up).
KDIV = 0x7FFFFFFF
def join(own, size, extra, xsize):
    align = ld(OBJ+8); h = H(); end = own + size; first = ld(OBJ+12)
    assert end % align == 0 and ld(first) == 0 and ld(first+16) == 0
    div, fb, closer = end - h, extra, extra + xsize - h
    st(first+4, ld(first+4) - h); st(first+16, div)
    for at, v in ((div, (KDIV, 0, 1, first, fb)), (fb, (0, closer-(fb+h), 0, div, closer)), (closer, (KDIV, 0, 1, fb, 0))):
        for k, w in enumerate(v): st(at+4*k, w)
def check(regions):
    h = H(); b = ld(OBJ+12); prev = 0; seen = 0
    while b:
        seen += 1; assert seen < 100000
        assert ld(b+12) == prev, hex(b)
        end = b + h + ld(b+4); assert ld(b+4) < 0x80000000, ("negative size", hex(b))
        assert any(lo <= b and end <= hi for lo, hi in regions), ("outside", hex(b), hex(end))
        nx = ld(b+16)
        if nx and not (ld(b) == KDIV and nx == regions[1][0]): assert nx == end, ("gap", hex(b), hex(nx), hex(end))
        if ld(b) == 0 and nx: assert ld(nx) != 0, "two free blocks in a row"
        prev = b; b = nx
def run(seed, joined):
    global M, DATA
    M, DATA = {}, {}
    rng = random.Random(seed)
    own, size, align = 0x09396000, 0x237000, 0x40
    extra, xsize = 0x0A000040, 4 << 20
    init(own, size, align)
    regions = [(own, own+size), (extra, extra+xsize)]
    if joined: join(own, size, extra, xsize)
    live = {}; spilled = fails = 0; first_spill_ok = True
    for step in range(4000):
        r = rng.random()
        if r < 0.45:
            n = rng.choice([rng.randint(8, 4096), rng.randint(8, 65536), rng.randint(8, 600000)])
            i = alloc(n)
            if i:
                b = find(i); assert b
                if b >= extra: spilled += 1
                live[i] = n
                p = lock(i); DATA[p] = (i, 0); DATA[p + n - 1] = (i, 1)
                if rng.random() < 0.7: unlock(i)
            else: fails += 1
        elif r < 0.85 and live:
            i = rng.choice(list(live)); free(i); 
            p = find(i); assert p == 0
            b = None
            for k in [k for k, v in DATA.items() if v[0] == i]: del DATA[k]
            del live[i]
        elif r < 0.95: compact()
        elif live:
            i = rng.choice(list(live)); (lock if rng.random() < .5 else unlock)(i)
        if joined: check(regions)
        for i, n in live.items():   # each block's data where its header says
            b = find(i); p = b + H()
            assert DATA.get(p) == (i, 0) and DATA.get(p + n - 1) == (i, 1), ("data lost", i)
    return spilled, fails
tot = [0, 0, 0, 0]
for seed in range(int(sys.argv[1]) if len(sys.argv) > 1 else 40):
    s, f = run(seed, True); s0, f0 = run(seed, False)
    tot[0] += s; tot[1] += f; tot[3] += f0
print("joined: blocks in the extra memory %d, failed allocs %d | the game's pool alone: failed allocs %d" % (tot[0], tot[1], tot[3]))
