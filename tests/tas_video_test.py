"""Offline tests for tools/tas_video.py: tape to key state, step to video time, picture files."""
from pathlib import Path
import sys
import tempfile
import types
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import exact62
import tas_video as v


class Dispatch(unittest.TestCase):
    def test_boundaries(self):
        self.assertEqual(v.dispatch_step(0), 0)
        self.assertEqual(v.dispatch_step(100 / 62), 100)
        self.assertEqual(v.dispatch_step(100 / 62 + 5e-10), 100)     # inside Send's 1e-9
        self.assertEqual(v.dispatch_step(100 / 62 + 2e-9), 101)
        self.assertEqual(v.dispatch_step((496 - .32) / 62), 496)       # the office route presses early

    def test_recorded_times_count_in_their_step(self):
        # The recorder writes step/62; a replay must send each event in that same step.
        self.assertTrue(all(v.dispatch_step(s / 62) == s for s in range(0, 62 * 900, 7)))


class Keys(unittest.TestCase):
    def test_holds_taps_and_mouse(self):
        tape = exact62.Tape(100, [
            (10 / 62, 'W', 'down', 1, 0, 0), (20 / 62, 'W', 'up', 1, 0, 0),
            ((30 - .5) / 62, 'SpaceBar', 'down', 1, 0, 0), ((30 - .2) / 62, 'SpaceBar', 'up', 1, 0, 0),
            (40 / 62, 'MouseX', 'axis', 5, 0, 0), (40 / 62, 'MouseX', 'axis', -2, 0, 0),
            (40 / 62, 'MouseY', 'axis', 3, 0, 0), (50 / 62, 'R', 'down', 1, 0, 0),
            (60 / 62, 'LeftMouseButton', 'double', 1, 0, 0), (61 / 62, 'LeftMouseButton', 'up', 1, 0, 0),
        ], {})
        keys = v.inputs(tape)
        self.assertEqual(keys['held'][9], frozenset())
        self.assertEqual(keys['held'][10], {'W'})
        self.assertEqual(keys['held'][19], {'W'})
        self.assertEqual(keys['held'][20], frozenset())
        self.assertEqual(keys['held'][30], frozenset())                 # down and up in one step: a tap
        self.assertEqual(keys['touched'][30], {'SpaceBar'})
        self.assertEqual(keys['touched'][31], frozenset())
        self.assertEqual(keys['mouse'][40], (3, 3))
        self.assertEqual(keys['mouse'][41], (0, 0))
        self.assertEqual(keys['held'][60], {'LeftMouseButton'})
        self.assertEqual(keys['held'][61], frozenset())
        self.assertEqual(keys['other'], ['R'])

    def test_office_route(self):
        keys = v.inputs(exact62.route('office'))
        held = keys['held']
        self.assertNotIn('W', held[495])
        self.assertIn('W', held[496])
        self.assertIn('W', held[1081])
        self.assertNotIn('W', held[1082])
        self.assertEqual(held[1600], {'S'})
        self.assertEqual(keys['touched'][651], {'W', 'SpaceBar'})
        self.assertEqual(keys['mouse'][620], (-297, 0))


class Timing(unittest.TestCase):
    def test_eight_times(self):
        shown = v.video_frames(1824, 8, 60, hold=(30, 90))
        main = shown[30:-90]
        self.assertEqual(len(main), 1823 * 60 // (8 * 62) + 1)
        self.assertEqual(main[:4], [0, 8, 16, 24])                      # 8 * 62 / 60 = 8.27 steps a picture
        self.assertEqual(main[60], 496)                                  # one second of video, 8 seconds of game
        self.assertEqual(shown[:30], [0] * 30)
        self.assertEqual(shown[-90:], [1823] * 90)
        self.assertTrue(all(b >= a for a, b in zip(shown, shown[1:])))

    def test_real_time_and_slow(self):
        self.assertEqual(v.video_frames(300, 1, 62, hold=(0, 0)), list(range(300)))
        self.assertEqual(v.video_frames(10, .5, 62, hold=(0, 0))[:6], [0, 0, 1, 1, 2, 2])

    def test_agreement(self):
        a = [('1',), ('2',), ('3',), None]
        b = [('1',), ('x',), ('3',), None]
        self.assertEqual(v.agreement(a, b), ([1, 1, 2, 2], 1))


class Pictures(unittest.TestCase):
    def test_latest_picture_at_or_before(self):
        with tempfile.TemporaryDirectory() as tmp:
            tape = Path(tmp, 'input.txt')
            exact62.Tape(5, [], {}).save(tape)
            raw = Path(tmp, 'frames.raw')
            v.synth(types.SimpleNamespace(tape=tape, out=raw, every=3, hue=.5))
            frames = v.Frames(raw)
            self.assertEqual(frames.steps, [0, 3, 4])
            self.assertIsNone(frames.at(-1))
            self.assertEqual(frames.at(2), frames.at(0))
            self.assertNotEqual(frames.at(3), frames.at(2))
            self.assertEqual(len(frames.at(4)), v.PW * v.PH * 3)
            frames.f.close()


@unittest.skipUnless((ROOT / 'build/v1data/ref/trace.txt').is_file(), 'needs a recorded run in build/v1data/ref')
class RealTrace(unittest.TestCase):
    def test_trace_sent_events_where_the_tape_says(self):
        run = ROOT / 'build/v1data/ref'
        tape = exact62.recording(run / 'input.txt')
        rows, sent = v.player(run / 'trace.txt')
        self.assertEqual(len(rows), tape.steps)
        v.check_sent(tape, sent, 'ref')
        sent[1] += 1
        with self.assertRaises(ValueError):
            v.check_sent(tape, sent, 'ref')


if __name__ == '__main__':
    unittest.main()
