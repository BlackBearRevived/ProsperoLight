/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "bitrate_suggestion.hpp"
#include "game_library.hpp"
#include "game_settings.hpp"
#include "moonlight_backend.hpp"
#include "moonlight_config.hpp"
#include "moonlight_discovery.hpp"
#include "moonlight_health.hpp"
#include "moonlight_stream.hpp"

#include <pthread.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace launcher
{

// What the launcher last learned about one saved PC.
struct HostStatus
{
    bool known = false; // false until the PC has answered or failed once
    bool online = false;
    bool paired = false;
    bool one_time_pin = false;  // the PC can create a PIN to be typed here
    bool sleep_request = false; // its host can be asked to put the PC to sleep
    bool network_test = false;  // its host can send test packets
    unsigned app_count = 0;
    int current_app_id = 0;
    char running[64] = {}; // name of the app Sunshine is running, when it is in the list
};

enum class NoticeKind
{
    info,
    success,
    warning,
    error,
};

// One message for the player: the outcome of something they asked for.
struct Notice
{
    NoticeKind kind = NoticeKind::info;
    std::string title;
    std::string body;
    float seconds = 0.0f; // how long it stays; 0: the usual time for its kind
};

// One app's box art, decoded: RGBA, top row first.
struct ArtworkImage
{
    int app_id = 0;
    int width = 0;
    int height = 0;
    std::vector<unsigned char> rgba;
};

// Turns the picture the host sent (PNG, JPEG or WebP) into pixels. It runs on the worker thread.
using ArtworkDecoder = bool (*)(const unsigned char *picture, std::size_t size,
                                ArtworkImage *image);
using WakeSender = int (*)(const std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES], const char *host,
                           std::uint16_t http_base_port, moonlight_wol_send_result *out_result);

// The job the player is waiting for, if any.
enum class Busy
{
    none,
    searching,
    refreshing,
    unpairing,
    stopping,
    waking,
    testing, // the connection check or the network test
};

// What a connection check of one PC found.
struct ConnectionCheck
{
    std::string name;
    moonlight_connection_check_t result{};
};

// What a network test of one PC found. Nothing has been changed yet.
struct NetworkTest
{
    std::string name;
    std::string host;
    std::uint16_t port = 0;
    moonlight_network_outcome_t outcome = MOONLIGHT_NETWORK_CANCELLED;
    unsigned mbps = 0;         // the highest reliable bitrate, with MOONLIGHT_NETWORK_DONE
    unsigned current_mbps = 0; // what PyroWave uses for this PC now
};

// The wake request is queued/running, then the launcher watches for recovery.
enum class WakeState : std::uint8_t
{
    none,
    sending,
    checking,
};

// The sleep request is queued/running, then the launcher watches the PC go offline.
enum class SleepState : std::uint8_t
{
    none,
    sending,
    checking,
};

// Everything the launcher knows and does, with no drawing in it: saved PCs
// and settings, Sunshine's state, pairing, and the requests that reach the
// network. Requests run one at a time on a worker thread, so the screen keeps
// moving while a PC is slow to answer; Poll() applies what they return.
// A newer release the prosperostore.net catalog lists
// (self_update.h of the boilerplate's update-check kit).
struct UpdateOffer
{
    bool installable = false; // the app can download and install it by itself
    char version[40] = {};    // the release's name, for display
    std::uint64_t size = 0;   // the ZIP's size in bytes; 0 when the catalog doesn't say
    // What the developer wrote on the release, as the catalog gives it: plain
    // text, lines split by '\n', list items starting "- ". Empty when there is
    // none; truncated when the catalog cut it (the rest is on the app's page).
    std::string notes;
    bool notes_truncated = false;
};

enum class UpdatePhase : std::uint8_t
{
    idle,
    starting,    // starting the helper
    downloading, // done/total are bytes of the archive
    unpacking,   // done/total are bytes unpacked
    ready,       // staged and checked: apply or cancel
    applying,    // the helper has the go-ahead: the app closes
    cancelled,
    failed, // error says why; nothing was changed
};

struct UpdateProgress
{
    UpdatePhase phase = UpdatePhase::idle;
    std::uint64_t done = 0;
    std::uint64_t total = 0; // 0 while it isn't known
    char time_left[32] = {}; // "about 20 s left"; empty until it can be said
    char error[160] = {};
};

// What installs the offered release. begin starts the download and the staging
// on a thread of its own; poll is cheap, for every frame; cancel leaves the
// app untouched; apply gives the go-ahead once staged (true: close the app
// now); finish comes after a cancel or a failure, before beginning again.
struct UpdateActions
{
    bool (*begin)() = nullptr;
    void (*poll)(UpdateProgress *progress) = nullptr;
    void (*cancel)() = nullptr;
    bool (*apply)() = nullptr;
    void (*finish)() = nullptr;
};

class Model
{
    bool session_only_ = false;

  public:
    Model() = default;
    Model(const Model &) = delete;
    Model &operator=(const Model &) = delete;
    ~Model();

    void Initialize(std::uint64_t now_ms);
    void set_session_only(bool value)
    {
        session_only_ = value;
    }
    bool session_only() const
    {
        return session_only_;
    }
    void Poll(std::uint64_t now_ms);
    // Finishes the request in flight and saves pending settings.
    void Shutdown();

    // ---- what is known ----
    const moonlight_config_t &config() const
    {
        return config_;
    }
    const char *console_name() const
    {
        return console_name_.c_str();
    }
    const moonlight_config_host_t *selected_host() const;
    // Sunshine's state on the selected PC; valid() is false until it answered.
    const moonlight_backend_snapshot_t &backend() const
    {
        return backend_;
    }
    bool backend_valid() const
    {
        return backend_valid_;
    }
    HostStatus host_status(unsigned index) const;
    bool reconnecting() const
    {
        return health_.Reconnecting();
    }
    Busy busy() const;
    WakeState wake_state() const
    {
        return wake_state_;
    }
    // True only for a selected saved PC known offline with a valid stored MAC
    // and no wake request already in flight or queued.
    bool can_wake_selected() const;
    SleepState sleep_state() const
    {
        return sleep_state_;
    }
    // The selected PC is online and paired, its host has the sleep request, and
    // nothing else is being asked of it.
    bool can_sleep_selected() const;
    // Changes whenever the PC list, a PC's state or the app list changed.
    unsigned revision() const
    {
        return revision_;
    }
    unsigned selected_app() const
    {
        return selected_app_;
    }
    void SelectApp(unsigned index);

    // ---- the Games page's list ----
    // The apps it shows, in its order: positions in backend().apps.
    const std::vector<unsigned> &shown_apps() const
    {
        return shown_apps_;
    }
    // Where the selected app is in shown_apps(); 0 when that is empty.
    unsigned selected_position() const;
    prosperolight::game_library::Sort sort() const
    {
        return library_.sort;
    }
    bool show_hidden() const
    {
        return library_.show_hidden;
    }
    bool is_favourite(unsigned index) const;
    bool is_hidden(unsigned index) const;
    // Each is saved for this PC at once. On failure a notice says so and nothing changes.
    void SetSort(prosperolight::game_library::Sort sort);
    void SetShowHidden(bool show);
    // Lists only the apps whose name contains the text, until it is empty or another PC is
    // selected. Not saved.
    void SetSearch(const std::string &text);
    const std::string &search() const
    {
        return search_;
    }
    // These two are about the selected app.
    void SetFavourite(bool favourite);
    void SetHidden(bool hidden);

    // ---- settings of one game (game_settings.hpp) ----
    bool has_game_settings(unsigned index) const;
    // The selected app's own values.
    prosperolight::game_settings::Settings GameSettings() const;
    // Saved at once, like the favourites.
    bool SetGameSettings(const prosperolight::game_settings::Settings &settings);
    // What the selected PC would stream a game with that has these values.
    moonlight_stream_options_t
    StreamOptionsWith(const prosperolight::game_settings::Settings &settings) const;

    // ---- pairing ----
    bool pairing() const
    {
        return pairing_requested_ || pairing_active_;
    }
    // Empty until Sunshine is ready for it.
    const char *pairing_pin() const
    {
        return pairing_pin_;
    }
    // The PIN came from the PC: there is none to show. Stays set until the next pairing.
    bool pairing_with_one_time_pin() const
    {
        return one_time_pairing_;
    }
    float pairing_seconds_left() const;

    // ---- requests ----
    void SelectHost(unsigned index);
    // A notice from outside the model: why a forwarded launch did not start.
    void ShowNotice(NoticeKind kind, std::string title, std::string body = {}, float seconds = 0.0f)
    {
        Notify(kind, std::move(title), std::move(body), seconds);
    }
    void Refresh(bool discover);
    // With a one-time PIN and its passphrase from the PC, or without either to
    // show a PIN that is typed on the PC.
    void StartPairing(const char *one_time_pin = nullptr, const char *passphrase = nullptr);
    void Unpair();
    void RemoveHost();
    // On failure *error says what to type instead.
    bool AddHost(const char *text, std::string *error);
    bool SetPort(const char *text, std::string *error);
    // Affects the next pairing only. A failed save keeps the previous name.
    bool SetConsoleName(const char *name);
    void StopApp();
    // Queues one non-blocking wake request for the selected offline PC. Does
    // nothing when can_wake_selected() is false or a wake is already active.
    void WakeSelectedHost();
    // Asks the selected PC once to go to sleep. confirmed_app_id is the running app the
    // player chose to quit for it, or 0.
    void SleepSelectedHost(int confirmed_app_id);
    // Wakes the selected PC once if it turns out to be offline, when its
    // settings ask for it. Called at the app's start only; selecting another
    // PC, or an answer from this one, calls it off.
    void ArmStartWake();
    // The start's wake packet is still to be decided on or sent.
    bool start_wake_pending() const
    {
        return start_wake_ == StartWake::armed || start_wake_ == StartWake::sending;
    }
    // The start's wake packet went out to the selected PC.
    bool start_wake_sent() const
    {
        return start_wake_ == StartWake::sent;
    }
    // True when the stream may start; otherwise a notice says why not.
    bool RequestStream();
    bool ResolveStreamOptions(moonlight_stream_options_t &options, std::string &error) const;
    // Settings: change the returned config, then call SettingsChanged().
    moonlight_config_t &settings()
    {
        return config_;
    }
    void SettingsChanged();
    // The codec the settings stream with, and the bitrate they give the selected PC:
    // its own for that codec, or the global one, which a PyroWave preset can set.
    unsigned stream_codec() const
    {
        return moonlight::streamed_codec(config_.video_codec, config_.hdr_enabled != 0);
    }
    unsigned global_bitrate_mbps() const;
    unsigned stream_bitrate_mbps() const;
    // moonlight::bitrate_preset::Preset; Custom while saved settings do not count.
    unsigned bitrate_preset() const
    {
        return session_only_ ? static_cast<unsigned>(moonlight::bitrate_preset::Custom)
                             : prosperolight::client_preferences().bitrate_preset;
    }
    // The saved PC at this address, or null.
    const moonlight_config_host_t *FindHost(const std::string &address, std::uint16_t port) const;
    // Saves a suggested bitrate for its PC and codec, or for its game, only.
    bool SaveSuggestedBitrate(const moonlight::BitrateOffer &offer);

    // Asks the selected PC a few short questions; it starts and stops nothing.
    void CheckConnection();
    // The answer, once.
    bool TakeConnectionCheck(ConnectionCheck *check);

    // The selected PC is online and paired, its host can send test packets, and nothing
    // else is being asked of it.
    bool can_test_network() const;
    // Looks for the highest PyroWave bitrate the network carries; it changes nothing.
    void TestNetwork();
    bool testing_network() const;
    // The bitrate being tried (0: none yet), and whether it is being confirmed.
    unsigned network_test_mbps() const
    {
        return network_control_.mbps;
    }
    bool network_test_confirming() const
    {
        return network_control_.confirming;
    }
    void CancelNetworkTest();
    // What the test found, once, also when it was cancelled.
    bool TakeNetworkTest(NetworkTest *test);

    // ---- box art ----
    void set_artwork_decoder(ArtworkDecoder decoder)
    {
        artwork_decoder_ = decoder;
    }
    // Runs first on every worker thread. On the console it moves the thread
    // off the screen's CPU: threads there are never time-sliced, and a TLS
    // request froze the screen for a second.
    // Asks the catalog whether a newer version exists; true with its name in
    // version. It blocks for as long as the network takes, so it runs on the
    // worker, once, when nothing else is waiting.
    using UpdateCheck = bool (*)(UpdateOffer *offer);
    void set_update_check(UpdateCheck check)
    {
        update_check_ = check;
    }
    using WorkerStart = void (*)();
    void set_worker_start(WorkerStart start)
    {
        worker_start_ = start;
    }
    // The host launcher injects its deterministic sender; the console default
    // is the production IPv4 sender and runs only on the worker.
    void set_wake_sender(WakeSender sender)
    {
        wake_sender_ = sender ? sender : moonlight_wol_send;
    }
    // Asks for one app's box art from the selected PC (once per app).
    void RequestArtwork(int app_id);
    // The view let go of this poster: it may be asked for again.
    void ForgetArtwork(int app_id);
    // The next picture that arrived, if any.
    bool TakeArtwork(ArtworkImage *image);

    std::vector<Notice> TakeNotices();
    // A newer release the app can install by itself, once, when the catalog's
    // answer has come. One it cannot install is a notice instead.
    bool TakeUpdateOffer(UpdateOffer *offer);

  private:
    enum class JobKind
    {
        none,
        discover,
        refresh, // the selected PC, asked for by the player
        health,  // the selected PC, on a timer
        wake,    // the selected offline PC, once
        sweep,   // another saved PC, for the list
        unpair,
        stop,
        artwork,
        update,  // is there a newer version: once, when idle
        check,   // the connection check of the selected PC
        sleep,   // the selected PC, once
        network, // the network test of the selected PC
    };
    using Picture = std::shared_ptr<const std::vector<unsigned char>>;
    struct Job
    {
        JobKind kind = JobKind::none;
        char host[MOONLIGHT_CONFIG_ADDRESS_SIZE] = {};
        std::uint16_t port = 0;
        std::uint16_t https_port = 0;
        int app_id = 0;
        std::uint8_t mac[MOONLIGHT_WOL_MAC_BYTES] = {};
        bool announce = false;     // tell the player when the PC does not answer
        bool catalog_only = false; // box art for the forwarder catalog: saved, not shown
        moonlight_network_options_t network{};
        Picture picture; // box art already fetched: decoded, not asked for again
        // The other saved PCs, to recognize one that has moved to this address.
        std::vector<moonlight_config_host_t> saved;
    };
    struct JobResult
    {
        int result = 0;
        moonlight_backend_snapshot_t snapshot{};
        moonlight_discovered_host_t found[MOONLIGHT_DISCOVERY_MAX_HOSTS]{};
        std::uint32_t found_count = 0;
        ArtworkImage image;
        Picture picture;
        moonlight_wol_send_result wake{};
        moonlight_connection_check_t check{};
        host_sleep_result_t sleep = HOST_SLEEP_FAILED;
        moonlight_network_outcome_t network = MOONLIGHT_NETWORK_NO_ANSWER;
        unsigned network_mbps = 0;
    };
    struct StatusEntry
    {
        char host[MOONLIGHT_CONFIG_ADDRESS_SIZE] = {};
        std::uint16_t port = 0;
        HostStatus status;
    };
    static void *Worker(void *self);
    void Run(const Job &job, JobResult *result);
    void RecognizeSavedPc(const Job &job, JobResult *result);
    bool StartNext();
    void Apply(const Job &job, JobResult &result);
    void ApplyDiscovery(const JobResult &result);
    bool ApplySelected(const Job &job, const JobResult &result);
    bool ApplyWake(const Job &job, const JobResult &result);
    void ClearWakeState();
    void ApplySleep(const Job &job, host_sleep_result_t result);
    void AdvanceStartWake(bool online);
    void PollPairing();
    void QueueSelectedRefresh(bool announce = false);
    void QueueSweep();
    void DropSelectedRequests();
    void ResetSelected();
    bool IsSelected(const char *host, std::uint16_t port) const;
    // Both return whether anything the screens show has changed.
    bool Remember(const char *host, std::uint16_t port, const moonlight_backend_snapshot_t &state,
                  bool online);
    bool Upsert(const char *host, std::uint16_t port, const moonlight_backend_snapshot_t &state);
    bool BelongsToSavedPc(const char *host, std::uint16_t port,
                          const moonlight_backend_snapshot_t &state) const;
    void ForgetReplacedPins(const moonlight_config_t &before);
    void Notify(NoticeKind kind, std::string title, std::string body = {}, float seconds = 0.0f);
    // Writes the PC's app list where forwarder tools read it.
    void PublishCatalog(const char *host, std::uint16_t port,
                        const moonlight_backend_snapshot_t &state);
    void Save();
    // Works out shown_apps_ again after the app list or the library changed.
    void ArrangeApps();
    // The same, with the selection kept on `app`, or at its position when it is not listed.
    void ArrangeAround(const moonlight_backend_app_t &app, unsigned position);
    moonlight_backend_app_t SelectedApp() const;
    bool KeepLibrary(prosperolight::game_library::Library changed);
    ConnectionCheck checked_;
    bool check_ready_ = false;
    moonlight::network_test::Control network_control_;
    NetworkTest tested_; // filled in when the test starts, but for what it finds
    bool test_ready_ = false;

    moonlight_config_t config_{};
    std::string console_name_;
    bool console_name_pending_ = false;
    moonlight_backend_snapshot_t backend_{};
    bool backend_valid_ = false;
    MoonlightHealthState health_{};
    std::uint64_t health_due_ms_ = 0;
    std::uint64_t library_due_ms_ = 0;
    std::uint64_t now_ms_ = 0;
    WakeState wake_state_ = WakeState::none;
    std::uint64_t wake_check_deadline_ms_ = 0;
    SleepState sleep_state_ = SleepState::none;
    std::uint64_t sleep_check_deadline_ms_ = 0;
    enum class StartWake : std::uint8_t
    {
        off,
        armed,   // waiting to learn whether the PC is offline
        sending, // the packet is queued or on its way
        sent,
    };
    StartWake start_wake_ = StartWake::off;
    unsigned selected_app_ = 0;
    // The selected PC's library, the file it came from, and each app's entry in it (or -1).
    prosperolight::game_library::Library library_;
    std::string library_path_;
    std::vector<int> app_entries_;
    // Its games' own settings, kept in step with the library.
    prosperolight::game_settings::Store game_settings_;
    std::vector<int> setting_entries_;
    std::vector<unsigned> shown_apps_;
    std::string search_;
    int asked_app_ = 0; // selected although it is hidden, by a forwarder: listed too
    unsigned revision_ = 1;
    std::vector<StatusEntry> statuses_;
    std::vector<Notice> notices_;

    // The worker and what waits for it.
    bool worker_active_ = false;
    volatile int worker_done_ = 0;
    pthread_t worker_{};
    Job job_{};
    JobResult result_{};
    std::deque<Job> requests_; // asked for by the player: before everything else
    std::deque<Job> sweeps_;
    std::deque<int> artwork_wanted_;
    std::vector<int> artwork_asked_;
    std::deque<ArtworkImage> artwork_ready_;
    // The selected PC's box art as it sent it, oldest first, so a poster the view let go of is
    // decoded again rather than fetched. Bounded in bytes: the whole app shares a 128 MiB heap.
    std::map<int, Picture> pictures_;
    std::deque<int> picture_order_;
    std::size_t picture_bytes_ = 0;
    void KeepPicture(int app_id, Picture picture);
    // Box art the forwarder catalog lacks, fetched when nothing else waits.
    std::deque<int> catalog_wanted_;
    std::vector<int> catalog_asked_;
    ArtworkDecoder artwork_decoder_ = nullptr;
    WorkerStart worker_start_ = nullptr;
    WakeSender wake_sender_ = moonlight_wol_send;
    UpdateCheck update_check_ = nullptr;
    bool update_checked_ = false;
    // The update check runs on a thread of its own: when the catalog cannot be
    // reached its network wait lasts a minute, and nothing (a stream starting,
    // the launcher closing) waits for it. The thread keeps its own reference.
    struct UpdateTask
    {
        UpdateCheck check = nullptr;
        WorkerStart start = nullptr;
        bool available = false;
        UpdateOffer offer;
        int done = 0; // set, with release, once available and offer are written
    };
    static void *UpdateWorker(void *held);
    void StartUpdateCheck();
    void ApplyUpdate(bool available, const UpdateOffer &offer);
    std::shared_ptr<UpdateTask> update_task_;
    UpdateOffer update_offer_;
    bool update_offered_ = false;

    bool pairing_requested_ = false;
    bool pairing_active_ = false;
    moonlight_backend_pair_state_t pairing_state_ = MOONLIGHT_BACKEND_PAIR_IDLE;
    std::uint64_t pairing_started_ms_ = 0;
    char pairing_pin_[5] = {};
    // Kept only until the pairing worker has them; never saved or logged.
    std::string one_time_pin_;
    std::string one_time_passphrase_;
    bool one_time_pairing_ = false;

    bool save_pending_ = false;
    std::uint64_t save_due_ms_ = 0;
};

} // namespace launcher
