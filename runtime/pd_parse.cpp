#include "pd_parse.h"
#include "pd_fixed.h"

namespace pd {

// round(65536^2 / 10^n) for n = 1..6, used to scale fraction digits to Q16.16
static const int32_t PD_FRAC_RECIP[7] = { 0, 429496730, 42949673, 4294967, 429497, 42950, 4295 };

bool pd_parse_number(const char* s, uint16_t len, int32_t* out_q16) {
    if (len == 0) return false;
    uint16_t i = 0;
    int sign = 1;
    if (s[i] == '-') { sign = -1; ++i; }
    else if (s[i] == '+') { ++i; }
    bool any = false, dot = false;
    int32_t ipart = 0, fdigits = 0;
    int32_t frac_raw = 0;
    while (i < len) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            any = true;
            if (!dot) {
                if (ipart > 2147483) return false;
                ipart = ipart * 10 + (c - '0');
            } else if (fdigits < 6) {
                frac_raw = frac_raw * 10 + (c - '0');
                ++fdigits;
            }
            ++i;
        } else if (c == '.' && !dot) {
            dot = true; ++i;
        } else {
            break;
        }
    }
    if (!any) return false;
    int32_t expo = 0;
    bool expneg = false;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        bool edig = false;
        if (i < len && (s[i] == '+' || s[i] == '-')) { expneg = (s[i] == '-'); ++i; }
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            edig = true;
            if (expo < 32) expo = expo * 10 + (s[i] - '0');
            ++i;
        }
        if (!edig) return false;
    }
    if (i != len) return false;
    if (ipart > 32767) return false;
    int32_t v = ipart * 65536 + (fdigits ? mul16(frac_raw, PD_FRAC_RECIP[fdigits]) : 0);
    for (int32_t k = 0; k < expo; ++k) {
        if (expneg) {
            v = mul16(v, 6554);            // x 0.1
        } else {
            if (v > 214748364 || v < -214748364) return false;
            v = v * 10;
        }
    }
    if (sign < 0) v = -v;
    *out_q16 = v;
    return true;
}

namespace {

struct Tok { uint32_t off; uint32_t len; int32_t num; uint8_t is_num; };

enum { MAX_TOK = 256 };

struct Parser {
    Document* d;
    PdError* e;
    const char* s;
    uint32_t n, p;
    uint32_t line;
    uint32_t cur;
    Tok toks[MAX_TOK];
    int ntok;
    uint32_t stmt_line;
};

static void fail(Parser& P, const char* msg) {
    err_clear(P.e);
    err_str(P.e, "line ");
    err_int(P.e, (int32_t)P.stmt_line);
    err_str(P.e, ": ");
    err_str(P.e, msg);
}

static void fail_at(Parser& P, const char* msg, uint32_t line) {
    err_clear(P.e);
    err_str(P.e, "line ");
    err_int(P.e, (int32_t)line);
    err_str(P.e, ": ");
    err_str(P.e, msg);
}

static bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static bool str_tok(const Parser& P, int i, const char* lit) {
    if (i >= P.ntok || P.toks[i].is_num) return false;
    Str s = { P.toks[i].off, (uint16_t)P.toks[i].len };
    return str_eq(P.d->chars, s, lit);
}

static int32_t tok_int(const Parser& P, int i) {
    if (i >= P.ntok || !P.toks[i].is_num) return 0;
    return P.toks[i].num >> 16;
}

// Reads tokens up to the next ';' into P.toks. False at end of input.
static bool read_stmt(Parser& P) {
    P.ntok = 0;
    while (P.p < P.n) {
        char c = P.s[P.p];
        if (is_space(c)) { if (c == '\n') P.line++; P.p++; continue; }
        if (c == ';') { P.p++; if (P.ntok) return true; continue; }
        if (c == ',') { P.p++; continue; }
        uint32_t off = P.d->n_chars;
        while (P.p < P.n) {
            c = P.s[P.p];
            if (is_space(c) || c == ',' || c == ';') break;
            if (c == '\\') {
                if (P.p + 1 >= P.n) break;
                ++P.p;
                c = P.s[P.p];
                if (c == '\n') { P.line++; c = ' '; }
            }
            if (P.d->n_chars >= PD_MAX_CHARS) { fail(P, "file text too long"); return false; }
            P.d->chars[P.d->n_chars++] = c;
            ++P.p;
        }
        uint32_t len = P.d->n_chars - off;
        if (len == 0) continue;
        if (P.ntok >= MAX_TOK) { fail(P, "too many words in one message"); return false; }
        Tok& t = P.toks[P.ntok++];
        t.off = off; t.len = len; t.is_num = 0; t.num = 0;
        if (pd_parse_number(P.d->chars + off, (uint16_t)len, &t.num)) t.is_num = 1;
    }
    return false;
}

static uint32_t add_node(Parser& P, uint32_t c, uint8_t kind, uint16_t x, uint16_t y,
                         uint32_t atom0, uint32_t natoms) {
    Document* d = P.d;
    uint32_t idx = d->n_nodes++;
    Node& nd = d->nodes[idx];
    nd.kind = kind; nd.x = x; nd.y = y;
    nd.atom0 = atom0; nd.natoms = natoms;
    nd.canvas = c; nd.child_canvas = PD_NONE; nd.next = PD_NONE;
    Canvas& cv = d->canvases[c];
    nd.local = cv.n_nodes++;
    if (cv.first_node == PD_NONE) cv.first_node = idx; else d->nodes[cv.last_node].next = idx;
    cv.last_node = idx;
    return idx;
}

// Copies tokens [from, ntok) into Document::atoms starting at atom0. Returns count.
static bool add_atoms(Parser& P, int from, uint32_t* atom0, uint32_t* natoms) {
    Document* d = P.d;
    if (d->n_atoms + (uint32_t)(P.ntok - from) > PD_MAX_ATOMS) { fail(P, "too many words"); return false; }
    *atom0 = d->n_atoms;
    *natoms = (uint32_t)(P.ntok - from);
    for (int i = from; i < P.ntok; ++i) {
        Atom& a = d->atoms[d->n_atoms++];
        a.is_num = P.toks[i].is_num;
        a.num = P.toks[i].num;
        a.off = P.toks[i].off;
        a.len = (uint16_t)(P.toks[i].len > 0xffff ? 0xffff : P.toks[i].len);
        a.pad = 0;
    }
    return true;
}

static bool do_x(Parser& P) {
    if (P.ntok < 2) { fail(P, "#X without a word"); return false; }
    Document* d = P.d;
    uint32_t c = P.cur;
    if (str_tok(P, 1, "obj")) {
        if (P.ntok < 5) { fail(P, "#X obj without a class"); return false; }
        uint32_t a0, an;
        if (!add_atoms(P, 4, &a0, &an)) return false;
        add_node(P, c, N_OBJ, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        return true;
    }
    if (str_tok(P, 1, "msg")) {
        uint32_t a0 = 0, an = 0;
        if (P.ntok > 4 && !add_atoms(P, 4, &a0, &an)) return false;
        add_node(P, c, N_MSG, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        return true;
    }
    if (str_tok(P, 1, "floatatom")) {
        uint32_t a0 = 0, an = 0;
        if (P.ntok > 4 && !add_atoms(P, 4, &a0, &an)) return false;
        add_node(P, c, N_FLOATATOM, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        return true;
    }
    if (str_tok(P, 1, "symbolatom")) {
        uint32_t a0 = 0, an = 0;
        if (P.ntok > 4 && !add_atoms(P, 4, &a0, &an)) return false;
        add_node(P, c, N_SYMBOLATOM, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        return true;
    }
    if (str_tok(P, 1, "connect")) {
        if (P.ntok < 6) { fail(P, "#X connect needs four numbers"); return false; }
        if (d->n_conns >= PD_MAX_CONNS) { fail(P, "too many connections"); return false; }
        Conn& k = d->conns[d->n_conns++];
        k.from = (uint32_t)tok_int(P, 2);
        k.out = (uint32_t)tok_int(P, 3);
        k.to = (uint32_t)tok_int(P, 4);
        k.in = (uint32_t)tok_int(P, 5);
        k.canvas = c;
        d->canvases[c].n_conns++;
        return true;
    }
    if (str_tok(P, 1, "restore")) {
        if (c == 0) { fail(P, "#X restore without a subpatch"); return false; }
        uint32_t child = c;
        uint32_t parent = d->canvases[child].parent_canvas;
        uint32_t a0, an;
        // keep the "pd name" words as the subpatch node's atoms
        if (P.ntok > 5) { if (!add_atoms(P, 5, &a0, &an)) return false; }
        else { a0 = d->n_atoms; an = 0; }
        uint32_t idx = add_node(P, parent, N_SUBPATCH, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        d->nodes[idx].child_canvas = child;
        d->canvases[child].parent_node = idx;
        P.cur = parent;
        return true;
    }
    if (str_tok(P, 1, "text") || str_tok(P, 1, "coords") || str_tok(P, 1, "declare") ||
        str_tok(P, 1, "array") || str_tok(P, 1, "pop")) {
        return true;
    }
    // any other box kind: keep its place in the connect numbering, builder will report it
    {
        uint32_t a0 = 0, an = 0;
        if (P.ntok > 3 && !add_atoms(P, 3, &a0, &an)) return false;
        add_node(P, c, N_UNKNOWN, (uint16_t)tok_int(P, 2), (uint16_t)tok_int(P, 3), a0, an);
        return true;
    }
}

static bool do_stmt(Parser& P) {
    if (P.ntok == 0 || P.toks[0].is_num) return true;   // stray record, ignore
    if (str_tok(P, 0, "#N")) {
        if (!str_tok(P, 1, "canvas")) return true;       // #N struct etc: ignore
        if (P.d->n_canvases == 0) {
            Canvas& cv = P.d->canvases[0];
            cv.first_node = cv.last_node = PD_NONE; cv.n_nodes = 0; cv.n_conns = 0;
            cv.parent_node = PD_NONE; cv.parent_canvas = PD_NONE;
            P.d->n_canvases = 1;
            P.cur = 0;
            return true;
        }
        if (P.d->n_canvases >= PD_MAX_CANVASES) { fail(P, "too many canvases"); return false; }
        uint32_t c = P.d->n_canvases++;
        Canvas& cv = P.d->canvases[c];
        cv.first_node = cv.last_node = PD_NONE; cv.n_nodes = 0; cv.n_conns = 0;
        cv.parent_node = PD_NONE; cv.parent_canvas = P.cur;
        P.cur = c;
        return true;
    }
    if (str_tok(P, 0, "#X")) return do_x(P);
    if (str_tok(P, 0, "#A")) return true;                // array data: not yet supported
    return true;                                          // unknown record: ignore
}

} // namespace

bool pd_parse(const char* src, uint32_t len, Document* doc, PdError* err) {
    err_clear(err);
    doc->n_atoms = doc->n_nodes = doc->n_conns = doc->n_canvases = doc->n_chars = 0;
    doc->ok = 0;
    Parser P;
    P.d = doc; P.e = err; P.s = src; P.n = len; P.p = 0; P.line = 1;
    P.cur = 0; P.ntok = 0; P.stmt_line = 1;
    while (P.p < P.n) {
        P.stmt_line = P.line;
        if (!read_stmt(P)) {
            if (err->len) return false;
            break;                                        // end of input
        }
        if (err->len) return false;
        if (!do_stmt(P)) return false;
        if (err->len) return false;
    }
    if (doc->n_canvases == 0) { fail_at(P, "no canvas in file", 1); return false; }
    if (P.cur != 0) { fail_at(P, "subpatch not closed (missing #X restore)", P.line); return false; }
    doc->ok = 1;
    return true;
}

uint32_t pd_canvas_node(const Document* doc, uint32_t c, uint32_t local) {
    if (c >= doc->n_canvases) return PD_NONE;
    for (uint32_t i = doc->canvases[c].first_node; i != PD_NONE; i = doc->nodes[i].next)
        if (doc->nodes[i].local == local) return i;
    return PD_NONE;
}

} // namespace pd
