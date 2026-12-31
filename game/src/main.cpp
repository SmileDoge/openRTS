// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// openrts_game: the start menu. It chooses the route, consist, path, time and
// settings and runs the game (openrts_viewer) as a process of its own.

#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(OPENRTS_HAS_IMGUI) && defined(OPENRTS_HAS_WGPU)
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <openrts/core/core.hpp>
#include <openrts/platform/power_throttling.hpp>
#include <openrts/renderer/webgpu_context.hpp>

#include "exit_codes.hpp"
#include "launcher.hpp"
#include "log_console.hpp"
#include "update.hpp"
#include "window_viewer.hpp"

namespace {

std::filesystem::path executable_folder(const char* argv0) {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH * 4];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
    if (length > 0 && length < std::size(buffer)) return std::filesystem::path(buffer).parent_path();
#endif
    std::error_code error;
    return std::filesystem::absolute(argv0, error).parent_path();
}

} // namespace

int main(int argc, char* argv[]) {
#ifdef _WIN32
    // The console takes the program's UTF-8 as such (chcp 65001), the
    // game's (openrts_viewer, in this console) too: the Russian lines came
    // out in the console's code page, 866 (testers, 2026-12-04).
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    // The console's lines (F2) from the first one on.
    openrts::viewer::start_log_capture();
    const auto folder = executable_folder(argv[0]);
    openrts::game::Launcher menu(folder);
    // Never slowed by Windows behind another window (power_throttling.hpp);
    // after the menu's settings: the line in their language.
    if (const auto line = openrts::platform::never_throttle_line(); !line.empty()) std::cout << line << std::endl;
    const std::vector<std::string_view> args(argv + 1, argv + argc);
    // --check-update [version]: the latest release against this build (or
    // against `version`, as if this were it), printed with what changed
    // since; --install-latest <folder>: that release laid over <folder> the
    // way the menu's window does it (no window either way).
    if (!args.empty() && (args[0] == "--check-update" || args[0] == "--install-latest")) {
        namespace update = openrts::update;
        using namespace std::chrono_literals;
        update::Updater updater;
        const bool as_version = args[0] == "--check-update" && args.size() > 1;
        updater.check(as_version ? std::string(args[1]) : std::string(openrts::core::version()));
        while (updater.busy()) std::this_thread::sleep_for(100ms);
        auto status = updater.status();
        if (!status.release) {
            std::cout << "check failed: " << status.error << ": " << status.detail << '\n';
            return 1;
        }
        const auto& release = *status.release;
        std::cout << "latest " << release.tag << " (" << release.archive_name << ", " << release.archive_size << " bytes, sha256 "
                  << (!release.sha256.empty() ? release.sha256 : release.sha256_url.empty() ? std::string("none") : "from the .sha256 file")
                  << "); this build " << openrts::core::version()
                  << (status.stage == update::Updater::Stage::available ? ": newer, offered" : ": not newer") << '\n'
                  << "summary: " << release.summary << '\n';
        for (const auto& version : release.changes) {
            std::cout << "changes " << version.tag << " - " << version.title << ": " << version.lines.size() << " lines\n";
            for (const auto& line : version.lines)
                std::cout << "  " << static_cast<int>(line.kind) << ' ' << line.text.substr(0, 100) << '\n';
        }
        if (args[0] == "--check-update") return 0;
        if (args.size() < 2) {
            std::cout << "--install-latest <folder>\n";
            return 1;
        }
        const std::filesystem::path target(std::u8string(args[1].begin(), args[1].end()));
        const auto work = std::filesystem::temp_directory_path() / "openrts_update";
        updater.install(target, work, work / "old_files.txt");
        std::uint64_t shown = 0;
        while (updater.busy()) {
            std::this_thread::sleep_for(100ms);
            status = updater.status();
            if (status.done >= shown + (8u << 20)) {
                shown = status.done;
                std::cout << "downloaded " << status.done / 1048576 << " of " << status.total / 1048576 << " MB\n";
            }
        }
        status = updater.status();
        if (status.stage != update::Updater::Stage::installed) {
            std::cout << "update failed: " << status.error << ": " << status.detail << '\n';
            return 1;
        }
        std::cout << "installed into " << openrts::core::path_text(target) << "; old files listed in " << openrts::core::path_text((work / "old_files.txt")) << '\n';
        return 0;
    }
    // --print-command: what Start and Connect would run, without a window.
    if (!args.empty() && args[0] == "--print-command") {
        std::cout << menu.summary() << '\n' << menu.command() << '\n' << menu.network_command() << '\n';
        return 0;
    }
    openrts::viewer::WindowOptions options;
    options.menu = true;
    options.title = "openRTS " + openrts::core::version_text();
    options.sound = false;
    options.msaa = 1;
    // --tab single|network|settings|graphics|mods|benchmark|info opens that tab; --capture <file> draws
    // the menu into a file after a second and exits (a smoke test, no check
    // for a new version, no "What's new" of its own); --no-update-check;
    // --updated <version>: started again by an update from that version;
    // --whats-new: "What's new" with every version open at the start;
    // --run-benchmark normal|full|ab|ab-study: the benchmark started at once
    // (the button's run, the full one's, the A/B run's, the A/B run's study
    // of the cut-outs), the menu closed after it; --benchmark-ab-height
    // <lines>: an A/B run's parts drawn at that height;
    // --benchmark-seconds <s>: each measure that long (short checks);
    // --benchmark-ignore-busy: started even with other programs on the video
    // card (else 2 s of checking first: busy, the run is refused);
    // --benchmark-view message|graph: the chosen result's tab (captures).
    // The benchmark's site (docs/benchmark.md, "The site"): --bench-site
    // <address> (else OPENRTS_BENCH_SITE, else https://bench.openrts.dev),
    // --bench-nick <nick>; --upload-benchmark: the newest result sent at
    // the start (as its button), --delete-benchmark-upload: deleted; the
    // answer printed and the menu closed after either.
    std::optional<std::string> run_benchmark; // normal, full, ab
    int benchmark_seconds = 0;
    bool site_upload = false, site_delete = false;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (args[i] == "--no-update-check") {
            menu.set_update_check(false);
        } else if (args[i] == "--upload-benchmark" || args[i] == "--delete-benchmark-upload") {
            (args[i] == "--upload-benchmark" ? site_upload : site_delete) = true;
            menu.set_update_check(false);
            menu.set_whats_new_at_start(false);
        } else if (args[i] == "--whats-new") {
            menu.show_whats_new();
        } else if (args[i] == "--benchmark-ignore-busy") {
            menu.set_benchmark_ignore_busy(true);
        } else if (i + 1 >= args.size()) {
            break;
        } else if (args[i] == "--tab") {
            menu.show_tab(args[++i]);
        } else if (args[i] == "--capture") {
            options.capture_path = std::string(args[++i]);
            options.capture_at = 1.0f;
            options.capture_ui = true; // the menu is all interface
            menu.set_update_check(false);
            menu.set_whats_new_at_start(false);
        } else if (args[i] == "--run-benchmark") {
            run_benchmark = std::string(args[++i]);
            menu.set_update_check(false);
            menu.set_whats_new_at_start(false);
        } else if (args[i] == "--benchmark-seconds") {
            benchmark_seconds = std::atoi(std::string(args[++i]).c_str());
        } else if (args[i] == "--benchmark-scene") {
            menu.set_benchmark_scene(args[++i]);
        } else if (args[i] == "--benchmark-view") {
            menu.show_benchmark_view(args[++i]);
        } else if (args[i] == "--benchmark-ab-height") {
            menu.set_benchmark_ab_height(std::atoi(std::string(args[++i]).c_str()));
        } else if (args[i] == "--bench-site") {
            menu.set_benchmark_site(args[++i]);
        } else if (args[i] == "--bench-nick") {
            // As typed, in UTF-8 (argv is in the system's code page: a
            // Cyrillic nick came as "????").
            ++i;
            const auto wide = openrts::core::utf8_arguments(argc, argv);
            menu.set_benchmark_nick(wide.size() == args.size() + 1 ? std::string_view(wide[i + 1]) : args[i]);
        } else if (args[i] == "--updated") {
            menu.set_updated_from(std::string(args[++i]));
        } else if (args[i] == "--backend") {
            // The graphics API for this run (auto, vulkan, dx12, opengl), as
            // the game's: a video card whose automatic choice crashes the
            // menu itself (2026-12-06, an AMD R7's OpenGL) still opens it.
            options.backend = openrts::renderer::parse_graphics_backend(args[++i]);
        }
    }
    if (run_benchmark) {
        menu.run_benchmark(*run_benchmark, benchmark_seconds, true);
    } else if (benchmark_seconds > 0) {
        menu.set_benchmark_seconds(benchmark_seconds);
    }
    if (site_upload || site_delete) menu.benchmark_site_at_start(site_upload, site_delete);
    int result = openrts::viewer::run_window_viewer(menu, options);
    if (menu.benchmark_refused_busy()) result = openrts::viewer::exit_code::gpu_busy;
    // Updated: the new menu in this one's place.
    if (menu.restarting())
        openrts::update::start_process(folder / "openrts_game.exe", "--updated " + std::string(openrts::core::version()));
    return result;
}

#else
#include <openrts/simulation/simulation.hpp>

int main() {
    std::cout << "openRTS game skeleton; simulation: " << openrts::simulation::module_name() << '\n';
    return 0;
}
#endif
