# SKIFT user manual

SKIFT is a polyphonic synthesizer: three oscillators feed two filters, six envelopes and three
modulators shape the sound, a step sequencer of effects (FX-SEQ) moves it in time, and an eight-slot
effects rack finishes it. This manual walks through the window from top to bottom.

- [Installing](#installing)
- [The window](#the-window)
- [Oscillators](#oscillators)
- [Filters and the mix strip](#filters-and-the-mix-strip)
- [Envelopes](#envelopes)
- [The lower panel: FX-SEQ, SEQ, ARP and MOD](#the-lower-panel)
- [Modulation](#modulation)
- [Macros and the voice panel](#macros-and-the-voice-panel)
- [The FX page](#the-fx-page)
- [Routing](#routing)
- [Presets](#presets)
- [Settings, dock and keyboard](#settings-dock-and-keyboard)
- [Updates and support](#updates-and-support)
- [Gestures at a glance](#gestures-at-a-glance)
- [Where SKIFT keeps its files](#where-skift-keeps-its-files)

## Installing

<img src="images/vst-compatible.png" alt="VST Compatible" width="110" align="right">

SKIFT comes as a VST®3 and an Audio Unit plugin and as a standalone app on macOS, and as a VST3
plugin and a standalone app (`SKIFT.exe`) on Windows. Some releases also include a CLAP plugin. The standalone app runs on its own; copy a
plugin to your system's plugin folder:

| Format | macOS | Windows |
|---|---|---|
| VST3 | `~/Library/Audio/Plug-Ins/VST3/` | `C:\Program Files\Common Files\VST3\` |
| CLAP (when included) | `~/Library/Audio/Plug-Ins/CLAP/` | `C:\Program Files\Common Files\CLAP\` |
| AU | `~/Library/Audio/Plug-Ins/Components/` | not available |

Rescan plugins in your host. SKIFT is an instrument: put it on a MIDI or instrument track.

## The window

The window is 1340 × 850 at 100 % zoom and can be resized; it keeps its proportions. Change the zoom
in [Settings](#settings-dock-and-keyboard).

### Header

From left to right:

| Control | What it does |
|---|---|
| **SYNTH** | The main page: oscillators, filters, envelopes, the lower panel and the voice panel. |
| **FX** | The effects rack. The modulators and envelopes stay below it, so rack knobs can be modulated. The small lock beside it keeps the rack when you load another preset. |
| **MATRIX** | The 16-route modulation matrix. |
| **ROUTING** | Opens the signal-flow view over the lower part of the page. |
| **‹ preset ›** | The current preset. Click the arrows or scroll to step through presets; it reads "Custom" when the sound no longer matches a saved preset. |
| Folder | Opens the preset browser. |
| Disk | Opens the browser with the save form. |
| Undo / Redo | Steps back and forward through every change you made. |
| Meter | Voices in use (for example "3/8v") and the left and right output level. |
| **DOCK** | Shows or hides the scope strip at the bottom. |
| **KEYS** | Shows or hides an on-screen keyboard with pitch and mod wheels. |
| **UPDATE** | Appears only when a newer SKIFT is out; opens its download page. |
| **DONATE** | Opens the donation window. |
| Gear | Opens the settings. |

The line at the bottom of the window names whatever is under the pointer and shows its value, and
gives hints while you map modulation.

### Module cards

Every module sits on its own card. A small coloured mark at the top of a card sits over the module's
on/off key and is lit only while the module is on. A module that is off is greyed out, including its
knobs' value arcs and modulation rings; you can still set it while it is off.

## Oscillators

There are three oscillators, OSC 1 to OSC 3, side by side. Each card has:

- **On/off** (the key with the light and the number).
- **Mode keys**: **AN**, **WT**, **FM**, **NO**, **SB**, **SM**.
- **F1** and **F2**: send this oscillator to Filter 1, Filter 2, or both.
- A display of the waveform and, under it, the stereo positions of the unison voices.

### Modes

| Mode | What it is | Menu | Extra knobs |
|---|---|---|---|
| **AN** analog | Classic shapes | Sine, Saw, Square, PWM, Triangle; and hard sync: Sync −, 2x, 3x, 4x, 6x, 8x | **PWM** (with the PWM shape) |
| **WT** wavetable | Scans through a bank of waveforms | 20 banks, from Basic Shapes and Analog Morph to Bell Partials and Fold Sine; and a warp mode: Off, Sync, Bend +, Bend −, Bend +/−, PWM, Asym, Flip, Mirror, Quantize, Fold | **WT POS** (position in the bank), **WARP** (warp amount) |
| **FM** | A sine modulated by a second sine | FM: Fixed Hz, or a ratio from 0.5x to 9x | **FM FRQ** (only in Fixed Hz), **FM AMT** |
| **NO** noise | Noise generators | White, Pink, Brown, Violet, Tape Hiss, Vinyl Crackle, Digital LFSR, Sample & Hold, Metallic, Wind / Air | none; the unison and phase knobs are hidden |
| **SB** sub | A sub oscillator one octave below the note | Pure Sine, Warm Tri, Sub Square, Sat Sine, Octave Sine, Fifth Sub, Saw Sub, Punch Sine | **DRIVE** |
| **SM** sample | Plays a sample | Twelve built-in samples (Analog Kick, Glass Bell, Choir Ah, Sub Drone and more) or a file of your own | **START** (start offset) |

In **SM** mode, **LOAD** opens a file (WAV, AIFF, FLAC, MP3, OGG, M4A or CAF), **LP** loops the sample
while the key is held, and **RV** plays it backwards. You can also drop an audio file onto any
oscillator: it switches to SM, loads the file and turns the oscillator on.

### Knobs

| Knob | What it does |
|---|---|
| **UNISON** | Number of stacked voices for this oscillator: 1 to 64. |
| **DETUNE** | How far the unison voices spread in pitch. |
| **SPREAD** | How far they spread across the stereo field. |
| **PITCH** | Coarse tuning in semitones. The **−** and **+** keys under it move a whole octave. |
| **FINE** | Fine tuning in cents. |
| **LEVEL** | Output level. |
| **PHASE** | Where the waveform starts. |
| **RAND** | How much the start phase varies from note to note. |

The mode's own knobs (WT POS and WARP, FM FRQ and FM AMT, DRIVE, START) join the top row beside
UNISON, DETUNE and SPREAD, so the card keeps its size in every mode.

## Filters and the mix strip

Filter 1 and Filter 2 are identical. Each card has its on/off key (**F1** / **F2**), a model menu, a
slope menu, a response display that follows the cutoff live, and seven knobs.

**Models (37)**, grouped in the menu:

- **Low-pass**: LP Clean, Ladder LP, Acid LP, Fat LP, Grit LP, Scream LP, Smooth 12 LP, Sub-Zero LP, Silk LP
- **Band-pass**: BP Clean, Ladder BP, Scream BP, Vocal BP, Wide Band, Reso Morph BP
- **High-pass**: HP Clean, Ladder HP, Grit HP, Scream HP, Acid HP, Air Shelf HP
- **Creative and FX**: Notch, Peak, LP + Notch, Twin Peak, HP + Peak, Triple Notch, Comb +, Comb −,
  Diffuser Comb, Formant A-U, Vowel AEIOU, Phaser 4P, Phaser 8P, Allpass, Ring Filter, Bit-Crush LP

**Slopes**: 6, 12, 18, 24, 36 and 48 dB per octave.

| Knob | What it does |
|---|---|
| **CUTOFF** | Cutoff frequency. |
| **RES** | Resonance. |
| **ENV** | How much the filter envelope moves the cutoff, up or down. |
| **DRIVE** | Saturation into the filter, in dB. |
| **FAT** | Thickens the filter's character. |
| **KEY** | How much the cutoff follows the played note. |
| **VEL** | How much velocity moves the cutoff, up or down. |

### Mix strip

The narrow card between the filters decides how they combine:

- **F1 / F2**: balance between the filters when they run in parallel.
- **F1 VOL**, **F2 VOL**: each filter's output level.
- **F2 INV**: flips Filter 2's polarity. Try it when the two filters sound thin together.
- **Routing menu**: **Parallel**, **F1 > F2** (Filter 1 into Filter 2, the default) or **F2 > F1**.

## Envelopes

The envelope card has six tabs: **AMP** (volume), **FLT 1** and **FLT 2** (the filters' cutoff), and
**MOD 1** to **MOD 3**, which do nothing until you map them (see [Modulation](#modulation)).

| Knob | What it does |
|---|---|
| **ATTACK** | Time to rise to full level. |
| **HOLD** | Time held at full level. |
| **DECAY** | Time to fall to the sustain level. |
| **SUSTAIN** | Level held while the key is down. |
| **RELEASE** | Time to fall to silence after the key is released. |
| **CURVE** | Bends the attack, decay and release segments together. |

- **DIGITAL / ANALOG** switches between straight power curves and softer, capacitor-like curves.
- **BYP** bypasses an envelope (FLT 1, FLT 2, MOD 1 to 3). **INV** turns a mod envelope upside down.
- **LINK F1** (on FLT 2) makes Filter 2 follow Filter 1's envelope.
- **MAP** (on MOD 1 to 3) starts mapping that envelope onto knobs.
- In the graph, drag the points to change times and the sustain level, drag a segment up or down to
  bend it, and double-click a segment to straighten it. Right-click the graph to bypass or invert.

## The lower panel

The wide panel under the oscillators has four tabs: **FX-SEQ**, **SEQ**, **ARP** and **MOD**.
**EXPAND** gives the panel the whole page; **COLLAPSE** brings it back.

Beside the tabs are power keys (FX-SEQ, SEQ and ARP can run at the same time) and locks. A lock keeps
that section's settings when you load another preset: one for FX-SEQ, one shared by ARP and SEQ, and
one for MOD that covers the LFOs, step modulator, mod envelopes, matrix and macros.

### FX-SEQ

FX-SEQ is a 16-step sequencer where each row (lane) drives an effect on the synth's output. The row
of numbers at the top is the step grid; the blue brace above it is the loop. Drag either end of the
brace to change the loop length, or drag its middle to move it.

**Lanes**

| Lane | What a step does |
|---|---|
| **TUNE** | Transposes that step, −48 to +48 semitones. Drag a number up or down; double-click a number to reset it, or the TUNE name to reset the row. |
| **GATE** | Opens and closes the sound rhythmically. |
| **CHOP** | Sends the step into a cloud of grains. |
| **FILT** | Opens and closes a step filter. |
| **REV** | Throws the step into a reverb. |
| **ECHO** | Call and response: outlined steps show where the echoes land. |
| **TIME** | Repeats the step (ratchets). |
| **BEND** | Slides into the step. |
| **HOLD** | Ties the step to the next. |
| **FX 1 to FX 6** | Added with **+ FX**. Each runs one of the rack's effects, and its steps draw that effect's wet amount. |

Drag up and down on a step to set its amount, or drag across steps to draw. Each lane's header has:

- ▲ ▼ to change the lane's order (top to bottom is the order the effects run in)
- a lock that keeps the lane as it is when you press **RND ALL**
- the lane's name: click to show its settings, right-click to choose another effect
- **S** solo (several lanes can be soloed), **B** bypass, **RND** random steps, **X** remove the lane

**Settings for the selected lane** appear on the left. Click the coloured bar at the top to switch the
lane's effect or to bypass, lock, randomise, clear or remove it.

| Lane | Settings |
|---|---|
| **GATE** | Grid and step count, a stereo gate editor (drag to set the level, click to clear a step, hold Shift to edit left and right together; ‹ › shift the pattern and **INV** inverts it), **GATE**, **LENGTH**, **SMOOTH** |
| **GRAIN** | **CHOP**, **GRAIN** size, **REVRS**, **PITCH**, **SCATTR**, **DENS**, **SPREAD** |
| **FILT** | Mode: Warm LP, Reso BP, Acid HP, Formant; **FILT**, **RES** |
| **REV** | Style: Lush Plate, Dark Hall, Shimmer, Dub Spring, Cathedral, Tribal Room; **REVERB**, **DECAY**, **AUTO**, **PREDLY**, **LO CUT**, **HI CUT**, **WIDTH** |
| **ECHO** | Answer after 1, 2, 3, 4, 6 or 8 steps; **ECHO**, **FDBK**, **PITCH** |
| **PITCH** | A groove menu and an interval set; **MELODY**, **BEND** |
| **TIME** | Repeat set (Repeat 2-3-4, Repeat 2-4-8, Triplet 3-6-12, Mixed 2-3-6, Roll 4-8-16); **CHANCE**, **SHAPE** |
| **FX 1 to 6** | The effect's preset and mode, **S**, **B**, **CLR**, **RND** and up to eight of its knobs |

Every lane page except the FX rows has its own preset menu. Under every page, the **OUT** row sets
**SWING**, **SMOOTH**, **COMP** (compression of the result) and **MIX**.

**Top and bottom bars**

| Control | What it does |
|---|---|
| Preset menu | 108 FX-SEQ presets. |
| **RND ALL** | Generates a new musical pattern, keeping locked lanes. |
| **SYNC** | Steps follow the host tempo (with a division menu); off, a rate bar in Hz. |
| **EXPAND** | Gives FX-SEQ the whole page. |
| **+ FX** | Adds an FX lane, or brings back a removed lane. |
| Rate | The step length when synced, for example 1/16. |
| **Retrig / Free / Env** | Retrig restarts the pattern on a note played from silence, Free never restarts, Env plays the loop once per note. |
| **DENS** | Density: thins the pattern out or fills it in. |
| Meter | Off, Host, or a time signature from 2/4 to 15/16 (needs SYNC). |
| **Pattern** and **SAVE** | Your own saved patterns: only the lanes' steps and the loop. |
| **RHYTHM** | Set one of 22 rhythms on a lane, combine rhythms, rotate, invert, add rests, fill or clear. |

### SEQ

A note sequencer that plays a clip of notes from the key you hold, shown and edited in a piano roll.

- **ON**, a preset menu and a division menu ("As ARP" follows the arpeggiator's rate). The menu holds 104
  patterns and, under **Pieces**, written-out pieces; choosing one replaces the clip. **CLEAR** removes
  every note.
- **The clip** can be any length (up to 4096 steps) and hold up to 2048 notes, several at once. It is
  timed in steps of SEQ's division, so the division, MULTIPLY, SYNC, RATE and swing set its pace; the loop sets how long it runs.
  A note plays from the key you hold: on the piano roll's keyboard the marked key is where the held key
  plays. A piece is written in its own key: a held key moves it to that key (by at most a tritone, so it
  stays in its register), and PLAY plays it as written.
- **Drawing and editing**: click on empty space to place a note (as long as the last one drawn), or
  Cmd-drag (Ctrl-drag on Windows) to draw one, longer to the right. Drag over empty space to select the
  notes it covers (Shift-drag adds to the selection); dragging a selected note moves all of them, its right
  end stretches them. Alt-click or right-click removes a note. With notes selected: **Delete** removes them, the arrows move them (Shift + up / down
  an octave), **Cmd+D** duplicates them, **A** and **S** turn accent and slide on and off. **Cmd+A**
  selects all, **Esc** none. The lane under the notes sets each note's velocity.
- **Snap**: the corner over the keys chooses the grid notes are drawn, moved and stretched to: Free,
  1/4 or 1/2 step, Step, Beat or Bar.
- **The loop**: SEQ plays the clip from the loop's start to its end, over and over. The ruler's handles set
  both: the right one the clip's length (the loop's end), the left one where the loop starts. They land on
  the bar and beat lines and note starts near them (in a piece those fall between steps), else on the snap
  grid. Notes outside the loop are kept and shown faintly, and play again once the loop takes them in. A
  clip opens looping from its first step.
- **Moving around**: the ruler on top numbers the bars; drag it between the handles to scroll. The wheel scrolls the notes up and
  down, Shift-wheel or a sideways swipe scrolls in time, Cmd-wheel or a pinch zooms; there are scroll bars
  on the right and at the bottom. A clip opens fitted: the whole of it in view. While SEQ plays, the view
  stays still and turns to the next page when the playhead runs past its right edge (or back to the start)
  until you scroll; double-click the ruler to follow it again.
- Notes on whole steps, one at a time, play as SEQ's steps always have: a new note ends the one before,
  GATE shortens a note, a SLIDE holds it into the next note (the same pitch ties), and ACCENT makes
  accented notes hit harder and the others step back. Chords, notes between steps and pieces play on
  voices of their own (up to 32 at once).
- Knobs: **FLT VEL** (velocity into the filters), **ACCENT**, **GATE**, **SWING**, **MULTIPLY**.
  SEQ has its own **GATE**, **SWING**, **MULTIPLY**, **SYNC**, **RATE** and **RETRIG** (and no meter: its loop
  sets how long it runs): the same
  controls on the ARP page set the ARP's, also when the ARP plays on top of SEQ. Shared are only what both
  play from or with: the held keys and **LATCH**, **PLAY** / **STOP**, **MOD** (macro keyframes),
  the glide mode and the ARP + SEQ mode menu. "As ARP" in SEQ's division menu takes the ARP's note value.
- A new division, MULTIPLY or RATE takes over at the next step of the new grid, so a slow step such as
  1/1 never has to run out first.
- The clip is saved with the session and in your presets, and undo / redo covers its edits. Older SKIFT
  versions open such presets with the pattern they kept in their 16 steps. Host automation of the old
  step parameters (Pattern Note, Length, Velocity, Accent, Slide and Steps) no longer changes what plays.
- **Pieces**:
  - **Nocturne in D-flat**: an original piece in Chopin's manner, about 2 minutes at 120 BPM with
    MULTIPLY 0.65 (preset **PNO Nocturne in D-flat**).
  - **Ballade No. 1 (Chopin)**: the Largo and the Moderato theme of the Ballade in G minor, Op. 23, bars
    1–35, closed on a G minor chord, with rubato and the melody voiced over the accompaniment; about
    2:28 at 120 BPM with MULTIPLY 1.0 (preset **PNO Ballade No. 1 (Chopin)**). The notes come from the
    Mutopia Project edition typeset by Javier Ruiz-Alma, licensed CC BY-SA 4.0; see
    `Source/Data/SeqScoresBallade.h`.

### ARP and SEQ together

With both on, the mode menu on the ARP/SEQ page sets how they play:

- **Follow SEQ** (new patches): each SEQ step starts an arpeggio on that step's note and plays it for
  the step's whole length, holds included. Rests are silent. The ARP's pattern, octaves and rate shape
  the arpeggio; SLIDE carries it on into the next step without a restart. Ratchets are left out.
  A clip with chords, notes between steps or a piece does not sound itself: the ARP arpeggiates the notes
  it sounds at each moment, in its own pattern, octaves, gate, swing and note value.
- **Layer** (sessions saved before this mode existed): the ARP and SEQ play as two voices, the ARP on
  SEQ's step grid.

### ARP

- **ON**, **PLAY** / **STOP** (runs without holding a key), **LATCH** (keeps playing after you let go),
  **SYNC** and **RETRIG**. PLAY starts on the first step. While the DAW plays, the pattern instead keeps
  its place in the song, unless RETRIG is on: then it starts on the first step at the next grid line.
- **Pattern**: Up, Down, Up/Dn, Down/Up, Random, As Played, Up/Dn 2.
- **Progression**: Serial, Round, Leap, Repeat. **Restart**: off, or after 3 to 32 steps.
- **Glide mode**: Time or Rate. A meter menu like FX-SEQ's.
- Knobs: **OCTAVES** (1 to 4), **GATE**, **SWING**, **MULTIPLY** (0.5x to 2x).
- **MOD** maps the macros over the notes as keyframes: choose **M1** to **M4** in the bar on top, then click
  on the notes to place a keyframe of that macro (its height sets the value) and drag to move it.
  Right-click or double-click a keyframe to remove it; Cmd-click (Ctrl-click on Windows) sets its macro and
  its fade to the next one. The chosen macro stands out, the others step back; picking up a keyframe
  chooses its macro. The keyframes play whenever there are any; on the SEQ page they span the loop.
  - While they play, a bar under **MOD** shows the macro's value as the modulator tabs show theirs, each
    of **M1** to **M4** shows its own, and the macro knobs turn with them.
  - Right-click **MOD** to remove all macro modulation, or **M1** to **M4** to remove that macro's.
- 51 presets.

### MOD

Three modulators side by side. None of them does anything until it is mapped.

**LFO 1** and **LFO 2**

- **ON**, **SYNC** (division menu, or **RATE** from 0.02 to 50 Hz when off), **UNI** (positive only
  instead of up and down) and **MAP**. Pressing MAP also switches the LFO on.
- Shape: Sine, Triangle, Saw Down, Saw Up, Square, Pulse 25%, S&H, Smooth Rand, Exp Pluck, Draw.
- Trigger: **Trig** restarts it on each note, **Free** lets it run, **Env** plays it once per note.
- **DEPTH**, **PHASE**, and in Draw mode **CURVE** (Steps, Hold, Lines, Round). In Draw mode, drag in
  the display to draw the shape; right-click for a grid, snap, shape presets, smoothing, flip and reverse.

**STEP**

- **ON**, **SYNC**, **MAP**, trigger mode, and 1 to 16 **STEPS**.
- A pattern menu (Ramp Up, Ramp Down, Triangle, Sine, Square, Stairs, Gallop, Tresillo, Random and
  more), or drag the bars in the display to draw your own.
- **RATE**, **DEPTH**, **SMOOTH**, **SWING**.

Click a modulator's title or display to highlight every knob it is mapped to.

## Modulation

Any modulation source can move almost any knob. There are 16 routes.

**Sources**: LFO 1, LFO 2, Step LFO, the six envelopes (Amp, Filter, Filter 2, Mod 1 to 3), Velocity,
Mod Wheel, Aftertouch, Key Track, Random (a new value on each note), Pitch Bend and Macros 1 to 4.

### Mapping with MAP

1. Press **MAP** on a source: an LFO, STEP, a mod envelope, a macro or the mod wheel.
2. Press on a knob and drag. The knob's current value is where the modulation starts; where you let go
   is where it reaches at full strength. Hold **Shift** for finer control.
3. Press the same **MAP** key again to stop mapping.

While mapping, Alt-click or double-click a knob to remove its mapping. If all 16 routes are in use the
status line says "MATRIX FULL"; free one in the MATRIX page.

### Rings on the knobs

Every mapping draws a coloured ring around its knob, one colour per source, with a dot that moves
with the modulation.

- Drag a ring or its dot to change how far it reaches (Shift for finer control).
- Double-click a ring to remove it.
- Right-click it to switch between **UNI** (from the knob's value in one direction) and **BI** (both
  ways around the knob's value).
- Hover over it to see the source, the amount and the polarity.

Some routes made in the MATRIX page drive several knobs at once: all oscillators' pitch, both filters'
cutoff, or all oscillators' PWM. Dragging one of their rings splits the route into one route per knob
at the same depth, so from then on each knob is set on its own.

### The MATRIX page

Each of the 16 rows (R1 to R16) has a **MAP** key, a **SOURCE** menu, a **DESTINATION** menu, an
**AMOUNT** knob, a **UNI / BI** switch and **X** to clear the route. Besides every knob, the
destinations include shared targets (All Osc Pitch ±12 or ±24 semitones, F1 + F2 Cutoffs, All Osc PWM,
Output Amp, Master Pan), envelope times, modulator rates, glide, unison, master pitch, every effect
knob in the rack and the FX-SEQ amounts.

### Right-click menu on a knob

- Reset the knob to its default.
- Remove one mapping, or all mappings on this knob.
- Switch a mapping between UNI and BI.
- **Modulate With…**: map a source straight away, at 35 %.
- Reset all macros, or clear every mapping in the patch.

## Macros and the voice panel

### Macros

**M1** to **M4** are knobs you map to anything; **WHEEL** sets how far the mod wheel reaches. Each
has a **MAP** key under it. **MOD MATRIX (n/16)** in the corner shows how many routes are used and
opens the MATRIX page.

### Voice panel

| Row | Controls |
|---|---|
| **VOICE** | **MODE**: Poly, Mono, Legato, Unison, Unison Legato. **VOICES** (1 to 16), **U DET** and **U WIDE** (unison detune and width; only in Poly and the unison modes). |
| **PLAY** | **PRIORITY** (Last, Low, High; for the mono modes), **VEL** (velocity sensitivity), **GLIDE** (0 to 500 ms), **BEND** (pitch-bend range, 0 to 48 semitones). |
| **CHORD** | **VOICING** and the **CHORD** switch: every note you play (or the ARP or SEQ plays) becomes a chord. Voicings: Major, Minor, Power 5th, Octaves, Sus2, Sus4, Maj7, Min7, Dom7, Min9, Maj9, Add9, Min11, Dim7, Aug, Techno Min, Quartal, Dark Phryg. |
| **TUNE** | **MICROSCALE**: Default Scale (equal temperament) or one of 19 alternative tunings, such as Just Intonation, Equal 19, Bohlen Pierce, Slendro and Pelog. **TRANS** transposes the whole synth (−24 to +24, with octave keys); **FINE** tunes it ±100 cents. |
| **OUT** | **GAIN** (−60 to +12 dB) with **LIM**, a soft limiter (on by default); **PAN**; **WIDE** (stereo width); **B FREQ** with **B.MONO**: everything below that frequency (40 to 400 Hz) is folded to mono. |

GLIDE works in every mode: a new note slides from the previous one while that is still sounding,
held or in its release; after silence a note starts on its own pitch.

| Mode | Voices | A new note while one sounds |
|---|---|---|
| **Poly** | one per note, up to VOICES | plays alongside it |
| **Mono** | one | takes over and restarts the envelopes |
| **Legato** | one | takes over; while keys overlap, the envelopes keep running |
| **Unison** | VOICES stacked on one note, spread by U DET and U WIDE | like Mono |
| **Unison Legato** | the same stack | like Legato |

## The FX page

The rack has eight slots that run from left to right. Each slot's title is a menu: pick an effect, or
**EMPTY**. Every effect can run in two slots at once, as two independent copies; an effect that
already sits in a slot is marked with its slot number in the menu.

On each card:

- The symbol in the top-left corner switches the effect on and off; a card that is off shows **OFF**.
- **Preset** recalls settings made for that effect.
- The display shows what the effect does.
- Drag the six-dot grip in the top-right corner to move the effect to another slot.
- **MIX** and **GAIN** are at the bottom of every card.

**Effects**

| Effect | Modes and main controls |
|---|---|
| **Distortion** | 18 types; INPUT, DRIVE, BIAS, LO CUT, TONE |
| **Chorus** | Classic, Wide, Ensemble, Quad, Vibrato; RATE, DEPTH, DELAY, FDBK, SPREAD, OFFSET, SMEAR, DETUNE, LO CUT, HI CUT |
| **Delay** | Stereo, L-C-R, Filtered, Tape, Diffuse, Shimmer, Swing; SYNC, P-P (ping-pong), L=R (link sides); time, FDBK, STEREO, WIDE, DETUNE, SMEAR, SHIMMER, LO CUT, HI CUT |
| **Reverb** | P-P, FREEZE; SIZE, DAMP, WIDTH, PREDLY, MOD, LO CUT, HI CUT |
| **Phaser**, **Flanger** | RATE, DEPTH, FREQ (phaser), FDBK |
| **Tremolo / Pan** | RATE, DEPTH, STEREO, SHAPE |
| **Compressor** | THRESH, RATIO, ATTACK, RELEASE |
| **3-Band EQ** | LOW, MID, MID FREQ, HIGH |
| **Bitcrusher** | BITS, DOWN (sample-rate reduction) |
| **Filter** | Low Pass, High Pass, Band Pass, Notch and every synth filter model; slope; CUTOFF, RES, DRIVE, FAT |
| **Tape / Vinyl** | Brake, Spin Up, Half-Speed, Scratch, Reverse; SPEED, CURVE, FLUTTER |
| **Stutter** | Repeat, Pitch Up, Pitch Down, Reverse, Drill; RATE, GATE, PITCH, FDBK |
| **Grain** | Cloud, Crystal, Stretch, Octave Up, Shimmer 5th; SIZE, DENS, PITCH, SCAT, FDBK, SPREAD |
| **Ring / Freq** | Ring Sine, Ring Trash, Freq Shift, AM Warp, Stereo Dual; FREQ, SPREAD, DRIVE, TONE |
| **Metallizer** | Comb+, Comb−, Chord Min, Chord Maj, Spectral; PITCH, DECAY, DAMP, SPREAD |
| **Pitch / Micro** | Pitch Shift, Micro Widen, Octaver, Fifth, Detune Thick; SEMI, FINE, DELAY, FDBK |
| **Transient** | Classic, Isolate, Snap, De-Click; ATT, SUS, SENS, DRIVE |
| **Formant / Wah** | A-E-I-O-U, Talkbox, Phaser Comb, Robot, Auto-Wah; VOWEL, SHIFT, RES, ENV |

Chorus, Delay, Phaser, Flanger and Tremolo can follow the host tempo with **SYNC**.

## Routing

**ROUTING** opens a live picture of the signal path: only the modules that are on, with level meters
on the connections and "SIGNAL STOPS HERE" where a path ends. The sound runs from the oscillators
through Drive, the filters, the amp, FX-SEQ and the rack to the output, on up to three buses:
**BUS A** (main), **BUS B** (parallel) and **POST-SUM** (after the two are added).

- **A**, **B**, **C**, **D**: ready-made chains. A: voices, filters, FX-SEQ, rack. B: distortion
  first. C: tone effects, FX-SEQ, then delay and reverb. D: rack and FX-SEQ in parallel.
- **F1 || F2 / F1 → F2 / F2 → F1** steps through the filter routings.
- **DRIVE PRE** puts the distortion before the filters.
- **RESET ROUTING** puts everything back on Bus A.

Drag a cable from an oscillator to Filter 1, Filter 2 or the amp. Drag one filter onto the other to run
them in series. Drag effects left or right to reorder them, down to Bus B, or right to Post-Sum. Click
a wire to switch it off and on. Right-click any module for the same choices as a menu.

## Presets

SKIFT comes with 185 factory presets. Their names start with their type: **AC** acid, **ARP**, **BS**
bass, **DR** drums, **FX**, **KEY** keys, **LD** lead, **MIC** microtonal, **ODD** odd meter, **PAD**,
**PLK** pluck, **PNO** piano, **SEQ** sequence and **TIV** tivoli.

The **PNO** (Piano) presets are a concert grand built from SKIFT's own oscillators: a struck, bright attack
that mellows as it rings, harder notes brighter, the bass ringing longer than the treble, two strings a note
and a concert hall. **PNO Concert Grand** is the instrument to play; **PNO Nocturne in D-flat** and
**PNO Ballade No. 1 (Chopin)** play their pieces on it from SEQ (press PLAY, or hold a key to choose the key).

The **ODD** (Odd Meter) presets play SEQ and ARP in different time signatures. SEQ loops a pattern as
long as a bar of its time signature, such as 5/4, 7/8, 11/8, 13/8, 7/16 or 15/16. With Follow SEQ the ARP plays triplets, quintuplets or
septuplets inside each step; with Layer it plays on top with a cycle of its own, such as five notes over a
7/8 bar. One held key is enough.

The **MIC** (Microtonal) presets play chords in tunings other than equal temperament, written so that they
sound sweet there: each chord is written out note by note in the SEQ clip, on intervals the scale tunes pure
or close to it, and the ARP (Follow SEQ) plays the written notes. CHORD is on only where its voicing is pure on
every root the line plays. The FX-SEQ TUNE lane moves the whole sound at once, so the chords stay as they are.
Press PLAY or hold C3: the tunings are laid out from C, and another key gives other intervals.

| Preset | Scale | What happens |
|---|---|---|
| **MIC Just Intonation Cadence** | Just Intonation | C – Am – F – G as 4:5:6 and 10:12:15 triads, with no beating. |
| **MIC Just Major Pulse** | Just Intonation | CHORD Major on C, F and G: a pure 4:5:6 triad on every pulse. |
| **MIC Lydian Pure Maj7** | Impressionism 2 | A just Lydian: Cmaj7 – D/C – Bm7 – Em7. |
| **MIC 19-EDO Meantone Chorale** | Equal 19 | C – Am – F – G in 19 steps to the octave: pure minor thirds, major thirds 7 cents flat. |
| **MIC Pythagorean Quartal** | Gamut | CHORD Quartal: stacks of pure 4:3 fourths on D, C, F and G, moved up a fourth each half bar. |
| **MIC Slendro Bell Garden** | Slendro | A balungan line on bells, each note with the octave below and the slendro fifth (kempyung). |
| **MIC Pelog Kempyung** | Pelog | CHORD Major is root, kempyung and octave in Pelog; the ARP strikes the held key as a gong. |
| **MIC Hijaz Over Drone** | Eastern Frets | Maqam Hijaz in octaves over a pulsing C drone; the last bar moves to G. |
| **MIC Barock Prelude** | Barock and Roll | Broken chords in C in a Kirnberger-like well temperament, where C's thirds are purest. |
| **MIC Bohlen-Pierce Chorale** | Bohlen Pierce | 3:5:7 chords and their 5:7:9 inversion on square waves, 13 steps to the 3:1 tritave. |

The **TIV** (Tivoli) presets are the wild side of the same scales: SEQ, ARP, CHORD and the TUNE lane together,
with chord types and ARP octaves landing where the scale puts them (the **TIV** patterns in SEQ's menu are
theirs). Hold C4 for the modes as written.

| Preset | Scale | What happens |
|---|---|---|
| **TIV Bohlen-Pierce Tritaves** | Bohlen Pierce | A Lambda-mode line in 13/8; Major becomes the 5:7:9 triad; TUNE leaps a tritave (3:1). |
| **TIV 19-EDO Meantone Run** | Equal 19 | A run through 19 steps to the octave, rolled in 1/32 triplets; TUNE moves it I – V – IV. |
| **TIV Slendro Gong Chime** | Slendro | A balungan line in 5/4 on an FM bell; Minor becomes root, slendro fifth and upper fourth. |
| **TIV Pelog Seven Spiral** | Pelog | A seven-step 7/8 line; Major becomes root, the 682-cent pelog fifth and the octave. |
| **TIV Hijaz Aksak 9/8** | Eastern Frets | Maqam Hijaz in 9/8 (2+2+2+3) with just fifths; TUNE moves it to G. |
| **TIV Maqam Rast Neutral** | Eastern Keys | Maqam Rast in 12/8 with neutral triads; the ARP plays on top (Layer); TUNE moves to G and F. |
| **TIV Crypto Bach Toccata** | Crypto Bach | Keys that look chromatic play a prelude figure; Dim7 stays a diminished seventh on every key. |
| **TIV Negative Harmony** | Inverted Octaves | Every key mirrored around C: major chords come out minor, C A F G as C Eb G F. |
| **TIV Whole-Tone Mist** | Impressionism 1 | Whole-tone lines with comma shadows and augmented chords; TUNE a whole tone up and down. |
| **TIV Octave Toggle Leaps** | Octave Toggle | Odd keys leap an octave: an 11/8 line in wide leaps and quartal chords over three octaves. |

**The browser** (folder key in the header):

- Choose **All**, **Factory**, **User** or **Favourites**, or a category.
- Type anywhere to search names, tags and authors; **Esc** clears the search or closes the browser.
- Click a preset to load it; double-click it or press **Enter** to load it and close the browser.
- The star marks a favourite.
- **SAVE**, **SAVE AS...**, **RENAME**, **DELETE** (moves the file to the trash), **REVEAL IN FINDER**
  and **INIT** (a clean starting sound).
- When saving you can give a name, category, tags, author and description. Factory presets cannot be
  overwritten: saving one makes your own copy.

The locks on the FX tab and in the lower panel keep those sections when another preset loads, so you
can, for example, audition bass presets through the same FX-SEQ pattern.

## Settings, dock and keyboard

**Settings** (gear icon):

- **Window zoom**: 50 %, 75 %, 100 %, 125 % or 150 %.
- **HARDWARE HEADERS**: high-contrast section headers.
- **ECO MODE (20 FPS)**: lower animation rate and paused scopes, to save processor time. ECO also turns off the AMBIENT light, which comes back when ECO is off. The theme stays as it is.
- **MULTI-CORE**: render the voices on several processor cores instead of one, so a heavy patch with
  many notes fits within what the host allows a plugin. The sound stays exactly the same. Off by
  default: a host that already spreads its plugins over the cores, or a project with many SKIFTs, may
  run better with it off, so try it when one SKIFT runs out of processor time. It applies to every
  open SKIFT.
- **TOOLTIPS**: hover help.
- **UPDATE CHECK**: look for a newer SKIFT once a day (takes effect at the next start).
- **CHRISTMAS**: a seasonal theme. It comes on by itself from 1 December to 15 January. Turn it off and it stays off until that season ends; next December it comes back. Turned on outside the season, it stays on until you turn it off. The hardware looks like Studio Hardware weathered outdoors: its colours go half way to warm slate, verdigris and rust, with moss in the gaps between the modules and a little snow on their top edges. A string of lamps weaves in and out round the window, and now and then a bulb blinks. Sprigs of spruce hang in at the corners and down the sides, and three gingerbread men sit on module edges. Nothing covers a control. Drag a gingerbread man to carry him: let go over a module's top edge and he sits on it, anywhere else he stands. Put him down on the sequencer's grid (or the graph the tab shows) and he plays the opening of Jingle Bells.

**DOCK** shows a strip with four live views of the output: **SCOPE**, **SPECTRUM**, **3D WATERFALL**
and **VECTORSCOPE**. Click a view to enlarge it; click again to bring it back.

**KEYS** shows an on-screen keyboard with a **pitch wheel** (springs back to the centre), a **mod
wheel** (drag or scroll) and a bend-range menu (off, or ±1 to ±48 semitones; the same setting as
BEND). Double-click a wheel to reset it; right-click it to map the pitch bend or mod wheel.

## Updates and support

When **UPDATE CHECK** is on, SKIFT asks once a day whether a newer version has been released. It sends
nothing about you or your computer. When there is a newer version, an **UPDATE** key appears in the
header; click it to open the download page.

**DONATE** opens a window with a link to a PayPal donation page. Donations support new presets, sound
research and free updates. Thank you!

## Gestures at a glance

| Where | Gesture | Result |
|---|---|---|
| Any knob | Drag up or down, or scroll | Change the value |
| Any knob | Hover | Name and value in the status line |
| Any knob | Right-click | Reset, mapping and modulation menu |
| Menus with ‹ › | Click the arrows or scroll | Step through the list |
| A knob while mapping | Drag | Set the mapping's depth (Shift: finer) |
| A knob while mapping | Alt-click or double-click | Remove its mapping |
| A modulation ring | Drag / double-click / right-click | Depth / remove / UNI or BI |
| FX-SEQ lanes, SEQ grid, STEP bars, drawn LFO | Drag | Draw |
| Envelope graph | Drag points or segments; double-click a segment | Change times and curves; straighten |
| An oscillator | Drop an audio file | Load it as a sample |
| Preset browser | Type, Enter, Esc, arrow keys | Search, load, close, move |

## Where SKIFT keeps its files

| What | macOS | Windows |
|---|---|---|
| Presets (`*.synthpreset`) and favourites | `~/Library/Application Support/SKIFT/Presets/` | `%APPDATA%\SKIFT\Presets\` |
| FX-SEQ patterns (`*.fxpattern`) | `~/Library/Application Support/SKIFT/FX Patterns/` | `%APPDATA%\SKIFT\FX Patterns\` |
| Window and settings (`ui_settings.xml`), update check (`update_check.xml`) | `~/Library/Application Support/SKIFT/` | `%APPDATA%\SKIFT\` |

Presets, patterns and settings saved by early test builds in an older folder are moved into this
folder the first time SKIFT starts, and those preset files still load.

## Trademarks

VST is a registered trademark of Steinberg Media Technologies GmbH. Audio Units is a trademark of
Apple Inc.
