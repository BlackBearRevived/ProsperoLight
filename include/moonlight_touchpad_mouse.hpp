/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef MOONLIGHT_TOUCHPAD_MOUSE_HPP
#define MOONLIGHT_TOUCHPAD_MOUSE_HPP

#include <math.h>
#include <stdint.h>

/* The DualSense touchpad as a PC touchpad in controller mouse mode (#141).
 *
 *   one finger slides       moves the pointer
 *   one-finger tap          left click
 *   two-finger tap          right click
 *   two fingers slide       scroll (up scrolls up, sideways scrolls sideways)
 *   tap, then touch again   left button held: slide to drag, lift to drop;
 *                           a quick second tap is a double click
 *
 * As on libinput and Windows touchpads, a tap presses the left button at
 * once and releases it a moment later unless the finger comes back, so the
 * second touch of tap-and-drag holds the same press instead of sending a
 * second click (which a title bar would take as a double click).
 *
 * Pressing the touchpad down is the modifier of every stream shortcut
 * (Touchpad + Square, + Options, ...). While it is pressed, and for a moment
 * after, the touchpad neither moves the pointer nor scrolls, and a contact
 * that pressed it is never a tap.
 *
 * Coordinates are the pad's own units (1920 x 1080 on a DualSense). The
 * state machine is pure: the stream loop feeds it each pad sample and sends
 * what it returns. */

namespace prosperolight::touchpad_mouse
{
constexpr uint16_t kTapSlop = 60;                // pad units a tap may wander (~2 mm)
constexpr uint64_t kTapMaxUs = 200000;           // longest contact still a tap
constexpr uint64_t kTapReleaseUs = 180000;       // left held after a tap, for tap-and-drag
constexpr uint64_t kPressSettleUs = 150000;      // no motion after the pad is pressed down
constexpr float kScrollPerUnit = 120.0f / 80.0f; // one wheel notch per 80 pad units
constexpr float kAccelerationStart = 1.0f;       // pad units per ms before speed-up
constexpr float kAccelerationSpan = 4.0f;        // pad units per ms for each extra 1x
constexpr float kAccelerationMax = 3.0f;

enum class Button : uint8_t
{
    left,
    right,
};

struct ButtonEvent
{
    Button button;
    bool down;
};

struct Contact
{
    uint16_t x, y;
    uint8_t id;
};

struct Output
{
    int16_t dx = 0, dy = 0;
    int16_t scroll = 0, hscroll = 0; // high-resolution wheel units, 120 per notch
    uint8_t button_count = 0;
    ButtonEvent buttons[4] = {};

    void Push(Button button, bool down)
    {
        if (button_count < sizeof(buttons) / sizeof(buttons[0]))
            buttons[button_count++] = ButtonEvent{button, down};
    }
};

class Gesture
{
  public:
    /* Forget every contact. A left button still held by a tap is released. */
    Output Reset()
    {
        Output out;
        if (left_down_)
            out.Push(Button::left, false);
        *this = Gesture();
        return out;
    }

    bool LeftHeld() const
    {
        return left_down_;
    }

    /* Ends a pending tap whose release time has passed, without a new sample. */
    Output Tick(uint64_t now_us)
    {
        Output out;
        Expire(now_us, out);
        return out;
    }

    /* One pad sample: up to two contacts, whether the touchpad is pressed
     * down, and the pointer speed (1.0 = 1 px per pad unit at slow speed). */
    Output Update(const Contact *contacts, unsigned count, bool pressed, uint64_t now_us,
                  float pointer_scale)
    {
        Output out;
        Expire(now_us, out);
        if (count > 2)
            count = 2;
        if (pressed)
            settle_until_us_ = now_us + kPressSettleUs;
        const bool suppressed = pressed || now_us < settle_until_us_;

        if (count && !active_)
            Begin(count, now_us);
        if (count)
        {
            if (count > fingers_)
                fingers_ = (uint8_t)count;
            if (pressed)
                pressed_during_ = true;
            if (count == 1)
                Pointer(contacts[0], now_us, suppressed ? 0.0f : pointer_scale, out);
            else
                Scroll(contacts, suppressed, out);
            if (tap_ == Tap::second_touch && (moved_ || now_us - start_us_ > kTapMaxUs))
                tap_ = Tap::dragging;
            return out;
        }
        if (active_)
            End(now_us, out);
        return out;
    }

  private:
    enum class Tap : uint8_t
    {
        idle,
        tapped,       // left pressed by a tap, released at release_us_
        second_touch, // finger back during tapped: drag or double click
        dragging,     // left held until the finger lifts
    };

    void Begin(unsigned count, uint64_t now_us)
    {
        active_ = true;
        moved_ = false;
        pressed_during_ = false;
        fingers_ = (uint8_t)count;
        start_us_ = now_us;
        tracking_ = false;
        pair_ = false;
        if (tap_ == Tap::tapped)
            tap_ = Tap::second_touch;
    }

    static bool Far(int32_t dx, int32_t dy)
    {
        return dx * dx + dy * dy > (int32_t)kTapSlop * kTapSlop;
    }

    void Pointer(const Contact &touch, uint64_t now_us, float scale, Output &out)
    {
        pair_ = false;
        if (!tracking_ || touch.id != track_id_)
        {
            // A new finger, or the one left after two: anchor without a jump.
            tracking_ = true;
            track_id_ = touch.id;
            origin_x_ = last_x_ = touch.x;
            origin_y_ = last_y_ = touch.y;
            last_move_us_ = now_us;
            return;
        }
        const int32_t dx = (int32_t)touch.x - last_x_;
        const int32_t dy = (int32_t)touch.y - last_y_;
        last_x_ = touch.x;
        last_y_ = touch.y;
        if (Far((int32_t)touch.x - origin_x_, (int32_t)touch.y - origin_y_))
            moved_ = true;
        const uint64_t elapsed = now_us > last_move_us_ ? now_us - last_move_us_ : 0;
        last_move_us_ = now_us;
        if (scale <= 0.0f || (dx == 0 && dy == 0))
        {
            remainder_x_ = remainder_y_ = 0.0f;
            return;
        }
        const float gain = scale * Acceleration(dx, dy, elapsed);
        out.dx = Step((float)dx * gain, &remainder_x_);
        out.dy = Step((float)dy * gain, &remainder_y_);
    }

    void Scroll(const Contact *contacts, bool suppressed, Output &out)
    {
        tracking_ = false;
        const uint8_t a = contacts[0].id, b = contacts[1].id;
        const int32_t cx = ((int32_t)contacts[0].x + contacts[1].x) / 2;
        const int32_t cy = ((int32_t)contacts[0].y + contacts[1].y) / 2;
        const bool same =
            pair_ && ((a == pair_a_ && b == pair_b_) || (a == pair_b_ && b == pair_a_));
        if (!same)
        {
            pair_ = true;
            pair_a_ = a;
            pair_b_ = b;
            pair_origin_x_ = pair_x_ = cx;
            pair_origin_y_ = pair_y_ = cy;
            scroll_remainder_ = hscroll_remainder_ = 0.0f;
            return;
        }
        const int32_t dx = cx - pair_x_, dy = cy - pair_y_;
        pair_x_ = cx;
        pair_y_ = cy;
        if (Far(cx - pair_origin_x_, cy - pair_origin_y_))
            moved_ = true;
        // Hold still until the fingers clearly slide, so a two-finger tap
        // never scrolls a notch.
        if (suppressed || !moved_)
            return;
        // Fingers going up (y falling) scroll up; going right scrolls right.
        out.scroll = Step(-(float)dy * kScrollPerUnit, &scroll_remainder_);
        out.hscroll = Step((float)dx * kScrollPerUnit, &hscroll_remainder_);
    }

    void End(uint64_t now_us, Output &out)
    {
        const bool tap = !moved_ && !pressed_during_ && now_us - start_us_ <= kTapMaxUs;
        switch (tap_)
        {
        case Tap::idle:
        case Tap::tapped:
            if (tap && fingers_ == 1)
            {
                out.Push(Button::left, true);
                left_down_ = true;
                tap_ = Tap::tapped;
                release_us_ = now_us + kTapReleaseUs;
            }
            else if (tap && fingers_ == 2)
            {
                out.Push(Button::right, true);
                out.Push(Button::right, false);
            }
            break;
        case Tap::second_touch:
            // Lifted at once: the first tap's press ends, and a quick second
            // one-finger tap is a second click, so the host sees a double click.
            out.Push(Button::left, false);
            left_down_ = false;
            tap_ = Tap::idle;
            if (tap && fingers_ == 1)
            {
                out.Push(Button::left, true);
                out.Push(Button::left, false);
            }
            break;
        case Tap::dragging:
            out.Push(Button::left, false);
            left_down_ = false;
            tap_ = Tap::idle;
            break;
        }
        active_ = false;
        tracking_ = false;
        pair_ = false;
    }

    void Expire(uint64_t now_us, Output &out)
    {
        if (tap_ == Tap::tapped && now_us >= release_us_)
        {
            out.Push(Button::left, false);
            left_down_ = false;
            tap_ = Tap::idle;
        }
    }

    /* Faster slides move further per pad unit, as on a PC touchpad: 1x up
     * to 1 pad unit per ms, rising to 3x at 9 units per ms. */
    static float Acceleration(int32_t dx, int32_t dy, uint64_t elapsed_us)
    {
        if (elapsed_us < 1000)
            elapsed_us = 1000;
        const float distance = sqrtf((float)(dx * dx + dy * dy));
        const float speed = distance * 1000.0f / (float)elapsed_us;
        float gain = 1.0f + (speed - kAccelerationStart) / kAccelerationSpan;
        if (gain < 1.0f)
            gain = 1.0f;
        else if (gain > kAccelerationMax)
            gain = kAccelerationMax;
        return gain;
    }

    static int16_t Step(float amount, float *remainder)
    {
        float total = *remainder + amount;
        if (total > 32767.0f)
            total = 32767.0f;
        else if (total < -32767.0f)
            total = -32767.0f;
        const int16_t whole = (int16_t)total;
        *remainder = total - (float)whole;
        return whole;
    }

    Tap tap_ = Tap::idle;
    bool active_ = false, moved_ = false, pressed_during_ = false, left_down_ = false;
    bool tracking_ = false, pair_ = false;
    uint8_t fingers_ = 0, track_id_ = 0, pair_a_ = 0, pair_b_ = 0;
    int32_t origin_x_ = 0, origin_y_ = 0, last_x_ = 0, last_y_ = 0;
    int32_t pair_origin_x_ = 0, pair_origin_y_ = 0, pair_x_ = 0, pair_y_ = 0;
    uint64_t start_us_ = 0, release_us_ = 0, settle_until_us_ = 0, last_move_us_ = 0;
    float remainder_x_ = 0.0f, remainder_y_ = 0.0f;
    float scroll_remainder_ = 0.0f, hscroll_remainder_ = 0.0f;
};
} // namespace prosperolight::touchpad_mouse

#endif
