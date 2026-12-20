#include "pd_run.h"
#include "pd_tables.h"

namespace pd {

namespace {

inline q16 mtof_q16(q16 note) {
    if (note <= 0) return PD_MTOF[0];
    int32_t idx = note >> 16;
    if (idx >= 127) return PD_MTOF[127];
    int32_t frac = note & 0xffff;
    return PD_MTOF[idx] + mul16(PD_MTOF[idx + 1] - PD_MTOF[idx], frac);
}

// One-pole lowpass coefficient 1 - exp(-2*pi*fc/fs), Q16.16 (table + lerp).
// Table step is 4/256 in x, so index = x_q16 / 1024 and frac = low 10 bits.
inline q16 lop_coef(q16 fc, const PdRateConsts* rc) {
    if (fc <= 0) return 0;
    int32_t x = mul_shift<31>(fc, rc->twopi_c);        // 2*pi*fc/fs, Q16.16
    const int32_t xmax = 4 * 65536;
    if (x > xmax) x = xmax;
    int32_t idx = x >> 10, frac = x & 0x3ff;
    int32_t c = PD_ONEMINUSEXP[idx];
    if (idx < 256) c += ((PD_ONEMINUSEXP[idx + 1] - c) * frac) >> 10;
    return c;
}

// Highpass pole 1 - 2*pi*fc/fs, Q16.16, clamped to [0, 1].
inline q16 hip_coef(q16 fc, const PdRateConsts* rc) {
    if (fc <= 0) return 65536;
    int32_t x = mul_shift<31>(fc, rc->twopi_c);
    int32_t c = 65536 - x;
    if (c < 0) c = 0;
    if (c > 65536) c = 65536;
    return c;
}

} // namespace

void pd_run(const Program* p, void* state, void* scratch, const PdInputs* in,
            int32_t* out_l, int32_t* out_r, uint32_t frames) {
    if (!p->ok || frames == 0) return;
    if (frames > p->frames) frames = p->frames;
    const int32_t cap = (int32_t)p->frames;
    const int32_t nf = (int32_t)frames;

    aic* bufs = (aic*)scratch;
    aic* acc_l = bufs + (int32_t)p->n_bufs * cap;
    aic* acc_r = acc_l + cap;
    q16* vals = (q16*)(acc_r + cap);
    aic* st = (aic*)state;

    for (int32_t n = 0; n < nf; ++n) { acc_l[n] = 0; acc_r[n] = 0; }

    // ---- control values, once per block
    for (uint16_t v = 0; v < p->n_vals; ++v) {
        const Val& vv = p->vals[v];
        int32_t r = 0;
        switch (vv.kind) {
        case V_CONST: r = vv.k; break;
        case V_KNOB:  r = in->knob[vv.k & 15]; break;
        case V_CLICK: r = in->click[vv.k & 15]; break;
        case V_PITCH: r = in->pitch; break;
        case V_GATE:  r = in->gate; break;
        case V_VEL:   r = in->vel; break;
        case V_NOTE:  r = in->note; break;
        case V_MTOF:  r = mtof_q16(vals[vv.a]); break;
        case V_ADD:   r = sat_add(vals[vv.a], vals[vv.b]); break;
        case V_SUB:   r = sat_sub(vals[vv.a], vals[vv.b]); break;
        case V_MUL:   r = mul16(vals[vv.a], vals[vv.b]); break;
        case V_DIVC:  r = mul16(vals[vv.a], vv.k); break;
        default:      r = 0; break;
        }
        vals[v] = r;
    }

    // ---- audio objects in schedule order
    const PdRateConsts* rc = pd_rate_consts(p->is_engine);
    for (uint16_t s = 0; s < p->n_objs; ++s) {
        const PdObj& o = p->objs[p->order[s]];
        aic* os = st + o.state;
        const aic* x0 = o.in[0] >= 0 ? bufs + (int32_t)o.in[0] * cap : 0;
        const aic* x1 = o.in[1] >= 0 ? bufs + (int32_t)o.in[1] * cap : 0;
        aic* y0 = o.out[0] >= 0 ? bufs + (int32_t)o.out[0] * cap : 0;
        aic* y1 = o.out[1] >= 0 ? bufs + (int32_t)o.out[1] * cap : 0;

        switch (o.type) {
        case O_OSC: {
            q16 freq = o.ctl[0] != PD_NO_VAL ? vals[o.ctl[0]] : o.p[0];
            // Phase is a 32-bit cycle (full turn = 2^32). step_c is 2^46/fs,
            // so one more bit gives freq * 2^32 / fs per sample.
            uint32_t step = (uint32_t)mul_shift<31>(freq, rc->step_c) << 1;
            uint32_t ph = (uint32_t)os[0];
            for (int32_t n = 0; n < nf; ++n) {
                y0[n] = PD_SINE[ph >> 20];
                ph += step;
            }
            os[0] = (aic)ph;
            break;
        }
        case O_PHASOR: {
            q16 freq = o.ctl[0] != PD_NO_VAL ? vals[o.ctl[0]] : o.p[0];
            uint32_t step = (uint32_t)mul_shift<31>(freq, rc->step_c) << 1;
            uint32_t ph = (uint32_t)os[0];
            for (int32_t n = 0; n < nf; ++n) {
                y0[n] = (aic)(ph >> 4);          // 0 .. 0.99999997 in Q3.28
                ph += step;
            }
            os[0] = (aic)ph;
            break;
        }
        case O_NOISE: {
            uint32_t s = (uint32_t)os[0];
            if (!s) s = 0x9E3779B9u;
            for (int32_t n = 0; n < nf; ++n) {
                s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                y0[n] = (aic)(s >> 3) - 0x10000000;   // -1 .. 1 in Q3.28
            }
            os[0] = (aic)s;
            break;
        }
        case O_SIG:
        case O_LINE: {
            q16 v = o.ctl[0] != PD_NO_VAL ? vals[o.ctl[0]] : o.p[0];
            if (o.type == O_LINE) os[0] = v;
            aic a = aic_from_q16(v);
            for (int32_t n = 0; n < nf; ++n) y0[n] = a;
            break;
        }
        case O_MUL: {
            if (o.flags & OF_RIGHT_SIGNAL) {
                for (int32_t n = 0; n < nf; ++n)
                    y0[n] = mul28(x0 ? x0[n] : 0, x1 ? x1[n] : 0);
            } else {
                q16 g = o.ctl[1] != PD_NO_VAL ? vals[o.ctl[1]] : o.p[0];
                if (g == 0) {
                    for (int32_t n = 0; n < nf; ++n) y0[n] = 0;
                } else if (g == 65536) {
                    for (int32_t n = 0; n < nf; ++n) y0[n] = x0 ? x0[n] : 0;
                } else {
                    for (int32_t n = 0; n < nf; ++n) y0[n] = mul16(x0 ? x0[n] : 0, g);
                }
            }
            break;
        }
        case O_ADD:
        case O_SUB: {
            bool add = o.type == O_ADD;
            if (o.flags & OF_RIGHT_SIGNAL) {
                for (int32_t n = 0; n < nf; ++n) {
                    aic a = x0 ? x0[n] : 0, b = x1 ? x1[n] : 0;
                    y0[n] = add ? sat_add(a, b) : sat_sub(a, b);
                }
            } else {
                q16 g = o.ctl[1] != PD_NO_VAL ? vals[o.ctl[1]] : o.p[0];
                aic rhs = aic_from_q16(g);
                for (int32_t n = 0; n < nf; ++n) {
                    aic a = x0 ? x0[n] : 0;
                    y0[n] = add ? sat_add(a, rhs) : sat_sub(a, rhs);
                }
            }
            break;
        }
        case O_DIV: {
            q16 r = o.p[0];
            for (int32_t n = 0; n < nf; ++n) y0[n] = mul16(x0 ? x0[n] : 0, r);
            break;
        }
        case O_CLIP: {
            aic lo = aic_from_q16(o.p[0]), hi = aic_from_q16(o.p[1]);
            for (int32_t n = 0; n < nf; ++n) y0[n] = aic_clamp(x0 ? x0[n] : 0, lo, hi);
            break;
        }
        case O_LOP: {
            q16 fc = o.ctl[0] != PD_NO_VAL ? vals[o.ctl[0]] : o.p[0];
            q16 c = lop_coef(fc, rc);
            aic y = os[0];
            for (int32_t n = 0; n < nf; ++n) {
                aic x = x0 ? x0[n] : 0;
                y = sat_add(y, mul16(c, sat_sub(x, y)));
                y0[n] = y;
            }
            os[0] = y;
            break;
        }
        case O_HIP: {
            q16 fc = o.ctl[0] != PD_NO_VAL ? vals[o.ctl[0]] : o.p[0];
            q16 c = hip_coef(fc, rc);
            aic y = os[0], xp = os[1];
            for (int32_t n = 0; n < nf; ++n) {
                aic x = x0 ? x0[n] : 0;
                y = sat_add(mul16(c, y), sat_sub(x, xp));
                xp = x;
                y0[n] = y;
            }
            os[0] = y; os[1] = xp;
            break;
        }
        case O_DAC: {
            if (o.flags & OF_DAC_L) {
                const aic* xl = x0;
                for (int32_t n = 0; n < nf; ++n) acc_l[n] = sat_add(acc_l[n], xl ? xl[n] : 0);
            }
            if (o.flags & OF_DAC_R) {
                const aic* xr = x1;
                for (int32_t n = 0; n < nf; ++n) acc_r[n] = sat_add(acc_r[n], xr ? xr[n] : 0);
            }
            break;
        }
        case O_ADC: {
            const int32_t* al = in->adc_l;
            const int32_t* ar = in->adc_r ? in->adc_r : al;
            for (int32_t n = 0; n < nf; ++n) {
                y0[n] = al ? aic_from_q31(al[n]) : 0;
                if (y1) y1[n] = ar ? aic_from_q31(ar[n]) : 0;
            }
            break;
        }
        default:
            break;
        }
    }

    // ---- output, Q3.28 -> Q1.31 with full-scale saturation
    if (p->has_right) {
        for (int32_t n = 0; n < nf; ++n) {
            out_l[n] = q31_from_aic(acc_l[n]);
            out_r[n] = q31_from_aic(acc_r[n]);
        }
    } else {
        for (int32_t n = 0; n < nf; ++n) {
            int32_t v = q31_from_aic(acc_l[n]);
            out_l[n] = v;
            out_r[n] = v;
        }
    }
}

} // namespace pd
