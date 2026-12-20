#pragma once
// Pure Data ".pd" text format -> Document. No allocation, no float: the caller
// supplies the Document (host: one big struct; unit: inside a memory ask).
#include "pd_text.h"

namespace pd {

enum {
    PD_MAX_ATOMS = 65536,
    PD_MAX_NODES = 8192,
    PD_MAX_CONNS = 32768,
    PD_MAX_CANVASES = 512,
    PD_MAX_CHARS = 262144,
    PD_NONE = 0xffffffffu
};

enum NodeKind : uint8_t {
    N_OBJ = 1,       // #X obj    atoms[0] = class, then arguments
    N_MSG = 2,       // #X msg    atoms = message tokens
    N_FLOATATOM = 3, // #X floatatom x y ...
    N_SYMBOLATOM = 4,
    N_SUBPATCH = 5,  // #X restore ... pd name (child canvas in child_canvas)
    N_UNKNOWN = 6    // a box kind not handled (listbox, ...); keeps connect numbering
};

struct Atom {
    int32_t num;        // Q16.16 when is_num
    uint32_t off;       // symbol bytes in Document::chars when !is_num
    uint16_t len;
    uint8_t is_num;
    uint8_t pad;
};

struct Node {
    uint8_t kind;
    uint16_t x, y;
    uint32_t atom0, natoms;
    uint32_t canvas;        // owning canvas index
    uint32_t child_canvas;  // N_SUBPATCH: index of the inner canvas
    uint32_t next;          // next node of the same canvas, in file order (PD_NONE ends)
    uint32_t local;         // index within its canvas, as "#X connect" counts them
};

struct Conn {
    uint32_t from, out, to, in;   // local node indices within one canvas
    uint32_t canvas;
};

struct Canvas {
    uint32_t first_node, last_node, n_nodes;   // direct nodes, in file order
    uint32_t n_conns;             // connections are listed per canvas and scanned by canvas
    uint32_t parent_node;         // N_SUBPATCH node in the parent, PD_NONE for the root
    uint32_t parent_canvas;
};

struct Document {
    Atom atoms[PD_MAX_ATOMS]; uint32_t n_atoms;
    Node nodes[PD_MAX_NODES]; uint32_t n_nodes;
    Conn conns[PD_MAX_CONNS]; uint32_t n_conns;
    Canvas canvases[PD_MAX_CANVASES]; uint32_t n_canvases;
    char chars[PD_MAX_CHARS]; uint32_t n_chars;
    uint8_t ok;
};

// Parse `src` (len bytes) into `doc`. Returns true on success; on failure fills
// `err` (with the line number) and returns false. Document memory is big; make
// it static, heap or a memory ask, never a stack local on the audio thread.
bool pd_parse(const char* src, uint32_t len, Document* doc, PdError* err);

// Find the node that is the `local`-th direct node of canvas `c`, or PD_NONE.
uint32_t pd_canvas_node(const Document* doc, uint32_t c, uint32_t local);

// Number parsing shared with tests: a token (len bytes) as Q16.16. Returns true
// when the whole token is a number.
bool pd_parse_number(const char* s, uint16_t len, int32_t* out_q16);

} // namespace pd
