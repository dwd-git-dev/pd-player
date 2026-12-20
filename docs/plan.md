# pdgo plan (path C: raw `.pd` on the unit)

Status: prototype implemented. Host tests and Blackfin pack checks pass; a
single tone plays in op1emu. The curated multi-object patches still exceed the
engine cycle budget, so this is not yet a performance-complete release.

## What the product is

One pack (`pdgo.pack`) is installed once. `.pd` files are copied into its
folder, which is listed in disk mode. The pack page lists the files and loads a
selected patch. No computer converter, rebuild, or blob format is required.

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
- A future cost estimator could sum each object's worst-case cost and state
  size at load and refuse patches over budget, with the reason on the page.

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
5. **Pack glue** (`pack/pdgo.cpp`): recipe and card, memory asks, page, file
   listing and reading (`op1f_list`, `op1f_read`), frame-thread patch switching,
   and per-block input values.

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

**0. Foundations (implemented)**
Fixed point, tables, parser, builder, Tier 0 objects, runner, host harness,
tests. Exit: patches render on the computer and tests pass.

**1. Effect pack**
Recipe (`kind: effect`, level 8), memory ask, page that lists `.pd` files in the
pack folder, `op1f_read` of the chosen file, parse + build on the frame thread,
run from `process`, errors shown on the page. Implemented; host glue tests pass.

**2. Engine host (prototype)**
Same runtime behind a level 9 `engine` ask: per-voice state from
`voice_bytes`, note/velocity/gate from `Op1fVoiceBlock`, six voices. Exit:
single-tone playback in op1emu. Multi-object patches still exceed the declared
40,000-cycle-per-voice budget and may switch the engine off.

**3. Library growth**
Tier 1: `delwrite~`, `delread~`, `vd~`, `bp~`/`biquad~` (fixed-point coefficient
math: table lookup + Newton reciprocal), `abs~`, `max~`, `min~`, `sqrt~`,
`wrap~`, `cos~`. Tier 2: `tabosc4~`, `tabread~`, `tabread4~`, `tabwrite~`,
tables from `#A` data. Then control objects (`metro`, `delay`, `select`,
`spigot`, `trigger`, `pack`, `unpack`, `random`, `until`), a bounded message
interpreter. Then `expr~` subset, disk samples, MIDI.

**4. Polish**
Patch browser, saved selection, help/labels for the eight engine controls,
presets, and community notes.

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
- Add help/labels for the eight current controls (`k1`...`k8`). More than eight
  engine parameters would require a different SDK interface.
- How to choose a patch on the page (knob list, list page, remembered choice).
- Cycle cost table per object: measured where on a unit, estimated before.
