# pdgo plan (path C: raw `.pd` on the unit)

Status: draft, chosen direction. Nothing built for the unit yet.

## What the product is

One pack (`pdgo.pack`) is installed on the unit once. The owner copies `.pd`
files into the pack's folder (the disk mode shows it). A page in the pack lists
them. Picking one loads it on the unit and plays it. No computer converter, no
rebuild, no blob format.

The same pack offers the player as:

- an **effect** (open-field level 8): audio in, audio out, run on a synth sound
  or the master. 64 frames a block at 44.1 kHz, 84,000 cycles a call, state up
  to 8 MiB. `adc~` is the input, `dac~` the output.
- an **engine** (level 9): one instance per voice, six voices, 128 frames a
  block at 88.2 kHz, 40,000 cycles a render, 1 MiB of voice memory a voice. The
  unit does notes, envelope, velocity, pan and mix. A patch reads the voice
  through `notein`/`mtof` (or `r pitch`/`r gate`).

One card of level 9 may carry both ask kinds (`tools/pack_build.py`: a card of
level 9 holds all the ask kinds; level 10 adds only `op1f_param_heard`).

## Why this path

The hard, shared work of every option is the same: a fixed-point object library
and Pd's semantics. The three options differ only in where the graph is built
and how a patch gets in:

- **A. Converter -> packs**: someone builds a pack per patch; the device never
  sees a `.pd` file. Not a player.
- **B. Converter -> `.pdb` blobs on unit**: a computer step is still needed.
- **C. Raw `.pd` on unit**: copy, pick, play. This is what is chosen.

C is realistic because:

- `sf2go` already reads a file from its pack folder, parses a binary format on
  the unit, builds structures in a memory ask and drives a page. `.pd` is a
  flat text format, simpler.
- `runtime/` is portable integer C++: no float, no `malloc`, no variable
  division, no 64-bit multiply. The same files build for the host (now) and for
  the Blackfin (later).
- The loader can sum each object's worst-case cost and state size at load and
  refuse a patch over the declared budget, with the reason on the page.

## The pieces

```
.pd file --parse--> document (canvases, boxes, connections)
          --build--> program (audio objects in schedule order, value nodes,
                     state layout, buffers, constants for the rate)
          --run----> samples, one block at a time
```

1. **Parser** (`runtime/pd_parse.*`): `.pd` text -> `Document`. Handles
   `#N canvas`, `#X obj`, `#X msg`, `#X floatatom`, `#X symbolatom`, `#X text`,
   `#X connect`, `#X restore ... pd name` (subpatches), `#X coords`,
   `#X declare` (ignored). Integer-only number parsing into Q16.16. No
   allocation: all pools are fixed-size arrays in the document.
2. **Builder** (`runtime/pd_build.*`, `runtime/pd_program.h`): flattens
   subpatches through `inlet~`/`outlet~` and `inlet`/`outlet`, resolves objects
   against the library, turns control connections into value nodes (constants,
   `r k1`..`r k8`, `r pitch/gate/vel/note`, `notein`, `mtof`, `+ - * /` by
   constant, message boxes, number boxes), assigns buffers and state offsets,
   topologically sorts audio objects, computes state use, rejects loops and
   unknown objects with a message naming the box and its position.
3. **Object library** (`runtime/pd_run.cpp`, types in `runtime/pd_program.h`):
   one handler per object, fixed point. See `docs/pd-subset.md` for the list
   built so far and the tiers.
4. **Runner** (`runtime/pd_run.*`): evaluates value nodes once a block, runs the
   scheduled handlers, writes output. `pd_build` / `pd_run` /
   `pd_program_bytes` / `pd_instance_bytes` are the whole interface.
5. **Unit glue** (not written yet): pack recipe and card, memory asks, page,
   file listing and chunked reading (`op1f_list`, `op1f_read`, `op1f_read_part`),
   switching patches on the frame thread, per-block input values.

## Fixed-point format

- **Audio**: Q3.28, range about -8 to +8 (`aic`). Internal headroom lets Pd
  patches work at +/-2 (for example `phasor~ -> *~ 2 -> -~ 1`). `adc~` converts
  the unit's Q1.31 input by `>> 3`; `dac~` converts back with saturation.
- **Control**: Q16.16 (`q16`), range +/-32768.
- **Multiply**: `mul16(a,b) = (a*b) >> 16` (Q16.16 x Q16.16, and Q3.28 x Q16.16
  for a signal and a gain), `mul28(a,b) = (a*b) >> 28` (Q3.28 x Q3.28). Both
  are built from 16-bit partial products; no 64-bit multiply. Host tests check
  them against an `int64_t` reference.
- **Division**: never at runtime. The builder turns division by a constant into
  a multiply by a Q16.16 reciprocal and rejects division by anything else.
- **Rate constants**: the builder picks baked constants for 44,100 or 88,200 Hz
  (phase step, radians per Hz, one-pole table); the same handler code runs at
  either rate.

## Phases

**0. Foundations (done in this draft, host only)**
Fixed point, tables, parser, builder, Tier 0 objects, runner, host harness,
tests. Exit: patches render on the computer and tests pass.

**1. Effect pack, first unit build**
Recipe (`kind: effect`, level 8), memory ask, page that lists `.pd` files in the
pack folder, `op1f_read` of the chosen file, parse + build on the frame thread
in chunks, run from `process`, errors shown on the page. Exit: owner installs
and hears a dropped patch through a synth.

**2. Engine host**
Same runtime behind a level 9 `engine` ask: per-voice state from
`voice_bytes`, note/velocity/gate from `Op1fVoiceBlock`, six voices. Exit:
owner plays a dropped synth patch from the keys.

**3. Library growth**
Tier 1: `delwrite~`, `delread~`, `vd~`, `bp~`/`biquad~` (fixed-point coefficient
math: table lookup + Newton reciprocal), `abs~`, `max~`, `min~`, `sqrt~`,
`wrap~`, `cos~`. Tier 2: `tabosc4~`, `tabread~`, `tabread4~`, `tabwrite~`,
tables from `#A` data. Then control objects (`metro`, `delay`, `select`,
`spigot`, `trigger`, `pack`, `unpack`, `random`, `until`), a bounded message
interpreter. Then `expr~` subset, disk samples, MIDI.

**4. Polish**
Patch browser, saved selection, knob labels, presets, community notes.

## Known limitations to state plainly

- Only objects in the library. Unknown objects are reported by name at load.
- `expr`/`expr~`, `poly`, `clone`, externals (`else`, `cyclone`, ...), `block~`,
  GUI objects are not supported. GUI objects are ignored; knobs arrive through
  `r k1`...`r k8` (or declared bindings, later).
- Signals saturate at +/-8 internally and +/-1 at `dac~`.
- Engine per-voice memory is fixed by the pack's declared `voice_bytes`; the
  loader refuses patches that need more. Engine cycles are tight (312 per frame
  a voice): small patches only. Effects have 1,312 per frame.
- Patches written for 44.1 kHz run at 88.2 kHz as an engine. The library derives
  filter and phase constants from the rate; anything counted in samples differs.

## Open questions

- Pack name and folder (`pdgo`), and whether effect and engine are one pack.
- Knob naming and ranges: `k1`...`k8` raw Q16.16, or a sidecar `.pdgo` metadata
  line in the patch (comments at the top) giving names and ranges.
- How to choose a patch on the page (knob list, list page, remembered choice).
- Cycle cost table per object: measured where on a unit, estimated before.
