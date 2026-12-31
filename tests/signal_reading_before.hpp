// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// How each reader took a signal's showing from a head's fields before all of them read it in one place
// (simulation/signal_reading.hpp, 2026-12-31): the formulas as they stood in the lamps' drawing, the maps, the
// profile strip, the drive card, the server and the САВПЭ panel. signal_reading_test.cpp holds the new reading
// against them on real routes with trains.

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <openrts/simulation/signals.hpp>

namespace openrts::tests::before {

using simulation::SignalHead;

// SignalView::collect_lights: the lights of the draw state that are drawn now, by their index.
[[nodiscard]] inline std::vector<std::uint32_t> drawn_lights(const SignalHead& head) {
    std::vector<std::uint32_t> out;
    if (!head.type) return out;
    const auto& type = *head.type;
    if (head.draw_state < 0.0f) return out;
    const auto draw = static_cast<std::uint32_t>(head.draw_state);
    const formats::SignalDrawState* state = nullptr;
    for (const auto& candidate : type.draw_states) {
        if (candidate.index == draw) state = &candidate;
    }
    if (!state) return out;
    for (const auto& lit : state->lights) {
        if (lit.flashing && !(head.flash_timer < type.flash_on)) continue;
        out.push_back(lit.light);
    }
    return out;
}

// The maps' "lit" (TrackMap's tooltip, TrackControl's signal window): the draw state's name.
[[nodiscard]] inline std::string lit_name(const SignalHead& head) {
    std::string lit = "dark";
    if (head.type && head.draw_state >= 0.0f) {
        for (const auto& state : head.type->draw_states) {
            if (state.index == static_cast<std::uint32_t>(head.draw_state)) lit = state.name;
        }
    }
    return lit;
}

// TrackMap's square of one way's heads: the aspect it is coloured by, and dark or not.
[[nodiscard]] inline std::pair<int, bool> map_mark(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> way) {
    int aspect = -1;
    const SignalHead* strongest = nullptr;
    for (const auto h : way) {
        const auto& head = heads[h];
        if (!head.type || head.type->function != formats::SignalFunction::normal) continue;
        if (static_cast<int>(head.state) > aspect || (static_cast<int>(head.state) == aspect && strongest && simulation::head_dark(*strongest))) {
            aspect = static_cast<int>(head.state);
            strongest = &head;
        }
    }
    if (!strongest) {
        strongest = &heads[way.front()];
        aspect = static_cast<int>(strongest->state);
    }
    return {aspect, simulation::head_dark(*strongest)};
}

// The profile strip's lamp: dark or not, of the object's NORMAL heads at `aspect` (SignalPosition::aspect[0]).
[[nodiscard]] inline bool profile_dark(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> object, const int aspect) {
    const SignalHead* strongest = nullptr;
    for (const auto h : object) {
        const auto& head = heads[h];
        if (!head.type || head.type->function != formats::SignalFunction::normal || static_cast<int>(head.state) != aspect) continue;
        if (!strongest || simulation::head_dark(*strongest)) strongest = &head;
    }
    return strongest && simulation::head_dark(*strongest);
}

// The drive card's flashing dots.
[[nodiscard]] inline bool flash_lit(const SignalHead& head) { return !head.type || head.flash_timer < head.type->flash_on; }

[[nodiscard]] inline formats::SignalAspect aspect(const SignalHead& head) {
    const auto value = static_cast<int>(head.state);
    return static_cast<formats::SignalAspect>(std::clamp(value, 0, 9));
}

// A unit's strongest aspect of its lowest function (SignalSystem::run_unit), as the consoles get it.
[[nodiscard]] inline int unit_best(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> unit) {
    int lowest = 5, best = 0;
    for (const auto h : unit)
        if (heads[h].type) lowest = (std::min)(lowest, static_cast<int>(heads[h].type->function));
    for (const auto h : unit) {
        const auto& head = heads[h];
        if (head.type && static_cast<int>(head.type->function) == lowest) best = (std::max)(best, static_cast<int>(static_cast<std::int64_t>(head.state)));
    }
    return best;
}

// The scripts' questions of a neighbour (run_head): next_sig_lr of another function than NORMAL, next_sig_mr,
// dist_multi_sig_mr of one object ahead, this_sig_mr and this_sig_lr of its own; none: no such head there.
struct Asked {
    bool found = false;
    float value = 0.0f;
    bool operator==(const Asked&) const = default;
};
[[nodiscard]] inline int function_of(const SignalHead& head) { return head.type ? static_cast<int>(head.type->function) : 0; }
[[nodiscard]] inline Asked next_lr(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> object, const int fn) {
    Asked out;
    for (const auto h : object) {
        if (function_of(heads[h]) != fn) continue;
        out.found = true;
        out.value = (std::max)(out.value, heads[h].state);
    }
    return out;
}
[[nodiscard]] inline Asked next_mr(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> object, const int fn) {
    Asked out;
    for (const auto h : object) {
        if (function_of(heads[h]) != fn) continue;
        if (!out.found) out.value = heads[h].state;
        out.found = true;
        out.value = (std::min)(out.value, heads[h].state);
    }
    return out;
}
[[nodiscard]] inline float this_mr(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> object, const std::uint32_t self, const int fn) {
    float result = 0.0f;
    bool found = false;
    for (const auto h : object) {
        if (h == self) break;
        if (function_of(heads[h]) != fn) continue;
        if (!found) result = heads[h].state;
        found = true;
        result = (std::min)(result, heads[h].state);
    }
    return result;
}
[[nodiscard]] inline float this_lr(const std::vector<SignalHead>& heads, const std::span<const std::uint32_t> object, const std::uint32_t self, const int fn) {
    float result = -1.0f;
    for (const auto h : object) {
        if (h != self && function_of(heads[h]) == fn && heads[h].state > result) result = heads[h].state;
    }
    return result;
}

// The drive card's cab signal and the САВПЭ panel's letter, by the cab's aspect number.
[[nodiscard]] inline std::string cab_name(const std::uint32_t a) { return a == 0 ? "К" : a == 1 ? "КЖ" : a == 2 ? "Б" : a <= 5 ? "Ж" : "З"; }

} // namespace openrts::tests::before
