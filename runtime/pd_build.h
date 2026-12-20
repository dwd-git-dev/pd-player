#pragma once
// .pd Document -> Program. Reports unsupported or invalid patches with the
// box name and its canvas position. All memory is supplied by the caller:
// `Program` is the built patch, `PdWork` is build scratch (both may live in a
// memory ask on the unit; never put them on a 1 KiB stack).
#include "pd_parse.h"
#include "pd_program.h"

namespace pd {

struct PdWork {
    uint16_t val_of[PD_MAX_NODES];    // control outlet 0 -> val id (PD_NO_VAL none)
    int16_t buf0[PD_MAX_NODES];       // audio outlet 0 -> buffer id (-1 none)
    int16_t buf1[PD_MAX_NODES];       // audio outlet 1 -> buffer id (-1 none)
    int16_t obj_of[PD_MAX_NODES];     // doc node -> obj index (-1 none)
    int16_t node_of_obj[PD_MAX_OBJS]; // obj index -> doc node
    uint8_t kind[PD_MAX_NODES];       // BK_*
    uint8_t visit[PD_MAX_NODES];      // control recursion guard
    uint16_t indeg[PD_MAX_OBJS];
    uint8_t done[PD_MAX_OBJS];
};

// Build `doc` for 44.1 kHz / 64-frame blocks (effect) or 88.2 kHz / 128-frame
// blocks (engine). On failure returns false with a message in `err`.
bool pd_build(const Document* doc, uint8_t is_engine, PdWork* work, Program* prog, PdError* err);

} // namespace pd
