# open-field facts pdgo depends on

Source: `C:\temp\test\open-field-repo\docs\` (`packages.md` -> `packs.md`, `base.md`,
`level-6.md`, `level-8.md`, `level-9.md`, `level-10.md`) and
`module/build_r6e_card.h`. Where a page and the header disagree, the header is right.
Re-read them before writing pack code; this page is a summary, not the contract.

## Code rules (the whole pack, not only the audio thread)

From `docs/packs.md`, "What a pack is, once it runs":

- no `malloc`/`new`, `memcpy`/`memset`, `printf`; no library at all;
- no division or remainder by a variable; **no floating point** (the compiler emits
  none; the build fails or the unit stops);
- no object whose constructor runs before the first call.

On the audio thread (`process`/`render`): no log line, no file, no allocation, no waiting,
no firmware calls, no base helpers (an engine's `render` may not even call `op1f_mask`),
at most **1 KiB stack** (`OP1F_STAGE_STACK_MOST`) including callees, write all of `out`.
Sharing between frame function and audio thread is single words (atomic by width);
everything else is handed over through `reset` on the display thread or events.

## Level 8 effect (`process`)

- One instance per place (a sound's effect slot or the master).
- Block: **64 frames at 44,100 Hz**.
- `cycles`: 1 to **84,000** declared (`OP1F_EFFECT_CYCLES_MOST`), about what the unit's
  costliest own effect costs. 84,000 / 64 = 1,312 cycles a frame.
- `state_bytes`: 0 to **8 MiB** a place; `state_align` power of two 4 to 4,096.
- `reset(place, state)` is called on the display thread before the first block and when
  the effect is picked; that is where a memory gets cleared.
- Switched off at that place if 8 calls in one second exceed 2x declared and declared +
  20,000, or one call exceeds 290,000 cycles. A new pick gives it another go.
- Recipe ask (in `card.asks`): `kind: "effect"`, `name`, `cycles`, `state_bytes`,
  `process`, `shown`, `params[8]` (`name`, `low`, `high`, `start`), optional `mono`,
  `tails`, `rides`, `reset`.

## Level 9 engine (`render`)

- The unit owns **6 voices**; `render` is called once per voice per block, voices one at
  a time. It fills one voice's block and nothing else. **Never apply the unit's envelope,
  velocity loudness, pan or mix in `render`.** The unit does those after.
- Block: **128 frames at 88,200 Hz**.
- `cycles`: 1 to **40,000** a render (`OP1F_ENGINE_CYCLES_MOST`), per voice. 40,000 / 128
  = 312 cycles a frame a voice.
- `voice_bytes`: 0 to **1 MiB** a voice (six blocks given, cleared, never returned);
  `voice_memory` is taken at the first frame and counts as one ask.
- `reset(slot, voice, state)` optional, display thread, before the voice's next render.
- Switched off until the next start if 8 renders in a second exceed 2x declared and
  declared + 20,000, or one render exceeds 120,000 cycles.
- `Op1fVoiceBlock` fields (from `module/build_r6e_card.h`; see `examples/pluck`):
  `out` (Q1.31 ints, mono, or interleaved L/R with `OP1F_ENGINE_STEREO`), `frames`,
  `rate`, `values` (8 ints in the pack's own ranges), `step` (phase per frame, a whole
  cycle 2^32; A4 = 21,426,141 at 88.2 kHz), `velocity`, `events` (`OP1F_VOICE_BEGINS`,
  `OP1F_VOICE_ENDS`, `OP1F_VOICE_FRESH`), `state`, `slot`, `voice`.
  A voice may render before any BEGINS: render silence until one comes.
- Engine names: 1-15 chars `a-z 0-9 space - _`, not a unit engine name; 8 engines in all
  packs together. Recipe ask: `kind: "engine"`, `name`, `stereo`, `cycles`,
  `voice_bytes`, `voice_align`, `render`, `reset`, `shown`, `params[8]`.

## Card and helpers

- A card of level 9 holds all ask kinds (stage, memory, places, keeps, effect, engine,
  ...). Level 10 adds `op1f_param_heard` only.
- Level 8 helpers for a page/values: `op1f_param_get`, `op1f_param_set` (frame only),
  `op1f_riding`, `op1f_page_stand_in` (paint the base's blank page).
- Level 10: `op1f_param_heard(card, ask, place, index, &out)` gives the value the sound
  last used (LFO movement included), for drawing.
- Page drawing uses the base's canvas calls (`op1f_paint_box`, `op1f_paint_block`, ...);
  see `examples/pluck`, `examples/crush`, `sf2go` in `open-field-repos/shiibe`.

## Files and folders (where dropped `.pd` files would live)

- A pack that keeps files lists **folders** in its card; the computer sees each shown
  folder at the top of the unit's drive in disk mode, beside the firmware's folders.
- `op1f_list(card, folder, names, room)`: file names in the folder, each followed by a
  zero byte, as many as fit whole.
- `op1f_read(card, folder, name, buffer, bytes)`: whole file. `op1f_write(...)` capped at
  1 MiB. **Frame function only**; the display waits while a file is read (some
  milliseconds for a small file).
- `op1f_read_part(card, folder, name, offset, buffer, bytes)` (weak symbol, base 39+):
  streams; `OP1F_READ_PART_FRAME` = **256 KiB** is the most per call / per frame from base
  68 (an `sf2go` comment: one frame before base 68). `sf2go` uses it to page up to 32 MiB.
- While disk mode is open (`Op1fFrame.disk` != 0) writes are refused with `OP1F_NOT_NOW`
  and reads see what the computer's disk holds; a pack re-reads when `disk` returns to 0.
- Errors: `OP1F_NO_FILE` (-1), `OP1F_TOO_LARGE` (-2), `OP1F_NOT_NOW` (-3),
  `OP1F_NO_FOLDER` (-4).

## Memory asks

- `kind: "memory"`, `bytes` 1 byte to 32 MiB an ask, `align` power of two 4 to 4,096;
  64 asks in all packs together. From base 41 the unit's spare memory (95.75 MiB) is used
  first, then up to 16 MiB of the heap with 8 MiB kept free. Before base 41: 16 MiB for
  all and 16 asks.
- Taken at the base's first frame, cleared a quarter MiB a frame; `op1f_memory(card, ask)`
  answers 0 until it is handed over, then the same value from any thread. Never returned.
- `op1f_memory_2` is a mark for packs that need base 41 limits (more than 16 MiB or more
  asks); without it an older base leaves the pack out.

## Pack room

- N2 (the loader the install page offers): all packs **16 MiB** from `0x85000000`, up to
  **128** pack files. N1: 2,031,616 bytes, 32 files.
- What a pack takes: body plus the larger of its lists and its zeroed data (pictures take
  no room). A pack file is one file, name 6-39 chars ending `.pack`.
- `sf2go`: `cycles: 40000`, `voice_bytes: 112`, 16 MiB + 1 MiB + 16 MiB pool asks, reads
  SF2 from `sf2go` folder using `op1f_read_part` at `OP1F_READ_PART_FRAME` a call.

## Build

- `open-field-repo`: `python -I tools/build_all.py`, `python -I -m unittest discover -s
  tools/tests`, `node builder/validate-devmode.mjs`; pack build is
  `python -I tools/pack_build.py card|pictures|build3 --recipe ... --profile
  profiles/op1f-1.7.3.json --out ...`. The pattern is in
  `open-field-repos/shiibe/open-field-packs/build.sh` (needs `open-field` and the
  Blackfin toolchain beside it; the toolchain here is at
  `open-field-repo/open-xy/local/toolchain/bin/bfin-elf-g++.exe`).
- Pack builds on the computer prove nothing about a unit. Cycle numbers in open-field's
  docs come from owners' units: `fold` 22,235 max a render (128 frames), `pluck` 29,415,
  `crush` 17,427 a call (64 frames), `ping` 25,299.

## On this machine

- C++ host compiler: Zig's `zig c++` from `.devtools/ziglang/` (gitignored;
  installed there with `uv pip install --target .devtools/ziglang ziglang`;
  `g++`/`cl` are not installed and clang has no linker libs), run as
  `.devtools/ziglang/ziglang/zig.exe c++ -std=c++17`.
- Python 3.13: installed outside `PATH`; call it by its own path.
- Never put `.devtools/`, `out/`, firmware, unit logs or identifiers in the repository.
