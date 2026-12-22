/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_GYRO_MOUSE_HPP
#define MOONLIGHT_GYRO_MOUSE_HPP

#include <cmath>
#include <math.h>
#include <stdint.h>

/* Gyro aiming (#180): turning the controller moves the PC's mouse.
 *
 * The tracker integrates every pad sample over the pad's own timestamps, so
 * the same turn moves the mouse the same distance at any polling rate. It
 * takes, in this order:
 *
 *   bias        the gyro's reading at rest, measured whenever the pad lies still
 *   smoothing   for slow turns only; a fast turn passes through untouched
 *   deadzone    hand tremor and what is left of the bias, eased in so that a
 *               slow turn starts without a step
 *
 * Rates are in degrees per second, right-handed as the pad reports them: yaw is
 * positive to the left and pitch is positive upwards. The tracker is pure: the
 * stream loop feeds it samples and sends what Take returns. */

namespace prosperolight::gyro_mouse
{
enum Mode : uint8_t
{
    ModeOff,
    ModeWhileL2,
    ModeAlways,
    ModeCount,
};

/* Sensitivity steps, in percent; the default is 100. */
inline constexpr uint16_t kSensitivities[] = {25, 50, 75, 100, 125, 150, 200, 300, 400};
constexpr uint8_t kSensitivityCount =
    (uint8_t)(sizeof(kSensitivities) / sizeof(kSensitivities[0]));
constexpr uint8_t kSensitivityDefault = 3;

constexpr float kCountsPerDegree = 20.0f; // mouse counts for one degree at 100%
constexpr float kDegreesPerRadian = 57.2957795131f;
constexpr uint8_t kTriggerPress = 30;   // L2 travel (of 255) that turns gyro aiming on
constexpr uint8_t kTriggerRelease = 15; // and the travel below which it is off again
constexpr uint64_t kGapUs = 50000;      // a longer silence is not integrated
constexpr float kDeadzone = 0.3f;       // no movement below this rate
constexpr float kDeadzoneFull = 1.5f;   // full movement from this rate
constexpr float kSmoothBelow = 2.5f;    // fully smoothed up to this rate
constexpr float kSmoothNone = 5.0f;     // not smoothed from this rate
constexpr float kSmoothTimeUs = 40000.0f;
constexpr uint64_t kRestWindowUs = 1000000; // how long the pad lies still
constexpr uint32_t kRestSamples = 50;       // readings a rest window needs
constexpr float kRestSpread = 1.0f;         // the rate varies less than this at rest
constexpr float kRestBiasMax = 3.0f;        // a steady rate above this is a turn

/* L2 as an on/off button, with a gap between press and release so that a
 * trigger resting at the threshold does not flicker. */
constexpr bool TriggerHeld(bool held, uint8_t travel)
{
    return travel >= (held ? kTriggerRelease : kTriggerPress);
}

struct Movement
{
    int16_t dx = 0, dy = 0;
};

class Tracker
{
  public:
    /* Forgets everything, the bias included: another controller, or none. */
    void Reset()
    {
        *this = Tracker();
    }

    /* Drops movement not yet sent and the time of the last sample. The bias
     * stays: it belongs to the controller. */
    void Pause()
    {
        Stop();
        anchored_ = false;
        RestartRest();
    }

    /* One pad sample. While inactive, only the bias is measured. */
    void Sample(uint64_t timestamp_us, float yaw, float pitch, bool active)
    {
        if (!std::isfinite(yaw) || !std::isfinite(pitch))
        {
            Pause();
            return;
        }
        if (anchored_ && timestamp_us <= last_us_)
            return; // the pad repeats a sample
        const bool continuous = anchored_ && timestamp_us - last_us_ <= kGapUs;
        const float elapsed = continuous ? (float)(timestamp_us - last_us_) : 0.0f;
        anchored_ = true;
        last_us_ = timestamp_us;
        if (!continuous)
        {
            smooth_yaw_ = smooth_pitch_ = 0.0f;
            RestartRest();
        }
        MeasureRest(timestamp_us, yaw, pitch);
        if (!active)
        {
            Stop();
            return;
        }
        yaw -= bias_yaw_;
        pitch -= bias_pitch_;
        Smooth(elapsed, yaw, pitch);
        const float gain = DeadzoneGain(sqrtf(yaw * yaw + pitch * pitch));
        degrees_yaw_ += yaw * gain * elapsed / 1000000.0f;
        degrees_pitch_ += pitch * gain * elapsed / 1000000.0f;
    }

    /* The mouse movement since the last call. The part of a count that is not
     * sent stays for the next one. Up and left are negative. */
    Movement Take(uint16_t sensitivity, bool invert_vertical)
    {
        const float counts = kCountsPerDegree * (float)sensitivity / 100.0f;
        Movement out;
        out.dx = Step(-degrees_yaw_ * counts, &remainder_x_);
        out.dy = Step((invert_vertical ? degrees_pitch_ : -degrees_pitch_) * counts, &remainder_y_);
        degrees_yaw_ = degrees_pitch_ = 0.0f;
        return out;
    }

    float BiasYaw() const
    {
        return bias_yaw_;
    }

    float BiasPitch() const
    {
        return bias_pitch_;
    }

  private:
    void Stop()
    {
        degrees_yaw_ = degrees_pitch_ = 0.0f;
        smooth_yaw_ = smooth_pitch_ = 0.0f;
        remainder_x_ = remainder_y_ = 0.0f;
    }

    void RestartRest()
    {
        rest_count_ = 0;
    }

    /* A pad in the hand always wavers; one on a table reads the same rate for a
     * whole window, and that rate is the bias. */
    void MeasureRest(uint64_t now_us, float yaw, float pitch)
    {
        if (rest_count_ != 0)
        {
            const float low_yaw = fminf(rest_low_yaw_, yaw);
            const float high_yaw = fmaxf(rest_high_yaw_, yaw);
            const float low_pitch = fminf(rest_low_pitch_, pitch);
            const float high_pitch = fmaxf(rest_high_pitch_, pitch);
            if (high_yaw - low_yaw > kRestSpread || high_pitch - low_pitch > kRestSpread)
                RestartRest();
            else
            {
                rest_low_yaw_ = low_yaw;
                rest_high_yaw_ = high_yaw;
                rest_low_pitch_ = low_pitch;
                rest_high_pitch_ = high_pitch;
            }
        }
        if (rest_count_ == 0)
        {
            rest_start_us_ = now_us;
            rest_low_yaw_ = rest_high_yaw_ = yaw;
            rest_low_pitch_ = rest_high_pitch_ = pitch;
            rest_sum_yaw_ = rest_sum_pitch_ = 0.0f;
        }
        rest_sum_yaw_ += yaw;
        rest_sum_pitch_ += pitch;
        ++rest_count_;
        if (now_us - rest_start_us_ < kRestWindowUs)
            return;
        const float mean_yaw = rest_sum_yaw_ / (float)rest_count_;
        const float mean_pitch = rest_sum_pitch_ / (float)rest_count_;
        if (rest_count_ >= kRestSamples && fabsf(mean_yaw) <= kRestBiasMax &&
            fabsf(mean_pitch) <= kRestBiasMax)
        {
            bias_yaw_ = mean_yaw;
            bias_pitch_ = mean_pitch;
        }
        RestartRest();
    }

    /* Splits the rate in two: a share that grows with speed passes at once, the
     * rest goes through a low-pass filter and arrives a moment later. */
    void Smooth(float elapsed_us, float &yaw, float &pitch)
    {
        const float speed = sqrtf(yaw * yaw + pitch * pitch);
        const float direct =
            fminf(fmaxf((speed - kSmoothBelow) / (kSmoothNone - kSmoothBelow), 0.0f), 1.0f);
        const float share = 1.0f - expf(-elapsed_us / kSmoothTimeUs);
        smooth_yaw_ += (yaw * (1.0f - direct) - smooth_yaw_) * share;
        smooth_pitch_ += (pitch * (1.0f - direct) - smooth_pitch_) * share;
        yaw = yaw * direct + smooth_yaw_;
        pitch = pitch * direct + smooth_pitch_;
    }

    static float DeadzoneGain(float speed)
    {
        return fminf(fmaxf((speed - kDeadzone) / (kDeadzoneFull - kDeadzone), 0.0f), 1.0f);
    }

    static int16_t Step(float amount, float *remainder)
    {
        const float total = fminf(fmaxf(*remainder + amount, -32767.0f), 32767.0f);
        const int16_t whole = (int16_t)total;
        *remainder = total - (float)whole;
        return whole;
    }

    bool anchored_ = false;
    uint64_t last_us_ = 0, rest_start_us_ = 0;
    uint32_t rest_count_ = 0;
    float bias_yaw_ = 0.0f, bias_pitch_ = 0.0f;
    float smooth_yaw_ = 0.0f, smooth_pitch_ = 0.0f;
    float degrees_yaw_ = 0.0f, degrees_pitch_ = 0.0f;
    float remainder_x_ = 0.0f, remainder_y_ = 0.0f;
    float rest_low_yaw_ = 0.0f, rest_high_yaw_ = 0.0f;
    float rest_low_pitch_ = 0.0f, rest_high_pitch_ = 0.0f;
    float rest_sum_yaw_ = 0.0f, rest_sum_pitch_ = 0.0f;
};
} // namespace prosperolight::gyro_mouse

#endif
