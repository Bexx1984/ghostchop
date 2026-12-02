# GHOST CHOP

A two-track sample chopper for night-bus garage, built with the VIBE FM SDK. A 2-step break and a ghost vocal, cut into
slices, played from the pads, the keys and a 16-step sequencer, and smeared through tape wobble, blur, vinyl crackle,
rain and a long dark reverb. Record your own voice or a break through IN 1 and chop it on the spot.

Every sound is made by the firmware at start: no samples are bundled.

## What the VIBE can do here that the FM-1 can't
- **Audio input:** F1 REC records IN 1 into the REC source. While the sequencer plays, it waits for the bar and takes
  exactly 2 bars, so the slices land on the grid.
- **The 480 × 320 screen:** the waveform with its slices, the playing slice flashing, both tracks' patterns.
- **The pads:** slices 1–16 (with 8 slices, pads 9–16 play them reversed).
- **The four knobs:** four values on every page.
- **The song position from the DAW:** the sequencer follows it (and a MIDI clock).
- **The extra memory:** four sources of up to 4.2 s each.

## Presets
Eight to start from, each with both tracks' sources, every sound value and four patterns: **NIGHT BUS** (2-step, 138),
**SODIUM** (the vocal far down, long tails, rain), **LAST TRAIN** (half time, dark chords), **PIRATE FM** (busy UKG,
crackle), **UNDERPASS 170** (the break pitched into jungle), **WET CONCRETE** (no drums, ambient), **2AM CHOIR** (the ghost
on both tracks, a fourth apart) and **INIT** (clean, for your own takes). Plus 8 USER slots. The preset is a DAW
parameter too.

## Controls
| | |
|---|---|
| **A · B · DATA** | track (DRUMS / GHOST) · preset · pattern 1–4 |
| **SHIFT + B** | start page: step through the slices – each one plays as you turn (no need to open SLICE) · other pages: the track's source (2-STEP BREAK, GHOST VOX, DARK CHORDS, REC) |
| **SHIFT + F5** | save everything to a USER slot (8 of them, kept in the DAW project / on the card) |
| **K1–K6** | SOUND · SLICE · TAPE · GROOVE · FX · SEQ (again: back) · **RETURN** the start page |
| **Encoders 1–4** | the four values on the page (start page: PITCH · BLUR · CRACKLE · SWING) |
| **F1 REC** | record IN 1 (again: stop) |
| **F2 CHOP** | 8 or 16 slices |
| **F3 REV** | reverse the selected slice |
| **F4 HALF** | half time (SHIFT: mute the track) |
| **F5 FREEZE** | hold: repeat the last slice (rate on GROOVE) |
| **F6 RAND** | a new pattern for the track (SHIFT: clear) |
| **PLAY · STOP** | the sequencer (the DAW leads when it plays) |
| **PADS** | play slices (SHIFT: select) · on SEQ: steps on / off |
| **KEYS** | the selected slice, chromatic (C4 = its own pitch) · MIDI notes 36–51: slices 1–16 |
| **ENTER / DATA push** | play the selected slice · on SEQ: step on / off |
| **SEQ (K6)** | A the step · B its slice · DATA push on / off · encoders: slice, tune, accent, probability |
| **Touch / click** | tap a slice in the waveform to play it, tap a step to switch it |
| **HOME** | what every control does |

Works without pads and keys (the VIBE Box): every page, step and slice is reachable with the encoders and buttons.

## Build
```sh
sh tools/build.sh ghostchop
node tools/vibe-check.mjs build/ghostchop.wasm
```
Licence: MIT. Built with the VIBE FM SDK (Apache-2.0).
