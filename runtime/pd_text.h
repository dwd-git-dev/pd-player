#pragma once
// Tiny text helpers for error messages (no printf, no allocation).
#include <stdint.h>

namespace pd {

struct PdError {
    char text[192];
    uint16_t len;
    uint32_t line;
};

static inline void err_clear(PdError* e) { e->text[0] = 0; e->len = 0; e->line = 0; }

static inline void err_str(PdError* e, const char* s) {
    while (*s && e->len < (uint16_t)(sizeof(e->text) - 1)) e->text[e->len++] = *s++;
    e->text[e->len] = 0;
}

static inline void err_ch(PdError* e, char c) {
    if (e->len < (uint16_t)(sizeof(e->text) - 1)) { e->text[e->len++] = c; e->text[e->len] = 0; }
}

static inline void err_int(PdError* e, int32_t v) {
    char buf[12];
    int n = 0;
    uint32_t u = v < 0 ? (uint32_t)(-(v + 1)) + 1u : (uint32_t)v;
    if (v < 0) err_ch(e, '-');
    do { buf[n++] = (char)('0' + (u % 10u)); u /= 10u; } while (u && n < 12);
    while (n) err_ch(e, buf[--n]);
}

// A non-owning string slice into a char pool.
struct Str {
    uint32_t off;
    uint16_t len;
};

static inline bool str_eq(const char* pool, Str s, const char* lit) {
    uint16_t i = 0;
    for (; i < s.len; ++i) {
        if (!lit[i] || pool[s.off + i] != lit[i]) return false;
    }
    return lit[i] == 0;
}

static inline bool str_eq(const char* pool, Str a, Str b) {
    if (a.len != b.len) return false;
    for (uint16_t i = 0; i < a.len; ++i)
        if (pool[a.off + i] != pool[b.off + i]) return false;
    return true;
}

// Compare with a literal prefix (true when s starts with lit).
static inline bool str_starts(const char* pool, Str s, const char* lit) {
    for (uint16_t i = 0; lit[i]; ++i)
        if (i >= s.len || pool[s.off + i] != lit[i]) return false;
    return true;
}

} // namespace pd
