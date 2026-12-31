// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The graphics settings the start menu and the game share
// (viewer/src/graphics_settings): the game's defaults are the High preset,
// every preset is found again after it is set, only changed keys are
// written, and what is read is kept in range. Its own settings folder.
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "../viewer/src/graphics_settings.hpp"
#include "../viewer/src/viewer_state.hpp"

namespace {

namespace fs = std::filesystem;
using namespace openrts::viewer;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

[[nodiscard]] std::string state_text() {
    std::ifstream in(user_data_directory() / "viewer_state.ini", std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

} // namespace

int main() {
    // A settings folder of its own (viewer_state: %LOCALAPPDATA%\openRTS).
    const auto folder = fs::temp_directory_path() / "openrts_graphics_settings_test";
    std::error_code error;
    fs::remove_all(folder, error);
    fs::create_directories(folder / "openRTS");
    // An empty one there: no older settings copied in from beside the program.
    std::ofstream(folder / "openRTS" / "viewer_state.ini").close();
#ifdef _WIN32
    _putenv_s("LOCALAPPDATA", folder.string().c_str());
#else
    setenv("XDG_DATA_HOME", folder.string().c_str(), 1);
#endif

    const auto defaults = load_graphics_settings();
    check(defaults == GraphicsSettings{}, "nothing kept: the defaults");
    check(matching_graphics_preset(defaults) == GraphicsPreset::high, "the defaults are the High preset");

    for (int i = 0; i < graphics_preset_count; ++i) {
        auto settings = defaults;
        settings.hdr = true; // the look is not a preset's
        apply_graphics_preset(settings, static_cast<GraphicsPreset>(i));
        check(matching_graphics_preset(settings) == static_cast<GraphicsPreset>(i),
              std::string("a preset is found again: ") + graphics_preset_name(static_cast<GraphicsPreset>(i)));
        check(settings.hdr, "a preset leaves HDR alone");
    }
    auto custom = defaults;
    custom.effects.shadow_cascades = 4;
    check(!matching_graphics_preset(custom), "a setting changed by hand: no preset (Custom)");
    auto low = defaults;
    apply_graphics_preset(low, GraphicsPreset::low);
    check(!low.effects.ambient_occlusion && low.effects.lamp_shadows == 0 && !low.cloud_shadows && low.effects.shadow_map_size == 1024,
          "Low: no ambient occlusion, lamp or cloud shadows, 1024 maps");
    // Over a shared preset of strong settings (testers 2026-12-09: "Low"
    // shown chosen, the picture as heavy as before): the rays' shadows, the
    // shafts, the relief, the world's and the grass's reach go down too.
    auto strong = defaults;
    apply_graphics_preset(strong, GraphicsPreset::watt_burning);
    strong.effects.light_shafts = true;
    apply_graphics_preset(strong, GraphicsPreset::low);
    check(!strong.effects.ray_shadows && !strong.effects.light_shafts && !strong.effects.parallax && strong.world_draw_distance == 1200.0f &&
              strong.grass_density == 0.15f && strong.grass_reach == 60.0f && strong.effects.ray_sky == 0 && !strong.effects.ray_bounce,
          "Low over Watt-burning: nothing costly left");
    check(matching_graphics_preset(strong) == GraphicsPreset::low, "and it is Low");
    // The mist and the signals' light: none in Low, back in the others, as
    // thick as chosen; the lamps' light in the air off till asked for.
    check(defaults.effects.mist == 1.0f && defaults.effects.signal_lamps && defaults.effects.gradual_signals && !defaults.effects.lamp_air,
          "a new player's: the mist, the signals' light and its warming up");
    check(low.effects.mist == 0.0f && !low.effects.signal_lamps && !low.effects.lamp_air, "Low: none of them");
    auto thick = defaults;
    thick.effects.mist = 1.7f;
    thick.effects.lamp_air = true;
    check(matching_graphics_preset(thick) == GraphicsPreset::high, "a thicker mist, the lamps' light in the air: still High");
    apply_graphics_preset(thick, GraphicsPreset::medium);
    check(defaults.effects.wet_surfaces && defaults.effects.puddles && !low.effects.wet_surfaces && !thick.effects.wet_surfaces && !thick.effects.puddles,
          "wet surfaces: a new player's, not in Low nor Medium");
    check(thick.effects.mist == 1.7f && !thick.effects.lamp_air && !thick.effects.ground_mist,
          "Medium: the mist as thick as chosen, no light in the air, no low patches");
    apply_graphics_preset(low, GraphicsPreset::high);
    check(low == defaults, "from Low to High: the mist back");

    // Only what changed is written.
    auto changed = defaults;
    changed.effects.lamp_shadows = 5;
    changed.cloud_cover = 70.0f;
    changed.effects.mist = 0.5f;
    changed.effects.signal_lamps = false;
    changed.effects.gradual_signals = false;
    changed.effects.lamp_air = true;
    changed.effects.lamp_air_strength = 2.0f;
    changed.effects.ground_mist = false;
    changed.effects.puddles = false;
    save_graphics_settings(changed, defaults);
    const auto written = state_text();
    check(written.find("lamp_shadows=5") != std::string::npos && written.find("cloud_cover=70") != std::string::npos, "the changes written");
    check(written.find("shadow_distance") == std::string::npos && written.find("effect_ao") == std::string::npos,
          "the untouched defaults are not written");
    const auto read = load_graphics_settings();
    check(read == changed, "read back as written");

    // The sky's air: written and read back exactly (the Earth's again is
    // the Earth's: its soot's share has no short decimal).
    {
        auto hazy = read;
        hazy.atmosphere = openrts::renderer::Atmosphere{.haze = 25.0f, .haze_height = 1500.0f, .particles = 1.0f, .soot = 0.12f};
        save_graphics_settings(hazy, read);
        check(load_graphics_settings().atmosphere == hazy.atmosphere, "the sky's air read back as written");
        save_graphics_settings(read, hazy);
        check(load_graphics_settings().atmosphere == openrts::renderer::Atmosphere{}, "the Earth's air again, exactly");
    }

    // Out of range or broken values: kept in range, or the default.
    remember("shadow_cascades", "9");
    remember("shadow_distance", "5");
    remember("shadow_quality", "3000");
    remember("cloud_shadow_sharpness", "rubbish");
    remember("effect_ao_quality", "low");
    remember("light_falloff", "physical");
    remember("pbr", "0");
    const auto clamped = load_graphics_settings();
    check(clamped.effects.shadow_cascades == 4, "cascades at most 4");
    check(clamped.effects.shadow_distance == 100.0f, "shadow distance at least 100 m");
    check(clamped.effects.shadow_map_size == 2048, "a size between is 2048");
    check(clamped.cloud_shadow_sharpness == GraphicsSettings{}.cloud_shadow_sharpness, "a broken number: the default");
    check(clamped.effects.occlusion_low && clamped.physical_light, "words read");
    check(defaults.pbr && !clamped.pbr, "PBR on by default, off as kept");

    // The new renderer and HDR on by default (2026-12-21), so PBR works for
    // a new player; the renderer counts as chosen only once remembered.
    check(defaults.experimental && defaults.hdr, "the new renderer and HDR on by default");
    check(!renderer_chosen(), "the renderer not chosen while nothing is kept");
    remember("launcher_experimental", "0");
    remember("launcher_hdr", "0");
    const auto rts_look = load_graphics_settings();
    check(!rts_look.experimental && !rts_look.hdr && renderer_chosen(), "switched off by hand: kept off, and chosen");

    // A preset of one's own: its code and back, in a message, a file.
    OwnGraphicsPreset mine;
    mine.name = "Вечер: 4K/тени?";
    mine.settings = defaults;
    apply_graphics_preset(mine.settings, GraphicsPreset::ultra);
    mine.settings.tone_curve = 5;
    mine.settings.exposure = 1.25f;
    mine.settings.msaa = 8;
    mine.settings.smooth_train_textures = true;
    mine.settings.texture_size = 2;
    mine.settings.native_water = false;
    const auto code = graphics_preset_code(mine);
    check(code.starts_with("openRTS-graphics:1:"), "the code's prefix: " + code.substr(0, 24));
    check(code.size() < 1500, "the code fits a Discord message: " + std::to_string(code.size()));
    std::cout << "a preset's code: " << code.size() << " characters\n";
    const auto back = read_graphics_preset(code, GraphicsSettings{});
    check(back && back->name == mine.name && back->settings == mine.settings, "the code read back");
    const auto quoted = read_graphics_preset("смотри мой пресет:\n" + code + "\nпопробуй", GraphicsSettings{});
    check(quoted && quoted->settings == mine.settings, "the code in a message copied whole");
    auto broken = code;
    broken[broken.size() / 2] = broken[broken.size() / 2] == 'A' ? 'B' : 'A';
    check(!read_graphics_preset(broken, GraphicsSettings{}) || read_graphics_preset(broken, GraphicsSettings{})->settings != mine.settings,
          "a damaged code does not read as the preset");
    check(!read_graphics_preset("openRTS-graphics:1:", GraphicsSettings{}), "an empty code");
    check(!read_graphics_preset("openRTS-graphics:7:AAAA", GraphicsSettings{}), "a later version's code");
    check(!read_graphics_preset("привет, как дела", GraphicsSettings{}), "a message without a preset");
    // An older code without some keys: they stay as the player has them.
    auto base = defaults;
    base.cloud_cover = 77.0f;
    const auto partial = read_graphics_preset("name=old\nlamp_shadows=2\n", base);
    check(partial && partial->settings.effects.lamp_shadows == 2 && partial->settings.cloud_cover == base.cloud_cover, "keys not there kept");
    // The file: written under a name a file may have, read back by its name.
    check(save_own_graphics_preset(mine), "the preset's file written");
    const auto listed = load_own_graphics_presets();
    check(listed.size() == 1 && listed.front().name == mine.name && listed.front().settings == mine.settings, "the preset read from its folder");
    check(!listed.empty() && listed.front().file.filename().u8string() == u8"Вечер_ 4K_тени_.ini", "its file name");
    check(!listed.empty() && delete_own_graphics_preset(listed.front()) && load_own_graphics_presets().empty(), "the preset deleted");

    fs::remove_all(folder, error);
    if (failures == 0) std::cout << "graphics settings: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
