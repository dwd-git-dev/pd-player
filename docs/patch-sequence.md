# PDGO starter patch set

The emulator's active `user/pf/pdgo` folder is intended to contain exactly
these eight patches. They all use the keyboard pitch/gate and at most five of
the eight SDK knobs; none requires knob clicks or a modifier key. `01` is
loaded automatically when the engine starts. The previous device patch folder
is backed up separately before replacement.

| No. | Patch | What to try |
| --- | --- | --- |
| 01 | `01_warm_dual.pd` | Warm sine and octave; k1 octave mix, k2 brightness, k3 level |
| 02 | `02_hollow_saw.pd` | Two saw harmonics; k1 overtone, k2 cutoff, k3 level |
| 03 | `03_detuned_strings.pd` | Detuned sine pair; k1 detune, k2 second voice, k3 filter, k4 level |
| 04 | `04_bell_stack.pd` | Three bright partials; k1/k2 partial levels, k3 brightness, k4 level |
| 05 | `05_filtered_noise.pd` | Gated filtered noise under sine; k1 filter, k2 noise, k3 master |
| 06 | `06_sub_bass.pd` | Sine with sub octave; k1 sub, k2 cutoff, k3 level |
| 07 | `07_hybrid_saw.pd` | Saw/sine blend; k1 saw, k2 sine, k3 cutoff, k4 level |
| 08 | `08_organ_drawbars.pd` | Three-partial organ; k1/k2/k3 partials, k4 filter, k5 level |

Use T1 to advance and Shift+T1 to load. The SDK's eight engine parameters map
to k1–k8. Direct knob clicks map to click1–click4 and Shift+knob clicks map to
click5–click8, though these patches do not require clicks. Key 0 is not used
as a PDGO modifier.

The older numbered test patches remain in the project for reference and are
not part of this eight-file device set. All eight starter patches rendered in
engine mode with default 0.5 knob values; their highest measured peak was
0.0781. With all eight knobs at 1.0, the highest measured peak was 0.2708.
