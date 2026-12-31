// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The signalling as a map's author has it (signalling/author.hpp, signal_trial.hpp, signalling_file.hpp): his edits
// written into signalling.json5 beside what else the file holds, their part in the line, the questions put to him and
// what the answers do, a signal tried out with so many blocks free past it. On a line made by hand.
//
// With a game folder (argv[1]) and routes: each built, a signal's purpose changed, built again with the diagrams drawn
// before: the same line as one built from nothing, one station alone to be drawn again; how long both take.
//
//   openrts_signalling_author_test [<game> [route…]]

#include <openrts/assets/route_content.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/signalling/author.hpp>
#include <openrts/signalling/case_file.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/signal_trial.hpp>
#include <openrts/simulation/track_network.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "signalling_hand_line.hpp"

namespace {

using namespace openrts;
using namespace openrts::tests;
namespace sg = openrts::signalling;
using sg::ix;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

double since(const std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

// ---------------------------------------------------------------- the file

void edits_in_the_file() {
    sg::AuthorEdits edits;
    const sg::SignalKey key{-4539, 14592, 10957}, other{1, 2, 0x40000007u};
    check(key.text() == "-4539,14592#10957" && sg::parse_signal_key(key.text()) == key && !sg::parse_signal_key("1,2") && !sg::parse_signal_key("1,2#x"), "a signal's key as a text and back");
    edits.signals[key] = {{sg::SignalKind::shunt}, {sg::SignalKind::exit}};
    edits.signals[other] = {{}, {}};
    edits.stretches["А — Б"] = {sg::AuthorEdits::Block{sg::BlockType::pab, sg::BlockType::ab3}, sg::AuthorEdits::OneWay{true, false}};
    edits.hidden_doubts = {"А:no_entry_signal"};
    using What = sg::AuthorRules::When::What;
    edits.routes["А:Н-3П"] = {.speed = sg::AuthorEdits::Speed{25, 40}, .add = {{"7", false}, {"Б:9", true}}, .remove = {{"11", false}}};
    edits.routes["А:Ч-IП в2"] = {.way = "1+ 3-", .enabled = sg::AuthorEdits::OneWay{false, true}, .speed = sg::AuthorEdits::Speed{60, std::nullopt}};
    edits.tracks["А"]["3"] = {.coded = sg::AuthorEdits::OneWay{true, false}, .use = std::uint8_t{sg::AuthorRules::freight | sg::AuthorRules::suburban}};
    edits.tracks["Б"]["II"] = {.use = std::uint8_t{sg::AuthorRules::passenger}};
    edits.bans = {{.signal = "А:Н", .when = {{.what = What::occupied, .object = "А:3П"}, {.what = What::position, .object = "А:7", .minus = true}}, .text = "На 3 пути «грузят»"},
                  {.route = "А:Ч-IП в2", .way = "1+ 3-", .when = {{.what = What::route_set, .object = "А:Н-3П"}, {.what = What::direction, .object = "А — Б:I", .toward = "Б"}}, .text = "\"Ждём\""}};
    const auto fresh = sg::write_author_edits("", edits);
    std::vector<std::string> errors;
    const auto read = fresh ? sg::parse_signalling_file(*fresh, errors) : std::nullopt;
    check(read && errors.empty() && read->edits == edits && read->notes.empty() && read->zones.empty(), "a new file holds the edits, and nothing in it is passed over" + (fresh ? "\n" + *fresh : ""));

    // A file with other things in it, a comment, the sections of later: they stay, letter for letter.
    const std::string before = "// mine\n{\n  format: \"openrts.signalling\", version: 1, profile: \"cis\",\n"
                               "  zones: [{ name: \"З\", stations: [\"А\"] }], // the trial\n"
                               "  coding: { side_tracks: true }, // the yard\n"
                               "  routes: { \"А:Н-3П\": { speed: { set: 40, was: null } }, \"А:Н-IП\": { enabled: false } },\n"
                               "  stations: { \"А\": { esr: \"524001\", tracks: { \"3\": { coded: true }, \"5\": { coded: false } } } },\n"
                               "  bans: [ { signal: \"А:Ч\", if: [ { section: \"А:3П\" } ], text: \"old\" } ],\n"
                               "  signals: {\n    // by the depot\n    \"-4539,14592#10957\": { functions: { set: [\"exit\", \"shunting\"], was: [\"exit\"] } },\n    \"5,6#7\": { functions: { set: [\"block\"], was: null } },\n  },\n"
                               "  stretches: { \"Б — В\": { block: \"pab\" } },\n}\n";
    const auto now = sg::write_author_edits(before, edits);
    const auto again = now ? sg::parse_signalling_file(*now, errors) : std::nullopt;
    check(again && again->edits == edits && again->zones.size() == 1, "the edits written over others' are the file's" + (now ? "\n" + *now : ""));
    for (const auto* kept : {"// mine", "// the trial", "// by the depot", "// the yard", "esr: \"524001\""}) check(now && now->find(kept) != std::string::npos, std::string("kept: ") + kept);
    check(now && now->find("5,6#7") == std::string::npos && now->find("Б — В") == std::string::npos && now->find("А:Н-IП") == std::string::npos && now->find("old") == std::string::npos && now->find("\"5\":") == std::string::npos, "an edit that is no more is not in the file");
    check(now && sg::write_author_edits(*now, edits) == *now, "written again, nothing changes");
    const auto none = now ? sg::write_author_edits(*now, {}) : std::nullopt;
    check(none && none->find("signals") == std::string::npos && none->find("stretches") == std::string::npos && none->find("hidden_doubts") == std::string::npos && none->find("routes") == std::string::npos && none->find("bans") == std::string::npos && none->find("tracks: {") == std::string::npos &&
              none->find("esr: \"524001\"") != std::string::npos && none->find("// the trial") != std::string::npos,
          "with no edits their sections go");
    check(!sg::write_author_edits("{ format: \"other\" }", edits), "another program's file is not written over");
    // A plain value of a stretch, as the plan's example has it.
    const auto plain = sg::parse_signalling_file("{ format: \"openrts.signalling\", version: 1, profile: \"cis\", stretches: { \"А — Б\": { block: \"pab\", one_way: true } } }", errors);
    check(plain && plain->edits.stretches.at("А — Б").block->set == sg::BlockType::pab && !plain->edits.stretches.at("А — Б").block->was && plain->edits.stretches.at("А — Б").one_way->set, "a stretch's value alone");
}

// ---------------------------------------------------------------- a line by hand

std::shared_ptr<sg::RouteLine> line_of(const Maker& m, const sg::AuthorEdits& edits = {}, const bool four_aspects = false) {
    auto line = std::make_shared<sg::RouteLine>();
    line->track = m.t;
    line->stations = m.rs;
    line->author.signals.resize(line->track.signals.size());
    for (std::size_t i = 0; i < line->track.signals.size(); ++i) line->author.signals[i].key = sg::SignalKey{0, 0, static_cast<std::uint32_t>(i)};
    sg::RouteBuildOptions options;
    options.author_stretches = &edits.stretches;
    options.four_aspects = four_aspects;
    auto built = sg::build_route(line->track, line->stations, {}, options);
    check(built.ok(), "the line builds: " + built.error);
    line->infra = std::move(built.infra);
    line->binding = std::move(built.binding);
    line->report = std::move(built.report);
    return line;
}

std::size_t count(const std::vector<sg::Question>& list, const sg::Question::Kind kind) {
    return static_cast<std::size_t>(std::count_if(list.begin(), list.end(), [&](const sg::Question& q) { return q.kind == kind; }));
}
const sg::Question* first(const std::vector<sg::Question>& list, const sg::Question::Kind kind) {
    const auto it = std::find_if(list.begin(), list.end(), [&](const sg::Question& q) { return q.kind == kind; });
    return it == list.end() ? nullptr : &*it;
}
std::string told(const std::vector<sg::Question>& list, const sg::RouteLine& line) {
    std::string out;
    for (const auto& q : list) out += "\n    " + q.place + ": " + sg::question_text(q, line) + " [" + (q.answers.empty() ? "" : sg::answer_text(q.answers.front())) + "] " + q.key;
    return out;
}

void questions() {
    using K = sg::Question::Kind;
    using A = sg::Answer::Kind;
    auto l = double_track(false);
    sg::AuthorEdits edits;
    {
        const auto line = line_of(l.m, edits);
        const auto asked = sg::questions(*line, edits);
        // The stretch А — Б has masts one way on each track; station Б is a stub of a line: its ends have no entry signals.
        check(count(asked, K::one_way) == 1 && count(asked, K::block_unknown) == 0 && count(asked, K::signal_unnamed) == 0 && count(asked, K::track_unnumbered) == 0, "a finished station has no questions of its signals and tracks" + told(asked, *line));
        const auto sum = sg::station_summaries(*line, asked);
        check(sum.size() == 2 && sum[0].name == "А" && sum[0].receptions > 0 && sum[0].departures > 0 && sum[0].routes() == line->infra->stations[0].routes.size(), "the station's routes are counted");
        const auto* q = first(asked, K::one_way);
        check(q && q->answers.size() == 2 && q->answers[0].kind == A::one_way && !q->answers[0].on && q->node != 0, "both ways is proposed, and the question has its place");
        if (q) {
            check(sg::take_answer(edits, *q, q->answers[1], *line) && edits.stretches.at("А — Б").one_way->set, "the answer is an edit");
            const auto now = line_of(l.m, edits);
            const auto ab = now->infra->stretch("А — Б");
            check(now->infra->at(ab).tracks[0].one_way && now->infra->at(ab).tracks[1].one_way && count(sg::questions(*now, edits), K::one_way) == 0, "the stretch runs one way now, and nobody asks again");
            check(now->infra->hash != line->infra->hash, "it is another line");
        }
    }
    {
        // A block named by hand, over what the masts say; then the masts say otherwise.
        const auto line = line_of(l.m, edits);
        const auto ab = line->infra->stretch("А — Б");
        sg::set_block(edits, *line, ab, sg::BlockType::pab);
        sg::set_one_way(edits, *line, ab, std::nullopt);
        check(edits.stretches.at("А — Б").block == sg::AuthorEdits::Block{sg::BlockType::pab, sg::BlockType::ab3} && !edits.stretches.at("А — Б").one_way, "beside the block set by hand stands the masts'");
        const auto now = line_of(l.m, edits);
        check(now->infra->at(ab).tracks[0].semi_automatic && now->report.stretch_natures[ix(ab)].block_now() == sg::BlockType::pab, "the block set by hand counts");
        auto changed = edits;
        changed.stretches.at("А — Б").block->was = sg::BlockType::also;
        const auto conflict = line_of(l.m, changed);
        const auto asked = sg::questions(*conflict, changed);
        const auto* q = first(asked, K::block_conflict);
        check(q && !conflict->infra->at(ab).tracks[0].semi_automatic, "made over another block, it is not taken and is asked of" + told(asked, *conflict));
        if (q) {
            auto keep = changed, drop = changed;
            check(sg::take_answer(keep, *q, q->answers[0], *conflict) && keep.stretches.at("А — Б").block == edits.stretches.at("А — Б").block, "kept: the same edit over what is found now");
            check(sg::take_answer(drop, *q, q->answers[1], *conflict) && drop.stretches.empty(), "given up: no edit");
        }
        changed = {};
        changed.stretches["А — Ц"].one_way = sg::AuthorEdits::OneWay{true, false};
        const auto gone = line_of(l.m, changed);
        const auto asked_gone = sg::questions(*gone, changed);
        q = first(asked_gone, K::stretch_gone);
        check(q && sg::take_answer(changed, *q, q->answers[0], *gone) && changed.empty(), "a stretch that is no more: its edit goes");
    }
    {
        // The four-aspect block by its masts, by the author's word against them, and by his word alone.
        auto m = l.m;
        const auto four = [](const sg::RouteLine& line) { return std::pair{line.report.four_aspect, line.infra->four_aspect.size()}; };
        const auto plain = line_of(m, {}, true);
        const auto ab = plain->infra->stretch("А — Б");
        check(four(*plain) == std::pair{std::size_t{0}, std::size_t{0}} && plain->report.stretch_natures[ix(ab)].block == sg::BlockType::ab3, "masts of three aspects");
        for (auto& s : m.t.signals) s.yellow_green = s.name == "3" || s.name == "4"; // the stretch's, one a track
        const auto lit = line_of(m, {}, true);
        check(four(*lit) == std::pair{std::size_t{2}, std::size_t{2}} && lit->report.stretch_natures[ix(ab)].block == sg::BlockType::ab4, "masts that light a yellow and a green together make a four-aspect block");
        check(four(*line_of(m)).second == 0, "its lights stay off till asked for");
        sg::AuthorEdits said;
        sg::set_block(said, *lit, ab, sg::BlockType::ab3);
        check(said.stretches.at("А — Б").block == sg::AuthorEdits::Block{sg::BlockType::ab3, sg::BlockType::ab4}, "beside the author's three aspects stands what the masts say");
        check(four(*line_of(m, said, true)) == std::pair{std::size_t{0}, std::size_t{0}}, "and his word counts");
        // One such mast of four is too few by itself.
        const auto out = std::find_if(m.t.signals.begin(), m.t.signals.end(), [](const auto& s) { return s.name == "3"; })->piece;
        m.signal(out, 1800, +1, "5", sg::SignalFunction::block);
        m.signal(out, 2300, +1, "7", sg::SignalFunction::block);
        m.signal(out, 2800, +1, "9", sg::SignalFunction::block);
        for (auto& s : m.t.signals) s.yellow_green = s.name == "3";
        const auto few = line_of(m, {}, true);
        check(four(*few) == std::pair{std::size_t{0}, std::size_t{0}} && few->report.stretch_natures[ix(ab)].block == sg::BlockType::ab3, "one such mast of four does not");
        said = {};
        sg::set_block(said, *few, ab, sg::BlockType::ab4);
        check(four(*line_of(m, said, true)).second == 1, "named by hand: the mast that can light them does");
    }
    {
        // A mast without a letter, one whose letter says nothing, one that leads nowhere, a track with no label.
        auto m = l.m;
        auto& signals = m.t.signals;
        const auto at = [&](const std::string& name) { return static_cast<std::size_t>(std::find_if(signals.begin(), signals.end(), [&](const auto& s) { return s.name == name; }) - signals.begin()); };
        const auto h3 = at("Н3"), ch3 = at("Ч3");
        signals[h3].name.clear();
        signals[ch3].function = sg::SignalFunction::other;
        auto& tracks = m.rs.stations[0].tracks;
        std::erase_if(tracks, [](const sg::StationTrack& t) { return t.number == "II"; });
        const auto line = line_of(m);
        sg::AuthorEdits none;
        const auto asked = sg::questions(*line, none);
        const auto* q = first(asked, K::signal_unnamed);
        check(q && q->place == "А" && q->answers.size() == 2 && q->answers[0].kind == A::letter && q->answers[0].text == "Н3", "a mast with no letter behind track 3: «Н3» is proposed" + told(asked, *line));
        check(q && !sg::take_answer(none, *q, q->answers[0], *line) && none.empty(), "a letter is the map's own, no edit");
        q = first(asked, K::signal_unknown);
        check(q && q->name == "Ч3" && q->answers.size() == 6, "a letter that says nothing: every purpose is offered");
        if (q) {
            check(sg::take_answer(none, *q, q->answers[1], *line) && none.signals.at(*q->object) == sg::AuthorEdits::Functions{{sg::SignalKind::exit}, {}}, "a purpose chosen is an edit over nothing");
        }
        q = first(asked, K::signal_nowhere);
        check(q && q->place == "Б" && q->name == "НД" && q->answers.size() == 3 && q->answers[0].function == sg::SignalKind::shunt && !q->answers[1].function, "a signal with no route from it");
        q = first(asked, K::track_unnumbered);
        check(q && q->answers[0].kind == A::number && q->answers[0].text == "2" && q->length > 1000.0, "track II with no label: «2» is proposed" + told(asked, *line));
        // Not asked again.
        if (q) {
            sg::AuthorEdits quiet;
            check(sg::take_answer(quiet, *q, q->answers.back(), *line) && quiet.hidden_doubts == std::vector{q->key}, "«does not matter» is written down");
            std::size_t hidden = 0;
            check(sg::questions(*line, quiet, &hidden).size() == asked.size() - 1 && hidden == 1, "and not asked again");
        }
    }
}

// ---------------------------------------------------------------- a signal tried out

void trial() {
    const auto l = double_track(true);
    const std::shared_ptr<const sg::RouteLine> line = line_of(l.m);
    const auto& in = *line->infra;
    sg::SignalTrial t(line);
    const auto shown = [&](const char* signal) { return t.world()->state().signals[ix(in.signal(signal))].shown; };
    const auto text = [&](const char* signal) { return sg::aspect_text(shown(signal)); };
    const auto entry = in.signal("А:Н");
    t.look(entry);
    check(t.world() && shown("А:Н") == sg::Aspect::red && t.error().empty(), "a signal with no route is red");
    const auto ends = t.ends(entry);
    check(ends.size() >= 2 && std::all_of(ends.begin(), ends.end(), [](const auto& e) { return e.kind == sg::RouteKind::train; }), "where a route leads from Н");
    // By a click on track I.
    const auto route = t.route_to(entry, in.at(in.section("А:IП")).edges.front());
    check(route != sg::RouteId::none && in.at(route).destination == in.section("А:IП"), "a click on track I: the route onto it");
    check(t.set(route) && t.most_ahead() == 3, "it is set, three blocks can be free past it: " + t.error() + " " + std::to_string(t.most_ahead()));
    const auto at = [&](const int blocks) {
        t.set_ahead(blocks);
        return shown("А:Н");
    };
    check(at(0) == sg::Aspect::red, "the track taken: red, " + text("А:Н"));
    check(!t.why(entry).empty(), "why it is red is said");
    check(at(1) == sg::Aspect::yellow, "the next signal closed: yellow, " + text("А:Н"));
    check(at(2) == sg::Aspect::green && shown("А:НI") == sg::Aspect::yellow, "two free: green, the exit signal yellow, " + text("А:Н") + ", " + text("А:НI"));
    check(at(3) == sg::Aspect::green && shown("А:НI") == sg::Aspect::green, "three free: green and green, " + text("А:НI"));
    // Onto track 3, over a diverging switch.
    const auto side = t.route_to(entry, in.at(in.section("А:3П")).edges.front());
    check(t.set(side) && at(1) == sg::Aspect::two_yellow, "onto a side track: two yellows, " + text("А:Н"));
    // Out of the station, and a shunting signal.
    const auto exit = in.signal("А:НI");
    const auto out = t.ends(exit);
    std::string blocks;
    if (!out.empty() && t.set(out.front().route))
        for (int k = 0; k <= 3; ++k) {
            t.set_ahead(k);
            blocks += text("А:НI") + " ";
        }
    std::string where;
    for (const auto& e : out) where += " " + e.name;
    check(blocks == sg::aspect_text(sg::Aspect::red) + " " + sg::aspect_text(sg::Aspect::yellow) + " " + sg::aspect_text(sg::Aspect::green) + " " + sg::aspect_text(sg::Aspect::green) + " ", "a departure by the blocks past it:" + where + ": " + blocks + t.error() + " " + t.why(exit));
    const auto shunt = in.signal("А:М1");
    const auto moves = t.ends(shunt);
    check(!moves.empty() && moves.front().kind == sg::RouteKind::shunting && t.set(moves.front().route) && shown("А:М1") == sg::Aspect::white && t.most_ahead() == 0, "a shunting route: white, and nothing to count ahead: " + t.error());
    // A block signal by itself.
    t.look(in.stretches[ix(in.stretch("А — Б"))].tracks[0].signals.front());
    t.clear();
    check(!t.world() && t.start() == sg::SignalId::none, "put away");
}

// ---------------------------------------------------------------- the installed routes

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
    const auto crossings = assets::level_crossing_objects(vfs, *route, network->database());
    const auto corrections = sg::load_route_corrections(vfs, name);
    // Every item's signal under a key of its own: what the world's files would say.
    sg::SignalPlaces places;
    for (const auto& s : sg::route_track(*network, database).signals)
        for (const auto item : s.items) places.emplace(item, sg::SignalKey{1, 2, s.items.front()});
    using Drawn = std::map<std::string, std::shared_ptr<const sg::RouteLine::Diagram>>;
    const auto build = [&](const sg::AuthorEdits& edits, const Drawn* drawn, const bool draw) {
        return sg::build_route_line(*network, database, {}, {}, lamps.ok() ? &lamps : nullptr, nullptr, &crossings, 0.0f, corrections, {.author = &edits, .places = &places, .drawn = drawn, .draw = draw}).line;
    };
    const auto timed = [&](double& ms, const sg::AuthorEdits& edits, const Drawn* drawn, const bool draw) {
        const auto t = std::chrono::steady_clock::now();
        auto line = build(edits, drawn, draw);
        ms = since(t);
        return line;
    };
    double plain_ms = 0.0, whole_ms = 0.0, part_ms = 0.0, back_ms = 0.0, fresh_ms = 0.0;
    const auto plain = timed(plain_ms, {}, nullptr, false);
    const auto whole = timed(whole_ms, {}, nullptr, true);
    check(plain && whole, name + ": the line builds");
    if (!plain || !whole) return;
    const auto& in = *whole->infra;
    // Not drawn: the switches have other names, the routes are the same.
    {
        const auto keys = [](const sg::Infrastructure& of) {
            std::set<std::string> out;
            for (const auto& r : of.routes) out.insert(r.key);
            return out;
        };
        const auto a = keys(*plain->infra), b = keys(in);
        // A shunting route onto a switch's section is named by the switch, and its number is the diagram's.
        const auto named = [](const std::set<std::string>& of) { return std::count_if(of.begin(), of.end(), [](const std::string& key) { return key.find("СП") == std::string::npos; }); };
        check(plain->infra->routes.size() == in.routes.size() && a.size() == b.size() && named(a) == named(b), name + ": the same routes with no diagram drawn");
    }
    const auto t = std::chrono::steady_clock::now();
    const auto asked = sg::questions(*whole, {});
    const double asked_ms = since(t);
    std::map<std::string, std::size_t> kinds;
    for (const auto& q : asked) ++kinds[sg::question_word(q.kind)];
    std::string by_kind;
    for (const auto& [word, n] : kinds) by_kind += " " + word + " " + std::to_string(n);
    std::set<std::string> unique;
    for (const auto& q : asked) unique.insert(q.key);
    check(unique.size() == asked.size(), name + ": every question has its own key");
    check(std::all_of(asked.begin(), asked.end(), [&](const sg::Question& q) { return !q.answers.empty() && !q.place.empty() && !sg::question_text(q, *whole).empty(); }), name + ": every question has a place, words and an answer");
    // The station with the most routes, and an exit signal of it made a shunting one.
    std::size_t biggest = 0;
    for (std::size_t i = 0; i < in.stations.size(); ++i)
        if (in.stations[i].routes.size() > in.stations[biggest].routes.size()) biggest = i;
    sg::AuthorEdits edits;
    for (const auto id : in.stations[biggest].signals) {
        if (in.at(id).kind != sg::SignalKind::exit) continue;
        const auto items = whole->binding.signal_items[ix(id)];
        const auto key = items.empty() ? places.end() : places.find(items.front());
        if (key == places.end()) continue;
        const auto nature = sg::signal_nature(*whole, key->second);
        check(nature && nature->id == id && nature->derived == sg::SignalKind::exit && !nature->by_hand, name + ": what the signal is: " + in.at(id).key);
        sg::set_function(edits, key->second, sg::SignalKind::exit, std::vector{sg::SignalKind::shunt});
        break;
    }
    check(!edits.empty(), name + ": an exit signal to change");
    Drawn drawn;
    for (std::size_t i = 0; i < whole->diagrams.size(); ++i)
        if (whole->diagrams[i].made) drawn[whole->stations.stations[i].key] = std::make_shared<const sg::RouteLine::Diagram>(whole->diagrams[i]);
    const auto part = timed(part_ms, edits, &drawn, false);
    const auto back = timed(back_ms, {}, &drawn, false);
    const auto fresh = timed(fresh_ms, edits, nullptr, true);
    check(part && back && fresh, name + ": built again");
    if (!part || !back || !fresh) return;
    check(back->infra->hash == in.hash, name + ": the edit taken off, the line is as it was, every diagram the same");
    std::size_t again = 0;
    for (std::size_t i = 0; i < part->reused.size(); ++i) again += whole->diagrams[i].made && !part->reused[i] ? 1 : 0;
    check(again == 1, name + ": stations to be drawn again: " + std::to_string(again));
    for (std::size_t i = 0; i < part->reused.size(); ++i)
        if (whole->diagrams[i].made && !part->reused[i]) {
            const auto t1 = std::chrono::steady_clock::now();
            drawn[part->stations.stations[i].key] = std::make_shared<const sg::RouteLine::Diagram>(sg::draw_station(*part, i));
            std::cout << name << ": " << part->stations.stations[i].name << " drawn in " << since(t1) << " ms";
            // And given up while it is drawn: it ends soon after.
            std::atomic<bool> cancel{false};
            auto given_up = std::async(std::launch::async, [&] { return sg::draw_station(*part, i, {}, &cancel).made; });
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            cancel = true;
            const auto t2 = std::chrono::steady_clock::now();
            check(!given_up.get(), name + ": a drawing given up is not made");
            std::cout << "; given up in " << since(t2) << " ms\n";
        }
    const auto same = build(edits, &drawn, false);
    check(same && same->infra->hash == fresh->infra->hash && same->infra->hash != in.hash, name + ": from the diagrams of before the same line comes as from nothing");
    std::cout << name << ": stations " << in.stations.size() << ", routes " << in.routes.size() << "; not drawn " << plain_ms << " ms (derive " << plain->derive_ms << ", build " << plain->build_ms << "), all drawn " << whole_ms << " ms, " << in.stations[biggest].name
              << " changed " << part_ms << " ms, back " << back_ms << " ms; questions " << asked.size() << " in " << asked_ms << " ms:" << by_kind << "\n";
}

} // namespace

int main(int argc, char** argv) {
    edits_in_the_file();
    questions();
    trial();
    for (int i = 2; i < argc; ++i) on_a_route(argv[1], argv[i]);
    if (argc == 2) on_a_route(argv[1], "Kuban_RTS");
    if (failures == 0) std::cout << "OK\n";
    return failures == 0 ? 0 : 1;
}
