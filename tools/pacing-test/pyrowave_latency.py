#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - PyroWave arrival-to-GPU-ready times from a session's traces.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Time from a PyroWave frame's arrival until the GPU finished decoding and rendering it.

Give one or more folders with a session's pyrowave-decisions-modeN.csv and
pyrowave-output-modeN.csv (tools/pacing-test/collect.py saves both). The traces
keep the end of a session: about 40 seconds at 120 FPS. Versions up to 1.000.440
did not record when the GPU finished in Unpaced, but waited for it before they
wrote the output trace, so that time is used for them.
"""
import argparse
import csv
import math
from pathlib import Path


def rows(path):
    with path.open(encoding='utf-8', newline='') as source:
        return list(csv.DictReader(line for line in source if not line.startswith('#')))


def latencies(folder, mode):
    """Returns (milliseconds per presented frame, wait for a display image per frame)."""
    decisions = rows(folder / f'pyrowave-decisions-mode{mode}.csv')
    arrival, ready, waits = {}, {}, []
    decode_first = any(row['action'] == 'decode-submit' for row in decisions)
    for row in decisions:
        frame, observed = int(row['frame']), int(row['observed_us'])
        if row['action'] == 'arrival':
            arrival[frame] = observed
        elif row['action'] == 'acquired':
            waits.append((observed - int(row['target_us'])) / 1000)
        elif row['action'] == 'gpu-ready':
            ready[frame] = observed
    if mode == 0 and not decode_first:
        ready = {int(row['frame']): int(row['observed_us'])
                 for row in rows(folder / 'pyrowave-output-mode0.csv')}
    return [(ready[frame] - arrival[frame]) / 1000 for frame in ready if frame in arrival], waits


def percentile(values, share):
    """Nearest rank: the smallest value that at least this share of them does not exceed."""
    ordered = sorted(values)
    return ordered[max(0, math.ceil(share * len(ordered)) - 1)]


def summary(values):
    if not values:
        return 'no samples'
    return (f'n={len(values)} mean={sum(values) / len(values):.2f} p50={percentile(values, .5):.2f} '
            f'p95={percentile(values, .95):.2f} p99={percentile(values, .99):.2f} '
            f'max={max(values):.2f} ms')


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('folders', nargs='+', type=Path)
    for folder in parser.parse_args().folders:
        for mode, name in enumerate(('Unpaced', 'Paced', 'Paced+VRR')):
            if (folder / f'pyrowave-decisions-mode{mode}.csv').is_file():
                ready, waits = latencies(folder, mode)
                print(f'{folder} {name}')
                print('  arrival to GPU ready:', summary(ready))
                print('  wait for a display image:', summary(waits))


if __name__ == '__main__':
    main()
