// Host-side glue test for pack/pdgo.cpp: stubs the base's helpers, drives the
// frame/input/process functions the way the unit would, and compares the audio
// with the runtime run directly on the same patches. 32-bit build (the card
// header checks sizeof(void*) == 4); the Blackfin cross-compile is the other
// check. Not part of the pack: the recipe names only pdgo.cpp and pdgo_card.s.

#include "build_r6e_card.h"
#include "../runtime/pd_parse.h"
#include "../runtime/pd_build.h"
#include "../runtime/pd_run.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int u32;
typedef int s32;

static int failures = 0;
static int checks = 0;

static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}



// ---------------------------------------------------------------- the card (a dummy: pdgo.cpp only uses its address)

extern "C" const Op1fCard op1f_card_pdgo = { 0x44524143u, 64u, 9u, 1u, "pdgo", 0, 0, 0, 0, 0, 0u, 0, 3u };

// The pack's own functions, as the card names them (OP1F_NAMED is empty on the
// host, so the C names are the symbols).
extern "C" void pdgo_frame(const Op1fFrame* now);
extern "C" int pdgo_input(const Op1fInput* e);
extern "C" void pdgo_shown(unsigned where, unsigned how);
extern "C" void pdgo_process(const Op1fEffectBlock* now);
extern "C" void pdgo_render(const Op1fVoiceBlock* now);

// ---------------------------------------------------------------- the base's helpers, stubbed

struct FakeFile {
    const char* name;
    const char* text;
    int err;                                             // 0: read text; else op1f_read's negative code
};

static FakeFile files[96];
static int n_files;
static int list_err;                                    // non-zero: op1f_list answers it
static bool mem_ready;

static unsigned char memory_block[2758064] __attribute__((aligned(16)));

static char logs[96][256];
static int n_logs;
static int log_level[96];

static struct {
    char text[64];
    int x, y, scale;
    unsigned colour;
} drawn[128];
static int n_drawn;

static struct {
    int x, y, w, h;
    unsigned colour;
} boxes[64];
static int n_boxes;

static void clear_logs() { n_logs = 0; }
static void clear_draw() { n_drawn = 0; n_boxes = 0; }

static bool has_log(const char* needle, int level) {
    for (int i = 0; i < n_logs; ++i)
        if ((level < 0 || log_level[i] == level) && strstr(logs[i], needle)) return true;
    return false;
}

static int count_log(const char* needle, int level) {
    int n = 0;
    for (int i = 0; i < n_logs; ++i)
        if ((level < 0 || log_level[i] == level) && strstr(logs[i], needle)) ++n;
    return n;
}

static bool has_text(const char* needle) {
    for (int i = 0; i < n_drawn; ++i)
        if (strstr(drawn[i].text, needle)) return true;
    return false;
}

static bool has_box(int x, int y, int w, int h) {
    for (int i = 0; i < n_boxes; ++i)
        if (boxes[i].x == x && boxes[i].y == y && boxes[i].w == w && boxes[i].h == h) return true;
    return false;
}

static void add_file(const char* name, const char* text) {
    files[n_files].name = name;
    files[n_files].text = text;
    files[n_files].err = 0;
    ++n_files;
}

static void add_file_err(const char* name, int err) {
    files[n_files].name = name;
    files[n_files].text = 0;
    files[n_files].err = err;
    ++n_files;
}

static void set_files_to_70() {
    static char names[70][16];
    n_files = 0;
    list_err = 0;
    for (int i = 0; i < 70; ++i) {
        names[i][0] = 'f';
        names[i][1] = (char)('0' + (i / 10) % 10);
        names[i][2] = (char)('0' + i % 10);
        names[i][3] = '.';
        names[i][4] = 'p';
        names[i][5] = 'd';
        names[i][6] = 0;
        add_file(names[i], "x");
    }
}

extern "C" void* op1f_memory(const Op1fCard* card, unsigned ask) {
    if (card != &op1f_card_pdgo || ask != 1u) return 0;
    return mem_ready ? (void*)memory_block : 0;
}

extern "C" int op1f_list(const Op1fCard* card, unsigned folder, char* names, unsigned room) {
    if (card != &op1f_card_pdgo || folder != 0u) return -4;   // OP1F_NO_FOLDER
    if (list_err) return list_err;
    unsigned at = 0;
    int count = 0;
    for (int i = 0; i < n_files; ++i) {
        const char* n = files[i].name;
        if (n[0] == '.') continue;                            // as the base leaves dotfiles out
        unsigned len = (unsigned)strlen(n);
        if (len > 39u || at + len + 1u > room) continue;
        memcpy(names + at, n, len + 1u);
        at += len + 1u;
        ++count;
    }
    return count;
}

extern "C" int op1f_read(const Op1fCard* card, unsigned folder, const char* name, void* buffer, unsigned room) {
    if (card != &op1f_card_pdgo || folder != 0u) return -4;
    for (int i = 0; i < n_files; ++i) {
        if (strcmp(files[i].name, name) != 0) continue;
        if (files[i].err) return files[i].err;
        unsigned len = (unsigned)strlen(files[i].text);
        if (len > room) return -2;                            // OP1F_TOO_LARGE
        memcpy(buffer, files[i].text, len);
        return (int)len;
    }
    return -1;                                                // OP1F_NO_FILE
}

extern "C" void op1f_log(int level, const char* file, int line, const char* format, ...) {
    (void)file;
    (void)line;
    if (n_logs >= 96) return;
    va_list ap;
    va_start(ap, format);
    vsnprintf(logs[n_logs], sizeof(logs[n_logs]), format, ap);
    va_end(ap);
    log_level[n_logs] = level;
    ++n_logs;
}

extern "C" void op1f_paint_box(void* canvas, int x, int y, int w, int h, unsigned colour) {
    (void)canvas;
    if (n_boxes >= 64) return;
    boxes[n_boxes].x = x; boxes[n_boxes].y = y; boxes[n_boxes].w = w; boxes[n_boxes].h = h;
    boxes[n_boxes].colour = colour;
    ++n_boxes;
}

extern "C" int op1f_paint_text(void* canvas, int x, int y, const char* text, unsigned colour, int scale) {
    (void)canvas;
    if (n_drawn < 128) {
        unsigned i = 0;
        while (text[i] && i + 1u < sizeof(drawn[n_drawn].text)) { drawn[n_drawn].text[i] = text[i]; ++i; }
        drawn[n_drawn].text[i] = 0;
        drawn[n_drawn].x = x;
        drawn[n_drawn].y = y;
        drawn[n_drawn].scale = scale;
        drawn[n_drawn].colour = colour;
        ++n_drawn;
    }
    int n = (int)strlen(text);
    return (6 * n - 1) * scale;
}

// ---------------------------------------------------------------- the patches and the runtime reference

static const char SINE440[] = R"PD(#N canvas 0 0 300 200 10;
#X text 20 10 440 Hz sine at -6 dBFS;
#X obj 40 40 osc~ 440;
#X obj 40 70 *~ 0.5;
#X obj 40 100 dac~;
#X connect 0 0 1 0;
#X connect 1 0 2 0;
#X connect 1 0 2 1;
)PD";

static const char KNOB_OSC[] = R"PD(#N canvas 0 0 300 200 10;
#X text 20 10 k1 (0..1) scales the frequency up to 440 Hz;
#X obj 20 20 r k1;
#X obj 20 45 * 440;
#X obj 20 70 osc~;
#X obj 20 100 *~ 0.5;
#X obj 20 130 dac~;
#X connect 0 0 1 0;
#X connect 1 0 2 0;
#X connect 2 0 3 0;
#X connect 3 0 4 0;
#X connect 3 0 4 1;
)PD";

static const char EXTRA_KNOB[] = R"PD(#N canvas 0 0 300 200 10;
#X obj 20 20 r k16;
#X obj 20 50 sig~;
#X obj 20 80 *~ 0.5;
#X obj 20 110 dac~;
#X connect 0 0 1 0;
#X connect 1 0 2 0;
#X connect 2 0 3 0;
)PD";

static const char CLICK16[] = R"PD(#N canvas 0 0 300 200 10;
#X obj 20 20 r click16;
#X obj 20 50 sig~;
#X obj 20 80 *~ 0.5;
#X obj 20 110 dac~;
#X connect 0 0 1 0;
#X connect 1 0 2 0;
#X connect 2 0 3 0;
)PD";

static const char CLICK8[] = R"PD(#N canvas 0 0 300 200 10;
#X obj 20 20 r click8;
#X obj 20 50 sig~;
#X obj 20 80 *~ 0.5;
#X obj 20 110 dac~;
#X connect 0 0 1 0;
#X connect 1 0 2 0;
#X connect 2 0 3 0;
)PD";

static const char ADC_PASS[] = R"PD(#N canvas 0 0 300 200 10;
#X text 20 10 stereo adc~ passthrough at half level;
#X obj 20 20 adc~;
#X obj 20 60 *~ 0.5;
#X obj 120 60 *~ 0.5;
#X obj 20 100 dac~;
#X connect 0 0 1 0;
#X connect 0 1 2 0;
#X connect 1 0 3 0;
#X connect 2 0 3 1;
)PD";

static const char BAD_PARSE[] = R"PD(this is not a Pure Data file
and it has no canvas line
)PD";

static const char BAD_BUILD[] = R"PD(#N canvas 0 0 300 200 10;
#X obj 20 20 frobnicate~ 3;
#X obj 20 60 dac~;
#X connect 0 0 1 0;
)PD";

struct Ref {
    pd::Document doc;
    pd::PdWork work;
    pd::Program prog;
    int32_t state[256];
    int32_t scratch[16768];
};

static Ref ref1, ref2;

static pd::Document engine_doc;
static pd::PdWork engine_work;
static pd::Program engine_prog;
static int32_t engine_state[256];
static int32_t engine_scratch[33280];
static int32_t engine_left[128], engine_right[128];
static int32_t engine_voice[33802] __attribute__((aligned(16)));
static int32_t engine_out[256];

static bool ref_make(Ref& r, const char* src) {
    pd::PdError err;
    pd::err_clear(&err);
    if (!pd::pd_parse(src, (u32)strlen(src), &r.doc, &err)) {
        printf("reference parse failed: %s\n", err.text);
        return false;
    }
    if (!pd::pd_build(&r.doc, 0, &r.work, &r.prog, &err)) {
        printf("reference build failed: %s\n", err.text);
        return false;
    }
    pd::pd_reset(&r.prog, r.state);
    return true;
}

static void ref_run(Ref& r, const int32_t* knob, const int32_t* in_l, const int32_t* in_r,
                    int32_t* out_l, int32_t* out_r) {
    pd::PdInputs in;
    memset(&in, 0, sizeof in);
    for (int i = 0; i < 8; ++i) in.knob[i] = knob[i];
    in.pitch = 0; in.gate = 0; in.vel = 0; in.note = 0;
    in.adc_l = in_l;
    in.adc_r = in_r;
    pd::pd_run(&r.prog, r.state, r.scratch, &in, out_l, out_r, 64u);
}

// ---------------------------------------------------------------- driving the pack

struct TestPlace {
    u32 gen;
    int32_t words[256];
};
static_assert(sizeof(TestPlace) == 1028, "the effect state's layout");

static int frame_no;
static bool page_up;

static void frame_step(u32 disk) {
    Op1fFrame f;
    f.bytes = 40; f.frame = (unsigned)++frame_no; f.ms = (unsigned)frame_no * 16u;
    f.mode = 0; f.screen = 0; f.shift = 0; f.popup = 0;
    f.page = page_up ? &op1f_card_pdgo : 0;
    f.disk = disk;
    f.canvas = page_up ? (void*)0x1234 : 0;
    pdgo_frame(&f);
}

static int key_event(u32 what, u32 key, bool mine, int turn, bool shift = false) {
    Op1fInput e;
    e.bytes = 40; e.what = what; e.key = key; e.turn = turn;
    e.mode = 0; e.screen = 0; e.shift = shift ? 1u : 0u; e.mine = mine ? 1u : 0u;
    e.record = 0; e.thread = OP1F_KEY_THREAD;
    return pdgo_input(&e);
}

static void press_blue(int n) {
    for (int i = 0; i < n; ++i) check(key_event(OP1F_DOWN, 6u, true, 0) == 1, "T1 advances the patch selection");
    frame_step(0u);
}

static void press_second() {
    check(key_event(OP1F_DOWN_SHIFT, 6u, true, 0, true) == 1, "Shift+T1 loads the selected patch");
    frame_step(0u);
}

static void process_block(TestPlace* ps, const int* values, int32_t* l, int32_t* r, u32 fresh, u32 on) {
    Op1fEffectBlock b;
    b.bytes = 44; b.place = 0; b.frames = 64;
    b.left = l; b.right = r; b.values = values;
    b.on = on; b.fresh = fresh; b.period = 0; b.playing = 0; b.state = ps;
    pdgo_process(&b);
}

static void compare(const char* what, const int32_t* a_l, const int32_t* a_r,
                    const int32_t* b_l, const int32_t* b_r) {
    for (int i = 0; i < 64; ++i) {
        if (a_l[i] != b_l[i] || a_r[i] != b_r[i]) {
            ++checks;
            ++failures;
            printf("FAIL: %s at frame %d: pack %d/%d, reference %d/%d\n", what, i, a_l[i], a_r[i], b_l[i], b_r[i]);
            return;
        }
    }
    ++checks;
}

static void setup_folder() {
    n_files = 0;
    list_err = 0;
    add_file("notes.txt", "not a patch");
    add_file("sine440.pd", SINE440);
    add_file("bad_parse.pd", BAD_PARSE);
    add_file("bad_build.pd", BAD_BUILD);
    add_file("knob_osc.pd", KNOB_OSC);
    add_file("adc_pass.pd", ADC_PASS);
    add_file("UPPER.PD", SINE440);
    add_file_err("missing.pd", -1);
    add_file_err("huge.pd", -2);
}

// ---------------------------------------------------------------- the test

int main() {
    // ---- 1: waiting for the memory, presses dropped, then the first file loads
    setup_folder();
    mem_ready = false;
    page_up = true;
    pdgo_shown(5u, (unsigned)OP1F_SHOWN_UP);
    clear_draw();
    frame_step(0u);
    check(has_text("pdgo: waiting for working memory..."), "the page says it is waiting for memory");
    check(key_event(OP1F_DOWN, 61u, true, 0) == 1, "a press before the memory is taken");
    for (int i = 0; i < 119; ++i) frame_step(0u);
    clear_draw();
    frame_step(0u);
    check(has_text("pdgo: no working memory from the base"), "after the wait the page says there is no memory");
    check(has_log("no working memory", 1), "the wait is logged once as an error");
    check(count_log("no working memory", 1) == 1, "the wait is logged only once");

    clear_logs();
    mem_ready = true;
    clear_draw();
    frame_step(0u);
    check(has_log("working memory ready", 3), "the memory is logged when it arrives");
    check(has_log("loaded sine440.pd", 3), "the first .pd file is loaded at the start");
    check(has_text("pdgo: 8 .pd files"), "the page counts the .pd files, not the other files");
    check(has_text("playing: sine440.pd"), "the page says what is playing");
    check(has_box(14, 39, 452, 18), "the selected row is boxed");
    check(has_box(14, 39, 4, 18), "the selected row has its ochre bar");
    check(has_text("sine440.pd"), "the first row shows the first .pd file");
    check(has_text("adc_pass.pd"), "the fifth row shows the fifth .pd file");
    check(has_text("T1 next"), "the footer says how to pick and load");

    // ---- 2: the audio matches the runtime on the same patch, block by block
    TestPlace place1;
    memset(&place1, 0, sizeof place1);
    int32_t pack_l[64], pack_r[64], ref_l[64], ref_r[64];
    int32_t knob8[8] = { 32768, 32768, 32768, 32768, 0, 0, 0, 0 };
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    check(ref_make(ref1, SINE440), "the reference builds sine440.pd");
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("sine440.pd block 1", pack_l, pack_r, ref_l, ref_r);

    // ---- 2a: the same patch renders through the level-9 engine voice path
    pd::PdError engine_err;
    pd::err_clear(&engine_err);
    check(pd::pd_parse(SINE440, (u32)strlen(SINE440), &engine_doc, &engine_err), "the engine reference parses sine440.pd");
    check(pd::pd_build(&engine_doc, 1, &engine_work, &engine_prog, &engine_err), "the engine reference builds sine440.pd");
    pd::pd_reset(&engine_prog, engine_state);
    pd::PdInputs engine_in;
    memset(&engine_in, 0, sizeof engine_in);
    engine_in.pitch = 440 << 16;
    engine_in.gate = 65536;
    engine_in.vel = 65536;
    engine_in.note = 69 << 16;
    pd::pd_run(&engine_prog, engine_state, engine_scratch, &engine_in, engine_left, engine_right, 128u);

    memset(engine_voice, 0, sizeof engine_voice);
    for (int i = 0; i < 256; ++i) engine_out[i] = 123;
    const int engine_values[8] = { 32768, 32768, 32768, 32768, 32768, 32768, 32768, 32768 };
    Op1fVoiceBlock voice;
    memset(&voice, 0, sizeof voice);
    voice.bytes = 52; voice.frames = 128; voice.rate = 88200;
    voice.out = engine_out; voice.values = engine_values;
    voice.step = 21426141u; voice.velocity = (int)0x7f000000u;
    voice.events = OP1F_VOICE_FRESH | OP1F_VOICE_BEGINS;
    voice.state = engine_voice;
    pdgo_render(&voice);
    bool engine_matches = true;
    bool engine_nonzero = false;
    for (int i = 0; i < 128; ++i) {
        if (engine_out[i * 2] != engine_left[i] || engine_out[i * 2 + 1] != engine_right[i]) engine_matches = false;
        if (engine_out[i * 2] != 0 || engine_out[i * 2 + 1] != 0) engine_nonzero = true;
    }
    check(engine_matches, "the engine writes interleaved stereo matching the runtime");
    check(engine_nonzero, "the engine produces audio for sine440.pd");
    voice.bytes = 51;
    for (int i = 0; i < 256; ++i) engine_out[i] = 123;
    pdgo_render(&voice);
    bool short_block_silent = true;
    for (int i = 0; i < 256; ++i) if (engine_out[i] != 0) short_block_silent = false;
    check(short_block_silent, "a short engine block is silenced");

    // ---- 3: input mapping
    check(key_event(OP1F_DOWN, 61u, false, 0) == 0, "a knob press is left alone while the page is not shown");
    check(key_event(OP1F_TURN, 0u, true, 1024) == 0, "a knob turn is left to the unit");
    check(key_event(OP1F_DOWN, 8u, true, 0) == 0, "T3 is left to the unit");
    check(key_event(OP1F_DOWN, 63u, true, 0) == 1, "a knob press is suppressed while the page is up");
    check(key_event(OP1F_DOWN, 54u, true, 0) == 1, "a knob click is taken while the page is up");
    check(key_event(OP1F_UP, 61u, false, 0) == 1, "an up is taken");
    check(key_event(OP1F_DOWN, 61u, true, 0) == 1, "a knob press is taken while the page is up");
    check(key_event(OP1F_DOWN, 6u, true, 0) == 1, "T1 selects the next patch");
    check(key_event(OP1F_DOWN, 0u, true, 0) == 0, "key 0 is left to the unit");
    check(key_event(OP1F_TURN, 0u, true, 1024, true) == 0, "knob turns are left to the unit");

    // ---- 4: a failed load keeps the old patch playing, state and all
    clear_draw();
    frame_step(0u);                                       // selection moved to bad_parse.pd
    check(has_box(14, 59, 452, 18), "the second row is selected");
    check(has_text("playing: sine440.pd"), "a selection change does not load by itself");
    press_second();                                       // load bad_parse.pd: it fails
    check(has_log("bad_parse.pd", 2), "a parse failure is logged as a warning");
    check(has_text("bad_parse.pd"), "the error names the file");
    check(has_text("line 1"), "the parse error has its line number");
    check(has_text("playing: sine440.pd"), "the old patch is still playing");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("sine440.pd after a failed load", pack_l, pack_r, ref_l, ref_r);

    // ---- 5: picking another file and loading it; the runtime and the values
    clear_draw();
    press_blue(2);                                        // bad_build.pd then knob_osc.pd
    check(!has_text("line 1"), "moving the selection clears the old error");
    check(has_box(14, 79, 452, 18), "the selection moved to knob_osc.pd");
    press_second();
    check(has_log("loaded knob_osc.pd", 3), "knob_osc.pd loads");
    check(has_text("playing: knob_osc.pd"), "the page says knob_osc.pd plays");
    check(ref_make(ref1, KNOB_OSC), "the reference builds knob_osc.pd");
    int32_t knob_quarter[8] = { 16384, 0, 0, 0, 0, 0, 0, 0 };
    process_block(&place1, knob_quarter, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob_quarter, 0, 0, ref_l, ref_r);
    compare("knob_osc.pd at k1 = 0.25", pack_l, pack_r, ref_l, ref_r);

    // values are held to 0..65535
    int32_t wild[8] = { -5, 999999, 32768, 123, 0, 0, 0, 0 };
    int32_t held8[8] = { 0, 65535, 32768, 123, 0, 0, 0, 0 };
    process_block(&place1, wild, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, held8, 0, 0, ref_l, ref_r);
    compare("the values held to 0..65535", pack_l, pack_r, ref_l, ref_r);

    // fresh starts the runtime again
    pd::pd_reset(&ref1.prog, ref1.state);
    process_block(&place1, knob_quarter, pack_l, pack_r, 1u, 1u);
    ref_run(ref1, knob_quarter, 0, 0, ref_l, ref_r);
    compare("fresh resets the patch", pack_l, pack_r, ref_l, ref_r);

    // ---- 6: a second place has its own state
    TestPlace place2;
    memset(&place2, 0, sizeof place2);
    check(ref_make(ref2, KNOB_OSC), "the second reference builds knob_osc.pd");
    int32_t pack2_l[64], pack2_r[64], ref2_l[64], ref2_r[64];
    process_block(&place2, knob_quarter, pack2_l, pack2_r, 0u, 1u);
    ref_run(ref2, knob_quarter, 0, 0, ref2_l, ref2_r);
    compare("the second place's first block", pack2_l, pack2_r, ref2_l, ref2_r);
    process_block(&place1, knob_quarter, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob_quarter, 0, 0, ref_l, ref_r);
    compare("the first place continues after the second", pack_l, pack_r, ref_l, ref_r);
    process_block(&place2, knob_quarter, pack2_l, pack2_r, 0u, 1u);
    ref_run(ref2, knob_quarter, 0, 0, ref2_l, ref2_r);
    compare("the second place's second block", pack2_l, pack2_r, ref2_l, ref2_r);

    // ---- 7: adc~ into dac~, in place
    press_blue(1);                                        // adc_pass.pd
    press_second();
    check(has_log("loaded adc_pass.pd", 3), "adc_pass.pd loads");
    check(ref_make(ref1, ADC_PASS), "the reference builds adc_pass.pd");
    int32_t in_l[64], in_r[64];
    for (int i = 0; i < 64; ++i) {
        in_l[i] = (int32_t)(i * 1234567 - 40000000);
        in_r[i] = (int32_t)(-i * 7654321 + 30000000);
        pack_l[i] = in_l[i];
        pack_r[i] = in_r[i];
    }
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, in_l, in_r, ref_l, ref_r);
    compare("adc~ to dac~ in place", pack_l, pack_r, ref_l, ref_r);

    // ---- 8: an upper-case .pd name
    press_blue(1);                                        // UPPER.PD
    press_second();
    check(has_log("loaded UPPER.PD", 3), "UPPER.PD loads");
    check(has_text("playing: UPPER.PD"), "the page shows the upper-case name");
    check(ref_make(ref1, SINE440), "the reference builds the upper-case file's patch");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("UPPER.PD plays sine440.pd's patch", pack_l, pack_r, ref_l, ref_r);

    // ---- 9: read failures keep the old patch playing
    press_blue(1);                                        // missing.pd
    press_second();
    check(has_log("cannot read missing.pd: -1", 2), "a missing file is reported");
    check(has_text("missing.pd: no such file"), "the page shows the read error");
    press_blue(1);                                        // huge.pd
    press_second();
    check(has_log("cannot read huge.pd: -2", 2), "a file over the room is reported");
    check(has_text("huge.pd: file is too large"), "the page shows the too-large error");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("UPPER.PD continues after the read errors", pack_l, pack_r, ref_l, ref_r);

    // ---- 10: both presses in one frame: advance, then load the new selection
    check(key_event(OP1F_DOWN, 6u, true, 0) == 1, "T1 down for the same frame");
    check(key_event(OP1F_DOWN_SHIFT, 6u, true, 0, true) == 1, "Shift+T1 down for the same frame");
    clear_draw();
    frame_step(0u);                                       // wraps to 0, then loads sine440.pd
    check(has_log("loaded sine440.pd", 3), "the advance comes before the load");
    check(has_text("playing: sine440.pd"), "the new selection is what loaded");
    check(ref_make(ref1, SINE440), "the reference builds sine440.pd again");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("sine440.pd after a same-frame pick and load", pack_l, pack_r, ref_l, ref_r);

    // ---- 10a: only the eight SDK controls and their clicks reach engine patches
    setup_folder();
    add_file("extra_knob.pd", EXTRA_KNOB);
    add_file("click8.pd", CLICK8);
    add_file("click16.pd", CLICK16);
    page_up = false;
    pdgo_shown(0u, 0u);
    frame_step(1u);
    page_up = true;
    pdgo_shown(5u, (unsigned)OP1F_SHOWN_UP);
    frame_step(0u);

    press_blue(8);                                       // extra_knob.pd
    press_second();
    memset(engine_voice, 0, sizeof engine_voice);
    voice.bytes = 52; voice.frames = 128; voice.rate = 88200;
    voice.out = engine_out; voice.values = engine_values;
    voice.step = 21426141u; voice.velocity = (int)0x7f000000u;
    voice.events = OP1F_VOICE_FRESH | OP1F_VOICE_BEGINS;
    voice.state = engine_voice;
    pdgo_render(&voice);
    check(engine_out[0] == 0, "an unmapped k16 receiver is zero");
    check(key_event(OP1F_DOWN, 0u, true, 0) == 0, "key 0 does not activate a control bank");
    check(key_event(OP1F_TURN, 3u, true, 1024, true) == 0, "Shift+knob turns are left to the unit");

    press_blue(1);                                       // click8.pd
    press_second();
    memset(engine_voice, 0, sizeof engine_voice);
    voice.events = OP1F_VOICE_FRESH | OP1F_VOICE_BEGINS;
    pdgo_render(&voice);
    check(engine_out[0] == 0, "click8 is silent before a knob click");
    check(key_event(OP1F_DOWN_SHIFT, 57u, true, 0, true) == 1, "Shift+red click is taken");
    voice.events = 0;
    pdgo_render(&voice);
    check(engine_out[0] == 1073741824, "Shift+red click maps to click8");
    pdgo_render(&voice);
    check(engine_out[0] == 0, "click8 pulse is consumed after one block");

    press_blue(1);                                       // click16.pd
    press_second();
    memset(engine_voice, 0, sizeof engine_voice);
    voice.events = OP1F_VOICE_FRESH | OP1F_VOICE_BEGINS;
    pdgo_render(&voice);
    check(engine_out[0] == 0, "click16 remains zero before a click");
    check(key_event(OP1F_DOWN_SHIFT, 57u, true, 0, true) == 1, "Shift+red click remains available");
    voice.events = 0;
    pdgo_render(&voice);
    check(engine_out[0] == 0, "Shift+red click does not trigger click16");

    press_blue(1);                                       // sine440.pd
    press_second();
    check(ref_make(ref1, SINE440), "the runtime reference resets after restoring sine440.pd");

    // ---- 11: disk mode closes, the folder is read again; the loaded file stays
    n_files = 0;
    add_file("knob_osc.pd", KNOB_OSC);
    add_file("adc_pass.pd", ADC_PASS);
    add_file("sine440.pd", SINE440);
    add_file("new.pd", KNOB_OSC);
    page_up = false;
    pdgo_shown(0u, 0u);
    frame_step(1u);                                       // disk open
    page_up = true;
    pdgo_shown(5u, (unsigned)OP1F_SHOWN_UP);
    clear_draw();
    frame_step(0u);                                       // disk closed: list again
    check(has_text("pdgo: 4 .pd files"), "the page counts the folder after the disk mode");
    check(has_text("playing: sine440.pd"), "the loaded patch stays through the disk mode");
    check(has_box(14, 79, 452, 18), "the loaded sine440.pd is selected in the new list");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("the patch continues after the disk mode", pack_l, pack_r, ref_l, ref_r);

    // ---- 12: a folder that cannot be listed
    list_err = -6;
    page_up = false;
    pdgo_shown(0u, 0u);
    frame_step(1u);
    page_up = true;
    pdgo_shown(5u, (unsigned)OP1F_SHOWN_UP);
    clear_draw();
    frame_step(0u);
    check(has_text("pdgo: the folder cannot be listed"), "a failed list is shown on the page");
    check(has_log("cannot be listed", 2), "a failed list is logged");
    memset(pack_l, 0, sizeof pack_l);
    memset(pack_r, 0, sizeof pack_r);
    process_block(&place1, knob8, pack_l, pack_r, 0u, 1u);
    ref_run(ref1, knob8, 0, 0, ref_l, ref_r);
    compare("the patch continues after a failed list", pack_l, pack_r, ref_l, ref_r);
    list_err = 0;

    // ---- 13: more than 64 .pd files: the first 64 are listed and counted
    set_files_to_70();
    page_up = false;
    pdgo_shown(0u, 0u);
    frame_step(1u);
    page_up = true;
    pdgo_shown(5u, (unsigned)OP1F_SHOWN_UP);
    clear_logs();
    clear_draw();
    frame_step(0u);
    check(has_text("pdgo: 64 of 70 .pd files"), "the page says 64 of 70");
    check(has_log("only the first 64", 2), "the truncation is logged");

    // ---- 14: the audio thread leaves the buffers alone when it must
    int32_t safe_l[64], safe_r[64];
    for (int i = 0; i < 64; ++i) { safe_l[i] = i + 1; safe_r[i] = -i - 1; }
    int32_t copy_l[64], copy_r[64];
    memcpy(copy_l, safe_l, sizeof copy_l);
    memcpy(copy_r, safe_r, sizeof copy_r);
    process_block(&place1, knob8, safe_l, safe_r, 0u, 0u);     // off
    check(memcmp(safe_l, copy_l, sizeof safe_l) == 0 && memcmp(safe_r, copy_r, sizeof safe_r) == 0, "off leaves the sound dry");
    Op1fEffectBlock b;
    b.bytes = 43; b.place = 0; b.frames = 64; b.left = safe_l; b.right = safe_r; b.values = knob8;
    b.on = 1; b.fresh = 0; b.period = 0; b.playing = 0; b.state = &place1;
    pdgo_process(&b);
    check(memcmp(safe_l, copy_l, sizeof safe_l) == 0, "a short block leaves the sound dry");
    b.bytes = 44; b.state = 0;
    pdgo_process(&b);
    check(memcmp(safe_l, copy_l, sizeof safe_l) == 0, "no state leaves the sound dry");
    b.state = &place1; b.values = 0;
    pdgo_process(&b);
    check(memcmp(safe_l, copy_l, sizeof safe_l) == 0, "no values leaves the sound dry");
    mem_ready = false;
    b.values = knob8;
    pdgo_process(&b);
    check(memcmp(safe_l, copy_l, sizeof safe_l) == 0, "no memory leaves the sound dry");
    mem_ready = true;

    printf("%d checks, %d failure(s)\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
