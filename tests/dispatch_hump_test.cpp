// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The hump yard's console without its windows (dispatch/hump_layout.hpp, SortingList of dispatch/hump_desk.hpp): the
// diagram of a made-up hump has all of it, the approach tracks in the middle and the tracks in their order; the sorting
// list made from a train's cars and corrected; the list and the program at work, a console and the server's control with
// what goes between them under way.

#include "made_hump.hpp"

#include <openrts/core/core.hpp>
#include <openrts/dispatch/hump_blocks.hpp>
#include <openrts/dispatch/hump_desk.hpp>
#include <openrts/dispatch/hump_layout.hpp>
#include <openrts/signalling/infrastructure.hpp>
#include <openrts/signalling/world.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using sg::ix;

int failures = 0;
bool shown = false; // an argument: the block console's field is printed

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

void diagram_of(const bool turned) {
    const std::string word = turned ? " (upside down)" : "";
    auto plan = tests::yard_plan();
    auto built = sg::build(plan);
    check(built.ok(), "the yard is built: " + built.error);
    if (!built.ok()) return;
    auto& in = *built.infra;
    in.set_humps(sg::derive_humps({{"Горка", {}}}, in, tests::places(in), nullptr));
    check(in.humps.size() == 1, "its hump is found");
    if (in.humps.empty()) return;
    const auto& hump = in.humps.front();
    // The station's own diagram: its pieces where the plan has them, or the lower ones on top.
    diagram::Layout station;
    station.station = "Горка";
    for (const auto& p : plan.stations.front().pieces) station.tracks.push_back({p.section, {p.ax, turned ? -p.ay : p.ay}, {p.bx, turned ? -p.by : p.by}, 0});
    station.finish();
    const auto d = dispatch::hump_diagram(in, hump, station);

    std::set<std::string> drawn;
    for (const auto& p : d.layout.pieces) drawn.insert(p.section);
    for (const auto id : hump.sections) check(drawn.contains(in.at(id).name), "section " + in.at(id).name + " is drawn" + word);
    for (const auto& a : hump.approaches) check(drawn.contains(in.at(a.section).name), "the approach track " + a.track + " is drawn" + word);
    for (const auto id : hump.switches)
        check(std::any_of(d.layout.switches.begin(), d.layout.switches.end(), [&](const auto& s) { return s.number == in.at(id).number; }), "switch " + in.at(id).number + " is drawn" + word);
    for (const auto id : hump.signals) check(d.layout.find_signal(in.at(id).name) != nullptr, "signal " + in.at(id).name + " is drawn" + word);
    check(d.shapes.size() >= hump.sections.size(), "the graph's edges have their lines" + word);

    // The tracks one under another in the station's order, a row at the least between two of them.
    check(d.tracks.size() == hump.tracks.size(), "a place for each track's cars" + word);
    for (std::size_t t = 1; t < d.tracks.size(); ++t) {
        const double down = (d.tracks[t - 1].y - d.tracks[t].y) * (turned ? -1.0 : 1.0);
        check(down > 0.9, "track " + hump.tracks[t].number + " lies " + (turned ? "over" : "under") + " track " + hump.tracks[t - 1].number + word);
        check(std::abs(d.tracks[t].x - d.tracks[0].x) < 1e-6, "the tracks' numbers stand in one column" + word);
    }
    // The approach tracks in the middle of them.
    const auto middle = [&](const std::string& section) { return d.layout.section_middle(section).value_or(diagram::Point{0.0, 99.0}).y; };
    const double axis = (middle(in.at(hump.approaches[0].section).name) + middle(in.at(hump.approaches[1].section).name)) / 2.0;
    check(std::abs(axis - (d.tracks.front().y + d.tracks.back().y) / 2.0) < 1.01, "the approach tracks lie in the middle" + word);
    // The retarders along the way of a cut, and a cut between them.
    check(d.brakes.size() == hump.brakes.size(), "a place for each retarder" + word);
    for (std::size_t a = 0; a < hump.brakes.size(); ++a)
        for (std::size_t b = 0; b < hump.brakes.size(); ++b)
            if (hump.brakes[a].position < hump.brakes[b].position) check(d.brakes[a].x < d.brakes[b].x, "a position before another lies before it" + word);
    const auto head = d.place(in.at(hump.head).section, 0), yard = d.place(hump.tracks[0].section, 0);
    check(head && yard && head->x < yard->x, "a cut goes from the head switch to its track" + word);
    check(!d.place(sg::SectionId::none, std::nullopt), "a cut that is nowhere has no place" + word);
    check(d.left < d.right && d.bottom < d.top, "the borders" + word);
}

// The cars of a track before its retarder, on it and past it are drawn so, though the sign is not at the retarder's metres
// (a dispatcher among the testers, 2027-01-01): a track 820 m long, a retarder at 20 m and one at 760 m.
void cars_by_retarders(const bool turned) {
    const std::string word = turned ? " (upside down)" : "";
    auto plan = tests::yard_plan(true, tests::long_tracks);
    auto built = sg::build(plan);
    check(built.ok(), "the long yard is built: " + built.error);
    if (!built.ok()) return;
    auto& in = *built.infra;
    in.set_humps(sg::derive_humps({{"Горка", {}}}, in, tests::strong_places(in), nullptr));
    if (in.humps.empty()) return check(false, "its hump is found");
    const auto& hump = in.humps.front();
    diagram::Layout station;
    station.station = "Горка";
    for (const auto& p : plan.stations.front().pieces) station.tracks.push_back({p.section, {p.ax, turned ? -p.ay : p.ay}, {p.bx, turned ? -p.by : p.by}, 0});
    station.finish();
    const auto plain = dispatch::hump_diagram(in, hump, station);
    const auto blocks = dispatch::hump_blocks(in, hump, station);
    std::size_t near_ones = 0, far_ones = 0;
    for (const auto* d : {&plain, &blocks.diagram}) {
        const double half = d == &plain ? 0.775 : 0.5;
        const std::string look = (d == &plain ? "the diagram: " : "the blocks: ") + word;
        for (std::size_t b = 0; b < hump.brakes.size(); ++b) {
            const auto& brake = hump.brakes[b];
            if (brake.position < 3) continue;
            check(brake.places.size() == 1, look + "a retarder has its place");
            if (brake.places.size() != 1) continue;
            ++(brake.rest ? far_ones : near_ones);
            const auto edge = brake.places[0].edge;
            const auto& line = d->shapes.at(edge);
            const double length = in.edges[edge].length_mm / 1000.0, at = (brake.places[0].from + brake.places[0].to) / 2000.0;
            check(at == (brake.rest ? 760.0 : 20.0) && brake.places[0].to - brake.places[0].from == 20'000, look + "where the map has it");
            const auto x = [&](const double metres) { return line.front().x + (line.back().x - line.front().x) * d->drawn(edge, metres / length); };
            check(std::abs(x(at) - d->brakes[b].x) < 1e-6, look + "a car on it is drawn on its sign");
            check(x(at - 11.0) < d->brakes[b].x - half + 1e-6 && x(at - 60.0 * at / 760.0 - 11.0) <= x(at - 11.0), look + "one before it, before the sign");
            check(x(at + 11.0) > d->brakes[b].x + half - 1e-6 && x(at + 40.0) > x(at + 11.0), look + "one past it, past the sign");
            check(x(0.0) == line.front().x && x(length) == line.back().x, look + "the track's ends in their places");
            for (double m = 0.0; m <= length; m += 7.0) check(std::abs(d->real(edge, d->drawn(edge, m / length)) * length - m) < 1e-6, look + "there and back");
        }
    }
    check(near_ones == 8 && far_ones == 6, "each track's retarders in both looks: " + std::to_string(near_ones) + ", " + std::to_string(far_ones) + word);
    // The cells: a cut 27 m long before the far retarder lights none past its sign, past it none before.
    sg::State st;
    st.sections.resize(in.sections.size());
    st.switches.resize(in.switches.size());
    st.signals.resize(in.signals.size());
    st.sections[sg::ix(hump.tracks[0].section)].occupancy = sg::Occupancy::occupied;
    const auto far = static_cast<std::size_t>(std::find_if(hump.brakes.begin(), hump.brakes.end(), [](const auto& b) { return b.rest && b.tracks == std::vector<std::uint16_t>{0}; }) - hump.brakes.begin());
    if (far == hump.brakes.size()) return check(false, "track 1 has its far retarder" + word);
    for (const bool past : {false, true}) {
        sg::HumpView v;
        v.lying.push_back(past ? sg::HumpLying{0, 0, 775, 800, false} : sg::HumpLying{0, 0, 715, 745, false});
        const auto lit = dispatch::hump_lights(blocks, in, hump, st, v);
        int right = 0, wrong = 0;
        for (std::size_t i = 0; i < lit.size(); ++i) {
            if (lit[i] != dispatch::BlockLight::occupied) continue;
            const double x = (blocks.slots[i].middle.x + blocks.slots[i].side.x) / 2;
            ++((x > blocks.diagram.brakes[far].x) == past ? right : wrong);
        }
        check(right > 0 && wrong == 0, std::string("the cells: cars ") + (past ? "past" : "before") + " the retarder: " + std::to_string(right) + ", " + std::to_string(wrong) + word);
    }
    // A server that does not tell the places: the metres are even, as they were.
    for (auto& b : in.humps.front().brakes) b.places.clear();
    check(dispatch::hump_diagram(in, hump, station).scales.empty(), "no places: an even track" + word);
}

// The same hump on the cells of a block console.
void blocks_of(const bool turned) {
    const std::string word = turned ? " (upside down)" : "";
    auto plan = tests::yard_plan();
    auto built = sg::build(plan);
    if (!built.ok()) return;
    auto& in = *built.infra;
    in.set_humps(sg::derive_humps({{"Горка", {}}}, in, tests::places(in), nullptr));
    if (in.humps.empty()) return;
    const auto& hump = in.humps.front();
    diagram::Layout station;
    station.station = "Горка";
    for (const auto& p : plan.stations.front().pieces) station.tracks.push_back({p.section, {p.ax, turned ? -p.ay : p.ay}, {p.bx, turned ? -p.by : p.by}, 0});
    station.finish();
    const auto f = dispatch::hump_blocks(in, hump, station);
    using Kind = dispatch::HumpBlocks::Kind;
    check(f.clashes.empty(), "nothing lies over anything in the cells: " + std::to_string(f.clashes.size()) + word);

    // Every switch, signal and retarder in a cell of its own.
    std::map<std::pair<int, int>, int> owned;
    std::set<sg::SwitchId> switches;
    std::set<sg::SignalId> signals;
    std::set<std::size_t> brakes;
    for (const auto& c : f.cells) {
        ++owned[{c.column, c.row}];
        if (c.kind == Kind::switch_) switches.insert(c.sw);
        if (c.kind == Kind::signal) signals.insert(c.signal);
        if (c.kind == Kind::brake) brakes.insert(c.brake);
        check(c.column >= f.left && c.column <= f.right && c.row >= f.bottom && c.row <= f.top, "the cell is on the field" + word);
    }
    for (const auto& [at, n] : owned) check(n == 1, "one thing in a cell: " + std::to_string(at.first) + ", " + std::to_string(at.second) + word);
    check(switches.size() == hump.switches.size() && signals.size() == hump.signals.size() && brakes.size() == hump.brakes.size(), "all of them are there" + word);

    // The ways through a cell: a switch's three halves of one switch, a plain cell's two, a crossing's four aslant.
    std::map<std::pair<int, int>, std::vector<const dispatch::HumpBlocks::Slot*>> through;
    for (const auto& s : f.slots) {
        through[{s.column, s.row}].push_back(&s);
        check(std::abs(s.middle.x - s.column) < 1e-9 && std::abs(s.middle.y - s.row) < 1e-9, "a slot begins in its cell's middle" + word);
        check(std::abs(std::abs(s.side.x - s.middle.x) - 0.5) < 1e-9 && (s.side.y == s.middle.y || std::abs(std::abs(s.side.y - s.middle.y) - 0.5) < 1e-9), "... and goes to a side or a corner" + word);
        check(s.section != sg::SectionId::none && s.from <= s.to, "it is of a section" + word);
    }
    for (const auto& [at, slots] : through) {
        const bool own = owned.contains(at);
        const auto sw = std::find_if(slots.begin(), slots.end(), [](const auto* s) { return s->sw != sg::SwitchId::none; });
        const std::string where = std::to_string(at.first) + ", " + std::to_string(at.second) + word;
        if (sw != slots.end()) {
            check(slots.size() == 3 && std::all_of(slots.begin(), slots.end(), [&](const auto* s) { return s->sw == (*sw)->sw; }), "a switch's cell has its three ways alone: " + where);
        } else {
            check(slots.size() <= 2 || (slots.size() == 4 && !own && std::all_of(slots.begin(), slots.end(), [](const auto* s) { return s->side.y != s->middle.y; })),
                  "one way through a cell, or two that cross aslant: " + where);
        }
    }

    // The joints between the cells: a way goes on where it left off. The edges cover their sections.
    for (const auto& s : hump.sections)
        check(std::any_of(f.slots.begin(), f.slots.end(), [&](const auto& slot) { return slot.section == s; }), "section " + in.at(s).name + " has cells" + word);
    for (const auto& c : f.diagram.chains)
        for (const auto e : c.edges) check(f.diagram.shapes.contains(e), "an edge has its line" + word);
    // The tracks' numbers in one column, their order the diagram's; the order of the positions.
    for (std::size_t t = 1; t < f.diagram.tracks.size(); ++t) {
        const double down = (f.diagram.tracks[t - 1].y - f.diagram.tracks[t].y) * (turned ? -1.0 : 1.0);
        check(down > 0.9 && f.diagram.tracks[t].x == f.diagram.tracks[0].x, "the tracks one under another" + word);
    }
    for (std::size_t a = 0; a < hump.brakes.size(); ++a)
        for (std::size_t b = 0; b < hump.brakes.size(); ++b)
            if (hump.brakes[a].position < hump.brakes[b].position) check(f.diagram.brakes[a].x < f.diagram.brakes[b].x, "a position before another lies before it" + word);
    const auto yard = f.diagram.place(hump.tracks[0].section, 0);
    check(yard && yard->x > f.diagram.brakes.front().x, "a cut goes to its track" + word);

    // What is lit. A cut before switch 3 on its way to track 2, cars on that track: white up to them, nothing beside.
    using Light = dispatch::BlockLight;
    sg::State st;
    st.sections.resize(in.sections.size());
    st.switches.resize(in.switches.size());
    st.signals.resize(in.signals.size());
    const auto lights = [&](const sg::HumpView& v) {
        std::map<std::string, std::map<Light, int>> by;
        const auto list = dispatch::hump_lights(f, in, hump, st, v);
        for (std::size_t i = 0; i < list.size(); ++i) ++by[in.at(f.slots[i].section).name][list[i]];
        return by;
    };
    check(lights({}).at("5СП").size() == 1 && lights({}).at("5СП").contains(Light::dark), "nothing lit at rest" + word);
    sg::HumpView v;
    v.cuts.push_back({1, "2", {}, 0, in.section("Горка:3СП"), 2, 12, false});
    st.sections[sg::ix(v.cuts[0].at)].occupancy = sg::Occupancy::occupied;
    const auto two = in.section("Горка:2П");
    st.sections[sg::ix(two)].occupancy = sg::Occupancy::occupied;
    v.lying.push_back({1, 0, 100, 145, false});
    for (const auto& s : hump.tracks[1].way) {
        st.switches[sg::ix(s.sw)].minus = s.minus;
        st.switches[sg::ix(s.sw)].position = s.minus ? sg::Position::minus : sg::Position::plus;
    }
    {
        const auto by = lights(v);
        const auto of = [&](const char* name, const Light l) {
            const auto& m = by.at(name);
            const auto it = m.find(l);
            return it == m.end() ? 0 : it->second;
        };
        check(of("3СП", Light::occupied) > 0 && of("3СП", Light::dark) > 0, "the cut's section is red where the switch lies, dark beside" + word);
        check(of("5СП", Light::route) > 0 && of("5СП", Light::dark) > 0 && of("7СП", Light::route) == 0, "white over the switches to its track alone" + word);
        check(of("2П", Light::occupied) >= 1 && of("2П", Light::occupied) <= 6 && of("2П", Light::route) >= 1 && of("2П", Light::dark) >= 1,
              "the track: white to the cars, red at them, dark past them: " + std::to_string(of("2П", Light::occupied)) + word);
        check(of("1П", Light::route) == 0, "the track beside is dark" + word);
    }
    const auto last = hump.tracks[1].way.back();
    st.switches[sg::ix(last.sw)].position = sg::Position::moving;
    {
        const auto by = lights(v);
        check(!by.at("2П").contains(Light::route) && by.at("5СП").contains(Light::route), "a switch on its way: white up to it" + word);
    }
    v.lying.clear();
    st.sections[sg::ix(two)].occupancy = sg::Occupancy::unknown;
    check(lights(v).at("2П").size() == 1 && lights(v).at("2П").contains(Light::unknown), "a section nothing is known of" + word);

    if (shown) { // the field in letters, to look at
        for (int r = f.top; r >= f.bottom; --r) {
            std::string line;
            for (int c = f.left; c <= f.right; ++c) {
                char mark = '.';
                if (const auto it = through.find({c, r}); it != through.end()) mark = it->second.front()->side.y == it->second.front()->middle.y && it->second.back()->side.y == it->second.back()->middle.y ? '-' : '/';
                for (const auto& cell : f.cells)
                    if (cell.column == c && cell.row == r) mark = cell.kind == Kind::switch_ ? 'Y' : cell.kind == Kind::signal ? 'o' : '#';
                line += mark;
            }
            std::printf("%3d %s\n", r, line.c_str());
        }
    }
}

// One key does one thing, the station's console's own among them.
void hotkeys() {
    sg::Hump hump;
    hump.brakes.resize(4);
    hump.brakes[0].tracks = {0, 1, 2, 3};
    hump.brakes[1].tracks = {0, 1};
    hump.brakes[2].tracks = {2, 3};
    hump.brakes[3].tracks = {0};
    std::set<int> taken{ImGuiKey_F1, ImGuiKey_F2, ImGuiKey_F3, ImGuiKey_F5, ImGuiKey_F7, ImGuiKey_F8};
    std::map<std::string, std::string> names;
    for (const auto& k : dispatch::hump_hotkeys(hump)) {
        check(taken.insert(k.key).second, "key " + dispatch::hotkey_name(k.key) + " has one action, not also " + k.action);
        names.emplace(k.action, dispatch::hotkey_name(k.key));
    }
    check(names["hump.brake:1"] == "F9" && names["hump.brake:2"] == "F10" && names["hump.brake:3"] == "F11" && !names.contains("hump.brake:4"), "the retarders before the tracks have the keys from F9 on");
    check(names["hump.faster"] == "Num +" && names["hump.slower"] == "Num -", "the speed of the push");
    check(names["hump.replace"] == "Num *" && names["hump.key:7"] == "7", "the keys of the program");
    check(names["hump.stop"] == "End" && names["hump.position:1"] == "←" && !names.contains("hump.position:2"), "the arrow of a position the hump has, «Стоп»");
    hump.brakes[1].position = hump.brakes[2].position = 2;
    hump.brakes[3].position = 3;
    names.clear();
    for (const auto& k : dispatch::hump_hotkeys(hump)) names.emplace(k.action, dispatch::hotkey_name(k.key));
    check(names["hump.position:1"] == "←" && names["hump.position:2"] == "↓" && names["hump.position:3"] == "→", "the positions by the arrows, down the slope");
}

// «−» and «+» of the speed a train is pushed at, as far as the light lets it be changed.
void speeds() {
    sg::HumpView v;
    v.push = {30, 50, 70};
    check(!dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, 1), "nothing is changed where the file says nothing of it");
    v.push_range = {10, 40, 0, 0, 60, 100};
    check(!dispatch::hump_push_step(v, sg::Aspect::red, v.pushing, 1) && !dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, 1), "nor with no train pushed");
    v.pushing = 70;
    check(dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, 1) == 80 && dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, -1) == 60, "the green's");
    v.pushing = 100;
    check(!dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, 1) && dispatch::hump_push_step(v, sg::Aspect::green, v.pushing, -1) == 90, "its most");
    v.pushing = 50;
    check(!dispatch::hump_push_step(v, sg::Aspect::yellow_green, v.pushing, 1) && !dispatch::hump_push_step(v, sg::Aspect::yellow_green, v.pushing, -1), "the yellow and green has one speed");
    v.pushing = 15;
    check(dispatch::hump_push_step(v, sg::Aspect::yellow, v.pushing, -1) == 10, "no less than the least");
    check(!dispatch::hump_push_step(v, sg::Aspect::white, v.pushing, 1), "«Назад» has none");
}

// A click on a retarder: by hand it is held; under the automation it is taken from it and given back.
void presses() {
    using V = sg::HumpView;
    V v;
    v.brakes = {0, V::raised | V::under, V::raised | V::under | V::works, V::under | V::lowered, V::raised | V::stays | V::works};
    for (std::size_t b = 0; b < v.brakes.size(); ++b) check(!dispatch::hump_pressed(v, b), "by hand every one is held");
    v.automatic = true;
    check(!dispatch::hump_pressed(v, 0) && !dispatch::hump_pressed(v, 1) && !dispatch::hump_pressed(v, 4) && !dispatch::hump_pressed(v, 9), "one that lies, one held or left raised by hand is held");
    check(dispatch::hump_pressed(v, 2) == true && dispatch::hump_pressed(v, 3) == false, "one the automation has raised is lowered, one lowered so is given back");
}

// An arrow held to brake moves no choice of ImGui's; without the console's hold on the keys it does.
void arrows() {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.DisplaySize = {300.0f, 300.0f};
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    sg::Hump hump;
    hump.brakes.resize(2);
    hump.brakes[1].position = 2;
    const auto keys = dispatch::hump_hotkeys(hump);
    ImGuiID chosen = 0;
    const auto frames = [&](const int count, const bool ours) {
        for (int i = 0; i < count; ++i) {
            io.DeltaTime = 0.02f;
            ImGui::NewFrame();
            ImGui::SetNextWindowSize({200.0f, 200.0f});
            ImGui::Begin("a list");
            for (const char* row : {"one", "two", "three", "four"}) {
                ImGui::Selectable(row);
                if (ImGui::IsWindowAppearing() && *row == 'o') ImGui::SetKeyboardFocusHere(-1);
            }
            ImGui::End();
            if (ours) dispatch::own_hotkeys(keys);
            ImGui::Render();
            chosen = ImGui::GetCurrentContext()->NavId;
        }
    };
    for (const bool ours : {true, false}) {
        frames(4, ours);
        const auto before = chosen;
        io.AddKeyEvent(ImGuiKey_DownArrow, true);
        frames(3, ours);
        const bool seen = ImGui::IsKeyDown(ImGuiKey_DownArrow);
        io.AddKeyEvent(ImGuiKey_DownArrow, false);
        frames(3, ours);
        check(before != 0 && seen && (chosen == before) == ours, ours ? "the arrow is the console's: the list stays" : "without that it goes down the list");
    }
    ImGui::DestroyContext();
}

void list() {
    const auto car = [](const char* number, const char* to, const char* cargo, const int kg) { return dispatch::SortingList::Car{number, to, cargo, kg}; };
    dispatch::SortingList list;
    list.take({car("1", "А", "уголь", 90000), car("2", "А", "уголь", 90000), car("3", "Б", "", 24000), car("4", "А", "лес", 60000), car("5", "А", "руда", 0)}, {.car_mm = 14000});
    check(list.cars_known() && list.cuts().size() == 3, "a cut for each run of cars to one place: " + std::to_string(list.cuts().size()));
    if (list.cuts().size() != 3) return;
    check(list.cuts()[0].cars == 2 && list.cuts()[0].weight_t == 180 && list.cuts()[0].length == 20 && list.cuts()[0].last == "2", "its cars, weight, length and last car");
    check(list.cuts()[0].note == "А · уголь" && list.cuts()[1].note == "Б" && list.cuts()[2].note == "А", "where to, and the cargo when it is one");
    check(list.cuts()[2].weight_t == 0, "with a car of no known weight the cut's is not known");
    list.set_track(0, "28");
    list.set_cars(0, 1);
    check(list.cuts().size() == 3 && list.cuts()[1].cars == 2 && list.cuts()[1].weight_t == 114, "a car taken off goes to the next cut");
    list.set_track(1, "29");
    list.set_track(2, "30");
    list.set_cars(1, 1);
    check(list.cuts().size() == 4 && list.cuts()[2].cars == 1 && list.cuts()[2].track.empty() && list.cuts()[2].note == "Б", "with a track there already a cut of its own is made");
    list.set_cars(1, 3);
    check(list.cuts().size() == 3 && list.cuts()[1].cars == 3 && list.cuts()[2].cars == 1, "cars added come from the cuts after it");
    list.remove(1);
    check(list.cuts().size() == 2 && list.cuts()[0].cars == 4, "a cut taken out joins the one before it");
    list.turn();
    check(list.cuts()[0].cars == 1 && list.cuts()[0].last == "5" && list.cuts()[1].last == "1", "turned end for end");
    int cars = 0;
    for (const auto& c : list.cuts()) cars += c.cars;
    check(cars == 5, "no car is lost: " + std::to_string(cars));
    const auto known = list.cuts();
    const auto paper = list.paper();
    list.adopt(known, paper);
    check(list.cars_known() && list.cuts() == known && list.paper() == paper, "a list of the server's with its cars");
    list.adopt(known, {});
    check(!list.cars_known() && list.cuts() == known, "... and with none");
    list.set_cars(1, 2);
    check(list.cuts()[1].cars == 2 && list.cuts().size() == 2, "its cars are changed by hand");
    list.add();
    check(list.cuts().size() == 3 && list.cuts()[2].cars == 1, "a cut is added");
    list.clear();
    check(list.cuts().empty(), "cleared");

    // Changed faster than the server answers: its answers to the first changes do not undo the later ones. A server that
    // says which list it has taken, and one before 2027-01-01. A car's name and a cut's words are longer than what the
    // server keeps of them.
    for (const bool says : {true, false}) {
        const std::string word = says ? "" : " (an older server)";
        const char* const name = "вагон с именем длиннее, чем помещается в строке листа";
        dispatch::SortingList quick;
        quick.take({car("1", "А", "", 0), car(name, "Станция с длинным названием-Сортировочная, грузовой двор", "уголь каменный марки Д-длиннопламенный", 0), car("3", "А", "", 0)}, {.car_mm = 14000});
        const auto answer = [&](const sg::HumpAsk& ask) { // what the server has then
            sg::HumpAsk read;
            check(sg::hump_ask_from(sg::hump_ask_text(ask), read).empty() && (ask.cuts.size() < 3 || read.cuts != ask.cuts), "it reads, with the long texts cut" + word);
            sg::HumpView view;
            view.list = read.cuts;
            view.paper = read.paper;
            view.taken = says ? read.number : 0;
            return view;
        };
        const auto first = answer(quick.sent(0.0));
        quick.set_track(1, "27");
        const auto second = answer(quick.sent(0.1));
        quick.set_track(0, "28");
        const auto third = answer(quick.sent(0.2));
        const auto own = quick.cuts();
        check(!quick.heard(first, 0.5) && !quick.heard(second, 0.55) && quick.cuts() == own, "an answer to a change before the last one undoes nothing" + word);
        auto others = second; // «Замена», or another console, before the last change has come there
        others.list[0].track = "31";
        check(!quick.heard(others, 0.58) && quick.cuts() == own, "... nor does what the last one is to write over" + word);
        (void)quick.heard(third, 0.6);
        check(quick.cuts() == third.list && quick.cars_known(), "the last one answered: the list is as the server has it" + word);
        check(!quick.heard(third, 0.65), "... once" + word);
        others.taken = third.taken;
        check(quick.heard(others, 0.7) && quick.cuts() == others.list && quick.cars_known(), "what the server or another console has changed then is taken" + word);
        others.list[0].cars = 7;
        others.paper = {};
        check(quick.heard(others, 0.75) && quick.cuts() == others.list && !quick.cars_known(), "... a list with no cars too" + word);
        quick.set_track(0, "29");
        (void)quick.sent(1.0);
        const double long_ago = says ? 21.0 : 4.0;
        check(!quick.heard(others, long_ago - 0.1) && quick.heard(others, long_ago + 0.1), "a change the server has not answered for long is not waited for" + word);
    }
}

// What is written of the cars and the cuts by hand.
void marks() {
    dispatch::SortingList list;
    using Field = dispatch::SortingList::Field;
    list.take({{.number = "1", .to = "А", .marks = "ЛВ"}, {.number = "2", .to = "А", .marks = "ЛВ КТС"}, {.number = "3", .to = "Б", .marks = "СЖ"}, {.number = "4", .to = "В"}}, {.car_mm = 14000});
    check(list.mark(0) == "ЛВ КТС" && list.mark(1) == "СЖ" && list.mark(2).empty() && !list.cuts()[0].mark, "a cut's mark is its cars' marks: " + list.mark(0));
    list.set_mark(0, "ЗМЧ");
    check(list.mark(0) == "ЗМЧ" && list.cuts()[0].mark, "... or what is written");
    list.set_mark(0, "ЛВ КТС");
    check(!list.cuts()[0].mark, "written the same as it was: not by hand any more");
    list.set_car(3, Field::marks, "ДБ НВ");
    check(list.mark(2) == "ДБ НВ", "a car's marks corrected");
    list.set_car(0, Field::roll, "Х");
    check(!list.paper().cars[0].roll, "the letter it has already is not kept as written");
    list.set_car(0, Field::roll, "");
    check(list.paper().cars[0].roll && list.paper().cars[0].roll->empty(), "a blank written over it is");
    list.set_car(1, Field::note, "к весам");
    check(list.paper().cars[1].note == "к весам", "a car's note");
    list.set_mark(1, "ЗМЧ");
    list.remove(1);
    check(list.cuts().size() == 2 && list.mark(0) == "ЛВ КТС ЗМЧ", "what is written of a cut goes with it into another: " + list.mark(0));
    list.set_cars(0, 4);
    check(list.cuts().size() == 1 && list.mark(0) == "ЛВ КТС ЗМЧ ДБ НВ", "... and when it is taken in by the number of cars: " + list.mark(0));
}

// A train humped while its tracks are typed, struck out, put in, and its list corrected, all of it late both ways. What
// the server uncouples is the rows of the list, one after another, and each cut goes where the list has it. `older`: the
// console and the server do not number the lists.
void humped(const unsigned seed, const bool loads, const bool older) {
    auto built = sg::build(tests::yard_plan());
    if (!built.ok()) return check(false, "the yard is built: " + built.error);
    auto& in = *built.infra;
    in.set_humps(sg::derive_humps({{"Горка", {}}}, in, tests::places(in), nullptr));
    const auto& hump = in.humps.front();
    const sg::World world(built.infra, sg::game_settings(), 7);
    auto state = world.state();
    state.signals[ix(hump.approaches.front().signal)].hump = sg::Aspect::yellow_green;
    sg::HumpControl control(in, 0);
    using W = sg::HumpAsk::What;
    std::mt19937 random(seed);
    const auto any = [&](const int from, const int to) { return std::uniform_int_distribution<int>(from, to)(random); };
    const std::string word = std::string(loads ? "loaded and typed, " : "typed, ") + (older ? "no numbers, " : "") + std::to_string(seed) + ": ";

    // The console.
    dispatch::SortingList list;
    sg::HumpView seen;
    std::optional<sg::HumpView> sent;
    std::deque<std::pair<int, std::string>> up, down; // the tick it comes at
    int tick = 0;
    const auto send = [&](const sg::HumpAsk& a) { up.emplace_back(std::max(up.empty() ? 0 : up.back().first, tick + any(0, 3)), sg::hump_ask_text(a)); };
    const auto ask = [&](const W what, const std::string& track = {}, const bool on = false) { send({.what = what, .track = track, .on = on, .cuts = {}, .paper = {}}); };
    const auto send_list = [&] {
        auto a = list.sent(tick * 0.1);
        if (older) a.number = a.written = 0;
        send(a);
    };
    const auto track = [&] { return std::to_string(any(1, 4)); };

    // The train: cars with numbers of their own, those at the hump first; a cut let go is on its way for some ticks.
    const int cars = any(6, 60);
    std::vector<sg::HumpCar> made;
    for (int i = 0, to = 0; i < cars; ++i) {
        if (any(0, 2) == 0) to = any(0, 5);
        made.push_back({.number = std::to_string(61'000'000 + i), .to = "станция " + std::to_string(to), .roll = {}});
    }
    struct Cut {
        int first = 0, cars = 0, age = 0;
        std::string track; // it has gone to
        std::uint32_t number = 0;
        bool astray = false;
    };
    std::vector<Cut> cuts;
    int gone = 0, head = 0; // the train's first car; for so many ticks it has been so
    bool on_hump = false, wait = false;
    const auto body_id = [](const int car) { return static_cast<std::uint64_t>(1000 + car); };

    list.take(made, {.number = "2001", .car_mm = 14000});
    send_list();
    ask(W::uncouple, {}, true);
    const int quiet = any(150, 500); // from then on nobody changes anything but types what is still to go
    int asked_at = 0;
    for (; tick < 4000 && (gone < cars || cuts.back().track.empty() || tick < asked_at + 45); ++tick) {
        ++state.tick;
        // The console.
        while (!down.empty() && down.front().first <= tick) {
            check(sg::hump_view_from(down.front().second, in, seen).empty(), word + "a view reads");
            down.pop_front();
            if (any(0, 1) == 0) (void)list.heard(seen, tick * 0.1); // the console looks once a frame: one may be passed over
        }
        if (seen.rolled >= 0) (void)list.heard(seen, tick * 0.1);
        // (A console that does not number its lists is shown its own for a step, and does not know this word.)
        if (!older) for (const auto& [at, had] : seen.planned)
            check(at >= 0 && at < std::ssize(seen.list) && !had.empty() && seen.list[static_cast<std::size_t>(at)].track != had, word + "a row typed over is one of the list and has another track");
        const auto rows = static_cast<int>(list.cuts().size()), rolled = std::max(0, seen.rolled); // -1: nothing heard yet
        const bool late = tick >= quiet || cars - gone < 12; // all gone, the list is paper: what is changed then is not checked
        if (!late && any(0, 3) == 0) {
            asked_at = tick;
            const int row = any(0, 9) == 0 ? any(0, rows - 1) : std::min(rows - 1, rolled + any(0, 5)); // now and then one that has gone
            switch (any(0, loads ? 7 : 11)) {
            case 0:
            case 1: ask(W::add, track()); break;
            case 2:
                list.set_track(static_cast<std::size_t>(row), any(0, 9) == 0 ? "77" : track());
                send_list();
                break;
            case 3:
                list.set_cars(static_cast<std::size_t>(row), std::max(1, list.cuts()[static_cast<std::size_t>(row)].cars + any(-3, 3)));
                send_list();
                break;
            case 4:
                if (rows > 1) list.remove(static_cast<std::size_t>(row)), send_list();
                break;
            case 5:
                list.set_mark(static_cast<std::size_t>(row), "ЗМЧ");
                send_list();
                break;
            case 6: ask(W::clear); break;
            case 7:
                ask(W::replace_down);
                ask(W::replace_up, track()); // in the place of the first, or before it under «00»
                break;
            case 8:
                ask(W::replace_down);
                ask(W::replace_up);
                break;
            default: ask(W::add, track()); break;
            }
            if (loads && any(0, 15) == 0 && std::all_of(list.cuts().begin() + std::min(rolled, rows), list.cuts().end(), [&](const auto& c) { return !c.track.empty() && c.track != "77"; })) {
                sg::HumpAsk a;
                a.what = W::program;
                a.row = rolled;
                a.rolled = older ? -1 : rolled;
                send(a);
            }
        }
        if (late && seen.queue.empty() && up.empty() && down.empty() && gone < cars && any(0, 4) == 0) ask(W::add, track()), asked_at = tick;
        // What a console says is told between two steps; not in the one in which cars have just been let go.
        bool told = false;
        while (!wait && !up.empty() && up.front().first <= tick) {
            sg::HumpAsk a;
            check(sg::hump_ask_from(up.front().second, a).empty(), word + "a word reads");
            up.pop_front();
            // A loaded cut's «Замена» under «00» puts in one that is not of the list: the shunter's to uncouple.
            // One with no track on the way: the console has no button for it, as far as it has seen.
            control.ask({.what = W::watch, .track = {}, .cuts = {}, .paper = {}}, state.tick); // the list is its own again, not the one asked for
            if (const auto& its = control.view().list; a.what == W::program && std::any_of(its.begin() + std::min<std::ptrdiff_t>(a.row, std::ssize(its)), its.end(), [](const auto& c) { return c.track.empty() || c.track == "77"; })) continue;
            // An older one does not say what it has seen gone: such a cut would be loaded anew.
            if (a.what == W::program && a.rolled < 0 && a.row < control.view().rolled) continue;
            if (loads && a.what == W::replace_up && control.view().zero) a.track.clear(), control.ask({.what = W::watch, .track = {}, .cuts = {}, .paper = {}}, state.tick);
            else control.ask(a, state.tick);
            told = true;
        }
        wait = false;
        // The cars.
        ++head;
        if (gone < cars && head > 4 && !control.view().queue.empty() && std::all_of(cuts.begin(), cuts.end(), [](const Cut& c) { return c.number != 0; }) && any(0, 9) == 0) on_hump = true;
        sg::HumpCars there;
        there.on_track.assign(hump.tracks.size(), 0);
        for (auto& c : cuts) {
            if (c.age > 24) continue;
            sg::HumpCars::Body b{.lead = body_id(c.first), .sections = {}, .standing = false, .engine = false, .cars = c.cars};
            if (c.age < 4 && c.number == 0) b.sections = {hump.approaches.front().section};
            else if (c.age < 20 || c.track.empty()) b.sections = {hump.gate};
            else {
                const auto to = std::find_if(hump.tracks.begin(), hump.tracks.end(), [&](const auto& t) { return t.number == c.track; });
                b.sections = {to->section};
            }
            ++c.age;
            there.bodies.push_back(std::move(b));
        }
        if (gone < cars) {
            sg::HumpCars::Body b{.lead = body_id(gone), .sections = {hump.approaches.front().section}, .standing = false, .engine = true, .cars = cars - gone};
            if (on_hump) b.sections.insert(b.sections.begin(), hump.gate);
            there.bodies.push_back(std::move(b));
        }
        const auto step = control.step(state, there);
        const auto view = control.view();
        for (auto& c : cuts)
            for (const auto& shown_cut : view.cuts)
                if (c.age > 0 && c.track.empty() && shown_cut.number == static_cast<std::uint32_t>(&c - cuts.data() + 1)) {
                    c.astray = shown_cut.track.empty(); // the program was emptied before it came
                    c.track = c.astray ? track() : shown_cut.track;
                    c.number = shown_cut.number;
                }
        // The program is the list's next rows, with their tracks; their first car is the train's.
        if (!told && view.list.size() > 0) {
            std::int32_t last = view.rolled - 1;
            bool good = true;
            for (const auto& t : view.queue) {
                if (t.row < 0) continue;
                good = good && t.row > last && static_cast<std::size_t>(t.row) < view.list.size() && view.list[static_cast<std::size_t>(t.row)].track == t.track;
                last = t.row;
            }
            check(good, word + "the program is not the list's rows at tick " + std::to_string(tick));
            if (!good) return;
        }
        if (step.uncouple && step.uncouple->lead == body_id(gone) && head > 6 && (!on_hump || !view.cuts.empty()) && any(0, 3) == 0) {
            cuts.push_back({.first = gone, .cars = step.uncouple->cars, .number = on_hump ? 1u : 0u});
            gone += step.uncouple->cars;
            head = 0;
            on_hump = false;
            wait = true;
        }
        if (shown) {
            std::string cuts_now, tasks;
            for (const auto& c : view.list) cuts_now += " " + c.track + "x" + std::to_string(c.cars);
            for (const auto& t : view.queue) tasks += " " + std::to_string(t.row + 1) + ":" + t.track;
            std::printf("%d: %zu cuts of %d cars gone, number %u, rolled %d; list%s; program%s%s\n", tick, cuts.size(), gone, view.gone, view.rolled, cuts_now.c_str(), tasks.c_str(), told ? "; told" : "");
        }
        if (!sent || *sent != view) {
            const bool whole = !sent || sent->list != view.list || sent->paper != view.paper;
            auto told_now = view;
            if (older) told_now.taken = told_now.written = 0;
            down.emplace_back(std::max(down.empty() ? 0 : down.back().first, tick + any(0, 3)), sg::hump_view_text(told_now, in, whole));
            sent = view;
        }
    }
    const auto& end = control.view();
    check(gone == cars && tick < 4000, word + "the whole train has gone: " + std::to_string(gone) + " of " + std::to_string(cars));
    check(list.cuts() == end.list && list.paper() == end.paper, word + "the console has the server's list");
    check(end.list.size() == cuts.size(), word + std::to_string(end.list.size()) + " rows, " + std::to_string(cuts.size()) + " cuts");
    std::vector<std::pair<std::int32_t, std::string>> went;
    for (std::size_t i = 0; i < std::min(end.list.size(), cuts.size()); ++i)
        if (cuts[i].astray && end.list[i].track != cuts[i].track) went.emplace_back(static_cast<std::int32_t>(i), cuts[i].track);
    check(end.went == went, word + "those with no task have gone elsewhere, as the list says: " + std::to_string(end.went.size()) + " of " + std::to_string(went.size()));
    for (std::size_t i = 0; i < std::min(end.list.size(), cuts.size()); ++i)
        check(end.list[i].cars == cuts[i].cars && (cuts[i].astray || end.list[i].track == cuts[i].track) && end.list[i].last == made[static_cast<std::size_t>(cuts[i].first + cuts[i].cars - 1)].number,
              word + "row " + std::to_string(i + 1) + ": " + end.list[i].track + " x" + std::to_string(end.list[i].cars) + ", gone " + cuts[i].track + " x" + std::to_string(cuts[i].cars));
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    shown = argc > 1;
    diagram_of(false);
    diagram_of(true);
    cars_by_retarders(false);
    cars_by_retarders(true);
    blocks_of(false);
    blocks_of(true);
    hotkeys();
    arrows();
    presses();
    list();
    marks();
    const auto last = argc > 3 ? static_cast<unsigned>(std::atoi(argv[3])) : 400u;
    const auto one = argc > 2 ? static_cast<unsigned>(std::atoi(argv[2])) : 0u; // ... and the humping with this seed
    for (unsigned seed = one == 0 ? 1 : one; seed <= (one == 0 || argc > 3 ? last : one) && failures < 20; ++seed) humped(seed, seed % 4 == 0, seed % 3 == 0);
    if (failures == 0) std::printf("the hump's console: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
