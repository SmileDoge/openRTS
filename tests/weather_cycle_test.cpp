// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// openRTS's dynamic weather (viewer/src/weather_cycle.hpp, docs/weather.md
// "Dynamic weather"): the same seed and time give the same weather; it
// changes without jumps; the season's climate holds (snow in winter, no
// thunderstorms there); a climate without rain never rains, one all rain
// always does; a change by hand comes over a change, holds a spell and goes
// back to the cycle.

#include "../viewer/src/weather_cycle.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace {

using namespace openrts;
using viewer::WeatherMix;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

float jump(const WeatherMix& a, const WeatherMix& b) {
    return (std::max)({std::abs(a.cloud - b.cloud), std::abs(a.precipitation - b.precipitation), std::abs(a.storm - b.storm)});
}

void test_cycle() {
    viewer::WeatherSettings settings;
    settings.dynamic = true;
    const auto summer = renderer::rts::Season::summer;
    // The same seed and time: the same weather; another seed: another day.
    bool same = true, other = false;
    for (double t = 0.0; t < 6.0 * 3600.0; t += 600.0) {
        const auto a = viewer::weather_at(t, 42, settings, summer), b = viewer::weather_at(t, 42, settings, summer);
        same = same && jump(a, b) == 0.0f;
        other = other || jump(a, viewer::weather_at(t, 43, settings, summer)) > 0.05f;
    }
    check(same, "the same seed and time, the same weather");
    check(other, "another seed, another weather");

    // A week of summer a second at a time: no jump over 1 % a second (a
    // change of 12 minutes moves at most 0.95 / 720 s x 1.5); it rains some
    // of the time, storms some of the rain, never snows.
    WeatherMix last = viewer::weather_at(0.0, 7, settings, summer);
    float worst = 0.0f;
    double raining = 0.0, storming = 0.0, total = 0.0;
    bool snowed = false;
    for (double t = 1.0; t < 7.0 * 86400.0; t += 1.0) {
        const auto now = viewer::weather_at(t, 7, settings, summer);
        worst = (std::max)(worst, jump(last, now));
        last = now;
        total += 1.0;
        if (viewer::rts_weather(now) != renderer::rts::Weather::clear) raining += 1.0;
        if (viewer::storming(now)) storming += 1.0;
        snowed = snowed || now.snow;
    }
    std::cerr << "  a summer week: the largest change in a second " << worst << ", rain " << 100.0 * raining / total << " %, storms "
              << 100.0 * storming / total << " %" << std::endl;
    check(worst < 0.01f, "it changes without jumps");
    check(raining / total > 0.1 && raining / total < 0.45, "summer: it rains some of the time");
    check(storming > 0.0 && storming < raining, "summer: some rains are thunderstorms");
    check(!snowed, "summer: no snow");

    // Winter: snow, no thunderstorms.
    bool snow = false, storm = false, rain = false;
    for (double t = 0.0; t < 7.0 * 86400.0; t += 60.0) {
        const auto now = viewer::weather_at(t, 7, settings, renderer::rts::Season::winter);
        const auto rts = viewer::rts_weather(now);
        snow = snow || rts == renderer::rts::Weather::snow;
        rain = rain || rts == renderer::rts::Weather::rain;
        storm = storm || viewer::storming(now);
    }
    check(snow && !rain && !storm, "winter: snow, no rain, no thunderstorms");

    // The player's climate: none wet never rains; all wet always does
    // (but while one spell turns into the next).
    settings.by_season = false;
    settings.climate.wet = 0.0f;
    bool wet = false;
    for (double t = 0.0; t < 3.0 * 86400.0; t += 60.0) wet = wet || viewer::weather_at(t, 9, settings, summer).precipitation > 0.0f;
    check(!wet, "a dry climate: it never rains");
    settings.climate.wet = 1.0f;
    double dry = 0.0;
    for (double t = 0.0; t < 3.0 * 86400.0; t += 60.0)
        if (viewer::weather_at(t, 9, settings, summer).precipitation < 0.08f) dry += 60.0;
    check(dry == 0.0, "an all-wet climate: it always rains (" + std::to_string(dry) + " s dry)");
}

void test_forced() {
    viewer::WeatherCycle cycle;
    cycle.settings.dynamic = true;
    cycle.settings.spell_minutes = 60.0f;
    cycle.settings.change_minutes = 10.0f;
    cycle.seed = 5;
    cycle.time = 1000.0;
    cycle.shown = {.cloud = 0.2f};
    cycle.shown_valid = true;
    const WeatherMix storm{.cloud = 0.97f, .precipitation = 0.9f, .storm = 0.9f};
    cycle.force(storm);
    const auto season = renderer::rts::Season::summer;
    check(std::abs(cycle.now(season).cloud - 0.2f) < 1e-4f, "forced: from what was shown");
    cycle.time += 300.0;
    const auto halfway = cycle.now(season);
    check(halfway.cloud > 0.3f && halfway.cloud < 0.9f, "forced: on the way after half a change");
    cycle.time += 300.0 + 1800.0;
    check(jump(cycle.now(season), storm) < 1e-5f, "forced: held");
    check(!cycle.next_change(), "forced: no cycle change ahead while held");
    cycle.time = 1000.0 + 600.0 + 3600.0 + 600.0 + 1.0;
    check(jump(cycle.now(season), viewer::weather_at(cycle.time, 5, cycle.settings, season)) < 1e-5f, "forced: back to the cycle");
}

// What the rain gone by left (the mist's): all of it while it falls, less
// and less over the two hours after, the same for a player who has just
// joined with the server's seed and clock.
void test_lately() {
    viewer::WeatherCycle cycle;
    cycle.settings.dynamic = true;
    cycle.settings.spell_minutes = 30.0f;
    cycle.settings.change_minutes = 5.0f;
    cycle.settings.by_season = false;
    cycle.settings.climate = {.cloudiness = 0.5f, .wet = 0.0f, .storms = 0.0f};
    cycle.time = 86400.0;
    const auto season = renderer::rts::Season::summer;
    check(cycle.lately(season) == 0.0f, "lately: dry weather, dry");
    cycle.force({.cloud = 0.9f, .precipitation = 0.7f});
    cycle.time += 1200.0;
    check(cycle.lately(season) > 0.99f, "lately: raining");
    float last = 1.0f;
    for (int minute = 40; minute < 240; ++minute) {
        cycle.time = 86400.0 + minute * 60.0;
        const float now = cycle.lately(season);
        check(now <= last + 1e-6f && last - now < 0.1f, "lately: it dries evenly");
        last = now;
    }
    check(last == 0.0f, "lately: dry two hours after");
    viewer::WeatherCycle server, joined;
    server.settings.dynamic = joined.settings.dynamic = true;
    server.seed = joined.seed = 77;
    server.shown_valid = true;
    for (double t = 0.0; t < 86400.0; t += 1800.0) {
        server.time = joined.time = t;
        check(server.lately(season) == joined.lately(season), "lately: the same for everyone");
    }
}

// What the rain left on the ground (the wet surfaces'): wet within minutes,
// dry two hours after, the puddles later; nothing of a snow; the same for a
// player who has just joined.
void test_rain_left() {
    viewer::WeatherCycle cycle;
    cycle.settings.dynamic = true;
    cycle.settings.spell_minutes = 30.0f;
    cycle.settings.change_minutes = 1.0f;
    cycle.settings.by_season = false;
    cycle.settings.climate = {.cloudiness = 0.5f, .wet = 0.0f, .storms = 0.0f};
    cycle.time = 86400.0;
    const auto season = renderer::rts::Season::summer;
    check(cycle.rain_left(season).wet == 0.0f && cycle.rain_left(season).puddles == 0.0f, "rain left: dry weather, dry");
    cycle.force({.cloud = 0.9f, .precipitation = 0.7f});
    cycle.time += 8.0 * 60.0;
    const auto soon = cycle.rain_left(season);
    check(soon.wet > 0.95f && soon.puddles > 0.2f && soon.puddles < 0.9f, "rain left: wet within minutes, the puddles filling");
    cycle.time = 86400.0 + 39.0 * 60.0;
    auto last = cycle.rain_left(season);
    double dry = 0.0, empty = 0.0;
    for (int minute = 40; minute < 360; ++minute) {
        cycle.time = 86400.0 + minute * 60.0;
        const auto now = cycle.rain_left(season);
        check(now.wet <= last.wet + 1e-5f && last.wet - now.wet < 0.05f && now.puddles <= last.puddles + 1e-5f, "rain left: it dries evenly");
        if (now.wet <= 0.0f && dry == 0.0) dry = minute;
        if (now.puddles <= 0.0f && empty == 0.0) empty = minute;
        last = now;
    }
    check(dry > 140.0 && dry < 165.0, "rain left: dry two hours after (" + std::to_string(dry) + " min)");
    check(empty > 250.0 && empty < 285.0, "rain left: the puddles last longer (" + std::to_string(empty) + " min)");
    viewer::WeatherCycle snow = cycle;
    snow.time = 86400.0;
    snow.force({.cloud = 0.9f, .precipitation = 0.9f, .snow = true});
    snow.time += 1200.0;
    check(snow.rain_left(renderer::rts::Season::winter).wet == 0.0f, "rain left: snow wets nothing");
    viewer::WeatherCycle server, joined;
    server.settings.dynamic = joined.settings.dynamic = true;
    server.seed = joined.seed = 77;
    server.shown_valid = true;
    for (double t = 0.0; t < 86400.0; t += 1800.0) {
        server.time = joined.time = t;
        const auto a = server.rain_left(season), b = joined.rain_left(season);
        check(a.wet == b.wet && a.puddles == b.puddles, "rain left: the same for everyone");
    }
}

// The sky closes ahead of the rain: a change from fair to rain blends the
// clouds and the rain at one pace, yet the rain never falls from a fair sky.
void test_sky_cover() {
    const WeatherMix fair{.cloud = 0.3f};
    const WeatherMix rain{.cloud = 0.9f, .precipitation = 0.6f};
    check(std::abs(viewer::sky_cover(fair) - 0.3f) < 1e-6f, "sky cover: fair as its clouds");
    float lowest_raining = 1.0f, last = 0.0f;
    bool rising = true;
    for (int i = 0; i <= 1000; ++i) {
        const auto mix = viewer::blend(fair, rain, static_cast<float>(i) / 1000.0f);
        const float cover = viewer::sky_cover(mix);
        if (cover < last - 1e-6f) rising = false;
        last = cover;
        if (viewer::rts_weather(mix) != renderer::rts::Weather::clear) lowest_raining = (std::min)(lowest_raining, cover);
    }
    check(rising, "sky cover: closes without going back");
    check(lowest_raining > 0.7f, "sky cover: the rain begins under a grey sky (" + std::to_string(lowest_raining) + ")");
    check(viewer::sky_cover({.cloud = 0.9f, .precipitation = 0.9f, .storm = 0.9f}) > 0.96f, "sky cover: a thunderstorm's sky");
}

// The wind (scene_wind): the environment's as it is, --wind's speed on it,
// or set by hand from a compass bearing (x east, z north) at its speed, the
// rain's (direction x speed) and the smoke's (the direction alone, RTS's
// (1 0 0) at 3 m/s) both following it.
void test_wind() {
    // As RTS's environments have it: (1 0 0) at 3 m/s below 200 m, still above.
    std::vector<formats::EnvWindLayer> environment(2);
    environment[0] = {.max_height = 200.0f, .direction = {1.0f, 0.0f, 0.0f}, .speed = 3.0f};
    environment[1] = {.max_height = 100000.0f};
    const auto near = [](const float a, const float b) { return std::abs(a - b) < 1e-3f; };

    const auto as_is = viewer::scene_wind(environment, {});
    check(as_is.size() == 2 && as_is[0].speed == 3.0f && as_is[0].direction[0] == 1.0f, "wind: the environment's as it is");
    const auto told = viewer::environment_wind(environment);
    check(told && near(told->speed, 3.0f) && near(told->from, 270.0f), "wind: the environment's blows from the west at 3 m/s");
    const auto faster = viewer::scene_wind(environment, {}, 10.0f);
    check(faster.size() == 2 && faster[0].speed == 10.0f && faster[0].direction[0] == 1.0f, "wind: --wind's speed, the direction kept");
    const auto none = viewer::scene_wind({}, {}, 4.0f);
    check(none.size() == 1 && none[0].speed == 4.0f && none[0].direction[0] == 1.0f, "wind: --wind without layers: along x");
    check(!viewer::environment_wind({environment[1]}), "wind: a still environment blows nothing");

    // By hand: from the north-west at 9 m/s blows towards the south-east.
    const auto hand = viewer::scene_wind(environment, {.by_hand = true, .speed = 9.0f, .from = 315.0f});
    check(hand.size() == 1 && hand[0].max_height == 200.0f, "wind by hand: one layer, up to the environment's lowest that blows");
    const float x = hand[0].direction[0] * hand[0].speed, z = hand[0].direction[2] * hand[0].speed;
    check(x > 0.0f && z < 0.0f && near(std::hypot(x, z), 9.0f), "wind by hand: from the north-west to the south-east at 9 m/s (the rain's)");
    check(near(std::hypot(hand[0].direction[0], hand[0].direction[2]), 3.0f), "wind by hand: the smoke's direction 9 / 3 long");
    const auto back = viewer::layer_wind(hand[0]);
    check(back && near(back->speed, 9.0f) && near(back->from, 315.0f), "wind by hand: read back as set");
    const auto north = viewer::scene_wind({}, {.by_hand = true, .speed = 3.0f, .from = 0.0f});
    check(north.size() == 1 && north[0].max_height == 200.0f && near(north[0].direction[2], -1.0f) && near(north[0].direction[0], 0.0f),
          "wind by hand from the north: towards the south (-z), as RTS's (1 0 0) at 3 m/s; 200 m without an environment");
    const auto calm = viewer::scene_wind(environment, {.by_hand = true, .speed = 0.0f, .from = 90.0f});
    check(calm.size() == 1 && !viewer::layer_wind(calm[0]) && calm[0].direction[0] == 0.0f, "wind by hand at 0 m/s: still, the smoke too");
}

} // namespace

int main() {
    test_cycle();
    test_forced();
    test_lately();
    test_rain_left();
    test_sky_cover();
    test_wind();
    if (failures == 0) std::cout << "weather cycle tests passed\n";
    return failures == 0 ? 0 : 1;
}
