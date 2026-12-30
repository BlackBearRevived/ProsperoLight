#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - two-picture timing bounds
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Estimate where A -> middle(A,B) -> B could retain both observed real flips.

The first refresh after A must be free, and B must be available in time.
Use the observed real flip brackets, never the time B was requested as a
substitute for its availability. This analysis is offline and optimistic.
"""
import argparse
import csv
import hashlib
import math
from pathlib import Path
import statistics
import sys

BUDGETS_US = (0, 250, 500, 1000, 1500, 2000, 4000)
FIELDS = ("frame", "measured_x100", "partial", "arrival_us", "ready_us",
          "real_after_us", "real_by_us", "real_vblank", "real_submit_us")


def bounds(a, b, refresh):
    """Return room at the early/late end of A's bracket or a rejection."""
    if b["frame"] != a["frame"] + 1 or a["partial"] or b["partial"]:
        return "discontinuous"
    if not all(11500 <= r["measured_x100"] <= 12500 for r in (a, b)):
        return "unverified"
    if not all(0 < r["arrival_us"] <= r["ready_us"] <= r["real_submit_us"]
               <= r["real_after_us"] <= r["real_by_us"] and r["real_vblank"]
               for r in (a, b)):
        return "missing"
    delta = b["real_vblank"] - a["real_vblank"]
    if delta <= 0:
        return "missing"
    if delta == 1:
        return "occupied"
    # First refresh after A. Allow just one midpoint regardless of gap.
    # Bracket at the nominal rate, rounding each endpoint outwards.
    low = a["real_after_us"] + 100_000_000 // refresh
    high = a["real_by_us"] + (100_000_000 + refresh - 1) // refresh
    return (low - b["ready_us"], high - b["ready_us"], high - b["arrival_us"], delta)


def history_room(a, b, refresh):
    """Slack for A-only forecasting, on a pair already admitted by bounds().

    Model post-submit analysis running concurrently with A's flip. Apply
    the scheduler's full contested-slot exclusion, without any pan releases.
    Then audit the next real arrival retrospectively. It is never an input
    to the client's decision. Passes are opportunities, not quality wins.
    """
    nominal = 100_000_000 // refresh
    measured = 100_000_000 // a["measured_x100"]
    longest = max(nominal, measured, 100_000_000 // 11988 + 1)
    floor = a["real_submit_us"] + nominal * 2 * 98 // 100
    if a["real_by_us"] + longest >= floor:
        return None
    deadline = min(a["real_after_us"] + min(nominal, measured),
                   a["arrival_us"] + 1_000_000 // 60)
    # Reserve the full draw + submit margin both for the regular opportunity
    # and the stricter retrospective check against the next packet arrival.
    cutoff = deadline - 2500
    if a["real_by_us"] >= cutoff:
        return None
    before_next = min(cutoff, b["arrival_us"] - 2500)
    return (cutoff - a["real_submit_us"],
            before_next - a["real_submit_us"] if before_next > a["real_by_us"] else 0)


def delay_cost(room, refresh, budget_us):
    """Whole refreshes of extra buffering needed by one optimistic midpoint.

    Keep picture readiness fixed. Delay both real displays together. Match
    the strict cutoff used by the zero-buffer check, even on an exact tie.
    This is a counterfactual comparison, never a pacing instruction.
    """
    if room > budget_us:
        return 0
    return 1 + ((budget_us - room) * refresh) // 100_000_000


def score(path, first=None, last=None):
    with path.open(encoding="utf-8", newline="") as f:
        meta = dict(t.split("=", 1) for t in next(f).strip("# \n\r").split(","))
        refresh = int(meta["selected_x100"])
        if not 11900 <= refresh <= 12100:
            raise ValueError("requires a fixed 120 Hz recording")
        rows = [{k: int(r[k]) for k in FIELDS} for r in csv.DictReader(f)
                if (first is None or int(r["frame"]) >= first)
                and (last is None or int(r["frame"]) <= last)]
    if len(rows) < 2:
        raise ValueError("empty trace window")
    checks = [bounds(a, b, refresh) for a, b in zip(rows, rows[1:])]
    rooms = [r for r in checks if isinstance(r, tuple)]
    history = [history_room(a, b, refresh) for a, b, r in zip(rows, rows[1:], checks)
               if isinstance(r, tuple)]
    usable = [r for r in history if r is not None]
    skip = {k: checks.count(k) for k in ("unverified", "discontinuous", "missing", "occupied")}
    assert sum(skip.values()) + len(rooms) == len(checks)
    stats = dict(file=path.name, sha256=hashlib.sha256(path.read_bytes()).hexdigest(),
                 mode=meta["mode"], source=meta["source"], hz_x100=refresh,
                 first=rows[0]["frame"], last=rows[-1]["frame"], pairs=len(checks), **skip,
                 spare=len(rooms), exact_two=sum(r[3] == 2 for r in rooms),
                 median_late_room_us=statistics.median(r[1] for r in rooms) if rooms else None)
    for budget in BUDGETS_US:
        delay = sorted(delay_cost(r[1], refresh, budget) for r in rooms)
        yield dict(**stats, budget_us=budget,
                   ready_with_one_refresh=sum(d <= 1 for d in delay),
                   ready_with_two_refreshes=sum(d <= 2 for d in delay),
                   delay_refreshes_p95=delay[math.ceil(.95 * len(delay))-1] if delay else None,
                   ready_early=sum(r[0] > budget for r in rooms),
                   ready_late=sum(r[1] > budget for r in rooms),
                   arrival_late=sum(r[2] > budget for r in rooms),
                   history_slack=sum(r[0] > budget for r in usable),
                   history_before_next=sum(r[1] > budget for r in usable),
                   two_ready_late=sum(r[3] == 2 and r[1] > budget for r in rooms))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("traces", nargs="+", type=Path)
    parser.add_argument("--first", type=int)
    parser.add_argument("--last", type=int)
    args = parser.parse_args()
    writer = None
    for path in args.traces:
        for row in score(path, args.first, args.last):
            if not writer:
                writer = csv.DictWriter(sys.stdout, row.keys())
                writer.writeheader()
            writer.writerow(row)


if __name__ == "__main__":
    main()
