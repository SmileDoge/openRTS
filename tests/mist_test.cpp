// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The mist (renderer/mist.hpp), the lamps' light in the air (lamp_air.hpp)
// and the signals' lenses as light sources (signal_lamp.hpp), without a
// video card: how thick the air is by the weather, the hour and the season,
// the layer's sum along a ray against the sum by steps, its waves the same
// over midnight, which lamps are drawn in the air and where, a lens's light.
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>

#include <openrts/renderer/ground_mist.hpp>
#include <openrts/renderer/lamp_air.hpp>
#include <openrts/renderer/mist.hpp>
#include <openrts/renderer/signal_lamp.hpp>
#include <openrts/renderer/wet_places.hpp>

namespace {

using namespace openrts::renderer;
using rts::Season;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

constexpr double hour = 3600.0;

void test_weather() {
    for (const auto season : {Season::spring, Season::summer, Season::autumn, Season::winter}) {
        check(!mist_of({.season = season, .time_of_day = 14.0 * hour}).any(), "a clear day: no mist");
        check(!mist_of({.season = season, .time_of_day = 13.0 * hour, .cloud = 0.6f}).any(), "a cloudy day: none either");
        const auto night = mist_of({.season = season, .time_of_day = 23.5 * hour}), dawn = mist_of({.season = season, .time_of_day = 4.5 * hour});
        check(night.ground > 0.0f && dawn.ground > night.ground, "a clear night: a layer on the ground, thicker towards the sunrise");
        check(dawn.ground < 0.004f, "a mist, not a fog: seen farther than 750 m");
        // No jumps from minute to minute, over midnight and noon too.
        float last = night_damp(season, 0.0), worst = 0.0f;
        for (int m = 1; m <= 24 * 60; ++m) {
            const float now = night_damp(season, m * 60.0);
            worst = (std::max)(worst, std::abs(now - last));
            check(now >= 0.0f && now <= 1.0f, "how damp: 0 .. 1");
            last = now;
        }
        check(worst < 0.02f, "the night's damp comes and goes slowly");
    }
    check(night_damp(Season::autumn, 5.0 * hour) > night_damp(Season::winter, 5.0 * hour), "an autumn's night is damper than a winter's");
    const auto noon = 12.0 * hour;
    const auto overcast = mist_of({.time_of_day = noon, .cloud = 0.97f});
    check(overcast.air > 0.0f && overcast.ground > 0.0f, "an overcast day: a damp haze");
    const auto after_rain = mist_of({.time_of_day = noon, .wet = 0.8f});
    check(after_rain.ground > overcast.ground && after_rain.height > 14.0f, "after a rain the ground steams");
    check(mist_of({.time_of_day = noon, .cloud = 0.97f, .precipitation = 1.0f}).ground > overcast.ground, "in the rain thicker than under the clouds");
    const auto twice = scaled_mist({.mist = overcast}, 2.0f), none = scaled_mist({.mist = overcast}, 0.0f);
    check(std::abs(twice.mist.ground - 2.0f * overcast.ground) < 1e-7f && !none.mist.any(), "the player's strength, 0: none");
}

// The layer along a ray, by small steps.
float by_steps(const SceneMist& mist, const float eye, const glm::vec3& ray) {
    constexpr int steps = 200000;
    double sum = 0.0;
    const double low = (eye - mist.base) / mist.mist.height, high = (eye + ray.y - mist.base) / mist.mist.height;
    for (int i = 0; i < steps; ++i) {
        const double t = (i + 0.5) / steps, h = low + (high - low) * t;
        double waves = 0.0;
        // The waves thin with the ends' heights over the base (the shader's
        // sum), the layer itself with every point's.
        const double lift = (std::max)(low, 0.0) + ((std::max)(high, 0.0) - (std::max)(low, 0.0)) * t;
        for (std::size_t k = 0; k < MistWaves::count; ++k)
            waves += mist.waves.share[k] * std::sin(mist.waves.phase[k] + (mist.waves.way[k].x * ray.x + mist.waves.way[k].y * ray.z) * t);
        sum += std::exp(-(std::max)(h, 0.0)) + std::exp(-lift) * waves;
    }
    const float distance = glm::length(ray);
    const double depth = (mist.mist.air + mist.mist.ground * (std::max)(sum / steps, 0.0)) * distance * distance / (distance + mist_near);
    return static_cast<float>(depth * mist.mist.most / (depth + mist.mist.most));
}

void test_layer() {
    SceneMist mist{.mist = {.air = 0.0002f, .ground = 0.002f, .height = 14.0f}, .base = 100.0f, .waves = mist_waves(1234.5, -987.0, 5.0 * hour)};
    const std::vector<glm::vec3> rays{{300.0f, 0.0f, 0.0f},   {0.0f, -2.0f, -80.0f}, {-900.0f, 0.02f, 400.0f}, {10.0f, 40.0f, -30.0f},
                                      {1500.0f, 90.0f, 7.0f}, {3.0f, -1.7f, 1.0f},   {-200.0f, -60.0f, 90.0f}, {0.0f, 500.0f, 0.0f}};
    for (const float eye : {101.8f, 104.0f, 95.0f, 160.0f, 400.0f}) {
        for (const auto& ray : rays) {
            const float whole = mist_depth(mist, eye, ray), steps = by_steps(mist, eye, ray);
            check(std::abs(whole - steps) < 1e-3f + 0.004f * steps, "the layer along a ray: " + std::to_string(whole) + ", by steps " + std::to_string(steps));
        }
    }
    // Never thinner than none, and thinner the higher the eye looks from.
    float last = 1e9f;
    for (float eye = 100.0f; eye < 260.0f; eye += 10.0f) {
        const float depth = mist_depth(mist, eye, {400.0f, 0.0f, 0.0f});
        check(depth >= 0.0f && depth < last, "thinner with the height");
        last = depth;
    }
    const float air = 0.0002f * 400.0f * 400.0f / (400.0f + mist_near);
    check(std::abs(last - air * mist.mist.most / (air + mist.mist.most)) < 1e-3f, "out of the layer: the damp air alone");
    // Near things are hardly veiled, far ones are.
    const auto veil = [&](const float d) { return 1.0f - std::exp(-mist_depth(scaled_mist(mist, 1.5f), 102.0f, {d, 0.0f, 0.0f})); };
    check(veil(30.0f) < 0.05f && veil(300.0f) > 0.25f && veil(600.0f) > 0.45f, "hardly there at 30 m, thick at 600");
    // A morning's never hides what stands behind it, the thickest neither.
    for (const auto season : {Season::spring, Season::summer, Season::autumn}) {
        const double sunrise = (season == Season::autumn ? 6.5 : season == Season::spring ? 5.5 : 4.5) * hour;
        const SceneMist morning{.mist = mist_of({.season = season, .time_of_day = sunrise, .wet = 1.0f}), .base = 100.0f, .waves = mist.waves};
        check(mist_depth(scaled_mist(morning, 3.0f), 102.0f, {5000.0f, 0.0f, 0.0f}) < 0.62f, "a morning's far land stays seen");
    }
}

// The morning's low patches (ground_mist.hpp).
void test_morning() {
    for (const auto season : {Season::spring, Season::summer, Season::autumn}) {
        const double sunrise = (season == Season::autumn ? 6.5 : season == Season::spring ? 5.5 : 4.5) * hour;
        const auto at = [&](const double hours, const float cloud = 0.42f, const float wet = 0.0f) {
            return mist_of({.season = season, .time_of_day = sunrise + hours * hour, .cloud = cloud, .wet = wet}).patches;
        };
        check(at(0.0) > 0.04f && at(-1.2) > 0.0f && at(1.5) > 0.0f, "patches about the sunrise");
        check(at(-3.0) == 0.0f && at(3.0) == 0.0f, "none by night nor later in the day");
        check(at(0.0, 0.97f) < 0.5f * at(0.0) && at(0.0, 0.97f, 1.0f) > at(0.0, 0.97f), "fewer after an overcast night, more after a rain");
    }
    check(morning_damp(Season::winter, 8.5 * hour) < 0.25f, "a winter's morning has hardly any");
    // By the route's own sun when its file has one.
    const SunHours late{.rise = 8.0 * hour, .set = 17.0 * hour};
    check(morning_damp(Season::autumn, 8.5 * hour, late) > 0.95f && morning_damp(Season::autumn, 5.5 * hour, late) == 0.0f, "about the route's own sunrise");
    check(morning_damp(Season::autumn, 6.5 * hour, {.rise = 0.0, .set = 86400.0}) == morning_damp(Season::autumn, 6.5 * hour), "a file with no day: the season's");
    // The map: flat ground with a ditch, a bank and a track, an edge with no ground.
    const double x = -3010.0 * 2048.0 + 77.0, z = 15040.0 * 2048.0 - 900.0;
    const auto ground = [&](const double at_x, const double at_z) -> std::optional<float> {
        if (at_z - z > 250.0) return std::nullopt;
        const double off = at_x - x;
        return 200.0f + (std::abs(off + 100.0) < 9.0 ? -2.0f : std::abs(off - 100.0) < 9.0 ? 2.0f : 0.0f);
    };
    const std::vector<GroundMistBed> beds{{.x = x, .z = z, .ax = 0.0, .az = 1.0, .half_a = 60.0, .half_b = 2.5}};
    const auto map = make_ground_mist_map(x, z, ground, beds);
    const auto cell = [&](const double at_x, const double at_z) {
        const int i = static_cast<int>((at_x - map.west) / GroundMistMap::cell), j = static_cast<int>((at_z - map.south) / GroundMistMap::cell);
        const auto* p = &map.texels[(static_cast<std::size_t>(j) * GroundMistMap::cells + i) * 4];
        return std::pair{p[0] + map.base, p[1]};
    };
    check(map.covers(x, z) && map.covers(x + 20.0, z) && !map.covers(x + 80.0, z), "made for the ground round the eye");
    check(std::abs(cell(x + 40.0, z).first - 200.0) < 0.05 && std::abs(cell(x - 100.0, z).first - 198.0) < 0.3, "the ground's heights");
    // Against the same places of an empty plain: some places hold more anyway.
    const auto plain = make_ground_mist_map(x, z, [](double, double) -> std::optional<float> { return 200.0f; }, {});
    const auto times = [&](const double at_x, const double at_z) {
        const int i = static_cast<int>((at_x - map.west) / GroundMistMap::cell), j = static_cast<int>((at_z - map.south) / GroundMistMap::cell);
        const auto at = (static_cast<std::size_t>(j) * GroundMistMap::cells + i) * 4 + 1;
        return map.texels[at] / plain.texels[at];
    };
    check(times(x - 100.0, z) > 1.4f && times(x + 100.0, z) < 0.6f, "more in a ditch, less on a bank");
    check(times(x, z) < 0.5f && std::abs(times(x, z + 100.0) - 1.0f) < 0.1f, "less over a track, not past its end");
    float least = 10.0f, greatest = 0.0f;
    for (std::size_t i = 1; i < plain.texels.size(); i += 4) {
        least = (std::min)(least, plain.texels[i]);
        greatest = (std::max)(greatest, plain.texels[i]);
    }
    check(least < 0.5f && least > 0.0f && greatest > 1.1f, "a plain's mist lies unevenly, no level line along the horizon");
    // The signals' lenses fade as the sky lights up: all by night, a tenth
    // half an hour before the sun, nothing with it.
    check(signal_lamps_at_dawn(0.004f) == 1.0f && signal_lamps_at_dawn(0.0475f) < 0.1f && signal_lamps_at_dawn(0.2f) == 0.0f, "the lenses' light at dawn");
    check(cell(x, z + 300.0).second == 0.0f, "none where there is no ground");
    check(make_ground_mist_map(x, z, ground, beds).texels == map.texels, "the same for everyone there");
    // The patches' picture: soft, with clear air between them, and it wraps.
    const auto picture = ground_mist_patches(128);
    std::size_t clear = 0, thick = 0;
    int worst = 0;
    for (int j = 0; j < 128; ++j)
        for (int i = 0; i < 128; ++i) {
            const int here = picture[j * 128 + i];
            clear += here < 16;
            thick += here > 128;
            worst = (std::max)({worst, std::abs(here - picture[j * 128 + (i + 1) % 128]), std::abs(here - picture[((j + 1) % 128) * 128 + i])});
        }
    std::cout << "patches: " << clear * 100 / picture.size() << " % clear, " << thick * 100 / picture.size() << " % thick, the steepest step " << worst << std::endl;
    check(clear * 100 > picture.size() * 20 && thick * 100 > picture.size() * 10, "patches, not a sheet");
    check(worst < 115, "soft edges, over the picture's edges too");
    const auto apart = [](const float a, const float b) { return std::abs(a - b - std::round(a - b)); };
    for (const int which : {0, 1}) {
        const auto a = ground_mist_drift(which, x, z, 0.0), b = ground_mist_drift(which, x, z, 86400.0), c = ground_mist_drift(which, x, z, 60.0);
        check(apart(a.x, b.x) < 1e-3f && apart(a.y, b.y) < 1e-3f, "midnight does not show");
        check(apart(a.x, c.x) > 0.02f && apart(a.x, c.x) < 0.3f, "they drift slowly");
    }
}

void test_waves() {
    const auto differs = [](const MistWaves& a, const MistWaves& b) {
        float worst = 0.0f;
        for (std::size_t i = 0; i < MistWaves::count; ++i) worst = (std::max)(worst, std::abs(std::sin(0.5f * (a.phase[i] - b.phase[i]))));
        return worst;
    };
    const double x = -3010.0 * 2048.0 + 77.0, z = 15040.0 * 2048.0 - 900.0;
    check(differs(mist_waves(x, z, 86400.0), mist_waves(x, z, 0.0)) < 1e-3f, "midnight does not show");
    check(differs(mist_waves(x, z, 1000.0), mist_waves(x, z, 1000.1)) < 0.01f, "they drift slowly");
    check(differs(mist_waves(x, z, 1000.0), mist_waves(x + 0.1, z, 1000.0)) < 0.01f, "they stand on the route's ground");
    check(differs(mist_waves(x, z, 1000.0), mist_waves(x, z, 1100.0)) > 0.05f, "and do drift");
    float sum = 0.0f;
    for (const float share : mist_waves(x, z, 0.0).share) sum += share;
    check(sum < 0.7f, "the layer never opens to nothing");
}

SceneLight ball(const glm::vec3& at, const float units, const float reach) {
    SceneLight out;
    out.centre = at;
    out.reach = reach;
    out.light.kind = 2.0f;
    out.light.photometric = {units, units, units, 1.0f};
    out.light.size = {reach, reach, reach, 0.0f};
    out.light.attenuation = {0.0f, 1.0f, 0.0f, 0.0f};
    out.light.to_light = glm::translate(glm::mat4{1.0f}, -at);
    return out;
}

void test_lamps() {
    check(air_scattering({}, {}) < 1.5e-4f, "a clear dry night: hardly anything in the air");
    const float rain = air_scattering({.precipitation = 1.0f}, {}), storm = air_scattering({.precipitation = 1.7f}, {}),
                snow = air_scattering({.precipitation = 1.0f, .snow = true}, {});
    check(rain > 3.0f * air_scattering({}, {}) && storm > rain && snow > rain, "rain, a downpour, snow: thicker");
    LampAirView view{.view = glm::mat4{1.0f}, .projection = glm::perspectiveRH_ZO(1.0f, 16.0f / 9.0f, 0.1f, 5000.0f), .width = 1280, .height = 720, .air = 5e-4f};
    const std::vector<SceneLight> lights{ball({0.0f, 5.0f, -60.0f}, 5.0f, 100.0f), ball({0.0f, 5.0f, 600.0f}, 5.0f, 100.0f)};
    const auto drawn = lamps_in_air(lights, view);
    check(drawn.lamps.size() == 1 && drawn.rects.size() == 1, "the lamp before the eye, not the one behind it");
    auto misty = view;
    misty.mist = {.mist = {.ground = 0.003f, .height = 14.0f}, .base = 0.0f};
    check(lamps_in_air(lights, misty).covered > drawn.covered, "a mist: its glow is seen farther from it");
    auto off = view;
    off.air_strength = 0.0f;
    check(!lamps_in_air(lights, off).any(), "strength 0: none");
    // A station of floodlights: held to what it may cover.
    std::vector<SceneLight> station;
    for (int i = 0; i < 400; ++i) station.push_back(ball({static_cast<float>(i % 20) * 8.0f - 80.0f, 15.0f, -20.0f - static_cast<float>(i / 20) * 15.0f}, 200.0f, 300.0f));
    const auto many = lamps_in_air(station, misty);
    check(many.lamps.size() <= lamps_in_air_most && many.covered <= lamps_in_air_covered * 1.01f && many.any(), "a station: at most so many lamps, so much covered");
    // A ball's rectangle holds every point of it that is in view.
    const glm::vec3 centre{3.0f, -2.0f, -12.0f};
    const auto rect = sphere_rectangle(view.view, view.projection, centre, 4.0f);
    for (int i = 0; i < 2000; ++i) {
        const float a = static_cast<float>(i) * 2.399963f, y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / 2000.0f, r = std::sqrt(1.0f - y * y);
        const glm::vec4 clip = view.projection * glm::vec4{centre + 4.0f * glm::vec3{r * std::cos(a), y, r * std::sin(a)}, 1.0f};
        const float px = clip.x / clip.w, py = clip.y / clip.w;
        if (std::abs(px) > 1.0f || std::abs(py) > 1.0f) continue;
        check(px >= rect.x - 1e-4f && px <= rect.z + 1e-4f && py >= rect.y - 1e-4f && py <= rect.w + 1e-4f, "a ball's rectangle holds it");
    }
    const auto behind = sphere_rectangle(view.view, view.projection, {0.0f, 0.0f, 30.0f}, 4.0f);
    check(behind.z <= behind.x, "behind the eye: none");
}

void test_lenses() {
    const SignalLens lens{.at = {0.0f, 1.0f, 0.0f}, .facing = {0.0f, 0.0f, 1.0f}, .colour = {0.0f, 0.2f, 1.0f}};
    const auto near = signal_lamps(lens, {0.0f, 2.0f, 20.0f});
    check(near[0].photometric.w > 0.5f && near[1].photometric.w > 0.5f, "near: the beam and the spill");
    check(near[0].photometric.z > 4.0f * near[0].photometric.x && near[0].photometric.x > 0.0f, "of the lens's colour, a little white in it");
    check(near[0].photometric.z > 10.0f * near[1].photometric.z && near[1].size.x > 5.0f * near[0].size.x, "the beam narrow and strong, the spill wide and faint");
    check(near[0].signal && near[1].signal, "known as a signal's");
    const glm::vec4 ahead = near[0].to_light * glm::vec4{0.0f, 1.0f, 30.0f, 1.0f};
    check(std::abs(ahead.x) < 1e-4f && std::abs(ahead.y) < 1e-4f && std::abs(ahead.z - 30.0f) < 1e-3f, "along the way it faces");
    const auto far = signal_lamps(lens, {0.0f, 2.0f, 180.0f});
    check(far[0].photometric.w > 0.5f && far[1].photometric.w < 0.5f, "farther off: the beam alone");
    const auto gone = signal_lamps(lens, {0.0f, 2.0f, signal_lamp_far + 1.0f});
    check(gone[0].photometric.w < 0.5f && gone[1].photometric.w < 0.5f, "too far: none");
    check(signal_lamps(lens, {0.0f, 2.0f, 20.0f}, 0.0f)[0].photometric.w < 0.5f, "by day: none");
    float last = near[0].photometric.z;
    for (float d = 20.0f; d < signal_lamp_far; d += 1.0f) {
        const float now = signal_lamps(lens, {0.0f, 1.0f, d})[0].photometric.z;
        check(now <= last + 1e-5f && last - now < 0.05f * near[0].photometric.z, "it goes out softly");
        last = now;
    }
    std::vector<SignalLens> dots;
    for (int i = 0; i < 20; ++i) add_signal_lens(dots, 0, {.at = {0.03f * static_cast<float>(i % 5), 4.0f + 0.05f * static_cast<float>(i / 5), 0.0f}, .colour = {0.0f, 1.0f, 0.0f}, .area = signal_lens_area(0.048f)});
    check(dots.size() == 1 && dots.front().area > 0.2f && dots.front().area < 0.35f, "a route indicator's dots: one light");
    add_signal_lens(dots, 0, {.at = {0.0f, 4.0f, 0.0f}, .colour = {1.0f, 0.0f, 0.0f}});
    check(dots.size() == 2, "another colour: another light");
}

// How wet the scene is (wet_places.hpp): by the rain gone by, a little by
// the dew, none in winter; the puddles' picture wraps and stands on the
// route's ground wherever the scene's origin is.
void test_wet() {
    const double noon = 13.0 * hour;
    check(!scene_wet({.time_of_day = noon}, {}).any(), "a dry day: nothing wet");
    const auto rain = scene_wet({.time_of_day = noon, .precipitation = 1.0f}, {.wet = 1.0f, .puddles = 0.5f});
    check(rain.wet == 1.0f && rain.puddles == 0.5f && rain.falling == 1.0f, "in the rain: wet, the drops' rings");
    const auto after = scene_wet({.time_of_day = noon}, {.wet = 0.4f, .puddles = 0.7f});
    check(after.wet == 0.4f && after.puddles == 0.7f && after.falling == 0.0f, "after it: what is left");
    const auto dew = scene_wet({.season = Season::autumn, .time_of_day = 6.0 * hour}, {});
    check(dew.wet > 0.05f && dew.wet <= dew_wet && dew.puddles == 0.0f, "the dew: a little, no puddles");
    check(!scene_wet({.season = Season::winter, .time_of_day = 6.0 * hour}, {.wet = 1.0f, .puddles = 1.0f}).any(), "winter: the ground under snow, none");
    check(!scene_wet({.season = Season::spring, .precipitation = 1.0f, .snow = true}, {.wet = 1.0f}).any(), "snow: none");
    const int size = 128;
    const auto picture = wet_picture(size);
    int least = 255, most = 0, step = 0;
    for (int j = 0; j < size; ++j)
        for (int i = 0; i < size; ++i) {
            const int here = picture[static_cast<std::size_t>(j * size + i)];
            least = (std::min)(least, here);
            most = (std::max)(most, here);
            step = (std::max)({step, std::abs(here - picture[static_cast<std::size_t>(j * size + (i + 1) % size)]),
                               std::abs(here - picture[static_cast<std::size_t>(((j + 1) % size) * size + i)])});
        }
    check(least < 30 && most > 225, "the picture: from the lowest to the highest");
    check(step < 90, "the picture: wraps, no edge (" + std::to_string(step) + ")");
    // The tracks' height for the stones of their beds: on a slope its own.
    const std::vector<GroundMistBed> sloped{{.x = 1000.0, .z = 2000.0, .half_a = 2.5, .half_b = 60.0, .y = 103.0, .rise_b = 0.02}};
    const auto map = make_ground_mist_map(1000.0, 2000.0, [](double, double) -> std::optional<float> { return 101.0f; }, sloped);
    const auto wet_at = [&](const double at_x, const double at_z, const int channel) {
        const int i = static_cast<int>((at_x - map.west) / GroundMistMap::cell), j = static_cast<int>((at_z - map.south) / GroundMistMap::cell);
        return glm::unpackHalf1x16(map.wet_halves[(static_cast<std::size_t>(j) * GroundMistMap::cells + i) * 4 + channel]);
    };
    check(std::abs(map.base + wet_at(1000.0, 2000.0, 0) - 101.0) < 0.01 && wet_at(1000.0, 2000.0, 2) > 0.99f, "the bed: on the ground's map");
    check(std::abs(map.base + wet_at(1000.0, 1999.0, 1) - 103.0) < 0.05 && std::abs(map.base + wet_at(1000.0, 2048.0, 1) - 103.96) < 0.05,
          "the bed: as high as its track, on a slope too");
    check(wet_at(1040.0, 2000.0, 1) == wet_at(1040.0, 2000.0, 0) && wet_at(1040.0, 2000.0, 2) == 0.0f, "off the bed: the ground");
    const auto here = wet_picture_place(1234.5, -876.25), side = wet_picture_place(1234.5 + wet_picture_side, -876.25);
    check(std::abs(here.x - side.x) < 1e-5f && here.x >= 0.0f && here.y >= 0.0f && here.y < 1.0f, "the picture: whole turns, the same place");
}

} // namespace

int main() {
    test_weather();
    test_layer();
    test_waves();
    test_morning();
    test_lamps();
    test_lenses();
    test_wet();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "mist, the lamps in the air, the signals' lenses: ok\n";
    return 0;
}
