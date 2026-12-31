// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The start menu of openrts_game, in tabs:
// - Single player: a route, a consist and its path, the time of day, season,
//   weather and how the train starts;
// At its start it asks GitHub for the latest release (update.hpp) and offers
// it: update, later, or skip that version.
// - Network game: a server's address and the nick (the route, the time and
//   the train are the server's); the place for an own server, not there yet;
// - Settings: the RTS folder, language, keys, sound, the log, updates;
// - Graphics: presets, then every graphics setting of the game's panel in
//   groups, each with its load on the processor and the video card;
// - Mods: MODS_OPENRTS, each mod on or off and its place (mods_tab.hpp).
// All kept in viewer_state.ini. "Start" / "Connect" runs the game
// (openrts_viewer) as a process of its own; the menu waits for it and comes
// back. A network game's steps (connecting, waiting for a train, loading)
// are read from its "status:" lines in openrts.log and shown here.

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

#include "viewer_scene.hpp"

namespace openrts::game {

class Launcher final : public viewer::ViewerScene {
public:
    // `exe_dir`: where openrts_game.exe is (the game is looked for next to it).
    explicit Launcher(std::filesystem::path exe_dir);
    ~Launcher() override;

    [[nodiscard]] std::string_view title() const override { return "openRTS"; }
    [[nodiscard]] std::string attach(const viewer::SceneGpu&, viewer::ViewerCamera&) override { return {}; }
    void detach() override {}
    void update(renderer::ModelRenderer&, viewer::ViewerCamera&, const viewer::SceneClock&, const viewer::SceneInput&) override;
    [[nodiscard]] viewer::SceneEnvironment environment() const override;
    void submit(renderer::ModelRenderer&, const viewer::FrameView&) override {}
    void draw_overlay(const viewer::ViewerCamera&) const override;
    // The game's command line for the single player choice and for joining
    // the server (empty: not ready), and what the menu read (for
    // --print-command).
    [[nodiscard]] std::string command() const;
    [[nodiscard]] std::string network_command() const;
    [[nodiscard]] std::string summary() const;
    // Opens a tab by its key: single, network, settings, graphics, mods,
    // benchmark, info.
    void show_tab(std::string_view key);
    // No check for a new version at the start (--capture, --no-update-check).
    void set_update_check(bool on);
    // Started again by an update from `version`: said in the status line,
    // and "What's new" shows what changed since it.
    void set_updated_from(std::string version);
    // "What's new" once after an update (off for --capture).
    void set_whats_new_at_start(bool on);
    // Opens "What's new" with every version, folded (--whats-new).
    void show_whats_new();
    // --run-benchmark normal|full|ab: the Benchmark tab's button (the full
    // benchmark's, the A/B run's) pressed at the start; `seconds` each measure's (0: as
    // usual); `close_after`: the menu closes when the game has ended.
    void run_benchmark(std::string_view kind, int seconds, bool close_after);
    // --benchmark-seconds alone: the buttons' measures that long (checks).
    void set_benchmark_seconds(int seconds);
    // --benchmark-scene <key>: the scene chosen ("novokuznetsk-night"; with
    // --run-benchmark the one it runs).
    void set_benchmark_scene(std::string_view key);
    // --benchmark-ignore-busy: a benchmark started without the check of
    // other programs on the video card (gpu_busy.hpp), or without asking.
    void set_benchmark_ignore_busy(bool on);
    // --benchmark-ab-height <lines>: an A/B run's parts drawn at that height
    // (--run-benchmark ab or ab-study, the study of the cut-outs).
    void set_benchmark_ab_height(int lines);
    // --run-benchmark not started: other programs on the video card.
    [[nodiscard]] bool benchmark_refused_busy() const;
    // --benchmark-view message|graph: the chosen result's tab (captures).
    void show_benchmark_view(std::string_view which);
    // The benchmark's site (docs/benchmark.md, "The site"): --bench-site
    // <address> (a local one for tests: http://127.0.0.1:8787), --bench-nick
    // <nick>; --upload-benchmark / --delete-benchmark-upload: the newest
    // result sent (deleted) at the start, the answer printed, the menu
    // closed after it.
    void set_benchmark_site(std::string_view address);
    void set_benchmark_nick(std::string_view nick);
    void benchmark_site_at_start(bool upload, bool remove);
    // An update is installed (the menu is started again), or the game's
    // "Quit the game": the window closes.
    [[nodiscard]] bool wants_close() const override;
    [[nodiscard]] bool restarting() const;
    // The Discord profile: "in the menu"; nothing while the game runs (the
    // game says its own).
    [[nodiscard]] std::optional<viewer::ScenePresence> presence() const override;
    [[nodiscard]] bool wants_discord_joins() const override { return true; }
    void discord_join(const std::string& secret) override;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace openrts::game
