// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// What the map's author says of single routes and tracks, and his bans (signalling/author_rules.hpp,
// Infrastructure::author): found on a line, in the interlocking, in a console's text of the line; a ban keeps a signal
// closed and does nothing else; the edits set and taken off, asked about when the map has changed under them.
//
//   openrts_signalling_own_rules_test [<game> <route>…]

#include "signalling_hand_line.hpp"

#include <openrts/assets/route_content.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/signalling/author.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/chain.hpp>
#include <openrts/signalling/commands.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/session.hpp>
#include <openrts/signalling/variants.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace openrts;
using namespace openrts::tests;
namespace sg = openrts::signalling;
using sg::ix;
using What = sg::AuthorRules::When::What;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// The line with these edits of its author's, as build_route_line puts them in.
std::shared_ptr<sg::RouteLine> line_of(const Maker& m, const sg::AuthorEdits& edits = {}) {
    auto line = std::make_shared<sg::RouteLine>();
    line->track = m.t;
    line->stations = m.rs;
    line->author.signals.resize(line->track.signals.size());
    auto built = sg::build_route(line->track, line->stations);
    check(built.ok(), "the line builds: " + built.error);
    auto own = sg::author_rules(edits, *built.infra);
    line->author.problems = std::move(own.problems);
    if (!own.rules.empty()) built.infra->set_author(std::move(own.rules));
    line->infra = std::move(built.infra);
    line->binding = std::move(built.binding);
    line->report = std::move(built.report);
    return line;
}
std::string told(const sg::RouteLine& line) {
    std::string out;
    for (const auto& p : line.author.problems) out += "\n    " + p.name + ": " + p.text;
    return out;
}

// Its world, the ДСП of station А at the console.
struct Desk {
    std::shared_ptr<sg::RouteLine> line;
    std::unique_ptr<sg::World> world;
    sg::Field field;
    sg::TickOutput out;
    std::uint64_t number = 0;
    std::string said;

    explicit Desk(std::shared_ptr<sg::RouteLine> l) : line(std::move(l)) {
        world = std::make_unique<sg::World>(line->infra, sg::game_settings(), 5);
        for (std::size_t i = 0; i < in().stations.size(); ++i) world->set_control(static_cast<sg::StationId>(i), sg::Control::dsp, 1);
        run(1);
    }
    [[nodiscard]] const sg::Infrastructure& in() const { return *line->infra; }
    [[nodiscard]] const sg::State& st() const { return world->state(); }
    [[nodiscard]] sg::RouteId route(const std::string& key) const {
        const auto id = in().route("А:" + key);
        std::string all;
        if (id == sg::RouteId::none)
            for (const auto& r : in().routes) all += " [" + r.key + "]";
        check(id != sg::RouteId::none, "route " + key + " is there:" + all);
        return id;
    }
    void run(const int ticks) {
        for (int i = 0; i < ticks; ++i) world->tick(field, out);
    }
    sg::Outcome order(sg::CommandBody body, std::vector<sg::Reason>* reasons = nullptr) {
        sg::Command c;
        c.id = ++number;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = std::move(body);
        world->submit(c);
        world->tick(field, out);
        said = std::to_string(out.replies.size()) + " replies";
        if (out.replies.size() != 1) return sg::Outcome::refused;
        said = std::to_string(static_cast<int>(out.replies[0].outcome)) + " " + sg::describe(out.replies[0].reasons, in(), &st());
        if (reasons) *reasons = out.replies[0].reasons;
        return out.replies[0].outcome;
    }
    bool set(const std::string& key, std::vector<sg::Reason>* reasons = nullptr, const bool by_number = false) {
        const auto id = route(key);
        if (id == sg::RouteId::none) return false;
        const auto& r = in().at(id);
        sg::SetRoute c{r.start, sg::end_of(r), r.kind, false, false};
        if (by_number) c.route = id;
        return order(c, reasons) == sg::Outcome::done;
    }
    // (Its words are read after it is given.)
    void must_set(const std::string& key, const std::string& what) {
        const bool ok = set(key);
        check(ok, what + said);
    }
    [[nodiscard]] const sg::RouteInstance* of(const std::string& key) const {
        const auto* inst = st().from_signal(in(), in().at(route(key)).start);
        return inst && inst->route == route(key) ? inst : nullptr;
    }
    [[nodiscard]] bool open(const std::string& key) const { return of(key) && of(key)->signal_open; }
    void cancel(const std::string& key) {
        if (const auto* inst = of(key)) order(sg::CancelRoute{inst->id});
        for (int i = 0; i < 4000 && of(key); ++i) run(1);
    }
    [[nodiscard]] std::string why(const std::string& signal) const { return sg::explain_text(world->explain(in().signal("А:" + signal))); }
    // Cars standing on these sections.
    void stand(const std::vector<std::string>& sections) {
        field.extents.clear();
        std::uint64_t n = 2001;
        for (const auto& name : sections) {
            sg::TrainExtent e;
            e.train = sg::TrainId{n};
            e.number = std::to_string(n++);
            e.kind = 1;
            e.standing = true;
            const auto id = in().section(name);
            check(id != sg::SectionId::none, "section " + name + " is there");
            if (id != sg::SectionId::none) e.edges = in().at(id).edges;
            field.extents.push_back(e);
        }
        run(2);
    }
};

sg::AuthorEdits::Ban ban(const std::string& signal, std::vector<sg::AuthorEdits::When> when, const std::string& text) { return {.signal = signal, .when = std::move(when), .text = text}; }

// ---------------------------------------------------------------- the bans

void bans() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    // A section occupied: the track beside.
    sg::AuthorEdits edits;
    edits.bans = {ban("А:Н", {{.what = What::occupied, .object = "А:IIП"}}, "На II пути стоит негабарит")};
    Desk d(line_of(l.m, edits));
    check(d.line->author.problems.empty() && d.in().author.bans.size() == 1, "the ban is found on the line" + told(*d.line));
    check(d.in().hash == plain->infra->hash, "a ban does not change the line's hash");
    d.stand({"А:IIП"});
    const auto before = d.why("Н");
    check(has(before, "На II пути стоит негабарит") && has(before, "секция IIП занята"), "no route yet: the ban that holds is told of: " + before);
    d.must_set("Н-IП", "the route is set and locked under the ban: ");
    d.run(100);
    const auto* inst = d.of("Н-IП");
    check(inst && inst->phase == sg::Phase::locked_full && !inst->signal_open, "its signal stays closed");
    check(inst && inst->why.code == sg::ReasonCode::banned && inst->why.waits && has(sg::describe(inst->why, d.in(), &d.st()), "На II пути стоит негабарит"), "the reason is the author's words");
    check(has(d.why("Н"), "На II пути стоит негабарит (секция IIП занята)"), "«Почему красный» has them, and what of the line is so: " + d.why("Н"));
    // What a console of level 12 gets.
    auto older = d.st();
    sg::for_level(12, older);
    check(older.routes.size() == 1 && older.routes[0].why.code == sg::ReasonCode::signal_blocked && older.routes[0].why.by == sg::ObjectRef{} && older.routes[0].why.subject == sg::ref(d.in().signal("А:Н")), "a console of level 12 is told the signal is blocked");
    // The state's text and back.
    {
        const auto value = sg::state_value(d.st(), d.in());
        sg::State back;
        const auto error = sg::state_from(value, d.in(), back);
        check(error.empty() && back.routes.size() == 1 && back.routes[0].why == d.st().routes[0].why, "the state is read back with the ban: " + error);
    }
    d.stand({});
    d.run(3);
    check(d.open("Н-IП"), "the track is free: the signal opens by itself: " + d.why("Н"));
    d.stand({"А:IIП"});
    d.run(20);
    check(d.open("Н-IП"), "an open signal is not closed by a ban");
    d.cancel("Н-IП");
    d.stand({});

    // The other conditions, each by itself and two together.
    const auto two = [&](std::vector<sg::AuthorEdits::When> when) {
        sg::AuthorEdits e;
        e.bans = {{.route = "А:Н-IП", .when = std::move(when), .text = "нельзя"}};
        auto line = line_of(l.m, e);
        check(line->author.problems.empty() && line->infra->author.bans.size() == 1, "the ban is found" + told(*line));
        return Desk(line);
    };
    {
        // A switch of the other throat, by its position. (The even throat's: no part of Н → IП.)
        const auto& in = *plain->infra;
        const auto& way = in.at(in.route("А:Н-IП"));
        const auto other = std::find_if(in.switches.begin(), in.switches.end(), [&](const sg::Switch& w) { return w.station == in.station("А") && std::none_of(way.switches.begin(), way.switches.end(), [&](const auto& s) { return in.at(s.sw).key == w.key; }); });
        check(other != in.switches.end(), "there is a switch off the way");
        auto k = two({{.what = What::position, .object = other->key, .minus = true}});
        const auto sw = k.in().sw(other->key);
        k.must_set("Н-IП", "a switch's position: the route is set: ");
        k.run(100);
        check(k.open("Н-IП"), "it lies in plus: open");
        k.cancel("Н-IП");
        check(k.order(sg::ThrowSwitch{sw, true, false}) == sg::Outcome::done, "it is thrown: " + k.said);
        k.must_set("Н-IП", "the route again: ");
        k.run(100);
        check(!k.open("Н-IП") && has(k.why("Н"), "нельзя (стрелка " + other->number + " лежит в минусе)"), "in minus: closed: " + k.why("Н"));
        // Not known how it lies: as if it did.
        k.order(sg::ThrowSwitch{sw, false, false});
        k.run(100);
        check(k.open("Н-IП"), "back in plus: open");
        k.cancel("Н-IП");
        k.field.no_control = {sw};
        k.run(3);
        k.must_set("Н-IП", "no control of it: the route is set all the same: ");
        k.run(100);
        check(!k.open("Н-IП"), "no control of it: closed");
        k.field.no_control.clear();
        k.run(5);
        check(k.open("Н-IП"), "control again: open");
    }
    {
        auto k = two({{.what = What::route_set, .object = "А:НI-Б"}});
        k.must_set("НI-Б", "another route: set: ");
        k.run(60);
        k.must_set("Н-IП", "a route set: this one is set too: ");
        k.run(100);
        check(!k.open("Н-IП") && has(k.why("Н"), "маршрут НI → Б задан"), "while the other stands: closed: " + k.why("Н"));
        k.cancel("НI-Б");
        k.run(3);
        check(k.open("Н-IП"), "it is gone: open");
    }
    {
        // A stretch's direction: both ways, one of them holds.
        std::size_t closed = 0;
        for (const char* to : {"А", "Б"}) {
            auto k = two({{.what = What::direction, .object = "А — Б:I", .toward = to}});
            k.must_set("Н-IП", "a direction: the route is set: ");
            k.run(100);
            if (!k.open("Н-IП")) {
                ++closed;
                check(has(k.why("Н"), std::string("к станции ") + to) || has(k.why("Н"), "А — Б"), "the direction is told: " + k.why("Н"));
            }
        }
        check(closed == 1, "the track runs one way of the two");
    }
    {
        auto k = two({{.what = What::occupied, .object = "А:IIП"}, {.what = What::route_set, .object = "А:НII-Б"}});
        k.stand({"А:IIП"});
        k.must_set("Н-IП", "two conditions: set: ");
        k.run(100);
        check(k.open("Н-IП"), "one of the two is so: open");
    }
    {
        // By another route from the same signal the ban of one route says nothing.
        auto k = two({{.what = What::occupied, .object = "А:IIП"}});
        k.stand({"А:IIП"});
        k.must_set("Н-3П", "another route from it: set: ");
        k.run(100);
        check(k.open("Н-3П"), "and open");
    }
}

// ---------------------------------------------------------------- nothing is let go by a ban

// Random directives and cars on a line full of bans: whenever a signal opens, the same state on the line without them has
// nothing against it, and no directive is refused by a ban.
void only_forbids() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    std::mt19937 rng(28);
    const auto any = [&](const std::size_t n) { return static_cast<std::size_t>(rng() % n); };
    sg::AuthorRules rules;
    for (std::size_t i = 0; i < in.table_routes(); ++i) {
        if (any(2) == 0) continue;
        sg::AuthorRules::Ban b;
        b.route = static_cast<sg::RouteId>(i);
        b.signal = in.routes[i].start;
        b.text = "запрет " + std::to_string(i);
        for (std::size_t k = 0; k < 1 + any(2); ++k) {
            sg::AuthorRules::When w;
            w.what = static_cast<What>(any(4));
            if (w.what == What::occupied) w.section = static_cast<sg::SectionId>(any(in.sections.size()));
            else if (w.what == What::position) w.sw = static_cast<sg::SwitchId>(any(in.switches.size())), w.minus = any(2) != 0;
            else if (w.what == What::route_set) w.route = static_cast<sg::RouteId>(any(in.table_routes()));
            else w.stretch = static_cast<sg::StretchId>(any(in.stretches.size())), w.track = 0, w.dir = any(2) != 0 ? 1 : -1;
            b.when.push_back(w);
        }
        rules.bans.push_back(b);
    }
    auto own = std::make_shared<sg::Infrastructure>(in);
    own->set_author(rules);
    auto line = std::make_shared<sg::RouteLine>(*plain);
    line->infra = own;
    Desk d(line);
    std::size_t opened = 0, held = 0, refused = 0;
    std::vector<char> was(in.signals.size(), 0);
    for (int step = 0; step < 4000; ++step) {
        sg::Command c;
        c.id = ++d.number;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        const auto what = any(10);
        if (what < 6) {
            const auto& r = in.routes[any(in.table_routes())];
            c.body = sg::SetRoute{r.start, sg::end_of(r), r.kind, any(2) != 0, false};
        } else if (what < 8 && !d.st().routes.empty()) c.body = sg::CancelRoute{d.st().routes[any(d.st().routes.size())].id};
        else c.body = sg::ThrowSwitch{static_cast<sg::SwitchId>(any(in.switches.size())), any(2) != 0, false};
        d.world->submit(c);
        if (any(25) == 0) {
            d.field.extents.clear();
            for (std::size_t k = any(3); k > 0; --k) {
                sg::TrainExtent e;
                e.train = sg::TrainId{3000 + k};
                e.number = std::to_string(3000 + k);
                e.kind = 1;
                e.standing = true;
                e.edges = in.sections[any(in.sections.size())].edges;
                d.field.extents.push_back(e);
            }
        }
        for (int t = 0; t < 1 + static_cast<int>(any(20)); ++t) {
            d.world->tick(d.field, d.out);
            for (const auto& r : d.out.replies) refused += r.outcome == sg::Outcome::refused ? 1 : 0;
            for (const auto& r : d.out.replies)
                for (const auto& why : r.reasons) check(why.code != sg::ReasonCode::banned, "a directive is not refused by a ban: the route is locked, the signal waits");
            std::vector<char> now(in.signals.size(), 0);
            for (const auto& inst : d.st().routes) {
                const auto start = in.at(inst.route).start;
                if (inst.why.code == sg::ReasonCode::banned && !inst.signal_open) ++held;
                if (!inst.signal_open || inst.invitation) continue;
                now[ix(start)] = 1;
                if (was[ix(start)]) continue;
                ++opened;
                // The same state, asked on the line that has no bans: every condition is met.
                const auto e = sg::explain(in, d.st(), start);
                const bool met = std::none_of(e.conditions.begin(), e.conditions.end(), [](const sg::Condition& c2) { return c2.verdict == sg::Verdict::unmet; });
                if (!met) check(false, "opened against a condition: " + sg::explain_text(e));
            }
            was = now;
        }
    }
    check(opened > 100 && held > 100 && refused > 100, "it opened, held and refused: " + std::to_string(opened) + ", " + std::to_string(held) + ", " + std::to_string(refused));
}

// ---------------------------------------------------------------- the routes and the tracks

void routes() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    const auto off = in.route("А:Н-3П"), on = in.route("А:Н-IП");
    check(off != sg::RouteId::none && on != sg::RouteId::none, "the routes are there");
    if (off == sg::RouteId::none || on == sg::RouteId::none) return;
    check(sg::derived_speed(in, off) == 40 && !sg::derived_speed(in, on), "two yellows onto track 3, no limit onto track I");
    sg::AuthorEdits edits;
    sg::set_enabled(edits, in, off, false);
    sg::set_speed(edits, in, on, 60);
    sg::set_speed(edits, in, off, 40);
    check(edits.routes.size() == 2 && edits.routes.at("А:Н-3П") == sg::AuthorEdits::Route{.enabled = sg::AuthorEdits::OneWay{false, true}} && edits.routes.at("А:Н-IП").speed == sg::AuthorEdits::Speed{60, std::nullopt},
          "the edits: a speed that is openRTS's own is none");
    Desk d(line_of(l.m, edits));
    check(d.line->author.problems.empty() && d.in().hash == in.hash && d.in().switched_off(off) && d.in().author_of(on)->speed_kmh == 60, "they are in the line, and its hash is the same" + told(*d.line));
    const auto from = d.in().routes_from(in.at(off).start);
    check(std::find(from.begin(), from.end(), off) == from.end() && from.size() + 1 == in.routes_from(in.at(off).start).size(), "it is offered to nobody");
    std::vector<sg::Reason> reasons;
    for (const bool by_number : {false, true}) {
        check(!d.set("Н-3П", &reasons, by_number) && reasons.size() == 1 && reasons[0].code == sg::ReasonCode::route_off && reasons[0].subject == sg::ref(off), "switched off, it is refused: " + d.said);
        check(has(d.said, "маршрут Н → 3П выключен автором карты"), "in words: " + d.said);
    }
    auto older = reasons;
    sg::for_level(12, older);
    check(older[0].code == sg::ReasonCode::not_built, "a console of level 12 is told it is not possible here");
    check(sg::find_chains(in, in.signal("А:Н"), sg::SignalId::none, in.section("А:3П"), 1).size() == sg::find_chains(d.in(), in.signal("А:Н"), sg::SignalId::none, in.section("А:3П"), 1).size(), "no compound route comes to be by it");
    d.must_set("Н-IП", "the others are set: ");
    // Taken back.
    sg::set_enabled(edits, in, off, true);
    sg::set_speed(edits, in, on, std::nullopt);
    check(edits.empty(), "taken back, there is no edit");

    // A flank switch of his own, thrown with the route and kept.
    const auto& way = in.at(on);
    const auto other = std::find_if(in.switches.begin(), in.switches.end(), [&](const sg::Switch& w) {
        return w.station == in.station("А") && w.pair == sg::SwitchId::none && std::none_of(way.switches.begin(), way.switches.end(), [&](const auto& s) { return in.at(s.sw).key == w.key; });
    });
    check(other != in.switches.end(), "a switch off the way");
    if (other == in.switches.end()) return;
    const auto sw = static_cast<sg::SwitchId>(other - in.switches.begin());
    sg::set_flank(edits, in, on, sw, sg::FlankEdit::add_minus);
    check(edits.routes.at("А:Н-IП").add == std::vector{sg::AuthorEdits::FlankSwitch{other->number, true}}, "a flank switch added");
    Desk f(line_of(l.m, edits));
    const auto guards = f.in().guards_of(on);
    check(guards.size() == 1 && guards[0].sw == sw && guards[0].minus && f.in().guard(sw) && f.in().guards_found(on).empty(), "it is the route's flank one" + told(*f.line));
    f.must_set("Н-IП", "the route is set: ");
    f.run(100);
    check(f.open("Н-IП") && f.st().switches[ix(sw)].position == sg::Position::minus, "it is thrown with the route");
    check(f.order(sg::ThrowSwitch{sw, false, false}, &reasons) == sg::Outcome::refused && reasons[0].code == sg::ReasonCode::flank_of, "and kept there: " + f.said);
    // One on the route itself is no flank one.
    sg::AuthorEdits wrong;
    wrong.routes["А:Н-IП"].add = {{in.at(way.switches.front().sw).number, false}};
    const auto bad = line_of(l.m, wrong);
    check(bad->author.problems.size() == 1 && bad->author.problems[0].kind == sg::AuthorProblem::Kind::route_changed && bad->infra->guards_of(on).empty(), "a switch of the route itself is not taken" + told(*bad));
}

void tracks() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    sg::AuthorEdits edits;
    const auto three = in.section("А:3П"), one = in.section("А:IП");
    sg::set_coded(edits, in, three, true);
    sg::set_coded(edits, in, one, true);
    sg::set_use(edits, in, three, sg::AuthorRules::freight);
    check(edits.tracks.size() == 1 && edits.tracks.at("А").size() == 1 && edits.tracks.at("А").at("3").coded == sg::AuthorEdits::OneWay{true, false} && edits.tracks.at("А").at("3").use == sg::AuthorRules::freight,
          "a track's own: coded where openRTS would not code it, and for whom it is");
    const auto line = line_of(l.m, edits);
    check(line->author.problems.empty() && line->infra->author.tracks.size() == 1 && line->infra->author.tracks[0].section == three, "found on the line" + told(*line));
    sg::SignallingFile file;
    file.edits = edits;
    std::vector<std::string> notes;
    const auto settings = sg::coding_settings(file, in, sg::CodingTable::built_in()->settings(), notes);
    check(notes.empty() && settings.tracks.size() == 1 && settings.tracks.at(three), "the codes in the rails go by it");
    // Every side track coded by the file: openRTS finds now what he set, there is nothing to ask.
    check(sg::author_rules(edits, in, true).problems.empty(), "found as he set it: no question");
    edits.tracks.at("А").at("3").coded = sg::AuthorEdits::OneWay{false, true};
    check(sg::author_rules(edits, in).problems.empty(), "the same the other way round");
    sg::set_use(edits, in, three, 0);
    sg::set_coded(edits, in, three, std::nullopt);
    check(edits.empty(), "taken back");
}

// ---------------------------------------------------------------- the map changes under them

void changes() {
    using P = sg::AuthorProblem::Kind;
    using K = sg::Question::Kind;
    using A = sg::Answer::Kind;
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    sg::AuthorEdits edits;
    sg::set_speed(edits, in, in.route("А:Н-3П"), 25);
    sg::set_use(edits, in, in.section("А:3П"), sg::AuthorRules::freight);
    edits.bans = {ban("А:Ч", {{.what = What::occupied, .object = "А:3П"}}, "Стоят вагоны"), ban("А:Н", {{.what = What::occupied, .object = "А:IIП"}}, "Негабарит")};
    {
        // The signal moved along its track, the track's other end longer: the edits stand.
        auto m = l.m;
        for (auto& s : m.t.signals)
            if (s.name == "Н3") s.offset -= 60.0;
            else if (s.name == "Н" && s.piece == l.p_in) s.offset -= 25.0;
        m.rs.stations[0].area[0].from -= 25.0;
        const auto moved = line_of(m, edits);
        check(moved->author.problems.empty() && moved->infra->author.routes.size() == 1 && moved->infra->author.bans.size() == 2, "signals moved: the edits stand" + told(*moved));
    }
    {
        // Track 3 has another number now.
        auto m = l.m;
        for (auto& t : m.rs.stations[0].tracks)
            if (t.number == "3") t.number = "5";
        const auto line = line_of(m, edits);
        const auto& list = line->author.problems;
        const auto count = [&](const P kind) { return std::count_if(list.begin(), list.end(), [&](const auto& p) { return p.kind == kind; }); };
        check(list.size() == 3 && count(P::route_gone) == 1 && count(P::track_gone) == 1 && count(P::ban_gone) == 1, "a track renumbered: a route, a track and a ban have lost it" + told(*line));
        check(line->infra->author.routes.empty() && line->infra->author.bans.size() == 1 && line->infra->author.bans[0].text == "Негабарит", "what is lost is not taken, the rest stands");
        const auto notes = sg::author_notes(*line);
        check(notes.size() == 3 && std::any_of(notes.begin(), notes.end(), [](const auto& n) { return has(n, "Стоят вагоны"); }), "a server writes them down");
        auto now = edits;
        for (int round = 0; round < 3; ++round) {
            const auto again = line_of(m, now);
            const auto asked = sg::questions(*again, now);
            const auto q = std::find_if(asked.begin(), asked.end(), [](const auto& one) { return one.problem >= 0; });
            check(q != asked.end() && q->conflict() && q->answers.size() == 1 && q->answers[0].kind == A::drop_edit && !sg::question_text(*q, *again).empty(), "a question of each, first of the station's");
            if (q == asked.end()) return;
            check(sg::take_answer(now, *q, q->answers[0], *again), "it goes: " + sg::question_text(*q, *again));
        }
        check(now.routes.empty() && now.tracks.empty() && now.bans.size() == 1 && now.bans[0].text == "Негабарит" && line_of(m, now)->author.problems.empty(), "nothing is asked any more");
    }
    {
        // Another speed is found than the edit stood in for.
        auto now = edits;
        now.routes.at("А:Н-3П").speed->was = 60;
        const auto line = line_of(l.m, now);
        const auto asked = sg::questions(*line, now);
        const auto q = std::find_if(asked.begin(), asked.end(), [](const auto& one) { return one.kind == K::route_conflict; });
        check(q != asked.end() && q->answers.size() == 2 && line->infra->author.routes.empty(), "the speed is asked of and not taken" + told(*line));
        if (q == asked.end()) return;
        auto keep = now, drop = now;
        check(sg::take_answer(keep, *q, q->answers[0], *line) && keep.routes.at("А:Н-3П").speed == sg::AuthorEdits::Speed{25, 40} && line_of(l.m, keep)->author.problems.empty(), "kept over what is found now");
        check(sg::take_answer(drop, *q, q->answers[1], *line) && drop.routes.empty(), "given up");
    }
    {
        // A route named by its way: its number is another's now, or it goes another way.
        auto now = sg::AuthorEdits{};
        const auto id = in.route("А:Н-3П");
        now.routes["А:Н-3П в2"] = {.way = sg::way_text(in, id), .enabled = sg::AuthorEdits::OneWay{false, true}};
        const auto line = line_of(l.m, now);
        check(line->author.problems.empty() && line->infra->switched_off(id), "found by its way under another number" + told(*line));
        check(sg::route_edit(now, in, id) != nullptr, "the edit is the route's");
        sg::set_speed(now, in, id, 25);
        check(now.routes.size() == 1 && now.routes.contains("А:Н-3П") && now.routes.at("А:Н-3П").way.empty() && now.routes.at("А:Н-3П").enabled, "written anew, it has the route's name of today");
        now.routes.at("А:Н-3П").way = "77+";
        const auto other = line_of(l.m, now);
        check(other->author.problems.size() == 1 && other->author.problems[0].kind == P::route_gone && other->infra->author.empty(), "the name leads another way now: not taken" + told(*other));
        const auto asked = sg::questions(*other, now);
        const auto q = std::find_if(asked.begin(), asked.end(), [](const auto& one) { return one.kind == K::route_gone; });
        check(q != asked.end() && q->answers.size() == 2 && sg::take_answer(now, *q, q->answers[0], *other) && line_of(l.m, now)->author.problems.empty(), "kept: it is of this way now");
    }
    {
        // Bans that say what cannot be.
        auto now = sg::AuthorEdits{};
        now.bans = {ban("А:Н", {{.what = What::route_set, .object = "А:Н-3П"}}, "сам себя"), ban("А:Нет", {{.what = What::occupied, .object = "А:3П"}}, "нет светофора"), ban("А:Н", {{.what = What::direction, .object = "А — Б:I", .toward = "В"}}, "не туда"),
                    ban("А:Н", {{.what = What::direction, .object = "Б — А:I", .toward = "Б"}}, "годный"), ban("А:Н", {{.what = What::position, .object = "А:99"}}, "нет стрелки"), ban("А:Н", {{.what = What::occupied, .object = "А:3П"}, {.what = What::occupied, .object = "А:9П"}}, "половина")};
        const auto line = line_of(l.m, now);
        check(line->author.problems.size() == 5 && line->infra->author.bans.size() == 1 && line->infra->author.bans[0].text == "годный", "each wrong ban is left out whole and told of" + told(*line));
        for (const auto& s : in.signals)
            if (s.kind == sg::SignalKind::block) {
                now.bans = {ban(s.key, {{.what = What::occupied, .object = "А:3П"}}, "проходной")};
                check(line_of(l.m, now)->author.problems.size() == 1, "a block signal has no routes to forbid");
                break;
            }
    }
}

void hand_edits() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    sg::AuthorEdits edits;
    sg::set_enabled(edits, in, in.route("А:Н-3П"), false);
    sg::set_speed(edits, in, in.route("А:Н-IП"), 60);
    sg::set_coded(edits, in, in.section("А:3П"), true);
    edits.stretches["А — Б"].one_way = sg::AuthorEdits::OneWay{true, false};
    edits.signals[{0, 0, 77}] = {{sg::SignalKind::shunt}, {}};
    sg::AuthorRules::Ban b;
    b.route = in.route("А:Н-IП");
    b.signal = in.at(b.route).start;
    b.text = "ждать";
    b.when = {{.what = What::occupied, .section = in.section("А:3П")}, {.what = What::direction, .stretch = in.stretch("А — Б"), .track = 0, .dir = 1}, {.what = What::position, .sw = in.sw(in.switches[0].key), .minus = true}, {.what = What::route_set, .route = in.route("А:НII-Б")}};
    edits.bans.push_back(sg::ban_edit(in, b));
    const auto line = line_of(l.m, edits);
    check(line->author.problems.empty() && line->infra->author.bans.size() == 1 && line->infra->author.bans[0].when.size() == 4 && line->infra->author.bans[0].when[1].dir == 1 && line->infra->author.bans[0].route == b.route, "a ban made of the line's own things is found again" + told(*line));
    const auto list = sg::hand_edits(line.get(), edits);
    std::string all;
    for (const auto& e : list) all += "\n    " + e.place + " | " + e.name + " | " + e.text + (e.taken ? "" : " (not taken)");
    check(list.size() == 6 && sg::edits_count(edits) == 6 && std::all_of(list.begin(), list.end(), [](const auto& e) { return !e.text.empty() && !e.place.empty(); }), "every edit has its line" + all);
    check(list[0].kind == sg::HandEdit::Kind::signal && !list[0].taken && list[2].taken && list[2].node != 0, "one that is on the line has its place" + all);
    check(sg::hand_edits(nullptr, edits).size() == 6, "and they are told with no line too");
    for (const auto& e : sg::hand_edits(line.get(), edits)) check(sg::drop_edit(edits, e), "taken back: " + e.key);
    check(edits.empty(), "none is left");
}

// ---------------------------------------------------------------- a console's text of the line

void texts() {
    const auto l = double_track(true);
    const auto plain = line_of(l.m);
    const auto& in = *plain->infra;
    const auto text = [](const sg::Infrastructure& of) { return sg::canonical_text(sg::infrastructure_value(of, sg::RouteBuildOptions{}.search)); };
    check(text(in).find("author") == std::string::npos, "with no edits the line's text has no word of them");
    sg::AuthorEdits edits;
    sg::set_enabled(edits, in, in.route("А:Н-3П"), false);
    sg::set_speed(edits, in, in.route("А:Н-IП"), 60);
    sg::set_use(edits, in, in.section("А:3П"), sg::AuthorRules::freight);
    for (const auto& w : in.switches)
        if (w.pair == sg::SwitchId::none && std::none_of(in.at(in.route("А:Н-IП")).switches.begin(), in.at(in.route("А:Н-IП")).switches.end(), [&](const auto& s) { return in.at(s.sw).key == w.key; })) {
            sg::set_flank(edits, in, in.route("А:Н-IП"), in.sw(w.key), sg::FlankEdit::add_plus);
            break;
        }
    edits.bans = {ban("А:Н", {{.what = What::occupied, .object = "А:IIП"}, {.what = What::direction, .object = "А — Б:I", .toward = "А"}, {.what = What::position, .object = in.switches[1].key, .minus = true}, {.what = What::route_set, .object = "А:НII-Б"}}, "Негабарит «на II»")};
    const auto line = line_of(l.m, edits);
    const auto& own = *line->infra;
    check(line->author.problems.empty() && own.author.routes.size() == 2 && own.author.bans.size() == 1, "the edits are on the line" + told(*line));
    for (const bool whole : {false, true}) {
        const auto written = sg::canonical_text(whole ? sg::infrastructure_whole_value(own) : sg::infrastructure_value(own, sg::RouteBuildOptions{}.search));
        const auto parsed = core::json5::parse(written);
        std::shared_ptr<sg::Infrastructure> back;
        const auto error = parsed.ok() ? whole ? sg::infrastructure_whole_from(*parsed.value, back) : sg::infrastructure_from(*parsed.value, back) : parsed.error;
        check(error.empty() && back && back->hash == own.hash, "a console reads the line: " + error);
        if (!back) continue;
        const auto again = sg::canonical_text(whole ? sg::infrastructure_whole_value(*back) : sg::infrastructure_value(*back, sg::RouteBuildOptions{}.search));
        check(again == written, "and writes the same");
        const auto guards = back->guards_of(in.route("А:Н-IП"));
        check(back->switched_off(in.route("А:Н-3П")) && back->bans_of(in.route("А:Н-IП")).size() == 1 && guards.size() == own.guards_of(in.route("А:Н-IП")).size() && !guards.empty(), "with all that is found by the rules");
    }
    // A condition of a later program: the ban is kept in its place, and only its words are known.
    auto value = sg::infrastructure_value(own, sg::RouteBuildOptions{}.search);
    auto written = sg::canonical_text(value);
    std::shared_ptr<sg::Infrastructure> back;
    for (auto& [key, author] : value.members)
        if (key == "author")
            for (auto& [name, bans] : author.members)
                if (name == "bans") bans.items[0].items[3].items[0].number = 99;
    const auto error = sg::infrastructure_from(value, back);
    check(error.empty() && back && back->author.bans.size() == 1 && back->author.bans[0].when.empty() && back->author.bans[0].text == "Негабарит «на II»", "a condition not known: " + error);
}

// ---------------------------------------------------------------- an installed route

void on_a_route(const char* root, const std::string& name) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/" + name);
    std::string error;
    const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    check(network != nullptr, name + ": the track loads: " + error);
    if (!network) return;
    const auto database = formats::load_route_database(vfs, *route);
    const auto lamps = formats::load_signal_config(vfs, *route);
    const auto corrections = sg::load_route_corrections(vfs, name);
    const auto build = [&](const sg::AuthorEdits& edits, const bool draw) { return sg::build_route_line(*network, database, {}, {}, lamps.ok() ? &lamps : nullptr, nullptr, nullptr, 0.0f, corrections, {.author = &edits, .draw = draw}).line; };
    const auto plain = build({}, true);
    check(plain != nullptr, name + ": it builds");
    if (!plain) return;
    const auto& in = *plain->infra;
    const auto text = [](const sg::Infrastructure& of) { return sg::canonical_text(sg::infrastructure_value(of, sg::RouteBuildOptions{}.search)); };
    check(text(in).find("\"author\"") == std::string::npos && in.author.empty(), name + ": with no edits nothing is said of an author");
    // Every seventh route has an edit, every way that has a twin is written with its switches; found on the line built anew.
    sg::AuthorEdits edits;
    std::vector<sg::RouteId> chosen;
    std::size_t by_way = 0;
    for (std::size_t i = 0; i < in.table_routes(); i += 7) {
        const auto id = static_cast<sg::RouteId>(i);
        sg::set_enabled(edits, in, id, false);
        chosen.push_back(id);
        by_way += sg::way_needed(in, id).empty() ? 0 : 1;
    }
    for (std::size_t i = 0; i < in.signals.size(); i += 11)
        if (const auto from = in.routes_from(static_cast<sg::SignalId>(i)); !from.empty()) {
            sg::AuthorRules::Ban b;
            b.signal = static_cast<sg::SignalId>(i);
            b.when = {{.what = What::occupied, .section = in.at(from.front()).sections.back()}};
            b.text = "запрет " + std::to_string(i);
            edits.bans.push_back(sg::ban_edit(in, b));
        }
    const auto began = std::chrono::steady_clock::now();
    const auto rules = sg::author_rules(edits, in);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    std::size_t off = 0;
    for (const auto& r : rules.rules.routes) off += r.off ? 1 : 0;
    std::string lost;
    for (const auto& p : rules.problems) lost += "\n    " + p.name + ": " + p.text;
    check(rules.problems.empty() && off == chosen.size() && rules.rules.bans.size() == edits.bans.size(), name + ": every edit is found" + lost.substr(0, 2000));
    // Through the file, and on a line whose diagrams nobody asked for: the switches' numbers are the same there.
    std::vector<std::string> errors;
    const auto written = sg::write_author_edits("", edits);
    const auto read = written ? sg::parse_signalling_file(*written, errors) : std::nullopt;
    check(read && read->edits == edits, name + ": written and read");
    const auto quick = build(edits, false);
    check(quick && quick->infra->hash != std::string(), name + ": built with the edits and no diagrams");
    std::size_t same = 0;
    if (quick)
        for (const auto id : chosen) same += quick->infra->switched_off(id) ? 1 : 0;
    check(quick && same == chosen.size() && quick->author.problems.empty(), name + ": the same routes are off: " + std::to_string(same) + " of " + std::to_string(chosen.size()) + (quick ? told(*quick).substr(0, 2000) : ""));
    std::printf("%s: routes %zu, off %zu (%zu by their way), bans %zu, found in %.1f ms\n", name.c_str(), in.table_routes(), off, by_way, edits.bans.size(), ms);
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    if (argc > 1) {
        for (int i = 2; i < argc; ++i) on_a_route(argv[1], argv[i]);
        if (argc == 2) on_a_route(argv[1], "Kuban_RTS");
    } else {
        bans();
        only_forbids();
        routes();
        tracks();
        changes();
        hand_edits();
        texts();
    }
    if (failures == 0) std::printf("the author's own rules: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
