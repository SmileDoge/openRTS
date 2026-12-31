// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Traffic on a real route's line without players, for the tests of what watches the interlocking on the server
// (signalling_compare_test.cpp, signalling_history_test.cpp): trains the server runs, the automation letting them
// on, and dispatchers' work by a seed.

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <openrts/net/packages.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/game_server.hpp>
#include <openrts/server/server_route.hpp>
#include <openrts/server/signalling_compare.hpp>
#include <openrts/server/signalling_route_host.hpp>
#include <openrts/server/transport.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/route_corrections.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/sim/room.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/track_traveller.hpp>
#include <openrts/ui/text.hpp>

namespace openrts::tests {

namespace sg = openrts::signalling;

struct Recorder final : server::Transport {
    void send(server::ConnectionId, net::Bytes) override {}
    void send_message(server::ConnectionId, std::uint32_t, net::Bytes) override {}
    void close(server::ConnectionId) override {}
};

[[nodiscard]] inline std::uint64_t mix(std::uint64_t h, const std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xBF58476D1CE4E5B9ull;
}

struct Result {
    bool ran = false;
    std::string error; // it did not start
    std::vector<std::string> marks; // the heads' and the interlocking's state, every 5 s
    std::string status, report;
    std::filesystem::path journal;
    server::SignallingCompare::Totals totals;
    std::size_t trains = 0, set = 0, shunting = 0, cancelled = 0, turned = 0, turns = 0, used = 0;
    double step_ms = 0.0, step_ms_max = 0.0, seconds = 0.0;
    double run_km = 0.0;                          // the trains' together
    std::vector<std::pair<std::uint32_t, double>> stand; // by train: how long it has stood at the end, s; those that stand
};

// The exercise: freight trains the server runs along the stretches, the automation letting them on,
// and dispatchers' work by a seed: train and shunting routes, their cancels, stretches turned.
// `heads`, `rails`: set to the route's signals and its track before the first hook.
using Hook = std::function<void(server::SignallingRouteHost&, server::GameServer&, double now)>;
inline Result exercise(const std::filesystem::path& root, const std::string& route_id, const std::filesystem::path& data, const bool compare,
                       const double minutes, const std::uint32_t seed, const std::size_t trains, const Hook& started = {}, const Hook& stepped = {},
                       simulation::SignalSystem** heads = nullptr, simulation::TrackNetwork** rails = nullptr) {
    Result result;
    std::string error;
    auto route = server::ServerRoute::load(root, route_id, error, data);
    if (!route || !route->signals()) {
        std::cout << "signalling compare: " << route_id << " not installed (" << error << "), skipped\n";
        return result;
    }
    Recorder rec;
    server::ServerOptions options;
    options.route_id = route_id;
    options.counts = route->counts();
    options.consoles = true;
    server::GameServer game(rec, options, route->network(), route->signals());
    game.set_content(&route->vfs(), route->route_path(), &route->route_database());
    game.set_station_routes(&route->station_routes());
    auto& network = route->network();
    auto& signals = *route->signals();
    std::vector<std::string> lines;
    // As a server starts it (server/src/session.cpp): with the wire, the level crossings and the route's corrections.
    const auto corrections = sg::load_route_corrections(route->vfs(), route_id, &lines);
    auto host = server::SignallingRouteHost::start(game, network, &signals, route->route_database(), route_id, data, error, lines, &route->line(), &route->level_crossings(),
                                                   route->speed_limit(), &corrections);
    if (!host) {
        result.error = "the interlocking starts on " + route_id + ": " + error;
        return result;
    }
    if (heads) *heads = &signals;
    if (rails) *rails = &network;
    if (started) started(*host, game, 0.0);
    if (compare) (void)host->compare(true);
    const auto& in = *host->line().infra;
    const auto& binding = host->line().binding;
    const auto state = [&]() -> const sg::State& { return host->world().state(); };
    auto& sim = host->room().simulator();
    for (std::size_t i = 0; i < in.stations.size(); ++i) sim.set_automation(static_cast<sg::StationId>(i), true);

    std::mt19937 random(seed);
    const auto below = [&](const std::size_t n) { return n == 0 ? std::size_t{0} : static_cast<std::size_t>(random()) % n; };

    // The trains: before a block signal that faces the way its track runs.
    std::vector<sg::SignalId> places;
    for (const auto& stretch : in.stretches)
        for (const auto& track : stretch.tracks)
            for (const auto id : track.signals) {
                const auto& s = in.at(id);
                if (s.kind == sg::SignalKind::block && !s.als_only && s.dir == track.normal_dir && !binding.signal_items[ix(id)].empty()) {
                    places.push_back(id);
                    break;
                }
            }
    // By hand: std::shuffle's order is the library's.
    for (std::size_t i = places.size(); i > 1; --i) std::swap(places[i - 1], places[below(i)]);
    std::string consist;
    for (const auto& name : route->consist_names())
        if (name.find("ED9M-0032 8 vag") != std::string::npos) consist = name;
    if (consist.empty() && !route->consist_names().empty()) consist = route->consist_names().front();
    const double until = minutes * 60.0;
    std::uint32_t number = 2001;
    for (const auto id : places) {
        if (result.trains >= trains) break;
        const simulation::SignalHead* head = nullptr;
        for (const auto& h : signals.heads())
            if (h.placed && h.track_item == binding.signal_items[ix(id)].front()) head = &h;
        if (!head) continue;
        simulation::TrackTraveller back(network, head->node, head->offset, !head->forward);
        if (!back.move(100.0).ok()) continue;
        auto made = server::train_at(*route, consist, {.node = back.node(), .offset = back.offset(), .forward = !back.forward()}, number, error);
        const auto added = made ? game.add_train(std::move(*made), error) : std::nullopt;
        if (!added) continue;
        if (!game.set_kind(*added, 2, error) || !game.traffic_go(*added, true, error)) continue;
        number += 2;
        ++result.trains;
    }

    struct Set {
        sg::RouteInstanceId id = sg::RouteInstanceId::none;
        double cancel_at = 0.0;
    };
    std::vector<Set> mine;
    std::map<std::uint64_t, double> known;
    std::set<std::uint64_t> used;                   // the routes a train came onto
    auto directions = host->world().state().stretches; // as they ran at the last look
    const auto began = std::chrono::steady_clock::now();
    double now = 0.0, next_work = 5.0, next_mark = 5.0;
    const sg::Actor server_actor{0, 0, sg::Role::server, {}};
    const auto table = in.table_routes();
    std::map<std::uint32_t, double> stands; // since when
    while (now < until) {
        now += 0.05;
        game.tick(now);
        host->step(0.05);
        (void)game.take_log();
        if (stepped) stepped(*host, game, now);
        for (const auto& inst : state().routes)
            if (inst.entered()) used.insert(static_cast<std::uint64_t>(inst.id));
        if (now >= next_work) {
            next_work += 3.0;
            for (std::size_t s = 0; s < directions.size(); ++s)
                for (std::size_t t = 0; t < directions[s].size(); ++t) {
                    if (directions[s][t].dir != state().stretches[s][t].dir) ++result.turns;
                    directions[s][t] = state().stretches[s][t];
                }
            // What was set gets an end: a cancel, with a train before it or not.
            for (const auto& inst : state().routes)
                if (inst.by.role == sg::Role::server) known.try_emplace(static_cast<std::uint64_t>(inst.id), now + 20.0 + static_cast<double>(below(160)));
            for (auto it = known.begin(); it != known.end();) {
                const auto* inst = state().instance(static_cast<sg::RouteInstanceId>(it->first));
                if (!inst) {
                    it = known.erase(it);
                    continue;
                }
                if (now >= it->second) {
                    (void)sim.submit(server_actor, sg::CancelRoute{inst->id});
                    ++result.cancelled;
                    it = known.erase(it);
                    continue;
                }
                ++it;
            }
            const auto what = below(100);
            if (what < 85 && table > 0) {
                const bool shunting = what >= 45;
                for (int tries = 0; tries < 200; ++tries) {
                    const auto id = static_cast<sg::RouteId>(below(table));
                    const auto& r = in.at(id);
                    if ((r.kind == sg::RouteKind::shunting) != shunting || r.beyond_entry) continue;
                    (void)sim.submit(server_actor, sg::SetRoute{.start = r.start, .kind = r.kind, .route = id});
                    ++(shunting ? result.shunting : result.set);
                    break;
                }
            } else if (!in.stretches.empty()) {
                const auto s = below(in.stretches.size());
                const auto t = below(in.stretches[s].tracks.size());
                const auto stretch = static_cast<sg::StretchId>(s);
                const auto track = static_cast<std::uint8_t>(t);
                // A semi-automatic block has no direction to turn: a consent is asked for there, from one end or the other.
                if (in.stretches[s].tracks[t].semi_automatic)
                    (void)sim.submit(server_actor, sg::SendBlockSignal{stretch, track, state().tick % 2 == 0 ? in.stretches[s].a : in.stretches[s].b, sg::BlockSignal::ask});
                else (void)sim.submit(server_actor, sg::ChangeDirection{stretch, track});
                ++result.turned;
            }
        }
        if (now >= next_mark) {
            next_mark += 5.0;
            for (const auto& train : game.train_places()) {
                result.run_km += train.speed * 5.0 / 1000.0;
                if (train.speed > 0.1) stands.erase(train.number);
                else stands.try_emplace(train.number, now);
            }
            std::uint64_t h = 0;
            for (const auto& head : signals.heads()) {
                h = mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(head.state)));
                h = mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(head.draw_state)));
                h = mix(h, static_cast<std::uint64_t>(static_cast<std::int64_t>(head.enabled)));
            }
            result.marks.push_back(std::to_string(h) + " " + sg::state_hash(state(), in));
        }
    }
    result.used = used.size();
    for (const auto& [train, since] : stands) result.stand.emplace_back(train, now - since);
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    std::tie(result.step_ms, result.step_ms_max) = host->step_ms();
    if (const auto* c = host->comparison()) {
        result.totals = c->totals();
        result.status = c->status();
        result.report = c->report();
        result.journal = c->journal();
        (void)host->compare(false); // the journal is on the disk
    }
    result.ran = true;
    return result;
}

inline void print(const Result& r, const std::string& name) {
    std::cout << "signalling exercise: " << name << ": trains " << r.trains << ", train routes asked " << r.set << ", shunting " << r.shunting << ", cancels "
              << r.cancelled << ", stretches asked to turn " << r.turned << "; routes trains ran over " << r.used << ", stretches turned " << r.turns << "; ran in " << r.seconds << " s; the host's step " << r.step_ms << " ms, the longest "
              << r.step_ms_max << " ms\n";
    std::cout << "the trains ran " << r.run_km << " km together; standing at the end:";
    for (const auto& [number, seconds] : r.stand) std::cout << ' ' << number << " (" << static_cast<int>(seconds) << " s)";
    std::cout << '\n';
    // One number for every signal head and the interlocking's state all the way: two programs' runs of one seed are told apart by it.
    std::uint64_t h = 1469598103934665603ull;
    for (const auto& mark : r.marks)
        for (const unsigned char c : mark) h = (h ^ c) * 1099511628211ull;
    std::cout << "marks " << r.marks.size() << ": " << std::hex << h << std::dec << '\n';
    if (!r.status.empty()) std::cout << r.status << '\n' << r.report << '\n';
}

} // namespace openrts::tests
