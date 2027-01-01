// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A train put before a hump for its ДСПГ to hump, and the yard cleared after it (the server's console: "signalling hump
// train|clear"; docs/server.md, "A hump yard"): the cars toward the hump, a shunter behind them, driven by the server as
// a TRAFFIC train that waits for the hump signal. Where it stands the interlocking says, what it is made of the
// installed files: no names of stations, tracks, cars or locomotives.

#include <openrts/formats/rolling_stock.hpp>
#include <openrts/server/freight_maker.hpp>
#include <openrts/server/server_route.hpp>
#include <openrts/signalling/infrastructure.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openrts::server {

class GameServer;
class SignallingRouteHost;

// Cars for a mixed train, its end toward the hump first: by one to five of a kind from the installed freight consists,
// loaded and empty in turn, no more than `cars` and no longer than `room` metres. The same seed gives the same ones.
[[nodiscard]] std::vector<formats::ConsistEntry> mixed_cars(const FreightStock& stock, double room, std::size_t cars, std::uint32_t seed);
// The installed diesel shunter that pushes so many tonnes over a hump: of the weakest that do, one; the strongest when
// none does. Null: no single-section diesel locomotive is installed.
[[nodiscard]] const ServerRoute::Vehicle* shunter_for(const FreightStock& stock, double mass, std::uint32_t seed);

class HumpTrains {
public:
    HumpTrains(GameServer& game, ServerRoute& route, SignallingRouteHost& host) : game_(game), route_(route), host_(host) {}

    struct Order {
        std::size_t hump = 0, approach = 0; // of Infrastructure::humps, of Hump::approaches
        std::string consist;                // its cars are taken, its locomotives are not; empty: a mixed one
        std::uint32_t seed = 1;
        // The switches behind the approach track thrown for a train longer than it, and till when they are waited for.
        std::vector<std::pair<signalling::SwitchId, bool>> lie;
        signalling::Tick until = 0;
    };
    // The train on the approach track, its number in the game; nothing: `text` says why. Needs the consists read
    // (ServerRoute::consist_summaries). A named one longer than the track stands on over the free tracks behind it; where
    // switches are to be thrown for that, it comes by step() once they lie so.
    [[nodiscard]] std::optional<std::uint32_t> put(const Order& order, std::string& text);
    // Everything off the hump, its tracks and its approach tracks but the players' trains; what was done, in words.
    [[nodiscard]] std::string clear(std::size_t hump);
    // "signalling hump ...", the answer for the console.
    [[nodiscard]] std::string command(const std::vector<std::string>& words);
    // The trains asked for while the consists were being read, and those the switches are thrown for.
    void step();

private:
    GameServer& game_;
    ServerRoute& route_;
    SignallingRouteHost& host_;
    std::vector<Order> waiting_;
};

} // namespace openrts::server
