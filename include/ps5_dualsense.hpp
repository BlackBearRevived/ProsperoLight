/*
 * ps5-native-app-boilerplate - Native DualSense and multi-controller input.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace prosperolight::dualsense
{
constexpr unsigned MaxControllers = 4;
struct Touch
{
    uint16_t x, y;
    uint8_t id, reserved[3];
};
struct PadSample
{
    uint32_t buttons;
    uint8_t left_x, left_y, right_x, right_y, left_trigger, right_trigger;
    uint16_t padding;
    float orientation[4], acceleration[3], angular_velocity[3];
    uint8_t touch_count, touch_reserved[3];
    uint32_t touch_reserved2;
    Touch touches[2];
    int32_t connected;
    uint64_t timestamp_us;
    uint8_t extension[16], connected_count, remaining[15];
};
static_assert(sizeof(PadSample) == 120);
static_assert(offsetof(PadSample, acceleration) == 0x1c);
static_assert(offsetof(PadSample, angular_velocity) == 0x28);
static_assert(offsetof(PadSample, touches) == 0x3c);
static_assert(offsetof(PadSample, connected) == 0x4c);
static_assert(offsetof(PadSample, timestamp_us) == 0x50);
static_assert(offsetof(PadSample, connected_count) == 0x68);
// Keep the last analog reading for each consecutive button/contact state.
template <std::size_t N>
int OrderedPadStates(PadSample (&samples)[N], int count, PadSample *(&states)[N])
{
    if (count <= 0 || static_cast<std::size_t>(count) > N)
        return 0;
    for (int i = 0; i < count; ++i)
        states[i] = &samples[i];
    std::sort(states, states + count,
              [](const PadSample *a, const PadSample *b)
              {
                  if (a->timestamp_us == b->timestamp_us)
                      return a < b;
                  return a->timestamp_us < b->timestamp_us;
              });
    int kept = 0;
    for (int i = 0; i < count; ++i)
    {
        PadSample *sample = states[i];
        if (kept)
        {
            const PadSample &previous = *states[kept - 1];
            if (previous.buttons == sample->buttons && previous.connected == sample->connected &&
                previous.connected_count == sample->connected_count &&
                previous.touch_count == sample->touch_count &&
                (!sample->touch_count || previous.touches[0].id == sample->touches[0].id) &&
                (sample->touch_count < 2 || previous.touches[1].id == sample->touches[1].id))
            {
                states[kept - 1] = sample;
                continue;
            }
        }
        states[kept++] = sample;
    }
    return kept;
}

void Init(int32_t primary_user, int32_t primary_handle);
uint16_t ActiveMask();
struct Statistics
{
    uint32_t peak, arrivals, removals, open_errors, send_errors, scan_errors;
};
Statistics GetStatistics();
// Local shortcuts on secondary controllers, consumed by the stream owner.
constexpr unsigned ToggleStatistics = 1u, StopStream = 2u;
unsigned TakeLocalActions();
int RemoteShortcuts(uint32_t raw_buttons, int mapped_buttons);
void PrimarySample(const PadSample &sample, bool suppressed);
int SendPrimary(int buttons, uint8_t left_trigger, uint8_t right_trigger, int16_t left_x,
                int16_t left_y, int16_t right_x, int16_t right_y);
void Poll();
int Stop();
void Shutdown();
void Rumble(uint16_t controller, uint16_t low, uint16_t high);
void RumbleTriggers(uint16_t controller, uint16_t left, uint16_t right);
void MotionState(uint16_t controller, uint8_t type, uint16_t rate);
// Keeps the first controller's motion sensor on for gyro aiming (#180), whether
// or not the host asks for motion. What the host asks for is not affected.
void KeepMotionOn(bool on);
void Led(uint16_t controller, uint8_t red, uint8_t green, uint8_t blue);
void AdaptiveTriggers(uint16_t controller, uint8_t flags, uint8_t left_type, uint8_t right_type,
                      uint8_t *left, uint8_t *right);
void Haptics(uint16_t controller, uint32_t sequence, const uint8_t *pcm, uint16_t frames);
void Speaker(uint16_t controller, uint64_t owner, uint32_t generation, uint32_t sequence,
             uint64_t position, uint16_t flags, const uint8_t *pcm, uint16_t frames);
} // namespace prosperolight::dualsense
