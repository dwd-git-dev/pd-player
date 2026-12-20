# Third-party references

pdgo contains no third-party source code. These projects were read or used as references:

- **Pure Data** (Miller Puckette and others, BSD-style licence) — the `.pd` text
  file format and the behaviour of the objects named in `docs/pd-subset.md`. The
  object handlers here are written from the DSP maths, not copied from Pd.
- **WebPd** (sebpiq, LGPL-3.0) — read for its approach to compiling a Pd graph;
  no code or generated output is used.
- **open-field** (LaP0573, MIT) — pack API, headers, docs. Not included here.
- **sf2go** (shiibe, MIT, in `shiibe/open-field-packs`) — the pack skeleton and
  the 16-bit partial-product multiply pattern (`sg_mulhi`).
- **Zig** (MIT) — only the `ziglang` Python package in `.devtools/` for host
  compilation; not part of the repository or of any pack.
