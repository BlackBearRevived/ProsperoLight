/*
 * ps5-native-app-boilerplate - Picture calibration: brightness, contrast, saturation and
 * colour temperature applied in the YCbCr to RGB conversion of every codec.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include "app_storage.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
namespace prosperolight::calibration
{
// Stored in its own file so the codec/host configuration layout is unchanged and older
// builds ignore it. Every value is a signed step; 0 everywhere is the standard picture.
struct Settings
{
    int brightness = 0;  // -50..50: black level, in fifths of a percent of the full scale
    int contrast = 0;    // -50..50: percent, around mid grey
    int saturation = 0;  // -100..100: percent of the colour difference
    int temperature = 0; // -50..50: negative is cooler (bluer), positive warmer (redder)
    bool operator==(const Settings &) const = default;
};
inline constexpr int kBrightnessLimit = 50, kContrastLimit = 50, kSaturationLimit = 100,
                     kTemperatureLimit = 50;

inline Settings clamped(Settings s)
{
    s.brightness = std::clamp(s.brightness, -kBrightnessLimit, kBrightnessLimit);
    s.contrast = std::clamp(s.contrast, -kContrastLimit, kContrastLimit);
    s.saturation = std::clamp(s.saturation, -kSaturationLimit, kSaturationLimit);
    s.temperature = std::clamp(s.temperature, -kTemperatureLimit, kTemperatureLimit);
    return s;
}
inline bool neutral(const Settings &s)
{
    return s == Settings{};
}

// The conversion the settings describe, on normalized SDR RGB (0..1, gamma-encoded;
// HDR streams are not calibrated):  out = gain * (contrast * (Y + saturation * (rgb - Y)) + bias).
struct Transform
{
    float contrast = 1.0f, saturation = 1.0f, bias = 0.0f;
    float gain[3] = {1.0f, 1.0f, 1.0f}; // R, G, B
};

inline Transform transform(Settings s)
{
    s = clamped(s);
    Transform t;
    t.contrast = 1.0f + float(s.contrast) / 100.0f;
    t.saturation = 1.0f + float(s.saturation) / 100.0f;
    // Contrast pivots on mid grey; brightness then lifts or lowers every level.
    t.bias = 0.5f * (1.0f - t.contrast) + float(s.brightness) / 250.0f;
    // Warmer lowers blue (and a little green); cooler lowers red. White never clips.
    const float amount = float(s.temperature < 0 ? -s.temperature : s.temperature) / 100.0f;
    const float strong = 1.0f - 0.30f * amount, weak = 1.0f - 0.10f * amount;
    if (s.temperature > 0)
    {
        t.gain[1] = weak;
        t.gain[2] = strong;
    }
    else if (s.temperature < 0)
    {
        t.gain[0] = strong;
        t.gain[1] = weak;
    }
    return t;
}

// Applies the transform to one colour, for previews and tests. Y uses Rec.709 weights,
// so scaling (rgb - Y) is the same as scaling Cb and Cr in the stream's conversion.
inline void apply(const Transform &t, float rgb[3])
{
    const float y = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    for (int i = 0; i < 3; ++i)
    {
        const float value = t.gain[i] * (t.contrast * (y + t.saturation * (rgb[i] - y)) + t.bias);
        rgb[i] = std::clamp(value, 0.0f, 1.0f);
    }
}

// A conversion matrix laid out as three vec4 columns (Y, Cb, Cr), whose first three lanes
// are output channels in `order` (indices into R, G, B; lane 3 is left alone). Contrast,
// saturation and colour gains fold into it; the bias needs luma_offset() as well.
inline void apply_matrix(const Transform &t, float columns[12], const int order[3])
{
    for (int column = 0; column < 3; ++column)
        for (int lane = 0; lane < 3; ++lane)
            columns[column * 4 + lane] *=
                t.gain[order[lane]] * t.contrast * (column == 0 ? 1.0f : t.saturation);
}

// The bias as a change of the luma offset of a conversion that computes
// Y' = (Y - offset) * scale before a matrix whose Y column apply_matrix() has scaled:
// contrast * scale * (offset - new_offset) == bias.
inline float luma_offset(const Transform &t, float offset, float scale)
{
    return offset - t.bias / (t.contrast * scale);
}

inline constexpr const char *kFile = "prosperolight-video-calibration.bin";

inline Settings decode(const unsigned char *bytes, size_t size)
{
    if (size < 8 || bytes[0] != 'P' || bytes[1] != 'L' || bytes[2] != 'K' || bytes[3] != 1)
        return {};
    Settings s;
    s.brightness = static_cast<int8_t>(bytes[4]);
    s.contrast = static_cast<int8_t>(bytes[5]);
    s.saturation = static_cast<int8_t>(bytes[6]);
    s.temperature = static_cast<int8_t>(bytes[7]);
    return clamped(s) == s ? s : Settings{};
}
inline void encode(const Settings &settings, unsigned char bytes[8])
{
    const Settings s = clamped(settings);
    bytes[0] = 'P';
    bytes[1] = 'L';
    bytes[2] = 'K';
    bytes[3] = 1;
    bytes[4] = static_cast<unsigned char>(static_cast<int8_t>(s.brightness));
    bytes[5] = static_cast<unsigned char>(static_cast<int8_t>(s.contrast));
    bytes[6] = static_cast<unsigned char>(static_cast<int8_t>(s.saturation));
    bytes[7] = static_cast<unsigned char>(static_cast<int8_t>(s.temperature));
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
} // namespace prosperolight::calibration
