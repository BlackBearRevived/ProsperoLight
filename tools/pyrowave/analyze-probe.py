#!/usr/bin/env python3
# ps5-native-app-boilerplate / ProsperoLight - issue #189 timing analysis.
# Copyright (C) 2026 ProsperoLight contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare control, hold, redraw, shadow and predict CSVs for one codec. Timings in microseconds."""
import argparse
import csv
import json
import math
from collections import Counter
from pathlib import Path


def distribution(values):
    values = sorted(values)
    if not values:
        return None
    return {f"p{p}": values[math.ceil(len(values) * p / 100) - 1] for p in (50, 95, 99)}


def packet_overlap(rows):
    """Only use Moonlight timestamps for receive-side intervals. Missing != zero."""
    fields = ("packet_tail_us", "prefix_last_us", "prefix_batches", "prefix_bytes",
              "prefix_applied")
    if not any(k in rows[0] for k in fields):
        return {}
    for r in rows:
        if not all(k in r and r[k] >= 0 for k in fields):
            raise ValueError(f"incomplete packet telemetry on frame {r['frame']}")
        tail, last, batches, size, applied = (r[k] for k in fields)
        if not ((not tail or 0 < r["receive_us"] <= tail <= r["enqueue_us"]) and
                bool(last) == bool(batches) == bool(size) and
                (not last or 0 < r["receive_us"] <= last <= (tail or r["enqueue_us"])) and
                batches <= 1024 and size <= 1024 * 1024 and applied in (0, 1) and
                (not applied or (tail and 0 < size < r["payload_bytes"] and
                                 r["reused_snapshot"] and not r["partial"]))):
            raise ValueError(f"invalid packet telemetry on frame {r['frame']}")
    timed = [r for r in rows if r["packet_tail_us"]]
    started = [r for r in rows if r["prefix_bytes"]]
    used = [r for r in rows if r["prefix_applied"]]
    return {"packet_overlap": {
        "tails": len(timed), "attempts": len(started), "applied": len(used),
        "receive_to_tail_us": distribution(r["packet_tail_us"] - r["receive_us"] for r in timed),
        "tail_to_enqueue_us": distribution(r["enqueue_us"] - r["packet_tail_us"] for r in timed),
        "idle_batches": distribution(r["prefix_batches"] for r in started),
        "last_idle_to_tail_us": distribution(r["packet_tail_us"] - r["prefix_last_us"]
                                               for r in used),
        "applied_percent": distribution(100 * r["prefix_bytes"] / r["payload_bytes"]
                                         for r in used),
    }}


def nv12_preparation(rows):
    """VideoDec2 is complete before this adapter sees the slot. No packet copy."""
    costs = ("acquire_us", "record_us", "submit_cost_us", "fence_us")
    for r in rows:
        if not (r["copied_us"] == r["decode_us"] == 0
                and 0 < r["arrival_us"] <= r["decoded_us"] <= r["dequeue_us"]
                <= r["before_acquire_us"] <= r["ready_us"] <= r["real_submit_us"]
                and all(r[k] >= 0 for k in (*costs, "unpack_gpu_us"))
                and sum(r[k] for k in costs) <= r["ready_us"] - r["before_acquire_us"] + 3):
            raise ValueError(f"invalid VideoDec2 telemetry on frame {r['frame']}")
    return {"nv12": {
        "frames": len(rows),
        **{k: distribution(r[k] for r in rows) for k in (*costs, "unpack_gpu_us", "real_gpu_us")},
        **{k: distribution(r[end] - r[start] for r in rows) for k, start, end in (
            ("arrival_to_decoded_us", "arrival_us", "decoded_us"),
            ("handoff_us", "decoded_us", "dequeue_us"),
            ("prepare_us", "dequeue_us", "ready_us"),
            ("ready_to_submit_us", "ready_us", "real_submit_us"))},
    }}


def preparation(rows):
    """r83 telemetry. The receiver and presenter clocks have different origins."""
    if rows[0].get("decoded_us"):
        return nv12_preparation(rows)
    names = ("entered_us", "copied_us", "before_acquire_us", "acquire_us", "record_us",
             "submit_cost_us", "fence_us", "payload_bytes", "reused_snapshot", "reused_decode")
    if not any(k in rows[0] for k in names):
        return {}
    for r in rows:
        if not (all(k in r and r[k] >= 0 for k in names) and
                r["enqueue_us"] <= r["entered_us"] <= r["callback_us"] and
                r["arrival_us"] <= r["copied_us"] <= r["dequeue_us"] <=
                r["before_acquire_us"] <= r["ready_us"] and
                0 < r["payload_bytes"] <= 16 * 1024 * 1024 and
                r["reused_snapshot"] in (0, 1) and r["reused_decode"] in (0, 1) and
                (not r["reused_snapshot"] or r["payload_bytes"] <= 1024 * 1024) and
                sum(r[k] for k in names[3:7]) <= r["ready_us"] - r["before_acquire_us"] + 3):
            raise ValueError(f"invalid preparation telemetry on frame {r['frame']}")

    def summary(group):
        return {
            "frames": len(group),
            "snapshot_reuse": sum(r["reused_snapshot"] for r in group),
            "decode_reuse": sum(r["reused_decode"] for r in group),
            **{k: distribution(r[k] for r in group)
               for k in (*names[3:8], "decode_us", "real_gpu_us")},
            **{k: distribution(r[end] - r[start] for r in group)
               for k, start, end in (
                   ("callback_dispatch_us", "enqueue_us", "entered_us"),
                   ("storage_us", "entered_us", "callback_us"),
                   ("copy_us", "arrival_us", "copied_us"),
                   ("handoff_us", "copied_us", "dequeue_us"),
                   ("before_presenter_us", "dequeue_us", "before_acquire_us"),
                   ("arrival_to_ready_us", "arrival_us", "ready_us"),
                   ("ready_to_submit_us", "ready_us", "real_submit_us"))},
        }

    return {**packet_overlap(rows), "preparation": {name: summary(group) for name, group in (
        ("all", rows), ("reusable", [r for r in rows if r["reused_decode"]]),
        ("ordinary", [r for r in rows if not r["reused_decode"]]),
        ("poll_limit", [r for r in rows if r.get("fine_polls") == 12])) if group}}


def diagnostics(rows, slots):
    """Separate clock domains and report evidence, including unknown stages."""
    def elapsed(r, start, end):
        if r.get(start) and r.get(end, 0) >= r[start]:
            return r[end] - r[start]
        return None

    def stages(r):
        target = r.get("target_us")
        wait = elapsed(r, "ready_us", "target_us")
        cap = r.get("source_cap_us")
        return {
            "host": r.get("host_us") or None,
            "assembly": elapsed(r, "receive_us", "enqueue_us"),
            "handoff": elapsed(r, "enqueue_us", "callback_us"),
            "queue": elapsed(r, "arrival_us", "dequeue_us"),
            "prepare": elapsed(r, "dequeue_us", "ready_us"),
            "decode_gpu": r.get("decode_us") or None,
            "unpack_gpu": r.get("unpack_gpu_us") or None,
            "planned_wait": wait,
            "beyond_source_cap": max(0, wait - cap) if wait is not None and cap is not None else None,
            "wake_late": max(0, r["real_submit_us"] - target) if target else None,
            "flip_upper": elapsed(r, "real_submit_us", "real_by_us"),
        }

    events = []
    samples = [stages(r) for r in rows]
    for a, b, evidence in zip(rows, rows[1:], samples[1:]):
        arrival = b["arrival_us"] - a["arrival_us"]
        prior = a["redraw_vblank"] if a["redraw_arg"] else a["real_vblank"]
        refreshes = (b["real_vblank"] - prior if prior and b["real_vblank"] > prior
                     and b["frame"] == a["frame"] + 1 else None)
        # At least 25 ms at 120 Hz, or longer than a normal 60 Hz interval.
        if arrival < 25000 and (refreshes is None or refreshes <= slots):
            continue
        first = b.get("receive_us", 0)
        events.append({
            "frame": b["frame"], "previous_frame": a["frame"], "arrival_gap_us": arrival,
            "pts_delta_us": b["pts_us"] - a["pts_us"] if b.get("pts_us") and a.get("pts_us") else None,
            "first_packet_gap_us": first - a["receive_us"] if first and a.get("receive_us") else None,
            "display_refreshes": refreshes, "previous_decision": a["decision"],
            "decision": b["decision"], "stages_us": evidence,
        })
    protected = [(a, b) for a, b in zip(rows, rows[1:])
                 if a["decision"] == "real-slot" and a["real_vblank"] and b["real_vblank"]
                 and b["frame"] == a["frame"] + 1]
    calibrated = [r for r in rows if r.get("calibrated")]
    forecasts = [(a, b) for a, b in zip(rows, rows[1:])
                 if a.get("forecast_submit_us") and b["frame"] == a["frame"] + 1]
    streak = longest = breaks = 0
    for r in rows:
        if r["redraw_arg"]:
            streak = 0
        else:
            breaks += streak == 0
            streak += 1
            longest = max(longest, streak)
    return {
        **preparation(rows),
        "forecast_count": len(forecasts),
        "forecast_abs_error_us": distribution(abs(b["real_submit_us"] - a["forecast_submit_us"])
                                              for a, b in forecasts),
        "forecast_releases": sum(r.get("forecast_release", 0) for r in rows),
        "forecast_on_time": sum(bool(r.get("forecast_release")) and r["redraw_arg"] != 0
                                and r["redraw_vblank"] == r["planned_extra"] for r in rows),
        "edge_risk_frames": sum(r.get("edge_risk", 0) for r in rows),
        "fine_polls": sum(r.get("fine_polls", 0) for r in rows),
        "fast_resumes": sum(r.get("fast_resume", 0) for r in rows),
        "fresh_resumes": sum(r.get("fresh_resume", 0) for r in rows),
        "sustained": sum(r.get("sustained", 0) for r in rows),
        "bound_releases": sum(r.get("bound_release", 0) for r in rows),
        "pair_recoveries": sum(r.get("pair_recovery", 0) for r in rows),
        "change_recoveries": sum(r.get("change_recovery", 0) for r in rows),
        "change_on_time": sum(bool(r.get("change_recovery")) and r["redraw_arg"] != 0
                              and r["real_vblank"] > 0
                              and r["redraw_vblank"] == r["real_vblank"] + 1 for r in rows),
        "cycle_draws": sum(r.get("cycle_draw", 0) for r in rows),
        "cycle_resumes": sum(r.get("cycle_resume", 0) for r in rows),
        "cycle_on_time": sum(bool(r.get("cycle_draw") or r.get("cycle_resume"))
                             and r["redraw_arg"] != 0 and r["real_vblank"] > 0
                             and r["redraw_vblank"] == r["real_vblank"] + 1 for r in rows),
        "pair_resumes": sum(r.get("pair_resume", 0) for r in rows),
        "pair_on_time": sum(bool(r.get("pair_recovery") or r.get("pair_resume"))
                            and r["redraw_arg"] != 0 and r["real_vblank"] > 0
                            and r["redraw_vblank"] == r["real_vblank"] + 1 for r in rows),
        "bound_on_time": sum(bool(r.get("bound_release")) and r.get("bound_slack_us", 0) > 0
                             and r["redraw_arg"] != 0 and r["real_vblank"] > 0
                             and r["redraw_vblank"] == r["real_vblank"] + 1 for r in rows),
        "sustained_on_time": sum(bool(r.get("sustained")) and r["redraw_arg"] != 0
                                 and r["real_vblank"] > 0 and r["redraw_vblank"] == r["real_vblank"] + 1
                                 for r in rows),
        "fresh_on_time": sum(bool(r.get("fresh_resume")) and r["redraw_arg"] != 0
                             and r["real_vblank"] > 0 and r["redraw_vblank"] == r["real_vblank"] + 1
                             for r in rows),
        "stabilization_gaps": sum(e["previous_decision"] == "stabilizing" and
                                  (e["display_refreshes"] or 0) >= 3 for e in events),
        "breaks": breaks,
        "longest_break": longest,
        "calibrated": len(calibrated),
        "caught_lead_us": distribution(r["caught_lead_us"] for r in calibrated),
        "missed_lead_us": distribution(r["missed_lead_us"] for r in calibrated),
        "margin_us": distribution(r["margin_us"] for r in calibrated),
        "released": sum(r.get("released", 0) for r in rows),
        "released_on_time": sum(bool(r.get("released")) and r["redraw_arg"] != 0
                                and r["redraw_vblank"] == r["planned_extra"] for r in rows),
        "protected_used": sum(b["real_vblank"] == a["real_vblank"] + 1 for a, b in protected),
        "protected_unused": sum(b["real_vblank"] > a["real_vblank"] + 1 for a, b in protected),
        "continuity": sum(r.get("continuity", 0) for r in rows),
        "pending": sum(r.get("pending_flip", 0) for r in rows),
        "phase_locked": sum(r.get("phase_locked", 0) for r in rows),
        "phase_width_us": distribution(r["phase_width_us"] for r in rows if r.get("phase_locked")),
        "late_real": sum(r.get("late_real", 0) for r in rows),
        "fallbacks": sum(r.get("fallback", 0) for r in rows),
        "fallbacks_on_time": sum(r.get("fallback", 0) and r["redraw_arg"] != 0
                                 and r["redraw_vblank"] == r["planned_extra"] for r in rows),
        "real_before_reservation": sum(a.get("reserved_real", 0) > b["real_vblank"]
                                       for a, b in zip(rows, rows[1:]) if b["real_vblank"]),
        "phase_trims": sum(r.get("phase_trim", 0) for r in rows),
        "normalized_pts": sum(r.get("normalized_pts", 0) for r in rows),
        "clock_confirmed": sum(r.get("clock_confirmed", 0) for r in rows),
        "timing_resumed": sum(r.get("timing_resumed", 0) for r in rows),
        "recovered": sum(r.get("recovered_flip", 0) for r in rows),
        "jitter_holds": sum(r.get("jitter_hold", 0) for r in rows),
        "jitter_resumed": sum(a.get("jitter_hold", 0) and
                              (b["decision"] == "shadow" or bool(b["redraw_arg"]))
                              for a, b in zip(rows, rows[1:])),
        "stages_us": {key: distribution(s[key] for s in samples if s[key] is not None)
                      for key in samples[0]},
        "events": events,
    }


FIELD_WINDOWS = ("original", "timing", "camera", "continuation", "cadence", "reclaimed")


def dense_field(r, limit=.25):
    n = r.get("spatial_matches", 0)
    valid = r.get("spatial_valid", 0)
    scale = 65536 * n
    return (n >= 192 and valid >= 192 and 3 * valid >= 2 * n and r.get("spatial_changed", 0) >= 207360
            and 0 <= r.get("spatial_occluded", -1) <= 10 * valid
            and 0 <= 40 * r.get("spatial_turns", -1) <= n and 0 <= 8 * r.get("spatial_slowing", -1) <= n
            and .9 * scale - 1 <= r.get("spatial_speed_q16", 0) <= 5 * scale + 1
            and abs(r.get("spatial_accel_q16", scale)) <= limit * scale + 1)


def steady_field(r, minimum):
    """Check the current measurement and the controller's consecutive-field count."""
    valid, matches = r.get("spatial_valid", 0), r.get("spatial_matches", 0)
    return (minimum <= r.get("local_steady", 0) <= 255 and dense_field(r)
            and 4 * valid >= 3 * matches and r["spatial_occluded"] <= 9 * valid
            and r.get("spatial_pinned", 0) >= 32 * valid and 16 * r["spatial_slowing"] <= matches
            and not r.get("local_tracking") and 0 < r.get("spatial_service_us", 0) < 4100
            and r["motion"] in ("local", "ambiguous") and not r["normalized_pts"]
            and not r["partial"] and not r["settling"] and r.get("decision") != "clock-hold")


def confirmed_rate(r):
    rate = r["measured_x100"]
    return (11900 <= rate <= 12100 or
            (11888 <= rate < 11900 and r.get("phase_locked") and r.get("local_locked")
             and 32 <= r.get("local_observations", 0) <= 255 and steady_field(r, 4)))


def steady_pair(r, prior):
    """Verify both local fields independently of the scheduler's eligibility bit."""
    for x, minimum in ((r, 4), (prior, 3)):
        if x is None:
            continue
        dt = x["interval_us"]
        if not (x["motion"] == "local" and 12500 <= x["arrival_interval_us"] <= 20834
                and (16655 <= dt <= 16678 or dt in (12500, 20833, 20834))
                and x["phase_locked"] and x.get("local_locked")
                and 32 <= x.get("local_observations", 0) <= 255 and 11888 <= x["measured_x100"] <= 12100
                and steady_field(x, minimum) and 16 <= x.get("local_moving", 0) <= 255
                and x["spatial_selected"] and not x.get("local_stalled") and not x.get("local_slow")):
            return False
    if not (r["real_vblank"] + 1 == r["planned_extra"] < r["reserved_real"]
            and r.get("decision") != "real-slot" and not r.get("released")
            and not r.get("local_uncertainty_us")):
        return False
    if not (14000 <= r["arrival_interval_us"] <= 19334 and
            r["spatial_checked_us"] + r["local_reserve_us"] < r["arrival_us"] + 14000):
        return False
    return True


def cadence_supported(r, prior=None):
    """A one-refresh catch-up or three-refresh delay needs two independently timed fields."""
    if not steady_pair(r, prior):
        return False
    late = r["late_real"]
    lead = r["real_after_us"] - r["real_submit_us"]
    if late:
        if not r.get("local_continuing") or lead < 1000 or r.get("local_prior_pending"):
            return False
    elif r.get("local_continuing") or (r["local_steady"] < 16 and not (
            r["local_steady"] >= 8 and lead >= 200 and (prior is None or prior.get("local_continuing")))):
        return False
    if prior is None:
        return True  # first row of a trimmed trace
    if not (prior["frame"] + 1 == r["frame"] and prior["real_by_us"] <= prior["spatial_checked_us"]
            < min(r["arrival_us"], prior["deadline_us"] - 4100)
            and r["local_steady"] == min(255, prior["local_steady"]+1)):
        return False
    if r.get("local_prior_pending") and not (
            not late and prior["real_submit_us"] < prior["real_after_us"] <= prior["real_by_us"]
            < r["real_submit_us"] == r["real_after_us"] < prior["real_after_us"] + 8329 <= r["real_by_us"]):
        return False
    if late:
        return prior.get("spatial_draw") == 1 and r["real_vblank"] == prior["real_vblank"] + 3
    return (prior["real_vblank"] + 1 == r["real_vblank"] == prior["reserved_real"]
            and prior["decision"] == "real-slot" and prior["spatial_status"] == "no-slot"
            and not prior["redraw_arg"] and prior["real_arg"] + 1 == r["real_arg"])


def slot_proven(rows, i, hz, ticks, slack, measured=None):
    """Rebuild the real-only upper bound. No later flip or extra supplies a timestamp."""
    if hz not in (11988, 12000) or not 1 <= ticks <= 16 or slack <= 0:
        return False
    r = rows[i]
    rate = r["measured_x100"] if measured is None else measured
    if not 11888 <= rate <= 12100:
        return False
    witness = r["real_vblank"] - ticks
    j = i
    while j and rows[j]["real_vblank"] > witness and i-j < ticks:
        j -= 1
    anchor = rows[j]
    if witness <= 0 or anchor["real_vblank"] != witness:
        return False
    high = anchor["real_by_us"]
    for k in range(j, i+1):
        x = rows[k]
        if (x["partial"] or not x["real_after_us"] or x["decision"] in ("deferred", "unobserved", "unverified")
                or not 0 <= x["real_by_us"]-x["real_after_us"] <= 750):
            return False
        if k > j:
            prev = rows[k-1]
            delta = x["real_vblank"] - prev["real_vblank"]
            if not 1 <= delta <= 3 or x["frame"] != prev["frame"]+1:
                return False
            high += delta*100000000//11988 + 1 + 3*delta
            if not x["real_after_us"] <= high < x["real_by_us"]:
                return False
    floor = r["real_submit_us"] + (100000000//hz)*2*98//100
    longest = max(100000000//rate, 100000000//11988+1)
    return (r["real_by_us"] + longest >= floor and
            high + 2*ticks >= anchor["real_by_us"] + ticks*8346 and
            high + 2*ticks + longest + 4 + 32 + slack == floor)


def reclaimed_supported(r, prior):
    if not (steady_pair(r, prior) and r.get("local_continuing") and not r.get("late_real")
            and not r.get("local_refined") and not r.get("local_prior_pending")
            and 1 <= r.get("local_slot_ticks", 0) <= 16 and r.get("local_slot_slack_us", 0) > 0
            and r["real_submit_us"]+1000 <= r["real_after_us"] <= r["real_by_us"]
            and r["real_by_us"]-r["real_after_us"] <= 400 and r["local_reserve_us"] == 4100
            and r["real_by_us"] <= r["spatial_checked_us"] <= r["redraw_start_us"]
            and r["redraw_start_us"] + 4100 < min(r["deadline_us"], r["arrival_us"]+14000)
            and r["reserved_real"] == r["real_vblank"]+2):
        return False
    if prior is None:
        return True  # row-only checks, full capture proof in spatial_stats
    return (prior["frame"]+1 == r["frame"] and prior["spatial_draw"] and prior.get("local_window") != 5
            and r["local_steady"] == min(255, prior["local_steady"]+1)
            and prior["real_by_us"] <= prior["spatial_checked_us"]
            < min(prior["deadline_us"]-4100, r["arrival_us"])
            and prior["real_arg"]+1 == prior["redraw_arg"] == r["real_arg"]-1
            and prior["real_vblank"]+1 == prior["redraw_vblank"] == prior["planned_extra"]
            == r["real_vblank"]-1 and prior["real_by_us"] <= prior["redraw_submit_us"]
            <= prior["redraw_after_us"] <= prior["redraw_by_us"] <= r["real_after_us"])


def field_window_supported(r, prior=None):
    """Check a submitted projection independently of its logged selection bit."""
    kind = r.get("local_window", 0)
    if not kind:
        return r["motion"] in ("local", "ambiguous")
    if kind == 4:
        return cadence_supported(r, prior)
    if kind == 5:
        return reclaimed_supported(r, prior)
    if kind not in (1, 2, 3) or r.get("settling") or r.get("released") or r.get("local_tracking"):
        return False
    if prior and (prior["frame"] + 1 != r["frame"] or prior["real_vblank"] + 2 != r["real_vblank"]):
        return False
    for x in (r, prior):
        if x is None:
            continue
        if x["partial"] or x["settling"] or (not x["phase_locked"] and not bounded_local(x)):
            return False
        dt, arrival = x["interval_us"], x["arrival_interval_us"]
        if not (16655 <= dt <= 16678 or dt in (12500, 20833, 20834)):
            return False
        if kind == 1:
            if x["motion"] != "local" or not dense_field(x) or not x["spatial_selected"]:
                return False
            if x["normalized_pts"]:
                if dt != 16667 or not 14000 <= arrival <= 19334:
                    return False
            elif not 10000 <= arrival <= 23334 or (not 12500 <= arrival <= 20834 and abs(dt-arrival) > 2500):
                return False
        elif x["normalized_pts"] or not 12500 <= arrival <= 20834:
            return False
    if kind == 1:
        return True
    follow = kind == 3
    if not (dense_field(r, .25 if follow else .30) and r["spatial_matches"] >= 200
            and r["spatial_valid"] >= 256 and 4 * r["spatial_valid"] >= 3 * r["spatial_matches"]
            and r["spatial_occluded"] <= 8 * r["spatial_valid"]):
        return False
    if follow:
        if not (r["local_continuing"] and 16 <= r["local_moving"] <= 255 and
                r["useful"] >= r["inliers"] >= 32 and 100 * r["inliers"] >= 32 * r["useful"]):
            return False
        if prior and (not prior["spatial_draw"] or not dense_field(prior) or not prior["spatial_service_us"]):
            return False
    elif not all(x["tested"] and x["useful"] >= x["inliers"] >= 64 and
                 100 * x["inliers"] >= 65 * x["useful"] for x in (r, prior) if x):
        return False
    # The trace rounds shifts to thousandths and errors to millionths.
    mean = r["spatial_speed_q16"] / (65536 * r["spatial_matches"])
    magnitude = math.hypot(r["dx_milli"], r["dy_milli"]) / 1000
    if not ((.7 if follow else .8) * magnitude - .002 <= mean <=
            (1.5 if follow else 1.2) * magnitude + .002):
        return False
    if r["motion"] == "arming":
        return follow and not r["tested"] and (not prior or prior["motion"] in ("local", "ambiguous"))
    if prior:
        x, y = prior["dx_milli"], prior["dy_milli"]
        a, b = r["dx_milli"], r["dy_milli"]
        norm = math.hypot(x, y)
        if (norm < 899 or x*a + y*b <= 0 or
                math.hypot(x-a, y-b) > (.30 if follow else .20) * norm + 2 or
                abs(x*b - y*a) > .1 * norm * math.hypot(a, b) + 2 * (norm + math.hypot(a, b))):
            return False
    return (r["motion"] in ("ready", "change") and r["tested"] and
            0 <= r["forecast_ppm"] <= min(75000, (.8 if follow else .85)*r["hold_ppm"] + 1))


def trusted_projection(r, prior=None):
    if r["partial"]:
        return False
    if r.get("regional_draw"):
        continuing = (prior and prior.get("regional_draw") and prior.get("redraw_arg")
                      and r["frame"] == prior["frame"] + 1 and not prior["partial"]
                      and prior["redraw_vblank"] == prior["real_vblank"] + 1
                      and r["real_vblank"] == prior["redraw_vblank"] + 1
                      and r["real_arg"] == prior["redraw_arg"] + 1)
        return (r.get("regional_opportunity") == 1
                and (5 if continuing else 8) <= r.get("regional_cells", 0) <= 24
                and r["motion"] in ("local", "ambiguous") and not r.get("normalized_pts")
                and 15500 <= r.get("interval_us", 0) <= 17834 and r.get("hold_ppm", 0) >= 4000
                and r.get("planned_extra") == r.get("real_vblank", 0) + 1 < r.get("reserved_real", 0))
    if r.get("spatial_draw"):
        return not r.get("local_tracking") and field_window_supported(r)
    if r["motion"] == "ready":
        return True
    # The pan controller has four explicit guarded recovery paths for a
    # measured change. Check their recorded support, not just the state.
    paths = {"gap_fill": (70, 55000, 80), "pair_recovery": (70, 60000, 82),
             "cycle_draw": (70, 60000, 82), "change_recovery": (75, 70000, 85)}
    active = [proof for name, proof in paths.items() if r.get(name)]
    if r["motion"] != "change" or len(active) != 1:
        return False
    support, limit, ratio = active[0]
    return bool(r.get("tested") and r.get("phase_locked") and not r.get("normalized_pts")
                and r.get("useful", 0) >= r.get("inliers", 0) >= 32
                and 100 * r["inliers"] >= support * r["useful"]
                and 0 <= r.get("forecast_ppm", -1) <= limit
                and 100 * r["forecast_ppm"] <= ratio * r.get("hold_ppm", 0)
                and r.get("hold_ppm", 0) > 0
                and r.get("planned_extra") == r.get("real_vblank", 0) + 1 < r.get("reserved_real", 0))


def bounded_local(r):
    return 4 <= r.get("local_observations", 0) <= 255 and 0 <= r.get("local_width_us", 751) <= 400


def local_uncertainty(r):
    if r["phase_locked"] or r.get("local_locked"):
        return 0
    return max(0, r["local_width_us"] - 200) if bounded_local(r) else None


def local_budget_supported(r, prior):
    """Independently audit a submitted draw. Old logs require the original full guard."""
    submit = r["real_submit_us"]
    lead = r["real_after_us"] - submit
    if "local_observations" not in r:
        return lead >= 1000 and r["redraw_start_us"] < r["deadline_us"] - 4100
    width = r.get("local_uncertainty_us", -1)
    reserve = 4100 + max(0, 1000-lead) + width
    if not (0 <= width <= 200 and (not width or r.get("local_refined"))
            and reserve == r.get("local_reserve_us")
            and r["spatial_checked_us"] <= r["redraw_start_us"] < r["deadline_us"] - reserve):
        return False
    caught = (r.get("local_window") == 4 and not r.get("late_real") and not width
              and not r.get("local_slow") and not r.get("local_stalled") and cadence_supported(r, prior))
    pending = lead > 0 or (lead == 0 and caught and r.get("local_prior_pending") == 1)
    if lead < 1000 and not (
            pending and bounded_local(r) and confirmed_rate(r)
            and not r["settling"] and not r["normalized_pts"] and not r["partial"]
            and r.get("decision") != "clock-hold" and 0 <= r["real_by_us"] - r["real_after_us"] <= 400
            and r["spatial_checked_us"] >= max(r["real_by_us"], submit+1000)):
        return False
    ready = r.get("local_ready_run", 0)
    continuing = r.get("local_continuing")
    slow, stalled = r.get("local_slow", -1), r.get("local_stalled", -1)
    if not (1 <= ready <= 255 and continuing in (0, 1) and 0 <= slow <= 8 and 0 <= stalled <= 48):
        return False
    if prior is not None:
        adjacent = prior["frame"] + 1 == r["frame"]
        # A reclaimed fill retains the no-slot policy history.
        published = prior["spatial_draw"] and prior.get("local_window") != 5
        armed = adjacent and (published or prior["spatial_status"] == "rearming")
        expected = min(255, prior.get("local_ready_run", 0) + 1) if armed else 1
        if ready != expected or continuing != int(adjacent and published):
            return False
    return (lead >= 1000 and not width) or bool(continuing) or caught or (
        not slow and not (stalled and width) and ready >= (5 if width else 2))


def local_timing_supported(r, prior):
    """Audit clock evidence without assuming a missing predecessor at a trace cut."""
    if "local_locked" not in r:
        return True
    if r["local_locked"] and not (r["real_vblank"] and 0 <= r["local_width_us"] <= 200):
        return False
    if "local_observations" in r:
        if not (0 <= r["local_observations"] <= 255 and 0 <= r["local_width_us"] <= 750
                and r["local_locked"] == int(bounded_local(r) and r["local_width_us"] <= 200)):
            return False
    receipt, counter = r["local_receipt"], r["local_counter"]
    lo, hi = r["local_edge_lo_us"], r["local_edge_hi_us"]
    if receipt or counter:
        if prior and prior.get("local_window") == 5:
            return False
        if receipt + counter != 1 or not 0 < lo <= hi <= r["real_by_us"] or hi-lo > 750:
            return False
        if prior and (prior["frame"] + 1 != r["frame"] or prior["real_vblank"] + 2 != r["real_vblank"]):
            return False
        if receipt and prior and not (
                prior["real_arg"] + 1 == prior["redraw_arg"] == r["real_arg"] - 1 and
                prior["real_vblank"] + 1 == prior["redraw_vblank"] == prior["planned_extra"] and
                prior["real_by_us"] <= prior["redraw_submit_us"] <= lo and
                (lo, hi) == (prior["redraw_after_us"], prior["redraw_by_us"]) and
                hi <= r["real_submit_us"]):
            return False
    elif lo or hi:
        return False
    uncertainty = r.get("local_uncertainty_us", 0)
    if not r["local_refined"]:
        return uncertainty == 0
    current = local_uncertainty(r)
    if current is None or not current <= uncertainty <= 200:
        return False
    if prior is not None:
        previous = local_uncertainty(prior)
        if previous is None or max(previous, current) != uncertainty:
            return False
    # Windows are measured before the current field is complete. Check
    # motion support separately, only for a submitted spatial draw.
    window = r.get("local_window", 0)
    compatible = (r["motion"] in ("local", "ambiguous") if not window else
                  r["motion"] == "local" if window == 1 else
                  window in (2, 3) and r["motion"] in ("ready", "change", "arming"))
    if not (r["spatial_opportunity"] and r["spatial_start_us"] and compatible
            and not r["partial"] and (window == 1 or not r["normalized_pts"])
            and not r["released"] and not r["settling"]
            and r["planned_extra"] == r["real_vblank"]+1 < r["reserved_real"]):
        return False
    return prior is None or (prior["frame"] + 1 == r["frame"] and not prior["partial"]
                             and not prior["settling"] and prior["real_vblank"] + 2 == r["real_vblank"]
                             and not (prior["phase_locked"] and r["phase_locked"]))


def spatial_stats(rows, history=None, hz=11988):
    """Separate worker service time, presenter observation and visible flips."""
    if "spatial_status" not in rows[0]:
        return None
    jobs = [r for r in rows if r["spatial_start_us"]]
    done = [r for r in jobs if r["spatial_service_us"]]
    draws = [r for r in rows if r["spatial_draw"]]
    observed = [r for r in draws if r["redraw_vblank"] and r["real_vblank"]]
    # Include interrupted results, missing flip observations and in-flight
    # arrivals. None of these is evidence of a successful display.
    following = [(a, b) for a, b in zip(rows, rows[1:]) if a["spatial_draw"]]
    contiguous = [(a, b) for a, b in following if b["frame"] == a["frame"]+1]
    measured = [(a, b) for a, b in contiguous if a["real_vblank"] and b["real_vblank"]]
    # Retain witnesses from warmup when the score begins mid-run.
    evidence = rows if history is None else history
    proofs = {r["frame"] for i, r in enumerate(evidence) if r.get("local_window") == 5
              and i and reclaimed_supported(r, evidence[i-1])
              and slot_proven(evidence, i, hz, r.get("local_slot_ticks", 0), r.get("local_slot_slack_us", 0))}
    invalid = [r["frame"] for i, r in enumerate(rows) if r["spatial_draw"] and not (
        (r.get("local_window") != 5 or r["frame"] in proofs)
        and r["spatial_status"] == "drawn" and r["spatial_selected"] and r["spatial_mapped"]
        and r["spatial_opportunity"] and field_window_supported(r, rows[i-1] if i else None)
        and local_budget_supported(r, rows[i-1] if i else None)
        and r["real_by_us"] and r["real_vblank"] and r["redraw_arg"] == r["real_arg"] + 1
        and r["real_submit_us"] <= r["spatial_start_us"] <= r["spatial_checked_us"]
        and r["spatial_checked_us"] <= r["redraw_start_us"]
        and r["planned_extra"] == r["real_vblank"] + 1 < r["reserved_real"]
        and r["redraw_start_us"] <= r["redraw_submit_us"] <= r["redraw_end_us"]
        and r["spatial_service_us"] and not r["partial"] and not r["released"]
        and not r.get("local_tracking") and local_timing_supported(r, rows[i-1] if i else None))]
    invalid.extend(r["frame"] for r in rows if r["spatial_status"] == "drawn" and not r["spatial_draw"])
    clock_errors = [r["frame"] for i, r in enumerate(rows)
                    if not local_timing_supported(r, rows[i-1] if i else None)]
    return {
        "states": dict(Counter(r["spatial_status"] for r in rows)),
        "reclaimed_verified": sum(r["frame"] in proofs for r in draws),
        "reclaimed_slack_us": distribution(r["local_slot_slack_us"] for r in draws if r["frame"] in proofs),
        "windows": {name: {
            "opportunities": sum(r["spatial_opportunity"] for r in rows if r.get("local_window", 0) == idx),
            "draws": sum(r.get("local_window", 0) == idx for r in draws),
            "on_time": sum(r.get("local_window", 0) == idx and r["redraw_vblank"] == r["real_vblank"] + 1
                           for r in observed),
        } for idx, name in enumerate(FIELD_WINDOWS)},
        "mapped": sum(r["spatial_mapped"] for r in rows),
        "started": len(jobs), "completed": len(done), "selected": sum(r["spatial_selected"] for r in rows),
        "recovered_late": sum(r["spatial_status"] == "stale" for r in done),
        "unobserved": len(jobs) - len(done),
        "opportunities": sum(r["spatial_opportunity"] for r in rows),
        "local_clock": {
            "invalid": clock_errors,
            "locked": sum(r.get("local_locked", 0) for r in rows),
            "counter_updates": sum(r.get("local_counter", 0) for r in rows),
            "observed_redraws": sum(r.get("local_receipt", 0) for r in rows),
            "refined_opportunities": sum(r.get("local_refined", 0) for r in rows),
            "refined_draws": sum(r.get("local_refined", 0) for r in draws),
            "short_draws": sum(r["real_after_us"] < r["real_submit_us"] + 1000 for r in draws),
            "wider_draws": sum(bool(r.get("local_uncertainty_us")) for r in draws),
            "reserve_us": distribution(r["local_reserve_us"] for r in draws if r.get("local_reserve_us")),
            "rearming": sum(r["spatial_status"] == "rearming" for r in rows),
            "tracking_jobs": sum(r.get("local_tracking", 0) for r in jobs),
        },
        "draws": len(draws), "observed": len(observed), "invalid": invalid,
        "next_vblank": sum(r["redraw_vblank"] == r["real_vblank"] + 1 for r in observed),
        "service_us": distribution(r["spatial_service_us"] for r in done),
        "start_after_submit_us": distribution(r["spatial_start_us"] - r["real_submit_us"] for r in jobs),
        "checked_after_start_us": distribution(r["spatial_checked_us"] - r["spatial_start_us"]
                                               for r in done if r["spatial_status"] != "stale"),
        "redraw_gpu_us": distribution(r["redraw_gpu_us"] for r in draws),
        "gpu_us_per_real": round(sum(r["redraw_gpu_us"] for r in draws) / len(rows), 2),
        "over_budget": sum(r["redraw_end_us"] >= r["deadline_us"] for r in draws),
        "arrival_during_draw": sum(a["redraw_start_us"] <= b["arrival_us"] < a["redraw_end_us"]
                                   for a, b in following),
        "next_real_pairs": len(measured),
        "long_next_real": sum(b["real_vblank"] > a["real_vblank"] + 2 for a, b in measured),
        "next_real_submit_us": distribution(b["real_submit_us"]-b["arrival_us"] for a, b in contiguous),
        "next_real_queue_us": distribution(b["dequeue_us"]-b["arrival_us"] for a, b in contiguous),
        "redraw_wall_us": distribution(r["redraw_end_us"] - r["redraw_start_us"] for r in draws),
    }


def observed_runs(rows):
    """Consecutive real -> extra -> real flips on three neighboring refreshes.

    Count only intervals closed by the following real picture. A missing
    receipt, a partial frame, an ID gap or an unverified rate ends a run.
    Use actual flip arguments, not a draw request or Shadow opportunity.
    """
    runs = []
    length = 0
    for a, b in zip(rows, rows[1:]):
        exact = (not a["partial"] and not b["partial"] and b["frame"] == a["frame"] + 1
                 and all(11500 <= r["measured_x100"] <= 12500 for r in (a, b))
                 and a["real_arg"] and 0 < a["real_by_us"] <= a["redraw_by_us"] <= b["real_by_us"]
                 and a["real_vblank"] and a["redraw_vblank"] == a["real_vblank"] + 1
                 and b["real_vblank"] == a["real_vblank"] + 2
                 and a["redraw_arg"] == a["real_arg"] + 1 and b["real_arg"] == a["real_arg"] + 2)
        if exact:
            length += 1
        elif length:
            runs.append(length)
            length = 0
    if length:
        runs.append(length)
    return dict(intervals=len(rows)-1, confirmed=sum(runs), runs=len(runs),
                longest=max(runs, default=0), isolated=runs.count(1),
                in_half_second_runs=sum(v for v in runs if v >= 30))


def read(path, warmup, duration=None):
    with path.open(encoding="utf-8", newline="") as stream:
        header = stream.readline().strip()
        if not header.startswith("# mode="):
            raise ValueError("expected a framegen probe CSV")
        meta = dict(item.split("=", 1) for item in header[2:].split(","))
        for key in ("mode", "selected_x100", "source", "output", "hdr", "chroma444", "omitted"):
            if not meta.get(key):
                raise ValueError(f"missing metadata {key}")
        rows = [{k: v if k in ("decision", "motion", "spatial_status") else int(v) for k, v in row.items()}
                for row in csv.DictReader(stream)]
    if not rows:
        raise ValueError("no submitted pictures")
    codec = meta.get("codec", "pyrowave")
    if codec not in ("h264", "hevc", "pyrowave"):
        raise ValueError("unsupported probe codec")
    native = codec != "pyrowave"
    if any(bool(r.get("decoded_us")) != native for r in rows):
        raise ValueError("decoded surface timestamps disagree with codec")
    for r in rows:
        if "regional_cells" in r and not (
                0 <= r["regional_cells"] <= 24 and r["regional_opportunity"] in (0, 1)
                and r["regional_draw"] in (0, 1)
                and (not r["regional_draw"] or (r["redraw_arg"] and meta["mode"] == "predict"))):
            raise ValueError(f"invalid regional telemetry on frame {r['frame']}")
    start_us = rows[0]["arrival_us"]
    cutoff = start_us + warmup * 1e6
    end = cutoff + duration * 1e6 if duration is not None else math.inf
    history = rows
    rows = [r for r in history if cutoff <= r["arrival_us"] < end]
    if not rows:
        raise ValueError("no pictures within the requested time window")
    if any(a["arrival_us"] > b["arrival_us"] for a, b in zip(rows, rows[1:])):
        raise ValueError("arrival clock moved backwards")

    mode = meta["mode"]
    slots = {"control": 1, "hold": 2, "redraw": 2, "shadow": 2, "predict": 2}[mode]
    elapsed_us = rows[-1]["arrival_us"] - rows[0]["arrival_us"]
    real_rate = (len(rows) - 1) * 1e6 / elapsed_us if elapsed_us else 0
    missing = sum(max(0, b["frame"] - a["frame"] - 1) for a, b in zip(rows, rows[1:]))
    confirmed = [r for r in rows if r["real_by_us"]]
    draws = [r for r in rows if r["redraw_arg"]]
    observed = [r for r in draws if r["redraw_vblank"] and r["real_vblank"]]
    on_time = sum(r["redraw_vblank"] == r["real_vblank"] + 1 for r in observed)
    pairs = [(a, b) for a, b in zip(rows, rows[1:]) if b["frame"] == a["frame"] + 1
             and a["real_vblank"] and b["real_vblank"]]
    intervals = [b["real_vblank"] - a["real_vblank"] for a, b in pairs]
    decisions = Counter(r["decision"] for r in rows)
    analyzing = mode in ("shadow", "predict")
    attempts = [r for r in rows if r.get("analysis_submit_us")]
    analyzed = [r for r in attempts if r["analysis_observed_us"]]
    scored = [r for r in analyzed if r["tested"]]
    ready = [r for r in analyzed if r["motion"] == "ready"]
    hold_error = sum(r["hold_ppm"] for r in scored)
    forecast_error = sum(r["forecast_ppm"] for r in scored)
    analysis_gpu = sum(r["history_gpu_us"] + r["search_gpu_us"] for r in analyzed)
    measured = [r["measured_x100"] for r in rows]
    low, high = 5750 * slots, 6250 * slots
    warnings = []
    spatial = spatial_stats(rows, history, int(meta["selected_x100"]))
    if spatial and spatial["invalid"]:
        warnings.append("Invalid spatial admission. Check owner, timing and slot evidence.")
    if spatial and spatial["local_clock"]["invalid"]:
        warnings.append("Inconsistent local timing evidence. Check the refresh observations and prior flip.")
    if spatial and mode == "predict" and not spatial["started"]:
        warnings.append("Spatial worker inactive. Check the profile and setup log.")
    if spatial and spatial["draws"]:
        if spatial["over_budget"]:
            warnings.append("A local redraw finished after its deadline.")
        if spatial["observed"] < .95 * spatial["draws"]:
            warnings.append("Below 95% local flip coverage. Local timing may be biased.")
    if not low <= int(meta["selected_x100"]) <= high or any(not low <= hz <= high for hz in measured):
        warnings.append("Unverified refresh or fallback. Exclude this run from comparisons.")
    if duration is not None and elapsed_us + 2 * 1e6 / 60 < duration * 1e6:
        warnings.append("Incomplete measurement window. Check run length and warmup.")
    if not 57 <= real_rate <= 63 or missing > 0.01 * (missing + len(rows)):
        warnings.append("Unsteady 60 FPS source or missing submissions. Check source IDs and drops.")
    if len(confirmed) < 0.95 * len(rows):
        warnings.append("Below 95% real flip coverage. Latency percentiles can be biased.")
    if len(pairs) < 0.95 * (len(rows) - 1):
        warnings.append("Below 95% real vblank pair coverage. Interval counts can be biased.")
    if mode == "redraw" and not draws:
        warnings.append("No redraw submissions.")
    if draws and len(observed) < 0.95 * len(draws):
        warnings.append("Below 95% redraw vblank coverage. Check the polling intervals.")
    if mode == "redraw" and draws and on_time < 0.8 * len(rows):
        warnings.append("Below 80% on-time redraw coverage. Check skipped and late draws.")
    if analyzing and not analyzed:
        warnings.append("No completed motion analysis. Check refresh, logs and GPU setup.")
    if len(attempts) != len(analyzed):
        warnings.append("Incomplete analysis timestamps. Mean GPU cost is a lower bound.")
    if mode == "shadow" and draws:
        warnings.append("Unexpected draw in shadow mode.")
    if any(r.get("reserved_real") and (r["planned_extra"] != r["real_vblank"] + 1
                                      or r["planned_extra"] >= r["reserved_real"]) for r in draws):
        warnings.append("An extra picture violated the real slot reservation.")
    if any(a.get("reserved_real", 0) > b["real_vblank"] for a, b in pairs):
        warnings.append("A real picture beat its predicted reservation. Check clock confidence.")
    if mode == "predict":
        if not draws:
            warnings.append("No projections. Try a steady textured pan and check motion states.")
        if any(not trusted_projection(r, history[i-1] if i else None)
               for i, r in enumerate(history)
               if cutoff <= r["arrival_us"] < end and r["redraw_arg"]):
            warnings.append("Projection without trusted motion or on incomplete input.")
        if on_time < len(observed):
            warnings.append("A prediction missed the next vblank. Inspect real frame intervals.")
    return {
        "file": path.name, "start_us": start_us, "metadata": meta,
        "real": len(rows), "confirmed": len(confirmed),
        "decisions": dict(decisions), "measured_x100": distribution(measured),
        "diagnostics": diagnostics(rows, slots),
        "spatial": spatial,
        "observed_runs": observed_runs(rows) if "regional_cells" in rows[0] and mode in ("predict", "redraw") else None,
        "regional": {
            "opportunities": sum(r["regional_opportunity"] for r in rows),
            "shadow_admitted": sum(r["regional_opportunity"] and r["decision"] == "shadow" for r in rows),
            "draws": sum(r["regional_draw"] for r in rows),
            "supported_cells": distribution(r["regional_cells"] for r in rows if r["regional_draw"]),
        } if "regional_cells" in rows[0] else None,
        "seconds": round(elapsed_us / 1e6, 3), "real_fps": round(real_rate, 2),
        "missing_source_ids": missing,
        "real_pairs": len(pairs), "long_real_intervals": sum(d > slots for d in intervals),
        "short_real_intervals": sum(d < slots for d in intervals),
        "redraws": len(draws), "observed_redraws": len(observed),
        "next_vblank": on_time, "on_time_percent": round(100 * on_time / len(rows), 2),
        "over_budget": sum(r["redraw_end_us"] >= r["deadline_us"] for r in draws),
        "arrival_during_draw": sum(a["redraw_start_us"] <= b["arrival_us"] < a["redraw_end_us"]
                                   for a, b in zip(rows, rows[1:]) if a["redraw_arg"]),
        "optional_gpu_us_per_picture": round((analysis_gpu + sum(
            r["redraw_gpu_us"] for r in rows)) / len(rows), 1),
        "mean_gpu_us_per_picture": round((analysis_gpu + sum(
            r["real_gpu_us"] + r["redraw_gpu_us"] for r in rows)) / len(rows), 1),
        "motion": {
            "states": dict(Counter(r["motion"] for r in rows)),
            "attempted": len(attempts), "completed": len(analyzed),
            "accepted": len(ready), "tested": len(scored),
            "filtered": sum(r.get("filtered", 0) for r in rows),
            "adaptive": sum(r.get("adaptive", 0) for r in rows),
            "soft_holds": decisions["soft-hold"],
            "resumed": sum(a["decision"] == "soft-hold" and
                           (b["decision"] == "shadow" or bool(b["redraw_arg"])) for a, b in pairs),
            "accepted_percent": round(100 * len(ready) / len(rows), 2),
            "partial": sum(r["partial"] for r in rows),
            "analysis_gpu_per_real_us": round(analysis_gpu / len(rows), 1),
            "forecast_vs_hold_mae_ratio": round(forecast_error / hold_error, 4) if hold_error else None,
            "forecast_wins": sum(r["forecast_ppm"] < r["hold_ppm"] for r in scored),
        } if analyzing else None,
        "timings_us": {
            "queue": distribution(r["dequeue_us"] - r["arrival_us"] for r in rows),
            "prepare": distribution(r["ready_us"] - r["dequeue_us"] for r in rows),
            "pacing": distribution(r["real_submit_us"] - r["ready_us"] for r in rows),
            "arrival_to_submit": distribution(r["real_submit_us"] - r["arrival_us"] for r in rows),
            "arrival_to_flip_lower": distribution(r["real_after_us"] - r["arrival_us"] for r in confirmed),
            "arrival_to_flip_upper": distribution(r["real_by_us"] - r["arrival_us"] for r in confirmed),
            "poll_width": distribution(r["real_by_us"] - r["real_after_us"] for r in confirmed),
            "real_gpu": distribution(r["real_gpu_us"] for r in rows),
            "real_render": distribution(r["real_render_us"] for r in rows),
            "analysis_submit": distribution(r["analysis_submit_us"] - r["analysis_start_us"]
                                            for r in attempts),
            "history_gpu": distribution(r["history_gpu_us"] for r in analyzed),
            "search_gpu": distribution(r["search_gpu_us"] for r in analyzed if r["interval_us"]),
            "analysis_gpu": distribution(r["history_gpu_us"] + r["search_gpu_us"] for r in analyzed),
            "fit": distribution(r["fit_us"] for r in analyzed if r["interval_us"]),
            "redraw_gpu": distribution(r["redraw_gpu_us"] for r in draws),
            "redraw_render": distribution(r["redraw_render_us"] for r in draws),
            "redraw_wall": distribution(r["redraw_end_us"] - r["redraw_start_us"] for r in draws),
        },
        "warnings": warnings,
    }


def compare(runs):
    # Only compare a single matched pair. Never silently pool different sessions.
    for before, after in (("control", "hold"), ("hold", "redraw"), ("hold", "shadow"),
                          ("shadow", "predict")):
        baseline = [r for r in runs if r["metadata"]["mode"] == before]
        candidate = [r for r in runs if r["metadata"]["mode"] == after]
        if len(baseline) != 1 or len(candidate) != 1:
            continue
        a, b = baseline[0], candidate[0]
        if (a["warnings"] or b["warnings"]
                or a["metadata"].get("codec", "pyrowave") != b["metadata"].get("codec", "pyrowave")):
            continue
        x, y = a["timings_us"], b["timings_us"]
        # The difference of the two upper bounds alone is not a bound on
        # the change. Subtract opposite endpoints for the observed subset.
        b["change"] = {
            "from": before,
            "mean_gpu_us_per_picture": round(b["mean_gpu_us_per_picture"] -
                                             a["mean_gpu_us_per_picture"], 1),
            "p95_submit_us": y["arrival_to_submit"]["p95"] - x["arrival_to_submit"]["p95"],
            "p95_flip_min_us": y["arrival_to_flip_lower"]["p95"] - x["arrival_to_flip_upper"]["p95"],
            "p95_flip_max_us": y["arrival_to_flip_upper"]["p95"] - x["arrival_to_flip_lower"]["p95"],
        }


def show(run):
    m = run["metadata"]
    print(f'\n{run["file"]}   {m["source"]} -> {m["output"]}   '
          f'{run["seconds"]:.2f} s   {run["real_fps"]:.2f} real FPS   '
          f'median {run["measured_x100"]["p50"] / 100:.2f} Hz   omitted {m["omitted"]}')
    print(f'Real flips observed {run["confirmed"]}/{run["real"]}, '
          f'missing source IDs {run["missing_source_ids"]}, long/short intervals '
          f'{run["long_real_intervals"]}/{run["short_real_intervals"]} in {run["real_pairs"]} pairs')
    print("Decisions", run["decisions"])
    if run["diagnostics"].get("nv12"):
        print("VideoDec2 timing (us)", run["diagnostics"]["nv12"])
    if run.get("regional"):
        print("Regional motion", run["regional"])
    if run.get("observed_runs"):
        print("Confirmed consecutive real / extra / real intervals", run["observed_runs"])
    if run.get("spatial") and run["metadata"]["mode"] == "predict":
        s = run["spatial"]
        print("Spatial status", s["states"])
        for name, window in s["windows"].items():
            if window["opportunities"]:
                print(f'  {name} {window["on_time"]} on time / {window["draws"]} draws / '
                      f'{window["opportunities"]} opportunities')
        if s["windows"]["reclaimed"]["draws"]:
            print(f'Verified reclaimed slots {s["reclaimed_verified"]}, '
                  f'margin after guard (us) {s["reclaimed_slack_us"]}')
        print(f'Worker service (us) {s["service_us"]}, draws {s["draws"]}, '
              f'next refresh {s["next_vblank"]}/{s["observed"]} observed, '
              f'invalid {len(s["invalid"])}')
        print(f'Local late draws {s["over_budget"]}, arrivals during a draw {s["arrival_during_draw"]}, '
              f'long next real intervals {s["long_next_real"]}/{s["next_real_pairs"]}, '
              f'unobserved jobs {s["unobserved"]}')
        print(f'Optional GPU per real picture {run["optional_gpu_us_per_picture"]} us, '
              f'including {s["gpu_us_per_real"]} us in local draws')
    diag = run["diagnostics"]
    if diag["forecast_count"]:
        print(f'At risk {diag["edge_risk_frames"]}, fine polls {diag["fine_polls"]}, '
              f'forecast absolute error us {diag["forecast_abs_error_us"]}, '
              f'releases on time {diag["forecast_on_time"]}/{diag["forecast_releases"]}, '
              f'fast resumes {diag["fast_resumes"]}')
    if diag["calibrated"] or diag["continuity"] or diag["released"]:
        print(f'Cutoff calibrated {diag["calibrated"]} frames, padding us {diag["margin_us"]}, '
              f'protected used/unused {diag["protected_used"]}/{diag["protected_unused"]}, '
              f'released {diag["released"]}, confirmed on time {diag["released_on_time"]}, '
              f'continuity resumes {diag["continuity"]}')
    if diag["phase_locked"]:
        print(f'Locked {diag["phase_locked"]} frames, late real {diag["late_real"]}, '
              f'fallbacks {diag["fallbacks"]}, confirmed on time {diag["fallbacks_on_time"]}, '
              f'earlier than reserved {diag["real_before_reservation"]}')
    if diag["phase_trims"] or diag["normalized_pts"] or diag["timing_resumed"]:
        print(f'Phase trims {diag["phase_trims"]}, normalized intervals {diag["normalized_pts"]}, '
              f'confirmed {diag["clock_confirmed"]}, timing resumes {diag["timing_resumed"]}')
    print(f'Delayed confirmations {diag["recovered"]} recovered, {diag["pending"]} pending at draw, '
          f'jitter holds {diag["jitter_holds"]}, immediate resumes {diag["jitter_resumed"]}')
    if diag["change_recoveries"]:
        print(f'Consecutive changes {diag["change_recoveries"]}, '
              f'confirmed next refresh {diag["change_on_time"]}')
    if diag["cycle_draws"] or diag["cycle_resumes"]:
        print(f'Repeated speed changes {diag["cycle_draws"]}, resumes {diag["cycle_resumes"]}, '
              f'confirmed next refresh {diag["cycle_on_time"]}')
    if diag["pair_recoveries"] or diag["pair_resumes"]:
        print(f'Paired displacements {diag["pair_recoveries"]}, resumes {diag["pair_resumes"]}, '
              f'confirmed next refresh {diag["pair_on_time"]}')
    if diag["bound_releases"]:
        print(f'Tightened reservations {diag["bound_releases"]}, confirmed next refresh '
              f'{diag["bound_on_time"]}')
    if diag["sustained"]:
        print(f'Run extensions {diag["sustained"]}, confirmed next refresh '
              f'{diag["sustained_on_time"]}')
    if diag["fresh_resumes"] or diag["stabilization_gaps"]:
        print(f'Fresh motion resumes {diag["fresh_resumes"]}, confirmed next refresh '
              f'{diag["fresh_on_time"]}, long stabilization gaps {diag["stabilization_gaps"]}')
    events = diag["events"]
    if events:
        worst = max(events, key=lambda e: (e["display_refreshes"] or 0, e["arrival_gap_us"]))
        print(f'{len(events)} timing events, largest observed display gap or arrival gap: {worst}')
    if run["redraws"]:
        print(f'Redraws on next vblank {run["next_vblank"]}/{run["observed_redraws"]} observed '
              f'({run["on_time_percent"]:.2f}% of all real pictures), '
              f'over budget {run["over_budget"]}, new arrivals during draw {run["arrival_during_draw"]}')
    if run["motion"]:
        motion = run["motion"]
        print("Motion states", motion["states"])
        if motion["filtered"] or motion["soft_holds"]:
            print(f'Filtered {motion["filtered"]}, adaptive {motion["adaptive"]}, '
                  f'immediate recoveries {motion["resumed"]}/{motion["soft_holds"]} soft holds')
        print(f'Analyses {motion["completed"]}/{motion["attempted"]}, accepted {motion["accepted"]} '
              f'({motion["accepted_percent"]}% of real), incomplete pictures {motion["partial"]}')
        print(f'One-step forecast beat hold on {motion["forecast_wins"]}/{motion["tested"]} pairs, '
              f'MAE ratio {motion["forecast_vs_hold_mae_ratio"]} (lower is better)')
    print(f'Mean GPU per real picture including analysis and redraws {run["mean_gpu_us_per_picture"]} us')
    print(f'{"Microseconds":25} {"p50":>8} {"p95":>8} {"p99":>8}')
    for key, data in run["timings_us"].items():
        if data:
            print(f'{key:25} {data["p50"]:8} {data["p95"]:8} {data["p99"]:8}')
    for warning in run["warnings"]:
        print("WARNING", warning)
    if "change" in run:
        diff = run["change"]
        print(f'Change vs {diff["from"]} (us)   mean GPU {diff["mean_gpu_us_per_picture"]:+.1f}   '
              f'p95 submit {diff["p95_submit_us"]:+d}   observed p95 flip range '
              f'[{diff["p95_flip_min_us"]:+d}, {diff["p95_flip_max_us"]:+d}]')


def repeatability(runs):
    """Compare separate starts without pooling away a bad session."""
    if len(runs) < 2 or any(r["metadata"]["mode"] != "predict" for r in runs):
        raise ValueError("Need at least two Predict traces")
    if len({r["metadata"].get("codec", "pyrowave") for r in runs}) != 1:
        raise ValueError("Mismatched codecs")
    if len({r["start_us"] for r in runs}) != len(runs):
        raise ValueError("Duplicate Predict session")
    if len({r["metadata"]["selected_x100"] for r in runs}) != 1:
        raise ValueError("Mismatched refresh rates")
    results = []
    for r in runs:
        if r["warnings"] or int(r["metadata"].get("offset", 0)):
            raise ValueError(f'{r["file"]} has incomplete or mismatched evidence: {r["warnings"]}')
        t, diag = r["timings_us"], r["diagnostics"]
        results.append(dict(file=r["file"], coverage_pct=r["on_time_percent"],
                            breaks=diag["breaks"], longest_break=diag["longest_break"],
                            real_long=r["long_real_intervals"], missing_pairs=r["real"]-1-r["real_pairs"],
                            p95_lower_us=t["arrival_to_flip_lower"]["p95"],
                            p95_upper_us=t["arrival_to_flip_upper"]["p95"],
                            missed_deadlines=r["over_budget"], overlaps=r["arrival_during_draw"],
                            forecast_releases=diag["forecast_on_time"], fast_resumes=diag["fast_resumes"]))
    values = [r["coverage_pct"] for r in results]
    return dict(starts=results, worst_pct=min(values), best_pct=max(values),
                spread_pp=round(max(values)-min(values), 2), mean_pct=round(sum(values)/len(values), 2),
                worst_p95_upper_us=max(r["p95_upper_us"] for r in results),
                all_at_least_95_pct=all(100*r["next_vblank"] >= 95*r["real"] for r in runs))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="+", type=Path, help="CSV files or a directory of probe runs")
    parser.add_argument("--warmup", type=float, help="seconds to exclude (3, or 16 for repeatability)")
    parser.add_argument("--duration", type=float, help="seconds to include after warmup (default all)")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--repeatability", action="store_true",
                        help="Compare independent Predict starts, defaulting to seconds 16–60")
    parser.add_argument("--codec", choices=("h264", "hevc", "pyrowave"), default="pyrowave",
                        help="codec to discover in a directory (default pyrowave)")
    args = parser.parse_args()
    if args.warmup is None:
        args.warmup = 16 if args.repeatability else 3
    if args.repeatability and args.duration is None:
        args.duration = 44
    if args.warmup < 0 or not math.isfinite(args.warmup):
        parser.error("warmup must be finite and nonnegative")
    if args.duration is not None and (args.duration <= 0 or not math.isfinite(args.duration)):
        parser.error("duration must be finite and positive")
    runs = []
    for path in args.paths:
        # The LSFG extra precedes its real picture. Its order and timing
        # invariants are checked separately by analyze-lsfg.py.
        files = (sorted(p for p in path.glob(f"{args.codec}-probe-*.csv")
                        if not p.name.endswith("-lsfg.csv")) if path.is_dir() else [path])
        if args.repeatability and path.is_dir():
            files = [path / f"{args.codec}-{part}-predict.csv" for part in ("older", "previous", "probe")]
        for file in files:
            if file.name.endswith("-lsfg.csv"):
                parser.error("use analyze-lsfg.py for midpoint-before-real recordings")
            try:
                runs.append(read(file, args.warmup, args.duration))
            except (OSError, KeyError, ValueError, TypeError, csv.Error) as exc:
                parser.error(f"{file}: {exc}")
    if not runs:
        parser.error(f"no {args.codec}-probe-*.csv files found")
    profiles = {(r["metadata"].get("codec", "pyrowave"),
                 *(r["metadata"][k] for k in ("source", "output", "hdr", "chroma444")))
                for r in runs}
    if len(profiles) > 1:
        for r in runs:
            r["warnings"].append("Mismatched stream or output formats across these runs.")
    if args.repeatability:
        try:
            result = repeatability(runs)
        except ValueError as exc:
            parser.error(str(exc))
        if args.json:
            print(json.dumps(result, indent=2))
        else:
            for row in result["starts"]:
                print(f'{row["file"]}  {row["coverage_pct"]:.2f}%  {row["breaks"]} breaks  '
                      f'longest {row["longest_break"]} pictures  '
                      f'p95 flip {row["p95_lower_us"]}–{row["p95_upper_us"]} us  '
                      f'unknown pairs {row["missing_pairs"]}')
            print(f'Worst {result["worst_pct"]}%, spread {result["spread_pp"]} points, '
                  f'all starts at least 95%: {result["all_at_least_95_pct"]}')
        return
    compare(runs)
    if args.json:
        print(json.dumps(runs, indent=2))
    else:
        for run in runs:
            show(run)
        print("\nFlip bounds use CPU observations of VideoOut. Input-to-photon timing requires an external measurement.")


if __name__ == "__main__":
    main()
