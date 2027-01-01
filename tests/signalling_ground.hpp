// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A real route with its interlocking on the server and nobody on it, for the tests of a zone openRTS signals
// (signalling_zone_test.cpp, signalling_coding_test.cpp): trains put before and past a signal, routes set and
// cancelled, a map's signalling.json5 with one zone.

#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <openrts/signalling/review.hpp>
#include <openrts/signalling/signalling_file.hpp>

#include "signalling_exercise.hpp"

namespace openrts::tests {

// A route with its interlocking, as a server starts it, and nobody on it.
struct Ground {
    decltype(server::ServerRoute::load({}, {}, std::declval<std::string&>(), {})) route;
    Recorder rec;
    std::unique_ptr<server::GameServer> game;
    std::unique_ptr<server::SignallingRouteHost> host;
    std::vector<std::string> lines;
    std::string error;
    double now = 0.0;

    // `edits`: the map's author's own, as his signalling.json5 has them. `humps`: the stations with one, where the
    // route's corrections say nothing of humps (their pack may not lie beside a test).
    Ground(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const sg::AuthorEdits& edits = {}, const std::vector<std::string>& humps = {}) {
        route = server::ServerRoute::load(root, id, error, data);
        if (!route || !route->signals()) return;
        server::ServerOptions options;
        options.route_id = id;
        options.counts = route->counts();
        options.consoles = true;
        game = std::make_unique<server::GameServer>(rec, options, route->network(), route->signals());
        game->set_content(&route->vfs(), route->route_path(), &route->route_database());
        game->set_station_routes(&route->station_routes());
        auto corrections = sg::load_route_corrections(route->vfs(), id, &lines);
        if (corrections.humps.empty())
            for (const auto& name : humps) corrections.humps[name] = {};
        host = server::SignallingRouteHost::start(*game, route->network(), route->signals(), route->route_database(), id, data, error, lines, &route->line(),
                                                  &route->level_crossings(), route->speed_limit(), &corrections, {.author = &edits});
    }
    [[nodiscard]] bool ok() const { return host != nullptr; }
    [[nodiscard]] const sg::Infrastructure& in() const { return *host->line().infra; }
    [[nodiscard]] const sg::State& st() const { return host->world().state(); }
    [[nodiscard]] simulation::SignalSystem& signals() { return *route->signals(); }
    void step(const double seconds) {
        for (int i = static_cast<int>(seconds / 0.05 + 0.5); i-- > 0;) {
            now += 0.05;
            game->tick(now);
            host->step(0.05);
            (void)game->take_log();
        }
    }
};

inline const sg::Actor server_actor{0, 0, sg::Role::server, {}};

// A train standing with its head `metres` past a signal (before it: less than nought).
inline std::optional<std::uint32_t> stand(Ground& g, const sg::SignalId id, const double metres, const std::uint32_t number) {
    const auto& items = g.host->line().binding.signal_items[ix(id)];
    if (items.empty()) return std::nullopt;
    for (const auto& h : g.signals().heads()) {
        if (!h.placed || h.track_item != items.front()) continue;
        simulation::TrackTraveller at(g.route->network(), h.node, h.offset, metres < 0.0 ? !h.forward : h.forward);
        if (!at.move(std::abs(metres)).ok()) return std::nullopt;
        std::string consist, error;
        for (const auto& name : g.route->consist_names())
            if (name.find("ED9M-0032 8 vag") != std::string::npos) consist = name;
        if (consist.empty() && !g.route->consist_names().empty()) consist = g.route->consist_names().front();
        auto made = server::train_at(*g.route, consist, {.node = at.node(), .offset = at.offset(), .forward = metres < 0.0 ? !at.forward() : at.forward()}, number, error);
        const auto train = made ? g.game->add_train(std::move(*made), error) : std::nullopt;
        if (!train) std::cerr << "no train at " << g.in().at(id).key << ": " << error << '\n';
        return train;
    }
    return std::nullopt;
}

// A route set and open; none: it did not.
inline std::optional<sg::RouteInstanceId> open(Ground& g, const sg::RouteId id, const double seconds = 15.0) {
    const auto& r = g.in().at(id);
    (void)g.host->room().simulator().submit(server_actor, sg::SetRoute{.start = r.start, .kind = r.kind, .route = id});
    for (double t = 0.0; t < seconds; t += 0.2) {
        g.step(0.2);
        for (const auto& i : g.st().routes)
            if (i.route == id && i.signal_open) {
                const auto opened = i.id;
                g.step(0.3); // the map's signals before it follow
                return opened;
            }
    }
    return std::nullopt;
}
inline void cancel(Ground& g, const double seconds = 240.0) {
    for (double t = 0.0; t < seconds && !g.st().routes.empty(); t += 1.0) {
        const auto list = g.st().routes;
        for (const auto& i : list)
            if (i.phase != sg::Phase::cancelling) (void)g.host->room().simulator().submit(server_actor, sg::CancelRoute{i.id});
        g.step(1.0);
    }
}

inline std::string file_text(const sg::SignallingBase& base, const std::string& zone, const std::vector<std::string>& stations, const std::vector<std::string>& tracks) {
    const auto list = [](const std::vector<std::string>& names) {
        std::string text;
        for (const auto& n : names) text += (text.empty() ? "\"" : ", \"") + n + "\"";
        return text;
    };
    return "{\n    format: \"openrts.signalling\", version: 1,\n    profile: \"cis\",\n    base: {\n        tdb: \"" + base.tdb + "\",\n        world: \"" + base.world +
           "\",\n        sigcfg: \"" + base.sigcfg + "\",\n    },\n    zones: [\n        {\n            name: \"" + zone + "\",\n            stations: [" + list(stations) +
           "],\n            tracks: [" + list(tracks) + "],\n        },\n    ],\n}\n";
}

inline std::string file_text(Ground& g, const std::string& zone, const std::vector<std::string>& stations, const std::vector<std::string>& tracks) {
    return file_text(sg::signalling_base(g.route->vfs(), g.route->route_path()), zone, stations, tracks);
}

inline std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at <= text.size();) {
        const auto end = std::min(text.find(';', at), text.size());
        if (end > at) out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

} // namespace openrts::tests
