// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Cars rolled over a real route's hump by the server (server/src/signalling_route_host.cpp, signalling/hump.hpp): a
// train pushed to the hump by an engine the server runs, a ДСПГ's console with a sorting list, the cuts uncoupled past
// the crest, each to its own track; one changed by «Замена», one that catches up, «Стоп»; cuts of every length braked by
// the retarders' automation, measured by the game's own track. Needs a game folder with a route that has a hump
// (Uspensk_RTS); without one the test passes. "<folder> <route> table \"1x24:28 3x92:36\" [push=5] [approach=1]
// [first=25] [third=5] [interval=4] [force=1:150] [air=5000] [stop=3] [snow] [tell] [hand]" prints what the automation
// does with those cuts: cars x tonnes of a car : track. push: km/h the train is told to go, 0: as the hump signal says, [slow] or [fast] or normal;
// stop: the ДСПГ closes the signal so many seconds after his console asks for it, and lights it again so long after it does not.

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
#include <set>
#include <sstream>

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
    std::size_t views = 0, bytes = 0, plain_views = 0, plain_bytes = 0; // of the hump's view, as they come to the console, and without `speeds`
    std::string plain;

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
            if (type == static_cast<std::uint32_t>(sg::wire::Type::papers) && sg::is_hump_message(text)) {
                (void)sg::hump_view_from(text, in(), view);
                ++views;
                bytes += text.size();
                auto bare = view;
                bare.speeds.clear();
                if (auto line = sg::hump_view_text(bare, in(), false); line != plain) {
                    ++plain_views;
                    plain_bytes += line.size();
                    plain = std::move(line);
                }
            }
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

// The cars the retarders are tried with.
struct Kind {
    const char *key, *folder, *file;
};
constexpr Kind kinds[] = {
    {"24", "tsrFr_Gondola", "tsrFr_Gondola-0026e"},      // a gondola car, empty
    {"92", "tsrFr_Gondola", "tsrFr_Gondola-0026f_01"},   // ... and loaded
    {"62", "tsrFr_Gondola", "tsrFr_Gondola-0026f_02"},   // ... not to the full
    {"22b", "zdsFr_Gondola", "zdsFr_Gondola-0001e"},     // one that runs badly
    {"84l", "tsrFr_Special", "tsrFr_Special-0003f"},     // long ones, 22 to 24 m: a dispatcher's train of 2027-01-01
    {"80l", "tsrFr_Isothermic", "tsrFr_Isothermic-0013f"},
    {"60l", "tsrFr_Isothermic", "tsrFr_Isothermic-0012f"},
    {"52l", "tsrFr_Autorack", "tsrFr_Autorack-0003f"},
    {"91h", "tsrFr_Hopper", "tsrFr_Hopper-0076f"},
    {"83t", "R_Tanker", "R_Tank15-1412_57032849_f"},
    {"22p", "tsrFr_Flatcar", "tsrFr_Flatcar-0023e"},     // a flat car, empty
    {"92p", "tsrFr_Flatcar", "tsrFr_Flatcar-0027f1"},    // ... and loaded
};
std::vector<formats::ConsistEntry> entries_of(const std::string& kind, const int count) {
    const auto it = std::find_if(std::begin(kinds), std::end(kinds), [&](const Kind& k) { return kind == k.key; });
    if (it == std::end(kinds)) return {};
    return std::vector<formats::ConsistEntry>(static_cast<std::size_t>(count), formats::ConsistEntry{.engine = false, .name = it->file, .folder = it->folder});
}

// The train on the approach: the cars of a consist and an engine behind them.
std::optional<std::uint32_t> train(Yard& y, const sg::Hump::Approach& a, const double before, const std::size_t cars, const std::vector<formats::ConsistEntry>& own = {}) {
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
        auto made = own.empty() ? y.route->consist(rake, 2501) : y.route->cars(own, 0.0f, 2501);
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

// The retarders by themselves: a train's cuts of any length and weight, measured by the game's own track and speeds.
struct Task {
    int cars = 1;
    std::string track;
    std::string kind = "24"; // of its cars: kinds
};
struct Stands { // cars on a track before the humping
    std::string track, kind;
    int cars = 0;
    double from = 0.0; // m from the track's beginning to them
};
struct Rolled {
    Task task;
    std::vector<std::uint64_t> ids;  // its cars
    std::map<int, double> in, out;   // by position, km/h
    std::map<int, int> raised;       // ... times under it
    double after = 0.0;              // m past the third position (or the last one before the far end's)
    double speed = 0.0;              // now, km/h
    double joined = -1.0;            // it came to the cars before it at, km/h
    std::string went;                // the track it came to
    bool stopped = false;            // for good
    bool stood_over = false;         // on one of the hump's own retarders
    bool rests = false;              // ... on the far one
    double to_end = 0.0;             // m from its lower end to the track's
    std::map<std::string, std::pair<double, double>> on; // s: the first and the last it was on a section
};
struct Rolling {
    bool ok = false;
    std::vector<Rolled> cuts;
    std::vector<std::string> alarms, notes;
    std::vector<std::pair<std::size_t, double>> told; // a cut told of as too close to the one before it: s from there till it was let go
    int stops = 0;                                     // by Options::stop
    int raised = 0, least_air = 9999;
    struct Left { // a retarder, as the console showed it last over it: tenths of km/h
        int position = 0, aim = 0, now = 0;
        unsigned cut = 0;
    };
    std::vector<Left> left;
    int fast = 0; // ... shown as too fast
    double seconds = 0.0;
    std::size_t views = 0, bytes = 0, plain_views = 0, plain_bytes = 0;
    std::pair<double, double> step_ms; // of the interlocking's host: the mean, the longest
    std::vector<std::string> gaps; // a pair a line
    double least_gap = 1e9;
    // A locomotive that comes for the cars on Options::locomotive: whether the far retarder held them, was raised with it there, its speed with them.
    bool held = false, against = false;
    double drawn = 0.0;
    std::size_t back_before = 0, back_after = 0; // «Движение назад» told of: before it came, and since, of that track
};
struct Options {
    double first = 23.0;   // km/h from the first position
    double third = 0.0;    // ... from the third; 0: as it is to come to the others
    double interval = 3.0; // s between two cuts
    double push = 5.0;     // km/h
    std::size_t approach = 0;
    std::map<int, int> force; // of a position's retarders, %
    double stop = -1.0;       // s
    bool snow = false;
    bool even = false; // the train is pushed so (Hump::push_even)
    sg::Aspect light = sg::Aspect::yellow_green; // of the hump signal
    int air = 0;         // the retarders' pressure, thousandths; 0: the usual one
    bool tell = false;
    bool automatic = true;
    double wait = 900.0; // s for the last ones to stop
    std::vector<Stands> stands;
    std::string locomotive; // comes from the far end of this track for the cars there
};

const std::string* text_of(const std::vector<std::string>& lines, const std::string_view part) {
    const auto it = std::find_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(part) != std::string::npos; });
    return it != lines.end() ? &*it : nullptr;
}

Rolling roll(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const std::vector<Task>& plan, const Options& options) {
    Rolling r;
    Yard y(root, id, data, [&](sg::HumpFile& file) {
        file.exit = {{1, static_cast<int>(options.first * 10.0)}, {2, 120}};
        if (options.third > 0.0) file.exit[3] = static_cast<int>(options.third * 10.0);
        file.interval = static_cast<int>(options.interval * 10.0);
        file.push = {{{30}, {50}, {70}}};
        file.push_even = options.even;
        for (const auto& [at, percent] : options.force) file.force_at[at] = percent;
        if (options.air > 0) {
            file.air.full = options.air;
            file.air.starts = std::min(file.air.starts, options.air);
            file.air.closes = 4000;
        }
    });
    if (!y.host || y.in().humps.empty()) return r;
    y.tell = options.tell;
    const auto& in = y.in();
    const auto& hump = y.hump();
    const auto& a = hump.approaches[std::min(options.approach, hump.approaches.size() - 1)];
    if (options.snow) y.game->set_weather({.weather = 1});
    std::vector<formats::ConsistEntry> cars;
    for (const auto& t : plan)
        for (auto& e : entries_of(t.kind, t.cars)) cars.push_back(std::move(e));
    const auto train_id = train(y, a, 80.0, cars.size(), cars);
    check(train_id.has_value(), "a train on the approach");
    if (!train_id) return r;
    std::string error;
    for (const auto& s : options.stands) {
        auto made = y.route->cars(entries_of(s.kind, s.cars), 0.0f, 2600);
        const auto there = std::find_if(hump.tracks.begin(), hump.tracks.end(), [&](const sg::Hump::Track& t) { return t.number == s.track; });
        if (!made.ok() || there == hump.tracks.end()) continue;
        double length = 0.0;
        for (const auto& c : made.cars) length += c.definition->length;
        auto put = server::made_train(std::move(made), 2600);
        const auto edge = in.at(there->section).edges.front();
        for (const auto& [node, spans] : y.host->line().binding.pieces)
            for (const auto& piece : spans) {
                if (piece.edge != edge) continue;
                put.node = node;
                put.forward = (hump.dir > 0) == piece.forward;
                put.offset = put.forward ? piece.from + s.from + length : piece.to - s.from - length;
            }
        put.kind = 3;
        check(y.game->add_train(std::move(put), error).has_value(), "cars on track " + s.track + ": " + error);
    }
    check(y.game->set_kind(*train_id, 2, error) && (options.push <= 0.0 || y.game->traffic_speed(*train_id, static_cast<float>(options.push / 3.6), 0.2f, 0.3f, error)), "slowly: " + error);
    const auto* body = y.game->train_body(*train_id);
    std::vector<sg::HumpCut> list;
    std::size_t next = 0;
    for (const auto& t : plan) {
        Rolled c{.task = t};
        for (int i = 0; i < t.cars; ++i) c.ids.push_back(body->cars().at(next++).id.value);
        r.cuts.push_back(std::move(c));
        list.push_back({.track = t.track, .cars = t.cars, .weight_t = 0, .length = 0, .note = {}, .last = {}});
    }
    if (options.automatic) y.ask({.what = W::automatic, .track = {}, .on = true, .cuts = {}});
    y.ask({.what = W::list, .track = {}, .cuts = list});
    y.ask({.what = W::program, .track = {}, .cuts = {}});
    y.ask({.what = W::uncouple, .track = {}, .on = true, .cuts = {}});
    y.step(0.5);
    check(y.view.automatic == options.automatic && !y.view.queue.empty(), "the program is there");
    y.command(sg::LightHump{a.signal, options.light});
    y.step(3.0);
    check(y.game->traffic_go(*train_id, true, error), "it goes: " + error);
    const auto* retarders = y.route->network().retarders();
    const auto& binding = y.host->line().binding;
    std::vector<bool> up(hump.brakes.size(), false);
    std::map<std::pair<std::size_t, std::size_t>, bool> over; // cut, brake
    double pushed = 0.0;
    const auto cut_of = [&](const std::uint64_t car) { return std::find_if(r.cuts.begin(), r.cuts.end(), [&](const Rolled& cut) { return std::find(cut.ids.begin(), cut.ids.end(), car) != cut.ids.end(); }); };
    std::map<std::size_t, double> warned, let_go; // by the cut: s
    std::size_t read = 0;                         // of the journal
    std::vector<sg::HumpView::Speed> seen;
    const auto views = y.views, bytes = y.bytes, plain_views = y.plain_views, plain_bytes = y.plain_bytes;
    const double begun = y.now;
    double asked_from = -1.0, quiet_from = -1.0; // the ДСПГ's console asks for the signal closed, does not any more
    bool closed = false;
    const auto light = [&](const bool on) {
        y.command(sg::LightHump{a.signal, on ? options.light : sg::Aspect::red});
    };
    const auto watch = [&] {
        for (const auto& p : y.game->train_places()) {
            if (p.engines > 0) continue;
            const auto* train = y.game->train_body(p.id);
            for (std::size_t i = 0; train && i < r.cuts.size(); ++i)
                if (std::any_of(train->cars().begin(), train->cars().end(), [&](const simulation::CarState& s) { return s.id.value == r.cuts[i].ids.front(); })) let_go.try_emplace(i, y.now);
        }
        for (; read < y.journal.size(); ++read)
            if (const auto at = y.journal[read].find("Мало интервала: отцеп "); at != std::string::npos) {
                const auto n = static_cast<std::size_t>(std::atoi(y.journal[read].c_str() + at + std::string_view("Мало интервала: отцеп ").size())) - 1;
                warned.try_emplace(n, y.now);
            }
        if (options.stop >= 0.0) {
            const bool stop = y.view.warning.kind == sg::HumpView::Warning::Kind::stop, wait = y.view.warning.kind == sg::HumpView::Warning::Kind::wait;
            asked_from = !stop ? -1.0 : asked_from < 0.0 ? y.now : asked_from;
            quiet_from = stop || wait ? -1.0 : quiet_from < 0.0 ? y.now : quiet_from;
            if (!closed && stop && y.now >= asked_from + options.stop) {
                light(false);
                closed = true;
                ++r.stops;
            } else if (closed && quiet_from >= 0.0 && y.now >= quiet_from + options.stop) {
                light(true);
                closed = false;
            }
        }
        // What stands over the retarders on the console.
        for (const auto& was : seen)
            if (!was.fast && std::none_of(y.view.speeds.begin(), y.view.speeds.end(), [&](const sg::HumpView::Speed& s) { return !s.fast && s.brake == was.brake && s.cut == was.cut; })) r.left.push_back({hump.brakes[was.brake].position, was.aim, was.now, was.cut});
        for (const auto& s : y.view.speeds)
            if (s.fast && std::none_of(seen.begin(), seen.end(), [&](const sg::HumpView::Speed& was) { return was == s; })) ++r.fast;
        seen = y.view.speeds;
        const auto before = r.cuts;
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
            const auto* train = y.game->train_body(p.id);
            if (!train || train->cars().empty() || p.engines > 0) continue;
            // The cuts in it, the one down the slope first; those behind it have come to it.
            const auto first = cut_of(train->cars().front().id.value), last = cut_of(train->cars().back().id.value);
            for (auto c = r.cuts.begin(); c != r.cuts.end(); ++c) {
                if (c->stopped) continue;
                const auto mine = std::find_if(train->cars().begin(), train->cars().end(), [&](const simulation::CarState& s) { return s.id.value == c->ids.front(); });
                if (mine == train->cars().end()) continue;
                const bool alone = first == last;
                if (!alone && c != std::min(first, last)) {
                    if (c->joined < 0.0) c->joined = std::max(0.0, c->speed - before[static_cast<std::size_t>(std::min(first, last) - r.cuts.begin())].speed);
                    c->stopped = true;
                    continue;
                }
                const double kmh = p.speed * 3.6;
                const auto cut = static_cast<std::size_t>(c - r.cuts.begin());
                if (alone) {
                    std::set<std::string> on;
                    for (const auto& s : p.spans)
                        if (const auto pieces = binding.pieces.find(s.node); pieces != binding.pieces.end())
                            for (const auto& piece : pieces->second)
                                if (piece.to > s.low && piece.from < s.high && in.edges[piece.edge].section != sg::SectionId::none) on.insert(in.at(in.edges[piece.edge].section).name);
                    for (const auto& name : on) c->on.try_emplace(name, y.now, y.now).first->second.second = y.now;
                    for (const auto& t : hump.tracks)
                        if (c->went.empty() && on.contains(in.at(t.section).name)) c->went = t.number;
                    // Come to others without coupling to them.
                    if (c->joined < 0.0 && !c->went.empty())
                        for (const auto& other : y.game->train_places())
                            for (const auto& s : p.spans)
                                for (const auto& o : other.spans)
                                    if (other.id != p.id && o.node == s.node && std::max(s.low - o.high, o.low - s.high) < 0.35 && c->speed > other.speed * 3.6 + 0.1) c->joined = c->speed - other.speed * 3.6;
                }
                const auto centres = train->car_centres();
                bool on_hump = false, on_far = false;
                for (std::size_t b = 0; b < hump.brakes.size(); ++b) {
                    const auto& brake = hump.brakes[b];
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
                    (brake.rest ? on_far : on_hump) |= on;
                }
                if (c->out.contains(3)) c->after += p.speed * 0.05;
                if (c->speed > 0.0 && kmh <= 0.0) {
                    c->stood_over = c->stood_over || on_hump;
                    c->rests = on_far;
                    c->stopped = c->out.contains(3) || !c->went.empty();
                    // From its lower end to the track's; they are of one edge there.
                    c->to_end = 1e9;
                    for (const auto& s : p.spans)
                        if (const auto pieces = binding.pieces.find(s.node); pieces != binding.pieces.end())
                            for (const auto& piece : pieces->second)
                                if (piece.to > s.low && piece.from < s.high) c->to_end = std::min(c->to_end, (hump.dir > 0) == piece.forward ? piece.to - s.high : s.low - piece.from);
                }
                c->speed = kmh;
            }
        }
        for (const auto& p : y.game->train_places())
            if (p.id == *train_id && p.engines > 0) pushed = p.speed * 3.6;
    };
    double told = 0.0;
    const auto each = [&] {
        watch();
        if (!options.tell || y.now < told) return;
        told = y.now + 5.0;
        std::string line;
        for (const auto& c : y.view.cuts) line += " [" + std::to_string(c.number) + "->" + c.track + " " + (c.at == sg::SectionId::none ? "?" : in.at(c.at).name) + " " + std::to_string(c.speed_kmh) + "]";
        std::string aims;
        for (std::size_t b = 0; b < y.view.aims.size(); ++b)
            if (y.view.aims[b] != 0) aims += " " + std::to_string(b) + "=" + std::to_string(y.view.aims[b]);
        std::printf("%7.1f  queue %zu air %d push %.1f%s |%s\n", y.now, y.view.queue.size(), y.view.air, pushed, line.c_str(), aims.c_str());
        for (const auto& c : r.cuts)
            if (!c.went.empty() && !c.stopped) std::printf("         to %s: %.2f km/h, %.0f m past the third\n", c.went.c_str(), c.speed, c.after);
    };
    for (int i = 0; i < 9000 && y.view.gone < plan.size(); ++i) y.step(0.2, each);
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
    for (int i = 0; i < static_cast<int>(options.wait) && std::any_of(r.cuts.begin(), r.cuts.end(), [](const Rolled& c) { return !c.stopped; }); ++i) y.step(1.0, each);
    if (const auto there = std::find_if(hump.tracks.begin(), hump.tracks.end(), [&](const sg::Hump::Track& t) { return t.number == options.locomotive; }); there != hump.tracks.end()) {
        const auto brake = std::find_if(hump.brakes.begin(), hump.brakes.end(), [&](const sg::Hump::Brake& b) { return b.rest && std::find(b.tracks.begin(), b.tracks.end(), static_cast<std::uint16_t>(there - hump.tracks.begin())) != b.tracks.end(); });
        const auto up_now = [&] {
            return brake != hump.brakes.end() && std::any_of(brake->retarders.begin(), brake->retarders.end(), [&](const std::uint32_t rid) { return retarders->point(rid, 0)->setting > 0.0f; });
        };
        r.held = up_now();
        const auto told_back = [&](const std::string& words) { return static_cast<std::size_t>(std::count_if(y.journal.begin(), y.journal.end(), [&](const std::string& l) { return l.find(words) != std::string::npos; })); };
        r.back_before = told_back("Движение назад");
        auto put = server::made_train(y.route->cars({formats::ConsistEntry{.engine = true, .name = "RRT_TD_CHME3-4423", .folder = "RRT_TD_CHME3-4423"}}, 0.0f, 2700), 2700);
        const auto edge = in.at(there->section).edges.back();
        for (const auto& [node, spans] : binding.pieces)
            for (const auto& piece : spans) {
                if (piece.edge != edge) continue;
                put.node = node;
                put.forward = (hump.dir > 0) != piece.forward; // up the hump
                put.offset = put.forward ? piece.from + 25.0 : piece.to - 25.0;
            }
        const auto loco = y.game->add_train(std::move(put), error);
        check(loco && y.game->set_kind(*loco, 2, error) && y.game->traffic_speed(*loco, 5.0f / 3.6f, 0.3f, 0.3f, error) && y.game->traffic_couple(*loco, true, error) && y.game->traffic_go(*loco, true, error), "a locomotive for the cars: " + error);
        y.step(1.0);
        for (int i = 0; loco && i < 500; ++i) {
            if (i % 50 == 0) (void)y.game->traffic_go(*loco, true, error); // it stands when it has come to them
            y.step(0.2);
            r.against = r.against || up_now();
            for (const auto& p : y.game->train_places())
                if (p.id == *loco && p.cars > p.engines) r.drawn = std::max(r.drawn, std::abs(p.speed) * 3.6);
        }
        r.back_after = told_back("Движение назад с пути " + there->number);
    }
    // One after another: how long the switch where their ways part was free between them.
    for (std::size_t i = 0; i + 1 < r.cuts.size(); ++i)
        for (std::size_t j = i + 1; j < std::min(r.cuts.size(), i + 3); ++j) {
            const auto way = [&](const std::string& number) { return std::find_if(hump.tracks.begin(), hump.tracks.end(), [&](const sg::Hump::Track& t) { return t.number == number; })->way; };
            const auto one = way(r.cuts[i].task.track), other = way(r.cuts[j].task.track);
            for (std::size_t k = 0; k < std::min(one.size(), other.size()); ++k) {
                if (one[k] == other[k]) continue;
                const auto& section = in.at(in.at(one[k].sw).section).name;
                const auto before = r.cuts[i].on.find(section), after = r.cuts[j].on.find(section);
                if (before == r.cuts[i].on.end() || after == r.cuts[j].on.end()) break;
                const double gap = after->second.first - before->second.second;
                r.least_gap = std::min(r.least_gap, gap);
                char line[200];
                std::snprintf(line, sizeof line, "%zu (%dx%s to %s) - %zu (%dx%s to %s): switch %s, %.1f s", i + 1, r.cuts[i].task.cars, r.cuts[i].task.kind.c_str(), r.cuts[i].task.track.c_str(), j + 1, r.cuts[j].task.cars,
                              r.cuts[j].task.kind.c_str(), r.cuts[j].task.track.c_str(), in.at(one[k].sw).number.c_str(), gap);
                r.gaps.push_back(line);
                break;
            }
        }
    for (const auto& l : y.journal) {
        const auto any = [&](const std::initializer_list<const char*> parts) { return std::any_of(parts.begin(), parts.end(), [&](const char* part) { return l.find(part) != std::string::npos; }); };
        if (any({"можно не больше", "остановился на замедлителе", "Мало интервала", "вместо пути", "не остановится", "остановился на горке", "Движение назад", "ГАБ", "управлять вручную"})) r.alarms.push_back(l);
        else if (any({"скорость сцепки", "порожний", "воздух", "закрывается"})) r.notes.push_back(l);
    }
    for (const auto& [i, at] : warned) r.told.emplace_back(i, (let_go.contains(i) ? let_go.at(i) : y.now) - at);
    r.step_ms = y.host->step_ms();
    r.views = y.views - views;
    r.bytes = y.bytes - bytes;
    r.plain_views = y.plain_views - plain_views;
    r.plain_bytes = y.plain_bytes - plain_bytes;
    r.seconds = y.now - begun;
    r.ok = true;
    return r;
}

// What has come of it, a line a cut.
void print(const Rolling& r) {
    const auto number = [](const std::map<int, double>& list, const int p) {
        char text[16] = "    -";
        if (const auto it = list.find(p); it != list.end()) std::snprintf(text, sizeof text, "%5.1f", it->second);
        return std::string(text);
    };
    std::printf("   #  cars      t  track |  1: in   out |  2: in   out |  3: in   out | past 3, m | then\n");
    for (std::size_t i = 0; i < r.cuts.size(); ++i) {
        const auto& c = r.cuts[i];
        std::printf("  %2zu  %4d  %5s  %5s |", i + 1, c.task.cars, c.task.kind.c_str(), c.task.track.c_str());
        for (int p = 1; p <= 3; ++p) std::printf(" %s %s |", number(c.in, p).c_str(), number(c.out, p).c_str());
        std::printf(" %9.0f | ", c.after);
        if (!c.went.empty() && c.went != c.task.track) std::printf("WENT TO %s, ", c.went.c_str());
        if (c.joined >= 0.0) std::printf("came to the cars at %.1f km/h", c.joined);
        else if (c.stopped) std::printf("stopped%s, %.0f m to the end", c.rests ? " on the 4th" : "", c.to_end);
        else std::printf("still rolls at %.1f", c.speed);
        std::printf("%s\n", c.stood_over ? ", STOOD ON A RETARDER" : "");
    }
    std::printf("  pairs, the time between them:\n");
    for (const auto& g : r.gaps) std::printf("  %s\n", g.c_str());
    std::printf("  raised %d times, the least air %.2f, the least time between two %.1f s; a step of the host %.2f ms, the longest %.1f\n", r.raised, r.least_air / 100.0, r.least_gap, r.step_ms.first, r.step_ms.second);
    for (const auto& [i, s] : r.told) std::printf("  cut %zu was told of %.1f s before it was let go\n", i + 1, s);
    for (int p = 1; p <= 3; ++p) {
        std::printf("  over position %d, km/h more than reckoned:", p);
        for (const auto& l : r.left)
            if (l.position == p && l.aim > 0) std::printf(" %.1f", (l.now - l.aim) / 10.0);
        std::printf("\n");
    }
    for (const auto& l : r.left)
        if (l.aim > 0 && l.now > l.aim + 10) std::printf("  over position %d cut %u was to have %.1f km/h and had %.1f\n", l.position, l.cut, l.aim / 10.0, l.now / 10.0);
    std::printf("  shown as too fast %d; the console was told %zu times, %zu KB, in %.0f s (without the speeds %zu, %zu KB)\n", r.fast, r.views, r.bytes / 1024, r.seconds, r.plain_views, r.plain_bytes / 1024);
    if (r.stops > 0) std::printf("  the signal was closed %d times\n", r.stops);
    for (const auto& a : r.alarms) std::printf("  ! %s\n", a.c_str());
    for (const auto& a : r.notes) std::printf("    %s\n", a.c_str());
}

// Of a string "1x24:28 3x92:36 ...".
std::vector<Task> tasks_of(const std::string& text) {
    std::vector<Task> out;
    std::istringstream words(text);
    for (std::string w; words >> w;) {
        const auto x = w.find('x'), colon = w.find(':');
        if (x == std::string::npos || colon == std::string::npos) continue;
        out.push_back({std::atoi(w.c_str()), w.substr(colon + 1), w.substr(x + 1, colon - x - 1)});
    }
    return out;
}

// Of "28:5x24@300".
std::optional<Stands> stands_of(const std::string& w) {
    const auto colon = w.find(':'), x = w.find('x'), at = w.find('@');
    if (colon == std::string::npos || x == std::string::npos || at == std::string::npos) return std::nullopt;
    return Stands{w.substr(0, colon), w.substr(x + 1, at - x - 1), std::atoi(w.c_str() + colon + 1), std::atof(w.c_str() + at + 1)};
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
        Options options;
        for (int i = 5; i < argc; ++i) {
            const std::string word = argv[i];
            if (word.starts_with("first=")) options.first = std::atof(word.c_str() + 6);
            if (word.starts_with("third=")) options.third = std::atof(word.c_str() + 6);
            if (word.starts_with("interval=")) options.interval = std::atof(word.c_str() + 9);
            if (word.starts_with("air=")) options.air = std::atoi(word.c_str() + 4);
            if (word.starts_with("push=")) options.push = std::atof(word.c_str() + 5);
            if (word.starts_with("approach=")) options.approach = static_cast<std::size_t>(std::atoi(word.c_str() + 9));
            if (word.starts_with("force=")) options.force[std::atoi(word.c_str() + 6)] = std::atoi(word.c_str() + word.find(':') + 1);
            if (word.starts_with("stop=")) options.stop = std::atof(word.c_str() + 5);
            if (word == "snow") options.snow = true;
            if (word == "even") options.even = true;
            if (word == "slow") options.light = sg::Aspect::yellow;
            if (word == "fast") options.light = sg::Aspect::green;
            if (word == "tell") options.tell = true;
            if (word == "hand") options.automatic = false;
            if (word.starts_with("stand="))
                if (auto s = stands_of(word.substr(6))) options.stands.push_back(*s);
        }
        print(roll(argv[1], id, data, tasks_of(argc > 4 ? argv[4] : "1x24:28"), options));
        return failures == 0 ? 0 : 1;
    }
    Yard y(argv[1], id, data, [](sg::HumpFile& file) { file.push = {{{30}, {50}, {70}}}; });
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
    // What the game's signals show: the letter of the hump signal by «Назад» alone, and the white of every signal of the
    // approach track that faces away from the hump, those the interlocking has no name for too.
    {
        const auto& signals = *y.route->signals();
        const auto letter = [&] {
            const auto& items = y.host->line().binding.signal_items[ix(a.signal)];
            return std::any_of(signals.heads().begin(), signals.heads().end(), [&](const simulation::SignalHead& h) {
                return std::find(items.begin(), items.end(), h.track_item) != items.end() && simulation::head_says_back(h, signals.config());
            });
        };
        const auto whites = [&] {
            return std::count_if(signals.heads().begin(), signals.heads().end(), [&](const simulation::SignalHead& h) {
                const auto lit = h.type ? simulation::head_lights(h, signals.config()) : std::vector<simulation::LitLight>{};
                return lit.size() == 1 && lit.front().colour == simulation::LightColour::white;
            });
        };
        const auto before = whites();
        check(!letter(), "«Стоп»: a red without the letter");
        y.command(sg::LightHump{a.signal, sg::Aspect::white});
        y.step(1.0);
        check(letter(), "«Назад»: a red with the letter");
        const auto back = whites();
        std::printf("white signals: %d, by «Назад» %d\n", static_cast<int>(before), static_cast<int>(back));
        check(back > before, "«Назад»: the approach track's other signals are white");
        y.command(sg::LightHump{a.signal, sg::Aspect::red});
        y.step(1.0);
        check(!letter() && whites() == before, "«Стоп» after it: closed again, no letter");
    }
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
        const auto second = train(y, other, 80.0, 12);
        check(second.has_value(), "a train on the other approach track");
        if (!second) return 1;
        // Nobody says how fast: it goes as the hump signal's light says.
        check(y.game->set_kind(*second, 2, error), "the server's own train: " + error);
        cuts.clear();
        // The first one is so long that its front is on what both approach tracks share before its last car is over the crest.
        for (const auto& [track, cars] : {std::pair{"29", 6}, std::pair{"35", 1}, std::pair{"32", 1}, std::pair{"29", 4}})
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
        const auto speed = [&] {
            const auto all = y.game->train_places();
            const auto it = std::find_if(all.begin(), all.end(), [&](const auto& p) { return p.id == *second; });
            return it != all.end() ? it->speed * 3.6 : -1.0;
        };
        double fastest = 0.0;
        for (int i = 0; i < 2500 && y.view.gone < gone + 3; ++i) {
            y.step(0.2, hand);
            if (const auto head = y.st().signals[ix(other.signal)].shown; head == sg::Aspect::yellow && i > 50) fastest = std::max(fastest, speed());
        }
        check(fastest > 2.7 && fastest < 3.3, "pushed by the yellow light: " + std::to_string(fastest) + " km/h");
        check(y.view.gone == gone + 3, "three cuts have gone: " + std::to_string(y.view.gone - gone));
        y.command(sg::LightHump{other.signal, sg::Aspect::red});
        y.step(6.0, hand);
        check(std::abs(speed()) < 0.1, "«Стоп» stops it at once: " + std::to_string(speed()) + " km/h");
        y.step(54.0, hand);
        check(on("38") == 6, "«Замена»: six cars on 38 and not on 29: " + std::to_string(on("38")));
        const bool told_so = std::any_of(y.journal.begin(), y.journal.end(), [](const std::string& l) { return l.find("вместо пути 32") != std::string::npos; });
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
    // The retarders by themselves: empty and loaded, onto free tracks and to cars that stand there.
    {
        Options options;
        options.stands = {{"34", "24", 5, 300.0}, {"36", "92", 3, 60.0}};
        options.locomotive = "28";
        const auto r = roll(argv[1], id, data, tasks_of("3x24:28 2x92:34 3x24:29 2x24:30 3x92:36 4x24:31 3x92:35"), options);
        check(r.ok, "cuts are rolled");
        const auto what = [&](const Rolled& c) { return std::to_string(c.task.cars) + " cars of " + c.task.kind + " to track " + c.task.track + ": "; };
        for (const auto& c : r.cuts) {
            check(c.went == c.task.track, what(c) + "it went to " + c.went);
            check(c.stopped && (!c.stood_over || c.joined > 0.0), what(c) + "it has come to its place, not on the hump's own retarders");
            check(c.out.contains(2) && c.out.at(1) <= 25.1 && c.out.at(2) <= 25.1 && (!c.out.contains(3) || c.out.at(3) <= 25.1), what(c) + "it has left each at no more than it may");
            const bool others = c.task.track == "34" || c.task.track == "36";
            check(c.joined <= 4.0 && (c.joined > 0.0) == others, what(c) + "it came to the cars there at " + std::to_string(c.joined) + " km/h");
            if (!others) check(c.rests, what(c) + "it rests on the far retarder, " + std::to_string(c.to_end) + " m to the end");
        }
        check(r.least_gap > 1.0, "no cut has caught up with the one before it: " + std::to_string(r.least_gap) + " s");
        // The locomotive pushes the cars of track 28 up to the hump: that is told of once, and nothing else.
        check(r.back_before == 0 && r.back_after == 1, "the cars go back with the locomotive, not before it: told " + std::to_string(r.back_before) + " and " + std::to_string(r.back_after) + " times");
        const auto other = std::find_if(r.alarms.begin(), r.alarms.end(), [](const std::string& l) { return l.find("Движение назад") == std::string::npos; });
        check(other == r.alarms.end(), "nothing else to tell of: " + (other == r.alarms.end() ? std::string() : *other));
        check(r.least_air >= 550, "there is air enough: " + std::to_string(r.least_air));
        check(r.held && !r.against && r.drawn > 4.0, "the far retarder holds the cars and lets them go with a locomotive: " + std::string(r.held ? "held" : "not held") + (r.against ? ", raised against it" : "") + ", " + std::to_string(r.drawn) + " km/h");
        if (failures > 0) print(r);
    }
    // Single cars pushed fast: some would catch up. The ДСПГ who stops the humping 3 s after he is told to keeps them apart.
    {
        Options options;
        options.push = 0.0;
        options.light = sg::Aspect::green;
        options.stop = 3.0;
        const auto r = roll(argv[1], id, data, tasks_of("1x24:28 1x92:34 1x24:29 1x92:36 1x24:30 1x92:35"), options);
        check(r.ok && r.stops > 0, "told to stop: " + std::to_string(r.stops));
        for (const auto& c : r.cuts) check(c.went == c.task.track && c.joined <= 4.0, std::to_string(c.task.cars) + " of " + c.task.kind + " to track " + c.task.track + ": it went to " + c.went);
        check(r.least_gap > 1.0, "none has caught up: " + std::to_string(r.least_gap) + " s");
        if (failures > 0) print(r);
    }
    if (failures == 0) std::printf("the hump on a route: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
