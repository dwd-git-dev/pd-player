# pdgo

A Pure Data player pack for the OP-1 Field (open-field, OS 1.7.3): raw `.pd` files
are dropped into a folder on the unit and played. No converter, no rebuild.

This is a **draft**. The runtime and an effect pack glue are built and tested on
the computer (host tests + Blackfin compile + `pdgo.pack` build/check). Nothing
has been run in op1emu or tried on a unit.

## What is here

| Path | What it is |
| --- | --- |
| `docs/plan.md` | the chosen design (path C), phases, what is not done, open questions |
| `docs/unit-notes.md` | open-field facts the player must respect (read this first) |
| `docs/pd-subset.md` | the `.pd` text format as parsed, the object set, patch conventions |
| `docs/status.md` | what is built, tested, and the next steps |
| `runtime/` | portable C++ (no float, no malloc, no 64-bit multiply, no variable division): fixed point, `.pd` parser, graph builder, object library and runner |
| `pack/` | effect pack glue (`pdgo.cpp`), recipe, generated card |
| `host/` | computer-side harness: render a `.pd` to WAV, run runtime and glue tests |
| `patches/` | small `.pd` files in the subset, used by the tests |
| `tools/` | `gen_tables.py` (generates `runtime/pd_tables.h`), `check_rules.py` (scans `runtime/` for forbidden constructs), `host.sh` (build and test) |
| `NOTICE.md` | third-party references and licences |

The design is deliberately portable: the same `runtime/` code should compile for the
Blackfin with the open-field rules in `docs/unit-notes.md`. The host harness uses
`std::vector`/`stdio` only outside `runtime/`. `docs/status.md` lists the exact
commands, the checks that pass, and the next steps for whoever continues.

## Build and test on the computer

Needs a C++17 host compiler and Python 3. On the development machine neither is on
`PATH`; the working setup is a C++17 compiler (`zig c++`, installed once under
`.devtools/`, ignored by git; run it by its path) and a Python 3 interpreter run by
its path. With both on `PATH`, run `python tools/check_rules.py` and the compile
lines below.

`tools/host.sh` holds the compile lines for a POSIX shell; the exact PowerShell
commands, render options and expected results are in `docs/status.md`.

## Rules of the project

- No floating point, no `malloc`/`memcpy`/`memset`, no division or remainder, no
  64-bit multiply in `runtime/` or in any pack code.
- No Pure Data, libpd or WebPd source. Objects are written from the DSP maths;
  those projects are references only (see `NOTICE.md`).
- No firmware files, unit logs, pictures of a unit, or personal/unit identifiers
  anywhere in this repository.
- Nothing here is known to work on a unit until its owner runs it there.
