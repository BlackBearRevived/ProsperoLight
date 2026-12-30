// ps5-native-app-boilerplate / ProsperoLight - Decoded NV12 and VideoDec2 Main10 surface contract.
// Copyright (C) 2026 ProsperoLight contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>

namespace prosperolight::postdecode
{
// Decoder owns the allocation. A lease is valid only from taking a ready
// slot through completion of the conversion command on the presentation queue.
struct Nv12Frame
{
    const void *data{};
    size_t bytes{};
    unsigned slot{}, pitch{}, rows{}; // Pitch in samples, including padding.
};

struct Nv12Pool
{
    void *base{};
    size_t bytes{}, stride{};
    unsigned width{}, height{};

    bool ten_bit{}, hdr{};

    constexpr unsigned sample_bytes() const
    {
        return ten_bit ? 2u : 1u;
    }
    constexpr bool valid() const
    {
        // Shader addresses are uint32 word indices. Keep the whole
        // allocation below 4 GiB so all byte offsets are representable too.
        return base && bytes && bytes <= UINT32_MAX && stride && stride <= bytes &&
               bytes % stride == 0 && stride % 4 == 0 && width && height && width % 4 == 0 &&
               height % 2 == 0 && (!hdr || ten_bit);
    }

    bool contains(const Nv12Frame &f) const
    {
        // Check products against the remaining space before multiplying.
        if (!valid() || f.slot >= bytes / stride || f.bytes > stride || f.pitch < width ||
            f.pitch % 4 || f.rows < height || f.rows % 2 ||
            f.rows > f.bytes / sample_bytes() / f.pitch ||
            f.rows / 2 > f.bytes / sample_bytes() / f.pitch - f.rows)
            return false;
        const auto address = reinterpret_cast<uintptr_t>(base);
        return address <= UINTPTR_MAX - bytes &&
               address + f.slot * stride == reinterpret_cast<uintptr_t>(f.data);
    }
};
} // namespace prosperolight::postdecode
