# perkons-re-mods

Firmware mods for the **Erica Synths Pērkons HD-01**, built with the
[perkons-re](https://github.com/kiteless/perkons-re) framework. One folder per mod.

> Unofficial. Not affiliated with or endorsed by Erica Synths. "Pērkons" is used only to
> say what these mods are for. Flashing modified firmware is at your own risk; reflash
> official firmware before any warranty service.
>
> **This repository contains no Erica Synths firmware, binaries, manuals or samples.**
> Mods are source code and patch definitions that are applied to the official firmware
> you download yourself from Erica Synths. Built images are never committed.

## Getting the mods onto your Pērkons

No firmware files are provided here. You build your own firmware, with the mods you
choose, from the official Erica Synths update, using the **Mod Matrix** app in the
[perkons-re](https://github.com/kiteless/perkons-re) project. It runs in your browser,
on your computer.

**Step-by-step guide: [Get modded firmware](https://github.com/kiteless/perkons-re#get-modded-firmware)**
(install three programs, run one command, tick the mods, flash the result).

## The mods

| mod | what it does | how to use it |
|---|---|---|
| **voice-zibens** | a new synth voice: scale-locked resonant saw, PWM square, wavefolded sine | [voice-zibens/README.md](voice-zibens/README.md) |
| **voice-kick-lab** | KICK LAB: a kick drum synth voice, from solid and clean to dirty, distorted texture; soft, hard, crush and fold drive, a synced delay, 16 presets | [voice-kick-lab/README.md](voice-kick-lab/README.md) |
| **voice-synth-lab** | SYNTH LAB: a mono synth voice, from classic analog sounds to mangled, modulated, multi-layered soundscapes; three oscillators with hard sync, a wavefolder, eight LFOs, 16 presets and 5 starters, Random, Tweak and Mutate | [voice-synth-lab/README.md](voice-synth-lab/README.md) |
| **voice-3-oh** | 3 OH: an acid bass line voice; a diode ladder filter with accents and slides, four distortions, 16 presets, and a line generator that writes acid lines into the voice's track | [voice-3-oh/README.md](voice-3-oh/README.md) |
| **voice-step-sampler** | STEP SAMPLER: 64 samples per bank, any length, streamed from the card, each step its own; attack / start / slice, forward / choke / reverse | [voice-step-sampler/README.md](voice-step-sampler/README.md) |
| **engine-shortcut** | ENGINE SHORTCUT: hold SHUFFLE and press a trigger key to open that voice's engine configuration page, without playing the voice | [engine-shortcut/README.md](engine-shortcut/README.md) |
| **voice-stone** | STONE: a fifths pad through a gritty tape delay locked to the tempo; voicing, delay time, harmonics and tape bloom | [voice-stone/README.md](voice-stone/README.md) |
| **fx-reverb** | a reverb in place of the BBD delay, switched in the config menu | [fx-reverb/README.md](fx-reverb/README.md) |
| **fx-freeze** | the FX section's 2-way switch as freeze: loops the delay, or holds the reverb | [fx-freeze/README.md](fx-freeze/README.md) |
| **fx-sidechain** | the master voice's triggers duck the other three voices; depth, attack, hold and release on the step rows | [fx-sidechain/README.md](fx-sidechain/README.md) |
| **eight-lanes** | MIDI SEQUENCER: four MIDI-only sequencer lanes, tracks 5-8, on a second page (SHIFT + PATTERN); PARAM 1/2 play and record MIDI CC | [eight-lanes/README.md](eight-lanes/README.md) |
| **per-track-lfo** | LFO groups: hold trigger keys and turn the LFO knobs to give those voices their own LFO | [per-track-lfo/README.md](per-track-lfo/README.md) |
| **off-grid** | play steps off the grid: the trigger keys and MIDI notes record your hits early or late, as played (config row 3 step 13), and hold a step + turn TEMPO to move it early or late (config row 3 step 12) | [off-grid/README.md](off-grid/README.md) |
| **pattern-bpm** | each pattern keeps the tempo it was saved at, and plays at it (config row 3 step 14) | [pattern-bpm/README.md](pattern-bpm/README.md) |

All of them are for Pērkons firmware **1.3.0**, and any combination can be built together.
The voice engines run on the [voice map](https://github.com/kiteless/perkons-re/blob/main/docs/voice-map.md) (any engine on any voice, chosen
per kit), which perkons-re builds into every firmware.

## For developers

Clone this repo next to `perkons-re`; the framework finds it (or set `PERKONS_MODS`, e.g.
`PERKONS_MODS = ../perkons-re-mods` in `perkons-re/local.mk`). Then, in `perkons-re`:

```sh
make test                                   # framework + mod tests
make build PATCHES='voice_zibens'           # a firmware file in builds/
make ui                                     # the Mod Matrix
```

A mod folder has `README.md` (for users), `mod.json` (what the Mod Matrix offers),
`patches/` (patch modules), `src/<core>/` (C), `lib/`, `tests/` and `docs/`.
`perkons-repo.json` names this repo and describes it, and `perkons-mods.json` is what the
Mod Matrix reads to list the mods and their memory: regenerate it (`make manifest
MODS=../perkons-re-mods` in perkons-re) whenever a mod changes.

## Other authors' mod repos

`repos.json` lists the mod repos the Mod Matrix offers, this one and other authors'. To
offer your mods without merging them here, make a mod repo of your own
([how](https://github.com/kiteless/perkons-re/blob/main/docs/writing-mods.md#9-your-own-mod-repo))
and open an issue or pull request to add it to `repos.json`.
`releases/` holds release definitions for `make release`, which builds a versioned
firmware file locally. Making a new mod: perkons-re's
[docs/writing-mods.md](https://github.com/kiteless/perkons-re/blob/main/docs/writing-mods.md).

## License

MIT, see [LICENSE](LICENSE). Covers the code and documentation in this repository only.
