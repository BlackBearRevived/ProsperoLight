# ps5-native-app-boilerplate - Decoder cores, slices and frame size report regressions.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import random
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('decoder_load_report', ROOT / 'tools/decoder-load-report.py')
report = importlib.util.module_from_spec(spec)
spec.loader.exec_module(report)

SIDE = {name: {'count': 100, 'mean': 1000, 'p99_upper': 2000} for name in report.SIDE_TIMINGS}


def write_run(folder, cores, slices, cost, sizes=(100, 250), offset=0.0, seed=1, side=SIDE, **changes):
    """A synthetic stream: decode time is 5 ms plus `cost` us per KB."""
    folder.mkdir(parents=True)
    mask = (1 << (cores * 2)) - 1
    performance = dict(codec=1, width=3840, height=2160, fps=60, hdr=0, bitrate_kbps=130000,
                       decoder_mode='classic', decoder_pipeline_depth=1, decoder_cores=cores,
                       decoder_cpu_affinity=mask, decoder_cpu_affinity_requested=mask,
                       requested_slices_per_frame=slices, observed_slices_min=slices,
                       observed_slices_max=slices, timings_us=side)
    performance.update(changes)
    (folder / 'performance-last.json').write_text(json.dumps(performance))
    rng = random.Random(seed)
    lines = ['# schema=2,count=3000,omitted=0', 'frame,bytes,outcome,callback_us,ready_us']
    for n in range(3000):
        size = rng.uniform(*sizes)
        ready = 5000 + offset * 1000 + cost * size + rng.gauss(0, 100)
        lines.append(f'{n},{int(size * 1024)},1,{1000000 + n * 16667},{int(ready)}')
    (folder / 'performance-frames-mode0.csv').write_text('\n'.join(lines) + '\n')


class DecoderLoadReportTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)

    def matrix(self, costs, **changes):
        for (cores, slices), cost in costs.items():
            for repeat in (1, 2):
                write_run(self.root / f'{cores}-{slices}-{repeat}', cores, slices, cost,
                          offset=0.02 * repeat, seed=cores * 100 + slices * 10 + repeat,
                          **changes.get(f'c{cores}s{slices}', {}))

    def run_report(self, *arguments):
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            status = report.main([*arguments, str(self.root)])
        return status, output.getvalue()

    def result(self):
        status, output = self.run_report('--json')
        self.assertEqual(status, 0)
        return json.loads(output)

    def compared(self, result, first, second):
        return next(c for c in result['reports'][0]['comparisons']
                    if c['from'] == list(first) and c['to'] == list(second))

    def test_separates_slices_from_cores(self):
        self.matrix({(3, 8): 45, (5, 8): 45, (3, 16): 30, (5, 16): 30})
        result = self.result()
        cores = self.compared(result, (3, 8), (5, 8))
        slices = self.compared(result, (3, 8), (3, 16))
        self.assertFalse(cores['clear'])
        self.assertTrue(slices['clear'])
        self.assertAlmostEqual(slices['ms'], -15 * 175 / 1000, delta=0.2)
        self.assertEqual(result['reports'][0]['recommendation'][1], 16)

    def test_defaults_are_confirmed_when_nothing_is_faster(self):
        self.matrix({(3, 8): 45, (5, 8): 45, (3, 16): 45})
        result = self.result()['reports'][0]
        self.assertEqual(result['recommendation'], [3, 8])
        self.assertIn('no other condition', result['reason'])

    def test_different_frame_sizes_are_never_compared(self):
        for repeat in (1, 2):
            write_run(self.root / f'a{repeat}', 3, 8, 45, sizes=(100, 150), seed=repeat)
            write_run(self.root / f'b{repeat}', 5, 8, 30, sizes=(170, 250), seed=repeat)
        result = self.result()['reports'][0]
        self.assertEqual(result['comparisons'], [])
        self.assertIsNone(result['recommendation'])

    def test_a_single_stream_never_decides(self):
        write_run(self.root / 'a1', 3, 8, 45, seed=1)
        write_run(self.root / 'a2', 3, 8, 45, seed=2)
        write_run(self.root / 'b', 5, 8, 20, seed=3)
        result = self.result()
        self.assertFalse(self.compared(result, (3, 8), (5, 8))['clear'])
        self.assertIsNone(result['reports'][0]['recommendation'])

    def test_faster_cores_that_disturb_audio_are_not_recommended(self):
        slow = dict(SIDE, audio_output={'count': 100, 'mean': 3000, 'p99_upper': 9000})
        self.matrix({(3, 8): 45, (5, 8): 30}, c5s8={'side': slow})
        result = self.result()['reports'][0]
        self.assertEqual(result['recommendation'], [3, 8])
        five = next(c for c in result['conditions'] if c['cores'] == 5)
        self.assertTrue(any('audio_output' in text for text in five['side_effects']))

    def test_side_effects_need_the_same_bitrate(self):
        self.matrix({(3, 8): 45, (5, 8): 30}, c5s8={'bitrate_kbps': 75000})
        result = self.result()['reports'][0]
        self.assertEqual(result['recommendation'], [3, 8])
        self.assertIsNone(next(c for c in result['conditions'] if c['cores'] == 5)['side_effects'])

    def test_groups_by_the_slices_the_pc_sent(self):
        write_run(self.root / 'a', 3, 8, 45, requested_slices_per_frame=16)
        status, output = self.run_report()
        self.assertEqual(status, 0)
        self.assertIn('3 cores, 8 slices', output)
        self.assertIn('the PC sent 8 slices, not the 16 requested', output)

    def test_unusable_streams_are_skipped_with_a_reason(self):
        write_run(self.root / 'adaptive', 3, 8, 45, decoder_mode='adaptive', decoder_pipeline_depth=3)
        write_run(self.root / 'mask', 5, 8, 45, decoder_cpu_affinity=63)
        write_run(self.root / 'varied', 3, 8, 45, observed_slices_min=1)
        write_run(self.root / 'traces', 3, 8, 45)
        (self.root / 'traces/performance-frames-mode1.csv').write_text('')
        status, output = self.run_report()
        self.assertEqual(status, 1)
        for text in ('Classic', 'requested cores', 'varied', 'exactly one'):
            self.assertIn(text, output)

    def test_limits_mark_extrapolation(self):
        line = {'ms': 5.48, 'us_per_kb': 28.6, 'largest_kb': 238}
        size, mbps, measured = report.frame_limit(line, 90)
        self.assertAlmostEqual(size, 197, delta=1)
        self.assertAlmostEqual(mbps, 145, delta=1)
        self.assertTrue(measured)
        self.assertFalse(report.frame_limit(line, 60)[2])
        self.assertIsNone(report.frame_limit(line, 120))


if __name__ == '__main__':
    unittest.main()
