#include "pd_build.h"

namespace pd {

namespace {

enum { BK_SKIP = 1, BK_AUDIO = 2, BK_CTL = 3 };

struct B {
    const Document* d;
    Program* p;
    PdWork* w;
    PdError* e;
    uint8_t engine;
};

// ---------------------------------------------------------------- messages

void err_atom(PdError* e, const Document* d, const Atom& a) {
    if (a.is_num) { err_int(e, a.num >> 16); return; }
    for (uint16_t i = 0; i < a.len; ++i) err_ch(e, d->chars[a.off + i]);
}

// "<box> at x,y: <msg>", where <box> is the class name or the box kind.
void err_box(B& b, uint32_t n, const char* msg) {
    err_clear(b.e);
    const Node& nd = b.d->nodes[n];
    if (nd.kind == N_OBJ && nd.natoms > 0) err_atom(b.e, b.d, b.d->atoms[nd.atom0]);
    else if (nd.kind == N_MSG) err_str(b.e, "message box");
    else if (nd.kind == N_FLOATATOM) err_str(b.e, "number box");
    else if (nd.kind == N_SUBPATCH) err_str(b.e, "subpatch");
    else err_str(b.e, "box");
    err_str(b.e, " at ");
    err_int(b.e, nd.x); err_ch(b.e, ','); err_int(b.e, nd.y);
    err_str(b.e, ": ");
    err_str(b.e, msg);
}

const Atom& atom_of(const Document* d, uint32_t n, uint32_t i) { return d->atoms[d->nodes[n].atom0 + i]; }

bool is_obj(const Document* d, uint32_t n) { return d->nodes[n].kind == N_OBJ && d->nodes[n].natoms > 0; }

Str cls_of(const Document* d, uint32_t n) {
    const Atom& a = d->atoms[d->nodes[n].atom0];
    Str s = { a.off, a.len };
    return s;
}

bool cls_is(const Document* d, uint32_t n, const char* lit) {
    return is_obj(d, n) && !d->atoms[d->nodes[n].atom0].is_num && str_eq(d->chars, cls_of(d, n), lit);
}

bool cls_in(const Document* d, uint32_t n, const char* a, const char* b2) {
    return cls_is(d, n, a) || cls_is(d, n, b2);
}

uint32_t nargs(const Document* d, uint32_t n) { return d->nodes[n].natoms - 1; }
const Atom& arg_of(const Document* d, uint32_t n, uint32_t i) { return atom_of(d, n, i + 1); }

// Numeric argument i: 1 = number, 0 = absent, -1 = not a number (error set).
int arg_num(B& b, uint32_t n, uint32_t i, int32_t* out) {
    if (i >= nargs(b.d, n)) return 0;
    const Atom& a = arg_of(b.d, n, i);
    if (!a.is_num) { err_box(b, n, "argument must be a number"); return -1; }
    *out = a.num;
    return 1;
}

// ------------------------------------------------------------- connections

// First connection into (canvas, to_local, inlet). from_node is resolved to a
// document node index in the same canvas.
bool find_src(const Document* d, uint32_t canvas, uint32_t to_local, uint32_t inlet,
              uint32_t* from_node, uint32_t* from_out) {
    for (uint32_t i = 0; i < d->n_conns; ++i) {
        const Conn& k = d->conns[i];
        if (k.canvas != canvas || k.to != to_local || k.in != inlet) continue;
        uint32_t fn = pd_canvas_node(d, canvas, k.from);
        if (fn == PD_NONE) return false;
        *from_node = fn; *from_out = k.out;
        return true;
    }
    return false;
}

bool is_inlet_box(const Document* d, uint32_t n) { return cls_in(d, n, "inlet~", "inlet"); }
bool is_outlet_box(const Document* d, uint32_t n) { return cls_in(d, n, "outlet~", "outlet"); }

// The `rank`-th inlet (or outlet) box of a canvas, counting inlet~ and inlet
// together (and outlet~ and outlet together) in file order.
uint32_t boundary_box(const Document* d, uint32_t canvas, bool inlet, uint32_t rank) {
    uint32_t seen = 0;
    for (uint32_t n = d->canvases[canvas].first_node; n != PD_NONE; n = d->nodes[n].next) {
        if (!inlet && !is_outlet_box(d, n)) continue;
        if (inlet && !is_inlet_box(d, n)) continue;
        if (seen == rank) return n;
        ++seen;
    }
    return PD_NONE;
}

uint32_t boundary_rank(const Document* d, uint32_t n) {
    const Node& nd = d->nodes[n];
    bool inlet = is_inlet_box(d, n);
    uint32_t seen = 0;
    for (uint32_t m = d->canvases[nd.canvas].first_node; m != PD_NONE; m = d->nodes[m].next) {
        if (m == n) return seen;
        if (inlet ? is_inlet_box(d, m) : is_outlet_box(d, m)) ++seen;
    }
    return 0xffffu;
}

// Follow wires through outlet~/outlet, subpatch outlets and inlet~/inlet up
// to the real producing box. Returns PD_NONE when the port is unconnected.
uint32_t resolve_src(B& b, uint32_t n, uint32_t out) {
    const Document* d = b.d;
    for (int guard = 0; guard < 256; ++guard) {
        const Node& nd = d->nodes[n];
        if (nd.kind == N_SUBPATCH) {
            uint32_t o = boundary_box(d, nd.child_canvas, false, out);
            if (o == PD_NONE) { err_box(b, n, "subpatch has no such outlet"); return PD_NONE; }
            uint32_t fn, fo;
            if (!find_src(d, nd.child_canvas, d->nodes[o].local, 0, &fn, &fo)) return PD_NONE;
            n = fn; out = fo;
            continue;
        }
        if (is_obj(d, n) && is_outlet_box(d, n)) {
            uint32_t fn, fo;
            if (!find_src(d, nd.canvas, nd.local, 0, &fn, &fo)) return PD_NONE;
            n = fn; out = fo;
            continue;
        }
        if (is_obj(d, n) && is_inlet_box(d, n)) {
            uint32_t c = nd.canvas;
            uint32_t parent = d->canvases[c].parent_node;
            if (parent == PD_NONE) { err_box(b, n, "inlet outside a subpatch"); return PD_NONE; }
            uint32_t fn, fo;
            uint32_t rank = boundary_rank(d, n);
            if (!find_src(d, d->canvases[c].parent_canvas, d->nodes[parent].local, rank, &fn, &fo))
                return PD_NONE;
            n = fn; out = fo;
            continue;
        }
        return n;
    }
    err_box(b, n, "subpatch wiring is too deep");
    return PD_NONE;
}

// What arrives at one inlet of a box: NONE, an audio buffer or a control val.
enum SrcKind : uint8_t { S_NONE = 0, S_AUDIO = 1, S_CTL = 2 };

struct Src {
    uint8_t kind;
    int16_t buf;      // S_AUDIO
    uint16_t val;     // S_CTL
    uint32_t node;    // producing node
    uint32_t outlet;
};

bool inlet_src(B& b, uint32_t n, uint32_t inlet, Src* s, bool* ok) {
    *ok = true;
    s->kind = S_NONE; s->buf = -1; s->val = PD_NO_VAL; s->node = PD_NONE; s->outlet = 0;
    uint32_t fn, fo;
    const Node& nd = b.d->nodes[n];
    if (!find_src(b.d, nd.canvas, nd.local, inlet, &fn, &fo)) return false;
    uint32_t src = resolve_src(b, fn, fo);
    if (b.e->len) { *ok = false; return false; }
    if (src == PD_NONE) return false;
    uint8_t k = b.w->kind[src];
    s->node = src; s->outlet = fo;
    if (k == BK_AUDIO) {
        if (b.w->obj_of[src] < 0) { *ok = false; err_box(b, n, "signal comes from an ignored object"); return false; }
        int16_t buf = fo == 0 ? b.w->buf0[src] : b.w->buf1[src];
        if (buf < 0) { *ok = false; err_box(b, n, "source has no signal on that outlet"); return false; }
        s->kind = S_AUDIO; s->buf = buf;
        return true;
    }
    if (k == BK_CTL) { s->kind = S_CTL; return true; }
    *ok = false;
    err_box(b, n, "signal comes from an ignored object");
    return false;
}

// ---------------------------------------------------------- control values

uint16_t new_val(B& b, uint8_t kind, uint16_t a, uint16_t bb, int32_t k) {
    Program* p = b.p;
    if (p->n_vals >= PD_MAX_VALS) { err_str(b.e, "too many control values (limit 256)"); return PD_NO_VAL; }
    uint16_t id = p->n_vals++;
    Val& v = p->vals[id];
    v.kind = kind; v.a = a; v.b = bb; v.k = k; v.pad = 0;
    return id;
}

uint16_t const_val(B& b, int32_t k) {
    if (!b.e->len) return new_val(b, V_CONST, 0, 0, k);
    return PD_NO_VAL;
}

uint16_t val_of(B& b, uint32_t n);

// Control value arriving at inlet `inlet` of box n (PD_NO_VAL if unconnected).
uint16_t inlet_val(B& b, uint32_t n, uint32_t inlet, bool* ok) {
    *ok = true;
    Src s;
    if (!inlet_src(b, n, inlet, &s, ok)) return PD_NO_VAL;
    if (!*ok) return PD_NO_VAL;
    if (s.kind != S_CTL) { *ok = false; err_box(b, n, "inlet takes a control value, not a signal"); return PD_NO_VAL; }
    return val_of(b, s.node);
}

bool name_is(const Document* d, Str name, const char* lit) { return str_eq(d->chars, name, lit); }

bool indexed_receiver(const Document* d, Str name, const char* prefix, uint16_t prefix_len,
                      uint16_t* index) {
    if (name.len <= prefix_len) return false;
    for (uint16_t i = 0; i < prefix_len; ++i)
        if (d->chars[name.off + i] != prefix[i]) return false;
    uint16_t value = 0;
    for (uint16_t i = prefix_len; i < name.len; ++i) {
        char c = d->chars[name.off + i];
        if (c < '0' || c > '9') return false;
        uint16_t digit = (uint16_t)(c - '0');
        if (i == prefix_len) {
            if (digit == 0u) return false;
            value = digit;
        } else {
            if (value != 1u || digit > 6u) return false;
            value = (uint16_t)(value * 10u + digit);
        }
    }
    if (value == 0) return false;
    *index = (uint16_t)(value - 1u);
    return true;
}

uint16_t receiver_val(B& b, uint32_t n, const Atom& a) {
    if (a.is_num) { err_box(b, n, "r needs a name such as r k1"); return PD_NO_VAL; }
    Str name = { a.off, a.len };
    const Document* d = b.d;
    uint16_t index;
    if (indexed_receiver(d, name, "k", 1, &index))
        return new_val(b, V_KNOB, 0, 0, index);
    if (indexed_receiver(d, name, "click", 5, &index))
        return new_val(b, V_CLICK, 0, 0, index);
    if (name_is(d, name, "pitch")) return new_val(b, V_PITCH, 0, 0, 0);
    if (name_is(d, name, "gate")) return new_val(b, V_GATE, 0, 0, 0);
    if (name_is(b.d, name, "vel")) return new_val(b, V_VEL, 0, 0, 0);
    if (name_is(d, name, "note")) return new_val(b, V_NOTE, 0, 0, 0);
    err_clear(b.e);
    err_str(b.e, "receiver '");
    for (uint16_t i = 0; i < a.len && i < 24; ++i) err_ch(b.e, d->chars[a.off + i]);
    err_str(b.e, "' is not bound (use k1..k16, click1..click16, pitch, gate, vel, note)");
    return PD_NO_VAL;
}

uint16_t arith_val(B& b, uint32_t n) {
    const Document* d = b.d;
    bool ok = true;
    uint16_t a = inlet_val(b, n, 0, &ok);
    if (!ok || b.e->len) return PD_NO_VAL;
    if (a == PD_NO_VAL) a = const_val(b, 0);
    if (b.e->len) return PD_NO_VAL;
    uint16_t bv = inlet_val(b, n, 1, &ok);
    if (!ok || b.e->len) return PD_NO_VAL;
    int32_t k = 0;
    int have_arg = arg_num(b, n, 0, &k);
    if (have_arg < 0) return PD_NO_VAL;
    bool div = cls_is(d, n, "/");
    if (bv != PD_NO_VAL) {
        if (div) { err_box(b, n, "/ divisor must be a constant argument, not a varying value"); return PD_NO_VAL; }
    } else {
        if (!have_arg) {
            if (div) { err_box(b, n, "/ needs a constant divisor, for example / 2"); return PD_NO_VAL; }
            bv = const_val(b, 0);
        } else {
            bv = const_val(b, k);
        }
        if (b.e->len) return PD_NO_VAL;
    }
    if (div) {
        if (!have_arg || k == 0) { err_box(b, n, "division by zero"); return PD_NO_VAL; }
        return new_val(b, V_DIVC, a, 0, recip_q16(k));
    }
    if (cls_is(d, n, "+")) return new_val(b, V_ADD, a, bv, 0);
    if (cls_is(d, n, "-")) return new_val(b, V_SUB, a, bv, 0);
    return new_val(b, V_MUL, a, bv, 0);
}

// Value node id produced by control box n (created on first use).
uint16_t val_of(B& b, uint32_t n) {
    PdWork* w = b.w;
    if (w->val_of[n] != PD_NO_VAL) return w->val_of[n];
    if (w->visit[n]) { err_box(b, n, "control loop"); return PD_NO_VAL; }
    w->visit[n] = 1;
    const Document* d = b.d;
    const Node& nd = d->nodes[n];
    uint16_t id = PD_NO_VAL;
    if (nd.kind == N_MSG) {
        if (nd.natoms != 1 || !d->atoms[nd.atom0].is_num) {
            err_box(b, n, "message box must hold one number for now");
        } else {
            id = new_val(b, V_CONST, 0, 0, d->atoms[nd.atom0].num);
        }
    } else if (nd.kind == N_FLOATATOM) {
        bool ok = true;
        uint16_t a = inlet_val(b, n, 0, &ok);
        if (!ok || b.e->len) return PD_NO_VAL;
        id = a != PD_NO_VAL ? a : const_val(b, 0);
    } else if (nd.kind == N_OBJ) {
        if (cls_is(d, n, "r")) {
            if (nd.natoms < 2) err_box(b, n, "r needs a receive name");
            else id = receiver_val(b, n, atom_of(d, n, 1));
        } else if (cls_is(d, n, "notein")) {
            id = new_val(b, V_NOTE, 0, 0, 0);
        } else if (cls_is(d, n, "mtof")) {
            bool ok = true;
            uint16_t a = inlet_val(b, n, 0, &ok);
            if (!ok || b.e->len) return PD_NO_VAL;
            if (a == PD_NO_VAL) a = const_val(b, 0);
            if (b.e->len) return PD_NO_VAL;
            id = new_val(b, V_MTOF, a, 0, 0);
        } else if (cls_is(d, n, "+") || cls_is(d, n, "-") || cls_is(d, n, "*") || cls_is(d, n, "/")) {
            id = arith_val(b, n);
        } else {
            err_box(b, n, "not a control object");
        }
    } else {
        err_box(b, n, "not a control object");
    }
    if (b.e->len) return PD_NO_VAL;
    w->val_of[n] = id;
    return id;
}

// ---------------------------------------------------------- audio objects

bool is_gui(const Document* d, uint32_t n) {
    static const char* const G[] = { "bng", "tgl", "nbx", "hsl", "vsl", "hradio", "vradio", "cnv", "my_canvas" };
    for (unsigned i = 0; i < sizeof(G) / sizeof(G[0]); ++i) if (cls_is(d, n, G[i])) return true;
    return false;
}

bool is_ctl_class(const Document* d, uint32_t n) {
    return cls_in(d, n, "r", "notein") || cls_is(d, n, "mtof") ||
           cls_is(d, n, "+") || cls_is(d, n, "-") || cls_is(d, n, "*") || cls_is(d, n, "/");
}

// Creates the object for audio box n, allocates its outlet buffers and state.
bool make_obj(B& b, uint32_t n) {
    const Document* d = b.d;
    Program* p = b.p;
    int32_t a0 = 0, a1 = 0;
    PdObj o;
    for (int i = 0; i < 4; ++i) o.p[i] = 0;
    o.in[0] = o.in[1] = -1; o.out[0] = o.out[1] = -1;
    o.ctl[0] = o.ctl[1] = PD_NO_VAL;
    o.state = 0; o.flags = 0; o.pad = 0;
    uint8_t nout = 0, sw = 0;
    int r0, r1;

    if (cls_in(d, n, "osc~", "phasor~")) {
        o.type = cls_is(d, n, "osc~") ? O_OSC : O_PHASOR;
        nout = 1; sw = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        o.p[0] = a0;
    } else if (cls_is(d, n, "noise~")) {
        o.type = O_NOISE; nout = 1; sw = 1;
    } else if (cls_is(d, n, "sig~")) {
        o.type = O_SIG; nout = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        o.p[0] = a0;
    } else if (cls_is(d, n, "line~")) {
        o.type = O_LINE; nout = 1; sw = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        o.p[0] = a0;
    } else if (cls_in(d, n, "*~", "+~") || cls_is(d, n, "-~")) {
        o.type = cls_is(d, n, "*~") ? O_MUL : (cls_is(d, n, "+~") ? O_ADD : O_SUB);
        nout = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        o.p[0] = a0;
    } else if (cls_is(d, n, "/~")) {
        o.type = O_DIV; nout = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        if (r0 == 0) { err_box(b, n, "/~ needs a constant divisor, for example /~ 2"); return false; }
        if (a0 == 0) { err_box(b, n, "division by zero"); return false; }
        o.p[0] = recip_q16(a0);
    } else if (cls_is(d, n, "clip~")) {
        o.type = O_CLIP; nout = 1;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        r1 = arg_num(b, n, 1, &a1); if (r1 < 0) return false;
        o.p[0] = r0 ? a0 : -65536;
        o.p[1] = r1 ? a1 : 65536;
        if (o.p[1] < o.p[0]) { err_box(b, n, "clip~ low value is above its high value"); return false; }
    } else if (cls_in(d, n, "lop~", "hip~")) {
        o.type = cls_is(d, n, "lop~") ? O_LOP : O_HIP;
        nout = 1; sw = cls_is(d, n, "lop~") ? 1 : 2;
        r0 = arg_num(b, n, 0, &a0); if (r0 < 0) return false;
        o.p[0] = a0;
    } else if (cls_is(d, n, "dac~")) {
        o.type = O_DAC;
    } else if (cls_is(d, n, "adc~")) {
        if (b.engine) { err_box(b, n, "adc~ has no input in an engine; use it in an effect"); return false; }
        o.type = O_ADC; nout = 2;
    } else {
        err_box(b, n, "not an audio object");
        return false;
    }

    if (p->n_objs >= PD_MAX_OBJS) { err_str(b.e, "too many audio objects (limit 128)"); return false; }
    uint8_t oi = (uint8_t)p->n_objs++;
    o.state = p->n_state_words;
    o.state_words = sw;
    p->n_state_words = (uint16_t)(p->n_state_words + sw);
    for (uint8_t k = 0; k < nout; ++k) {
        if (p->n_bufs >= PD_MAX_BUFS) { err_str(b.e, "too many signal buffers (limit 256)"); return false; }
        int16_t id = (int16_t)p->n_bufs++;
        o.out[k] = id;
        if (k == 0) b.w->buf0[n] = id; else b.w->buf1[n] = id;
    }
    p->objs[oi] = o;
    b.w->obj_of[n] = (int16_t)oi;
    b.w->node_of_obj[oi] = (int16_t)n;
    return true;
}

// Audio inlet `inlet` -> obj.in[slot].
bool wire_audio_in(B& b, PdObj& o, int slot, uint32_t n, uint32_t inlet) {
    Src s; bool ok;
    inlet_src(b, n, inlet, &s, &ok);
    if (!ok) return false;
    if (s.kind == S_AUDIO) o.in[slot] = s.buf;
    else if (s.kind == S_CTL) { err_box(b, n, "signal inlet is connected to a control value"); return false; }
    return true;
}

// Control inlet `inlet` -> obj.ctl[slot].
bool wire_ctl_in(B& b, PdObj& o, int slot, uint32_t n, uint32_t inlet) {
    Src s; bool ok;
    inlet_src(b, n, inlet, &s, &ok);
    if (!ok) return false;
    if (s.kind == S_CTL) {
        uint16_t v = val_of(b, s.node);
        if (b.e->len) return false;
        o.ctl[slot] = v;
    } else if (s.kind == S_AUDIO) {
        err_box(b, n, "control inlet is connected to a signal; signal modulation is not supported here yet");
        return false;
    }
    return true;
}

// *~ +~ -~ right inlet: audio if a signal arrives, else control scalar.
bool wire_right(B& b, PdObj& o, uint32_t n, uint32_t inlet) {
    Src s; bool ok;
    inlet_src(b, n, inlet, &s, &ok);
    if (!ok) return false;
    if (s.kind == S_AUDIO) { o.flags |= OF_RIGHT_SIGNAL; o.in[1] = s.buf; }
    else if (s.kind == S_CTL) {
        uint16_t v = val_of(b, s.node);
        if (b.e->len) return false;
        o.ctl[1] = v;
    }
    return true;
}

bool wire_obj(B& b, uint8_t oi) {
    PdObj& o = b.p->objs[oi];
    uint32_t n = (uint32_t)b.w->node_of_obj[oi];
    switch (o.type) {
    case O_OSC: case O_PHASOR:
        return wire_ctl_in(b, o, 0, n, 0);
    case O_SIG: case O_LINE:
        return wire_ctl_in(b, o, 0, n, 0);
    case O_MUL: case O_ADD: case O_SUB:
        if (!wire_audio_in(b, o, 0, n, 0)) return false;
        return wire_right(b, o, n, 1);
    case O_DIV:
        if (!wire_audio_in(b, o, 0, n, 0)) return false;
        {
            Src s; bool ok;
            inlet_src(b, n, 1, &s, &ok);
            if (!ok) return false;
            if (s.kind != S_NONE) { err_box(b, n, "divisor must be a constant argument on the box, for example /~ 2"); return false; }
        }
        return true;
    case O_CLIP:
        return wire_audio_in(b, o, 0, n, 0);
    case O_LOP: case O_HIP:
        if (!wire_audio_in(b, o, 0, n, 0)) return false;
        return wire_ctl_in(b, o, 0, n, 1);
    case O_DAC: {
        Src s; bool ok;
        inlet_src(b, n, 0, &s, &ok); if (!ok) return false;
        if (s.kind == S_AUDIO) { o.in[0] = s.buf; o.flags |= OF_DAC_L; }
        else if (s.kind == S_CTL) { err_box(b, n, "dac~ takes a signal, not a control value"); return false; }
        inlet_src(b, n, 1, &s, &ok); if (!ok) return false;
        if (s.kind == S_AUDIO) { o.in[1] = s.buf; o.flags |= OF_DAC_R; b.p->has_right = 1; }
        else if (s.kind == S_CTL) { err_box(b, n, "dac~ takes a signal, not a control value"); return false; }
        return true;
    }
    case O_ADC: case O_NOISE:
        return true;
    }
    return true;
}

} // namespace

bool pd_build(const Document* doc, uint8_t is_engine, PdWork* work, Program* prog, PdError* err) {
    err_clear(err);
    prog->ok = 0;
    prog->is_engine = is_engine ? 1 : 0;
    prog->frames = is_engine ? 128 : 64;
    prog->has_right = 0;
    prog->n_vals = 0; prog->n_objs = 0; prog->n_bufs = 0; prog->n_state_words = 0;
    B b = { doc, prog, work, err, prog->is_engine };

    for (uint32_t i = 0; i < PD_MAX_NODES; ++i) {
        work->val_of[i] = PD_NO_VAL; work->buf0[i] = -1; work->buf1[i] = -1;
        work->obj_of[i] = -1; work->kind[i] = 0; work->visit[i] = 0;
    }

    // Pass 1: classify boxes, create audio objects and their buffers.
    for (uint32_t n = 0; n < doc->n_nodes; ++n) {
        const Node& nd = doc->nodes[n];
        if (nd.kind == N_SUBPATCH) continue;
        if (nd.kind == N_UNKNOWN) { err_box(b, n, "box kind not supported"); return false; }
        if (nd.kind == N_SYMBOLATOM) { err_box(b, n, "symbol boxes are not supported"); return false; }
        if (nd.kind == N_MSG || nd.kind == N_FLOATATOM) { work->kind[n] = BK_CTL; continue; }
        if (nd.kind != N_OBJ) { err_box(b, n, "box not supported"); return false; }
        if (nd.natoms == 0 || doc->atoms[nd.atom0].is_num) { err_box(b, n, "object box has no class name"); return false; }
        if (is_inlet_box(doc, n) || is_outlet_box(doc, n)) {
            if (doc->canvases[nd.canvas].parent_node == PD_NONE) {
                err_box(b, n, "inlet/outlet outside a subpatch");
                return false;
            }
            work->kind[n] = BK_SKIP;
            continue;
        }
        if (is_gui(doc, n)) { work->kind[n] = BK_SKIP; continue; }
        if (is_ctl_class(doc, n)) { work->kind[n] = BK_CTL; continue; }
        if (!make_obj(b, n)) return false;
        if (err->len) return false;
        work->kind[n] = BK_AUDIO;
    }

    // Pass 2: wire audio and control inlets.
    for (uint8_t oi = 0; oi < prog->n_objs; ++oi)
        if (!wire_obj(b, oi)) { if (!err->len) err_str(err, "cannot wire object"); return false; }

    // Pass 3: schedule audio objects (Kahn, lowest index first).
    int16_t buf_owner[PD_MAX_BUFS];
    for (uint16_t i = 0; i < prog->n_bufs; ++i) buf_owner[i] = -1;
    for (uint8_t oi = 0; oi < prog->n_objs; ++oi) {
        const PdObj& o = prog->objs[oi];
        for (int k = 0; k < 2; ++k) if (o.out[k] >= 0) buf_owner[o.out[k]] = (int16_t)oi;
    }
    for (uint8_t oi = 0; oi < prog->n_objs; ++oi) {
        const PdObj& o = prog->objs[oi];
        uint16_t deg = 0;
        for (int k = 0; k < 2; ++k) if (o.in[k] >= 0) {
            int16_t src = buf_owner[o.in[k]];
            if (src == (int16_t)oi) {
                err_box(b, (uint32_t)work->node_of_obj[oi], "signal loop (a box feeds itself) is not supported");
                return false;
            }
            ++deg;
        }
        work->indeg[oi] = deg;
        work->done[oi] = 0;
    }
    for (uint16_t step = 0; step < prog->n_objs; ++step) {
        int pick = -1;
        for (uint8_t oi = 0; oi < prog->n_objs; ++oi)
            if (!work->done[oi] && work->indeg[oi] == 0) { pick = oi; break; }
        if (pick < 0) {
            for (uint8_t oi = 0; oi < prog->n_objs; ++oi)
                if (!work->done[oi]) { err_box(b, (uint32_t)work->node_of_obj[oi], "signal loop (feedback) is not supported; delays come later"); break; }
            return false;
        }
        work->done[pick] = 1;
        prog->order[step] = (uint16_t)pick;
        for (uint8_t c = 0; c < prog->n_objs; ++c) {
            if (work->done[c]) continue;
            const PdObj& o = prog->objs[c];
            for (int k = 0; k < 2; ++k) if (o.in[k] >= 0 && buf_owner[o.in[k]] == pick) --work->indeg[c];
        }
    }

    prog->ok = 1;
    return true;
}

} // namespace pd
