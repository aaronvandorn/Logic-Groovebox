# Logic Groovebox for the M-VAVE FM-1

Custom firmware that turns the M-VAVE FM-1 into a logic-gate groovebox. It puts three of my browser apps on one pocket instrument, all running from a shared bank of clocks:

| Browser app | On the FM-1 | What it does |
| --- | --- | --- |
| [Logic Rhythm](https://aaronvandorn.github.io/Logic-Rhythm/) | **RHYTHM** role | Each of eight drum lanes combines two clocks through a logic gate. |
| [Boolean Melody Machine](https://aaronvandorn.github.io/Boolean-Melody-Machine/) | **MELODY** role | Notes come from gated clocks, and their pitch comes from an LFO sampled and quantized to the key. |
| [Choir](https://aaronvandorn.github.io/Choir/) | **CHOIR** role | A mutating motif sung through the formant VOICE engine, with a stepping vowel sequence and harmony. |
| Form Link | **FORM** (GLO pages) | A modal-jazz chart of sections A–D, each with its own key, mode, length and feel, which every track follows. |

It is a fork of [Felucca](https://github.com/hugelton/Felucca) 1.8.5 by Leo Kuroshita (Hügelton Instruments), GPL-3.0. Felucca supplies the engines, voices, effects, screen, storage and USB. All of its own features still work: with a track's ROLE set to OFF, that track is a normal Felucca track. Felucca's original README is in [FELUCCA-README.md](FELUCCA-README.md).

> **Status: v0.1, untested on hardware.** The engine is checked in host tests that render audio through the firmware's own sources, and the screens pass Felucca's layout lint. The flashable package comes from GitHub Actions. Back up your FM-1 before installing (see Install).

## The power-on setup

| Track | Sound | Role | Default patch |
| --- | --- | --- | --- |
| T1 | DRUM KIT | RHYTHM | Logic Rhythm's default rack: kick on IV AND I, snare on VI AND I with the accent, clap on VI XOR III, and so on |
| T2 | ANALOG ACID | MELODY | Low voice: clock IV (1/4) AND clock VIII (Euclid 5 of 8), sine LFO, one octave down |
| T3 | LOFI PULSE LD | MELODY | Upper voice: II (1/8) XOR III (3/16), linked to T2 by consonant intervals, one octave up |
| T4 | VOICE CHOIR AAH | CHOIR | 8-note arch motif, vowels stepping on note onsets, harmony at 30% |

The key at power-on is D Dorian. Press PLAY and it starts generating. You can still change any track's sound from PRESETS.

## Where the controls are

The groovebox pages come after Felucca's own pages in two button cycles. Tap a button repeatedly to step through its pages.

**ARP** (selected track): ARP → ARP 2 → **LOGIC** → the pages for that track's role.

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| LOGIC | ROLE (OFF / RHYTHM / MELODY / CHOIR) | KEY | MODE | FORM on/off |
| RHYTHM | CLK A | GATE | CLK B | VOICE (KICK … BELL) |
| RHYTHM 2 | ACC (follows the accent clock) | VEL | NUDGE (±4 steps) | VOICE |
| ACCENT | every N steps | offset | | |
| MELODY | CLK A | GATE | CLK B | OCT |
| MELODY 2 | LFO (SIN SQR SAW RND) | RATE | PATT (pattern length) | CHNG (chance of a new note) |
| MELODY 3 | LEN (FIX / GATE / NEXT) | NOTE (length in 1/16) | LINK (follow T1–T4) | CPLX (interval complexity) |
| CHOIR | MOTIF length | P-EV (pitch evolution) | R-EV (rhythm evolution) | SHAPE (ARCH RISE FALL WAVE FREE) |
| CHOIR 2 | RANGE (octaves) | LEAP | HARM | NOTES (1/16 … 1/2, or MIX) |
| CHOIR 3 | REST | OCT | | |
| VOWEL | VSTEP (sequence length) | V-EV | GLIDE | OPEN (long notes open toward A and O) |

**GLO** (whole instrument): SONG → **CLOCKS** → CLOCKS 2 → FORM → ORDER → SECTION → SECTION 2 → VAMP → FEEL.

| Page | K1 | K2 | K3 | K4 |
| --- | --- | --- | --- | --- |
| CLOCKS | CLOCK (I–VIII) | RATE (1/32 … 2 bars, triplets) | MODE (DIV / EUCL / RAND) | ROT (in 1/16) |
| CLOCKS 2 | CLOCK | STEPS | HITS | |
| FORM | FORM on/off | CHART (BRIDGE, COLORS, VAMP: picking one loads it) | ORDER length | NEXT (cue the next section) |
| ORDER | PLACE | SECT (A–D, or – to skip) | ORDER length | |
| SECTION | SECT | ROOT | MODE | BARS (or the minimum for a vamp) |
| SECTION 2 | SECT | LEN (FIX / VAMP) | MAX | ENTER (HARD / PIVOT / ANTIC) |
| VAMP | SECT | RULE (AND / OR / XOR / CHNC) | A | B |
| FEEL | SECT | DENS | REG | COLOR |

With MENU > SYSTEM > HELP on, each of these pages shows a hint.

On RHYTHM and RHYTHM 2, the panel under the knobs shows the selected voice over the bar that's playing (bar 1 when stopped):

- clock A's pulses in the theme color and clock B's in the accent color;
- the voice's hits in a bright row, with accented hits marked in red;
- a frame on the step that's playing;
- all eight voices in miniature underneath, with the selected one highlighted.

The screen uses the same function as the sound, so it shows exactly what plays, including NUDGE and FORM's density changes.

## Try it in the browser

GitHub Actions also compiles the firmware to WebAssembly with Felucca's browser emulator (`web/emu`). It's the same code the FM-1 runs, with the same screens and sound. The build is published to the `gh-pages` branch, and with GitHub Pages set to that branch it's at <https://aaronvandorn.github.io/Logic-Groovebox/>. Click the FM-1's screen to start the audio, then press PLAY. The **i** button lists the keyboard shortcuts.

## How it plays

- **Clocks.** There are eight clocks, shared by every track. Each has a rate, a mode and a rotation. DIV fires on every step. EUCL spreads HITS evenly across STEPS. RAND puts HITS in fixed random places, and they are redrawn when you turn its knobs. A clock's gate is high for the first half of each active step.
- **RHYTHM.** On every 1/16, each lane plays `A <gate> B` of the two clocks' pulses, following Logic Rhythm's rules: NAND fires on every 1/16 where the two clocks don't both fire. NUDGE reads the logic that many steps earlier. In a lane with ACC on, the hits that fall on the accent clock are louder and its other hits are softer, as on a TR-808 or 909.
- **MELODY.** A rising edge of `A <gate> B` plays a note. The gate inputs can be clocks or other tracks' gates (T1–T4, or !T1–!T4 for interlocking hocket parts). Each pattern step keeps its note, and CHNG is the chance that the step draws a new one from the LFO. Kept notes follow key changes. With LINK, a voice instead plays a consonant interval above the linked track's last note.
- **CHOIR.** The motif is a list of notes, lengths and rests that changes a little on each pass. Each note moves the vowel sequence one step (A E I O U on the VOICE engine's VOWL knob), gliding at the GLIDE time. HARM adds a stack of voices in the key, from octaves through fifths, thirds and sevenths to ninths.
- **FORM.** When FORM is on, the chart sets the key for every logic track. A section's last bar is decided at the start of that bar. A vamp lasts at least BARS and at most MAX bars. In between, it leaves when its rule fires: for example, 3 AND 5 leaves on bar 15, and CHNC leaves with a chance of A × 5% each bar. PIVOT spends the first bar of the new section on the notes the two scales share. ANTIC moves into the next key on the last beat of the section. NEXT ends the current section after the bar that follows. DENS makes the gates narrower or wider on some bars (AND ↔ XOR ↔ OR). REG shifts the register by an octave. COLOR pushes melodies toward the mode's color tone, or toward the root and fifth, and also moves the choir's vowels and the drum accents.

## Install

1. Download the latest `logic-groovebox-fwsc` artifact from this repo's **Actions** tab (build workflow).
2. Install it with Felucca's command-line installer, which uses the same update process as Felucca's web installer:
   ```
   pip install mido python-rtmidi
   python3 tools/fm1_install.py felucca.fwsc
   ```
   Felucca 1.8.2 and later handle the newer FM-1s with the UC25HQ80 flash chip (units with the M-VAVE logo on the front). This firmware is based on 1.8.5.
3. To go back to stock, run `python3 tools/fm1_install.py FM-1.fwsc` with M-VAVE's official V15 or V16 file, or use [Felucca's web installer](https://hugelton.github.io/Felucca/).

## Building and testing

`./build.sh` builds the firmware, as described in [BUILDING.md](BUILDING.md). It needs the JieLi toolchain and SDK, and the GitHub Action fetches both. The groovebox's host test renders 48 bars through the real sequencer, voices and effects:

```
python3 -c "import sys; sys.path.insert(0,'tools'); import build; build.generate()"
HALI="-Ifirmware/hal -Ifirmware/bsp/chip -Ifirmware/bsp/boards/fm1 -Ifirmware/src"
cc -O2 -w $HALI -Ibuild/gen -o build/host/logic_test tests/logic_test.c -lm && build/host/logic_test build/host/logic.wav 48
```

The test checks these things:

- T1's first bar matches Logic Rhythm's default rack exactly.
- Every melody and choir note is in the key that is sounding at the time.
- The vowel moves.
- The AABA chart enters B at bar 16 and returns to A at bar 31, where the vamp's 3 AND 5 rule fires.
- NEXT cues the next section.
- After 6,000 random knob turns, tempo changes and stops, no note is left hanging.

`tests/ui_test.c` covers the page cycles and the knobs. `tests/ui_render.c` draws and lints every groovebox screen.

## Code

- `firmware/src/logic_params.c` holds the state, the roles, the pages' knob values and their names.
- `firmware/src/logic.c` holds the engine: clocks, gates, the three roles and the form conductor. `seq.c` calls it once per audio block.
- `seq.c`, `params.c`, `ui.c`, `ui_input.c`, `ui_help.c` and `main.c` contain the hooks. Each is a few lines and marked `LOGIC GROOVEBOX`.

## Not done yet

- **Saving.** The groovebox settings live in RAM and return to the defaults at power-on. Felucca's project format has no room left for them, so they need a storage object of their own.
- A graph panel for the logic pages, such as clock lanes and gate states. The pages currently show the scope.
- MIDI output of the generated notes, and WAV/MIDI export, as in the browser apps.

## Credits and license

GPL-3.0-only, like Felucca. The groovebox layer is Copyright (C) 2026 Aaron van Dorn. Felucca is Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments. The engines ([Felucca-Engines](https://github.com/hugelton/Felucca-Engines), MIT) and the hardware layer ([felucca-bsp](https://github.com/hugelton/felucca-bsp), MPL-2.0) keep their own licenses; see [CREDITS.md](CREDITS.md) and [LICENSING.md](LICENSING.md). M-VAVE and FM-1 are trademarks of their respective owners. This project is not affiliated with M-VAVE or Hügelton Instruments.
