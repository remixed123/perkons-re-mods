# BREAK MAKER USER GUIDE

**BREAK MAKER** turns any of the Pērkons's four voices into a **drum break generator**. Give it a
one-bar break from the SD card: it cuts it on the drum hits, works out which are kicks, snares and
hats, and writes new breaks from them at the press of a button, locked to the sequencer.

* **A generator with eight characters**, from Straight to Breakcore. Each press writes a new break
  into the voice's track, with ghost notes, reverses and rolls where the character calls for them.
* **Always in time.** The break runs as a loop that fits the bar at whatever tempo.
* **11 pads** to mangle it live, while held, on the clock: rolls, reverse, freeze, half speed, tape
  stop, gate, random, filter throw, stutter.
* **16 pattern memories** in each bank: keep the breaks you like and switch between them as you play.
* **It can keep changing by itself**: a new variation of your pattern every 1 to 16 bars, or a little
  different each bar in GENERATE.
* **A fill button**: hold it for a busy fill, let go and the break carries on.
* **Very light on the processor**: about as much as a stock voice.

Based on official Pērkons firmware **1.3.0**. Unofficial; not affiliated with Erica Synths.

## Getting it

The easiest way is the [Perkons Mod Matrix Desktop](https://github.com/remixed123/modmatrix-desktop#mod-matrix-desktop)
app for macOS and Windows: nothing else to install. Load your own official firmware 1.3.0,
tick **BREAK MAKER** and press **PATCH IT**. No firmware files are provided here. To remove it,
flash the official firmware again.

voice-break-maker runs as a voice-map engine: in the Mod Matrix, on the **ENGINES** tab, tick
**ENABLE CUSTOM VOICE ENGINES**, then install BREAK MAKER. It takes the slot you install it in.

**BREAK MAKER and STEP SAMPLER can't be installed together**: the break lives in the memory the
Pērkons keeps for custom samples, which STEP SAMPLER uses too. While BREAK MAKER is installed,
the stock sampler (voice 4, ALGO 3) plays its factory closed hat, open hat and ride.

## Breaks on the card

Put up to 16 breaks on the card as `BREAKS/1.wav` to `BREAKS/16.wav`. A bank can have its own:
`BANKS/NN/BREAKS/n.wav` is used before `BREAKS/n.wav` (bank 1 is `BANKS/00`).

* **Loops of 1, 2 or 4 bars**, cut exactly at the start and end. BREAK MAKER plays the **first
  bar**, as 16 steps, at the Pērkons's tempo (its own tempo doesn't matter).
* **How many bars** it works out when the break loads: whichever makes the loop's own tempo
  closest to the Pērkons's tempo then. A 4-second loop at 120 BPM is 2 bars, not 1 bar at 60.
  A loop that could be either (2 bars at 175 BPM is also 1 bar at 87.5) goes by the tempo set:
  set the Pērkons near the loop's tempo before choosing it.
* **WAV, mono, 16-bit**, 44.1 kHz (other rates play too). Stereo, 24-bit or other files are
  ignored.
* **The bar played can be up to about 4.4 seconds** at 44.1 kHz (down to about 54 BPM). Anything
  longer is cut.
* **Slices:** see [the cut](#the-cut). If the WAV has exactly 16 cue points (most audio editors
  can add markers that save as cue points), those are used for 16, 8 and 4 slices.
* **The break loads when a voice plays BREAK MAKER** (not when the Pērkons starts, so start-up
  stays quick), and again when you choose another one. Loading takes a moment, during which the
  voice is silent.

One break is in memory at a time: every voice running BREAK MAKER plays the kit's break.

No breaks come with BREAK MAKER. Royalty-free Amen loops, such as Cyberworm's collections, are a
good place to start.

## Putting it on a voice

On the voice-map engine page (hold KIT and press MOD), press BREAK MAKER's column in the voice's
row. **Hold that step for half a second** to open its [configuration page](#the-configuration-page)
for that voice. The voice's analog filter, DRIVE, FX send and level stay with the voice; only
the sound engine changes.

**Quick start:** put a break on the card as `BREAKS/1.wav`, put BREAK MAKER on a voice, turn DECAY
fully right and press PLAY: the break plays. Open the configuration page and press **Jungle** (row 4,
step 6): a new break, in that style. Press it again for another one.

## Controls

| control | what it does |
|---|---|
| **TUNE** | **Pitch** in semitones, up to an octave either way. At 12 o'clock the break plays as recorded (at the Pērkons's tempo). How pitch works (speed or keep length) is set on the page |
| **DECAY** | **Gate**: how much of each slice sounds, from a tight chop to all of it. At the top (from about 95%) there's no gate: the break runs on. **Start fully right**, and turn it down for a chopped sound: with the cut at 16 a slice is only a step long, so the gate shortens every hit. In CHOP: how long each hit lasts, up to four steps, or until the next one at the top |
| **PARAM1** | Its job depends on MODE (below). |
| **PARAM2** | **The slice the trigger keys play**: fully left, the break from where it is; then a zone for each slice. It doesn't change what the generator wrote |
| **ALGO** | How the break plays (positions top to bottom):<br>1: **RUN**: the break loops, rearranged as the generator wrote it<br>2: **GENERATE**: RUN, and the steps the generator left alone may play other slices, a little different each bar, busier every fourth bar<br>3: **CHOP**: only the steps the generator wrote play, each silent after the gate, so there can be gaps |
| **MODE** | PARAM1's job (positions top to bottom):<br>1: **ROLL**: off, then 2, 3, 4, 6 or 8 hits inside the step<br>2: **MANGLE**: how often a step plays a different slice (in GENERATE: how much it changes)<br>3: **STUTTER**: a short piece of the slice looped for the step, from half a step down to 1/32 |
| CUTOFF, filter switch, DRIVE, FX SEND, LEVEL | The Pērkons's analog stages, as on every voice |

### The cut

How many slices the bar is cut in, chosen on the page (row 4, step 11: each press the next) and
saved with the kit. You can change it while the break plays: it's cut again at once.

| cut | the slices | LED |
|---|---|---|
| **16** | a sixteenth each, one a step | bright |
| **8** | an eighth each (2 steps): the classic Amen chop | medium |
| **4** | a beat each (4 steps) | dim |
| **Mix** | 16 slices, but the generator plays them in **pieces of 1, 2 or 4 steps, mixed in the same bar** | blinking |

Each cut is moved onto the drum hit nearest it, so each slice starts on its hit
even if the drummer was a little early or late.

## The configuration page

Each voice playing BREAK MAKER has its own configuration page. To open it, **hold** the voice's BREAK
MAKER step on the engine page for half a second.

The trigger keys still play the voices while the page is open. **SHUFFLE** goes back to the main
page; **SHIFT**, **KIT** or **MOD** to the engine page. **REC** and **CLEAR** only work with the
memories here: to record, go back to the main page.

![The configuration page: breaks on row 1, pads and auto-change on row 2, pattern memories on row 3, the generator's character, pitch, cut, fill and pattern actions on row 4](docs/configuration-page.png)

| row | steps | what they do |
|---|---|---|
| 1 | 1-16 | **The break**: `BREAKS/1.wav` to `16.wav`. Dim: on the card; bright: the kit's |
| 2 | 1-11 | **Pads**, while held: roll 1/8, roll 1/16, roll 1/32, reverse, freeze, half speed, tape stop, gate, random, filter throw, stutter |
| 2 | 12-16 | **[Auto-change](#auto-change)**: a new variation every 1, 2, 4, 8 or 16 bars. Press the lit one to turn it off |
| 3 | 1-16 | **[Pattern memories](#pattern-memories)**: press to play one, **REC** + press to store, **CLEAR** + press to empty. Dim: stored; bright: the one playing |
| 4 | 1-8 | **The generator's character**; each press writes a new pattern in it: Straight, Sparse, Boom bap, Halftime, Two-step, Jungle, Fills, Breakcore |
| 4 | 9-10 | **Pitch**: speed (pitch and speed together, as a sampler) or keep length (pitch without changing the slices' length) |
| 4 | 11 | **The cut**: each press the next, 16, 8, 4, Mix ([the cut](#the-cut)) |
| 4 | 12 | **[Fill](#the-fill)**, while held |
| 4 | 13-16 | **New pattern**, **Keep rhythm**, **Vary**, **Clear** (on release). **Hold** any of them for half a second to [undo](#undo) |

### The pads

| pad | while held |
|---|---|
| roll 1/8, 1/16, 1/32 | The slice playing when you press it, again and again at that rate |
| reverse | Everything plays backwards |
| freeze | A quarter-step piece of where it is, looped |
| half speed | An octave down, half as fast |
| tape stop | Slows to a halt over a beat; let go and it's back in place |
| gate | Chops it in 1/32 notes |
| random | Each step plays a random slice |
| filter throw | A low-pass filter falls over a beat; let go and it opens |
| stutter | A 1/32-step piece of where it is, looped: a buzzing stutter |

### The fill

Hold **Fill** (row 4, step 12) while the sequencer runs: from the next step, every step plays a hit,
mostly snares and kicks, many of them rolled or reversed, a different fill each time. Let go and the
break carries on where it would have been. Nothing is written, so your pattern stays as it is.

### The generator

BREAK MAKER sorts the break's slices into **kicks, snares, hats and ghost notes** when it loads,
so the generator can put them where they belong. Press a **character** and it writes a whole bar in
that style into the voice's track, over what was there. Press it again, or **New pattern**, for
another one.

It chops the way breaks are chopped: the bar is rearranged in **pieces of the bar**. The cut sets
how long a piece is:

* **16**: a step (a single hit).
* **8**: two steps (a kick and its hat, a snare and its ghost).
* **4**: a beat.
* **Mix**: 1, 2 or 4 steps, mixed in the same bar.

A piece always comes from a place of its own length in the bar (a 2-step piece from an even step,
a beat from a beat) and plays as it is in the break. The character says which pieces go where,
and in Mix, how the lengths mix:

| character | | Mix |
|---|---|---|
| **Straight** | the break, with one to three pieces swapped for others of their kind | mostly beats |
| **Sparse** | kick and snare pieces on the beats, room between (in CHOP): leaves space for the other voices | beats and pairs |
| **Boom bap** | kicks on 1 and 3, snares on 2 and 4, a doubled kick before 3 or 4 (slower breaks) | beats and pairs |
| **Halftime** | the snare on 3 only | mostly beats |
| **Two-step** | drum & bass: kick on 1 and the "and" of 3, snares on 2 and 4 | pairs and beats |
| **Jungle** | snares on 2 and 4, everything else shuffled, ghost notes, the last piece rolled | pairs and single steps |
| **Fills** | the break, then a busy last quarter, rolled and reversed | beats, then single steps |
| **Breakcore** | anything, rolls and reverses | mostly single steps |

When the break plays on from one slice into the next (a piece of 2 or 4 steps, or no jump at
all), it isn't restarted: with DECAY up, a piece sounds as one.

Once you have one you like:

* **Keep rhythm** keeps the steps that are on, and how they play (ghost, rolled...), and gives each of
  them another slice: mostly a kick for a kick and a snare for a snare, anything goes in the wilder
  characters. With no steps on, it writes a new pattern.
* **Vary** changes four to six of the steps that play (no more than half of them) and leaves the rest.
* **Clear** turns every step off. In **RUN** and **GENERATE** the break then plays as it is; **CHOP**
  is silent.

In **RUN** and **GENERATE**, the generator only writes the steps where the break jumps or plays
differently, so a step that is off isn't silent: the break runs on. In **CHOP** it writes every slice,
and a character's gaps are silent.

What it writes is an ordinary Pērkons pattern: you see it on the steps, LAST sets its length, and
it's saved with the pattern. If a break has no clear kick or snare, the generator places slices
by their position in the bar instead.

#### Undo

**Hold** New pattern, Keep rhythm, Vary or Clear for half a second to undo the last change. After
trying several new patterns or memories in a row, it goes back to the pattern and character you had before the first of
them, so you can try the characters and still return to where you were.

### Pattern memories

Row 3 holds **16 memories for the bank**, the same ones whatever the kit, for every voice running
BREAK MAKER:

* **REC + press** stores the voice's pattern there, over what it held, with its character.
* **Press** plays it: it's written into the voice's track at once, in time.
* **CLEAR + press** empties it.

The Pērkons forgets a pattern you haven't saved when you change to another one, so store the breaks you
want to keep here, or save the pattern.

A memory keeps the order of the slices, not the break itself, so the same one works on another break,
and with another cut or ALGO. They're saved on the card straight away (`BANKS/NN/BREAKS.MEM`).

### Auto-change

Row 2, steps 12-16: the pattern changes by itself **every 1, 2, 4, 8 or 16 bars**, as a press on Vary
would change it. Each voice has its own.

* It always varies **the pattern you had when you turned it on**, so it never wanders off. Choose another
  character or memory, or edit the steps, and it varies that one from then on.
* Press the lit step to turn it off: **your pattern comes back**. Going to another pattern of the
  sequencer drops the variations too, as it does any change you haven't saved.
* Like a variation you hear? Store it in a memory while it plays.
* If you save the Pērkons pattern while auto-change is on, it saves the variation playing. Turn it off
  first to save your own.

It isn't saved with the kit: it's off when the Pērkons starts.

## Saving

**Saved with the kit:** the break and its cut, and for each voice the generator's character and the pitch
mode. **Saved with the pattern:** what the generator wrote. **Saved with the bank:** the 16 pattern memories.

## MIDI and the sequencer

* The trigger keys and MIDI note 36 play the slice on PARAM2: while the sequencer runs, the break jumps
  there; while it's stopped, it plays at the break's own speed. Other notes transpose it, a semitone
  each.
* The generator uses a step's velocity for how it plays (plain, ghost, reversed, rolled), not for its
  level. If you send MIDI notes with velocity on, keep them at 112 or above for a plain sound.
* Track length (LAST), track rate and shuffle all apply: the break follows the sequencer's own
  steps.

## Processor use

BREAK MAKER uses about as much processor as a stock voice, a little more with keep length on.
