# pdgo

A Pure Data player pack for the OP-1 Field (open-field, OS 1.7.3): raw `.pd` files
are dropped into a folder on the unit and played. No converter, no rebuild.

This is a **draft**. Only the foundations exist, and they run on the computer only.
Nothing has been built as a pack or tried on a unit.

## What is here

| Path | What it is |
| --- | --- |
| `docs/plan.md` | the chosen design (path C), phases, what is not done, open questions |
| `docs/unit-notes.md` | open-field facts the player must respect (read this first) |
| `docs/pd-subset.md` | the `.pd` text format as parsed, the object set, patch conventions |
| `docs/status.md` | what is built, tested, and the next steps |
| `runtime/` | portable C++ (no float, no malloc, no 64-bit multiply, no variable division): fixed point, `.pd` parser, graph builder, object library and runner |
| `host/` | a computer-side harness: render a `.pd` to WAV, run the tests |
| `patches/` | small `.pd` files in the subset, used by the tests |
| `tools/` | `gen_tables.py` (generates `runtime/pd_tables.h`), `check_rules.py` (scans `runtime/` for forbidden constructs), `host.sh` (build and test) |
| `NOTICE.md` | third-party references and licences |

The design is deliberately portable: the same `runtime/` code should compile for the
Blackfin with the open-field rules in `docs/unit-notes.md`. The host harness uses
`std::vector`/`stdio` only outside `runtime/`. `docs/status.md` lists the exact
commands, the checks that pass, and the next steps for whoever continues.

## Build and test on the computer

Needs a C++17 host compiler and Python 3. On this machine neither is on `PATH`; the
working setup is:

```
# compiler: zig c++ (installed once under .devtools/, ignored by git)
C:\temp\test\pdgo\.devtools\ziglang\ziglang\zig.exe c++ -std=c++17 ...
# Python:
C:\Users\Deali\.local\bin\python3.13.exe
```

`tools/host.sh` holds the compile lines for a POSIX shell; the exact PowerShell
commands, render options and expected results are in `docs/status.md`.

## Rules of the project

- No floating point, no `malloc`/`memcpy`/`memset`, no division or remainder by a
  variable, no 64-bit multiply in `runtime/` or in any pack code.
- No Pure Data, libpd or WebPd source. Objects are written from the DSP maths;
  those projects are references only (see `NOTICE.md`).
- No firmware files, unit logs, pictures of a unit, or personal/unit identifiers
  anywhere in this repository.
- Nothing here is known to work on a unit until its owner runs it there.
