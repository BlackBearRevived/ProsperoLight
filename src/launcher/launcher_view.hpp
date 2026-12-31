/*
 * ps5-native-app-boilerplate - ProsperoLight component.
 * Copyright (C) 2026 BlackBearReloaded
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include "launcher/launcher_model.hpp"
#include "launcher/launcher_settings.hpp"
#include "hdr_tone_mapping.hpp"

#include "core/input.hpp"
#include "core/tween.hpp"
#include "gfx/backdrop_spec.hpp"
#include "gfx/draw_list.hpp"
#include "ui/components.hpp"
#include "ui/feedback.hpp"
#include "ui/fonts.hpp"
#include "ui/glyphs.hpp"
#include "ui/motion.hpp"
#include "ui/theme.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace launcher
{

// ProsperoLight's own theme: frosted panels over a night-blue sky.
hui::ui::Theme moonlight_theme();

// One frame, back to front: backdrop, scene, a blurred copy of both, overlay.
struct Frame
{
    hui::gfx::BackdropSpec backdrop;
    hui::gfx::DrawList scene;
    hui::gfx::DrawList overlay;
    std::uint32_t glass_texture = 0;

    void reset()
    {
        backdrop = {};
        scene.clear();
        overlay.clear();
    }
};

// The colours a poster lends to the page while its app is selected.
struct Palette
{
    hui::gfx::Color dark;
    hui::gfx::Color mid;
    hui::gfx::Color accent;
};

// The launcher's four screens and their dialogs, drawn with the kit's
// widgets. It reads the Model and asks it for things; it owns no network or
// console call, so the same code draws on the PC for tests.
class View
{
  public:
    bool can_hold_to_exit() const;

    void set_exit_progress(float progress)
    {
        exit_progress_ = progress;
    }

    View(Model &model, const hui::ui::Fonts &fonts);

    void set_version(std::string version)
    {
        version_ = std::move(version);
    }
    void set_app_icon(std::uint32_t texture)
    {
        app_icon_ = texture;
    }
    // The app has just opened (true) or a stream has just ended (false).
    void set_first_start(bool first)
    {
        first_start_ = first;
    }
    // Where the app keeps its files, for the About screen.
    struct Storage
    {
        // False while the app uses its own sandboxed storage.
        bool access = false;
        std::string settings;
        std::string pairing;
        std::string logs;
    };
    void set_storage(const Storage &storage);
    // How many controllers have a signed-in user (1 to 4).
    void set_players(int count);
    // A stream that ended with an error: shown once, on the Games screen.
    void show_stream_error(const char *message);
    // A stream that ended after this many minutes without input. The notice stays
    // until the player is back and presses something. 0 shows nothing.
    void show_stream_idle(unsigned minutes)
    {
        pending_idle_ = minutes;
    }
    // The bitrate the last stream suggests, and whether single-slice frames slowed it:
    // shown once, when nothing else is open.
    void suggest_bitrate(const moonlight::BitrateOffer &offer)
    {
        bitrate_offer_ = offer;
    }

    // The colours of a decoded poster (RGBA pixels).
    static Palette palette_of(const unsigned char *rgba, int width, int height);
    // Box art, uploaded by the platform when its picture arrived.
    void set_artwork(int app_id, std::uint32_t texture, float aspect, const Palette &palette);
    // Textures the view no longer shows: the platform deletes them.
    std::vector<std::uint32_t> take_released_textures();

    void update(const hui::InputFrame &input, float dt, hui::ui::Feedback &feedback);
    void draw(Frame &frame) const;

    // The connecting screen's bar: where it is, its colour and how far it is.
    struct ConnectBar
    {
        hui::gfx::Rect rect;
        hui::gfx::Color fill;
        float progress = 0.0f;
    };
    ConnectBar connecting_bar() const;
    // Draws the connecting screen without the fill of its bar: the picture
    // the stream is given, which draws the fill itself from then on.
    // reconnecting: the one it shows after a network drop, which says how to stop.
    void set_plate(bool plate, bool reconnecting = false)
    {
        plate_ = plate;
        plate_reconnecting_ = plate && reconnecting;
    }

    // True once, when the stream should start.
    bool take_start_stream();
    int confirmed_running_app_id() const
    {
        return confirmed_app_;
    }
    bool forwarded_launch() const
    {
        return launch_from_forwarder_;
    }
    // A forwarded launch shows the connecting screen from the first frame, with no
    // sound and nothing of the launcher under it, until the stream takes over.
    void begin_forwarded(const std::string &app, const std::string &pc);
    // It did not start: the launcher appears, as it is.
    void end_forwarded();
    // The connecting screen says why this takes longer: the PC was sent a wake packet.
    void show_forwarded_waking();
    // A field is open for typing: a keyboard's keys are then text.
    bool text_open() const;
    bool forwarding() const
    {
        return forwarding_;
    }
    // Starts the selected app of the selected PC, as Start does: for a forwarded launch.
    void start_selected(hui::ui::Feedback &feedback);
    // Installing a newer release (launcher_model.hpp): the actions that do it,
    // and, once, that the app must close now so the helper can replace its files.
    void set_update_actions(const UpdateActions &actions)
    {
        update_actions_ = actions;
    }
    bool take_update_exit();
    // The question "Update now?" is on screen (a development build answers it itself).
    bool update_offer_open() const
    {
        return update_ui_ == UpdateUi::offer;
    }
    // The question about the bitrate or the answer of a connection check, while it is open.
    std::string dialog_title() const
    {
        return bitrate_dialog_.is_open()   ? bitrate_dialog_.content().title
               : check_dialog_.is_open()   ? check_dialog_.content().title
               : sleep_dialog_.is_open()   ? sleep_dialog_.content().title
               : network_dialog_.is_open() ? network_dialog_.content().title
                                           : std::string();
    }
    int screen() const
    {
        return screen_;
    }
    // Puts a screen up at once, without sound or animation. The launcher draws
    // every screen once before its first frame, so that the graphics driver
    // compiles what each one needs then, not at the first visit.
    void warm(int screen)
    {
        screen_ = screen;
        screen_age_ = 10.0f;
    }
    static constexpr int kScreenCount = 4;

  private:
    float exit_progress_ = 0.0f;

    struct Artwork
    {
        int app_id = 0;
        std::uint32_t texture = 0;
        float aspect = 1.0f;
        Palette palette;
    };

    void build();
    void restyle();
    void show(int screen, hui::ui::Feedback *feedback);
    void sync();
    void layout_actions();
    void sync_hosts();
    void sync_host_panel();
    void sync_games();
    void sync_settings_from_config();
    void open_topic(int tile, bool direct = false);
    void confirm_reset(hui::ui::Feedback &feedback);
    void ask_sleep(hui::ui::Feedback &feedback);
    void sync_profile(bool snap);
    void toast_hdr_off(unsigned mode);
    void toast_hevc_selected(unsigned mode);
    void apply_setting(int id);
    void apply_ambient(bool snap);
    void request_artwork();
    const Artwork *artwork(int app_id) const;
    int host_focus() const;
    bool on_host() const;
    hui::gfx::Rect host_inside() const;
    hui::gfx::Rect profile_inside() const;

    void update_hosts(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void set_host_zone(int zone, hui::ui::Feedback &feedback);
    void primary_host_action(hui::ui::Feedback &feedback);
    // No question, prompt or picker is open.
    bool quiet() const;
    void open_bitrate_offer(hui::ui::Feedback &feedback);
    void open_connection_check(const ConnectionCheck &check, hui::ui::Feedback &feedback);
    // The network test: its progress, which only Cancel closes, and what it found.
    hui::ui::DialogContent network_progress() const;
    void open_network_result(const NetworkTest &test, hui::ui::Feedback &feedback);
    void update_games(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void set_games_zone(int zone, hui::ui::Feedback &feedback);
    bool all_hidden() const;
    bool no_matches() const;
    void open_app_menu(hui::ui::Feedback &feedback);
    void run_app_menu(int tag, hui::ui::Feedback &feedback);
    // The selected game's own settings (Triangle, Game settings).
    void build_game_form();
    void open_game_page(hui::ui::Feedback &feedback);
    void close_game_page();
    void sync_game_page();
    void sync_selected_stream();
    void apply_game_setting(int id);
    void reset_game_settings();
    void update_game_page(const hui::InputFrame &input, hui::ui::Feedback &feedback);
    void launch(hui::ui::Feedback &feedback);
    void begin_stream(hui::ui::Feedback &feedback);
    bool launch_target_matches() const;
    void update_settings(const hui::InputFrame &input, hui::ui::Feedback &feedback);

    void draw_header(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_footer(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_hosts(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_host_icon(hui::ui::Canvas &canvas, const hui::gfx::Rect &row, int index,
                        float focus) const;
    void draw_host_state(hui::ui::Canvas &canvas, const hui::gfx::Rect &row, int index) const;
    void draw_games(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_app_art(hui::ui::Canvas &canvas, const hui::gfx::Rect &art, float radius,
                      const hui::ui::CardItem &item) const;
    void draw_settings(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_settings_grid(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_topic_title(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_page_title(hui::ui::Canvas &canvas, hui::ui::Painter &paint, const char *parent,
                         const char *title, const std::string &scope, hui::gfx::Color scope_color,
                         int glyph) const;
    void draw_form_rows(hui::ui::Canvas &canvas, hui::ui::Painter &paint, const hui::ui::Form &form,
                        int first, int end, bool explain_pairs, bool plain_actions) const;
    void draw_game_page(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_settings_rows(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_settings_help(hui::ui::Canvas &canvas, hui::ui::Painter &paint,
                            const hui::gfx::Rect &inside) const;
    void draw_language(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_about(hui::ui::Canvas &canvas, hui::ui::Painter &paint) const;
    void draw_pairing(hui::ui::Canvas &canvas) const;
    void draw_update(hui::ui::Canvas &canvas) const;
    void update_modal(const hui::InputFrame &input, float dt, hui::ui::Feedback &feedback);
    void open_update_failure(const char *reason, hui::ui::Feedback &feedback);
    void open_update_offer(hui::ui::Feedback &feedback, bool on_notes);
    void begin_update(hui::ui::Feedback &feedback);
    void draw_update_notes(hui::ui::Canvas &canvas) const;
    void draw_loader_tip(hui::ui::Canvas &canvas) const;
    void draw_connect_bar(hui::ui::Canvas &canvas) const;
    hui::ui::GlyphStyle glyphs(const hui::ui::Painter &paint) const;

    Model &model_;
    const hui::ui::Fonts &fonts_;
    hui::gfx::Rect host_panel_bounds_{816.0f, 262.0f, 1008.0f, 544.0f};
    std::vector<hui::gfx::Rect> host_action_rects_;
    hui::ui::Theme theme_;
    std::string version_;
    std::uint32_t app_icon_ = 0;
    unsigned seen_revision_ = 0;
    int screen_ = 0;
    float age_ = 0.0f;
    float screen_age_ = 10.0f;
    float clock_ = 0.0f;
    hui::ui::SpringColor ambient_[4];
    bool welcomed_ = false;
    bool first_start_ = true;

    // header
    hui::ui::TabBar tabs_;
    hui::ui::StatusBar status_;
    hui::ui::Chip profile_;
    // PCs
    hui::ui::ListView hosts_;
    hui::ui::Panel host_panel_;
    hui::ui::DetailList host_details_;
    hui::ui::PushButton open_games_;
    hui::ui::ButtonGroup host_actions_;
    static constexpr int kCommonActions = 4; // the actions every PC has; then, where offered:
    int network_action_ = -1;
    int sleep_action_ = -1;
    hui::ui::HoldButton remove_;
    hui::ui::EmptyState empty_;
    hui::ui::Spinner searching_;
    int host_zone_ = 0;
    int shown_host_ = -2;
    // Games
    hui::ui::GridView apps_;
    hui::ui::PushButton start_;
    hui::ui::PushButton stop_;
    hui::ui::SectionHeader shelf_;
    hui::ui::EmptyState no_apps_;
    hui::ui::Spinner loading_apps_;
    int games_zone_ = 0;
    hui::ui::Menu app_menu_; // Triangle: the selected app, and how the page is sorted
    int app_menu_id_ = 0;
    hui::ui::InputPrompt search_prompt_;
    std::vector<int> favourites_; // the listed apps drawn with a star, by id
    std::vector<int> tuned_;      // those with settings of their own, by id
    // What the selected app streams with: its own values over the PC's and the global ones.
    moonlight_stream_options_t selected_stream_{};
#if PROSPEROLIGHT_POST_DECODE_FRAMEGEN
    std::string framegen_notice_;
#endif
    // Game settings, over the Games page
    bool game_page_ = false;
    std::string game_page_name_;
    hui::ui::Form game_form_;
    bool game_custom_fps_ = false;
    unsigned game_default_mbps_ = 0; // what "Use default" is for the bitrate row
    std::vector<Artwork> artwork_;
    std::vector<std::uint32_t> released_;
    std::string art_host_;
    // Settings
    hui::ui::Form form_;
    hui::ui::Select copy_from_;
    std::vector<std::string> source_ids_;
    std::string user_name_, user_initial_;
    void profile_result(bool saved, const char *label);
    SettingsMenu menu_;
    hui::ui::Dialog reset_dialog_;
    hui::ui::Panel profile_panel_;
    hui::ui::Meter headroom_;
    hui::ui::DetailList profile_details_;
    prosperolight::hdr::DisplayLuminance hdr_display_; // the console's HDR calibration
    std::string tv_output_;
    hui::ui::Banner warning_;
    bool limits_apply_ = false;
    unsigned bitrate_mbps_ = 0; // what the selected PC streams with
    // About
    hui::ui::Panel credits_panel_;
    hui::ui::Panel start_panel_;
    hui::ui::DetailList files_;
    bool storage_access_ = false;
    Storage storage_;
    // overlays
    hui::tween::Spring pair_fade_;
    hui::ui::PinEntry pin_;
    hui::ui::Countdown pair_timer_;
    bool pair_timer_started_ = false;
    hui::ui::InputPrompt port_prompt_;
    hui::ui::InputPrompt host_prompt_;
    hui::ui::InputPrompt console_name_prompt_;
    // A one-time PIN from the PC, then the passphrase it was created for.
    hui::ui::InputPrompt one_time_pin_prompt_;
    hui::ui::InputPrompt passphrase_prompt_;
    hui::ui::Dialog unpair_dialog_;
    hui::ui::Dialog switch_dialog_;
    hui::ui::Dialog bitrate_dialog_;
    hui::ui::Dialog check_dialog_;
    hui::ui::Dialog sleep_dialog_;
    hui::ui::Dialog network_dialog_;
    // The PC and running app the sleep question is about.
    std::string sleep_host_;
    std::uint16_t sleep_port_ = 0;
    int sleep_app_ = 0;
    moonlight::BitrateOffer bitrate_offer_;
    std::string launch_host_;
    uint16_t launch_port_ = 0;
    int launch_target_ = 0, running_at_prompt_ = 0, confirmed_app_ = 0;
    bool launch_from_forwarder_ = false;
    // The update: the question, then the ring while the helper works.
    enum class UpdateUi : std::uint8_t
    {
        hidden,
        offer,
        notes, // What's new: the release notes
        working,
        closing,
        failed,
    };
    UpdateUi update_ui_ = UpdateUi::hidden;
    UpdateActions update_actions_;
    UpdateOffer update_offer_;
    UpdateProgress update_progress_;
    hui::ui::Dialog update_dialog_;
    hui::ui::ProgressRing update_ring_;
    hui::ui::TextView update_notes_;
    hui::tween::Spring update_notes_fade_;
    hui::tween::Spring update_fade_;
    float update_closing_age_ = 0.0f;
    bool update_exit_ = false;
    hui::ui::LoadingScreen loader_;
    float load_progress_ = 0.0f;
    bool launching_ = false;
    // Seconds since Start: the launcher fades to black, then hands over.
    float launch_age_ = 0.0f;
    bool plate_ = false;
    bool plate_reconnecting_ = false;
    bool forwarding_ = false;
    bool start_stream_ = false;
    hui::ui::ToastStack toasts_;
    std::string pending_error_;
    unsigned pending_idle_ = 0;
    int idle_toast_ = 0;
};

} // namespace launcher
