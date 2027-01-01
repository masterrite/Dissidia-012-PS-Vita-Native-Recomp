// Records what a PSP's vector unit (and its floating point unit) really answers, for the port of Dissidia 012 to match.
//
// An ordinary PSP program: put its folder in PSP/GAME and start it from the console's Game menu. It writes results.gz beside
// itself and changes nothing else. MIT licence.
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspkernel.h>
#include <psppower.h>
#include <pspthreadman.h>

#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

#include "cases.h"

PSP_MODULE_INFO("D012 maths", PSP_MODULE_USER, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_HEAP_SIZE_KB(-2048);

#define print pspDebugScreenPrintf

static gzFile g_out;
static int g_bad;
static uint64_t g_written;

static void put(const void *data, unsigned size) {
    if (size != 0u && gzwrite(g_out, data, size) != (int)size) g_bad = 1;
    g_written += size;
}

static void section(const char *name, uint32_t kind, uint32_t count, uint32_t a, uint32_t b) {
    // What is done is on the card, should the program stop on the way.
    if (gzflush(g_out, Z_SYNC_FLUSH) != Z_OK) g_bad = 1;
    Section s;
    memset(&s, 0, sizeof s);
    memcpy(s.name, name, strnlen(name, sizeof s.name - 1));
    s.kind = kind, s.count = count, s.a = a, s.b = b;
    put(&s, sizeof s);
}

static unsigned g_step, g_steps;
static void progress(const char *what, unsigned part, unsigned parts) {
    pspDebugScreenSetXY(0, 6);
    print("Step %u of %u: %-20s %3u%%   ", g_step, g_steps, what, parts != 0u ? part * 100u / parts : 100u);
    scePowerTick(0);
    sceKernelDelayThread(1);
}

// ---- One input, one output --------------------------------------------------------------------------------------------

#define UNARY(NAME, OP)                                                                                                   \
    static void NAME(uint32_t *to, const uint32_t *from, unsigned count) {                                                \
        for (unsigned i = 0; i < count; i += 4)                                                                           \
            __asm__ volatile("lv.q C000, 0(%1)\n" OP " C010, C000\n"                                                      \
                             "sv.q C010, 0(%0)\n" :: "r"(to + i), "r"(from + i) : "memory");                              \
    }
UNARY(op_rcp, "vrcp.q")
UNARY(op_rsq, "vrsq.q")
UNARY(op_sqrt, "vsqrt.q")
UNARY(op_sin, "vsin.q")
UNARY(op_cos, "vcos.q")
UNARY(op_asin, "vasin.q")
UNARY(op_exp2, "vexp2.q")
UNARY(op_log2, "vlog2.q")
UNARY(op_nrcp, "vnrcp.q")
UNARY(op_nsin, "vnsin.q")
UNARY(op_rexp2, "vrexp2.q")
UNARY(op_sgn, "vsgn.q")
UNARY(op_ocp, "vocp.q")
UNARY(op_sat0, "vsat0.q")
UNARY(op_sat1, "vsat1.q")
UNARY(op_abs, "vabs.q")
UNARY(op_neg, "vneg.q")
UNARY(op_mov, "vmov.q")

static void op_i2f(uint32_t *to, const uint32_t *from, unsigned count) {
    for (unsigned i = 0; i < count; i += 4)
        __asm__ volatile("lv.q C000, 0(%1)\nvi2f.q C010, C000, 0\nsv.q C010, 0(%0)\n" :: "r"(to + i), "r"(from + i) : "memory");
}
static void op_i2f7(uint32_t *to, const uint32_t *from, unsigned count) {
    for (unsigned i = 0; i < count; i += 4)
        __asm__ volatile("lv.q C000, 0(%1)\nvi2f.q C010, C000, 7\nsv.q C010, 0(%0)\n" :: "r"(to + i), "r"(from + i) : "memory");
}
#define TO_INT(NAME, OP, SCALE)                                                                                           \
    static void NAME(uint32_t *to, const uint32_t *from, unsigned count) {                                                \
        for (unsigned i = 0; i < count; i += 4)                                                                           \
            __asm__ volatile("lv.q C000, 0(%1)\n" OP " C010, C000, " SCALE "\n"                                           \
                             "sv.q C010, 0(%0)\n" :: "r"(to + i), "r"(from + i) : "memory");                              \
    }
TO_INT(op_f2in0, "vf2in.q", "0")
TO_INT(op_f2iz0, "vf2iz.q", "0")
TO_INT(op_f2iu0, "vf2iu.q", "0")
TO_INT(op_f2id0, "vf2id.q", "0")
TO_INT(op_f2in16, "vf2in.q", "16")
TO_INT(op_f2iz16, "vf2iz.q", "16")

typedef void (*Unary)(uint32_t *, const uint32_t *, unsigned);
static const struct {
    const char *name;
    Unary run;
} kUnary[] = {{"rcp", op_rcp},     {"rsq", op_rsq},     {"sqrt", op_sqrt},   {"sin", op_sin},       {"cos", op_cos},      {"asin", op_asin},
              {"exp2", op_exp2},   {"log2", op_log2},   {"nrcp", op_nrcp},   {"nsin", op_nsin},     {"rexp2", op_rexp2},  {"sgn", op_sgn},
              {"ocp", op_ocp},     {"sat0", op_sat0},   {"sat1", op_sat1},   {"abs", op_abs},       {"neg", op_neg},      {"mov", op_mov},
              {"i2f", op_i2f},     {"i2f7", op_i2f7},   {"f2in", op_f2in0},  {"f2iz", op_f2iz0},    {"f2iu", op_f2iu0},   {"f2id", op_f2id0},
              {"f2in16", op_f2in16}, {"f2iz16", op_f2iz16}};
enum { kUnaryCount = sizeof kUnary / sizeof kUnary[0], kFull = 8 };

// Every value of a stretch. Neighbours answer nearly alike, so what is kept is how much each step differs from the step
// before it: one byte, or 0x80 and the step's difference in full.
#define CHUNK 16384
static uint32_t g_in[CHUNK] __attribute__((aligned(64))), g_res[CHUNK + 16] __attribute__((aligned(64)));
static uint8_t g_bytes[CHUNK * 5];

enum { kFromBits, kFromSteps };  // the input is `start` + i as a float's bits, or i * 2^-23
static const struct {
    const char *name;
    Unary run;
    int how;
    uint32_t start, count;
} kSweeps[] = {{"rcp 1-2", op_rcp, kFromBits, 0x3F800000u, 1u << 23},   {"sqrt 1-4", op_sqrt, kFromBits, 0x3F800000u, 1u << 24},
               {"rsq 1-4", op_rsq, kFromBits, 0x3F800000u, 1u << 24},   {"sin 0-1", op_sin, kFromSteps, 0u, 1u << 23},
               {"cos 0-1", op_cos, kFromSteps, 0u, 1u << 23},           {"asin 0-1", op_asin, kFromSteps, 0u, 1u << 23},
               {"exp2 0-1", op_exp2, kFromSteps, 0u, 1u << 23},         {"log2 1-2", op_log2, kFromBits, 0x3F800000u, 1u << 23},
               {"log2 .5-1", op_log2, kFromBits, 0x3F000000u, 1u << 23}, {"log2 4-8", op_log2, kFromBits, 0x40800000u, 1u << 23},
               {"sin 1/16-1/8", op_sin, kFromBits, 0x3D800000u, 1u << 23}, {"sin 2-4", op_sin, kFromBits, 0x40000000u, 1u << 23},
               {"cos 1/16-1/8", op_cos, kFromBits, 0x3D800000u, 1u << 23}, {"cos 2-4", op_cos, kFromBits, 0x40000000u, 1u << 23},
               {"asin 1/16-1/8", op_asin, kFromBits, 0x3D800000u, 1u << 23}, {"asin .5-1", op_asin, kFromBits, 0x3F000000u, 1u << 23},
               {"exp2 1/16-1/8", op_exp2, kFromBits, 0x3D800000u, 1u << 23}, {"exp2 4-8", op_exp2, kFromBits, 0x40800000u, 1u << 23},
               {"exp2 -1--.5", op_exp2, kFromBits, 0xBF000000u, 1u << 23}, {"rcp 2-4", op_rcp, kFromBits, 0x40000000u, 1u << 23}};
enum { kSweepCount = sizeof kSweeps / sizeof kSweeps[0] };

static void sweep(int n) {
    const uint32_t count = kSweeps[n].count;
    section(kSweeps[n].name, kSmooth, count, kSweeps[n].start, (uint32_t)kSweeps[n].how);
    uint32_t last = 0u, step = 0u;
    for (uint32_t at = 0; at < count; at += CHUNK) {
        if (kSweeps[n].how == kFromBits)
            for (uint32_t i = 0; i < CHUNK; ++i) g_in[i] = kSweeps[n].start + at + i;
        else
            for (uint32_t i = 0; i < CHUNK; ++i) {
                const float f = (float)(at + i) * (1.0f / 8388608.0f);
                memcpy(&g_in[i], &f, 4);
            }
        kSweeps[n].run(g_res, g_in, CHUNK);
        uint8_t *out = g_bytes;
        for (uint32_t i = 0; i < CHUNK; ++i) {
            const uint32_t now = g_res[i] - last;
            const int32_t change = (int32_t)(now - step);
            last = g_res[i], step = now;
            if (change > -128 && change < 128) *out++ = (uint8_t)change;
            else {
                *out++ = 0x80u;
                memcpy(out, &change, 4);
                out += 4;
            }
        }
        const uint32_t size = (uint32_t)(out - g_bytes);
        put(&size, 4);
        put(g_bytes, size);
        if ((at & (CHUNK * 16 - 1)) == 0) progress(kSweeps[n].name, at >> 10, count >> 10);
    }
}

// Every exponent and sign with a few mantissas (first those with one bit, then others), and sums over many more.
static uint32_t scattered(uint32_t i, Rng *r) {
    const uint32_t top = i >> 7, which = i & 127u;
    uint32_t m;
    if (which < 23u) m = 1u << which;
    else if (which < 46u) m = 0x7FFFFFu >> (which - 23u);
    else if (which == 46u) m = 0u;
    else m = rng_mix(r) >> 9;
    return top << 23 | m;
}

static void scatter(int n) {
    char name[16];
    Rng r = {0x1234567u};
    snprintf(name, sizeof name, "u %s", kUnary[n].name);
    section(name, kPlainWords, 512u * 128u, 0u, 0u);
    for (uint32_t at = 0; at < 512u * 128u; at += CHUNK) {
        for (uint32_t i = 0; i < CHUNK; ++i) g_in[i] = scattered(at + i, &r);
        kUnary[n].run(g_res, g_in, CHUNK);
        put(g_res, CHUNK * 4);
    }
    progress(kUnary[n].name, 1, 3);
    const uint32_t blocks = n < kFull + 3 ? 256u : 16u;
    snprintf(name, sizeof name, "s %s", kUnary[n].name);
    section(name, kPlainWords, blocks, CHUNK, 0u);
    for (uint32_t b = 0; b < blocks; ++b) {
        for (uint32_t i = 0; i < CHUNK; ++i) g_in[i] = rng_mix(&r);
        kUnary[n].run(g_res, g_in, CHUNK);
        uint32_t h = 0x811C9DC5u;
        for (uint32_t i = 0; i < CHUNK; ++i) h = sum_word(h, g_res[i]);
        put(&h, 4);
        if ((b & 31u) == 0u) progress(kUnary[n].name, blocks / 2u + b, blocks * 3u / 2u);
    }
}

// ---- Several inputs ---------------------------------------------------------------------------------------------------
// The inputs are two rows of four (A, B), or two matrices, or a matrix and a row.

#define AB "lv.q C000, 0(%1)\nlv.q C010, 16(%1)\nvzero.q C020\n"
#define OUT1 "sv.q C020, 0(%0)\n"
#define MANY(NAME, BODY) \
    static void NAME(uint32_t *to, const uint32_t *in) { __asm__ volatile(BODY :: "r"(to), "r"(in) : "memory"); }
MANY(op_add, AB "vadd.q C020, C000, C010\n" OUT1)
MANY(op_sub, AB "vsub.q C020, C000, C010\n" OUT1)
MANY(op_mul, AB "vmul.q C020, C000, C010\n" OUT1)
MANY(op_div, AB "vdiv.q C020, C000, C010\n" OUT1)
MANY(op_scl, AB "vscl.q C020, C000, S010\n" OUT1)
MANY(op_dot2, AB "vdot.p S020, C000, C010\n" OUT1)
MANY(op_dot3, AB "vdot.t S020, C000, C010\n" OUT1)
MANY(op_dot4, AB "vdot.q S020, C000, C010\n" OUT1)
MANY(op_hdp2, AB "vhdp.p S020, C000, C010\n" OUT1)
MANY(op_hdp3, AB "vhdp.t S020, C000, C010\n" OUT1)
MANY(op_hdp4, AB "vhdp.q S020, C000, C010\n" OUT1)
MANY(op_crsp, AB "vcrsp.t C020, C000, C010\n" OUT1)
MANY(op_crs, AB "vcrs.t C020, C000, C010\n" OUT1)
MANY(op_qmul, AB "vqmul.q C020, C000, C010\n" OUT1)
MANY(op_det, AB "vdet.p S020, C000, C010\n" OUT1)
MANY(op_fad, AB "vfad.q S020, C000\nvfad.t S021, C000\nvfad.p S022, C000\n" OUT1)
MANY(op_avg, AB "vavg.q S020, C000\nvavg.t S021, C000\nvavg.p S022, C000\n" OUT1)
MANY(op_min, AB "vmin.q C020, C000, C010\n" OUT1)
MANY(op_max, AB "vmax.q C020, C000, C010\n" OUT1)
MANY(op_sge, AB "vsge.q C020, C000, C010\n" OUT1)
MANY(op_slt, AB "vslt.q C020, C000, C010\n" OUT1)
MANY(op_scmp, AB "vscmp.q C020, C000, C010\n" OUT1)
MANY(op_sbn, AB "vsbn.s S020, S000, S010\nvsbz.s S021, S001\nvlgb.s S022, S002\nvwbn.s S023, S003, 130\n" OUT1)
MANY(op_f2h, AB "vf2h.q C020, C000\n" OUT1)
MANY(op_h2f, AB "vh2f.p C020, C000\n" OUT1)
MANY(op_bfy, AB "vbfy1.q C020, C000\n" OUT1)
MANY(op_bfy2, AB "vbfy2.q C020, C000\n" OUT1)
MANY(op_rot, AB "vrot.q C020, S000, [c,s,0,0]\nsv.q C020, 0(%0)\nvrot.q C020, S001, [-s,c,0,0]\nsv.q C020, 16(%0)\n"
                "vrot.q C020, S002, [s,s,c,s]\nsv.q C020, 32(%0)\n")
#define MATRICES "lv.q C000, 0(%1)\nlv.q C010, 16(%1)\nlv.q C020, 32(%1)\nlv.q C030, 48(%1)\n" \
                 "lv.q C100, 64(%1)\nlv.q C110, 80(%1)\nlv.q C120, 96(%1)\nlv.q C130, 112(%1)\nvmzero.q M200\n"
#define OUT4 "sv.q C200, 0(%0)\nsv.q C210, 16(%0)\nsv.q C220, 32(%0)\nsv.q C230, 48(%0)\n"
MANY(op_mmul4, MATRICES "vmmul.q M200, M000, M100\n" OUT4)
MANY(op_mmul3, MATRICES "vmmul.t M200, M000, M100\n" OUT4)
MANY(op_tfm, MATRICES "vtfm4.q C200, M000, C100\nvtfm3.t C210, M000, C110\nvtfm2.p C220, M000, C120\n" OUT4)
MANY(op_htfm, MATRICES "vhtfm4.q C200, M000, C100\nvhtfm3.t C210, M000, C110\nvhtfm2.p C220, M000, C120\n" OUT4)
MANY(op_mscl, MATRICES "vmscl.q M200, M000, S100\n" OUT4)

#define FPU(NAME, OP)                                                                                                     \
    static void NAME(uint32_t *to, const uint32_t *in) {                                                                  \
        for (int i = 0; i < 4; ++i)                                                                                       \
            __asm__ volatile("lwc1 $f4, 0(%1)\nlwc1 $f6, 16(%1)\nnop\n" OP "\nnop\nswc1 $f8, 0(%0)\n" ::                  \
                                 "r"(to + i), "r"(in + i) : "memory", "$f4", "$f6", "$f8");                               \
    }
FPU(fpu_add, "add.s $f8, $f4, $f6")
FPU(fpu_sub, "sub.s $f8, $f4, $f6")
FPU(fpu_mul, "mul.s $f8, $f4, $f6")
FPU(fpu_div, "div.s $f8, $f4, $f6")
FPU(fpu_sqrt, "sqrt.s $f8, $f4")
FPU(fpu_round, "round.w.s $f8, $f4")
FPU(fpu_trunc, "trunc.w.s $f8, $f4")
FPU(fpu_floor, "floor.w.s $f8, $f4")
FPU(fpu_ceil, "ceil.w.s $f8, $f4")
FPU(fpu_cvtw, "cvt.w.s $f8, $f4")
FPU(fpu_cvts, "cvt.s.w $f8, $f4")

typedef void (*Many)(uint32_t *, const uint32_t *);
static const struct {
    const char *name;
    Many run;
    int in, out, flush;  // flush: the floating point unit's flush-to-zero bit for it
    int few;             // a plain operation: an eighth of the cases in full
} kMany[] = {{"add", op_add, 8, 4, 0, 0},       {"sub", op_sub, 8, 4, 0, 0},       {"mul", op_mul, 8, 4, 0, 0},       {"div", op_div, 8, 4, 0, 0},
             {"scl", op_scl, 8, 4, 0, 0},       {"dot2", op_dot2, 8, 1, 0, 0},     {"dot3", op_dot3, 8, 1, 0, 0},     {"dot4", op_dot4, 8, 1, 0, 0},
             {"hdp2", op_hdp2, 8, 1, 0, 0},     {"hdp3", op_hdp3, 8, 1, 0, 0},     {"hdp4", op_hdp4, 8, 1, 0, 0},     {"crsp", op_crsp, 8, 3, 0, 0},
             {"crs", op_crs, 8, 3, 0, 0},       {"qmul", op_qmul, 8, 4, 0, 0},     {"det", op_det, 8, 1, 0, 0},       {"fad", op_fad, 8, 3, 0, 0},
             {"avg", op_avg, 8, 3, 0, 0},       {"min", op_min, 8, 4, 0, 1},       {"max", op_max, 8, 4, 0, 1},       {"sge", op_sge, 8, 4, 0, 1},
             {"slt", op_slt, 8, 4, 0, 1},       {"scmp", op_scmp, 8, 4, 0, 1},     {"sbn", op_sbn, 8, 4, 0, 1},       {"f2h", op_f2h, 8, 2, 0, 1},
             {"h2f", op_h2f, 8, 4, 0, 1},       {"bfy1", op_bfy, 8, 4, 0, 1},      {"bfy2", op_bfy2, 8, 4, 0, 1},     {"rot", op_rot, 8, 12, 0, 1},
             {"mmul4", op_mmul4, 32, 16, 0, 0}, {"mmul3", op_mmul3, 32, 16, 0, 0}, {"tfm", op_tfm, 32, 12, 0, 0},     {"htfm", op_htfm, 32, 12, 0, 0},
             {"mscl", op_mscl, 32, 16, 0, 0},   {"f.add", fpu_add, 8, 4, 0, 1},    {"f.sub", fpu_sub, 8, 4, 0, 1},    {"f.mul", fpu_mul, 8, 4, 0, 1},
             {"f.div", fpu_div, 8, 4, 0, 1},    {"f.sqrt", fpu_sqrt, 8, 4, 0, 1},  {"f.round", fpu_round, 8, 4, 0, 1}, {"f.trunc", fpu_trunc, 8, 4, 0, 1},
             {"f.floor", fpu_floor, 8, 4, 0, 1}, {"f.ceil", fpu_ceil, 8, 4, 0, 1}, {"f.cvtw", fpu_cvtw, 8, 4, 0, 1},  {"f.cvts", fpu_cvts, 8, 4, 0, 1},
             {"z.add", fpu_add, 8, 4, 1, 1},    {"z.sub", fpu_sub, 8, 4, 1, 1},    {"z.mul", fpu_mul, 8, 4, 1, 1},    {"z.div", fpu_div, 8, 4, 1, 1},
             {"z.sqrt", fpu_sqrt, 8, 4, 1, 1}};
enum { kManyCount = sizeof kMany / sizeof kMany[0] };

static uint32_t fcr31(void) {
    uint32_t v;
    __asm__ volatile("cfc1 %0, $31" : "=r"(v));
    return v;
}
static void set_fcr31(uint32_t v) { __asm__ volatile("ctc1 %0, $31\nnop\n" :: "r"(v)); }

static void many(int n) {
    static uint32_t in[32] __attribute__((aligned(16))), out[16] __attribute__((aligned(16)));
    const int outs = kMany[n].out;
    // The matrix forms have four times the numbers: a quarter of the cases.
    const uint32_t raw = kMany[n].in > 8 ? kRawCases / 4 : kMany[n].few ? kRawCases / 8 : kRawCases, sums = kMany[n].in > 8 ? kSumCases / 4 : kSumCases;
    char name[16];
    const uint32_t before = fcr31();
    snprintf(name, sizeof name, "m %s", kMany[n].name);
    section(name, kPlainWords, raw * kClasses * (uint32_t)outs, (uint32_t)kMany[n].in, (uint32_t)outs);
    set_fcr31(kMany[n].flush ? 0x01000000u : 0u);
    Rng r = {0x2468ACEu};
    uint32_t held = 0;
    for (int kind = 0; kind < kClasses; ++kind)
        for (uint32_t i = 0; i < raw; ++i) {
            make_case(&r, kind, in, kMany[n].in);
            kMany[n].run(out, in);
            for (int k = 0; k < outs; ++k) g_res[held++] = out[k];
            if (held > CHUNK - 16) put(g_res, held * 4), held = 0;
        }
    put(g_res, held * 4);
    progress(kMany[n].name, 1, 2);
    snprintf(name, sizeof name, "t %s", kMany[n].name);
    section(name, kPlainWords, sums / kSumBlock * kClasses, (uint32_t)kMany[n].in, (uint32_t)outs);
    held = 0;
    for (int kind = 0; kind < kClasses; ++kind)
        for (uint32_t i = 0; i < sums; i += kSumBlock) {
            uint32_t h = 0x811C9DC5u;
            for (uint32_t j = 0; j < kSumBlock; ++j) {
                make_case(&r, kind, in, kMany[n].in);
                kMany[n].run(out, in);
                for (int k = 0; k < outs; ++k) h = sum_word(h, out[k]);
            }
            g_res[held++] = h;
        }
    put(g_res, held * 4);
    set_fcr31(before);
}

// ---- The random numbers and the constants -----------------------------------------------------------------------------

static void state_out(uint32_t *to) {
    __asm__ volatile("mfvc $t0, $136\nsw $t0, 0(%0)\nmfvc $t0, $137\nsw $t0, 4(%0)\nmfvc $t0, $138\nsw $t0, 8(%0)\n"
                     "mfvc $t0, $139\nsw $t0, 12(%0)\nmfvc $t0, $140\nsw $t0, 16(%0)\nmfvc $t0, $141\nsw $t0, 20(%0)\n"
                     "mfvc $t0, $142\nsw $t0, 24(%0)\nmfvc $t0, $143\nsw $t0, 28(%0)\n" :: "r"(to) : "memory", "$8");
}
static void state_in(const uint32_t *from) {
    __asm__ volatile("lw $t0, 0(%0)\nmtvc $t0, $136\nlw $t0, 4(%0)\nmtvc $t0, $137\nlw $t0, 8(%0)\nmtvc $t0, $138\n"
                     "lw $t0, 12(%0)\nmtvc $t0, $139\nlw $t0, 16(%0)\nmtvc $t0, $140\nlw $t0, 20(%0)\nmtvc $t0, $141\n"
                     "lw $t0, 24(%0)\nmtvc $t0, $142\nlw $t0, 28(%0)\nmtvc $t0, $143\nvnop\nvnop\nvsync\n" :: "r"(from) : "memory", "$8");
}

static void draw_numbers(uint32_t *to, int kind) {
    switch (kind) {
    case 0: __asm__ volatile("vrndi.q C000\nsv.q C000, 0(%0)\n" :: "r"(to) : "memory"); break;
    case 1: __asm__ volatile("vrndf1.q C000\nsv.q C000, 0(%0)\n" :: "r"(to) : "memory"); break;
    case 2: __asm__ volatile("vrndf2.q C000\nsv.q C000, 0(%0)\n" :: "r"(to) : "memory"); break;
    case 3: __asm__ volatile("vzero.q C000\nvrndi.s S000\nsv.q C000, 0(%0)\n" :: "r"(to) : "memory"); break;
    default: __asm__ volatile("vzero.q C000\nvrndf1.t C000\nsv.q C000, 0(%0)\n" :: "r"(to) : "memory"); break;
    }
}

static void random_numbers(void) {
    static uint32_t row[4] __attribute__((aligned(16)));
    uint32_t state[8];
    Rng r = {0x13579BDu};
    // As the program found it, then seeded: the state after the seed; the numbers; the state after them.
    section("rnd seeds", kPlainWords, 128u * (8u + 5u * 16u + 8u), 5u, 4u);
    for (uint32_t i = 0; i < 128u; ++i) {
        const uint32_t seed = i < 32u ? 1u << i : i == 32u ? 0u : i == 33u ? 0x3F800000u : i == 34u ? 0xFFFFFFFFu : rng_mix(&r);
        row[0] = seed, row[1] = row[2] = row[3] = 0u;
        __asm__ volatile("lv.q C000, 0(%0)\nvrnds.s S000\nvnop\nvnop\nvsync\n" :: "r"(row));
        state_out(state);
        put(state, 32);
        for (int kind = 0; kind < 5; ++kind)
            for (int k = 0; k < 4; ++k) draw_numbers(row, kind), put(row, 16);
        state_out(state);
        put(state, 32);
    }
    // From states given bit by bit: what one number and the next make of each.
    section("rnd bits", kPlainWords, 320u * (8u + 4u + 8u + 4u + 8u), 256u, 0u);
    for (uint32_t i = 0; i < 320u; ++i) {
        for (int k = 0; k < 8; ++k) state[k] = i < 256u ? (i / 32u == (uint32_t)k ? 1u << (i % 32u) : 0u) : rng_mix(&r);
        state_in(state);
        state_out(state);
        put(state, 32);
        for (int k = 0; k < 2; ++k) {
            draw_numbers(row, 3);
            put(row, 16);
            state_out(state);
            put(state, 32);
        }
    }
    // A long run from one seed.
    row[0] = 12345u;
    __asm__ volatile("lv.q C000, 0(%0)\nvrnds.s S000\nvnop\nvnop\nvsync\n" :: "r"(row));
    section("rnd long", kPlainWords, 16384u, 12345u, 0u);
    for (uint32_t i = 0; i < 4096u; ++i) draw_numbers(row, 0), put(row, 16);
}

#define CONSTANT(N) \
    do { __asm__ volatile("vcst.s S000, " #N "\nsv.s S000, 0(%0)\n" :: "r"(row) : "memory"); put(row, 4); } while (0)
static void constants(void) {
    static uint32_t row[4] __attribute__((aligned(16)));
    section("constants", kPlainWords, 19u, 0u, 0u);
    CONSTANT(VFPU_HUGE); CONSTANT(VFPU_SQRT2); CONSTANT(VFPU_SQRT1_2); CONSTANT(VFPU_2_SQRTPI);
    CONSTANT(VFPU_2_PI); CONSTANT(VFPU_1_PI); CONSTANT(VFPU_PI_4); CONSTANT(VFPU_PI_2);
    CONSTANT(VFPU_PI); CONSTANT(VFPU_E); CONSTANT(VFPU_LOG2E); CONSTANT(VFPU_LOG10E);
    CONSTANT(VFPU_LN2); CONSTANT(VFPU_LN10); CONSTANT(VFPU_2PI); CONSTANT(VFPU_PI_6);
    CONSTANT(VFPU_LOG10TWO); CONSTANT(VFPU_LOG2TEN); CONSTANT(VFPU_SQRT3_2);
}

// What a thread starts with, the unit's own registers.
static uint32_t g_started[4];
static int started_thread(SceSize size, void *arg) {
    (void)size, (void)arg;
    g_started[0] = fcr31();
    sceKernelExitDeleteThread(0);
    return 0;
}

static void console(uint32_t first_fcr31) {
    uint32_t v[32];
    memset(v, 0, sizeof v);
    const SceUID thread = sceKernelCreateThread("started", started_thread, 0x20, 0x1000, PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU, NULL);
    if (thread >= 0) sceKernelStartThread(thread, 0, NULL), sceKernelDelayThread(20000);
    v[0] = (uint32_t)sceKernelDevkitVersion();
    v[1] = first_fcr31;
    v[2] = g_started[0];
    v[3] = (uint32_t)scePowerGetCpuClockFrequencyInt();
    __asm__ volatile("cfc1 $t0, $0\nsw $t0, 16(%0)\nmfvc $t0, $131\nsw $t0, 20(%0)\nmfvc $t0, $132\nsw $t0, 24(%0)\n"
                     "mfvc $t0, $135\nsw $t0, 28(%0)\n" :: "r"(v) : "memory", "$8");
    state_out(v + 8);
    section("console", kPlainWords, 32u, 0u, 0u);
    put(v, sizeof v);
}

static void wait_and_leave(void) {
    print("\n\n Press X to leave.\n");
    SceCtrlData pad;
    do {
        sceCtrlReadBufferPositive(&pad, 1);
        sceDisplayWaitVblankStart();
    } while ((pad.Buttons & PSP_CTRL_CROSS) == 0u);
    sceKernelExitGame();
}

int main(int argc, char **argv) {
    (void)argc;
    const uint32_t first = fcr31();
    pspDebugScreenInit();
    scePowerSetClockFrequency(333, 333, 166);
    sceCtrlSetSamplingCycle(0);
    print("\n D012 maths\n\n This records how the PSP calculates. It takes a few minutes.\n");
    char path[256] = "ms0:/PSP/GAME/D012MATH/results.gz";
    char *slash = argv != NULL && argv[0] != NULL ? strrchr(argv[0], '/') : NULL;
    if (slash != NULL && (size_t)(slash - argv[0]) < sizeof path - 16) {
        memcpy(path, argv[0], (size_t)(slash - argv[0]) + 1);
        strcpy(path + (slash - argv[0]) + 1, "results.gz");
    }
    g_out = gzopen(path, "wb6");
    if (g_out == NULL) {
        print("\n Could not make %s\n", path);
        wait_and_leave();
    }
    gzbuffer(g_out, 256 * 1024);
    const uint32_t head[2] = {FILE_VERSION, 0u};
    put(FILE_MAGIC, 8);
    put(head, 8);
    g_steps = 2u + kUnaryCount + kManyCount + kSweepCount;
    ++g_step;
    progress("console", 0, 1);
    console(first);
    constants();
    ++g_step;
    progress("random numbers", 0, 1);
    random_numbers();
    for (int i = 0; i < kUnaryCount && !g_bad; ++i) ++g_step, progress(kUnary[i].name, 0, 1), scatter(i);
    for (int i = 0; i < kManyCount && !g_bad; ++i) ++g_step, progress(kMany[i].name, 0, 1), many(i);
    for (int i = 0; i < kSweepCount && !g_bad; ++i) ++g_step, sweep(i);
    section("end", kPlainWords, 0u, 0u, 0u);
    if (gzclose(g_out) != Z_OK) g_bad = 1;
    pspDebugScreenSetXY(0, 6);
    if (g_bad) print("\n\n The file could not be written. Is the memory card full?            \n");
    else print("Done.%60s\n\n The results are in:\n %s\n\n Please send me that file.\n", "", path);
    wait_and_leave();
    return 0;
}
