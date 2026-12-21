# ps5-native-app-boilerplate - The HDR tone mapping block of the native pixel shader.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import hashlib
import importlib.util
import re
import struct
import subprocess
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('shader_tool',
                                              ROOT / 'tools/hdr-tone-mapping-shader.py')
TOOL = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(TOOL)


def pq(nits):
    y = (nits / 10000) ** 0.1593017578125
    return ((0.8359375 + 18.8515625 * y) / (1 + 18.6875 * y)) ** 78.84375


def bt2390(x, source, target):
    """The EETF as BT.2390 writes it, black level left alone."""
    e = min(x / source, 1)
    top = target / source
    knee = 1.5 * top - 0.5
    if e < knee:
        return x
    t = (e - knee) / (1 - knee)
    return source * ((2 * t**3 - 3 * t**2 + 1) * knee + (t**3 - 2 * t**2 + t) * (1 - knee)
                     + (3 * t**2 - 2 * t**3) * top)


def run(rgb, knee, inverse, third):
    """Runs hdr-tone-mapping.s: the few instructions it uses, on one pixel."""
    r = {'v2': rgb[0], 'v1': rgb[1], 'v0': rgb[2], 's55': knee, 's59': inverse, 's43': third,
         '1.0': 1.0}
    operations = {
        'v_subrev_f32_e32': lambda a, b: b - a,
        'v_sub_f32_e32': lambda a, b: a - b,
        'v_mul_f32_e32': lambda a, b: a * b,
        'v_mul_f32_e64': lambda a, b: a * b,
        'v_min_f32_e32': min,
        'v_mad_f32': lambda a, b, c: a * b + c,
    }
    for line in (ROOT / 'tools/hdr-tone-mapping.s').read_text().splitlines():
        line = line.split('//')[0].strip()
        if not line:
            continue
        name, rest = line.split(None, 1)
        clamp = rest.endswith(' clamp')
        target, *sources = [part.strip() for part in rest.removesuffix(' clamp').split(',')]
        value = operations[name](*(r[source] for source in sources))
        r[target] = min(max(value, 0.0), 1.0) if clamp else value
    return r['v2'], r['v1'], r['v0']


class HdrToneMappingTests(unittest.TestCase):
    def test_shader_block_is_the_bt2390_curve(self):
        for source, target in [(1000, 637), (1499, 736), (4000, 400), (10000, 850)]:
            top, goal = pq(source), pq(target)
            span = 1.5 * (top - goal)
            constants = (top - span, 1 / span, span / 3)
            for step in range(257):
                x = step / 256
                rgb = (x, 1 - x, x / 2)
                for got, signal in zip(run(rgb, *constants), rgb):
                    self.assertAlmostEqual(got, bt2390(signal, top, goal), places=9)

    def test_neutral_constants_change_nothing(self):
        for code in range(1024):
            x = code / 1023
            self.assertEqual(run((x, 1 - x, 0.0), 1.0, 0.0, 0.0), (x, 1 - x, 0.0))

    def test_shader_binary_keeps_its_layout(self):
        data = TOOL.SHADER.read_bytes()
        self.assertEqual(len(data), 2304)
        lines = [line for line in (ROOT / 'tools/hdr-tone-mapping.s').read_text().splitlines()
                 if line.startswith('    ')]
        size = sum(8 if re.search(r'_e64|v_mad', line) else 4 for line in lines)
        branch, = struct.unpack_from('<I', data, TOOL.START + size)
        self.assertEqual(branch >> 16, 0xbf82)
        self.assertEqual(TOOL.START + size + 4 + (branch & 0xffff) * 4, TOOL.EXPORT)
        for line in TOOL.SUMS.read_text().splitlines():
            digest, name = line.split()
            self.assertEqual(hashlib.sha256((TOOL.SUMS.parent / name).read_bytes()).hexdigest(),
                             digest, name)

    @unittest.skipUnless(TOOL.assembler(), 'requires llvm-mc with the amdgcn target')
    def test_shader_binary_matches_its_source(self):
        subprocess.run([sys.executable, str(ROOT / 'tools/hdr-tone-mapping-shader.py'), '--check'],
                       check=True)


if __name__ == '__main__':
    unittest.main()
