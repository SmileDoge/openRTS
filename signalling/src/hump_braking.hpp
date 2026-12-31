// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The cuts on their ways down a hump, for the retarders that work by themselves (hump_braking.cpp). Private to the
// signalling library.

#include <openrts/signalling/hump.hpp>
#include <openrts/signalling/hump_ground.hpp>
#include <openrts/signalling/hump_run.hpp>

#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace openrts::signalling {

struct HumpControl::Braking {
    static constexpr double never = std::numeric_limits<double>::infinity();

    std::shared_ptr<const HumpGround> ground;
    struct Cut {
        std::uint64_t lead = 0;
        std::int32_t cars = 0;
        const HumpGround::Way* way = nullptr;
        HumpRun run;
        double front = 0.0, speed = 0.0; // its lower end; m/s
        bool standing = false;
        // By Way::brakes: what each is to leave it with; the most it may; true: faster than its norm.
        std::vector<HumpRun::Goal> goals;
        std::vector<bool> faster;
        HumpRun::Trace trace;
        double wall = never; // the cars it is to come to on its track
        // The nearest cars before it there now, how far, how fast they go; those it has come to already.
        std::uint64_t ahead = 0, met = 0;
        double gap = never, ahead_speed = 0.0;
        bool told_past = false; // that it will not stop on its track
    };
    std::vector<Cut> cuts;
    // Two cuts too close: the one behind, the one ahead, since when; told of once it has lasted.
    struct Close {
        std::uint64_t behind = 0, ahead = 0;
        Tick since = 0, seen = 0;
        bool told = false;
    };
    std::vector<Close> close;
    // The next cut, still pushed, as it will roll once it is let go, `after` s from then.
    struct Next {
        Cut cut;
        double after = 0.0;
        Tick at = 0;
    };
    std::optional<Next> next;
    Tick next_plan = 0;
};

} // namespace openrts::signalling
