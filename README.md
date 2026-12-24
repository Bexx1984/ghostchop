# GHOST CHOP

A two-track sample chopper for night-bus garage, built with the VIBE FM SDK. A 2-step break and a ghost vocal, cut into
slices, played from the pads, the keys and a 16-step sequencer, and smeared through tape wobble, blur, vinyl crackle,
rain and a long dark reverb. Record your own voice or a break through IN 1 and chop it on the spot.

Every sound but one is made by the firmware at start. The one exception is the RAVE BREAK: an Amen-style pattern
played with real drum hits that are in the public domain (CC0) – see Credits.

## What the VIBE can do here that the FM-1 can't
- **Audio input:** F1 REC records IN 1 into the REC source. While the sequencer plays, it waits for the bar and takes
  exactly 2 bars, so the slices land on the grid.
- **The 480 × 320 screen:** the waveform with its slices, the playing slice flashing, both tracks' patterns.
- **The pads:** slices 1–16 (with 8 slices, pads 9–16 play them reversed).
- **The four knobs:** four values on every page.
- **The song position from the DAW:** the sequencer follows it (and a MIDI clock).
- **The extra memory:** seven sources of up to 4.2 s each.

## New in 0.5

Listen: [docs/demo_0.5_nokta_grains.mp3](docs/demo_0.5_nokta_grains.mp3) – NOKTA as it is, then grains on the ghost, then the grains stretched into a pad.

- **Track filters with an LFO in time:** each track has its own low-pass. On the FX page hold SHIFT: encoder 1 CUTOFF,
  2 LFO (how far it opens), 3 LFO RATE (1/4, 1/2, 1, 2 or 4 bars – it follows the sequencer and the DAW), 4 RESONANCE.
  All of it is a DAW parameter too.
- **Grains:** SHIFT + F3 turns granular playback on for the track. A slice no longer just plays – it becomes a cloud of
  small grains taken from around a moving head. On the TAPE page hold SHIFT: encoder 1 GRAIN size (10–400 ms),
  2 DENSITY (grains a second), 3 SPRAY (how far they scatter, with a little detune and stereo), 4 SCAN (0 = frozen on the
  spot, 1 = the slice's own speed). The ghost vocal turns into pads and smeared choirs.
- **RESAMPLE:** SHIFT + F1 records what GHOST CHOP plays (both tracks, all the effects) back into the REC source – 2 bars
  on the bar while it plays. Chop your own loop again, put grains on it, resample again.
- **NOKTA:** a new preset at 132 in F minor – the 2-step break, the ghost chopped and choked, its filter breathing over
  two bars. It comes after USER 8, so saved projects keep their USER slots.
- USER slots keep the filters and grains as well (user5.bin); older USER slots load with the filter open and grains off.

## New in 0.4
- **Ratchets:** on the SEQ page, SHIFT + encoder 3 gives a step 1–4 hits (x2, x3, x4 on the step). F6 RAND rolls a few in
  too. Each hit comes a little softer, like a drummer's roll.
- **Pattern chain (song mode):** SHIFT + ENTER adds the pattern on screen to the chain (up to 8, e.g. 1 1 2 3);
  SHIFT + RETURN clears it. The chain plays a pattern a bar and follows the DAW's song position, so a jump in the
  arrangement lands on the right pattern. The start page shows the chain, the header the pattern playing (in green).
- **DUCK:** the ghost dips under the drums (FX page, encoder 3, and a DAW parameter). CRACKLE stays on the start page.
- **Oldschool rave sources:** RAVE BREAK (a real-drum, Amen-style break at 140, crunched like a 90s sampler), RAVE STAB (eight minor stabs) and HOOVER
  (eight swooping, diving hoovers). The stabs and hoovers are synthesised like everything else; choose any of the three with SHIFT + DATA.
- **Seven new presets** (below). USER presets and saved projects from 0.3 still load: the USER slots keep their sounds.

## Presets
Sixteen to start from, each with both tracks' sources, every sound value and four patterns: **NIGHT BUS** (2-step, 138),
**SODIUM** (the vocal far down, long tails, rain), **LAST TRAIN** (half time, dark chords), **PIRATE FM** (busy UKG,
crackle), **UNDERPASS 170** (the break pitched into jungle), **WET CONCRETE** (no drums, ambient), **2AM CHOIR** (the ghost
on both tracks, a fourth apart), **INIT** (clean, for your own takes) and, new in 0.4, **DUBPLATE 140** (half time, the
break low, chords ducking under it), **SPEED GARAGE** (a pumping break, chopped ghost stabs), **DEEP 2-STEP** (lazy swing,
long space), **ROLLER** (straight eighths rolling into ratchets), **RAVE 92** (the hardcore break and minor stabs),
**HOOVER DIVE** (the break at 148 under swooping hoovers), **WAREHOUSE** (stabs on the off-beats, a rolling fill) and, new in 0.5, **NOKTA** (132, F minor, the ghost's filter breathing over two bars).
Plus 8 USER slots. The preset is a DAW
parameter too.

## Controls
| | |
|---|---|
| **A · B · DATA** | track (DRUMS / GHOST) · preset · pattern 1–4 |
| **SHIFT + B** | start page: step through the slices – each one plays as you turn (no need to open SLICE) · other pages: the track's source (2-STEP BREAK, GHOST VOX, DARK CHORDS, REC, RAVE BREAK, RAVE STAB, HOOVER) |
| **SHIFT + F5** | save everything to a USER slot (8 of them, kept in the DAW project / on the card) |
| **K1–K6** | SOUND · SLICE · TAPE · GROOVE · FX · SEQ (again: back) · **RETURN** the start page |
| **Encoders 1–4** | the four values on the page (start page: PITCH · BLUR · CRACKLE · SWING) |
| **F1 REC** | record IN 1 (again: stop) · **SHIFT + F1 RESAMPLE**: record the output |
| **F2 CHOP** | 8 or 16 slices |
| **F3 REV** | reverse the selected slice · **SHIFT + F3**: grains on / off for the track |
| **F4 HALF** | half time (SHIFT: mute the track) |
| **F5 FREEZE** | hold: repeat the last slice (rate on GROOVE) |
| **F6 RAND** | a new pattern for the track (SHIFT: clear) |
| **SHIFT on FX** | encoders: the track's filter – CUTOFF · LFO · LFO RATE · RESONANCE |
| **SHIFT on TAPE** | encoders: the grains – SIZE · DENSITY · SPRAY · SCAN |
| **SHIFT + ENTER** | the pattern on screen into the chain (song mode) |
| **SHIFT + RETURN** | the chain off |
| **PLAY · STOP** | the sequencer (the DAW leads when it plays) |
| **PADS** | play slices (SHIFT: select) · on SEQ: steps on / off |
| **KEYS** | the selected slice, chromatic (C4 = its own pitch) · MIDI notes 36–51: slices 1–16 |
| **ENTER / DATA push** | play the selected slice · on SEQ: step on / off |
| **SEQ (K6)** | A the step · B its slice · DATA push on / off · encoders: slice, tune, accent (SHIFT: ratchet 1–4), probability |
| **Touch / click** | tap a slice in the waveform to play it, tap a step to switch it |
| **HOME** | what every control does |

Works without pads and keys (the VIBE Box): every page, step and slice is reachable with the encoders and buttons.

## Build
```sh
sh tools/build.sh ghostchop
node tools/vibe-check.mjs build/ghostchop.wasm
```
Licence: MIT. Built with the VIBE FM SDK (Apache-2.0).

## Credits
RAVE BREAK uses drum hits from the **Versilian Community Sample Library (VCSL)** by Versilian Studios / Sam Gossner,
released under **CC0 1.0** (public domain): github.com/sgossner/VCSL – Bass Drum 1 (BDrumNew_hit_v5), Legacy Snares
drum1 (snare1_ff, snare1_f, snare1_mp), Hi-Hat Cymbal (HiHat_HitC_v1, HiHat_HitC_v3, HiHat_HitO). The pattern, the
mix and the processing are by Bexx; the finished break is part of GHOST CHOP (MIT, like the rest).
