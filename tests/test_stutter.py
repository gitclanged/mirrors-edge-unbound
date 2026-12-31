"""Offline checks of the story replay and its Present interval selection."""
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import stutter


class StutterTests(unittest.TestCase):
    def test_script(self):
        self.assertNotIn('F9', stutter.script(None, 1))
        self.assertEqual(stutter.script(None, .5).count('down F9'), 1)
        text = stutter.script([1, 2, -3, 4], .25)
        self.assertTrue(text.startswith('0 place 1 2 -3 4\n'))
        self.assertEqual(text.count('down F9'), 2)
        self.assertEqual(text.count('up F9'), 2)

    def test_intervals(self):
        times = [1, 5] + [10 + i / 100 for i in range(6000)] + [70.05, 71]
        rows = [dict(at=t, game=t * .25) for t in times]
        data = stutter.intervals(rows, 10, .25)
        self.assertEqual(len(data), 6000)
        self.assertAlmostEqual(data[-1][1], 60)
        with self.assertRaisesRegex(RuntimeError, 'speed'):
            stutter.intervals(rows, 10, .5)
        with self.assertRaisesRegex(RuntimeError, 'short'):
            stutter.intervals(rows[:-2], 10, .25)
        rows[100]['game'] = 0
        with self.assertRaisesRegex(RuntimeError, 'backwards'):
            stutter.intervals(rows, 10, .25)

    def test_pair_member(self):
        # No import of lab, Steam lookup or access to an installation.
        with tempfile.TemporaryDirectory() as root:
            base = Path(root)
            source = base / 'source'
            source.mkdir()
            (source / 'TdEngine.ini').touch()
            lab = Mock(GAME=root, paths=SimpleNamespace(LAB=base))
            lab.engine_ini.return_value = base / 'profile' / 'TdEngine.ini'
            lab.pids.return_value = []
            p = lab.launch.return_value
            p.lost = False
            p.poll.return_value = None
            lab.foreground.return_value = p.pid
            lab.world.return_value = {'map': 'example'}
            lab.streams.return_value = [('Part', True, True, True)]
            args = SimpleNamespace(out=base, pawn=None, speed=.25, renderer='test.dll', limit=100,
                                   view=None, delay=False, city=None, map='Example', checkpoint='Entry',
                                   near=(1, 2, 3), part='Part')

            def finish(process):
                folder = base / lab.launch.call_args.args[0]
                rows = [f'{10+i/100},{1+i*args.speed/100}\n' for i in range(6001)]
                (folder / 'present.csv').write_text('at,game\n' + ''.join(rows))
                if args.delay:
                    (folder / 'delay.csv').touch()
                    with (folder / 'mod' / 'unbound.log').open('a') as log:
                        log.write('delay: 90 of 100 movements, sent to picture finished 2 ms on average\n')

            def ready(process, tag, timeout):
                log = base / tag / 'mod' / 'unbound.log'
                log.write_text('play: player found at 1 2 3\nplay: started\nrenderer: DXVK (test)\n'
                               'Practice: Slow motion, slot 1, 25%, pos 1 2 3\n')
                return 'start: ready, TdSPStoryGame'

            lab.ready.side_effect = ready
            lab.stop.side_effect = finish
            with patch.object(stutter, 'time') as clock, patch('builtins.print'):
                clock.perf_counter.side_effect = [10, 11, 71]
                stutter.measure(lab, args, 'before', base / 'test.dll', source)
            lab.ready.assert_called_once_with(p, 'before', 45)
            lab.stop.assert_called_once_with(p)
            self.assertEqual(lab.launch.call_args.args[1], 'Example?Game=TdGame.TdSPStoryGame?Loadcheckpoint=Entry')
            self.assertTrue((base / 'before' / 'intervals.csv').is_file())
            self.assertNotIn('UNBOUND_Harness_Delay', lab.launch.call_args.kwargs['env'])

            args.speed, args.delay = 1, True
            lab.engine_ini.return_value = base / 'other' / 'TdEngine.ini'
            with patch.object(stutter, 'time') as clock, patch('builtins.print'):
                clock.perf_counter.side_effect = [10, 11, 71]
                stutter.measure(lab, args, 'after', base / 'other.dll', source)
            self.assertEqual(lab.launch.call_args.kwargs['env']['UNBOUND_Harness_DelayKey'], 1)
            self.assertTrue((base / 'after' / 'intervals.csv').is_file())


if __name__ == '__main__':
    unittest.main()
