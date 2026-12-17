/*
 * ps5-native-app-boilerplate - DualSense battery for the PC, through the battery helper.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * While a stream runs, a worker thread asks the battery helper (ps5-hid-service,
 * sent to the payload loader) for each pad's battery every 30 seconds. The
 * DualSense code tells it which HID device each slot holds and sends what it
 * reads to the PC. If the helper cannot be sent, stops answering or answers
 * nonsense, every pad goes back to an unknown battery and Settings shows the
 * helper as not working (battery_helper_state).
 */
#pragma once
#include "ps5_battery_report.hpp"
#include <cstdint>

namespace prosperolight::battery
{
constexpr unsigned PollSeconds = 30;

// Stream lifecycle. With `enabled` false nothing is started and every pad
// reports an unknown battery, as before the helper existed.
void Start(bool enabled, const char *helper_path);
void Stop();

// Pad lifecycle, from the DualSense code. `device_id` comes from
// scePadGetDeviceId and changes when a controller reconnects.
void Track(unsigned slot, uint32_t device_id);
void Forget(unsigned slot);
// The helper no longer knows the slot's device id: read it again and Track it.
bool Stale(unsigned slot);
// True and the slot's report when it differs from the one last taken, or
// always with `force` (once after each controller arrival).
bool Take(unsigned slot, Report &report, bool force);
// A reading from the helper has arrived for the slot.
bool Known(unsigned slot);
} // namespace prosperolight::battery
