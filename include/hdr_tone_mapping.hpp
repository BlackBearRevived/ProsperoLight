/*
 * ps5-native-app-boilerplate - HDR tone mapping: fits an HDR stream made for the host
 * display's peak brightness to the peak of the PS5's own HDR calibration.
 * Copyright (C) 2026 ProsperoLight contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#ifdef __PROSPERO__
// Three floats in nits: full-screen peak, peak, black level. When any of them was never
// set, the call still succeeds and returns the system's defaults (637, 981 and 0.125).
extern "C" int sceSystemServiceGetHdrToneMapLuminance(float *luminance);
#endif
namespace prosperolight::hdr
{
inline constexpr unsigned kPeakMinimum = 400, kPeakMaximum = 4000, kPeakStep = 100;

// ---- the console's calibration ----
struct DisplayLuminance
{
    float full_screen = 0.0f, peak = 0.0f, black = 0.0f; // nits; a zero peak is unknown
    bool known() const
    {
        return peak > 0.0f;
    }
};
// Refuses values no calibration can have, so a changed system call cannot darken a stream.
inline DisplayLuminance checked_luminance(const float values[3])
{
    const float peak = std::max(values[0], values[1]), full = std::min(values[0], values[1]);
    if (!(values[0] >= 0.0f && values[1] >= 0.0f) || !(peak >= 50.0f && peak <= 10000.0f) ||
        !(values[2] >= 0.0f && values[2] < 50.0f))
        return {};
    return {full, peak, values[2]};
}
inline DisplayLuminance system_luminance()
{
#ifdef __PROSPERO__
    float values[4] = {};
    if (sceSystemServiceGetHdrToneMapLuminance(values) != 0)
        return {};
    return checked_luminance(values);
#else
    return {};
#endif
}

// ---- the preference, in its own file so older builds ignore it ----
struct Settings
{
    bool enabled = false;
    unsigned peak = 0; // nits, 400..4000; 0 takes the console's calibration
    bool operator==(const Settings &) const = default;
};
inline Settings checked(Settings s)
{
    if (s.peak)
        s.peak = std::clamp(s.peak, kPeakMinimum, kPeakMaximum);
    return s;
}
// The peak to map to; 0 when tone mapping is off or the peak is unknown.
inline unsigned target_peak(const Settings &s, const DisplayLuminance &display)
{
    if (!s.enabled)
        return 0;
    return s.peak ? checked(s).peak : static_cast<unsigned>(std::lround(display.peak));
}
inline constexpr const char *kFile = "prosperolight-hdr-tone-mapping.bin";
inline Settings decode(const unsigned char *bytes, size_t size)
{
    if (size < 8 || bytes[0] != 'P' || bytes[1] != 'L' || bytes[2] != 'H' || bytes[3] != 1 ||
        bytes[4] > 1)
        return {};
    const Settings s{bytes[4] == 1, unsigned(bytes[5]) | unsigned(bytes[6]) << 8};
    return checked(s) == s ? s : Settings{};
}
inline void encode(const Settings &settings, unsigned char bytes[8])
{
    const Settings s = checked(settings);
    bytes[0] = 'P';
    bytes[1] = 'L';
    bytes[2] = 'H';
    bytes[3] = 1;
    bytes[4] = s.enabled ? 1 : 0;
    bytes[5] = static_cast<unsigned char>(s.peak & 0xffu);
    bytes[6] = static_cast<unsigned char>(s.peak >> 8);
    bytes[7] = 0;
}
inline Settings load()
{
    unsigned char bytes[8]{};
    size_t size = 0;
    if (FILE *file = std::fopen(storage::setting_file(kFile).c_str(), "rb"))
    {
        size = std::fread(bytes, 1, sizeof(bytes), file);
        std::fclose(file);
    }
    return decode(bytes, size);
}
inline bool save(const Settings &settings)
{
    unsigned char bytes[8];
    encode(settings, bytes);
    const auto path = storage::setting_file(kFile), temporary = path + ".tmp";
    FILE *file = std::fopen(temporary.c_str(), "wb");
    if (!file)
        return false;
    const bool written = std::fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes);
    const int closed = std::fclose(file);
    if (!written || closed || std::rename(temporary.c_str(), path.c_str()) != 0)
    {
        std::remove(temporary.c_str());
        return false;
    }
    return true;
}

// ---- the curve ----
// SMPTE ST 2084 (PQ): the 0..1 signal of a luminance in nits.
inline float pq_from_nits(float nits)
{
    const float y = std::pow(std::clamp(nits / 10000.0f, 0.0f, 1.0f), 0.1593017578125f);
    return std::pow((0.8359375f + 18.8515625f * y) / (1.0f + 18.6875f * y), 78.84375f);
}
// The BT.2390 EETF's highlight roll-off, applied to each PQ-coded R, G and B. With its own
// knee (1.5 * target - 0.5, relative to the source peak) its Hermite spline reduces to
//   out = min(x, knee) + third * (1 - (1 - t)^3),   t = clamp((x - knee) * inverse, 0, 1)
// where inverse = 1 / span, third = span / 3 and span = source peak - knee. That needs no
// PQ decoding, and three constants. The defaults leave every signal exactly as it was.
struct Curve
{
    float knee = 1.0f, inverse = 0.0f, third = 0.0f;
    bool active() const
    {
        return third > 0.0f;
    }
};
inline Curve curve(unsigned source_nits, unsigned target_nits)
{
    if (!source_nits || !target_nits || source_nits <= target_nits)
        return {};
    const float source = pq_from_nits(float(source_nits)),
                target = pq_from_nits(float(target_nits));
    const float span = 1.5f * (source - target);
    if (!(span > 1e-4f))
        return {};
    return {source - span, 1.0f / span, span / 3.0f};
}
// What both shaders compute, for tests.
inline float apply(const Curve &c, float x)
{
    const float u = 1.0f - std::clamp((x - c.knee) * c.inverse, 0.0f, 1.0f);
    return std::min(x, c.knee) + c.third * (1.0f - u * u * u);
}

// ---- the running stream ----
// The target is set before the stream starts; the host reports its display's peak once it
// is connected, and again when its HDR state changes. Presenters read the curve per frame.
inline std::atomic<unsigned> stream_target{0}, stream_source{0};
inline Curve stream_curve()
{
    return curve(stream_source.load(std::memory_order_relaxed),
                 stream_target.load(std::memory_order_relaxed));
}
} // namespace prosperolight::hdr
