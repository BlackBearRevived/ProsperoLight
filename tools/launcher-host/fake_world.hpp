/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

// A pretend network for the launcher on the PC: a few PCs running Sunshine,
// answered by the same functions the console build calls.

#pragma once

#include "host_sleep.h"
#include "moonlight_backend.hpp"
#include "moonlight_wol.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace fake
{

struct App
{
    int id;
    std::string name;
};

struct Pc
{
    std::string address;
    std::uint16_t port = 47989;
    std::string name;
    bool online = true;
    bool paired = true;
    bool pairing_rejected = false; // it was paired, and the PC forgot this console
    bool discoverable = true;
    bool hevc = true;
    bool main10 = true;
    std::uint32_t pyrowave_profiles = 0;
    int current_app = 0;
    bool keeps_app = false; // answers a stop with "done" and keeps the app running
    std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES] = {};
    bool mac_valid = false;
    std::vector<App> apps;
    std::string paired_console_name;
    std::string identity;      // what it calls itself; "id-<name>" when empty
    std::string certificate;   // what it proves itself with
    bool one_time_pin = false; // an Apollo PC
    // A Vibepollo PC: what it says about sleep, and what it does with a request.
    bool sleep_known = false;
    bool sleep_supported = true;
    bool sleep_allowed = true;
    host_sleep_result_t sleep_answer = HOST_SLEEP_ACCEPTED;
    bool stays_awake = false; // accepts the request and goes on answering
    // A Vibepollo PC with PyroWave: what a network test of it finds.
    bool network_test = false;
    moonlight_network_outcome_t network_answer = MOONLIGHT_NETWORK_DONE;
    unsigned network_mbps = 0;
    // What the last pairing request sent; empty when the PIN is typed on the PC.
    std::string sent_one_time_pin;
    std::string sent_passphrase;
};

std::vector<Pc> &world();
// The certificates kept for saved PCs, by "address:port".
std::map<std::string, std::string> &pins();
// Ends the pairing request in flight, as Sunshine does when the PIN is typed.
void finish_pairing(bool accepted);
// Forgets the saved file, so the next launcher starts as a first run.
void erase_saved_file();
// Deterministic wake transport for model tests: no socket and no live traffic.
int send_wake(const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], const char *host,
              std::uint16_t http_base_port, moonlight_wol_send_result *out_result);
void reset_wake();
void set_wake_failure(bool fails);
int wake_sends();
int wake_last_mac_valid();
int sleep_requests(); // since reset_wake()
int network_tests();
// A network test waits at each stage until told to go on: trying, confirming, done.
void advance_network_test();
int refresh_calls();
int library_calls();
void set_library_failure(bool fails);
void reset_refresh_calls();
// Deterministic scenario controls: change one pretend PC without touching live I/O.
void set_pc_online(unsigned index, bool online);
void set_pc_mac(unsigned index, const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], bool valid);

} // namespace fake
