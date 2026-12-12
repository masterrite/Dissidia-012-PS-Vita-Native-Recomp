"""A small two-pass MIPS (Allegrex subset) assembler for synthetic recompiler tests."""
import struct

REG = {name: i for i, name in enumerate(
    "zero at v0 v1 a0 a1 a2 a3 t0 t1 t2 t3 t4 t5 t6 t7 s0 s1 s2 s3 s4 s5 s6 s7 t8 t9 k0 k1 gp sp fp ra".split())}


def r(name):
    return REG[name] if isinstance(name, str) else name


def f(name):
    return int(name[1:])


class Asm:
    def __init__(self, base):
        self.base = base
        self.items = []   # (kind, args)
        self.labels = {}

    def label(self, name):
        self.labels[name] = self.base + 4 * len(self.items)

    def address(self, name):
        return self.labels[name]

    def __getattr__(self, op):
        def emit(*args):
            self.items.append((op.rstrip('_'), args))
        return emit

    def words(self):
        out = []
        for index, (op, a) in enumerate(self.items):
            pc = self.base + 4 * index
            out.append(encode(op, a, pc, self.labels) & 0xFFFFFFFF)
        return out


def rtype(rs, rt, rd, sa, funct):
    return (r(rs) << 21) | (r(rt) << 16) | (r(rd) << 11) | (sa << 6) | funct


def itype(op, rs, rt, imm):
    return (op << 26) | (r(rs) << 21) | (r(rt) << 16) | (imm & 0xFFFF)


def branch(op, rs, rt, target, pc, labels):
    offset = (labels[target] - (pc + 4)) >> 2
    return itype(op, rs, rt, offset)


R3 = {"addu": 0x21, "subu": 0x23, "and": 0x24, "or": 0x25, "xor": 0x26, "slt": 0x2A, "sltu": 0x2B}
IMM = {"addiu": 0x09, "slti": 0x0A, "andi": 0x0C, "ori": 0x0D, "xori": 0x0E}
MEM = {"lb": 0x20, "lbu": 0x24, "lw": 0x23, "sw": 0x2B, "lwl": 0x22, "lwr": 0x26, "swl": 0x2A, "swr": 0x2E}
BR2 = {"beq": 0x04, "bne": 0x05, "beql": 0x14, "bnel": 0x15}
BR1 = {"blez": 0x06, "bgtz": 0x07, "blezl": 0x16, "bgtzl": 0x17}
FPU = {"add_s": 0x00, "sub_s": 0x01, "mul_s": 0x02}


def encode(op, a, pc, labels):
    if op == "nop":
        return 0
    if op in R3:
        rd, rs, rt = a
        return rtype(rs, rt, rd, 0, R3[op])
    if op == "sll":
        rd, rt, sa = a
        return rtype(0, rt, rd, sa, 0x00)
    if op == "jr":
        return rtype(a[0], 0, 0, 0, 0x08)
    if op in IMM:
        rt, rs, imm = a
        return itype(IMM[op], rs, rt, imm)
    if op == "lui":
        return itype(0x0F, 0, a[0], a[1])
    if op in MEM:
        rt, offset, base = a
        return itype(MEM[op], base, rt, offset)
    if op in ("lwc1", "swc1"):
        ft, offset, base = a
        return itype(0x31 if op == "lwc1" else 0x39, base, f(ft), offset)
    if op in BR2:
        rs, rt, target = a
        return branch(BR2[op], rs, rt, target, pc, labels)
    if op in BR1:
        rs, target = a
        return branch(BR1[op], rs, 0, target, pc, labels)
    if op in ("j", "jal"):
        return ((0x02 if op == "j" else 0x03) << 26) | ((labels[a[0]] >> 2) & 0x03FFFFFF)
    if op in FPU:
        fd, fs, ft = a
        return (0x11 << 26) | (0x10 << 21) | (f(ft) << 16) | (f(fs) << 11) | (f(fd) << 6) | FPU[op]
    raise ValueError("unknown instruction " + op)


def elf(words, base):
    code = b"".join(struct.pack("<I", w) for w in words)
    header = bytearray(0x80)
    header[0:4] = b"\x7fELF"
    header[4] = header[5] = header[6] = 1
    struct.pack_into("<HHIIIIIHHHHHH", header, 16, 2, 8, 1, base, 52, 0, 0, 52, 32, 1, 40, 0, 0)
    struct.pack_into("<IIIIIIII", header, 52, 1, 0x80, base, base, len(code), len(code), 5, 16)
    return bytes(header) + code
