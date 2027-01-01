// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "white_markers.hpp"

#include <cstdio>
#include <map>
#include <string>

namespace openrts::tools {

using namespace signalling;

void white_markers_report(const Infrastructure& in, const std::size_t taken, const std::string& route, const bool list) {
    std::size_t both = 0, one = 0, straight = 0, diverging = 0, trains = 0;
    std::map<std::string, std::string> tracks, routes; // by station
    for (const auto& s : in.sections) {
        if (s.white == 0) continue;
        ++(s.white == 3 ? both : one);
        tracks[in.at(s.station).name] += "  " + (s.track.empty() ? s.name : s.track) + (s.white == 3 ? "" : s.white == 2 ? " >" : " <");
    }
    for (std::size_t i = 0; i < in.table_routes(); ++i) {
        const auto& r = in.routes[i];
        if (r.kind != RouteKind::train) continue;
        ++trains;
        bool marked = false;
        for (std::size_t k = 0; k < r.path.size(); ++k)
            if (const auto& e = in.edges[r.path[k]]; (e.white & way_bit(r.dir_at(k))) != 0) marked = true;
        if (!marked) continue;
        ++(r.diverging ? diverging : straight);
        if (!r.diverging) routes[in.at(r.station).name] += "  " + r.name + ";";
    }
    std::printf("%s: markers at the stations %zu; tracks without a code: both ways %zu, one way %zu; train routes with a marker in the throat: off the straight way %zu, straight %zu, of %zu\n",
                route.c_str(), taken, both, one, diverging, straight, trains);
    if (!list) return;
    for (const auto& [station, words] : tracks) std::printf("  %s, tracks:%s\n", station.c_str(), words.c_str());
    for (const auto& [station, words] : routes) std::printf("  %s, straight routes:%s\n", station.c_str(), words.c_str());
}

} // namespace openrts::tools
