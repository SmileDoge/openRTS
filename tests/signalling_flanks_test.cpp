// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The flank switches of routes (signalling/flanks.hpp) and the joints that do not clear (Infrastructure::tight), rules
// 28: a small station for each case (a crossover, a trap switch, a track with a signal, a dead end, a switch other
// routes run over, a joint too near on either way of a switch), its routes set, refused and explained, and what a
// console of an older level is told.

#include "signalling_track_maker.hpp"

#include <openrts/core/core.hpp>
#include <openrts/signalling/chain.hpp>
#include <openrts/signalling/commands.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/flanks.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/reasons.hpp>
#include <openrts/signalling/route_infrastructure.hpp>
#include <openrts/signalling/variants.hpp>
#include <openrts/signalling/session.hpp>
#include <openrts/signalling/signal_test.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using openrts::tests::TrackMaker;
using sg::ix;
using F = sg::SignalFunction;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// A station's world with a ДСП at its console.
struct Desk {
    sg::RouteBuildResult built;
    std::unique_ptr<sg::World> world;
    sg::Field field;
    sg::TickOutput out;
    std::uint64_t number = 0;
    std::string said; // the last refusal's words

    explicit Desk(sg::RouteBuildResult b) : built(std::move(b)) {
        check(built.ok(), "it builds: " + built.error);
        if (!built.ok()) return;
        world = std::make_unique<sg::World>(built.infra, sg::game_settings(), 5);
        world->set_control(in().station("О"), sg::Control::dsp, 1);
        run(1);
    }
    [[nodiscard]] const sg::Infrastructure& in() const { return *built.infra; }
    [[nodiscard]] const sg::State& st() const { return world->state(); }
    // By its junction in the track.
    [[nodiscard]] sg::SwitchId sw(const TrackMaker& m, const std::uint32_t node) const {
        for (std::size_t i = 0; i < in().switches.size(); ++i)
            if (built.binding.switch_junction[i] == m.t.nodes[node].tdb) return static_cast<sg::SwitchId>(i);
        return sg::SwitchId::none;
    }
    [[nodiscard]] sg::RouteId route(const std::string& key) const {
        const auto id = in().route("О:" + key);
        if (id == sg::RouteId::none) {
            std::string all;
            for (const auto& r : in().routes) all += " [" + r.key + "]";
            check(false, "route " + key + " is there:" + all);
        }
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
        said.clear();
        if (out.replies.size() != 1) return sg::Outcome::refused;
        said = sg::describe(out.replies[0].reasons, in(), &st());
        if (reasons) *reasons = out.replies[0].reasons;
        return out.replies[0].outcome;
    }
    bool set(const std::string& key, std::vector<sg::Reason>* reasons = nullptr) {
        const auto id = route(key);
        if (id == sg::RouteId::none) return false;
        const auto& r = in().at(id);
        return order(sg::SetRoute{r.start, sg::end_of(r), r.kind, false, false}, reasons) == sg::Outcome::done;
    }
    [[nodiscard]] bool open(const std::string& key) const {
        const auto* inst = st().from_signal(in(), in().at(route(key)).start);
        return inst && inst->route == route(key) && inst->signal_open;
    }
    void cancel(const std::string& key) {
        if (const auto* inst = st().from_signal(in(), in().at(route(key)).start)) order(sg::CancelRoute{inst->id});
        for (int i = 0; i < 4000 && st().from_signal(in(), in().at(route(key)).start); ++i) run(1);
    }
    bool turn(const sg::SwitchId id, const bool minus, std::vector<sg::Reason>* reasons = nullptr) {
        return order(sg::ThrowSwitch{id, minus, false}, reasons) == sg::Outcome::done;
    }
    [[nodiscard]] bool lies(const sg::SwitchId id, const bool minus) const { return st().switches[ix(id)].position == (minus ? sg::Position::minus : sg::Position::plus); }
    [[nodiscard]] std::string why(const std::string& signal) const { return sg::explain_text(world->explain(in().signal("О:" + signal))); }
    // A train run over a route's sections one after another, onto the last of them.
    void drive(const std::string& key) {
        for (const auto sec : in().at(route(key)).sections) {
            stand(sec);
            run(2);
        }
    }
    // Cars standing on a whole section.
    void stand(const sg::SectionId id) {
        sg::TrainExtent e;
        e.train = sg::TrainId{2001};
        e.number = "2001";
        e.kind = 1;
        e.standing = true;
        e.edges = in().at(id).edges;
        field.extents = {e};
    }
};

// Track 3 joins track I by switch s2; between them stands T, by default a trap switch with its dead end (a plus):
//
//   ─Н─<s1>───────[I]──────────────<s2>─Ч─
//          \───────[3]──<T>──М5──/
//                          \─|
struct Joined {
    TrackMaker m;
    std::uint32_t s1 = 0, s2 = 0, t = 0;
};
// `mark`: is T a trap switch. `m5`: the shunting signal between T and s2: 0 none, +1 for moves to s2, -1 for moves to T.
Joined joined(const bool mark, const int m5) {
    Joined j;
    auto& m = j.m;
    j.s1 = m.sw(1200, 0);
    j.s2 = m.sw(2000, 0);
    j.t = m.sw(1700, 5);
    m.t.nodes[j.t].trap = mark ? 2 : 0;
    const auto p_w = m.piece(m.end(0, 0), 0, j.s1, 0);
    const auto p_1 = m.piece(j.s1, 1, j.s2, 1);
    const auto p_3 = m.piece(j.s1, 2, j.t, 0, 510);
    const auto p_on = m.piece(j.t, 1, j.s2, 2, 300);
    const auto dead = m.piece(j.t, 2, m.end(1720, 15), 0, mark ? 20 : 600);
    const auto p_e = m.piece(j.s2, 0, m.end(6000, 0), 0);
    const auto st = m.station("О");
    m.signal(p_w, 900, +1, "Н", F::entry);
    m.signal(p_e, 300, -1, "Ч", F::entry);
    m.signal(p_1, 40, -1, "Ч1", F::exit);
    m.signal(p_1, 700, +1, "Н1", F::exit);
    m.signal(p_3, 40, -1, "Ч3", F::exit);
    m.signal(p_3, 450, +1, "Н3", F::exit);
    if (m5 != 0) m.signal(p_on, 150, m5, "М5", F::shunt);
    if (!mark) m.signal(dead, 500, -1, "М7", F::shunt);
    m.area(st, p_w, 900, 1200);
    for (const auto p : {p_1, p_3, p_on, dead}) m.whole(st, p);
    m.area(st, p_e, 0, 300);
    m.track(st, "I", p_1, 40, 700);
    m.track(st, "3", p_3, 40, 450);
    if (!mark) m.track(st, "5", dead, 60, 600);
    return j;
}

const sg::FlankEnd* first(const std::vector<sg::FlankEnd>& ends, const sg::FlankKind kind) {
    const auto it = std::find_if(ends.begin(), ends.end(), [&](const auto& e) { return e.kind == kind; });
    return it == ends.end() ? nullptr : &*it;
}

// A trap switch past the switch of the route: always the route's flank one.
void test_trap() {
    const auto j = joined(true, -1);
    Desk d(sg::build_route(j.m.t, j.m.rs));
    if (!d.built.ok()) return;
    const auto& in = d.in();
    const auto t = d.sw(j.m, j.t), s2 = d.sw(j.m, j.s2);
    const auto route = d.route("Ч-IП"), over = d.route("М5-3П м");
    if (route == sg::RouteId::none || over == sg::RouteId::none) return;
    const auto number = in.at(t).number;
    // The way track 3 joins s2 by: the one Ч → I does not take.
    const auto taken = std::find_if(in.at(route).switches.begin(), in.at(route).switches.end(), [&](const auto& w) { return w.sw == s2; });
    const auto ends = sg::flank_walk(in, s2, taken != in.at(route).switches.end() && !taken->minus);
    check(ends.size() == 1 && ends[0].kind == sg::FlankKind::trap && ends[0].sw == t && !ends[0].minus, "trap: the walk comes to it, М5 facing the other way is no protection");
    const auto guards = in.guards_of(route);
    check(guards.size() == 1 && guards[0].sw == t && !guards[0].minus && in.guard(t) && !in.guard(s2), "trap: it is the flank one of Ч → IП");
    check(in.guards_of(d.route("Ч-3П")).empty() && in.guards_of(over).empty(), "trap: not of the routes over it");
    check(!sg::stand_together(in, route, over) && sg::stand_together(in, route, d.route("Н-3П")), "trap: Ч → IП and М5 → 3П do not stand together, Ч → IП and Н → 3П do");
    // Thrown back with the route.
    check(d.turn(t, true), "trap: thrown to the track by hand: " + d.said);
    d.run(60);
    check(d.lies(t, true) && d.set("Ч-IП"), "trap: Ч → IП is set with it off its place: " + d.said);
    check(!d.open("Ч-IП") && !d.st().switches[ix(t)].minus, "trap: the route throws it, the signal waits");
    check(has(d.why("Ч"), "охранная стрелка " + number + " переводится в плюс"), "trap: «Почему» says so: " + d.why("Ч"));
    d.run(60);
    check(d.lies(t, false) && d.open("Ч-IП"), "trap: it lies into the dead end, Ч is open");
    check(has(d.why("Ч"), "охранные отведены от маршрута: " + number + " плюс"), "trap: «Почему» names it: " + d.why("Ч"));
    const auto* holder = sg::flank_holder(in, d.st(), t);
    check(holder && holder->route == route, "trap: the route holds it");
    // Neither by hand nor by a route.
    std::vector<sg::Reason> reasons;
    check(!d.turn(t, true, &reasons) && reasons.size() == 1 && reasons[0].code == sg::ReasonCode::flank_of, "trap: a directive is refused");
    check(has(d.said, "стрелка " + number + " — охранная маршрута Ч → IП"), "trap: in words: " + d.said);
    check(d.order(sg::ThrowSwitch{t, true, true}) == sg::Outcome::refused, "trap: the auxiliary throw too: " + d.said);
    check(!d.set("М5-3П м", &reasons) && !reasons.empty() && reasons[0].code == sg::ReasonCode::flank_of && reasons[0].waits, "trap: М5 → 3П is refused by it: " + d.said);
    // An older console: the words it knows.
    auto older = reasons;
    sg::for_level(11, older);
    check(older[0].code == sg::ReasonCode::switch_locked && older[0].subject == reasons[0].subject && older[0].by == reasons[0].by, "trap: a console of level 11 is told the switch is locked");
    // It holds till the section of s2 is let go, not till the route's end.
    for (const auto sec : in.at(route).sections) {
        d.stand(sec);
        d.run(2);
        if (sec == in.at(s2).section) break;
    }
    check(sg::flank_holder(in, d.st(), t) != nullptr, "trap: the train is on s2, it is held");
    d.drive("Ч-IП");
    d.run(5);
    check(sg::flank_holder(in, d.st(), t) == nullptr, "trap: s2 is behind the train, it is free");
    d.field.extents.clear();
    d.run(20);
    // The other way round: the route over it first.
    check(d.set("М5-3П м"), "trap: М5 → 3П is set: " + d.said);
    d.run(60);
    check(!d.set("Ч-IП", &reasons) && !reasons.empty() && reasons[0].code == sg::ReasonCode::flank_locked, "trap: Ч → IП is refused");
    check(has(d.said, "охранная стрелка " + number + " замкнута в другом положении в маршруте М5 → 3П"), "trap: in words: " + d.said);
    d.cancel("М5-3П м");
    check(d.lies(t, true), "trap: it lies to the track still");
    // Cars on it, and it does not go.
    d.stand(in.at(t).section);
    d.run(2);
    check(!d.set("Ч-IП", &reasons) && reasons[0].code == sg::ReasonCode::flank_occupied && has(d.said, "охранную стрелку " + number + " нельзя перевести: секция"),
          "trap: under cars it is not thrown: " + d.said);
    d.field.extents.clear();
    d.run(2);
    check(d.order(sg::Block{sg::ref(t), true}) == sg::Outcome::done && !d.set("Ч-IП", &reasons) && reasons[0].code == sg::ReasonCode::flank_held, "trap: blocked, it is not thrown: " + d.said);
    check(d.order(sg::Block{sg::ref(t), false}) == sg::Outcome::done && d.set("Ч-IП"), "trap: unblocked, it is: " + d.said);
    d.run(60);
    check(d.open("Ч-IП"), "trap: Ч is open again");
    // Its control lost: the signal closes, the reason names it.
    d.field.no_control = {t};
    d.run(3);
    check(!d.open("Ч-IП") && has(d.why("Ч"), "охранная стрелка " + number + " без контроля"), "trap: no control of it, Ч is closed: " + d.why("Ч"));
    d.field.no_control.clear();
    // The consoles find the same by the graph they are sent.
    std::shared_ptr<sg::Infrastructure> back;
    const auto error = sg::infrastructure_from(sg::infrastructure_value(in, sg::RouteBuildOptions{}.search), back);
    check(error.empty() && back && back->hash == in.hash && back->guards_of(route).size() == 1, "trap: a console has it too: " + error);
}

// What makes no flank switch: a signal facing the route, a dead end, a crossover's other switch (it is one already).
void test_others() {
    {
        const auto j = joined(true, +1);
        Desk d(sg::build_route(j.m.t, j.m.rs));
        if (!d.built.ok()) return;
        const auto s2 = d.sw(j.m, j.s2);
        const auto ends = sg::flank_walk(d.in(), s2, true), others = sg::flank_walk(d.in(), s2, false);
        const auto* by = first(ends, sg::FlankKind::signal);
        if (!by) by = first(others, sg::FlankKind::signal);
        bool m5 = false;
        for (const auto* list : {&ends, &others})
            for (const auto& e : *list) m5 = m5 || (e.kind == sg::FlankKind::signal && d.in().at(e.signal).name == "М5");
        check(by && m5 && d.in().guards_of(d.route("Ч-IП")).empty(), "a signal facing the route protects it: the trap switch behind is no flank one");
        const auto t = d.sw(j.m, j.t);
        check(d.set("Ч-IП") && d.turn(t, true), "a signal facing the route: the trap switch is thrown freely: " + d.said);
    }
    {
        // A dead end at the route's switch: the track itself ends.
        TrackMaker m;
        const auto s = m.sw(1200, 0);
        const auto p_w = m.piece(m.end(0, 0), 0, s, 0), p_1 = m.piece(s, 1, m.end(3000, 0), 0), p_d = m.piece(s, 2, m.end(1300, 8), 0);
        const auto st = m.station("О");
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_1, 700, +1, "Н1", F::exit);
        m.area(st, p_w, 900, 1200);
        m.area(st, p_1, 0, 900);
        m.whole(st, p_d);
        m.track(st, "I", p_1, 60, 700);
        Desk d(sg::build_route(m.t, m.rs));
        if (!d.built.ok()) return;
        const auto id = d.sw(m, s);
        const auto plus = sg::flank_walk(d.in(), id, false), minus = sg::flank_walk(d.in(), id, true);
        check((plus.size() == 1 && plus[0].kind == sg::FlankKind::dead_end) != (minus.size() == 1 && minus[0].kind == sg::FlankKind::dead_end),
              "a dead end: one way of the switch ends in it");
        const auto report = sg::flank_report(d.in());
        check(report.dead_end == 1 && report.trap == 0 && report.doubts.empty() && d.in().guards_of(d.route("Н-IП")).empty(), "a dead end: nothing to lock and nothing to ask");
    }
    {
        // Two main tracks and a crossover.
        TrackMaker m;
        const auto a = m.sw(1500, 0), b = m.sw(1600, 5);
        const auto w1 = m.piece(m.end(0, 0), 0, a, 0), e1 = m.piece(a, 1, m.end(4000, 0), 0);
        const auto w2 = m.piece(m.end(0, 5), 0, b, 1), e2 = m.piece(b, 0, m.end(4000, 5), 0);
        const auto x = m.piece(a, 2, b, 2);
        const auto st = m.station("О");
        m.signal(w1, 1000, +1, "Н", F::entry);
        m.signal(w2, 1000, +1, "НД", F::entry, true);
        m.signal(e1, 1200, +1, "Н1", F::exit);
        m.signal(e2, 1200, +1, "Н2", F::exit);
        m.area(st, w1, 1000, 1500);
        m.area(st, w2, 1000, 1600);
        m.area(st, e1, 0, 1400);
        m.area(st, e2, 0, 1400);
        m.whole(st, x);
        m.track(st, "I", e1, 300, 1200);
        m.track(st, "II", e2, 300, 1200);
        Desk d(sg::build_route(m.t, m.rs));
        if (!d.built.ok()) return;
        const auto sa = d.sw(m, a), sb = d.sw(m, b);
        check(d.in().at(sa).pair == sb, "a crossover: the two are a pair");
        const auto ends = sg::flank_walk(d.in(), sa, true);
        check(ends.size() == 1 && ends[0].kind == sg::FlankKind::crossover && ends[0].sw == sb && !ends[0].minus, "a crossover: the walk comes to the other switch");
        const auto& r = d.in().at(d.route("Н-IП"));
        check(std::any_of(r.switches.begin(), r.switches.end(), [&](const auto& w) { return w.sw == sb && w.flank && !w.minus; }) && d.in().guards_of(d.route("Н-IП")).empty(),
              "a crossover: the other switch is the route's already");
        check(d.turn(sa, true), "a crossover: thrown by hand: " + d.said);
        d.run(100);
        check(d.set("Н-IП"), "a crossover: Н → IП is set: " + d.said);
        d.run(100);
        check(d.open("Н-IП") && d.lies(sa, false) && d.lies(sb, false), "a crossover: both lie straight");
        check(!d.turn(sb, true) && has(d.said, "замкнута в маршруте Н → IП"), "a crossover: the other one is held: " + d.said);
        check(d.set("НД-IIП"), "a crossover: the next track's route stands beside: " + d.said);
        d.run(20);
        check(d.open("Н-IП") && d.open("НД-IIП"), "a crossover: both signals are open");
    }
}

// An ordinary switch that could protect: only offered, never locked.
void test_offered() {
    const auto j = joined(false, -1);
    Desk d(sg::build_route(j.m.t, j.m.rs));
    if (!d.built.ok()) return;
    const auto& in = d.in();
    const auto t = d.sw(j.m, j.t), s2 = d.sw(j.m, j.s2);
    const auto route = d.route("Ч-IП"), over = d.route("М5-3П м");
    if (route == sg::RouteId::none || over == sg::RouteId::none) return;
    check(in.guards_of(route).empty() && !in.guard(t), "a switch other routes run over: no flank one");
    const auto report = sg::flank_report(in);
    const auto doubt = std::find_if(report.doubts.begin(), report.doubts.end(), [&](const auto& x) { return x.at == s2 && x.sw == t; });
    check(doubt != report.doubts.end() && doubt->lost > 0 && doubt->routes > 0, "... it is told of, with the pairs it would part");
    if (doubt != report.doubts.end() && doubt->lost > 0) {
        check(sg::stand_together(in, doubt->route, doubt->other), "... the pair named stands together now");
        const auto way = std::find_if(in.at(doubt->other).switches.begin(), in.at(doubt->other).switches.end(), [&](const auto& w) { return w.sw == t; });
        check(way != in.at(doubt->other).switches.end() && way->minus != doubt->minus, "... the other one runs over the switch the other way");
    }
    check(d.set("Ч-IП"), "Ч → IП is set: " + d.said);
    d.run(60);
    check(d.set("М5-3П м"), "М5 → 3П beside it: " + d.said);
    d.run(60);
    check(d.open("Ч-IП") && d.open("М5-3П м"), "both stand together as before");
    // With no signal between them nothing is parted: it is offered with no loss.
    const auto k = joined(false, 0);
    Desk e(sg::build_route(k.m.t, k.m.rs));
    if (!e.built.ok()) return;
    const auto spare = sg::flank_report(e.in());
    const auto at = std::find_if(spare.doubts.begin(), spare.doubts.end(), [&](const auto& x) { return x.at == e.sw(k.m, k.s2); });
    check(at != spare.doubts.end() && at->lost == 0, "with no route between them it would part nothing, and it is not locked all the same");
    check(e.in().guards_of(e.route("Ч-IП")).empty(), "... not locked");
}

// The walk goes on over a switch it comes to by the stem: a trap switch behind it protects, and each way has its own end.
void test_over_a_stem() {
    TrackMaker m;
    const auto s1 = m.sw(3000, 0), s = m.sw(2800, 6), t = m.sw(2600, 6);
    m.t.nodes[t].trap = 2;
    const auto p_w = m.piece(m.end(0, 0), 0, s1, 1), p_e = m.piece(s1, 0, m.end(6000, 0), 0);
    const auto p_j = m.piece(s, 0, s1, 2, 200), p_t = m.piece(t, 1, s, 1, 200), p_a = m.piece(m.end(1000, 6), 0, t, 0), p_d = m.piece(t, 2, m.end(2620, 12), 0, 20);
    const auto p_b = m.piece(m.end(2000, 30), 0, s, 2, 800);
    const auto st = m.station("О");
    m.signal(p_w, 1500, +1, "Н", F::entry);
    m.signal(p_w, 2700, +1, "Н1", F::exit);
    m.signal(p_e, 400, -1, "Ч", F::entry);
    m.signal(p_w, 1700, -1, "Ч1", F::exit);
    m.signal(p_a, 1500, +1, "Н3", F::exit);
    m.signal(p_a, 100, -1, "Ч3", F::exit);
    m.signal(p_b, 700, +1, "М9", F::shunt);
    m.area(st, p_w, 1500, 3000);
    m.area(st, p_e, 0, 400);
    for (const auto p : {p_j, p_t, p_a, p_d, p_b}) m.whole(st, p);
    m.track(st, "I", p_w, 1700, 2700);
    m.track(st, "3", p_a, 100, 1500);
    Desk d(sg::build_route(m.t, m.rs));
    if (!d.built.ok()) return;
    const auto one = d.sw(m, s1), trap = d.sw(m, t);
    auto ends = sg::flank_walk(d.in(), one, true);
    if (!first(ends, sg::FlankKind::trap)) ends = sg::flank_walk(d.in(), one, false);
    const auto* by = first(ends, sg::FlankKind::signal);
    const auto* safe = first(ends, sg::FlankKind::trap);
    check(ends.size() == 2 && by && d.in().at(by->signal).name == "М9" && safe && safe->sw == trap, "over a stem: М9 by the one way, the trap switch by the other");
    const auto guards = d.in().guards_of(d.route("Ч-IП"));
    check(guards.size() == 1 && guards[0].sw == trap, "over a stem: the trap switch is the flank one of Ч → IП");
}

// A joint by a signal nearer to a switch than its two ways clear: a branch 1 in 20 clears at 82 m, the signal stands at 35.
//
//   ─Н─<s>──────────────[I]──────        `on_plus`: the near joint is on track I's way instead, a switch W past it
//         \──М1──<W>────[3]──────
//                   \───[5]──────
struct Near {
    TrackMaker m;
    std::uint32_t s = 0, w = 0;
};
Near near_joint(const bool on_plus, const double joint, const bool with_switch = true) {
    Near n;
    auto& m = n.m;
    n.s = m.sw(1200, 0);
    const double x = 1200 + 200;
    const auto p_w = m.piece(m.end(0, 0), 0, n.s, 0);
    const auto st = m.station("О");
    const int near = on_plus ? 1 : 2, far = 3 - near;
    const double zn = on_plus ? 0.0 : 10.0, zf = on_plus ? 10.0 : 0.0;
    // The far way: a bend at 200 m, then on along x.
    const auto f_bend = m.end(3000, zf * 9);
    const auto p_far = m.piece(n.s, far, f_bend, 0);
    m.area(st, p_w, 900, 1200);
    m.signal(p_w, 900, +1, "Н", F::entry);
    m.whole(st, p_far);
    m.signal(p_far, 1500, +1, on_plus ? "Н3" : "Н1", F::exit);
    m.track(st, on_plus ? "3" : "I", p_far, 150, 1500);
    if (with_switch) {
        n.w = m.sw(x, zn);
        const auto p_near = m.piece(n.s, near, n.w, 0);
        const auto p_a = m.piece(n.w, 1, m.end(3000, zn * 9), 0), p_b = m.piece(n.w, 2, m.end(3000, zn * 9 + (on_plus ? -60 : 60)), 0);
        m.signal(p_near, joint, +1, "М1", F::shunt);
        m.signal(p_a, 1300, +1, on_plus ? "Н1" : "Н3", F::exit);
        m.signal(p_b, 1300, +1, "Н5", F::exit);
        for (const auto p : {p_near, p_a, p_b}) m.whole(st, p);
        m.track(st, on_plus ? "I" : "3", p_a, 60, 1300);
        m.track(st, "5", p_b, 60, 1300);
    } else {
        const auto p_near = m.piece(n.s, near, m.end(3000, zn * 9), 0);
        m.signal(p_near, joint, -1, on_plus ? "Ч1" : "Ч3", F::exit);
        m.signal(p_near, 1500, +1, on_plus ? "Н1" : "Н3", F::exit);
        m.whole(st, p_near);
        m.track(st, on_plus ? "I" : "3", p_near, joint, 1500);
    }
    return n;
}

void test_tight() {
    for (const bool on_plus : {false, true}) {
        const std::string what = on_plus ? "a near joint on the straight way: " : "a near joint on the branch: ";
        const auto n = near_joint(on_plus, 35);
        Desk d(sg::build_route(n.m.t, n.m.rs));
        if (!d.built.ok()) return;
        const auto& in = d.in();
        const auto s = d.sw(n.m, n.s), w = d.sw(n.m, n.w);
        const auto beyond = in.tight.empty() ? in.at(w).section : in.tight[0].section; // the part of the throat between the two switches
        const std::string far = on_plus ? "Н-3П" : "Н-IП", mine = on_plus ? "Н-IП" : "Н-3П";
        const auto far_id = d.route(far), mine_id = d.route(mine);
        if (far_id == sg::RouteId::none || mine_id == sg::RouteId::none) return;
        const auto& joints = d.built.report.tight_joints;
        check(joints.size() == 1 && joints[0].taken && joints[0].signals == "М1" && std::abs(joints[0].joint_m - 35.0) < 1.0 && std::abs(joints[0].clear_m - 82.0) < 6.0,
              what + "found, clear " + (joints.empty() ? std::string("none") : std::to_string(joints[0].clear_m)));
        const auto beside = in.beside_of(far_id);
        check(in.tight.size() == 1 && beside.size() == 1 && beside[0].section == beyond && beside[0].at == s && in.at(far_id).sections[beside[0].place] == in.at(s).section, what + "beside the way of the other one");
        check(in.beside_of(mine_id).empty(), what + "the route over it has the section as its own");
        // Free: nothing stands against it.
        check(d.set(far), what + "nothing there, the route is set: " + d.said);
        d.run(60);
        check(d.open(far), what + "Н is open");
        // A train comes there past the open signal: it stays open.
        d.stand(beyond);
        d.run(5);
        check(d.open(far), what + "an open signal is not closed by it");
        d.cancel(far);
        // The route locked and its signal kept closed by a block of it: nothing against the way but that.
        d.field.extents.clear();
        d.run(2);
        check(d.set(far) && d.order(sg::Block{sg::ref(in.signal("О:Н")), true}) == sg::Outcome::done, what + "set, its signal blocked: " + d.said);
        d.run(60);
        check(!d.open(far) && has(d.why("Н"), "негабаритные рядом с маршрутом свободны: " + in.at(beyond).name), what + "«Почему» tells of it: " + d.why("Н"));
        d.stand(beyond);
        d.run(3);
        check(d.order(sg::Block{sg::ref(in.signal("О:Н")), false}) == sg::Outcome::done, what + "unblocked: " + d.said);
        d.run(5);
        check(!d.open(far), what + "a closed signal does not open while it is occupied");
        check(has(d.why("Н"), "занята негабаритная секция " + in.at(beyond).name), what + "«Почему» names the section: " + d.why("Н"));
        d.cancel(far);
        // Occupied before: refused, in words.
        std::vector<sg::Reason> reasons;
        check(!d.set(far, &reasons) && reasons.size() == 1 && reasons[0].code == sg::ReasonCode::tight_occupied && reasons[0].waits, what + "occupied, the route is refused");
        const auto words = "занята негабаритная секция " + in.at(beyond).name + " (у стрелки " + in.at(s).number + ")";
        check(has(d.said, words), what + "in words: " + d.said);
        auto older = reasons;
        sg::for_level(11, older);
        check(older[0].code == sg::ReasonCode::section_occupied && older[0].by == sg::ObjectRef{}, what + "a console of level 11 is told the section is occupied");
        check(d.st().sections[ix(beyond)].locked_by == sg::RouteInstanceId::none, what + "nothing of it is locked");
        // The consoles find the same by what they are sent; an older program passes the word over.
        std::shared_ptr<sg::Infrastructure> back;
        auto sent = sg::infrastructure_value(in, sg::RouteBuildOptions{}.search);
        const auto error = sg::infrastructure_from(sent, back);
        check(error.empty() && back && back->hash == in.hash && back->tight.size() == 1 && back->beside_of(far_id).size() == 1, what + "a console has it too: " + error);
        const auto piece = sg::piece_of(in, in.at(far_id).start, 1);
        std::size_t beside_there = 0;
        for (std::size_t i = 0; i < piece->routes.size(); ++i) beside_there += piece->beside_of(static_cast<sg::RouteId>(i)).size();
        check(piece->tight.size() == 1 && beside_there >= 1, what + "a test cut out of the line has it too");
    }
    // The far section's own switch: reached by one of its ways, what runs over the other way does not come near.
    {
        TrackMaker m;
        const auto s = m.sw(1200, 0), w = m.sw(1290, 4.5);
        const auto p_w = m.piece(m.end(0, 0), 0, s, 0), p_1 = m.piece(s, 1, m.end(3000, 0), 0), p_x = m.piece(s, 2, w, 2);
        const auto p_3w = m.piece(m.end(0, 4.5), 0, w, 1), p_3 = m.piece(w, 0, m.end(3000, 4.5), 0);
        const auto st = m.station("О");
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_3w, 900, +1, "НД", F::entry, true);
        m.signal(p_x, 35, +1, "М1", F::shunt);
        m.signal(p_1, 1500, +1, "Н1", F::exit);
        m.signal(p_3, 1300, +1, "Н3", F::exit);
        m.area(st, p_w, 900, 1200);
        m.area(st, p_3w, 900, 1290);
        for (const auto p : {p_1, p_x, p_3}) m.whole(st, p);
        m.track(st, "I", p_1, 150, 1500);
        m.track(st, "3", p_3, 100, 1300);
        Desk d(sg::build_route(m.t, m.rs));
        if (!d.built.ok()) return;
        const auto id = d.sw(m, w);
        const auto beside = d.in().beside_of(d.route("Н-IП"));
        check(beside.size() == 1 && beside[0].toward == id, "a switch past the joint: the section is looked at by it");
        if (beside.size() != 1) return;
        d.stand(d.in().at(id).section);
        d.run(2);
        check(d.lies(id, !beside[0].toward_minus) && d.set("Н-IП"), "a switch past the joint: it lies away, a train over it is no matter: " + d.said);
        d.cancel("Н-IП");
        d.field.extents.clear();
        d.run(2);
        // (Its pair's switch is Н → I's own: the crossover is let to the joint by hand and the train stands there.)
        check(d.turn(id, beside[0].toward_minus), "a switch past the joint: thrown to it: " + d.said);
        d.run(100);
        d.stand(d.in().at(id).section);
        d.run(2);
        std::vector<sg::Reason> reasons;
        check(!d.set("Н-IП", &reasons) && std::any_of(reasons.begin(), reasons.end(), [](const auto& r) { return r.code == sg::ReasonCode::tight_occupied; }),
              "a switch past the joint: to the joint, and the train is in the way: " + d.said);
    }
    // Clear of it, or none of the route's signals at the joint: nothing.
    {
        const auto n = near_joint(false, 120);
        const auto built = sg::build_route(n.m.t, n.m.rs);
        check(built.ok() && built.report.tight_joints.empty() && built.infra->tight.empty(), "a joint at 120 m clears");
        auto bare = near_joint(false, 35);
        std::erase_if(bare.m.t.signals, [](const auto& g) { return g.name == "М1"; });
        const auto other = sg::build_route(bare.m.t, bare.m.rs);
        check(other.ok() && other.report.tight_joints.empty(), "a joint of the builder's own is not counted");
    }
    // A station's track past it: told of, not looked at, for a train stands there at its signal always.
    {
        const auto n = near_joint(false, 35, false);
        const auto built = sg::build_route(n.m.t, n.m.rs);
        check(built.ok() && built.report.tight_joints.size() == 1 && !built.report.tight_joints[0].taken && built.infra->tight.empty(), "a track past the joint is only told of");
        sg::RouteBuildOptions options;
        options.tight_tracks = true;
        Desk d(sg::build_route(n.m.t, n.m.rs, {}, options));
        if (!d.built.ok()) return;
        check(d.in().tight.size() == 1 && d.in().hash == built.infra->hash, "... unless asked for; the hash is the same");
        d.stand(d.in().section("О:3П"));
        d.run(2);
        check(!d.set("Н-IП") && has(d.said, "занята негабаритная секция 3П"), "... then the route waits for it: " + d.said);
    }
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    check(sg::rules_version == 28, "the rules are 28");
    test_trap();
    test_others();
    test_offered();
    test_over_a_stem();
    test_tight();
    if (failures == 0) std::printf("signalling flanks: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
