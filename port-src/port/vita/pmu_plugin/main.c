/*
 * d012_pmu: the Cortex-A9's performance counters for D012Native, read in kernel mode (test 212).
 *
 * One system call, d012PmuControl, run on the calling thread's own core:
 *   command 1: select six events -- bytes 0-3 of the second argument and bytes 0-1 of the third --
 *              then reset and start the counters on this core; returns 0;
 *   command 2: returns one value of this core: the second argument 0-5 an event counter, 6 the
 *              cycle counter, 7 the core's number. (Test 228: wrong for values of 2^31 and up --
 *              a negative return is a system call error -- so the game uses 7-10 now.)
 *   command 7: the protocol's version, 2 (test 228); an older plugin answers -1;
 *   command 8: latches this core's eight values (as command 2 numbers them) and returns the core;
 *   command 9: a 16-bit piece of a latched value: the second argument the core, the third the value
 *              (0-7) plus 16 times the piece (0 low, 1 high): never negative;
 *   command 10: a 16-bit piece of a slot's figure: the second argument the slot, the third the
 *              figure (0-3 a total, 8 the calls) plus 16 times the piece (0-3, lowest first).
 * Everything goes in registers: no user memory is touched, so no copy functions (whose names
 * differ between VitaSDK versions) and no kernel library to link. Unlike tests 100-106's plugin
 * (which set PMUSERENR from threads of its own; the bit never reached the game's thread), nothing
 * here depends on user-mode access: the plugin programs and reads the counters itself.
 *
 * Install: copy d012_pmu.skprx to ur0:tai/, add the line
 *     ur0:tai/d012_pmu.skprx
 * under *KERNEL in ur0:tai/config.txt, and reboot. D012Native finds it by itself ([pmu] in its
 * log); without it, the game runs as before.
 */
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/modulemgr.h>
#include <psp2kern/kernel/threadmgr.h>

static void select_counter(unsigned int index) {
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 5" ::"r"(index));  /* PMSELR */
    __asm__ volatile("isb");
}

static void start_counters(unsigned int low, unsigned int high) {
    unsigned int pmcr;
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 2" ::"r"(0x8000003Fu));  /* PMCNTENCLR: all off */
    /* No overflow interrupts (nothing handles them: the 32-bit cycle counter wraps every ~9.7 s at
       444 MHz; test 212's first run stopped at 17.7 s), and no overflow left pending. */
    __asm__ volatile("mcr p15, 0, %0, c9, c14, 2" ::"r"(0x8000003Fu));  /* PMINTENCLR */
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 3" ::"r"(0x8000003Fu));  /* PMOVSR: clear */
    for (unsigned int i = 0; i < 6u; ++i) {
        const unsigned int event = (i < 4u ? low >> (8u * i) : high >> (8u * (i - 4u))) & 0xFFu;
        select_counter(i);
        __asm__ volatile("mcr p15, 0, %0, c9, c13, 1" ::"r"(event));  /* PMXEVTYPER */
    }
    __asm__ volatile("mrc p15, 0, %0, c9, c12, 0" : "=r"(pmcr));  /* PMCR */
    pmcr = (pmcr | 0x7u) & ~0x8u;  /* E, P (reset events), C (reset cycles); D off: every cycle */
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 0" ::"r"(pmcr));
    __asm__ volatile("mcr p15, 0, %0, c9, c12, 1" ::"r"(0x8000003Fu));  /* PMCNTENSET */
    __asm__ volatile("isb");
}

static unsigned int read_value(unsigned int which) {
    unsigned int value = 0;
    if (which < 6u) {
        select_counter(which);
        __asm__ volatile("mrc p15, 0, %0, c9, c13, 2" : "=r"(value));  /* PMXEVCNTR */
    } else if (which == 6u) {
        __asm__ volatile("mrc p15, 0, %0, c9, c13, 0" : "=r"(value));  /* PMCCNTR */
    } else {
        __asm__ volatile("mrc p15, 0, %0, c0, c0, 5" : "=r"(value));  /* MPIDR */
        value &= 3u;
    }
    return value;
}

/* Per-function slots (test 215): the game wraps a few hot functions in begin/end; the deltas of the
   cycle counter and of event counters 0-2 (instructions, data and instruction cache stall cycles)
   add up here in 64 bits, so a slot costs two system calls a call, and is read every few seconds.
   Nested slots each keep their own start: their figures include what they call. */
#define D012_SLOTS 16u
static unsigned int g_start[D012_SLOTS][4];
static unsigned long long g_total[D012_SLOTS][4];
static unsigned int g_calls[D012_SLOTS];

static void read_four(unsigned int out[4]) {
    out[0] = read_value(6u);  /* cycles */
    out[1] = read_value(0u);  /* instructions */
    out[2] = read_value(1u);  /* data cache stall cycles */
    out[3] = read_value(2u);  /* counter 2: the event the game chose for it (test 218: mispredicted branches) */
}

static unsigned int g_latch[4][8];

int d012PmuControl(unsigned int command, unsigned int a, unsigned int b) {
#if defined(ENTER_SYSCALL)
    unsigned int state;
    ENTER_SYSCALL(state);
#endif
    int result = 0;
    if (command == 1u) start_counters(a, b);
    else if (command == 2u) result = (int)read_value(a);
    else if (command == 3u && a < D012_SLOTS) read_four(g_start[a]);
    else if (command == 4u && a < D012_SLOTS) {
        unsigned int now[4];
        read_four(now);
        for (unsigned int i = 0; i < 4u; ++i) g_total[a][i] += (unsigned int)(now[i] - g_start[a][i]);
        ++g_calls[a];
    } else if (command == 5u && a < D012_SLOTS) {
        /* b: 0-3 a total's low word, 4-7 its high word, 8 the calls */
        if (b < 4u) result = (int)(unsigned int)g_total[a][b];
        else if (b < 8u) result = (int)(unsigned int)(g_total[a][b - 4u] >> 32);
        else result = (int)g_calls[a];
    } else if (command == 7u) {
        result = 2;
    } else if (command == 8u) {
        const unsigned int core = read_value(7u);
        for (unsigned int i = 0; i < 8u; ++i) g_latch[core][i] = read_value(i);
        g_latch[core][7] = core;
        result = (int)core;
    } else if (command == 9u && a < 4u && (b & 15u) < 8u && (b >> 4) < 2u) {
        result = (int)((g_latch[a][b & 15u] >> (16u * (b >> 4))) & 0xFFFFu);
    } else if (command == 10u && a < D012_SLOTS && ((b & 15u) < 4u || (b & 15u) == 8u) && (b >> 4) < 4u) {
        const unsigned long long value = (b & 15u) == 8u ? g_calls[a] : g_total[a][b & 15u];
        result = (int)((unsigned int)(value >> (16u * (b >> 4))) & 0xFFFFu);
    } else if (command == 6u) {
        for (unsigned int k = 0; k < D012_SLOTS; ++k) {
            for (unsigned int i = 0; i < 4u; ++i) g_total[k][i] = 0;
            g_calls[k] = 0;
        }
    } else result = -1;
#if defined(EXIT_SYSCALL)
    EXIT_SYSCALL(state);
#endif
    return result;
}

int module_start(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    /* (one system import: vita-elf-create refuses a module without any) */
    (void)ksceKernelGetThreadId();
    return SCE_KERNEL_START_SUCCESS;
}

int _start(SceSize args, void *argp) __attribute__((weak, alias("module_start")));

int module_stop(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    return SCE_KERNEL_STOP_SUCCESS;
}
