#!/usr/bin/env python3
"""Render STONE demo phrases through the emulated M7 (real message loop and audio
callback) to WAV files for listening.

  cd ../perkons && .venv/bin/python ../perkons-re-mods/voice-stone/tools/render_demo.py [out_dir]

Writes <out_dir>/NN_name.wav (default ../perkons/out/stone): chord changes over MIDI
notes, one every bar at 100 BPM.
"""
import os
import struct
import sys
import tempfile

FRAMEWORK = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'perkons'))
sys.path[:0] = [os.path.join(FRAMEWORK, 'tests'), os.path.join(FRAMEWORK, 'tools'), FRAMEWORK]
os.environ.setdefault('PERKONS_MODS', os.path.join(FRAMEWORK, '..', 'perkons-re-mods'))

from fixtures import SYMBOLS_V130, build_patched, require_image  # noqa: E402
from perkons import verify  # noqa: E402
from perkons.emu import Symbols, write_wav  # noqa: E402
from perkons.fwimage import Image  # noqa: E402
from perkons.voicemap import remap  # noqa: E402

MSG_TEMPO, MSG_MAP = 4, 5            # the M7 host's types, in name order
FIFTH, OCTAVE, NINTH = 1, 0, 2
EIGHTH, DOTTED, QUARTER = 1, 0, 2
BPM = 100
BAR = round(48000 * 60 / BPM * 4)
TUNE_C3 = round(24 / 48 * 4095)
CHORDS = [36, 33, 29, 31]            # C, A, F, G (MIDI transposition of the C3 root)

# (name, voicing, delay, DECAY, PARAM1 start, end, PARAM2 start, end, triggers per bar)
PHRASES = [
    ('stone_in_focus',    NINTH,  DOTTED,  4095, 0.15, 0.15, 0.65, 0.65, 1),
    ('fifths_dry_tape',   FIFTH,  QUARTER, 4095, 0.15, 0.15, 0.0,  0.0,  1),
    ('bloom_sweep',       NINTH,  DOTTED,  4095, 0.15, 0.15, 0.0,  1.0,  1),
    ('harmonics_sweep',   OCTAVE, QUARTER, 4095, 0.0,  1.0,  0.5,  0.5,  1),
    ('dub_stabs',         FIFTH,  DOTTED,  1000, 0.45, 0.45, 0.5,  0.5,  4),
    ('eighths_full_tape', OCTAVE, EIGHTH,  1600, 0.3,  0.3,  1.0,  1.0,  2),
]


def render(img, sym, cave, voicing, delay, decay, a0, a1, b0, b1, per_bar, bars=8):
    e = verify.boot(img, sym)
    remap(e, [4, 1, 2, 3], cave['m7host'], MSG_MAP)
    e.send(3, MSG_TEMPO, struct.pack('<f', float(BPM)))
    e.pump()
    out = []
    n = bars * per_bar
    for i in range(n):
        t = i / max(1, n - 1)
        p1, p2 = a0 + (a1 - a0) * t, b0 + (b1 - b0) * t
        voices = [{'params': [2048] * 4} for _ in range(4)]
        voices[0] = {'params': [TUNE_C3, decay, round(p1 * 4095), round(p2 * 4095)], 'algo': voicing, 'mode': delay}
        e.send_voice_state(voices)
        e.pump()
        note = CHORDS[(i // per_bar) % len(CHORDS)]
        e.send_triggers([True, False, False, False], [(voicing, delay), (0, 0), (0, 0), (0, 0)], 100, note)
        out += e.audio(BAR // per_bar)[0]
    voices[0]['params'][1] = 0                    # let the tail ring out
    e.send_voice_state(voices)
    e.pump()
    return out + e.audio(BAR * 2)[0]


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(FRAMEWORK, 'out', 'stone')
    stock = Image.load(require_image('v1.3.0'))
    sym = Symbols(SYMBOLS_V130)
    img, p = build_patched(stock, ['voice_map', 'voice_stone'], tempfile.mkdtemp(prefix='pk-st-demo-'))
    for i, (name, *args) in enumerate(PHRASES, 1):
        x = render(img, sym, p.cave_symbols, *args)
        path = os.path.join(out_dir, f'{i:02d}_{name}.wav')
        write_wav(path, x)
        print(f'{path}  peak {max(map(abs, x))}')


if __name__ == '__main__':
    main()
