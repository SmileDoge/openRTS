// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The index of a route's cars (docs/server.md, "The cars' index"): each wagon
// the server has had on the track, by its own number (net/wagon_number.hpp),
// with what is known of it: its file, what it carried, where it was seen last,
// how far it has run, what the dispatchers wrote of it. Kept over the
// server's runs in <data>/server/<route>/cars.json5; a car taken off the map
// stays in it. GameServer gives the numbers and keeps the cards
// (GameServer::cards), the session reads and writes the file.

#include <openrts/formats/rolling_stock.hpp>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>

namespace openrts::server {

// A car's kind by its files: "locomotive", "motor", "tender", "passenger", and
// for a freight car the loading type the content's names carry (RTSCargo.dat's
// WagonTypes go by the same words: *Hopper*, *Gondola*): "hopper", "gondola",
// "boxcar", "tanker", "flatcar", "dumpcar", "isothermic", "mail". Empty: the
// files do not say. By the word in the car's file, else by its model (13-401)
// or its number of eight figures.
[[nodiscard]] std::string car_kind(const formats::WagonDefinition* definition, std::string_view file);
// The number its files draw on it: the eight digits that stand by themselves in one of its names (its file's first).
[[nodiscard]] std::string car_number(std::string_view file, std::string_view name);
// Whether it has a number of its own: a wagon does, a locomotive, a motor car and a tender go by their name;
// so does a locomotive towed as a wagon (WagonDefinition::engine_beside).
[[nodiscard]] bool car_has_card(const formats::WagonDefinition* definition, std::string_view kind);
// What it weighs by what its file and its loads say, kg; -1: not known. Its tare is its file's mass; the empty
// one's of the pair where the file is the loaded one, which carries the difference. A freight car of no pair and
// with no load told may be either: what it weighs is known then (`whole`), and no more. But one that calls itself
// empty as those of a pair do ("gondola-0035e") and is as light as that is empty. `loaded`: the loads told, with
// what is left of the file's own cargo among them (`own_told`).
struct CarWeight {
    std::int32_t tare_kg = -1, load_kg = -1, whole_kg = -1;
};
[[nodiscard]] CarWeight car_weight(const formats::WagonDefinition& car, std::string_view file, double loaded, bool own_told);
// Its number's first figure by its kind: 2 a boxcar, 4 a flat car, 6 a gondola, 7 a tank car, 8 a refrigerator
// car, 0 a passenger one, 9 any other.
[[nodiscard]] std::uint32_t kind_figure(std::string_view kind) noexcept;

inline constexpr std::string_view cargo_code_word = "cargo_code"; // in a car's card, the code of the cargo written

class CarCards {
public:
    struct Card {
        std::string file, kind; // "folder\\name.wag"; car_kind
        // As the game had it when it was last seen: the names of what it carried, its ЕТСНГ codes, where it was
        // going to be worked; kg, -1 not known.
        std::string cargo, code, destination;
        std::int32_t mass_kg = -1, load_kg = -1;
        // What the dispatchers wrote, by the field's word (signalling::car_field_word, and "cargo_code").
        std::map<std::string, std::string, std::less<>> words;
        bool emptied = false; // by the game, and not loaded since: said of a car whose weight does not tell
        double metres = 0.0;
        // The local time it was given its number and was seen last, and where.
        std::string given, seen, place;
        std::uint32_t node = 0;
        double offset = 0.0;
        friend bool operator==(const Card&, const Card&) = default;
    };

    CarCards() : random_(std::random_device{}()) {}
    explicit CarCards(const std::uint32_t seed) : random_(seed) {} // the tests'

    // The number of a car being made: `kept`, its placement's, where its check figure is right, no car on the track
    // (`held`) has it and the index has it for this file or not at all; else a new one. It has a card from then on.
    std::uint32_t number(std::uint32_t kept, const formats::WagonDefinition& car, std::string_view kind, const std::string& file,
                         const std::set<std::uint32_t>& held);
    [[nodiscard]] const Card* find(std::uint32_t number) const;
    // Changes a card that is there; `change` gets it. Nothing when it is not, or is left as it was.
    void change(std::uint32_t number, const std::function<void(Card&)>& change);
    void ran(std::uint32_t number, double metres);
    // A dispatcher's word; empty: taken off.
    void write(std::uint32_t number, std::string_view field, std::string text);
    [[nodiscard]] const std::string& word(std::uint32_t number, std::string_view field) const;
    // The game has emptied the car: the cargo written of it is gone with its own. Or has put one in. What was written
    // of its state was of before.
    void unloaded(std::uint32_t number);
    void loaded(std::uint32_t number);

    [[nodiscard]] const std::map<std::uint32_t, Card>& cards() const noexcept { return cards_; }
    // Grows with every change; to know whether the file is behind.
    [[nodiscard]] std::uint64_t changes() const noexcept { return changes_; }

    // The file there is damaged and could not be put aside: it is not written over.
    bool file_locked = false;
    // The file: a car a line.
    [[nodiscard]] std::string text(std::string_view route) const;
    // Read over what there is. False, `error` set: it is damaged; what could be read of it is taken.
    bool read(std::string_view text, std::string& error);

private:
    [[nodiscard]] std::uint32_t fresh(const formats::WagonDefinition& car, std::string_view kind, const std::set<std::uint32_t>& held);
    std::map<std::uint32_t, Card> cards_;
    mutable std::map<std::uint32_t, std::string> lines_; // the file's, of the cards not changed since
    std::mt19937 random_;
    std::uint64_t changes_ = 0;
};

// The local time as the cards have it: "2027-01-01 12:30".
[[nodiscard]] std::string card_time();

} // namespace openrts::server
