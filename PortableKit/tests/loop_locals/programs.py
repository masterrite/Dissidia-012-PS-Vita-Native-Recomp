"""The guest code of the loop-locals test: loops of the shapes the loop-region
pass has to get right, each a function the driver calls with random state."""
from mips_asm import Asm

BASE = 0x08804000
DATA = 0x08900000      # words the loops read (a1)
FLOATS = 0x08980000    # floats and unaligned stores (a3)
SENTINEL = 0x08A10000  # return address; a stub function is registered there


def build():
    a = Asm(BASE)
    a.label("main")                       # calls each test function once, so the
    for name in FUNCTIONS:                # analyser finds them as functions
        a.jal(name); a.nop()
    a.jr("ra"); a.nop()

    # A loop entered at its condition (rotated), with an early exit, a call
    # to a leaf, a branch inside the body and delay slots that write.
    a.label("f_rotated")
    a.addiu("sp", "sp", -16); a.sw("ra", 12, "sp"); a.sw("s0", 8, "sp"); a.sw("s1", 4, "sp")
    a.andi("s0", "a0", 15); a.addu("s1", "zero", "zero")
    a.j("r_cond"); a.nop()
    a.label("r_body")
    a.lw("t0", 0, "a1"); a.addu("s1", "s1", "t0")
    a.beq("t0", "a2", "r_out"); a.andi("t1", "t0", 3)
    a.bne("t1", "zero", "r_skip"); a.nop()
    a.jal("f_leaf"); a.addu("a3", "a3", "t0")
    a.jal("f_branchy"); a.addiu("t0", "t0", 1)
    a.jal("f_tailer"); a.nop()
    a.jal("f_tailee"); a.addiu("t0", "t0", 2)
    a.label("r_skip")
    a.addiu("a1", "a1", 4); a.addiu("s0", "s0", -1)
    a.label("r_cond")
    a.bgtz("s0", "r_body"); a.nop()
    a.label("r_out")
    a.addu("v0", "s1", "t1")
    a.lw("s1", 4, "sp"); a.lw("s0", 8, "sp"); a.lw("ra", 12, "sp")
    a.jr("ra"); a.addiu("sp", "sp", 16)

    a.label("f_leaf")
    a.xor("v1", "v1", "a3"); a.addiu("t2", "t2", 1)
    a.jr("ra"); a.nop()

    # A leaf with forward branches and two exits, delay slots that write: the
    # generator inlines it at the call (labels per call site, each jr ra going
    # on at the return address).
    a.label("f_branchy")
    a.andi("t3", "a3", 7)
    a.beq("t3", "zero", "b_zero"); a.addiu("v1", "v1", 3)
    a.addiu("t2", "t2", 2)
    a.bne("t3", "t0", "b_last"); a.nop()
    a.jr("ra"); a.xor("v1", "v1", "t3")
    a.label("b_last")
    a.addiu("t2", "t2", 7)
    a.jr("ra"); a.addu("v1", "v1", "t0")
    a.label("b_zero")
    a.addiu("t2", "t2", 5)
    a.jr("ra"); a.nop()

    # A tail jump into a short function whose exits are a branch past a jump
    # to a shared return-only block and that block's own fall: inlined at the
    # jal (exits go on at the return address) and at the tail jump (exits
    # return to the caller's caller).
    a.label("f_tailer")
    a.addiu("t2", "t2", 11)
    a.j("f_tailee"); a.xor("v1", "v1", "t2")
    a.label("f_tailee")
    a.andi("t4", "t2", 3)
    a.bne("t4", "zero", "t_other"); a.addiu("v1", "v1", 1)
    a.j("t_exit"); a.addiu("t2", "t2", 13)
    a.label("t_other")
    a.addu("v1", "v1", "t4")
    a.j("t_exit"); a.nop()
    a.label("t_exit")
    a.jr("ra"); a.nop()

    # Nested loops: the inner one may be skipped, ends with a likely branch,
    # does unaligned loads (LWL/LWR) and FPU work; the outer one does
    # unaligned stores (SWL/SWR) and writes a register in its delay slot.
    a.label("f_nested")
    a.andi("t0", "a0", 7); a.addu("v0", "zero", "zero")
    a.label("n_outer")
    a.andi("t1", "a1", 7)
    a.beq("t1", "zero", "n_after"); a.nop()
    a.label("n_inner")
    a.lwl("t2", 3, "a2"); a.lwr("t2", 0, "a2"); a.addu("v0", "v0", "t2")
    a.lwc1("f0", 0, "a3"); a.add_s("f2", "f2", "f0"); a.swc1("f2", 4, "a3")
    a.addiu("a2", "a2", 1); a.addiu("t1", "t1", -1)
    a.bnel("t1", "zero", "n_inner"); a.addiu("v0", "v0", 1)
    a.label("n_after")
    a.swl("v0", 10, "a3"); a.swr("v0", 7, "a3")
    a.addiu("t0", "t0", -1)
    a.bgtz("t0", "n_outer"); a.xor("a1", "a1", "v0")
    a.jr("ra"); a.nop()

    # One header with two back edges (a continue and the loop's end), a
    # self-loop inside, and a call to a function with a loop of its own that
    # changes the caller-saved registers.
    a.label("f_multi")
    a.addiu("sp", "sp", -8); a.sw("ra", 4, "sp")
    a.andi("t3", "a0", 31)
    a.label("m_head")
    a.addiu("t3", "t3", -1)
    a.blez("t3", "m_done"); a.andi("t4", "t3", 1)
    a.beq("t4", "zero", "m_head"); a.addu("v0", "v0", "t3")
    a.lw("t5", 0, "a1"); a.sltu("t6", "t5", "a2")
    a.bne("t6", "zero", "m_spin"); a.addiu("a1", "a1", 4)
    a.jal("f_clobber"); a.nop()
    a.label("m_spin")
    a.addiu("t7", "t7", 3); a.andi("t8", "t7", 7)
    a.bne("t8", "zero", "m_spin"); a.nop()
    a.j("m_head"); a.nop()
    a.label("m_done")
    a.lw("ra", 4, "sp")
    a.jr("ra"); a.addiu("sp", "sp", 8)

    a.label("f_clobber")
    a.andi("t9", "a0", 3)
    a.label("c_loop")
    a.addu("t0", "t0", "t9"); a.xor("t1", "t1", "t0"); a.addiu("t9", "t9", -1)
    a.bgtz("t9", "c_loop"); a.sll("t2", "t0", 3)
    a.addu("v1", "v1", "t1")
    a.jr("ra"); a.addiu("a0", "a0", 5)

    # A loop whose header is the function's own entry.
    a.label("f_entryloop")
    a.addu("v0", "v0", "a0"); a.addiu("a0", "a0", -1)
    a.bgtz("a0", "f_entryloop"); a.sll("v1", "v0", 1)
    a.jr("ra"); a.nop()

    # A hook site (tests/loop_locals hooks.txt): inside a loop, at a label the
    # loop-region pass enters with registers still in locals.
    a.label("f_hooked")
    a.andi("t0", "a0", 15); a.addu("v0", "zero", "zero")
    a.label("h_loop")
    a.lw("t1", 0, "a1")
    a.beq("t1", "zero", "h_site"); a.addu("v0", "v0", "t1")
    a.label("h_site")
    a.lbu("t2", 0, "a1")
    a.bne("t2", "a2", "h_join"); a.xor("v1", "v1", "t2")
    a.addiu("v0", "v0", 7)
    a.label("h_join")
    a.addiu("a1", "a1", 4); a.addiu("t0", "t0", -1)
    a.bgtz("t0", "h_loop"); a.nop()
    a.jr("ra"); a.nop()

    # The loop setting changed inside a call (toggle_hooks.txt switches
    # CorpusRuntime::fast_loops_ at tt_join, inside f_toggle): the generator
    # may assume the setting only changes at a call, so a loop that runs some
    # iterations fast and the rest slow must still store everything. Values
    # carried round the loop in GPRs and an FPR, an early exit, iterations
    # with and without the call, and writes before and after it.
    a.label("f_toggled")
    a.addiu("sp", "sp", -16); a.sw("ra", 12, "sp"); a.sw("s0", 8, "sp"); a.sw("s1", 4, "sp")
    a.andi("s0", "a0", 15); a.addu("s1", "zero", "zero")
    a.label("tg_head")
    a.lw("t0", 0, "a1"); a.addu("s1", "s1", "t0")
    a.lwc1("f4", 0, "a3"); a.add_s("f6", "f6", "f4")
    a.beq("t0", "a2", "tg_out"); a.addiu("t3", "t3", 1)
    a.andi("t1", "t0", 1)
    a.beq("t1", "zero", "tg_skip"); a.xor("v1", "v1", "t0")
    a.jal("f_toggle"); a.addu("a0", "a0", "s1")
    a.addu("v0", "v0", "t1"); a.addiu("t5", "t5", 7)
    a.label("tg_skip")
    a.addiu("a1", "a1", 4); a.addiu("s0", "s0", -1)
    a.bgtz("s0", "tg_head"); a.addu("t4", "t4", "s1")
    a.label("tg_out")
    a.addu("v0", "v0", "s1"); a.swc1("f6", 8, "a3")
    a.lw("s1", 4, "sp"); a.lw("s0", 8, "sp"); a.lw("ra", 12, "sp")
    a.jr("ra"); a.addiu("sp", "sp", 16)

    a.label("f_toggle")
    a.andi("t9", "a0", 1)
    a.beq("t9", "zero", "tt_join"); a.addiu("t8", "t8", 1)
    a.xor("v1", "v1", "a0")
    a.label("tt_join")
    a.jr("ra"); a.addu("t7", "t7", "t9")
    return a


FUNCTIONS = ["f_rotated", "f_nested", "f_multi", "f_entryloop", "f_hooked", "f_toggled"]
