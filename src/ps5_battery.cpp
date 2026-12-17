/*
 * ps5-native-app-boilerplate - DualSense battery for the PC, through the battery helper.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "ps5_battery.hpp"
#include "battery_preferences.hpp"
#include "ps5_dualsense.hpp"
#include "lan_http_report.hpp"
#include <Limelight.h>

#include <array>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>

static_assert(prosperolight::battery::StateUnknown == LI_BATTERY_STATE_UNKNOWN);
static_assert(prosperolight::battery::StateDischarging == LI_BATTERY_STATE_DISCHARGING);
static_assert(prosperolight::battery::StateCharging == LI_BATTERY_STATE_CHARGING);
static_assert(prosperolight::battery::StateFull == LI_BATTERY_STATE_FULL);
static_assert(prosperolight::battery::PercentageUnknown == LI_BATTERY_PERCENTAGE_UNKNOWN);

extern "C"
{
    int sceNetConnect(int socket, const void *address, std::uint32_t address_length);
    int sceNetSend(int socket, const void *data, std::size_t length, int flags);
    int sceNetRecv(int socket, void *data, std::size_t length, int flags);
    int sceNetSetsockopt(int socket, int level, int option, const void *value, std::uint32_t size);
    int sceNetSocket(const char *name, int domain, int type, int protocol);
    int sceNetSocketClose(int socket);
}

namespace prosperolight::battery
{
namespace
{
using Clock = std::chrono::steady_clock;

constexpr uint16_t LoaderPort = 9021;
// The helper takes a moment to start after it is sent: retry every second
// before treating it as missing.
constexpr auto StartupGrace = std::chrono::seconds(10);
constexpr auto StartupRetry = std::chrono::seconds(1);
// A helper that stopped answering is sent again at most this often.
constexpr auto RelaunchInterval = std::chrono::seconds(60);
constexpr int SocketTimeoutUs = 1000000;
constexpr std::size_t MaxReply = 16384;
// Replies the helper cannot have sent, in a row, before it is treated as not working.
constexpr unsigned MaxInvalidReplies = 3;

struct Pad
{
    uint32_t device_id = 0;
    bool tracked = false, stale = false, real = false, sent_valid = false;
    Report latest, sent;
};

std::mutex mutex;
std::condition_variable wake;
std::thread worker;
bool running = false, enabled = false, poke = false;
std::string helper;
Pad pads[dualsense::MaxControllers];

struct NetAddress
{
    std::uint8_t length;
    std::uint8_t family;
    std::uint16_t port;
    std::uint32_t address;
    std::uint16_t virtual_port;
    std::uint8_t zero[6];
};

class Socket
{
  public:
    explicit Socket(const char *name) : socket_(sceNetSocket(name, 2, 1, 6))
    {
    }
    ~Socket()
    {
        if (socket_ >= 0)
            (void)sceNetSocketClose(socket_);
    }
    Socket(const Socket &) = delete;
    Socket &operator=(const Socket &) = delete;

    // Connects to 127.0.0.1:`port` with bounded send, receive and connect times.
    bool Connect(uint16_t port)
    {
        if (socket_ < 0)
            return false;
        constexpr int socket_level = 0xffff;
        for (const int option : {0x1105, 0x1106, 0x1109})
            if (sceNetSetsockopt(socket_, socket_level, option, &SocketTimeoutUs,
                                 sizeof(SocketTimeoutUs)) < 0)
                return false;
        const NetAddress endpoint{
            sizeof(NetAddress), 2, static_cast<std::uint16_t>((port << 8) | (port >> 8)),
            0x0100007f,         0, {0}};
        return sceNetConnect(socket_, &endpoint, sizeof(endpoint)) >= 0;
    }
    bool SendAll(const void *data, std::size_t size)
    {
        auto *bytes = static_cast<const char *>(data);
        while (size != 0)
        {
            const int sent = sceNetSend(socket_, bytes, size, 0);
            if (sent <= 0 || static_cast<std::size_t>(sent) > size)
                return false;
            bytes += sent;
            size -= static_cast<std::size_t>(sent);
        }
        return true;
    }
    // Everything until the peer closes, at most MaxReply bytes.
    bool ReceiveAll(std::string &reply)
    {
        std::array<char, 2048> buffer{};
        for (;;)
        {
            const int count = sceNetRecv(socket_, buffer.data(), buffer.size(), 0);
            if (count == 0)
                return true;
            if (count < 0 || reply.size() + static_cast<std::size_t>(count) > MaxReply)
                return false;
            reply.append(buffer.data(), static_cast<std::size_t>(count));
        }
    }

  private:
    int socket_;
};

// Streams the helper to the payload loader, which starts it. A helper that is
// already running sees its port taken and exits, so sending twice is harmless.
bool LaunchHelper(const std::string &path)
{
    const int file = open(path.c_str(), O_RDONLY);
    if (file < 0)
    {
        prosperolight_debug_line("battery", "helper %s not found", path.c_str());
        return false;
    }
    Socket socket("battery_helper");
    bool sent = socket.Connect(LoaderPort);
    std::size_t total = 0;
    std::array<char, 4096> buffer{};
    while (sent)
    {
        const auto count = read(file, buffer.data(), buffer.size());
        if (count == 0)
            break;
        sent = count > 0 && socket.SendAll(buffer.data(), static_cast<std::size_t>(count));
        total += count > 0 ? static_cast<std::size_t>(count) : 0;
    }
    (void)close(file);
    prosperolight_debug_line("battery", "helper sent to the payload loader: %s (%zu bytes)",
                             sent ? "ok" : "failed", total);
    return sent;
}

enum class Outcome
{
    Answered,
    Unreachable,
};

Outcome Ask(uint32_t device_id, Parsed &parsed)
{
    Socket socket("battery_query");
    if (!socket.Connect(ServicePort))
        return Outcome::Unreachable;
    const std::string request = "GET " + DevicePath(device_id) +
                                " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
    std::string reply;
    if (!socket.SendAll(request.data(), request.size()) || !socket.ReceiveAll(reply))
        return Outcome::Unreachable;
    parsed = ParseDeviceReply(reply);
    return Outcome::Answered;
}

// The helper could not be sent, does not answer or answers nonsense: every pad
// goes back to an unknown battery, as without the feature, and Settings learns
// that the helper is not working. Called with the mutex held.
void Fail(const char *reason)
{
    for (Pad &pad : pads)
    {
        pad.latest = {};
        pad.real = false;
    }
    if (battery_helper_state.exchange(BatteryHelperState::Failed) != BatteryHelperState::Failed)
        prosperolight_debug_line("battery", "helper not working (%s): battery unknown", reason);
}

void Worker()
{
    std::unique_lock lock(mutex);
    const std::string path = helper;
    lock.unlock();
    auto launched = Clock::now();
    bool helper_sent = LaunchHelper(path);
    lock.lock();
    if (!helper_sent)
        Fail("not sent");
    unsigned invalid_replies = 0;
    while (running)
    {
        auto next = std::chrono::seconds(PollSeconds);
        for (unsigned slot = 0; slot < dualsense::MaxControllers && running; ++slot)
        {
            if (!pads[slot].tracked || pads[slot].stale)
                continue;
            const uint32_t device_id = pads[slot].device_id;
            lock.unlock();
            Parsed parsed;
            const Outcome outcome = Ask(device_id, parsed);
            const auto now = Clock::now();
            const bool starting = helper_sent && now - launched < StartupGrace;
            bool relaunched = false;
            if (outcome == Outcome::Unreachable && !starting && now - launched >= RelaunchInterval)
            {
                launched = now;
                helper_sent = LaunchHelper(path);
                relaunched = helper_sent;
            }
            lock.lock();
            if (outcome == Outcome::Unreachable)
            {
                if (starting || relaunched)
                    next = std::min<std::chrono::seconds>(next, StartupRetry);
                else
                    Fail(helper_sent ? "no answer" : "not sent");
                continue;
            }
            if (parsed.answer == Answer::Invalid)
            {
                if (++invalid_replies >= MaxInvalidReplies)
                    Fail("invalid replies");
                continue;
            }
            invalid_replies = 0;
            if (battery_helper_state.exchange(BatteryHelperState::Working) !=
                BatteryHelperState::Working)
                prosperolight_debug_line("battery", "helper answering");
            Pad &pad = pads[slot];
            if (!pad.tracked || pad.device_id != device_id)
                continue; // the slot changed while the helper was asked
            switch (parsed.answer)
            {
            case Answer::Reading:
                pad.latest = parsed.report;
                pad.real = true;
                break;
            case Answer::NoBattery:
            case Answer::Invalid:
                pad.latest = {};
                pad.real = false;
                break;
            case Answer::Stale:
                pad.stale = true;
                prosperolight_debug_line("battery", "slot=%u device=%08x is gone", slot,
                                         static_cast<unsigned>(device_id));
                break;
            }
        }
        wake.wait_for(lock, next, [] { return !running || poke; });
        poke = false;
    }
}
} // namespace

void Start(bool enable, const char *helper_path)
{
    Stop();
    std::lock_guard lock(mutex);
    for (Pad &pad : pads)
        pad = {};
    enabled = enable;
    prosperolight_debug_line("battery", "send battery to PC: %s", enable ? "on" : "off");
    if (!enable || !helper_path)
        return;
    battery_helper_state = BatteryHelperState::NotTried;
    helper = helper_path;
    running = true;
    poke = false;
    worker = std::thread(Worker);
}

void Stop()
{
    {
        std::lock_guard lock(mutex);
        running = false;
        wake.notify_all();
    }
    if (worker.joinable())
        worker.join();
}

void Track(unsigned slot, uint32_t device_id)
{
    if (slot >= dualsense::MaxControllers)
        return;
    std::lock_guard lock(mutex);
    Pad &pad = pads[slot];
    if (pad.tracked && pad.device_id == device_id && !pad.stale)
        return;
    pad.device_id = device_id;
    pad.tracked = true;
    pad.stale = false;
    pad.real = false;
    pad.latest = {};
    prosperolight_debug_line("battery", "slot=%u device=%08x", slot,
                             static_cast<unsigned>(device_id));
    poke = true;
    wake.notify_all();
}

void Forget(unsigned slot)
{
    if (slot >= dualsense::MaxControllers)
        return;
    std::lock_guard lock(mutex);
    pads[slot] = {};
}

bool Stale(unsigned slot)
{
    std::lock_guard lock(mutex);
    return slot < dualsense::MaxControllers && enabled && pads[slot].stale;
}

bool Take(unsigned slot, Report &report, bool force)
{
    if (slot >= dualsense::MaxControllers)
        return false;
    std::lock_guard lock(mutex);
    Pad &pad = pads[slot];
    report = pad.latest;
    if (!force && pad.sent_valid && pad.sent == report)
        return false;
    pad.sent = report;
    pad.sent_valid = true;
    if (enabled)
        prosperolight_debug_line("battery", "slot=%u event state=%u level=%u%s", slot, report.state,
                                 report.percentage, pad.real ? "" : " (no helper reading)");
    return true;
}

bool Known(unsigned slot)
{
    std::lock_guard lock(mutex);
    return slot < dualsense::MaxControllers && pads[slot].real;
}
} // namespace prosperolight::battery
