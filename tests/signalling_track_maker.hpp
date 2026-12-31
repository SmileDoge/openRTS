// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A route's track and its stations written by hand, as the derivation gives them (signalling/derive_stations.hpp), for
// the tests of the interlocking's builder.

#include <openrts/signalling/derive_stations.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace openrts::tests {

namespace sg = openrts::signalling;

// A route's track written by hand: nodes at metres, straight pieces.
struct TrackMaker {
    sg::RouteTrack t;
    sg::RouteStations rs;
    std::uint32_t next_tdb = 1;

    std::uint32_t node(const bool junction, const double x, const double z) {
        sg::RouteTrack::Node n;
        n.tdb = next_tdb++;
        n.junction = junction;
        n.x = x;
        n.z = z;
        n.count = junction ? 3 : 1;
        t.nodes.push_back(n);
        return static_cast<std::uint32_t>(t.nodes.size() - 1);
    }
    std::uint32_t sw(const double x, const double z = 0.0) { return node(true, x, z); }
    std::uint32_t end(const double x, const double z = 0.0) { return node(false, x, z); }

    // A piece from a (by its way there: 0 the stem, 1 the plus, 2 the minus; an end's: 0) to b.
    std::uint32_t piece(const std::uint32_t a, const int pa, const std::uint32_t b, const int pb, const double length = 0.0) {
        sg::RouteTrack::Piece p;
        p.tdb = next_tdb++;
        p.a = a;
        p.b = b;
        p.length = length > 0.0 ? length : std::hypot(t.nodes[b].x - t.nodes[a].x, t.nodes[b].z - t.nodes[a].z);
        p.line = {{t.nodes[a].x, t.nodes[a].z}, {t.nodes[b].x, t.nodes[b].z}};
        p.offsets = {0.0, p.length};
        t.pieces.push_back(p);
        const auto id = static_cast<std::uint32_t>(t.pieces.size() - 1);
        t.nodes[a].pieces[pa] = id;
        t.nodes[b].pieces[pb] = id;
        return id;
    }

    void signal(const std::uint32_t piece, const double offset, const int dir, const std::string& name, const sg::SignalFunction function,
                const bool wrong_track = false) {
        sg::RouteTrack::Signal s;
        s.piece = piece;
        s.offset = offset;
        s.dir = dir;
        s.name = name;
        s.function = function;
        s.wrong_track = wrong_track;
        s.lenses = function == sg::SignalFunction::shunt ? "БС" : "ЖЗК";
        s.items = {next_tdb++};
        t.signals.push_back(s);
    }

    std::size_t station(const std::string& name) {
        sg::DerivedStation s;
        s.name = name;
        s.key = name;
        rs.stations.push_back(s);
        return rs.stations.size() - 1;
    }
    void area(const std::size_t station, const std::uint32_t piece, const double from, const double to) {
        rs.stations[station].area.push_back({piece, from, to});
    }
    void whole(const std::size_t station, const std::uint32_t piece) { area(station, piece, 0.0, t.pieces[piece].length); }
    void track(const std::size_t station, const std::string& number, const std::uint32_t piece, const double from, const double to) {
        sg::StationTrack tr;
        tr.number = number;
        tr.spans.push_back({piece, from, to});
        rs.stations[station].tracks.push_back(tr);
    }
};

} // namespace openrts::tests
