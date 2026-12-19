# voice-stone

**STONE**: a fifths pad through a gritty tape delay that locks to the tempo, on
any of the four voices. Slow, warm chords that swell in, with repeats that drift, warble
and darken as they fade.

Based on official Pērkons firmware **1.3.0**. Unofficial; not affiliated with Erica Synths.

## Getting it

Build Pērkons firmware with **voice-stone** ticked in the **Mod Matrix**, from your own official
firmware 1.3.0: follow [Get modded firmware](https://github.com/kiteless/perkons-re#get-modded-firmware)
in perkons-re. No firmware files are provided here. To remove it, flash the official
firmware again.
voice-stone runs as a [voice map](https://github.com/kiteless/perkons-re/blob/main/docs/voice-map.md) engine: in the Mod Matrix, on the
**ENGINES** tab, install voice-stone. It takes the slot you install it in
(5 if it's the first).

## Putting it on a voice

On the voice-map engine page (KIT + MOD), press voice-stone's column (its slot) in the
voice's row; its next note plays STONE. The choice is kept with the kit: see
[the voice map](https://github.com/kiteless/perkons-re/blob/main/docs/voice-map.md). The voice's knobs, switches, trigger key and input, output jack, and the analog filter,
drive, FX send and level all stay with the voice; only the sound engine changes.

## At a glance

```
TUNE + MIDI note ──► root ─┐
ALGO ──► voicing ──────────┤
                           ▼
   detuned saw pairs ──► low-pass (PARAM1) ──► envelope ──┬──────────────► + ─► analog VCF ─► out
   (root, fifth, ...)                          (DECAY)    │                ▲
                                                          ▼                │
                                    tape delay: time = MODE x tempo ───────┘
                                    wow, drift, feedback, darkening, ring mod (PARAM2)
```

## Controls

| control | what it does |
|---|---|
| **TUNE** | the chord's root, in semitones, C1 to C5 |
| **DECAY** | how long the chord rings, the stock voices' range; fully right holds it (drone). Longer settings also swell in more slowly |
| **ALGO** (top switch) | the voicing |
| **MODE** (bottom switch) | the delay time, locked to the tempo |
| **PARAM1** | harmonics: soft, almost pure tones (fully left) to bright, full saws (fully right) |
| **PARAM2** | bloom: longer, darker, wobblier repeats; past 12 o'clock they ring-modulate, and at the far right the tape self-oscillates |
| CUTOFF, filter switch, DRIVE, FX SEND, LEVEL | the Pērkons's analog stages, exactly as on every voice |

Switch positions are numbered as in the Pērkons manual's voice tables (positions 1, 2, 3).

### ALGO: the voicing

| ALGO | notes | character |
|---|---|---|
| position 1 | **root + fifth** | open, bare, the classic power-chord pad |
| position 2 | **root + fifth + octave** | fuller, more organ-like |
| position 3 | **root + fifth + ninth** | suspended and unresolved |

Each note is a pair of saws detuned a few cents apart, drifting slowly against each other,
so the chord breathes even without the tape.

### MODE: the delay time

| MODE | time | at 120 BPM |
|---|---|---|
| position 1 | **1/8** | 250 ms |
| position 2 | **dotted 1/8** | 375 ms |
| position 3 | **1/4** | 500 ms |

The time follows the Pērkons's tempo, the same one the BBD delay's tempo sync follows,
including an external clock. When the tempo or the switch changes, the tape head glides
to the new time, so the repeats bend in pitch for a moment, as on a real tape echo. The
tape holds about 1.3 seconds: a time longer than that (a 1/4 below about 46 BPM) is
halved until it fits.

### PARAM1: harmonics

A steep low-pass over the saws. Fully left it sits just above the chord's top note, so
you hear little more than the chord's pure tones; turning it up opens it towards about
70 times that, bringing in the saws' harmonics.

### PARAM2: bloom

The tape is always there, with some grit: it records at a reduced bandwidth with 8-bit
companding and saturates softly, like a well-used tape echo. PARAM2 sets how far it goes:

| PARAM2 | the tape |
|---|---|
| fully left | steady repeats, a few of them |
| 12 o'clock | gentle wow and drift, a long tail that darkens as it fades |
| past 12 o'clock | the repeats are ring-modulated at the chord's root: each pass adds metallic, bell-like overtones that stay in tune with the chord |
| the last ~15% | the feedback passes the point of no return: the tape rings on by itself, a howling, singing loop held in check by the tape's saturation. Turn PARAM2 back down to let it die away |

The pitch wobble stays gentle across the whole knob; past 12 o'clock it's the ring
modulation and feedback that take the repeats somewhere else.

### DECAY

The same curve as the stock voices: about 0.08 s fully left, 2 s at 12 o'clock, 12 s at
three quarters, and fully right never decays. The attack grows with it, from a few
milliseconds on short settings to a slow swell of almost a second on long ones and the
drone. The delay's tail rings on after the chord has died.

## Velocity, mute, level

* **Velocity** scales the level linearly, as on the stock voices.
* **Mute** fades out over about 10 ms, exactly like a stock voice.
* The chord peaks at the stock tonal voices' level; the repeats add to it.

## MIDI and the sequencer

* **Notes transpose it.** Note 36 (the note the trigger keys and pads send) means no
  change; each note above or below moves the chord by a semitone.
* A trigger with no note (note 0) keeps the previous note.
* MIDI CCs for TUNE, DECAY, PARAM1, PARAM2, ALGO and MODE work as on any voice.
* A new trigger restarts the swell from where the chord is, and doesn't clear the tape.

## Tips

* **Classic fifths pad**: ALGO position 3, DECAY fully right, PARAM1 low, PARAM2 past
  12 o'clock, MODE position 2; change chords with MIDI notes every bar or two.
* **Dub chords**: short DECAY, ALGO position 1, MODE position 2, PARAM2 around 12 o'clock.
* **Singing tape**: hit a short chord with PARAM2 fully right, let it ring on, then ride PARAM2 just below the edge.
