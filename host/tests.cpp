// Host tests for pdgo foundations. Built with a normal C++17 compiler; uses
// int64/__int128 here only as test references, never in runtime/.
#include "../runtime/pd_fixed.h"
#include "../runtime/pd_parse.h"
#include "../runtime/pd_build.h"
#include "../runtime/pd_run.h"
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <cmath>

using namespace pd;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, ...) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: ", __FILE__, __LINE__); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

static uint64_t g_rng = 0x123456789abcdefULL;
static uint32_t rnd() {
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17;
    return (uint32_t)(g_rng >> 16);
}

template <int S>
static int32_t ref_mul(int32_t a, int32_t b) {
    __int128 p = (__int128)a * (__int128)b;
    __int128 q = p >> S;
    if (q > INT32_MAX) return INT32_MAX;
    if (q < INT32_MIN) return INT32_MIN;
    return (int32_t)q;
}

static void test_mul() {
    const int32_t edges[] = { 0, 1, -1, 2, -2, 0x7fffffff, static_cast<int32_t>(0x80000000u), 0x40000000,
                              static_cast<int32_t>(0xc0000000u),
                              0x00010000, static_cast<int32_t>(0xffff0000u), 0x0000ffff, -0x0000ffff,
                              0x10000000, -0x10000000, 0x00008000, -0x00008000, 32767, -32768, 65535, -65536 };
    const int n = (int)(sizeof(edges) / sizeof(edges[0]));
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) {
        int32_t a = edges[i], b = edges[j];
        CHECK(mul16(a, b) == ref_mul<16>(a, b), "mul16(%d,%d)=%d ref=%d", a, b, mul16(a, b), ref_mul<16>(a, b));
        CHECK(mul28(a, b) == ref_mul<28>(a, b), "mul28(%d,%d)=%d ref=%d", a, b, mul28(a, b), ref_mul<28>(a, b));
        CHECK(mul_shift<31>(a, b) == ref_mul<31>(a, b), "mul31(%d,%d)=%d ref=%d", a, b, mul_shift<31>(a, b), ref_mul<31>(a, b));
    }
    const int32_t small_factors[] = { -65537, -65536, -65535, -32769, -32768, -1, 0,
                                      1, 32767, 32768, 65534, 65535, 65536, 65537 };
    for (int i = 0; i < n; ++i) for (unsigned j = 0; j < sizeof(small_factors) / sizeof(small_factors[0]); ++j) {
        int32_t a = edges[i], b = small_factors[j];
        CHECK(mul16(a, b) == ref_mul<16>(a, b), "small mul16(%d,%d)=%d ref=%d", a, b, mul16(a, b), ref_mul<16>(a, b));
        CHECK(mul16(b, a) == ref_mul<16>(b, a), "small mul16(%d,%d)=%d ref=%d", b, a, mul16(b, a), ref_mul<16>(b, a));
    }
    for (int k = 0; k < 300000; ++k) {
        int32_t a = (int32_t)rnd(), b = (int32_t)rnd();
        if (k & 1) { a >>= (k % 20); b >>= (k % 17); }
        CHECK(mul16(a, b) == ref_mul<16>(a, b), "mul16(%d,%d)=%d ref=%d", a, b, mul16(a, b), ref_mul<16>(a, b));
        int32_t gain = (int32_t)(rnd() & 0xffffu);
        CHECK(mul16(a, gain) == ref_mul<16>(a, gain), "positive small mul16(%d,%d)=%d ref=%d", a, gain, mul16(a, gain), ref_mul<16>(a, gain));
        CHECK(mul28(a, b) == ref_mul<28>(a, b), "mul28(%d,%d)=%d ref=%d", a, b, mul28(a, b), ref_mul<28>(a, b));
        CHECK(mul_shift<31>(a, b) == ref_mul<31>(a, b), "mul31(%d,%d)=%d ref=%d", a, b, mul_shift<31>(a, b), ref_mul<31>(a, b));
    }
    // useful identities
    CHECK(mul16(65536, 65536) == 65536, "1.0*1.0");
    CHECK(mul16(0x40000000, 32768) == 0x20000000, "0.5 in Q3.28 times 0.5 Q16.16");
    CHECK(mul28(AIC_ONE, AIC_ONE) == AIC_ONE, "1.0*1.0 audio");
    CHECK(mul28(AIC_ONE, -AIC_ONE) == -AIC_ONE, "1.0*-1.0 audio");
    CHECK(mul16(65536, 2 * 65536) == 2 * 65536, "gain 2");
    CHECK(q31_from_aic(aic_from_q31(static_cast<int32_t>(0x80000000u))) == INT32_MIN, "q31 min round trip");
    CHECK(q31_from_aic(aic_from_q31(0x7fffffff)) == 0x7ffffff8, "q31 max round trip");
    CHECK(aic_from_q16(65536) == AIC_ONE, "q16 1.0 -> audio 1.0");
    CHECK(q31_from_aic(aic_from_q16(131072)) == INT32_MAX, "audio 2.0 saturates at unit full scale");
    CHECK(sat_add(INT32_MAX, 5) == INT32_MAX && sat_sub(INT32_MIN, 5) == INT32_MIN, "sat");
}

static void test_numbers() {
    int32_t v = 0;
    CHECK(pd_parse_number("440", 3, &v) && v == 440 * 65536, "440");
    CHECK(pd_parse_number("-12.5", 5, &v) && v == -(12 * 65536 + 32768), "-12.5 -> %d", v);
    CHECK(pd_parse_number("0.25", 4, &v) && v == 16384, "0.25 -> %d", v);
    CHECK(pd_parse_number(".5", 2, &v) && v == 32768, ".5 -> %d", v);
    CHECK(pd_parse_number("1e-3", 4, &v) && v >= 64 && v <= 67, "1e-3 -> %d", v);
    CHECK(!pd_parse_number("osc~", 4, &v), "symbol is not a number");
    CHECK(!pd_parse_number("1.2.3", 5, &v), "bad number");
    CHECK(!pd_parse_number("", 0, &v), "empty");
    CHECK(!pd_parse_number("-", 1, &v), "minus only");
}

static Document g_doc;

static void test_parse() {
    const char* src =
        "#N canvas 0 0 450 300 10;\n"
        "#X obj 100 50 osc~ 440;\n"
        "#X text 50 20 a comment;\n"
        "#X msg 100 80 0 5;\n"
        "#X floatatom 20 20 5 0 0 0 - - - 0;\n"
        "#N canvas 0 0 200 100 sub 0;\n"
        "#X obj 10 10 inlet~;\n"
        "#X obj 10 30 lop~ 800;\n"
        "#X obj 10 50 outlet~;\n"
        "#X connect 0 0 1 0;\n"
        "#X connect 1 0 2 0;\n"
        "#X restore 100 120 pd sub;\n"
        "#X obj 100 160 dac~;\n"
        "#X connect 0 0 1 0;\n"
        "#X connect 1 0 2 0;\n"
        "#X connect 2 0 3 0;\n"
        "#X connect 2 0 3 1;\n";
    PdError err;
    bool ok = pd_parse(src, (uint32_t)std::strlen(src), &g_doc, &err);
    CHECK(ok, "parse failed: %s", err.text);
    if (!ok) return;
    CHECK(g_doc.n_canvases == 2, "canvases=%u", g_doc.n_canvases);
    CHECK(g_doc.n_nodes == 8, "nodes=%u", g_doc.n_nodes);   // obj,msg,floatatom,subpatch,dac~ + 3 inner
    CHECK(g_doc.n_conns == 6, "conns=%u", g_doc.n_conns);
    CHECK(g_doc.canvases[0].n_nodes == 5, "root nodes=%u", g_doc.canvases[0].n_nodes);
    CHECK(g_doc.canvases[1].n_nodes == 3, "child nodes=%u", g_doc.canvases[1].n_nodes);
    // node 0: osc~ 440
    uint32_t n0 = pd_canvas_node(&g_doc, 0, 0);
    CHECK(g_doc.nodes[n0].kind == N_OBJ && g_doc.nodes[n0].natoms == 2, "osc node");
    Str cls = { g_doc.atoms[g_doc.nodes[n0].atom0].off, g_doc.atoms[g_doc.nodes[n0].atom0].len };
    CHECK(str_eq(g_doc.chars, cls, "osc~"), "class osc~");
    CHECK(g_doc.atoms[g_doc.nodes[n0].atom0 + 1].is_num && g_doc.atoms[g_doc.nodes[n0].atom0 + 1].num == 440 * 65536, "arg 440");
    // node 1 is the message box (text did not count)
    uint32_t n1 = pd_canvas_node(&g_doc, 0, 1);
    CHECK(g_doc.nodes[n1].kind == N_MSG && g_doc.nodes[n1].natoms == 2, "msg node kind=%u natoms=%u", g_doc.nodes[n1].kind, g_doc.nodes[n1].natoms);
    // local 0 obj, 1 msg, 2 floatatom, 3 subpatch, 4 dac~
    uint32_t n2 = pd_canvas_node(&g_doc, 0, 3);
    uint32_t n3 = pd_canvas_node(&g_doc, 0, 4);
    CHECK(g_doc.nodes[n2].kind == N_SUBPATCH && g_doc.nodes[n2].child_canvas == 1, "subpatch node");
    CHECK(g_doc.nodes[n3].kind == N_OBJ, "dac node");
    Str dac = { g_doc.atoms[g_doc.nodes[n3].atom0].off, g_doc.atoms[g_doc.nodes[n3].atom0].len };
    CHECK(str_eq(g_doc.chars, dac, "dac~"), "dac~");
}

// ---------------------------------------------------------------- build/run

static PdWork g_work;
static Program g_prog;
static int32_t g_state[4096];
static int32_t g_scratch[64 * 1024];
static int32_t g_ol[90000], g_or[90000];
static int32_t g_adc_l[128], g_adc_r[128];

static q16 qd(double v) { return (q16)(v * 65536.0 + (v >= 0 ? 0.5 : -0.5)); }

static bool build_text(const char* src, bool engine) {
    PdError err;
    if (!pd_parse(src, (uint32_t)std::strlen(src), &g_doc, &err)) return false;
    return pd_build(&g_doc, engine ? 1 : 0, &g_work, &g_prog, &err);
}

static const char* build_error(const char* src, bool engine) {
    static char msg[256];
    PdError err;
    msg[0] = 0;
    if (!pd_parse(src, (uint32_t)std::strlen(src), &g_doc, &err)) { std::strcpy(msg, err.text); return msg; }
    if (pd_build(&g_doc, engine ? 1 : 0, &g_work, &g_prog, &err)) return 0;
    std::strcpy(msg, err.text);
    return msg;
}

struct Rendered {
    double rms_l, rms_r, peak_l, peak_r;
    int zc_l, zc_r;           // rising zero crossings
    uint32_t frames, total;
};

static Rendered render_patch(uint32_t blocks, const PdInputs* in) {
    Rendered r;
    std::memset(&r, 0, sizeof(r));
    PdInputs dflt;
    std::memset(&dflt, 0, sizeof(dflt));
    const PdInputs& use = in ? *in : dflt;
    pd_reset(&g_prog, g_state);
    uint32_t fcap = g_prog.frames;
    uint32_t total = blocks * fcap;
    if (total > 90000) total = 90000;
    r.total = total;
    double sl = 0, sr = 0;
    for (uint32_t b = 0; b < total / fcap; ++b) {
        pd_run(&g_prog, g_state, g_scratch, &use, g_ol + b * fcap, g_or + b * fcap, fcap);
    }
    for (uint32_t i = 0; i < total; ++i) {
        double l = (double)g_ol[i] / 2147483648.0, rr = (double)g_or[i] / 2147483648.0;
        sl += l * l; sr += rr * rr;
        if (std::fabs(l) > r.peak_l) r.peak_l = std::fabs(l);
        if (std::fabs(rr) > r.peak_r) r.peak_r = std::fabs(rr);
        if (i > 0 && g_ol[i - 1] < 0 && g_ol[i] >= 0) r.zc_l++;
        if (i > 0 && g_or[i - 1] < 0 && g_or[i] >= 0) r.zc_r++;
    }
    r.rms_l = std::sqrt(sl / (double)total);
    r.rms_r = std::sqrt(sr / (double)total);
    r.frames = total;
    return r;
}

static bool near(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

static void test_sine() {
    CHECK(build_text(
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 osc~ 440;\n"
        "#X obj 20 50 *~ 0.5;\n"
        "#X obj 20 80 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 1 0 2 1;\n", false),
        "sine440 build");
    CHECK(g_prog.n_objs == 3 && g_prog.n_bufs == 2 && g_prog.n_state_words == 1, "sine440 program shape");
    Rendered r = render_patch(690, 0);
    CHECK(near(r.rms_l, 0.35355, 0.004), "sine440 rms %f", r.rms_l);
    CHECK(near(r.rms_r, 0.35355, 0.004), "sine440 right rms %f", r.rms_r);
    CHECK(near(r.peak_l, 0.5, 0.002), "sine440 peak %f", r.peak_l);
    double f = (double)r.zc_l * 44100.0 / (double)r.frames;
    CHECK(near(f, 440.0, 2.0), "sine440 freq %f", f);
}

static void test_subpatch_and_filter() {
    const char* src =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 40 40 osc~ 440;\n"
        "#N canvas 0 0 200 100 sub 0;\n"
        "#X obj 10 10 inlet~;\n"
        "#X obj 10 30 lop~ 800;\n"
        "#X obj 10 50 outlet~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n"
        "#X restore 40 80 pd sub;\n"
        "#X obj 40 110 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 1 0 2 1;\n";
    CHECK(build_text(src, false), "sub_lop build");
    Rendered r = render_patch(690, 0);
    // one-pole lowpass c = 1-exp(-2*pi*800/44100); gain at 440 Hz ~ 0.8764
    CHECK(near(r.peak_l, 0.8764, 0.01), "sub_lop peak %f", r.peak_l);
    CHECK(near((double)r.zc_l * 44100.0 / r.frames, 440.0, 2.0), "sub_lop freq");
    // hip~ 1000 on 100 Hz: gain ~ 0.0996
    const char* hip =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 30 osc~ 100;\n#X obj 20 60 hip~ 1000;\n#X obj 20 90 *~ 0.5;\n"
        "#X obj 20 120 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n";
    CHECK(build_text(hip, false), "hip build");
    r = render_patch(690, 0);
    CHECK(near(r.peak_l, 0.0498, 0.003), "hip1000 peak %f", r.peak_l);
    CHECK(g_prog.has_right == 0, "mono patch has no right channel");
}

static void test_knobs_and_control() {
    const char* src =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r k1;\n"
        "#X obj 20 45 * 440;\n"
        "#X obj 20 70 osc~;\n"
        "#X obj 20 100 *~ 0.5;\n"
        "#X obj 20 130 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n#X connect 3 0 4 0;\n";
    CHECK(build_text(src, false), "knob_osc build");
    CHECK(g_prog.n_vals == 3, "knob_osc vals %u", g_prog.n_vals);
    PdInputs in; std::memset(&in, 0, sizeof(in));
    in.knob[0] = qd(0.5);
    Rendered r = render_patch(690, &in);
    CHECK(near((double)r.zc_l * 44100.0 / r.frames, 220.0, 2.0), "knob 0.5 -> 220 Hz, got %f", (double)r.zc_l * 44100.0 / r.frames);
    CHECK(near(r.rms_l, 0.35355, 0.004), "knob_osc rms %f", r.rms_l);

    const char* banked =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r k16;\n#X obj 20 45 sig~;\n#X obj 20 70 *~ 0.5;\n#X obj 20 95 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n";
    CHECK(build_text(banked, false), "k16 receiver builds");
    in.knob[15] = qd(0.5);
    Rendered k16 = render_patch(1, &in);
    CHECK(near(k16.peak_l, 0.25, 0.001), "k16 reaches its own knob input, peak %f", k16.peak_l);

    const char* click =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r click16;\n#X obj 20 45 sig~;\n#X obj 20 70 *~ 0.5;\n#X obj 20 95 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n";
    CHECK(build_text(click, false), "click16 receiver builds");
    in.click[15] = 65536;
    Rendered clicked = render_patch(1, &in);
    CHECK(near(clicked.peak_l, 0.5, 0.001), "click16 pulse reaches its receiver");
    in.click[15] = 0;
    Rendered unclicked = render_patch(1, &in);
    CHECK(unclicked.peak_l == 0.0, "click16 is silent without a pulse");

    // r k1 -> + 0.5 -> * 440 -> osc~ : knob 0.5 gives 440 Hz
    const char* chain =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r k1;\n#X obj 20 40 + 0.5;\n#X obj 20 60 * 440;\n#X obj 20 80 osc~;\n"
        "#X obj 20 100 *~ 0.5;\n#X obj 20 120 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n"
        "#X connect 3 0 4 0;\n#X connect 4 0 5 0;\n";
    CHECK(build_text(chain, false), "control chain build");
    Rendered c = render_patch(690, &in);
    CHECK(near((double)c.zc_l * 44100.0 / c.frames, 440.0, 2.0), "control chain freq %f", (double)c.zc_l * 44100.0 / c.frames);

    // floatatom / line~ / *~ gain: k1 0.6 * 0.5 = 0.3
    const char* line =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r k1;\n#X obj 20 45 * 0.5;\n#X floatatom 20 65 5 0 0 0 - - - 0;\n"
        "#X obj 20 85 line~;\n#X obj 90 20 osc~ 220;\n#X obj 90 50 *~ 0;\n#X obj 90 110 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n#X connect 3 0 5 1;\n"
        "#X connect 4 0 5 0;\n#X connect 5 0 6 0;\n";
    CHECK(build_text(line, false), "line build");
    in.knob[0] = qd(0.6);
    Rendered l = render_patch(690, &in);
    CHECK(near(l.peak_l, 0.3, 0.004), "line gain peak %f", l.peak_l);
    CHECK(near((double)l.zc_l * 44100.0 / l.frames, 220.0, 2.0), "line osc freq");
}

static void test_indexed_receivers() {
    char source[256];
    for (int clicks = 0; clicks < 2; ++clicks) {
        for (int i = 0; i < 16; ++i) {
            std::snprintf(source, sizeof source,
                "#N canvas 0 0 300 200 10;\n"
                "#X obj 20 20 r %s%d;\n#X obj 20 45 sig~;\n#X obj 20 70 dac~;\n"
                "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n",
                clicks ? "click" : "k", i + 1);
            CHECK(build_text(source, false), "%s%d receiver builds", clicks ? "click" : "k", i + 1);
            PdInputs in;
            std::memset(&in, 0, sizeof in);
            if (clicks) in.click[i] = 65536;
            else in.knob[i] = 65536;
            Rendered r = render_patch(1, &in);
            CHECK(near(r.peak_l, 1.0, 0.001), "%s%d reaches its own input", clicks ? "click" : "k", i + 1);
        }
    }
}

static void test_mix_clip_noise_div() {
    const char* mix =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 30 osc~ 220;\n#X obj 120 30 osc~ 330;\n#X obj 20 70 +~;\n"
        "#X obj 20 100 /~ 2;\n#X obj 20 130 *~ 0.5;\n#X obj 20 160 dac~;\n"
        "#X connect 0 0 2 0;\n#X connect 1 0 2 1;\n#X connect 2 0 3 0;\n"
        "#X connect 3 0 4 0;\n#X connect 4 0 5 0;\n";
    CHECK(build_text(mix, false), "mix build");
    Rendered r = render_patch(690, 0);
    CHECK(near(r.rms_l, 0.25, 0.004), "mix_div rms %f", r.rms_l);
    CHECK(near(r.peak_l, 0.4765, 0.01), "mix_div peak %f", r.peak_l);   // 2 sin(275t) cos(55t) / 4
    CHECK(recip_q16(3 * 65536) == 21845, "recip 3: %d", recip_q16(3 * 65536));
    CHECK(recip_q16(2 * 65536) == 32768, "recip 2: %d", recip_q16(2 * 65536));
    CHECK(recip_q16(-4 * 65536) == -16384, "recip -4: %d", recip_q16(-4 * 65536));
    CHECK(recip_q16(65536) == 65536, "recip 1: %d", recip_q16(65536));
    CHECK(recip_q16(7 * 65536) == 9362, "recip 7: %d", recip_q16(7 * 65536));

    // clip~ -0.25 0.25 on a full-scale sine
    const char* clip =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 osc~ 200;\n#X obj 20 50 clip~ -0.25 0.25;\n#X obj 20 80 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n";
    CHECK(build_text(clip, false), "clip build");
    r = render_patch(690, 0);
    CHECK(near(r.peak_l, 0.25, 0.001), "clip peak %f", r.peak_l);
    CHECK(r.rms_l > 0.21 && r.rms_l < 0.26, "clip rms %f", r.rms_l);

    // noise~: not silent, inside [-1, 1), different blocks differ
    const char* noise =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 noise~;\n#X obj 20 50 dac~;\n#X connect 0 0 1 0;\n";
    CHECK(build_text(noise, false), "noise build");
    r = render_patch(10, 0);
    CHECK(r.peak_l > 0.3 && r.peak_l <= 1.0, "noise peak %f", r.peak_l);
    CHECK(r.rms_l > 0.2 && r.rms_l < 0.9, "noise rms %f", r.rms_l);
    CHECK(g_prog.n_objs == 2, "noise shape");
    pd_reset(&g_prog, g_state);
    PdInputs in; std::memset(&in, 0, sizeof(in));
    pd_run(&g_prog, g_state, g_scratch, &in, g_ol, g_or, 64);
    int32_t a0 = g_ol[0];
    pd_run(&g_prog, g_state, g_scratch, &in, g_ol, g_or, 64);
    CHECK(g_ol[0] != a0, "noise state advances");
}

static void test_engine_and_stereo() {
    const char* synth =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 notein;\n#X obj 20 45 mtof;\n#X obj 20 70 osc~;\n"
        "#X obj 20 100 *~ 0.5;\n#X obj 20 130 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n#X connect 3 0 4 0;\n";
    CHECK(build_text(synth, true), "engine synth build");
    CHECK(g_prog.is_engine == 1 && g_prog.frames == 128, "engine shape");
    PdInputs in; std::memset(&in, 0, sizeof(in));
    in.note = qd(69);
    Rendered r = render_patch(400, &in);
    CHECK(near(r.rms_l, 0.35355, 0.004), "engine A4 rms %f", r.rms_l);
    CHECK(near((double)r.zc_l * 88200.0 / r.frames, 440.0, 3.0), "engine A4 freq %f", (double)r.zc_l * 88200.0 / r.frames);
    in.note = qd(81);
    r = render_patch(400, &in);
    CHECK(near((double)r.zc_l * 88200.0 / r.frames, 880.0, 4.0), "engine A5 freq %f", (double)r.zc_l * 88200.0 / r.frames);
    in.pitch = qd(330); in.gate = qd(1); in.vel = qd(0.5);
    in.note = qd(0);
    const char* recv =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 r pitch;\n#X obj 20 45 * 1;\n#X obj 20 70 osc~;\n#X obj 20 100 *~ 0.5;\n#X obj 20 130 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n#X connect 3 0 4 0;\n";
    CHECK(build_text(recv, true), "recv pitch build");
    r = render_patch(400, &in);
    CHECK(near((double)r.zc_l * 88200.0 / r.frames, 330.0, 3.0), "r pitch freq %f", (double)r.zc_l * 88200.0 / r.frames);

    // stereo: left 220 Hz, right 440 Hz
    const char* st =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 osc~ 220;\n#X obj 20 45 *~ 0.25;\n"
        "#X obj 140 20 osc~ 440;\n#X obj 140 45 *~ 0.25;\n"
        "#X obj 60 90 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 2 0 3 0;\n#X connect 1 0 4 0;\n#X connect 3 0 4 1;\n";
    CHECK(build_text(st, false), "stereo build");
    r = render_patch(690, 0);
    double fl = (double)r.zc_l * 44100.0 / r.frames, fr = (double)r.zc_r * 44100.0 / r.frames;
    CHECK(near(fl, 220.0, 2.0), "stereo left %f", fl);
    CHECK(near(fr, 440.0, 3.0), "stereo right %f", fr);
    CHECK(near(r.peak_l, 0.25, 0.002) && near(r.peak_r, 0.25, 0.002), "stereo levels %f %f", r.peak_l, r.peak_r);

    // adc~ works in an effect and carries Q1.31 through *2 and back
    const char* adc =
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 adc~;\n#X obj 20 60 *~ 0.5;\n#X obj 120 60 *~ 0.5;\n#X obj 20 100 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 0 1 2 0;\n#X connect 1 0 3 0;\n#X connect 2 0 3 1;\n";
    CHECK(build_text(adc, false), "adc build");
    for (int i = 0; i < 64; ++i) {
        g_adc_l[i] = (i & 1) ? 0x40000000 : -0x40000000;   // +0.5 / -0.5 Q1.31
        g_adc_r[i] = -g_adc_l[i];
    }
    std::memset(&in, 0, sizeof(in));
    in.adc_l = g_adc_l; in.adc_r = g_adc_r;
    pd_reset(&g_prog, g_state);
    pd_run(&g_prog, g_state, g_scratch, &in, g_ol, g_or, 64);
    CHECK(near((double)g_ol[0] / 2147483648.0, -0.25, 1e-4) && near((double)g_ol[1] / 2147483648.0, 0.25, 1e-4), "adc->dac left %d %d", g_ol[0], g_ol[1]);
    CHECK(near((double)g_or[0] / 2147483648.0, 0.25, 1e-4) && near((double)g_or[1] / 2147483648.0, -0.25, 1e-4), "adc->dac right %d %d", g_or[0], g_or[1]);
}

static void test_errors() {
    const char* e;
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 frobnicate 1;\n#X obj 10 50 dac~;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "frobnicate") && std::strstr(e, "10,20"), "unknown object: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 r k1;\n#X obj 10 50 / 0;\n#X obj 10 80 osc~;\n#X obj 10 110 dac~;\n#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n", false);
    CHECK(e && std::strstr(e, "division by zero"), "div zero: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 r k1;\n#X obj 10 50 / ;\n#X obj 10 80 osc~;\n#X connect 0 0 1 1;\n#X connect 1 0 2 0;\n", false);
    CHECK(e && std::strstr(e, "constant"), "div by value: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 r foo;\n#X obj 10 50 osc~;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "not bound") && std::strstr(e, "foo"), "unbound receiver: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 r k17;\n#X obj 10 50 sig~;\n#X obj 10 80 dac~;\n#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n", false);
    CHECK(e && std::strstr(e, "not bound") && std::strstr(e, "k17"), "receiver limit: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 +~;\n#X obj 10 50 dac~;\n#X connect 0 0 0 1;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "signal loop"), "self loop: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 +~;\n#X obj 60 20 *~ 0.5;\n#X connect 0 0 1 0;\n#X connect 1 0 0 1;\n#X obj 10 50 dac~;\n#X connect 1 0 2 0;\n", false);
    CHECK(e && std::strstr(e, "signal loop"), "two-box loop: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 adc~;\n#X obj 10 50 dac~;\n#X connect 0 0 1 0;\n", true);
    CHECK(e && std::strstr(e, "engine"), "adc in engine: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 osc~ 440;\n#X obj 10 50 /~ ;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "/~"), "missing /~ divisor: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X obj 10 20 r k1;\n#X obj 10 50 osc~;\n#X obj 10 80 dac~;\n#X connect 0 0 2 0;\n", false);
    CHECK(e && std::strstr(e, "takes a signal") && std::strstr(e, "control"), "ctl into dac: %s", e ? e : "(built)");
    e = build_error("#N canvas 0 0 300 200 10;\n#X msg 10 20 hello;\n#X obj 10 50 osc~;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "one number"), "symbol message: %s", e ? e : "(built)");

    // GUI boxes and text are ignored; a patch with them still builds
    e = build_error(
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 10 10 bng 15 250 50 0 empty empty empty 17 7 0 10 -262144 -1 -1;\n"
        "#X obj 10 80 osc~ 440;\n#X obj 10 110 dac~;\n"
        "#X connect 1 0 2 0;\n", false);
    CHECK(!e, "GUI object should be ignored: %s", e ? e : "");
    CHECK(g_prog.n_objs == 2, "ignored GUI leaves 2 objects, got %u", g_prog.n_objs);
    e = build_error(
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 10 10 bng 15 250 50 0 empty empty empty 17 7 0 10 -262144 -1 -1;\n"
        "#X obj 10 80 osc~ 440;\n#X connect 0 0 1 0;\n", false);
    CHECK(e && std::strstr(e, "ignored"), "GUI as signal source: %s", e ? e : "(built)");

    // subpatch with nested subpatch (inlet~/outlet~ through two levels)
    e = build_error(
        "#N canvas 0 0 300 200 10;\n"
        "#X obj 20 20 osc~ 440;\n"
        "#N canvas 0 0 300 300 outer 0;\n"
        "#X obj 10 10 inlet~;\n"
        "#N canvas 0 0 200 100 inner 0;\n"
        "#X obj 10 10 inlet~;\n#X obj 10 30 outlet~;\n#X connect 0 0 1 0;\n"
        "#X restore 10 40 pd inner;\n"
        "#X obj 10 70 outlet~;\n#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n"
        "#X restore 20 60 pd outer;\n"
        "#X obj 20 100 *~ 0.5;\n#X obj 20 130 dac~;\n"
        "#X connect 0 0 1 0;\n#X connect 1 0 2 0;\n#X connect 2 0 3 0;\n", false);
    CHECK(!e, "nested subpatch build: %s", e ? e : "");
    Rendered r = render_patch(690, 0);
    CHECK(near(r.rms_l, 0.35355, 0.004), "nested subpatch rms %f", r.rms_l);
}

int main() {
    test_mul();
    test_numbers();
    test_parse();
    test_sine();
    test_subpatch_and_filter();
    test_knobs_and_control();
    test_indexed_receivers();
    test_mix_clip_noise_div();
    test_engine_and_stereo();
    test_errors();
    std::printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
