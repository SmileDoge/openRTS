// The route's own signals compared with the interlocking's (server/src/signalling_compare.cpp).
// Without the game's files: what counts as a difference. With them: the same traffic, shunting,
// cancels and turned stretches run twice on Kuban, with the comparison and without it. Every
// signal head and the interlocking's whole state are the same all the way, and the journal reads.
//
//   openrts_signalling_compare_test
//   openrts_signalling_compare_test <game folder>
//   openrts_signalling_compare_test <game folder> <route> <minutes> [<seed> [<trains> [off]]]
//       the exercise on a route, the journal kept in <the current folder>/signalling: for the statistics;
//       off: without the comparison, for the time it takes

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <vector>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/net/packages.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/game_server.hpp>
#include <openrts/server/server_route.hpp>
#include <openrts/server/signalling_compare.hpp>
#include <openrts/server/signalling_route_host.hpp>
#include <openrts/server/transport.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/sim/room.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/track_traveller.hpp>
#include <openrts/ui/text.hpp>

#include "test_temp.hpp"

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using server::Cause;
using server::Difference;
using server::MastLights;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void pictures() {
    using A = sg::Aspect;
    const auto diff = [](const A game, const A native) { return server::difference(server::lights_of(game), server::lights_of(native)); };
    check(diff(A::red, A::red) == Difference::none, "the same is no difference");
    check(diff(A::blue, A::red) == Difference::none, "a closed mast's red or blue is the mast's own");
    check(diff(A::red, A::off) == Difference::lamps, "a dark mast and a red one let nobody past");
    check(diff(A::green, A::red) == Difference::permission && diff(A::red, A::yellow) == Difference::permission, "open and closed");
    check(diff(A::white, A::red) == Difference::permission && diff(A::white, A::invitation) == Difference::permission, "the shunting white is not the invitation");
    check(diff(A::yellow, A::two_yellow) == Difference::speed && diff(A::two_yellow_flashing, A::green) == Difference::speed, "two yellows: a reduced speed past it");
    check(diff(A::yellow, A::green) == Difference::next && diff(A::yellow, A::yellow_flashing) == Difference::next && diff(A::two_yellow, A::two_yellow_flashing) == Difference::next,
          "the same speed, another word of the next signal");
    check(diff(A::yellow, A::yellow_white) == Difference::lamps, "the white beside the yellow is other lamps");
    // A head of the yellow and the green (an exit signal of a side track) is no two yellows.
    check(server::difference(MastLights{.yellow = 1, .green = 1}, server::lights_of(A::green)) == Difference::lamps, "the yellow and the green, the green");
    using C = simulation::LightColour;
    const std::vector<simulation::LitLight> lit{{.colour = C::yellow, .flashing = true}, {.colour = C::yellow}, {.colour = C::green, .stripe = true}};
    const auto l = server::lights_of(lit);
    check(l == MastLights{.yellow = 1, .stripe = 1, .yellow_flashing = 1}, "the lamps lit counted by colour, a stripe is no green lamp");
    check(server::lights_key(l) == "Y* Y stripe", "the journal's words: " + server::lights_key(l));
    check(server::joined(server::lights_of(A::yellow), server::lights_of(A::two_yellow)) == server::lights_of(A::two_yellow), "two heads of one mast light the same lenses");
}

struct Recorder final : server::Transport {
    void send(server::ConnectionId, net::Bytes) override {}
    void send_message(server::ConnectionId, std::uint32_t, net::Bytes) override {}
    void close(server::ConnectionId) override {}
};

[[nodiscard]] std::uint64_t mix(std::uint64_t h, const std::uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xBF58476D1CE4E5B9ull;
}

struct Result {
    bool ran = false;
    std::vector<std::string> marks; // the heads' and the interlocking's state, every 5 s
    std::string status, report;
    std::filesystem::path journal;
    server::SignallingCompare::Totals totals;
    std::size_t trains = 0, set = 0, shunting = 0, cancelled = 0, turned = 0, turns = 0, used = 0;
    double step_ms = 0.0, step_ms_max = 0.0, seconds = 0.0;
};

// The exercise: freight trains the server runs along the stretches, the automation letting them on,
// and dispatchers' work by a seed: train and shunting routes, their cancels, stretches turned.
Result exercise(const std::filesystem::path& root, const std::string& route_id, const std::filesystem::path& data, const bool compare,
                const double minutes, const std::uint32_t seed, const std::size_t trains) {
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
    auto host = server::SignallingRouteHost::start(game, network, &signals, route->route_database(), route_id, data, error, lines);
    check(host != nullptr, "the interlocking starts on " + route_id + ": " + error);
    if (!host) return result;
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
    while (now < until) {
        now += 0.05;
        game.tick(now);
        host->step(0.05);
        (void)game.take_log();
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
                (void)sim.submit(server_actor, sg::ChangeDirection{static_cast<sg::StretchId>(s), static_cast<std::uint8_t>(t)});
                ++result.turned;
            }
        }
        if (now >= next_mark) {
            next_mark += 5.0;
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

void print(const Result& r, const std::string& name) {
    std::cout << "signalling compare: " << name << ": trains " << r.trains << ", train routes asked " << r.set << ", shunting " << r.shunting << ", cancels "
              << r.cancelled << ", stretches asked to turn " << r.turned << "; routes trains ran over " << r.used << ", stretches turned " << r.turns << "; ran in " << r.seconds << " s; the host's step " << r.step_ms << " ms, the longest "
              << r.step_ms_max << " ms\n";
    // One number for every signal head and the interlocking's state all the way: two programs' runs of one seed are told apart by it.
    std::uint64_t h = 0;
    for (const auto& mark : r.marks)
        for (const unsigned char c : mark) h = mix(h, c);
    std::cout << "marks " << r.marks.size() << ": " << std::hex << h << std::dec << '\n';
    if (!r.status.empty()) std::cout << r.status << '\n' << r.report << '\n';
}

// The journal's lines: each is JSON; how many cases, how many ends.
std::pair<std::size_t, std::size_t> read_journal(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    std::string text;
    std::size_t cases = 0, ends = 0, bad = 0, number = 0, poor = 0, unruled = 0;
    while (std::getline(f, text)) {
        ++number;
        const auto read = core::json5::parse(text);
        if (!read.ok()) {
            ++bad;
            continue;
        }
        if (number == 1) {
            check(read.value->find("journal") && read.value->find("infra") && read.value->find("rules"), "the journal's first line says what it is");
            continue;
        }
        if (read.value->find("end")) {
            ++ends;
            continue;
        }
        ++cases;
        for (const char* key : {"case", "group", "time", "tick", "station", "signal", "kind", "difference", "cause", "game", "native", "sections"})
            if (!read.value->find(key)) ++poor;
        // The aspect the interlocking shows is told with the rule it is by.
        if (const auto* native = read.value->find("native"); !native || !native->find("rule") || native->find("rule")->string.find('.') == std::string::npos) ++unruled;
    }
    check(number > 1 && bad == 0, "the journal reads, line by line (" + std::to_string(number) + " lines, " + std::to_string(bad) + " bad)");
    check(poor == 0, "every case has its place, both signallings' sides and the cause");
    check(unruled == 0, "every case has the name of the aspect table's rule (" + std::to_string(unruled) + " have not)");
    return {cases, ends};
}

void run(const std::filesystem::path& root) {
    const auto data = openrts::tests::test_temp_folder("openrts_signalling_compare_test");
    struct Clean {
        std::filesystem::path folder;
        ~Clean() {
            std::error_code e;
            std::filesystem::remove_all(folder, e);
        }
    } clean{data};
    const auto with = exercise(root, "kuban_rts", data / "with", true, 12.0, 28, 6);
    if (!with.ran) return;
    const auto without = exercise(root, "kuban_rts", data / "without", false, 12.0, 28, 6);
    print(with, "Kuban with the comparison");
    print(without, "Kuban without it");
    check(with.trains > 0 && with.trains == without.trains, "trains run on it");
    check(with.used > 0 && with.turns > 0 && with.cancelled > 0, "routes are used by trains (" + std::to_string(with.used) + "), cancelled, stretches turn (" +
                                                                     std::to_string(with.turns) + ")");
    check(with.marks.size() > 100 && with.marks == without.marks, "every head and the interlocking's state are the same with the comparison and without it");
    check(with.totals.pairs > 50, "pictures were compared (" + std::to_string(with.totals.pairs) + ")");
    check(with.totals.agreed * 10 > with.totals.pairs * 5, "most of them the same (" + std::to_string(with.totals.agreed) + ")");
    check(without.status.empty(), "without it nothing is compared");
    std::error_code ec;
    check(!std::filesystem::exists(data / "without" / "signalling", ec), "... and nothing is written");
    if (with.totals.cases > 0) {
        const auto [cases, ends] = read_journal(with.journal);
        check(cases + with.totals.left_out == with.totals.cases, "each difference is a line, or counted as left out");
        check(cases == ends, "each case in the journal has its end (" + std::to_string(cases) + ", " + std::to_string(ends) + ")");
    }
}

} // namespace

int main(int argc, char** argv) {
    ui::set_ui_language(ui::UiLanguage::english);
    pictures();
    if (argc >= 4) {
        core::Utf8CommandLine command_line(argc, argv);
        core::utf8_console();
        ui::set_ui_language(ui::UiLanguage::russian);
        const auto r = exercise(std::filesystem::path(argv[1]), argv[2], std::filesystem::current_path(), argc < 7, std::atof(argv[3]),
                                argc >= 5 ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 28u, argc >= 6 ? static_cast<std::size_t>(std::atoi(argv[5])) : 12u);
        print(r, argv[2]);
        return 0;
    }
    if (argc >= 2) run(std::filesystem::path(argv[1]));
    if (failures == 0) std::cout << "signalling compare: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
