// pdgo: plays raw Pure Data ".pd" files dropped into its folder, as an effect
// and a synth engine in the unit's own lists (OS 1.7.3, base level 9). No converter:
// the unit reads, parses, builds and runs the patch itself.
// Pack structure and fixed-point arithmetic draw from sf2go; see ../NOTICE.md.
//
// Pack behavior:
//   `pdgo` in the unit's synth-engine list (shift and T1) and effect lists
//   (shift and T3), among the unit's own by name. The effect stands on
//   `punch`: a sound saved with it keeps punch's name and four knobs, switched
//   off, and plays dry on a unit without the pack.
//   The folder `pdgo` (user/pf/pdgo on the unit's disk, shown in disk mode) is
//   where .pd files are copied. T3 shows its page: T1 picks the next file;
//   Shift+T1 loads it. The eight engine parameters supply k1..k8. Knob clicks
//   pulse click1..click4; Shift+knob clicks pulse click5..click8.
//   If nothing is loaded yet, the first .pd file found is loaded at start.
//   A failed load keeps the previous patch playing and shows its error on the
//   page in red for two lines (38 characters a line at scale 2).
//
// How it hangs together:
//   One memory ask (ASK_MEM, about 2.36 MiB) holds the parser's Document,
//   the builder's PdWork, the text buffer, two Program slots (each with its
//   own scratch buffer and generation word), the found names and one error
//   buffer. The frame function lists the folder when the memory arrives and
//   when disk mode closes, handles T1 presses, and loads a file:
//   op1f_read into text, pd_parse, pd_build into the inactive slot, then flips
//   the active slot. The audio thread only reads the active slot and runs the
//   built Program block by block with pd_run, in place on the left and right
//   buffers (adc~ reads the incoming sound, dac~ writes the outgoing one).
//   Each place's effect state (1028 bytes: a generation word and 256 state
//   words) is reset when its generation differs from the active program's or
//   when the base says fresh.
//
// On the audio thread `process` allocates nothing, writes no line, calls only
// op1f_memory of the base's helpers and the runtime, divides nothing and
// multiplies nothing in 64 bits. The runtime and this file have no floating
// point, no division or remainder operator, and no static constructors.

#include "build_r6e_card.h"
#include "../runtime/pd_parse.h"
#include "../runtime/pd_build.h"
#include "../runtime/pd_run.h"
#include "../runtime/pd_tables.h"

typedef unsigned int u32;
typedef int s32;

enum {
    ASK_EFFECT = 0, ASK_MEM = 1, ASK_ENGINE = 2,
    FOLDER = 0,
    BLOCK_LEVEL_8 = 44, BLOCK_LEVEL_9 = 52, FRAME_LEVEL_4 = 40, INPUT_LEVEL_2 = 36,
    EFFECT_FRAMES = 64,
    ENGINE_FRAMES = 128,
    STATE_WORDS = 256,
    STATE_BYTES = 4 + STATE_WORDS * 4,
    NAMES_MOST = 64,
    NAME_ROOM = OP1F_FILE_NAME,
    TEXT_ROOM = pd::PD_MAX_CHARS,
    SCRATCH_WORDS = (pd::PD_MAX_BUFS + 2) * EFFECT_FRAMES + pd::PD_MAX_VALS,
    ENGINE_SCRATCH_WORDS = (pd::PD_MAX_BUFS + 2) * ENGINE_FRAMES + pd::PD_MAX_VALS,
    ENGINE_VOICE_BYTES = 135208,
    MEM_BYTES = 2758064,
    WAIT_SHOWN_FRAMES = 120,
    SAY_MOST = 16,
    PRESS0 = 61, CLICK0 = 54, KNOBS = 4, KEY_T1 = 6,
    ROWS = 5,
    ROW_FIRST_Y = 42, ROW_STEP = 20, ROW_SCALE = 2,
    ROW_X = 22, ROW_BOX_X = 14, ROW_BOX_Y_OFF = 3, ROW_BOX_W = 452, ROW_BOX_H = 18,
    ROW_NAME_CHARS = 38,
    STATUS_X = 16, STATUS_Y = 28,
    ERROR_Y1 = 150, ERROR_Y2 = 168, ERROR_CHARS = 38, ERROR_SCALE = 2,
    LOADED_Y = 152,
    OFF_Y = 184, OFF_SCALE = 2,
    FOOTER_Y = 206, MIDDLE = 240
};

static_assert(SCRATCH_WORDS * 4 == 67072, "scratch holds 258 buffers and 256 control values at 64 frames");
static_assert(ENGINE_SCRATCH_WORDS * 4 == 133120, "scratch holds 258 buffers and 256 control values at 128 frames");
static_assert(pd::PD_MAX_OBJS * 2 <= STATE_WORDS, "256 state words cover the most objects and their state");
static_assert(sizeof(pd::Program) == 7952, "the runtime's Program layout the recipe's memory was counted for");

#if defined(__GNUC__)
#define PDGO_BARRIER() __asm__ __volatile__("" ::: "memory")
#else
#define PDGO_BARRIER() ((void)0)
#endif

// The inactive slot's Program is written, its generation word stored, then
// the barrier, then the active word published: the audio thread reads only
// the active slot.
struct PdgoSlot {
    pd::Program prog;
    int32_t scratch[SCRATCH_WORDS];
    pd::Program engine_prog;
    int32_t engine_scratch[ENGINE_SCRATCH_WORDS];
    volatile u32 gen;
    volatile u32 engine_ready;
};

struct PdgoMem {
    pd::Document doc;
    pd::PdWork work;
    char text[TEXT_ROOM];
    PdgoSlot slot[2];
    char names[NAMES_MOST * NAME_ROOM];
    pd::PdError err;
};
static_assert(sizeof(PdgoMem) == MEM_BYTES, "the recipe's memory ask matches this layout");

struct PdgoVoice {
    u32 gen;
    u32 gate;
    int32_t words[STATE_WORDS];
    int32_t scratch[ENGINE_SCRATCH_WORDS];
    int32_t left[ENGINE_FRAMES];
    int32_t right[ENGINE_FRAMES];
    u32 click_seen[8];
};
static_assert(sizeof(PdgoVoice) == ENGINE_VOICE_BYTES, "the engine's per-voice memory matches its ask");

// One place's effect state: the generation it was last reset for and 256
// state words (the runtime's most: 128 objects, two words each).
struct PlaceState {
    u32 gen;
    int32_t words[STATE_WORDS];
};
static_assert(sizeof(PlaceState) == STATE_BYTES, "state_bytes in the recipe is a generation and 256 words");

// The pack's own card, written by tools/pack_build.py from its recipe.
extern "C" const Op1fCard op1f_card_pdgo OP1F_NAMED("op1f_card_pdgo");

// ---------------------------------------------------------------- shared words

// Written by the input function, read by the frame function.
static volatile u32 pick_ticks;                         // T1 presses: select the next .pd file
static volatile u32 load_ticks;                         // Shift+T1 presses: load the selected file
static volatile u32 click_ticks[8];
// Written by `shown`, read by the frame function.
static volatile u32 shown_where, shown_how;
// Written by the frame function, read by the audio thread: 0 none, 1 slot 0, 2 slot 1.
static volatile u32 g_active;
static PdgoMem* volatile g_mem;

static const char LOG_FILE[] = "op1f/pdgo.cpp";

// The field palette's ochre, grey, red, light grey, dark grey and light blue.
static const u32 OCHRE = OP1F_COLOUR(0x8a, 0x65, 0x3c);
static const u32 GREY = OP1F_COLOUR(0xa2, 0xa4, 0xa6);
static const u32 RED = OP1F_COLOUR(0xe5, 0x28, 0x17);
static const u32 LIGHT_GREY = OP1F_COLOUR(0xcd, 0xd0, 0xc2);
static const u32 DARK_GREY = OP1F_COLOUR(0x37, 0x3d, 0x42);
static const u32 LIGHT_BLUE = OP1F_COLOUR(0x4c, 0x7d, 0xa8);

// The frame function's own.
static struct {
    u32 listed;                                          // the names were read at least once
    s32 list_code;                                       // op1f_list's answer at the last look (negative on failure)
    u32 count;                                           // .pd files kept, at most NAMES_MOST
    u32 total;                                           // .pd files found in all
    u32 sel;                                             // selected entry
    u32 has_active;                                      // a program is loaded and active
    u32 active_slot;                                     // 0 or 1
    u32 engine_unavailable;                              // the loaded patch did not build in engine mode
    u32 gen;                                             // the last generation handed out
    u32 seen_pick, seen_load;                            // ticks consumed
    u32 was_disk, disk;                                  // the disk mode was open last frame / is open now
    u32 mem_ready, mem_said;
    u32 mem_wait;                                        // frames waited for the memory ask
    char loaded[NAME_ROOM];                              // name of the loaded file
    char error[240];                                     // last load error as shown on the page
    u32 has_error;
} ui;

static struct { u32 said, lines; } page_said;

// ---------------------------------------------------------------- text helpers

static u32 text_len(const char* s) {
    u32 n = 0;
    while (s[n]) ++n;
    return n;
}

static bool same_str(const char* a, const char* b) {
    u32 i = 0;
    while (a[i] && a[i] == b[i]) ++i;
    return a[i] == b[i];
}

static void copy_str(char* dst, u32 room, const char* src) {
    u32 i = 0;
    while (src[i] && i + 1u < room) { dst[i] = src[i]; ++i; }
    dst[i] = 0;
}

// Append `text` to out[0..at), holding the end at room - 1.
static u32 put_text(char* out, u32 at, u32 room, const char* text) {
    while (*text && at + 1u < room) out[at++] = *text++;
    out[at] = 0;
    return at;
}

// Append a whole number in decimal by repeated subtraction: no division.
static u32 put_num(char* out, u32 at, u32 room, u32 n) {
    char digits[12];
    u32 k = 0;
    do {
        u32 tens = 0;
        while (n >= 10u) { n -= 10u; ++tens; }
        digits[k++] = (char)('0' + n);
        n = tens;
    } while (n != 0u && k < (u32)sizeof(digits));
    while (k > 0u && at + 1u < room) out[at++] = digits[--k];
    out[at] = 0;
    return at;
}

static void paint_centred(void* canvas, int middle, int y, const char* text, u32 colour, int scale) {
    int characters = 0;
    while (text[characters]) ++characters;
    int wide = (6 * characters - 1) * scale;
    op1f_paint_text(canvas, middle - (wide >> 1), y, text, colour, scale);
}

// ---------------------------------------------------------------- input and shown

// Offered every key and knob event by the base, on the thread that handles keys.
extern "C" int pdgo_input(const Op1fInput* e) OP1F_NAMED("pdgo_input");
extern "C" int pdgo_input(const Op1fInput* e) {
    if (e->bytes < (u32)INPUT_LEVEL_2) return 0;
    if (e->what == (u32)OP1F_UP) return 1;             // the up of a key whose down this pack took
    if (!e->mine) return 0;                            // only while our page is shown
    if (e->what == (u32)OP1F_DOWN || e->what == (u32)OP1F_DOWN_SHIFT) {
        if (e->key == (u32)KEY_T1) {
            if (e->what == (u32)OP1F_DOWN_SHIFT || e->shift) ++load_ticks;
            else ++pick_ticks;
            return 1;
        }
        if (e->key >= (u32)PRESS0 && e->key < (u32)(PRESS0 + KNOBS)) return 1;
        if (e->key >= (u32)CLICK0 && e->key < (u32)(CLICK0 + KNOBS)) {
            u32 knob = e->key - (u32)CLICK0;
            u32 bank = e->shift ? 4u : 0u;
            ++click_ticks[bank + knob];
            return 1;
        }
        return 0;
    }
    return 0;
}

// Told when our page comes onto the screen or leaves it: two words only.
extern "C" void pdgo_shown(unsigned where, unsigned how) OP1F_NAMED("pdgo_shown");
extern "C" void pdgo_shown(unsigned where, unsigned how) {
    shown_where = (u32)where;
    shown_how = (u32)how;
}

static void say_page(u32 how, u32 where) {
    u32 up = how & (u32)OP1F_SHOWN_UP, off = how & (u32)OP1F_SHOWN_OFF;
    u32 said = up ? (up | off | ((where & 31u) << 4)) : 0u;
    if (said == page_said.said) return;
    page_said.said = said;
    if (++page_said.lines > (u32)SAY_MOST) return;
    if (up) op1f_log(3, LOG_FILE, __LINE__, "pdgo: its page is on the screen for place %u, switched %s", where, off ? "off" : "on");
    else op1f_log(3, LOG_FILE, __LINE__, "pdgo: its page is no longer on the screen");
}

// ---------------------------------------------------------------- the audio thread

static inline pd::q16 clamp_q16(int v) {
    if (v < 0) return 0;
    if (v > 65535) return 65535;
    return (pd::q16)v;
}

// Called once a block per place that plays pdgo. Works on the two buffers in
// place: adc~ reads the incoming sound, dac~ writes what comes out.
extern "C" void pdgo_process(const Op1fEffectBlock* now) OP1F_NAMED("pdgo_process");
extern "C" void pdgo_process(const Op1fEffectBlock* now) {
    if (now->bytes < (u32)BLOCK_LEVEL_8) return;
    if (now->state == 0 || now->on == 0u || now->left == 0 || now->right == 0 || now->values == 0) return;
    u32 a = g_active;
    PDGO_BARRIER();
    if (a == 0u || a > 2u) return;
    PdgoMem* m = (PdgoMem*)op1f_memory(&op1f_card_pdgo, (unsigned)ASK_MEM);
    if (m == 0) return;
    PdgoSlot* s = &m->slot[a - 1u];
    const pd::Program* p = &s->prog;
    if (!p->ok) return;
    u32 frames = now->frames;
    if (frames > (u32)EFFECT_FRAMES) frames = (u32)EFFECT_FRAMES;
    if (frames == 0u) return;

    PlaceState* ps = (PlaceState*)now->state;
    u32 g = s->gen;
    if (now->fresh || ps->gen != g) {                   // made anew, or a newly loaded patch
        pd::pd_reset(p, ps->words);
        ps->gen = g;
    }

    pd::PdInputs in;
    const int* v = now->values;
    for (u32 i = 0; i < 4u; ++i) in.knob[i] = clamp_q16(v[i]);
    for (u32 i = 4; i < 16u; ++i) in.knob[i] = 0;
    for (u32 i = 0; i < 16u; ++i) in.click[i] = 0;
    in.pitch = 0; in.gate = 0; in.vel = 0; in.note = 0;
    in.adc_l = (const int32_t*)now->left;
    in.adc_r = (const int32_t*)now->right;
    pd::pd_run(p, ps->words, s->scratch, &in, (int32_t*)now->left, (int32_t*)now->right, frames);
}

static void engine_silence(const Op1fVoiceBlock* now) {
    if (now == 0 || now->out == 0) return;
    u32 samples = now->frames * 2u;
    for (u32 i = 0; i < samples; ++i) now->out[i] = 0;
}

static pd::q16 step_to_pitch(u32 step) {
    u32 whole = step >> 16;
    u32 fraction = step & 0xffffu;
    if (whole >= 24347u) return 0x7fffffff;
    u32 hz = whole * 88200u + fraction + ((fraction * 22664u) >> 16);
    return (pd::q16)hz;
}

static pd::q16 pitch_to_note(pd::q16 pitch) {
    if (pitch <= pd::PD_MTOF[0]) return 0;
    if (pitch >= pd::PD_MTOF[127]) return 127 << 16;
    u32 low = 0, high = 127;
    while (high - low > 1u) {
        u32 mid = (low + high) >> 1;
        if (pitch >= pd::PD_MTOF[mid]) low = mid;
        else high = mid;
    }
    u32 lo_hz = (u32)pd::PD_MTOF[low];
    u32 span = (u32)(pd::PD_MTOF[high] - pd::PD_MTOF[low]);
    u32 rem = (u32)pitch - lo_hz;
    u32 fraction = 0;
    for (u32 bit = 0; bit < 16u; ++bit) {
        fraction <<= 1;
        if (rem >= span - rem) {
            rem -= span - rem;
            fraction |= 1u;
        } else {
            rem <<= 1;
        }
    }
    return (pd::q16)((low << 16) | fraction);
}

// Called once per block for each sounding voice. This path uses no base
// helpers; the display thread publishes the memory pointer and active slot.
extern "C" void pdgo_render(const Op1fVoiceBlock* now) OP1F_NAMED("pdgo_render");
extern "C" void pdgo_render(const Op1fVoiceBlock* now) {
    if (now == 0 || now->bytes < (u32)BLOCK_LEVEL_9 || now->out == 0 ||
        now->state == 0 || now->values == 0 || now->frames > (u32)ENGINE_FRAMES) {
        engine_silence(now);
        return;
    }
    PdgoMem* m = g_mem;
    u32 a = g_active;
    PDGO_BARRIER();
    if (m == 0 || a == 0u || a > 2u) {
        engine_silence(now);
        return;
    }
    PdgoSlot* s = &m->slot[a - 1u];
    const pd::Program* p = &s->engine_prog;
    if (!s->engine_ready || !p->ok || !p->is_engine) {
        engine_silence(now);
        return;
    }

    PdgoVoice* v = (PdgoVoice*)now->state;
    u32 gen = s->gen;
    if (v->gen != gen || (now->events & (u32)OP1F_VOICE_FRESH)) {
        pd::pd_reset(p, v->words);
        v->gen = gen;
        v->gate = 0;
        for (u32 i = 0; i < 8u; ++i) v->click_seen[i] = click_ticks[i];
    }

    u32 begins = now->events & (u32)OP1F_VOICE_BEGINS;
    u32 ends = now->events & (u32)OP1F_VOICE_ENDS;
    u32 gate = v->gate;
    if (begins) gate = 1u;
    else if (ends) gate = 0u;

    pd::PdInputs in;
    for (u32 i = 0; i < 8u; ++i) {
        in.knob[i] = clamp_q16(now->values[i]);
        in.knob[i + 8u] = 0;
        u32 tick = click_ticks[i];
        in.click[i] = tick != v->click_seen[i] ? 65536 : 0;
        v->click_seen[i] = tick;
    }
    for (u32 i = 8u; i < 16u; ++i) in.click[i] = 0;
    in.pitch = step_to_pitch(now->step);
    in.note = pitch_to_note(in.pitch);
    in.gate = gate ? 65536 : 0;
    in.vel = (pd::q16)(((u32)now->velocity >> 24) * 516u);
    in.adc_l = 0;
    in.adc_r = 0;
    pd::pd_run(p, v->words, v->scratch, &in, v->left, v->right, now->frames);
    for (u32 i = 0; i < now->frames; ++i) {
        now->out[i * 2u] = v->left[i];
        now->out[i * 2u + 1u] = v->right[i];
    }
    v->gate = (begins && ends) ? 0u : gate;
}

// ---------------------------------------------------------------- loading, display thread

// A name of 4 to 39 characters ending in ".pd", either case.
static bool is_pd_name(const char* s, u32 n) {
    if (n < 4u || n >= (u32)NAME_ROOM) return false;
    if (s[n - 3u] != '.') return false;
    char p = s[n - 2u], d = s[n - 1u];
    if (p >= 'A' && p <= 'Z') p = (char)(p - 'A' + 'a');
    if (d >= 'A' && d <= 'Z') d = (char)(d - 'A' + 'a');
    return p == 'p' && d == 'd';
}

static const char* name_at(const PdgoMem* m, u32 idx) {
    const char* p = m->names;
    for (u32 i = 0; i < idx; ++i) {
        while (*p) ++p;
        ++p;
    }
    return p;
}

static const char* read_code_text(int code) {
    if (code == OP1F_NO_FILE) return "no such file";
    if (code == OP1F_TOO_LARGE) return "file is too large";
    if (code == OP1F_NOT_NOW) return "not now";
    if (code == OP1F_NO_FOLDER) return "folder missing";
    if (code == OP1F_BAD_NAME) return "bad name";
    return "read failed";
}

static void set_error(const char* name, const char* msg) {
    u32 at = 0;
    const u32 room = (u32)sizeof(ui.error);
    while (*name && at + 1u < room) ui.error[at++] = *name++;
    if (at + 1u < room) ui.error[at++] = ':';
    if (at + 1u < room) ui.error[at++] = ' ';
    while (*msg && at + 1u < room) ui.error[at++] = *msg++;
    ui.error[at] = 0;
    ui.has_error = 1;
}

// List the folder through op1f_list, keep the .pd names packed at the front of
// m->names (each NUL terminated), count them and select the loaded one if it is
// still there.
static void read_names(PdgoMem* m) {
    int got = op1f_list(&op1f_card_pdgo, (unsigned)FOLDER, m->names, (unsigned)sizeof(m->names));
    ui.listed = 1;
    ui.list_code = got;
    ui.count = 0;
    ui.total = 0;
    ui.sel = 0;
    if (got < 0) {
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: the folder cannot be listed (%d)", got);
        return;
    }
    g_mem = m;
    PDGO_BARRIER();
    const u32 room = (u32)sizeof(m->names);
    u32 at = 0, w = 0, kept = 0, found = 0;
    for (int i = 0; i < got; ++i) {
        if (at >= room) break;
        u32 len = 0;
        while (at + len < room && m->names[at + len]) ++len;
        if (at + len >= room) break;
        if (is_pd_name(m->names + at, len)) {
            ++found;
            if (kept < (u32)NAMES_MOST) {
                for (u32 k = 0; k <= len; ++k) m->names[w + k] = m->names[at + k];
                w += len + 1u;
                ++kept;
            }
        }
        at += len + 1u;
    }
    ui.count = kept;
    ui.total = found;
    if (found > kept)
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: %u .pd files in the folder; only the first %u are listed", found, kept);
    if (ui.has_active) {
        for (u32 i = 0; i < kept; ++i) {
            if (same_str(name_at(m, i), ui.loaded)) { ui.sel = i; break; }
        }
    }
    op1f_log(3, LOG_FILE, __LINE__, "pdgo: folder listed: %d file(s), %u .pd file(s)", got, found);
}

// Read the selected file, parse and build it into the inactive slot, and only
// then publish it: on any failure the previous program stays active and the
// reason is shown on the page.
static void load_file(PdgoMem* m, u32 idx) {
    if (idx >= ui.count) return;
    const char* name = name_at(m, idx);
    int got = op1f_read(&op1f_card_pdgo, (unsigned)FOLDER, name, m->text, (unsigned)sizeof(m->text));
    if (got < 0) {
        set_error(name, read_code_text(got));
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: cannot read %s: %d", name, got);
        return;
    }
    pd::err_clear(&m->err);
    if (!pd::pd_parse(m->text, (u32)got, &m->doc, &m->err)) {
        set_error(name, m->err.text);
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: %s: %s", name, m->err.text);
        return;
    }
    u32 next = ui.has_active ? (ui.active_slot ^ 1u) : 0u;
    pd::err_clear(&m->err);
    if (!pd::pd_build(&m->doc, 0, &m->work, &m->slot[next].prog, &m->err)) {
        set_error(name, m->err.text);
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: %s: %s", name, m->err.text);
        return;
    }
    const pd::Program* p = &m->slot[next].prog;
    if (pd::pd_scratch_bytes(p) > (u32)sizeof(m->slot[next].scratch) || (u32)p->n_state_words > (u32)STATE_WORDS) {
        set_error(name, "patch needs more working memory than pdgo has");
        op1f_log(1, LOG_FILE, __LINE__, "pdgo: %s: patch too large for the runtime", name);
        return;
    }

    m->slot[next].engine_ready = 0;
    pd::err_clear(&m->err);
    if (pd::pd_build(&m->doc, 1, &m->work, &m->slot[next].engine_prog, &m->err)) {
        const pd::Program* engine = &m->slot[next].engine_prog;
        if (pd::pd_scratch_bytes(engine) <= (u32)sizeof(m->slot[next].engine_scratch) &&
            (u32)engine->n_state_words <= (u32)STATE_WORDS) {
            m->slot[next].engine_ready = 1;
        } else {
            op1f_log(2, LOG_FILE, __LINE__, "pdgo: %s: engine patch exceeds its working memory limits", name);
        }
    } else {
        op1f_log(2, LOG_FILE, __LINE__, "pdgo: %s: engine unavailable: %s", name, m->err.text);
    }

    u32 g = ui.gen + 1u;
    if (g == 0u) g = 1u;
    ui.gen = g;
    m->slot[next].gen = g;
    PDGO_BARRIER();
    g_active = next + 1u;                                // the swap for the next audio block
    ui.active_slot = next;
    ui.has_active = 1;
    ui.engine_unavailable = m->slot[next].engine_ready ? 0u : 1u;
    copy_str(ui.loaded, (u32)sizeof(ui.loaded), name);
    ui.has_error = 0;
    ui.error[0] = 0;
    op1f_log(3, LOG_FILE, __LINE__, "pdgo: loaded %s: %u object(s), %u value(s), %u buffer(s), %u state word(s)",
             name, (unsigned)p->n_objs, (unsigned)p->n_vals, (unsigned)p->n_bufs, (unsigned)p->n_state_words);
}

// ---------------------------------------------------------------- the page, display thread

static void paint(void* canvas, const PdgoMem* m, u32 how) {
    char line[64];

    // ---- the status line
    if (m == 0) {
        bool no_mem = ui.mem_wait >= (u32)WAIT_SHOWN_FRAMES;
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, no_mem ? "pdgo: no working memory from the base" : "pdgo: waiting for working memory...",
                        no_mem ? RED : LIGHT_GREY, 1);
    } else if (!ui.listed) {
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, ui.disk ? "pdgo: disk mode; close it to list files" : "pdgo: waiting for the folder",
                        LIGHT_GREY, 1);
    } else if (ui.list_code < 0) {
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, "pdgo: the folder cannot be listed", RED, 1);
    } else if (ui.count == 0u) {
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, "pdgo: no .pd files in the folder", GREY, 1);
    } else if (ui.total > ui.count) {
        u32 at = 0;
        at = put_text(line, at, (u32)sizeof(line), "pdgo: ");
        at = put_num(line, at, (u32)sizeof(line), ui.count);
        at = put_text(line, at, (u32)sizeof(line), " of ");
        at = put_num(line, at, (u32)sizeof(line), ui.total);
        put_text(line, at, (u32)sizeof(line), " .pd files");
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, line, LIGHT_GREY, 1);
    } else {
        u32 at = 0;
        at = put_text(line, at, (u32)sizeof(line), "pdgo: ");
        at = put_num(line, at, (u32)sizeof(line), ui.count);
        put_text(line, at, (u32)sizeof(line), ui.count == 1u ? " .pd file" : " .pd files");
        op1f_paint_text(canvas, STATUS_X, STATUS_Y, line, LIGHT_GREY, 1);
    }

    // ---- the list: five rows around the selection
    if (m != 0 && ui.listed && ui.count > 0u) {
        u32 first = 0;
        if (ui.count > (u32)ROWS) {
            first = ui.sel >= 2u ? ui.sel - 2u : 0u;
            if (first + (u32)ROWS > ui.count) first = ui.count - (u32)ROWS;
        }
        for (u32 r = 0; r < (u32)ROWS; ++r) {
            u32 i = first + r;
            if (i >= ui.count) break;
            const char* nm = name_at(m, i);
            int y = ROW_FIRST_Y + (int)r * ROW_STEP;
            bool selected = i == ui.sel;
            bool loaded = ui.has_active && same_str(nm, ui.loaded);
            if (selected) {
                op1f_paint_box(canvas, ROW_BOX_X, y - ROW_BOX_Y_OFF, ROW_BOX_W, ROW_BOX_H, DARK_GREY);
                op1f_paint_box(canvas, ROW_BOX_X, y - ROW_BOX_Y_OFF, 4, ROW_BOX_H, OCHRE);
            }
            char nb[ROW_NAME_CHARS + 1];
            u32 k = 0;
            while (nm[k] && k < (u32)ROW_NAME_CHARS) { nb[k] = nm[k]; ++k; }
            if (nm[k] && k == (u32)ROW_NAME_CHARS) nb[k - 1u] = '>';
            nb[k] = 0;
            op1f_paint_text(canvas, ROW_X, y, nb, selected ? LIGHT_GREY : (loaded ? LIGHT_BLUE : GREY), ROW_SCALE);
        }
    }

    // ---- the error (two lines) or what is playing
    if (ui.has_error) {
        u32 elen = text_len(ui.error);
        for (u32 row = 0; row < 2u; ++row) {
            u32 base = row * (u32)ERROR_CHARS;
            if (base >= elen) break;
            char eb[ERROR_CHARS + 1];
            u32 k = 0;
            while (base + k < elen && k < (u32)ERROR_CHARS) { eb[k] = ui.error[base + k]; ++k; }
            bool more = base + k < elen;
            eb[k] = 0;
            if (more && k == (u32)ERROR_CHARS) eb[k - 1u] = '>';
            op1f_paint_text(canvas, STATUS_X, row == 0u ? ERROR_Y1 : ERROR_Y2, eb, RED, ERROR_SCALE);
        }
    } else if (m != 0 && ui.engine_unavailable) {
        op1f_paint_text(canvas, STATUS_X, LOADED_Y, "engine unavailable; see log", RED, 1);
    } else if (m != 0) {
        if (ui.has_active) {
            u32 at = 0;
            at = put_text(line, at, (u32)sizeof(line), "playing: ");
            u32 k = 0;
            while (ui.loaded[k] && at + 1u < (u32)sizeof(line)) line[at++] = ui.loaded[k++];
            line[at] = 0;
            op1f_paint_text(canvas, STATUS_X, LOADED_Y, line, LIGHT_BLUE, 1);
        } else {
            op1f_paint_text(canvas, STATUS_X, LOADED_Y, "nothing loaded yet", GREY, 1);
        }
    }

    // ---- off, and the hint along the bottom
    if (how & (u32)OP1F_SHOWN_OFF) paint_centred(canvas, MIDDLE, OFF_Y, "off", GREY, OFF_SCALE);
    const char* hint;
    if (m == 0) hint = "pdgo needs its working memory";
    else if (ui.list_code < 0) hint = "the pdgo folder cannot be read";
    else if (ui.count == 0u) hint = "copy .pd files into the pdgo folder";
    else hint = "T1 next | Shift+T1 load";
    paint_centred(canvas, MIDDLE, FOOTER_Y, hint, GREY, 1);
}

// ---------------------------------------------------------------- the frame, display thread

extern "C" void pdgo_frame(const Op1fFrame* now) OP1F_NAMED("pdgo_frame");
extern "C" void pdgo_frame(const Op1fFrame* now) {
    if (now->bytes < (u32)FRAME_LEVEL_4) return;
    u32 how = shown_how;
    say_page(how, shown_where);

    ui.disk = now->disk ? 1u : 0u;
    PdgoMem* m = (PdgoMem*)op1f_memory(&op1f_card_pdgo, (unsigned)ASK_MEM);
    if (m == 0) {
        g_mem = 0;
        PDGO_BARRIER();
        if (ui.mem_wait < 0xffffffffu) ++ui.mem_wait;
        if (!ui.mem_said && ui.mem_wait >= (u32)WAIT_SHOWN_FRAMES) {
            ui.mem_said = 1;
            op1f_log(1, LOG_FILE, __LINE__, "pdgo: no working memory from the base (needs %u bytes)", (unsigned)MEM_BYTES);
        }
        ui.seen_pick = pick_ticks;                       // presses before the memory arrives are dropped
        ui.seen_load = load_ticks;
        if (now->page == &op1f_card_pdgo && now->canvas != 0 && (how & (u32)OP1F_SHOWN_UP)) paint(now->canvas, 0, how);
        return;
    }
    if (!ui.mem_ready) {
        ui.mem_ready = 1;
        op1f_log(3, LOG_FILE, __LINE__, "pdgo: working memory ready (%u bytes)", (unsigned)sizeof(PdgoMem));
    }

    // The folder is read the first time the memory is here, and again when the
    // disk mode closes (the computer may have changed its files).
    if (now->disk) {
        ui.was_disk = 1;
    } else {
        u32 after_disk = ui.was_disk;
        ui.was_disk = 0;
        if (!ui.listed || after_disk) {
            read_names(m);
            if (!ui.has_active && ui.count > 0u) load_file(m, 0);
        }
    }

    // Presses noted by the input function: advance the selection, then load
    // the selected file if the second knob was pressed.
    u32 p = pick_ticks, l = load_ticks;
    s32 dp = (s32)(p - ui.seen_pick);
    s32 dl = (s32)(l - ui.seen_load);
    ui.seen_pick = p;
    ui.seen_load = l;
    if (ui.listed && ui.count > 0u) {
        if (dp != 0) {
            s32 ns = (s32)ui.sel + dp;
            s32 cnt = (s32)ui.count;
            while (ns < 0) ns += cnt;
            while (ns >= cnt) ns -= cnt;
            if ((u32)ns != ui.sel) {
                ui.sel = (u32)ns;
                ui.has_error = 0;                        // an old file's error goes with the selection
                ui.error[0] = 0;
            }
        }
        if (dl != 0) load_file(m, ui.sel);
    }

    if (now->page == &op1f_card_pdgo && now->canvas != 0 && (how & (u32)OP1F_SHOWN_UP)) paint(now->canvas, m, how);
}
