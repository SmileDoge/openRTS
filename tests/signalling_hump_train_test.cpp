// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A train put before a hump for its ДСПГ and the yard cleared (server/hump_train.hpp): which cars and which shunter it
// is made of, from files made up here; with a game folder, on a real route that has a hump (Uspensk_RTS): every
// approach track, a mixed train and a named consist, occupied, cleared, a player's train left.
// "<folder> [<route>] list" prints the trains it makes there.

#include <openrts/core/core.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/hump_train.hpp>

#include "signalling_ground.hpp"
#include "test_temp.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <thread>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using sg::ix;
using Vehicle = server::ServerRoute::Vehicle;
using Summary = server::ServerRoute::ConsistSummary;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

// Files made up: three rakes, one of them with a locomotive, a passenger train, engines.
struct Stock {
    std::vector<Vehicle> vehicles{
        {.folder = "a", .name = "empty", .mass = 24.0f, .length = 14.0f},
        {.folder = "a", .name = "loaded", .mass = 92.0f, .length = 14.0f},
        {.folder = "b", .name = "coach", .passenger = true, .mass = 55.0f, .length = 25.0f},
        {.folder = "c", .name = "trolley", .mass = 3.0f, .length = 5.0f},
        {.folder = "e", .name = "main", .engine = true, .mass = 138.0f, .length = 17.0f, .kind = formats::EngineKind::diesel, .power = 2200000.0f, .force = 400000.0f, .top_speed = 33.0f},
        {.folder = "e", .name = "shunter", .engine = true, .mass = 120.0f, .length = 17.0f, .kind = formats::EngineKind::diesel, .power = 880000.0f, .force = 350000.0f, .top_speed = 27.0f},
        {.folder = "e", .name = "strong", .engine = true, .mass = 180.0f, .length = 20.0f, .kind = formats::EngineKind::diesel, .power = 1470000.0f, .force = 440000.0f, .top_speed = 27.0f},
        {.folder = "e", .name = "electric", .engine = true, .mass = 180.0f, .length = 20.0f, .kind = formats::EngineKind::electric, .power = 4000000.0f, .force = 440000.0f, .top_speed = 27.0f},
        {.folder = "e", .name = "car made an engine", .engine = true, .mass = 60.0f, .length = 12.0f, .kind = formats::EngineKind::diesel, .power = 50000.0f, .force = 200000.0f, .top_speed = 25.0f},
    };
    std::vector<Summary> consists{
        {.name = "empties", .path = "empties", .freight = true, .cars = {0, 0, 0, 0, 3}},
        {.name = "loads", .path = "loads", .freight = true, .cars = {5, 1, 1, 1, 1, 1, 1, 1}},
        {.name = "both", .path = "both", .freight = true, .cars = {0, 1, 0, 1, 0, 1}},
        {.name = "passengers", .path = "passengers", .passenger = true, .cars = {2, 2, 2}},
        {.name = "alone", .path = "alone", .locomotive = true, .cars = {5}},
    };
    server::FreightStock stock{.consists = &consists, .vehicles = &vehicles, .load = [this](const std::string& path) {
                                   formats::ConsistDefinition file;
                                   for (const auto& c : consists)
                                       if (c.path == path)
                                           for (const auto v : c.cars) file.entries.push_back({.engine = vehicles[v].engine, .name = vehicles[v].name, .folder = vehicles[v].folder});
                                   return file;
                               }};
};

void made_up() {
    Stock s;
    std::set<std::string> first;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const auto cars = server::mixed_cars(s.stock, 300.0, 30, seed);
        const auto count = [&](const char* name) { return std::count_if(cars.begin(), cars.end(), [&](const formats::ConsistEntry& e) { return e.name == name; }); };
        check(cars.size() >= 15 && cars.size() <= 21, "as many cars as 300 m take: " + std::to_string(cars.size()));
        check(count("empty") + count("loaded") == static_cast<std::ptrdiff_t>(cars.size()), "freight cars alone, no engine, no trolley, no coach");
        check(count("empty") > 0 && count("loaded") > 0, "loaded and empty ones");
        check(server::mixed_cars(s.stock, 300.0, 30, seed).size() == cars.size(), "the same seed, the same cars");
        std::string order;
        for (const auto& e : cars) order += e.name[0];
        first.insert(order);
        check(server::mixed_cars(s.stock, 5000.0, 30, seed).size() == 30, "no more than asked for");
    }
    check(first.size() > 5, "another seed, other cuts");
    check(server::mixed_cars(s.stock, 10.0, 30, 1).empty(), "no room, no cars");
    const auto name = [&](const double mass) { const auto* v = server::shunter_for(s.stock, mass, 1); return v ? v->name : std::string(); };
    check(name(1000.0) == "shunter", "a light train has the weakest shunter: " + name(1000.0));
    check(name(4000.0) == "strong", "a heavy one a stronger: " + name(4000.0));
    check(name(20000.0) == "strong", "one too heavy for any the strongest: " + name(20000.0));
    std::erase_if(s.vehicles, [](const Vehicle& v) { return v.name == "shunter" || v.name == "strong"; });
    check(name(1000.0) == "main", "no shunter installed: a main line diesel");
    std::erase_if(s.vehicles, [](const Vehicle& v) { return v.name == "main"; });
    check(name(1000.0).empty(), "no diesel: none");
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    made_up();
    if (argc < 2) {
        std::printf("a hump's train: %s\n", failures ? "FAILED" : "ok");
        return failures == 0 ? 0 : 1;
    }
    const std::string id = argc > 2 ? argv[2] : "Uspensk_RTS";
    openrts::tests::Ground g(argv[1], id, openrts::tests::test_temp_folder("openrts_signalling_hump_train_test"), {}, {"Успенская"});
    if (!g.ok() || g.in().humps.empty()) {
        std::printf("a hump's train on a route: %s is not installed or has no hump (%s), skipped\n", id.c_str(), g.error.c_str());
        return failures == 0 ? 0 : 1;
    }
    server::HumpTrains trains(*g.game, *g.route, *g.host);
    const auto& hump = g.in().humps.front();
    const auto& station = g.in().at(hump.station).name;
    g.step(1.0);
    const auto said = [&](std::vector<std::string> words) {
        words.insert(words.begin(), {"signalling", "hump"});
        return trains.command(words);
    };
    check(said({}).find(hump.approaches.front().track) != std::string::npos, "the humps are listed: " + said({}));
    check(g.game->trains().empty(), "no train yet");
    // Asked for while the consists are being read, it comes after they are.
    const bool early = g.route->consist_summaries() == nullptr;
    const auto first = said({"train", station, hump.approaches.front().track});
    for (int i = 0; i < 1200 && !g.route->consist_summaries(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    trains.step();
    check(g.game->trains().size() == 1, std::string(early ? "the train waited for the consists: " : "a train: ") + first);
    if (argc > 3) {
        std::set<std::string> seen;
        for (const auto& v : g.route->consist_vehicles())
            if (v.engine && !v.passenger && v.kind == formats::EngineKind::diesel && v.top_speed <= 28.0f)
                std::printf("%-40s %6.1f t %5.1f m %6.0f kW %5.0f kN %4.1f m/s\n", v.name.c_str(), v.mass, v.length, v.power / 1000.0f, v.force / 1000.0f, v.top_speed);
    }
    const auto stands_before = [&](const std::uint32_t train, const sg::Hump::Approach& a) {
        g.step(20.0);
        const auto& sections = g.st().sections;
        check(sections[ix(a.section)].occupancy != sg::Occupancy::free, "track " + a.track + " is occupied");
        for (const auto sec : a.sections) check(sections[ix(sec)].occupancy == sg::Occupancy::free, "nothing past the signal of track " + a.track);
        for (const auto& t : g.game->trains())
            if (t.id == train) {
                check(t.speed == 0.0f, "it stands before the closed signal");
                check(!t.engines.empty() && t.engines.back() && std::count(t.engines.begin(), t.engines.end(), true) == 1, "one locomotive, at its far end");
                check(t.kind == 2, "the server drives it");
            }
    };
    if (!g.game->trains().empty()) stands_before(g.game->trains().front().id, hump.approaches.front());
    check(said({"train", station, hump.approaches.front().track}).find("занят") != std::string::npos, "the track is occupied now");
    check(g.game->trains().size() == 1, "... and no second train there");
    check(said({"train", station, "no such"}).find(hump.approaches.front().track) != std::string::npos, "no such approach track: the ones there are");
    (void)said({"clear", station});
    g.step(0.5);
    check(g.game->trains().empty(), "the yard is clear");

    for (std::size_t a = 0; a < hump.approaches.size(); ++a)
        for (std::uint32_t seed = 1; seed <= (argc > 3 ? 12u : 2u); ++seed) {
            std::string text;
            const auto train = trains.put({.hump = 0, .approach = a, .consist = {}, .seed = seed}, text);
            check(train.has_value(), "a mixed train: " + text);
            if (argc > 3) std::printf("%s\n", text.c_str());
            if (!train) break;
            const auto all = g.game->trains();
            check(all.front().cars >= 10, "... of some length: " + text);
            if (seed == 1) stands_before(*train, hump.approaches[a]);
            (void)said({"clear", station}); // at once: before the interlocking has seen it, too
            check(g.game->trains().empty(), "cleared");
            g.step(0.5);
        }
    // A named consist gives its cars, its own locomotive not.
    const auto& all = *g.route->consist_summaries();
    const auto named = std::find_if(all.begin(), all.end(), [&](const Summary& c) {
        return c.freight && !c.passenger && !c.rake && !c.locomotive && !c.multiple_unit && c.cars.size() > 5 && c.length < 250.0;
    });
    if (named != all.end()) {
        std::string text;
        const auto train = trains.put({.hump = 0, .approach = 0, .consist = named->name, .seed = 1}, text);
        check(train.has_value(), named->name + ": " + text);
        if (train) stands_before(*train, hump.approaches.front());
        std::string error;
        check(g.game->set_kind(*train, 1, error), error);
        check(said({"clear", station}).find("игроков") != std::string::npos && g.game->trains().size() == 1, "a player's train is left");
    }
    std::string text;
    check(!trains.put({.hump = 0, .approach = hump.approaches.size() - 1, .consist = "no such consist", .seed = 1}, text) && !text.empty(), "no such consist: refused in words");
    std::printf("a hump's train on %s: %s\n", id.c_str(), failures ? "FAILED" : "ok");
    return failures == 0 ? 0 : 1;
}
