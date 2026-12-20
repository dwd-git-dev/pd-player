# PD Player (`pdgo`) handover

Updated 2026-12-20. Read this first, then `docs/status.md`, `docs/pd-subset.md`
and `docs/unit-notes.md`.

## What pdgo is

A Pure Data player **pack** for the OP-1 Field (open-field, OS 1.7.3). The
target workflow is to install the pack once, copy raw `.pd` files into its
folder, then select and play them from its page. There is no converter, blob
format or rebuild per patch.

One pack offers both hosts:

- **effect** (open-field level 8): 64 frames a block at 44.1 kHz, at most
  84,000 cycles a call, state up to 8 MiB. `adc~` is the unit's input, `dac~`
  the output.
- **engine** (open-field level 9): one instance per voice, six voices, 128
  frames at 88.2 kHz, 40,000 cycles a voice, 135,208 bytes of voice memory. `notein` /
  `mtof` or `r pitch` / `r gate` / `r vel` / `r note` read the voice.

A level-9 card may carry both ask kinds, so one packed card can hold both.

## Current status in one paragraph

The portable **runtime** (fixed point, `.pd` parser, graph builder, Tier 0
objects, block runner) passes 1,202,079 host checks; the pack glue passes 120
32-bit checks. The level-9 card offers both effect and synth-engine modes and
builds for Blackfin. In op1emu, a single tone plays and the eight curated
patches are installed. The current candidate still exceeds the 40,000-cycle
per-voice limit: recent logs show 85,444 average and 89,384 maximum
cycles/render, and a 493,961-cycle block shut the engine off. This is a known
blocker, not a completed optimization. Physical-device validation is not
documented.

## Engine architecture

```
bytes of a .pd file
  --pd_parse--> Document     text pools, atoms, nodes (boxes), canvases, connections
  --pd_build--> Program      value nodes, objects in schedule order, state layout,
                             buffer count, rate-baked constants
  --pd_run----> one block    evaluate control values, run object handlers, write stereo
```

### Fixed point / parser / builder / runner

- Audio Q3.28 (`aic`, about +/-8 headroom), control Q16.16 (`q16`). `adc~`
  converts unit Q1.31 by `>> 3`; `dac~` converts back with saturation.
- `mul_shift<S>` uses 16-bit partial products (no 64-bit multiply). No division
  or remainder in `runtime/`; constant divisors become Q16.16 reciprocals at
  build time.
- `pd_tables.h` generated (`PD_SINE[4097]`, `PD_MTOF[128]`, `PD_ONEMINUSEXP[257]`,
  44.1 k / 88.2 k rate constants).
- Parser handles `#N canvas`, `#X obj/msg/floatatom/symbolatom/text/connect/restore`,
  `#X coords/declare` ignored; no allocation; fixed-capacity `Document`.
- Builder classifies Tier 0 objects, flattens subpatches through inlet~/outlet~,
  builds control value nodes (`V_CONST/KNOB/CLICK/PITCH/GATE/VEL/NOTE/MTOF/ADD/SUB/MUL/DIVC`),
  rejects bad args/control loops/signal loops, topologically schedules, assigns
  buffers/state. Errors name the object and location.
- Runner evaluates control once per block then runs scheduled audio objects;
  writes Q1.31 stereo (right copies left when no right `dac~`).

Tier 0 objects: `osc~ phasor~ noise~ sig~ line~ *~ +~ -~ /~ clip~ lop~ hip~ dac~ adc~`,
`r k1..k16/click1..click16/pitch/gate/vel/note`, `notein`, `mtof`, control `+ - * /`,
single-number msg, `floatatom`; common GUI boxes ignored.

## Pack glue (effect and engine, level 9 card)

Files: `pack/pdgo.cpp`, `pack/recipe.json`, generated `pack/pdgo_card.s`.

- Card/ask: effect `pdgo` rides `punch`, 84,000 cycles, 1028-byte state and
  four parameters; engine `pdgo` is stereo, 40000 cycles/voice, 135208 bytes
  per voice and eight SDK parameters. The shared memory ask is 2,758,064 bytes.
  Folder default `pdgo` (`user/pf/pdgo/`).
- Memory layout: `Document` + `PdWork` + 256 KiB text + 2 program slots,
  scratch, names and `PdError` = 2,758,064 bytes.
- Frame thread lists `.pd` files (first ready / after disk closes), auto-loads
  first file when none active, handles selection/load presses, parse+build into
  inactive slot then publishes active slot. Failed load keeps previous program.
- Audio thread: effect processing runs in place; engine rendering runs once per
  voice. The engine gets k1..k8 from SDK parameters and click1..click8 as
  one-block pulses tracked per voice; higher receiver inputs are zero.
- Input: T1 selects next and Shift+T1 loads. The four knob clicks map to
  click1..click4; Shift+knob clicks map to click5..click8. Key 0 is left to
  the unit.
- Page shows status, 5-row file list, selection box + ochre bar, load/error text,
  off state, footer hint.

## Files in the repository

All files under `pdgo` are new work for this task; nothing outside `pdgo` was
modified.

| Path | State | What it holds |
| --- | --- | --- |
| `runtime/pd_fixed.h` | written, tested | fixed-point multiply/convert/reciprocal |
| `runtime/pd_tables.h` | generated | sine, mtof, 1-exp, rate constants |
| `runtime/pd_text.h` | written, tested | error text builder, `Str` helpers |
| `runtime/pd_parse.h/.cpp` | written, tested, Blackfin-clean | tokenizer/parser into `Document` |
| `runtime/pd_program.h` | written, tested | `Program`, `PdObj`, `Val`, enums, reset/instance bytes |
| `runtime/pd_build.h/.cpp` | written, tested, Blackfin-clean | builder, wiring, value nodes, schedule, errors |
| `runtime/pd_run.h/.cpp` | written, tested, Blackfin-clean | block runner and Tier 0 handlers |
| `pack/pdgo.cpp` | written, host-tested, Blackfin-clean | effect + engine glue/frame/input/shown/process/render/page |
| `pack/recipe.json` | written | pack recipe / asks / memory / params |
| `pack/pdgo_card.s` | generated | card source (do not hand-edit) |
| `host/tests.cpp` | written, tested | 1,202,079 host checks |
| `host/main.cpp` | written, tested | `pdgo-host` renderer to 16-bit stereo WAV |
| `host/pack_test.cpp` | written, tested (32-bit) | 120 glue checks |
| `patches/*.pd` | 8 curated device starters plus legacy test patches retained for reference |
| `tools/gen_tables.py` | written | regenerates `runtime/pd_tables.h` |
| `tools/check_rules.py` | written | forbidden-token scan of `runtime/` |
| `tools/host.sh` | written | POSIX build/test helper |
| `docs/plan.md`, `docs/unit-notes.md`, `docs/pd-subset.md`, `docs/status.md` | written, updated | design, unit rules, subset, status |
| `README.md`, `NOTICE.md`, `LICENSE`, `.gitignore`, `HANDOVER.md` | written/updated | overview, refs, licence, ignores, handoff |

Generated build outputs and local compiler installations are ignored; see
`.gitignore`. Third-party derivation and licensing are documented in
`NOTICE.md`.

## Exact build and test commands

PowerShell from the `pdgo` root (`$zig` = local zig.exe path, `$py` = Python 3.13
path). Commands shown with placeholders, not personal paths.

```powershell
$flags = '-std=c++17','-O1','-Wall','-Wextra','-Iruntime'
& $py tools\check_rules.py
& $zig c++ @flags host\tests.cpp runtime\pd_parse.cpp runtime\pd_build.cpp runtime\pd_run.cpp -o out\tests.exe
& out\tests.exe
& $zig c++ @flags host\main.cpp runtime\pd_parse.cpp runtime\pd_build.cpp runtime\pd_run.cpp -o out\pdgo-host.exe
& $zig c++ -target x86-windows-gnu -std=c++17 -O1 -Wall -Wextra -Werror -DOP1F_HOST -I <open-field-repo>\module -I . pack\pdgo.cpp runtime\pd_parse.cpp runtime\pd_build.cpp runtime\pd_run.cpp host\pack_test.cpp -o out\pack_test.exe
& out\pack_test.exe
```

Pack build (run from open-field repo root, read-only use of its tools):

```powershell
& $py -I -B tools\pack_build.py card --recipe ..\pdgo\pack\recipe.json --out ..\pdgo\pack\pdgo_card.s
& $py -I -B tools\pack_build.py build3 --recipe ..\pdgo\pack\recipe.json --profile profiles\op1f-1.7.3.json --out ..\pdgo\out\pdgo.pack --build-dir ..\pdgo\out\pack-build
& $py -I -B tools\pack_build.py check --pack ..\pdgo\out\pdgo.pack
```

Blackfin compile probe (module_build flags, Blackfin toolchain from open-field):

```powershell
$bin = '<open-field-repo>\open-xy\local\toolchain\bin'
$flags = '-mcpu=bf707','-O2','-std=gnu++11','-ffreestanding','-fno-exceptions','-fno-rtti','-fno-threadsafe-statics','-fno-use-cxa-atexit','-fno-asynchronous-unwind-tables','-fno-unwind-tables','-fno-common','-fno-tree-loop-distribute-patterns','-fomit-frame-pointer','-nostdinc++','-Wall','-Wextra','-Werror','-Iruntime'
foreach ($f in 'pd_parse','pd_build','pd_run') { & "$bin\bfin-elf-g++.exe" @flags -S -o "out\bfin\$f.s" "runtime\$f.cpp"; & "$bin\bfin-elf-as.exe" -mcpu=bf707 -o "out\bfin\$f.o" "out\bfin\$f.s" }
& "$bin\bfin-elf-g++.exe" @flags -I '<open-field-repo>\module' -S -o out\bfin\pdgo.s pack\pdgo.cpp
& "$bin\bfin-elf-as.exe" -mcpu=bf707 -o out\bfin\pdgo.o out\bfin\pdgo.s
```

Results (2026-12-20):

- `check_rules.py`: `runtime/: 10 files, no forbidden constructs found`.
- Host runtime tests: `1,202,079 checks, 0 failures`.
- Host pack glue tests (32-bit): `120 checks, 0 failures`.
- Blackfin compile: runtime objects + `pdgo.o` compile/assemble clean; no
  `.data`/ctors; no DIV/FLOAT/FIX instructions; `pdgo_process` stack 112 bytes
  plus `pd_run` leaf 68 bytes.
- Pack build: `out/pdgo-headroom2.pack` 57,876 bytes; `check --pack` passes.
  The current emulator candidate uses a 4096-entry sine table and
  positive-small-factor multiply path. It plays a single tone, but recent
  logs show 85,444 average and 89,384 maximum cycles/render against the
  40,000-cycle budget. A 493,961-cycle block switched the engine off.

## Known blockers and gaps

- **Cycle budget remains unmet in op1emu.** The current engine exceeds its
  40,000-cycle-per-voice declaration and may be switched off. Do not raise the
  declared limit to hide the overrun.
- **Physical-device validation is not documented.**
- **Frame-stall risk:** read+parse+build happens in one frame callback.
- **Runtime limits:** `line~` jumps only; one connection per inlet (no fan-in);
  unused control boxes not validated; freq/cutoff control-only; `lop~`/`hip~`
  approximations; `clip~` defaults -1/1; `mtof` clamps 0..127; `notein` outlet 0;
  no patch-cost estimator.
- **Emulator results do not establish physical-device behavior.**

## Next steps

1. Reduce render cycles and retest representative patches in op1emu.
2. Add help/labels for the eight current engine parameters.
3. **Grow runtime library:** `line~` ramps + message/control scheduler; common
   control objects; delays/filters/math DSP; keep rule scan/tests/Blackfin probe green.

## Rules that must keep holding

- Do not put firmware files/bytes, device disk copies, device logs, device
  images, or identifying device data in the repository.
- See `NOTICE.md` for the SF2GO-derived portions and third-party license notices.
- Runtime/pack code on unit: no float, no malloc/memcpy/memset/printf, no
  division/remainder, no 64-bit multiply, no static constructors, no file I/O or
  waiting on audio thread.
- Report host, emulator, and physical-device validation separately.
