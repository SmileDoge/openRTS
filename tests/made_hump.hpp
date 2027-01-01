// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A made-up station with a hump yard, for the tests of the hump (signalling_hump_test.cpp, dispatch_hump_test.cpp).

#include <openrts/signalling/hump_data.hpp>
#include <openrts/signalling/plan.hpp>

#include <vector>

namespace openrts::tests {

namespace sg = openrts::signalling;

// Left to right: a throat, two approach tracks (10 with a signal before the hump, 11 without), their switch, the head
// switch 3, 5 and 7 behind it, tracks 1 to 4, a throat on the right. 10 m a unit; `longer`: so many more of the tracks.
// `beside`: a track 27 beside the yard, by the plus of a switch 13 right behind track 10's hump signal.
inline sg::LinePlan yard_plan(const bool with_hump_signals = true, const double longer = 0.0, const bool beside = false) {
    sg::StationPlan s;
    s.name = "Горка";
    s.scale_m = 10.0;
    s.pieces = {{"А", -10, 0, -6, 0},    {"2СП", -6, 0, -4, 0},   {"2СП", -4, 0, 0, 1},    {"2СП", -4, 0, 0, -1},  {"10Пд", 0, 1, 10, 1},   {"10П", 10, 1, 20, 1},
                {"11П", 0, -1, 20, -1},  {"1СП", 20, 1, 24, 0},   {"1СП", 20, -1, 24, 0},  {"1СП", 24, 0, 28, 0},  {"3СП", 28, 0, 30, 0},   {"3СП", 30, 0, 33, 2},
                {"3СП", 30, 0, 33, -2},  {"5СП", 33, 2, 35, 2},   {"5СП", 35, 2, 38, 3},   {"5СП", 35, 2, 38, 1},  {"7СП", 33, -2, 35, -2}, {"7СП", 35, -2, 38, -1},
                {"7СП", 35, -2, 38, -3}, {"1П", 38, 3, 60, 3},    {"2П", 38, 1, 60, 1},    {"3П", 38, -1, 60, -1}, {"4П", 38, -3, 60, -3},  {"6СП", 60, 3, 64, 1},
                {"6СП", 60, 1, 64, 1},   {"6СП", 64, 1, 68, 0},   {"8СП", 60, -1, 64, -1}, {"8СП", 60, -3, 64, -1}, {"8СП", 64, -1, 68, 0}, {"В", 68, 0, 74, 0}};
    // 68, 0 is a switch too: 12.
    s.pieces.back() = {"12СП", 68, 0, 72, 0};
    s.pieces.push_back({"В", 72, 0, 80, 0});
    s.switches = {{"2", -4, 0, -6, 0, 0, 1, 0, -1}, {"1", 24, 0, 28, 0, 20, 1, 20, -1}, {"3", 30, 0, 28, 0, 33, 2, 33, -2}, {"5", 35, 2, 33, 2, 38, 3, 38, 1},
                  {"7", 35, -2, 33, -2, 38, -1, 38, -3}, {"6", 64, 1, 68, 0, 60, 1, 60, 3}, {"8", 64, -1, 68, 0, 60, -1, 60, -3}, {"12", 68, 0, 72, 0, 64, 1, 64, -1}};
    using K = sg::SignalKind;
    s.signals = {{"М2", -6, 0, +1, K::shunt, false, "СБ"}, {"НМПГ1", 10, 1, +1, K::shunt, false, "СБ"}, {"М10", 0, 1, -1, K::shunt, false, "СБ"}, {"М11", 0, -1, -1, K::shunt, false, "СБ"},
                 {"МГ1", 33, 2, -1, K::shunt, false, "СБ"}, {"МГ2", 33, -2, -1, K::shunt, false, "СБ"},
                 {"М31", 60, 3, +1, K::shunt, false, "СБ"}, {"М32", 60, 1, +1, K::shunt, false, "СБ"}, {"М33", 60, -1, +1, K::shunt, false, "СБ"}, {"М34", 60, -3, +1, K::shunt, false, "СБ"},
                 {"М36", 72, 0, -1, K::shunt, false, "СБ"}};
    if (with_hump_signals) {
        s.signals.push_back({"Г1", 20, 1, +1, K::shunt, false, "ЖКЗБ"});
        s.signals.push_back({"Г2", 20, -1, +1, K::shunt, false, "ЖКЗБ"});
    }
    if (beside) {
        std::erase_if(s.pieces, [](const auto& p) { return p.ax == 20 && p.ay == 1; });
        s.pieces.insert(s.pieces.end(), {{"13СП", 20, 1, 21, 1}, {"13СП", 21, 1, 22, 2}, {"13СП", 21, 1, 22, 0.5}, {"1СП", 22, 0.5, 24, 0}, {"27П", 22, 2, 40, 5}});
        for (auto& w : s.switches)
            if (w.number == "1") w.px = 22, w.py = 0.5;
        s.switches.push_back({"13", 21, 1, 20, 1, 22, 2, 22, 0.5});
        s.signals.push_back({"М44", 22, 2, -1, K::shunt, false, "СБ"});
    }
    const auto far = [&](double& x) { x += x >= 60 ? longer : 0.0; };
    for (auto& p : s.pieces) far(p.ax), far(p.bx);
    for (auto& w : s.switches) far(w.x), far(w.sx), far(w.px), far(w.mx);
    for (auto& g : s.signals) far(g.x);
    s.tracks = {{"10Пд", "10"}, {"10П", "10"}, {"11П", "11"}, {"1П", "1"}, {"2П", "2"}, {"3П", "3"}, {"4П", "4"}};
    if (beside) s.tracks.push_back({"27П", "27"});
    sg::LinePlan plan;
    plan.stations.push_back(std::move(s));
    return plan;
}

// Its edges by the section and the point they lead to: for the retarders' places.
inline std::uint32_t edge_to(const sg::Infrastructure& in, const double x, const double y) {
    for (std::size_t e = 0; e < in.edges.size(); ++e)
        if (const auto& b = in.nodes[in.edges[e].b]; b.x == x && b.y == y) return static_cast<std::uint32_t>(e);
    return sg::no_edge;
}

// Two retarders before the head switch, one before each bunch, one at each track's beginning, one at track 1's far end.
inline std::vector<sg::RetarderPlace> places(const sg::Infrastructure& in) {
    return {{1, edge_to(in, 28, 0), 10'000}, {2, edge_to(in, 28, 0), 25'000}, {3, edge_to(in, 33, 2), 15'000}, {4, edge_to(in, 33, -2), 15'000}, {5, edge_to(in, 60, 3), 20'000},
            {6, edge_to(in, 60, 1), 20'000}, {7, edge_to(in, 60, -1), 20'000}, {8, edge_to(in, 60, -3), 20'000}, {9, edge_to(in, 60, 3), 200'000}};
}

// The same ones with their forces, on tracks 820 m long; far ones on tracks 1 to 3, 60 m before their ends.
constexpr double long_tracks = 60.0;
inline std::vector<sg::RetarderPlace> strong_places(const sg::Infrastructure& in) {
    const double x = 60 + long_tracks;
    std::vector<sg::RetarderPlace> list{{1, edge_to(in, 28, 0), 10'000, 16'000, 10'000, 30e3f}, {2, edge_to(in, 28, 0), 25'000, 16'000, 10'000, 30e3f},
                                        {3, edge_to(in, 33, 2), 15'000, 14'000, 10'000, 100e3f}, {4, edge_to(in, 33, -2), 15'000, 14'000, 10'000, 100e3f}};
    std::uint32_t id = 5;
    for (const double y : {3.0, 1.0, -1.0, -3.0}) list.push_back({id++, edge_to(in, x, y), 20'000, 16'000, 10'000, 60e3f});
    for (const double y : {3.0, 1.0, -1.0}) list.push_back({id++, edge_to(in, x, y), 760'000, 40'000, 10'000, 250e3f});
    return list;
}

} // namespace openrts::tests
