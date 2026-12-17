/*
 * ps5-native-app-boilerplate - DualSense battery readings from the battery helper.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * An app process cannot read the controller battery (the /dev/hid request fails
 * with EPERM). The battery helper, ps5-hid-service, runs as a payload and answers
 * GET /api/v1/devices/<id> on 127.0.0.1:9330 with JSON. This header turns its
 * replies into the battery state and percentage Moonlight sends to the PC. It has
 * no platform dependency, so the host tests cover it.
 */
#pragma once
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace prosperolight::battery
{
// Moonlight's values (Limelight.h); ps5_battery.cpp checks that they match.
constexpr uint8_t StateUnknown = 0x00, StateDischarging = 0x02, StateCharging = 0x03,
                  StateFull = 0x05;
constexpr uint8_t PercentageUnknown = 0xFF;

constexpr uint16_t ServicePort = 9330;

struct Report
{
    uint8_t state = StateUnknown;
    uint8_t percentage = PercentageUnknown;
    friend bool operator==(const Report &, const Report &) = default;
};

// The helper's charge state: 0 discharging and 1 charging are observed on a
// console; 2 is the system's full state, not yet observed.
inline Report FromService(unsigned state_code, unsigned level)
{
    Report report;
    switch (state_code)
    {
    case 0:
        report.state = StateDischarging;
        break;
    case 1:
        report.state = StateCharging;
        break;
    case 2:
        report.state = StateFull;
        break;
    default:
        return {};
    }
    report.percentage = static_cast<uint8_t>(level > 100 ? 100 : level);
    return report;
}

// Without the helper, the app can still read whether a USB cable is attached
// (byte 0x8B of the scePadGetDeviceInfo record): charging, level unknown.
inline Report FromCable(bool cable_attached)
{
    return cable_attached ? Report{StateCharging, PercentageUnknown} : Report{};
}

inline std::string DevicePath(uint32_t device_id)
{
    char path[48];
    std::snprintf(path, sizeof(path), "/api/v1/devices/%08x", static_cast<unsigned>(device_id));
    return path;
}

enum class Answer
{
    Reading,   // a battery reading
    NoBattery, // the device has no battery, or the driver refused the request
    Stale,     // no device has this id any more: read it again
    Invalid,   // not a reply the helper sends
};

struct Parsed
{
    Answer answer = Answer::Invalid;
    Report report;
};

namespace detail
{
inline std::string_view SkipSpace(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' ||
                             text.front() == '\n'))
        text.remove_prefix(1);
    return text;
}

// The text after "key": in `object`, or an empty view when the key is absent.
inline std::string_view ValueOf(std::string_view object, std::string_view key)
{
    const std::string quoted = '"' + std::string(key) + '"';
    for (std::size_t at = object.find(quoted); at != std::string_view::npos;
         at = object.find(quoted, at + 1))
    {
        std::string_view rest = SkipSpace(object.substr(at + quoted.size()));
        if (!rest.empty() && rest.front() == ':')
            return SkipSpace(rest.substr(1));
    }
    return {};
}

inline bool Unsigned(std::string_view text, unsigned &value)
{
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end != text.data();
}
} // namespace detail

// Reads a whole HTTP/1.x reply to GET /api/v1/devices/<id>.
inline Parsed ParseDeviceReply(std::string_view reply)
{
    using detail::ValueOf;
    unsigned status = 0;
    if (!reply.starts_with("HTTP/1.") || reply.size() < 12 ||
        !detail::Unsigned(reply.substr(9, 3), status))
        return {};
    const std::size_t header_end = reply.find("\r\n\r\n");
    if (header_end == std::string_view::npos)
        return {};
    const std::string_view body = reply.substr(header_end + 4);

    if (status == 404 && ValueOf(body, "error").starts_with("\"no_such_device\""))
        return {Answer::Stale, {}};
    if (status != 200 || !ValueOf(body, "ok").starts_with("true"))
        return {};
    const std::string_view battery = ValueOf(body, "battery");
    if (battery.starts_with("null"))
        return {Answer::NoBattery, {}};
    if (!battery.starts_with("{"))
        return {};
    const std::string_view object = battery.substr(0, battery.find('}'));
    unsigned level = 0, state = 0;
    if (!detail::Unsigned(ValueOf(object, "level"), level) ||
        !detail::Unsigned(ValueOf(object, "state_code"), state))
        return {};
    return {Answer::Reading, FromService(state, level)};
}
} // namespace prosperolight::battery
