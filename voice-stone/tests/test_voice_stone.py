"""STONE on the M7, through main()'s message loop and the real audio callback, as a
voice-map engine; and its M4 side sending the tempo (on the rig). Needs arm-none-eabi-gcc."""
import math
import shutil
import struct
import tempfile
import unittest

from fixtures import SYMBOLS_V130, build_patched, require_image
from perkons import verify
from perkons.emu import Symbols
from perkons.fwimage import Image
from perkons.patch import PatchError
from perkons.rig import M4Rig
from perkons.voicemap import remap
from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3

SR = 48000
POS1, POS2, POS3 = 1, 0, 2           # switch values for panel positions 1, 2, 3
FIFTH, OCTAVE, NINTH = POS1, POS2, POS3          # ALGO: voicing
EIGHTH, DOTTED, QUARTER = POS1, POS2, POS3       # MODE: delay time
BEATS = {EIGHTH: 0.5, DOTTED: 0.75, QUARTER: 1.0}
DRONE = 4095
SHORT = 0                            # DECAY at minimum: a ~0.08 s blip
# the M7 host's message types, given out in name order from 4: stone-tempo, voice-map
MSG_TEMPO, MSG_MAP = 4, 5
TUNE_C3 = round(24 / 48 * 4095)      # root C3 (note 48): 130.8 Hz


def note_hz(midi):
    return 440.0 * 2 ** ((midi - 69) / 12)


def power(x, f):
    """Goertzel power of x at f Hz, normalised by length."""
    w = 2 * math.pi * f / SR
    c = 2 * math.cos(w)
    s1 = s2 = 0.0
    for v in x:
        s1, s2 = v + c * s1 - s2, s1
    return (s1 * s1 + s2 * s2 - c * s1 * s2) / len(x) ** 2


def env(x, w=480):
    return [max(abs(v) for v in x[i:i + w]) for i in range(0, len(x) - w + 1, w)]


@unittest.skipUnless(shutil.which('arm-none-eabi-gcc'), 'arm-none-eabi-gcc not installed')
class TestStone(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.stock = Image.load(require_image('v1.3.0'))
        cls.sym = Symbols(SYMBOLS_V130)
        cls.tmp = tempfile.mkdtemp(prefix='pk-st-')
        cls.img, p = build_patched(cls.stock, ['voice_map', 'voice_stone'], cls.tmp + '/a')
        cls.cave = p.cave_symbols

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    # -- helpers -------------------------------------------------------------------------
    def machine(self, bpm=120.0, out=0):
        """Booted M7 with STONE on `out` (engine 5: map value 4), told the tempo."""
        e = verify.boot(self.img, self.sym)
        m = [0, 1, 2, 3]
        m[out] = 4
        remap(e, m, self.cave['m7host'], MSG_MAP)
        if bpm:
            self.tempo(e, bpm)
        e.audio(960)
        return e

    def tempo(self, e, bpm):
        e.send(3, MSG_TEMPO, struct.pack('<f', bpm))
        e.pump()

    def play(self, e, params, algo=FIFTH, mode=QUARTER, note=36, vel=127, n=4800, out=0, trig=True):
        voices = [{'params': [2048] * 4} for _ in range(4)]
        voices[out] = {'params': list(params), 'algo': algo, 'mode': mode}
        e.send_voice_state(voices)
        e.pump()
        if trig:
            am = [(0, 0)] * 4
            am[out] = (algo, mode)
            e.send_triggers([o == out for o in range(4)], am, vel, note)
        return e.audio(n)[out]

    def first_echo(self, x, after=0.15):
        """Seconds to the first repeat: the first 10 ms window past `after` s back over
        5% of the note's peak."""
        e_ = env(x)
        pk = max(e_[:10])
        return next(i for i in range(int(after * 100), len(e_)) if e_[i] > 0.05 * pk) / 100

    # -- wiring ---------------------------------------------------------------------------
    def test_remap_to_stone_and_back(self):
        e = self.machine(out=2)
        self.assertEqual(e.class_of(e.slot(2)), 'cStone')
        self.assertGreater(max(map(abs, self.play(e, [TUNE_C3, 2048, 0, 0], out=2))), 1000)
        remap(e, [0, 1, 2, 3], self.cave['m7host'], MSG_MAP)
        self.assertEqual(e.class_of(e.slot(2)), 'cThirdSlot')

    def test_needs_voice_map(self):
        with self.assertRaises(PatchError):
            build_patched(self.stock, ['voice_stone'], self.tmp + '/b')

    # -- the pad --------------------------------------------------------------------------
    def test_root_and_fifth(self):
        x = self.play(self.machine(), [TUNE_C3, DRONE, 0, 0], n=24000)[9600:]
        f = note_hz(48)
        root, fifth = power(x, f), power(x, 1.5 * f)
        self.assertGreater(fifth, 0.2 * root)
        for off in (1.26, 1.19, 1.68):                  # major/minor third, major sixth
            self.assertLess(power(x, off * f), 0.01 * root, off)

    def test_midi_note_transposes(self):
        x = self.play(self.machine(), [TUNE_C3, DRONE, 0, 0], note=43, n=24000)[9600:]
        f = note_hz(48 + 7)
        self.assertGreater(power(x, f), 50 * power(x, note_hz(48)))

    def test_voicing(self):
        f = note_hz(48)
        got = {}
        for algo in (FIFTH, OCTAVE, NINTH):
            x = self.play(self.machine(), [TUNE_C3, DRONE, 0, 0], algo=algo, n=24000)[9600:]
            got[algo] = (power(x, 2 * f), power(x, 2 ** (14 / 12) * f), power(x, f))
        self.assertGreater(got[OCTAVE][0] / got[OCTAVE][2], 3 * got[FIFTH][0] / got[FIFTH][2], 'octave added')
        self.assertGreater(got[NINTH][1] / got[NINTH][2], 20 * got[FIFTH][1] / got[FIFTH][2], 'ninth added')

    def test_param1_brings_harmonics_in(self):
        f = note_hz(48)
        dark = self.play(self.machine(), [TUNE_C3, DRONE, 0, 0], n=24000)[9600:]
        bright = self.play(self.machine(), [TUNE_C3, DRONE, 4095, 0], n=24000)[9600:]
        for h in (5, 8):
            self.assertGreater(power(bright, h * f), 50 * power(dark, h * f), h)

    def test_attack_swells_with_long_decay(self):
        def rise_ms(decay):
            e_ = env(self.play(self.machine(0), [TUNE_C3, decay, 0, 0], n=48000), 48)
            return next(i for i, v in enumerate(e_) if v >= 0.9 * max(e_[:400]))
        self.assertLess(rise_ms(SHORT), 15)
        self.assertGreater(rise_ms(DRONE), 300)

    # -- the tape -------------------------------------------------------------------------
    def test_delay_times_follow_mode_and_tempo(self):
        for bpm in (120.0, 90.0):
            for mode, beats in BEATS.items():
                with self.subTest(bpm=bpm, mode=mode):
                    x = self.play(self.machine(bpm), [TUNE_C3, SHORT, 0, 0], mode=mode, n=48000)
                    self.assertAlmostEqual(self.first_echo(x), 60 / bpm * beats, delta=0.02)

    def test_tempo_change_moves_the_head(self):
        e = self.machine(120.0)
        self.play(e, [TUNE_C3, SHORT, 0, 0], n=48000)
        self.tempo(e, 150.0)
        e.audio(24000)                                  # the head glides to the new time
        x = self.play(e, [TUNE_C3, SHORT, 0, 0], n=48000)
        self.assertAlmostEqual(self.first_echo(x), 0.4, delta=0.02)

    def test_no_tempo_yet_is_120(self):
        x = self.play(self.machine(None), [TUNE_C3, SHORT, 0, 0], n=48000)
        self.assertAlmostEqual(self.first_echo(x), 0.5, delta=0.02)

    def test_too_long_halves(self):
        x = self.play(self.machine(40.0), [TUNE_C3, SHORT, 0, 0], n=72000)
        self.assertAlmostEqual(self.first_echo(x), 0.75, delta=0.02)           # 1.5 s won't fit

    def test_param2_blooms_the_tail(self):
        def late(p2):
            x = self.play(self.machine(), [TUNE_C3, SHORT, 0, p2], mode=EIGHTH, n=4 * SR)
            return sum(v * v for v in x[2 * SR:])
        self.assertGreater(late(4095), 30 * late(0), 'more feedback: a longer tail')

    def test_param2_right_end_rings_on_by_itself(self):
        def last_second(p2):
            x = self.play(self.machine(), [TUNE_C3, SHORT, 0, p2], mode=EIGHTH, n=8 * SR)
            return max(map(abs, x[-SR:]))
        self.assertEqual(last_second(2048), 0, '12 o\'clock: the tail dies away')
        self.assertGreater(last_second(4095), 1000, 'fully right: self-oscillates')

    def test_param2_right_half_ring_modulates(self):
        """Sidebands at the root's distance from the chord's tones: root +- root = 0, 2f;
        fifth +- root = f/2, 5f/2."""
        f = note_hz(48)

        def ratio(p2):
            x = self.play(self.machine(), [TUNE_C3, 3000, 0, p2], n=3 * SR)[2 * SR:]
            return power(x, 2.5 * f) / power(x, 1.5 * f)
        self.assertGreater(ratio(3600), 5 * ratio(1800))

    def test_tail_rings_on_then_goes_idle(self):
        x = self.play(self.machine(), [TUNE_C3, SHORT, 0, 0], mode=EIGHTH, n=8 * SR)
        self.assertGreater(max(map(abs, x[SR // 2:SR])), 300, 'repeats after the note')
        self.assertEqual(max(map(abs, x[-SR:])), 0, 'silent once the tail has died')

    # -- level ----------------------------------------------------------------------------
    def test_velocity_scales(self):
        peaks = {v: max(map(abs, self.play(self.machine(), [TUNE_C3, DRONE, 0, 0], vel=v, n=4800)))
                 for v in (127, 64)}
        self.assertAlmostEqual(peaks[64] / peaks[127], 64 / 127, delta=0.05)

    def test_mute_fades(self):
        e = self.machine()
        self.play(e, [TUNE_C3, DRONE, 0, 0], n=9600)
        voices = [{'params': [2048] * 4} for _ in range(4)]
        voices[0] = {'params': [TUNE_C3, DRONE, 0, 0], 'algo': FIFTH, 'mode': QUARTER, 'mute': 1}
        e.send_voice_state(voices)
        e.pump()
        x = e.audio(1440)[0]
        self.assertGreater(max(map(abs, x[:96])), 500, 'fades, not cuts')
        self.assertEqual(max(map(abs, x[720:])), 0, 'silent ~10 ms after mute')

    def test_extremes_stay_bounded(self):
        for params in ([4095, DRONE, 4095, 4095], [0, DRONE, 4095, 4095], [2048, 2048, 4095, 4095]):
            with self.subTest(params=params):
                e = self.machine(180.0)
                x = []
                for _ in range(16):                     # retriggered into a full tape
                    x += self.play(e, params, algo=NINTH, mode=EIGHTH, n=6000)
                self.assertLess(max(map(abs, x)), 32767, 'no clipping / runaway')
                self.assertGreater(max(map(abs, x[-6000:])), 1000)

    def test_cpu(self):
        e = self.machine()
        self.play(e, [TUNE_C3, DRONE, 4095, 4095], algo=NINTH, n=4800)
        base = verify.boot(self.img, self.sym)
        self.play(base, [TUNE_C3, DRONE, 4095, 4095], n=4800)
        counts = []
        for m in (e, base):
            m.count_insns(True)
            m.insn_count = 0
            m.audio(960)
            counts.append(m.insn_count / 960)
            m.count_insns(False)
        extra = counts[0] - counts[1]
        print(f'\nSTONE: ~{extra:.0f} instructions per sample more than stock output 1')
        self.assertLess(extra, 800)

    # -- the M4: the tempo ----------------------------------------------------------------
    def rig(self):
        r = M4Rig(self.img, self.cave['m4host'])
        f = r.sym.fn
        r.e.stub(f['key_poll'], lambda *a: 0)
        r.ipc = []

        def ipc(uc, *_):
            n = uc.reg_read(UC_ARM_REG_R2)
            r.ipc.append((uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R3),
                          bytes(uc.mem_read(uc.reg_read(UC_ARM_REG_R1), min(n, 64)))))
        r.e.uc.hook_add(UC_HOOK_CODE, ipc, begin=f['ipc_send'], end=f['ipc_send'])
        return r

    def poll(self, r, bpm):
        r.e.uc.mem_write(r.sym.g['clock_state'] + 0x14, struct.pack('<f', bpm))
        r.ipc.clear()
        r.e.call(self.cave['m4host']['pk_st_poll'], max_insns=1_000_000)
        return [struct.unpack('<f', m)[0] for s, t, m in r.ipc if s == 3 and t == MSG_TEMPO]

    def test_m4_sends_the_tempo_when_it_changes(self):
        r = self.rig()
        self.assertEqual(self.poll(r, 128.0), [128.0])
        self.assertEqual(self.poll(r, 128.0), [], 'unchanged: nothing sent')
        self.assertEqual(self.poll(r, 97.5), [97.5])
        self.assertEqual(self.poll(r, 0.0), [], 'no tempo: nothing sent')
