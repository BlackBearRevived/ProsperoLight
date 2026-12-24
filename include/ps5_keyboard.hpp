/*
 * ps5-native-app-boilerplate / ProsperoLight - Reading USB keyboards on the console.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The launcher and the stream read the keyboards in turn: each opens its own Reader
 * and closes it before the other starts. A Reader belongs to one thread at a time.
 */
#pragma once
#include "keyboard_control.hpp"
#include "native_modules.hpp"
#include <cstddef>
#include <cstdint>
#include <iterator>

extern "C"
{
    int32_t sceKeyboardInit(void);
    int32_t sceKeyboardOpen(int32_t user_id, int32_t type, int32_t index, const void *params);
    int32_t sceKeyboardRead(int32_t handle, void *data, int32_t capacity);
    int32_t sceKeyboardClose(int32_t handle);
}

namespace prosperolight::keyboard
{
struct Sample
{
    uint64_t timestamp_us;
    uint8_t intercepted;
    uint8_t reserved0[7];
    uint8_t connected;
    uint8_t reserved1[3];
    int32_t length;
    uint32_t leds;
    uint32_t modifiers;
    uint16_t keys[16];
    uint8_t reserved2[32];

    // Not taken by the PS5's own screens.
    bool usable() const
    {
        return connected && !intercepted;
    }
    State state() const
    {
        State state;
        state.modifiers = modifiers;
        std::copy(std::begin(keys), std::end(keys), state.keys);
        return state;
    }
};

static_assert(sizeof(Sample) == 96, "Keyboard state must use the verified PS5 ABI");
static_assert(offsetof(Sample, intercepted) == 0x08, "Keyboard intercepted offset must stay "
                                                     "verified");
static_assert(offsetof(Sample, connected) == 0x10, "Keyboard connected offset must stay verified");
static_assert(offsetof(Sample, length) == 0x14, "Keyboard length offset must stay verified");
static_assert(offsetof(Sample, modifiers) == 0x1c, "Keyboard modifier offset must stay verified");
static_assert(offsetof(Sample, keys) == 0x20, "Keyboard key array offset must stay verified");

// A keyboard has been connected since the app started.
inline std::atomic<bool> seen{false};

class Reader
{
  public:
    int32_t module_result = -1, init_result = -1, open_result = -1, close_result = -1;
    uint32_t opened = 0; // by the last open()
    uint32_t polls = 0, read_errors = 0;

    Reader()
    {
        std::fill(std::begin(handles_), std::end(handles_), -1);
    }
    Reader(const Reader &) = delete;
    Reader &operator=(const Reader &) = delete;
    ~Reader()
    {
        close();
    }

    // Opens every keyboard index for the user. False when none could be opened.
    bool open(int32_t user_id)
    {
        // Initialized once; like the module, it then belongs to the process.
        static int32_t initialized = -1;
        module_result = native_modules::Result(native_modules::keyboard);
        if (module_result >= 0 && initialized < 0)
            initialized = sceKeyboardInit();
        init_result = initialized;
        if (init_result < 0)
            return false;
        opened = 0;
        const uint64_t parameter = 0;
        for (size_t index = 0; index < kSlots; ++index)
        {
            const int32_t handle = sceKeyboardOpen(user_id, 0, (int32_t)index, &parameter);
            if (handle < 0)
            {
                if (!opened)
                    open_result = handle;
                continue;
            }
            handles_[index] = handle;
            if (!opened++)
                open_result = handle;
        }
        return opened != 0;
    }

    // Calls action(slot, Sample &) for everything the keyboards did since the last call.
    template <typename Action> void read(Action action)
    {
        for (unsigned slot = 0; slot < kSlots; ++slot)
        {
            if (handles_[slot] < 0)
                continue;
            ++polls;
            int count = sceKeyboardRead(handles_[slot], batch_, (int32_t)std::size(batch_));
            if (count < 0)
                ++read_errors;
            count = std::min(count, (int)std::size(batch_));
            for (int index = 0; index < count; ++index)
            {
                if (batch_[index].connected)
                    seen.store(true, std::memory_order_relaxed);
                action(slot, batch_[index]);
            }
        }
    }

    void close()
    {
        for (int32_t &handle : handles_)
        {
            if (handle < 0)
                continue;
            close_result = sceKeyboardClose(handle);
            handle = -1;
        }
    }

  private:
    int32_t handles_[kSlots];
    Sample batch_[16]{};
};
} // namespace prosperolight::keyboard
