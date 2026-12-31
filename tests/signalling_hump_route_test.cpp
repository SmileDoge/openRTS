// Cars rolled over a real route's hump by the server (server/src/signalling_route_host.cpp, signalling/hump.hpp): a
// train pushed to the hump by an engine the server runs, a ДСПГ's console with a sorting list, the cuts uncoupled past
// the crest, each to its own track; one changed by «Замена», one that catches up, «Стоп»; cuts of every length braked by
// the retarders' automation, measured by the game's own track. Needs a game folder with a route that has a hump
// (Uspensk_RTS); without one the test passes. "<folder> <route> table" prints what the automation does with empty and
// loaded cars at two pressures.

#include <openrts/core/core.hpp>
#include <openrts/server/console.hpp>
#include <openrts/signalling/hump.hpp>
#include <openrts/signalling/wire.hpp>

#include "signalling_ground.hpp"
#include "test_temp.hpp"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <iterator>
#include <map>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using openrts::tests::Recorder;
using sg::ix;
using W = sg::HumpAsk::What;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

constexpr std::uint32_t console = 900;

struct Yard {
    std::unique_ptr<server::ServerRoute> route;
    Recorder rec;
    std::unique_ptr<server::GameServer> game;
    std::unique_ptr<server::SignallingRouteHost> host;
    std::vector<std::string> lines;
    std::string error;
    double now = 0.0;
    sg::HumpView view;
    std::uint64_t asks = 1;
    bool tell = false;
    std::vector<std::string> journal;

    Yard(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const std::function<void(sg::HumpFile&)>& change = {}) {
        route = server::ServerRoute::load(root, id, error, data);
        if (!route || !route->signals()) return;
        server::ServerOptions options;
        options.route_id = id;
        options.counts = route->counts();
        options.consoles = true;
        options.release_delay = false;
        game = std::make_unique<server::GameServer>(rec, options, route->network(), route->signals());
        game->set_content(&route->vfs(), route->route_path(), &route->route_database());
        game->set_station_routes(&route->station_routes());
        auto corrections = sg::load_route_corrections(route->vfs(), id, &lines);
        // The pack of corrections may not lie beside the test: every station is asked for a hump then.
        if (corrections.humps.empty())
            for (const auto& name : {"Успенская"}) corrections.humps[name] = {};
        if (change)
            for (auto& [name, file] : corrections.humps) change(file);
        host = server::SignallingRouteHost::start(*game, route->network(), route->signals(), route->route_database(), id, data, error, lines, &route->line(),
                                                  &route->level_crossings(), route->speed_limit(), &corrections);
        if (!host || in().humps.empty()) return;
        host->attach_console(console, "ДСПГ", [this](const std::uint32_t type, const std::string& text) {
            if (type == static_cast<std::uint32_t>(sg::wire::Type::papers) && sg::is_hump_message(text)) (void)sg::hump_view_from(text, in(), view);
            if (type == static_cast<std::uint32_t>(sg::wire::Type::seated)) {
                sg::wire::Seated s;
                (void)sg::wire::seated_from(text, in(), s);
                check(s.ok, "the console sits down: " + s.why);
            }
        });
        say(sg::wire::Type::join, sg::wire::join_text());
        say(sg::wire::Type::seat, sg::wire::seat_text({.leave = false, .role = sg::Role::hump, .station = hump().station, .sections = {}}, in()));
        step(1.0);
    }
    [[nodiscard]] const sg::Infrastructure& in() const { return *host->line().infra; }
    [[nodiscard]] const sg::Hump& hump() const { return in().humps.front(); }
    [[nodiscard]] const sg::State& st() const { return host->world().state(); }
    void say(const sg::wire::Type type, const std::string& text) { host->console_says(console, static_cast<std::uint32_t>(type), text); }
    void ask(const sg::HumpAsk& a) { say(sg::wire::Type::papers, sg::hump_ask_text(a)); }
    void command(sg::CommandBody body) {
        std::string text;
        sg::wire::Type type{};
        sg::wire::encode(sg::wire::CommandAsk{.id = asks++, .body = std::move(body), .reason = {}, .confirm = 0}, in(), type, text);
        say(type, text);
    }
    void step(const double seconds, const std::function<void()>& each = {}) {
        for (int i = static_cast<int>(seconds / 0.05 + 0.5); i-- > 0;) {
            now += 0.05;
            game->tick(now);
            host->step(0.05);
            for (auto& l : game->take_log()) {
                if (tell) std::printf("%7.1f  %s\n", now, l.c_str());
                journal.push_back(std::move(l));
            }
            if (each) each();
        }
    }
};

// The train on the approach: the cars of a consist and an engine behind them.
std::optional<std::uint32_t> train(Yard& y, const sg::Hump::Approach& a, const double before, const std::size_t cars, const double tonnes = 0.0) {
    const auto& items = y.host->line().binding.signal_items[ix(a.signal)];
    std::string rake, engine;
    for (const auto& name : y.route->consist_names()) {
        if (rake.empty() && name.find("poluvag") != std::string::npos) rake = name;
        if (name.find("uz_poluvag13_31vag") != std::string::npos) rake = name;
    }
    for (const auto& h : y.route->signals()->heads()) {
        if (!h.placed || items.empty() || h.track_item != items.front()) continue;
        simulation::TrackTraveller at(y.route->network(), h.node, h.offset, h.forward);
        // Along the way the trains it stops run.
        if (!at.move(-before).ok()) return std::nullopt;
        auto made = y.route->consist(rake, 2501);
        if (!made.ok()) {
            std::fprintf(stderr, "no cars: %s\n", made.error.c_str());
            return std::nullopt;
        }
        if (made.cars.size() > cars) {
            made.cars.resize(cars);
            made.records.resize(cars);
            if (made.cargo.size() > cars) made.cargo.resize(cars);
        }
        const auto loco = y.route->cars({formats::ConsistEntry{.engine = true, .name = "RRT_TD_CHME3-4423", .folder = "RRT_TD_CHME3-4423"}}, 0.0f, 2501);
        std::printf("engine: %s\n", loco.ok() ? "there" : loco.error.c_str());
        if (loco.ok())
            for (std::size_t i = 0; i < loco.cars.size(); ++i) {
                made.cars.push_back(loco.cars[i]);
                made.records.push_back(loco.records[i]);
                made.records.back().uid = 2501u << 18 | static_cast<std::uint32_t>(made.records.size() - 1);
            }
        auto put = server::made_train(std::move(made), 2501);
        if (tonnes > 0.0) put.data.assign(std::min(cars, put.cars.size()), "{ mass: " + std::to_string(static_cast<int>(tonnes * 1000.0)) + " }");
        put.node = at.node();
        put.offset = at.offset();
        put.forward = at.forward();
        std::string error;
        const auto id = y.game->add_train(std::move(put), error);
        if (!id) std::fprintf(stderr, "no train: %s\n", error.c_str());
        return id;
    }
    return std::nullopt;
}

// Cuts of ten cars, three and one, to a near and to a far track each, braked by the automation: how fast each left the
// retarders of every position, by the game's own track and speeds, and where it stopped.
struct Rolled {
    int cars = 0;
    std::string track;
    std::vector<std::uint64_t> ids; // its cars
    std::map<int, double> in, out;  // by position, km/h
    std::map<int, int> raised;      // ... times under it
    double from_crest = 0.0;        // m to where it left the last one
    double after = 0.0;             // m past that
    double speed = 0.0, worst = 0.0; // now; the greatest past the last one
    bool stopped = false;           // for good
    bool stood_over = false;        // on a retarder
};
struct Automatic {
    bool ok = false;
    std::vector<Rolled> cuts;
    std::vector<std::string> alarms;
    int raised = 0;
    int least_air = 9999;
    std::int32_t lift = 0;
};

// One train's cuts, {cars, track}; the single car is the first one: behind a longer cut, 10 s after it, it would run it down.
using Plan = std::vector<std::pair<int, const char*>>;
const Plan plans[] = {{{1, "31"}, {3, "36"}, {10, "30"}}, {{1, "28"}, {3, "39"}, {10, "33"}}};

Automatic automatic(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const Plan& plan, const double tonnes, const int air, const bool tell) {
    Automatic r;
    Yard y(root, id, data, [&](sg::HumpFile& file) {
        file.exit = {{1, 250}, {2, 120}, {3, 50}};
        if (air > 0) {
            file.air.full = air;
            file.air.closes = 4000;
        }
    });
    if (!y.host || y.in().humps.empty()) return r;
    y.tell = tell;
    const auto& hump = y.hump();
    r.lift = hump.air.lift;
    const auto& a = hump.approaches.front();
    std::size_t all = 0;
    for (const auto& [cars, track] : plan) all += static_cast<std::size_t>(cars);
    const auto train_id = train(y, a, 80.0, all, tonnes);
    check(train_id.has_value(), "a train on the approach");
    if (!train_id) return r;
    std::string error;
    check(y.game->set_kind(*train_id, 2, error) && y.game->traffic_speed(*train_id, 5.0f / 3.6f, 0.2f, 0.3f, error), "slowly: " + error);
    const auto* body = y.game->train_body(*train_id);
    std::vector<sg::HumpCut> list;
    std::size_t next = 0;
    for (const auto& [cars, track] : plan) {
        Rolled c{.cars = cars, .track = track};
        for (int i = 0; i < cars; ++i) c.ids.push_back(body->cars().at(next++).id.value);
        r.cuts.push_back(std::move(c));
        list.push_back({.track = track, .cars = cars, .weight_t = 0, .length = 0, .note = {}, .last = {}});
    }
    y.ask({.what = W::automatic, .track = {}, .on = true, .cuts = {}});
    y.ask({.what = W::list, .track = {}, .cuts = list});
    y.ask({.what = W::program, .track = {}, .cuts = {}});
    y.ask({.what = W::uncouple, .track = {}, .on = true, .cuts = {}});
    y.step(0.5);
    check(y.view.automatic && y.view.queue.size() == plan.size(), "the program is there, the retarders are the automation's");
    y.command(sg::LightHump{a.signal, sg::Aspect::yellow_green});
    y.step(3.0);
    check(y.game->traffic_go(*train_id, true, error), "it goes: " + error);
    const auto* retarders = y.route->network().retarders();
    std::vector<bool> up(hump.brakes.size(), false);
    std::map<std::pair<std::size_t, std::size_t>, bool> over; // cut, brake
    const auto watch = [&] {
        std::vector<bool> now(hump.brakes.size(), false), fresh(hump.brakes.size(), false);
        for (std::size_t b = 0; b < hump.brakes.size(); ++b) {
            for (const auto rid : hump.brakes[b].retarders)
                if (const auto* p = retarders->point(rid, 0)) now[b] = now[b] || p->setting > 0.0f;
            fresh[b] = now[b] && !up[b];
            if (fresh[b]) ++r.raised;
        }
        up = now;
        r.least_air = std::min(r.least_air, y.view.air);
        for (const auto& p : y.game->train_places()) {
            if (p.engines > 0) continue;
            const auto* train = y.game->train_body(p.id);
            if (!train || train->cars().empty()) continue;
            const auto c = std::find_if(r.cuts.begin(), r.cuts.end(), [&](const Rolled& cut) { return std::find(cut.ids.begin(), cut.ids.end(), train->cars().front().id.value) != cut.ids.end(); });
            if (c == r.cuts.end() || c->stopped) continue;
            const double kmh = p.speed * 3.6;
            const auto cut = static_cast<std::size_t>(c - r.cuts.begin());
            const auto centres = train->car_centres();
            bool on_any = false;
            for (std::size_t b = 0; b < hump.brakes.size(); ++b) {
                const auto& brake = hump.brakes[b];
                if (std::none_of(brake.tracks.begin(), brake.tracks.end(), [&](const std::uint16_t t) { return hump.tracks[t].number == c->track; })) continue;
                bool on = false;
                for (const auto rid : brake.retarders) {
                    const auto point = retarders->retarder(rid)->first;
                    for (const auto& at : centres) on = on || std::abs(retarders->distance(point, at.node(), at.offset()).value_or(1e9)) < retarders->points()[point].reach;
                }
                auto& was = over[{cut, b}];
                if (on && !was && !c->in.contains(brake.position)) c->in[brake.position] = c->speed;
                if (on && fresh[b]) ++c->raised[brake.position];
                if (!on && was) c->out[brake.position] = c->speed;
                was = on;
                on_any = on_any || on;
            }
            if (c->out.contains(3)) {
                c->after += p.speed * 0.05;
                c->worst = std::max(c->worst, kmh);
            } else {
                c->from_crest += p.speed * 0.05;
            }
            if (c->speed > 0.0 && kmh <= 0.0) {
                c->stood_over = c->stood_over || on_any;
                c->stopped = c->out.contains(3);
            }
            c->speed = kmh;
        }
    };
    double told = 0.0;
    const auto each = [&] {
        watch();
        if (!tell || y.now < told) return;
        told = y.now + 5.0;
        std::string line;
        for (const auto& c : y.view.cuts) line += " [" + std::to_string(c.number) + "->" + c.track + " " + (c.at == sg::SectionId::none ? "?" : y.in().at(c.at).name) + " " + std::to_string(c.speed_kmh) + "]";
        std::printf("%7.1f  queue %zu air %d%s\n", y.now, y.view.queue.size(), y.view.air, line.c_str());
    };
    for (int i = 0; i < 3000 && y.view.gone < plan.size(); ++i) y.step(0.2, each);
    // The last cut goes over the crest alone too.
    const auto alone = [&] {
        for (const auto& p : y.game->train_places())
            if (p.engines > 0 && p.id == *train_id) return p.cars == p.engines;
        return true;
    };
    for (int i = 0; i < 1500 && !alone(); ++i) y.step(0.2, each);
    y.step(5.0, each);
    y.command(sg::LightHump{a.signal, sg::Aspect::red});
    (void)y.game->traffic_go(*train_id, false, error);
    for (int i = 0; i < 400 && std::any_of(r.cuts.begin(), r.cuts.end(), [](const Rolled& c) { return !c.stopped; }); ++i) y.step(1.0, each);
    for (const auto& l : y.journal)
        if (l.find("можно не больше") != std::string::npos || l.find("остановился на замедлителе") != std::string::npos) r.alarms.push_back(l);
    r.ok = true;
    return r;
}

// What the automation has done, a line a cut.
void print(const Automatic& r) {
    for (const auto& c : r.cuts) {
        std::printf("  %2d cars to %s:", c.cars, c.track.c_str());
        for (int p = 1; p <= 3; ++p) {
            const auto in = c.in.find(p), out = c.out.find(p);
            const auto n = c.raised.find(p);
            std::printf("  %d: %4.1f -> %4.1f (x%d)", p, in != c.in.end() ? in->second : -1.0, out != c.out.end() ? out->second : -1.0, n != c.raised.end() ? n->second : 0);
        }
        std::printf("  the last one %.0f m from its start, then %s %.0f m, at the most %.1f%s\n", c.from_crest, c.stopped ? "stopped after" : "still rolls after", c.after, c.worst,
                    c.stood_over ? ", STOOD ON A RETARDER" : "");
    }
    std::printf("  raised %d times, %.2f kg/cm2 of air; at the least %.2f\n", r.raised, r.raised * r.lift / 1000.0, r.least_air / 100.0);
    for (const auto& a : r.alarms) std::printf("  %s\n", a.c_str());
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    if (argc < 2) return 0;
    const std::string id = argc > 2 ? argv[2] : "Uspensk_RTS";
    const auto data = openrts::tests::test_temp_folder("openrts_signalling_hump_route_test");
    if (argc > 3 && std::string_view(argv[3]) == "table") {
        const bool tell = argc > 4;
        for (const int air : {6500, 5000})
            for (const double tonnes : {24.0, 92.0}) {
                std::printf("%s cars of %.0f t, %.1f kg/cm2:\n", tonnes < 50.0 ? "empty" : "loaded", tonnes, air / 1000.0);
                for (const auto& plan : plans) print(automatic(argv[1], id, data, plan, tonnes, air, tell));
            }
        return failures == 0 ? 0 : 1;
    }
    Yard y(argv[1], id, data);
    if (!y.host) {
        std::printf("the hump on a route: %s is not installed (%s), skipped\n", id.c_str(), y.error.c_str());
        return 0;
    }
    y.tell = argc > 3;
    if (y.in().humps.empty()) {
        std::printf("the hump on a route: no hump\n");
        return 1;
    }
    const auto& hump = y.hump();
    // "tell" prints the humping, a number after it begins from that approach track.
    const std::size_t from = argc > 4 ? std::min<std::size_t>(std::strtoul(argv[4], nullptr, 10), hump.approaches.size() - 1) : 0;
    const auto& a = hump.approaches[from];
    const auto id_of = train(y, a, 80.0, 31);
    check(id_of.has_value(), "a train on the approach");
    if (!id_of) return 1;
    std::string error;
    check(y.game->set_kind(*id_of, 2, error), "the server's own train: " + error);
    check(y.game->traffic_speed(*id_of, 5.0f / 3.6f, 0.2f, 0.3f, error), "slowly: " + error);
    std::vector<sg::HumpCut> cuts;
    const char* const tracks[] = {"28", "34", "33", "39", "30", "36", "31", "37"};
    const int sizes[] = {4, 3, 5, 3, 4, 3, 5, 4};
    for (int i = 0; i < 8; ++i) cuts.push_back({.track = tracks[i], .cars = sizes[i], .weight_t = sizes[i] * 24, .length = sizes[i] * 10, .note = {}, .last = {}});
    y.ask({.what = W::list, .track = {}, .cuts = cuts});
    y.ask({.what = W::program, .track = {}, .cuts = {}});
    y.ask({.what = W::uncouple, .track = {}, .on = true, .cuts = {}});
    y.step(0.5);
    check(y.view.queue.size() == 8, "the program is there");
    y.command(sg::LightHump{a.signal, sg::Aspect::yellow_green});
    y.step(3.0);
    std::printf("hump signal: %d\n", static_cast<int>(y.st().signals[ix(a.signal)].shown));
    check(y.game->traffic_go(*id_of, true, error), "it goes: " + error);
    double told = 0.0;
    // The hand on the retarders: a position is held while the cut on its way before it runs faster than it should.
    std::map<std::size_t, bool> held;
    const int most[] = {0, 24, 14, 8};
    int beat = 0;
    const auto hand = [&] {
        if (++beat % 4 == 0)
            for (std::size_t b = 0; b < hump.brakes.size(); ++b) {
                const auto& brake = hump.brakes[b];
                const bool want = std::any_of(y.view.cuts.begin(), y.view.cuts.end(), [&](const sg::HumpView::Cut& c) {
                    return c.at == brake.section && c.speed_kmh > most[std::min<std::size_t>(brake.position, 3)] &&
                           std::any_of(brake.tracks.begin(), brake.tracks.end(), [&](const std::uint16_t t) { return hump.tracks[t].number == c.track; });
                });
                if (want || held[b]) y.ask({.what = W::brake, .track = {}, .brake = static_cast<int>(b), .on = want, .cuts = {}});
                held[b] = want;
            }
        if (y.now < told) return;
        told = y.now + 5.0;
        if (!y.tell) return;
        std::string line;
        for (const auto& c : y.view.cuts) line += " [" + std::to_string(c.number) + "->" + c.track + " " + (c.at == sg::SectionId::none ? "?" : y.in().at(c.at).name) + " " + std::to_string(c.speed_kmh) + "]";
        for (const auto& p : y.game->train_places()) line += " {" + std::to_string(p.id) + " " + std::to_string(p.cars) + "c " + std::to_string(static_cast<int>(p.speed * 3.6)) + "}";
        std::printf("%7.1f  queue %zu%s\n", y.now, y.view.queue.size(), line.c_str());
    };
    const auto on = [&](const std::string_view number) {
        for (std::size_t t = 0; t < hump.tracks.size() && t < y.view.on_track.size(); ++t)
            if (hump.tracks[t].number == number) return static_cast<int>(y.view.on_track[t]);
        return -1;
    };
    for (int i = 0; i < 2500 && y.view.gone < 8; ++i) y.step(0.2, hand);
    // The last cut goes over the crest alone: the locomotive stops before the signal closed behind it.
    y.step(12.0, hand);
    y.command(sg::LightHump{a.signal, sg::Aspect::red});
    check(y.game->traffic_go(*id_of, false, error), "the locomotive stops: " + error);
    y.step(60.0, hand);
    for (int i = 0; i < 8; ++i) check(on(tracks[i]) == sizes[i], std::string("the cars of track ") + tracks[i] + ": " + std::to_string(on(tracks[i])) + " of " + std::to_string(sizes[i]));
    check(y.view.gone == 8, "eight cuts have gone: " + std::to_string(y.view.gone));
    // ... and where they stand there: as long as the cars are, inside their track.
    for (std::size_t t = 0; t < hump.tracks.size() && t < y.view.metres.size(); ++t) {
        int shown = 0;
        for (const auto& l : y.view.lying)
            if (l.track == t) {
                shown += l.to - l.from;
                const auto& edges = y.in().at(hump.tracks[t].section).edges;
                check(l.edge < edges.size() && l.from >= 0 && l.from < l.to && l.to * 1000 <= y.in().edges[edges[l.edge]].length_mm + 5000, "the cars lie inside track " + hump.tracks[t].number);
            }
        const auto cars = y.view.on_track[t];
        check((cars == 0) == (shown == 0) && std::abs(shown - y.view.metres[t]) <= 10, "track " + hump.tracks[t].number + ": " + std::to_string(shown) + " m shown of " + std::to_string(y.view.metres[t]));
        check(cars == 0 || (y.view.metres[t] >= cars * 8 && y.view.metres[t] <= cars * 30), "a car's length: " + std::to_string(y.view.metres[t]) + " m of " + std::to_string(cars));
    }

    // The other approach track: «Замена» of the first cut's track, a cut too soon after another, «Стоп».
    if (hump.approaches.size() > 1) {
        const auto& other = hump.approaches[from == 0 ? 1 : 0];
        const auto second = train(y, other, 80.0, 10);
        check(second.has_value(), "a train on the other approach track");
        if (!second) return 1;
        check(y.game->set_kind(*second, 2, error) && y.game->traffic_speed(*second, 5.0f / 3.6f, 0.2f, 0.3f, error), "slowly: " + error);
        cuts.clear();
        for (const auto& [track, cars] : {std::pair{"29", 4}, std::pair{"35", 1}, std::pair{"32", 1}, std::pair{"29", 4}})
            cuts.push_back({.track = track, .cars = cars, .weight_t = cars * 24, .length = cars * 10, .note = {}, .last = {}});
        y.ask({.what = W::list, .track = {}, .cuts = cuts});
        y.ask({.what = W::program, .track = {}, .cuts = {}});
        y.step(1.0);
        y.ask({.what = W::replace_down, .track = {}, .cuts = {}});
        y.step(0.5);
        check(y.view.replacing, "«Замена» is held");
        y.ask({.what = W::replace_up, .track = "38", .cuts = {}});
        y.step(0.5);
        check(!y.view.queue.empty() && y.view.queue.front().track == "38", "the first cut goes to 38 now");
        y.command(sg::LightHump{other.signal, sg::Aspect::yellow});
        y.step(2.0);
        check(y.game->traffic_go(*second, true, error), "it goes: " + error);
        const auto gone = y.view.gone;
        for (int i = 0; i < 1500 && y.view.gone < gone + 3; ++i) y.step(0.2, hand);
        check(y.view.gone == gone + 3, "three cuts have gone: " + std::to_string(y.view.gone - gone));
        y.command(sg::LightHump{other.signal, sg::Aspect::red});
        y.step(60.0, hand);
        check(on("38") == 4, "«Замена»: four cars on 38 and not on 29: " + std::to_string(on("38")));
        const bool told_so = std::any_of(y.journal.begin(), y.journal.end(), [](const std::string& l) { return l.find("Нагон") != std::string::npos; });
        check(on("35") + on("32") == 2, "the two single cars are on their tracks or one behind the other: " + std::to_string(on("35")) + ", " + std::to_string(on("32")));
        check((on("32") == 0) == told_so, "a cut that has caught up with the one before it is told of");
        const auto places = y.game->train_places();
        const auto pushing = std::find_if(places.begin(), places.end(), [&](const auto& p) { return p.id == *second; });
        check(pushing != places.end() && pushing->speed < 0.1f, "«Стоп»: the train stands");
        check(pushing != places.end() && pushing->cars == 5, "«Стоп»: the last cut has not gone: " + std::to_string(pushing != places.end() ? pushing->cars : 0));
    }
    std::string line;
    for (std::size_t t = 0; t < hump.tracks.size(); ++t) line += " " + hump.tracks[t].number + ":" + std::to_string(t < y.view.on_track.size() ? y.view.on_track[t] : -1);
    std::printf("cars on the tracks:%s\n", line.c_str());
    // The retarders' automation.
    if (!y.tell) {
        const auto r = automatic(argv[1], id, data, plans[0], 0.0, 0, false);
        check(r.ok, "the hump is there again");
        for (const auto& c : r.cuts) {
            const auto what = std::to_string(c.cars) + " cars to track " + c.track;
            check(c.out.contains(1) && c.out.contains(2) && c.out.contains(3) && !c.stood_over, what + " have got past every retarder");
            check(c.out.contains(2) && c.out.at(2) <= 12.0 && c.out.contains(3) && c.out.at(3) <= 5.0, what + " have left them as they may");
        }
        check(r.alarms.empty(), "nothing to tell of");
        if (failures != 0) print(r);
    }
    if (failures == 0) std::printf("the hump on a route: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
