// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// What a signal shows (signalling/data/cis/aspects.json5, signalling/rules/): the table against the code it was
// written from (signalling_aspects_before.hpp), which stays beside it until the two have been compared.
//
//   openrts_signalling_aspects_test                  the simulator's line and the recordings
//   openrts_signalling_aspects_test <game folder>    ... and every installed route
//   openrts_signalling_aspects_test --errors         what each of the wrong tables is told, in Russian

#include "signalling_aspects_before.hpp"

#include <openrts/assets/route_content.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/signalling/aspect_table.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/route_corrections.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/sim/line.hpp>
#include <openrts/signalling/sim/recording.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
namespace sim = openrts::signalling::sim;
using sg::ix;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    if (++failures <= 30) std::printf("FAIL: %s\n", what.c_str());
}

std::string read_file(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// --- The table

const sg::AspectTable& table() { return *sg::AspectTable::built_in(); }

// The code of the rails before the table: what the comparison with the route's own signals read off an aspect
// (server/src/signalling_compare.cpp of master f56a29fa).
sg::CabCode code_before(const sg::Aspect aspect) {
    using A = sg::Aspect;
    switch (aspect) {
    case A::off: return sg::CabCode::none;
    case A::yellow:
    case A::yellow_white:
    case A::two_yellow:
    case A::two_yellow_white:
    case A::two_yellow_flashing:
    case A::two_yellow_flashing_white:
    case A::three_yellow: return sg::CabCode::yellow;
    case A::yellow_flashing:
    case A::green:
    case A::yellow_green: // rules 28, as its green is
    case A::green_white: return sg::CabCode::green;
    default: return sg::CabCode::red_yellow;
    }
}

// The rules' names are written in journals and asked for by them: they last. A new rule is added here, none is
// taken out or renamed for the look of it.
const std::set<std::string>& lasting_names() {
    static const auto names = [] {
        std::set<std::string> out;
        for (const char* name : {"no_stretch", "no_border", "direction_changes", "against_direction", "occupied", "unknown", "lamp_out", "next_red_out", "next_closed", "next_reduced", "next_open",
                                 "line_end", "four_aspect.next_last"})
            out.insert(std::string("block.") + name);
        for (const char* name : {"depot.open", "depot.closed", "shunt.open", "shunt.closed", "exit.shunting", "route.shunting"}) out.insert(name);
        for (const char* signal : {"entry.", "exit.", "route."}) {
            for (const char* name : {"invitation", "closed", "part_of_track.next_closed", "part_of_track.track_end", "by_cab_signal_diverging.next_closed", "by_cab_signal_diverging.next_open",
                                     "by_cab_signal_diverging.line_end", "by_cab_signal.next_closed", "by_cab_signal.next_reduced", "by_cab_signal.next_open", "by_cab_signal.line_end",
                                     "from_side_track.next_closed", "from_side_track.next_reduced", "from_side_track.next_open", "from_side_track.line_end", "diverging.next_closed",
                                     "diverging.next_open", "diverging.track_end", "diverging.line_end", "straight.next_closed", "straight.next_reduced", "straight.next_open",
                                     "straight.track_end", "straight.line_end"})
                out.insert(std::string(signal) + name);
        }
        for (const char* name : {"red_out", "green_alone", "green_alone_and_white", "two_yellows", "two_yellows_flashing", "white_without_green", "yellow_with_white", "yellow_alone"})
            out.insert(std::string("mast.") + name);
        return out;
    }();
    return names;
}

// Which rules answered: the names, how often. What a check has gone through is seen by it.
struct Used {
    std::map<std::string, std::size_t> names;
    void add(const sg::Indication& i) {
        ++names[std::string(table().rule(i))];
        if (i.mast != sg::RuleId::none) ++names[std::string(table().mast(i))];
    }
};

// A line of two signals in that situation: the signal (0) and the next one (1).
struct Small {
    sg::Infrastructure in;
    sg::State st;

    explicit Small(const sg::Situation& s) {
        using sg::Fact;
        in.sections.resize(4); // before the signal, its block, the next one's block, nothing's
        in.signals.resize(4);  // ... and a block signal the other way of the wrong track, a closed one past the next
        in.stretches.resize(3); // the signal's, the departure's, the next one's
        in.stretches[0].tracks.resize(1);
        in.stretches[2].tracks.resize(1);
        in.stretches[1].tracks.resize(2);
        auto& own = in.signals[0];
        auto& next = in.signals[1];
        const auto part = static_cast<sg::SignalPart>(s[Fact::signal]);
        constexpr sg::SignalKind kinds[]{sg::SignalKind::entry, sg::SignalKind::exit, sg::SignalKind::route, sg::SignalKind::shunt, sg::SignalKind::block, sg::SignalKind::exit};
        own.kind = kinds[s[Fact::signal]];
        own.inward = part == sg::SignalPart::depot;
        own.behind = static_cast<sg::SectionId>(0);
        in.sections[0].track = s[Fact::side_track] ? "4А" : "IIА";
        own.lenses = "К";
        for (int i = 0; i < s[Fact::yellow]; ++i) own.lenses += "Ж";
        if (s[Fact::green]) own.lenses += "З";
        if (s[Fact::blue]) own.lenses = "С" + own.lenses;
        if (s[Fact::white]) own.lenses += "Б";
        if (part == sg::SignalPart::block) {
            own.stretch = s[Fact::border] == 2 ? sg::StretchId::none : static_cast<sg::StretchId>(0);
            own.through = s[Fact::border] == 1;
            own.block = {static_cast<sg::SectionId>(1)};
            own.block_next = s[Fact::next] ? static_cast<sg::SignalId>(1) : sg::SignalId::none;
        }
        in.signals[2].kind = sg::SignalKind::block;
        in.signals[2].dir = -1;
        in.stretches[1].tracks[1].signals = {static_cast<sg::SignalId>(2)};
        // The next one: a block signal where its red lamp is asked about, an entry signal else.
        next.kind = s[Fact::next_red_out] ? sg::SignalKind::block : sg::SignalKind::entry;
        next.stretch = static_cast<sg::StretchId>(2);
        next.block = {static_cast<sg::SectionId>(2)};
        in.routes.resize(3);
        in.routes[0].start = static_cast<sg::SignalId>(0);
        in.routes[1].start = static_cast<sg::SignalId>(1);
        in.routes[1].diverging = s[Fact::next_reduced] != 0;
        own.four_aspect = s[Fact::four_aspect] != 0;
        if (s[Fact::next_last]) next.block_next = in.routes[1].block_signal = static_cast<sg::SignalId>(3);
        else if (s[Fact::four_aspect]) in.routes[1].cls = sg::RouteClass::departure; // out of the line: nothing closed past it
        in.routes[2].kind = sg::RouteKind::shunting;
        in.routes[2].start = static_cast<sg::SignalId>(2);
        in.routes[2].next_signal = static_cast<sg::SignalId>(0);
        auto& r = in.routes[0];
        if (s[Fact::route] == 2) {
            r.cls = s[Fact::way] ? sg::RouteClass::departure : sg::RouteClass::reception;
            r.three_yellows = s[Fact::part] != 0;
            r.diverging = s[Fact::diverging] != 0;
            r.block_signal = s[Fact::next] ? static_cast<sg::SignalId>(1) : sg::SignalId::none;
            // Onto the wrong track with masts that way: not by the cab signal.
            r.wrong_track = s[Fact::way] != 0;
            r.stretch = static_cast<sg::StretchId>(1);
            r.stretch_track = 1;
            if (!s[Fact::cab]) in.signals[2].dir = +1;
        } else {
            r.kind = sg::RouteKind::shunting;
            r.cls = sg::RouteClass::shunting;
        }
        st = sg::initial_state(in);
        st.signals[0].fault = static_cast<sg::LampFault>(s[Fact::lamp_out]);
        if (s[Fact::next_red_out]) st.signals[1].fault = sg::LampFault::red;
        if (part == sg::SignalPart::block && s[Fact::border] != 2) {
            auto& t = st.stretches[0][0];
            if (s[Fact::direction] == 1) own.dir = -1;
            if (s[Fact::direction] == 2) t.changing_until = 7;
        }
        st.sections[1].occupancy = static_cast<sg::Occupancy>(s[Fact::block]);
        if (s[Fact::next] == 1) st.sections[2].occupancy = sg::Occupancy::occupied;
        if (s[Fact::next] == 2 && !s[Fact::next_red_out]) open(1);
        if (s[Fact::route] != 0) open(0);
        if (s[Fact::invitation]) {
            open(0);
            st.routes.back().signal_open = false;
            st.routes.back().lit = st.routes.back().invitation = true;
        }
        if (s[Fact::move]) {
            open(2);
            st.routes.back().opened = true;
        }
    }
    void open(const std::uint32_t route) {
        sg::RouteInstance i;
        i.id = static_cast<sg::RouteInstanceId>(st.routes.size() + 1);
        i.route = static_cast<sg::RouteId>(route);
        i.phase = sg::Phase::open;
        i.signal_open = true;
        st.routes.push_back(std::move(i));
    }
};

// The table against the code before it, on everything a signal can be in.
void situations() {
    std::size_t all = 0;
    Used used;
    sg::every_situation([&](const sg::Situation& s) {
        ++all;
        const auto text = sg::situation_text(s);
        const auto& i = table().indicate(s);
        check(i.rule != sg::RuleId::none, "no rule for " + text);
        check(table().reduces([&](const sg::Fact f) { return s[f]; }) == i.reduced, "the shorter tree says the same of the speed: " + text);
        check(i.code == code_before(i.aspect), "the code of the rails: " + text);
        used.add(i);
        const Small line(s);
        const auto seen = sg::situation(table(), line.in, line.st, static_cast<sg::SignalId>(0));
        if (seen.of != s.of) {
            check(false, "the small line is read back: " + text + " / " + sg::situation_text(seen));
            return;
        }
        const before::Signals old{line.in, line.st};
        auto was = old.aspect(static_cast<sg::SignalId>(0));
        // Rules 28's four-aspect block, which no mast is of unless it is turned on: two free blocks there were a green.
        if (s[sg::Fact::next_last] && table().rule(i) == "block.four_aspect.next_last") {
            check(was == sg::Aspect::green, "two free blocks were a green: " + text);
            was = sg::Aspect::yellow_green;
        }
        check(was == i.aspect, "a situation shows what it did: " + text + ": rule " + std::string(table().rule(i)) + ", mast " + std::string(table().mast(i)) + ", aspect " +
                                   std::to_string(static_cast<int>(i.aspect)) + ", before " + std::to_string(static_cast<int>(was)));
        check(old.reduced(static_cast<sg::SignalId>(0)) == i.reduced, "a situation asks for the speed it did: " + text);
        const auto now = sg::indication(table(), line.in, line.st, static_cast<sg::SignalId>(0));
        check(now.rule == i.rule && now.mast == i.mast && now.aspect == i.aspect, "the facts asked one by one give the same: " + text);
    });
    std::set<std::string> names;
    for (const auto& [name, count] : used.names) names.insert(name);
    check(names == lasting_names(), "every rule answers in some situation, by its lasting name");
    std::printf("the table: %zu rules, %zu of masts, %zu meanings; %zu questions, %zu answers; situations %zu\n", table().rules().size(), table().masts().size(),
                table().meanings().size(), table().questions(), table().answers(), all);
}

// --- What is wrong with a table is said

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    check(at != std::string::npos && text.find(from, at + 1) == std::string::npos, "the table's text has it once: " + from);
    if (at != std::string::npos) text.replace(at, from.size(), to);
    return text;
}

bool print_errors = false; // --errors: what each wrong table is told, in Russian

void refused(const std::string& what, const std::string& text, const std::vector<std::string>& says) {
    std::vector<std::string> errors;
    const auto read = sg::AspectTable::read(text, errors);
    if (print_errors) {
        std::printf("%s:\n", what.c_str());
        for (const auto& e : errors) std::printf("    %s\n", e.c_str());
        return;
    }
    check(!read && !errors.empty(), what + ": refused");
    for (const auto& part : says)
        check(std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.find(part) != std::string::npos; }),
              what + ": says «" + part + "»; it said: " + (errors.empty() ? "" : errors.front()));
}

void wrong_tables() {
    const std::string good(sg::AspectTable::built_in_text());
    std::vector<std::string> errors;
    check(sg::AspectTable::read(good, errors) != nullptr && errors.empty(), "the built-in table reads: " + (errors.empty() ? "" : errors.front()));
    // Rows put in or taken out by their text.
    const std::string closed_block = R"({ name: "block.next_closed", when: { signal: "block", next: "closed" }, means: "full_next_closed" },)";
    const std::string open_block = R"({ name: "block.next_open", when: { signal: "block", next: "open" }, means: "full_next_open" },)";
    const std::string occupied = R"({ name: "block.occupied", when: { signal: "block", block: "occupied" }, means: "stop" },)";
    const auto with = [&](const std::string& row) { return replaced(good, closed_block, row + "\n    " + closed_block); };

    refused("a text that is no JSON5", replaced(good, "rules: [", "rules: [["), {"line"});
    refused("another format", replaced(good, "openrts.signalling.aspects", "openrts.signalling.route"), {"openrts.signalling.route"});
    refused("a later version", replaced(good, "version: 1,", "version: 2,"), {"version 2"});
    refused("no list of masts", replaced(good, "masts: [", "lenses: ["), {"masts", "lenses"});
    refused("an unknown condition", with(R"({ name: "block.fog", when: { signal: "block", fog: true }, means: "stop" },)"), {"block.fog", "«fog»", "next_reduced"});
    refused("an unknown word of a condition", with(R"({ name: "block.fog", when: { signal: "block", block: "foggy" }, means: "stop" },)"), {"block.fog", "foggy", "free, occupied, unknown"});
    refused("a word of the wrong kind", with(R"({ name: "block.fog", when: { signal: "block", next_reduced: "closed" }, means: "stop" },)"), {"block.fog", "false, true"});
    refused("a condition written twice", with(R"({ name: "block.fog", when: { signal: "block", block: "free", block: "occupied" }, means: "stop" },)"), {"block.fog", "twice"});
    refused("an empty list", with(R"({ name: "block.fog", when: { signal: "block", block: [] }, means: "stop" },)"), {"block.fog", "empty"});
    refused("no signal", with(R"({ name: "block.fog", when: { block: "occupied" }, means: "stop" },)"), {"block.fog", "«signal»"});
    refused("a condition of another signal", with(R"({ name: "block.fog", when: { signal: "block", diverging: true }, means: "stop" },)"), {"block.fog", "«diverging»", "«block»"});
    refused("a lens among the rules", with(R"({ name: "block.fog", when: { signal: "block", green: true }, means: "stop" },)"), {"block.fog", "masts"});
    refused("an unknown key of a rule", with(R"({ name: "block.fog", when: { signal: "block" }, means: "stop", comment: "fog" },)"), {"block.fog", "«comment»"});
    refused("no conditions", with(R"({ name: "block.fog", means: "stop" },)"), {"block.fog", "when"});
    refused("an unknown meaning", with(R"({ name: "block.fog", when: { signal: "block", block: "free" }, means: "slowly" },)"), {"block.fog", "slowly"});
    refused("a name taken", with(R"({ name: "block.occupied", when: { signal: "block", block: "free" }, means: "stop" },)"), {"block.occupied"});
    refused("a name with no place for the signal", replaced(good, R"("{signal}.closed")", R"("station.closed")"), {"station.closed", "{signal}"});
    refused("a name that would not last", replaced(good, R"("block.occupied")", R"("Block 5")"), {"Block 5"});

    refused("a gap", replaced(good, open_block, ""), {"signal: block", "next: open", "next_reduced: false"});
    refused("a gap of a station's signal", replaced(good, R"({ name: "{signal}.diverging.track_end", means: "reduced_next_closed",
      when: { signal: ["entry", "exit", "route"], route: "train", way: "reception", diverging: true, next: "none" } },)", ""),
            {"signal: entry", "signal: route", "way: reception", "diverging: true", "next: none"});
    refused("a rule under a wider one", with(R"({ name: "block.fog", when: { signal: "block", block: "occupied", next: "open" }, means: "stop" },)"), {"block.fog", "block.occupied"});
    refused("a rule under several", replaced(good, R"({ name: "depot.closed", when: { signal: "depot" }, means: "stop" },)",
                                             R"({ name: "depot.closed", when: { signal: "depot", move: false }, means: "stop" }, { name: "depot.fog", when: { signal: "depot" }, means: "stop" },)"),
            {"depot.fog"});
    refused("a rule for what cannot be", with(R"({ name: "block.fog", when: { signal: "block", next: "none", next_reduced: true }, means: "stop" },)"), {"block.fog"});
    refused("a block signal open onto an occupied block", replaced(good, occupied, ""), {"block: free", "block."});
    refused("a signal opened without its route", replaced(good, R"(route: "closed" }, means: "stop" })", R"(route: "closed" }, means: "full_next_open" })"), {"entry.closed", "route: train"});
    refused("a shunting white for a train's route", replaced(good, R"(when: { signal: ["exit", "route"], route: "shunting" }, means: "shunting" })", R"(when: { signal: ["exit", "route"], route: ["shunting", "train"] }, means: "shunting" })"),
            {"exit.shunting", "route: shunting"});

    refused("an unknown aspect", replaced(good, R"(aspect: "blue")", R"(aspect: "violet")"), {"no_shunting", "violet"});
    refused("an unknown code", replaced(good, R"(aspect: "blue", code: "red_yellow")", R"(aspect: "blue", code: "purple")"), {"no_shunting", "purple"});
    refused("an aspect that does not say the permission", replaced(good, R"(aspect: "blue")", R"(aspect: "green")"), {"no_shunting", "green", "permit: stop"});
    refused("a train's meaning with no speed", replaced(good, R"(    full_next_open: { permit: "train", speed: "full", next: "open")", R"(    full_next_open: { permit: "train", next: "open")"), {"full_next_open", "speed"});
    refused("one aspect of two speeds", replaced(good, R"(speed: "reduced", next: "closed", aspect: "two_yellow",)", R"(speed: "reduced", next: "closed", aspect: "yellow",)"), {"yellow", "reduced_next_closed", "full_next_closed"});
    refused("one aspect of two codes", replaced(good, R"(next: "reduced", aspect: "yellow_white", code: "yellow")", R"(next: "reduced", aspect: "yellow_white", code: "green")"), {"yellow_white", "cab_full_next_reduced"});
    refused("a meaning nobody has", replaced(good, "meanings: {", R"(meanings: { fog: { permit: "stop", aspect: "red", code: "red_yellow" },)"), {"«fog»"});

    refused("a replacement for what does not come", replaced(good, R"(from: "yellow", show: "two_yellow")", R"(from: ["yellow", "blue"], show: "two_yellow")"), {"mast.two_yellows", "blue"});
    refused("a replacement by itself", replaced(good, R"(from: "yellow", show: "two_yellow")", R"(from: "yellow", show: "yellow")"), {"mast.two_yellows", "«yellow»"});
    refused("a replacement that opens", replaced(good, R"(from: "red", when: { lamp_out: "red" }, show: "off")", R"(from: "red", when: { lamp_out: "red" }, show: "green")"), {"mast.red_out", "entry.closed", "route: train"});
    const std::string diverging = R"({ name: "{signal}.diverging.next_open", means: "reduced_next_open",)";
    refused("a speed that hangs on the next one's", replaced(good, diverging, R"({ name: "{signal}.diverging.next_reduced", means: "full_next_reduced",
      when: { signal: ["entry", "exit", "route"], route: "train", diverging: true, next: "open", next_reduced: true } },
    )" + diverging), {"next_reduced"});
    const std::string line_end = R"({ name: "block.line_end", when: { signal: "block", next: "none" }, means: "full_next_open" },)";
    const std::string next_last = R"(when: { signal: "block", next: "open", four_aspect: true, next_last: true }, means: "full_two_free" },)";
    refused("the word of a closed signal that hangs on the next one's", replaced(good, next_last, R"(when: { signal: "block", next: "open", four_aspect: true, next_last: true }, means: "full_next_closed" },)"),
            {"next_last"});
    refused("a four-aspect block of a station's signal", replaced(good, line_end, line_end + R"(
    { name: "entry.fog", when: { signal: "entry", four_aspect: true }, means: "stop" },)"), {"entry.fog", "«four_aspect»"});
}

// Every signal of a running interlocking shows what the code before the table would.
std::size_t same_as_before(const sg::Infrastructure& in, const sg::State& st, const std::string& where) {
    const before::Signals old{in, st};
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto id = static_cast<sg::SignalId>(i);
        const auto was = old.aspect(id);
        check(was == st.signals[i].shown, where + ", tick " + std::to_string(st.tick) + ", " + in.at(id).key + ": shown " +
                                              std::to_string(static_cast<int>(st.signals[i].shown)) + ", before " + std::to_string(static_cast<int>(was)));
    }
    return in.signals.size();
}

void recordings(const std::shared_ptr<const sim::Line>& line) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(core::utf8_path(std::string(OPENRTS_SOURCE_DIR) + "/tests/data/signalling")))
        if (entry.path().extension() == ".json5") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    std::size_t looked = 0;
    for (const auto& file : files) {
        const auto name = core::path_text(file.filename());
        const auto read = sim::read_recording(read_file(file), *line);
        check(read.ok(), name + " reads: " + read.error);
        if (!read.ok()) continue;
        const auto played = sim::replay(*read.recording, line, [&](const sim::Simulator& s, const sim::StepOutput&) { looked += same_as_before(s.infra(), s.world().state(), name); });
        check(played.ok() && played.matches, name + " ends as it was recorded: " + played.error);
    }
    check(!files.empty() && looked > 0, "there are recordings");
    std::printf("recordings: %zu, pictures of a signal looked at %zu\n", files.size(), looked);
}

// Work on a line by a seed: routes of every kind, cancels, invitations, stretches turned, trains that come and go
// on sections, lamps that burn out.
struct Drive {
    sg::World world;
    const sg::Infrastructure& in;
    std::mt19937 random;
    sg::Field field;
    sg::TickOutput out;
    std::uint64_t commands = 0;
    std::map<std::uint64_t, sg::CommandBody> responsible;
    std::vector<std::pair<sg::Invitation, sg::Tick>> held; // till when
    std::array<std::size_t, 15> seen{};                    // by aspect

    Drive(std::shared_ptr<const sg::Infrastructure> infra, const std::uint32_t seed) : world(std::move(infra), sg::game_settings(), seed), in(world.infrastructure()), random(seed) {}

    std::size_t below(const std::size_t n) { return n == 0 ? 0 : static_cast<std::size_t>(random()) % n; }
    void submit(sg::CommandBody body, std::string reason = {}, const std::uint64_t confirm = 0) {
        sg::Command c;
        c.id = ++commands;
        c.actor = sg::Actor{0, 0, sg::Role::server, {}};
        c.reason = std::move(reason);
        c.confirm = confirm;
        c.body = body;
        if (confirm == 0) responsible[c.id] = body;
        world.submit(std::move(c));
    }
    void ask() {
        const auto what = below(100);
        const auto& st = world.state();
        if (what < 62 && !in.routes.empty()) {
            const auto id = static_cast<sg::RouteId>(below(in.table_routes()));
            const auto& r = in.at(id);
            submit(sg::SetRoute{.start = r.start, .kind = r.kind, .auto_working = r.kind == sg::RouteKind::train && below(6) == 0, .route = id});
        } else if (what < 78 && !st.routes.empty()) {
            submit(sg::CancelRoute{st.routes[below(st.routes.size())].id});
        } else if (what < 88 && !in.stretches.empty()) {
            const auto s = below(in.stretches.size());
            submit(sg::ChangeDirection{static_cast<sg::StretchId>(s), static_cast<std::uint8_t>(below(in.stretches[s].tracks.size()))});
        } else if (in.table_routes() > 0) {
            const auto& r = in.routes[below(in.table_routes())];
            if (r.kind != sg::RouteKind::train) return;
            submit(sg::Invitation{r.start, sg::RouteEnd{sg::SignalId::none, r.destination}, false});
        }
    }
    void step() {
        const auto tick = world.state().tick;
        if (tick % 4 == 0) ask();
        if (tick % 25 == 0 && !in.edges.empty()) {
            if (field.extents.size() > 24 || (!field.extents.empty() && below(3) == 0)) field.extents.erase(field.extents.begin() + static_cast<std::ptrdiff_t>(below(field.extents.size())));
            sg::TrainExtent e;
            e.train = static_cast<sg::TrainId>(tick + 1);
            e.number = std::to_string(2001 + tick);
            e.dir = below(2) ? std::int8_t{1} : std::int8_t{-1};
            e.certain = below(8) != 0;
            // Often before a signal with a route: the trains go in, its signal closes, the sections free behind.
            e.edges = in.sections[ix(in.edges[below(in.edges.size())].section)].edges;
            const auto& st = world.state();
            if (!st.routes.empty() && below(2) == 0)
                if (const auto& path = in.at(st.routes[below(st.routes.size())].route).path; !path.empty()) e.edges = {path[below(path.size())]};
            field.extents.push_back(std::move(e));
        }
        if (tick % 90 == 0) {
            field.lamp_faults.clear();
            for (std::size_t n = in.signals.size() / 12; n > 0; --n) {
                const auto id = static_cast<sg::SignalId>(below(in.signals.size()));
                if (std::none_of(field.lamp_faults.begin(), field.lamp_faults.end(), [&](const auto& f) { return f.first == id; }))
                    field.lamp_faults.emplace_back(id, below(2) ? sg::LampFault::red : sg::LampFault::permissive);
            }
        }
        std::erase_if(held, [&](const auto& h) { return h.second < tick; });
        if (tick % 3 == 0)
            for (const auto& [body, until] : held) submit(body);
        world.tick(field, out);
        for (const auto& reply : out.replies) {
            const auto it = responsible.find(reply.command);
            if (it == responsible.end()) continue;
            if (reply.outcome == sg::Outcome::needs_confirmation) {
                submit(it->second, "a check", reply.confirm_token);
                if (const auto* i = std::get_if<sg::Invitation>(&it->second)) held.emplace_back(sg::Invitation{i->signal, i->end, true}, tick + 60);
            }
            responsible.erase(it);
        }
        for (const auto& s : world.state().signals) ++seen[static_cast<std::size_t>(s.shown)];
    }
};

void drive(const std::shared_ptr<const sg::Infrastructure>& infra, const std::string& name, const int ticks, const std::uint32_t seed) {
    Drive d(infra, seed);
    std::size_t looked = 0;
    for (int i = 0; i < ticks; ++i) {
        d.step();
        looked += same_as_before(d.in, d.world.state(), name);
        // Asked about one signal, the interlocking answers with what it shows.
        if (i % 50 == 0)
            for (std::size_t s = 0; s < d.in.signals.size(); ++s) {
                const auto told = d.world.indication(static_cast<sg::SignalId>(s));
                check(told.aspect == d.world.state().signals[s].shown && !d.world.aspects().rule(told).empty(), name + ", " + d.in.signals[s].key + ": the rule told is of the aspect shown");
            }
    }
    std::printf("  %s: driven %d ticks, pictures %zu; by aspect:", name.c_str(), ticks, looked);
    for (const auto n : d.seen) std::printf(" %zu", n);
    std::printf("\n");
}

// --- Every route of a line

// The table against the code before it on a line's own signals: every route set and open, whatever the next signal
// shows and on every kind of mast; every signal closed and with its invitation; every block signal.
struct Everywhere {
    sg::Infrastructure in; // its own: the masts change
    const std::string& name;
    const std::vector<std::string>& masts;
    sg::State st = sg::initial_state(in);
    std::size_t looked = 0;
    Used used;

    void same(const sg::SignalId id, const char* what) {
        ++looked;
        const before::Signals old{in, st};
        const auto now = sg::indication(table(), in, st, id);
        const auto was = old.aspect(id);
        used.add(now);
        if (was == now.aspect && old.reduced(id) == now.reduced && now.rule != sg::RuleId::none && now.code == code_before(was)) return;
        check(false, name + ", " + in.at(id).key + ", " + what + ", mast " + in.at(id).lenses + ": rule " + std::string(table().rule(now)) + ", mast rule " + std::string(table().mast(now)) + ", aspect " +
                         std::to_string(static_cast<int>(now.aspect)) + ", before " + std::to_string(static_cast<int>(was)));
    }
    void open(const sg::RouteId route, const bool lit = false) {
        sg::RouteInstance i;
        i.id = static_cast<sg::RouteInstanceId>(st.routes.size() + 1);
        i.route = route;
        i.phase = sg::Phase::open;
        i.signal_open = i.opened = !lit;
        i.lit = i.invitation = lit;
        st.routes.push_back(std::move(i));
    }
    // With the signal's lamps whole and burnt out.
    void lamps(const sg::SignalId id, const char* what) {
        auto& fault = st.signals[ix(id)].fault;
        for (const auto f : {sg::LampFault::none, sg::LampFault::permissive, sg::LampFault::red}) {
            fault = f;
            same(id, what);
        }
        fault = sg::LampFault::none;
    }
    // With all the next signal can show; `all`: each route of it, else one of each kind.
    void ahead(const sg::SignalId id, const sg::SignalId next, const bool all, const char* what) {
        if (next == sg::SignalId::none) {
            lamps(id, what);
            return;
        }
        const auto& n = in.at(next);
        auto& fault = st.signals[ix(next)].fault;
        const auto faults = [&] {
            for (const auto f : {sg::LampFault::none, sg::LampFault::permissive, sg::LampFault::red}) {
                fault = f;
                lamps(id, what);
            }
            fault = sg::LampFault::none;
        };
        if (n.kind == sg::SignalKind::block) {
            if (n.stretch == sg::StretchId::none) {
                faults();
                return;
            }
            auto& t = st.stretches[ix(n.stretch)][n.stretch_track];
            const auto dir = t.dir;
            // A signal before it on the same track of the stretch is dark the other way: its next one goes with it.
            t.dir = n.dir;
            faults();
            if (!n.block.empty()) {
                auto& last = st.sections[ix(n.block.back())].occupancy;
                last = sg::Occupancy::occupied;
                faults();
                last = sg::Occupancy::free;
            }
            t.changing_until = 7;
            faults();
            t.changing_until = 0;
            t.dir = dir;
            return;
        }
        faults(); // closed
        bool straight = false, diverging = false, shunting = false;
        for (const auto route : in.routes_from(next)) {
            const auto& r = in.at(route);
            auto& seen = r.kind == sg::RouteKind::shunting ? shunting : r.diverging ? diverging : straight;
            if (seen && !all) continue;
            seen = true;
            open(route);
            faults();
            st.routes.pop_back();
        }
    }
    void run() {
        for (std::size_t i = 0; i < in.signals.size(); ++i) {
            const auto id = static_cast<sg::SignalId>(i);
            const auto own = in.signals[i].lenses;
            const auto on_masts = [&](const auto& look) {
                look(true);
                for (const auto& mast : masts) {
                    in.signals[i].lenses = mast;
                    look(false);
                }
                in.signals[i].lenses = own;
            };
            if (in.signals[i].kind == sg::SignalKind::block) {
                block(id);
                continue;
            }
            on_masts([&](const bool) {
                lamps(id, "closed");
                check(sg::lenses_shown(in, id) == before::Signals::lenses_shown(in, id), name + ", " + in.signals[i].key + ": the lenses drawn");
            });
            for (const auto route : in.routes_from(id)) {
                const auto& r = in.at(route);
                on_masts([&](const bool all) {
                    check(sg::two_yellows(in, r) == before::Signals::two_yellows(in, r), name + ", " + r.key + ": two yellows");
                    if (r.kind == sg::RouteKind::train) {
                        open(route, true);
                        lamps(id, "the invitation");
                        st.routes.pop_back();
                    }
                    open(route);
                    if (r.kind == sg::RouteKind::train) ahead(id, r.block_signal, all, r.key.c_str());
                    else lamps(id, r.key.c_str());
                    st.routes.pop_back();
                });
                // The signals past which it leads: a depot's lets it on.
                if (r.next_signal != sg::SignalId::none) {
                    open(route);
                    lamps(r.next_signal, "a route leads past it");
                    st.routes.back().phase = sg::Phase::closed_by_train;
                    st.routes.back().signal_open = false;
                    lamps(r.next_signal, "a move is past it");
                    st.routes.pop_back();
                }
            }
        }
    }
    void block(const sg::SignalId id) {
        const auto& s = in.at(id);
        if (s.stretch == sg::StretchId::none) {
            lamps(id, "on no stretch");
            return;
        }
        auto& t = st.stretches[ix(s.stretch)][s.stretch_track];
        const auto dir = t.dir;
        for (const int way : {+1, -1})
            for (const sg::Tick changing : {sg::Tick{0}, sg::Tick{7}}) {
                t.dir = static_cast<std::int8_t>(way);
                t.changing_until = changing;
                lamps(id, "the direction");
            }
        t.changing_until = 0;
        t.dir = s.dir;
        for (const auto sec : s.block)
            for (const auto o : {sg::Occupancy::occupied, sg::Occupancy::unknown}) {
                st.sections[ix(sec)].occupancy = o;
                ahead(id, s.block_next, false, "its block taken");
                st.sections[ix(sec)].occupancy = sg::Occupancy::free;
            }
        ahead(id, s.block_next, true, "its block free");
        t.dir = dir;
    }
};

struct Loaded {
    std::shared_ptr<const sg::RouteLine> line;
    std::string error;
};

// A route's line as the server builds it (signalling_route_test.cpp's load).
Loaded load(const std::filesystem::path& root, const std::string& name) {
    Loaded out;
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/" + name);
    const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &out.error) : nullptr;
    if (!network) return out;
    const auto lamps = formats::load_signal_config(vfs, *route);
    const auto crossings = assets::level_crossing_objects(vfs, *route, network->database());
    sg::RouteCorrections corrections;
    if (const auto text = read_file(core::utf8_path(std::string(OPENRTS_SOURCE_DIR) + "/packs/signalling/" + name + ".json5")); !text.empty())
        if (auto read = sg::parse_route_corrections(text, nullptr)) corrections = std::move(*read);
    auto built = sg::build_route_line(*network, formats::load_route_database(vfs, *route), {}, {}, lamps.ok() ? &lamps : nullptr, nullptr, &crossings, 0.0f, corrections);
    out.error = built.error;
    out.line = std::move(built.line);
    return out;
}

void installed(const std::filesystem::path& root, const std::string& only) {
    std::error_code ec;
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator(root / "ROUTES", ec))
        if (entry.is_directory(ec)) names.push_back(core::path_text(entry.path().filename()));
    std::sort(names.begin(), names.end());
    std::vector<std::pair<std::string, std::shared_ptr<const sg::RouteLine>>> lines;
    std::set<std::string> masts;
    // One of every kind the masts' rules know, and one with no lenses written.
    sg::every_situation([&](const sg::Situation& s) { masts.insert(s[sg::Fact::signal] == 3 ? Small(s).in.signals[0].lenses : std::string()); });
    for (const auto& name : names) {
        if (!only.empty() && name != only) continue;
        auto loaded = load(root, name);
        if (!loaded.line) {
            std::printf("  %s: not built (%s)\n", name.c_str(), loaded.error.c_str());
            continue;
        }
        for (const auto& s : loaded.line->infra->signals) masts.insert(s.lenses);
        lines.emplace_back(name, std::move(loaded.line));
    }
    const std::vector<std::string> kinds(masts.begin(), masts.end());
    std::printf("routes: %zu of %zu, kinds of mast %zu\n", lines.size(), names.size(), kinds.size());
    Used all;
    for (const auto& [name, line] : lines) {
        const auto start = std::chrono::steady_clock::now();
        Everywhere every{*line->infra, name, kinds};
        every.run();
        for (const auto& [rule, count] : every.used.names) all.names[rule] += count;
        std::printf("  %s: signals %zu, routes %zu, pictures compared %zu, %.1f s\n", name.c_str(), line->infra->signals.size(), line->infra->routes.size(), every.looked,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
        drive(line->infra, name, 1500, 31);
    }
    for (const auto& name : lasting_names())
        if (!all.names.contains(name)) std::printf("  no route comes to %s\n", name.c_str());
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    if (argc == 2 && std::string(argv[1]) == "--errors") {
        core::utf8_console();
        ui::set_ui_language(ui::UiLanguage::russian);
        print_errors = true;
        wrong_tables();
        return 0;
    }
    ui::set_ui_language(ui::UiLanguage::english);
    const auto loaded = sim::load_line(core::utf8_path(std::string(OPENRTS_SOURCE_DIR) + "/arm/demo/sim-line.json5"));
    check(loaded.ok(), "the simulator's line loads: " + loaded.error);
    situations();
    wrong_tables();
    if (loaded.ok()) {
        recordings(loaded.line);
        for (const std::uint32_t seed : {1u, 2u, 3u, 4u}) drive(loaded.line->infra, "the simulator's line, seed " + std::to_string(seed), 6000, seed);
    }
    if (argc >= 2) installed(core::utf8_path(argv[1]), argc >= 3 ? argv[2] : "");
    if (failures == 0) std::printf("signalling aspects: all checks passed\n");
    else std::printf("signalling aspects: %d failures\n", failures);
    return failures == 0 ? 0 : 1;
}
