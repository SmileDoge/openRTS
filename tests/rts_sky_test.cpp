// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include <openrts/formats/environment.hpp>
#include <glm/geometric.hpp>

#include <openrts/renderer/native_sky.hpp>
#include <openrts/renderer/rts_sky.hpp>

namespace {

int failures = 0;

void check(const bool condition, const char* what) {
    if (!condition) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

constexpr char environment_text[] = R"(SIMISA@@@@@@@@@@JINX0w0t______
world (
    world_fog_distance ( 200 )
    world_fog_day_colour ( ff888888 )
    world_sky (
        world_sky_nlayers_behind_satellites ( 3 )
        world_sky_layers ( 2
            world_sky_layer (
                world_sky_layer_top ( world_sky_layer_top_nfaces ( 8 ) world_sky_layer_top_radius ( 800 ) world_sky_layer_top_height ( 250 ) )
                world_sky_layer_edge ( world_sky_layer_edge_steps ( 1 world_sky_layer_edge_step_height ( 0 ) world_sky_layer_edge_step_radius ( 1800 ) ) )
                world_anim_shader (
                    world_anim_shader_frames ( 1 world_anim_shader_frame ( world_anim_shader_frame_uvscroll ( 0 0.004 ) ) )
                    world_shader ( TexDiff terrain_texslots ( 1 terrain_texslot ( sky.ace 1 0 ) ) )
                )
            )
            world_sky_layer (
                world_sky_layer_fadein ( 16:00:00 18:00:00 )
                world_sky_layer_fadeout ( 06:00:00 08:00:00 )
                world_sky_layer_top ( world_sky_layer_top_nfaces ( 8 ) world_sky_layer_top_radius ( 800 ) world_sky_layer_top_height ( 550 ) )
                world_sky_layer_edge ( world_sky_layer_edge_steps ( 2
                    world_sky_layer_edge_step_height ( 500 ) world_sky_layer_edge_step_radius ( 1400 )
                    world_sky_layer_edge_step_height ( 240 ) world_sky_layer_edge_step_radius ( 1650 ) ) )
                world_anim_shader (
                    world_anim_shader_frames ( 1 world_anim_shader_frame ( world_anim_shader_frame_uvtiles ( 2 2 ) ) )
                    world_shader ( BlendATex terrain_texslots ( 1 terrain_texslot ( night.ace 2 0 ) ) )
                )
            )
        )
        world_sky_satellites ( 1
            world_sky_satellite (
                world_sky_satellite_low_scale ( 200 )
                world_sky_satellite_high_scale ( 150 )
                world_sky_satellite_rise_position ( 0 )
                world_sky_satellite_rise_time ( 07:13:00 )
                world_sky_satellite_set_time ( 17:02:00 )
                world_sky_satellite_dir_rise_colour ( ff776755 )
                world_sky_satellite_dir_high_colour ( ff999999 )
                world_sky_satellite_dir_set_colour ( ff776755 )
                world_sky_satellite_amb_rise_colour ( ff202020 )
                world_sky_satellite_amb_high_colour ( ff404040 )
                world_sky_satellite_amb_set_colour ( ff202020 )
                world_anim_shader ( world_shader ( AddATexDiff terrain_texslots ( 1 terrain_texslot ( sun.ace 1 0 ) ) ) )
            )
        )
    )
    world_water (
        world_water_layers ( 2
            world_water_layer (
                world_water_layer_height ( -.3 )
                world_anim_shader (
                    world_anim_shader_frames ( 1 world_anim_shader_frame ( world_anim_shader_frame_uvtiles ( 8 8 ) ) )
                    world_shader ( TexDiff terrain_texslots ( 1 terrain_texslot ( watertop.ace 1 0 ) ) )
                )
            )
            world_water_layer (
                world_water_layer_height ( 0 )
                world_anim_shader (
                    world_anim_shader_frames ( 1
                        world_anim_shader_frame ( world_anim_shader_frame_uvscroll ( 0 0.005 ) )
                        world_shader ( BlendATex terrain_texslots ( 1 terrain_texslot ( dots14.ace 1 0 ) ) )
                    )
                )
            )
        )
    )
)
)";

[[nodiscard]] bool near(const float a, const float b, const float tolerance = 1e-3f) {
    return std::fabs(a - b) <= tolerance;
}

} // namespace

int main() {
    namespace rts = openrts::renderer::rts;
    const auto file = std::filesystem::temp_directory_path() / "openrts-sky-test.env";
    {
        std::ofstream output(file, std::ios::binary);
        output << environment_text;
    }
    const auto environment = openrts::formats::load_environment(file);
    std::filesystem::remove(file);

    check(environment.ok(), "environment parsed");
    check(environment.layers_behind_satellites == 3, "layers behind satellites");
    check(environment.sky_layers.size() == 2 && environment.satellites.size() == 1, "layer and satellite counts");
    if (failures) return 1;

    const auto& base = environment.sky_layers[0];
    const auto& night = environment.sky_layers[1];
    check(base.top_faces == 8 && base.top_radius == 800 && base.top_height == 250, "top cap");
    check(base.edge_steps.size() == 1 && base.edge_steps[0].radius == 1800, "edge step");
    check(base.shader.shader_name == "TexDiff" && base.shader.texture == "sky.ace", "layer shader");
    check(base.shader.frames.size() == 1 && base.shader.frames[0].has_uv_scroll
              && near(base.shader.frames[0].uv_scroll[1], 0.004f),
          "uv scroll");
    check(night.shader.texture_addressing == 2 && near(night.shader.frames[0].uv_tiles[0], 2.0f), "night tiles");
    // RTS normalisation: fade-in moved before midnight.
    check(night.fade_in_start == 16 * 3600 - 86400 && night.fade_in_end == 18 * 3600 - 86400, "fade-in normalised");
    check(night.fade_out_start == 6 * 3600 && night.fade_out_end == 8 * 3600, "fade-out");

    // Water layers; the second's world_shader sits inside its frames block
    // (Novokuznetsk), where RTS's text search still finds it.
    check(environment.water && environment.water->layers.size() == 2, "water layers");
    if (environment.water && environment.water->layers.size() == 2) {
        const auto& bottom = environment.water->layers[0].shader;
        const auto& top = environment.water->layers[1].shader;
        check(bottom.shader_name == "TexDiff" && bottom.texture == "watertop.ace", "water layer shader");
        check(top.shader_name == "BlendATex" && top.texture == "dots14.ace", "shader inside the frames block");
        check(top.frames.size() == 1 && top.frames[0].has_uv_scroll, "frames before the misplaced shader");
    }

    // Night layer: invisible at noon, opaque at 3:00, half faded in at 17:00.
    check(!rts::evaluate_layer_fade(night, 12 * 3600).visible, "night layer hidden at noon");
    const auto night_3am = rts::evaluate_layer_fade(night, 3 * 3600);
    check(night_3am.visible && !night_3am.fading && near(night_3am.alpha, 1.0f), "night layer at 3:00");
    check(near(rts::evaluate_layer_fade(night, 17 * 3600).alpha, 0.5f), "night layer at 17:00");
    check(near(rts::evaluate_layer_fade(night, 7 * 3600).alpha, 0.5f), "night layer at 7:00");

    // Sun on a northern tile in summer: culminates mid-way between rise and set.
    const auto& sun = environment.satellites[0];
    const auto noon = (sun.rise_time + sun.set_time) / 2;
    const auto culminating = rts::evaluate_satellite(sun, noon, 14554, rts::Season::summer);
    const auto expected_elevation = static_cast<float>(90.0 - rts::route_latitude(14554) + 22.5);
    check(culminating.visible, "sun visible at noon");
    check(near(culminating.elevation_degrees, expected_elevation, 0.05f), "culmination elevation");
    check(near(culminating.azimuth_degrees, 180.0f, 0.5f), "culmination azimuth");
    check(culminating.direct_colour == 0xFF999999u && culminating.ambient_colour == 0xFF404040u, "noon colours");
    check(!rts::evaluate_satellite(sun, 2 * 3600, 14554, rts::Season::summer).visible, "sun hidden at night");
    // The tile row's latitude (Goode's homolosine): Kuban 44.32°,
    // Novokuznetsk 53.73° (the town 53.75°), Uspensk 64.42°, the south.
    check(near(static_cast<float>(rts::route_latitude(14554)), 44.32f, 0.01f) &&
              near(static_cast<float>(rts::route_latitude(15038)), 53.73f, 0.01f) &&
              near(static_cast<float>(rts::route_latitude(15540)), 64.42f, 0.01f) &&
              near(static_cast<float>(rts::route_latitude(10000)), -39.59f, 0.01f),
          "the tile row's latitude");
    // A route with a point of its own: the row of its latitude.
    for (const double latitude : {50.45, 53.76, 41.0, 40.0, 0.0, -33.9, 84.0})
        check(near(static_cast<float>(rts::route_latitude(rts::latitude_row(latitude))), static_cast<float>(latitude), 0.1f), "the row of a latitude");
    // openRTS's own sun: by the route's row on the map, by 50° north off it.
    check(near(static_cast<float>(rts::route_latitude(rts::own_sky_row(0))), 50.0f, 0.05f) && rts::own_sky_row(40000) == rts::own_sky_row(0)
              && rts::own_sky_row(14554) == 14554 && rts::own_sky_row(10000) == 10000,
          "a new route at tile 0 has a sun of 50° north");
    // Uspensk in winter (testers 2026-11-29): RTS's crude latitude put its
    // noon sun 4° under the horizon; the file's day keeps it 10° up.
    const auto uspensk = rts::evaluate_satellite(sun, noon, 15540, rts::Season::winter);
    check(uspensk.visible && near(uspensk.elevation_degrees, 10.0f, 0.05f), "a winter noon far north: the sun 10° up");
    const auto kuban_winter = rts::evaluate_satellite(sun, noon, 14554, rts::Season::winter);
    check(near(kuban_winter.elevation_degrees, static_cast<float>(90.0 - 44.3212 - 22.5), 0.05f), "a winter noon in the south: its own height");

    // A short margin (a sun rising near the south, Pavlovsk's spring:
    // rise_position 166, 789 s on a northern tile): RTS's weights leave 0..1
    // past 3 margins from noon, its direct colour blue at 9:00 and pink at
    // 10:30 (testers 2026-12-09); the steady colours are the high ones there,
    // mixed in 0..1 just after the rise, and the physically based path
    // lights by them.
    {
        openrts::formats::SkySatellite pavlovsk = sun;
        pavlovsk.rise_position = 166;
        pavlovsk.rise_time = 6 * 3600 + 27 * 60;
        pavlovsk.set_time = 20 * 3600 + 33 * 60;
        pavlovsk.direct_colours[0] = 0xFFFCFBAFu;
        pavlovsk.direct_colours[1] = 0xFFEEEEEEu;
        pavlovsk.direct_colours[2] = 0xFFF0CB95u;
        pavlovsk.ambient_colours[0] = 0xFF303030u;
        pavlovsk.ambient_colours[1] = 0xFFAAAAAAu;
        pavlovsk.ambient_colours[2] = 0xFF303030u;
        const auto nine = rts::evaluate_satellite(pavlovsk, 9 * 3600, 14910, rts::Season::spring);
        check(nine.direct_colour == 0xFF5963FFu && nine.ambient_colour == 0xFFFFFFFFu, "RTS's colours at 9:00: a blue sun, a white ambient");
        check(nine.steady_direct_colour == 0xFFEEEEEEu && nine.steady_ambient_colour == 0xFFAAAAAAu, "steady colours at 9:00: the high ones");
        const auto half_past_ten = rts::evaluate_satellite(pavlovsk, 10 * 3600 + 1800, 14910, rts::Season::spring);
        check(half_past_ten.direct_colour == 0xFFFA0AFFu && half_past_ten.steady_direct_colour == 0xFFEEEEEEu, "10:30: RTS's pink, the steady high");
        const auto after_rise = rts::evaluate_satellite(pavlovsk, pavlovsk.rise_time + 394, 14910, rts::Season::spring);
        check(after_rise.steady_direct_colour == 0xFFF5F4CEu, "just after the rise: half the rise colour, half the high");
        auto pavlovsk_environment = environment;
        pavlovsk_environment.satellites.front() = pavlovsk;
        rts::SkySimulation pavlovsk_sky(pavlovsk_environment);
        const auto rts_nine = pavlovsk_sky.update(9 * 3600, 0.0f, 14910, rts::Season::spring);
        const auto steady_nine = pavlovsk_sky.update(9 * 3600, 0.0f, 14910, rts::Season::spring, true);
        check(near(rts_nine.lighting.sun_diffuse.x, 0x59 / 255.0f) && near(rts_nine.lighting.sun_diffuse.z, 1.0f), "RTS's path: RTS's blue sun");
        check(near(steady_nine.lighting.sun_diffuse.x, 0xEE / 255.0f) && near(steady_nine.lighting.sun_diffuse.z, 0xEE / 255.0f) &&
                  near(steady_nine.lighting.sun_ambient.x, 0xAA / 255.0f) && near(steady_nine.fog_colour.z, 0xEE / 255.0f) &&
                  steady_nine.satellites.front().direct_colour == 0xFFEEEEEEu,
              "the steady path: the high colours");
        check(near(steady_nine.world_lit, rts_nine.world_lit), "how lit the world is: RTS's on both paths");
    }

    // Simulation: noon light comes from the sun, night falls back to the ambient floor.
    rts::SkySimulation simulation(environment);
    const auto day = simulation.update(noon, 0.0f, 14554, rts::Season::summer);
    check(!day.night && near(day.lighting.sun_diffuse.x, 0x99 / 255.0f), "day lighting");
    check(day.lighting.sun_direction.y < 0.0f, "sun shines downwards");
    const auto midnight = simulation.update(0, 1.0f, 14554, rts::Season::summer);
    check(midnight.night && near(midnight.lighting.sun_ambient.x, 0x15 / 255.0f), "night ambient floor");
    check(near(midnight.layers[0].uv_offset[1], 0.004f), "uv scroll accumulates");
    check(near(midnight.fog_end, 1700.0f), "fog end from visible layers");

    // openRTS's own sky (native_sky.hpp): a blue zenith at noon, the
    // horizon under a low sun red, the night dark, the air letting through
    // less of the low sun's blue than of its red.
    {
        const glm::vec3 high_sun = glm::normalize(glm::vec3{0.0f, 0.77f, 0.64f});
        const auto zenith = openrts::renderer::atmosphere_radiance(300.0f, {0.0f, 1.0f, 0.0f}, high_sun);
        check(zenith.z > zenith.y && zenith.y > zenith.x && zenith.z > 0.1f && zenith.z < 2.0f, "native sky: blue zenith at noon");
        const glm::vec3 low_sun = glm::normalize(glm::vec3{0.0f, 0.05f, 1.0f});
        const auto towards = openrts::renderer::atmosphere_radiance(300.0f, glm::normalize(glm::vec3{0.0f, 0.03f, 1.0f}), low_sun);
        check(towards.x > towards.z, "native sky: the horizon red under a low sun");
        const auto dark = openrts::renderer::atmosphere_radiance(300.0f, {0.0f, 1.0f, 0.0f}, glm::normalize(glm::vec3{0.0f, -0.5f, 1.0f}));
        check(dark.x + dark.y + dark.z < 0.001f, "native sky: dark at night");
        const auto through = openrts::renderer::atmosphere_transmittance(300.0f, low_sun);
        check(through.x > through.z && through.x <= 1.0f && through.z >= 0.0f, "native sky: the low sun reddened");
        // The fog's ring: from the sun's way round to its back, crowded
        // towards the sun; under a low sun its horizon brighter than away.
        using openrts::renderer::fog_ring_angle;
        using openrts::renderer::FogRing;
        bool rising = fog_ring_angle(0) == 0.0f && near(fog_ring_angle(FogRing::count - 1), 3.14159265f);
        for (std::size_t i = 1; i < FogRing::count; ++i) rising = rising && fog_ring_angle(i) > fog_ring_angle(i - 1);
        check(rising && fog_ring_angle(1) < fog_ring_angle(FogRing::count - 1) - fog_ring_angle(FogRing::count - 2),
              "fog ring: angles crowded towards the sun");
        const auto behind = openrts::renderer::atmosphere_radiance(300.0f, glm::normalize(glm::vec3{0.0f, 0.03f, -1.0f}), low_sun);
        check(towards.x + towards.y + towards.z > behind.x + behind.y + behind.z, "fog ring: the horizon towards a low sun brighter");
    }

    // The sky's air (atmosphere.hpp): the Earth's by default, exactly the
    // coefficients the sky always had; the presets colour it as their
    // causes do.
    {
        using openrts::renderer::Atmosphere;
        using openrts::renderer::atmosphere_preset;
        using openrts::renderer::atmosphere_radiance;
        using openrts::renderer::atmosphere_transmittance;
        const auto earth = openrts::renderer::atmosphere_medium(Atmosphere{});
        check(earth.earth && earth.rayleigh[0] == 5.802e-6 && earth.rayleigh[2] == 33.1e-6 && earth.mie_scattering[1] == 3.996e-6
                  && earth.mie_extinction[2] == 4.40e-6 && earth.ozone[1] == 1.881e-6 && earth.layer[1] == 0.0 && earth.haze_height == 1200.0,
              "atmosphere: the Earth's coefficients exactly");
        check(openrts::renderer::matching_atmosphere_preset(Atmosphere{}) == 0
                  && openrts::renderer::matching_atmosphere_preset(atmosphere_preset(3).air) == 3
                  && openrts::renderer::matching_atmosphere_preset(Atmosphere{.air = 1.01f}) == openrts::renderer::atmosphere_preset_count,
              "atmosphere: presets found again, a moved slider custom");
        check(openrts::renderer::clamped(Atmosphere{.haze = 1000.0f, .ozone = -1.0f}).haze == 300.0f
                  && openrts::renderer::clamped(Atmosphere{.haze = 1000.0f, .ozone = -1.0f}).ozone == 0.0f,
              "atmosphere: held within its ranges");
        const glm::vec3 sun6 = glm::normalize(glm::vec3{0.0f, 0.1045f, 0.9945f});
        const auto clear = atmosphere_transmittance(300.0f, sun6);
        const auto smoke = atmosphere_transmittance(300.0f, sun6, atmosphere_preset(2).air);
        check(smoke.x < clear.x && smoke.x / (smoke.z + 1e-6f) > clear.x / clear.z, "atmosphere: smoke dims and reddens the sun");
        const glm::vec3 high = glm::normalize(glm::vec3{0.0f, 0.64f, 0.77f});
        const auto smoke_high = atmosphere_transmittance(300.0f, high, atmosphere_preset(2).air);
        check(smoke_high.x > 1.5f * smoke_high.z, "atmosphere: smoke's sun reddened even high up");
        const auto haze = atmosphere_transmittance(300.0f, sun6, atmosphere_preset(1).air);
        check(haze.y < 0.6f * clear.y, "atmosphere: haze dims a low sun (its low layer not missed by the steps)");
        // After sunset (4 degrees down), 20 degrees up towards it: the
        // volcanic layer still lit, pink (red and blue over green).
        const glm::vec3 set = glm::normalize(glm::vec3{0.0f, -0.07f, 1.0f});
        const glm::vec3 up20 = glm::normalize(glm::vec3{0.0f, 0.342f, 0.94f});
        const auto twilight = atmosphere_radiance(300.0f, up20, set);
        const auto volcanic = atmosphere_radiance(300.0f, up20, set, atmosphere_preset(3).air);
        check(volcanic.x > 2.0f * twilight.x && volcanic.x > volcanic.y, "atmosphere: the volcanic layer glows red after sunset");
        const auto mountain = atmosphere_radiance(300.0f, {0.0f, 1.0f, 0.0f}, high, atmosphere_preset(4).air);
        const auto zenith = atmosphere_radiance(300.0f, {0.0f, 1.0f, 0.0f}, high);
        check(mountain.z < zenith.z && mountain.z > 2.0f * mountain.x, "atmosphere: mountain air a deeper blue");
        // The raspberry sunset: the sun 2 degrees up, the sky 10 degrees up
        // towards it red and blue over green; by day the zenith still blue.
        const glm::vec3 sun2 = glm::normalize(glm::vec3{0.0f, 0.035f, 1.0f});
        const glm::vec3 up10 = glm::normalize(glm::vec3{0.0f, 0.176f, 0.985f});
        const auto raspberry = atmosphere_radiance(300.0f, up10, sun2, atmosphere_preset(5).air);
        check(raspberry.x > 1.5f * raspberry.y && raspberry.z > raspberry.y, "atmosphere: the raspberry sunset raspberry");
        const auto raspberry_day = atmosphere_radiance(300.0f, {0.0f, 1.0f, 0.0f}, high, atmosphere_preset(5).air);
        check(raspberry_day.z > raspberry_day.y && raspberry_day.y > raspberry_day.x, "atmosphere: the raspberry preset's day sky blue");
    }

    if (failures == 0) std::printf("rts sky: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
