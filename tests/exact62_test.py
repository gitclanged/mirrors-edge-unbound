"""Offline tests for the two demo formats and exact62's first-difference report."""
from io import BytesIO, StringIO
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import exact62 as e
from unbound_paths import reference


def demo(version):
    header = struct.pack('<I510s2x', version, 'start invented'.encode('utf-16le'))
    if version == 2:
        header += struct.pack('<5f', 1, 2, 3, -45, 6)
    row = bytearray(6728)
    struct.pack_into('<ffff', row, 0, 8., .01, -4., -.02)
    struct.pack_into('<h64s', row, 128, 87, b'W')
    up = bytearray(6728)
    struct.pack_into('<h64s', up, 128, -87, b'W')
    return header + struct.pack('<I', 2) + row + up


def trace(yaw=20, draws='1 2'):
    return f"""#0 3c842108 0
P 00000000 0 0 0 0 0 1 1 0 100 0 20 0 0 0 - -1 Walking
R
@1 0.01 1
#1 3c842108 1
P 00000000 0 0 0 0 0 1 1 0 100 0 {yaw} 0 0 0 - -1 Walking
R {draws}
"""


class TestExact(unittest.TestCase):
    def test_standalone_sites(self):
        # These hooks live in an alternate link, outside check.py's player patch set.
        path = reference()
        if not path or not Path(path).is_file():
            self.skipTest('no game file')
        game = Path(path).read_bytes()
        def word(offset):
            return struct.unpack_from('<I',game,offset)[0]
        pe = word(60)
        start = pe + 24 + struct.unpack_from('<H',game,pe+20)[0]
        sections = [struct.unpack_from('<IIII',game,start+40*i+8)
                    for i in range(struct.unpack_from('<H',game,pe+6)[0])]

        def offset(rva):
            return next(ptr+rva-va for _,va,n,ptr in sections if va <= rva < va+n)

        for address, prefix in {
            0x11C8150:'568bf18b0da4bcff01', 0xB38A30:'51538b5c242455',
            0xB38BF0:'535556578bd933ff', 0x404140:'558bec83ec18f6052086f90101',
            0xECD737:'e8f4e0c8ff',
        }.items():
            i = offset(address-0x400000)
            self.assertEqual(game[i:i+len(prefix)//2].hex(),prefix)
        imports = offset(word(pe+24+104))
        while word(imports+12):
            name_at = offset(word(imports+12))
            if game[name_at:name_at+12].lower() == b'msvcr80.dll\0':
                break
            imports += 20
        self.assertTrue(word(imports+12))
        for slot, name in [(0x1A8B614,b'srand\0'),(0x1A8B7C8,b'rand\0')]:
            index = slot - 0x400000 - word(imports+16)
            i = offset(word(offset(word(imports))+index))+2
            self.assertEqual(game[i:i+len(name)],name)

    def test_mtas(self):
        for v in (1, 2):
            for tail in (b'', bytes(6728)):
                tape = e.mtas(BytesIO(demo(v) + tail))
                self.assertEqual(tape.steps, 2)
                self.assertEqual('start invented', tape.metadata['command'])
                self.assertEqual('position' in tape.metadata, v == 2)
                self.assertEqual(['W','MouseX','MouseY','W'], [a[1] for a in tape.events])
                self.assertEqual((1/62,'W','up',1,0,0), tape.events[-1])
                self.assertAlmostEqual(tape.events[2][4], -.02)
            with self.assertRaises(ValueError):
                e.mtas(BytesIO(demo(v)[:-1]))
        with self.assertRaises(ValueError):
            e.mtas(BytesIO(demo(3)))

    def test_memenu(self):
        data = dict(frames=3, framerate=62, start={'command':'ignored'}, inputs=[
            dict(frame=2,key='A',event='up'),
            dict(frame=1,key='MouseY',event='axis',value=-2,deltaTime=.01),
            dict(frame=1,key='A')])
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'example.txt'
            e.memenu(data).save(path)
            lines = path.read_text().splitlines()
            self.assertEqual('3', lines[0])
            self.assertEqual('MouseY 4 -2 0.01 0', lines[1].split(' ',1)[1])
            self.assertEqual('A 0 1 0 0', lines[2].split(' ',1)[1])
            self.assertNotIn('ignored', path.read_text())
        tape = e.memenu(dict(data, frameTimes=[.125,.25,.125]))
        self.assertEqual(tape.steps, 31)
        self.assertEqual(tape.events[0][0], .375)
        for args in [dict(frames=1),dict(frameTimes=[.1]),dict(camera=[{}]),dict(framerate=0)]:
            with self.assertRaises(ValueError):
                e.memenu(dict(data, **args))

    def test_identical_and_fault(self):
        report = e.compare(StringIO(trace()), StringIO(trace()), 2)
        self.assertEqual((2,2,{}), (report['equal'],report['player'],report['first']))
        report = e.compare(StringIO(trace()), StringIO(trace(21,'1')), 2)
        self.assertEqual(1, report['equal'])
        self.assertEqual(dict(step=1,object='P',field='yaw',left='20',right='21'),report['first']['P'])
        self.assertEqual('draw[1]',report['first']['R']['field'])

    def test_corruption(self):
        for bad in ['',trace()[:-6],trace().replace('#1','#2'),trace().split('@')[0]]:
            with self.assertRaises(ValueError):
                e.compare(StringIO(trace()),StringIO(bad),2)

    def test_bitwise(self):
        b = trace().replace('00000000','80000000')
        result = e.compare(StringIO(trace()), StringIO(b))
        self.assertEqual(0, result['equal'])
        self.assertEqual('x', result['first']['P']['field'])

    def test_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ['edge','office','mouse','random','chain','idle']:
                t = e.route(name)
                t.save(Path(tmp) / name)
                self.assertEqual(t, e.route(name))
                e.recording(Path(tmp) / name).save(Path(tmp) / 'again')
                self.assertEqual((Path(tmp) / name).read_bytes(),(Path(tmp) / 'again').read_bytes())
        self.assertNotEqual(e.route('random'), e.route('random',seed=2))


if __name__ == '__main__':
    unittest.main()
