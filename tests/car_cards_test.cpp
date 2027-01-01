// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The wagons' own numbers and the index of a route's cars (net/wagon_number.hpp,
// server/car_cards.hpp): the check figure, the kinds, no number twice, the
// index's file there and back and a damaged one; the numbers in a placement;
// the directory of the stations' codes (signalling/station_codes.hpp).

#include <openrts/net/placement.hpp>
#include <openrts/net/wagon_number.hpp>
#include <openrts/server/car_cards.hpp>
#include <openrts/signalling/station_codes.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace openrts;
using server::CarCards;
namespace sg = signalling;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

formats::WagonDefinition freight(const int wheels = 8) {
    formats::WagonDefinition d;
    d.kind = formats::WagonKind::freight;
    d.mass = 24000.0f;
    d.wheels = wheels;
    return d;
}

void test_numbers() {
    // The textbook's own example: 0625468 has the check figure 4.
    check(net::wagon_check_figure(625468) == 4 && net::wagon_number_ok(6254684) && !net::wagon_number_ok(6254685), "the check figure");
    check(net::wagon_check_figure(0) == 0 && !net::wagon_number_ok(0) && !net::wagon_number_ok(net::wagon_number_end), "none is no number");
    // One figure wrong is always seen.
    bool seen = true;
    for (std::uint32_t at = 1; at < net::wagon_number_end; at *= 10) {
        const std::uint32_t figure = 6254684 / at % 10;
        for (std::uint32_t other = 0; other < 10; ++other)
            if (other != figure) seen = seen && !net::wagon_number_ok(6254684 - figure * at + other * at);
    }
    check(seen, "a wrong figure does not pass the check");
    check(net::wagon_number_text(6254684) == "06254684" && net::wagon_number_from("06254684") == 6254684, "eight figures, a nought first too");
    check(net::wagon_number_text(0).empty() && net::wagon_number_from("") == 0 && net::wagon_number_from("1234567") == 0 && net::wagon_number_from("123456789") == 0 &&
              net::wagon_number_from("1234567a") == 0 && net::wagon_number_from("-1234567") == 0,
          "what is no number");
}

void test_made() {
    CarCards cards(1);
    const auto car = freight();
    std::set<std::uint32_t> held;
    bool ok = true, same = false;
    for (int i = 0; i < 20000; ++i) {
        const auto n = cards.number(0, car, i % 2 ? "gondola" : "tanker", "a\\car.wag", held);
        ok = ok && net::wagon_number_ok(n) && net::wagon_number_text(n)[0] == (i % 2 ? '6' : '7') && net::wagon_number_text(n)[1] != '9' && net::wagon_number_text(n)[6] != '9';
        same = same || !held.insert(n).second;
    }
    check(ok, "each begins with its car's kind and ends with the check figure");
    check(!same && cards.cards().size() == 20000, "no number twice");
    for (const auto& [kind, figure] : {std::pair{"boxcar", '2'}, std::pair{"flatcar", '4'}, std::pair{"gondola", '6'}, std::pair{"tanker", '7'}, std::pair{"isothermic", '8'}, std::pair{"hopper", '9'},
                                       std::pair{"dumpcar", '3'}, std::pair{"", '9'}, std::pair{"passenger", '0'}, std::pair{"mail", '0'}})
        check(net::wagon_number_text(cards.number(0, car, kind, "b", held))[0] == figure, std::string("the first figure: ") + kind);
    check(net::wagon_number_text(cards.number(0, freight(16), "tanker", "c", held)).substr(0, 2) == "79", "a tank car of eight axles");
    // By the railways' ranges: the axles and the length tell more than the kind.
    struct Real {
        const char* kind;
        int wheels;
        float length;
        int first, last; // the first four figures
    };
    for (const auto& r : {Real{"gondola", 8, 13.92f, 6000, 6799}, Real{"hopper", 8, 14.72f, 9500, 9599}, Real{"hopper", 8, 11.92f, 9300, 9369}, Real{"flatcar", 8, 19.62f, 9450, 9493},
                          Real{"flatcar", 8, 14.62f, 4200, 4699}, Real{"boxcar", 8, 17.0f, 2800, 2899}, Real{"dumpcar", 6, 15.7f, 3690, 3699}, Real{"tanker", 16, 21.25f, 7940, 7979}}) {
        auto one = freight(r.wheels);
        one.length = r.length;
        bool in = true;
        for (int i = 0; i < 200; ++i) {
            const int four = std::stoi(net::wagon_number_text(cards.number(0, one, r.kind, "r", held)).substr(0, 4));
            in = in && four >= r.first && four <= r.last;
        }
        check(in, std::string("a number of its range: ") + r.kind + " " + std::to_string(r.length));
    }
    // A range full: its kind's figure still, no number twice.
    auto big = freight();
    big.length = 25.62f;
    std::set<std::uint32_t> full;
    bool again = false;
    for (int i = 0; i < 3700; ++i) again = !full.insert(cards.number(0, big, "flatcar", "f", full)).second || again;
    check(!again && !full.contains(0) && std::any_of(full.begin(), full.end(), [](const std::uint32_t n) { return net::wagon_number_text(n)[0] == '4'; }), "its range full, a number by its kind");

    // Who has one: wagons; what has an engine or stands for one goes by its name.
    auto cold = freight();
    cold.engine_beside = true;
    auto loco = freight();
    loco.engine.emplace();
    check(server::car_has_card(&car, "gondola") && server::car_has_card(&car, "") && server::car_has_card(&car, "passenger"), "a wagon has one");
    check(!server::car_has_card(&loco, "locomotive") && !server::car_has_card(&loco, "motor") && !server::car_has_card(&car, "tender") && !server::car_has_card(&cold, "") &&
              !server::car_has_card(nullptr, "gondola") && server::car_has_card(&cold, "gondola"),
          "a locomotive has none, not as a towed wagon either");
}

void test_kept() {
    CarCards cards(2);
    const auto car = freight();
    std::set<std::uint32_t> held;
    const auto one = cards.number(0, car, "gondola", "a\\one.wag", held);
    check(cards.number(one, car, "gondola", "A\\One.wag", held) == one && cards.cards().size() == 1, "the placement's number stays with the car");
    check(cards.number(one, car, "gondola", "a\\other.wag", held) != one, "but not with another car");
    held.insert(one);
    const auto twice = cards.number(one, car, "gondola", "a\\one.wag", held);
    check(twice != one && twice != 0, "nor twice on the track");
    check(cards.number(61234563, car, "gondola", "a\\third.wag", held) == 61234563 && cards.find(61234563), "one the index does not have is taken, with a card from then on");
    const auto instead = cards.number(61234567, car, "gondola", "a\\fourth.wag", held);
    check(instead != 61234567 && net::wagon_number_ok(instead) && !cards.find(61234567), "one with a wrong check figure is not: a new one");
}

void test_index() {
    CarCards cards(3);
    const auto car = freight();
    std::vector<std::uint32_t> numbers;
    for (int i = 0; i < 30; ++i) numbers.push_back(cards.number(0, car, i < 29 ? "gondola" : "passenger", "folder\\вагон " + std::to_string(i) + ".wag", {}));
    const auto before = cards.changes();
    cards.ran(numbers[0], 1234.0);
    cards.ran(numbers[0], 766.0);
    check(cards.find(numbers[0])->metres == 2000.0 && cards.changes() > before, "its run adds up");
    cards.write(numbers[1], "destination", "Берёзово");
    cards.write(numbers[1], "consignee", "ООО \"Склад\"");
    cards.write(numbers[1], "note", "x");
    cards.write(numbers[1], "note", "");
    check(cards.word(numbers[1], "destination") == "Берёзово" && cards.word(numbers[1], "note").empty() && cards.find(numbers[1])->words.size() == 2, "words written and taken off");
    cards.change(numbers[2], [](CarCards::Card& c) {
        c.cargo = "Уголь";
        c.code = "161005";
        c.load_kg = 68500;
        c.mass_kg = 92500;
        c.node = 77;
        c.offset = 12.5;
        c.place = "Сосновка, 4";
        c.destination = "Завод";
    });
    const auto still = cards.changes();
    cards.change(numbers[2], [](CarCards::Card&) {});
    cards.write(numbers[2], "note", "");
    cards.ran(12345678, 10.0);
    check(cards.changes() == still, "nothing changed: nothing to write");

    // Emptied by the game: the cargo written is gone, the rest stays (a dispatcher, 2027-01-01).
    cards.write(numbers[4], "cargo", "Щебень");
    cards.write(numbers[4], server::cargo_code_word, "232463");
    cards.write(numbers[4], "state", "loaded");
    cards.write(numbers[4], "consignee", "Склад");
    cards.unloaded(numbers[4]);
    check(cards.find(numbers[4])->words == decltype(CarCards::Card::words){{"consignee", "Склад"}} && cards.find(numbers[4])->emptied, "unloaded: no cargo written, empty, its consignee stays");
    cards.write(numbers[4], "state", "empty");
    cards.loaded(numbers[4]);
    check(cards.word(numbers[4], "state").empty() && !cards.find(numbers[4])->emptied && cards.word(numbers[4], "consignee") == "Склад", "loaded again: nothing says it is empty");
    cards.unloaded(numbers[4]);

    const auto text = cards.text("Test_RTS");
    CarCards back(4);
    std::string error;
    check(back.read(text, error) && error.empty() && back.cards() == cards.cards(), "the index there and back: " + error);
    check(back.text("Test_RTS") == text, "and the same text again");
    check(text.find("state: \"loaded\"") != std::string::npos || text.find("\"state\": \"loaded\"") != std::string::npos, "loaded, in so many words");
    cards.ran(numbers[3], 500.0);
    check(cards.text("Test_RTS") != text, "a change gets into the text");

    // The same numbers go on with it: no new one is among them.
    bool fresh = true;
    for (int i = 0; i < 200; ++i) fresh = fresh && !cards.find(back.number(0, car, "gondola", "x", {}));
    check(fresh, "a car made after the restart has a number of its own");

    // Damaged: cut off in the middle, all whole lines are taken; not a file of ours: nothing.
    CarCards cut(5);
    check(!cut.read(std::string_view(text).substr(0, text.size() / 2), error) && !error.empty() && cut.cards().size() >= 10 && cut.cards().size() < 20, "cut off: " + std::to_string(cut.cards().size()) + " cars of it");
    for (const auto& [number, card] : cut.cards()) check(back.find(number) && back.cards().at(number) == card, "what is taken is as it was");
    CarCards none(6);
    for (const char* bad : {"", "{", "[]", "{ version: 1 }", "\xff\xfe\x01", "{ cars: [] }"}) check(!none.read(bad, error) && none.cards().empty(), std::string("damaged: ") + bad);
    check(!none.read("{ cars: { \"1\": {}, \"61234567\": { file: \"a\", km: -5 }, \"61234568\": 3 } }", error) && none.cards().size() == 1 && none.find(61234567)->metres == 0.0,
          "one wrong line: the others are taken");
    check(CarCards(7).read("{ version: 1, cars: {} }", error), "an empty one is whole");
}

void test_placement() {
    net::Placement p{.route = "Test_RTS"};
    for (int t = 0; t < 2; ++t) {
        p.trains.push_back({.number = 2001u + static_cast<std::uint32_t>(t), .node = 5, .offset = 10.0});
        for (int i = 0; i < 3; ++i) p.trains.back().cars.push_back({.file = u"a\\car.wag", .id = static_cast<std::uint64_t>(t * 3 + i + 1)});
    }
    std::string error;
    const auto old = net::write_placement(p); // as a program of 0.82.1 or older wrote it
    check(old.find("number ") == std::string::npos, "no numbers: none written");
    const auto read = net::parse_placement(old, error);
    check(error.empty() && read.trains.size() == 2 && read.trains[0].cars[1].wagon == 0, "an old placement: no numbers");

    const auto with = net::number_cars(old, {{61234567, 0, 6254684}, {0, 21234567}});
    const auto again = net::parse_placement(with, error);
    check(error.empty() && again.trains.size() == 2 && again.trains[0].cars[0].wagon == 61234567 && again.trains[0].cars[1].wagon == 0 && again.trains[0].cars[2].wagon == 6254684 &&
              again.trains[1].cars[0].wagon == 0 && again.trains[1].cars[1].wagon == 21234567,
          "the numbers written into it");
    std::string without;
    for (std::size_t at = 0; at < with.size();) {
        const auto end = with.find('\n', at);
        const auto line = with.substr(at, end == std::string::npos ? std::string::npos : end + 1 - at);
        if (!line.starts_with("number ")) without += line;
        at += line.size();
    }
    check(without == old, "and nothing else in it is touched");
    check(net::write_placement(again) == with, "the numbers there and back");
    check(net::place_of(again.trains[0]).cars[2].wagon == 6254684, "put on the track they go with the cars");
    const auto other = net::parse_placement(net::number_cars(with, {{71234567}}), error);
    check(error.empty() && other.trains[0].cars[0].wagon == 71234567 && other.trains[0].cars[2].wagon == 6254684 && other.trains[1].cars[1].wagon == 21234567, "another number instead of one");
    check(net::number_cars("no placement", {{1}}) == "no placement", "what is no placement is left alone");
}

void test_stations() {
    std::vector<std::string> notes;
    const auto file = sg::parse_station_codes("{ codes: { \"Берёзово\": \"523108\", \"Х\": 12, \"Ы\": \"12a4\" }, own: { \"Сосновка\": \"1001\", \"Кедровая\": \"1001\", \"Берёзово\": \"1002\" } }", &notes);
    check(file.codes.size() == 1 && file.own.size() == 2 && notes.size() == 3, "what is no code and what is another's is left out, and told");
    std::map<std::string, std::string> codes;
    sg::add_station_codes(codes, file);
    sg::make_station_codes(codes, {"Берёзово", "Сосновка", "Кедровая", "Липовая"});
    std::set<std::string> different;
    for (const auto& [station, code] : codes) different.insert(code);
    check(codes.size() == 4 && different.size() == 4, "every station has one, no two the same");
    std::size_t nine = 0;
    for (const auto& [station, code] : codes) nine += code.size() == 4 && code[0] == '9' ? 1 : 0;
    check(different.contains("523108") && different.contains("1001") && nine == 2, "the railway's first, openRTS's then, made up ones last");
    auto same = codes;
    std::map<std::string, std::string> other_way;
    sg::add_station_codes(other_way, file);
    sg::make_station_codes(other_way, {"Липовая", "Кедровая", "Сосновка", "Берёзово"});
    check(other_way == same, "the same ones in every session, whatever order the stations come in");
    std::vector<std::string> many;
    for (int i = 0; i < 900; ++i) many.push_back("Станция " + std::to_string(i));
    std::map<std::string, std::string> crowd;
    sg::make_station_codes(crowd, many);
    different.clear();
    for (const auto& [station, code] : crowd) different.insert(code);
    check(crowd.size() == 900 && different.size() == 900, "nine hundred stations: no two the same");

    // openRTS's own directory: whole, and no code twice over all its maps.
    std::set<std::string> all;
    std::size_t maps = 0, stations = 0;
    for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(OPENRTS_SOURCE_DIR) / "packs" / "signalling" / "stations")) {
        std::ifstream in(entry.path(), std::ios::binary);
        notes.clear();
        const auto own = sg::parse_station_codes(std::string(std::istreambuf_iterator<char>(in), {}), &notes);
        check(notes.empty() && !own.own.empty(), "a map's file is whole: " + (notes.empty() ? std::string("no stations") : notes.front()));
        ++maps;
        for (const auto& [station, code] : own.own) {
            ++stations;
            check(code.size() == 4 && code[0] != '9' && all.insert(code).second, "four figures, its own: " + code);
        }
    }
    check(maps > 0 && all.size() == stations, "the directory");
}

} // namespace

int main() {
    test_numbers();
    test_made();
    test_kept();
    test_index();
    test_placement();
    test_stations();
    if (failures == 0) std::puts("car cards: all checks passed");
    return failures == 0 ? 0 : 1;
}
