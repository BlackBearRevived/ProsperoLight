/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "forwarder_catalog.hpp"
#include "i18n.hpp"
#include "launcher/game_order.hpp"
#include "launcher/launcher_model.hpp"
#include "console_name_preferences.hpp"
#include "host_preferences.hpp"
#include "stream_profile.hpp"
#include "stream_selection.hpp"
#if PROSPEROLIGHT_TEST_LAB
#include "test_lab_lifecycle.hpp"
#include "presentation_preferences.hpp"
#endif
#include "lan_http_report.hpp"
#include <chrono>

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace launcher
{

namespace
{
constexpr std::uint64_t kLibraryRefreshMs = 60000;
// The worker's stack: the TLS requests to Sunshine run on it.
constexpr std::size_t kWorkerStackBytes = 1u << 20;
// How long the notice of a newer version stays on screen.
constexpr float kUpdateNoticeSeconds = 10.0f;
// Box art kept as it was sent: about a hundred covers of a few hundred KB.
constexpr std::size_t kPictureBudget = 32u * 1024u * 1024u;
} // namespace

namespace
{

// Settings changed with a slider are written once the player pauses.
constexpr std::uint64_t kSaveDelayMs = 600;

void Copy(char *output, std::size_t capacity, const char *text)
{
    std::snprintf(output, capacity, "%s", text ? text : "");
}

} // namespace

Model::~Model()
{
    Shutdown();
}

void Model::Initialize(std::uint64_t now_ms)
{
    i18n::initialize(std::string(storage::paths().app) + "/assets/locales");
    now_ms_ = now_ms;
    (void)moonlight_config_load(&config_);
    const bool readable = prosperolight::read_console_name(console_name_);
    console_name_pending_ = false;
    if (console_name_.empty())
    {
        console_name_ = prosperolight::new_console_name();
        if (!session_only_)
        {
            console_name_pending_ = readable && !prosperolight::save_console_name(console_name());
            if (!readable || console_name_pending_)
                Notify(NoticeKind::error, i18n::tr("Settings were not saved"),
                       i18n::tr("The console refused the file."));
        }
    }
    if (!session_only_)
        prosperolight::forwarder_catalog::prune(config_);
    ResetSelected();
    if (selected_host())
    {
        QueueSelectedRefresh();
        QueueSweep();
    }
    else
    {
        Job job;
        job.kind = JobKind::discover;
        requests_.push_back(job);
    }
}

void Model::Shutdown()
{
    // An update check still waiting on the network is left to finish on its own.
    update_task_.reset();
    CancelNetworkTest();
    if (worker_active_)
    {
        (void)pthread_join(worker_, nullptr);
        worker_active_ = false;
    }
    requests_.clear();
    sweeps_.clear();
    artwork_wanted_.clear();
    ClearWakeState();
    if (save_pending_)
        Save();
}

const moonlight_config_host_t *Model::selected_host() const
{
    return config_.host_count && config_.selected_host < config_.host_count
               ? &config_.hosts[config_.selected_host]
               : nullptr;
}

HostStatus Model::host_status(unsigned index) const
{
    if (index >= config_.host_count)
        return {};
    const moonlight_config_host_t &host = config_.hosts[index];
    const std::uint16_t port = moonlight_config_host_port(&host);
    for (const StatusEntry &entry : statuses_)
    {
        if (entry.port == port && std::strcmp(entry.host, host.address) == 0)
            return entry.status;
    }
    return {};
}

Busy Model::busy() const
{
    if (wake_state_ == WakeState::sending)
        return Busy::waking;
    JobKind kind = worker_active_ ? job_.kind : JobKind::none;
    if (kind != JobKind::discover && kind != JobKind::refresh && kind != JobKind::unpair &&
        kind != JobKind::stop && kind != JobKind::check && kind != JobKind::network)
        kind = requests_.empty() ? JobKind::none : requests_.front().kind;
    switch (kind)
    {
    case JobKind::discover:
        return Busy::searching;
    case JobKind::refresh:
        return Busy::refreshing;
    case JobKind::unpair:
        return Busy::unpairing;
    case JobKind::stop:
        return Busy::stopping;
    case JobKind::check:
    case JobKind::network:
        return Busy::testing;
    default:
        return Busy::none;
    }
}

void Model::SelectApp(unsigned index)
{
    if (index >= backend_.app_count)
        return;
    selected_app_ = index;
    if (std::find(shown_apps_.begin(), shown_apps_.end(), index) == shown_apps_.end())
    {
        search_.clear();
        asked_app_ = backend_.apps[index].id;
        ArrangeApps();
        ++revision_;
    }
}

// ---- the Games page's list ----------------------------------------------

unsigned Model::selected_position() const
{
    const auto at = std::find(shown_apps_.begin(), shown_apps_.end(), selected_app_);
    return at == shown_apps_.end() ? 0u : static_cast<unsigned>(at - shown_apps_.begin());
}

bool Model::is_favourite(unsigned index) const
{
    return index < app_entries_.size() && app_entries_[index] >= 0 &&
           library_.entries[static_cast<std::size_t>(app_entries_[index])].favourite;
}

bool Model::is_hidden(unsigned index) const
{
    return index < app_entries_.size() && app_entries_[index] >= 0 &&
           library_.entries[static_cast<std::size_t>(app_entries_[index])].hidden;
}

moonlight_backend_app_t Model::SelectedApp() const
{
    return selected_app_ < backend_.apps.size() ? backend_.apps[selected_app_]
                                                : moonlight_backend_app_t{};
}

void Model::ArrangeApps()
{
    const moonlight_config_host_t *host = selected_host();
    const bool kept = host && !session_only_;
    const std::string path = kept ? prosperolight::host_games_path(*host) : std::string();
    // The path changes with the PC, and when the PC's identity becomes known.
    if (path != library_path_)
    {
        library_ = host && kept ? prosperolight::game_library::load(*host)
                                : prosperolight::game_library::Library{};
        library_path_ = path;
        game_settings_ = host && kept ? prosperolight::game_settings::load(*host)
                                      : prosperolight::game_settings::Store{};
    }
    bool moved = false;
    app_entries_ = prosperolight::game_library::match(library_, backend_.apps, &moved);
    if (moved && host && kept)
        (void)prosperolight::game_library::save(*host, library_);
    setting_entries_ = prosperolight::game_library::match(game_settings_, backend_.apps, &moved);
    if (moved && host && kept)
        (void)prosperolight::game_settings::save(*host, game_settings_);
    shown_apps_ = arranged(library_, backend_.apps, app_entries_, backend_.current_app_id,
                           asked_app_, folded(search_.c_str()));
}

void Model::ArrangeAround(const moonlight_backend_app_t &app, unsigned position)
{
    ArrangeApps();
    int same_app = -1;
    int same_name = -1;
    for (unsigned index : shown_apps_)
    {
        const moonlight_backend_app_t &shown = backend_.apps[index];
        if (std::strcmp(shown.name, app.name) != 0)
            continue;
        if (shown.id == app.id)
            same_app = static_cast<int>(index);
        else
            same_name = static_cast<int>(index);
    }
    if (same_app >= 0 || same_name >= 0)
        selected_app_ = static_cast<unsigned>(same_app >= 0 ? same_app : same_name);
    else if (!shown_apps_.empty())
        selected_app_ = shown_apps_[std::min<std::size_t>(position, shown_apps_.size() - 1)];
    else
    {
        // Nothing listed: the app is still the selected one when the list comes back.
        selected_app_ = 0;
        for (unsigned index = 0; index < backend_.apps.size(); ++index)
            if (backend_.apps[index].id == app.id &&
                std::strcmp(backend_.apps[index].name, app.name) == 0)
                selected_app_ = index;
    }
}

void Model::SetSearch(const std::string &text)
{
    const std::size_t first = text.find_first_not_of(' ');
    const std::string wanted = first == std::string::npos
                                   ? std::string()
                                   : text.substr(first, text.find_last_not_of(' ') - first + 1);
    if (wanted == search_)
        return;
    const moonlight_backend_app_t app = SelectedApp();
    search_ = wanted;
    ArrangeAround(app, 0);
    ++revision_;
}

bool Model::KeepLibrary(prosperolight::game_library::Library changed)
{
    const moonlight_config_host_t *host = selected_host();
    if (!host || session_only_)
        return false;
    if (!prosperolight::game_library::save(*host, changed))
    {
        Notify(NoticeKind::error, i18n::tr("Settings were not saved"),
               i18n::tr("The console refused the file."));
        return false;
    }
    const moonlight_backend_app_t app = SelectedApp();
    const unsigned position = selected_position();
    library_ = std::move(changed);
    ArrangeAround(app, position);
    ++revision_;
    return true;
}

void Model::SetSort(prosperolight::game_library::Sort sort)
{
    prosperolight::game_library::Library changed = library_;
    changed.sort = sort;
    (void)KeepLibrary(std::move(changed));
}

void Model::SetShowHidden(bool show)
{
    prosperolight::game_library::Library changed = library_;
    changed.show_hidden = show;
    (void)KeepLibrary(std::move(changed));
}

void Model::SetFavourite(bool favourite)
{
    const moonlight_backend_app_t app = SelectedApp();
    prosperolight::game_library::Library changed = library_;
    if (prosperolight::game_library::edit(changed, app.id, app.name, [favourite](auto &entry)
                                          { entry.favourite = favourite; }))
        (void)KeepLibrary(std::move(changed));
}

void Model::SetHidden(bool hidden)
{
    const moonlight_backend_app_t app = SelectedApp();
    prosperolight::game_library::Library changed = library_;
    if (!prosperolight::game_library::edit(changed, app.id, app.name,
                                           [hidden](auto &entry) { entry.hidden = hidden; }))
        return;
    const int asked = asked_app_;
    if (hidden && asked_app_ == app.id)
        asked_app_ = 0;
    if (!KeepLibrary(std::move(changed)))
        asked_app_ = asked;
}

float Model::pairing_seconds_left() const
{
    if (!pairing_active_)
        return static_cast<float>(MOONLIGHT_BACKEND_PAIR_TIMEOUT_SECONDS);
    const float elapsed = static_cast<float>(now_ms_ - pairing_started_ms_) / 1000.0f;
    return std::max(0.0f, static_cast<float>(MOONLIGHT_BACKEND_PAIR_TIMEOUT_SECONDS) - elapsed);
}

void Model::Notify(NoticeKind kind, std::string title, std::string body, float seconds)
{
    // What the player is told is the outcome of what they asked for.
    prosperolight_debug_line("notice", "kind=%d \"%s\" \"%s\"", static_cast<int>(kind),
                             title.c_str(), body.c_str());
    notices_.push_back({kind, std::move(title), std::move(body), seconds});
}

bool Model::TakeUpdateOffer(UpdateOffer *offer)
{
    if (!update_offered_)
        return false;
    update_offered_ = false;
    if (offer)
        *offer = update_offer_;
    return true;
}

std::vector<Notice> Model::TakeNotices()
{
    std::vector<Notice> taken;
    taken.swap(notices_);
    return taken;
}

void Model::Save()
{
    save_pending_ = false;
    if (session_only_)
        return;
    if (!moonlight_config_save(&config_))
        Notify(NoticeKind::error, i18n::tr("Settings were not saved"),
               i18n::tr("The console refused the file."));
}

void Model::SettingsChanged()
{
    save_pending_ = true;
    save_due_ms_ = now_ms_ + kSaveDelayMs;
}

bool Model::SetConsoleName(const char *name)
{
    if (session_only_ || !prosperolight::save_console_name(name))
        return false;
    if (console_name_ != name)
        console_name_ = name;
    console_name_pending_ = false;
    return true;
}

bool Model::IsSelected(const char *host, std::uint16_t port) const
{
    const moonlight_config_host_t *selected = selected_host();
    return selected && moonlight_config_host_port(selected) == port &&
           std::strcmp(selected->address, host) == 0;
}

// The selected PC changed: forget what the last one said.
void Model::ResetSelected()
{
    backend_ = {};
    backend_valid_ = false;
    health_ = {};
    health_due_ms_ = 0;
    library_due_ms_ = 0;
    ClearWakeState();
    sleep_state_ = SleepState::none;
    start_wake_ = StartWake::off;
    selected_app_ = 0;
    asked_app_ = 0;
    search_.clear();
    ArrangeApps();
    artwork_wanted_.clear();
    artwork_asked_.clear();
    artwork_ready_.clear();
    pictures_.clear();
    picture_order_.clear();
    picture_bytes_ = 0;
    catalog_wanted_.clear();
    catalog_asked_.clear();
    if (const moonlight_config_host_t *host = selected_host())
    {
        Copy(backend_.host, sizeof(backend_.host), host->address);
        backend_.http_port = moonlight_config_host_port(host);
        Copy(backend_.name, sizeof(backend_.name), host->name);
    }
    ++revision_;
}

void Model::DropSelectedRequests()
{
    requests_.erase(std::remove_if(requests_.begin(), requests_.end(),
                                   [](const Job &job) { return job.kind != JobKind::discover; }),
                    requests_.end());
}

void Model::QueueSelectedRefresh(bool announce)
{
    const moonlight_config_host_t *host = selected_host();
    if (!host)
        return;
    for (Job &queued : requests_)
    {
        if (queued.kind == JobKind::refresh)
        {
            queued.announce = queued.announce || announce;
            return;
        }
    }
    Job job;
    job.kind = JobKind::refresh;
    job.announce = announce;
    Copy(job.host, sizeof(job.host), host->address);
    job.port = moonlight_config_host_port(host);
    requests_.push_back(job);
}

// The other saved PCs are asked once each, so the list can show their state.
void Model::QueueSweep()
{
    sweeps_.clear();
    for (unsigned index = 0; index < config_.host_count; ++index)
    {
        if (index == config_.selected_host)
            continue;
        Job job;
        job.kind = JobKind::sweep;
        Copy(job.host, sizeof(job.host), config_.hosts[index].address);
        job.port = moonlight_config_host_port(&config_.hosts[index]);
        sweeps_.push_back(job);
    }
}

void Model::SelectHost(unsigned index)
{
    if (index >= config_.host_count || index == config_.selected_host)
        return;
    config_.selected_host = index;
    SettingsChanged();
    DropSelectedRequests();
    ResetSelected();
    QueueSelectedRefresh();
}

void Model::Refresh(bool discover)
{
    if (discover)
    {
        for (const Job &queued : requests_)
        {
            if (queued.kind == JobKind::discover)
                return;
        }
        Job job;
        job.kind = JobKind::discover;
        requests_.push_back(job);
        return;
    }
    QueueSelectedRefresh(true);
}

void Model::StartPairing(const char *one_time_pin, const char *passphrase)
{
    if (session_only_)
        return;
    const moonlight_config_host_t *host = selected_host();
    if (!host)
    {
        Notify(NoticeKind::error, i18n::tr("No PC to pair"), i18n::tr("Add a Sunshine PC first."));
        return;
    }
    if (pairing())
        return;
    if (!backend_.online)
    {
        Notify(NoticeKind::error, i18n::tr("Sunshine is not answering"),
               i18n::tr("The PC must be online before pairing."));
        return;
    }
    if (backend_.paired)
        return;
    if (backend_.current_app_id)
    {
        Notify(NoticeKind::error, i18n::tr("An app is running on this PC"),
               i18n::tr("Stop it on the device that started it, then search again."));
        return;
    }
    // A failed first save must not change the name shown before pairing.
    if (console_name_pending_ && !SetConsoleName(console_name()))
        Notify(NoticeKind::error, i18n::tr("Settings were not saved"),
               i18n::tr("The console refused the file."));
    pairing_requested_ = true;
    pairing_pin_[0] = '\0';
    one_time_pairing_ = one_time_pin && passphrase;
    one_time_pin_ = one_time_pairing_ ? one_time_pin : "";
    one_time_passphrase_ = one_time_pairing_ ? passphrase : "";
}

void Model::Unpair()
{
    if (session_only_)
        return;
    if (!selected_host() || pairing())
        return;
    if (!backend_.online)
    {
        Notify(NoticeKind::error, i18n::tr("Sunshine is not answering"),
               i18n::tr("The PC must be online to unpair."));
        return;
    }
    if (backend_.current_app_id)
    {
        Notify(NoticeKind::error, i18n::tr("An app is running"),
               i18n::tr("Stop it before unpairing."));
        return;
    }
    Job job;
    job.kind = JobKind::unpair;
    Copy(job.host, sizeof(job.host), selected_host()->address);
    job.port = moonlight_config_host_port(selected_host());
    requests_.push_back(job);
}

void Model::RemoveHost()
{
    if (session_only_)
        return;
    const moonlight_config_host_t *host = selected_host();
    if (!host || pairing())
        return;
    const std::string name = host->name[0] ? host->name : host->address;
    moonlight_config_t updated = config_;
    if (!moonlight_config_remove_host(&updated, config_.selected_host))
        return;
    if (moonlight_backend_forget_pin(host->address, moonlight_config_host_port(host)) != 0)
    {
        Notify(NoticeKind::error, i18n::tr("Could not remove this PC"),
               i18n::tr("Could not remove this PC's saved certificate"));
        return;
    }
    if (!moonlight_config_save(&updated))
    {
        Notify(NoticeKind::error, i18n::tr("Could not remove this PC"),
               i18n::tr("The PC list was not saved."));
        return;
    }
    prosperolight::host_preferences_remove(*host);
    prosperolight::forwarder_catalog::remove_pc(host->address, moonlight_config_host_port(host));
    config_ = updated;
    save_pending_ = false;
    if (config_.host_count && config_.selected_host >= config_.host_count)
        config_.selected_host = config_.host_count - 1;
    DropSelectedRequests();
    ResetSelected();
    QueueSelectedRefresh();
    Notify(NoticeKind::success, name + i18n::tr(" removed"),
           i18n::tr("Sunshine still has this PS5 in its list."));
}

bool Model::AddHost(const char *text, std::string *error)
{
    if (session_only_)
        return false;
    char address[MOONLIGHT_CONFIG_ADDRESS_SIZE];
    std::uint16_t port = 0;
    if (!moonlight_config_parse_endpoint(text, address, &port))
    {
        *error = i18n::tr("Type an address such as 192.168.1.50 or my-pc.example.org, with "
                          ":48989 for another port");
        return false;
    }
    // Without a port, a PC already saved at this address keeps the port it has.
    const int index = moonlight_config_upsert_host(&config_, address, port, i18n::tr("Sunshine PC"),
                                                   "", nullptr, true);
    if (index < 0)
    {
        *error = i18n::tr("The list is full. Remove a PC first.");
        return false;
    }
    config_.selected_host = static_cast<std::uint32_t>(index);
    Save();
    DropSelectedRequests();
    ResetSelected();
    QueueSelectedRefresh();
    return true;
}

bool Model::SetPort(const char *text, std::string *error)
{
    if (session_only_)
        return false;
    std::uint16_t port = MOONLIGHT_CONFIG_DEFAULT_HTTP_PORT;
    const bool blank = !text || text[std::strspn(text, " \t")] == '\0';
    if (!selected_host() || (!blank && !moonlight_config_parse_port(text, &port)))
    {
        *error = i18n::tr("Type a port from 1 to 65535");
        return false;
    }
    const int index = moonlight_config_set_host_port(&config_, config_.selected_host, port);
    if (index < 0)
    {
        *error = i18n::tr("Could not change the port of this PC");
        return false;
    }
    config_.selected_host = static_cast<std::uint32_t>(index);
    Save();
    DropSelectedRequests();
    ResetSelected();
    QueueSelectedRefresh();
    return true;
}

void Model::StopApp()
{
    if (session_only_)
        return;
    if (!selected_host() || pairing() || sleep_state_ != SleepState::none)
        return;
    if (!backend_.current_app_id)
    {
        Notify(NoticeKind::info, i18n::tr("Nothing is running on this PC"));
        return;
    }
    if (!backend_.paired)
    {
        Notify(NoticeKind::error, i18n::tr("This PS5 is not paired"),
               i18n::tr("Stop the app on the device that started it, or in Sunshine."));
        return;
    }
    for (const Job &queued : requests_)
    {
        if (queued.kind == JobKind::stop)
            return;
    }
    if (worker_active_ && job_.kind == JobKind::stop)
        return;
    Job job;
    job.kind = JobKind::stop;
    Copy(job.host, sizeof(job.host), selected_host()->address);
    job.port = moonlight_config_host_port(selected_host());
    requests_.push_back(job);
}

bool Model::has_game_settings(unsigned index) const
{
    return index < setting_entries_.size() && setting_entries_[index] >= 0;
}

prosperolight::game_settings::Settings Model::GameSettings() const
{
    if (!has_game_settings(selected_app_))
        return {};
    return game_settings_.entries[static_cast<std::size_t>(setting_entries_[selected_app_])]
        .settings;
}

bool Model::SetGameSettings(const prosperolight::game_settings::Settings &settings)
{
    const moonlight_config_host_t *host = selected_host();
    if (!host || session_only_ || selected_app_ >= backend_.apps.size())
        return false;
    const moonlight_backend_app_t app = SelectedApp();
    prosperolight::game_settings::Store changed = game_settings_;
    if (!prosperolight::game_library::edit(changed, app.id, app.name, [&settings](auto &entry)
                                           { entry.settings = settings; }) ||
        !prosperolight::game_settings::save(*host, changed))
    {
        Notify(NoticeKind::error, i18n::tr("Settings were not saved"),
               i18n::tr("The console refused the file."));
        return false;
    }
    game_settings_ = std::move(changed);
    setting_entries_ = prosperolight::game_library::match(game_settings_, backend_.apps);
    ++revision_;
    return true;
}

moonlight_stream_options_t
Model::StreamOptionsWith(const prosperolight::game_settings::Settings &settings) const
{
    moonlight_stream_options_t options = moonlight::saved_stream_options(config_);
    const moonlight_config_host_t *host = selected_host();
    if (!session_only_)
        prosperolight::game_settings::resolve(
            settings,
            host ? prosperolight::host_preferences(host).bitrate_mbps : std::array<unsigned, 3>{},
            options, bitrate_preset());
    return options;
}

bool Model::ResolveStreamOptions(moonlight_stream_options_t &options, std::string &error) const
{
    options = StreamOptionsWith(GameSettings());
#if PROSPEROLIGHT_TEST_LAB
    if (prosperolight::test_lab::active())
        return prosperolight::test_lab::resolve_profile(
            prosperolight::test_lab::active_profile(), options,
            prosperolight::host_preferences(selected_host(), false), moonlight::presentation_mode(),
            moonlight::vrr_profile(), options, error);
#endif
    error.clear();
    return true;
}

unsigned Model::global_bitrate_mbps() const
{
    const unsigned preset =
        moonlight::bitrate_preset::mbps(bitrate_preset(), moonlight::saved_stream_options(config_));
    return preset ? preset : config_.bitrate_mbps;
}

unsigned Model::stream_bitrate_mbps() const
{
    const moonlight_config_host_t *host = selected_host();
    if (session_only_ || !host)
        return global_bitrate_mbps();
    const unsigned own = prosperolight::host_preferences(host).bitrate_mbps[stream_codec()];
    return own ? own : global_bitrate_mbps();
}

const moonlight_config_host_t *Model::FindHost(const std::string &address, std::uint16_t port) const
{
    for (unsigned index = 0; index < config_.host_count; ++index)
        if (moonlight_config_host_port(&config_.hosts[index]) == port &&
            address == config_.hosts[index].address)
            return &config_.hosts[index];
    return nullptr;
}

bool Model::SaveSuggestedBitrate(const moonlight::BitrateOffer &offer)
{
    const moonlight_config_host_t *host = FindHost(offer.host, offer.port);
    if (session_only_ || !host || !offer.suggestion.suggested_mbps)
        return false;
    if (!offer.app_name.empty())
    {
        if (!prosperolight::game_settings::edit(
                *host, offer.app_id, offer.app_name.c_str(), [&offer](auto &settings)
                { settings.bitrate_mbps = offer.suggestion.suggested_mbps; }))
            return false;
        library_path_.clear(); // read this PC's files again
        ArrangeApps();
        ++revision_;
        return true;
    }
    auto preferences = prosperolight::host_preferences(host);
    preferences.bitrate_mbps[offer.suggestion.codec] = offer.suggestion.suggested_mbps;
    if (!prosperolight::host_preferences_save(*host, preferences))
        return false;
    ++revision_;
    return true;
}

void Model::CheckConnection()
{
    const moonlight_config_host_t *host = selected_host();
    if (session_only_ || !host || pairing() || (worker_active_ && job_.kind == JobKind::check))
        return;
    for (const Job &queued : requests_)
        if (queued.kind == JobKind::check)
            return;
    Job job;
    job.kind = JobKind::check;
    Copy(job.host, sizeof(job.host), host->address);
    job.port = moonlight_config_host_port(host);
    requests_.push_back(job);
}

bool Model::can_test_network() const
{
    return !session_only_ && !pairing() && selected_host() && sleep_state_ == SleepState::none &&
           backend_valid_ && backend_.online && backend_.paired && !testing_network() &&
           (backend_.host_capabilities & MOONLIGHT_BACKEND_HOST_NETWORK_TEST) != 0;
}

void Model::TestNetwork()
{
    if (!can_test_network())
        return;
    const moonlight_config_host_t *host = selected_host();
    const auto preferences = prosperolight::host_preferences(host);
    Job job;
    job.kind = JobKind::network;
    Copy(job.host, sizeof(job.host), host->address);
    job.port = moonlight_config_host_port(host);
    const unsigned own = preferences.bitrate_mbps[MOONLIGHT_VIDEO_CODEC_PYROWAVE];
    tested_ = {};
    tested_.name = host->name[0] ? host->name : host->address;
    tested_.host = job.host;
    tested_.port = job.port;
    // What a PyroWave stream uses now, whichever codec is chosen: a preset can set it.
    moonlight_stream_options_t options = StreamOptionsWith({});
    options.video_codec = MOONLIGHT_VIDEO_CODEC_PYROWAVE;
    const unsigned preset = moonlight::bitrate_preset::mbps(bitrate_preset(), options);
    tested_.current_mbps = own ? own : preset ? preset : config_.bitrate_mbps;
    job.network.start_mbps = tested_.current_mbps;
    job.network.fps = options.stream_fps;
    job.network.packet_size = preferences.network_mode == prosperolight::NetworkMode::Remote
                                  ? moonlight::network_test::kRemotePacketSize
                                  : moonlight::network_test::kLanPacketSize;
    network_control_.cancel = false;
    network_control_.mbps = 0;
    network_control_.confirming = false;
    test_ready_ = false;
    requests_.push_back(job);
}

bool Model::testing_network() const
{
    if (worker_active_ && job_.kind == JobKind::network)
        return true;
    for (const Job &queued : requests_)
        if (queued.kind == JobKind::network)
            return true;
    return false;
}

void Model::CancelNetworkTest()
{
    if (worker_active_ && job_.kind == JobKind::network)
    {
        moonlight_backend_cancel_network_test(&network_control_);
        return;
    }
    const auto queued = std::remove_if(requests_.begin(), requests_.end(),
                                       [](const Job &job) { return job.kind == JobKind::network; });
    if (queued == requests_.end())
        return;
    requests_.erase(queued, requests_.end());
    tested_.outcome = MOONLIGHT_NETWORK_CANCELLED;
    test_ready_ = true;
}

bool Model::TakeNetworkTest(NetworkTest *test)
{
    if (!test_ready_)
        return false;
    test_ready_ = false;
    *test = std::move(tested_);
    return true;
}

bool Model::TakeConnectionCheck(ConnectionCheck *check)
{
    if (!check_ready_)
        return false;
    check_ready_ = false;
    *check = std::move(checked_);
    return true;
}

bool Model::can_wake_selected() const
{
    if (session_only_ || pairing() || wake_state_ != WakeState::none)
        return false;
    const moonlight_config_host_t *host = selected_host();
    // Use the same confirmed offline status as the PC panel. During the
    // first two failed health checks, backend_.online is already false while
    // the launcher deliberately keeps the host online to avoid false alarms.
    const HostStatus status = host_status(config_.selected_host);
    if (!host || !backend_valid_ || backend_.online || !status.known || status.online ||
        !moonlight_wol_mac_is_valid(host->mac))
        return false;
    if (worker_active_ && job_.kind == JobKind::wake)
        return false;
    for (const Job &queued : requests_)
        if (queued.kind == JobKind::wake)
            return false;
    return true;
}

void Model::WakeSelectedHost()
{
    if (!can_wake_selected())
        return;
    const moonlight_config_host_t *host = selected_host();
    Job job;
    job.kind = JobKind::wake;
    Copy(job.host, sizeof(job.host), host->address);
    job.port = moonlight_config_host_port(host);
    std::memcpy(job.mac, host->mac, sizeof(job.mac));
    requests_.push_back(job);
    wake_state_ = WakeState::sending;
    wake_check_deadline_ms_ = 0;
    ++revision_;
}

bool Model::can_sleep_selected() const
{
    return !session_only_ && !pairing() && selected_host() && sleep_state_ == SleepState::none &&
           backend_valid_ && backend_.online && backend_.paired &&
           (backend_.host_capabilities & MOONLIGHT_BACKEND_HOST_SLEEP_KNOWN) != 0;
}

void Model::SleepSelectedHost(int confirmed_app_id)
{
    if (!can_sleep_selected())
        return;
    Job job;
    job.kind = JobKind::sleep;
    Copy(job.host, sizeof(job.host), selected_host()->address);
    job.port = moonlight_config_host_port(selected_host());
    job.app_id = confirmed_app_id;
    requests_.push_back(job);
    sleep_state_ = SleepState::sending;
    start_wake_ = StartWake::off;
    ++revision_;
}

void Model::ArmStartWake()
{
    const moonlight_config_host_t *host = selected_host();
    start_wake_ = !session_only_ && host && moonlight_wol_mac_is_valid(host->mac) &&
                          prosperolight::host_preferences(host).wake_at_start
                      ? StartWake::armed
                      : StartWake::off;
}

// The selected PC answered, or did not: decides the start's wake once.
void Model::AdvanceStartWake(bool online)
{
    if (start_wake_ != StartWake::armed)
        return;
    const HostStatus status = host_status(config_.selected_host);
    if (!online && (!status.known || status.online))
        return; // not confirmed offline yet
    start_wake_ = StartWake::off;
    // The setting may have been turned off since the start.
    if (online || !can_wake_selected() ||
        !prosperolight::host_preferences(selected_host()).wake_at_start)
        return;
    WakeSelectedHost();
    start_wake_ = StartWake::sending;
}

bool Model::RequestStream()
{
    auto reject = [&](const char *code, const char *title, const char *body)
    {
#if PROSPEROLIGHT_TEST_LAB
        if (prosperolight::test_lab::active())
            prosperolight::test_lab::reject_launch(code);
#else
        (void)code;
#endif
        Notify(NoticeKind::error, i18n::tr(title), i18n::tr(body));
        return false;
    };
    if (sleep_state_ != SleepState::none)
        return reject("HOST_GOING_TO_SLEEP", "The stream was not started",
                      "The PC is going to sleep.");
    if (pairing() || selected_app_ >= backend_.app_count)
        return reject("STREAM_SELECTION_UNAVAILABLE", "The stream was not started",
                      "Choose an available app.");
    if (!backend_.online)
        return reject("HOST_UNAVAILABLE",
                      health_.Reconnecting() ? "Sunshine is reconnecting"
                                             : "Sunshine is not answering",
                      health_.Reconnecting() ? "Try again in a moment." : "The PC is offline.");
    moonlight_stream_options_t effective{};
    std::string error;
    if (!ResolveStreamOptions(effective, error))
        return reject(error.c_str(), "The stream was not started", "Check the Test Lab profile.");
    const auto issue = moonlight::validate_stream_selection(effective, backend_);
    if (issue.code)
        return reject(issue.code, issue.title, issue.body);
    return true;
}

void Model::RequestArtwork(int app_id)
{
    if (app_id <= 0 || !backend_.online || !backend_.paired || !backend_.https_port)
        return;
    if (std::find(artwork_asked_.begin(), artwork_asked_.end(), app_id) != artwork_asked_.end())
        return;
    artwork_asked_.push_back(app_id);
    artwork_wanted_.push_back(app_id);
}

void Model::ForgetArtwork(int app_id)
{
    std::erase(artwork_asked_, app_id);
}

void Model::KeepPicture(int app_id, Picture picture)
{
    if (!picture || picture->size() > kPictureBudget || pictures_.count(app_id))
        return;
    picture_bytes_ += picture->size();
    pictures_[app_id] = std::move(picture);
    picture_order_.push_back(app_id);
    while (picture_bytes_ > kPictureBudget)
    {
        const auto oldest = pictures_.find(picture_order_.front());
        picture_bytes_ -= oldest->second->size();
        pictures_.erase(oldest);
        picture_order_.pop_front();
    }
}

bool Model::TakeArtwork(ArtworkImage *image)
{
    if (artwork_ready_.empty())
        return false;
    *image = std::move(artwork_ready_.front());
    artwork_ready_.pop_front();
    return true;
}

// ---- the worker --------------------------------------------------------

void *Model::Worker(void *self)
{
    Model *model = static_cast<Model *>(self);
    if (model->worker_start_)
        model->worker_start_();
    model->Run(model->job_, &model->result_);
    __atomic_store_n(&model->worker_done_, 1, __ATOMIC_RELEASE);
    return nullptr;
}

// A PC answered with the identity of one saved at another address. Its certificate, not
// its word, says whether it is that PC; then the pairing already works here.
void Model::RecognizeSavedPc(const Job &job, JobResult *result)
{
    moonlight_backend_snapshot_t &state = result->snapshot;
    if (session_only_ || !state.online || !state.unique_id[0])
        return;
    for (const moonlight_config_host_t &saved : job.saved)
    {
        if (std::strcmp(saved.unique_id, state.unique_id) != 0)
            continue;
        const auto identity =
            moonlight_backend_check_identity(saved.address, moonlight_config_host_port(&saved),
                                             job.host, job.port, state.https_port);
        if (identity == MOONLIGHT_BACKEND_IDENTITY_VERIFIED && !state.paired)
            result->result = job.kind == JobKind::refresh
                                 ? moonlight_backend_refresh(job.host, job.port, &state)
                                 : moonlight_backend_health(job.host, job.port, &state);
        state.identity = identity;
        return;
    }
}

void Model::Run(const Job &job, JobResult *result)
{
    const auto started = std::chrono::steady_clock::now();
    // Named by number: 1 discover, 2 refresh, 3 health, 4 wake, 5 sweep, 6 unpair, 7 stop,
    // 8 artwork, 9 update, 10 check, 11 sleep, 12 network.
    struct Report
    {
        const Job &job;
        const JobResult &result;
        std::chrono::steady_clock::time_point started;
        ~Report()
        {
            // The timer's own checks would fill the trace: they are noted only when they fail.
            if ((job.kind == JobKind::health || job.kind == JobKind::artwork) && result.result == 0)
                return;
            prosperolight_debug_line(
                "job",
                "kind=%d pc=%s:%u app=%d result=%d online=%u paired=%u apps=%u running=%d found=%u "
                "in %lld ms \"%s\"",
                static_cast<int>(job.kind), job.host, job.port, job.app_id, result.result,
                result.snapshot.online, result.snapshot.paired, result.snapshot.app_count,
                result.snapshot.current_app_id, result.found_count,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                           std::chrono::steady_clock::now() - started)
                                           .count()),
                result.snapshot.error);
        }
    } report{job, *result, started};
    switch (job.kind)
    {
    case JobKind::discover:
        result->found_count =
            moonlight_discover_hosts(result->found, MOONLIGHT_DISCOVERY_MAX_HOSTS);
        break;
    case JobKind::refresh:
        result->result = moonlight_backend_refresh(job.host, job.port, &result->snapshot);
        RecognizeSavedPc(job, result);
        break;
    case JobKind::health:
    case JobKind::sweep:
        result->result = moonlight_backend_health(job.host, job.port, &result->snapshot);
        RecognizeSavedPc(job, result);
        break;
    case JobKind::wake:
        // The sender makes one pass and never sleeps or polls; recovery is
        // scheduled by the model after this result is applied.
        result->result =
            wake_sender_ && wake_sender_(job.mac, job.host, job.port, &result->wake) ? 0 : -1;
        break;
    case JobKind::unpair:
        std::printf("[PL] launcher: unpairing %s:%u\n", job.host, job.port);
        result->result = moonlight_backend_unpair(job.host, job.port, &result->snapshot);
        std::printf("[PL] launcher: unpair answered %d\n", result->result);
        break;
    case JobKind::stop:
        std::printf("[PL] launcher: stopping the app on %s:%u\n", job.host, job.port);
        result->result = moonlight_backend_stop_app(job.host, job.port, &result->snapshot);
        std::printf("[PL] launcher: stop answered %d (online=%u running=%d)\n", result->result,
                    result->snapshot.online, result->snapshot.current_app_id);
        break;
    case JobKind::sleep:
        std::printf("[PL] launcher: asking %s:%u to sleep\n", job.host, job.port);
        result->sleep = moonlight_backend_sleep(job.host, job.port, job.app_id);
        result->result = result->sleep;
        std::printf("[PL] launcher: sleep answered %d\n", result->result);
        break;
    case JobKind::artwork:
    {
        if (job.picture)
        {
            if (artwork_decoder_ &&
                artwork_decoder_(job.picture->data(), job.picture->size(), &result->image))
                result->image.app_id = job.app_id;
            break;
        }
        // The backend keeps a few pictures; this is the only thread that
        // touches them, and each one is taken out as soon as it arrives.
        result->result =
            moonlight_backend_fetch_app_artwork(job.host, job.port, job.https_port, job.app_id);
        std::size_t size = 0;
        const unsigned char *png = moonlight_backend_find_app_artwork(job.app_id, &size);
        if (png && size)
        {
            if (!session_only_)
                (void)prosperolight::forwarder_catalog::save_poster(job.host, job.port, job.app_id,
                                                                    png, size);
            result->picture = std::make_shared<const std::vector<unsigned char>>(png, png + size);
        }
        if (png && size && !job.catalog_only && artwork_decoder_ &&
            artwork_decoder_(png, size, &result->image))
            result->image.app_id = job.app_id;
        else
            result->image = {};
        moonlight_backend_clear_app_artwork();
        break;
    }
    case JobKind::check:
    {
        result->result = moonlight_backend_check(job.host, job.port, &result->check);
        const moonlight_connection_check_t &check = result->check;
        prosperolight_debug_line(
            "check", "pc=%s http=%u:%u https=%u:%u pairing=%d answers=%u/%u response_us=%u (%u-%u)",
            job.host, check.http_port, check.http_answers, check.https_port, check.https_answers,
            static_cast<int>(check.pairing), check.answers, check.requests, check.average_us,
            check.minimum_us, check.maximum_us);
        break;
    }
    case JobKind::network:
        result->network = moonlight_backend_test_network(job.host, job.port, &job.network,
                                                         &network_control_, &result->network_mbps);
        result->result = result->network;
        break;
    default:
        break;
    }
}

bool Model::StartNext()
{
    Job next;
    if (!requests_.empty())
    {
        next = requests_.front();
        requests_.pop_front();
    }
    else if (selected_host() && now_ms_ >= health_due_ms_ && backend_valid_)
    {
        next.kind = backend_.online && backend_.paired && now_ms_ >= library_due_ms_
                        ? JobKind::refresh
                        : JobKind::health;
        Copy(next.host, sizeof(next.host), selected_host()->address);
        next.port = moonlight_config_host_port(selected_host());
    }
    else if (!sweeps_.empty())
    {
        next = sweeps_.front();
        sweeps_.pop_front();
    }
    else if (!artwork_wanted_.empty() && selected_host() && backend_.online && backend_.paired)
    {
        next.kind = JobKind::artwork;
        Copy(next.host, sizeof(next.host), selected_host()->address);
        next.port = moonlight_config_host_port(selected_host());
        next.https_port = backend_.https_port;
        next.app_id = artwork_wanted_.front();
        artwork_wanted_.pop_front();
        if (const auto kept = pictures_.find(next.app_id); kept != pictures_.end())
            next.picture = kept->second;
    }
    else if (!catalog_wanted_.empty() && selected_host() && backend_.online && backend_.paired)
    {
        next.kind = JobKind::artwork;
        next.catalog_only = true;
        Copy(next.host, sizeof(next.host), selected_host()->address);
        next.port = moonlight_config_host_port(selected_host());
        next.https_port = backend_.https_port;
        next.app_id = catalog_wanted_.front();
        catalog_wanted_.pop_front();
    }
    else if (update_check_ && !update_checked_)
    {
        // Last of all, once: nothing the player asked for waits behind it.
        update_checked_ = true;
        StartUpdateCheck();
        return false;
    }
    else
    {
        return false;
    }

    if (next.kind == JobKind::refresh || next.kind == JobKind::health ||
        next.kind == JobKind::sweep)
    {
        for (unsigned index = 0; index < config_.host_count; ++index)
        {
            const moonlight_config_host_t &host = config_.hosts[index];
            if (host.unique_id[0] && (moonlight_config_host_port(&host) != next.port ||
                                      std::strcmp(host.address, next.host) != 0))
                next.saved.push_back(host);
        }
    }
    job_ = next;
    result_ = {};
    __atomic_store_n(&worker_done_, 0, __ATOMIC_RELEASE);
    // Stopping an app or unpairing runs a TLS request and then a refresh inside
    // it, each with its own identity and server on the stack: more than a
    // thread's default stack holds. The old launcher ran them on the main thread.
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, kWorkerStackBytes);
    const int created = pthread_create(&worker_, &attributes, Worker, this);
    pthread_attr_destroy(&attributes);
    if (created != 0)
    {
        // Without a thread the request runs here; the screen waits for it.
        Run(job_, &result_);
        Apply(job_, result_);
        return true;
    }
    worker_active_ = true;
    return true;
}

void *Model::UpdateWorker(void *held)
{
    const std::shared_ptr<UpdateTask> task =
        std::move(*static_cast<std::shared_ptr<UpdateTask> *>(held));
    delete static_cast<std::shared_ptr<UpdateTask> *>(held);
    if (task->start)
        task->start();
    task->available = task->check(&task->offer);
    __atomic_store_n(&task->done, 1, __ATOMIC_RELEASE);
    return nullptr;
}

void Model::StartUpdateCheck()
{
    update_task_ = std::make_shared<UpdateTask>();
    update_task_->check = update_check_;
    update_task_->start = worker_start_;
    auto *held = new std::shared_ptr<UpdateTask>(update_task_);
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    // A TLS request needs more than a thread's default stack, as on the worker.
    pthread_attr_setstacksize(&attributes, kWorkerStackBytes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    pthread_t thread;
    const int created = pthread_create(&thread, &attributes, UpdateWorker, held);
    pthread_attr_destroy(&attributes);
    if (created != 0)
    {
        delete held;
        update_task_.reset();
    }
}

void Model::ApplyUpdate(bool available, const UpdateOffer &offer)
{
    // Only good news is shown; no network or "not listed" is silence.
    if (available && offer.installable)
    {
        update_offer_ = offer;
        update_offered_ = true;
    }
    else if (available)
        Notify(NoticeKind::info, i18n::tr("Update available"),
               std::string(i18n::tr("ProsperoLight ")) + offer.version +
                   i18n::tr(" is out. Get it from prosperostore.net."),
               kUpdateNoticeSeconds);
}

void Model::Poll(std::uint64_t now_ms)
{
    now_ms_ = now_ms;
    if (worker_active_ && __atomic_load_n(&worker_done_, __ATOMIC_ACQUIRE) != 0)
    {
        (void)pthread_join(worker_, nullptr);
        worker_active_ = false;
        Apply(job_, result_);
        result_ = {};
    }
    if (update_task_ && __atomic_load_n(&update_task_->done, __ATOMIC_ACQUIRE) != 0)
    {
        ApplyUpdate(update_task_->available, update_task_->offer);
        update_task_.reset();
    }

    // Pairing uses the same connection state as the worker: one at a time.
    if (pairing_requested_ && !worker_active_)
    {
        pairing_requested_ = false;
        const moonlight_config_host_t *host = selected_host();
        const int result =
            host ? moonlight_backend_pair_start(
                       host->address, moonlight_config_host_port(host), console_name(),
                       one_time_pairing_ ? one_time_pin_.c_str() : nullptr,
                       one_time_pairing_ ? one_time_passphrase_.c_str() : nullptr)
                 : -1;
        one_time_pin_.clear();
        one_time_passphrase_.clear();
        if (result != 0)
        {
            moonlight_backend_snapshot_t failed{};
            (void)moonlight_backend_pair_poll(&failed, nullptr);
            Notify(NoticeKind::error, i18n::tr("Pairing did not start"),
                   failed.error[0] ? failed.error : i18n::tr("Sunshine refused the request."));
        }
        else
        {
            pairing_active_ = true;
            pairing_state_ = MOONLIGHT_BACKEND_PAIR_PREPARING;
            pairing_started_ms_ = now_ms_;
        }
    }
    if (pairing_active_)
        PollPairing();

    if (!worker_active_ && !pairing())
        (void)StartNext();

    if (save_pending_ && now_ms_ >= save_due_ms_)
        Save();
}

bool Model::ApplyWake(const Job &job, const JobResult &result)
{
    if (!IsSelected(job.host, job.port) || wake_state_ != WakeState::sending)
        return false;
    const bool sent = result.result == 0 && result.wake.successful_datagrams > 0;
    if (start_wake_ == StartWake::sending)
        start_wake_ = sent ? StartWake::sent : StartWake::off;
    if (sent)
    {
        wake_state_ = WakeState::checking;
        wake_check_deadline_ms_ = now_ms_ + 30000;
        health_due_ms_ = now_ms_ + 1000;
        Notify(NoticeKind::info, i18n::tr("Wake packet sent"),
               i18n::tr("The PC may still take time to start."));
    }
    else
    {
        ClearWakeState();
        Notify(NoticeKind::error, i18n::tr("Wake packet was not sent"),
               i18n::tr("Check the PC and network settings, then try again."));
    }
    return true;
}

void Model::ApplySleep(const Job &job, host_sleep_result_t result)
{
    if (!IsSelected(job.host, job.port) || sleep_state_ != SleepState::sending)
        return;
    ++revision_;
    health_due_ms_ = now_ms_ + 1000;
    if (result == HOST_SLEEP_ACCEPTED || result == HOST_SLEEP_UNANSWERED)
    {
        // The PC only took the request: whether it sleeps shows when it stops answering.
        sleep_state_ = SleepState::checking;
        sleep_check_deadline_ms_ = now_ms_ + 30000;
        return;
    }
    sleep_state_ = SleepState::none;
    QueueSelectedRefresh();
    switch (result)
    {
    case HOST_SLEEP_NOT_ALLOWED:
        Notify(NoticeKind::warning, i18n::tr("This PS5 may not put the PC to sleep"),
               i18n::tr("In Vibepollo's web page, open Devices, edit this PS5 and turn on \"Allow "
                        "this device to put the PC to sleep\"."),
               12.0f);
        break;
    case HOST_SLEEP_NOT_SUPPORTED:
        Notify(NoticeKind::warning, i18n::tr("This PC cannot sleep"));
        break;
    case HOST_SLEEP_BUSY:
        Notify(NoticeKind::warning, i18n::tr("The PC is in use"),
               i18n::tr("End every app and stream on it, also from other devices, then try again."),
               8.0f);
        break;
    case HOST_SLEEP_QUIT_FAILED:
        Notify(NoticeKind::error, i18n::tr("The PC did not go to sleep"),
               i18n::tr("The app did not stop"));
        break;
    default:
        Notify(NoticeKind::error, i18n::tr("The PC did not go to sleep"),
               i18n::tr("Sunshine did not answer"));
        break;
    }
}

void Model::ClearWakeState()
{
    wake_state_ = WakeState::none;
    wake_check_deadline_ms_ = 0;
}

void Model::PollPairing()
{
    char pin[5] = {};
    moonlight_backend_snapshot_t completed{};
    const moonlight_backend_pair_state_t state = moonlight_backend_pair_poll(&completed, pin);
    if (pin[0])
        std::memcpy(pairing_pin_, pin, sizeof(pairing_pin_));
    pairing_state_ = state;
    if (state != MOONLIGHT_BACKEND_PAIR_SUCCEEDED && state != MOONLIGHT_BACKEND_PAIR_FAILED)
        return;

    pairing_active_ = false;
    pairing_pin_[0] = '\0';
    const bool paired = state == MOONLIGHT_BACKEND_PAIR_SUCCEEDED;
    const char *host = completed.host;
    if (IsSelected(host, completed.http_port))
    {
        // A failed attempt still tells whether the PC is online.
        const std::string name = backend_.name;
        const moonlight_backend_app_t app = SelectedApp();
        const unsigned position = selected_position();
        backend_ = completed;
        library_due_ms_ = now_ms_ + kLibraryRefreshMs;
        if (!backend_.name[0])
            Copy(backend_.name, sizeof(backend_.name), name.c_str());
        backend_valid_ = true;
        health_due_ms_ = now_ms_ + health_.Record(backend_.online != 0);
        ArrangeAround(app, position);
    }
    (void)Remember(host, completed.http_port, completed, completed.online != 0);
    if (paired)
        Notify(NoticeKind::success, std::string(i18n::tr("Paired with ")) + backend_.name);
    else
        Notify(NoticeKind::error, i18n::tr("Pairing failed"),
               completed.error[0] ? i18n::tr(completed.error)
                                  : i18n::tr("The PIN was not accepted in time."));
    ++revision_;
}

bool Model::Remember(const char *host, std::uint16_t port,
                     const moonlight_backend_snapshot_t &state, bool online)
{
    StatusEntry *entry = nullptr;
    for (StatusEntry &candidate : statuses_)
    {
        if (candidate.port == port && std::strcmp(candidate.host, host) == 0)
            entry = &candidate;
    }
    if (!entry)
    {
        statuses_.emplace_back();
        entry = &statuses_.back();
        Copy(entry->host, sizeof(entry->host), host);
        entry->port = port;
    }
    HostStatus &status = entry->status;
    const HostStatus before = status;
    status.known = true;
    status.online = online;
    if (online)
    {
        status.paired = state.paired != 0;
        status.sleep_request =
            state.paired && (state.host_capabilities & MOONLIGHT_BACKEND_HOST_SLEEP_KNOWN) != 0;
        status.network_test =
            state.paired && (state.host_capabilities & MOONLIGHT_BACKEND_HOST_NETWORK_TEST) != 0;
        status.one_time_pin = (state.host_capabilities & MOONLIGHT_BACKEND_HOST_ONE_TIME_PIN) != 0;
        if (state.library_loaded || !state.paired)
            status.app_count = state.app_count;
        status.current_app_id = state.current_app_id;
        if (state.library_loaded || !state.paired || before.current_app_id != state.current_app_id)
            status.running[0] = '\0';
        for (unsigned index = 0; index < state.app_count; ++index)
        {
            if (state.apps[index].id == state.current_app_id)
                Copy(status.running, sizeof(status.running), state.apps[index].name);
        }
    }
    return before.known != status.known || before.online != status.online ||
           before.paired != status.paired || before.one_time_pin != status.one_time_pin ||
           before.sleep_request != status.sleep_request ||
           before.network_test != status.network_test || before.app_count != status.app_count ||
           before.current_app_id != status.current_app_id ||
           std::strcmp(before.running, status.running) != 0;
}

// Whether the PC at this endpoint may join the entry that has its identity.
bool Model::BelongsToSavedPc(const char *host, std::uint16_t port,
                             const moonlight_backend_snapshot_t &state) const
{
    for (unsigned index = 0; state.unique_id[0] && index < config_.host_count; ++index)
    {
        const moonlight_config_host_t &saved = config_.hosts[index];
        if (std::strcmp(saved.unique_id, state.unique_id) != 0 ||
            (moonlight_config_host_port(&saved) == port && std::strcmp(saved.address, host) == 0))
            continue;
        if (state.identity != MOONLIGHT_BACKEND_IDENTITY_VERIFIED &&
            state.identity != MOONLIGHT_BACKEND_IDENTITY_UNPAIRED)
            return false;
        // A saved name or IPv6 address stays, so the PC must answer to it: one that only works from
        // outside the home network would otherwise hide the address that works inside it.
        if (moonlight_config_is_typed(saved.address) && !moonlight_config_is_typed(host) &&
            !host_status(index).online)
            return false;
    }
    return true;
}

// An entry that moved or was merged leaves its old address: so does its certificate.
void Model::ForgetReplacedPins(const moonlight_config_t &before)
{
    for (unsigned index = 0; index < before.host_count; ++index)
    {
        const moonlight_config_host_t &old = before.hosts[index];
        const std::uint16_t port = moonlight_config_host_port(&old);
        bool kept = false;
        for (unsigned now = 0; now < config_.host_count; ++now)
            kept = kept || (moonlight_config_host_port(&config_.hosts[now]) == port &&
                            std::strcmp(config_.hosts[now].address, old.address) == 0);
        if (!kept)
            (void)moonlight_backend_forget_pin(old.address, port);
    }
}

// Stores what a PC said about itself. Sunshine's identity can merge two saved
// entries into one, which moves indexes: the selection follows its PC.
bool Model::Upsert(const char *host, std::uint16_t port, const moonlight_backend_snapshot_t &state)
{
    char selected_address[MOONLIGHT_CONFIG_ADDRESS_SIZE] = {};
    std::uint16_t selected_port = 0;
    if (const moonlight_config_host_t *selected = selected_host())
    {
        Copy(selected_address, sizeof(selected_address), selected->address);
        selected_port = moonlight_config_host_port(selected);
    }
    bool manual = false;
    for (unsigned index = 0; index < config_.host_count; ++index)
    {
        if (moonlight_config_host_port(&config_.hosts[index]) == port &&
            std::strcmp(config_.hosts[index].address, host) == 0)
            manual = config_.hosts[index].manual != 0;
    }
    const moonlight_config_t before = config_;
    const std::uint8_t *mac =
        state.mac_valid && moonlight_wol_mac_is_valid(state.mac) ? state.mac : nullptr;
    const bool belongs = BelongsToSavedPc(host, port, state);
    const int index = moonlight_config_upsert_host(&config_, host, port, state.name,
                                                   belongs ? state.unique_id : "", mac, manual);
    if (index < 0)
        return false;
    const bool was_selected = selected_port == port && std::strcmp(selected_address, host) == 0;
    if (was_selected)
    {
        config_.selected_host = static_cast<std::uint32_t>(index);
    }
    else
    {
        for (unsigned candidate = 0; candidate < config_.host_count; ++candidate)
        {
            if (moonlight_config_host_port(&config_.hosts[candidate]) == selected_port &&
                std::strcmp(config_.hosts[candidate].address, selected_address) == 0)
                config_.selected_host = candidate;
        }
    }
    if (std::memcmp(&before, &config_, sizeof(config_)) == 0)
        return false;
    Save();
    if (!session_only_)
        ForgetReplacedPins(before);
    // The selected PC is now reached another way: ask it there.
    if (const moonlight_config_host_t *selected = selected_host();
        selected && selected_address[0] &&
        (moonlight_config_host_port(selected) != selected_port ||
         std::strcmp(selected->address, selected_address) != 0))
    {
        Copy(backend_.host, sizeof(backend_.host), selected->address);
        backend_.http_port = moonlight_config_host_port(selected);
        QueueSelectedRefresh();
    }
    return true;
}

void Model::ApplyDiscovery(const JobResult &result)
{
    const bool had_host = selected_host() != nullptr;
    const moonlight_config_t before = config_;
    unsigned added = 0;
    for (std::uint32_t index = 0; index < result.found_count; ++index)
    {
        const std::uint32_t count = config_.host_count;
        (void)moonlight_config_upsert_host(&config_, result.found[index].address,
                                           result.found[index].http_port, result.found[index].name,
                                           "", nullptr, false);
        if (config_.host_count > count)
            ++added;
    }
    if (std::memcmp(&before, &config_, sizeof(config_)) != 0)
        Save();
    if (!had_host && selected_host())
        ResetSelected();
    if (added == 1)
        Notify(NoticeKind::success, i18n::tr("Found a new PC"));
    else if (added > 1)
        Notify(NoticeKind::success,
               i18n::tr("Found ") + std::to_string(added) + i18n::tr(" new PCs"));
    else if (!selected_host())
        Notify(NoticeKind::info, i18n::tr("No PC found on this network"),
               i18n::tr("Start Sunshine on the PC, or add it by its address."));
    QueueSelectedRefresh();
    QueueSweep();
    ++revision_;
}

bool Model::ApplySelected(const Job &job, const JobResult &result)
{
    const bool was_valid = backend_valid_;
    const bool was_reconnecting = health_.Reconnecting();
    const moonlight_backend_app_t app = SelectedApp();
    const unsigned position = selected_position();
    bool changed = false;
    const bool success = result.snapshot.online != 0;
    health_due_ms_ = now_ms_ + health_.Record(success);
    const bool was_wake_checking = wake_state_ == WakeState::checking;
    if (was_wake_checking)
    {
        if (success || now_ms_ >= wake_check_deadline_ms_)
            ClearWakeState();
        else
            health_due_ms_ = now_ms_ + 1000;
    }
    const bool was_going_to_sleep = sleep_state_ == SleepState::checking;
    if (was_going_to_sleep)
    {
        health_due_ms_ = now_ms_ + 1000;
        if (success && now_ms_ >= sleep_check_deadline_ms_)
        {
            sleep_state_ = SleepState::none;
            Notify(NoticeKind::warning, i18n::tr("The PC did not go to sleep"),
                   i18n::tr("It still answers after 30 seconds."));
        }
        else if (!success && !health_.Reconnecting())
            sleep_state_ = SleepState::none; // offline, as asked
    }
    if (success)
    {
        moonlight_backend_snapshot_t next = result.snapshot;
        const bool same_pc = std::strcmp(backend_.unique_id, next.unique_id) == 0;
        if (job.kind == JobKind::health && next.paired &&
            (!backend_.online || !backend_.paired || !same_pc))
            QueueSelectedRefresh();
        if (job.kind != JobKind::health)
            library_due_ms_ = now_ms_ + kLibraryRefreshMs;
        if (next.paired && backend_.paired && same_pc && !next.library_loaded)
        {
            next.app_count = backend_.app_count;
            next.library_loaded = backend_.library_loaded;
            changed = !backend_.same_host_state(next);
            next.apps = std::move(backend_.apps);
        }
        else
            changed = !(backend_ == next);
        backend_ = std::move(next);
        changed = Upsert(job.host, job.port, backend_) || changed;
        if (result.snapshot.library_loaded)
        {
            PublishCatalog(job.host, job.port, backend_);
            // Each app's box art once per visit to this PC, when the catalog lacks it.
            if (!session_only_ && prosperolight::forwarder_catalog::enabled() && backend_.paired)
                for (const moonlight_backend_app_t &app : backend_.apps)
                    if (std::find(catalog_asked_.begin(), catalog_asked_.end(), app.id) ==
                        catalog_asked_.end())
                    {
                        catalog_asked_.push_back(app.id);
                        if (!prosperolight::forwarder_catalog::has_poster(job.host, job.port,
                                                                          app.id))
                            catalog_wanted_.push_back(app.id);
                    }
        }
    }
    else
    {
        const char *error =
            result.snapshot.error[0] ? result.snapshot.error : i18n::tr("Sunshine did not answer");
        changed = backend_.online || backend_.result != result.snapshot.result ||
                  std::strcmp(backend_.error, error) != 0;
        backend_.online = 0;
        backend_.result = result.snapshot.result;
        Copy(backend_.error, sizeof(backend_.error), error);
    }
    backend_valid_ = true;
    if (changed)
        ArrangeAround(app, position);
    // While it reconnects, the list keeps showing the PC as it was.
    if (success || !health_.Reconnecting())
        changed = Remember(job.host, job.port, backend_, backend_.online != 0) || changed;
    AdvanceStartWake(success);
    return changed || !was_valid || was_reconnecting != health_.Reconnecting() ||
           was_wake_checking != (wake_state_ == WakeState::checking) ||
           was_going_to_sleep != (sleep_state_ == SleepState::checking);
}

void Model::PublishCatalog(const char *host, std::uint16_t port,
                           const moonlight_backend_snapshot_t &state)
{
    // An unpaired PC answers without its apps: what was written before stays.
    if (session_only_ || !state.online || !state.paired)
        return;
    const char *name = nullptr;
    for (std::uint32_t i = 0; i < config_.host_count; ++i)
        if (std::strcmp(config_.hosts[i].address, host) == 0 &&
            moonlight_config_host_port(&config_.hosts[i]) == port)
            name = config_.hosts[i].name[0] ? config_.hosts[i].name : state.name;
    // An answer can move its PC to another entry: that one's own refresh writes the file.
    if (!name)
        return;
    if (prosperolight::forwarder_catalog::publish_pc(name, host, port, state.apps))
        prosperolight_debug_line("catalog", "pc=%s:%u apps=%zu", host, port, state.apps.size());
}

void Model::Apply(const Job &job, JobResult &result)
{
    switch (job.kind)
    {
    case JobKind::discover:
        ApplyDiscovery(result);
        return;
    case JobKind::sweep:
    {
        const bool online = result.result == 0 && result.snapshot.online;
        bool changed = Remember(job.host, job.port, result.snapshot, online);
        if (online)
        {
            changed = Upsert(job.host, job.port, result.snapshot) || changed;
        }
        if (changed)
            ++revision_;
        return;
    }
    case JobKind::artwork:
        if (!IsSelected(job.host, job.port))
            return;
        KeepPicture(job.app_id, std::move(result.picture));
        if (!result.image.rgba.empty())
            artwork_ready_.push_back(std::move(result.image));
        return;
    case JobKind::check:
        // The player may have moved to another PC: its answer would name the wrong one.
        if (const moonlight_config_host_t *host = selected_host();
            host && IsSelected(job.host, job.port))
        {
            checked_ = {host->name[0] ? host->name : host->address, result.check};
            check_ready_ = true;
        }
        return;
    case JobKind::network:
        tested_.outcome = result.network;
        tested_.mbps = result.network_mbps;
        test_ready_ = true;
        return;
    case JobKind::wake:
        if (ApplyWake(job, result))
            ++revision_;
        return;
    case JobKind::sleep:
        ApplySleep(job, result.sleep);
        return;
    default:
        break;
    }

    // The player may have moved to another PC while this one answered.
    if (!IsSelected(job.host, job.port))
    {
        if (Remember(job.host, job.port, result.snapshot,
                     result.result == 0 && result.snapshot.online != 0))
            ++revision_;
        return;
    }
    const bool was_paired = backend_.paired != 0;
    const int was_running = backend_.current_app_id;
    // A health check that found nothing new leaves the screens as they are.
    if (ApplySelected(job, result))
        ++revision_;
    if (job.kind == JobKind::unpair)
    {
        if (result.result != 0)
            Notify(NoticeKind::error, i18n::tr("Unpairing failed"),
                   backend_.error[0] ? backend_.error : i18n::tr("Sunshine rejected the request."));
        else if (was_paired)
            Notify(NoticeKind::success, i18n::tr("Unpaired"),
                   i18n::tr("Pair again to use this PC. To revoke host access, check its "
                            "paired-client list."));
    }
    else if (job.kind == JobKind::stop)
    {
        if (result.result != 0)
            Notify(NoticeKind::error,
                   health_.Reconnecting() ? i18n::tr("Could not confirm the stop")
                                          : i18n::tr("The app did not stop"),
                   backend_.error[0] ? backend_.error : i18n::tr("Sunshine rejected the request."));
        // The PC can accept the request and keep the app (Sunshine holds on to one whose
        // start it has deferred): what it reports afterwards decides, not its answer.
        else if (backend_.online && backend_.current_app_id != 0)
            Notify(NoticeKind::warning, i18n::tr("The PC kept the app running"),
                   i18n::tr("Close it on the PC, or restart Sunshine there."), 8.0f);
        else if (was_running)
            Notify(NoticeKind::success, i18n::tr("App stopped"));
    }
    else if (job.kind == JobKind::refresh && job.announce && backend_.online && backend_.paired &&
             !result.snapshot.library_loaded)
        Notify(NoticeKind::warning, backend_.name, result.snapshot.error);
    else if (job.kind == JobKind::refresh && job.announce && !backend_.online)
    {
        Notify(NoticeKind::warning,
               std::string(backend_.name[0] ? backend_.name : job.host) +
                   i18n::tr(" is not answering"),
               backend_.error);
    }
}

} // namespace launcher
