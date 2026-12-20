# pdgo handover

Updated 2026-12-20. Read this first, then `docs/status.md`, `docs/pd-subset.md`
and `docs/unit-notes.md`.

## What pdgo is

A Pure Data player **pack** for the OP-1 Field (open-field, OS 1.7.3). The pack
is installed once. The owner copies raw `.pd` files into the pack's folder on
the unit (path C in `docs/plan.md`); a page lists the files; picking one parses,
builds and plays it **on the unit**. There is no converter, no blob format and
no rebuild per patch.

One pack is meant to offer both hosts:

- **effect** (open-field level 8): 64 frames a block at 44.1 kHz, at most
  84,000 cycles a call, state up to 8 MiB. `adc~` is the unit's input, `dac~`
  the output.
- **engine** (open-field level 9): one instance per voice, six voices, 128
  frames at 88.2 kHz, 40,000 cycles a voice, 1 MiB of voice memory. `notein` /
  `mtof` or `r pitch` / `r gate` / `r vel` / `r note` read the voice.

A level-9 card may carry both ask kinds, so one packed card can hold both.

## Current status in one paragraph

The portable **runtime** (fixed point, `.pd` parser, graph builder, Tier 0
objects, block runner) is written and green on the host compiler: 901,421 checks,
0 failures, and nine patches render with the expected frequency, peak and RMS.
It compiles and assembles cleanly for the Blackfin (open-field toolchain,
`-mcpu=bf707`, module_build flags): no warnings, no float/divide instructions,
no static constructors/guards. The **effect pack glue** is written
(`pack/pdgo.cpp`, recipe, generated card): host 32-bit glue tests pass (86
checks, 0 failures), Blackfin compile is clean, and `out/pdgo.pack` (9160 bytes)
builds and passes `pack_build.py check`. **Not done:** no op1emu run, no unit
test, no engine ask, no on-target cycle measurement. No sound has been heard
from any unit.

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
- `pd_tables.h` generated (`PD_SINE[1025]`, `PD_MTOF[128]`, `PD_ONEMINUSEXP[257]`,
  44.1 k / 88.2 k rate constants).
- Parser handles `#N canvas`, `#X obj/msg/floatatom/symbolatom/text/connect/restore`,
  `#X coords/declare` ignored; no allocation; fixed-capacity `Document`.
- Builder classifies Tier 0 objects, flattens subpatches through inlet~/outlet~,
  builds control value nodes (`V_CONST/KNOB/PITCH/GATE/VEL/NOTE/MTOF/ADD/SUB/MUL/DIVC`),
  rejects bad args/control loops/signal loops, topologically schedules, assigns
  buffers/state. Errors name the object and location.
- Runner evaluates control once per block then runs scheduled audio objects;
  writes Q1.31 stereo (right copies left when no right `dac~`).

Tier 0 objects: `osc~ phasor~ noise~ sig~ line~ *~ +~ -~ /~ clip~ lop~ hip~ dac~ adc~`,
`r k1..k8/pitch/gate/vel/note`, `notein`, `mtof`, control `+ - * /`, single-number
msg, `floatatom`; common GUI boxes ignored.

## Pack glue (effect, level 8)

Files: `pack/pdgo.cpp`, `pack/recipe.json`, generated `pack/pdgo_card.s`.

- Card/ask: effect `pdgo` rides `punch`, mono false, tails false, 84000 cycles,
  state 1028 bytes (align 4), 4 params `k1..k4` 0..65535 start 32768 (mapped
  directly as Q16.16 values). Memory ask `pdgo_work` 2,475,912 bytes align 16.
  Folder default `pdgo` (`user/pf/pdgo/`).
- Memory layout: `Document` + `PdWork` + 256 KiB text + 2 slots (`Program` +
  67,072-byte scratch + gen) + names + `PdError` = 2,475,912 bytes
  (`static_assert`ed).
- Frame thread lists `.pd` files (first ready / after disk closes), auto-loads
  first file when none active, handles selection/load presses, parse+build into
  inactive slot then publishes active slot. Failed load keeps previous program.
- Audio thread: checks block/state/on/buffers/values, reads active slot/memory,
  resets state on fresh/gen mismatch, clamps knob values, runs `pd_run` in place.
- Input: blue press selects next, second press loads, clicks 54..57 taken while
  page is up; other keys/turns left to unit.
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
| `pack/pdgo.cpp` | written, host-tested, Blackfin-clean | effect glue/frame/input/shown/process/page |
| `pack/recipe.json` | written | pack recipe / asks / memory / params |
| `pack/pdgo_card.s` | generated | card source (do not hand-edit) |
| `host/tests.cpp` | written, tested | 901,421 host checks |
| `host/main.cpp` | written, tested | `pdgo-host` renderer to 16-bit stereo WAV |
| `host/pack_test.cpp` | written, tested (32-bit) | 86 glue checks |
| `patches/*.pd` | nine patches | render checks |
| `tools/gen_tables.py` | written | regenerates `runtime/pd_tables.h` |
| `tools/check_rules.py` | written | forbidden-token scan of `runtime/` |
| `tools/host.sh` | written | POSIX build/test helper |
| `docs/plan.md`, `docs/unit-notes.md`, `docs/pd-subset.md`, `docs/status.md` | written, updated | design, unit rules, subset, status |
| `README.md`, `NOTICE.md`, `LICENSE`, `.gitignore`, `HANDOVER.md` | written/updated | overview, refs, licence, ignores, handoff |

Git: `pdgo` is a local repository on `master`, never pushed. Existing commits
used neutral inline identity (`pdgo draft <pdgo@localhost>`). `.devtools/`,
`out/`, `*.exe`, `*.o`, `*.s`, `*.wav` are ignored.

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
- Host runtime tests: `901421 checks, 0 failures`.
- Host pack glue tests (32-bit): `86 checks, 0 failures`.
- Blackfin compile: runtime objects + `pdgo.o` compile/assemble clean; no
  `.data`/ctors; no DIV/FLOAT/FIX instructions; `pdgo_process` stack 112 bytes
  plus `pd_run` leaf 68 bytes.
- Pack build: `out/pdgo.pack` 9160 bytes, format 3, body 6128, bss 372, card
  level 8 at 5788, 0 stock changes; `check --pack` passes.

## Known blockers and gaps

- **Owner-supplied files needed for op1emu:** firmware image
  `unit/install-folder/open-field-os.ldr` and a unit disk copy under
  `unit/dump/<date>/storage-1/`. Neither is in this workspace and neither may be
  put in this repository.
- **op1emu not built/laid out here.** Needs clang, Python on PATH as `python`/`py`,
  Git; build with `win/build.ps1` in an op1emu checkout placed as
  `<open-field clone>/emulator/`. Firmware-free self-test: `.\op1emu.exe --self-test mult`.
- **No op1emu or unit run.** Pack was not loaded in emulator or on hardware.
- **No engine ask (level 9).** Effect only.
- **No on-target cycle measurement.** 84,000-cycle budget declared, not measured.
- **Frame-stall risk:** read+parse+build happens in one frame callback.
- **Runtime limits:** `line~` jumps only; one connection per inlet (no fan-in);
  unused control boxes not validated; freq/cutoff control-only; `lop~`/`hip~`
  approximations; `clip~` defaults -1/1; `mtof` clamps 0..127; `notein` outlet 0;
  no patch-cost estimator.
- **Nothing proven on a unit.**

## Next steps toward running the pack in op1emu

1. **Ask owner** for firmware image and unit disk dump locations/permission;
   never copy those files into `pdgo`.
2. **Lay out/build op1emu** outside `pdgo` (open-field clone + `emulator/` +
   `unit/`), run `win/build.ps1`, run firmware-free self-test, make disk with
   `tools/make_disk.py`. Read `docs/GAPS.md` and `docs/FREEZE-ADVISORY.md`.
3. **Run pdgo.pack in op1emu:** copy `out/pdgo.pack` manually into
   `disk/user/pk/` (do not use `sync_packs` to add new packs), run batch/live
   with an input script that opens T3 effect page, selects `pdgo`, confirms
   folder list/page, loads a small `.pd` (e.g. sine440/knob_osc), captures
   audio/log/frames. Verify errors shown for bad patch. Do not claim unit audio.
4. **Fix emulator-found issues:** memory timing, folder list behavior, paint
   layout, load stall (split load across frames if needed), input edge cases.
5. **Engine ask (level 9):** add engine ask to same card (six voices,
   per-voice state/scratch), map `Op1fVoiceBlock` note/vel/gate to `PdInputs`.
6. **Grow runtime library:** `line~` ramps + message/control scheduler; common
   control objects; delays/filters/math DSP; keep rule scan/tests/Blackfin probe green.
7. **Measure/estimate cycles** against 84,000 effect / 40,000 engine budgets.

## Rules that must keep holding

- Never install or copy anything to a unit, never push, publish or open a PR.
- Never put firmware files/bytes, unit disk copy, unit logs, unit pictures, or
  personal/unit identifiers in the repository, commit message or docs.
- Do not touch `open-field-repo` (uncommitted owner work).
- No Pure Data, libpd or WebPd source copied; references only (see `NOTICE.md`).
- Runtime/pack code on unit: no float, no malloc/memcpy/memset/printf, no
  division/remainder, no 64-bit multiply, no static constructors, no file I/O or
  waiting on audio thread.
- Say plainly what was built and what was run where. A host test or build proves
  nothing about a unit.
