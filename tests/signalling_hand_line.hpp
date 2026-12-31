// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A route's track, its stations and their signals written by hand, metre by metre, with no game's files: what the
// interlocking is built from in the tests (signalling_route_test.cpp, signalling_author_test.cpp).

#include "signalling_track_maker.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace openrts::tests {

namespace sg = openrts::signalling;

using Maker = TrackMaker;

// A double-track line, x growing the odd way; station «А» from 2000 to 4000 with two main
// tracks, a side track and a crossover in each throat, then the stretch on to «Б»:
//
//   II  ─НД─<s2>─────────────[IIП]────────────<s4>─Ч──
//             \                               /
//   I   ─Н──<s1>─<s3>────────[IП]──────<s5>─<s6>─ЧД──
//                   \────────[3П]──────/
//
// `shunt_at_edge`: a shunting signal М1 between the entry signal Н and the throat, facing in.
struct Line {
    Maker m;
    std::size_t a = 0, b = 0;
    // The pieces of an odd train's way from the stretch onto track 3.
    std::uint32_t p_in = 0, p_13 = 0, p_i = 0, p_3 = 0;
    std::uint32_t p_56 = 0, p_out = 0; // and on from track 3 onto the stretch's track I
    std::uint32_t p_ii = 0;            // track II
};

inline Line double_track(const bool shunt_at_edge, const bool second_station = true) {
    Line l;
    auto& m = l.m;
    l.a = m.station("А");
    const double east = second_station ? 9000 : 6000;
    // Track I (z = 0).
    const auto w0 = m.end(0, 0);
    const auto s1 = m.sw(2300, 0); // its stem east, the crossover from II on its minus
    const auto s3 = m.sw(2500, 0); // its stem west, track 3 on its minus
    const auto s5 = m.sw(3500, 0); // its stem east, track 3 on its minus
    const auto s6 = m.sw(3700, 0); // its stem west, the crossover to II on its minus
    const auto e0 = m.end(east, 0);
    // Track II (z = 5).
    const auto w2 = m.end(0, 5);
    const auto s2 = m.sw(2200, 5); // its stem west, the crossover to I on its minus
    const auto s4 = m.sw(3800, 5); // its stem east, the crossover from I on its minus
    const auto e2 = m.end(east, 5);
    const auto p_in1 = m.piece(w0, 0, s1, 1);
    const auto p_13 = m.piece(s1, 0, s3, 0);
    const auto p_i = m.piece(s3, 1, s5, 1);
    const auto p_3 = m.piece(s3, 2, s5, 2, 1010);
    const auto p_56 = m.piece(s5, 0, s6, 0);
    const auto p_out1 = m.piece(s6, 1, e0, 0);
    const auto p_in2 = m.piece(w2, 0, s2, 0);
    const auto p_ii = m.piece(s2, 1, s4, 1);
    const auto p_x1 = m.piece(s2, 2, s1, 2, 100);
    const auto p_x2 = m.piece(s6, 2, s4, 2, 100);
    const auto p_out2 = m.piece(s4, 0, e2, 0);
    l.p_in = p_in1;
    l.p_13 = p_13;
    l.p_i = p_i;
    l.p_3 = p_3;
    l.p_56 = p_56;
    l.p_out = p_out1;
    l.p_ii = p_ii;
    using F = sg::SignalFunction;
    // The entry signals at x = 2000 and x = 4000, a block signal on each track of each stretch.
    m.signal(p_in1, 2000, +1, "Н", F::entry);
    m.signal(p_in2, 2000, +1, "НД", F::entry, true);
    m.signal(p_out1, 300, -1, "ЧД", F::entry, true);
    m.signal(p_out2, 200, -1, "Ч", F::entry);
    m.signal(p_in1, 1000, +1, "1", F::block);
    m.signal(p_in2, 1000, -1, "2", F::block);
    m.signal(p_out1, 1300, +1, "3", F::block);
    m.signal(p_out2, 1200, -1, "4", F::block);
    // The exit signals at the tracks' ends.
    m.signal(p_i, 900, +1, "НI", F::exit);
    m.signal(p_i, 100, -1, "ЧI", F::exit);
    m.signal(p_3, 900, +1, "Н3", F::exit);
    m.signal(p_3, 100, -1, "Ч3", F::exit);
    m.signal(p_ii, 1500, +1, "НII", F::exit);
    m.signal(p_ii, 100, -1, "ЧII", F::exit);
    if (shunt_at_edge) m.signal(p_in1, 2100, +1, "М1", F::shunt);
    // The station's area: from the entry signals inward.
    m.area(l.a, p_in1, 2000, 2300);
    m.area(l.a, p_in2, 2000, 2200);
    for (const auto p : {p_13, p_i, p_3, p_56, p_ii, p_x1, p_x2}) m.whole(l.a, p);
    m.area(l.a, p_out1, 0, 300);
    m.area(l.a, p_out2, 0, 200);
    m.track(l.a, "I", p_i, 100, 900);
    m.track(l.a, "II", p_ii, 100, 1500);
    m.track(l.a, "3", p_3, 100, 900);
    if (second_station) {
        // «Б»: its two main tracks from x = 7000 on, no switch.
        l.b = m.station("Б");
        m.signal(p_out1, 3300, +1, "Н", F::entry);
        m.signal(p_out2, 3200, +1, "НД", F::entry, true);
        m.signal(p_out1, 5000, +1, "НI", F::exit);
        m.signal(p_out2, 4900, -1, "ЧII", F::exit);
        m.area(l.b, p_out1, 3300, 5300);
        m.area(l.b, p_out2, 3200, 5200);
        m.track(l.b, "I", p_out1, 3400, 5000);
        m.track(l.b, "II", p_out2, 3300, 4900);
    }
    return l;
}

} // namespace openrts::tests
