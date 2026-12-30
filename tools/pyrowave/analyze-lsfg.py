#!/usr/bin/env python3
# ProsperoLight - Order and timing checks for LSFG on a fixed-refresh panel.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Inspect one LSFG trace. A midpoint belongs before its row's real picture.

All times are local microseconds. Poll bounds are observations, never input or
photon timestamps. A missing observation is never counted as a confirmed flip.
"""
import argparse
import csv
import json
import math
from collections import Counter
from pathlib import Path


def dist(values):
    v = sorted(values)
    return {f"p{p}": v[math.ceil(len(v)*p/100)-1] if v else None for p in (50, 95, 99)}


def streak(flags):
    longest = run = singles = count = 0
    for on in flags:
        if on:
            run += 1
            longest = max(run, longest)
        elif run:
            singles += run == 1
            count += 1
            run = 0
    return dict(longest=longest, runs=count + int(run > 0), isolated=singles + int(run == 1))


def analyze(rows):
    if not rows:
        raise ValueError("empty measurement window")
    fields = ("frame partial arrival_us real_arg real_submit_us real_after_us real_by_us real_vblank "
              "redraw_arg redraw_submit_us redraw_gpu_us redraw_after_us redraw_by_us redraw_vblank").split()
    flags = ("lsfg_bridged", "lsfg_drain", "lsfg_recovered_real")
    # Legacy probes duplicated total GPU time in redraw_render_us.
    # Only the generation that reports tile samples has split timestamps.
    split = "lsfg_tiles" in rows[0]
    items = []
    for row in rows:
        r = {k: int(row[k]) for k in fields}
        r.update({k: int(row.get(k, 0)) for k in flags})
        r["decision"] = row["decision"]
        if split:
            r["render"] = int(row["redraw_render_us"])
            r["tiles"] = int(row["lsfg_tiles"])
            if (not 0 <= r["render"] <= r["redraw_gpu_us"] or
                    not -1 <= r["tiles"] <= 510 or r["tiles"] >= 0 and not r["redraw_arg"]):
                raise ValueError(f"invalid LSFG diagnostics on frame {r['frame']}")
        if (any(r[k] not in (0, 1) for k in ("partial", *flags)) or
                r["lsfg_recovered_real"] and not r["real_by_us"] or
                r["lsfg_bridged"] and (r["partial"] or r["lsfg_drain"]) or
                r["redraw_gpu_us"] < 0 or (r["redraw_gpu_us"] and not r["redraw_arg"])):
            raise ValueError(f"invalid LSFG flags on frame {r['frame']}")
        if not r["real_arg"] or not 0 < r["arrival_us"] <= r["real_submit_us"]:
            raise ValueError(f"invalid real submission on frame {r['frame']}")
        for name in ("redraw", "real"):
            arg, submit, after, by, vb = (r[f"{name}_{key}"] for key in
                                         ("arg", "submit_us", "after_us", "by_us", "vblank"))
            if (min(arg, submit, after, by, vb) < 0 or bool(arg) != bool(submit) or
                    (vb and not by) or (by and not submit <= after <= by) or
                    (by and not arg)):
                raise ValueError(f"invalid {name} observation on frame {r['frame']}")
        if r["redraw_arg"]:
            if (r["redraw_arg"] + 1 != r["real_arg"] or r["partial"] or r["lsfg_drain"] or
                    not r["arrival_us"] <= r["redraw_submit_us"] <= r["real_submit_us"] or
                    r["redraw_by_us"] > r["real_submit_us"] or
                    r["decision"] != ("interpolated" if r["redraw_by_us"] else "unconfirmed")):
                raise ValueError(f"invalid midpoint order on frame {r['frame']}")
        elif r["decision"] in ("interpolated", "unconfirmed"):
            raise ValueError(f"missing midpoint on frame {r['frame']}")
        if items:
            a = items[-1]
            if (r["arrival_us"] < a["arrival_us"] or
                    r["real_arg"] != a["real_arg"] + 1 + bool(r["redraw_arg"]) or
                    r["real_submit_us"] < a["real_submit_us"] or
                    (r["redraw_arg"] and
                     (r["frame"] != a["frame"] + 1 or a["partial"] or
                      r["redraw_arg"] != a["real_arg"] + 1))):
                raise ValueError(f"broken source or presentation order on frame {r['frame']}")
        items.append(r)

    extra = [r for r in items if r["redraw_arg"]]
    direct, adjacent, estimates, deviations = [], [], [], []
    spacing = Counter()
    for a, b in zip(items, items[1:]):
        prior, mid, real = a["real_vblank"], b["redraw_vblank"], b["real_vblank"]
        ordered = (b["frame"] == a["frame"] + 1 and not a["partial"] and not b["partial"]
                   and 0 < a["real_by_us"] < b["redraw_by_us"] < b["real_by_us"])
        direct.append(ordered and prior > 0 and prior + 1 == mid == real - 1)
        if prior and real:
            spacing[real-prior] += 1
        # An independent estimate, only under FIFO, two adjacent midpoints
        # exactly two flips and two vblanks apart, and no source gap.
        regular = (a["redraw_vblank"] > 0 and mid == a["redraw_vblank"] + 2
                   and b["redraw_arg"] == a["redraw_arg"] + 2
                   and b["frame"] == a["frame"] + 1
                   and 0 < a["redraw_by_us"] < b["redraw_by_us"]
                   and (not prior or prior == mid - 1))
        adjacent.append(regular)
        if regular:
            est = (a["redraw_by_us"] + b["redraw_by_us"]) / 2
            estimates.append(est-a["arrival_us"])
            if prior:
                deviations.append(abs(est-a["real_by_us"]))

    observations = [r for r in items if r["real_by_us"]]
    ages = dist(r["real_by_us"] - r["arrival_us"] for r in observations)
    gpu = dist(r["redraw_gpu_us"] for r in extra if r["redraw_gpu_us"])
    duration = items[-1]["arrival_us"] - items[0]["arrival_us"]
    measured = [r for r in extra if r["redraw_vblank"]]
    intervals = None
    if len(measured) > 1:
        first, last = measured[0], measured[-1]
        flips = last["redraw_arg"] - first["redraw_arg"]
        ticks = last["redraw_vblank"] - first["redraw_vblank"]
        intervals = dict(flips=flips, refreshes=ticks, unused=ticks-flips)
    service = dist(r["redraw_submit_us"] - r["arrival_us"] for r in extra)
    confirmed = sum(bool(r["redraw_by_us"]) for r in extra)
    # Count elapsed submissions from the first real to the last real.
    # Ignore the first midpoint, which belongs before this window.
    elapsed = items[-1]["real_submit_us"] - items[0]["real_submit_us"]
    flips = items[-1]["real_arg"] - items[0]["real_arg"]
    run = streak(direct)
    detail = {}
    if split:
        sampled = [r["tiles"] for r in extra if r["tiles"] >= 0]
        detail["history_and_flow_us"] = dist(r["redraw_gpu_us"] - r["render"] for r in extra)
        detail["composition_us"] = dist(r["render"] for r in extra)
        detail["alignment"] = dict(samples=len(sampled), tiles_per_frame=510,
                                   accepted_tiles=dist(sampled))
    return dict(**detail, real_rows=len(items), submitted=len(extra),
                observed=confirmed, unconfirmed=len(extra)-confirmed,
                observed_pct=round(100*confirmed/len(items), 4),
                submitted_per_second=round(flips*1e6/elapsed, 3) if elapsed else None,
                arrival_to_midpoint_submit_us=service,
                confirmed_pairs=sum(direct), longest_confirmed_run=run["longest"],
                decisions=dict(Counter(r["decision"] for r in items)),
                extra_gpu_p95_us=gpu["p95"], real_observations=len(observations),
                arrival_to_observation_p95_us=ages["p95"],
                arrival_to_observation_p99_us=ages["p99"],
                arrival_span_us=duration, coverage_pct=round(len(extra)*100/len(items), 4),
                submissions=streak(r["redraw_arg"] for r in items),
                direct_real_spacing=dict(sorted(spacing.items())),
                direct_real_vblanks=sum(bool(r["real_vblank"]) for r in observations),
                midpoint_intervals=intervals, adjacent_regular=sum(adjacent),
                longest_regular=streak(adjacent)["longest"],
                telemetry={k: sum(r[k] for r in items) for k in flags if k in rows[0]},
                midpoint_gpu_us=gpu, arrival_to_real_observation_us=ages,
                real_bracket_width_us=dist(r["real_by_us"] - r["real_after_us"]
                                           for r in observations),
                arrival_to_real_submit_us=dist(r["real_submit_us"]-r["arrival_us"] for r in items),
                fifo_estimate=dict(samples=len(estimates), age_us=dist(estimates),
                                   checked=len(deviations), absolute_error_us=dist(deviations)))


def read(path, warmup=0, duration=None):
    if not math.isfinite(warmup) or warmup < 0 or (duration is not None and
                                                   (duration <= 0 or not math.isfinite(duration))):
        raise ValueError("invalid time window")
    with path.open(encoding="utf-8-sig", newline="") as stream:
        metadata = dict(x.split("=", 1) for x in stream.readline().removeprefix("# ").strip().split(","))
        if metadata.get("mode") != "lsfg":
            raise ValueError("expected a post-decode LSFG probe recording")
        rows = list(csv.DictReader(stream))
    if not rows:
        raise ValueError("empty recording")
    omitted = int(metadata.get("omitted", 0))
    offset = int(metadata.get("offset", 0))
    if not 0 <= offset <= omitted or (metadata.get("total") is not None and
                                     len(rows) + omitted != int(metadata["total"])):
        raise ValueError("incomplete recording")
    start = int(rows[0]["arrival_us"]) + round(warmup*1e6)
    end = None if duration is None else start + round(duration*1e6)
    selected = [r for r in rows if int(r["arrival_us"]) >= start and
                (end is None or int(r["arrival_us"]) < end)]
    return dict(metadata=metadata, **analyze(selected))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trace", type=Path)
    parser.add_argument("--warmup", type=float, default=0, help="seconds from first arrival")
    parser.add_argument("--duration", type=float, help="seconds to analyze")
    args = parser.parse_args()
    try:
        print(json.dumps(read(args.trace, args.warmup, args.duration), indent=2))
    except (OSError, ValueError, KeyError, TypeError, csv.Error) as exc:
        parser.error(str(exc))
