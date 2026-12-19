"""Eight-lanes: the lane player. The stock core keeps its 4 tracks, states and pattern
headers; lanes 5-8 are the mod's own track states, stepped beside them, with the bank's
lanes in D3 SRAM (the AUX area)."""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib'))
from el_rig import SYM, lanes_rig  # noqa: E402

BLOCK, HDR, STATE = 0x22c, 0x20, 0x10c


class TestLanePlayer(unittest.TestCase):
    def test_the_stock_core_keeps_its_tracks_states_and_headers(self):
        h = lanes_rig()
        seq = h.e.r32(SYM.g['seq_ptr'])
        states = h.e.r32(seq + 4)
        self.assertEqual(h.e.r8(seq + 3), 4)
        self.assertFalse(h.cave['pk_el_lanes'] <= states < h.cave['pk_el_lanes'] + 4 * STATE)
        h.set_step(5, 0, 50)
        h.play()
        for p in (1, 2, 0, 3):
            h.switch_to(p)
            h.run(2)
            for q in range(64):         # every header keeps its own stock block
                self.assertEqual(h.e.r32(SYM.g['pat_headers'] + HDR * q + 0x18),
                                 SYM.g['pat_blocks'] + 4 * BLOCK * q, q)
            self.assertEqual((h.e.r8(seq + 3), h.e.r32(seq + 4)), (4, states))

    def test_lanes_step_with_the_tracks(self):
        h = lanes_rig()
        h.play()
        h.run(5)
        steps = [h.r16(h.voice_state(t) + 0x1c) for t in range(8)]
        self.assertEqual(len(set(steps)), 1, steps)

    def test_lanes_switch_with_the_tracks(self):
        h = lanes_rig()
        h.set_step(4, 2, 50)
        first = h.block(4)
        h.switch_to(1)
        self.assertNotEqual(h.block(4), first)
        self.assertEqual(h.e.r8(h.block(4) + 8 * 2), 0)          # pattern 1: empty lanes
        for t in range(5, 8):                                     # its 4 lanes, side by side
            self.assertEqual(h.block(t), h.block(4) + (t - 4) * BLOCK)

    def test_the_store_is_in_aux(self):
        h = lanes_rig()
        lo, hi = h.e.ram_map['areas']['aux']
        aux = [(a, b) for a, b, owner in h.e.ram_map['used'] if lo <= a < hi]
        self.assertEqual(sum(b - a for a, b in aux), 64 * 4 * 170 + 64 * 4 * 6)
        self.assertTrue(all(b <= hi for a, b in aux))


if __name__ == '__main__':
    unittest.main()
