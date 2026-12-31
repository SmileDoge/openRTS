// The signals of a zone lit by the interlocking (server/src/signalling_lights.hpp, docs/signalling-file.md) on Kuban:
// two stations and the stretch between them by a file made here for the installed map, as an author's mod would have it.
//
//   openrts_signalling_zone_test <game folder>
//   openrts_signalling_zone_test <game folder> masts [<route>...]
//       what every mast of the routes can show of what the interlocking may ask of it
//   openrts_signalling_zone_test <game folder> file <route> <zone> <station>[;…] <stretch:track>[;…]
//       the map's signalling.json5 with one zone
//   openrts_signalling_zone_test <game folder> words <route>
//       what a train gets of its signals by the map's scripts and by us, for the same lamps
//   openrts_signalling_zone_test <game folder> pointers <route> <routes at most>
//       the route indicators with the map's lights and with ours
//   openrts_signalling_zone_test <game folder> run <route> <minutes> <seed> <trains> [<station>[;…] <stretch:track>[;…]]
//       the exercise of signalling_compare_test with such a zone, "all" of the map or, without one, none: the step's time

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/signalling/review.hpp>
#include <openrts/signalling/signalling_file.hpp>

#include "../server/src/signalling_lights.hpp"
#include "signalling_exercise.hpp"
#include "test_temp.hpp"

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using server::MastLights;
using server::MastShow;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << std::endl;
    ++failures;
}

// A route with its interlocking, as a server starts it, and nobody on it.
struct Ground {
    decltype(server::ServerRoute::load({}, {}, std::declval<std::string&>(), {})) route;
    tests::Recorder rec;
    std::unique_ptr<server::GameServer> game;
    std::unique_ptr<server::SignallingRouteHost> host;
    std::vector<std::string> lines;
    std::string error;
    double now = 0.0;

    Ground(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data) {
        route = server::ServerRoute::load(root, id, error, data);
        if (!route || !route->signals()) return;
        server::ServerOptions options;
        options.route_id = id;
        options.counts = route->counts();
        options.consoles = true;
        game = std::make_unique<server::GameServer>(rec, options, route->network(), route->signals());
        game->set_content(&route->vfs(), route->route_path(), &route->route_database());
        game->set_station_routes(&route->station_routes());
        const auto corrections = sg::load_route_corrections(route->vfs(), id, &lines);
        host = server::SignallingRouteHost::start(*game, route->network(), route->signals(), route->route_database(), id, data, error, lines, &route->line(),
                                                  &route->level_crossings(), route->speed_limit(), &corrections);
    }
    [[nodiscard]] bool ok() const { return host != nullptr; }
    [[nodiscard]] const sg::Infrastructure& in() const { return *host->line().infra; }
    [[nodiscard]] const sg::State& st() const { return host->world().state(); }
    [[nodiscard]] simulation::SignalSystem& signals() { return *route->signals(); }
    void step(const double seconds) {
        for (int i = static_cast<int>(seconds / 0.05 + 0.5); i-- > 0;) {
            now += 0.05;
            game->tick(now);
            host->step(0.05);
            (void)game->take_log();
        }
    }
};

const sg::Actor server_actor{0, 0, sg::Role::server, {}};

// What a mast of the map shows, by the interlocking's name of its signal.
struct Look {
    Ground& g;
    server::RouteMasts all;
    explicit Look(Ground& ground) : g(ground), all(ground.host->world(), ground.host->line().binding, ground.signals()) {}
    [[nodiscard]] const server::RouteMasts::Mast* mast(const sg::SignalId id) const {
        for (const auto& m : all.masts())
            if (m.id == id) return &m;
        return nullptr;
    }
    [[nodiscard]] MastLights lights(const sg::SignalId id) const {
        const auto* m = mast(id);
        return m ? all.picture(*m) : MastLights{};
    }
    [[nodiscard]] std::string key(const sg::SignalId id) const { return server::lights_key(lights(id)); }
    [[nodiscard]] MastLights ours(const sg::SignalId id) const { return server::lights_of(g.st().signals[ix(id)].shown); }
    // The signals of a zone that show another thing than the interlocking has, but those whose mast cannot.
    [[nodiscard]] std::vector<std::string> wrong(const std::vector<sg::SignalId>& signals, const std::set<std::pair<sg::SignalId, sg::Aspect>>& cannot) const {
        std::vector<std::string> out;
        for (const auto id : signals) {
            const auto* m = mast(id);
            if (!m || cannot.contains({id, g.st().signals[ix(id)].shown})) continue;
            const auto picture = all.picture(*m), native = all.native_lights(g.st().signals[ix(id)].shown, m->code);
            // Without lamps (the back of a mast) no code and the red one's are one word.
            if (m->code && sg::permit_of(picture) == sg::MastPermit::closed && sg::permit_of(native) == sg::MastPermit::closed) continue;
            if (server::difference(picture, native) != server::Difference::none)
                out.push_back(all.full_name(id) + ": " + server::lights_key(picture) + ", the interlocking " + server::lights_key(native));
        }
        return out;
    }
    [[nodiscard]] std::set<std::pair<sg::SignalId, sg::Aspect>> unreachable(const std::vector<sg::SignalId>& signals) const {
        std::set<std::pair<sg::SignalId, sg::Aspect>> out;
        server::MastChoice choice(all, g.signals());
        for (const auto id : signals)
            if (const auto* m = mast(id))
                for (const auto aspect : choice.asked_of(*m))
                    if (const auto match = choice.show(*m, aspect).match; match != MastShow::Match::same && match != MastShow::Match::closed) out.emplace(id, aspect);
        return out;
    }
};

// A train standing with its head `metres` past a signal (before it: less than nought).
std::optional<std::uint32_t> stand(Ground& g, const sg::SignalId id, const double metres, const std::uint32_t number) {
    const auto& items = g.host->line().binding.signal_items[ix(id)];
    if (items.empty()) return std::nullopt;
    for (const auto& h : g.signals().heads()) {
        if (!h.placed || h.track_item != items.front()) continue;
        simulation::TrackTraveller at(g.route->network(), h.node, h.offset, metres < 0.0 ? !h.forward : h.forward);
        if (!at.move(std::abs(metres)).ok()) return std::nullopt;
        std::string consist, error;
        for (const auto& name : g.route->consist_names())
            if (name.find("ED9M-0032 8 vag") != std::string::npos) consist = name;
        if (consist.empty() && !g.route->consist_names().empty()) consist = g.route->consist_names().front();
        auto made = server::train_at(*g.route, consist, {.node = at.node(), .offset = at.offset(), .forward = metres < 0.0 ? !at.forward() : at.forward()}, number, error);
        const auto train = made ? g.game->add_train(std::move(*made), error) : std::nullopt;
        if (!train) std::cerr << "no train at " << g.in().at(id).key << ": " << error << '\n';
        return train;
    }
    return std::nullopt;
}

// A route set and open; none: it did not.
std::optional<sg::RouteInstanceId> open(Ground& g, const sg::RouteId id, const double seconds = 15.0) {
    const auto& r = g.in().at(id);
    (void)g.host->room().simulator().submit(server_actor, sg::SetRoute{.start = r.start, .kind = r.kind, .route = id});
    for (double t = 0.0; t < seconds; t += 0.2) {
        g.step(0.2);
        for (const auto& i : g.st().routes)
            if (i.route == id && i.signal_open) {
                const auto opened = i.id;
                g.step(0.3); // the map's signals before it follow
                return opened;
            }
    }
    return std::nullopt;
}
void cancel(Ground& g, const double seconds = 240.0) {
    for (double t = 0.0; t < seconds && !g.st().routes.empty(); t += 1.0) {
        const auto list = g.st().routes;
        for (const auto& i : list)
            if (i.phase != sg::Phase::cancelling) (void)g.host->room().simulator().submit(server_actor, sg::CancelRoute{i.id});
        g.step(1.0);
    }
}

std::string file_text(const sg::SignallingBase& base, const std::string& zone, const std::vector<std::string>& stations, const std::vector<std::string>& tracks) {
    const auto list = [](const std::vector<std::string>& names) {
        std::string text;
        for (const auto& n : names) text += (text.empty() ? "\"" : ", \"") + n + "\"";
        return text;
    };
    return "{\n    format: \"openrts.signalling\", version: 1,\n    profile: \"cis\",\n    base: {\n        tdb: \"" + base.tdb + "\",\n        world: \"" + base.world +
           "\",\n        sigcfg: \"" + base.sigcfg + "\",\n    },\n    zones: [\n        {\n            name: \"" + zone + "\",\n            stations: [" + list(stations) +
           "],\n            tracks: [" + list(tracks) + "],\n        },\n    ],\n}\n";
}

std::string file_text(Ground& g, const std::string& zone, const std::vector<std::string>& stations, const std::vector<std::string>& tracks) {
    return file_text(sg::signalling_base(g.route->vfs(), g.route->route_path()), zone, stations, tracks);
}

std::vector<std::string> split(const std::string& text) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at <= text.size();) {
        const auto end = std::min(text.find(';', at), text.size());
        if (end > at) out.push_back(text.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

const char* word(const MastShow::Match match) {
    switch (match) {
    case MastShow::Match::same: return "same";
    case MastShow::Match::closed: return "closed";
    case MastShow::Match::stricter: return "stricter";
    case MastShow::Match::none: return "none";
    }
    return "?";
}

// Every mast of a route against every aspect the interlocking may ask of it.
void masts(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data) {
    Ground g(root, id, data);
    if (!g.ok()) {
        std::cout << id << ": " << g.error << '\n';
        return;
    }
    g.step(1.0);
    const server::RouteMasts all(g.host->world(), g.host->line().binding, g.signals());
    server::MastChoice choice(all, g.signals());
    std::map<std::string, std::size_t> by_match;
    std::map<std::string, std::pair<std::size_t, std::string>> groups;
    std::size_t bare = 0;
    for (const auto& mast : all.masts()) {
        const auto heads = choice.heads(mast);
        if (heads.empty()) ++bare;
        std::string types;
        for (const auto h : heads) types += (types.empty() ? "" : " + ") + g.signals().heads()[h].type->name;
        for (const auto aspect : choice.asked_of(mast)) {
            const auto show = choice.show(mast, aspect);
            ++by_match[word(show.match)];
            if (show.match == MastShow::Match::same || show.match == MastShow::Match::closed) continue;
            auto& group = groups[std::string(word(show.match)) + ": " + g.in().at(mast.id).lenses + " [" + types + "] no " + server::lights_key(server::lights_of(aspect)) + ", instead " +
                                 server::lights_key(show.lights)];
            ++group.first;
            group.second = all.full_name(mast.id);
        }
    }
    std::cout << id << ": masts " << all.masts().size() << ", without heads to light " << bare;
    for (const auto& [name, n] : by_match) std::cout << ", " << name << ' ' << n;
    std::cout << '\n';
    for (const auto& [name, group] : groups) std::cout << "  " << group.first << " x " << name << " (" << group.second << ")\n";
}

// --- Kuban: Титаровка, Ведмидивка and the two tracks between them

constexpr const char* kuban = "kuban_rts";
const std::vector<std::string> two_stations{"Титаровка", "Ведмидивка"};
const std::vector<std::string> two_tracks{"Титаровка — Ведмидивка:I", "Титаровка — Ведмидивка:II"};

const server::SignallingLights& light(Ground& g, const std::vector<std::string>& stations, const std::vector<std::string>& tracks) {
    std::vector<std::string> errors, lines;
    const auto text = file_text(g, "Полигон", stations, tracks);
    const auto file = sg::parse_signalling_file(text, errors);
    for (const auto& e : errors) check(false, "the file made for the map is read: " + e);
    if (file) {
        check(sg::base_differences(file->base, sg::signalling_base(g.route->vfs(), g.route->route_path())).empty(), "its base is this map");
        g.host->set_zones(*file, true, lines);
    }
    check(g.host->lights() && g.host->lights()->totals().zones == 1, "the zone is lit by openRTS");
    if (!g.host->lights()) {
        for (const auto& l : lines) std::cerr << l << '\n';
        std::exit(1);
    }
    return *g.host->lights();
}

sg::SignalId signal(const Ground& g, const std::string& key) {
    const auto id = g.in().signal(key);
    check(id != sg::SignalId::none, "the map has " + key);
    return id;
}
// The block signal of a stretch's track right before a signal.
sg::SignalId before(const Ground& g, const sg::SignalId next) {
    for (std::size_t i = 0; i < g.in().signals.size(); ++i)
        if (const auto& s = g.in().signals[i]; s.kind == sg::SignalKind::block && s.block_next == next && !s.als_only) return static_cast<sg::SignalId>(i);
    return sg::SignalId::none;
}
std::optional<sg::RouteId> route(const Ground& g, const sg::SignalId from, const std::function<bool(const sg::Route&)>& wanted) {
    for (const auto id : g.in().routes_from(from))
        if (wanted(g.in().at(id))) return id;
    return std::nullopt;
}

// The table «Проверки границы», its cases with the entry signals of Ведмидивка and the exit ones onto the map's track.
void border(const std::filesystem::path& root, const std::filesystem::path& data) {
    Ground g(root, kuban, data / "border");
    if (!g.ok()) return check(false, "Kuban's interlocking: " + g.error);
    const auto& in = g.in();
    const auto& lights = light(g, two_stations, two_tracks);
    const Look look(g);
    g.step(3.0);
    const auto entry = signal(g, "Ведмидивка:Ч"), legacy = before(g, entry);
    check(legacy != sg::SignalId::none && !lights.lights(legacy) && lights.lights(entry), "a block signal of the map's stands before an entry signal of ours");
    if (failures != 0) return;

    // The map's block signal before our entry one.
    check(look.key(entry) == "R" && look.key(legacy) == "Y", "our entry signal closed: the map's before it yellow, not red (" + look.key(entry) + ", " + look.key(legacy) + ")");
    const auto entry_unit = *g.host->unit_of(static_cast<std::uint32_t>(entry));
    check(g.signals().unit_aspect(entry_unit) == formats::SignalAspect::stop_and_proceed, "our red is STOP_AND_PROCEED for the scripts");
    const auto straight = route(g, entry, [](const sg::Route& r) { return r.kind == sg::RouteKind::train && !r.diverging; });
    const auto aside = route(g, entry, [](const sg::Route& r) { return r.kind == sg::RouteKind::train && r.diverging; });
    check(straight && aside, "it has a route straight on and one aside");
    if (straight && open(g, *straight)) check(look.key(entry) == "Y" && look.key(legacy) == "G", "one yellow: the map's green (" + look.key(entry) + ", " + look.key(legacy) + ")");
    else check(false, "the straight route opens");
    // How late it is told: a step of the interlocking's, 0,1 s.
    cancel(g);
    check(look.key(entry) == "R" && look.key(legacy) == "Y", "cancelled: closed again, both");
    if (aside && open(g, *aside)) check(look.key(entry) == "Y Y" && look.key(legacy) == "Y*", "two yellows: the map's yellow flashing (" + look.key(entry) + ", " + look.key(legacy) + ")");
    else check(false, "the route aside opens");
    cancel(g);

    // Our exit signal onto the map's track: the block signal past it is read by its lamps.
    sg::RouteId out = sg::RouteId::none;
    for (std::size_t i = 0; i < in.table_routes(); ++i) {
        const auto& r = in.routes[i];
        if (r.kind == sg::RouteKind::train && r.cls == sg::RouteClass::departure && in.at(r.start).station == in.station("Ведмидивка") && r.block_signal != sg::SignalId::none &&
            in.at(r.block_signal).kind == sg::SignalKind::block && !in.at(r.block_signal).als_only && !lights.lights(r.block_signal) && !r.diverging)
            out = static_cast<sg::RouteId>(i);
    }
    check(out != sg::RouteId::none, "an exit signal of ours looks at a block signal of the map's");
    if (out == sg::RouteId::none) return;
    const auto exit = in.at(out).start, first = in.at(out).block_signal, second = in.at(first).block_next;
    check(open(g, out).has_value(), "the departure opens");
    check(look.key(first) == "G" && look.key(exit) == "G", "the track free: green (" + look.key(exit) + ", the map's " + look.key(first) + ")");
    const auto train = stand(g, first, 400.0, 2001);
    g.step(1.0);
    check(train && look.key(first) == "R" && look.key(exit) == "Y", "its second block taken: yellow (" + look.key(exit) + ", the map's " + look.key(first) + ")");
    std::string error;
    if (train) check(g.game->remove_train(*train, error), error);
    const auto farther = stand(g, second, 400.0, 2003);
    g.step(1.0);
    check(farther && look.key(first) == "Y" && look.key(exit) == "G", "the third one taken: green, the map's yellow (" + look.key(exit) + ", " + look.key(first) + ")");
    if (farther) check(g.game->remove_train(*farther, error), error);
    // The map shows less than we have of its signal (a dispatcher holds it closed): the stricter counts, and it is told.
    const auto first_unit = g.signals().unit_of_item(g.host->line().binding.signal_items[ix(first)].front());
    g.step(1.0);
    const auto cases = lights.totals().cases;
    g.signals().hold_aspect(*first_unit, formats::SignalAspect::stop_and_proceed, true);
    g.step(4.0);
    check(look.key(first) == "R" && look.key(exit) == "Y", "the map's signal held closed: ours goes by it (" + look.key(exit) + ")");
    check(lights.totals().cases == cases + 1 && lights.totals().differ == 1, "... told once");
    g.signals().set_unit_mode(*first_unit, simulation::UnitMode::automatic);
    g.step(1.0);
    check(look.key(exit) == "G" && lights.totals().differ == 0, "... and green again as it goes back");
    cancel(g);

    // A train with its tail on the border: past our entry signal, its tail before it.
    const auto over = stand(g, entry, 60.0, 2005);
    g.step(1.0);
    check(over && look.key(entry) == "R" && look.key(legacy) == "R", "the tail on the border at our entry signal: both signals behind it are closed (" + look.key(entry) + ", " + look.key(legacy) + ")");
    if (over) check(g.game->remove_train(*over, error), error);
    const auto left = stand(g, first, 60.0, 2007);
    g.step(1.0);
    check(left && look.key(first) == "R" && look.key(exit) == "R", "the tail at the map's first signal: it and our exit signal are closed");
    if (left) check(g.game->remove_train(*left, error), error);
    g.step(2.0);

    // The zone under a train, with a route set: its lights do not go over; free, they do.
    const auto taken = stand(g, entry, 200.0, 2009);
    g.step(1.0);
    check(!lights.busy(0).empty(), "a train on it: busy (" + lights.busy(0) + ")");
    (void)g.host->light_zones(false, {});
    check(lights.zones()[0].on, "... and its lights stay ours");
    if (taken) check(g.game->remove_train(*taken, error), error);
    g.step(2.0);
    check(aside && open(g, *aside).has_value(), "a route is set");
    (void)g.host->light_zones(false, {});
    check(lights.zones()[0].on, "a route set: the lights stay ours (" + lights.busy(0) + ")");
    cancel(g);
    check(lights.busy(0).empty(), "nothing on it: it may go over (" + lights.busy(0) + ")");
    (void)g.host->light_zones(false, {});
    check(!lights.zones()[0].on && lights.totals().heads == 0, "the map lights it");
    g.step(2.0);
    if (straight && open(g, *straight)) check(look.key(entry) == "Y" && look.key(legacy) == "G", "... by its scripts, as before (" + look.key(entry) + ", " + look.key(legacy) + ")");
    cancel(g);
    (void)g.host->light_zones(true, {});
    g.step(1.0);
    check(lights.zones()[0].on && look.key(entry) == "R", "and ours again");
    // The dispatcher's own hand is refused in it.
    const auto item = in.at(entry).station == sg::StationId::none ? 0u : g.host->line().binding.signal_items[ix(entry)].front();
    error.clear();
    check(!g.game->set_signal(item, formats::SignalAspect::clear_2, error) && !error.empty() && look.key(entry) == "R", "an aspect picked by hand is refused: " + error);
}

// Our block signals before the map's entry signals: a zone of one stretch's tracks and no station; the direction
// turned on a track of ours between two stations of the map's.
void middle(const std::filesystem::path& root, const std::filesystem::path& data) {
    Ground g(root, kuban, data / "middle");
    if (!g.ok()) return check(false, "Kuban's interlocking: " + g.error);
    const auto& in = g.in();
    const auto& lights = light(g, {}, two_tracks);
    const Look look(g);
    g.step(3.0);
    const auto entry = signal(g, "Титаровка:Ч"), ours = before(g, entry);
    check(ours != sg::SignalId::none && lights.lights(ours) && !lights.lights(entry), "a block signal of ours stands before an entry signal of the map's");
    if (ours == sg::SignalId::none) return;
    check(look.key(entry) == "R" && look.key(ours) == "Y", "it is closed: ours yellow (" + look.key(entry) + ", " + look.key(ours) + ")");
    const auto straight = route(g, entry, [](const sg::Route& r) { return r.kind == sg::RouteKind::train && !r.diverging; });
    const auto aside = route(g, entry, [](const sg::Route& r) { return r.kind == sg::RouteKind::train && r.diverging; });
    if (straight && open(g, *straight)) check(look.key(entry) == "Y" && look.key(ours) == "G", "one yellow: ours green (" + look.key(entry) + ", " + look.key(ours) + ")");
    else check(false, "the straight route opens");
    cancel(g);
    if (aside && open(g, *aside)) check(look.key(entry) == "Y Y" && look.key(ours) == "Y*", "two yellows: ours yellow flashing (" + look.key(entry) + ", " + look.key(ours) + ")");
    else check(false, "the route aside opens");
    cancel(g);
    check(look.key(ours) == "Y", "closed again: yellow");

    // The direction.
    const auto stretch = in.stretch("Титаровка — Ведмидивка");
    const auto& track = in.at(stretch).tracks[0];
    const auto dir = g.st().stretches[ix(stretch)][0].dir;
    const auto lit = [&](const int way) {
        std::size_t burning = 0, all = 0;
        for (const auto id : track.signals)
            if (in.at(id).kind == sg::SignalKind::block && !in.at(id).als_only && in.at(id).dir == way) {
                ++all;
                if (!look.lights(id).dark()) ++burning;
            }
        return std::pair{burning, all};
    };
    check(lit(dir).first == lit(dir).second && lit(dir).second > 10, "every signal of the track's direction burns");
    const auto turn = [&] {
        const auto was = g.st().stretches[ix(stretch)][0].dir;
        (void)g.host->room().simulator().submit(server_actor, sg::ChangeDirection{stretch, 0});
        for (int i = 0; i < 60 && (g.st().stretches[ix(stretch)][0].dir == was || g.st().stretches[ix(stretch)][0].changing_until != 0); ++i) g.step(1.0);
        g.step(1.0);
        return g.st().stretches[ix(stretch)][0].dir != was;
    };
    check(turn(), "the direction is changed");
    check(lit(dir).first == 0, "the opposing signals are dark (" + std::to_string(lit(dir).first) + " of " + std::to_string(lit(dir).second) + " burn)");
    check(look.wrong(lights.zones()[0].zone.signals, {}).empty(), "... as the interlocking has it");
    check(turn(), "and back");
    check(lit(dir).first == lit(dir).second, "they burn again, all of them (" + std::to_string(lit(dir).first) + " of " + std::to_string(lit(dir).second) + ")");
}

// Every route of both stations set, open and cancelled: what burns is what the interlocking has, at every step.
void every_route(const std::filesystem::path& root, const std::filesystem::path& data) {
    Ground g(root, kuban, data / "routes");
    if (!g.ok()) return check(false, "Kuban's interlocking: " + g.error);
    const auto& in = g.in();
    const auto& lights = light(g, two_stations, two_tracks);
    const Look look(g);
    const auto& signals = lights.zones()[0].zone.signals;
    const auto cannot = look.unreachable(signals);
    std::size_t opened = 0, shunting = 0, refused = 0;
    std::set<std::string> wrong;
    std::set<sg::Aspect> seen;
    const auto watch = [&](const double seconds) {
        for (double t = 0.0; t < seconds; t += 0.1) {
            g.step(0.1);
            for (const auto& w : look.wrong(signals, cannot)) wrong.insert(w);
            for (const auto id : signals) seen.insert(g.st().signals[ix(id)].shown);
        }
    };
    watch(2.0);
    for (std::size_t i = 0; i < in.table_routes(); ++i) {
        const auto& r = in.routes[i];
        if ((r.station != in.station(two_stations[0]) && r.station != in.station(two_stations[1])) || r.beyond_entry) continue;
        (void)g.host->room().simulator().submit(server_actor, sg::SetRoute{.start = r.start, .kind = r.kind, .route = static_cast<sg::RouteId>(i)});
        const auto now_open = [&] {
            return std::any_of(g.st().routes.begin(), g.st().routes.end(), [&](const sg::RouteInstance& x) { return x.route == static_cast<sg::RouteId>(i) && x.signal_open; });
        };
        for (double t = 0.0; t < 20.0 && !now_open(); t += 0.5) watch(0.5);
        if (now_open()) {
            ++(r.kind == sg::RouteKind::shunting ? shunting : opened);
            watch(0.3);
        } else ++refused;
        for (int k = 0; k < 60 && !g.st().routes.empty(); ++k) {
            for (const auto& x : std::vector(g.st().routes))
                if (x.phase != sg::Phase::cancelling) (void)g.host->room().simulator().submit(server_actor, sg::CancelRoute{x.id});
            watch(0.5);
        }
    }
    std::cout << "every route of the two stations: train " << opened << ", shunting " << shunting << ", not opened " << refused << "; aspects seen " << seen.size() << "; lights a mast cannot show "
              << cannot.size() << '\n';
    check(opened > 50 && shunting > 50, "the routes open");
    check(wrong.empty(), "what burns is what the interlocking has: " + (wrong.empty() ? std::string() : *wrong.begin() + " and " + std::to_string(wrong.size() - 1) + " more"));
}

// The route indicators stay the scripts': the same routes with the map's lights and with ours, the whole map a zone, and
// what every indicator shows with each of them set and after its cancel.
void pointers(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const std::size_t most) {
    std::array<std::vector<std::string>, 2> shown;
    std::size_t masts = 0, own = 0, tried = 0, open = 0, burning = 0;
    for (const bool ours : {false, true}) {
        Ground g(root, id, data / (ours ? "pointers_ours" : "pointers_map"));
        if (!g.ok()) return check(false, id + "'s interlocking: " + g.error);
        const auto& in = g.in();
        std::vector<std::string> stations, tracks, errors, lines;
        for (const auto& s : in.stations) stations.push_back(s.name);
        for (const auto& s : in.stretches)
            for (const auto& k : s.tracks) tracks.push_back(s.name + ":" + k.name);
        const auto file = sg::parse_signalling_file(file_text(g, "All", stations, tracks), errors);
        if (!file) return check(false, "the file is read");
        g.host->set_zones(*file, ours, lines);
        g.step(1.0);
        const Look look(g);
        server::MastChoice choice(look.all, g.signals());
        std::map<sg::SignalId, std::vector<std::uint32_t>> heads;
        masts = own = tried = open = burning = 0;
        for (const auto& m : look.all.masts()) {
            const auto lit = choice.heads(m);
            for (const auto& h : m.heads) {
                const auto& type = *g.signals().heads()[h.head].type;
                if (type.function != formats::SignalFunction::info || std::find(lit.begin(), lit.end(), h.head) != lit.end() || type.lights.size() < 3) continue;
                heads[m.id].push_back(h.head);
            }
            if (!heads.contains(m.id)) continue;
            ++masts;
            if (lit.empty()) ++own;
        }
        const auto note = [&](const std::string& when) {
            std::string text = when;
            for (const auto& [signal, list] : heads)
                for (const auto h : list) {
                    const auto& head = g.signals().heads()[h];
                    if (head.draw_state > 0.0f) ++burning;
                    text += " " + std::to_string(static_cast<int>(head.state)) + "/" + std::to_string(static_cast<int>(head.draw_state));
                }
            shown[ours ? 1 : 0].push_back(std::move(text));
        };
        note("at the start:");
        for (std::size_t i = 0; i < in.table_routes() && tried < most; ++i) {
            const auto& r = in.routes[i];
            if (r.kind == sg::RouteKind::shunting || r.beyond_entry || (!heads.contains(r.start) && !heads.contains(r.block_signal))) continue;
            ++tried;
            (void)g.host->room().simulator().submit(server_actor, sg::SetRoute{.start = r.start, .kind = r.kind, .route = static_cast<sg::RouteId>(i)});
            g.step(12.0);
            if (std::any_of(g.st().routes.begin(), g.st().routes.end(), [](const sg::RouteInstance& x) { return x.signal_open; })) ++open;
            note(in.at(r.station).name + " " + r.name + ":");
            cancel(g);
            g.step(1.0);
            note(in.at(r.station).name + " " + r.name + " cancelled:");
        }
    }
    std::size_t other = 0;
    for (std::size_t i = 0; i < std::min(shown[0].size(), shown[1].size()); ++i)
        if (shown[0][i] != shown[1][i] && ++other <= 6) std::cout << "  the map's: " << shown[0][i].substr(0, 300) << "\n  ours:      " << shown[1][i].substr(0, 300) << '\n';
    std::cout << id << ", the route indicators: masts " << masts << ", of them on their own " << own << "; routes tried " << tried << ", opened " << open << ", an indicator burning " << burning
              << " times; other than with the map's lights " << other << " of " << shown[1].size() << '\n';
    check(masts == 0 || (shown[0].size() == shown[1].size() && other == 0), id + ": the route indicators show what they do with the map's lights");
}

// A burnt lamp and the invitation, on an interlocking of the test's own: the server's line has no lamp faults.
void lamps(const std::filesystem::path& root, const std::filesystem::path& data) {
    Ground g(root, kuban, data / "lamps");
    if (!g.ok()) return check(false, "Kuban's interlocking: " + g.error);
    g.step(1.0);
    sg::World world(g.host->line().infra, g.host->world().settings(), 28);
    std::vector<std::string> errors;
    std::vector<std::string> notes;
    const auto file = sg::parse_signalling_file(file_text(g, "Полигон", two_stations, two_tracks), errors);
    if (!file) return check(false, "the file is read");
    server::SignallingLights lights(world, g.host->line().binding, g.signals(), sg::resolve_zones(*file, g.in(), notes), {});
    sg::Field field;
    sg::TickOutput out;
    const auto run = [&](const int ticks) {
        for (int i = 0; i < ticks; ++i) {
            lights.see(field.seen);
            world.tick(field, out);
            lights.light();
        }
        g.signals().update({}, 0.1f);
    };
    run(5);
    lights.set(0, true);
    const server::RouteMasts all(world, g.host->line().binding, g.signals());
    const auto key = [&](const sg::SignalId id) {
        for (const auto& m : all.masts())
            if (m.id == id) return server::lights_key(all.picture(m));
        return std::string("?");
    };
    const auto entry = signal(g, "Титаровка:Ч"), ours = before(g, entry), earlier = before(g, ours);
    run(5);
    check(key(entry) == "R" && key(ours) == "Y" && key(earlier) == "G", "all whole: " + key(entry) + ", " + key(ours) + ", " + key(earlier));
    field.lamp_faults = {{ours, sg::LampFault::permissive}};
    run(3);
    check(key(ours) == "R" && key(earlier) == "Y", "its yellow burnt out: red, the one before it yellow (" + key(ours) + ", " + key(earlier) + ")");
    field.lamp_faults = {{entry, sg::LampFault::red}};
    run(3);
    check(key(entry) == "-", "the entry signal's red burnt out: dark (" + key(entry) + ")");
    std::cout << "a red burnt out: the entry signal " << key(entry) << ", the block one before it " << key(ours) << ", the one before that " << key(earlier) << '\n';
    field.lamp_faults.clear();
    run(3);
    check(key(entry) == "R" && key(ours) == "Y" && key(earlier) == "G", "whole again");
    // The invitation: held by its command.
    const auto reception = route(g, entry, [](const sg::Route& r) { return r.kind == sg::RouteKind::train && !r.diverging; });
    if (!reception) return check(false, "the entry signal has a route");
    std::uint64_t token = 0;
    for (int i = 0; i < 60; ++i) {
        sg::Command call;
        call.id = 1000u + static_cast<std::uint64_t>(i);
        call.actor = server_actor;
        call.body = sg::Invitation{.signal = entry, .end = {.section = g.in().at(*reception).destination}, .held = i > 1};
        call.reason = "test";
        call.confirm = token;
        world.submit(call);
        run(1);
        for (const auto& r : out.replies) {
            if (r.confirm_token != 0) token = r.confirm_token;
            if (r.outcome == sg::Outcome::refused && i < 3) std::cerr << "invitation refused: " << sg::describe(r.reasons, g.in(), &world.state()) << '\n';
        }
        run(1);
    }
    const auto unit = *g.host->unit_of(static_cast<std::uint32_t>(entry));
    check(key(entry) == "R W*" && g.signals().unit_aspect(unit) == formats::SignalAspect::stop_and_proceed, "the invitation: the red and the white flashing, closed for the scripts (" + key(entry) + ")");
    run(20);
    check(key(entry) == "R", "let go: red alone");
}

// What a train gets of a signal (SignalSystem::positions, the КЛУБ, the ЭК and the DLLs): of each kind of heads the
// highest aspect, and the speed of the obeyed head that has it.
struct TrainCode {
    std::array<int, 4> aspect{};
    int highest = 0;
    float speed = -1.0f;
    bool operator==(const TrainCode&) const = default;
    void add(const formats::SignalType& type, const int state, const float head_speed) {
        const int function = static_cast<int>(type.function);
        const int slot = function == 1 ? 0 : function == 3 ? 1 : function == 2 ? 2 : function == 5 ? 3 : -1;
        if (slot >= 0) aspect[static_cast<std::size_t>(slot)] = std::max(aspect[static_cast<std::size_t>(slot)], state);
        if (function != 1 || highest >= state) return;
        highest = state;
        if (head_speed > speed || head_speed < 0.0f) speed = head_speed;
    }
    [[nodiscard]] std::string text() const {
        std::string out;
        for (const auto a : aspect) out += std::to_string(a) + " ";
        return out + "at " + std::to_string(speed);
    }
};

// The aspects the neighbours' scripts, the cabs and the DLLs get: with the map's own lights, wherever its lamps are what
// the interlocking has too, ours for these lamps is what its script gave.
void same_words(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data) {
    std::unique_ptr<server::RouteMasts> all;
    std::unique_ptr<server::MastChoice> choice;
    simulation::SignalSystem* heads = nullptr;
    std::size_t looked = 0, same_units = 0, strongest = 0, codes = 0, same_codes = 0, held_codes = 0, same_held = 0, open_red = 0;
    std::map<std::string, std::size_t> other, other_codes;
    std::set<sg::Aspect> coded;
    double next = 0.0;
    const auto started = [&](server::SignallingRouteHost& host, server::GameServer&, double) {
        all = std::make_unique<server::RouteMasts>(host.world(), host.line().binding, *heads);
        choice = std::make_unique<server::MastChoice>(*all, *heads);
    };
    const auto stepped = [&](server::SignallingRouteHost& host, server::GameServer&, const double now) {
        if (now < next) return;
        next = now + 1.0;
        for (const auto& mast : all->masts()) {
            const auto shown = host.world().state().signals[ix(mast.id)].shown;
            if (mast.code || !(all->picture(mast) == server::lights_of(shown))) continue;
            const auto show = choice->show(mast, shown);
            if (show.match != MastShow::Match::same || show.heads.empty()) continue;
            ++looked;
            int ours = 0, theirs = 0, our_least = 9, their_least = 9;
            for (const auto& h : show.heads) {
                const auto state = static_cast<int>(heads->heads()[h.head].state);
                ours = std::max(ours, static_cast<int>(h.aspect));
                theirs = std::max(theirs, state);
                our_least = std::min(our_least, static_cast<int>(h.aspect));
                their_least = std::min(their_least, state);
            }
            // Open by the script under its own red lens (counted below, open_red): closed is what we say there.
            const bool red_open = theirs > 1 && ours <= 1 && sg::permit_of(show.lights) == sg::MastPermit::closed;
            if (ours == theirs || red_open) ++strongest;
            // By unit, its heads in their order, as a train's chain reads them.
            std::map<std::uint32_t, std::vector<const MastShow::Head*>> units;
            for (const auto& h : show.heads) units[heads->heads()[h.head].object].push_back(&h);
            for (auto& [object, of] : units) {
                std::sort(of.begin(), of.end(), [](const auto* a, const auto* b) { return a->head < b->head; });
                TrainCode code, script;
                for (const auto* h : of) {
                    const auto& head = heads->heads()[h->head];
                    code.add(*head.type, static_cast<int>(h->aspect), h->speed);
                    script.add(*head.type, static_cast<int>(head.state), head.speed);
                }
                const auto unit = heads->unit_of_item(heads->heads()[of.front()->head].track_item);
                const bool held = unit && heads->unit_held(*unit);
                // A type that draws its white by the red lens: its script says "open" under a red light. We say closed.
                if (script.highest > 1 && sg::permit_of(show.lights) == sg::MastPermit::closed) {
                    ++open_red;
                    if (code.highest > 1) ++other_codes["open under a red of ours: " + all->full_name(mast.id)];
                    continue;
                }
                ++(held ? held_codes : codes);
                coded.insert(shown);
                if (code == script) ++(held ? same_held : same_codes);
                else {
                    std::string of_heads;
                    for (const auto* h : of) {
                        const auto& head = heads->heads()[h->head];
                        of_heads += " " + head.type->name + " " + std::to_string(static_cast<int>(h->aspect)) + "/" + std::to_string(h->draw_state) + " (script " + std::to_string(static_cast<int>(head.state)) + "/" +
                                    std::to_string(static_cast<int>(head.draw_state)) + (heads->route_set(h->head) != 0 ? ", its way set now)" : ", no way now)");
                    }
                    ++other_codes[all->full_name(mast.id) + (held ? " (held) " : " (by its script) ") + server::lights_key(show.lights) + ": ours " + code.text() + ", the script " + script.text() + ";" + of_heads];
                }
            }
            if (ours == theirs && our_least == their_least) ++same_units;
            else {
                std::string types;
                for (const auto& h : show.heads) types += (types.empty() ? "" : " + ") + heads->heads()[h.head].type->name;
                ++other[server::lights_key(show.lights) + " [" + types + "]: ours " + std::to_string(ours) + "/" + std::to_string(our_least) + ", the script " + std::to_string(theirs) + "/" +
                        std::to_string(their_least)];
            }
        }
    };
    const auto r = tests::exercise(root, id, data / "words", false, 10.0, 28, 8, started, stepped, &heads);
    if (!r.ran) return check(false, "the exercise runs: " + r.error);
    print(r, id + " by the map's lights");
    std::cout << "the same lamps by the map and by us, looked at " << looked << ", the same aspects " << same_units << '\n';
    for (const auto& [what, n] : other) std::cout << "  " << n << " x " << what << '\n';
    std::cout << "what a train gets of them (the aspects by kind, the speed): " << codes << " times, the same " << same_codes << "; of lights the server holds " << held_codes << ", the same " << same_held << "; open by the script under a red lamp " << open_red
              << ", aspects seen " << coded.size() << '\n';
    for (const auto& [what, n] : other_codes) std::cout << "  " << n << " x " << what << '\n';
    check(codes > 100000 && same_codes == codes, "the codes and speeds a train gets are the script's, for the same lamps");
    check(held_codes > 1000 && same_held == held_codes, "... and those of a light the server holds on a head");
    check(looked > 100000 && strongest == looked, "the strongest aspect of a mast's heads is the script's, for the same lamps");
    // A closed mast's heads with no way set past them are red or dark by the junctions, and a script left alone keeps
    // what it had when they were thrown: the least of them may be another.
    check(same_units * 100 >= looked * 98, "... and so is the weakest one, but of a closed mast now and then");
}

// Traffic through a zone and over its borders, dispatchers' work in it: at every step of the interlocking what burns in
// the zone is what it has.
struct Through {
    tests::Result result;
    std::size_t signals = 0, looks = 0, trains = 0, came = 0, went = 0; // trains seen in the zone, over its borders in and out
    std::set<std::string> wrong;
    std::set<sg::Aspect> seen;
    std::string status;
    std::vector<std::string> names; // the zone's signals, by their keys
};
Through through(const std::filesystem::path& root, const std::string& id, const std::filesystem::path& data, const double minutes, const std::uint32_t seed, const std::size_t trains,
                std::vector<std::string> stations, std::vector<std::string> tracks, const bool compare, const bool look) {
    Through t;
    std::unique_ptr<server::RouteMasts> all;
    std::vector<const server::RouteMasts::Mast*> masts;
    std::set<std::pair<sg::SignalId, sg::Aspect>> cannot;
    std::set<sg::SectionId> inside;
    std::map<std::uint64_t, bool> where;
    simulation::SignalSystem* heads = nullptr;
    double next = 0.0;
    const auto started = [&](server::SignallingRouteHost& host, server::GameServer&, double) {
        const auto& in = *host.line().infra;
        if (stations.size() == 1 && stations.front() == "all") {
            stations.clear();
            for (const auto& s : in.stations) stations.push_back(s.name);
            for (const auto& s : in.stretches)
                for (const auto& k : s.tracks) tracks.push_back(s.name + ":" + k.name);
        }
        if (stations.empty() && tracks.empty()) return;
        std::vector<std::string> errors, lines;
        const std::string none = "sha1:" + std::string(40, '0');
        const auto file = sg::parse_signalling_file(file_text({none, none, none}, "Полигон", stations, tracks), errors);
        if (file) host.set_zones(*file, true, lines);
        for (const auto& l : errors) std::cerr << l << '\n';
        if (!host.lights()) {
            for (const auto& l : lines) std::cerr << l << '\n';
            return check(false, "the zone is lit");
        }
        const auto& zone = host.lights()->zones().front().zone;
        t.signals = zone.signals.size();
        for (const auto s : zone.signals) t.names.push_back(in.at(s).key);
        for (const auto s : zone.stations) inside.insert(in.at(s).sections.begin(), in.at(s).sections.end());
        for (const auto& [s, k] : zone.tracks) inside.insert(in.at(s).tracks[k].sections.begin(), in.at(s).tracks[k].sections.end());
        if (!look) return;
        all = std::make_unique<server::RouteMasts>(host.world(), host.line().binding, *heads);
        server::MastChoice choice(*all, *heads);
        const std::set<sg::SignalId> ours(zone.signals.begin(), zone.signals.end());
        for (const auto& m : all->masts()) {
            if (!ours.contains(m.id)) continue;
            masts.push_back(&m);
            for (const auto aspect : choice.asked_of(m))
                if (const auto match = choice.show(m, aspect).match; match != MastShow::Match::same && match != MastShow::Match::closed) cannot.emplace(m.id, aspect);
        }
    };
    const auto stepped = [&](server::SignallingRouteHost& host, server::GameServer&, const double now) {
        if (host.lights() && now + 0.1 > minutes * 60.0) t.status = host.lights()->status();
        if (!all || now < next) return;
        next = now + 0.099;
        ++t.looks;
        const auto& st = host.world().state();
        for (const auto* m : masts) {
            const auto shown = st.signals[ix(m->id)].shown;
            t.seen.insert(shown);
            if (cannot.contains({m->id, shown})) continue;
            const auto picture = all->picture(*m), native = all->native_lights(shown, m->code);
            if (m->code && sg::permit_of(picture) == sg::MastPermit::closed && sg::permit_of(native) == sg::MastPermit::closed) continue;
            if (server::difference(picture, native) != server::Difference::none) t.wrong.insert(all->full_name(m->id) + ": " + server::lights_key(picture) + ", the interlocking " + server::lights_key(native));
        }
        for (const auto& train : st.trains) {
            if (train.sections.empty()) continue;
            const bool in_it = inside.contains(train.sections.front());
            const auto [at, fresh] = where.emplace(static_cast<std::uint64_t>(train.id), in_it);
            if (fresh) {
                if (in_it) ++t.trains;
                continue;
            }
            if (at->second != in_it) ++(in_it ? t.came : t.went);
            at->second = in_it;
        }
    };
    t.result = tests::exercise(root, id, data, compare, minutes, seed, trains, started, stepped, &heads);
    return t;
}

void tell(const Through& t, const std::string& name) {
    print(t.result, name);
    std::cout << t.status << "\nthe zone's signals " << t.signals << ", looked at " << t.looks << " times, aspects seen " << t.seen.size() << "; trains in it at the start " << t.trains << ", came in over a border "
              << t.came << ", went out " << t.went << "; other lights than the interlocking's " << t.wrong.size() << '\n';
    for (const auto& w : t.wrong) std::cout << "  " << w << '\n';
}

void traffic(const std::filesystem::path& root, const std::filesystem::path& data) {
    const auto t = through(root, kuban, data / "traffic", 15.0, 28, 16, two_stations, two_tracks, true, true);
    if (!t.result.ran) return check(false, "the exercise runs: " + t.result.error);
    tell(t, "Kuban with the zone");
    check(t.came > 0 && t.went > 0, "trains run into the zone and out of it over its borders");
    check(t.wrong.empty(), "with trains what burns is what the interlocking has: " + (t.wrong.empty() ? std::string() : *t.wrong.begin()));
    // The comparison of the route's signals with the interlocking's (signalling_compare.hpp) says the same: no case of the
    // zone's, but of the lights its masts have not (a lamp's difference).
    std::ifstream f(t.result.journal, std::ios::binary);
    std::string text;
    std::size_t cases = 0, others = 0;
    while (std::getline(f, text)) {
        const auto read = core::json5::parse(text);
        const auto* key = read.ok() ? read.value->find("key") : nullptr;
        if (!key) continue;
        if (std::find(t.names.begin(), t.names.end(), key->string) == t.names.end()) {
            ++others;
            continue;
        }
        if (const auto* d = read.value->find("difference"); d && d->string != "lamps") {
            ++cases;
            std::cerr << text.substr(0, 400) << '\n';
        }
    }
    std::cout << "the comparison: the zone's cases " << cases << ", the rest of the map's " << others << '\n';
    check(cases == 0 && others > 0, "the comparison finds nothing in the zone, and something past it");
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::english);
    if (argc < 2) return 0;
    const std::filesystem::path root(argv[1]);
    const auto data = openrts::tests::test_temp_folder("openrts_signalling_zone_test");
    struct Clean {
        std::filesystem::path folder;
        ~Clean() {
            std::error_code e;
            std::filesystem::remove_all(folder, e);
        }
    } clean{data};
    const std::string mode = argc >= 3 ? argv[2] : "";
    if (mode == "masts") {
        ui::set_ui_language(ui::UiLanguage::russian);
        for (int i = 3; i < argc; ++i) masts(root, argv[i], data);
        return 0;
    }
    if (mode == "file" && argc >= 7) {
        ui::set_ui_language(ui::UiLanguage::russian);
        Ground g(root, argv[3], data);
        if (!g.ok()) {
            std::cerr << g.error << '\n';
            return 1;
        }
        std::cout << file_text(g, argv[4], split(argv[5]), split(argv[6]));
        return 0;
    }
    if (mode == "pointers" && argc >= 5) {
        pointers(root, argv[3], data, static_cast<std::size_t>(std::atoi(argv[4])));
        return failures == 0 ? 0 : 1;
    }
    if (mode == "words" && argc >= 4) {
        same_words(root, argv[3], data);
        return failures == 0 ? 0 : 1;
    }
    if (mode == "run" && argc >= 7) {
        ui::set_ui_language(ui::UiLanguage::russian);
        const auto t = through(root, argv[3], data, std::atof(argv[4]), static_cast<std::uint32_t>(std::atoi(argv[5])), static_cast<std::size_t>(std::atoi(argv[6])),
                               argc >= 8 ? split(argv[7]) : std::vector<std::string>{}, argc >= 9 ? split(argv[8]) : std::vector<std::string>{}, false, std::getenv("OPENRTS_ZONE_TIME") == nullptr);
        tell(t, argv[3]);
        return t.wrong.empty() ? 0 : 1;
    }
    {
        std::string error;
        const auto there = server::ServerRoute::load(root, kuban, error, data);
        if (!there) {
            std::cout << "signalling zone: Kuban is not installed (" << error << "), skipped\n";
            return 0;
        }
    }
    border(root, data);
    middle(root, data);
    lamps(root, data);
    every_route(root, data);
    same_words(root, kuban, data);
    traffic(root, data);
    if (failures == 0) std::cout << "signalling zone: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
