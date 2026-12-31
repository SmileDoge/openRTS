#pragma once

// openRTS's own (the new renderer; docs/experimental-effects.md, "Signals
// light the track"): a signal's burning lens as a light source. RTS and
// openRTS until 2026-12-31 drew a signal's light as a glowing spot only: the
// track, the sleepers and the grass before it stayed dark.
//
// How strong: GOST 11947-90 gives the least axial light of a lens set over a
// 10 cd lamp: at a mast red 1560 cd, yellow 3100, green 1950, blue 130, lunar
// white 2500; at a dwarf signal some two thirds of it. In the light of a
// screen's red, green and blue (their weights in the eye 0.21, 0.72, 0.07)
// that is one number for every colour within a factor of 1.4, some 2500 (a
// red lens alone gives three times as much): so a lens gives the scene
// 2500 cd x its own colour, no table of colours.
//
// Where to: a lens is aimed far down the track, its beam a few degrees wide;
// its spreading glass and its insert for a near driver throw a little of the
// light all round the front. Two soft cones stand for the two:
//  - the beam: 600 cd (for white) on the axis, half as bright at 4 degrees,
//    nothing at 8: the flux of 2500 cd over 3.3 degrees. It lights what
//    stands far before the lens and glints on the rails' heads;
//  - the spill: 12 cd, half as bright at 40 degrees, nothing at 60: a faint
//    colour on the ground at the mast's foot, gone some metres on.
// Together some 25 lm of the 125 of a 10 cd lamp.
//
// The colour: a lens passes a broad band, not a screen's pure primary: a
// tenth of its light is taken as white, so that the ballast keeps its own.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <openrts/renderer/model_renderer.hpp>
#include <openrts/renderer/photometric.hpp>

namespace openrts::renderer {

// Signals farther from the eye light nothing (m); the light goes out
// softly over the last third.
inline constexpr float signal_lamp_far = 300.0f;
inline constexpr float signal_lamp_fade_from = 200.0f;
// The two cones: the tangents of their half angles and their light on the
// axis for a white lens (cd).
inline constexpr float signal_beam_tangent = 0.14f;
inline constexpr float signal_beam_candela = 600.0f;
inline constexpr float signal_spill_tangent = 1.7f;
inline constexpr float signal_spill_candela = 12.0f;
// The spill is seen near only: gone at this distance from the eye (m).
inline constexpr float signal_spill_far = 120.0f;
// Their reach (m): where their light falls to this (the scene's units), at
// most signal_lamp_reach.
inline constexpr float signal_lamp_least = 0.0013f;
inline constexpr float signal_lamp_reach = 150.0f;
// The share of a lens's light taken as white.
inline constexpr float signal_lamp_white = 0.1f;

// A lens burning, in the scene's space.
struct SignalLens {
    glm::vec3 at{};                    // in front of its glass
    glm::vec3 facing{0.0f, 0.0f, 1.0f}; // the way it shines (unit)
    glm::vec3 up{0.0f, 1.0f, 0.0f};
    glm::vec3 colour{1.0f};            // as its sigcfg gives it (display, 0..1)
    float area = 1.0f;                 // of a whole lens's
};

// A light's share of a whole lens, by sigcfg's Radius (0.4 .. 0.7 a lens;
// a route indicator's dots 0.048).
[[nodiscard]] inline float signal_lens_area(const float radius) noexcept {
    const float r = (std::max)(radius, 0.0f) / 0.4f;
    return (std::min)(r * r, 1.0f);
}

// Adds a lens to those of its head (from `first` on): one that shines the
// same colour within 0.6 m of another joins it, so a route indicator's
// dots are one light.
inline void add_signal_lens(std::vector<SignalLens>& lenses, const std::size_t first, const SignalLens& lens) {
    for (std::size_t i = first; i < lenses.size(); ++i) {
        auto& other = lenses[i];
        if (glm::distance(other.colour, lens.colour) > 0.02f || glm::distance(other.at, lens.at) > 0.6f) continue;
        const float sum = other.area + lens.area;
        if (sum > 0.0f) other.at += (lens.at - other.at) * (lens.area / sum);
        other.area = (std::min)(sum, 1.0f);
        return;
    }
    lenses.push_back(lens);
}

// How much of its light is left to see on the ground under a sky that gives it
// `light` (SceneEffectStats::light, some 0.004 by night). The night's sky
// gives a thousandth of a lux and the dawn's hundreds, a lens a lux at three
// metres: it is gone long before the sun is up. (By the day's fullness
// alone a blue lens still tinted the ballast violet half an hour before.)
[[nodiscard]] inline float signal_lamps_at_dawn(const float light) noexcept {
    constexpr float night = 0.0045f, over = 0.12f;
    return light >= over ? 0.0f : night / (std::max)(light, night) * (1.0f - (std::max)(light - night, 0.0f) / (over - night));
}

// The light sources of a lens seen from `eye`, the beam and the spill; one
// with no light (photometric.w 0) where it is too far or too weak to light
// anything. `strength`: a factor (the day's).
[[nodiscard]] inline std::array<ModelExtraLight, 2> signal_lamps(const SignalLens& lens, const glm::vec3& eye, const float strength = 1.0f) {
    std::array<ModelExtraLight, 2> lights;
    const float distance = glm::distance(lens.at, eye);
    const auto fade = [&](const float from, const float to) {
        const float t = std::clamp((to - distance) / (to - from), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    glm::vec3 colour = glm::pow(glm::max(lens.colour, glm::vec3{0.0f}), glm::vec3{2.2f});
    const float top = (std::max)({colour.r, colour.g, colour.b});
    if (top <= 1e-4f) return lights;
    colour = glm::mix(colour / top, glm::vec3{1.0f}, signal_lamp_white);
    const glm::vec3 z = lens.facing;
    glm::vec3 x = glm::cross(lens.up, z);
    x = glm::length(x) > 1e-4f ? glm::normalize(x) : glm::vec3{1.0f, 0.0f, 0.0f};
    glm::mat4 world{1.0f};
    world[0] = glm::vec4{x, 0.0f};
    world[1] = glm::vec4{glm::cross(z, x), 0.0f};
    world[2] = glm::vec4{z, 0.0f};
    world[3] = glm::vec4{lens.at, 1.0f};
    const glm::mat4 to_light = glm::inverse(world);
    const auto make = [&](ModelExtraLight& light, const float candela, const float tangent, const float share, const float least) {
        const float units = candela * share / (std::max)(lux_per_unit(), 1e-3f); // at 1 m
        if (units < 0.01f) return;
        light.photometric = glm::vec4{colour * units, 1.0f};
        light.diffuse = glm::vec4{lens.colour, 1.0f};
        light.kind = 4.0f + 64.0f; // a cone; it takes no shadow map from the lamps
        light.shadow_priority = 0;
        light.signal = true;
        light.spot_exponent = 128.0f; // soft from its axis on
        light.size = glm::vec4{tangent, tangent, std::clamp(std::sqrt(units / least), 2.0f, signal_lamp_reach), 0.0f};
        light.to_light = to_light;
        light.direction = z;
    };
    const float share = lens.area * strength;
    make(lights[0], signal_beam_candela, signal_beam_tangent, share * fade(signal_lamp_fade_from, signal_lamp_far), signal_lamp_least);
    make(lights[1], signal_spill_candela, signal_spill_tangent, share * fade(0.5f * signal_spill_far, signal_spill_far), signal_lamp_least);
    return lights;
}

} // namespace openrts::renderer
