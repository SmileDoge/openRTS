// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The signals' lamps as filaments (renderer/signal_filament.hpp) and the
// light in a lens's hood (signal_lamp.hpp), without a video card: how fast a
// lamp warms up and cools down, the same at any frame rate; a flashing one
// goes both ways to the end; one just come into view, a game loaded, the game
// standing still: nothing lights up that was lit; a hood found in a shape.
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <openrts/renderer/signal_filament.hpp>
#include <openrts/renderer/signal_lamp.hpp>

namespace {

using namespace openrts::renderer;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

// Seconds till a lamp's red light passes `level`, lit from cold or put out.
float seconds_to(const float level, const bool lit) {
    float heat = lit ? filament_cold : 1.0f;
    for (int ms = 1; ms < 5000; ++ms) {
        heat = filament_after(heat, lit, 0.001f);
        const float light = filament_light(heat).r;
        if (lit ? light >= level : light <= level) return static_cast<float>(ms) * 0.001f;
    }
    return 5.0f;
}

void test_law() {
    const float seen = seconds_to(0.02f, true), up = seconds_to(0.9f, true);
    const float tenth = seconds_to(0.1f, false), hundredth = seconds_to(0.01f, false), dark = seconds_to(0.001f, false);
    std::cout << "a lamp lit: seen after " << seen << " s, nine tenths after " << up << " s; put out: a tenth after " << tenth
              << " s, a hundredth after " << hundredth << " s, a thousandth after " << dark << " s\n";
    check(seen > 0.02f && seen < 0.08f, "lit: a moment before anything is seen");
    check(up > 0.1f && up < 0.2f, "lit: nine tenths of the light in 0.1 .. 0.2 s");
    check(tenth < hundredth && hundredth > 0.12f && dark > 0.2f && dark < 0.5f, "put out: gone from sight in 0.2 .. 0.5 s");
    check(dark > up, "it goes out longer than it lights up");
    check(filament_light(1.0f) == glm::vec3{1.0f}, "burning: its light as it is, exactly");
    check(filament_after(1.0f, true, 0.02f) == 1.0f && filament_after(filament_cold, false, 0.02f) == filament_cold, "at rest: it stays");
    check(filament_after(0.5f, true, 0.0f) == 0.5f && filament_after(0.5f, false, 0.0f) == 0.5f, "no time gone by: no change");
    // Up and down without a turn back; cooler, it is redder.
    float heat = filament_cold;
    for (int i = 0; i < 100; ++i) {
        const float next = filament_after(heat, true, 0.004f);
        check(next >= heat && next <= 1.0f, "warming up only");
        heat = next;
    }
    check(heat == 1.0f, "lit for 0.4 s: burning in full");
    glm::vec3 last = filament_light(heat);
    for (int i = 0; i < 100; ++i) {
        heat = filament_after(heat, false, 0.004f);
        const auto light = filament_light(heat);
        check(light.r < last.r && light.g < last.g && light.b < last.b, "cooling down only");
        check(light.b / light.r < last.b / last.r && light.g / light.r < last.g / last.r, "redder as it cools");
        last = light;
    }
    // The same however many frames a second.
    for (const bool lit : {true, false}) {
        for (const float total : {0.05f, 0.1f, 0.2f}) {
            float slow = lit ? filament_cold : 1.0f, fast = slow;
            const float whole = filament_after(slow, lit, total);
            for (int i = 0; i < 4; ++i) slow = filament_after(slow, lit, total / 4.0f);
            for (int i = 0; i < 60; ++i) fast = filament_after(fast, lit, total / 60.0f);
            check(std::abs(filament_light(slow).g - filament_light(fast).g) < 0.02f && std::abs(filament_light(whole).g - filament_light(fast).g) < 0.02f,
                  "the same at 20 and at 300 frames a second");
        }
    }
}

void test_masts() {
    constexpr float frame = 1.0f / 60.0f;
    SignalFilaments filaments;
    SignalFilaments::Mast mast;
    mast.lamps.resize(2);
    auto& red = mast.lamps[0];
    auto& green = mast.lamps[1];
    red.burns = true;
    filaments.begin(frame, true);
    filaments.step(mast);
    check(filaments.gradual() && red.heat == 1.0f && filament_dark(green.heat), "just come into view: as it burns, at once");
    // The signal changes.
    red.burns = false;
    green.burns = true;
    filaments.begin(frame, true);
    filaments.step(mast);
    const float after_one = red.heat;
    check(after_one == filament_after(1.0f, false, 0.5f * frame) && filament_dark(green.heat), "a frame on: the one still glows, the other not yet");
    filaments.step(mast);
    check(red.heat == after_one, "asked twice in a frame: stepped once");
    // The game stands: nothing moves, however long.
    for (int i = 0; i < 100; ++i) {
        filaments.begin(0.0f, true);
        filaments.step(mast);
    }
    check(red.heat == after_one, "paused: the lamp as it was");
    for (int i = 0; i < 120; ++i) {
        filaments.begin(frame, true);
        filaments.step(mast);
    }
    check(filament_dark(red.heat) && green.heat == 1.0f, "two seconds on: the new aspect alone");
    // Not drawn for a frame (the eye elsewhere, the window down), changed meanwhile.
    red.burns = true;
    green.burns = false;
    filaments.begin(frame, true);
    filaments.begin(frame, true);
    filaments.step(mast);
    check(red.heat == 1.0f && filament_dark(green.heat), "back in view: as it burns, nothing lights up");
    // A game loaded: what changes in the next second shows at once.
    filaments.settle();
    red.burns = false;
    filaments.begin(frame, true);
    check(!filaments.gradual(), "a game loaded: at once");
    filaments.step(mast);
    check(filament_dark(red.heat), "a game loaded: the lamp out");
    for (int i = 0; i < 70; ++i) {
        filaments.begin(frame, true);
        filaments.step(mast);
    }
    check(filaments.gradual(), "a second on: gradually again");
    red.burns = true;
    filaments.begin(frame, true);
    filaments.step(mast);
    check(filament_dark(red.heat), "and a lamp lit then warms up");
    // Off (RTS's renderer, the setting).
    red.burns = false;
    filaments.begin(frame, false);
    filaments.step(mast);
    check(!filaments.gradual() && red.heat == filament_cold, "not gradual: at once");
}

// A lamp flashing as the routes have it (1 s lit, 0.5 s dark; Malohitovka's
// 0.7 and 0.5): it burns in full and goes out each time, no earlier or later
// than its signal says.
void test_flashing() {
    for (const auto& [on, off] : {std::pair{1.0f, 0.5f}, std::pair{0.7f, 0.5f}, std::pair{2.0f, 0.5f}}) {
        SignalFilaments filaments;
        SignalFilaments::Mast mast;
        mast.lamps.resize(1);
        auto& lamp = mast.lamps[0];
        bool full = false, was_lit = true;
        int turns = 0;
        for (int i = 0; i < 1200; ++i) {
            const float time = std::fmod(static_cast<float>(i) / 60.0f, on + off);
            lamp.burns = time < on;
            filaments.begin(1.0f / 60.0f, true);
            const float before = lamp.heat;
            filaments.step(mast);
            if (i > 0) check(lamp.burns ? lamp.heat >= before : lamp.heat <= before, "it turns with its signal");
            if (lamp.burns != was_lit) {
                if (was_lit) check(full, "it burned in full");
                else check(filament_light(before).r < 0.005f, "it went out");
                full = false;
                ++turns;
            }
            full = full || lamp.heat == 1.0f;
            was_lit = lamp.burns;
        }
        check(turns > 10, "it flashes");
    }
}

// A tube over a lens, open below and in front, its inner side facing in.
std::vector<glm::vec3> tube(const float radius, const float length, const glm::vec3& root) {
    std::vector<glm::vec3> triangles;
    const auto at = [&](const float degrees, const float z) {
        const float a = degrees * 3.14159265f / 180.0f;
        return root + glm::vec3{radius * std::cos(a), radius * std::sin(a), -z};
    };
    for (float a = -20.0f; a < 200.0f; a += 20.0f) {
        const auto p = at(a, 0.0f), q = at(a + 20.0f, 0.0f), r = at(a + 20.0f, length), s = at(a, length);
        triangles.insert(triangles.end(), {p, q, r, p, r, s});
    }
    return triangles;
}

void test_hoods() {
    const glm::vec3 lens{0.2f, 5.0f, 0.4f};
    const auto shape = tube(0.11f, 0.30f, lens + glm::vec3{0.0f, 0.0f, 0.02f});
    const auto hood = lens_hood(shape, lens);
    check(std::abs(hood.radius - 0.11f) < 0.01f && std::abs(hood.length - 0.28f) <= 0.04f, "a hood: how wide and how long");
    check(lens_hood({}, lens).radius == 0.0f, "nothing over the lens: no hood");
    check(lens_hood(tube(0.11f, 0.05f, lens), lens).radius == 0.0f, "a rim is no hood");
    check(lens_hood(tube(0.11f, 0.30f, lens + glm::vec3{0.0f, 0.0f, 0.45f}), lens).radius == 0.0f, "one behind the lens is none of its");

    SignalLens lit{.at = {0.0f, 0.0f, 0.0f}, .facing = {0.0f, 0.0f, 1.0f}, .colour = {1.0f, 0.0f, 0.0f}, .hood_radius = 0.11f};
    const auto near = signal_hood(lit, {0.0f, 1.0f, 20.0f});
    check(near.photometric.w > 0.5f && near.signal && !near.in_air, "near: a light in the hood, not in the air");
    check(near.size.z < 0.5f && near.size.x > 0.11f && near.size.x < 0.2f, "a small one: a lens next to it has its own hood dark");
    check((near.to_light * glm::vec4{0.0f, 0.0f, 1.0f, 1.0f}).z < 1.0f, "before the glass, the way it faces");
    check(near.photometric.y == 0.0f && signal_lamps(lit, {0.0f, 1.0f, 20.0f})[0].photometric.y > 0.0f, "no white in it, as in the beam");
    float last = near.photometric.x;
    for (float d = 20.0f; d < 100.0f; d += 0.5f) {
        const float now = signal_hood(lit, {0.0f, 0.0f, d}).photometric.x;
        check(now <= last + 1e-6f && last - now < 0.05f * near.photometric.x, "it goes out softly with the distance");
        last = now;
    }
    check(signal_hood(lit, {0.0f, 0.0f, signal_hood_far + 1.0f}).photometric.w < 0.5f, "far off: none");
    auto bare = lit;
    bare.hood_radius = 0.0f;
    check(signal_hood(bare, {0.0f, 1.0f, 20.0f}).photometric.w < 0.5f, "no hood: no light in it");

    // A head's lenses light the track as one, their hoods each by itself.
    std::vector<SignalLens> lenses, hoods;
    auto other = lit;
    other.at.y = 0.5f;
    for (const auto& each : {lit, other, lit}) {
        add_signal_lens(lenses, 0, each);
        add_signal_hood(hoods, 0, each, 0.49f);
    }
    check(lenses.size() == 1 && hoods.size() == 2, "two lenses of a colour: two hoods; one named twice: once");
    add_signal_hood(hoods, 0, bare, 0.49f);
    add_signal_hood(hoods, hoods.size(), lit, 0.048f);
    check(hoods.size() == 2, "none without a hood, none for a route indicator's dot");
    check(signal_hoods_by_day(0.004f) == 1.0f && signal_hoods_by_day(0.05f) > 0.25f && signal_hoods_by_day(1.0f) < 0.08f, "seen at dusk, hardly in the sun");

    // A lamp going out: all of its light alike, redder.
    auto white = lit;
    white.colour = {1.0f, 1.0f, 1.0f};
    dim_signal_lens(white, glm::vec3{1.0f});
    check(white.area == 1.0f && white.colour == glm::vec3{1.0f}, "burning: as it was, exactly");
    const auto light = filament_light(0.8f);
    dim_signal_lens(white, light);
    check(std::abs(white.area - light.r) < 1e-5f && white.colour.r > white.colour.g && white.colour.g > white.colour.b, "cooling: weaker and redder");
    const glm::vec3 eye{0.0f, 1.0f, 20.0f};
    check(std::abs(signal_hood(white, eye).photometric.x / near.photometric.x - light.r) < 0.02f
              && std::abs(signal_lamps(white, eye)[0].photometric.x / signal_lamps(lit, eye)[0].photometric.x - light.r) < 0.02f,
          "its hood and its beam with it");
    dim_signal_lens(white, glm::vec3{0.0f});
    check(signal_hood(white, eye).photometric.w < 0.5f && signal_lamps(white, eye)[0].photometric.w < 0.5f, "out: none");
}

} // namespace

int main() {
    test_law();
    test_masts();
    test_flashing();
    test_hoods();
    if (failures != 0) {
        std::cerr << failures << " checks failed\n";
        return 1;
    }
    std::cout << "signal filaments: ok\n";
    return 0;
}
