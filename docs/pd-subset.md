# The `.pd` subset pdgo plays

This is what `runtime/` parses and runs today (Tier 0). Everything here runs on
the computer; none of it has been tried on a unit. Boxes outside this list are
reported by name and position when a patch is loaded.

## File format

- A `.pd` file is read as text, statement by statement, separated by `;`.
  Commas and spaces separate words inside a statement. A backslash before a
  newline joins lines. Only lines starting with `#` mean anything; other lines
  are ignored.
- `#N canvas ...` opens the root canvas. Every later `#N canvas ...` opens a
  subpatch; `#X restore x y pd name;` closes it and puts the subpatch box at
  `x y` in the parent. Subpatches may nest.
- `#X obj x y ...`, `#X msg x y ...`, `#X floatatom x y ...` and
  `#X symbolatom x y ...` are boxes. For `obj`, the first word after `x y` is
  the class and the rest are arguments. For `msg`, all words are the message.
- `#X connect from out to in;` wires outlet `out` of box `from` to inlet `in`
  of box `to`. The numbers count boxes of that canvas in file order: object
  boxes, message boxes, number/symbol boxes and subpatch boxes. Comments
  (`#X text`), `#X coords`, `#X declare` and `#X array` are not counted, as in
  Pd.
- Limits: 262,144 characters of words, 65,536 words, 8,192 boxes, 32,768
  connections, 512 canvases.
- Numbers are read into Q16.16 (6 decimal digits, optional exponent). Symbols
  stay as words.

Ignored on purpose: `#X text`, `#X coords`, `#X declare`, `#X pop` and `#A`
(recorded array data). GUI boxes (`bng`, `tgl`, `nbx`, `hsl`, `vsl`, `hradio`,
`vradio`, `cnv`, `my_canvas`) are skipped and take no part in the graph.

## Subpatches

Subpatches are flattened when the patch is built. `inlet~`/`inlet` and
`outlet~`/`outlet` pass signals and control values through to the parent; the
n-th inlet-like box (counting `inlet~` and `inlet` together in file order)
corresponds to inlet n of the subpatch box, and likewise for outlets.
Subpatches may nest. Pure control subpatches work the same way.

## Audio objects (signals)

Audio is Q3.28 internally (`±8`), so patches may work at `±2` or `±4` without
clipping. `dac~` converts to the unit's Q1.31 with clipping at ±1. Only the
left inlet of one-inlet objects is used unless a second inlet is listed.

| Object | Inlets | What it does |
| --- | --- | --- |
| `osc~ [hz]` | control: frequency | Sine, phase runs 0..1 per cycle; starts at phase 0. Frequency is a control value or the argument (default 0). Signal-frequency modulation is not supported yet. |
| `phasor~ [hz]` | control: frequency | Rising ramp 0..1; same frequency handling as `osc~`. |
| `noise~` | none | Uniform noise in [-1, 1) from a 32-bit shift register. |
| `sig~ [v]` | control: value | Constant signal at `v` (Q16.16 control value converted to audio). |
| `line~ [v]` | control: target | Sets its level to the target value at the start of each block (a float message in Pd, i.e. a jump). Two-value ramp messages and `pack` come later. |
| `*~ [g]` | audio 0; inlet 1 audio gain or control gain | Multiplies. With no signal on inlet 1 the multiplier is the argument (default 0) or the control value arriving at inlet 1. |
| `+~ [c]` | audio 0; inlet 1 audio or control | Adds. Unconnected inlet 1 adds the argument (default 0) or its control value. |
| `-~ [c]` | audio 0; inlet 1 audio or control | Subtracts the right operand from inlet 0. There is no unary negate form; use `*~ -1`. |
| `/~ c` | audio 0 | Divides by the constant argument `c` (required, not zero) as a multiply by a Q16.16 reciprocal. A connected right inlet is an error. |
| `clip~ [lo hi]` | audio 0 | Clamps to `lo..hi`; defaults -1 and 1. |
| `lop~ [hz]` | audio 0; control inlet 1: cutoff | One-pole lowpass: `y += c*(x-y)`, `c = 1-exp(-2*pi*fc/fs)`. Default cutoff 0. |
| `hip~ [hz]` | audio 0; control inlet 1: cutoff | One-pole highpass: `y = p*y[-1] + x - x[-1]`, `p = 1 - 2*pi*fc/fs` clamped to 0..1. |
| `dac~` | audio 0 = left, audio 1 = right | Output. Several `dac~` boxes sum. If only left inlets are wired the result is mono and copied to both channels. |
| `adc~` | none, two outlets | Input, left and right. Effects only: an engine patch with `adc~` is refused. |

Summing two signals into one inlet is not supported: each inlet takes one
connection. Use `+~`. Signal feedback loops are refused with the box named.

## Control objects and bindings

Control values are Q16.16. They are computed once per block, before the audio
objects run. Only boxes that feed an audio object (directly or through other
control boxes) are evaluated; an unconnected control box is ignored.

| Box | Meaning |
| --- | --- |
| `r k1` ... `r k8` | The engine's eight SDK parameter values. |
| `r k9` ... `r k16` | Recognized by the runtime; zero in the PDGO device pack. |
| `r click1` ... `r click4` | Engine mode: one-block pulse for the four knob clicks. |
| `r click5` ... `r click8` | Engine mode: one-block pulse for Shift+knob clicks. |
| `r click9` ... `r click16` | Recognized by the runtime; zero in the PDGO device pack. |
| `r pitch` | Note pitch in Hz. |
| `r gate` | Gate, 0 or 1. |
| `r vel` | Velocity, 0..1. |
| `r note` | MIDI note number. |
| `notein` | Note number from the unit (engine) or the patch's input. Outlet 0 only. |
| `mtof` | Note number to Hz, table lookup with interpolation, clamped to 0..127. |
| `+ - * [/]` | Arithmetic. Left operand from inlet 0 (default 0). Right operand from the argument when inlet 1 is unconnected, otherwise from inlet 1. For `/` the right operand must be a constant argument (not zero); division is folded into a Q16.16 reciprocal at load. |
| `#X msg x y N` | Message box holding exactly one number: a constant. Symbols or several words are an error for now. |
| `#X floatatom ...` | Number box: passes inlet 0 through to its outlet. |

The PDGO device pack maps its eight SDK parameters to `k1`..`k8` and knob
clicks to `click1`..`click4`; Shift+knob clicks map to `click5`..`click8`.
Higher-numbered receiver values are zero in that pack. The host tool can set
all 16 knob and click inputs independently. Click receivers are 0 except in
the audio block in which their matching click occurs. Each voice receives its
own pulse for that block.

A receiver name outside the list (`r foo`) is an error naming the box. Writing
control into a signal inlet, or a signal into a control inlet, is an error
(except the documented right inlets of `*~ +~ -~`).

## Errors reported at load

The message names the box, its canvas position and the reason, for example:

```
frobnicate at 10,20: not an audio object
/ at 10,50: division by zero
r at 10,20: receiver 'foo' is not bound (use k1..k16, click1..click16, pitch, gate, vel, note)
dac~ at 10,80: dac~ takes a signal, not a control value
+~ at 10,20: signal loop (a box feeds itself) is not supported
adc~ at 20,100: adc~ has no input in an engine; use it in an effect
```

Parse errors give the line number, for example `line 4: #X connect needs four
numbers`. Limits are reported plainly (`too many audio objects (limit 128)`).

## Not in the subset yet

- No signal-rate frequency/coefficient inlets on `osc~`, `phasor~`, `lop~`,
  `hip~` (modulation needs the control path first).
- No ramps: `line~` jumps; message boxes hold one number; no `pack`, `metro`,
  `delay`, `sel`, `tgl`, `trigger`, `random`, `until` or other control objects.
- No `expr`, `expr~`, tables/arrays (`tabosc4~`, `tabread~`, ...), delays or
  filters beyond the two one-poles, no `vd~`, `bp~`, `sqrt~`, `wrap~`, `cos~`,
  `max~`, `min~`, `abs~`.
- No `block~`, `switch~`, `clone`, `poly`, sends other than the bound
  receivers, or externals.
- GUI boxes are ignored, not drawn.

## Patch conventions used by `patches/`

- Patches are plain `.pd` text as Pd saves them. `#X text` comments are fine.
- Put a `dac~` with both inlets wired for stereo; one inlet gives mono.
- Engine parameters arrive as `r k1`..`r k8`; the runtime also recognizes
  `r k9`..`r k16` and `r click1`..`r click16`, though the device pack currently
  supplies only `k1`..`k8` and `click1`..`click8`. Patches scale control values
  with `*`, `+`, `-`, `/` and constants.
- The engine takes `notein` (or `r note`) into `mtof` or uses `r pitch`
  directly. The unit's envelope, velocity and pan are left to the unit.
