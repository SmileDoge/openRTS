// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The works (docs/cargo.md, "Works"): the file, the works set up on a
// made-up station, what comes off a car and onto it, the work itself, the
// open stores beside them, a game told of it all. With an installation:
// openRTS's groups of its cargo objects.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <openrts/assets/route_pickups.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/industry/destinations.hpp>
#include <openrts/industry/load.hpp>
#include <openrts/industry/works.hpp>
#include <openrts/simulation/cargo.hpp>
#include <openrts/simulation/track_network.hpp>

#include "industry_station.hpp"

namespace {

using namespace openrts;
using namespace openrts::industry_station;
using industry::StoreLoad;
using industry::WorksPlan;
using industry::WorksStocks;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

[[nodiscard]] bool near_to(const double a, const double b, const double within = 0.01) { return std::abs(a - b) <= within; }

// Logs and lumber in two models each.
[[nodiscard]] std::vector<formats::CargoObject> objects() {
    std::vector<formats::CargoObject> out;
    for (const auto& [id, name] : std::vector<std::pair<std::string, std::string>>{{"Wood1", "Лес 1"}, {"Wood2", "Лес 2"}, {"Boards1", "Доски"}, {"Boards2", "Брус"}}) {
        formats::CargoObject o;
        o.id = id;
        o.name = name;
        o.mass = 30000.0f;
        o.loading = formats::cargo_container;
        out.push_back(o);
    }
    return out;
}

const std::string sawmill = R"json({
  cargoes: {
    logs: { name: "Лес круглый", cargoes: ["wood1", "wood2", "wood9"] },
    lumber: { name: "Пиломатериалы", cargoes: ["boards1", "boards2"] },
  },
  works: {
    "Лесозавод": {
      places: ["Порт п.5 (конт. терминал)", "Завод п.1 (выгр. угля)"],
      recipes: [{ takes: { logs: 300 }, gives: { lumber: 240, coal: 60 } }], // five cars: an hour and a quarter
      stock: { lumber: 30 },
    },
  },
})json";

[[nodiscard]] industry::RouteIndustries route(const simulation::TrackNetwork& network) {
    industry::RouteIndustries out;
    out.objects = objects();
    out.industries = quarry_yard().build(network, out.objects);
    return out;
}

void test_file() {
    std::string error;
    const auto plan = industry::parse_works(sawmill, &error);
    check(plan.has_value(), "the sawmill's file: " + error);
    if (!plan) return;
    check(plan->groups.size() == 2 && plan->works.size() == 1 && plan->works[0].places.size() == 2 && plan->works[0].recipes.size() == 1, "all of it read");
    check(near_to(plan->works[0].recipes[0].seconds, 75.0 * 60.0), "no time said: a car of 60 t in a quarter of an hour");
    check(near_to(plan->works[0].recipes[0].takes[0].mass, 300000.0) && near_to(plan->works[0].stock[0].mass, 30000.0), "tonnes");
    const auto again = industry::parse_works(industry::write_works(*plan), &error);
    check(again && industry::write_works(*again) == industry::write_works(*plan) && again->works[0].name == "Лесозавод" && again->groups[0].cargoes.size() == 3,
          "written and read again: " + industry::write_works(*plan));
    for (const char* wrong : {"[]", "{ work: {} }", "{ works: { a: {} } }", "{ works: { a: { places: ['x'], recipes: [{}] } } }",
                              "{ works: { a: { places: ['x'], recipes: [{ takes: { coal: -1 } }] } } }", "{ works: { a: { places: ['x'], recipes: [{ takes: { coal: 0 } }] } } }",
                              "{ works: { a: { places: 'x', recipes: [{ takes: { coal: 1 } }] } } }", "{ works: { a: { places: ['x'], recipes: [{ takes: { coal: 1 }, minutes: 0 }] } } }",
                              "{ works: { a: { places: ['x'], recipes: [{ takes: { coal: 1 } }], colour: 1 } } }", "{ cargoes: { a: { cargoes: [] } } }"}) {
        error.clear();
        check(!industry::parse_works(wrong, &error) && !error.empty(), std::string("refused with a reason: ") + wrong);
    }
}

void test_set_up(const industry::RouteIndustries& r) {
    const auto plan = industry::parse_works(sawmill);
    std::vector<std::string> problems;
    const auto works = industry::set_up_works(*plan, r, &problems);
    check(works.size() == 1 && problems.empty(), "the sawmill stands: " + (problems.empty() ? std::string() : problems[0]));
    if (works.empty()) return;
    const auto& w = works[0];
    check(w.pickups.size() == 2 && w.cargoes.size() == 3, "its crane and trestle, three cargoes");
    check(w.cargoes[0].loads == std::vector<std::string>{"wood1", "wood2"} && w.cargoes[0].name == "Лес круглый" && w.cargoes[0].taken && !w.cargoes[0].made,
          "the logs the game has");
    check(w.cargoes[1].made && near_to(w.cargoes[1].mass, 30000.0) && w.cargoes[2].name.empty() && w.cargoes[2].loads == std::vector<std::string>{"coal"}, "lumber to begin with; a kind's own name");

    const auto refused = [&](const char* text, const char* word) {
        problems.clear();
        const auto bad = industry::parse_works(text);
        const bool none = bad && industry::set_up_works(*bad, r, &problems).empty();
        check(none && problems.size() == 1 && problems[0].find(word) != std::string::npos, std::string("left out, and why: ") + (problems.empty() ? "" : problems[0]));
    };
    refused("{ works: { A: { places: ['Нигде п.1'], recipes: [{ takes: { coal: 1 } }] } } }", "Нигде п.1");
    refused("{ works: { A: { places: ['Завод п.1 (выгр. угля)'], recipes: [{ takes: { unobtainium: 1 } }] } } }", "unobtainium");
    problems.clear();
    const auto two = industry::parse_works("{ works: { A: { places: ['завод П.1 (выгр. угля)'], recipes: [{ takes: { coal: 1 } }] }, B: { places: ['Завод п.1 (выгр. угля)'], recipes: [{ takes: { coal: 1 } }] } } }");
    check(industry::set_up_works(*two, r, &problems).size() == 1 && problems.size() == 1, "a place in any case; not of two works");
}

void test_stocks(const industry::RouteIndustries& r) {
    WorksStocks stocks(industry::set_up_works(*industry::parse_works(sawmill), r));
    const auto mass = [&](const std::size_t c) { return stocks.works()[0].cargoes[c].mass; };
    const auto crane = stocks.at(0, 0, 5), trestle = stocks.at(0, 0, 4);
    check(crane == 0u && trestle == 0u && !stocks.at(0, 0, 1) && !stocks.at(1, 0, 5), "by its pickups");
    check(stocks.cargo(0, "WOOD2") == 0u && stocks.cargo(0, "coal") == 2u && !stocks.cargo(0, "gravel") && stocks.cargo(0, "unnamed") == 0u, "what a load is there");

    // Nothing brought: nothing made, what there was stays.
    stocks.run(3600.0);
    check(mass(0) == 0.0 && near_to(mass(1), 30000.0) && stocks.works()[0].recipes[0].pace == 0.0, "no logs: it waits");
    // Five cars of logs.
    const std::vector<StoreLoad> empty, logs{{.cargo = "Wood1", .mass = 60000.0}}, lumber{{.cargo = "Boards2", .mass = 60000.0}}, unnamed{{.cargo = "unnamed", .mass = 60000.0}};
    for (int k = 0; k < 4; ++k) check(stocks.worked(0, logs, empty), "a car of logs unloaded");
    check(stocks.worked(0, unnamed, empty) && near_to(mass(0), 300000.0), "a loaded file's own cargo is its raw material");
    check(!stocks.worked(0, std::vector<StoreLoad>{{.cargo = "gravel", .mass = 60000.0}}, empty), "gravel is nothing to it");
    for (int k = 0; k < 900; ++k) stocks.run(1.0);
    check(near_to(mass(0), 240000.0, 1.0) && near_to(mass(1), 78000.0, 1.0) && near_to(mass(2), 12000.0, 1.0) && stocks.works()[0].recipes[0].pace > 0.99,
          "a quarter of an hour: a car's worth");
    stocks.run(1.0e6);
    check(mass(0) == 0.0 && near_to(mass(1), 270000.0, 1.0) && near_to(mass(2), 60000.0, 1.0), "all of it: four cars of lumber, one of the rest, no more");
    // Lumber taken: never less than nothing.
    check(stocks.worked(0, empty, lumber) && near_to(mass(1), 210000.0, 1.0), "a car of lumber gone");
    for (int k = 0; k < 9; ++k) (void)stocks.worked(0, empty, lumber);
    check(mass(1) == 0.0, "never less than nothing");
    // A frame's pouring is counted.
    (void)stocks.worked(0, std::vector<StoreLoad>{{.cargo = "coal", .mass = 100.2}}, std::vector<StoreLoad>{{.cargo = "coal", .mass = 100.0}});
    check(near_to(mass(2), 60000.2, 0.05), "200 grams too");

    // By the car's place, for an older game: the port's crane stands at z 2200.
    check(stocks.worked_near(3.0, 2260.0, logs, empty) && near_to(mass(0), 60000.0) && !stocks.worked_near(3.0, 800.0, logs, empty), "near its pickup; far from any");

    // Kept, and told to a game.
    WorksStocks again(industry::set_up_works(*industry::parse_works(sawmill), r));
    std::string error;
    check(again.read(stocks.text(), error) && near_to(again.works()[0].cargoes[0].mass, 60000.0) && again.works()[0].cargoes[1].mass == 0.0, "kept and read: " + stocks.text());
    check(!again.read("not one", error) && near_to(again.works()[0].cargoes[0].mass, 60000.0), "a spoilt file changes nothing");
    check(core::json5::parse(stocks.whole()).ok(), "told as JSON");
    auto told = WorksStocks::from_whole(stocks.whole());
    check(told && told->works().size() == 1 && told->at(0, 0, 5) == 0u && told->cargo(0, "wood2") == 0u && near_to(told->works()[0].cargoes[0].mass, 60000.0)
              && told->works()[0].cargoes[0].taken && told->works()[0].cargoes[1].made && told->works()[0].recipes[0].gives.size() == 2
              && near_to(told->works()[0].recipes[0].seconds, 4500.0),
          "a game has the same works");
    check(told && told->whole() == stocks.whole(), "word for word");
    for (const char* wrong : {"", "{}", "[1]", "[{\"name\":\"a\"}]", "[{\"name\":\"a\",\"pickups\":[[1,2]],\"cargoes\":[],\"recipes\":[]}]",
                              "[{\"name\":\"a\",\"pickups\":[],\"cargoes\":[],\"recipes\":[{\"takes\":{\"x\":1},\"gives\":{},\"seconds\":1}]}]"})
        check(!WorksStocks::from_whole(wrong), std::string("not read: ") + wrong);
}

// Nothing that is none of its cargoes at a works' places (a tester,
// 2026-12-30), and where the cars go by that.
void test_only_its_own(const industry::RouteIndustries& r) {
    using industry::Action;
    using industry::Fit;
    const auto base = std::make_shared<const industry::RouteIndustries>(r);
    const auto mill = industry::set_up_works(*industry::parse_works(sawmill), r);
    const WorksStocks stocks(mill);
    check(!stocks.refuses(0, "wood1") && !stocks.refuses(0, "Boards2") && stocks.refuses(0, "gravel") && !stocks.refuses(0, "unnamed") && !stocks.refuses(1, "gravel"),
          "its raw material and products; no gravel; what nobody named may be its");
    check(industry::with_works(base, {}) == base, "a route without works: as it was");
    const auto with = industry::with_works(base, mill);
    const auto port = *r.industries.find("Порт п.5 (конт. терминал)"), plant = *r.industries.find("Завод п.1 (выгр. угля)"), station = *r.industries.find("Станция п.2 (выгр. щебня)");
    const auto model = [](const std::string& id) {
        return industry::CarSpec{.loading = formats::cargo_container, .loads = {{.object = id, .loading = formats::cargo_container}}};
    };
    const auto poured = [&](const char* id) {
        const auto* kind = r.kinds.find(std::string_view(id));
        return industry::CarSpec{.loading = kind->loading, .loads = {{.kind = kind->code, .loading = kind->loading}}};
    };
    const auto suits = [&](const industry::RouteIndustries& in, const std::size_t place, const industry::CarSpec& car, const Action action) { return in.industries.suits(place, car, action); };
    check(suits(*with, port, model("wood1"), Action::unload) == Fit::sure && suits(*with, port, model("boards1"), Action::unload) == Fit::other
              && !suits(*with, port, model("steel"), Action::unload) && suits(*base, port, model("steel"), Action::unload),
          "its crane: logs, its own lumber by hand, no steel");
    check(suits(*with, plant, poured("coal"), Action::unload) == Fit::other && !suits(*with, plant, poured("gravel"), Action::unload)
              && suits(*base, plant, poured("gravel"), Action::unload) == Fit::other,
          "its trestle: coal is what it makes, gravel nothing to it");
    check(suits(*with, station, poured("gravel"), Action::unload) == suits(*base, station, poured("gravel"), Action::unload), "another place: as before");
    check(suits(*with, port, industry::CarSpec{.loading = formats::cargo_container}, Action::load) == Fit::sure
              && !suits(*with, port, industry::CarSpec{.loading = formats::cargo_fridge}, Action::load),
          "empty cars: for its lumber only");
    check(industry::with_works(with, {})->industries.all()[port].at_works == std::nullopt, "the works taken away");

    // A track labelled for loading logs, and a sawmill there: they are brought to its crane.
    {
        const auto network = industry_station::station();
        Yard yard;
        yard.track("Лес п.1 (погр. леса)", 4, 100, 300);
        yard.pickup(12, {4}, 200);
        auto forest = std::make_shared<industry::RouteIndustries>();
        forest->objects = objects();
        forest->industries = yard.build(*network, forest->objects);
        const auto there = industry::parse_works("{ cargoes: { logs: { cargoes: ['wood1'] }, lumber: { cargoes: ['boards1'] } },"
                                                 " works: { M: { places: ['Лес п.1 (погр. леса)'], recipes: [{ takes: { logs: 60 }, gives: { lumber: 60 } }] } } }");
        const auto at = industry::with_works(forest, industry::set_up_works(*there, *forest));
        const industry::CarSpec empty{.loading = formats::cargo_container};
        check(!suits(*forest, 0, model("wood1"), Action::unload) && suits(*forest, 0, empty, Action::load) == Fit::sure, "its label: loaded there, not unloaded");
        check(suits(*at, 0, model("wood1"), Action::unload) == Fit::sure && suits(*at, 0, empty, Action::load) == Fit::sure && !suits(*at, 0, model("steel"), Action::unload),
              "a sawmill's: logs come, lumber goes");
    }

    // A car of coal on its way when a works that burns gravel comes there.
    const auto type = gondola_type();
    simulation::CarCargo cargo(&type, {3.2f, 4.0f, 14.0f});
    cargo.move_bulk(*r.kinds.find(std::string_view("coal")), 10.0f, 1);
    industry::Destinations cars(base);
    const std::vector<industry::Destinations::Car> train{{.id = 7, .cargo = &cargo, .place = industry::TrackPlace{1, 50.0}}};
    cars.look(train);
    check(cars.find(7) && cars.find(7)->industry == "Завод п.1 (выгр. угля)", "coal goes to the plant");
    const auto kiln = industry::set_up_works(*industry::parse_works("{ works: { K: { places: ['Завод п.1 (выгр. угля)'], recipes: [{ takes: { gravel: 60 } }] } } }"), r);
    cars.set_works(kiln);
    cars.look(train);
    check(!cars.find(7) && !cars.send(train[0], plant, Action::unload), "not there any more, by hand neither: " + cars.line(7));
    cars.set_works({});
    cars.look(train);
    check(cars.find(7) && cars.find(7)->industry == "Завод п.1 (выгр. угля)", "the works gone: there again");
}

// A quarry makes of nothing, a power station burns.
void test_ends(const industry::RouteIndustries& r) {
    WorksStocks stocks(industry::set_up_works(*industry::parse_works("{ works: { Q: { places: ['Карьер п.3 (погр. щебня)'], recipes: [{ gives: { gravel: 60 }, minutes: 10 }] },"
                                                                     " P: { places: ['Завод п.1 (выгр. угля)'], recipes: [{ takes: { coal: 60 }, minutes: 10 }], stock: { coal: 60 } } } }"), r));
    check(stocks.works().size() == 2, "two of them");
    if (stocks.works().size() != 2) return;
    stocks.run(300.0);
    check(near_to(stocks.works()[0].cargoes[0].mass, 30000.0) && near_to(stocks.works()[1].cargoes[0].mass, 30000.0), "half of it in half the time");
}

void test_stores(const industry::RouteIndustries& r) {
    WorksStocks works(industry::set_up_works(*industry::parse_works(sawmill), r));
    const auto store = [](const std::string& cargo, const double z, const std::uint32_t uid) {
        industry::Store s;
        s.place = {.tile_x = 0, .tile_z = 0, .uid = uid, .width = 20.0f, .length = 20.0f, .cargo = cargo};
        s.place.position = {.tile_x = 0, .tile_z = 0, .x = 20.0, .y = 0.0, .z = z};
        s.cargo = cargo;
        s.capacity = 100000.0;
        return s;
    };
    auto boards = store("boards1", 2250.0, 1), more = store("boards2", 2150.0, 2);
    boards.objects = {"boards1"};
    more.objects = {"boards2"};
    industry::StoreStocks stores(std::make_shared<const std::vector<industry::Store>>(std::vector<industry::Store>{boards, more, store("gravel", 2200.0, 3), store("coal", 100.0, 4)}));
    const auto own = works.fill(stores);
    check(own == std::vector<bool>{true, true, false, false}, "the lumber's two are the sawmill's; gravel is not its cargo, that coal lies far off");
    check(near_to(stores.share(0), 0.15) && near_to(stores.share(1), 0.15) && near_to(stores.share(2), industry::StoreStocks::usual), "30 t in two of 100 t");
}

void test_installed(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto objects = formats::load_cargo_objects(vfs, core::VirtualPath::parse("ROUTES/Pavlovsk_RTS"));
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/GLOBAL/OPENRTS/INDUSTRY/cargoes.json5", std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::string error;
    const auto own = industry::parse_works(text, &error);
    check(own && own->groups.size() >= 5 && own->works.empty(), "openRTS's groups: " + error);
    if (!own) return;
    for (const auto& group : own->groups)
        for (const auto& cargo : group.cargoes)
            check(std::any_of(objects.begin(), objects.end(), [&](const auto& o) { return core::fold_case(o.id) == core::fold_case(cargo); }), group.id + ": the build has " + cargo);
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc > 1) {
        test_installed(core::utf8_path(argv[1]));
    } else {
        test_file();
        const auto network = station();
        const auto r = route(*network);
        test_set_up(r);
        test_stocks(r);
        test_only_its_own(r);
        test_ends(r);
        test_stores(r);
    }
    if (failures == 0) std::cout << "works: ok\n";
    return failures == 0 ? 0 : 1;
}
