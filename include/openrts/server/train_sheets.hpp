// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// What the dispatchers' consoles are told of a train's cars and locomotives
// for its card (signalling/train_papers.hpp): the game's own knowledge of each car,
// what a dispatcher wrote over it, and the locomotives' runs in this session.
// What is written of a wagon goes into its card in the route's index
// (car_cards.hpp) and stays there; the rest is kept in memory as the graph's
// marks are: a server started anew has none.
// It knows no game: signalling_route_host.cpp gives it what the server has.

#include <openrts/formats/rolling_stock.hpp>
#include <openrts/server/car_cards.hpp>
#include <openrts/signalling/train_papers.hpp>
#include <openrts/signalling/session.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openrts::server {

// A cargo that is dangerous whatever is carried under that name: oil and what is made of it, spirit, gas.
[[nodiscard]] bool dangerous_cargo(std::string_view cargo);

class TrainSheets {
public:
    struct Load {
        std::string cargo; // the kind's id, or a cargo object's
        std::string name; // empty: nobody said which cargo it is
        double mass_kg = 0.0;
        bool own = false; // the loaded file's own cargo (IndustryStats::Load::own)
        std::string code{}; // a cargo object's own ЕТСНГ code; empty: the kind's, if it has one
    };
    // A car as the game has it now.
    struct Car {
        std::uint64_t id = 0;
        const formats::WagonDefinition* definition = nullptr;
        std::string file;
        std::uint32_t wagon = 0; // its own number (net/wagon_number.hpp), 0 none: what is written of it is the session's
        std::vector<Load> loads;
        std::string destination, tracks; // where it goes to be worked
        std::uint8_t action = 0;
    };
    struct Loco {
        std::uint64_t id = 0;
        std::string name;
    };

    // The route's index; without one everything written is the session's.
    void set_cards(CarCards* cards) noexcept { cards_ = cards; }

    // A train as it stands, with its locomotives. `at_s`: seconds after the session's start.
    void look(std::uint64_t train, const std::string& number, const std::vector<std::uint64_t>& locos, double at_s);
    void ran(std::uint64_t train, double metres);
    // It appeared at, came to, left or passed a station.
    void event(const signalling::GraphEvent& event, const std::string& station);
    // Those not seen for `seconds` are forgotten with what was written of them.
    void forget(double at_s, double seconds = 600.0);

    // What a dispatcher writes; `cars`: the train's now, from the head. The refusal; empty: written.
    [[nodiscard]] std::string write(const signalling::PapersAsk& ask, const std::vector<Car>& cars, double at_s);
    // Its index as the operations have it now (graph_threads.hpp, train_index). Another than it was takes
    // the place of the stations written, as one written after it takes its: they are the same two stations.
    void index(std::uint64_t train, const signalling::TrainIndex& now);
    [[nodiscard]] signalling::TrainPapers cars(std::uint64_t train, const std::vector<Car>& cars) const;
    [[nodiscard]] signalling::TrainPapers locos(std::uint64_t train, const std::vector<Loco>& locos) const;

private:
    struct Written { // of a car with no number of its own
        std::array<std::string, signalling::car_fields> texts;
        std::string code; // of the cargo written, if it was by a code
        double seen_s = 0.0;
    };
    // What is written in this field for the car; its cargo's code.
    [[nodiscard]] const std::string& word(const Car& car, signalling::CarField field) const;
    [[nodiscard]] const std::string& cargo_word_code(const Car& car) const;
    struct Engine {
        std::string depot;
        double metres = 0.0;
        std::vector<signalling::LocoTrip> trips;
        double trip_metres = 0.0; // the last trip's
        std::uint64_t train = 0;
        std::string number;
        std::string station; // the last it was at
        double seen_s = 0.0;
    };
    struct Train {
        std::vector<std::uint64_t> locos;
        std::string from, to, number;
        signalling::TrainIndex operations; // the index they gave last
        double seen_s = 0.0;
    };
    CarCards* cards_ = nullptr;
    std::map<std::uint64_t, Written> written_;
    std::map<std::uint64_t, Engine> engines_;
    std::map<std::uint64_t, Train> trains_;
};

// A cargo is written by its ЕТСНГ code (etsng/etsng.hpp) or by words: words that are a code are it (a console
// that knows no codes), and the name is the classifier's, as much of it as is kept. A code of a newer edition than
// this program's stays with the console's words for it.
void name_by_code(signalling::PapersAsk& ask);

// Its revision: the same text has the same one.
[[nodiscard]] std::uint64_t papers_revision(const signalling::TrainPapers& consist);

} // namespace openrts::server
