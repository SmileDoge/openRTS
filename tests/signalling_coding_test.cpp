// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The codes in the rails, section by section (openrts/signalling/coding.hpp).
//   openrts_signalling_coding_test                 the table, and the function on the learning station
//   openrts_signalling_coding_test <game folder>   on Kuban, in a zone openRTS signals: trains run through it, and what is
//                                                  under their heads joint by joint is set beside the signals' reading
//   openrts_signalling_coding_test <game folder> print             ... and the record of them
//   openrts_signalling_coding_test <game folder> apart <route> <minutes> <seed> <trains>
//       where the codes and the signals' reading part over a route's traffic, all of it signalled by openRTS
//   openrts_signalling_coding_test <game folder> inputs <route> <minutes> <seed> <trains> [<station>[;…] <stretch:track>[;…]]
//       what the DLLs of the trains are given of the signals, as one number: the same before this part and with it

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <openrts/core/core.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/coding.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/signal_reading.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/trainplugin/dll_world.hpp>
#include <openrts/ui/text.hpp>

#include "../server/src/signalling_lights.hpp"
#include "signalling_ground.hpp"
#include "test_temp.hpp"

namespace {

using namespace openrts;
using namespace openrts::signalling;
using namespace openrts::tests;
namespace sim = openrts::signalling::sim;

int failures = 0;
void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << std::endl;
    ++failures;
}

// --- The table

void table() {
    const auto text = std::string(CodingTable::built_in_text());
    std::vector<std::string> errors;
    const auto t = CodingTable::read(text, errors);
    check(t && errors.empty(), "the built-in table reads");
    if (!t) return;
    check(t->settings().side_tracks && !t->settings().diverging && !t->settings().invitation && !t->settings().semi_automatic, "its careful answers");
    // Beside the aspect table: where a mast has the lights the rules say it has, its own code is the same. The two
    // apart for what the lights cannot say: a mast onto a depot's track, never the end of a coded piece.
    const auto& aspects = *AspectTable::built_in();
    std::size_t same = 0;
    for (std::size_t p = 0; p < 5; ++p)
        for (std::size_t s = 0; s < 3; ++s)
            for (std::size_t n = 0; n < 4; ++n) (void)t->answer(static_cast<Permit>(p), static_cast<SpeedHere>(s), static_cast<NextWord>(n));
    for (std::uint8_t m = 0; m < aspects.meanings().size(); ++m) {
        const auto& meaning = aspects.meanings()[m];
        if (meaning.name == "onto_depot") continue;
        const auto code = t->answer(meaning.permit, meaning.speed, meaning.next).code;
        check(stricter(code, meaning.code) == meaning.code, "«" + meaning.name + "»: the coding rule is no stricter than the lights' code");
        if (code == meaning.code) ++same;
        else std::cout << "signalling coding: «" << meaning.name << "»: the rule " << static_cast<int>(code) << ", the lights " << static_cast<int>(meaning.code) << '\n';
    }
    std::cout << "signalling coding: meanings of the aspect table " << aspects.meanings().size() << ", by the same code " << same << '\n';
    // Mistakes are errors, not guesses.
    const auto wrong = [&](const std::string& from, const std::string& to, const std::string& what) {
        auto changed = text;
        const auto at = changed.find(from);
        check(at != std::string::npos, "the table has " + from);
        if (at == std::string::npos) return;
        changed.replace(at, from.size(), to);
        std::vector<std::string> said;
        check(!CodingTable::read(changed, said) && !said.empty(), "an error: " + what);
    };
    wrong("code: \"yellow\"", "code: \"yelow\"", "a code not known");
    wrong("permit: \"none\"", "permit: \"dark\"", "a permit not known");
    wrong("next: \"closed\"", "nxt: \"closed\"", "a word not known");
    wrong("{ name: \"ahead.open\", when: { permit: \"train\" }, code: \"green\" },", "", "a case with no rule");
    wrong("side_tracks: true", "side_tracks: 1", "no true or false");
    wrong("{ name: \"ahead.dark\"", "{ name: \"ahead.all\", when: {}, code: \"none\" },\n    { name: \"ahead.dark\"", "rules nothing comes to");
}

// --- The learning station, its field made by hand (as signalling_why_test's)

struct Rig {
    std::shared_ptr<const Infrastructure> infra;
    World world;
    Coding coding;
    Field field;
    std::uint64_t number = 0;
    std::vector<Reply> replies;

    explicit Rig(std::shared_ptr<const Infrastructure> i) : infra(std::move(i)), world(infra, game_settings(), 7), coding(*infra, world.aspects()) { run(1); }
    [[nodiscard]] const Infrastructure& in() const { return *infra; }
    [[nodiscard]] const State& st() const { return world.state(); }
    [[nodiscard]] static std::string key(const std::string& name) { return name.find(':') == std::string::npos ? "Берёзово:" + name : name; }
    [[nodiscard]] SectionId section(const std::string& name) const {
        const auto id = in().section(key(name));
        check(id != SectionId::none, "the line has the section " + name);
        return id;
    }
    [[nodiscard]] SignalId signal(const std::string& name) const {
        const auto id = in().signal(key(name));
        check(id != SignalId::none, "the line has the signal " + name);
        return id;
    }
    void run(const int ticks) {
        TickOutput out;
        for (int i = 0; i < ticks; ++i) {
            world.tick(field, out);
            field.run_through.clear();
            field.thrown.clear();
            replies.insert(replies.end(), out.replies.begin(), out.replies.end());
        }
    }
    void train(const std::string& name, const std::vector<SectionId>& on, const int dir = +1) {
        std::erase_if(field.extents, [&](const TrainExtent& t) { return t.number == name; });
        if (!on.empty()) {
            TrainExtent t;
            t.train = static_cast<TrainId>(std::hash<std::string>{}(name) | 1u);
            t.number = name;
            t.dir = static_cast<std::int8_t>(dir);
            t.certain = true;
            // From its head.
            for (const auto s : on) t.edges.insert(t.edges.end(), in().at(s).edges.begin(), in().at(s).edges.end());
            field.extents.push_back(std::move(t));
        }
        run(1);
    }
    Reply command(CommandBody body) {
        const auto give = [&](const std::uint64_t confirm) {
            Command c;
            c.id = ++number;
            c.actor = {0, 0, Role::server};
            c.body = body;
            c.reason = "проверка";
            c.confirm = confirm;
            world.submit(std::move(c));
            run(1);
            for (const auto& r : replies)
                if (r.command == number) return r;
            return Reply{};
        };
        auto r = give(0);
        if (r.outcome == Outcome::needs_confirmation) r = give(r.confirm_token);
        return r;
    }
    void set(const std::string& name) {
        SetRoute c;
        c.route = in().route(key(name));
        check(c.route != RouteId::none, "the line has the route " + name);
        if (c.route == RouteId::none) return;
        const auto& r = in().at(c.route);
        c.start = r.start;
        c.end.signal = r.end_signal;
        c.end.section = r.end_signal == SignalId::none ? r.destination : SectionId::none;
        c.kind = r.kind;
        const auto reply = command(c);
        check(reply.outcome == Outcome::done, name + " is set: " + describe(reply.reasons, in(), &st()));
        run(20);
    }
    // The way «Н»'s trains run there.
    [[nodiscard]] int inward() const { return in().at(signal("Н")).dir; }
    [[nodiscard]] SectionCode code(const SectionId s, const int dir) const { return coding.code(st(), s, dir); }
    void is(const SectionId s, const int dir, const CabCode code_, const CodeWhy why, const std::string& what, const std::string& words = {}) const {
        const auto c = code(s, dir);
        const auto w = code_words(in(), coding, st(), s, c);
        check(c.code == code_ && c.why == why, what + ": " + in().at(s).name + ": «" + w.summary + "» (why " + std::to_string(static_cast<int>(c.why)) + ")");
        if (!words.empty()) check(w.summary == words, what + ": the words «" + words + "»: «" + w.summary + "»");
    }
    void is(const std::string& name, const CabCode code_, const CodeWhy why, const std::string& what, const std::string& words = {}) const { is(section(name), inward(), code_, why, what, words); }
};

// Every section both ways, for a state nothing should have touched.
std::vector<SectionCode> all_codes(const Rig& rig) {
    std::vector<SectionCode> out;
    for (std::size_t i = 0; i < rig.in().sections.size(); ++i)
        for (const int dir : {+1, -1}) out.push_back(rig.code(static_cast<SectionId>(i), dir));
    return out;
}

void reception(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    // The approach to «Н»: a block of the stretch before it.
    const auto approach = rig.in().at(rig.signal("Н")).behind;
    check(approach != SectionId::none && rig.in().at(approach).stretch != StretchId::none, "a stretch's section lies before «Н»");
    if (approach == SectionId::none) return;
    const int dir = rig.inward();
    rig.is(approach, dir, CabCode::red_yellow, CodeWhy::block, "«Н» closed", "КЖ: впереди светофор Н: поезд не пропускает");
    rig.is("1СП", CabCode::none, CodeWhy::no_route, "no route over the throat", "нет: поездного маршрута по секции нет");
    rig.is("IП", CabCode::red_yellow, CodeWhy::track, "a main track, its exit closed", "КЖ: впереди светофор НI: поезд не пропускает");
    rig.is("3П", CabCode::red_yellow, CodeWhy::track, "a side track, its exit closed", "КЖ: впереди светофор Н3: поезд не пропускает");

    // Onto the main track.
    rig.set("Н-IП");
    rig.is(approach, dir, CabCode::yellow, CodeWhy::block, "«Н» one yellow", "Ж: впереди светофор Н: открыт; следующий закрыт");
    const auto& main = rig.in().at(rig.in().route(Rig::key("Н-IП")));
    for (const auto s : main.sections) rig.is(s, dir, CabCode::red_yellow, CodeWhy::route, "a section of the route onto IП");
    rig.is(main.sections.front(), -dir, CabCode::none, CodeWhy::against, "... the other way", "нет: маршрут задан навстречу");
    rig.set("НI-Липовая");
    rig.is(approach, dir, CabCode::green, CodeWhy::block, "through: «Н» green");
    for (const auto s : main.sections) rig.is(s, dir, rig.code(main.sections.front(), dir).code, CodeWhy::route, "through, the reception's sections one code");
    check(rig.code(main.sections.front(), dir).code == CabCode::green, "... green: «НI» shows a green");
    rig.is("IП", CabCode::green, CodeWhy::route, "... the track too, locked in the reception");
    // The departure's own sections: by the first block signal of the stretch.
    const auto& out = rig.in().at(rig.in().route(Rig::key("НI-Липовая")));
    check(out.block_signal != SignalId::none, "the departure looks at a signal of the stretch");
    for (const auto s : out.sections)
        if (rig.in().at(s).stretch == StretchId::none) rig.is(s, dir, CabCode::green, CodeWhy::route, "a section of the departure");
    // The first block taken before a train has gone by it: «НI» closes, the throat goes without a code.
    const auto& block = out.block.empty() ? out.sections : out.block;
    rig.train("2001", {block.back()}, dir);
    rig.is(out.sections.front(), dir, CabCode::none, CodeWhy::closed, "«НI» closed by a train ahead", "нет: светофор маршрута закрыт");
    rig.is(approach, dir, CabCode::yellow, CodeWhy::block, "... «Н» one yellow");
    rig.train("2001", {});
    // ... after it: that train's wheels take the code.
    Rig after(line);
    after.set("НI-Липовая");
    const auto main_track = after.section("IП");
    after.train("2003", {out.sections.front(), main_track}, dir);
    after.is(out.sections.front(), dir, CabCode::green, CodeWhy::route, "a departing train's head");
    after.is(main_track, dir, CabCode::red_yellow, CodeWhy::track, "... behind it «НI» is closed");
    after.train("2001", {block.back()}, dir);
    after.is(out.sections.front(), dir, CabCode::none, CodeWhy::shunted, "another one before the next signal", "нет: секция " + after.in().at(block.back()).name + " перед светофором занята (поезд 2001)");
    {
        const auto why = explain_code(after.in(), after.coding, after.st(), out.sections.front());
        check(!why.open && why.summary.starts_with("нет: секция ") && why.lines.size() >= 2, "why there is no code: " + why.summary);
        check(std::any_of(why.lines.begin(), why.lines.end(), [&](const WhyLine& l) { return l.object == ref(block.back()) && l.verdict == Verdict::unmet; }), "... the section taken can be shown");
        const auto track = explain_code(after.in(), after.coding, after.st(), main_track);
        check(track.open && std::any_of(track.lines.begin(), track.lines.end(), [&](const WhyLine& l) { return l.object == ref(after.in().at(main_track).station != StationId::none ? after.signal("НI") : SignalId::none); }),
              "why КЖ: the signal ahead with its own why");
        const auto idle = explain_code(rig.in(), Rig(line).coding, Rig(line).st(), after.section("IIП"));
        check(!idle.open && idle.summary == "нет: на пути нет ни поезда, ни маршрута", "a free track: «" + idle.summary + "»");
    }
    // The train on the reception: the section it is on, with its tail behind it.
    Rig on(line);
    on.set("Н-IП");
    on.train("2003", {main.sections.front(), approach}, dir);
    on.is(main.sections.front(), dir, CabCode::red_yellow, CodeWhy::route, "past «Н», closed behind the head: the code of the way ahead");
    on.is(approach, dir, CabCode::red_yellow, CodeWhy::block, "... behind it «Н» is closed");
}

void side(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    const int dir = rig.inward();
    const auto approach = rig.in().at(rig.signal("Н")).behind;
    rig.set("Н-3П");
    rig.is(approach, dir, CabCode::yellow, CodeWhy::block, "«Н» two yellows", "Ж: впереди светофор Н: открыт, за ним сниженная скорость; следующий закрыт");
    const auto& r = rig.in().at(rig.in().route(Rig::key("Н-3П")));
    for (const auto s : r.sections)
        if (s != r.destination) rig.is(s, dir, CabCode::none, CodeWhy::diverging, "the way onto a side track: white from the signal on", "нет: маршрут с отклонением не кодируется");
        else rig.is(s, dir, CabCode::red_yellow, CodeWhy::route, "... the track itself by «Н3»");
    rig.coding.settings.diverging = true;
    for (const auto s : r.sections) rig.is(s, dir, CabCode::red_yellow, CodeWhy::route, "the way there coded too");
    // The road leaves its side tracks without codes.
    rig.coding.settings = rig.coding.table().settings();
    rig.coding.settings.side_tracks = false;
    for (const auto s : r.sections) rig.is(s, dir, CabCode::none, CodeWhy::side_track, "the way onto a side track", "нет: путь 3 не кодируется");
    // This track alone.
    rig.coding.settings.tracks[rig.section("3П")] = true;
    rig.is("3П", CabCode::red_yellow, CodeWhy::route, "3П coded by itself");
    rig.is(r.sections.front(), dir, CabCode::none, CodeWhy::diverging, "... the way onto it still white");
    rig.coding.settings = rig.coding.table().settings();
    rig.coding.settings.tracks = {{rig.section("IП"), false}, {rig.section("3П"), false}};
    rig.is("IП", CabCode::none, CodeWhy::side_track, "IП left out by itself");
    rig.is("3П", CabCode::none, CodeWhy::side_track, "3П left out by itself", "нет: путь 3 не кодируется");

    // Off a side track onto the stretch: white up to the stretch, coded there.
    Rig off(line);
    off.set("Н3-Липовая");
    const auto& leaves = off.in().at(off.in().route(Rig::key("Н3-Липовая")));
    check(leaves.diverging, "a departure off a side track leaves the straight way");
    for (const auto s : leaves.sections)
        if (off.in().at(s).stretch == StretchId::none) off.is(s, dir, CabCode::none, CodeWhy::diverging, "off a side track");
        else off.is(s, dir, CabCode::green, off.code(s, dir).why, "... the stretch past the throat");

    // Over gentle switches the same way is coded; the word goes with the line to a console.
    auto changed = std::make_shared<Infrastructure>(*line);
    for (const auto& w : leaves.switches) changed->switches[ix(w.sw)].gentle = true;
    RouteSearch search;
    std::shared_ptr<Infrastructure> told;
    const auto why = infrastructure_from(infrastructure_value(*changed, search), told);
    check(told && why.empty(), "a line with gentle switches is read back: " + why);
    for (std::size_t i = 0; told && i < changed->switches.size(); ++i) check(told->switches[i].gentle == changed->switches[i].gentle, "... with every one of them");
    Rig gentle(changed);
    gentle.set("Н3-Липовая");
    for (const auto s : leaves.sections) gentle.is(s, dir, CabCode::green, gentle.code(s, dir).why, "off a side track over gentle switches");
}

// The map's markers «always white»: a track marked before its signal has no code for the trains that see it, nor has the
// way onto it; one in a throat takes the code up to itself.
void markers(const std::shared_ptr<const Infrastructure>& line) {
    const auto three = line->section("Берёзово:3П"), one = line->section("Берёзово:IП");
    const auto& in_3 = line->at(line->route(Rig::key("Н-3П")));
    const auto& in_1 = line->at(line->route(Rig::key("Н-IП")));
    const int dir = in_3.end_dir();
    check(!in_1.diverging, "the way onto the main track is a straight one");

    auto changed = std::make_shared<Infrastructure>(*line);
    changed->sections[ix(three)].white = way_bit(dir);
    // The word goes with the line to a console.
    RouteSearch search;
    std::shared_ptr<Infrastructure> told;
    const auto why = infrastructure_from(infrastructure_value(*changed, search), told);
    check(told && why.empty(), "a line with white markers is read back: " + why);
    check(told && told->sections[ix(three)].white == way_bit(dir) && told->sections[ix(one)].white == 0, "... with the track's");

    const char* words = "нет: на карте маркер белого огня, не кодируется";
    Rig rig(changed);
    rig.set("Н-3П");
    for (const auto s : in_3.sections) rig.is(s, dir, CabCode::none, CodeWhy::marker, "the way onto a marked track", words);
    check(!rig.coding.coded_track(three, dir) && rig.coding.coded_track(three, -dir) && rig.coding.found_coded(three, true), "no code one way, a code the other");
    // What its author set of the track goes before the marker.
    rig.coding.settings.tracks[three] = true;
    rig.is(three, dir, CabCode::red_yellow, CodeWhy::route, "set coded by the author");
    changed->sections[ix(three)].white = 3;
    check(!Coding(*changed, *AspectTable::built_in()).found_coded(three, true), "marked at both ends: a track without a code");

    // In the throat of the straight way, before its joint: white up to there, the track as ever.
    auto throat = std::make_shared<Infrastructure>(*line);
    std::size_t last = in_1.path.size();
    while (last > 0 && line->edges[in_1.path[last - 1]].section == one) --last;
    check(last > 0, "the way has a throat");
    throat->edges[in_1.path[last - 1]].white = way_bit(in_1.dir_at(last - 1));
    Rig on(throat);
    on.set("Н-IП");
    for (const auto s : in_1.sections)
        if (s != one) on.is(s, dir, CabCode::none, CodeWhy::marker, "before the throat's marker", words);
        else on.is(s, dir, CabCode::red_yellow, CodeWhy::route, "past the throat's marker");
    // The same one for the trains the other way tells these nothing.
    throat->edges[in_1.path[last - 1]].white = way_bit(-in_1.dir_at(last - 1));
    for (const auto s : in_1.sections) on.is(s, dir, CabCode::red_yellow, CodeWhy::route, "a marker for the other way");
    // On the track's beginning: the throat's all the same.
    throat->edges[in_1.path[last - 1]].white = 0;
    throat->edges[in_1.path[last]].white = way_bit(in_1.dir_at(last));
    for (const auto s : in_1.sections)
        if (s != one) on.is(s, dir, CabCode::none, CodeWhy::marker, "the marker just past the joint", words);
        else on.is(s, dir, CabCode::red_yellow, CodeWhy::route, "... the track has its code");
}

// A station's main tracks where they have no Roman number: the ways straight in and out.
void main_tracks(const std::shared_ptr<const Infrastructure>& line) {
    const auto names = [](const Infrastructure& in) {
        const Coding coding(in, *AspectTable::built_in());
        std::set<std::string> out;
        for (std::size_t i = 0; i < in.sections.size(); ++i)
            if (in.sections[i].station == in.station("Берёзово") && coding.main_track(static_cast<SectionId>(i))) out.insert(in.sections[i].track);
        return out;
    };
    check(names(*line) == std::set<std::string>{"I", "II"}, "Берёзово's main tracks by their Roman numbers");
    auto changed = std::make_shared<Infrastructure>(*line);
    for (auto& s : changed->sections)
        if (s.station == line->station("Берёзово")) s.track = s.track == "I" ? "1" : s.track == "II" ? "2" : s.track;
    check(names(*changed) == std::set<std::string>{"1", "2"}, "the same two by their straight ways, numbered 1 and 2");
    for (auto& s : changed->sections)
        if (s.station == line->station("Берёзово") && s.track == "2") s.track = "II";
    check(names(*changed) == std::set<std::string>{"II"}, "one Roman number: no other is guessed");
}

void other_routes(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    rig.set("М3-3П м");
    const int dir = rig.in().at(rig.signal("М3")).dir;
    const auto& r = rig.in().at(rig.in().route(Rig::key("М3-3П м")));
    for (const auto s : r.sections)
        if (rig.st().sections[ix(s)].locked_by != RouteInstanceId::none) rig.is(s, dir, CabCode::none, CodeWhy::shunting, "a shunting route", "нет: маневровый маршрут не кодируется");

    // By the invitation signal: no code past it, КЖ before it.
    Rig inv(line);
    Invitation c;
    c.signal = inv.signal("Н");
    c.end.section = inv.section("IП");
    (void)inv.command(c);
    inv.run(20);
    c.held = true;
    (void)inv.command(c);
    inv.run(1);
    check(inv.st().signals[ix(inv.signal("Н"))].shown == Aspect::invitation, "the invitation burns");
    const auto approach = inv.in().at(inv.signal("Н")).behind;
    inv.is(approach, inv.inward(), CabCode::red_yellow, CodeWhy::block, "before the invitation");
    const auto& main = inv.in().at(inv.in().route(Rig::key("Н-IП")));
    inv.is(main.sections.front(), inv.inward(), CabCode::none, CodeWhy::invitation, "past the invitation", "нет: по пригласительному не кодируется");
    inv.coding.settings.invitation = true;
    inv.is(main.sections.front(), inv.inward(), CabCode::red_yellow, CodeWhy::route, "... coded there");
}

void stretch(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    const auto& in = rig.in();
    auto id = SignalId::none;
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto& s = in.signals[i];
        if (s.kind == SignalKind::block && !s.through && s.stretch == in.stretch("Берёзово — Липовая") && s.dir > 0 && s.stretch_track == 0 && s.block_next != SignalId::none &&
            in.at(s.block_next).kind == SignalKind::block) {
            id = static_cast<SignalId>(i);
            break;
        }
    }
    check(id != SignalId::none, "a block signal before another one");
    if (id == SignalId::none) return;
    const auto& s = in.at(id);
    const auto here = s.behind;
    rig.is(here, +1, CabCode::green, CodeWhy::block, "a free stretch");
    rig.is(here, -1, CabCode::none, CodeWhy::against, "a train running against it", "нет: направление перегона встречное");
    check(rig.coding.way(rig.st(), here) == +1, "it is coded the way it runs");
    rig.train("2001", {in.at(s.block_next).block.front()});
    rig.is(here, +1, CabCode::yellow, CodeWhy::block, "the second block taken");
    rig.train("2001", {s.block.front()});
    rig.is(here, +1, CabCode::red_yellow, CodeWhy::block, "the first block taken");
    rig.train("2001", {});
    // The next one's lamp out: the signal itself says nothing better, so neither does the code.
    rig.field.lamp_faults = {{id, LampFault::permissive}};
    rig.run(1);
    check(rig.code(here, +1).code == CabCode::red_yellow || rig.code(here, +1).code == CabCode::none, "the signal ahead out of order: no permissive code");
    rig.field.lamp_faults.clear();
    rig.run(1);
    // The map's word of a signal it lights.
    for (const auto [seen, code] : {std::pair{Seen::closed, CabCode::red_yellow}, std::pair{Seen::reduced, CabCode::yellow}, std::pair{Seen::open, CabCode::green}}) {
        rig.field.seen = {{id, seen}};
        rig.run(1);
        check(rig.code(here, +1).code == code && rig.code(here, +1).by_map == (seen != Seen::open), "the map's signal ahead, seen " + std::to_string(static_cast<int>(seen)));
    }
    rig.field.seen.clear();
    rig.run(1);
    // Turned.
    const auto before = all_codes(rig);
    (void)rig.command(ChangeDirection{s.stretch, s.stretch_track});
    for (int i = 0; i < 50 && rig.st().stretches[ix(s.stretch)][s.stretch_track].changing_until == 0; ++i) rig.run(1);
    rig.is(here, +1, CabCode::none, CodeWhy::turning, "the direction changes");
    rig.is(here, -1, CabCode::none, CodeWhy::turning, "... for both ways", "нет: направление перегона меняется");
    rig.run(80);
    rig.is(here, +1, CabCode::none, CodeWhy::against, "turned: none the old way");
    const auto back = rig.code(here, -1);
    check(back.why == CodeWhy::block && back.code != CabCode::none && back.ahead != SignalId::none, "coded the new way");
    // From the section's middle to that border: half its length and the blocks' in between.
    std::int64_t length = 0;
    for (const auto e : in.at(here).edges) length += in.edges[e].length_mm;
    const auto edge = in.at(here).edges.front();
    const auto way = rig.coding.distance_mm(rig.st(), edge, in.edges[edge].length_mm / 2, -1, back.ahead);
    check(way > 0 && (in.at(back.ahead).behind != here || way <= length), "the way to the border: " + std::to_string(way / 1000) + " m");
    (void)before;

    // The semi-automatic block is not told of.
    for (std::size_t i = 0; i < in.stretches.size(); ++i)
        for (std::size_t t = 0; t < in.stretches[i].tracks.size(); ++t) {
            if (!in.stretches[i].tracks[t].semi_automatic || in.stretches[i].tracks[t].sections.empty()) continue;
            check(!rig.code(in.stretches[i].tracks[t].sections.front(), +1).given, "a semi-automatic stretch: not given");
        }
}

// The function keeps nothing and asks nothing but the state: the same state, the same codes, whoever asks.
void pure(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    rig.set("Н-IП");
    const auto one = all_codes(rig);
    const State copy = rig.st();
    const Coding other(rig.in(), *AspectTable::built_in());
    std::vector<SectionCode> two;
    for (std::size_t i = 0; i < rig.in().sections.size(); ++i)
        for (const int dir : {+1, -1}) two.push_back(other.code(copy, static_cast<SectionId>(i), dir));
    check(one == two, "a console of the same state has the same codes");
    // Every section, every way: words without holes.
    for (std::size_t i = 0; i < rig.in().sections.size(); ++i)
        for (const int dir : {+1, -1}) {
            const auto s = static_cast<SectionId>(i);
            const auto w = code_words(rig.in(), other, copy, s, other.code(copy, s, dir));
            check(!w.code.empty() && w.summary.size() > w.code.size() + 3 && w.summary.find("  ") == std::string::npos, "words: «" + w.summary + "»");
        }
}

// --- Kuban: Титаровка, Ведмидивка and the two tracks between them signalled by openRTS, trains running through

// The cab light a КЛУБ in the train order takes of the signals ahead, as where nothing codes the rails.
CabCode by_signals(const simulation::SignalSystem& signals, const simulation::Train& train, const bool front = true) {
    const auto list = signals.positions(train, front);
    const auto next = std::find_if(list.begin(), list.end(), [](const simulation::SignalPosition& p) { return (p.flags & 1u) != 0; });
    if (next == list.end()) return CabCode::none;
    if (const auto other = signals.other_train(train, front, next->distance); other && *other < next->distance) return CabCode::none;
    switch (simulation::cab_light(next->aspect[0])) {
    case simulation::CabLight::red_yellow: return CabCode::red_yellow;
    case simulation::CabLight::yellow: return CabCode::yellow;
    case simulation::CabLight::green: return CabCode::green;
    default: return CabCode::none;
    }
}

struct Walk {
    struct Row {
        double metre = 0.0; // run by its head
        double speed = 0.0; // km/h
        std::string section;
        bool given = false;
        CabCode code = CabCode::none, signals = CabCode::none;
        float border = -1.0f;
        std::string words;
    };
    std::vector<Row> rows; // each time any of it is another
    double apart = 0.0;    // metres run with the code and the signals' reading different, in the zone
    std::map<std::string, double> differ; // of them, by what the two say and why
    // The codes a cab got in turn: «З Ж КЖ нет».
    [[nodiscard]] std::string codes() const {
        std::string out, last;
        for (const auto& r : rows) {
            const std::string now = r.given ? code_text(r.code) : "—";
            if (now != last) out += (out.empty() ? "" : " ") + now;
            last = now;
        }
        return out;
    }
    void print(const std::string& name) const {
        std::cout << name << ":\n";
        for (const auto& r : rows)
            std::printf("  %7.0f m %4.0f km/h  %-28s code %-6s signals %-4s%s  %s\n", r.metre, r.speed, r.section.c_str(), r.given ? code_text(r.code) : "—", code_text(r.signals),
                        r.border >= 0.0f ? (" border " + std::to_string(static_cast<int>(r.border)) + " m").c_str() : "", r.words.c_str());
        for (const auto& [what, metres] : differ) std::printf("    differs over %.0f m: %s\n", metres, what.c_str());
        std::fflush(stdout);
    }
};

// The train goes until it has stood for `stands` seconds, or `most` seconds.
Walk walk(Ground& g, const std::uint32_t id, const Coding& coding, const double most, const double stands = 15.0) {
    Walk w;
    std::string error;
    check(g.game->set_kind(id, 2, error) && g.game->traffic_go(id, true, error), "the train goes: " + error);
    double still = 0.0, start = 0.0, last = 0.0;
    bool first = true;
    SectionCode code_was;
    SectionId section_was = SectionId::none;
    const double began = g.now;
    while (g.now - began < most && still < stands) {
        g.step(0.05);
        const auto* train = g.game->train_body(id);
        if (!train || train->cars().empty()) break;
        const double at = train->cars().front().travelled;
        if (first) start = last = at, first = false;
        still = std::abs(train->speed()) < 0.05 && at - start > 1.0 ? still + 0.05 : 0.0;
        const auto rail = g.game->rail_codes(id).front;
        const auto it = std::find_if(g.st().trains.begin(), g.st().trains.end(), [&](const auto& t) { return static_cast<std::uint32_t>(t.id) == id; });
        const auto section = it != g.st().trains.end() && !it->sections.empty() ? it->sections.front() : SectionId::none;
        const auto light = by_signals(g.signals(), *train);
        Walk::Row row{.metre = at - start, .speed = std::abs(train->speed()) * 3.6, .section = section == SectionId::none ? "?" : g.in().at(section).key, .given = rail.given,
                      .code = static_cast<CabCode>(rail.code), .signals = light, .border = rail.border};
        if (section != SectionId::none && rail.given) {
            const auto code = coding.code(g.st(), section, it->dir);
            row.words = code_words(g.in(), coding, g.st(), section, code).summary;
            // What is told is the function's of the section the head is on, in every step of the whole run.
            if (section == section_was && code == code_was) check(code.given && code.code == row.code, "the code told is the section's: " + row.section + ", " + row.words);
            code_was = code;
            section_was = section;
        }
        if (row.given && row.code != row.signals) {
            w.apart += at - last;
            w.differ[std::string("the rails ") + code_text(row.code) + ", by the signals " + code_text(row.signals) + " — " + row.words] += at - last;
        }
        last = at;
        if (w.rows.empty() || w.rows.back().section != row.section || w.rows.back().given != row.given || w.rows.back().code != row.code || w.rows.back().signals != row.signals)
            w.rows.push_back(std::move(row));
    }
    return w;
}

void runs(const std::filesystem::path& root, const std::filesystem::path& data, const bool print) {
    Ground g(root, "kuban_rts", data);
    if (!g.ok()) {
        std::cout << "signalling coding: Kuban is not there (" << g.error << "), skipped\n";
        return;
    }
    const std::vector<std::string> stations{"Титаровка", "Ведмидивка"}, tracks{"Титаровка — Ведмидивка:I", "Титаровка — Ведмидивка:II"};
    std::vector<std::string> errors, lines;
    const auto file = parse_signalling_file(file_text(g, "Полигон", stations, tracks), errors);
    check(file && errors.empty(), "the zone's file reads");
    if (!file) return;
    const auto& in = g.in();
    const Coding coding(in, g.host->world().aspects());
    g.host->set_zones(*file, true, lines);
    g.step(3.0);
    const auto way = [&](const std::string& station, const std::string& name) {
        const auto at = in.station(station);
        for (std::size_t i = 0; i < in.table_routes(); ++i)
            if (in.routes[i].station == at && in.routes[i].kind == RouteKind::train && in.routes[i].name == name) return static_cast<RouteId>(i);
        check(false, station + " has the route " + name);
        return RouteId::none;
    };
    const auto set = [&](const std::string& station, const std::string& name) {
        const auto id = way(station, name);
        if (id != RouteId::none) check(open(g, id, 60.0).has_value(), station + ", " + name + " opens");
    };
    const auto signal = [&](const std::string& key) {
        const auto id = in.signal(key);
        check(id != SignalId::none, "Kuban has the signal " + key);
        return id;
    };
    const auto told = [&](const std::string& name, const Walk& w, const std::string& codes) {
        if (print || w.codes() != codes) w.print(name);
        check(w.codes() == codes, name + ": the codes in turn «" + codes + "»: «" + w.codes() + "»");
    };
    std::string error;
    const auto away = [&](const std::optional<std::uint32_t> id) {
        if (id) check(g.game->remove_train(*id, error), error);
        g.step(1.0);
        cancel(g);
        g.step(2.0);
    };

    // From the map's track past the zone's border, through Титаровка on the main track and onto that of Ведмидивка.
    {
        set("Ведмидивка", "Н → IП");
        set("Титаровка", "НI → Ведмидивка");
        set("Титаровка", "Н → IП");
        const auto train = stand(g, signal("Титаровка:Н"), -600.0, 2001);
        if (train) told("through one station, onto the main track of the next", walk(g, *train, coding, 1500.0), "— З Ж КЖ");
        away(train);
    }
    // Onto a side track.
    {
        set("Ведмидивка", "Н → 3П");
        const auto train = stand(g, signal("Ведмидивка:Н"), -2500.0, 2003);
        if (train) told("onto a side track", walk(g, *train, coding, 900.0), "З Ж нет КЖ");
        away(train);
    }
    // Out onto the right track behind another train: standing in the third block, then gone.
    const auto stretch = in.stretch("Титаровка — Ведмидивка");
    {
        const auto ahead = stand(g, signal("Титаровка — Ведмидивка:I:23"), 1000.0, 2005);
        g.step(1.0);
        set("Титаровка", "Н3 → Ведмидивка");
        const auto train = stand(g, signal("Титаровка:Н3"), -50.0, 2007);
        if (train) told("out of a side track behind a train", walk(g, *train, coding, 900.0), "— З нет З Ж КЖ");
        away(train);
        away(ahead);
    }
    // Out onto the wrong track: its direction turned, no masts there that way (their borders alone), and onto a side
    // track of the station it comes to.
    {
        (void)g.host->room().simulator().submit(server_actor, ChangeDirection{stretch, 0});
        g.step(30.0);
        check(g.st().stretches[ix(stretch)][0].dir == -1, "track I is turned");
        set("Ведмидивка", "ЧI → Титаровка по I пути");
        const auto train = stand(g, signal("Ведмидивка:ЧI"), -50.0, 2009);
        if (train) told("out onto the wrong track", walk(g, *train, coding, 1500.0), "— Ж З Ж КЖ");
        away(train);
    }
    // The zone's lights given over to the map and back: no codes, the cab reads the signals; then the codes again.
    for (const bool ours : {false, true}) {
        const auto answer = g.host->light_zones(ours, std::nullopt);
        g.step(1.0);
        const auto train = stand(g, signal("Титаровка:Н"), -100.0, 2011);
        g.step(1.0);
        if (train) check(g.game->rail_codes(*train).front.given == ours, ours ? "the lights are openRTS's again: the code is given (" + answer + ")" : "the map lights the zone: no code is given (" + answer + ")");
        away(train);
    }
}

// --- A route's traffic, by hand

// The exercise's zone: the stations and the tracks as the command line has them, or the whole of the map.
void light(server::SignallingRouteHost& host, const std::string& stations, const std::string& tracks) {
    const auto quoted = [](const std::string& text) {
        std::string out;
        for (const auto& one : split(text)) out += (out.empty() ? "\"" : ", \"") + one + "\"";
        return out;
    };
    std::string all = quoted(stations), every = quoted(tracks);
    if (stations == "all") {
        const auto& in = *host.line().infra;
        all.clear();
        for (const auto& s : in.stations) all += (all.empty() ? "\"" : ", \"") + s.name + "\"";
        for (const auto& s : in.stretches)
            for (const auto& t : s.tracks) every += (every.empty() ? "\"" : ", \"") + s.name + ":" + t.name + "\"";
    }
    const std::string none = "\"sha1:" + std::string(40, '0') + "\"";
    std::vector<std::string> errors, lines;
    const auto file = parse_signalling_file("{format:\"openrts.signalling\",version:1,profile:\"cis\",base:{tdb:" + none + ",world:" + none + ",sigcfg:" + none +
                                                "},zones:[{name:\"P\",stations:[" + all + "],tracks:[" + every + "]}]}",
                                            errors);
    for (const auto& e : errors) std::cerr << e << '\n';
    if (file) host.set_zones(*file, true, lines);
    for (const auto& l : lines) std::cout << l << '\n';
}

// Where the codes and the signals' reading part, over the traffic of a map openRTS signals whole: how long and how far.
int apart(char** argv, const std::filesystem::path& data) {
    simulation::SignalSystem* heads = nullptr;
    std::unique_ptr<Coding> coding;
    struct Sum {
        double seconds = 0.0, metres = 0.0;
        std::string example;
    };
    std::map<std::string, Sum> sums;
    std::map<std::string, double> by_why;
    double same = 0.0, given = 0.0, all = 0.0, before = 0.0;
    std::size_t gentle = 0;
    const auto started = [&](server::SignallingRouteHost& host, server::GameServer&, double) {
        light(host, "all", {});
        coding = std::make_unique<Coding>(*host.line().infra, host.world().aspects());
    };
    const auto stepped = [&](server::SignallingRouteHost& host, server::GameServer& game, const double now) {
        const double dt = now - std::exchange(before, now);
        const auto& st = host.world().state();
        const auto& in = *host.line().infra;
        gentle = static_cast<std::size_t>(std::count_if(in.switches.begin(), in.switches.end(), [](const Switch& w) { return w.gentle; }));
        for (const auto& t : game.train_places()) {
            const auto* train = game.train_body(t.id);
            if (!train) continue;
            all += dt;
            const auto rail = game.rail_codes(t.id).from(t.rear_first);
            if (!rail.given) continue;
            given += dt;
            const auto code = static_cast<CabCode>(rail.code), light_ = by_signals(*heads, *train, !t.rear_first);
            if (code == light_) {
                same += dt;
                continue;
            }
            const auto it = std::find_if(st.trains.begin(), st.trains.end(), [&](const auto& m) { return static_cast<std::uint32_t>(m.id) == t.id; });
            std::string words = "?";
            if (it != st.trains.end() && !it->sections.empty()) {
                const auto section = it->sections.front();
                words = in.at(section).key + ": " + code_words(in, *coding, st, section, coding->code(st, section, it->dir)).summary;
                // By its why, without the names.
                const auto why = static_cast<int>(coding->code(st, section, it->dir).why);
                static const char* names[] = {"a block", "a train route", "a track", "against the direction", "the direction changes", "semi-automatic", "no route", "shunting", "invitation", "the route's signal closed",
                                              "a side track", "diverging", "no signal", "a train between", "a white marker"};
                static_assert(std::size(names) == static_cast<std::size_t>(CodeWhy::marker) + 1);
                const auto key = std::string("the rails ") + code_text(code) + ", by the signals " + code_text(light_) + ": " + names[why];
                auto& sum = sums[key];
                sum.seconds += dt;
                sum.metres += std::abs(train->speed()) * dt;
                if (sum.example.empty() || std::abs(train->speed()) > 1.0) sum.example = words;
            }
        }
    };
    const auto r = exercise(argv[1], argv[3], data, false, std::atof(argv[4]), static_cast<std::uint32_t>(std::atoi(argv[5])), static_cast<std::size_t>(std::atoi(argv[6])), started, stepped, &heads);
    print(r, argv[3]);
    std::printf("trains' seconds %.0f, coded %.0f, the same as by the signals %.0f; gentle switches %zu\n", all, given, same, gentle);
    for (const auto& [key, sum] : sums) std::printf("  %6.0f s %7.0f m  %s (%s)\n", sum.seconds, sum.metres, key.c_str(), sum.example.c_str());
    return r.ran ? 0 : 1;
}

// --- The inputs of the DLLs

int inputs(int argc, char** argv, const std::filesystem::path& data) {
    std::uint64_t h = 1469598103934665603ull;
    std::size_t looks = 0, inputs = 0, codes = 0;
    simulation::SignalSystem* heads = nullptr;
    simulation::TrackNetwork* track = nullptr;
    std::map<std::uint32_t, trainplugin::DllWorldFeed> feeds;
    const bool zone = argc >= 9;
    const auto started = [&](server::SignallingRouteHost& host, server::GameServer&, double) {
        if (!zone) return;
        light(host, argv[7], argv[8]);
    };
    const auto stepped = [&](server::SignallingRouteHost&, server::GameServer& game, double) {
        ++looks;
        const auto add = [&](const std::uint64_t v) { h = tests::mix(h, v); };
        for (const auto& t : game.train_places()) {
            const auto* train = game.train_body(t.id);
            if (!train) continue;
            auto& feed = feeds[t.id];
            trainplugin::LegacyWorld world;
            feed.feed(world, {.signals = heads}, {.train = train, .from_rear = t.rear_first});
            for (const auto* list : {&world.alsn_ahead, &world.alsn_behind, &world.alsn_passing}) {
                add(list->size());
                for (const auto& a : *list) {
                    ++inputs;
                    add(std::bit_cast<std::uint32_t>(a.distance));
                    for (const auto k : a.aspect) add(k);
                    add(a.flags);
                    add(std::bit_cast<std::uint32_t>(a.speed_limit));
                    if (!list->empty() && &a == &list->front()) codes += a.aspect[0];
                }
            }
            add(world.signals_ahead.size());
            for (const auto& a : world.signals_ahead) add(std::bit_cast<std::uint32_t>(a.distance)), add(a.aspect[0]), add(std::bit_cast<std::uint32_t>(a.speed_limit));
            for (const auto* list : {&world.shunting_ahead, &world.shunting_behind})
                for (const auto v : *list) add(std::bit_cast<std::uint32_t>(v));
            add(std::bit_cast<std::uint32_t>(world.other_train_ahead));
            add(std::bit_cast<std::uint32_t>(world.other_train_behind));
        }
    };
    const auto r = tests::exercise(argv[1], argv[3], data, false, std::atof(argv[4]), static_cast<std::uint32_t>(std::atoi(argv[5])), static_cast<std::size_t>(std::atoi(argv[6])), started, stepped, &heads, &track);
    print(r, argv[3]);
    std::cout << "DLL inputs: looks " << looks << ", signals " << inputs << ", first aspects' sum " << codes << ", hash " << std::hex << h << std::dec << '\n';
    return r.ran ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    const auto data = openrts::tests::test_temp_folder("openrts_signalling_coding_test");
    const auto over = [&](const int code) {
        std::error_code e;
        std::filesystem::remove_all(data, e);
        return code;
    };
    if (argc >= 7 && std::string(argv[2]) == "apart") return over(apart(argv, data));
    if (argc >= 7 && std::string(argv[2]) == "inputs") return over(inputs(argc, argv, data));
    if (argc >= 2) {
        runs(argv[1], data, argc >= 3 && std::string(argv[2]) == "print");
    } else {
        table();
        const auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR "/arm/demo/sim-line.json5"));
        check(loaded.ok(), "the simulator's line reads: " + loaded.error);
        if (loaded.ok()) {
            const auto line = loaded.line->infra;
            reception(line);
            side(line);
            markers(line);
            main_tracks(line);
            other_routes(line);
            stretch(line);
            pure(line);
        }
    }
    if (failures == 0) std::cout << "signalling coding: all checks passed\n";
    return over(failures == 0 ? 0 : 1);
}
