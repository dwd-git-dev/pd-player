#pragma once
// A built patch: flat schedule of fixed-point audio objects plus the control
// value nodes they read each block. Plain data, no constructors: the caller
// supplies the memory (host: static; unit: a memory ask).
#include "pd_fixed.h"

namespace pd {

enum : uint16_t { PD_NO_VAL = 0xffff, PD_NO_BUF = 0xffff };

enum : uint16_t {
    PD_MAX_OBJS = 128,
    PD_MAX_VALS = 256,
    PD_MAX_BUFS = 256,
    PD_MAX_ORDER = PD_MAX_OBJS
};

// Control value nodes (Q16.16), evaluated once per block in index order.
enum ValKind : uint8_t {
    V_CONST = 1,   // k
    V_KNOB,        // inputs.knob[k]
    V_CLICK,       // inputs.click[k], one-block Q16.16 pulse
    V_PITCH,       // inputs.pitch (Hz)
    V_GATE,        // inputs.gate
    V_VEL,         // inputs.vel
    V_NOTE,        // inputs.note (MIDI note number)
    V_MTOF,        // Hz from note number: a
    V_ADD,         // a + b
    V_SUB,         // a - b
    V_MUL,         // a * b
    V_DIVC         // a * k, k = Q16.16 reciprocal of a constant divisor
};

struct Val {
    int32_t k;         // V_CONST value, or V_DIVC reciprocal
    uint16_t a, b;     // input val ids
    uint8_t kind;
    uint8_t pad;
};

// Audio object types (Tier 0).
enum ObjType : uint8_t {
    O_OSC = 1,   // osc~      p[0] = frequency Q16.16 (arg), ctl[0] = frequency
    O_PHASOR,    // phasor~   same parameters
    O_NOISE,     // noise~
    O_SIG,       // sig~      p[0] = value Q16.16, ctl[0] = value
    O_LINE,      // line~     st[0] = current value Q16.16 (jumps on a float)
    O_MUL,       // *~        in[0] * (in[1] or scalar); p[0] Q16.16 gain, ctl[1]
    O_ADD,       // +~        in[0] + (in[1] or scalar); p[0] Q16.16, ctl[1]
    O_SUB,       // -~        in[0] - (in[1] or scalar); p[0] Q16.16, ctl[1]
    O_DIV,       // /~        in[0] * p[0], p[0] = Q16.16 reciprocal
    O_CLIP,      // clip~     p[0] low Q16.16, p[1] high Q16.16
    O_LOP,       // lop~      p[0] cutoff Hz Q16.16, ctl[0], st[0] = y
    O_HIP,       // hip~      p[0] cutoff Hz Q16.16, ctl[0], st[0] = y, st[1] = x[-1]
    O_DAC,       // dac~      in[0] left, in[1] right
    O_ADC        // adc~      out[0] left, out[1] right
};

enum ObjFlags : uint8_t {
    OF_RIGHT_SIGNAL = 1,  // *~ +~ -~: right operand is in[1] audio, else a scalar
    OF_DAC_L = 1,         // dac~: left channel driven
    OF_DAC_R = 2          // dac~: right channel driven
};

struct PdObj {
    int32_t p[4];       // constants: Q16.16 arguments / reciprocals
    int16_t in[2];      // audio input buffer ids, -1 = unconnected (zero signal)
    int16_t out[2];     // audio output buffer ids, -1 = none
    uint16_t ctl[2];    // value node ids for control inlets, PD_NO_VAL = none
    uint16_t state;     // state offset in int32 words
    uint8_t type;
    uint8_t flags;
    uint8_t state_words;
    uint8_t pad;
};

struct Program {
    Val vals[PD_MAX_VALS];        // n_vals used
    PdObj objs[PD_MAX_OBJS];      // n_objs used, in node order
    uint16_t order[PD_MAX_ORDER]; // schedule (topological) order of objs
    uint16_t n_vals, n_objs, n_bufs, n_state_words;
    uint16_t frames;              // 64 (effect, 44.1 kHz) or 128 (engine, 88.2 kHz)
    uint8_t is_engine;
    uint8_t has_right;            // any dac~ drives channel 1
    uint8_t ok;
    uint8_t pad;
};

static inline uint32_t pd_program_bytes(const Program*) { return (uint32_t)sizeof(Program); }
// Per-instance audio state in bytes (4-byte words, zero to reset).
static inline uint32_t pd_instance_bytes(const Program* p) { return (uint32_t)p->n_state_words * 4u; }

// Zero the audio state (call before first use and on reset).
static inline void pd_reset(const Program* p, void* state) {
    int32_t* s = (int32_t*)state;
    for (uint16_t i = 0; i < p->n_state_words; ++i) s[i] = 0;
}

} // namespace pd
