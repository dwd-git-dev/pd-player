#pragma once
// Runs a built Program for one block. No allocation, no float, no division.
#include "pd_program.h"

namespace pd {

// Per-block inputs. Values not used by the patch are ignored.
struct PdInputs {
    q16 knob[16];      // r k1 .. r k16 (Q16.16)
    q16 click[16];     // r click1 .. r click16 (one-block Q16.16 pulses)
    q16 pitch;         // r pitch, Hz (Q16.16)
    q16 gate;          // r gate, 0 or 1 (Q16.16)
    q16 vel;           // r vel, 0..1 (Q16.16)
    q16 note;          // notein / r note, MIDI note number (Q16.16)
    const int32_t* adc_l;   // adc~ input, Q1.31 (unit format); null = silence
    const int32_t* adc_r;   // null = same as left
};

// Scratch memory for the signal buffers, output accumulators and control
// values of one block: (n_bufs + 2) * frames int32 + n_vals q16.
static inline uint32_t pd_scratch_bytes(const Program* p) {
    return ((uint32_t)p->n_bufs + 2u) * (uint32_t)p->frames * 4u + (uint32_t)p->n_vals * 4u;
}

// Render `frames` frames (at most p->frames) with the instance's audio state.
// out_l / out_r receive Q1.31 samples. If the patch has no right-channel
// dac~ input, out_r is a copy of out_l. `in` and `out_l` must not be null;
// out_r may equal out_l.
void pd_run(const Program* p, void* state, void* scratch, const PdInputs* in,
            int32_t* out_l, int32_t* out_r, uint32_t frames);

} // namespace pd
