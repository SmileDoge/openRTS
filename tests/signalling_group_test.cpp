// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The group signals (signalling/group_signals.hpp; docs/native-signalling-implementation.md, "Group signals"): one mast
// in a throat for several tracks that have none of their own that way. A made-up yard with one for shunting and a
// station with one for trains: which tracks are its own, a route with the track it is left from picked, its switches
// locked up to the signal and released behind the train, another train on that way, a cancel, the signal beside it as
// before. With a game folder: Uspensk_RTS, every way of the masts its file names.

#include "signalling_track_maker.hpp"
#include "signalling_why.hpp"

#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/group_signals.hpp>
#include <openrts/signalling/plan.hpp>
#include <openrts/signalling/route_corrections.hpp>
#include <openrts/signalling/route_infrastructure.hpp>
#include <openrts/signalling/session.hpp>
#include <openrts/signalling/variants.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/ui/text.hpp>

#ifdef OPENRTS_WITH_ROUTES
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/signalling/author.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/simulation/track_network.hpp>
#endif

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
using R = sg::ReasonCode;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}
void same_text(const std::string& a, const std::string& b, const std::string& what) { check(a == b, what + ": \"" + a + "\", not \"" + b + "\""); }
bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Left to right: tracks 1 to 4 (the first three with no signal toward the right, 4 with М4), their switches 6 and 12,
// the group signal М10, switch 14 where track 4 joins, 16, tracks 20 and 21; past М30 on track 20 there is track 22.
sg::LinePlan yard_plan() {
    sg::StationPlan s;
    s.name = "Парк";
    s.scale_m = 10.0;
    s.pieces = {{"1П", 38, 3, 60, 3},    {"2П", 38, 1, 60, 1},   {"3П", 38, -1, 60, -1}, {"4П", 38, -3, 60, -3}, {"6СП", 60, 3, 64, 1},   {"6СП", 60, 1, 64, 1},   {"6СП", 64, 1, 66, 0.5},
                {"12СП", 66, 0.5, 68, 0}, {"12СП", 60, -1, 68, 0}, {"12СП", 68, 0, 72, 0}, {"14СП", 72, 0, 76, 0}, {"14СП", 60, -3, 76, 0}, {"14СП", 76, 0, 80, 0},
                {"16СП", 80, 0, 84, 0},  {"16СП", 84, 0, 88, 1}, {"16СП", 84, 0, 88, -1}, {"20П", 88, 1, 110, 1}, {"21П", 88, -1, 110, -1}, {"30СП", 110, 1, 114, 1},
                {"30СП", 110, -1, 114, 1}, {"30СП", 114, 1, 118, 1}, {"22П", 118, 1, 140, 1}};
    s.switches = {{"6", 64, 1, 66, 0.5, 60, 1, 60, 3}, {"12", 68, 0, 72, 0, 66, 0.5, 60, -1}, {"14", 76, 0, 80, 0, 72, 0, 60, -3}, {"16", 84, 0, 80, 0, 88, 1, 88, -1},
                  {"30", 114, 1, 118, 1, 110, 1, 110, -1}};
    using K = sg::SignalKind;
    s.signals = {{"М10", 72, 0, +1, K::shunt, false, "СБ"}, {"М4", 60, -3, +1, K::shunt, false, "СБ"}, {"М20", 88, 1, -1, K::shunt, false, "СБ"}, {"М21", 88, -1, -1, K::shunt, false, "СБ"},
                 {"М30", 110, 1, +1, K::shunt, false, "СБ"}, {"М31", 110, -1, +1, K::shunt, false, "СБ"}, {"М11", 38, 3, -1, K::shunt, false, "СБ"}};
    s.tracks = {{"1П", "1"}, {"2П", "2"}, {"3П", "3"}, {"4П", "4"}, {"20П", "20"}, {"21П", "21"}, {"22П", "22"}};
    sg::LinePlan plan;
    plan.stations.push_back(std::move(s));
    return plan;
}

std::shared_ptr<sg::Infrastructure> yard(const bool with_groups = true) {
    auto built = sg::build(yard_plan());
    check(built.ok(), "the yard is built: " + built.error);
    if (!built.ok()) std::exit(1);
    if (with_groups) {
        std::vector<std::string> notes;
        built.infra->set_groups(sg::derive_group_signals({{"Парк", {{"М10", {}}}}}, *built.infra, &notes));
        check(notes.empty(), "nothing is wrong with the file: " + (notes.empty() ? std::string() : notes.front()));
    }
    return built.infra;
}

// ... for trains: tracks 1, 2 and 3 of station «О», the exit signal Н123 past their switches, then the stretch.
// `park`: a route signal it is, and past it tracks 10 and 11 with exits of their own. `name`: the signal's, and the
// file says nothing of it; a shunting signal the other way cuts a piece of rails with no number off before it.
std::shared_ptr<sg::Infrastructure> station(const bool park = false, const std::string& name = {}) {
    TrackMaker m;
    const auto s1 = m.sw(1200, 0), s2 = m.sw(1300, 5), s3 = m.sw(2000, 0), s4 = m.sw(1900, 5);
    const auto west = m.piece(m.end(0, 0), 0, s1, 0);
    const auto one = m.piece(s1, 1, s3, 1);
    const auto down = m.piece(s1, 2, s2, 0, 110);
    const auto two = m.piece(s2, 1, s4, 1);
    const auto three = m.piece(s2, 2, s4, 2, 620);
    const auto up = m.piece(s4, 0, s3, 2, 110);
    const auto s5 = park ? m.sw(3000, 0) : 0u, s6 = park ? m.sw(4000, 0) : 0u;
    const auto between = park ? m.piece(s3, 0, s5, 0) : 0u;
    const auto ten = park ? m.piece(s5, 1, s6, 1) : 0u, eleven = park ? m.piece(s5, 2, s6, 2, 1020) : 0u;
    const auto east = m.piece(park ? s6 : s3, 0, m.end(9000, 0), 0);
    const auto st = m.station("О");
    using F = sg::SignalFunction;
    m.signal(west, 900, +1, "Н", F::entry);
    m.signal(park ? between : east, 60, +1, name.empty() ? "Н123" : name, park ? F::route : F::exit);
    if (!name.empty()) m.signal(park ? between : east, 30, -1, "М2", F::shunt);
    m.signal(east, 400, -1, "Ч", F::entry);
    m.signal(east, 2400, +1, "1", F::block);
    m.area(st, west, 900, 1200);
    for (const auto p : {one, down, two, three, up}) m.whole(st, p);
    m.area(st, east, 0, 400);
    m.track(st, "1", one, 100, 700);
    m.track(st, "2", two, 60, 540);
    m.track(st, "3", three, 60, 560);
    if (park) {
        m.signal(ten, 900, +1, "Н10", F::exit);
        m.signal(eleven, 900, +1, "Н11", F::exit);
        for (const auto p : {between, ten, eleven}) m.whole(st, p);
        m.track(st, "10", ten, 60, 900);
        m.track(st, "11", eleven, 60, 900);
    }
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "the station is built: " + built.error);
    if (!built.ok()) std::exit(1);
    std::vector<std::string> notes;
    built.infra->set_groups(sg::derive_group_signals(name.empty() ? sg::GroupFile{{"О", {{"Н123", {}}}}} : sg::GroupFile{}, *built.infra, &notes));
    check(notes.empty(), "nothing is wrong with the station's file: " + (notes.empty() ? std::string() : notes.front()));
    return built.infra;
}

std::string text_of(const sg::Infrastructure& in, const sg::GroupSignal& g) {
    std::string text;
    for (const auto& w : g.ways) {
        text += (text.empty() ? "" : "; ") + in.at(w.track).track + ":";
        for (const auto& s : w.switches) text += " " + in.at(s.sw).number + (s.minus ? "-" : "+") + (s.flank ? "f" : "");
        text += w.train && w.shunting ? " tm" : w.train ? " t" : " m";
    }
    return text;
}

// --- A line's world with a ДСП at its console; every tick of it what the signals are explained by is checked too.
struct Rig {
    std::shared_ptr<const sg::Infrastructure> infra;
    sg::World world;
    std::string station;
    sg::Field field;
    std::vector<sg::Reply> replies;
    std::vector<std::string> journal;
    std::uint64_t number = 0;
    bool explained = true;
    tests::WhyWatch watch;

    Rig(std::shared_ptr<const sg::Infrastructure> i, std::string at) : infra(std::move(i)), world(infra, sg::game_settings(), 7), station(std::move(at)) {
        world.set_control(in().station(station), sg::Control::dsp, 1);
        run(1);
    }
    ~Rig() {
        for (const auto& w : watch.wrong) check(false, station + ": " + w);
    }
    [[nodiscard]] const sg::Infrastructure& in() const { return *infra; }
    [[nodiscard]] const sg::State& st() const { return world.state(); }
    [[nodiscard]] sg::SignalId signal(const std::string& name) const {
        const auto id = in().signal(station + ":" + name);
        check(id != sg::SignalId::none, "a signal: " + name);
        return id;
    }
    [[nodiscard]] sg::SectionId section(const std::string& name) const {
        const auto id = in().section(station + ":" + name);
        check(id != sg::SectionId::none, "a section: " + name);
        return id;
    }
    [[nodiscard]] sg::SwitchId sw(const std::string& name) const {
        const auto id = in().sw(station + ":" + name);
        check(id != sg::SwitchId::none, "a switch: " + name);
        return id;
    }
    void run(const int ticks) {
        sg::TickOutput out;
        for (int i = 0; i < ticks; ++i) {
            world.tick(field, out);
            replies.insert(replies.end(), out.replies.begin(), out.replies.end());
            for (const auto& line : out.journal) journal.push_back(line.text);
            if (explained) tests::why_holds(world, watch, station);
        }
    }
    // Cars on these edges; `name` "": an occupancy nobody has a mark for.
    void put(const std::string& name, std::vector<std::uint32_t> edges) {
        std::erase_if(field.extents, [&](const sg::TrainExtent& t) { return t.number == name; });
        if (!edges.empty()) {
            sg::TrainExtent t;
            t.train = name.empty() ? sg::TrainId::none : static_cast<sg::TrainId>(std::stoul(name));
            t.number = name;
            t.dir = +1;
            t.edges = std::move(edges);
            field.extents.push_back(std::move(t));
        }
        run(1);
    }
    void stand(const std::string& name, const std::vector<std::string>& sections) {
        std::vector<std::uint32_t> edges;
        for (const auto& s : sections) {
            const auto& of = in().at(section(s)).edges;
            edges.insert(edges.end(), of.begin(), of.end());
        }
        put(name, std::move(edges));
    }
    void off(const std::string& name) { put(name, {}); }

    sg::Reply give(sg::CommandBody body, const sg::Actor& by = {1, 1, sg::Role::dsp}, const std::string& reason = {}) {
        const auto once = [&](const std::uint64_t confirm) {
            sg::Command c;
            c.id = ++number;
            c.actor = by;
            c.body = body;
            c.reason = reason;
            c.confirm = confirm;
            world.submit(std::move(c));
            run(1);
            for (const auto& r : replies)
                if (r.command == number) return r;
            check(false, "a command got no reply");
            return sg::Reply{};
        };
        auto r = once(0);
        if (r.outcome == sg::Outcome::needs_confirmation) r = once(r.confirm_token);
        return r;
    }
    [[nodiscard]] sg::SetRoute way(const std::string& name, const std::string& from = {}) const {
        sg::SetRoute c;
        c.route = in().route(station + ":" + name);
        if (c.route == sg::RouteId::none) c.route = in().route(station + ":" + name + " м"); // a shunting one
        if (c.route == sg::RouteId::none) {
            std::string all;
            for (const auto& r : in().routes) all += " [" + r.key + "]";
            check(false, "a route " + name + ":" + all);
            return c;
        }
        const auto& r = in().at(c.route);
        c.start = r.start;
        c.end = sg::end_of(r);
        c.kind = r.kind;
        if (!from.empty()) c.from = section(from);
        return c;
    }
    [[nodiscard]] std::string words(const std::vector<sg::Reason>& reasons) const { return sg::describe(reasons, in(), &st()); }
    void set(const std::string& name, const std::string& from = {}) {
        const auto r = give(way(name, from));
        check(r.outcome == sg::Outcome::done, name + " from " + from + " is set: " + words(r.reasons));
    }
    // Refused, for this and nothing else.
    void refused(const std::string& name, const std::string& from, const R code, const sg::ObjectRef& subject) {
        const auto ask = way(name, from);
        const auto before = world.preview(ask).reasons;
        const auto r = give(ask);
        check(r.outcome == sg::Outcome::refused && r.reasons.size() == 1 && r.reasons[0].code == code && r.reasons[0].subject == subject,
              name + " from " + from + " is refused: " + words(r.reasons));
        check(before == r.reasons, name + " from " + from + ": the preview says the same: " + words(before));
    }
    [[nodiscard]] const sg::RouteInstance* from(const std::string& name) const { return st().from_signal(in(), signal(name)); }
    [[nodiscard]] bool open(const std::string& name) const {
        const auto* inst = from(name);
        return inst && inst->signal_open && st().signals[ix(signal(name))].shown != sg::Aspect::red;
    }
    [[nodiscard]] bool locked(const std::string& sec) const { return st().sections[ix(section(sec))].locked_by != sg::RouteInstanceId::none; }
    [[nodiscard]] bool held(const std::string& number_) const { return st().switches[ix(sw(number_))].locked_by != sg::RouteInstanceId::none; }
    [[nodiscard]] bool lies(const std::string& number_, const bool minus) const { return st().switches[ix(sw(number_))].position == (minus ? sg::Position::minus : sg::Position::plus); }
    [[nodiscard]] std::string why(const std::string& name) const { return sg::explain_text(world.explain(signal(name))); }
    [[nodiscard]] bool told(const std::string& part) const { return std::any_of(journal.begin(), journal.end(), [&](const std::string& l) { return has(l, part); }); }
};

// --- What is a group signal

void found() {
    const auto infra = yard();
    const auto& in = *infra;
    const auto all = sg::find_group_signals(in);
    check(all.size() == 1 && all.front().signal == in.signal("Парк:М10"), "of the yard's signals М10 alone is a group one: " + std::to_string(all.size()));
    if (all.empty()) return;
    same_text(text_of(in, all.front()), "1: 6- 12+ m; 2: 6+ 12+ m; 3: 12- m", "its tracks and the ways from them");
    const auto* const g = in.group_of(in.signal("Парк:М10"));
    check(g && text_of(in, *g) == text_of(in, all.front()), "the file's signal has them");
    check(!in.group_of(in.signal("Парк:М4")) && !in.group_of(in.signal("Парк:М20")), "... the others have none");
    // A route by the table is not changed by it, nor is the line's hash.
    const auto plain = yard(false);
    check(plain->groups.empty() && plain->hash == in.hash && plain->routes.size() == in.routes.size(), "the line is the same with it and without");
    const auto before = sg::canonical_text(sg::infrastructure_value(*plain, {}));
    check(!has(before, "groups"), "a line with none has no word of it");
    std::shared_ptr<sg::Infrastructure> back;
    auto error = sg::infrastructure_from(sg::infrastructure_value(in, {}), back);
    check(back && error.empty(), "the line reads back: " + error);
    if (back) {
        check(back->hash == in.hash && back->groups.size() == 1 && text_of(*back, back->groups.front()) == text_of(in, *g), "... with its group signal");
        check(sg::canonical_text(sg::infrastructure_value(*back, {})) == sg::canonical_text(sg::infrastructure_value(in, {})), "... and writes the same");
    }
    // The file: only some of the tracks, and what is wrong with it.
    const auto file = sg::parse_route_corrections(R"({ group_signals: { "Парк": { "М10": ["2", "3"] } } })", &error);
    check(file.has_value(), "the file reads: " + error);
    if (file) {
        const auto some = sg::derive_group_signals(file->group_signals, in);
        check(some.size() == 1 && text_of(in, some.front()) == "2: 6+ 12+ m; 3: 12- m", "the tracks the file names");
        check(!file->empty(), "a file with group signals alone says something");
    }
    const auto list = sg::parse_route_corrections(R"({ group_signals: { "Парк": ["М10"] } })", &error);
    check(list && sg::derive_group_signals(list->group_signals, in).size() == 1, "a list of names: " + error);
    for (const char* text : {R"({ group_signals: ["М10"] })", R"({ group_signals: { "Парк": [] } })", R"({ group_signals: { "Парк": [10] } })", R"({ group_signals: { "Парк": { "М10": 2 } } })"})
        check(!sg::parse_route_corrections(text, &error) && has(error, "group_signals"), std::string("wrong: ") + text + ": " + error);
    std::vector<std::string> notes;
    const auto wrong = sg::derive_group_signals({{"Нет такой", {{"М10", {}}}}, {"Парк", {{"М4", {}}, {"М99", {}}, {"М10", {"1", "4"}}}}}, in, &notes);
    check(wrong.size() == 1 && text_of(in, wrong.front()) == "1: 6- 12+ m", "of a wrong file what can be used is");
    check(notes.size() == 4, "a line for each thing that is wrong: " + std::to_string(notes.size()));
    for (const auto& n : notes) check(!has(n, "group signals"), "in the player's words: " + n);

    // The author's own word over the file's: all its tracks, some, none; a mast that is none.
    const auto mast = in.signal("Парк:М10");
    auto own = in.groups;
    check(sg::edit_group(own, in, mast, true, {"3", "2"}) && own.size() == 1 && text_of(in, own.front()) == "2: 6+ 12+ m; 3: 12- m", "the tracks the author names");
    check(sg::edit_group(own, in, mast, false, {}) && own.empty(), "... no group signal at all");
    check(sg::edit_group(own, in, mast, true, {}) && own.size() == 1 && own.front().ways.size() == 3, "... all of them");
    check(!sg::edit_group(own, in, mast, true, {"99"}) && !sg::edit_group(own, in, in.signal("Парк:М4"), true, {}) && !sg::edit_group(own, in, sg::SignalId::none, true, {}), "what the rule does not find is not taken");

    const auto line = station();
    check(line->groups.size() == 1, "the station's exit signal is a group one");
    if (line->groups.empty()) return;
    const auto text = text_of(*line, line->groups.front());
    check(line->groups.front().ways.size() == 3 && has(text, " t"), "... for trains from three tracks: " + text);
}

// A signal whose name gives its tracks (Коромыслово's Ч18-20 and Н16-20; testers 2027-01-01).
void named() {
    const auto tracks = [](const std::string& name) {
        std::string text;
        for (const auto& t : sg::tracks_named(name)) text += (text.empty() ? "" : " ") + t;
        return text;
    };
    same_text(tracks("Ч18-20"), "18 20", "two tracks");
    same_text(tracks("Н16-20"), "16 18 20", "those between, of the same parity");
    same_text(tracks("Н16–20"), "16 18 20", "... with a long dash");
    same_text(tracks("Н5-8"), "5 6 7 8", "ends of both parities");
    for (const char* name : {"Н", "НI", "Н18", "Н18-", "Н20-18", "Н18-18", "Н1-3А", "18/20", "Ч-20", "Н0-4", "Н1-2000", "Н99999999999-3", ""}) same_text(tracks(name), "", std::string("no tracks: ") + name);

    const auto in = station(false, "Н1-3");
    const auto mast = in->signal("О:Н1-3");
    const auto* const g = in->group_of(mast);
    check(g != nullptr, "the file says nothing, the name does: a group signal");
    if (!g) return;
    check(in->at(in->at(mast).behind).kind == sg::SectionKind::track && in->at(in->at(mast).behind).track.empty(), "... with a piece of rails of no number before it");
    std::string found;
    for (const auto& w : g->ways) found += (found.empty() ? "" : " ") + in->at(w.track).track;
    same_text(found, "1 3", "its tracks are those of the name");
    // What the file says of it stands.
    const auto one = sg::derive_group_signals({{"О", {{"Н1-3", {"2"}}}}}, *in);
    check(one.size() == 1 && one.front().ways.size() == 1 && in->at(one.front().ways.front().track).track == "2", "the file's word is over the name's");
    check(station(false, "Н1-30")->groups.empty() == false && station(false, "Н7-9")->groups.empty(), "a name of tracks that are not there makes none");
}

// Two routes from one signal: which of them a dispatcher means (testers 2027-01-01).
void meant() {
    const auto in = station();
    const auto start = in->signal("О:Н");
    std::vector<sg::RouteId> from;
    for (std::size_t i = 0; i < in->routes.size(); ++i)
        if (in->routes[i].start == start) from.push_back(static_cast<sg::RouteId>(i));
    check(from.size() >= 2, "routes from the entry signal: " + std::to_string(from.size()));
    if (from.size() < 2) return;
    using P = sg::Phase;
    const auto meant_of = [&](const std::vector<P>& phases) {
        sg::State st;
        for (std::size_t i = 0; i < phases.size(); ++i) {
            auto& r = st.routes.emplace_back();
            r.id = static_cast<sg::RouteInstanceId>(i + 1);
            r.route = from[i % from.size()];
            r.phase = phases[i];
        }
        const auto* r = st.meant_from(*in, start);
        return r ? static_cast<int>(r->id) : 0;
    };
    check(meant_of({P::closed_by_train, P::locked_full}) == 2, "the one that stands, not the one a train has used");
    check(meant_of({P::closed_by_train, P::waiting}) == 2, "... nor over one that waits");
    check(meant_of({P::waiting, P::locked_full}) == 2 && meant_of({P::cancelling, P::locked_full}) == 2, "the one that stands first of all");
    check(meant_of({P::waiting, P::cancelling}) == 2, "then the one being cancelled");
    check(meant_of({P::beyond, P::closed_by_train}) == 2 && meant_of({P::beyond}) == 1, "a permission past the signal last");
    check(meant_of({}) == 0, "none");
}

// --- A move out of a track that has no signal

void leaving() {
    Rig d(yard(), "Парк");
    d.stand("2001", {"2П"});
    // The old way: from the signal alone, no switch before it is the route's.
    d.set("М10-20П");
    d.run(60);
    check(d.open("М10") && !d.held("6") && !d.held("12") && !d.locked("6СП"), "with no track picked the switches before the signal are nobody's");
    const auto* old = d.from("М10");
    check(old && old->from == sg::SectionId::none && old->lead.empty(), "... and the route has no word of it");
    {
        // ... and written in the state without a word of any track, so that older programs and recordings read the same.
        const auto value = sg::state_value(d.st(), d.in());
        const auto text = sg::canonical_text(value);
        const auto at = text.find("routes");
        check(at != std::string::npos && text.find("from", at) == std::string::npos && text.find("lead", at) == std::string::npos, "a route with no track picked: " + text.substr(std::min(at, text.size()), 300));
        sg::State back;
        const auto error = sg::state_from(value, d.in(), back);
        check(error.empty() && back.routes == d.st().routes, "it reads back the same: " + error);
    }
    d.give(sg::CancelRoute{old->id});
    d.run(3000);
    check(!d.from("М10"), "it is cancelled");

    // From track 2: 6 lies by plus, 12 by plus; from track 3 12 is thrown.
    check(d.give(sg::ThrowSwitch{d.sw("6"), true, false}).outcome == sg::Outcome::done, "6 is thrown by hand");
    d.run(60);
    d.set("М10-20П", "2П");
    check(d.told("М10 → 20П с пути 2"), "the journal has the track: " + (d.journal.empty() ? std::string() : d.journal.back()));
    check(d.locked("6СП") && d.locked("12СП") && d.held("6") && d.held("12") && d.held("16") && !d.locked("2П"), "the switches up to the signal are locked with the route");
    check(!d.open("М10"), "the signal waits for the switches");
    check(has(d.why("М10"), "6"), "... and says so: " + d.why("М10"));
    d.run(60);
    check(d.lies("6", false) && d.open("М10"), "the switch is thrown to the track and the signal opens: " + d.why("М10"));
    check(has(d.why("М10"), "с пути 2"), "the explanation has the track: " + d.why("М10"));
    const auto held = d.give(sg::ThrowSwitch{d.sw("6"), true, false});
    check(held.outcome == sg::Outcome::refused && !held.reasons.empty() && held.reasons[0].code == R::switch_locked, "a locked switch is not thrown: " + d.words(held.reasons));

    // The train goes: each section is let go behind it.
    d.stand("2001", {"6СП", "2П"});
    check(d.open("М10") && d.locked("6СП"), "its own train on the way does not close the signal: " + d.why("М10"));
    d.stand("2001", {"12СП", "6СП", "2П"});
    check(d.open("М10"), "... nor further on");
    d.stand("2001", {"12СП", "6СП"});
    check(d.open("М10") && d.locked("6СП"), "... with the track free");
    d.stand("2001", {"12СП"});
    check(d.open("М10") && !d.locked("6СП") && !d.held("6") && d.locked("12СП") && d.held("12"), "6СП is let go behind it, 12СП is not");
    d.stand("2001", {"14СП", "12СП"});
    check(d.open("М10") && d.locked("12СП"), "a shunting signal closes as the tail passes it");
    d.stand("2001", {"14СП"});
    check(!d.open("М10") && !d.locked("12СП") && !d.held("12") && d.locked("14СП"), "the way before the signal is let go");
    d.stand("2001", {"20П", "16СП"});
    d.stand("2001", {"20П"});
    d.run(5);
    check(!d.from("М10") && !d.locked("16СП") && !d.locked("14СП"), "the route is over");
    check(d.told("использован"), "... as used");

    // Track 3 beside: 12 by minus, 6 is nobody's.
    d.off("2001");
    d.stand("2002", {"3П"});
    d.set("М10-21П", "3П");
    d.run(60);
    check(d.open("М10") && d.lies("12", true) && d.held("12") && !d.held("6"), "from track 3: 12 by minus, 6 stays free");
}

// --- What stands on the way

void others() {
    Rig d(yard(), "Парк");
    d.stand("2001", {"2П"});
    d.stand("2002", {"12СП"});
    d.refused("М10-20П", "2П", R::section_occupied, sg::ref(d.section("12СП")));
    // Without the track it is as it was: what stands before the signal is the one that leaves.
    d.set("М10-20П");
    d.run(60);
    check(d.open("М10"), "with no track picked the train before the signal does not hinder it");
    d.give(sg::CancelRoute{d.from("М10")->id});
    d.run(3000);
    // The same train alone on the way, the track it left free: it is the one that leaves.
    d.off("2001");
    d.set("М10-20П", "2П");
    d.run(60);
    check(d.open("М10"), "the train that has left the track for the signal goes by it: " + d.why("М10"));
    d.give(sg::CancelRoute{d.from("М10")->id});
    d.run(3000);
    check(!d.from("М10"), "cancelled");
    d.off("2002");
    // Cars nobody has a mark for.
    d.stand("2001", {"2П"});
    d.stand("", {"6СП"});
    d.refused("М10-20П", "2П", R::section_occupied, sg::ref(d.section("6СП")));
    d.off("");
    // It comes onto the way of an open signal.
    d.set("М10-20П", "2П");
    d.run(60);
    check(d.open("М10"), "open with its train on the track");
    d.stand("2003", {"12СП"});
    check(!d.open("М10"), "another train on the way closes it");
    check(has(d.why("М10"), "секция 12СП занята"), "... and that is said: " + d.why("М10"));
    d.off("2003");
    check(!d.open("М10") && d.locked("6СП"), "it stays closed, the route stays");
    check(d.give(sg::Reopen{d.signal("М10")}).outcome == sg::Outcome::done, "opened again");
    d.run(2);
    check(d.open("М10"), "... it is open: " + d.why("М10"));
    // The train of another track.
    d.stand("2004", {"1П"});
    check(d.open("М10"), "a train on the next track is not on the way");
    d.stand("2004", {"1П", "6СП"});
    check(!d.open("М10"), "... till it goes out onto it");
}

void orders() {
    Rig d(yard(), "Парк");
    d.stand("2001", {"2П"});
    d.refused("М10-20П", "4П", R::no_path, sg::ref(d.section("4П")));
    d.refused("М10-20П", "20П", R::no_path, sg::ref(d.section("20П")));
    d.refused("М4-20П", "2П", R::no_path, sg::ref(d.section("2П")));
    // Its switches and sections are asked as the route's own.
    d.give(sg::Block{sg::ref(d.section("6СП")), true});
    d.refused("М10-20П", "2П", R::section_blocked, sg::ref(d.section("6СП")));
    d.set("М10-20П", "3П"); // 6СП is not on that way
    d.run(60);
    check(d.open("М10"), "from track 3 it opens");
    // Another route over a switch before the signal.
    const auto against = d.world.preview(d.way("М20-1П")).reasons;
    check(std::any_of(against.begin(), against.end(), [&](const sg::Reason& r) { return r.code == R::section_locked && r.subject == sg::ref(d.section("12СП")); }),
          "a route over the section before the signal waits for it: " + d.words(against));
    d.give(sg::CancelRoute{d.from("М10")->id});
    d.run(3000);
    d.give(sg::Block{sg::ref(d.section("6СП")), false});
    d.give(sg::ThrowSwitch{d.sw("12"), false, false});
    d.run(60);
    d.give(sg::Block{sg::ref(d.sw("12")), true});
    d.refused("М10-20П", "3П", R::switch_blocked, sg::ref(d.sw("12")));
    d.set("М10-20П", "2П"); // it lies as it is to
    d.run(60);

    // A cancel: with a train on the track the signal is approached, with none it is over at once.
    const auto id = d.from("М10")->id;
    d.give(sg::CancelRoute{id});
    check(d.from("М10") && d.from("М10")->phase == sg::Phase::cancelling && d.locked("6СП"), "a train on the picked track: the cancel has its time delay");
    d.run(3000);
    check(!d.from("М10") && !d.locked("6СП") && !d.locked("12СП") && !d.held("6") && !d.held("12"), "... then all of it is let go");
    d.off("2001");
    d.set("М10-20П", "1П");
    d.run(60);
    check(d.open("М10"), "from a free track too: the train is still to come");
    d.give(sg::CancelRoute{d.from("М10")->id});
    d.run(100);
    check(!d.from("М10") && !d.locked("6СП") && !d.held("6"), "nobody on the way: over in seconds");

    // The artificial release of a section before the signal.
    d.set("М10-20П", "1П");
    d.run(60);
    const auto r = d.give(sg::ArtificialRelease{{d.section("6СП")}}, {1, 1, sg::Role::dsp}, "проверка");
    check(r.outcome == sg::Outcome::done, "an artificial release of 6СП: " + d.words(r.reasons));
    check(!d.open("М10"), "the signal closes with it");
    d.run(6000);
    check(!d.locked("6СП") && !d.held("6") && d.locked("12СП") && !d.open("М10"), "6СП alone is let go: " + d.why("М10"));

    // The signal beside: as in a yard with no group signal, to the last word.
    Rig a(yard(), "Парк"), b(yard(false), "Парк");
    for (auto* x : {&a, &b}) {
        x->stand("2005", {"4П"});
        x->set("М4-21П");
        x->run(60);
        check(x->open("М4"), "М4 opens");
        x->stand("2005", {"14СП", "4П"});
        x->stand("2005", {"16СП", "14СП"});
        x->stand("2005", {"21П"});
        x->run(5);
        x->set("М10-20П");
        x->run(60);
    }
    check(a.journal == b.journal && a.why("М4") == b.why("М4") && a.why("М10") == b.why("М10"), "with no track picked every word is as it was");
    check(sg::state_hash(a.st(), a.in()) == sg::state_hash(b.st(), b.in()), "... and the state");
}

// --- Several routes in a row, the queue, the state's text and an older console

void further() {
    Rig d(yard(), "Парк");
    d.stand("2001", {"2П"});
    const auto both = d.way("М10-20П", "2П");
    d.set("М10-20П", "2П");
    d.set("М30-22П");
    d.run(20);
    // The state's text and back.
    const auto value = sg::state_value(d.st(), d.in());
    sg::State back;
    auto error = sg::state_from(value, d.in(), back);
    check(error.empty() && back == d.st(), "the state reads back: " + error);
    check(has(sg::canonical_text(value), "lead") && !has(sg::canonical_text(sg::state_value(sg::State(Rig(yard(), "Парк").st()), d.in())), "lead"), "... with the way from the track");
    auto old = d.st();
    sg::for_level(13, old);
    check(std::all_of(old.routes.begin(), old.routes.end(), [](const sg::RouteInstance& r) { return r.from == sg::SectionId::none && r.lead.empty(); }),
          "a console of an older level is told nothing of it");
    check(!has(sg::canonical_text(sg::state_value(old, d.in())), "lead"), "... not a word");
    sg::Command c;
    c.id = 5;
    c.actor = {1, 1, sg::Role::dsp};
    c.body = both;
    sg::Command read;
    error = sg::command_from(sg::command_value(c, d.in()), d.in(), read);
    const auto* body = std::get_if<sg::SetRoute>(&read.body);
    check(error.empty() && body && body->from == both.from, "the command reads back: " + error);
    c.body = d.way("М10-20П");
    check(!has(sg::canonical_text(sg::command_value(c, d.in())), "from"), "a command with no track has no word of it");
    same_text(sg::describe(d.way("М10-20П", "3П"), d.in(), d.st()), "Маневровый маршрут М10 → 20П с пути 3", "the command in words");

    // The queue (the server's own command waits): the track is kept till its turn.
    Rig q(yard(), "Парк");
    q.stand("2001", {"2П"});
    q.stand("2002", {"14СП"});
    auto ask = q.way("М10-20П", "2П");
    const auto r = q.give(ask, {0, 0, sg::Role::server});
    check(r.outcome == sg::Outcome::queued, "it waits: " + q.words(r.reasons));
    check(!q.held("6"), "waiting it holds nothing");
    q.off("2002");
    q.run(80);
    check(q.open("М10") && q.held("6") && q.from("М10")->from == ask.from, "its turn: with the track it was asked for: " + q.why("М10"));
}

// --- A train's exit

// A train run from its track over the way to the signal and the routes past it, two sections at a time, and on.
void drive(Rig& d, const std::vector<sg::SectionId>& over, const std::size_t signal_after, const std::string& name, const std::string& what) {
    for (std::size_t i = 0; i < over.size(); ++i) {
        auto edges = d.in().at(over[i]).edges;
        if (i > 0) edges.insert(edges.end(), d.in().at(over[i - 1]).edges.begin(), d.in().at(over[i - 1]).edges.end());
        d.put("2001", edges);
        check(d.open(name) == (i <= signal_after), what + ": the signal closes at the train's head, place " + std::to_string(i) + ": " + d.why(name));
    }
}

void trains() {
    const auto infra = station();
    const auto& in = *infra;
    const auto mast = in.signal("О:Н123");
    std::string exit;
    for (const auto& r : in.routes)
        if (r.kind == sg::RouteKind::train && r.start == mast) exit = r.key.substr(r.key.find(':') + 1);
    check(!exit.empty(), "a departure from Н123 is there");
    const auto* const g = in.group_of(mast);
    if (exit.empty() || !g || g->ways.size() != 3) return;
    const auto own = in.at(in.route("О:" + exit)).sections;
    const auto out = in.at(in.signal("О:Ч")).behind; // the stretch's first section
    const auto places = [&](const sg::GroupSignal::Way& way) {
        std::vector<sg::SectionId> all{way.track};
        all.insert(all.end(), way.sections.begin(), way.sections.end());
        all.insert(all.end(), own.begin(), own.end());
        all.push_back(out);
        return all;
    };
    const auto lying = [&](const Rig& d, const sg::GroupSignal::Way& way) {
        return std::all_of(way.switches.begin(), way.switches.end(), [&](const sg::SwitchSetting& w) {
            const auto& now = d.st().switches[ix(w.sw)];
            return now.position == (w.minus ? sg::Position::minus : sg::Position::plus) && (w.flank || now.locked_by != sg::RouteInstanceId::none);
        });
    };
    {
        Rig d(infra, "О");
        for (const auto& way : g->ways) {
            const auto& track = in.at(way.track);
            d.put("2001", track.edges);
            check(way.train, "track " + track.name + " is for trains");
            const auto r = d.give(d.way(exit, track.name));
            check(r.outcome == sg::Outcome::done, "a departure from track " + track.name + ": " + d.words(r.reasons));
            d.run(80);
            check(d.open("Н123") && lying(d, way), "... opens, its switches lie and are locked: " + d.why("Н123"));
            const auto all = places(way);
            drive(d, all, way.sections.size(), "Н123", "from track " + track.name);
            d.put("2001", in.at(out).edges);
            d.run(5);
            check(!d.from("Н123") && std::all_of(all.begin(), all.end(), [&](const sg::SectionId s) { return d.st().sections[ix(s)].locked_by == sg::RouteInstanceId::none; }),
                  "... all of it is let go behind it");
            d.off("2001");
            d.run(5);
        }
    }
    // Auto working goes on from the same track.
    {
        Rig d(infra, "О");
        const auto& first = g->ways.front();
        auto ask = d.way(exit, in.at(first.track).name);
        ask.auto_working = true;
        d.put("2001", in.at(first.track).edges);
        check(d.give(ask).outcome == sg::Outcome::done, "auto working from a track");
        d.run(80);
        drive(d, places(first), first.sections.size(), "Н123", "auto working");
        d.put("2001", in.at(out).edges);
        d.run(5);
        d.off("2001"); // gone from the first block section
        d.run(100);
        const auto* again = d.from("Н123");
        check(again && again->auto_working && again->from == ask.from, "auto working: the next one is from the same track: " + d.why("Н123"));
        check(d.open("Н123") && lying(d, first), "... and opens");
    }
    // A compound route takes the track for its first one.
    {
        Rig d(station(true), "О");
        const auto& yard_in = d.in();
        const auto id = d.signal("Н123");
        const auto* const group = yard_in.group_of(id);
        check(group && group->ways.size() == 3, "a route signal is a group one too");
        if (!group) return;
        d.world.set_compound(yard_in.station("О"), true);
        d.run(1);
        const auto& way = group->ways.back();
        sg::SetRoute ask;
        ask.start = id;
        ask.kind = sg::RouteKind::train;
        ask.compound = true;
        ask.from = way.track;
        for (const auto& r : yard_in.routes)
            if (r.start == d.signal("Н10")) ask.end = sg::end_of(r);
        d.put("2001", yard_in.at(way.track).edges);
        const auto p = d.world.preview(ask);
        const auto r = d.give(ask);
        check(p.reasons.empty() && r.outcome == sg::Outcome::done, "a compound route from a track: " + d.words(r.reasons));
        d.run(100);
        const auto* first = d.from("Н123");
        const auto* second = d.from("Н10");
        check(first && second && first->from == way.track && second->from == sg::SectionId::none, "its first route has the track, the second one none");
        check(d.open("Н123") && d.open("Н10") && lying(d, way), "both open: " + d.why("Н123"));
        sg::Command c;
        c.id = 5;
        c.actor = {1, 1, sg::Role::dsp};
        c.body = ask;
        sg::Command read;
        const auto error = sg::command_from(sg::command_value(c, yard_in), yard_in, read);
        const auto* body = std::get_if<sg::SetRoute>(&read.body);
        check(error.empty() && body && body->from == ask.from && body->compound, "the command reads back: " + error);
    }
}

#ifdef OPENRTS_WITH_ROUTES

// --- The installed route: every way of the masts its file names, with the train run over it.

void installed(const char* root, const std::string& name) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/" + name);
    std::string error;
    const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    if (!network) {
        std::printf("%s: %s\n", name.c_str(), error.c_str());
        return;
    }
    auto file = sg::load_route_corrections(vfs, name);
    // The pack of corrections may not lie beside the test.
    if (file.group_signals.empty()) file.group_signals["Успенская"] = {{"М32", {}}, {"М34", {}}, {"М38", {}}, {"МГ1", {}}, {"МГ2", {}}};
    const auto lamps = formats::load_signal_config(vfs, *route);
    const auto line = sg::build_route_line(*network, formats::load_route_database(vfs, *route), {}, {}, lamps.ok() ? &lamps : nullptr, nullptr, nullptr, 0.0f, file).line;
    check(line != nullptr, name + ": the line builds");
    if (!line) return;
    const auto& in = *line->infra;
    std::string all;
    for (const auto& g : in.groups) all += (all.empty() ? "" : "; ") + in.at(g.signal).name + ": " + [&] {
        std::string t;
        for (const auto& w : g.ways) t += (t.empty() ? "" : " ") + in.at(w.track).track;
        return t;
    }();
    same_text(all, "М34: 37 38 39; М32: 34 35 36 37; М38: 28 29 30 31 32 33; МГ1: 34 35 36 37 38 39; МГ2: 28 29 30 31 32 33", name + ": the group signals of the hump yard");
    check(!in.group_of(in.signal("Успенская:М36")), "М36 is an ordinary one");
    {
        // The map author's own file: one switched off, one with two tracks, one as openRTS has it; one that cannot be.
        const auto database = formats::load_route_database(vfs, *route);
        sg::SignalPlaces places;
        for (const auto& s : sg::route_track(*network, database).signals)
            for (const auto item : s.items) places.emplace(item, sg::SignalKey{1, 2, s.items.front()});
        const auto key = [&](const char* signal) { return places.at(line->binding.signal_items[ix(in.signal(std::string("Успенская:") + signal))].front()); };
        sg::AuthorEdits edits;
        sg::set_group(edits, key("М32"), sg::AuthorEdits::Group{false, {}});
        sg::set_group(edits, key("М38"), sg::AuthorEdits::Group{true, {"28", "33"}});
        sg::set_group(edits, key("МГ2"), sg::AuthorEdits::Group{});
        sg::set_group(edits, key("М36"), sg::AuthorEdits::Group{});
        const auto edited = sg::build_route_line(*network, database, {}, {}, lamps.ok() ? &lamps : nullptr, nullptr, nullptr, 0.0f, file, {.author = &edits, .places = &places, .draw = false}).line;
        check(edited != nullptr, name + ": the line builds with the author's word");
        if (edited) {
            const auto count = [&](const char* signal) {
                const auto* g = edited->infra->group_of(edited->infra->signal(std::string("Успенская:") + signal));
                return g ? g->ways.size() : std::size_t{0};
            };
            check(count("М32") == 0 && count("М34") == 3 && count("М38") == 2 && count("МГ2") == 6 && count("М36") == 0, "... as he says");
            check(edited->author.groups_gone == std::vector{key("М36")} && sg::author_notes(*edited).size() == 1, "... what cannot be is told");
            const auto list = sg::hand_edits(edited.get(), edits);
            check(list.size() == 4 && std::count_if(list.begin(), list.end(), [](const sg::HandEdit& e) { return e.taken; }) == 3, "... and in his list of edits");
            for (const auto& e : list) check(!e.text.empty() && sg::drop_edit(edits, e), "taken back: " + e.name + ": " + e.text);
            check(edits.empty(), "nothing is left of them");
            const auto nature = sg::signal_nature(*edited, key("М38"));
            check(nature && nature->group == std::vector<std::string>{"28", "33"} && nature->group_found.size() == 6, "what the editor shows of М38");
        }
    }
    std::size_t went = 0, no_lead = 0;
    for (const auto& g : in.groups)
        for (const auto& way : g.ways) {
            const auto routes = in.routes_from(g.signal);
            for (const auto id : routes) {
                const auto& r = in.at(id);
                const auto text = r.name + " с пути " + in.at(way.track).track;
                if (!in.lead_of(id, way.track)) {
                    ++no_lead;
                    std::printf("%s: no way of its own\n", text.c_str());
                    continue;
                }
                Rig d(line->infra, "Успенская");
                d.explained = false; // a big station: the explanations at the turns only
                d.put("2001", in.at(way.track).edges);
                sg::SetRoute ask;
                ask.route = id;
                ask.start = r.start;
                ask.end = sg::end_of(r);
                ask.kind = r.kind;
                ask.from = way.track;
                const auto reply = d.give(ask);
                check(reply.outcome == sg::Outcome::done, text + ": " + d.words(reply.reasons));
                if (reply.outcome != sg::Outcome::done) continue;
                d.run(150);
                const auto opened = [&] {
                    const auto* inst = d.st().from_signal(in, g.signal);
                    return inst && inst->signal_open;
                };
                check(opened(), text + " opens: " + sg::explain_text(d.world.explain(g.signal)));
                tests::why_holds(d.world, d.watch, text);
                for (const auto& w : way.switches)
                    check(d.st().switches[ix(w.sw)].position == (w.minus ? sg::Position::minus : sg::Position::plus) &&
                              (w.flank || d.st().switches[ix(w.sw)].locked_by != sg::RouteInstanceId::none),
                          text + ": switch " + in.at(w.sw).number);
                std::vector<sg::SectionId> over{way.track};
                over.insert(over.end(), way.sections.begin(), way.sections.end());
                const auto before = over.size();
                over.insert(over.end(), r.sections.begin(), r.sections.end());
                if (r.destination != sg::SectionId::none && std::find(over.begin(), over.end(), r.destination) == over.end()) over.push_back(r.destination);
                for (std::size_t i = 1; i < over.size(); ++i) {
                    auto edges = in.at(over[i]).edges;
                    edges.insert(edges.end(), in.at(over[i - 1]).edges.begin(), in.at(over[i - 1]).edges.end());
                    d.put("2001", edges);
                    if (i < before) check(opened(), text + ": open while its train is on the way, place " + std::to_string(i) + ": " + sg::explain_text(d.world.explain(g.signal)));
                    if (i == before + 1) check(!opened(), text + ": closed once the tail is past the signal");
                    tests::why_holds(d.world, d.watch, text);
                }
                d.put("2001", in.at(over.back()).edges);
                d.run(5);
                for (const auto sec : way.sections) check(d.st().sections[ix(sec)].locked_by == sg::RouteInstanceId::none, text + ": " + in.at(sec).name + " is let go");
                ++went;
            }
        }
    std::printf("%s: %zu routes with a track picked, their trains run over them; with no way of its own %zu\n", name.c_str(), went, no_lead);
    check(went > 0, "routes from the group signals");
}

#endif

} // namespace

int main(int argc, char** argv) {
    ui::set_ui_language(ui::UiLanguage::russian);
    found();
    named();
    meant();
    leaving();
    others();
    orders();
    further();
    trains();
#ifdef OPENRTS_WITH_ROUTES
    if (argc > 1) installed(argv[1], "Uspensk_RTS");
#else
    (void)argc;
    (void)argv;
#endif
    if (failures == 0) std::printf("group signals: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
