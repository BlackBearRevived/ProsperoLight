/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef PS5_AUDIO_LAYOUT_HPP
#define PS5_AUDIO_LAYOUT_HPP

#include <stdint.h>
#include <string.h>

/* Copies one decoded frame into the PS5's eight-channel AudioOut order:
 * L, R, C, LFE, side L, side R, back L, back R.
 *
 * Moonlight decodes 5.1 as FL, FR, FC, LFE, BL, BR and 7.1 as FL, FR, FC,
 * LFE, BL, BR, SL, SR. A 5.1 rear pair plays on the PS5's surround (side)
 * pair, as 5.1 receivers place it, and the back pair stays silent. In 7.1
 * the side and back pairs swap places. Stereo and anything else is copied
 * as it is, with the remaining output channels silenced. */
static inline void ps5_audio_copy_frame(const int16_t *input, unsigned input_channels,
                                        int16_t *output, unsigned output_channels)
{
    if (input_channels == 8 && output_channels == 8)
    {
        memcpy(output, input, 4 * sizeof(int16_t));
        output[4] = input[6];
        output[5] = input[7];
        output[6] = input[4];
        output[7] = input[5];
        return;
    }
    const unsigned copied = input_channels < output_channels ? input_channels : output_channels;
    memcpy(output, input, copied * sizeof(int16_t));
    if (output_channels > copied)
        memset(output + copied, 0, (output_channels - copied) * sizeof(int16_t));
}

#endif
