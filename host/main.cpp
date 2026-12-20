// pdgo host renderer: .pd -> WAV on the computer. Dev tool only: uses stdio,
// double and the C++ library, none of which are in runtime/ or in a pack.
#include "../runtime/pd_parse.h"
#include "../runtime/pd_build.h"
#include "../runtime/pd_run.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>

using namespace pd;

static Document g_doc;
static Program g_prog;
static PdWork g_work;
static char g_src[1 << 20];
static int32_t g_state[4096];
static int32_t g_scratch[64 * 1024];
static int32_t g_adc_l[128], g_adc_r[128];
static int32_t g_out_l[128], g_out_r[128];

static q16 from_double(double v) {
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (q16)(v * 65536.0 + (v < 0 ? -0.5 : 0.5));
}

static void put16(FILE* f, unsigned v) { std::fputc((int)(v & 0xff), f); std::fputc((int)((v >> 8) & 0xff), f); }
static void put32(FILE* f, unsigned v) { put16(f, v & 0xffff); put16(f, (v >> 16) & 0xffff); }

static bool write_wav(const char* path, const int16_t* l, const int16_t* r, uint32_t n, uint32_t rate) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    uint32_t data = n * 4u;
    std::fwrite("RIFF", 1, 4, f); put32(f, 36u + data); std::fwrite("WAVE", 1, 4, f);
    std::fwrite("fmt ", 1, 4, f); put32(f, 16u); put16(f, 1); put16(f, 2);
    put32(f, rate); put32(f, rate * 4u); put16(f, 4); put16(f, 16);
    std::fwrite("data", 1, 4, f); put32(f, data);
    for (uint32_t i = 0; i < n; ++i) { put16(f, (uint16_t)l[i]); put16(f, (uint16_t)r[i]); }
    std::fclose(f);
    return true;
}

static void usage() {
    std::printf(
        "usage: pdgo-host PATCH.pd --out FILE.wav [options]\n"
        "  --engine          build as a level 9 engine (88.2 kHz, 128-frame blocks)\n"
        "  --blocks N        blocks to render (default 690, about one second)\n"
        "  --knob 1..16 V    value for r k1 .. r k16 (default 0)\n"
        "  --click 1..16     pulse r click1 .. r click16 in the first block\n"
        "  --pitch HZ        value for r pitch (default 440)\n"
        "  --gate 0|1        value for r gate (default 1)\n"
        "  --vel V           value for r vel (default 1)\n"
        "  --note N          value for notein / r note (default 69)\n"
        "  --adc-hz HZ       feed adc~ a sine at HZ (level --adc-level, default 0.5)\n"
        "  --adc-level V     adc~ sine level 0..1\n");
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 2; }
    const char* patch = 0;
    const char* out = 0;
    bool engine = false;
    uint32_t blocks = 690;
    PdInputs in;
    std::memset(&in, 0, sizeof(in));
    in.pitch = from_double(440.0); in.gate = from_double(1.0);
    in.vel = from_double(1.0); in.note = from_double(69.0);
    double adc_hz = 0.0, adc_level = 0.5;
    int click = 0;

    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        if (a[0] != '-') { if (!patch) patch = a; else { usage(); return 2; } continue; }
        const char* v = (i + 1 < argc) ? argv[i + 1] : 0;
        if (!std::strcmp(a, "--engine")) { engine = true; continue; }
        if (!v) { usage(); return 2; }
        if (!std::strcmp(a, "--out")) { out = v; ++i; }
        else if (!std::strcmp(a, "--blocks")) { blocks = (uint32_t)std::strtoul(v, 0, 10); ++i; }
        else if (!std::strcmp(a, "--knob")) {
            int k = std::atoi(v); ++i;
            if (k < 1 || k > 16 || i + 1 >= argc) { usage(); return 2; }
            in.knob[k - 1] = from_double(std::atof(argv[++i]));
        }
        else if (!std::strcmp(a, "--click")) {
            click = std::atoi(v); ++i;
            if (click < 1 || click > 16) { usage(); return 2; }
        }
        else if (!std::strcmp(a, "--pitch")) { in.pitch = from_double(std::atof(v)); ++i; }
        else if (!std::strcmp(a, "--gate")) { in.gate = from_double(std::atof(v)); ++i; }
        else if (!std::strcmp(a, "--vel")) { in.vel = from_double(std::atof(v)); ++i; }
        else if (!std::strcmp(a, "--note")) { in.note = from_double(std::atof(v)); ++i; }
        else if (!std::strcmp(a, "--adc-hz")) { adc_hz = std::atof(v); ++i; }
        else if (!std::strcmp(a, "--adc-level")) { adc_level = std::atof(v); ++i; }
        else { usage(); return 2; }
    }
    if (!patch || !out) { usage(); return 2; }

    FILE* f = std::fopen(patch, "rb");
    if (!f) { std::printf("cannot open %s\n", patch); return 1; }
    size_t n = std::fread(g_src, 1, sizeof(g_src), f);
    std::fclose(f);

    PdError err;
    if (!pd_parse(g_src, (uint32_t)n, &g_doc, &err)) {
        std::printf("parse error: %s\n", err.text);
        return 1;
    }
    if (!pd_build(&g_doc, engine ? 1 : 0, &g_work, &g_prog, &err)) {
        std::printf("%s error: %s\n", engine ? "engine build" : "effect build", err.text);
        return 1;
    }
    uint32_t rate = engine ? 88200u : 44100u;
    uint32_t frame_cap = g_prog.frames;
    if (pd_scratch_bytes(&g_prog) > sizeof(g_scratch)) { std::printf("patch too big for host scratch\n"); return 1; }
    if (pd_instance_bytes(&g_prog) > sizeof(g_state)) { std::printf("patch too big for host state\n"); return 1; }
    pd_reset(&g_prog, g_state);

    uint32_t total = blocks * frame_cap;
    std::vector<int16_t> wl(total), wr(total);
    double phase = 0.0, step = 2.0 * 3.14159265358979323846 * adc_hz / (double)rate;
    double suml = 0.0, peak = 0.0;
    for (uint32_t b = 0; b < blocks; ++b) {
        if (click > 0) in.click[click - 1] = b == 0 ? 65536 : 0;
        if (adc_hz > 0.0) {
            for (uint32_t i = 0; i < frame_cap; ++i) {
                double s = std::sin(phase) * adc_level;
                phase += step;
                int32_t q = (int32_t)(s * 2147483647.0);
                g_adc_l[i] = q; g_adc_r[i] = q;
            }
            in.adc_l = g_adc_l; in.adc_r = g_adc_r;
        }
        pd_run(&g_prog, g_state, g_scratch, &in, g_out_l, g_out_r, frame_cap);
        for (uint32_t i = 0; i < frame_cap; ++i) {
            int32_t a = g_out_l[i] >> 16, c = g_out_r[i] >> 16;
            wl[b * frame_cap + i] = (int16_t)a;
            wr[b * frame_cap + i] = (int16_t)c;
            double d = (double)a / 32768.0;
            suml += d * d;
            if (std::fabs(d) > peak) peak = std::fabs(d);
        }
    }
    if (!write_wav(out, wl.data(), wr.data(), total, rate)) { std::printf("cannot write %s\n", out); return 1; }
    double rms = std::sqrt(suml / (double)total);
    std::printf("%s: %u objs, %u values, %u buffers, %u state words; wrote %s (%u frames at %u Hz)\n",
                engine ? "engine" : "effect", g_prog.n_objs, g_prog.n_vals, g_prog.n_bufs,
                g_prog.n_state_words, out, total, rate);
    std::printf("left RMS %.5f (%.1f dBFS), peak %.5f\n", rms, rms > 0 ? 20.0 * std::log10(rms) : -200.0, peak);
    return 0;
}
