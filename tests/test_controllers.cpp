/*
 * ps5-native-app-boilerplate / ProsperoLight - Controller lifecycle checks against the native
 * DualSense backend. Copyright (C) 2026 BlackBearReloaded SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "../src/ps5_dualsense.cpp"
#include "ps5_mic.hpp"
#include <cassert>
#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

// Legacy/input tests isolate the unavailable native renderer; waveform workers have
// their own mocked AudioOut integration suite.
namespace prosperolight::waveform
{
bool mock_ready = false, mock_active = false;
unsigned permits = 0;
void Configure(unsigned, int32_t)
{
}
void Disable(unsigned)
{
}
void DisableAll()
{
}
void Contended(unsigned)
{
}
void Allow(unsigned, uint64_t observed_token)
{
    assert(observed_token == (mock_active ? 1u : 0u));
    ++permits;
}
bool Ready(unsigned)
{
    return mock_ready;
}
bool Active(unsigned)
{
    return mock_active;
}
uint64_t ActiveToken(unsigned)
{
    return mock_active ? 1 : 0;
}
bool AnyReady()
{
    return mock_ready;
}
void Push(unsigned, uint32_t, const uint8_t *, unsigned)
{
}
Statistics GetStatistics(unsigned)
{
    Statistics s{};
    s.open_result = -1;
    return s;
}
} // namespace prosperolight::waveform
// The speaker worker has its own mocked AudioOut suite (tests/test_speaker.cpp).
namespace prosperolight::speaker
{
bool mock_ready = false;
uint64_t binds = 0;
void Configure(unsigned, int32_t)
{
}
void Disable(unsigned)
{
}
void DisableAll()
{
}
bool Ready(unsigned)
{
    return mock_ready;
}
bool AnyReady()
{
    return mock_ready;
}
bool Pending(unsigned)
{
    return false;
}
uint64_t Bind(unsigned)
{
    return ++binds;
}
void Push(unsigned, uint64_t, uint32_t, uint32_t, uint64_t, uint16_t, const uint8_t *, unsigned)
{
}
Statistics GetStatistics(unsigned)
{
    Statistics s{};
    s.open_result = -1;
    return s;
}
} // namespace prosperolight::speaker
// The microphone worker needs AudioIn and a connection; the stream panel only
// drives its state here.
namespace prosperolight::mic
{
bool mock_active = false, mock_muted = false;
unsigned mock_volume = VolumeDefault;
void Start(int32_t, uint8_t)
{
    mock_active = true;
}
void Stop()
{
    mock_active = false;
}
bool Active()
{
    return mock_active;
}
void SetMuted(bool muted)
{
    mock_muted = muted;
}
bool Muted()
{
    return mock_muted;
}
void SetVolume(unsigned percent)
{
    mock_volume = percent > VolumeMax ? VolumeMax : percent;
}
unsigned Volume()
{
    return mock_volume;
}
Statistics GetStatistics()
{
    return Statistics{};
}
const char *StateName(State)
{
    return "off";
}
} // namespace prosperolight::mic
// The battery worker talks to the helper over the network; here a slot's report is set directly.
namespace prosperolight::battery
{
uint32_t tracked[dualsense::MaxControllers];
bool stale[dualsense::MaxControllers], known[dualsense::MaxControllers],
    taken_valid[dualsense::MaxControllers];
Report latest[dualsense::MaxControllers], taken[dualsense::MaxControllers];
void Track(unsigned slot, uint32_t device_id)
{
    tracked[slot] = device_id;
    stale[slot] = false;
}
void Forget(unsigned slot)
{
    tracked[slot] = 0;
    stale[slot] = known[slot] = taken_valid[slot] = false;
    latest[slot] = {};
}
bool Stale(unsigned slot)
{
    return stale[slot];
}
bool Take(unsigned slot, Report &report, bool force)
{
    report = latest[slot];
    if (!force && taken_valid[slot] && taken[slot] == report)
        return false;
    taken[slot] = report;
    taken_valid[slot] = true;
    return true;
}
bool Known(unsigned slot)
{
    return known[slot];
}
} // namespace prosperolight::battery
namespace battery = prosperolight::battery;
namespace waveform = prosperolight::waveform;
using namespace prosperolight::dualsense;
struct MockPad
{
    bool opened, refuse_open, silent, read_error;
    int connected;
    uint32_t buttons;
};
static MockPad pads[10];
static std::vector<PadSample> pending_samples[10];
void test_primary_batch();
void test_primary_gyro();
void test_stream_keyboard();
static int32_t users[4];
static int scan_result;
static uint64_t clock_us;
static bool fail_arrival;
static unsigned closes, led_writes, rumble_writes, trigger_writes;
static int vibration_mode = 0, fail_legacy = 0, fail_rumble = 0, fail_native = 0;
static uint8_t last_rumble[2]{};
static bool motion_sensor[10];
static unsigned motion_events;
struct Sent
{
    bool arrival;
    int number, mask, buttons;
};
static std::vector<Sent> sent;
struct BatteryEvent
{
    int number, state, percentage;
};
static std::vector<BatteryEvent> battery_events;
static std::vector<std::string> log_lines;
static TriggerParam last_trigger_write{};
extern "C"
{
    int lan_http_report_text(const char *line)
    {
        log_lines.emplace_back(line);
        return 0;
    }
    uint64_t PltGetMicroseconds(void)
    {
        return clock_us;
    }
    int32_t sceUserServiceGetLoginUserIdList(void *list)
    {
        if (scan_result < 0)
            return scan_result;
        memcpy(list, users, sizeof(users));
        return 0;
    }
    int32_t scePadOpen(int32_t user, int32_t, int32_t, const void *)
    {
        assert(user > 0 && user < 10 && !pads[user].opened);
        if (pads[user].refuse_open)
            return -2;
        pads[user].opened = true;
        return 100 + user;
    }
    int32_t scePadClose(int32_t handle)
    {
        assert(pads[handle - 100].opened);
        pads[handle - 100].opened = false;
        ++closes;
        return 0;
    }
    int32_t scePadRead(int32_t handle, void *output, int32_t capacity)
    {
        const auto &pad = pads[handle - 100];
        assert(pad.opened && capacity > 0);
        if (pad.read_error)
            return -1;
        if (pad.silent)
            return 0;
        auto *sample = static_cast<PadSample *>(output);
        auto &batch = pending_samples[handle - 100];
        if (!batch.empty())
        {
            assert(batch.size() <= static_cast<unsigned>(capacity));
            const int count = static_cast<int>(batch.size());
            std::copy(batch.begin(), batch.end(), sample);
            batch.clear();
            return count;
        }
        *sample = {};
        sample->buttons = pad.buttons;
        sample->left_x = sample->left_y = sample->right_x = sample->right_y = 128;
        sample->connected = pad.connected;
        sample->connected_count = 1;
        sample->timestamp_us = clock_us;
        return 1;
    }
    int32_t scePadReadState(int32_t handle, void *output)
    {
        return scePadRead(handle, output, 1) > 0 ? 0 : -1;
    }
    int32_t scePadSetVibration(int32_t, const void *motors)
    {
        ++rumble_writes;
        if (fail_rumble)
        {
            --fail_rumble;
            return -9;
        }
        memcpy(last_rumble, motors, sizeof(last_rumble));
        return 0;
    }
    int32_t scePadSetVibrationMode(int32_t, int32_t mode)
    {
        if (mode == 1 && fail_native)
        {
            --fail_native;
            return -7;
        }
        if (mode == 2 && fail_legacy)
        {
            --fail_legacy;
            return -8;
        }
        vibration_mode = mode;
        return 0;
    }
    int32_t scePadSetLightBar(int32_t, const void *)
    {
        ++led_writes;
        return 0;
    }
    int32_t scePadResetLightBar(int32_t)
    {
        return 0;
    }
    int32_t scePadSetMotionSensorState(int32_t handle, bool enabled)
    {
        motion_sensor[handle - 100] = enabled;
        return 0;
    }
    int32_t scePadSetAngularVelocityDeadbandState(int32_t, bool)
    {
        return 0;
    }
    int32_t scePadGetControllerInformation(int32_t, void *)
    {
        return -1;
    }
    int32_t scePadGetDeviceId(int32_t handle, int32_t *device_id)
    {
        *device_id = 0x1b0300 + handle; // a distinct id per pad handle
        return 0;
    }
    int32_t scePadSetTriggerEffect(int32_t, const void *param)
    {
        last_trigger_write = *static_cast<const TriggerParam *>(param);
        ++trigger_writes;
        return 0;
    }
    uint32_t LiGetHostFeatureFlags(void)
    {
        return 0;
    }
    int LiSendControllerArrivalEvent(uint8_t number, uint16_t mask, uint8_t type, uint32_t,
                                     uint16_t caps)
    {
        assert(bool(caps & LI_CCAP_HAPTICS_PCM) == waveform::mock_ready);
        assert(bool(caps & LI_CCAP_BATTERY_STATE) == battery::known[number]);
        if (fail_arrival)
            return -1;
        assert(type == LI_CTYPE_PS);
        sent.push_back({true, number, mask, 0});
        return 0;
    }
    int LiSendControllerSpeakerArrivalEvent(uint8_t number, uint16_t mask, uint8_t type,
                                            uint32_t buttons, uint16_t caps, uint64_t owner)
    {
        assert(prosperolight::speaker::mock_ready && owner != 0 && (caps & LI_CCAP_PS_SPEAKER_PCM));
        return LiSendControllerArrivalEvent(number, mask, type, buttons,
                                            uint16_t(caps & ~LI_CCAP_PS_SPEAKER_PCM));
    }
    int LiSendMultiControllerEvent(uint8_t number, uint16_t mask, int buttons, unsigned char,
                                   unsigned char, short, short, short, short)
    {
        sent.push_back({false, number, mask, buttons});
        return 0;
    }
    int LiSendControllerBatteryEvent(uint8_t number, uint8_t state, uint8_t percentage)
    {
        battery_events.push_back({number, state, percentage});
        return 0;
    }
    int LiSendControllerTouchEvent(uint8_t, uint8_t, uint32_t, float, float, float)
    {
        return 0;
    }
    int LiSendControllerMotionEvent(uint8_t, uint8_t, float, float, float)
    {
        ++motion_events;
        return 0;
    }
}
static void sign_in(std::initializer_list<int32_t> list)
{
    std::fill(std::begin(users), std::end(users), -1);
    unsigned index = 0;
    for (int user : list)
        users[index++] = user;
    clock_us += 1000001;
}
static void begin(std::initializer_list<int32_t> list)
{
    memset(pads, 0, sizeof(pads));
    for (int user : list)
        pads[user].connected = 1;
    scan_result = 0;
    fail_arrival = false;
    closes = led_writes = rumble_writes = 0;
    sent.clear();
    sign_in(list);
    pads[1].opened = true; // The stream owns the primary pad handle.
    Init(1, 101);
}
static void poll()
{
    clock_us += 1000;
    sent.clear();
    PadSample primary{};
    if (scePadReadState(101, &primary) == 0)
    {
        PrimarySample(primary, false);
        SendPrimary(RemoteShortcuts(primary.buttons, (primary.buttons & 0x4000) ? A_FLAG : 0), 0, 0,
                    0, 0, 0, 0);
    }
    Poll();
}
static bool event(bool arrival, int number, int mask, int buttons = 0)
{
    for (const auto &e : sent)
        if (e.arrival == arrival && e.number == number && e.mask == mask && e.buttons == buttons)
            return true;
    return false;
}
// Unchanged input is not resent; what matters is that nothing was pressed for the host.
static bool quiet(int number)
{
    for (const auto &e : sent)
        if (!e.arrival && e.number == number && e.buttons != 0)
            return false;
    return true;
}
static void finish()
{
    Stop();
    assert(ActiveMask() == 0);
    Shutdown();
    assert(pads[1].opened); // No double-close of the caller's primary handle.
    for (unsigned i = 2; i < 10; ++i)
        assert(!pads[i].opened);
}
// The pad's device id goes to the battery worker; what it reads reaches the PC
// once after each arrival and then only on change.
static void test_battery()
{
    battery_events.clear();
    begin({1});
    assert(battery::tracked[0] == 0x1b0300 + 101);
    poll();
    assert(event(true, 0, 1));
    assert(battery_events.size() == 1 && battery_events[0].state == LI_BATTERY_STATE_UNKNOWN &&
           battery_events[0].percentage == LI_BATTERY_PERCENTAGE_UNKNOWN);
    poll();
    assert(battery_events.size() == 1); // unchanged: not resent
    battery::latest[0] = {battery::StateDischarging, 65};
    poll();
    assert(battery_events.size() == 2 && battery_events[1].state == LI_BATTERY_STATE_DISCHARGING &&
           battery_events[1].percentage == 65);
    battery::latest[0] = {battery::StateCharging, 66};
    poll();
    assert(battery_events.size() == 3 && battery_events[2].state == LI_BATTERY_STATE_CHARGING);
    // A stale id is read again.
    battery::tracked[0] = 0;
    battery::stale[0] = true;
    poll();
    assert(!battery::stale[0] && battery::tracked[0] == 0x1b0300 + 101);
    finish();
    assert(battery::tracked[0] == 0); // forgotten with the pad

    // With a reading already there, the arrival advertises battery reporting and
    // sends the reading straight away.
    battery_events.clear();
    begin({1});
    battery::known[0] = true;
    battery::latest[0] = {battery::StateFull, 100};
    poll();
    assert(event(true, 0, 1));
    assert(battery_events.size() == 1 && battery_events[0].state == LI_BATTERY_STATE_FULL &&
           battery_events[0].percentage == 100);
    finish();
}
static void test_trigger_rejection_diagnostics()
{
    begin({1, 2});
    poll();
    constexpr uint8_t both = DS_EFFECT_LEFT_TRIGGER | DS_EFFECT_RIGHT_TRIGGER;
    uint8_t unknown[DS_EFFECT_PAYLOAD_SIZE] = {0x00, 0x01, 0x0f, 0x10, 0x20,
                                               0x45, 0x67, 0x89, 0xab, 0xff};
    uint8_t weapon[DS_EFFECT_PAYLOAD_SIZE] = {0x84, 0, 3, 4, 5, 6, 7, 8, 9, 10};
    log_lines.clear();
    AdaptiveTriggers(1, both, 0x25, 0x25, weapon, weapon);
    assert(log_lines.empty());
    poll();
    assert(last_trigger_write.mask == 3);
    assert(last_trigger_write.commands[0].mode == 2 && last_trigger_write.commands[1].mode == 2);

    weapon[0] = 0x04; // A weapon effect requires two distinct active zones.
    log_lines.clear();
    AdaptiveTriggers(1, both, 0xfe, 0x25, unknown, weapon);
    assert(log_lines.size() == 2);
    assert(log_lines[0] ==
           "DualSense unsupported left trigger effect: reset to off "
           "slot=1 type=0xfe payload=00010f1020456789abff reason=unknown_effect_type");
    assert(log_lines[1] ==
           "DualSense unsupported right trigger effect: reset to off "
           "slot=1 type=0x25 payload=0400030405060708090a reason=invalid_weapon_zones");
    poll();
    assert(last_trigger_write.mask == 3);
    assert(last_trigger_write.commands[0].mode == 0 && last_trigger_write.commands[1].mode == 0);

    log_lines.clear();
    for (unsigned i = 0; i < 100; ++i)
        AdaptiveTriggers(1, both, 0xfe, 0x25, unknown, weapon);
    assert(log_lines.empty());
    // A different pad or side can report the same mode immediately.
    AdaptiveTriggers(0, DS_EFFECT_LEFT_TRIGGER, 0xfe, 0, unknown, nullptr);
    AdaptiveTriggers(1, DS_EFFECT_RIGHT_TRIGGER, 0, 0xfe, nullptr, unknown);
    assert(log_lines.size() == 2);

    // Even a previously logged rejection must turn an active trigger off.
    weapon[0] = 0x84;
    AdaptiveTriggers(1, DS_EFFECT_RIGHT_TRIGGER, 0, 0x25, nullptr, weapon);
    poll();
    assert(last_trigger_write.commands[1].mode == 2);
    weapon[0] = 0x04;
    log_lines.clear();
    AdaptiveTriggers(1, DS_EFFECT_RIGHT_TRIGGER, 0, 0x25, nullptr, weapon);
    assert(log_lines.empty());
    const unsigned before = trigger_writes;
    poll();
    assert(trigger_writes == before + 1 && last_trigger_write.mask == 2 &&
           last_trigger_write.commands[1].mode == 0);

    pads[2].connected = 0;
    poll();
    pads[2].connected = 1;
    poll();
    log_lines.clear();
    AdaptiveTriggers(1, DS_EFFECT_RIGHT_TRIGGER, 0, 0x25, nullptr, weapon);
    assert(log_lines.size() == 1);
    finish();
}

static void test_composite_trigger_effects()
{
    begin({1});
    poll();
    uint8_t bow[DS_EFFECT_PAYLOAD_SIZE] = {0x01, 0x01, 0x17};        // Zones 0 and 8, strength 8.
    uint8_t gallop[DS_EFFECT_PAYLOAD_SIZE] = {0x08, 0x02, 0x0d, 37}; // Zones 3 and 9.
    log_lines.clear();
    AdaptiveTriggers(0, DS_EFFECT_LEFT_TRIGGER | DS_EFFECT_RIGHT_TRIGGER, 0x22, 0x23, bow, gallop);
    assert(log_lines.size() == 2);
    assert(log_lines[0] == "DualSense approximated left trigger effect: slot=0 type=0x22 "
                           "payload=01011700000000000000 native_mode=4");
    poll();
    const auto &left = last_trigger_write.commands[0];
    const auto &right = last_trigger_write.commands[1];
    assert(last_trigger_write.mask == 3 && left.mode == 4 && right.mode == 6);
    assert(right.data[0] == 37);
    for (unsigned i = 0; i < 10; ++i)
    {
        assert(left.data[i] == (i < 8 ? 8 : 0));
        assert(right.data[1 + i] == (i >= 3 ? 2 : 0));
    }

    uint8_t machine[DS_EFFECT_PAYLOAD_SIZE] = {0x24, 0, 0x3a, 82, 3}; // Zones 2..5, amplitudes 2/7.
    AdaptiveTriggers(0, DS_EFFECT_RIGHT_TRIGGER, 0, 0x27, nullptr, machine);
    log_lines.clear();
    AdaptiveTriggers(0, DS_EFFECT_RIGHT_TRIGGER, 0, 0x27, nullptr, machine);
    assert(log_lines.empty());
    poll();
    assert(last_trigger_write.mask == 2 && right.mode == 6 && right.data[0] == 82);
    for (unsigned i = 0; i < 10; ++i)
        assert(right.data[1 + i] == (i >= 2 && i <= 5 ? 5 : 0));
    machine[3] = 0;
    AdaptiveTriggers(0, DS_EFFECT_RIGHT_TRIGGER, 0, 0x27, nullptr, machine);
    poll();
    assert(right.mode == 0);
    machine[3] = 82;
    machine[2] = 0;
    AdaptiveTriggers(0, DS_EFFECT_RIGHT_TRIGGER, 0, 0x27, nullptr, machine);
    poll();
    assert(right.mode == 0);

    // A prior approximation must not hide a later rejection for the same type and side.
    bow[1] = 2;       // Bow's end zone can be at most 8.
    gallop[2] = 0x09; // The two foot timings must be strictly ordered.
    log_lines.clear();
    AdaptiveTriggers(0, DS_EFFECT_LEFT_TRIGGER | DS_EFFECT_RIGHT_TRIGGER, 0x22, 0x23, bow, gallop);
    assert(log_lines.size() == 2);
    assert(log_lines[0].find("reason=invalid_composite_zones") != std::string::npos);
    assert(log_lines[1].find("reason=invalid_gallop_timing") != std::string::npos);
    poll();
    assert(left.mode == 0 && right.mode == 0);
    machine[2] = 0x3a;
    for (uint16_t mask : {0, 1, 7, 0x420})
    {
        machine[0] = static_cast<uint8_t>(mask);
        machine[1] = static_cast<uint8_t>(mask >> 8);
        AdaptiveTriggers(0, DS_EFFECT_RIGHT_TRIGGER, 0, 0x27, nullptr, machine);
        poll();
        assert(right.mode == 0);
    }
    finish();
}

// Gyro aiming and the host share the first controller's sensor: neither turns it
// off for the other, and gyro aiming alone sends the host no motion.
static void test_local_motion()
{
    begin({1, 2});
    poll();
    assert(!motion_sensor[1]);
    KeepMotionOn(true);
    motion_events = 0;
    poll();
    poll();
    assert(motion_sensor[1] && !motion_sensor[2] && motion_events == 0);
    MotionState(0, LI_MOTION_TYPE_GYRO, 250);
    clock_us += 10000;
    poll();
    poll();
    assert(motion_sensor[1] && motion_events > 0);
    KeepMotionOn(false);
    poll();
    motion_events = 0;
    clock_us += 10000;
    poll();
    assert(motion_sensor[1] && motion_events > 0);
    KeepMotionOn(true);
    MotionState(0, LI_MOTION_TYPE_GYRO, 0);
    poll();
    motion_events = 0;
    clock_us += 10000;
    poll();
    assert(motion_sensor[1] && motion_events == 0);
    // A controller that comes back has its sensor turned on again.
    pads[1].connected = 0;
    poll();
    assert(!motion_sensor[1]);
    pads[1].connected = 1;
    poll();
    assert(motion_sensor[1]);
    KeepMotionOn(false);
    poll();
    assert(!motion_sensor[1]);
    finish();
}
void queue_primary(const PadSample *samples, unsigned count)
{
    pending_samples[1].assign(samples, samples + count);
}

int main()
{
    test_local_motion();
    begin({1});
    poll();
    test_primary_gyro();
    test_stream_keyboard();
    finish();
    test_trigger_rejection_diagnostics();
    test_composite_trigger_effects();
    begin({1, 2});
    poll();
    for (int slot = 0; slot < 2; ++slot)
    {
        // Newest first; two complete taps and a local HUD chord in one read.
        auto &batch = pending_samples[slot + 1];
        for (unsigned buttons : {0u, 0x100800u, 0u, 0x80004000u, 0u, 0x4000u, 0u, 0x4000u})
        {
            PadSample sample{};
            sample.connected = sample.connected_count = 1;
            sample.buttons = buttons;
            sample.timestamp_us = clock_us + 8 - batch.size();
            sample.left_x = sample.left_y = sample.right_x = sample.right_y = 128;
            batch.push_back(sample);
        }
        sent.clear();
        if (slot == 0)
            test_primary_batch();
        else
        {
            Poll();
            assert(TakeLocalActions() == ToggleStatistics);
        }
        std::vector<int> buttons;
        for (const auto &e : sent)
            if (!e.arrival && e.number == slot)
                buttons.push_back(e.buttons);
        assert((buttons == std::vector<int>{A_FLAG, 0, A_FLAG, 0}));
    }
    PadSample analog[3]{};
    analog[0].timestamp_us = 2;
    analog[1].timestamp_us = 3;
    analog[2].timestamp_us = 1;
    analog[1].left_x = 240;
    PadSample *states[3];
    assert(OrderedPadStates(analog, 3, states) == 1 && states[0]->left_x == 240);
    finish();

    begin({1, 2, 3, 4});
    assert(ActiveMask() == 15);
    poll();
    // Each arrival names the controllers the host knows so far, and itself.
    for (int i = 0; i < 4; ++i)
        assert(event(true, i, (2 << i) - 1));
    assert(GetStatistics().peak == 4 && GetStatistics().arrivals == 4);
    sign_in({1, 2, 4});
    poll();
    assert(ActiveMask() == 11 && event(false, 2, 11) && closes == 1);
    pads[5].connected = 1;
    sign_in({1, 2, 5, 4});
    poll();
    assert(ActiveMask() == 15 && event(true, 2, 15));
    pads[2].connected = 0;
    poll();
    assert(ActiveMask() == 13 && event(false, 1, 13));
    pads[2].connected = 1;
    pads[2].buttons = 0x2000; // Circle.
    poll();
    assert(event(true, 1, 15) && event(false, 1, 15, B_FLAG));
    pads[2].buttons = 0x80004000; // System menu intercepts input.
    poll();
    assert(event(false, 1, 15, 0));
    pads[2].buttons = 0x100002;
    poll();
    assert(event(false, 1, 15, BACK_FLAG));
    pads[2].buttons = 0x100004;
    poll();
    assert(event(false, 1, 15, SPECIAL_FLAG));
    pads[2].buttons = 0x100800;
    poll();
    assert(TakeLocalActions() == ToggleStatistics && event(false, 1, 15, 0));
    poll();
    assert(TakeLocalActions() == 0); // Held chords fire only on their rising edge.
    pads[2].buttons = 0x100400;
    poll();
    assert(TakeLocalActions() == StopStream && quiet(1));
    pads[2].buttons = 0;
    Led(1, 12, 34, 56);
    poll();
    const unsigned led_before = led_writes;
    const unsigned rumble_before = rumble_writes;
    Rumble(1, 65535, 32768);
    poll();
    assert(led_writes == led_before && rumble_writes == rumble_before + 1);
    finish();

    begin({1});
    pads[2].connected = 1;
    pads[2].refuse_open = true;
    sign_in({1, 2});
    poll();
    assert(GetStatistics().open_errors == 1 && ActiveMask() == 1);
    pads[2].refuse_open = false;
    fail_arrival = true;
    sign_in({1, 2});
    poll();
    assert(ActiveMask() == 3 && GetStatistics().send_errors > 0);
    fail_arrival = false;
    poll();
    assert(event(true, 1, 3));
    scan_result = -5;
    pads[2].read_error = true;
    sign_in({1, 2});
    poll();
    assert(GetStatistics().scan_errors == 1 && ActiveMask() == 3 && closes == 0);
    finish();
    waveform::mock_ready = true;
    begin({1});
    poll();
    const unsigned before_pcm = rumble_writes;
    waveform::mock_active = true;
    Rumble(0, 10000, 20000);
    RumbleTriggers(0, 1000, 2000);
    Led(0, 1, 2, 3);
    poll();
    assert(rumble_writes == before_pcm + 1 && waveform::permits > 0);
    const auto prior_permits = waveform::permits;
    poll();
    assert(rumble_writes == before_pcm + 1);
    assert(waveform::permits >
           prior_permits); // re-acknowledge an idle transition missed by polling
    waveform::mock_active = false;
    poll();
    assert(rumble_writes == before_pcm + 2);
    assert(last_rumble[0] == (10000 + 256) / 257 && last_rumble[1] == (20000 + 256) / 257);
    waveform::mock_active = true;
    poll();
    assert(vibration_mode == 1);
    const unsigned yielded = rumble_writes;
    Rumble(0, 65535, 32768); // keep the latest legacy request while PCM owns output
    poll();
    assert(rumble_writes == yielded);
    waveform::mock_active = false;
    fail_legacy = 1;
    const unsigned triggers_before = trigger_writes, leds_before = led_writes;
    RumbleTriggers(0, 1234, 2345);
    Led(0, 4, 5, 6);
    poll();
    assert(vibration_mode == 1 && rumble_writes == yielded);
    assert(trigger_writes == triggers_before + 1 && led_writes == leds_before + 1);
    fail_rumble = 1;
    poll();
    assert(vibration_mode == 2 && rumble_writes == yielded + 1);
    poll(); // failed output remains pending without another host request
    assert(rumble_writes == yielded + 2 && last_rumble[0] == 255 && last_rumble[1] == 128);
    waveform::mock_active = true;
    poll();
    assert(vibration_mode == 1);
    waveform::mock_ready = waveform::mock_active = false; // native output failure
    poll();
    assert(vibration_mode == 2 && last_rumble[0] == 255 && last_rumble[1] == 128);
    finish();
    waveform::mock_ready = false;
    fail_native = 1;
    vibration_mode = 0; // mode 1 failed; the device has no confirmed legacy mode
    begin({1});
    Rumble(0, 65535, 32768);
    poll();
    assert(vibration_mode == 2 && last_rumble[0] == 255 && last_rumble[1] == 128);
    finish();
    fail_native = 0;
    // An open pad speaker port binds a fresh owner for every allocation.
    prosperolight::speaker::mock_ready = true;
    const uint64_t binds_before = prosperolight::speaker::binds;
    begin({1});
    poll();
    assert(event(true, 0, 1) && prosperolight::speaker::binds == binds_before + 1);
    finish();
    prosperolight::speaker::mock_ready = false;
    test_battery();
    printf("DualSense / multiple controller lifecycle checks PASS\n");
}
