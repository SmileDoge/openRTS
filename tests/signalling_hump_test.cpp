// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The hump yards (signalling/hump_data.hpp, hump.hpp; docs/native-signalling-implementation.md, "The hump"): a made-up
// station with two approach tracks and four yard tracks. What is found on it by the rule, the hump signal, its fast
// switches, cars rolled over it by a program (its queue, «00», «Замена», a cut that catches up, one that stops), the
// retarders and their air, the ДСПГ's seat beside the ДСП's, and what a console of an older level has of it.

#include "made_hump.hpp"

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/hump.hpp>
#include <openrts/signalling/hump_data.hpp>
#include <openrts/signalling/hump_ground.hpp>
#include <openrts/signalling/plan.hpp>
#include <openrts/signalling/route_corrections.hpp>
#include <openrts/signalling/sim/room.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using sg::ix;
using openrts::tests::edge_to;
using openrts::tests::places;
using openrts::tests::yard_plan;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}
template <class A, class B> void same(const A& a, const B& b, const std::string& what) {
    if (!(a == b)) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}
void same_text(const std::string& a, const std::string& b, const std::string& what) {
    check(a == b, what + ": \"" + a + "\", not \"" + b + "\"");
}

std::shared_ptr<sg::Infrastructure> yard(const sg::HumpFile& file = {}, std::vector<std::string>* notes = nullptr, const bool beside = false) {
    auto built = sg::build(yard_plan(true, 0.0, beside));
    check(built.ok(), "the yard is built: " + built.error);
    if (!built.ok()) std::exit(1);
    built.infra->set_humps(sg::derive_humps({{"Горка", file}}, *built.infra, places(*built.infra), notes));
    return built.infra;
}

std::string way_text(const sg::Infrastructure& in, const std::vector<sg::SwitchSetting>& way) {
    std::string text;
    for (const auto& w : way) text += (text.empty() ? "" : " ") + in.at(w.sw).number + (w.minus ? "-" : "+");
    return text;
}

void data() {
    std::vector<std::string> notes;
    const auto infra = yard({}, &notes);
    const auto& in = *infra;
    check(notes.empty(), "nothing is wrong with the yard" + (notes.empty() ? std::string() : ": " + notes.front()));
    check(in.humps.size() == 1, "one hump is found");
    if (in.humps.empty()) std::exit(1);
    const auto& h = in.humps.front();
    check(in.hump_of(in.station("Горка")) == &h, "it is the station's");
    same_text(in.at(h.head).number, "3", "the head switch");
    same_text(in.at(h.gate).name, "1СП", "the gate");
    check(h.dir == 1 && h.approaches.size() == 2 && h.tracks.size() == 4, "two approach tracks, four tracks");
    const auto& a = h.approaches[0];
    same_text(a.track, "10", "the first approach track");
    same_text(way_text(in, a.way), "1+", "its way to the head");
    check(a.pull_up == in.signal("Горка:НМПГ1"), "the signal before the hump is found on track 10");
    check(a.lights == (sg::Hump::slow | sg::Hump::normal | sg::Hump::fast | sg::Hump::back), "its signal has every light");
    check(h.approaches[1].pull_up == sg::SignalId::none, "track 11 has no such signal");
    same_text(way_text(in, h.approaches[1].way), "1-", "track 11's way to the head");
    const char* const ways[] = {"3+ 5+", "3+ 5-", "3- 7+", "3- 7-"};
    for (std::size_t t = 0; t < 4; ++t) {
        same_text(h.tracks[t].number, std::to_string(t + 1), "a track's number");
        same_text(way_text(in, h.tracks[t].way), ways[t], "track " + std::to_string(t + 1));
    }
    check(h.brakes.size() == 8, "eight retarders' positions: " + std::to_string(h.brakes.size()));
    if (h.brakes.size() == 8) {
        check(h.brakes[0].position == 1 && h.brakes[0].retarders == std::vector<std::uint32_t>{1, 2} && h.brakes[0].tracks.size() == 4, "the first one is of two retarders, for every track");
        check(h.brakes[1].position == 2 && h.brakes[1].tracks == std::vector<std::uint16_t>{0, 1}, "the second one by the bunches");
        check(h.brakes[3].position == 3 && h.brakes[3].retarders == std::vector<std::uint32_t>{5} && !h.brakes[3].rest, "the third one on each track");
        check(h.brakes[7].position == 4 && h.brakes[7].rest && h.brakes[7].retarders == std::vector<std::uint32_t>{9} && h.brakes[7].tracks == std::vector<std::uint16_t>{0}, "the far end's is the fourth, where the cuts come to rest");
        check(h.join.most == 30 && h.join.limit == 50 && h.interval == 30, "the speeds the cuts come together at and the interval, where the file says nothing");
    }
    const auto mine = [&](const char* name) { return std::find(h.signals.begin(), h.signals.end(), in.signal(std::string("Горка:") + name)) != h.signals.end(); };
    for (const char* n : {"Г1", "Г2", "МГ1", "МГ2", "М31", "М34"}) check(mine(n), std::string("the hump's console has signal ") + n);
    check(!mine("М2") && !mine("НМПГ1") && !mine("М10") && !mine("М36"), "... and not the station's");
    check(h.tree.size() == 4, "the hump's fast switches are 1, 3, 5, 7");
    check(in.hump_switch(in.sw("Горка:5")) && !in.hump_switch(in.sw("Горка:2")) && !in.hump_switch(in.sw("Горка:6")), "... the station's others are as they were");

    // What the file says instead of the rule.
    std::string error;
    const auto corrections = sg::parse_route_corrections(R"({ humps: { "Горка": { signals: ["Г1"], tracks: ["1", "2", "3"], pull_up: { "10": "" }, force: { "1": 60, "3": 80 }, held: false, air: { closes: 4.5, refill: 0.1 } } } })", &error);
    check(corrections.has_value(), "the file reads: " + error);
    if (!corrections) return;
    const auto own = yard(corrections->humps.at("Горка"));
    const auto& o = own->humps.front();
    check(o.approaches.size() == 1 && o.tracks.size() == 3 && o.approaches[0].pull_up == sg::SignalId::none, "one approach track, three tracks, no signal before the hump, as it says");
    check(o.brakes[0].force == 60 && o.brakes[1].force == 100 && o.brakes[3].force == 80 && !o.brakes[0].held, "the forces and the way of holding as it says");
    check(o.air.closes == 4500 && o.air.refill == 100 && o.air.full == 7500, "the air as it says");
    for (const auto& [text, part] : std::map<std::string, std::string>{{R"({ humps: [] })", "humps"},
                                                                      {R"({ humps: { "Горка": { slope: 1 } } })", "slope"},
                                                                      {R"({ humps: { "Горка": { force: 200 } } })", "force"},
                                                                      {R"({ humps: { "Горка": { air: { full: 5, closes: 6 } } } })", "air"}})
        check(!sg::parse_route_corrections(text, &error) && error.find(part) != std::string::npos, "wrong: " + text + ": " + error);
    notes.clear();
    check(sg::derive_humps({{"Нет такой", {}}}, in, {}, &notes).empty() && notes.size() == 1, "a station the map has not is told of");
    // A station with no hump signals has no hump.
    const auto plain = sg::build(yard_plan(false));
    notes.clear();
    check(sg::derive_humps({{"Горка", {}}}, *plain.infra, {}, &notes).empty() && notes.size() == 1, "... and one with no hump signals");

    // The line's text: with the hump and without.
    const auto before = sg::canonical_text(sg::infrastructure_value(*plain.infra, {}));
    check(before.find("humps") == std::string::npos, "a line with no hump has no word of it");
    std::shared_ptr<sg::Infrastructure> back;
    error = sg::infrastructure_from(sg::infrastructure_value(in, {}), back);
    check(back != nullptr && error.empty(), "the line reads back: " + error);
    if (back) check(back->humps == in.humps && back->hash == in.hash && back->hump_switch(in.sw("Горка:3")), "... with its hump");
}

// The yard at work: its World, the hump's control and cars that roll where the switches lie.
struct Yard {
    std::shared_ptr<sg::Infrastructure> infra;
    sg::World world;
    sg::HumpControl control;
    sg::TickOutput out;
    sg::Field field;
    std::vector<std::string> journal;
    std::vector<sg::Reply> replies;
    std::vector<sg::ThrowSwitch> thrown;
    std::uint64_t number = 1;
    struct Car {
        std::uint64_t lead = 0;
        std::deque<std::uint32_t> edges; // the first car's first
        std::int64_t at = 0;             // of its first car, along the first edge
        std::int64_t length = 28'000;
        std::int64_t speed = 0; // mm a tick
        bool engine = false;
        int cars = 2;
    };
    std::vector<Car> cars;
    sg::HumpGround ground;

    explicit Yard(const sg::HumpFile& file = {}, const bool beside = false) : infra(yard(file, nullptr, beside)), world(infra, sg::game_settings(), 7), control(*infra, 0), ground(*infra, infra->humps.front(), openrts::tests::places(*infra)) {
        world.set_control(in().station("Горка"), sg::Control::dsp, 1);
        world.set_hump(in().station("Горка"), 2);
        run(1);
    }
    [[nodiscard]] const sg::Infrastructure& in() const { return *infra; }
    [[nodiscard]] const sg::State& st() const { return world.state(); }
    [[nodiscard]] const sg::SwitchState& sw(const char* n) const { return st().switches[ix(in().sw(std::string("Горка:") + n))]; }
    [[nodiscard]] sg::SignalId signal(const char* n) const { return in().signal(std::string("Горка:") + n); }

    // A string of cars before (or past) point (x, y), its first car `mm` along the edge that leads there.
    Car& put(const std::uint64_t lead, const double x, const double y, const std::int64_t at, const std::int64_t speed) {
        Car c;
        c.lead = lead;
        c.edges.push_back(edge_to(in(), x, y));
        c.at = at;
        c.speed = speed;
        cars.push_back(c);
        return cars.back();
    }
    [[nodiscard]] Car* car(const std::uint64_t lead) {
        const auto it = std::find_if(cars.begin(), cars.end(), [&](const Car& c) { return c.lead == lead; });
        return it != cars.end() ? &*it : nullptr;
    }
    [[nodiscard]] std::string where(const std::uint64_t lead) {
        const auto* c = car(lead);
        return c ? in().at(in().edges[c->edges.front()].section).name : std::string("?");
    }

    void move() {
        for (auto& c : cars) {
            c.at += c.speed;
            while (c.at > in().edges[c.edges.front()].length_mm) {
                const auto edge = c.edges.front();
                const auto node = in().edges[edge].b;
                int dir = +1;
                const auto next = in().ways(node, dir, edge);
                auto to = next[0];
                if (const auto id = in().nodes[node].sw; id != sg::SwitchId::none && next[1] != sg::no_edge) to = st().switches[ix(id)].minus ? in().at(id).minus : in().at(id).plus;
                if (to == sg::no_edge) {
                    c.speed = 0;
                    c.at = in().edges[edge].length_mm;
                    break;
                }
                c.at -= in().edges[edge].length_mm;
                c.edges.push_front(to);
            }
            // Its last car leaves the edges behind it.
            std::int64_t covered = c.at;
            std::size_t keep = 1;
            while (keep < c.edges.size() && covered < c.length) covered += in().edges[c.edges[keep++]].length_mm;
            c.edges.resize(keep);
        }
    }
    void run(const int ticks, const std::function<void()>& each = {}) {
        for (int i = 0; i < ticks; ++i) {
            move();
            if (each) each();
            field.extents.clear();
            sg::HumpCars seen;
            seen.on_track.assign(in().humps.front().tracks.size(), 0);
            for (const auto& c : cars) {
                sg::TrainExtent e;
                e.train = static_cast<sg::TrainId>(c.lead);
                e.number = std::to_string(c.lead);
                e.dir = +1;
                e.standing = c.speed == 0;
                e.edges.assign(c.edges.begin(), c.edges.end());
                field.extents.push_back(e);
                sg::HumpCars::Body b{.lead = c.lead, .sections = {}, .standing = c.speed == 0, .engine = c.engine, .cars = c.cars, .speed_kmh = static_cast<int>(c.speed * 36 / 1000)};
                for (const auto edge : c.edges)
                    if (const auto sec = in().edges[edge].section; std::find(b.sections.begin(), b.sections.end(), sec) == b.sections.end()) b.sections.push_back(sec);
                std::vector<sg::HumpGround::Lie> under;
                for (std::int64_t left = c.length, low = 0; const auto edge : c.edges) {
                    const auto high = edge == c.edges.front() ? c.at : in().edges[edge].length_mm;
                    low = std::max<std::int64_t>(0, high - left);
                    left -= high - low;
                    under.push_back({edge, static_cast<std::int32_t>(low), static_cast<std::int32_t>(high)});
                }
                if (!c.engine) b.reaches = ground.reaches(under, 7000, 7000);
                seen.bodies.push_back(std::move(b));
            }
            world.tick(field, out);
            for (const auto& j : out.journal) journal.push_back(j.text);
            for (const auto& r : out.replies) replies.push_back(r);
            const auto step = control.step(st(), seen, out.thrown);
            for (const auto& body : step.commands) {
                if (const auto* t = std::get_if<sg::ThrowSwitch>(&body)) thrown.push_back(*t);
                world.submit({.id = number++, .actor = {0, 0, sg::Role::server, {}}, .body = body, .reason = {}});
            }
            for (const auto& n : step.notes) journal.push_back(n.text);
        }
    }
    [[nodiscard]] sg::Actor hump_man() const { return {2, 1, sg::Role::hump, {in().station("Горка")}}; }
    [[nodiscard]] sg::Actor dsp() const { return {1, 1, sg::Role::dsp, {in().station("Горка")}}; }
    // A command and its answer: the first reason, none for a done one.
    sg::ReasonCode give(const sg::Actor& actor, sg::CommandBody body) {
        const auto id = number++;
        world.submit({.id = id, .actor = actor, .body = std::move(body), .reason = {}});
        run(1);
        for (const auto& r : replies)
            if (r.command == id) return r.outcome == sg::Outcome::refused ? r.reasons.empty() ? sg::ReasonCode::no_path : r.reasons.front().code : sg::ReasonCode::none;
        check(false, "a command has its reply");
        return sg::ReasonCode::none;
    }
    sg::ReasonCode light(const char* name, const sg::Aspect aspect) { return give(hump_man(), sg::LightHump{signal(name), aspect}); }
    void ask(const sg::HumpAsk::What what, const std::string& track = {}, const bool on = false, const int brake = -1) {
        control.ask({.what = what, .track = track, .brake = brake, .on = on, .cuts = {}}, st().tick);
    }
    void add(const std::vector<std::string>& tracks) {
        for (const auto& t : tracks) ask(sg::HumpAsk::What::add, t);
    }
    [[nodiscard]] std::string queue() const {
        std::string text;
        for (const auto& t : control.view().queue) text += (text.empty() ? "" : " ") + t.track;
        return text;
    }
    [[nodiscard]] bool told(const std::string& part) const {
        return std::any_of(journal.begin(), journal.end(), [&](const std::string& line) { return line.find(part) != std::string::npos; });
    }
    [[nodiscard]] std::ptrdiff_t times(const std::string& line) const { return std::count(journal.begin(), journal.end(), line); }
    [[nodiscard]] std::string all() const {
        std::string text;
        for (const auto& line : journal) text += " [" + line + "]";
        return text;
    }
    [[nodiscard]] sg::Aspect shown(const char* name) const { return st().signals[ix(signal(name))].shown; }
};

using W = sg::HumpAsk::What;
using R = sg::ReasonCode;

// How fast the train is pushed under a light: its own speed as it is lit, another one by the ДСПГ's word.
void pushing() {
    sg::HumpFile file;
    file.push = {{{30, 10, 40}, {50}, {70, 60, 100}}};
    Yard y(file);
    const auto ask = [&](const std::int32_t speed) {
        sg::HumpAsk a, heard;
        a.what = sg::HumpAsk::What::speed;
        a.speed = speed;
        check(sg::hump_ask_from(sg::hump_ask_text(a), heard).empty() && heard.what == a.what && heard.speed == speed, "the console's word");
        y.control.ask(heard, y.st().tick);
        y.run(1);
        return y.control.view().pushing;
    };
    same(y.control.view().pushing, 0, "no light, no speed");
    same(ask(30), 0, "... and nothing to change");
    (void)y.light("Г1", sg::Aspect::green);
    y.run(1);
    same(y.control.view().pushing, 70, "the green's own");
    same(ask(60), 60, "down to its least");
    same(ask(100), 100, "up to its most");
    check(y.told("скорость надвига 10 км/ч"), "the journal has it");
    same(ask(110), 100, "no more");
    same(ask(50), 100, "no less");
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(1);
    same(y.control.view().pushing, 50, "another light: its own speed");
    same(ask(60), 50, "the yellow and green is not changed");
    (void)y.light("Г1", sg::Aspect::yellow);
    y.run(1);
    same(ask(10), 10, "the yellow's least");
    (void)y.light("Г1", sg::Aspect::red);
    y.run(1);
    same(y.control.view().pushing, 0, "closed");
    (void)y.light("Г1", sg::Aspect::yellow);
    y.run(1);
    same(y.control.view().pushing, 30, "lit again: its own once more");
    (void)y.light("Г1", sg::Aspect::white);
    y.run(1);
    same(y.control.view().pushing, 0, "«Назад» is no pushing");
}

// A switch of its way lost under «Назад»: it goes out as any light does.
void back_lost() {
    Yard y;
    (void)y.light("Г1", sg::Aspect::white);
    y.run(2);
    y.field.no_control = {y.in().sw("Горка:1")};
    y.run(1);
    same(y.st().signals[ix(y.signal("Г1"))].hump, sg::Aspect::red, "«Назад» goes out with its switch lost");
    same(y.shown("М10"), sg::Aspect::blue, "... and the signal along with it");
}

// The hump signal and the switches of its way.
void signal() {
    Yard y;
    same(y.shown("Г1"), sg::Aspect::blue, "the hump signal is closed");
    same(y.light("Г1", sg::Aspect::two_yellow), R::hump_light, "a light it has not is refused");
    // Track 11 lies by switch 1's minus: thrown in 0.6 s, the signal opens after it.
    same(y.light("Г2", sg::Aspect::yellow_green), R::none, "«Нормально» on track 11");
    same(y.shown("Г2"), sg::Aspect::blue, "it waits for switch 1");
    y.run(4);
    same(y.sw("1").position, sg::Position::moving, "a hump's switch goes on its way for 0.6 s");
    y.run(2);
    same(y.sw("1").position, sg::Position::minus, "... and is there");
    same(y.shown("Г2"), sg::Aspect::yellow_green, "the signal is lit");
    same(y.light("Г1", sg::Aspect::yellow), R::hump_lit, "one track is humped at a time");
    same(y.give(y.hump_man(), sg::ThrowSwitch{y.in().sw("Горка:1"), false, false}), R::hump_lit, "the switches of its way are not thrown under it");
    same(y.light("Г2", sg::Aspect::yellow), R::none, "«Медленно» instead");
    y.run(1);
    same(y.shown("Г2"), sg::Aspect::yellow, "it shows it");
    same(y.give(y.dsp(), sg::LightHump{y.signal("Г2"), sg::Aspect::red}), R::hump_area, "the hump signal is the ДСПГ's alone");
    same(y.light("Г2", sg::Aspect::red), R::none, "«Стоп»");
    same(y.shown("Г2"), sg::Aspect::blue, "it is closed in the same tick");
    // «Назад»: the signals along the approach track away from the hump go white, the hump signal itself stays closed.
    const auto& back = y.in().humps.front().approaches[0];
    same(sg::hump_tells(y.st(), back), sg::Aspect::red, "a closed one tells the train to stand");
    same(y.light("Г1", sg::Aspect::white), R::none, "«Назад» on track 10");
    same(sg::hump_tells(y.st(), back), sg::Aspect::red, "it waits for its switch");
    y.run(7);
    same(sg::hump_tells(y.st(), back), sg::Aspect::white, "the train is told to go back");
    same(y.shown("Г1"), sg::Aspect::blue, "... by no white of the hump signal: that is a shunting route's");
    same(y.shown("М10"), sg::Aspect::white, "the signal the train meets on its way back");
    same(y.shown("НМПГ1"), sg::Aspect::blue, "a signal to the hump stays closed");
    same(y.shown("М11"), sg::Aspect::blue, "... and so does one of the other approach track");
    back_lost();
    // A route over the hump's switches is not set under a lit signal, and the other way round.
    sg::SetRoute over{.start = y.signal("МГ1"), .end = {.signal = sg::SignalId::none, .section = y.in().section("Горка:10П")}, .kind = sg::RouteKind::shunting};
    same(y.give(y.hump_man(), over), R::hump_lit, "no route over the switches under a lit hump signal");
    (void)y.light("Г1", sg::Aspect::red);
    same(y.light("Г1", sg::Aspect::red), R::none, "«Стоп» pressed twice is no refusal");
    same(y.give(y.hump_man(), over), R::none, "with it closed the ДСПГ sets it: МГ1 is on his console");
    same(y.light("Г1", sg::Aspect::green), R::section_locked, "and the signal is not lit over it");
    // Lost under a lit signal: it closes by itself and stays so.
    Yard z;
    (void)z.light("Г1", sg::Aspect::green);
    z.run(2);
    same(z.shown("Г1"), sg::Aspect::green, "«Быстро»");
    z.field.no_control = {z.in().sw("Горка:1")};
    z.run(1);
    same(z.shown("Г1"), sg::Aspect::blue, "a switch of its way loses its control: the signal closes");
    z.field.no_control.clear();
    z.run(5);
    same(z.shown("Г1"), sg::Aspect::blue, "... and stays closed");
}

// A move beside the cars' way and a lit hump signal stand together (a hump's dispatcher, 2027-01-01: the signal of track 50
// was refused for a route from track 27 to track 51).
void beside() {
    const auto to_10 = [](const Yard& y, const char* from) {
        return sg::SetRoute{.start = y.signal(from), .end = {.signal = sg::SignalId::none, .section = y.in().section("Горка:10П")}, .kind = sg::RouteKind::shunting};
    };
    Yard y({}, true);
    const auto& h = y.in().humps.front();
    same_text(way_text(y.in(), h.approaches[0].way) + "; " + way_text(y.in(), h.approaches[1].way), "13- 1+; 1-", "the ways of the two hump signals");
    const auto rolls = [&](const int a, const char* section) { return sg::hump_rolls_over(y.in(), h, h.approaches[static_cast<std::size_t>(a)], y.in().section(std::string("Горка:") + section)); };
    check(rolls(0, "13СП") && !rolls(1, "13СП"), "switch 13 is on track 10's way alone");
    for (const char* s : {"1СП", "3СП", "5СП", "7СП"}) check(rolls(0, s) && rolls(1, s), std::string("both go over ") + s);
    check(!rolls(0, "27П") && !rolls(0, "6СП") && !rolls(0, "10П"), "... and over nothing beside, beyond or before");
    same(y.give(y.hump_man(), to_10(y, "М44")), R::none, "the route from track 27 to track 10");
    same(y.light("Г1", sg::Aspect::yellow_green), R::section_locked, "track 10's hump signal is not lit over it");
    same(y.light("Г2", sg::Aspect::yellow_green), R::none, "track 11's is: its cars go beside");
    y.run(7);
    same(y.shown("Г2"), sg::Aspect::yellow_green, "... and burns");
    same(y.shown("М44"), sg::Aspect::white, "... and so does the move's signal");
    Yard z({}, true);
    (void)z.light("Г2", sg::Aspect::yellow);
    same(z.give(z.hump_man(), to_10(z, "МГ1")), R::hump_lit, "under the lit signal of track 11 no route over the switches its cars roll over");
    same(z.give(z.hump_man(), to_10(z, "М44")), R::none, "... but the one beside them");
    (void)z.light("Г2", sg::Aspect::red);
    Yard w({}, true);
    (void)w.light("Г1", sg::Aspect::yellow);
    same(w.give(w.hump_man(), to_10(w, "М44")), R::hump_lit, "nor one over the way of track 10's under its own");
}

// A switch that does not get there goes back.
void switch_returns() {
    Yard y;
    y.add({"3"}); // the head goes to its minus
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(1);
    check(y.sw("3").minus && y.sw("3").position == sg::Position::moving, "the head switch goes to the next cut's bunch at once");
    y.run(6);
    y.field.no_control = {y.in().sw("Горка:3")};
    y.run(2);
    same(y.sw("3").position, sg::Position::lost, "it has no control");
    y.run(3);
    check(!y.sw("3").minus, "a second after the throw it goes back to where it lay");
    check(y.told(ui::trf("Switch %s has not got to its position in a second: it goes back to %s", "3", ui::tr("plus"))), "... and it is told of");
    y.field.no_control.clear();
    y.run(20);
    check(y.sw("3").position == sg::Position::minus, "thrown once more, it gets there");
    // The station's other switches keep their time.
    same(y.give(y.dsp(), sg::ThrowSwitch{y.in().sw("Горка:2"), true, false}), R::none, "the ДСП throws switch 2");
    y.run(7);
    same(y.sw("2").position, sg::Position::moving, "... in a second, as before");
}

// The program: the queue, «00», the switches before each cut.
void program() {
    Yard y;
    y.add({"1", "4", "9", "2"});
    same_text(y.queue(), "1 4 2", "a track the hump has not does not join the queue");
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(8);
    // 4 m/s: a cut in 110 m of the other.
    y.put(101, 20, 1, 90'000, 400);
    int zero = 0, ticks = 0;
    bool head_seen = false;
    y.run(850, [&] {
        if (y.control.view().zero) ++zero;
        if (++ticks == 275) y.put(102, 20, 1, 90'000, 400);
        if (y.where(101) != "3СП" && y.where(101) != "1СП" && y.where(102) == "1СП" && y.sw("3").position == sg::Position::minus) head_seen = true;
        // The occupied switches lie still: the cars would leave their way.
    });
    same_text(y.where(101), "1П", "the first cut is on track 1");
    same_text(y.where(102), "4П", "the second one on track 4");
    check(head_seen, "the head switch was thrown between the two");
    same_text(y.queue(), "2", "two are gone from the queue");
    check(zero >= 8 && zero <= 12, "«00» was lit for half a second twice: " + std::to_string(zero));
    check(y.control.view().gone == 2 && y.control.view().cuts.empty(), "both are off the hump");
    check(!y.told(ui::trf("Cut %u has gone to track %s instead of track %s", 2u, "1", "4")), "nothing has caught up");
    // Back to the approach track before the head: its task is the next again.
    y.cars.clear();
    y.put(103, 28, 0, 5'000, 0).cars = 3;
    y.run(1);
    same_text(y.queue(), "", "the cut on the gate has taken track 2");
    y.cars.clear();
    y.put(103, 20, 1, 50'000, 0);
    y.run(1);
    same_text(y.queue(), "2", "drawn back, its track is the next again");
    // One cut at a time.
    Yard m;
    m.ask(W::mode, {}, false);
    m.add({"1", "2"});
    same_text(m.queue(), "1", "«М»: one cut");
    m.ask(W::mode, {}, true);
    for (int i = 0; i < 30; ++i) m.add({"2"});
    check(m.control.view().queue.size() == sg::hump_program_most, "«П»: up to 24");
    m.ask(W::mode, {}, false);
    check(m.control.view().program, "«М» is not switched on over a program");
    m.ask(W::clear);
    m.ask(W::mode, {}, false);
    check(m.control.view().queue.empty() && !m.control.view().program, "emptied, it is");
}

// «Замена» in its three cases.
void replace() {
    Yard y;
    y.add({"1", "2", "3"});
    y.ask(W::replace_down);
    y.run(3);
    y.ask(W::replace_up, "4");
    same_text(y.queue(), "4 2 3", "held and a track typed: the next cut goes there");
    y.ask(W::replace_down);
    y.ask(W::replace_up);
    same_text(y.queue(), "2 3", "pressed once: the next cut is struck out");
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(8);
    y.put(1, 20, 1, 80'000, 400).cars = 2;
    int guard = 0;
    while (!y.control.view().zero && guard++ < 200) y.run(1);
    check(y.control.view().zero, "«00» is lit");
    same_text(y.queue(), "3", "the first cut has taken track 2");
    y.ask(W::replace_down);
    y.run(8);
    check(!y.control.view().zero, "«00» has gone out");
    y.ask(W::replace_up, "1");
    same_text(y.queue(), "1 3", "pressed under «00»: a cut is put in before the next");
    // A cut that goes while the button is held.
    y.put(2, 20, 1, 80'000, 400).cars = 2;
    y.ask(W::replace_down);
    guard = 0;
    while (y.control.view().queue.size() == 2 && guard++ < 300) y.run(1);
    y.ask(W::replace_up, "4");
    same_text(y.queue(), "3", "it has gone: nothing is replaced");
    y.ask(W::replace_down);
    y.run(8);
    y.ask(W::replace_up, "77");
    same_text(y.queue(), "3", "a track the hump has not changes nothing");
}

// A fast cut behind a slow one: the switch between them is occupied and not thrown.
void catch_up() {
    Yard y;
    y.add({"1", "2"});
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(8);
    y.put(1, 20, 1, 90'000, 250);
    y.run(120); // 2 m between them
    y.put(2, 20, 1, 90'000, 250);
    const auto before = y.sw("5");
    y.run(1500, [&] {
        for (const char* n : {"3", "5", "7"}) {
            const auto id = y.in().sw(std::string("Горка:") + n);
            const auto& s = y.st().sections[ix(y.in().at(id).section)];
            if (y.st().switches[ix(id)].position == sg::Position::moving && s.occupancy != sg::Occupancy::free &&
                y.st().switches[ix(id)].moving_until - y.st().tick > 5)
                check(false, std::string("an occupied switch is not thrown: ") + n);
        }
    });
    check(!before.minus, "switch 5 lay in plus");
    same_text(y.where(2), "1П", "the one behind has followed the one ahead");
    const auto line = ui::trf("Cut %u has gone to track %s instead of track %s", 2u, "1", "2") + ": " + ui::trf("it has caught up with cut %u at switch %s (why a cut went so)", 1u, "5");
    check(y.times(line) == 1 && y.journal.size() == 2, "... and it is told of once, in one line:" + y.all());
    // A cut that stops on the switches.
    Yard s;
    s.add({"1"});
    (void)s.light("Г1", sg::Aspect::yellow);
    s.run(8);
    s.put(5, 33, 2, 20'000, 300).edges = {edge_to(s.in(), 28, 0)};
    s.run(20);
    s.cars.front().speed = 0;
    s.run(30);
    check(!s.control.view().cuts.empty() && s.control.view().cuts.front().standing, "a cut that stands on the hump is shown");
    check(std::count_if(s.journal.begin(), s.journal.end(), [](const std::string& t) { return t.find(ui::tr("A cut stands on the hump: %s")[0]) == 0 && t.find("СП") != std::string::npos && t.find(ui::trf("A cut stands on the hump: %s", "").substr(0, 12)) == 0; }) == 1,
          "... and told of once");
    // «Стоп» closes the signal, the cuts that have gone keep their ways.
    Yard t;
    t.add({"4", "1"});
    (void)t.light("Г1", sg::Aspect::yellow_green);
    t.run(8);
    t.put(8, 20, 1, 90'000, 400);
    t.run(60);
    (void)t.light("Г1", sg::Aspect::red);
    same(t.shown("Г1"), sg::Aspect::blue, "«Стоп»: the signal is closed at once");
    t.run(600);
    same_text(t.where(8), "4П", "the cut that had gone comes to its track");
    same_text(t.queue(), "1", "the program waits");
}

// The list fed into the program.
void list() {
    Yard y;
    std::vector<sg::HumpCut> cuts;
    for (int i = 0; i < 30; ++i) cuts.push_back({.track = std::to_string(i % 4 + 1), .cars = 1 + i % 3, .weight_t = 80, .length = 10, .note = {}, .last = {}});
    cuts[1].track = "99";
    y.control.ask({.what = W::list, .track = {}, .cuts = cuts}, 0);
    y.control.ask({.what = W::program, .track = {}, .row = 0, .cuts = {}}, 0);
    check(y.control.view().queue.size() == 24 && y.control.view().queue[1].row == 2, "24 of the list are in the program, one with no such track is left out");
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(8);
    y.put(1, 20, 1, 90'000, 400);
    y.run(100);
    check(y.control.view().queue.size() == 24 && y.control.view().queue.front().row == 2 && y.control.view().queue.back().row == 25, "one has gone, the next of the list has joined");
    check(y.control.view().cuts.empty() || y.control.view().cuts.front().row == 0, "the cut on the hump is the list's first row");
    y.ask(W::replace_down);
    y.ask(W::replace_up, "3");
    check(y.control.view().queue.front().track == "3" && y.control.view().list[2].track == "3", "«Замена» of a cut of the list changes its track there too");
    // Where the cars are on the tracks goes to the console with the rest.
    {
        sg::HumpCars cars;
        cars.on_track.assign(4, 0);
        cars.metres.assign(4, 0);
        cars.on_track[1] = 3;
        cars.metres[1] = 43;
        cars.lying = {{.track = 1, .edge = 0, .from = 20, .to = 65, .rolling = false}, {.track = 1, .edge = 0, .from = 90, .to = 105, .rolling = true}};
        (void)y.control.step(y.st(), cars);
        check(y.control.view().metres[1] == 43 && y.control.view().lying == cars.lying, "the cars on a track: how long, where");
    }
    // The cars and the train of the list, the marks written by hand.
    sg::HumpPaper paper{.train = {.number = "2001", .track = "10", .arrived_s = 3600, .made_s = 4000, .car_mm = 13900, .index = "18200-045-19000"},
                        .cars = {{.number = "10000001", .to = "Северная", .cargo = "Уголь", .weight_kg = 90'000, .load_kg = 66'000, .code = "000001", .consignee = "0012", .marks = "ЛВ", .roll = {}, .note = "к весам", .oversize = true},
                                 {.number = "вагон без номера", .roll = "ЗМЧ"}}};
    cuts[0].mark = "ДБ";
    cuts[3].mark = "";
    y.control.ask({.what = W::list, .track = {}, .cuts = cuts, .paper = paper}, 0);
    y.control.set_code("000002");
    check(y.control.view().paper == paper && y.control.view().list[0].mark == "ДБ", "the list keeps its cars");
    // The words of it.
    std::string error;
    sg::HumpView read;
    error = sg::hump_view_from(sg::hump_view_text(y.control.view(), y.in()), y.in(), read);
    check(error.empty() && read == y.control.view(), "the view reads back: " + error);
    // Not sent again: the console keeps what it has. A list from a server that knows no cars: none.
    error = sg::hump_view_from(sg::hump_view_text(y.control.view(), y.in(), false), y.in(), read);
    check(error.empty() && read.paper == paper && read.list == y.control.view().list, "the list left out is the one before: " + error);
    sg::HumpView bare;
    error = sg::hump_view_from(R"({what: "hump", station: "Горка", list: [["1", 2, 80, 20, "", ""]]})", y.in(), bare);
    check(error.empty() && bare.list.size() == 1 && !bare.list[0].mark && bare.paper == sg::HumpPaper{} && bare.code.empty(), "a list of cuts alone is read: " + error);
    sg::HumpAsk ask;
    error = sg::hump_ask_from(sg::hump_ask_text({.what = W::list, .track = {}, .cuts = cuts, .paper = paper}), ask);
    check(error.empty() && ask.what == W::list && ask.cuts == cuts && ask.paper == paper && sg::is_hump_message(sg::hump_ask_text(ask)), "the list reads back: " + error);
    check(!sg::hump_ask_from(R"({what: "hump", ask: "fly"})", ask).empty() && !sg::is_hump_message(R"({what: "cases", hump: 1})"), "what it does not know it says so");
    // The server's uncoupling: only when it is on, a locomotive pushes, the list has the number of cars.
    Yard u;
    cuts.resize(3);
    cuts[1].track = "2";
    u.control.ask({.what = W::list, .track = {}, .cuts = cuts}, 0);
    u.control.ask({.what = W::program, .track = {}, .cuts = {}}, 0);
    (void)u.light("Г1", sg::Aspect::yellow_green);
    sg::HumpCars pushed;
    pushed.on_track.assign(4, 0);
    pushed.bodies.push_back({.lead = 40, .sections = {u.in().section("Горка:10П")}, .standing = false, .engine = true, .cars = 9});
    check(!u.control.step(u.st(), pushed).uncouple, "the shunter uncouples, as a rule");
    u.ask(W::uncouple, {}, true);
    const auto step = u.control.step(u.st(), pushed);
    check(step.uncouple && step.uncouple->lead == 40 && step.uncouple->cars == 1, "the server does, by the list");
}

// The tracks typed on the console are rows of the sorting list: written there, uncoupled by it, changed with it.
[[nodiscard]] bool reads_back(const sg::HumpView& view, const sg::Infrastructure& in);
struct Listed : Yard {
    std::uint64_t lead = 1000, cut_lead = 5000;
    sg::HumpPaper paper;

    // Cars with numbers of their own, or a list written by hand.
    explicit Listed(const std::vector<std::pair<std::string, int>>& rows, const bool known = true, const std::string& train = {}) {
        paper.train.number = train;
        std::vector<sg::HumpCut> cuts;
        for (const auto& [track, count] : rows) {
            cuts.push_back(cut(track, count));
            for (int i = 0; known && i < count; ++i) paper.cars.push_back({.number = std::to_string(60'000'001 + paper.cars.size()), .roll = {}});
        }
        take(cuts);
        ask(W::uncouple, {}, true);
    }
    static sg::HumpCut cut(const std::string& track, const int count) { return {.track = track, .cars = count, .weight_t = 0, .length = 0, .note = {}, .last = {}, .mark = {}}; }
    void take(const std::vector<sg::HumpCut>& cuts) { control.ask({.what = W::list, .track = {}, .cuts = cuts, .paper = paper}, st().tick); }
    // The list as the console would have it after a change of one row.
    void change(const std::size_t row, const std::string& track, const int count) {
        auto cuts = control.view().list;
        cuts[row].track = track;
        cuts[row].cars = count;
        take(cuts);
    }
    void divide(const std::size_t row, const int count, const std::string& rest = {}) {
        auto cuts = control.view().list;
        const int off = cuts[row].cars - count;
        cuts[row].cars = count;
        cuts.insert(cuts.begin() + static_cast<std::ptrdiff_t>(row) + 1, cut(rest, off));
        take(cuts);
    }
    void load(const int row) { control.ask({.what = W::program, .track = {}, .row = row, .cuts = {}}, st().tick); }
    void strike() {
        ask(W::replace_down);
        ask(W::replace_up);
    }
    void put_in(const std::string& track) { // under «00»: a cut has just gone
        check(control.view().zero, "«00» is lit");
        ask(W::replace_down);
        ask(W::replace_up, track);
    }
    // "1:4 2:2": the program, each track with its row from 1.
    [[nodiscard]] std::string tasks() const {
        std::string text;
        for (const auto& t : control.view().queue) text += (text.empty() ? "" : " ") + (t.row < 0 ? std::string("-") : std::to_string(t.row + 1)) + ":" + t.track;
        return text;
    }
    [[nodiscard]] std::string rows() const { // "4x2 2x3"
        std::string text;
        for (const auto& c : control.view().list) text += (text.empty() ? "" : " ") + (c.track.empty() ? std::string("?") : c.track) + "x" + std::to_string(c.cars);
        return text;
    }
    [[nodiscard]] std::string planned() const { // "1:3": the rows typed over, with the list's own track
        std::string text;
        for (const auto& [row, track] : control.view().planned) text += (text.empty() ? "" : " ") + std::to_string(row + 1) + ":" + track;
        return text;
    }
    // The train before the hump signal; what the server is to uncouple of it.
    std::optional<sg::HumpControl::Step::Uncouple> pushed(const int left, const std::vector<sg::HumpCars::Body>& more = {}, const bool on_hump = false) {
        sg::HumpCars seen;
        seen.on_track.assign(in().humps.front().tracks.size(), 0);
        seen.bodies = more;
        seen.bodies.push_back({.lead = lead, .sections = {on_hump ? in().humps.front().gate : in().section("Горка:10П")}, .standing = false, .engine = true, .cars = left});
        return control.step(st(), seen).uncouple;
    }
    // The cut that goes first, on its own on the gate.
    void go(const int count) {
        sg::HumpCars seen;
        seen.on_track.assign(in().humps.front().tracks.size(), 0);
        seen.bodies.push_back({.lead = ++cut_lead, .sections = {in().humps.front().gate}, .standing = false, .engine = false, .cars = count});
        (void)control.step(st(), seen);
    }
};

void typed() {
    const auto say = [](const char* words) { return std::string(ui::tr(words)); };
    {
        Listed y({{"1", 2}, {"", 3}, {"3", 1}});
        y.add({"4", "2"});
        same_text(y.tasks(), "1:4 2:2", "each track typed takes the next row of the list");
        same_text(y.rows(), "4x2 2x3 3x1", "... and is written there");
        (void)y.light("Г1", sg::Aspect::yellow_green);
        auto cut = y.pushed(6);
        check(cut && cut->cars == 2, "the server uncouples by it");
        y.go(2);
        cut = y.pushed(4);
        check(cut && cut->cars == 3, "... and the next one");
        same(y.control.view().rolled, 1, "one has gone");
        y.load(1);
        same_text(y.tasks(), "2:2 3:3", "«В программу с отцепа 2» brings no old track back");
        y.add({"1", "2"});
        same_text(y.tasks(), "2:2 3:3 -:1 -:2", "past the list's end a track has no row");
        same_text(y.control.view().note, say("The shunter uncouples: the list has no more cuts"), "... and it is said");
        const auto notes = y.control.view().notes;
        y.add({"3"});
        same(y.control.view().notes, notes, "... once");
        check(reads_back(y.control.view(), y.in()), "the view reads back");
    }
    { // Typed over the list's own: the row has the one typed, and what the list had is known.
        Listed y({{"1", 2}, {"2", 3}, {"", 1}, {"4", 4}});
        y.add({"3", "2", "1"});
        same_text(y.tasks() + " " + y.rows(), "1:3 2:2 3:1 3x2 2x3 1x1 4x4", "the tracks typed are in the list");
        same_text(y.planned(), "1:1", "... the list had another one only for the first");
        check(reads_back(y.control.view(), y.in()), "the view reads back with it");
        y.strike();
        same_text(y.planned() + " " + y.tasks(), "1:1 2:2 1:2 2:1", "«Замена» moves the tracks, not what the list had");
        y.ask(W::clear);
        y.add({"1", "4"});
        same_text(y.rows() + " " + y.planned(), "1x2 4x3 1x1 4x4 2:2", "typed anew: what the list had, not the track typed before; its own again");
        y.run(20);
        y.change(1, "4", 2);
        same_text(y.planned(), "2:2", "another number of cars is the same cut");
        y.change(1, "3", 2);
        same_text(y.tasks() + " " + y.planned(), "1:1 2:3 ", "a track corrected in the list is the list's own");
        y.add({"2"});
        y.load(0);
        same_text(y.planned(), "", "nothing typed over it since");
        y.control.ask({.what = W::replace_down, .track = {}, .cuts = {}}, y.st().tick);
        y.control.ask({.what = W::replace_up, .track = "4", .cuts = {}}, y.st().tick);
        same_text(y.tasks().substr(0, 3) + " " + y.planned(), "1:4 1:1", "«Замена» of a loaded cut is typed over it");
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(10);
        y.go(2);
        same_text(y.planned(), "1:1", "... and it is known when the cut has gone");
        y.take({Listed::cut("1", 7)});
        same_text(y.planned(), "", "not of another list");
    }
    { // No list, and one that comes after the tracks.
        Listed y({});
        y.add({"4", "2"});
        same_text(y.tasks(), "-:4 -:2", "with no list the tracks are typed as before");
        same_text(y.control.view().note, say("The shunter uncouples: there is no sorting list"), "... and who uncouples is said");
        y.take({Listed::cut("", 2), Listed::cut("", 1), Listed::cut("", 1)});
        same_text(y.tasks(), "1:4 2:2", "a list that comes takes them in");
        y.add({"1"});
        same_text(y.rows(), "4x2 2x1 1x1", "the next one goes on from there");
        y.ask(W::uncouple, {}, false);
        y.add({"1"});
        same_text(y.control.view().note, say("The shunter uncouples: there is no sorting list"), "the shunter uncouples anyway: nothing is said of it");
        y.ask(W::uncouple, {}, true);
        same_text(y.control.view().note, say("The shunter uncouples: the list has no more cuts"), "... till the server is to");
    }
    { // «Сброс программы», the first one struck out, one put in.
        Listed y({{"", 1}, {"", 2}, {"", 3}, {"", 4}});
        y.add({"1", "2", "3"});
        y.ask(W::clear);
        same_text(y.rows(), "1x1 2x2 3x3 ?x4", "the program emptied, the tracks stay in the list");
        y.add({"4", "3", "2"});
        same_text(y.tasks(), "1:4 2:3 3:2", "... and the rows are typed anew from the first");
        y.strike();
        same_text(y.tasks(), "1:3 2:2", "the first track struck out, the others move up: the cars of row 1 are still to go");
        same_text(y.rows(), "3x1 2x2 2x3 ?x4", "... in the list too, the last row is free with the track it has");
        y.add({"1"});
        same_text(y.tasks(), "1:3 2:2 3:1", "... for the next one typed");
        y.ask(W::replace_down);
        y.run(8);
        y.ask(W::replace_up, "4");
        same_text(y.tasks() + " " + y.rows(), "1:4 2:2 3:1 4x1 2x2 1x3 ?x4", "«Замена» changes the row with the program");
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(10);
        y.go(1);
        y.put_in("3");
        same_text(y.tasks() + " " + y.rows(), "2:3 3:2 4:1 4x1 3x2 2x3 1x4", "one put in under «00»: the others move down");
        y.put_in("4");
        same_text(y.tasks(), "2:4 3:3 4:2 -:1", "... the last one past the end of the list");
        y.run(8);
        y.strike();
        same_text(y.tasks(), "2:3 3:2 4:1", "... and back");
        // Row 2 has gone with the one before it: as many cars are left.
        (void)y.pushed(7);
        y.strike();
        same_text(y.tasks() + " " + y.rows(), "3:2 4:1 4x1 3x2 2x3 1x4", "struck out because its cars have gone already: its row goes with it");
        y.ask(W::clear);
        y.ask(W::mode, {}, false);
        y.add({"1", "2"});
        same_text(y.tasks(), "3:1", "«М»: one cut, its row");
        y.go(3);
        y.add({"2"});
        same_text(y.tasks(), "4:2", "... and the next");
        same_text(y.rows(), "4x1 3x2 1x3 2x4", "the rows that have gone have the tracks they went to");
    }
    { // A loaded list: as it was.
        Listed y({{"1", 1}, {"2", 2}, {"3", 3}});
        y.load(0);
        y.strike();
        same_text(y.tasks() + " " + y.rows(), "2:2 3:3 1x1 2x2 3x3", "a loaded cut struck out goes with its row");
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(5);
        y.go(2);
        y.put_in("4");
        same_text(y.tasks() + " " + y.rows(), "-:4 3:3 1x1 2x2 3x3", "one put in before a loaded one is not of the list");
        same_text(y.control.view().note, say("The shunter uncouples: a cut of the program is not in the list"), "... as is said");
        check(!y.pushed(3), "the server does not uncouple it");
        y.ask(W::clear);
        y.add({"1"});
        same_text(y.tasks() + " " + y.rows(), "3:1 1x1 2x2 1x3", "emptied and typed: the row it had");
    }
    { // The list changed under the program.
        Listed y({{"", 4}, {"", 5}, {"", 2}, {"", 3}});
        y.add({"1", "2", "3"});
        y.run(20);
        y.change(1, "4", 5);
        same_text(y.tasks(), "1:1 2:4 3:3", "a track corrected in the list is so in the program");
        y.change(1, "77", 5);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:4 3:3 1x4 4x5 3x2 ?x3", "one the hump has not is not taken");
        y.divide(1, 3);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:4 3:4 4:3 1x4 4x3 4x2 3x2 ?x3", "a cut divided: both parts are in the program, to the same track");
        y.divide(0, 1, "2");
        same_text(y.tasks() + " " + y.rows(), "1:1 2:2 3:4 4:4 5:3 1x1 2x3 4x3 4x2 3x2 ?x3", "... or to its own");
        auto cuts = y.control.view().list;
        cuts[2].cars += cuts[3].cars;
        cuts.erase(cuts.begin() + 3);
        y.take(cuts);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:2 3:4 4:3 1x1 2x3 4x5 3x2 ?x3", "joined again");
        cuts = y.control.view().list;
        cuts[3].cars = 1;
        cuts[4].cars = 4;
        y.take(cuts);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:2 3:4 4:3 1x1 2x3 4x5 3x1 ?x4", "cars moved to a cut that is not in the program yet: it is not still");
        y.add({"2"});
        same_text(y.tasks(), "1:1 2:2 3:4 4:3 5:2", "the next one typed is its");
        // The cars of a cut let go stay as they are, whether it has come to the first switch or not.
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(14);
        const auto coming = [&] { return sg::HumpCars::Body{.lead = 500, .sections = {y.in().section("Горка:10П")}, .standing = false, .engine = false, .cars = 1}; };
        (void)y.pushed(13, {coming()});
        cuts = y.control.view().list;
        cuts[0].cars = 2;
        cuts[1].cars = 2;
        y.take(cuts);
        same_text(y.rows(), "1x1 2x3 4x5 3x1 2x4", "a cut let go is not divided otherwise");
        same_text(y.control.view().note, say("Its cars are let go already: the list stays as it was"), "... as is said");
        // The console has the list it has asked for a moment, so that the server's own is news to it.
        (void)y.pushed(13, {coming()});
        check(y.control.view().list == cuts, "what it has asked for");
        (void)y.pushed(13, {coming()});
        same_text(y.rows(), "1x1 2x3 4x5 3x1 2x4", "... and what it has got");
        y.go(1);
        y.change(0, "4", 1);
        same_text(y.rows(), "1x1 2x3 4x5 3x1 2x4", "where a cut that has gone was to go stays too");
        // Its first car on the hump and still coupled: what is left of it goes next.
        auto cut = y.pushed(13, {}, true);
        check(cut && cut->cars == 3, "the second one is on the hump, coupled");
        same_text(y.tasks(), "3:4 4:3 5:2", "its task is taken");
        y.divide(1, 1);
        same_text(y.tasks() + " " + y.rows(), "3:2 4:4 5:3 6:2 1x1 2x1 2x2 4x5 3x1 2x4", "divided then: the rest of it is the next cut");
        cut = y.pushed(13, {}, true);
        check(cut && cut->cars == 1, "... and it is uncoupled by what is left");
        same(y.control.view().rolled, 2, "two have gone");
    }
    { // Divided where the next track typed had no row: that is the rest's.
        Listed y({{"", 2}, {"", 6}});
        y.add({"1", "2", "3"});
        y.divide(1, 4);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:2 3:3 1x2 2x4 3x2", "the rest of the last cut has the track typed after it");
    }
    { // More than the program has room for.
        std::vector<std::pair<std::string, int>> rows(26, {"1", 2});
        Listed y(rows);
        y.add(std::vector<std::string>(24, "2"));
        y.divide(0, 1);
        check(y.control.view().queue.size() == 24 && y.control.view().queue.back().row == 23, "24 and no more");
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(52);
        y.go(1);
        check(y.control.view().queue.size() == 24 && y.control.view().queue.back().row == 24 && y.control.view().queue.back().track == "2", "the one left out comes back");
        y.go(1);
        check(y.control.view().queue.size() == 23, "... and no row nobody has typed");
    }
    { // A list written by hand: rows, no cars.
        Listed y({{"", 2}, {"", 3}, {"", 4}}, false);
        y.add({"1", "2"});
        y.run(20);
        y.change(1, "2", 6);
        same_text(y.tasks() + " " + y.rows(), "1:1 2:2 1x2 2x6 ?x4", "its cars corrected");
        auto cuts = y.control.view().list;
        cuts.erase(cuts.begin());
        y.take(cuts);
        same_text(y.tasks() + " " + y.rows(), "1:2 2x6 ?x4", "a row taken out goes from the program too");
        cuts = y.control.view().list;
        cuts.push_back(Listed::cut("", 1));
        y.take(cuts);
        y.add({"3", "4"});
        same_text(y.tasks() + " " + y.rows(), "1:2 2:3 3:4 2x6 3x4 4x1", "one added takes a track typed after");
        y.take({});
        same_text(y.tasks(), "-:2 -:3 -:4", "the list cleared: the program stays");
    }
    { // A change of the list that set off before a track just typed was seen.
        Listed y({{"1", 2}, {"2", 3}, {"3", 4}});
        const auto before = y.control.view().list;
        y.add({"4"});
        auto cuts = before;
        cuts[1].track = "3";
        y.take(cuts);
        same_text(y.tasks() + " " + y.rows(), "1:4 4x2 3x3 3x4", "the track typed holds, the change is taken");
        y.run(20);
        y.change(0, "1", 2);
        same_text(y.tasks() + " " + y.rows(), "1:1 1x2 3x3 3x4", "later it is a correction: the last one wins");
    }
    { // A console that says what it has seen of the tracks typed, however late its change comes.
        Listed y({{"1", 2}, {"2", 3}, {"3", 4}});
        const auto sends = [&](const std::uint32_t number, const std::uint32_t written, const std::vector<sg::HumpCut>& cuts) {
            y.control.ask({.what = W::list, .track = {}, .cuts = cuts, .paper = y.paper, .number = number, .written = written}, y.st().tick);
        };
        auto cuts = y.control.view().list;
        y.add({"4"});
        same(y.control.view().written, 1u, "one track typed is written into the list");
        y.run(50);
        cuts[1].track = "3";
        sends(701, 0, cuts);
        same_text(y.tasks() + " " + y.rows(), "1:4 4x2 3x3 3x4", "a change made before the track typed was seen does not undo it");
        same(y.control.view().taken, 701u, "the server says which list it has taken");
        sends(702, 1, cuts);
        same_text(y.tasks() + " " + y.rows(), "1:1 1x2 3x3 3x4", "one made after it was seen does");
        same(y.control.view().taken, 702u, "... and that one");
    }
    { // Loaded from a cut that has gone by the time the word comes: not again, if the console had not seen it go.
        for (const bool says : {true, false}) {
            Listed y({{"1", 2}, {"2", 3}, {"3", 4}});
            y.load(0);
            (void)y.light("Г1", sg::Aspect::yellow_green);
            (void)y.pushed(9);
            y.go(2);
            y.control.ask({.what = W::program, .track = {}, .row = 0, .cuts = {}, .rolled = says ? 0 : -1}, y.st().tick);
            same_text(y.tasks(), says ? "2:2 3:3" : "1:1 2:2 3:3", says ? "the cut that has just gone is not loaded again" : "an older console: from the row it names");
        }
        Listed y({{"1", 2}, {"2", 3}, {"3", 4}});
        y.load(0);
        (void)y.light("Г1", sg::Aspect::yellow_green);
        (void)y.pushed(9);
        y.go(2);
        same_text(y.tasks(), "2:2 3:3", "the first has gone");
        y.control.ask({.what = W::program, .track = {}, .row = 0, .cuts = {}, .rolled = 1}, y.st().tick);
        same_text(y.tasks(), "1:1 2:2 3:3", "one seen gone and chosen again is loaded");
    }
    { // Gone to another track than typed; a cut with no task.
        Listed y({{"1", 2}, {"1", 2}, {"1", 2}});
        y.add({"1"});
        (void)y.light("Г1", sg::Aspect::yellow_green);
        y.run(8);
        (void)y.give(y.hump_man(), sg::ThrowSwitch{y.in().sw("Горка:5"), true, false});
        y.put(1, 20, 1, 90'000, 400);
        int ticks = 0;
        y.run(850, [&] {
            if (++ticks == 275) y.put(2, 20, 1, 90'000, 400);
        });
        const auto& went = y.control.view().went;
        check(!went.empty() && went.front() == std::pair<std::int32_t, std::string>{0, "2"}, "a typed cut that has gone elsewhere is so in the list");
        same(y.control.view().rolled, 2, "one with no track in the program and as many cars as the next row is that row");
        y.add({"4"});
        same_text(y.tasks(), "3:4", "the next track typed is for the cut after it");
    }
    { // The list of another train.
        Listed y({{"", 2}, {"", 3}, {"", 4}}, true, "2001");
        const auto mark = [&](const int cars) { // on the approach track, as the field sees it: train 40
            y.cars.clear();
            auto& c = y.put(40, 20, 1, 90'000, 0);
            c.engine = true;
            c.cars = cars;
            y.run(2);
        };
        mark(7);
        y.add({"1"});
        same_text(y.tasks() + " " + y.rows(), "-:1 ?x2 ?x3 ?x4", "neither its number nor its cars: the rows are not its");
        same_text(y.control.view().note, say("The shunter uncouples: the list is another train's"), "... as is said");
        mark(9);
        y.add({"2"});
        same_text(y.tasks(), "1:1 2:2", "as many cars as in the list: the number alone may be another");
        // The next train's list while the last tracks are still of this one.
        y.paper.cars.resize(5);
        for (auto& c : y.paper.cars) c.number = "7" + c.number;
        y.paper.train.number = "2003";
        y.take({Listed::cut("", 2), Listed::cut("", 3)});
        same_text(y.tasks(), "-:1 -:2", "another train's list: the tracks are not of it");
        same_text(y.control.view().note, say("The shunter uncouples: a cut of the program is not in the list"), "... as is said");
        y.ask(W::clear);
        mark(5);
        y.add({"3"});
        same_text(y.tasks(), "1:3", "its own train, the tracks typed for it");
        // The same train's list turned end for end.
        std::reverse(y.paper.cars.begin(), y.paper.cars.end());
        y.take({Listed::cut("", 3), Listed::cut("3", 2)});
        same_text(y.tasks() + " " + y.rows(), "1:3 3x3 3x2", "turned end for end: the first cut's track is the first's");
    }
    { // The consoles and servers of before.
        Listed y({{"", 2}});
        sg::HumpView old;
        check(sg::hump_view_from(R"({what: "hump", station: "Горка", queue: [["1", -1]], gone: 1})", y.in(), old).empty() && old.rolled == -1, "a server that does not say how many rows have gone");
    }
}

// The retarders, their air.
void brakes() {
    Yard y;
    same(y.control.force(0), 0, "a retarder lies");
    y.ask(W::brake, {}, true, 0);
    y.run(1);
    check(y.control.force(0) == 100 && y.control.view().brakes[0] == 1, "held, it is raised");
    const auto air = y.control.view().air;
    check(air < 750 && air >= 720, "it has taken its air: " + std::to_string(air));
    y.run(15);
    check(y.control.force(0) == 0, "the console is silent for a second: it is let go");
    y.ask(W::brake, {}, true, 0);
    y.run(5);
    y.ask(W::brake, {}, true, 0);
    y.run(9);
    check(y.control.force(0) == 100, "held on by the repeats");
    y.ask(W::brake, {}, false, 0);
    y.run(1);
    check(y.control.force(0) == 0, "let go");
    y.ask(W::latch, {}, true, 1);
    y.run(200);
    check(y.control.force(1) == 100 && y.control.view().brakes[1] == 3, "left raised, it stays so");
    // All of them at once: about 1 kg/cm² down, the signal stays.
    Yard z;
    (void)z.light("Г1", sg::Aspect::yellow_green);
    z.run(3);
    for (int b = 0; b < 7; ++b) z.ask(W::latch, {}, true, b);
    z.run(1);
    check(z.control.view().air >= 640 && z.control.view().air <= 660, "every retarder at once: " + std::to_string(z.control.view().air));
    same(z.shown("Г1"), sg::Aspect::yellow_green, "the hump signal is lit as it was");
    z.run(700);
    check(z.control.view().air == 750 && !z.control.view().compressor, "the compressor has filled the main again: " + std::to_string(z.control.view().air));
    // Raised again and again the compressor does not keep up: the signal closes by itself.
    int raises = 0;
    while (z.control.view().air >= 500 && raises < 500) {
        for (int b = 0; b < 7; ++b) z.ask(W::latch, {}, raises % 2 == 0 ? false : true, b);
        z.run(2);
        ++raises;
    }
    check(raises > 4, "not by the first ones: " + std::to_string(raises));
    z.run(3);
    same(z.shown("Г1"), sg::Aspect::blue, "under 5.0 the hump signal closes by itself");
    check(z.told(ui::trf("Hump signal %s: %s", "Г1", sg::hump_aspect_text(sg::Aspect::red))), "... with a line in the journal");
    z.run(1);
    check(z.control.force(0) < 100, "with less air there is less force");
    // By presses, where the hump's data says so.
    sg::HumpFile file;
    file.held = false;
    file.force = 70;
    Yard p(file);
    p.ask(W::brake, {}, true, 0);
    p.ask(W::brake, {}, true, 0);
    p.ask(W::brake, {}, false, 0);
    p.run(30);
    same(p.control.force(0), 70, "one worked by presses stays raised by one, with its own force");
    p.ask(W::brake, {}, true, 0);
    p.ask(W::brake, {}, false, 0);
    p.run(1);
    same(p.control.force(0), 0, "... and lies by the next");
}

// Which retarder the key of a whole position works: the one a cut is over, else the one the nearest cut comes to.
void aims() {
    Yard y;
    const auto& h = y.in().humps.front();
    const auto aim = [&](const int position) {
        std::string text;
        for (const auto b : sg::hump_aim(h, y.control.view(), static_cast<std::uint8_t>(position))) text += (text.empty() ? "" : " ") + std::to_string(b);
        return text;
    };
    // Its brakes: 0 before the head switch, 1 and 2 before the bunches of tracks 1, 2 and 3, 4, then a track's own each.
    check(h.brakes.size() == 8 && h.brakes[1].tracks.front() == 0 && h.brakes[2].tracks.front() == 2, "the brakes as they were");
    y.run(1);
    check(aim(1).empty() && aim(2).empty() && aim(3).empty(), "no cars, nothing to brake");
    // The switches lie to track 1. A cut with no task goes there.
    y.put(1, 28, 0, 1'000, 0);
    y.run(1);
    check(aim(1).empty(), "cars that stand come to nothing");
    y.car(1)->speed = 300;
    y.run(1);
    const std::string way = y.sw("3").minus ? "2" : "1";
    check(aim(1) == "0" && aim(2) == way, "it comes to the first one and to the one the switches lead to: " + aim(1) + ", " + aim(2));
    int over = 0, behind = 0;
    for (int i = 0; i < 400 && y.car(1)->speed > 0; ++i) {
        y.run(1);
        if ((y.control.view().brakes[0] & sg::HumpView::under) != 0) ++over;
        else if (over > 0) ++behind;
        if (behind == 1) check(aim(1).empty() && aim(2) == way, "it has left the first one");
    }
    // Two points 15 m apart and no reach: the cars' 14 m between their centres and that.
    check(over >= 95 && over <= 100, "over it as long as a car is: " + std::to_string(over));
    // The next one behind it is the key's as soon as the first is off; both, when each is over its own.
    Yard z;
    z.add({"1", "4"});
    (void)z.light("Г1", sg::Aspect::yellow_green);
    z.run(60);
    z.put(1, 24, 0, 1'000, 300);
    z.run(400);
    z.put(2, 24, 0, 1'000, 300);
    std::vector<std::string> steps;
    for (int i = 0; i < 700; ++i) {
        z.run(1);
        std::string now;
        for (const auto b : sg::hump_aim(h, z.control.view(), 2)) now += (now.empty() ? "" : " ") + std::to_string(b);
        if (steps.empty() || steps.back() != now) steps.push_back(now);
    }
    std::string told;
    for (const auto& s : steps) told += "[" + s + "]";
    check(told == "[1][2][]", "one cut, then the one behind it: " + told);
    Yard w;
    w.put(1, 33, 2, 5'000, 100);
    w.put(2, 33, -2, 5'000, 100);
    w.run(1);
    // Both roll to their own; the nearer.
    w.car(2)->at = 9'000;
    w.run(1);
    std::string both;
    const auto two = [&] {
        both.clear();
        for (const auto b : sg::hump_aim(h, w.control.view(), 2)) both += (both.empty() ? "" : " ") + std::to_string(b);
        return both;
    };
    check(two() == "2", "the nearer of two: " + two());
    for (int i = 0; i < 170 && two() != "1 2"; ++i) w.run(1);
    check(two() == "1 2", "a cut over each: both: " + two());
    // On a track cars come to stand on the retarder there: they are no cut any more. One stopped by it is.
    Yard t;
    t.put(1, 60, 3, 40'000, 100);
    t.run(1);
    check(!sg::hump_aim(h, t.control.view(), 3).empty(), "it rolls over the track's own");
    const auto own = sg::hump_aim(h, t.control.view(), 3).front();
    t.car(1)->speed = 0;
    t.run(1);
    check(sg::hump_aim(h, t.control.view(), 3).empty(), "it has come to its place on the track");
    t.car(1)->speed = 100;
    t.ask(W::latch, {}, true, static_cast<int>(own));
    t.run(1);
    t.car(1)->speed = 0;
    t.run(1);
    check(sg::hump_aim(h, t.control.view(), 3) == std::vector<std::size_t>{own}, "stopped by the raised one it is still the key's");
    t.ask(W::latch, {}, false, static_cast<int>(own));
    t.run(2);
    check(sg::hump_aim(h, t.control.view(), 3).empty(), "... till that lies");
    // What a locomotive still pushes is no cut.
    Yard p;
    p.put(1, 28, 0, 20'000, 100).engine = true;
    p.run(1);
    check(sg::hump_aim(h, p.control.view(), 1).empty(), "a train with its locomotive");
}

// Cars that roll by themselves down the made-up hump onto its long tracks, each where it is on the slope, against its
// own resistance, braked by the retarders the control has raised: the test's own reckoning, not hump_run.hpp's.
struct Rolls {
    static constexpr double car = 14.0, bogies = 8.6, crest = -120.0; // m; from the head switch down the way
    struct Cut {
        std::uint64_t lead = 0;
        std::vector<bool> loaded; // its cars, the lowest first
        std::uint16_t track = 0;
        double at = 0.0;    // its lower end, m down the way
        double speed = 0.0; // m/s
        bool engine = false;
        std::optional<double> towed; // m/s, whatever the slope; less than 0: back to the hump
        std::size_t own = 0;        // the cars it began with
        std::map<int, double> left; // the speed it left a position at, km/h
        double least = 1e9;         // the slowest it was before the last of them, km/h
        double joined = -1.0;       // it came to the cars before it at, km/h, ...
        double they = 0.0;          // ... that rolled at
        [[nodiscard]] double length() const { return car * static_cast<double>(loaded.size()); }
        [[nodiscard]] double centre(const std::size_t i) const { return at - car * (static_cast<double>(i) + 0.5); }
    };
    double per_mille; // the tracks' slope, down
    std::shared_ptr<sg::Infrastructure> infra;
    sg::World world;
    sg::HumpControl control;
    std::vector<sg::RetarderPlace> retarders;
    std::shared_ptr<const sg::HumpGround> ground;
    sg::TickOutput out;
    std::uint64_t number = 1, next_lead = 1000;
    std::vector<Cut> cuts, gone; // `gone`: those that have come to others
    std::vector<std::string> alarms, notes;
    std::map<std::size_t, int> raised; // times
    std::vector<std::int32_t> forces;
    std::vector<bool> broken; // brakes that rise and do not brake

    static sg::HumpFile file_of(const std::function<void(sg::HumpFile&)>& change) {
        sg::HumpFile file;
        file.exit = {{1, 250}, {2, 120}};
        if (change) change(file);
        return file;
    }
    static std::shared_ptr<sg::Infrastructure> long_yard(const sg::HumpFile& file) {
        auto built = sg::build(yard_plan(true, openrts::tests::long_tracks));
        check(built.ok(), "the long yard is built: " + built.error);
        if (!built.ok()) std::exit(1);
        built.infra->set_humps(sg::derive_humps({{"Горка", file}}, *built.infra, openrts::tests::strong_places(*built.infra)));
        return built.infra;
    }
    explicit Rolls(const std::function<void(sg::HumpFile&)>& change = {}, const double slope = 0.5, const bool automatic = true)
        : per_mille(slope), infra(long_yard(file_of(change))), world(infra, sg::game_settings(), 7), control(*infra, 0), retarders(openrts::tests::strong_places(*infra)), forces(hump().brakes.size(), 0), broken(hump().brakes.size(), false) {
        ground = std::make_shared<sg::HumpGround>(*infra, hump(), retarders, [&](const std::uint32_t edge, const std::int32_t at) { return shape(edge, at / 1000.0); });
        control.set_ground(ground);
        world.set_control(infra->station("Горка"), sg::Control::dsp, 1);
        world.set_hump(infra->station("Горка"), 2);
        if (automatic) ask({.what = W::automatic, .track = {}, .on = true, .cuts = {}});
        world.submit({.id = number++, .actor = {2, 1, sg::Role::hump, {infra->station("Горка")}}, .body = sg::LightHump{infra->signal("Горка:Г2"), sg::Aspect::yellow_green}, .reason = {}});
        run(1.0);
    }
    [[nodiscard]] const sg::Hump& hump() const { return infra->humps.front(); }
    [[nodiscard]] sg::HumpGround::Shape shape(const std::uint32_t edge, const double at) const {
        const auto &a = infra->nodes[infra->edges[edge].a], &b = infra->nodes[infra->edges[edge].b];
        const double m = (a.x + (b.x - a.x) * at * 1000.0 / infra->edges[edge].length_mm - 30.0) * 10.0; // from the head switch
        double h = 0.0;
        if (m < crest) h = (m - crest) * 0.008;
        else h = -0.025 * (std::min(m, 0.0) - crest) - 0.010 * std::clamp(m, 0.0, 80.0) - per_mille / 1000.0 * std::max(0.0, m - 80.0);
        const double part = at * 1000.0 / infra->edges[edge].length_mm;
        return {static_cast<float>(10.0 * h), a.y != b.y ? 0.03f : 0.0f, std::array<double, 2>{10.0 * (a.x + (b.x - a.x) * part), 10.0 * (a.y + (b.y - a.y) * part)}};
    }
    [[nodiscard]] const sg::HumpGround::Way& way(const Cut& c) const {
        const auto& all = ground->ways();
        return *std::find_if(all.begin(), all.end(), [&](const sg::HumpGround::Way& w) { return w.track == c.track && w.approach == 1; });
    }
    [[nodiscard]] static std::pair<std::uint32_t, double> place(const sg::HumpGround::Way& w, const double at) {
        auto it = w.edges.rbegin();
        while (it + 1 != w.edges.rend() && it->second >= at) ++it;
        return {it->first, at - it->second};
    }
    [[nodiscard]] static double mass(const bool loaded) { return loaded ? 92e3 : 24e3; }
    [[nodiscard]] static double drag(const bool loaded, const double speed) { return loaded ? 800.0 + 9.0 * speed * speed : 260.0 + 5.0 * speed * speed; } // N

    void ask(const sg::HumpAsk& a) { control.ask(a, world.state().tick); }
    void hand(const sg::HumpAsk::What what, const std::size_t brake, const bool on) { ask({.what = what, .track = {}, .brake = static_cast<std::int32_t>(brake), .on = on, .cuts = {}}); }
    // Cars let go: their last one has the crest behind it. To track `track` by the program.
    Cut& let_go(const std::size_t cars, const bool loaded, const std::uint16_t track, const double speed = 1.4) {
        ask({.what = W::add, .track = std::to_string(track + 1), .cuts = {}});
        cuts.push_back({.lead = next_lead++, .loaded = std::vector<bool>(cars, loaded), .track = track, .at = crest + car * (static_cast<double>(cars) - 0.5) + 6.0, .speed = speed, .own = cars});
        return cuts.back();
    }
    // Cars that stand on a track, `from` metres from its beginning.
    Cut& stand(const std::size_t cars, const std::uint16_t track, const double from) {
        Cut c{.lead = next_lead++, .loaded = std::vector<bool>(cars, true), .track = track, .own = cars};
        c.at = way(c).track_from + from + c.length();
        cuts.push_back(std::move(c));
        return cuts.back();
    }
    [[nodiscard]] const Cut& cut(const std::uint64_t lead) const {
        for (const auto* list : {&cuts, &gone})
            for (const auto& c : *list)
                if (c.lead == lead) return c;
        check(false, "a cut is there");
        std::exit(1);
    }
    // Of a force on a car whose centre is `off` metres from a retarder.
    [[nodiscard]] static double share(const sg::RetarderPlace& p, const double off) {
        const double reach = p.reach_mm / 1000.0, full = p.full_mm / 1000.0;
        return std::abs(off) <= full ? 1.0 : std::abs(off) >= reach ? 0.0 : (reach - std::abs(off)) / (reach - full);
    }

    [[nodiscard]] static bool rolls(const Cut& c) { return c.towed ? *c.towed != 0.0 : c.speed > 0.0; }

    void step() {
        sg::Field field;
        sg::HumpCars seen;
        seen.on_track.assign(hump().tracks.size(), 0);
        for (const auto& c : cuts) {
            const auto& w = way(c);
            sg::HumpCars::Body b{.lead = c.lead, .sections = {}, .standing = !rolls(c), .engine = c.engine, .cars = static_cast<std::int32_t>(c.loaded.size()), .speed_kmh = static_cast<int>(c.speed * 3.6)};
            b.speed = c.speed;
            sg::TrainExtent e;
            e.train = static_cast<sg::TrainId>(c.lead);
            e.number = std::to_string(c.lead);
            e.dir = +1;
            e.standing = b.standing;
            const double tail = c.at - c.length();
            std::vector<sg::HumpGround::Lie> under;
            for (auto it = w.edges.rbegin(); it != w.edges.rend(); ++it) {
                const double end = it->second + infra->edges[it->first].length_mm / 1000.0;
                if (it->second >= c.at || end <= tail) continue;
                e.edges.push_back(it->first);
                under.push_back({it->first, static_cast<std::int32_t>((std::max(tail, it->second) - it->second) * 1000.0), static_cast<std::int32_t>((std::min(c.at, end) - it->second) * 1000.0)});
                if (const auto sec = infra->edges[it->first].section; b.sections.empty() || b.sections.back() != sec) b.sections.push_back(sec);
            }
            field.extents.push_back(e);
            b.reaches = ground->reaches(under, 7000, 7000);
            b.front = {under.front().edge, under.front().high};
            b.tail = {under.back().edge, under.back().low};
            for (const bool loaded : c.loaded) {
                sg::HumpCars::Car wagon{.mass = static_cast<float>(mass(loaded)), .length = static_cast<float>(car), .wheelbase = static_cast<float>(bogies), .empty = !loaded};
                for (std::size_t v = 0; v < wagon.drag.size(); ++v) wagon.drag[v] = static_cast<float>(drag(loaded, static_cast<double>(v)));
                b.wagons.push_back(wagon);
            }
            seen.bodies.push_back(std::move(b));
        }
        world.tick(field, out);
        const auto step = control.step(world.state(), seen, out.thrown);
        for (const auto& body : step.commands) world.submit({.id = number++, .actor = {0, 0, sg::Role::server, {}}, .body = body, .reason = {}});
        for (const auto& n : step.notes) (n.alarm ? alarms : notes).push_back(n.text);
        for (std::size_t k = 0; k < forces.size(); ++k) {
            const auto now = control.force(k);
            if (now > 0 && forces[k] == 0) ++raised[k];
            forces[k] = now;
        }
        for (int s = 0; s < 10; ++s) move(0.01);
    }
    void move(const double seconds) {
        for (auto& c : cuts) {
            if (c.towed) c.speed = *c.towed, c.at += c.speed * seconds;
            if (c.towed || c.speed <= 0.0) continue;
            const auto& w = way(c);
            const auto ground_at = [&](const double at) {
                const auto [edge, along] = place(w, at);
                return shape(edge, along);
            };
            double pull = 0.0, all = 0.0;
            std::map<int, bool> before, after;
            for (std::size_t i = 0; i < c.loaded.size(); ++i) {
                const double m = mass(c.loaded[i]), centre = c.centre(i);
                all += m;
                pull += m * ((ground_at(centre - bogies / 2).height - ground_at(centre + bogies / 2).height) / bogies - ground_at(centre).curve) - drag(c.loaded[i], c.speed);
                for (std::size_t k = 0; k < w.brakes.size(); ++k)
                    for (const auto id : hump().brakes[w.brakes[k].brake].retarders)
                        for (const auto& p : retarders) {
                            if (p.id != id) continue;
                            const auto from = std::find_if(w.edges.begin(), w.edges.end(), [&](const auto& e) { return e.first == p.edge; })->second;
                            const double off = centre - from - p.at_mm / 1000.0;
                            if (!broken[w.brakes[k].brake]) pull -= p.force * forces[w.brakes[k].brake] / 100.0 * share(p, off);
                            const int position = hump().brakes[w.brakes[k].brake].position;
                            before[position] = before[position] || std::abs(off) < p.reach_mm / 1000.0;
                            after[position] = after[position] || std::abs(off + c.speed * seconds) < p.reach_mm / 1000.0;
                        }
            }
            const double was = c.speed;
            if (!c.engine) c.speed = std::max(0.0, c.speed + pull / all * seconds);
            c.at += (was + c.speed) / 2.0 * seconds;
            for (const auto& [position, on] : before)
                if (on && !after[position]) c.left[position] = c.speed * 3.6;
            if (!c.left.contains(3)) c.least = std::min(c.least, c.speed * 3.6);
        }
        // Come to others: they are one from then on.
        for (std::size_t i = 0; i < cuts.size(); ++i)
            for (auto& o : cuts) {
                auto& c = cuts[i];
                if (o.lead == c.lead || o.track != c.track || c.at < o.at - o.length() || c.at >= o.at) continue;
                c.joined = (c.speed - o.speed) * 3.6;
                c.they = o.speed * 3.6;
                o.loaded.insert(o.loaded.end(), c.loaded.begin(), c.loaded.end());
                gone.push_back(c);
                cuts.erase(cuts.begin() + static_cast<std::ptrdiff_t>(i--));
                break;
            }
    }
    void run(const double seconds, const std::function<void()>& each = {}) {
        for (int i = 0; i < static_cast<int>(seconds * 10.0 + 0.5); ++i) {
            step();
            if (each) each();
        }
    }
    void settle(const double most = 1200.0) {
        for (double t = 0.0; t < most && std::any_of(cuts.begin(), cuts.end(), [](const Cut& c) { return c.speed > 0.0; }); t += 1.0) run(1.0);
        run(1.0);
    }
    // A cut's lower end from the beginning of its track, m.
    [[nodiscard]] double on_track(const Cut& c) const { return c.at - way(c).track_from; }
    [[nodiscard]] static std::string one(const double v) {
        char text[32];
        std::snprintf(text, sizeof text, "%.1f", v);
        return text;
    }
    [[nodiscard]] std::string told() const {
        std::string text;
        for (const auto& a : alarms) text += " [" + a + "]";
        for (const auto& n : notes) text += " (" + n + ")";
        for (const auto* list : {&gone, &cuts})
            for (const auto& c : *list) {
                text += " " + std::to_string(c.lead) + " to " + std::to_string(c.track + 1) + ":";
                for (const auto& [p, v] : c.left) text += " " + std::to_string(p) + "=" + one(v);
                if (c.joined >= 0.0) text += " joined " + one(c.joined) + " (they at " + one(c.they) + ")";
                else text += " at " + one(on_track(c)) + " m " + one(c.speed * 3.6) + " km/h";
            }
        for (const auto& [b, n] : raised) text += " " + std::to_string(b) + "x" + std::to_string(n);
        return text;
    }
};

// «Торможение: автоматически»: how a cut comes to its place on the track.
// How far a train's end is past the crest, which is before the hump signal or after it.
void crest() {
    Rolls s;
    const auto& w = *std::find_if(s.ground->ways().begin(), s.ground->ways().end(), [](const sg::HumpGround::Way& x) { return x.approach == 1; });
    for (const double at : {Rolls::crest - 30.0, Rolls::crest + 15.0, 6.0}) {
        const auto [edge, in_edge] = Rolls::place(w, at);
        const std::vector<sg::HumpGround::Lie> under{{edge, 0, static_cast<std::int32_t>(in_edge * 1000.0)}};
        const auto past = s.ground->past_crest(1, under);
        check(past && std::abs(*past - (at - Rolls::crest)) < 2.0, "an end " + std::to_string(at - Rolls::crest) + " m past the crest is told as " + std::to_string(past.value_or(-999.0)));
    }
    check(!s.ground->past_crest(1, {}) && !s.ground->past_crest(7, std::vector<sg::HumpGround::Lie>{{w.edges.front().first, 0, 1000}}), "nothing of no train and of no approach");
}

void automatic() {
    const char* const load[] = {"empty", "loaded"};
    // By hand the server raises none of the hump's own, and the message has no word of any of it. The far retarders work.
    {
        Rolls s({}, 0.5, false);
        const auto id = s.let_go(3, false, 0).lead;
        s.run(8.0);
        s.hand(W::lower, 0, true);
        s.run(0.2);
        check((s.control.view().brakes[0] & (sg::HumpView::raised | sg::HumpView::lowered)) == 0, "by hand there is nothing to take from the automation");
        const auto text = sg::hump_view_text(s.control.view(), *s.infra, true);
        check(text.find("automatic") == std::string::npos && text.find("exits") == std::string::npos && text.find("aims") == std::string::npos, "... and the consoles hear nothing new: " + text);
        s.settle();
        bool own = false;
        for (const auto& [b, n] : s.raised) own = own || !s.hump().brakes[b].rest;
        check(!own && s.alarms.empty() && s.notes.empty(), "by hand nothing of the hump's is raised:" + s.told());
        const auto& c = s.cut(id);
        check(c.speed <= 0.0 && s.on_track(c) > 745.0 && s.on_track(c) < 775.0 && !s.raised.empty(), "the far one stops it by itself:" + s.told());
        // It has no button.
        const auto rest = static_cast<std::size_t>(std::find_if(s.hump().brakes.begin(), s.hump().brakes.end(), [](const sg::Hump::Brake& b) { return b.rest; }) - s.hump().brakes.begin());
        const auto before = s.forces;
        s.hand(W::latch, rest, false);
        s.hand(W::brake, rest + 1, true);
        s.run(0.3);
        check(s.forces == before && before[rest] > 0, "... and no console works it");
    }
    // Every length and load, whatever the slope, the cars before it near, far or none: it comes to the others at no more
    // than it may, or stands on the far retarder; it leaves each position by the hump's norm, faster where it would stop short.
    for (const double slope : {0.9, 0.5, -0.3})
        for (const std::size_t cars : {1, 5})
            for (const bool loaded : {false, true})
                for (const double others : {0.0, 110.0, 600.0}) {
                    Rolls s({}, slope);
                    const std::string what = std::to_string(cars) + " " + load[loaded] + ", " + Rolls::one(slope) + " per mille, others at " + Rolls::one(others) + ":";
                    if (others > 0.0) s.stand(4, 0, others);
                    const auto id = s.let_go(cars, loaded, 0).lead;
                    s.settle();
                    const auto& c = s.cut(id);
                    check(c.left.contains(1) && c.left.contains(2) && c.left.contains(3), what + " it is past all three" + s.told());
                    if (!c.left.contains(3)) continue;
                    const double most = loaded && slope > 0.0 ? 12.0 : 25.0;
                    check(c.left.at(1) <= 25.1 && c.left.at(2) <= most + 0.1 && c.left.at(3) <= most + 0.1, what + " at the most" + s.told());
                    check(c.least >= 1.9, what + " never to a stop" + s.told());
                    check(s.alarms.empty(), what + " nothing to tell of" + s.told());
                    for (const auto& [b, n] : s.raised) check(n <= 12, what + " not raised over and over: " + std::to_string(b) + " " + std::to_string(n) + " times" + s.told());
                    if (others > 0.0) {
                        check(c.joined <= 3.6 && c.joined != 0.0, what + " it comes to them slowly" + s.told());
                        check(c.joined > 0.0 || (others > 100.0 && s.on_track(c) > others - 25.0), what + " ... and does come" + s.told());
                    } else {
                        check(c.speed <= 0.0 && s.on_track(c) < 775.0, what + " it stands before the end" + s.told());
                        check(s.on_track(c) > 745.0, what + " on the far retarder" + s.told());
                    }
                }
    // With the pressure there is: 6.5, and as little as 5.0.
    for (const std::int32_t air : {6500, 5000})
        for (const bool loaded : {false, true}) {
            Rolls s([&](sg::HumpFile& f) { f.air.full = f.air.starts = air, f.air.closes = 4000; });
            s.stand(2, 0, 200.0);
            const auto id = s.let_go(3, loaded, 0).lead;
            s.settle();
            const auto& c = s.cut(id);
            check(c.left.at(2) <= (loaded ? 12.1 : 25.1) && c.joined > 0.0 && c.joined <= 4.0 && s.alarms.empty(), std::to_string(air) + ", " + load[loaded] + ":" + s.told());
        }
    // A track with no far retarder: before its end.
    {
        Rolls s;
        const auto id = s.let_go(2, false, 3).lead;
        s.settle();
        check(s.on_track(s.cut(id)) > 740.0 && s.on_track(s.cut(id)) < 819.0 && s.alarms.empty(), "it stops before the end:" + s.told());
        // One it runs down whatever it leaves at is told of.
        Rolls down({}, 3.0);
        (void)down.let_go(1, true, 3);
        down.run(150.0);
        check(std::count(down.alarms.begin(), down.alarms.end(), ui::trf("Track %s: %s will not stop on it", "4", ui::trf("cut %u to track %s", 1u, "4").c_str())) == 1, "one that will not is told of:" + down.told());
    }
    // The one ahead still rolls: it may be caught up with, but no faster than one comes to standing cars.
    for (const bool loaded : {false, true}) {
        Rolls s;
        const auto first = s.let_go(2, true, 0).lead;
        s.run(22.0);
        const auto second = s.let_go(1, loaded, 0).lead;
        s.settle();
        const auto &a = s.cut(first), &b = s.cut(second);
        check(b.joined < 0.0 || b.joined <= 3.5, std::string(load[loaded]) + " behind one that rolls:" + s.told());
        check(a.left.size() >= 3 && b.left.size() >= 3 && s.alarms.empty(), std::string(load[loaded]) + " behind one that rolls, nothing to tell of:" + s.told());
    }
    // Come to the others too fast it is told of, with the track and the speed; else noted.
    {
        Rolls s;
        s.stand(3, 0, 80.0);
        const auto id = s.let_go(1, true, 0).lead;
        const auto third = static_cast<std::size_t>(std::find_if(s.hump().brakes.begin(), s.hump().brakes.end(), [](const sg::Hump::Brake& b) { return b.position == 3; }) - s.hump().brakes.begin());
        s.run(10.0);
        s.hand(W::lower, third, true);
        s.settle();
        const auto& c = s.cut(id);
        const auto speed = static_cast<int>(std::lround(c.joined * 10.0));
        const auto name = ui::trf("cut %u to track %s", 1u, "1");
        check(c.joined > 6.0 && s.alarms.size() == 1 && s.alarms.front().find(name) != std::string::npos && s.alarms.front().find(ui::trf("%d.%d (a speed)", 5, 0)) != std::string::npos, "too fast, " + std::to_string(speed) + ":" + s.told());
        Rolls well;
        well.stand(3, 0, 80.0);
        const auto other = well.let_go(1, true, 0).lead;
        well.settle();
        const auto tenths = static_cast<int>(std::lround(well.cut(other).joined * 10.0));
        const auto line = ui::trf("Track %s: %s has come to the cars there at %s km/h", "1", name.c_str(), ui::trf("%d.%d (a speed)", tenths / 10, tenths % 10).c_str());
        check(std::find(well.notes.begin(), well.notes.end(), line) != well.notes.end(), "noted: " + line + well.told());
    }
    // One let go faster than its norm: as much as it takes, noted once, no alarm. A number for the 3rd position is a limit
    // whatever is in the cars.
    for (const bool loaded : {false, true}) {
        Rolls s({}, loaded ? -0.3 : -0.6);
        const auto id = s.let_go(1, loaded, 0).lead;
        s.settle();
        const auto& c = s.cut(id);
        check(c.left.at(2) > 12.3 && c.left.at(2) < 18.0 && s.on_track(c) > 745.0 && s.alarms.empty(), std::string(load[loaded]) + " faster than its norm:" + s.told());
        const auto position = ui::trf("RP %d (a retarder position)", 2) + " (1–2)", name = ui::trf("cut %u to track %s", 1u, "1");
        const auto line = loaded ? ui::trf("%s: %s is let go at %s km/h, its norm is %s: slower it would stop short", position.c_str(), name.c_str(), "", "") : ui::trf("%s: %s is empty, let go at %s km/h, its norm is %s", position.c_str(), name.c_str(), "", "");
        check(std::count_if(s.notes.begin(), s.notes.end(), [&](const std::string& n) { return n.find(name) != std::string::npos && n.find("12") != std::string::npos; }) == 1 && std::any_of(s.notes.begin(), s.notes.end(), [&](const std::string& n) { return n.find(line.substr(0, line.find(name) + name.size())) == 0; }), "... with a line of it: " + line + s.told());
    }
    {
        Rolls slow([](sg::HumpFile& f) { f.exit[3] = 50; }, -0.6);
        const auto held = slow.let_go(1, false, 0).lead;
        slow.settle();
        check(slow.cut(held).left.at(3) <= 5.0 && slow.on_track(slow.cut(held)) < 400.0, "the author's limit holds:" + slow.told());
    }
    // Raised with a car over it, let go before the speed is there.
    {
        Rolls s;
        const auto id = s.let_go(1, false, 0).lead;
        double first = 1e9, let = -1.0;
        const auto second = static_cast<std::size_t>(std::find_if(s.hump().brakes.begin(), s.hump().brakes.end(), [](const sg::Hump::Brake& b) { return b.position == 2; }) - s.hump().brakes.begin());
        s.run(40.0, [&] {
            if (s.forces[second] > 0 && first > 1e8) first = s.cut(id).centre(0);
            if (s.forces[second] == 0 && first < 1e8 && let < 0.0) let = s.cut(id).speed * 3.6;
        });
        check(first >= 1.0 && first < 25.0, "raised with the car over it: " + std::to_string(first) + s.told());
        check(let > 7.0 && let < 25.0, "let go in time: " + std::to_string(let) + s.told());
    }
    // By hand against it.
    {
        Rolls s;
        const auto one = s.let_go(3, false, 0).lead;
        const std::size_t second = 1;
        for (int i = 0; i < 400 && s.forces[second] == 0; ++i) s.run(0.1);
        check((s.control.view().brakes[second] & ~sg::HumpView::next) == (sg::HumpView::raised | sg::HumpView::under | sg::HumpView::works), "the console sees who has raised it: " + std::to_string(s.control.view().brakes[second]));
        s.hand(W::lower, second, true);
        s.run(0.1);
        check(s.forces[second] == 0 && (s.control.view().brakes[second] & sg::HumpView::lowered) != 0, "lowered by hand");
        s.run(3.0);
        const auto two = s.let_go(3, true, 1).lead;
        s.settle();
        check(s.cut(one).left.at(2) > 14.0, "... it lies till this cut has left:" + s.told());
        check(s.cut(two).left.at(2) <= 12.1 && (s.control.view().brakes[second] & sg::HumpView::lowered) == 0, "the next one is braked again:" + s.told());
        check(std::none_of(s.alarms.begin(), s.alarms.end(), [&](const std::string& a) { return a.find(ui::trf("RP %d (a retarder position)", 2)) == 0; }), "what the hand has done is not told of:" + s.told());
        Rolls back;
        (void)back.let_go(5, true, 0);
        for (int i = 0; i < 400 && back.forces[second] == 0; ++i) back.run(0.1);
        check(back.forces[second] > 0, "a long cut is braked by its last cars:" + back.told());
        back.hand(W::lower, second, true);
        back.run(1.0);
        check(back.forces[second] == 0, "lowered");
        back.hand(W::lower, second, false);
        for (int i = 0; i < 60 && back.forces[second] == 0; ++i) back.run(0.1);
        check(back.forces[second] > 0, "given back it brakes again");
        // Held and left raised: against its word, whatever the speed; then it is the automation's.
        Rolls held;
        const auto stopped = held.let_go(3, true, 0).lead;
        for (int i = 0; i < 600 && held.cut(stopped).centre(1) < 15.0; ++i) held.run(0.1);
        for (int i = 0; i < 24; ++i) {
            held.hand(W::brake, second, true);
            held.run(0.5);
        }
        check(held.forces[second] == 100 && held.cut(stopped).speed == 0.0, "held, it stops the cut:" + held.told());
        held.hand(W::brake, second, false);
        held.run(0.1);
        check(held.forces[second] == 0 && held.alarms.empty(), "let go it is the automation's" + held.told());
        held.hand(W::latch, second, true);
        held.run(5.0);
        check(held.forces[second] == 100, "left raised it stays so");
        held.ask({.what = W::automatic, .track = {}, .on = false, .cuts = {}});
        held.run(0.1);
        check(held.forces[second] == 100 && !held.control.view().automatic && held.control.view().exits.empty(), "back to hand braking; what was left raised stays");
    }
    // Too weak for heavy ones: told of, by the position, the cut and the speed.
    {
        Rolls s([](sg::HumpFile& f) { f.force_at = {{1, 10}, {2, 15}}; });
        const auto id = s.let_go(5, true, 0).lead;
        s.settle();
        const auto text = ui::trf("%s: %s has left it at %d km/h, it may at %d at the most", (ui::trf("RP %d (a retarder position)", 2) + " (1–2)").c_str(), ui::trf("cut %u to track %s", 1u, "1").c_str(), static_cast<int>(std::lround(s.cut(id).left.at(2))), 12);
        check(s.cut(id).left.at(2) > 13.0 && std::count(s.alarms.begin(), s.alarms.end(), text) == 1 && s.raised[1] <= 12, "too fast, told of once: " + text + s.told());
    }
    // No numbers at all: each brakes what the next one could not take, the last one by the cars on the track.
    {
        Rolls s([](sg::HumpFile& f) { f.exit.clear(); });
        const auto& exits = s.control.view().exits;
        check(exits.size() == 10 && exits[0] == sg::hump_exit_by_next && exits[1] == sg::hump_exit_by_next && exits[3] == sg::hump_exit_by_join && exits.back() == sg::hump_exit_rest, "what each goes by");
        s.stand(3, 0, 150.0);
        const auto id = s.let_go(1, true, 0).lead;
        s.settle();
        check(s.cut(id).joined > 0.0 && s.cut(id).joined <= 4.0 && s.alarms.empty(), "it comes to them as it should:" + s.told());
    }
    // What a locomotive pushes is not braked; the cars at rest are held till one has them, at whichever end.
    {
        Rolls s;
        s.cuts.push_back({.lead = 1, .loaded = std::vector<bool>(5, true), .track = 0, .at = -60.0, .speed = 9.0, .engine = true, .own = 5});
        s.run(110.0);
        check(s.raised.empty(), "a train with its locomotive is not braked:" + s.told());
        Rolls rest;
        const auto id = rest.let_go(2, false, 0).lead;
        rest.settle();
        const auto far = static_cast<std::size_t>(std::find_if(rest.hump().brakes.begin(), rest.hump().brakes.end(), [](const sg::Hump::Brake& b) { return b.rest; }) - rest.hump().brakes.begin());
        rest.run(60.0);
        check(rest.forces[far] == 100 && (rest.control.view().brakes[far] & sg::HumpView::raised) != 0, "it holds the cut that has come to rest:" + rest.told());
        for (auto& c : rest.cuts)
            if (c.lead == id) c.engine = true;
        rest.run(0.2);
        check(rest.forces[far] == 0, "with a locomotive on them it lets them go, before they move");
        for (auto& c : rest.cuts)
            if (c.lead == id) c.speed = 1.0;
        rest.run(20.0);
        check(rest.forces[far] == 0, "... and as they go");
    }
    // The words of it both ways.
    {
        sg::HumpAsk a{.what = W::lower, .track = {}, .brake = 4, .on = true, .cuts = {}}, b;
        check(sg::hump_ask_from(sg::hump_ask_text(a), b).empty() && b.what == a.what && b.brake == 4 && b.on, "a console's word");
        Rolls s;
        s.stand(3, 0, 80.0);
        (void)s.let_go(1, true, 0);
        s.run(3.0);
        const auto& view = s.control.view();
        check(view.aims.size() == 10 && view.aims[0] >= 60 && view.aims[0] <= 250 && view.aims[1] == 120 && view.aims[3] >= 20 && view.aims[3] <= 60 && view.aims.back() == 0, "what is reckoned for the cut that comes, the 3rd position's too: " + sg::hump_view_text(view, *s.infra, false));
        sg::HumpView v;
        const auto j = sg::hump_exit_by_join, r = sg::hump_exit_rest;
        check(sg::hump_view_from(sg::hump_view_text(view, *s.infra, false), *s.infra, v).empty() && v.automatic && v.exits == std::vector<std::int32_t>{250, 120, 120, j, j, j, j, r, r, r} && v.aims == view.aims, "the hump's word");
        std::string error;
        const auto read = sg::parse_route_corrections(R"({ humps: { "Горка": { exit: { "1": 25, "3": 4.5 }, join: { most: 2.5, limit: 4 }, interval: 2.5 } } })", &error);
        check(read && read->humps.at("Горка").exit == std::map<int, std::int32_t>{{1, 250}, {3, 45}} && read->humps.at("Горка").join.most == 25 && read->humps.at("Горка").join.limit == 40 && read->humps.at("Горка").interval == 25, "the file reads: " + error);
        for (const auto& [text, part] : std::map<std::string, std::string>{{R"({ humps: { "Горка": { exit: 5 } } })", "exit"},
                                                                          {R"({ humps: { "Горка": { exit: { "2": 0 } } } })", "exit"},
                                                                          {R"({ humps: { "Горка": { exit: { "a": 5 } } } })", "exit"},
                                                                          {R"({ humps: { "Горка": { join: 3 } } })", "join"},
                                                                          {R"({ humps: { "Горка": { join: { most: 6 } } } })", "join"},
                                                                          {R"({ humps: { "Горка": { join: { least: 1 } } } })", "join"},
                                                                          {R"({ humps: { "Горка": { interval: 0 } } })", "interval"},
                                                                          {R"({ humps: { "Горка": { push: 5 } } })", "push"},
                                                                          {R"({ humps: { "Горка": { push: { back: 40 } } } })", "push"},
                                                                          {R"({ humps: { "Горка": { push: { down: 5 } } } })", "push"},
                                                                          {R"({ humps: { "Горка": { push: { fast: { speed: 7, from: 8, to: 10 } } } } })", "push"},
                                                                          {R"({ humps: { "Горка": { push: { fast: { speed: 7, from: 6 } } } } })", "push"},
                                                                          {R"({ humps: { "Горка": { push: { fast: 30 } } } })", "push"}})
            check(!sg::parse_route_corrections(text, &error) && error.find(part) != std::string::npos, "wrong: " + text + ": " + error);
        // The server's own: the line is the same line with it.
        check(yard(read->humps.at("Горка"))->hash == yard()->hash, "the line's text does not change by it");
        // How fast a train is pushed under each light, and what the ДСПГ is warned of.
        const auto pushed = sg::parse_route_corrections(R"({ humps: { "Горка": { push: { slow: { speed: 3, from: 1, to: 4 }, normal: 5.5, fast: 7, back: 6, even: true } } } })", &error);
        check(pushed.has_value(), "the file reads: " + error);
        if (!pushed) return;
        const auto lit = yard(pushed->humps.at("Горка"));
        const auto& h = lit->humps.front();
        const auto push = [](const sg::Hump& hump, const sg::Aspect aspect) { return sg::hump_push(hump, aspect); };
        check(h.push_even && push(h, sg::Aspect::yellow) == sg::Hump::Push{30, 10, 40} && push(h, sg::Aspect::yellow_green) == sg::Hump::Push{55} && push(h, sg::Aspect::green) == sg::Hump::Push{70}, "a speed a light");
        check(push(h, sg::Aspect::white) == sg::Hump::Push{} && push(h, sg::Aspect::red) == sg::Hump::Push{} && push(s.hump(), sg::Aspect::green) == sg::Hump::Push{}, "none back, at a closed one and where the file says none");
        check(h.back_speed == 60 && s.hump().back_speed == 150, "how fast it goes back: as the file says, 15 km/h where it does not");
        check(lit->hash == yard()->hash, "... nor by this");
        check(view.push.empty() && sg::hump_view_text(view, *s.infra, false).find("push") == std::string::npos, "what is not said is not sent");
        const sg::HumpControl control(*lit, 0);
        check(control.view().push == std::vector<std::int32_t>{30, 55, 70} && control.view().push_range == std::vector<std::int32_t>{10, 40, 0, 0, 0, 0}, "the consoles are told it");
        sg::HumpView said = view, heard;
        said.push = {30, 55, 70};
        said.push_range = {10, 40, 0, 0, 60, 100};
        said.pushing = 20;
        said.warning = {.kind = sg::HumpView::Warning::Kind::soon, .ahead = 4, .behind = 5, .where = "стрелка 3"};
        check(sg::hump_view_from(sg::hump_view_text(said, *s.infra, false), *s.infra, heard).empty() && heard.push == said.push && heard.push_range == said.push_range && heard.pushing == 20 && heard.warning == said.warning, "both read back");
        check(sg::hump_view_from(R"({what: "hump", station: "Горка", warning: [9]})", *s.infra, heard).empty() && heard.warning == sg::HumpView::Warning{}, "a warning cut short is none");
    }
}

// The interval between cuts: the 1st position slows one that would come too close to the one before it.
void interval() {
    // `after`: s between them; what the second one leaves the 1st position at, how long the switch was free between them;
    // what the first one leaves the 2nd at.
    struct Pair {
        double left = 0.0, gap = 1e9, least = 0.0, ahead = 0.0;
        std::vector<std::string> alarms;
        std::string told;
        bool right = false; // each on its own track
    };
    const auto pair = [](const double after, const bool first_loaded, const bool second_loaded, const std::int32_t tenths) {
        Rolls s([&](sg::HumpFile& f) { f.interval = tenths; });
        const auto one = s.let_go(1, first_loaded, 0).lead;
        s.run(after);
        const auto two = s.let_go(1, second_loaded, 2).lead;
        const auto& w = s.way(s.cut(two));
        double clear = -1.0, comes = -1.0, now = 0.0;
        s.run(200.0, [&] {
            now += 0.1;
            if (clear < 0.0 && s.cut(one).at - Rolls::car > w.switches.front().to) clear = now;
            if (comes < 0.0 && s.cut(two).at > w.switches.front().from) comes = now;
        });
        Pair p{.left = s.cut(two).left.contains(1) ? s.cut(two).left.at(1) : 0.0, .gap = comes - clear, .least = s.cut(two).least, .ahead = s.cut(one).left.contains(2) ? s.cut(one).left.at(2) : 0.0, .alarms = s.alarms, .told = s.told()};
        const auto lies = [&](const std::uint64_t lead, const int track) { return std::any_of(s.infra->humps.front().tracks.begin(), s.infra->humps.front().tracks.end(), [&](const sg::Hump::Track& t) { return t.number == std::to_string(track) && s.cut(lead).track + 1 == track; }); };
        p.right = lies(one, 1) && lies(two, 3) && s.cut(one).left.contains(3) && s.cut(two).left.contains(3);
        return p;
    };
    // Far behind the other it goes by the norm.
    const auto alone = pair(40.0, false, false, 30);
    check(alone.gap > 10.0 && alone.alarms.empty() && alone.right && alone.ahead <= 12.1, "far behind:" + alone.told);
    // With one close behind it a loaded one goes through the 2nd position faster, and is braked for its track on the 3rd.
    const auto hurried = pair(14.0, true, false, 60);
    check(hurried.ahead > 12.5 && hurried.ahead <= 25.1 && hurried.gap >= 3.0 && hurried.right && hurried.alarms.empty(), "hurried for the one behind it: " + Rolls::one(hurried.gap) + " s," + hurried.told);
    // Close: slower, and by the interval, a longer one the slower.
    const auto close = pair(17.0, true, false, 40), closer = pair(17.0, true, false, 20);
    check(close.left < alone.left - 1.0 && close.gap >= 2.5 && close.least >= 5.0 && close.alarms.empty(), "slowed for the one before it: " + Rolls::one(close.gap) + " s," + close.told + "; alone " + Rolls::one(alone.left));
    check(closer.left > close.left && closer.gap >= 1.5 && closer.gap < close.gap, "by the interval of the hump: " + Rolls::one(closer.gap) + " s," + closer.told);
    // Too close: not to a stop, and told of once, with both cuts.
    const auto late = pair(10.0, true, false, 60);
    const auto names = std::pair{ui::trf("cut %u to track %s", 2u, "3"), ui::trf("cut %u to track %s", 1u, "1")};
    check(late.least >= 4.0 && late.alarms.size() == 1 && late.alarms.front().find(names.first) != std::string::npos && late.alarms.front().find(names.second) != std::string::npos, "what cannot be kept is told of: " + Rolls::one(late.gap) + " s," + late.told);
    // Several short ones one after another: the third is no nearer for the second one's being slowed.
    {
        Rolls s([](sg::HumpFile& f) { f.interval = 20; });
        std::vector<std::uint64_t> leads;
        const std::uint16_t tracks[] = {0, 2, 1, 3, 0, 2};
        for (std::size_t i = 0; i < std::size(tracks); ++i) {
            leads.push_back(s.let_go(1, i % 2 == 0, tracks[i]).lead);
            s.run(20.0);
        }
        s.settle();
        for (const auto lead : leads) check(s.cut(lead).left.contains(3) && s.cut(lead).least >= 4.0, "one after another:" + s.told());
        check(s.alarms.empty(), "one after another, none too close:" + s.told());
    }
    // The next one, still pushed: told of while the signal may yet be closed.
    {
        Rolls s;
        std::vector<sg::HumpCut> list{{.track = "1", .cars = 1, .weight_t = 92, .length = 10, .note = {}, .last = {}}, {.track = "3", .cars = 1, .weight_t = 24, .length = 10, .note = {}, .last = {}}};
        s.ask({.what = W::list, .track = {}, .cuts = list});
        s.ask({.what = W::program, .track = {}, .cuts = {}});
        s.cuts.push_back({.lead = 500, .loaded = {true}, .track = 0, .at = Rolls::crest + 13.0, .speed = 1.4, .own = 1});
        // Right behind it, and pushed three times as fast as it should be.
        s.cuts.push_back({.lead = 501, .loaded = {false, true, true, true}, .track = 2, .at = Rolls::crest - 2.0, .speed = 4.0, .engine = true, .own = 4});
        s.run(2.6);
        check(s.alarms.size() == 1 && s.alarms.front().find(names.first) != std::string::npos && s.alarms.front().find(names.second) != std::string::npos, "before it is let go:" + s.told());
        // What the ДСПГ is to do: close the signal; not to light it again too soon; nothing any more.
        using Kind = sg::HumpView::Warning::Kind;
        const auto& warning = s.control.view().warning;
        check(warning.kind == Kind::stop && warning.ahead == 1 && warning.behind == 2 && !warning.where.empty(), "the signal is to be closed: " + std::to_string(static_cast<int>(warning.kind)) + " " + warning.where);
        s.world.submit({.id = s.number++, .actor = {2, 1, sg::Role::hump, {s.infra->station("Горка")}}, .body = sg::LightHump{s.infra->signal("Горка:Г2"), sg::Aspect::red}, .reason = {}});
        for (auto& c : s.cuts)
            if (c.engine) c.speed = 0.0;
        s.run(1.0);
        check(warning.kind == Kind::wait, "closed, it is not to be lit yet: " + std::to_string(static_cast<int>(warning.kind)));
        s.run(60.0);
        check(warning.kind == Kind::none, "the one ahead is far enough: " + std::to_string(static_cast<int>(warning.kind)));
    }
}

// The approach tracks: the consent, «Подтягивание».
void consent() {
    Yard y;
    const sg::SetRoute push{.start = y.signal("М2"), .end = {.signal = sg::SignalId::none, .section = y.in().section("Горка:11П")}, .kind = sg::RouteKind::shunting};
    sg::RouteId up_id = sg::RouteId::none, push_id = sg::RouteId::none;
    for (std::size_t r = 0; r < y.in().table_routes(); ++r) {
        const auto& route = y.in().routes[r];
        if (route.start == y.signal("М2") && route.destination == y.in().section("Горка:10Пд")) up_id = static_cast<sg::RouteId>(r);
        if (route.start == y.signal("М2") && route.destination == y.in().section("Горка:11П")) push_id = static_cast<sg::RouteId>(r);
    }
    check(up_id != sg::RouteId::none, "a route leads up to the signal before the hump");
    check(push_id != sg::RouteId::none, "and one up to the hump signal of track 11");
    same(y.give(y.dsp(), push), R::hump_consent, "no train is pushed onto track 11 without the consent");
    same(y.give(y.hump_man(), sg::HumpButton{y.signal("Г2"), false, true}), R::none, "«Согласие надвига»");
    same(y.give(y.hump_man(), sg::HumpButton{y.signal("Г2"), false, true}), R::already_so, "given once");
    same(y.give(y.dsp(), push), R::none, "with it the route is set");
    // «Подтягивание».
    sg::SetRoute up{.start = y.signal("М2"), .end = {}, .kind = sg::RouteKind::shunting, .route = up_id};
    Yard z;
    same(z.give(z.dsp(), up), R::none, "«Подтягивание» lies pressed: a train is let up to the signal before the hump");
    Yard x;
    same(x.give(x.hump_man(), sg::HumpButton{x.signal("Г1"), true, false}), R::none, "released");
    same(x.give(x.dsp(), up), R::hump_pull_up, "... no route is set there");
    const auto why = sg::explain(x.in(), x.st(), x.signal("М2"));
    bool said = false;
    for (const auto& l : why.lines) said = said || l.text == ui::trf("pulling up to signal %s is not allowed by the hump", "НМПГ1");
    check(said, "«Почему так?» says it");
    same(x.give(x.hump_man(), sg::HumpButton{x.signal("Г2"), true, false}), R::not_built, "track 11 has no such signal and no such button");
    // Nobody at the hump: the station is as it was before.
    Yard n;
    n.world.set_hump(n.in().station("Горка"), 0);
    same(n.give(n.dsp(), push), R::none, "nobody at the hump: no consent is asked");
    same(n.give(n.dsp(), sg::ThrowSwitch{n.in().sw("Горка:5"), true, false}), R::none, "... and its switches are the ДСП's");
    same(n.give(n.dsp(), sg::LightHump{n.signal("Г1"), sg::Aspect::yellow}), R::hump_area, "but its signal nobody lights");
    n.world.set_hump(n.in().station("Горка"), 2);
    n.run(10);
    same(n.give(n.dsp(), sg::ThrowSwitch{n.in().sw("Горка:5"), false, false}), R::hump_area, "with the ДСПГ there they are his");
    same(n.give(n.hump_man(), sg::ThrowSwitch{n.in().sw("Горка:5"), false, false}), R::none, "... he throws them");
    same(n.give(n.hump_man(), sg::ThrowSwitch{n.in().sw("Горка:2"), true, false}), R::not_your_station, "... and not the station's");
    (void)n.light("Г1", sg::Aspect::green);
    n.run(3);
    n.world.set_hump(n.in().station("Горка"), 0);
    n.run(1);
    same(n.shown("Г1"), sg::Aspect::blue, "he leaves: the hump signal is closed");
}

// What a console before level 14 has of it, and the state's own words.
void levels() {
    Yard y;
    (void)y.light("Г1", sg::Aspect::yellow_green);
    (void)y.give(y.hump_man(), sg::HumpButton{y.signal("Г2"), false, true});
    y.run(8);
    auto known = y.st();
    sg::State back;
    auto error = sg::state_from(sg::state_value(known, y.in()), y.in(), back);
    check(error.empty() && sg::state_hash(back, y.in()) == sg::state_hash(known, y.in()) && back.humps == known.humps, "the state reads back: " + error);
    sg::for_level(13, known);
    const auto text = sg::canonical_text(sg::state_value(known, y.in()));
    check(text.find("hump") == std::string::npos, "an older console's state has no word of a hump");
    same(known.signals[ix(y.signal("Г1"))].shown, sg::Aspect::blue, "it has the hump signal closed");
    std::vector<sg::Reason> reasons{{.code = R::hump_consent, .subject = sg::ref(y.in().section("Горка:11П"))}, {.code = R::hump_area, .subject = sg::ref(y.in().station("Горка"))}};
    sg::for_level(13, reasons);
    check(reasons[0].code == R::section_blocked && reasons[1].code == R::not_your_station, "the reasons in the nearest older words");
    for (const sg::CommandBody& body : {sg::CommandBody{sg::LightHump{y.signal("Г1"), sg::Aspect::green}}, sg::CommandBody{sg::HumpButton{y.signal("Г1"), true, false}}}) {
        sg::Command c{.id = 1, .actor = y.hump_man(), .body = body, .reason = {}}, read;
        error = sg::command_from(sg::command_value(c, y.in()), y.in(), read);
        check(error.empty() && read.body.index() == body.index() && read.actor.role == sg::Role::hump &&
                  sg::describe(read.body, y.in(), y.st()) == sg::describe(body, y.in(), y.st()),
              "a command reads back: " + error);
    }
}

// The ДСПГ's seat in a room beside the ДСП's, an older console with them.
void room() {
    namespace sim = sg::sim;
    auto line = std::make_shared<sim::Line>();
    line->infra = yard();
    line->name = "Горка";
    line->files = std::make_shared<sim::LineFiles>();
    line->sections = {{.name = "Линия", .stations = {line->infra->station("Горка")}}};
    const auto& in = *line->infra;
    sim::Room room(line, {.trainer = false, .outside = true});
    std::map<std::uint32_t, std::vector<sim::Room::Outgoing>> got;
    const auto step = [&](const int n = 1) {
        for (int i = 0; i < n; ++i) room.step();
        for (auto& o : room.take()) got[o.user].push_back(std::move(o));
        (void)room.take_log();
    };
    for (const auto& [user, level] : {std::pair{1u, 13}, {2u, 14}, {3u, 14}}) {
        room.enter(user, "console " + std::to_string(user));
        room.receive(user, static_cast<std::uint32_t>(sg::wire::Type::join), sg::wire::join_text(level));
    }
    const auto sit = [&](const std::uint32_t user, const sg::Role role) {
        room.receive(user, static_cast<std::uint32_t>(sg::wire::Type::seat), sg::wire::seat_text({.leave = false, .role = role, .station = in.station("Горка"), .sections = {}}, in));
        step();
        sg::wire::Seated answer;
        for (auto it = got[user].rbegin(); it != got[user].rend(); ++it)
            if (it->type == sg::wire::Type::seated) {
                check(sg::wire::seated_from(it->text, in, answer).empty(), "the answer reads");
                break;
            }
        return answer;
    };
    step();
    check(sit(1, sg::Role::dsp).ok, "the ДСП of v0.81.0 sits down");
    const auto seat = sit(2, sg::Role::hump);
    check(seat.ok && seat.you.role == sg::Role::hump && seat.level >= 14, "the ДСПГ sits down at the same station: " + seat.why);
    check(!sit(3, sg::Role::hump).ok, "a second one does not");
    step(2);
    check(room.simulator().world().state().humps.front().user == 2, "the hump is his");
    // The older console is told of nobody at a hump: it would not read the role.
    for (const auto& o : got[1])
        if (o.type == sg::wire::Type::people || o.type == sg::wire::Type::journal) check(o.text.find("role: \"hump\"") == std::string::npos, "an older console is told no word of it: " + o.text.substr(0, 200));
    std::vector<sg::wire::Person> people;
    for (const auto& o : got[2])
        if (o.type == sg::wire::Type::people) check(sg::wire::people_from(o.text, in, people).empty(), "the people read");
    check(std::any_of(people.begin(), people.end(), [&](const auto& p) { return p.user == 2 && p.seated && p.role == sg::Role::hump && p.station == in.station("Горка"); }), "a newer one is");
    const auto last_view = [&](const std::uint32_t user) {
        sg::HumpView view;
        for (const auto& o : got[user])
            if (o.type == sg::wire::Type::papers && sg::is_hump_message(o.text)) check(sg::hump_view_from(o.text, in, view).empty(), "a view reads");
        return view;
    };
    check(last_view(2).station == in.station("Горка") && last_view(1).station == sg::StationId::none && last_view(3).station == sg::StationId::none, "the hump's view goes to its console alone");
    const auto send = [&](const std::uint32_t user, const sg::HumpAsk& ask) { room.receive(user, static_cast<std::uint32_t>(sg::wire::Type::papers), sg::hump_ask_text(ask)); };
    send(1, {.what = W::add, .track = "3", .cuts = {}});
    send(2, {.what = W::add, .track = "2", .cuts = {}});
    send(2, {.what = W::brake, .track = {}, .brake = 0, .on = true, .cuts = {}});
    step(2);
    check(last_view(2).queue.size() == 1 && last_view(2).queue.front().track == "2", "only the ДСПГ's track joins the program");
    auto braked = room.take_braked();
    check(braked.size() == 2 && braked[0].retarder == 1 && braked[0].percent == 100, "the host is told to raise the position's two retarders");
    check(room.take_braked().empty(), "... once");
    // A command of his by the usual way.
    std::string words;
    sg::wire::Type type{};
    sg::wire::encode(sg::wire::CommandAsk{.id = 77, .body = sg::LightHump{in.signal("Горка:Г1"), sg::Aspect::green}, .reason = {}, .confirm = 0}, in, type, words);
    room.receive(2, static_cast<std::uint32_t>(type), words);
    step(3);
    check(room.simulator().world().state().signals[ix(in.signal("Горка:Г1"))].shown == sg::Aspect::green, "the hump signal is lit from his console");
    room.leave(2);
    step(3);
    check(room.simulator().world().state().humps.front().user == 0 && room.simulator().world().state().signals[ix(in.signal("Горка:Г1"))].shown == sg::Aspect::blue, "he goes: nobody there, the signal closed");
    braked = room.take_braked();
    check(braked.size() == 2 && braked[0].percent == 0, "... and the retarders let go");
    check(sit(3, sg::Role::hump).ok, "the seat is free");
}

[[nodiscard]] bool reads_back(const sg::HumpView& view, const sg::Infrastructure& in) {
    sg::HumpView read;
    return sg::hump_view_from(sg::hump_view_text(view, in), in, read).empty() && read == view;
}

// The speed a cut is to leave a position with and its own one, over the retarder.
void speeds() {
    {
        Rolls s;
        const auto id = s.let_go(2, true, 0).lead;
        std::map<std::size_t, std::int32_t> last;
        std::map<std::size_t, std::int64_t> when;
        bool read = false, steady = true, known = true;
        const auto each = [&] {
            for (const auto& v : s.control.view().speeds) {
                const auto tick = static_cast<std::int64_t>(s.world.state().tick);
                if (last.contains(v.brake) && last[v.brake] != v.now) {
                    steady = steady && tick - when[v.brake] >= 3;
                    when[v.brake] = tick;
                } else if (!last.contains(v.brake)) {
                    when[v.brake] = tick;
                }
                last[v.brake] = v.now;
                known = known && v.cut == 1 && v.aim > 0 && v.now > 0 && !v.fast;
                if (!read) check(reads_back(s.control.view(), *s.infra), "the speeds read back"), read = true;
            }
        };
        s.run(1.0, each);
        check(last.empty(), "nobody over a position: no speeds");
        s.run(120.0, each);
        check(read && known, "over a position: the cut's number, what it is to leave with, its speed");
        check(steady, "... told no oftener than each 0.3 s");
        check(last.size() == 3, "at each of the three it has passed, the far ones have none: " + std::to_string(last.size()));
        for (const auto& [brake, now] : last)
            check(std::abs(now / 10.0 - s.cut(id).left.at(s.hump().brakes[brake].position)) < 1.5, "the last one shown is about the one it left with: " + std::to_string(now) + s.told());
        check(s.control.view().speeds.empty() && s.alarms.empty(), "it is past them: nothing any more" + s.told());
    }
    // By hand: what it is to leave with is an advice; nobody brakes, it leaves too fast.
    Rolls s({}, 0.5, false);
    (void)s.let_go(2, true, 0);
    int shown = 0;
    std::int32_t aim = 0, now = 0;
    s.run(40.0, [&] {
        for (const auto& v : s.control.view().speeds)
            if (v.brake == 1) {
                aim = v.aim;
                if (v.fast) ++shown, now = v.now;
            }
    });
    check(aim > 0 && now > aim + 10, "it has left the second position faster than it was to: " + std::to_string(now) + " for " + std::to_string(aim) + s.told());
    check(shown >= 29 && shown <= 31, "... which is shown three seconds: " + std::to_string(shown));
    check(s.alarms.empty() && !(s.control.view().brakes[1] & sg::HumpView::manual), "the retarder nobody has raised is not to blame" + s.told());
}

// A switch the ДСПГ has thrown is theirs till a cut has passed it.
void hands() {
    using Turn = sg::ThrowSwitch;
    const auto elsewhere = [](const unsigned cut, const char* to, const char* meant, const char* sw) {
        return ui::trf("Cut %u has gone to track %s instead of track %s", cut, to, meant) + ": " + ui::trf("switch %s is thrown by hand (why a cut went so)", sw);
    };
    const auto mine = [](const Yard& y) {
        std::string text;
        for (const auto sw : y.control.view().by_hand) text += (text.empty() ? "" : " ") + y.in().at(sw).number;
        return text;
    };
    const auto lit = [](Yard& y, const std::vector<std::string>& tracks) {
        y.add(tracks);
        (void)y.light("Г1", sg::Aspect::yellow_green);
        y.run(8);
    };
    {
        // Before the first cut: that one goes by it, the next one by the program.
        Yard y;
        lit(y, {"1", "1", "4"});
        same(y.give(y.hump_man(), Turn{y.in().sw("Горка:5"), true, false}), R::none, "the ДСПГ throws switch 5");
        y.run(40);
        check(y.sw("5").position == sg::Position::minus, "the program leaves it alone");
        same_text(mine(y), "5", "... and the console knows of it");
        check(reads_back(y.control.view(), y.in()), "it reads back");
        y.put(1, 20, 1, 90'000, 400);
        y.run(1);
        int ticks = 0;
        y.run(850, [&] {
            if (++ticks == 275) y.put(2, 20, 1, 90'000, 400);
        });
        same_text(y.where(1), "2П", "the first cut has gone where the ДСПГ sent it");
        same_text(y.where(2), "1П", "the next one by the program");
        same_text(mine(y), "", "nothing is by hand any more");
        check(y.times(elsewhere(1, "2", "1", "5")) == 1 && !y.told("Отцеп 2 "), "one line says so:" + y.all());
    }
    {
        // Under way: thrown with the cut before it, though not with it on it.
        Yard y;
        lit(y, {"1", "1"});
        y.put(1, 20, 1, 90'000, 400);
        int guard = 0;
        while (y.where(1) != "1СП" && guard++ < 200) y.run(1);
        same(y.give(y.hump_man(), Turn{y.in().sw("Горка:5"), true, false}), R::none, "thrown before a cut under way");
        y.run(1);
        check(!y.control.view().cuts.empty() && y.control.view().cuts.front().track == "2" && y.control.view().cuts.front().meant == "1", "the cut goes to track 2 from now on");
        // «Сброс программы» does not take it from under the cut.
        y.ask(W::clear);
        y.run(1);
        same_text(mine(y), "5", "the program emptied, it waits for its cut");
        y.run(600);
        same_text(y.where(1), "2П", "... that goes by it");
        Yard z;
        lit(z, {"1"});
        z.put(1, 20, 1, 90'000, 400);
        guard = 0;
        while (z.where(1) != "5СП" && guard++ < 400) z.run(1);
        check(z.give(z.hump_man(), Turn{z.in().sw("Горка:5"), true, false}) != R::none, "under a cut it is not thrown");
        z.run(300);
        same_text(z.where(1), "1П", "... which goes its way");
        same_text(mine(z), "", "... and nothing is by hand");
    }
    {
        // The head switch: behind it the switches lie as they lie.
        Yard y;
        lit(y, {"1", "1"});
        same(y.give(y.hump_man(), Turn{y.in().sw("Горка:3"), true, false}), R::none, "the ДСПГ throws the head switch");
        y.run(10);
        y.thrown.clear();
        y.put(1, 20, 1, 90'000, 400);
        int guard = 0;
        while (y.where(1) != "3П" && guard++ < 700) y.run(1);
        same_text(y.where(1), "3П", "the cut goes to the other bunch, by switch 7 as it lies");
        check(std::none_of(y.thrown.begin(), y.thrown.end(), [&](const sg::ThrowSwitch& t) { return t.sw == y.in().sw("Горка:7"); }), "the program does not set the switches behind it");
        y.run(30);
        check(y.sw("3").position == sg::Position::plus, "past it the head switch is the program's again");
    }
    {
        // Thrown back; never come to; given back.
        Yard y;
        lit(y, {"1"});
        (void)y.give(y.hump_man(), Turn{y.in().sw("Горка:5"), true, false});
        y.run(8);
        (void)y.give(y.hump_man(), Turn{y.in().sw("Горка:5"), false, false});
        y.run(8);
        same_text(mine(y), "", "thrown back by hand it is the program's");
        (void)y.give(y.hump_man(), Turn{y.in().sw("Горка:7"), true, false});
        y.put(1, 20, 1, 90'000, 400);
        y.run(700);
        same_text(y.where(1), "1П", "a cut to another bunch is not touched by it");
        same_text(mine(y), "7", "the one it has not come to stays by hand, in sight");
        y.ask(W::give_back, "5");
        y.run(1);
        same_text(mine(y), "7", "another one given back is not this one");
        y.ask(W::give_back, "7");
        y.add({"3"});
        y.run(10);
        same_text(mine(y), "", "given back");
        check(!y.sw("7").minus, "... it is thrown for the next cut at once");
        y.put(2, 20, 1, 90'000, 400);
        y.run(700);
        same_text(y.where(2), "3П", "... which goes by it");
        (void)y.give(y.hump_man(), Turn{y.in().sw("Горка:5"), true, false});
        (void)y.give(y.hump_man(), Turn{y.in().sw("Горка:7"), true, false});
        y.run(2);
        same_text(mine(y), "5 7", "two of them");
        y.ask(W::clear);
        y.run(1);
        same_text(mine(y), "", "with nobody under way «Сброс программы» gives them all back");
    }
    {
        // The server's own throws, and the game's, are nobody's hands.
        Yard y;
        lit(y, {"1"});
        y.world.submit({.id = y.number++, .actor = {0, 0, sg::Role::server, {}}, .body = Turn{y.in().sw("Горка:5"), true, false}, .reason = {}});
        y.run(40);
        same_text(mine(y), "", "a throw of the server's own is not by hand");
        y.put(1, 20, 1, 90'000, 400);
        y.run(700);
        same_text(y.where(1), "1П", "... the program puts it right");
    }
    // The retarders brake for the track it goes to now.
    Rolls s;
    auto& c = s.let_go(2, true, 0);
    const auto id = c.lead;
    s.run(0.5);
    s.world.submit({.id = s.number++, .actor = {2, 1, sg::Role::hump, {s.infra->station("Горка")}}, .body = Turn{s.infra->sw("Горка:5"), true, false}, .reason = {}});
    s.cuts.front().track = 1; // where the rails lead it
    s.settle();
    check(s.raised.contains(4) && !s.raised.contains(3) && s.cut(id).speed <= 0.0, "track 2's own retarder has braked it, not track 1's:" + s.told());
}

// Where the cuts of the list have gone to.
void went() {
    Yard y;
    const std::vector<sg::HumpCut> cuts{{.track = "1", .cars = 2, .weight_t = 80, .length = 10, .note = {}, .last = {}}, {.track = "1", .cars = 2, .weight_t = 80, .length = 10, .note = {}, .last = {}}};
    y.control.ask({.what = W::list, .track = {}, .cuts = cuts}, 0);
    y.control.ask({.what = W::program, .track = {}, .row = 0, .cuts = {}}, 0);
    (void)y.light("Г1", sg::Aspect::yellow_green);
    y.run(8);
    (void)y.give(y.hump_man(), sg::ThrowSwitch{y.in().sw("Горка:5"), true, false});
    y.put(1, 20, 1, 90'000, 400);
    int ticks = 0;
    y.run(850, [&] {
        if (++ticks == 275) y.put(2, 20, 1, 90'000, 400);
    });
    const std::vector<std::pair<std::int32_t, std::string>> one{{0, "2"}};
    check(y.control.view().went == one, "the first cut of the list has gone to track 2, the second one where it was to");
    check(reads_back(y.control.view(), y.in()), "... it reads back");
    auto changed = cuts;
    changed[1].track = "3";
    y.control.ask({.what = W::list, .track = {}, .cuts = changed}, y.st().tick);
    check(y.control.view().went == one, "another row changed, it stays");
    changed[0].track = "4";
    y.control.ask({.what = W::list, .track = {}, .cuts = changed}, y.st().tick);
    check(y.control.view().went.empty(), "the row itself changed, it is forgotten");
}

// «Движение назад»: cars on a yard track that go up to the hump.
void back() {
    const auto line = ui::trf("Attention! Moving back from track %s", "1");
    Rolls s;
    auto& c = s.stand(5, 0, 100.0);
    const auto said = [&] { return std::count(s.alarms.begin(), s.alarms.end(), line); };
    s.run(3.0);
    c.towed = 1.0;
    s.run(5.0);
    for (const double speed : {-0.6, 0.6, -0.2, 0.2, 0.0}) { // the couplers swing
        c.towed = speed;
        s.run(1.5);
    }
    check(said() == 0 && s.control.view().back.empty(), "down the track, and the swing of the couplers, are not back:" + s.told());
    c.towed = -1.0;
    s.run(1.5);
    check(said() == 0, "a metre and a half are not it yet");
    s.run(1.5);
    check(said() == 1 && s.control.view().back == std::vector<std::uint16_t>{0}, "the cars go back: it is told of:" + s.told());
    check(reads_back(s.control.view(), *s.infra), "... it reads back");
    s.run(60.0);
    c.towed = 0.0;
    s.run(2.0);
    c.towed = -1.0;
    s.run(50.0); // off the track, onto its switch
    check(s.on_track(c) < c.length(), "they are past the track's beginning");
    check(said() == 1 && s.control.view().back.size() == 1, "one case, one line, a short stop or not:" + s.told());
    c.towed = 0.0;
    s.run(4.0);
    check(s.control.view().back.empty(), "they stand: it is over");
    c.towed = -0.5;
    s.run(6.0);
    check(said() == 2, "once more: another case");

    // «Назад» is lit: the train it calls back is no alarm, cars that run back by themselves are one still.
    for (const bool engine : {true, false}) {
        Rolls r;
        auto& train = r.stand(5, 0, 100.0);
        train.engine = engine;
        r.world.submit({.id = r.number++, .actor = {2, 1, sg::Role::hump, {r.infra->station("Горка")}}, .body = sg::LightHump{r.infra->signal("Горка:Г2"), sg::Aspect::white}, .reason = {}});
        r.run(3.0);
        check(sg::hump_tells(r.world.state(), r.hump().approaches[1]) == sg::Aspect::white, "the hump signal says «Назад»");
        train.towed = -1.0;
        r.run(6.0);
        check(r.control.view().back.size() == (engine ? 0u : 1u), std::string(engine ? "the train goes back as it is told" : "cars go back by themselves") + ":" + r.told());
    }
}

// «ГАБ»: cars stand past a switch, their end over its other way.
void foul() {
    const auto make = [](const double from, const double speed = 0.0) {
        auto s = std::make_unique<Rolls>();
        s->stand(2, 0, from).towed = speed;
        s->run(1.0);
        check(s->control.view().fouls.empty(), "cars that have stood a second may still go on");
        s->run(2.0);
        return s;
    };
    {
        const auto s = make(-26.0); // 4 m past the points of switch 5
        const auto& fouls = s->control.view().fouls;
        const auto sw = s->infra->sw("Горка:5");
        check(fouls == std::vector<sg::HumpView::Foul>{{.sw = sw, .cut = 0, .track = {}}}, "the cars stand foul of switch 5:" + s->told());
        check(s->alarms == std::vector<std::string>{ui::trf("Cars stand foul of switch %s", "5")}, "... it is told of");
        s->ask({.what = W::add, .track = "1", .cuts = {}});
        s->ask({.what = W::add, .track = "4", .cuts = {}});
        s->ask({.what = W::add, .track = "2", .cuts = {}});
        s->run(1.0);
        check(fouls.size() == 1 && fouls[0].cut == 0 && s->alarms.size() == 1, "the next two do not go by them");
        s->ask({.what = W::clear, .track = {}, .cuts = {}});
        s->ask({.what = W::add, .track = "4", .cuts = {}});
        s->ask({.what = W::add, .track = "2", .cuts = {}});
        s->run(1.0);
        check(fouls.size() == 1 && fouls[0].cut == 2 && fouls[0].track == "2", "the one after the next is to go by the other way");
        check(s->alarms.size() == 2 && s->alarms[1] == ui::trf("Cars stand foul of switch %s: cut %u to track %s will touch them", "5", 2u, "2"), "... and the ДСПГ is warned before it goes:" + s->told());
        check(reads_back(s->control.view(), *s->infra), "... it reads back");
        s->run(10.0);
        check(s->alarms.size() == 2, "once");
        check(s->world.state().signals[ix(s->infra->signal("Горка:Г2"))].shown == sg::Aspect::yellow_green, "the signal stays as they have it: the humping is theirs");
        s->cuts.front().towed = 1.0;
        s->run(1.0);
        check(s->control.view().fouls.empty(), "they roll on: no more of it");
    }
    check(make(-15.0)->alarms.empty(), "farther in, where the tracks are apart, they are clear");
    check(make(-26.0, 0.1)->alarms.empty(), "nor are those that still roll");
}

// A retarder the automation cannot work, and one switched off.
void manual() {
    using V = sg::HumpView;
    constexpr std::size_t own = 3; // track 1's
    const auto by_hand = ui::trf("Work retarder %s by hand", "1");
    {
        Rolls s;
        s.hand(W::manual, own, true);
        s.run(0.1);
        check((s.control.view().brakes[own] & V::manual) && s.alarms.empty() && s.notes.back() == by_hand, "«Управлять вручную»:" + s.told());
        check(reads_back(s.control.view(), *s.infra), "... it reads back");
        const auto id = s.let_go(2, true, 0).lead;
        int held = 0;
        s.run(100.0, [&] {
            for (const auto& v : s.control.view().speeds)
                if (v.brake == own && held++ == 0) s.hand(W::latch, own, true);
        });
        check(s.raised[0] > 0 && s.raised[1] > 0, "the others work by themselves");
        check(s.raised[own] == 1 && held > 0 && s.forces[own] > 0, "this one is worked by the ДСПГ alone:" + s.told());
        check(s.cut(id).left.size() >= 2, "the cut went on");
        s.hand(W::latch, own, false);
        s.hand(W::manual, own, false);
        s.run(0.1);
        check(!(s.control.view().brakes[own] & V::manual) && s.notes.back() == ui::trf("Retarder %s works by itself again", "1"), "given back");
        s.hand(W::off, own, true);
        s.hand(W::brake, own, true);
        s.run(0.5);
        check((s.control.view().brakes[own] & V::off) && s.forces[own] == 0, "switched off it does not rise");
        s.raised.clear();
        (void)s.let_go(2, true, 0);
        s.run(100.0);
        check(!s.raised.contains(own) && s.raised[0] + s.raised[1] > 0, "... the others work on without it:" + s.told());
        s.hand(W::off, own, false);
        s.run(0.1);
        check(!(s.control.view().brakes[own] & V::off) && s.notes.back() == ui::trf("Retarder %s is switched on", "1"), "switched on");
    }
    {
        // Raised, it does not brake.
        Rolls s;
        s.broken[own] = true;
        (void)s.let_go(3, true, 0);
        s.run(100.0);
        check((s.control.view().brakes[own] & V::manual) && s.alarms.size() == 1 && s.alarms[0].ends_with(by_hand), "a cut has left it as if it lay: it is out of the automation:" + s.told());
        check(s.raised[own] == 1, "... and not raised any more by itself");
        const auto other = s.let_go(3, true, 1).lead;
        s.run(100.0);
        check(s.raised.contains(4) && s.cut(other).left.contains(3) && s.alarms.size() == 1, "the next track's works as before:" + s.told());
    }
    // The game does not do what it is told.
    Rolls s;
    s.control.no_answer(5);
    s.control.no_answer(5);
    s.control.no_answer(9); // a far one: there is no button for it
    s.control.no_answer(77);
    s.run(0.1);
    check((s.control.view().brakes[own] & V::manual) && s.alarms.size() == 1 && s.alarms[0].ends_with(by_hand), "one that does not answer:" + s.told());
    check(std::count_if(s.control.view().brakes.begin(), s.control.view().brakes.end(), [](const std::uint8_t b) { return (b & V::manual) != 0; }) == 1, "... alone");
    for (const auto what : {W::manual, W::off, W::give_back}) {
        const sg::HumpAsk a{.what = what, .track = what == W::give_back ? "5" : "", .brake = what == W::give_back ? -1 : 3, .on = what != W::give_back, .cuts = {}};
        sg::HumpAsk b;
        check(sg::hump_ask_from(sg::hump_ask_text(a), b).empty() && b.what == what && b.track == a.track && b.brake == a.brake && b.on == a.on, "a console's word reads back");
    }
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    // One of them alone, by its number.
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    void (*const tests[])() = {data, signal, beside, pushing, switch_returns, program, replace, catch_up, list, typed, brakes, aims, crest, automatic, interval, consent, levels, room,
                               speeds, hands, went, back, foul, manual};
    for (std::size_t i = 0; i < std::size(tests); ++i)
        if (only == 0 || only == static_cast<int>(i) + 1) tests[i]();
    if (failures == 0) std::printf("the hump: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
