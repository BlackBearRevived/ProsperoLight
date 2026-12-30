// SPDX-License-Identifier: MIT
#pragma once
#if PROSPEROLIGHT_UPSCALE
#ifndef PROSPEROLIGHT_UPSCALE_SHARPNESS
#define PROSPEROLIGHT_UPSCALE_SHARPNESS 50
#endif
#ifndef PROSPEROLIGHT_UPSCALE_DEBAND
#define PROSPEROLIGHT_UPSCALE_DEBAND 0
#endif
// Session-local settings. Resolve before creating GPU resources, never mid-pair.
struct UpscaleProfile
{
    enum Filter
    {
        Linear = 1,
        Cas,
        Fsr,
        Luma
    };
    Filter filter{Filter(PROSPEROLIGHT_UPSCALE)};
    unsigned sharpness{PROSPEROLIGHT_UPSCALE_SHARPNESS};
    bool deband{PROSPEROLIGHT_UPSCALE_DEBAND};
    bool preview{};
    bool operator==(const UpscaleProfile &) const = default;
    constexpr UpscaleProfile effective(bool ten_bit, bool hdr) const
    {
        if (hdr || (filter == Cas && ten_bit) || filter == Linear || sharpness > 100)
            return {Linear, 0, false};
        return *this;
    }
    constexpr bool two_pass() const
    {
        return filter == Fsr && sharpness != 0;
    }
};
static_assert(UpscaleProfile{}.sharpness <= 100, "UPSCALE_SHARPNESS requires 0..100");
#endif
