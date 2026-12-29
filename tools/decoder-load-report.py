#!/usr/bin/env python3
# ps5-native-app-boilerplate - ProsperoLight decoder cores, slices and frame size report.
# Copyright (C) 2026 BlackBearReloaded
# SPDX-License-Identifier: GPL-3.0-or-later
"""Separate the effect of decoder cores, slices and frame size on decode time.

usage: decoder-load-report.py [--json] FOLDER...

Each stream is a folder with performance-last.json and one
performance-frames-modeN.csv from the same session (Diagnostic logs on, a build
with PERFORMANCE_DETAIL=1). Folders are searched recursively, so a directory of
runs or of extracted Test Lab archives works too.

Only the Classic pipeline is compared: in it, callback-to-ready is the time one
frame occupies the decoder (copy, decode and flush). Frames are matched by size:
two conditions are compared inside the same 10 KB bins, never by their averages.
An effect is "clear" when it is larger than the difference between repeats of the
same condition, so every condition needs at least two streams.
"""

import argparse
import csv
import json
import re
import statistics
import sys
from pathlib import Path

LARGE_KB = (100, 250)
SMALL_KB = (0, 66)
BIN_KB = 10
MINIMUM_BIN_FRAMES = 30
MINIMUM_BINS = 3
WARMUP_US = 2_000_000
BASELINE = (3, 8)
CODECS = {0: "H.264", 1: "HEVC"}
# Threads that share the CPUs the decoder does not take.
SIDE_TIMINGS = ("receive_to_enqueue", "audio_decode", "audio_output", "input_poll_interval")
SIDE_COUNTERS = ("audio_ring_overruns", "udp_receive_errors", "network_frame_gaps")
SIDE_TOLERANCE = 0.10
# Histogram buckets are 500 us wide, so a smaller change is not a measurement.
SIDE_FLOOR_US = {"mean": 50, "p99_upper": 500}


def load_run(summary_path):
    """One stream, or ValueError with the reason it cannot be compared."""
    performance = json.loads(summary_path.read_text(encoding="utf-8"))
    traces = sorted(summary_path.parent.glob("performance-frames-mode*.csv"))
    if len(traces) != 1:
        raise ValueError(f"needs exactly one performance-frames-mode*.csv, found {len(traces)}")
    if performance.get("codec") not in CODECS:
        raise ValueError("not an H.264 or HEVC stream")
    if performance.get("decoder_mode") != "classic" or performance.get("decoder_pipeline_depth") != 1:
        raise ValueError("not the Classic pipeline")
    if performance.get("decoder_cpu_affinity") != performance.get("decoder_cpu_affinity_requested"):
        raise ValueError("the decoder did not accept the requested cores")
    if performance.get("decoder_recreations") or performance.get("decode_errors"):
        raise ValueError("the decoder failed or was recreated")
    low, high = performance.get("observed_slices_min"), performance.get("observed_slices_max")
    if not low or low != high:
        raise ValueError(f"the slice count is unknown or varied ({low}-{high})")
    return {
        "path": str(summary_path.parent),
        "stream": (
            CODECS[performance["codec"]],
            f'{performance["width"]}x{performance["height"]}',
            performance["fps"],
            "HDR" if performance.get("hdr") else "SDR",
        ),
        # What the host sent, not what was requested.
        "condition": (performance["decoder_cores"], low),
        "requested_slices": performance.get("requested_slices_per_frame"),
        "bitrate_mbps": performance["bitrate_kbps"] / 1000,
        "frames": load_frames(traces[0]),
        "timings": performance.get("timings_us", {}),
        "counters": {name: performance.get(name, 0) for name in SIDE_COUNTERS},
    }


def load_frames(path):
    """(KB, ms) of every decoded frame after the warm-up."""
    lines = path.read_text(encoding="utf-8").splitlines()
    header = next((line for line in lines if line.startswith("#")), "")
    if not re.search(r"\bschema=2\b", header):
        raise ValueError("unsupported frame trace")
    rows = list(csv.DictReader(line for line in lines if not line.startswith("#")))
    if not rows:
        raise ValueError("empty frame trace")
    start = int(rows[0]["callback_us"]) + WARMUP_US
    frames = [
        (int(row["bytes"]) / 1024, int(row["ready_us"]) / 1000)
        for row in rows
        if int(row["callback_us"]) >= start and int(row["ready_us"]) and row["outcome"] != "3"
    ]
    if not frames:
        raise ValueError("no decoded frames after the warm-up")
    return frames


def bins(frames, limits=LARGE_KB):
    """Median decode time of each size bin that holds enough frames."""
    groups = {}
    for size, milliseconds in frames:
        if limits[0] <= size < limits[1]:
            groups.setdefault(int(size // BIN_KB), []).append(milliseconds)
    return {
        key: (statistics.median(values), len(values))
        for key, values in groups.items()
        if len(values) >= MINIMUM_BIN_FRAMES
    }


def matched_difference(first, second):
    """Decode time of `second` minus `first` over frames of the same size, in ms."""
    a, b = bins(first), bins(second)
    shared = sorted(a.keys() & b.keys())
    if len(shared) < MINIMUM_BINS:
        return None
    weights = [min(a[key][1], b[key][1]) for key in shared]
    total = sum((b[key][0] - a[key][0]) * weight for key, weight in zip(shared, weights))
    return {
        "ms": total / sum(weights),
        "baseline_ms": sum(a[key][0] * weight for key, weight in zip(shared, weights))
        / sum(weights),
        "bins": len(shared),
        "frames": sum(weights),
    }


def fit(frames, limits):
    """Least squares line through the frames of one size range."""
    points = [(x, y) for x, y in frames if limits[0] <= x < limits[1]]
    if len(points) < 100 or max(x for x, _ in points) - min(x for x, _ in points) < 2 * BIN_KB:
        return None
    slope, intercept = statistics.linear_regression(*zip(*points))
    return {
        "ms": intercept,
        "us_per_kb": slope * 1000,
        "frames": len(points),
        "largest_kb": max(x for x, _ in points),
    }


def frames_of(runs):
    return [frame for run in runs for frame in run["frames"]]


def repeat_noise(conditions):
    """Largest matched difference between streams of one condition, at one bitrate."""
    differences = []
    for runs in conditions.values():
        for index, first in enumerate(runs):
            for second in runs[index + 1 :]:
                if first["bitrate_mbps"] == second["bitrate_mbps"]:
                    result = matched_difference(first["frames"], second["frames"])
                    if result:
                        differences.append(abs(result["ms"]))
    return max(differences) if differences else None


def compare(conditions, first, second, noise):
    result = matched_difference(frames_of(conditions[first]), frames_of(conditions[second]))
    if not result:
        return None
    repeated = min(len(conditions[first]), len(conditions[second])) >= 2
    result.update(
        {
            "from": first,
            "to": second,
            "percent": 100 * result["ms"] / result["baseline_ms"],
            "clear": bool(repeated and noise is not None and abs(result["ms"]) > noise),
        }
    )
    return result


def side_effects(baseline, candidate):
    """Receive, audio and input measurements worse in every repeat, at the same bitrate.

    None when no bitrate was streamed with both conditions.
    """
    worse, compared = [], False
    for rate in sorted({r["bitrate_mbps"] for r in baseline} & {r["bitrate_mbps"] for r in candidate}):
        old = [run for run in baseline if run["bitrate_mbps"] == rate]
        new = [run for run in candidate if run["bitrate_mbps"] == rate]
        for name in SIDE_TIMINGS:
            for key, floor in SIDE_FLOOR_US.items():
                before = [r["timings"][name][key] for r in old if r["timings"].get(name, {}).get("count")]
                after = [r["timings"][name][key] for r in new if r["timings"].get(name, {}).get("count")]
                if not before or not after:
                    continue
                compared = True
                limit = max(before) + max(floor, max(before) * SIDE_TOLERANCE)
                if min(after) > limit:
                    worse.append(f"{name} {key} {max(before)} -> {min(after)} us at {rate:g} Mbps")
        for name in SIDE_COUNTERS:
            before = max(run["counters"][name] for run in old)
            after = min(run["counters"][name] for run in new)
            if after > before:
                worse.append(f"{name} {before} -> {after} at {rate:g} Mbps")
    return worse if compared else None


def frame_limit(line, fps):
    """Largest average frame that decodes in one frame interval: (KB, Mbps, measured)."""
    if not line or line["us_per_kb"] <= 0:
        return None
    size = (1000 / fps - line["ms"]) / (line["us_per_kb"] / 1000)
    if size < LARGE_KB[0]:
        return None  # The large-frame line does not describe frames this small.
    return size, size * 1024 * 8 * fps / 1e6, size <= line["largest_kb"]


def recommend(conditions, comparisons, effects):
    """The fastest condition with a clear gain and no side effect, else the reason to stay."""
    if BASELINE not in conditions:
        return None, "no stream with the current defaults (3 cores, 8 slices) to compare with"
    if len(conditions[BASELINE]) < 2:
        return None, "the current defaults need at least two streams"
    candidates = [c for c in comparisons if c["from"] == BASELINE]
    if not candidates:
        return None, "no other condition has enough frames of the same size"
    faster = [c for c in candidates if c["clear"] and c["ms"] < 0]
    usable = [c for c in faster if effects[c["to"]] == []]
    if usable:
        best = min(usable, key=lambda c: c["ms"])
        return best["to"], f'{-best["ms"]:.2f} ms ({-best["percent"]:.0f}%) faster per frame'
    if faster:
        return BASELINE, "faster conditions disturb other threads, or that could not be compared"
    if any(len(conditions[c["to"]]) < 2 for c in candidates):
        return None, "some conditions have a single stream: repeat them before deciding"
    return BASELINE, "no other condition is clearly faster"


def analyze(runs):
    streams = {}
    for run in runs:
        streams.setdefault(run["stream"], {}).setdefault(run["condition"], []).append(run)
    reports = []
    for stream, conditions in sorted(streams.items()):
        noise = repeat_noise(conditions)
        order = sorted(conditions)
        pairs = [
            (a, b)
            for a in order
            for b in order
            if a < b and (a[0] == b[0] or a[1] == b[1])  # one thing changes
        ]
        against_default = [(BASELINE, c) for c in order if c != BASELINE and BASELINE in conditions]
        comparisons = [compare(conditions, a, b, noise) for a, b in dict.fromkeys(against_default + pairs)]
        comparisons = [c for c in comparisons if c]
        effects = {
            c: side_effects(conditions.get(BASELINE, []), conditions[c]) for c in order if c != BASELINE
        }
        choice, reason = recommend(conditions, comparisons, effects)
        reports.append(
            {
                "stream": stream,
                "repeat_noise_ms": noise,
                "conditions": [
                    {
                        "cores": c[0],
                        "slices": c[1],
                        "streams": len(conditions[c]),
                        "small": fit(frames_of(conditions[c]), SMALL_KB),
                        "large": fit(frames_of(conditions[c]), LARGE_KB),
                        "side_effects": effects.get(c, []),
                    }
                    for c in order
                ],
                "comparisons": comparisons,
                "recommendation": choice,
                "reason": reason,
            }
        )
    return reports


def label(condition):
    return f"{condition[0]} cores, {condition[1]} slices"


def line_text(line):
    return f'{line["ms"]:.2f} ms + {line["us_per_kb"]:.1f} us/KB ({line["frames"]})' if line else "-"


def render(report):
    noise = report["repeat_noise_ms"]
    lines = [
        "## " + " ".join(str(part) for part in report["stream"][:2])
        + f' {report["stream"][2]} FPS {report["stream"][3]}',
        "",
        "Repeats of one condition differ by "
        + (f"up to {noise:.2f} ms." if noise is not None else "an unknown amount: none was repeated."),
        "",
        "| Condition | Streams | Frames under 66 KB | Frames of 100-250 KB | Receive, audio, input |",
        "| --- | --- | --- | --- | --- |",
    ]
    for c in report["conditions"]:
        effects = c["side_effects"]
        if (c["cores"], c["slices"]) == BASELINE:
            text = "baseline"
        else:
            text = "not compared" if effects is None else "; ".join(effects) or "no worse"
        lines.append(
            f'| {label((c["cores"], c["slices"]))} | {c["streams"]} | {line_text(c["small"])} '
            f'| {line_text(c["large"])} | {text} |'
        )
    lines += [
        "",
        "| Same frame sizes (100-250 KB) | Change per frame | Clear |",
        "| --- | --- | --- |",
    ]
    for c in report["comparisons"]:
        lines.append(
            f'| {label(c["from"])} -> {label(c["to"])} | {c["ms"]:+.2f} ms ({c["percent"]:+.0f}%), '
            f'{c["bins"]} size bins | {"yes" if c["clear"] else "no"} |'
        )
    choice = report["recommendation"]
    lines += ["", f'Result: {label(choice) if choice else "undecided"}: {report["reason"]}.']
    if choice:
        line = next(c["large"] for c in report["conditions"] if (c["cores"], c["slices"]) == choice)
        for fps in (120, 90, 60):
            limit = frame_limit(line, fps)
            if limit:
                lines.append(
                    f"- {fps} FPS: average frames up to {limit[0]:.0f} KB, {limit[1]:.0f} Mbps"
                    + ("" if limit[2] else " (extrapolated)")
                )
            else:
                lines.append(f"- {fps} FPS: no limit from frames of 100-250 KB")
    return "\n".join(lines)


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("folders", nargs="+", type=Path)
    parser.add_argument("--json", action="store_true")
    options = parser.parse_args(arguments)
    runs, skipped = [], []
    # A folder given twice, or inside another one, is still one stream.
    summaries = {p.resolve() for folder in options.folders for p in folder.rglob("performance-last.json")}
    for path in sorted(summaries):
        try:
            runs.append(load_run(path))
        except (OSError, ValueError, KeyError, TypeError) as error:
            skipped.append({"path": str(path.parent), "reason": f"{type(error).__name__}: {error}"})
    reports = analyze(runs)
    if options.json:
        print(json.dumps({"schema": 1, "reports": reports, "skipped": skipped}, indent=2))
    else:
        print("\n\n".join(render(report) for report in reports) or "No comparable stream.")
        for item in skipped:
            print(f'\nSkipped {item["path"]}: {item["reason"]}')
        for run in runs:
            if run["requested_slices"] != run["condition"][1]:
                print(
                    f'\n{run["path"]}: the PC sent {run["condition"][1]} slices, '
                    f'not the {run["requested_slices"]} requested.'
                )
    return 0 if reports else 1


if __name__ == "__main__":
    sys.exit(main())
