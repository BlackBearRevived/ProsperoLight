#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - cross-codec post-decode benchmark
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare a causal forecast to holding the same decoded picture at 1080p120.

Use the offscreen Vulkan fixture. Even frames are a simulated 60 FPS input.
Odd frames never enter an encoder, motion history, or admission decision.
This measures image error and desktop GPU work, not HDMI timing or latency.
"""
import argparse
import csv
import hashlib
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import tempfile

FRAME = 1920 * 1080 * 3 // 2
RGB = 1920 * 1080 * 3
RAW = ["-f", "rawvideo", "-s", "1920x1080", "-pix_fmt", "yuv420p", "-r", "120"]


def prepare(ff, source, raw, frames):
    log = subprocess.run([*ff, "-threads", "4", "-i", source, "-frames:v", str(frames),
                          "-an", "-sn", "-vf", "showinfo,scale=out_color_matrix=bt709:"
                          "out_range=tv,format=yuv420p", "-fps_mode", "passthrough",
                          "-f", "rawvideo", raw], stderr=subprocess.PIPE, text=True,
                         check=True, timeout=900).stderr
    lines = [x for x in log.splitlines() if "showinfo" in x and "pts_time:" in x][:frames]
    times = [float(re.search(r"pts_time:\s*([\d.]+)", s)[1]) for s in lines]
    if (len(times) != frames or raw.stat().st_size != FRAME * frames
            or not all("s:1920x1080 " in s for s in lines)
            or any(abs(t - times[0] - n / 120) > 0.00051 for n, t in enumerate(times))):
        raise ValueError(f"Expected {frames} consecutive 1080p120 frames in {source}")
    with raw.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def encode(ff, raw, name, scratch):
    codec = "libx264" if name == "h264" else "libx265"
    extra = [] if name == "h264" else ["-x265-params", "pools=4:frame-threads=1:log-level=error"]
    stream = scratch / (name + ".mkv")
    decoded = scratch / (name + ".yuv")
    subprocess.run([*ff, "-v", "error", *RAW, "-i", raw, "-vf",
                    "select='not(mod(n,2))',setpts=N/60/TB", "-r", "60", "-c:v", codec,
                    "-preset", "veryfast", "-threads", "4", "-tune", "zerolatency",
                    "-bf", "0", "-g", "60", "-b:v", "200M", "-maxrate", "200M",
                    "-bufsize", "6M", *extra, stream], check=True, timeout=900)
    subprocess.run([*ff, "-v", "error", "-threads", "4", "-i", stream, "-pix_fmt",
                    "yuv420p", "-fps_mode", "passthrough", "-f", "rawvideo", decoded],
                   check=True, timeout=900)
    if decoded.stat().st_size * 2 != raw.stat().st_size:
        raise ValueError(f"{name} did not return one picture per supplied frame")
    return decoded, stream.stat().st_size


def summarize(rows):
    if not rows:
        raise ValueError("empty score")
    for r in rows:
        if (int(r["projected"]) not in (0, 1) or any(
                not 0 <= int(r[k]) <= RGB * 255 for k in ("held_rgb_abs", "shown_rgb_abs"))):
            raise ValueError("invalid decision or sum")
        if "control" in r and not (
                int(r["control"]) in (0, 1) and int(r["regional"]) in (0, 1)
                and 0 <= int(r["regions"]) <= 24 and 0 <= int(r["control_rgb_abs"]) <= RGB * 255
                and (int(r["control"]) or r["control_rgb_abs"] == r["held_rgb_abs"])
                and (not int(r["regional"]) or (int(r["projected"]) and int(r["regions"]) >= 5))):
            raise ValueError("invalid pan control or regional projection")
    held = sum(int(r["held_rgb_abs"]) for r in rows)
    actual = sum(int(r["shown_rgb_abs"]) for r in rows)
    active = [r for r in rows if int(r["projected"])]
    if any(r["shown_rgb_abs"] != r["held_rgb_abs"] for r in rows if not int(r["projected"])):
        raise ValueError("A skipped frame must cost exactly the hold error")
    result = dict(pairs=len(rows), projected=len(active), held=held, shown=actual,
                  hold_mae=held/(len(rows)*RGB), show_mae=actual/(len(rows)*RGB),
                  improved=sum(int(r["held_rgb_abs"]) > int(r["shown_rgb_abs"]) for r in active),
                  worse=sum(int(r["held_rgb_abs"]) < int(r["shown_rgb_abs"]) for r in active))
    if "control" in rows[0]:
        before = sum(int(r["control_rgb_abs"]) for r in rows)
        result.update(pan_draws=sum(int(r["control"]) for r in rows),
                      pan_mae=before / (len(rows) * RGB), pan_abs=before,
                      regional=sum(int(r["regional"]) for r in rows),
                      better_than_pan=sum(int(r["control_rgb_abs"]) > int(r["shown_rgb_abs"]) for r in rows),
                      worse_than_pan=sum(int(r["control_rgb_abs"]) < int(r["shown_rgb_abs"]) for r in rows))
    for key, group in [("source_us", rows), ("real_us", rows), ("analysis_us", rows),
                       ("extra_us", active)]:
        costs = sorted(float(r["history_us"]) + float(r["search_us"])
                       if key == "analysis_us" else float(r[key]) for r in group)
        if not all(math.isfinite(c) and c >= 0 for c in costs):
            raise ValueError(f"invalid duration for {key}")
        result[key] = dict(median=statistics.median(costs),
                           p95=costs[math.ceil(len(costs)*.95)-1]) if costs else None
    return result


def step_report(rows, intervals):
    """Compare the sizes of both RGB changes A -> midpoint -> B, including holds."""
    if len(intervals) != len(rows) - 1 or not intervals:
        raise ValueError("need one fewer closed interval than midpoint targets")
    held = shown = both = stable = displaced = gains = losses = 0
    for index, (point, source) in enumerate(zip(rows[:-1], intervals), 1):
        r = {key: int(value) for key, value in source.items()}
        if (r["frame"] != index or int(point["frame"]) != index or min(r.values()) < 0 or
                r["at"] != int(point["held_rgb_abs"]) or r["xt"] != int(point["shown_rgb_abs"]) or
                not r["changed_stable_pixels"] <= r["stable_pixels"] <= RGB // 3 or
                not r["changed_stable_pixels"] <= r["changed_pixels"] <= RGB // 3 or
                not int(point["projected"]) and (r["ax"] or r["ab"] != r["xb"] or r["changed_pixels"])):
            raise ValueError(f"inconsistent step audit at frame {index}")
        for keys in (("ab", "ax", "xb"), ("ab", "at", "tb"), ("ax", "at", "xt"), ("xb", "tb", "xt")):
            edges = [r[k] for k in keys]
            if max(edges) > RGB * 255 or 2 * max(edges) > sum(edges):
                raise ValueError(f"impossible distances at frame {index}")
        # A hold has no first change. Its second change is the entire A-to-B step.
        hold_error = r["at"] + abs(r["ab"] - r["tb"])
        show_error = abs(r["ax"] - r["at"]) + abs(r["xb"] - r["tb"])
        held += hold_error
        shown += show_error
        gains += show_error < hold_error
        losses += show_error > hold_error
        both += show_error < hold_error and r["xt"] < r["at"]
        stable += r["stable_pixels"]
        displaced += r["changed_stable_pixels"]
    return dict(intervals=len(intervals), hold_change_error=held, shown_change_error=shown,
                change_error_reduction_pct=100*(held-shown)/held if held else None,
                better_steps=gains, worse_steps=losses, better_steps_and_picture=both,
                stable_pixels=stable, changed_stable_pixels=displaced,
                changed_stable_pct=100*displaced/stable if stable else None)


def interleave(raw, decoded, sink):
    with raw.open("rb") as original, decoded.open("rb") as source:
        for _ in range(raw.stat().st_size // (2 * FRAME)):
            sink.write(source.read(FRAME))
            original.seek(FRAME, os.SEEK_CUR)
            sink.write(original.read(FRAME))
            if decoded == raw:
                source.seek(FRAME, os.SEEK_CUR)


def run(program, raw, decoded, target, file_input=False, steps=False):
    with target.with_suffix(".log").open("wb") as log:
        command = [program, "--post-steps" if steps else "--post-score", target.name]
        if file_input:
            # Avoid slow Linux-to-Windows pipes during a large WSL replay.
            # Both files belong to the temporary directory for this clip.
            pairs = raw
            if decoded != raw:
                pairs = raw.with_name("pairs.yuv")
                with pairs.open("wb") as sink:
                    interleave(raw, decoded, sink)
            path = str(pairs.resolve())
            if os.name != "nt" and program.suffix.lower() == ".exe":
                path = subprocess.check_output(["wslpath", "-w", path], text=True).strip()
            subprocess.run([*command, path], cwd=target.parent, stdin=subprocess.DEVNULL,
                           stdout=log, stderr=subprocess.STDOUT, check=True, timeout=600)
        else:
            with subprocess.Popen(command, cwd=target.parent, stdin=subprocess.PIPE,
                                  stdout=log, stderr=subprocess.STDOUT) as p:
                try:
                    with p.stdin:
                        interleave(raw, decoded, p.stdin)
                except BrokenPipeError as exc:
                    raise RuntimeError(f"{program} stopped early, see {log.name}") from exc
                if p.wait(timeout=120):
                    raise RuntimeError(f"{program} failed, see {log.name}")
    with target.open(newline="") as f:
        rows = list(csv.DictReader(f))
    if (not rows or len(rows) * 2 * FRAME != raw.stat().st_size or
            any(int(r["frame"]) != i for i, r in enumerate(rows, 1))):
        raise ValueError(f"incomplete output {target}")
    return rows


def benchmark(args, clip):
    ff = [args.ffmpeg, "-hide_banner", "-nostdin", "-y", "-xerror"]
    with tempfile.TemporaryDirectory(dir=args.scratch) as scratch:
        tmp = Path(scratch)
        raw = tmp / "master.yuv"
        digest = prepare(ff, clip, raw, args.frames)
        output = args.output / clip.stem
        output.mkdir(parents=True, exist_ok=True)
        results = dict(clip=clip.name, raw_sha256=digest, frames=args.frames, codecs={})
        for name in ("h264", "hevc", "pyrowave"):
            program = args.pyro if name == "pyrowave" else args.nv12
            if not program:
                continue
            if name == "pyrowave":
                decoded, size = raw, 0
            else:
                decoded, size = encode(ff, raw, name, tmp)
            rows = run(program.resolve(), raw, decoded, output / (name + ".csv"), args.file_input, args.steps)
            size = size or sum(int(r["bytes"]) for r in rows)
            result = summarize(rows)
            if args.steps:
                with (output / (name + ".csv.steps.csv")).open(newline="") as f:
                    result["steps"] = step_report(rows, list(csv.DictReader(f)))
            result["encoded_mbps"] = size * 8 * 60 / len(rows) / 1e6
            result["runner_sha256"] = hashlib.sha256(program.read_bytes()).hexdigest()
            with decoded.open("rb") as source:
                result["input_sha256"] = hashlib.file_digest(source, "sha256").hexdigest()
            results["codecs"][name] = result
            print(clip.name, name, len(rows), result["projected"], result["improved"],
                  result["worse"], round(result["hold_mae"], 4), round(result["show_mae"], 4),
                  flush=True)
        (output / "summary.json").write_text(json.dumps(results, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("clips", type=Path, nargs="+")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--nv12", type=Path)
    parser.add_argument("--pyro", type=Path)
    parser.add_argument("--frames", type=int, default=600)
    parser.add_argument("--scratch", type=Path)
    parser.add_argument("--file-input", action="store_true",
                        help="interleave on temporary storage instead of a pipe (WSL to Windows)")
    parser.add_argument("--steps", action="store_true",
                        help="record changes on both sides of the midpoint in .steps.csv files")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if not (args.nv12 or args.pyro) or args.frames < 4 or args.frames % 2:
        parser.error("provide a Vulkan runner and an even number of at least four frames")
    if len({p.stem for p in args.clips}) != len(args.clips):
        parser.error("use separate output directories for clips with matching names")
    for clip in args.clips:
        benchmark(args, clip)


if __name__ == "__main__":
    main()
