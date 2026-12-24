/*
 * ps5-native-app-boilerplate / ProsperoLight - Sends a written text to the PC.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Typing pauses between its parts and the clipboard request waits for the PC, so both
 * run on a thread of their own, one text at a time. The controller thread starts a
 * text, polls for its result and stops the sender before the stream's connection ends.
 */
#pragma once
#include "send_text.hpp"
#include <atomic>
#include <cstdint>
#include <pthread.h>

namespace prosperolight::send_text
{
class Sender
{
  public:
    struct Calls
    {
        int (*type)(const char *text, unsigned length); // 0: the part was queued
        int (*copy)(void *context, const char *text, size_t length);
        void (*interrupt)(); // makes a copy that waits return
        void (*resume)();    // allows requests again after interrupt
        void (*pause)();     // between two parts
        void *context;       // for copy; must outlive stop()
    };
    struct Result
    {
        Action action;
        int code; // what the call returned; 0 worked
    };

    ~Sender()
    {
        stop();
    }

    bool busy() const
    {
        return started_;
    }
    /* Sends its own copy of the text. False while another one is on its way, or when
     * the thread cannot start. */
    bool start(Action action, const Text &text, const Calls &calls)
    {
        if (started_ || text.empty())
            return false;
        action_ = action;
        text_ = text;
        calls_ = calls;
        code_ = 0;
        cancel_.store(false, std::memory_order_relaxed);
        finished_.store(false, std::memory_order_relaxed);
        pthread_attr_t attributes;
        if (pthread_attr_init(&attributes) == 0)
        {
            // The TLS handshake of the clipboard request needs the room.
            (void)pthread_attr_setstacksize(&attributes, 512u * 1024u);
            started_ = pthread_create(&thread_, &attributes, run, this) == 0;
            (void)pthread_attr_destroy(&attributes);
        }
        if (!started_)
            text_.clear();
        return started_;
    }
    /* True once for each text, when it is sent or has failed. */
    bool poll(Result &result)
    {
        if (!started_ || !finished_.load(std::memory_order_acquire))
            return false;
        (void)pthread_join(thread_, nullptr);
        started_ = false;
        result = {action_, code_};
        return true;
    }
    /* Gives up on a text that is on its way. Nothing uses the calls afterwards. */
    void stop()
    {
        if (!started_)
            return;
        cancel_.store(true, std::memory_order_relaxed);
        if (action_ == ActionCopy)
            calls_.interrupt();
        (void)pthread_join(thread_, nullptr);
        if (action_ == ActionCopy)
            calls_.resume();
        started_ = false;
    }

  private:
    static void *run(void *self)
    {
        static_cast<Sender *>(self)->send();
        return nullptr;
    }
    void send()
    {
        if (action_ == ActionCopy)
            code_ = calls_.copy(calls_.context, text_.bytes, text_.length);
        else
            for (size_t at = 0; at < text_.length && code_ == 0;)
            {
                if (at)
                    calls_.pause();
                if (cancel_.load(std::memory_order_relaxed))
                    break;
                const size_t part = part_size(text_.bytes + at, text_.length - at);
                code_ = part ? calls_.type(text_.bytes + at, (unsigned)part) : -1;
                at += part;
            }
        text_.clear();
        finished_.store(true, std::memory_order_release);
    }

    pthread_t thread_{};
    bool started_ = false;
    std::atomic<bool> cancel_{false}, finished_{false};
    // The thread's while it runs.
    Action action_ = ActionType;
    Text text_;
    Calls calls_{};
    int code_ = 0;
};
} // namespace prosperolight::send_text
