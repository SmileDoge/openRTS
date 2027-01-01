// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// What a dispatcher's console is told of a train's cars and locomotives
// (server/train_sheets.hpp, signalling/train_papers.hpp): what is read off the
// cars' files, what a dispatcher writes over it, the locomotives' runs, and
// the texts of it all there and back.

#include <openrts/net/wagon_number.hpp>
#include <openrts/server/train_sheets.hpp>

#include <cstdio>
#include <string>
#include <vector>

namespace {

using namespace openrts;
using server::TrainSheets;
namespace sg = signalling;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

formats::WagonDefinition freight(const float mass, const float pair_load = 0.0f, const float empty = 0.0f) {
    formats::WagonDefinition d;
    d.kind = formats::WagonKind::freight;
    d.mass = mass;
    d.pair_load = pair_load;
    d.empty_pair_mass = empty;
    return d;
}

formats::WagonDefinition engine(const std::string& name) {
    formats::WagonDefinition d;
    d.kind = formats::WagonKind::engine;
    d.mass = 92000.0f;
    d.display_name = name;
    d.engine.emplace();
    return d;
}

sg::GraphEvent at(const std::uint32_t train, const sg::GraphEvent::Kind kind, const int seconds) {
    sg::GraphEvent e;
    e.kind = kind;
    e.train = static_cast<sg::TrainId>(train);
    e.tick = static_cast<sg::Tick>(seconds) * sg::ticks_per_second;
    return e;
}

void test_names() {
    const auto car = freight(24000.0f);
    check(server::car_kind(&car, "rzFr_Tanker-0007e") == "tanker" && server::car_kind(&car, "RZFR_GONDOLA_60-12") == "gondola" && server::car_kind(&car, "x_Isothermic") == "isothermic",
          "a freight car's kind is the word its name carries");
    check(server::car_kind(&car, "bulldozer").empty() && server::car_kind(nullptr, "gondola").empty(), "no word, no car: not known");
    // Neither: the car's model, then its number, as the railways count them.
    check(server::car_kind(&car, "x_13-401_t72") == "flatcar" && server::car_kind(&car, "x-15-1548e") == "tanker" && server::car_kind(&car, "12-119_1") == "gondola",
          "by the model's first figures");
    check(server::car_kind(&car, "x_14-9037").empty() && server::car_kind(&car, "x_113-401").empty() && server::car_kind(&car, "2-13-401").empty() && server::car_kind(&car, "x_13-40").empty() &&
              server::car_kind(&car, "x_13-40155").empty(),
          "figures that are no such model");
    check(server::car_kind(&car, "x_24000001") == "boxcar" && server::car_kind(&car, "x_57000001e") == "tanker" && server::car_kind(&car, "x_90000001").empty() && server::car_kind(&car, "x_51000001").empty(),
          "by the number's first figure, a private owner's by its second");
    check(server::car_kind(&car, "x_hopper_64000001") == "hopper", "the word goes first");
    const auto loco = engine("ЛОК-1");
    check(server::car_kind(&loco, "loco-tanker") == "locomotive", "a vehicle with an engine is a locomotive, whatever it is called");
    auto motor = engine("М-1");
    motor.passenger_train = true;
    check(server::car_kind(&motor, "em-1") == "motor", "a motor car of a passenger train");
    auto coach = freight(50000.0f);
    coach.kind = formats::WagonKind::passenger;
    check(server::car_kind(&coach, "mailcoach") == "passenger", "a coach");

    check(server::car_number("Gondola-12345678f", "") == "12345678" && server::car_number("g_1", "Вагон 87654321") == "87654321", "eight digits by themselves are the number");
    check(server::car_number("g-123456789", "2024-12-31 1234567").empty(), "nine digits, a date, seven: none");
    check(server::dangerous_cargo("oil") && server::dangerous_cargo("gasoline") && !server::dangerous_cargo("coal") && !server::dangerous_cargo("chemical"),
          "oil products are dangerous for certain; what chemicals may be is not said");
    check(server::dangerous_cargo("KEROSENE") && server::dangerous_cargo("METHANOL") && server::dangerous_cargo("AMMONIA") && !server::dangerous_cargo("MILK")
              && !server::dangerous_cargo("ASH"),
          "openRTS's own kinds, as their file writes them");
}

void test_cars() {
    const auto loco = engine("ЛОК-1");
    const auto empty = freight(24000.0f, 68000.0f);         // the empty one of a pair
    const auto full = freight(92000.0f, 0.0f, 24000.0f);    // the loaded one
    const auto alone = freight(60000.0f);                   // neither
    std::vector<TrainSheets::Car> cars{
        {.id = 1, .definition = &loco, .file = "loco-1"},
        {.id = 2, .definition = &empty, .file = "Tanker-0007e"},
        {.id = 3, .definition = &empty, .file = "Tanker-0007e", .loads = {{"oil", "Нефть", 30000.0}, {"oil", "Нефть", 5000.0}}, .destination = "Завод", .tracks = "4", .action = 2},
        {.id = 4, .definition = &full, .file = "Gondola-0007f"},
        {.id = 5, .definition = &alone, .file = "Flatcar-9"},
    };
    TrainSheets sheets;
    sheets.look(7, "2001", {1}, 0.0);
    auto c = sheets.cars(7, cars);
    check(c.cars.size() == 5, "a row a car");
    if (c.cars.size() != 5) return;
    check(c.cars[0].traction && c.cars[0].kind == "locomotive" && c.cars[0].tare_kg == 92000 && c.cars[0].load_kg == -1, "a locomotive has a weight and no load");
    check(c.cars[1].tare_kg == 24000 && c.cars[1].load_kg == 0 && c.cars[1].cargo.empty(), "an empty one of a pair");
    check(c.cars[2].tare_kg == 24000 && c.cars[2].load_kg == 35000 && c.cars[2].cargo == "Нефть" && c.cars[2].dangerous, "what was loaded into it, and that it is dangerous");
    check(c.cars[2].destination == "Завод" && c.cars[2].action == 2 && c.cars[2].tracks == "4", "where it goes to be unloaded");
    check(c.cars[3].tare_kg == 24000 && c.cars[3].load_kg == 68000 && c.cars[3].cargo.empty() && !c.cars[3].dangerous, "a loaded one of a pair: how much, not what");
    check(c.cars[4].tare_kg == -1 && c.cars[4].load_kg == -1, "a car of no pair with no load told: neither is known");
    check(c.cars[4].whole_kg == 60000 && sg::gross_kg(c.cars[4]) == 60000, "... but what it weighs whole is");
    check(sg::gross_kg(c.cars[2]) == 59000 && sg::gross_kg(c.cars[3]) == 92000 && sg::gross_kg(c.cars[0]) == 92000 && c.cars[2].whole_kg == -1, "the others with their cargo");
    {
        // No full one beside it, called empty: light it is, heavy nobody knows. A word that ends in e says nothing.
        const auto light = freight(23500.0f), heavy = freight(70000.0f);
        const auto r = sheets.cars(7, {{.id = 11, .definition = &light, .file = "tsrFr_Gondola-0035e"},
                                       {.id = 12, .definition = &heavy, .file = "tsrFr_Gondola-0105e"},
                                       {.id = 13, .definition = &light, .file = "flat_narrowgauge"}});
        check(r.cars.size() == 3 && r.cars[0].tare_kg == 23500 && r.cars[0].load_kg == 0, "a light car called empty is empty");
        check(r.cars.size() == 3 && r.cars[1].tare_kg == -1 && r.cars[1].load_kg == -1 && r.cars[1].whole_kg == 70000, "a heavy one called so: its weight alone");
        check(r.cars.size() == 3 && r.cars[2].load_kg == -1 && r.cars[2].whole_kg == 23500, "a name that ends in e and is no mark");
    }

    // The loaded one's own cargo as the game tells it: the file's, once.
    cars[3].loads = {{"unnamed", "", 68000.0, true}};
    c = sheets.cars(7, cars);
    check(c.cars[3].tare_kg == 24000 && c.cars[3].load_kg == 68000 && c.cars[3].cargo.empty(), "whole and not named: as its file says");
    cars[3].loads = {{"coal", "Уголь", 30000.0, true}};
    c = sheets.cars(7, cars);
    check(c.cars[3].load_kg == 30000 && c.cars[3].cargo == "Уголь", "a part of it out, named");
    cars[3].loads = {{"unnamed", "", 0.0, true}, {"gravel", "Щебень", 20000.0}};
    c = sheets.cars(7, cars);
    check(c.cars[3].tare_kg == 24000 && c.cars[3].load_kg == 20000 && c.cars[3].cargo == "Щебень", "out, another cargo in");
    cars[3].loads.clear();

    using What = sg::PapersAsk::What;
    check(sheets.write({.train = 7, .what = What::write_cars, .ids = {3, 4}, .field = sg::CarField::destination, .text = "Липовая"}, cars, 1.0).empty(), "a destination is written");
    check(sheets.write({.train = 7, .what = What::write_cars, .ids = {4}, .field = sg::CarField::cargo, .text = "Щебень"}, cars, 1.0).empty(), "and a cargo");
    check(sheets.write({.train = 7, .what = What::write_ends, .from = "Сосновка", .to = "Кедровая"}, cars, 1.0).empty(), "and where the train is from and to");
    check(!sheets.write({.train = 7, .what = What::write_cars, .ids = {99}, .text = "x"}, cars, 1.0).empty(), "not for a car that is not in it");
    check(!sheets.write({.train = 8, .what = What::write_ends, .from = "x"}, cars, 1.0).empty(), "nor for a train that is not there");
    c = sheets.cars(7, cars);
    check(c.cars[2].destination == "Липовая" && c.cars[2].action == 0 && c.cars[3].destination == "Липовая" && c.cars[3].cargo == "Щебень" && c.cars[1].destination.empty(),
          "what is written stands over the game's");
    check(c.from == "Сосновка" && c.to == "Кедровая" && c.number.empty(), "the train's ends");
    {
        // Its index by the operations and its ends are the same two stations: the later written stands.
        auto both = sheets;
        both.index(7, {});
        check(both.cars(7, cars).to == "Кедровая", "no operation changes nothing");
        const sg::TrainIndex first{.from = "Берёзово", .number = "45", .to = "Липовая"}, second{.from = "Берёзово", .number = "46", .to = "Сосновка"};
        both.index(7, first);
        auto now = both.cars(7, cars);
        check(now.from == "Берёзово" && now.to == "Липовая" && now.number == "45" && both.locos(7, {}).number == "45", "formed: its index");
        check(both.write({.train = 7, .what = What::write_ends, .from = "Берёзово", .to = "Кедровая"}, cars, 1.0).empty(), "another destination written after it");
        both.index(7, first);
        now = both.cars(7, cars);
        check(now.to == "Кедровая" && now.number == "45", "stands while the operations say the same");
        both.index(7, second);
        check(both.cars(7, cars).to == "Сосновка" && both.cars(7, cars).number == "46", "a change of the index after that takes its place");
        both.index(7, {});
        now = both.cars(7, cars);
        check(now.from.empty() && now.to.empty() && now.number.empty(), "the operation taken off, the index is gone with it");
        both.index(8, first);
        check(both.cars(8, cars).number.empty(), "nor is it kept for a train that is not there");
    }
    // In another train the cars keep it.
    sheets.look(9, "2003", {}, 2.0);
    check(sheets.cars(9, {cars[3]}).cars[0].destination == "Липовая", "it goes with the car");
    check(sheets.write({.train = 7, .what = What::write_cars, .ids = {3}, .field = sg::CarField::destination, .text = ""}, cars, 3.0).empty(), "taken off");
    c = sheets.cars(7, cars);
    check(c.cars[2].destination == "Завод" && c.cars[2].action == 2, "the game's is back");

    // The ЕТСНГ codes: of the game's kinds, and of what is written by one.
    check(c.cars[2].code == "201005" && c.cars[1].code.empty() && c.cars[3].code.empty(), "oil has its code; an empty car and the dispatcher's own words have none: " + c.cars[2].code);
    auto two = cars;
    two[2].loads = {{"coal", "Уголь", 1000.0}, {"ore", "Руда", 1000.0}, {"coal", "Уголь", 500.0}};
    check(sheets.cars(7, two).cars[2].cargo == "Уголь, Руда" && sheets.cars(7, two).cars[2].code == "161005, \xE2\x80\x94", "two cargoes, one of no code: " + sheets.cars(7, two).cars[2].code);
    two[2].loads = {{"ore", "Руда", 1000.0}};
    check(sheets.cars(7, two).cars[2].code.empty(), "none of its cargoes has a code");
    // A cargo object's own code, as its file gives it; one that is none is not shown.
    two[2].loads = {{.cargo = "oRTS_slate", .name = "Шифер волнистый", .mass_kg = 68500.0, .code = "255058"}};
    check(sheets.cars(7, two).cars[2].code == "255058" && sheets.cars(7, two).cars[2].cargo == "Шифер волнистый" && sheets.cars(7, two).cars[2].load_kg == 68500, "a cargo object's");
    two[2].loads = {{.cargo = "oRTS_slate", .name = "Шифер волнистый", .mass_kg = 1000.0, .code = "255059"}, {.cargo = "muka", .name = "мешки-мука", .mass_kg = 1000.0}};
    check(sheets.cars(7, two).cars[2].code.empty(), "no code: nothing in its place");
    two[2].loads = {{.cargo = "SCRAP", .name = "Стальной лом", .mass_kg = 34700.0}};
    check(sheets.cars(7, two).cars[2].code == "316054", "steel scrap by its kind");
    const auto written = [&](const std::string& text, const std::string& code) {
        sg::PapersAsk ask{.train = 7, .what = What::write_cars, .ids = {4}, .field = sg::CarField::cargo, .text = text, .code = code};
        server::name_by_code(ask);
        check(sheets.write(ask, cars, 3.0).empty(), "written: " + text + " " + code);
        const auto row = sheets.cars(7, cars).cars[3];
        return row.code + " " + row.cargo;
    };
    check(written("УГОЛЬ", "161005") == "161005 УГОЛЬ КАМЕННЫЙ", "by a code: under the classifier's name");
    check(written("11005", "") == "011005 ПШЕНИЦА" && written("281000", "") == "281000 ЦЕМЕНТ", "a code as words, of a console that knows none");
    check(written("Пшеница", "") == " Пшеница" && written("20", "") == " 20", "the dispatcher's own words have no code");
    // 999993 is no cargo of this edition, though its last figure is right.
    check(written("Нечто новое", "999993") == "999993 Нечто новое" && written("", "999993") == "999993 999993" && written("Слова", "161006") == " Слова",
          "a code of a newer edition keeps the console's words; what is no code is dropped");
    const auto long_one = written("", "433205");
    check(long_one.starts_with("433205 УДОБРЕНИЯ АММИАЧНО-НИТРАТНЫЕ") && sg::car_text(long_one.substr(7)) == long_one.substr(7), "of a long name its beginning: " + long_one);
    check(written("", "") == " ", "taken off with its code");
    sg::PapersAsk elsewhere{.train = 7, .what = What::write_cars, .ids = {4}, .field = sg::CarField::consignee, .text = "161005", .code = "161005"};
    server::name_by_code(elsewhere);
    check(elsewhere.text == "161005" && elsewhere.code.empty(), "a code is of a cargo alone");

    c = sheets.cars(7, cars);
    // Loaded or empty: neither the locomotive nor the passengers' cars, and one not known is neither.
    std::vector<sg::PaperCar> mixed(6);
    mixed[0].traction = true;
    mixed[1].load_kg = 60'000;
    mixed[2].load_kg = 1;
    mixed[3].load_kg = 0;
    mixed[5].kind = "passenger";
    check(sg::cars_load(mixed) == sg::CarsLoad{.loaded = 2, .empty = 1, .unknown = 1} && sg::cars_load({}) == sg::CarsLoad{}, "which cars are loaded");
    const auto was = server::papers_revision(c);
    check(was == server::papers_revision(sheets.cars(7, cars)) && was != 0, "nothing has changed: the same revision");
    check(sheets.write({.train = 7, .what = What::write_cars, .ids = {2}, .field = sg::CarField::note, .text = "в голову"}, cars, 3.0).empty(), "a note");
    check(was != server::papers_revision(sheets.cars(7, cars)), "changed: another one");
    // Those gone for long are forgotten.
    sheets.look(7, "2001", {1}, 2000.0);
    sheets.forget(2000.0);
    check(sheets.cars(7, cars).from == "Сосновка" && sheets.cars(9, cars).cars[1].note.empty(), "what is not on the track for long is forgotten");
}

void test_runs() {
    using K = sg::GraphEvent::Kind;
    TrainSheets sheets;
    sheets.look(7, "2001", {1, 2}, 10.0);
    sheets.event(at(7, K::appeared, 10), "Сосновка");
    sheets.event(at(7, K::departed, 300), "Сосновка");
    for (int i = 0; i < 100; ++i) sheets.ran(7, 100.0);
    sheets.event(at(7, K::passed, 700), "Берёзово");
    sheets.ran(7, 2500.0);
    sheets.event(at(7, K::arrived, 900), "Липовая");
    auto c = sheets.locos(7, {{1, "ЛОК-1"}, {2, "ЛОК-2"}});
    check(c.locos.size() == 2 && c.locos[0].metres == 12500 && c.locos[1].metres == 12500, "both locomotives have run it");
    check(c.locos[0].trips.size() == 1, "one trip");
    if (c.locos[0].trips.size() == 1) {
        const auto& t = c.locos[0].trips[0];
        check(t.number == "2001" && t.from == "Сосновка" && t.to == "Липовая" && t.start_s == 300 && t.end_s == 900 && t.metres == 12500, "from where, when it set out, to where, how far");
    }
    // The first goes to another train, the second runs on under a new number.
    sheets.look(8, "2002", {1}, 1000.0);
    sheets.look(7, "2004", {2}, 1000.0);
    c = sheets.locos(8, {{1, "ЛОК-1"}});
    check(c.locos[0].trips.size() == 1, "a trip not begun is not shown");
    sheets.event(at(8, K::departed, 1100), "Липовая");
    sheets.ran(8, 5000.0);
    sheets.event(at(8, K::arrived, 1500), "Берёзово");
    c = sheets.locos(8, {{1, "ЛОК-1"}});
    check(c.locos[0].metres == 17500 && c.locos[0].trips.size() == 2, "its mileage goes on, the trip is another");
    if (c.locos[0].trips.size() == 2) {
        const auto& t = c.locos[0].trips[1];
        check(t.number == "2002" && t.from == "Липовая" && t.to == "Берёзово" && t.start_s == 1100 && t.end_s == 1500 && t.metres == 5000, "from the station it stood at");
    }
    check(sheets.locos(7, {{2, "ЛОК-2"}}).locos[0].metres == 12500, "the other has not run it");
    // On from there: when it came stays, until it comes somewhere else.
    sheets.event(at(8, K::departed, 1550), "Берёзово");
    sheets.ran(8, 1000.0);
    c = sheets.locos(8, {{1, "ЛОК-1"}});
    check(c.locos[0].trips.back().to == "Берёзово" && c.locos[0].trips.back().end_s == 1500, "its last station and when it came there");
    // Under way from its first station: it has come nowhere yet; back there: it has.
    sheets.look(10, "3001", {6}, 0.0);
    sheets.event(at(10, K::arrived, 0), "Липовая");
    sheets.ran(10, 60.0);
    sheets.event(at(10, K::departed, 40), "Липовая");
    sheets.ran(10, 4000.0);
    c = sheets.locos(10, {{6, "ЛОК-6"}});
    check(c.locos[0].trips.size() == 1 && c.locos[0].trips[0].from == "Липовая" && c.locos[0].trips[0].start_s == 40 && c.locos[0].trips[0].to.empty(), "under way: from where, and nowhere yet");
    sheets.event(at(10, K::arrived, 500), "Липовая");
    c = sheets.locos(10, {{6, "ЛОК-6"}});
    check(c.locos[0].trips[0].to == "Липовая" && c.locos[0].trips[0].end_s == 500, "back where it began");
    check(sheets.write({.train = 8, .what = sg::PapersAsk::What::write_depot, .ids = {1}, .text = "ТЧ-1"}, {}, 1600.0).empty(), "its depot is written");
    check(!sheets.write({.train = 7, .what = sg::PapersAsk::What::write_depot, .ids = {1}, .text = "ТЧ-2"}, {}, 1600.0).empty(), "not through a train it is not in");
    check(sheets.locos(8, {{1, "ЛОК-1"}}).locos[0].depot == "ТЧ-1", "and stays with it");
    // Entered from beyond the line: where it is from is not known until its first station.
    sheets.look(9, "", {5}, 0.0);
    sheets.ran(9, 3000.0);
    c = sheets.locos(9, {{5, "ЛОК-5"}});
    check(c.locos[0].trips.size() == 1 && c.locos[0].trips[0].from.empty() && c.locos[0].trips[0].number.empty(), "no station yet: none said");
    sheets.event(at(9, K::passed, 200), "Сосновка");
    c = sheets.locos(9, {{5, "ЛОК-5"}});
    check(c.locos[0].trips[0].from.empty() && c.locos[0].trips[0].to == "Сосновка", "its first one: it has come to it");
    sheets.event(at(9, K::arrived, 600), "Берёзово");
    c = sheets.locos(9, {{5, "ЛОК-5"}});
    check(c.locos[0].trips[0].from == "Сосновка" && c.locos[0].trips[0].start_s == 200 && c.locos[0].trips[0].to == "Берёзово" && c.locos[0].trips[0].end_s == 600, "the next: from the first to it");
}

void test_texts() {
    using What = sg::PapersAsk::What;
    for (const auto what : {What::cars, What::locos, What::write_cars, What::write_ends, What::write_depot}) {
        const sg::PapersAsk ask{.train = 7, .what = what, .seen = 123, .ids = {5, 6}, .field = sg::CarField::oversize, .text = "Н 1200", .from = "А", .to = "Б \"В\"", .code = "011005"};
        sg::PapersAsk got;
        check(sg::papers_ask_from(sg::papers_ask_text(ask), got).empty() && got.train == 7 && got.what == what, "an ask there and back");
        if (!ask.writes()) check(got.seen == 123, "with what the console has seen");
        if (what == What::write_cars) check(got.ids == ask.ids && got.field == ask.field && got.text == ask.text && got.code == ask.code, "with what is to be written");
        if (what == What::write_ends) check(got.from == ask.from && got.to == ask.to, "with the train's ends");
        if (what == What::write_depot) check(got.ids == ask.ids && got.text == ask.text, "with the locomotive's depot");
    }
    sg::PapersAsk got;
    check(sg::papers_ask_from("{what: \"write_cars\", train: 7, ids: [1], field: \"cargo\", text: \"Уголь\", code: \"11005\"}", got).empty() && got.text == "Уголь" && got.code.empty() &&
              sg::papers_ask_from("{what: \"write_cars\", train: 7, ids: [1], field: \"cargo\", text: \"Уголь\"}", got).empty() && got.code.empty(),
          "no code, or something else in its place: the words alone");
    check(!sg::papers_ask_from("{", got).empty() && !sg::papers_ask_from("{what: \"timetable\", train: 7}", got).empty() &&
              !sg::papers_ask_from("{what: \"write_cars\", train: 7, ids: [1], field: \"colour\"}", got).empty(),
          "what is not one: an error");
    check(sg::car_text("  Берёзово\n(парк)\t ") == "Берёзово (парк)" && sg::car_text(" \n ").empty(), "words on one line");
    std::string long_one;
    for (int i = 0; i < 100; ++i) long_one += "Ё";
    check(sg::car_text(long_one).size() == sg::car_text_limit * 2, "cut to its length by whole characters");

    sg::TrainPapers c{.train = 7, .part = sg::TrainPapers::Part::cars, .revision = 42, .from = "А", .to = "Б"};
    c.cars = {{.id = 4000000000000ull, .number = "12345678", .name = "Цистерна", .kind = "tanker", .dangerous = true, .tare_kg = 24000, .load_kg = 35000, .cargo = "Нефть", .destination = "Завод",
               .tracks = "4", .action = 2, .consignee = "п", .oversize = "Н", .danger = "3", .note = "«к»", .code = "201005"},
              {.id = 2, .traction = true},
              {.id = 3, .destination = "Берёзово", .station_code = "523108"},
              {.id = 4, .name = "Полувагон", .whole_kg = 60000},
              {.id = 5, .number = "61234567", .km = 0},
              {.id = 6, .number = "61234568", .tare_kg = 24000, .load_kg = 0, .state = "empty", .km = 1204}};
    c.cards = true;
    sg::TrainPapers back;
    check(sg::papers_from(sg::papers_text(c), back).empty() && back.train == 7 && back.revision == 42 && back.from == "А" && back.to == "Б" && back.cars == c.cars && back.cards && !back.same,
          "the cars there and back");
    // What the programs before the codes read and write: fifteen things of a car.
    const auto text = sg::papers_text(c);
    const auto at = text.find("201005");
    check(at != std::string::npos && text.find("«к»") < at, "the code stands after what they read");
    check(sg::papers_from("{what: \"cars\", train: 7, revision: 1, cars: [[5, \"\", \"Вагон\", \"gondola\", 0, 1, 2, \"Уголь\", \"\", \"\", 0, \"\", \"\", \"\", \"\"]]}", back).empty() &&
              back.cars.size() == 1 && back.cars[0].cargo == "Уголь" && back.cars[0].code.empty(),
          "a server's that knows no codes");
    check(sg::papers_from("{what: \"cars\", train: 7, revision: 1, cars: [[5, \"\", \"Вагон\", \"gondola\", 0, 1, 2, \"Уголь\", \"\", \"\", 0, \"\", \"\", \"\", \"\", \"161005\"]]}", back).empty() &&
              back.cars.size() == 1 && back.cars[0].code == "161005" && back.cars[0].station_code.empty() && back.cars[0].km == -1 && !back.cards,
          "a server's that knows no stations' codes");
    sg::TrainPapers l{.train = 7, .part = sg::TrainPapers::Part::locos, .revision = 43};
    l.locos = {{.id = 1, .name = "ЛОК-1", .depot = "ТЧ-1", .metres = 5000000000ll, .trips = {{"2001", "А", "Б", 300, 900, 12500}}}};
    check(sg::papers_from(sg::papers_text(l), back).empty() && back.part == sg::TrainPapers::Part::locos && back.locos == l.locos, "the locomotives there and back");
    l.same = true;
    l.error = "нет";
    check(sg::papers_from(sg::papers_text(l), back).empty() && back.same && back.locos.empty() && back.revision == 43 && back.error == "нет", "nothing new: only that");
    check(!sg::papers_from("{what: \"write_cars\"}", back).empty() && !sg::papers_from("[]", back).empty(), "not one: an error");
}

// What is written of a wagon with its own number goes into its card: it is there when the train's sheets are made
// anew, as a server started again makes them.
void test_cards() {
    const auto heavy = freight(60000.0f), empty = freight(24000.0f, 68000.0f), loco = engine("ЛОК-1");
    server::CarCards cards(1);
    const auto one = cards.number(0, heavy, "gondola", "gondola-1", {}), two = cards.number(0, empty, "gondola", "gondola-2", {});
    const std::vector<TrainSheets::Car> cars{{.id = 1, .definition = &loco, .file = "l"},
                                             {.id = 2, .definition = &heavy, .file = "gondola-12345678", .wagon = one},
                                             {.id = 3, .definition = &empty, .file = "gondola-12345678", .wagon = two},
                                             {.id = 4, .definition = &heavy, .file = "gondola-12345678"}};
    using What = sg::PapersAsk::What;
    const auto write = [&](TrainSheets& sheets, std::vector<std::uint64_t> ids, const sg::CarField field, const std::string& text, const std::string& code = {}) {
        return sheets.write({.train = 7, .what = What::write_cars, .ids = std::move(ids), .field = field, .text = text, .code = code}, cars, 1.0);
    };
    TrainSheets sheets;
    sheets.set_cards(&cards);
    sheets.look(7, "2001", {1}, 0.0);
    check(write(sheets, {2, 3, 4}, sg::CarField::destination, "Берёзово").empty() && write(sheets, {2}, sg::CarField::cargo, "Щебень", "232463").empty() &&
              write(sheets, {2, 3}, sg::CarField::consignee, "Склад").empty(),
          "written for cars with a number and without");
    cards.ran(one, 12700.0);
    auto c = sheets.cars(7, cars);
    check(c.cards && c.cars.size() == 4 && c.cars[1].number == net::wagon_number_text(one) && c.cars[2].number == net::wagon_number_text(two) && c.cars[3].number == "12345678" &&
              c.cars[0].number.empty(),
          "a wagon's own number; the one its files draw where it has none");
    check(c.cars[1].km == 12 && c.cars[2].km == 0 && c.cars[3].km == -1 && c.cars[0].km == -1, "how far each has run");
    check(c.cars[3].destination == "Берёзово", "one with no number: kept in the session");

    // Loaded or empty: where the game does not know it.
    check(write(sheets, {1, 2}, sg::CarField::state, "empty").empty(), "empty, by the dispatcher's word");
    c = sheets.cars(7, cars);
    check(c.cars[1].state == "empty" && c.cars[1].load_kg == 0 && c.cars[1].tare_kg == 60000 && c.cars[1].whole_kg == -1 && c.cars[0].state.empty(), "it weighs its tare then");
    check(write(sheets, {2}, sg::CarField::state, "loaded").empty(), "loaded");
    c = sheets.cars(7, cars);
    check(c.cars[1].state == "loaded" && c.cars[1].load_kg == -1 && c.cars[1].whole_kg == 60000 && sg::cars_load(c.cars) == sg::CarsLoad{.loaded = 1, .empty = 1, .unknown = 1},
          "loaded with how much nobody knows");
    // Over what the game knows too (a dispatcher, 2027-01-01): of a loaded one it has as empty nobody knows how much.
    check(c.cars[2].load_kg == 0 && c.cars[2].tare_kg == 24000 && write(sheets, {3}, sg::CarField::state, "loaded").empty(), "loaded, which the game has as empty");
    c = sheets.cars(7, cars);
    check(c.cars[2].state == "loaded" && c.cars[2].load_kg == -1 && c.cars[2].tare_kg == 24000 && sg::cars_load(c.cars) == sg::CarsLoad{.loaded = 2, .empty = 0, .unknown = 1}, "it is a loaded one in the list");
    check(write(sheets, {3}, sg::CarField::state, "").empty(), "taken off");
    check(sheets.cars(7, cars).cars[2].load_kg == 0 && sheets.cars(7, cars).cars[2].state.empty(), "and it is as the game has it");
    {
        auto full = cars;
        full[2].loads.push_back({.cargo = "coal", .name = "Уголь", .mass_kg = 50000.0, .code = "161005"});
        check(sheets.cars(7, full).cars[2].load_kg == 50000 && sheets.cars(7, full).cars[2].cargo == "Уголь", "50 t of coal in it");
        check(sheets.write({.train = 7, .what = What::write_cars, .ids = {3}, .field = sg::CarField::state, .text = "empty"}, full, 1.0).empty(), "empty, which the game has as loaded");
        const auto row = sheets.cars(7, full).cars[2];
        check(row.state == "empty" && row.load_kg == 0 && row.tare_kg == 24000 && row.cargo.empty() && row.code.empty(), "no cargo in it, it weighs its tare");
        check(write(sheets, {3}, sg::CarField::state, "").empty(), "taken off again");
    }

    // Emptied by the game, a car whose weight does not say so.
    {
        auto after = cards;
        TrainSheets its;
        its.set_cards(&after);
        its.look(7, "2001", {1}, 0.0);
        after.unloaded(one);
        const auto row = its.cars(7, cars).cars[1];
        check(row.cargo.empty() && row.code.empty() && row.state == "empty" && row.load_kg == 0 && row.tare_kg == 60000 && row.whole_kg == -1 && row.destination == "Берёзово",
              "unloaded: the written cargo is gone, it is empty and its cargo weighs nothing");
    }

    // Another run of the server: the index from its file, the sheets new.
    server::CarCards later(2);
    std::string error;
    check(later.read(cards.text("Test_RTS"), error), "the index read again: " + error);
    TrainSheets anew;
    anew.set_cards(&later);
    anew.look(7, "2001", {1}, 0.0);
    c = anew.cars(7, cars);
    check(c.cars[1].destination == "Берёзово" && c.cars[1].cargo == "Щебень" && c.cars[1].code == "232463" && c.cars[1].consignee == "Склад" && c.cars[1].state == "loaded" && c.cars[1].km == 12 &&
              c.cars[2].destination == "Берёзово" && c.cars[3].destination.empty(),
          "everything written is there after the server's restart");
    check(write(anew, {2}, sg::CarField::destination, "").empty() && later.word(one, "destination").empty(), "taken off again");
}

} // namespace

int main() {
    test_names();
    test_cars();
    test_cards();
    test_runs();
    test_texts();
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("train sheets: all checks passed");
    return 0;
}
