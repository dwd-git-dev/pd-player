#pragma once
// pdgo fixed point. No float, no 64-bit multiply, no division.
//
//   q16  Q16.16 control value        value = x / 65536      range -32768 .. 32767.99
//   aic  Q3.28  audio value          value = x / 2^28       range about -8 .. +8
//
// Audio is Q3.28 inside the library so that Pd patches working at +/-2 or +/-4
// (phasor~ -> *~ 2 -> -~ 1) do not clip. adc~ and dac~ convert to and from the
// unit's Q1.31 (value = x / 2^31, range -1 .. +1).
//
// Multiplication is built from 16-bit partial products so that no 64-bit
// multiply and no assembly is needed; the same code runs on the host and on
// the Blackfin. The approach draws from sf2go; see ../NOTICE.md. Right shift
// of a negative int32 is arithmetic on both targets.
#include <stdint.h>

namespace pd {

typedef int32_t q16;
typedef int32_t aic;

enum { Q16_ONE = 65536, AIC_ONE = 0x10000000 };

static inline int32_t sat_add(int32_t a, int32_t b) {
    if (b > 0 && a > INT32_MAX - b) return INT32_MAX;
    if (b < 0 && a < INT32_MIN - b) return INT32_MIN;
    return a + b;
}

static inline int32_t sat_sub(int32_t a, int32_t b) {
    if (b < 0 && a > INT32_MAX + b) return INT32_MAX;
    if (b > 0 && a < INT32_MIN + b) return INT32_MIN;
    return a - b;
}

static inline int32_t sat_neg(int32_t a) { return a == INT32_MIN ? INT32_MAX : -a; }

// floor(a * b / 2^S), saturated to int32. S is 16 (Q16.16 x Q16.16, or Q3.28
// signal x Q16.16 gain) or 28 (Q3.28 x Q3.28) or 31 (Q16.16 Hz x 2^31/frame).
// Uses only 32-bit adds, shifts and 16-bit multiplies: no 64-bit multiply.
template <int S>
static inline int32_t mul_shift(int32_t a, int32_t b) {
    uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
    int32_t ah = a >> 16;                            // high limbs are signed
    int32_t bh = b >> 16;
    uint32_t al = ua & 0xffffu, bl = ub & 0xffffu;   // low limbs unsigned
    int32_t p1 = ah * (int32_t)bl;                   // fits int32
    int32_t p2 = (int32_t)al * bh;                   // fits int32
    uint32_t p3 = al * bl;                           // low x low, 32 bits
    uint32_t mid = (p3 >> 16) + ((uint32_t)p1 & 0xffffu) + ((uint32_t)p2 & 0xffffu);
    uint32_t lo = (p3 & 0xffffu) | (mid << 16);
    uint32_t hi = (uint32_t)(ah * bh) + (uint32_t)(p1 >> 16) + (uint32_t)(p2 >> 16) + (mid >> 16);
    // p = (int32)hi * 2^32 + lo (two's complement); p >> S = hi * 2^(32-S) + (lo >> S)
    int32_t hs = (int32_t)hi;
    const int k = 32 - S;
    if (hs > (INT32_MAX >> k)) return INT32_MAX;
    if (hs < (INT32_MIN >> k)) return INT32_MIN;
    return sat_add((int32_t)((uint32_t)hs << k), (int32_t)(lo >> S));
}

static inline int32_t mul16_small(int32_t value, int32_t factor) {
    if (factor == 65536) return value;
    if (factor == -65536) return sat_neg(value);
    bool negative = (value < 0) != (factor < 0);
    uint32_t av = value < 0 ? 0u - (uint32_t)value : (uint32_t)value;
    uint32_t af = factor < 0 ? 0u - (uint32_t)factor : (uint32_t)factor;
    uint32_t low = (av & 0xffffu) * af;
    uint32_t result = (av >> 16) * af + (low >> 16);
    if (negative) {
        if (low & 0xffffu) ++result;
        if (result > 0x80000000u) return INT32_MIN;
        return result == 0x80000000u ? INT32_MIN : -(int32_t)result;
    }
    return result > (uint32_t)INT32_MAX ? INT32_MAX : (int32_t)result;
}

static inline int32_t mul16_positive_small(int32_t value, uint16_t factor) {
    int32_t high = value >> 16;
    uint32_t low = (uint32_t)value & 0xffffu;
    int32_t upper = high * (int32_t)factor;
    uint32_t lower = low * (uint32_t)factor;
    return upper + (int32_t)(lower >> 16);
}

static inline int32_t mul16(int32_t a, int32_t b) {
    if (b >= 0 && b < 65536) return mul16_positive_small(a, (uint16_t)b);
    if (b == 65536) return a;
    if (b >= -65536 && b <= 65536) return mul16_small(a, b);
    if (a >= -65536 && a <= 65536) return mul16_small(b, a);
    return mul_shift<16>(a, b);
}

static inline int32_t mul28(int32_t a, int32_t b) {
    if (b == 0 || a == 0) return 0;
    if (b == AIC_ONE) return a;
    if (b == -AIC_ONE) return sat_neg(a);
    if (a == AIC_ONE) return b;
    if (a == -AIC_ONE) return sat_neg(b);
    return mul_shift<28>(a, b);
}

// Q16.16 -> Q3.28 (exact while in range).
static inline aic aic_from_q16(q16 v) {
    if (v >= 524288) return INT32_MAX;
    if (v < -524288) return INT32_MIN;
    return (int32_t)((uint32_t)v << 12);
}

// Q1.31 (the unit's sample) -> Q3.28.
static inline aic aic_from_q31(int32_t s) { return s >> 3; }

// Q3.28 -> Q1.31, saturated to the unit's full scale.
static inline int32_t q31_from_aic(aic x) {
    if (x > 0x0fffffff) return INT32_MAX;
    if (x < -0x10000000) return INT32_MIN;
    return (int32_t)((uint32_t)x << 3);
}

static inline q16 q16_from_int(int32_t v) {
    if (v > 32767) return INT32_MAX;
    if (v < -32768) return INT32_MIN;
    return (int32_t)((uint32_t)v << 16);
}

// Floor division by 2^16.
static inline int32_t int_from_q16(q16 v) { return v >> 16; }

static inline aic aic_clamp(aic x, aic lo, aic hi) { return x < lo ? lo : (x > hi ? hi : x); }
static inline q16 q16_clamp(q16 x, q16 lo, q16 hi) { return x < lo ? lo : (x > hi ? hi : x); }

// Build-time reciprocal: Q16.16 1/d for a constant d, as Q16.16. Restoring
// division of 2^32 by |d| with shifts and compares only (no divide). d == 0
// is rejected by the builder. Saturates when 1/d is out of Q16.16 range.
static inline q16 recip_q16(q16 d) {
    uint32_t ud = d < 0 ? (uint32_t)(-(d + 1)) + 1u : (uint32_t)d;
    if (ud == 0) return 0;
    uint32_t rem = 0, q = 0;
    for (int i = 32; i >= 0; --i) {
        uint32_t bit = (i == 32) ? 1u : 0u;
        rem = (rem << 1) | bit;          // rem < ud <= 2^31, so this fits
        if (rem >= ud) {
            rem -= ud;
            if (i < 32) q |= (1u << i);
            else return d < 0 ? INT32_MIN : INT32_MAX;   // 1/d >= 2^31 raw
        }
    }
    if (q > (uint32_t)INT32_MAX) return d < 0 ? INT32_MIN : INT32_MAX;
    return d < 0 ? -(int32_t)q : (int32_t)q;
}

} // namespace pd
