/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "fake_world.hpp"

#include "console_name.h"
#include "moonlight_backend.hpp"
#include "moonlight_discovery.hpp"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <unistd.h>

namespace fake
{

namespace
{

std::mutex guard;
std::vector<Pc> pcs;
std::map<std::string, std::string> saved_pins;
std::atomic<int> pair_state{MOONLIGHT_BACKEND_PAIR_IDLE};
std::string pair_host;
std::string pair_console_name;
std::uint16_t pair_port = 0;
moonlight_backend_snapshot_t pair_snapshot;
std::vector<unsigned char> saved_file;
std::vector<unsigned char> temporary_file;
bool temporary_open = false;
std::size_t read_offset = 0;
int artwork_ready = 0;
std::atomic<int> wake_send_count{0};
std::atomic<int> wake_last_mac_valid_count{0};
std::atomic<bool> wake_failure{false};
std::atomic<int> sleep_request_count{0};
std::atomic<int> network_test_count{0};
std::atomic<int> network_test_stage{0};
std::atomic<int> refresh_call_count{0};
std::atomic<int> library_call_count{0};
std::atomic<bool> library_failure{false};

Pc *find(const char *host, std::uint16_t port)
{
    for (Pc &pc : pcs)
    {
        if (pc.address == host && pc.port == (port ? port : 47989))
            return &pc;
    }
    return nullptr;
}

int describe(const char *host, std::uint16_t port, moonlight_backend_snapshot_t *snapshot,
             bool fetch_library = true)
{
    *snapshot = {};
    std::snprintf(snapshot->host, sizeof(snapshot->host), "%s", host);
    snapshot->http_port = port;
    const Pc *pc = find(host, port);
    if (!pc || !pc->online)
    {
        snapshot->result = -1;
        std::snprintf(snapshot->error, sizeof(snapshot->error), "Connection timed out");
        return -1;
    }
    snapshot->online = 1;
    snapshot->paired = pc->paired ? 1u : 0u;
    snapshot->host_capabilities = pc->one_time_pin ? MOONLIGHT_BACKEND_HOST_ONE_TIME_PIN : 0u;
    if (pc->paired && pc->sleep_known)
        snapshot->host_capabilities |=
            MOONLIGHT_BACKEND_HOST_SLEEP_KNOWN |
            (pc->sleep_supported ? MOONLIGHT_BACKEND_HOST_SLEEP_SUPPORTED : 0u) |
            (pc->sleep_allowed ? MOONLIGHT_BACKEND_HOST_SLEEP_ALLOWED : 0u);
    if (pc->paired && pc->network_test)
        snapshot->host_capabilities |= MOONLIGHT_BACKEND_HOST_NETWORK_TEST;
    snapshot->mac_valid = pc->mac_valid ? 1u : 0u;
    std::memcpy(snapshot->mac, pc->mac, sizeof(snapshot->mac));
    snapshot->https_port = static_cast<std::uint16_t>(pc->port - 5);
    snapshot->current_app_id = pc->current_app;
    snapshot->hevc_supported = pc->hevc ? 1u : 0u;
    snapshot->main10_supported = pc->main10 ? 1u : 0u;
    snapshot->pyrowave_profiles = pc->pyrowave_profiles;
    std::snprintf(snapshot->name, sizeof(snapshot->name), "%s", pc->name.c_str());
    std::snprintf(snapshot->unique_id, sizeof(snapshot->unique_id), "%s",
                  pc->identity.empty() ? ("id-" + pc->name).c_str() : pc->identity.c_str());
    std::snprintf(snapshot->server_version, sizeof(snapshot->server_version), "7.1.431.-1");
    if (pc->paired && fetch_library)
    {
        ++library_call_count;
        if (library_failure)
        {
            std::snprintf(snapshot->error, sizeof(snapshot->error), "App list timed out");
            return 0;
        }
        snapshot->library_loaded = true;
        for (const App &app : pc->apps)
        {
            snapshot->apps.emplace_back();
            moonlight_backend_app_t &out = snapshot->apps.back();
            ++snapshot->app_count;
            out.id = app.id;
            std::snprintf(out.name, sizeof(out.name), "%s", app.name.c_str());
        }
    }
    return 0;
}

} // namespace

std::vector<Pc> &world()
{
    return pcs;
}

int network_tests()
{
    return network_test_count;
}

void advance_network_test()
{
    ++network_test_stage;
}

std::map<std::string, std::string> &pins()
{
    return saved_pins;
}

void finish_pairing(bool accepted)
{
    std::lock_guard<std::mutex> lock(guard);
    const int state = pair_state.load();
    if (state != MOONLIGHT_BACKEND_PAIR_WAITING && state != MOONLIGHT_BACKEND_PAIR_PREPARING)
        return;
    if (Pc *pc = find(pair_host.c_str(), pair_port))
    {
        pc->paired = accepted;
        if (accepted)
            pc->paired_console_name = pair_console_name;
    }
    (void)describe(pair_host.c_str(), pair_port, &pair_snapshot);
    if (!accepted)
    {
        pair_snapshot.result = -1;
        std::snprintf(pair_snapshot.error, sizeof(pair_snapshot.error),
                      state == MOONLIGHT_BACKEND_PAIR_PREPARING
                          ? "The PIN or passphrase did not match."
                          : "The PIN was not typed in time");
    }
    pair_state.store(accepted ? MOONLIGHT_BACKEND_PAIR_SUCCEEDED : MOONLIGHT_BACKEND_PAIR_FAILED);
}

void erase_saved_file()
{
    saved_file.clear();
}

int send_wake(const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], const char *, std::uint16_t,
              moonlight_wol_send_result *out_result)
{
    ++wake_send_count;
    wake_last_mac_valid_count = moonlight_wol_mac_is_valid(mac) ? 1 : 0;
    if (out_result)
    {
        *out_result = {};
        out_result->attempted_datagrams = 1;
        if (wake_failure.load())
        {
            out_result->failed_datagrams = 1;
            out_result->error = MOONLIGHT_WOL_SEND_ERROR_ALL_DATAGRAMS_FAILED;
            return 0;
        }
        out_result->successful_datagrams = 1;
        out_result->error = MOONLIGHT_WOL_SEND_ERROR_NONE;
    }
    return wake_failure.load() ? 0 : 1;
}

void reset_wake()
{
    wake_send_count = 0;
    sleep_request_count = 0;
    wake_last_mac_valid_count = 0;
    wake_failure = false;
}

void set_wake_failure(bool fails)
{
    wake_failure = fails;
}

int wake_sends()
{
    return wake_send_count.load();
}

int wake_last_mac_valid()
{
    return wake_last_mac_valid_count.load();
}

int sleep_requests()
{
    return sleep_request_count.load();
}

int refresh_calls()
{
    return refresh_call_count.load();
}

int library_calls()
{
    return library_call_count.load();
}

void set_library_failure(bool fails)
{
    library_failure = fails;
}

void reset_refresh_calls()
{
    refresh_call_count = 0;
}

void set_pc_online(unsigned index, bool online)
{
    std::lock_guard<std::mutex> lock(guard);
    if (index < pcs.size())
        pcs[index].online = online;
}

void set_pc_mac(unsigned index, const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], bool valid)
{
    std::lock_guard<std::mutex> lock(guard);
    if (index >= pcs.size())
        return;
    pcs[index].mac_valid = valid;
    if (valid)
        std::memcpy(pcs[index].mac, mac, MOONLIGHT_WOL_MAC_BYTES);
    else
        std::memset(pcs[index].mac, 0, MOONLIGHT_WOL_MAC_BYTES);
}

} // namespace fake

using namespace fake;

extern "C"
{

    int ps5_get_random(void *output, std::size_t length)
    {
        // Reproducible names, different each time a fresh preference is generated.
        static unsigned char byte = 0x42;
        std::memset(output, byte++, length);
        return 0;
    }

    int moonlight_backend_refresh(const char *host, uint16_t http_port,
                                  moonlight_backend_snapshot_t *snapshot)
    {
        ++refresh_call_count;
        usleep(2000);
        std::lock_guard<std::mutex> lock(guard);
        return describe(host, http_port, snapshot);
    }

    int moonlight_backend_health(const char *host, uint16_t http_port,
                                 moonlight_backend_snapshot_t *snapshot)
    {
        ++refresh_call_count;
        std::lock_guard<std::mutex> lock(guard);
        return describe(host, http_port, snapshot, false);
    }

    int moonlight_backend_check(const char *host, uint16_t http_port,
                                moonlight_connection_check_t *check)
    {
        std::lock_guard<std::mutex> lock(guard);
        *check = {};
        check->http_port = http_port ? http_port : 47989;
        check->https_port = static_cast<uint16_t>(check->http_port - 5);
        const fake::Pc *pc = find(host, http_port);
        if (!pc || !pc->online)
            return -1;
        check->http_answers = check->https_answers = 1;
        check->pairing = pc->paired             ? MOONLIGHT_CHECK_PAIRING_VALID
                         : pc->pairing_rejected ? MOONLIGHT_CHECK_PAIRING_INVALID
                                                : MOONLIGHT_CHECK_PAIRING_NONE;
        check->requests = check->answers = 10;
        check->average_us = 3100;
        check->minimum_us = 2000;
        check->maximum_us = 6400;
        return 0;
    }

    moonlight_backend_identity_t moonlight_backend_check_identity(const char *known_host,
                                                                  uint16_t known_port,
                                                                  const char *host,
                                                                  uint16_t http_port, uint16_t)
    {
        std::lock_guard<std::mutex> lock(guard);
        const auto pin =
            saved_pins.find(std::string(known_host) + ":" + std::to_string(known_port));
        Pc *pc = find(host, http_port);
        if (pin == saved_pins.end())
            return MOONLIGHT_BACKEND_IDENTITY_UNPAIRED;
        if (!pc || !pc->online || pc->certificate != pin->second)
            return MOONLIGHT_BACKEND_IDENTITY_REFUSED;
        saved_pins[std::string(host) + ":" + std::to_string(http_port)] = pc->certificate;
        pc->paired = true;
        return MOONLIGHT_BACKEND_IDENTITY_VERIFIED;
    }

    int moonlight_backend_pair_start(const char *host, uint16_t http_port, const char *console_name,
                                     const char *one_time_pin, const char *passphrase)
    {
        if (!console_name_valid(console_name))
            return -1;
        std::lock_guard<std::mutex> lock(guard);
        pair_host = host;
        pair_console_name = console_name;
        pair_port = http_port;
        if (Pc *pc = find(host, http_port))
        {
            pc->sent_one_time_pin = one_time_pin ? one_time_pin : "";
            pc->sent_passphrase = passphrase ? passphrase : "";
        }
        pair_state.store(one_time_pin ? MOONLIGHT_BACKEND_PAIR_PREPARING
                                      : MOONLIGHT_BACKEND_PAIR_WAITING);
        return 0;
    }

    moonlight_backend_pair_state_t
    moonlight_backend_pair_poll(moonlight_backend_snapshot_t *snapshot, char pin[5])
    {
        std::lock_guard<std::mutex> lock(guard);
        const int state = pair_state.load();
        if (pin)
            std::snprintf(pin, 5, "%s", state >= MOONLIGHT_BACKEND_PAIR_WAITING ? "4827" : "");
        if (snapshot &&
            (state == MOONLIGHT_BACKEND_PAIR_SUCCEEDED || state == MOONLIGHT_BACKEND_PAIR_FAILED))
            *snapshot = pair_snapshot;
        return static_cast<moonlight_backend_pair_state_t>(state);
    }

    int moonlight_backend_forget_pin(const char *host, uint16_t port)
    {
        std::lock_guard<std::mutex> lock(guard);
        saved_pins.erase(std::string(host) + ":" + std::to_string(port));
        if (Pc *pc = find(host, port))
            pc->paired = false;
        return 0;
    }
    int moonlight_backend_unpair(const char *host, uint16_t http_port,
                                 moonlight_backend_snapshot_t *snapshot)
    {
        usleep(2000);
        std::lock_guard<std::mutex> lock(guard);
        if (Pc *pc = find(host, http_port))
            pc->paired = false;
        return describe(host, http_port, snapshot);
    }

    int moonlight_backend_stop_app(const char *host, uint16_t http_port,
                                   moonlight_backend_snapshot_t *snapshot)
    {
        usleep(2000);
        std::lock_guard<std::mutex> lock(guard);
        if (Pc *pc = find(host, http_port); pc && !pc->keeps_app)
            pc->current_app = 0;
        return describe(host, http_port, snapshot);
    }

    moonlight_network_outcome_t moonlight_backend_test_network(
        const char *host, uint16_t http_port, const moonlight_network_options_t *options,
        moonlight::network_test::Control *control, unsigned *mbps)
    {
        *mbps = 0;
        moonlight_network_outcome_t answer = MOONLIGHT_NETWORK_NO_ANSWER;
        unsigned found = 0;
        {
            std::lock_guard<std::mutex> lock(guard);
            ++network_test_count;
            network_test_stage = 0;
            if (const fake::Pc *pc = find(host, http_port); pc && pc->online)
            {
                answer = pc->network_answer;
                found = pc->network_mbps;
            }
        }
        for (int stage = 0; (stage = network_test_stage.load()) < 2 && !control->cancel;)
        {
            control->mbps = stage ? found : options->start_mbps;
            control->confirming = stage == 1;
            usleep(1000);
        }
        if (control->cancel)
            return MOONLIGHT_NETWORK_CANCELLED;
        *mbps = answer == MOONLIGHT_NETWORK_DONE ? found : 0;
        return answer;
    }

    void moonlight_backend_cancel_network_test(moonlight::network_test::Control *control)
    {
        control->cancel = true;
    }

    host_sleep_result_t moonlight_backend_sleep(const char *host, uint16_t http_port,
                                                int confirmed_app_id)
    {
        usleep(2000);
        std::lock_guard<std::mutex> lock(guard);
        ++sleep_request_count;
        Pc *pc = find(host, http_port);
        if (!pc || !pc->online)
            return HOST_SLEEP_FAILED;
        if (pc->current_app && pc->current_app != confirmed_app_id)
            return HOST_SLEEP_BUSY;
        pc->current_app = 0;
        if (pc->sleep_answer <= HOST_SLEEP_UNANSWERED && !pc->stays_awake)
            pc->online = false;
        return pc->sleep_answer;
    }

    int moonlight_backend_fetch_app_artwork(const char *, uint16_t, uint16_t, int app_id)
    {
        usleep(1000);
        artwork_ready = app_id;
        return 0;
    }

    const unsigned char *moonlight_backend_find_app_artwork(int app_id, size_t *size)
    {
        // The picture itself is drawn by the host program: one byte stands for it.
        static unsigned char marker[1];
        marker[0] = static_cast<unsigned char>(app_id);
        const bool ready = artwork_ready == app_id;
        if (size)
            *size = ready ? 1 : 0;
        return ready ? marker : nullptr;
    }

    void moonlight_backend_clear_app_artwork(void)
    {
        artwork_ready = 0;
    }

    uint32_t moonlight_discover_hosts(moonlight_discovered_host_t *hosts, uint32_t capacity)
    {
        usleep(4000);
        std::lock_guard<std::mutex> lock(guard);
        uint32_t count = 0;
        for (const Pc &pc : pcs)
        {
            if (!pc.online || !pc.discoverable || count == capacity)
                continue;
            std::snprintf(hosts[count].address, sizeof(hosts[count].address), "%s",
                          pc.address.c_str());
            std::snprintf(hosts[count].name, sizeof(hosts[count].name), "%s", pc.name.c_str());
            hosts[count].http_port = pc.port;
            ++count;
        }
        return count;
    }

    // ---- the saved file, kept in memory ----

    int sceKernelOpen(const char *path, int flags, uint16_t)
    {
        const bool temporary = std::strstr(path, ".tmp") != nullptr;
        if (flags != 0)
        {
            temporary_file.clear();
            temporary_open = true;
            return temporary ? 4 : 5;
        }
        if (saved_file.empty())
            return -1;
        read_offset = 0;
        return 3;
    }

    int64_t sceKernelRead(int, void *data, size_t size)
    {
        const size_t left = saved_file.size() - read_offset;
        const size_t count = size < left ? size : left;
        std::memcpy(data, saved_file.data() + read_offset, count);
        read_offset += count;
        return static_cast<int64_t>(count);
    }

    int64_t sceKernelWrite(int, const void *data, size_t size)
    {
        const unsigned char *bytes = static_cast<const unsigned char *>(data);
        temporary_file.insert(temporary_file.end(), bytes, bytes + size);
        return static_cast<int64_t>(size);
    }

    int sceKernelClose(int)
    {
        return 0;
    }

    int sceKernelRename(const char *, const char *)
    {
        if (!temporary_open)
            return -1;
        saved_file = temporary_file;
        temporary_open = false;
        return 0;
    }

    int sceKernelUnlink(const char *)
    {
        return 0;
    }

} // extern "C"
