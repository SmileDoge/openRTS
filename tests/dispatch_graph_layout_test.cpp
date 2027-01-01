// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The ГИД's rows and the line's mini-diagram beside it (dispatch/graph.hpp),
// laid out in ImGui frames with no window shown (the frame is built, not
// drawn): a line of many stations at «Высота: все станции по окну» keeps
// its rows apart and scrolls, the wheel scrolls it there too; the
// mini-diagram's plates stand on the graph's rows at every height and
// scroll with them, never over one another, its block sections are drawn
// only in the room between two plates, the trains' badges never lie on
// each other or on a plate; a line of four stations still has them all.
// And the ГИД in work (dispatch/line_desk.hpp, GraphDesk) over the
// trainer's line: a possession put by the ДНЦ is drawn where it is (a
// parallelogram leaning by its track's parity, a rectangle over an opened
// station's tracks, a bar on a folded one's axis), a click on it opens its
// card; a warning is a band over its kilometres with a plate of its speed;
// the times a dispatcher types.
// And the stretches' cells under a station's diagram (dispatch/blocks.hpp,
// draw_cells), made anew each frame as the desk makes them: each button is
// clicked by the mouse; and the desk's «Смена направления» there, pressed
// twice (chosen, then confirmed) by one who is alone on the line.

#ifdef OPENRTS_WITH_ROUTES
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/simulation/track_network.hpp>
#endif
#include <openrts/dispatch/desk.hpp>
#include <openrts/dispatch/graph.hpp>
#include <openrts/dispatch/line_desk.hpp>
#include <openrts/dispatch/why_block.hpp>
#include <openrts/etsng/etsng.hpp>
#include <openrts/signalling/graph_marks.hpp>
#include <openrts/signalling/sim/local_session.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace {

namespace diagram = openrts::diagram;
using namespace openrts::dispatch;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

bool overlap(const ImRect& a, const ImRect& b) {
    return a.Min.x < b.Max.x && b.Min.x < a.Max.x && a.Min.y < b.Max.y && b.Min.y < a.Max.y;
}

// A line like Uspensk's: 27 stations, some of them close (a junction's two yards).
GraphView long_line() {
    GraphView view;
    const double kms[] = {0.0, 3.1, 4.0, 6.2, 7.0, 11.5, 15.8, 21.0, 26.3, 31.0, 34.2, 34.9, 35.6, 41.0,
                          47.5, 52.1, 57.0, 57.8, 63.3, 69.0, 74.4, 78.1, 83.0, 88.6, 93.0, 99.5, 104.0};
    for (std::size_t i = 0; i < std::size(kms); ++i) {
        GraphStation s;
        s.name = i == 0 ? "ППЖТ Леспромхоз (УЖД) с очень длинным названием" : "Станция " + std::to_string(i + 1);
        s.km = kms[i];
        s.control = "никто";
        s.tracks = {"I", "II", "3"};
        view.stations.push_back(std::move(s));
    }
    view.begin = 7 * 60.0 + 8.0;
    view.end = 8 * 60.0 + 8.0;
    view.now = 7 * 60.0 + 53.0;
    return view;
}

GraphMini mini_of(const GraphView& view) {
    GraphMini mini;
    mini.stations = view.stations;
    for (std::size_t i = 0; i + 1 < view.stations.size(); ++i) mini.blocks.push_back(static_cast<int>(2 + i % 5));
    return mini;
}

void add_trains(GraphMini& mini) {
    const auto on_stretch = [&](const char* number, const int stretch, const char* track, const int block) {
        GraphMiniTrain t;
        t.number = number;
        t.stretch = stretch;
        t.track = track;
        t.block = block;
        t.delay = "+5";
        mini.trains.push_back(t);
    };
    const auto at_station = [&](const char* number, const std::string& station, const char* track) {
        GraphMiniTrain t;
        t.number = number;
        t.station = station;
        t.track = track;
        mini.trains.push_back(t);
    };
    // Close together: two stretches side by side, a station between them, two trains on one track.
    on_stretch("2406", 0, "II", 0);
    on_stretch("2408", 0, "II", 1);
    on_stretch("2403", 0, "I", 1);
    at_station("6812", mini.stations[1].name, "4П");
    on_stretch("2410", 1, "II", 0);
    at_station("2405", mini.stations[2].name, "3П");
    on_stretch("6811", 10, "I", 0);
    on_stretch("6813", 11, "I", 0);
    at_station("6815", mini.stations[11].name, "IП");
}

struct Frame {
    ImVec2 graph_origin;
    ImVec2 graph_size;
    ImVec2 mini_origin;
    ImVec2 mini_size;
    GraphMiniLayout layout;
};

// One frame: the graph in a window `width` × `height` and the mini-diagram beside it, as the ГИД's window has them.
Frame frame(GraphView& view, GraphMini& mini, const float width, const float height) {
    Frame f;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0.0f, 0.0f});
    ImGui::SetNextWindowSize({width, height});
    ImGui::Begin("graph", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    Context context;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float mini_w = 330.0f;
    f.graph_origin = ImGui::GetCursorScreenPos();
    f.graph_size = {avail.x - mini_w - ImGui::GetStyle().ItemSpacing.x, avail.y};
    draw_graph(view, context, f.graph_size);
    ImGui::SameLine();
    f.mini_origin = ImGui::GetCursorScreenPos();
    f.mini_size = {mini_w, avail.y};
    draw_graph_mini(mini, context, f.mini_size, &view);
    f.layout = graph_mini_layout(mini, context, f.mini_origin, f.mini_size, &view.rows);
    ImGui::End();
    ImGui::Render();
    return f;
}

// The rows of the graph: one a station, never nearer than the least gap.
void check_rows(const GraphView& view, const std::string& what) {
    const GraphRows& rows = view.rows;
    check(rows.first.size() == view.stations.size() && rows.last.size() == view.stations.size(), what + ": a row for each station");
    for (std::size_t i = 0; i + 1 < rows.first.size() && i + 1 < rows.last.size(); ++i)
        check(rows.first[i + 1] - rows.last[i] >= graph_station_gap - 0.01f,
              what + ": stations " + std::to_string(i + 1) + " and " + std::to_string(i + 2) + " are " + std::to_string(rows.first[i + 1] - rows.last[i]) + " px apart");
    check(rows.bottom > rows.top && std::abs(rows.shown - (rows.bottom - rows.top)) < 0.5f, what + ": the rows' part of the window");
}

// The mini-diagram on the graph's rows: each plate on its station's line, none over another, the
// block sections between them, the badges clear of each other and of the plates.
void check_mini(const GraphView& view, const GraphMini& mini, const GraphMiniLayout& lay, const std::string& what) {
    const GraphRows& rows = view.rows;
    check(lay.plates.size() == mini.stations.size(), what + ": a plate for each station");
    check(std::abs(lay.top - rows.top) < 0.5f && std::abs(lay.bottom - rows.bottom) < 0.5f, what + ": the mini-diagram's rows are the graph's");
    for (std::size_t i = 0; i < lay.plates.size() && i < rows.first.size(); ++i) {
        const float line = (rows.first[i] + rows.last[i]) / 2;
        check(std::abs(lay.plates[i].GetCenter().y - line) <= 0.5f,
              what + ": plate " + std::to_string(i + 1) + " at " + std::to_string(lay.plates[i].GetCenter().y) + ", its line at " + std::to_string(line));
        check(lay.plates[i].Min.y <= rows.first[i] && lay.plates[i].Max.y >= rows.last[i], what + ": plate " + std::to_string(i + 1) + " over its tracks");
        if (i + 1 < lay.plates.size()) check(lay.plates[i].Max.y <= lay.plates[i + 1].Min.y, what + ": plates " + std::to_string(i + 1) + " and " + std::to_string(i + 2) + " apart");
    }
    check(lay.stretches.size() + 1 == lay.plates.size(), what + ": a stretch between each two plates");
    for (std::size_t i = 0; i < lay.stretches.size() && i + 1 < lay.plates.size(); ++i) {
        const auto& s = lay.stretches[i];
        if (s.shown == GraphMiniLayout::Blocks::none) continue;
        check(s.top >= lay.plates[i].Max.y && s.bottom <= lay.plates[i + 1].Min.y && s.bottom > s.top,
              what + ": stretch " + std::to_string(i + 1) + "'s sections lie between its plates");
        if (s.shown == GraphMiniLayout::Blocks::all)
            check((s.bottom - s.top - 8.0f) / static_cast<float>(s.blocks) >= 10.0f, what + ": stretch " + std::to_string(i + 1) + "'s sections drawn in full have room");
    }
    std::vector<std::size_t> drawn;
    for (std::size_t k = 0; k < lay.badges.size(); ++k)
        if (lay.badges[k].GetWidth() > 0.0f) drawn.push_back(k);
    check(drawn.size() == mini.trains.size(), what + ": every train has its badge");
    for (std::size_t a = 0; a < drawn.size(); ++a) {
        const ImRect& r = lay.badges[drawn[a]];
        for (std::size_t b = a + 1; b < drawn.size(); ++b)
            check(!overlap(r, lay.badges[drawn[b]]), what + ": badges of " + mini.trains[drawn[a]].number + " and " + mini.trains[drawn[b]].number + " apart");
        for (std::size_t p = 0; p < lay.plates.size(); ++p)
            check(!overlap(r, lay.plates[p]), what + ": the badge of " + mini.trains[drawn[a]].number + " off plate " + std::to_string(p + 1));
    }
}

namespace sg = openrts::signalling;
namespace sim = openrts::signalling::sim;

void test_typed_times() {
    check(typed_clock("12:42") == 762 && typed_clock("9:05") == 545 && typed_clock(" 09.05 ") == 545 && typed_clock("1242") == 762 && typed_clock("905") == 545 && typed_clock("0:00") == 0,
          "times as they are typed");
    for (const char* bad : {"", "12", "12:", ":30", "25:10", "12:60", "12:5", "abc", "12:42x", "12:42:30"})
        check(!typed_clock(bad), std::string("«") + bad + "» is no time");
    check(clock_near(12 * 60, 725.0) == 720.0 && clock_near(5, 1435.0) == 1445.0 && clock_near(1435, 1445.0) == 1435.0, "the nearest such moment, over midnight too");
    check(clock_after(13 * 60, 720.0) == 780.0 && clock_after(10, 1430.0) == 1450.0 && clock_after(720, 720.0) == 2160.0, "the first such moment after");
    check(odd_track("I", -1) && !odd_track("II", +1) && odd_track("III", -1) && odd_track("1", 0) && !odd_track("4", 0) && !odd_track("главный", -1), "a track's parity by its name, then by its way");
}

// A console's ГИД alone in its window, over a session of the trainer's line.
struct Console {
    sim::LocalSession session;
    Client client;
    GraphDesk desk;
    Console(sim::Simulator& simulator, const sg::Role role, const sg::StationId station) : session(simulator, role, station), client(session), desk(client) {}
    void draw(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            client.pump();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            ImGui::SetNextWindowSize({1500.0f, 800.0f});
            desk.draw(Fonts{}, 0.0);
            ImGui::Render();
        }
    }
    void click(const ImVec2 at) {
        auto& io = ImGui::GetIO();
        io.AddMousePosEvent(at.x, at.y);
        draw(2);
        io.AddMouseButtonEvent(0, true);
        draw();
        io.AddMouseButtonEvent(0, false);
        draw(2);
    }
};

// Words typed where the keyboard is, and Enter.
void type(Console& console, const char* text) {
    auto& io = ImGui::GetIO();
    if (text[0] != '\0') io.AddInputCharactersUTF8(text);
    console.draw(2);
    io.AddKeyEvent(ImGuiKey_Enter, true);
    console.draw();
    io.AddKeyEvent(ImGuiKey_Enter, false);
    console.draw(2);
}

ImVec2 middle(const GraphShape& s) {
    return {(s.quad[0].x + s.quad[2].x) / 2, (s.quad[0].y + s.quad[2].y) / 2};
}

bool popup_open() {
    return ImGui::GetCurrentContext()->OpenPopupStack.Size > 0;
}

void test_desk() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    check(loaded.ok(), "the trainer's line reads: " + loaded.error);
    if (!loaded.ok()) return;
    // A line with nobody's train on the graph: what is clicked is the possession.
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    Console dnc(simulator, sg::Role::dnc, sg::StationId::none);
    Console dsp(simulator, sg::Role::dsp, in.station("Берёзово"));
    dnc.draw(2);
    const auto clock = [&](const int minutes) { return graph_time_text(static_cast<double>(simulator.start_s()) / 60.0 + minutes); };
    const auto put = [&](Console& who, const std::string& place, const std::string& tracks, const int from, const int to) {
        who.desk.perform("graph.window.put:" + clock(from) + "|" + clock(to) + "|" + place + "|" + tracks + "|работы");
        dnc.draw(2);
        dsp.draw(2);
    };
    put(dnc, "Берёзово — Липовая", "I", 0, 12);
    put(dnc, "Берёзово — Липовая", "II", 0, 12);
    put(dnc, "Берёзово", "3", 0, 10);
    put(dsp, "Берёзово", "5", 0, 10);
    for (auto* console : {&dnc, &dsp}) {
        const std::string who = console == &dnc ? "ДНЦ" : "ДСП";
        console->desk.perform("graph.span:30");
        console->draw(2);
        const auto& view = console->desk.view();
        check(view.windows.size() == 3 && view.shapes.size() == 3, who + ": three possessions on the graph, the ДСП's own is refused: " + std::to_string(view.windows.size()));
        if (view.shapes.size() != 3) return;
        const auto& odd = view.shapes[0].quad;
        const auto& even = view.shapes[1].quad;
        check(odd[0].x < odd[3].x && odd[1].x < odd[2].x, who + ": the odd track's leans like «\\»");
        check(even[0].x > even[3].x && even[1].x > even[2].x, who + ": the even track's leans like «/»");
        const auto& axis = view.shapes[2].quad;
        check(axis[2].y - axis[1].y < 20.0f && std::abs((axis[1].y + axis[2].y) / 2 - view.rows.first[1]) < 1.0f, who + ": a bar on the folded station's axis");
        console->desk.perform("graph.open:Берёзово");
        console->draw(2);
        const auto& opened = console->desk.view();
        const auto& box = opened.shapes[2].quad;
        std::size_t third = 0;
        for (std::size_t i = 0; i < opened.stations[1].tracks.size(); ++i)
            if (opened.stations[1].tracks[i] == "3") third = i;
        const float line = opened.rows.first[1] + static_cast<float>(third) * opened.track_step;
        check(opened.stations[1].opened && box[0].y < line && line < box[2].y && box[2].y - box[0].y < opened.track_step + 1.0f, who + ": a rectangle over track 3 of the opened station");
        // A click on the parallelogram: its card. The ДНЦ ends it, the ДСП does not.
        const auto serial = console->desk.note_serial;
        console->click(middle(opened.shapes[1]));
        check(console->desk.note_serial == serial + 1 && console->desk.note.find("II") != std::string::npos && console->desk.note.find("работы") != std::string::npos,
              who + ": a click opens the possession's card: " + console->desk.note);
        check(console->desk.view().selected == "window:1" && popup_open(), who + ": and it is the chosen one, its card over the graph");
        console->click({5.0f, 795.0f}); // beside: the card closes
        check(!popup_open(), who + ": a click beside closes it");
        console->desk.perform("graph.fold:Берёзово");
    }
    // Several tracks of a station: a rectangle over each run of them; the whole station: one over all.
    dnc.desk.perform("graph.open:Берёзово");
    const auto tracks = dnc.desk.view().stations[1].tracks;
    check(tracks.size() >= 4, "Берёзово has its tracks");
    put(dnc, "Берёзово", tracks[0] + "," + tracks[1] + "," + tracks[3], 0, 8);
    put(dnc, "Берёзово", "", 0, 9);
    const auto count = [&](const std::size_t window) {
        int n = 0;
        for (const auto& s : dnc.desk.view().shapes) n += s.index == window ? 1 : 0;
        return n;
    };
    check(dnc.desk.view().windows.size() == 5 && count(3) == 2 && count(4) == 1, "tracks side by side are under one rectangle, the others under their own");
    // Ended early: the shape is shorter, and both see it.
    for (int i = 0; i < 5 * 60 * sg::ticks_per_second; ++i) {
        dnc.session.on_step(simulator.step());
        dsp.session.on_step(simulator.last());
    }
    dnc.draw(2);
    const auto before = dnc.desk.view().windows[0].end;
    dnc.desk.perform("graph.mark.end:1");
    dnc.draw(2);
    dsp.draw(2);
    check(dnc.desk.view().windows[0].end < before - 6.0 && std::abs(dnc.desk.view().windows[0].end - *dnc.desk.view().now) < 0.1 && dsp.desk.view().windows[0].end == dnc.desk.view().windows[0].end,
          "ended early: it ends at «сейчас» on both graphs");
    dsp.desk.perform("graph.mark.take:1");
    dnc.draw(2);
    check(dnc.desk.view().windows.size() == 5, "the ДСП takes none off");
    dnc.desk.perform("graph.mark.take:1");
    dnc.draw(2);
    dsp.draw(2);
    check(dnc.desk.view().windows.size() == 4 && dsp.desk.view().windows.size() == 4, "the ДНЦ does, from both graphs");
    // A warning: a band over its kilometres, never thinner than can be seen; its plate opens its card.
    dnc.desk.perform("graph.warning.put:" + clock(2) + "||Берёзово — Липовая|I|12.3|12.6|40|просадка пути");
    dnc.desk.perform("graph.warning.put:" + clock(2) + "|" + clock(20) + "|Берёзово|3|8.4|8.5|25|");
    dsp.desk.perform("graph.warning.put:" + clock(2) + "||Берёзово — Липовая|II|12.3|12.6|40|");
    dnc.draw(2);
    dsp.draw(2);
    for (auto* console : {&dnc, &dsp}) {
        const auto& view = console->desk.view();
        check(view.limits.size() == 2 && view.limit_plates.size() == 2 && !view.limits[0].end && view.limits[1].end, "two warnings on the graph, the ДСП's own is refused");
        if (view.limits.size() != 2 || view.limit_plates.size() != 2) return;
        const ImRect band = view.limit_bands[0].second;
        const auto y = [&](const double km) {
            const float top = view.rows.last[1], bottom = view.rows.first[2];
            return top + static_cast<float>((km - 7.4) / (16.5 - 7.4)) * (bottom - top);
        };
        check(std::abs((band.Min.y + band.Max.y) / 2 - y(11.4)) < 1.5f && band.GetHeight() >= 5.0f, "the band is over its kilometres: " + std::to_string(band.Min.y) + " " + std::to_string(y(11.4)));
        check(view.limits[0].text == "I · 40" && view.limits[1].text == "3 · 25", "its plate says the track and the speed");
        const auto serial = console->desk.note_serial;
        const ImVec2 plate = view.limit_plates[0].second.GetCenter();
        console->click(plate);
        check(console->desk.note_serial == serial + 1 && console->desk.note.find("40") != std::string::npos && console->desk.view().selected == "limit:0", "a click on it opens its card: " + console->desk.note);
        console->click({5.0f, 795.0f});
    }
    // The form and the list are drawn for both seats; the ДСП has no form.
    dnc.desk.perform("graph.works");
    dsp.desk.perform("graph.works");
    dnc.desk.perform("graph.window.ask:" + clock(30) + "|Берёзово — Липовая|I");
    dsp.desk.perform("graph.window.ask:" + clock(30) + "|Берёзово|3");
    const auto window = [](const char* id) {
        for (const auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(id) != std::string::npos) return true;
        return false;
    };
    dnc.draw(3);
    check(window("###graph_form") && window("###graph_works"), "the ДНЦ has the form and the list");
    const auto windows = dnc.desk.view().windows.size();
    type(dnc, "смена стрелки");
    check(!window("###graph_form") && dnc.desk.view().windows.size() == windows + 1 && dnc.client.marks.back().text == "смена стрелки" &&
              dnc.client.marks.back().until - dnc.client.marks.back().tick == 60u * 60u * static_cast<sg::Tick>(sg::ticks_per_second),
          "its Enter puts the possession for the hour it offers, with the words typed");
    dnc.desk.perform("graph.warning.ask:" + clock(30) + "|Берёзово — Липовая|I");
    dnc.draw(3);
    check(window("###graph_form"), "and a warning's");
    type(dnc, "просадка");
    check(dnc.desk.view().limits.size() == 3 && dnc.client.marks.back().until == 0 && dnc.client.marks.back().speed_kmh == 40 && dnc.client.marks.back().text == "просадка",
          "a warning is put until it is ended");
    dsp.draw(3);
    check(!window("###graph_form") && window("###graph_works"), "the ДСП has the list alone");
}

// A train's mark by hand on the graph: its ring, its thread, the train's card and its schedule.
void test_desk_hand() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    // It stands at Берёзово from the start: nothing has marked its arrival.
    std::erase_if(scenario.trains, [](const sim::TrainPlan& t) { return t.where.empty(); });
    check(scenario.trains.size() == 1, "the trainer's line has one unit that stands from the start");
    if (scenario.trains.size() != 1) return;
    auto& train = scenario.trains.front();
    train.number = "2501";
    train.kind = 1;
    train.where = "Берёзово:3П";
    train.stops = {{"Берёзово", 100'000}};
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    Console dsp(simulator, sg::Role::dsp, in.station("Берёзово"));
    Console far(simulator, sg::Role::dsp, in.station("Липовая"));
    for (int i = 0; i < 10 * 60 * sg::ticks_per_second; ++i) {
        dsp.session.on_step(simulator.step());
        far.session.on_step(simulator.last());
    }
    dsp.draw(2);
    far.draw(2);
    const auto clock = [&](const int minutes) { return graph_time_text(static_cast<double>(simulator.start_s()) / 60.0 + minutes); };
    const auto hands = [](const Console& c) {
        int n = 0;
        for (const auto& s : c.desk.view().signs) n += s.kind == "hand" ? 1 : 0;
        return n;
    };
    check(train_sheet(dsp.client, "2501").by_hand.empty(), "no operation by hand yet");
    far.desk.perform("graph.hand.put:" + clock(3) + "|Берёзово|3|2501|arrived");
    dsp.draw(2);
    check(hands(dsp) == 0, "another station's ДСП puts none here");
    dsp.desk.perform("graph.hand.put:" + clock(3) + "|Берёзово|3|2501|arrived");
    dsp.draw(2);
    far.draw(2);
    check(hands(dsp) == 1 && hands(far) == 1, "the station's own does, every console has its ring: " + std::to_string(hands(dsp)) + " " + std::to_string(hands(far)));
    const auto sheet = train_sheet(far.client, "2501");
    check(sheet.by_hand.find("ДСП станции Берёзово") != std::string::npos, "the train's card says who put it: " + sheet.by_hand);
    check(sheet.operation == "П", "its operation shortened: " + sheet.operation);
    bool noted = false;
    for (const auto& row : sheet.schedule) noted = noted || row.back().find("вручную") != std::string::npos;
    check(noted, "and so does its schedule's note");
    // The card: a button for each part, which opens in a window of its own, nothing in it scrolled.
    const auto window = [](const std::string& id) -> const ImGuiWindow* {
        for (const auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(id) != std::string::npos) return w;
        return nullptr;
    };
    far.desk.perform("graph.card:2501");
    far.draw(8); // its size settles
    panels().mini = false; // its window would lie over the card's
    far.draw(2);
    const auto* card = window("###train_sheet");
    check(card != nullptr && !card->ScrollbarX && !card->ScrollbarY, "the train's card is seen whole");
    if (card) {
        const float y = card->Pos.y + card->Size.y - card->WindowPadding.y - ImGui::GetFrameHeight() * 0.5f;
        const float from = card->Pos.x, to = card->Pos.x + card->Size.x;
        for (float x = from + 20.0f; x < to - 20.0f; x += 20.0f) far.click({x, y});
    }
    for (const char* page : {"schedule", "locomotive", "destinations", "consist", "cargo"}) {
        const auto* w = window(std::string("###train_page_") + page);
        check(w != nullptr && std::string(w->Name).starts_with("2501"), std::string("its button opens the window of the train's ") + page);
        check(w == nullptr || (!w->ScrollbarX && !w->ScrollbarY), std::string("nothing is scrolled in the window of the train's ") + page);
    }
    check(window("###train_page_warnings") == nullptr, "no warning on its way: no button for them");
    far.desk.perform("graph.card:2502");
    far.draw(2);
    check(window("###train_page_schedule") != nullptr && far.desk.page_train(GraphDesk::SheetPage::schedule) == "2501", "the window stays with its train when the card goes on to another");
    far.desk.perform("graph.page:schedule");
    far.draw(2);
    check(far.desk.page_train(GraphDesk::SheetPage::schedule) == "2502" && far.desk.page_train(GraphDesk::SheetPage::cargo) == "2501", "the other train's button turns its own window to that train, no other");
    // The legend's cross: the graph takes its room; «Вид» brings it back.
    const auto* legend = window("##legend");
    check(legend != nullptr, "the graph has its legend");
    if (legend) {
        const ImVec2 cross{ImGui::GetStyle().ItemSpacing.x + legend->Pos.x + legend->Size.x + ImGui::GetFontSize() * 0.5f, legend->Pos.y + ImGui::GetFontSize() * 0.5f};
        far.click(cross);
        far.draw(2);
        check(!panels().legend && window("##legend") == nullptr, "its cross closes it");
        panels().legend = true;
        far.draw(2);
        check(window("##legend") != nullptr, "and it is there again when it is asked for");
    }
    // The mini-diagram: a window of its own, closed by its cross.
    panels() = {};
    far.draw(3);
    const auto* mini = window("###graph_mini");
    check(mini != nullptr && mini->Name != nullptr && !mini->DockNode, "the mini-diagram is a window of its own");
    if (mini) {
        far.click({mini->Pos.x + mini->Size.x - ImGui::GetStyle().FramePadding.x - ImGui::GetFontSize() * 0.5f, mini->Pos.y + ImGui::GetFrameHeight() * 0.5f});
        far.draw(2);
        check(!panels().mini && window("###graph_mini") == nullptr, "its cross closes it");
        panels().mini = true;
        far.draw(2);
        check(window("###graph_mini") != nullptr, "and it is there again when it is asked for");
        panels().mini = false;
    }
    // Put again: the same mark, the last stands.
    dsp.desk.perform("graph.hand.put:" + clock(4) + "|Берёзово|3|2501|arrived");
    dsp.draw(2);
    check(hands(dsp) == 1, "put again it is the same mark");
    for (const auto& s : dsp.desk.view().signs)
        if (s.kind == "hand") check(std::abs(s.at.time - (static_cast<double>(simulator.start_s()) / 60.0 + 4)) < 0.01, "at its new time");
    // The form: what the server would refuse is said, not put.
    dsp.desk.perform("graph.hand.ask:" + clock(5) + "|Берёзово|3|2501|departed");
    dsp.draw(3);
    bool form = false;
    for (const auto* w : ImGui::GetCurrentContext()->Windows) form = form || (w->Active && std::string(w->Name).find("###graph_operations") != std::string::npos);
    check(form, "the ДСП has the form of a train's operations, in their tab");
    type(dsp, "");
    check(hands(dsp) == 2 && dsp.client.marks.back().event == sg::GraphEvent::Kind::departed, "its Enter puts the departure after the arrival");
    check(train_sheet(dsp.client, "2501").operation == "О", "the card has it");
    panels() = {};
}

// A server of level 14 as this program's console sees it.
struct OldServer final : sg::Session {
    sim::LocalSession session;
    sg::Hello told;
    OldServer(sim::Simulator& simulator, const sg::Role role, const sg::StationId station)
        : session(simulator, role, station, sim::SeatOf{.level = 14}), told(session.hello()) {
        told.level = 14;
    }
    const sg::Hello& hello() const override { return told; }
    bool connected() const override { return session.connected(); }
    std::uint64_t send(sg::CommandBody body, std::string reason, const std::uint64_t confirm) override { return session.send(std::move(body), std::move(reason), confirm); }
    void preview(const std::uint64_t id, const sg::SetRoute& request) override { session.preview(id, request); }
    void resync() override { session.resync(); }
    void voice(const sg::VoiceAction& action) override { session.voice(action); }
    void send_document(sg::Document document) override { session.send_document(std::move(document)); }
    void mark(sg::GraphMark mark) override {
        asked.push_back(mark);
        session.mark(std::move(mark));
    }
    void poll(std::vector<sg::Message>& out) override { session.poll(out); }
    std::vector<sg::GraphMark> asked;
};

// A shunting unit at work has no thread; «Формирование» gives it one, «Расформирование» ends it. Their
// tab, the train's index on its card.
void test_desk_operations() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    std::erase_if(scenario.trains, [](const sim::TrainPlan& t) { return t.where.empty(); });
    if (scenario.trains.size() != 1) return;
    auto& unit = scenario.trains.front();
    unit.number = "9901";
    unit.kind = 3;
    unit.where = "Берёзово:3П";
    unit.stops = {{"Берёзово", 100'000}};
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    const auto berezovo = in.station("Берёзово");
    Console dsp(simulator, sg::Role::dsp, berezovo);
    OldServer old_session(simulator, sg::Role::dsp, berezovo);
    Client old_client(old_session);
    GraphDesk old_desk(old_client);
    const auto run = [&](const int minutes) {
        for (int i = 0; i < minutes * 60 * sg::ticks_per_second; ++i) {
            dsp.session.on_step(simulator.step());
            old_session.session.on_step(simulator.last());
        }
        dsp.draw(2);
    };
    const auto draw_old = [&] {
        for (int i = 0; i < 2; ++i) {
            old_client.pump();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            ImGui::SetNextWindowSize({1500.0f, 800.0f});
            old_desk.draw(Fonts{}, 0.0);
            ImGui::Render();
        }
    };
    const auto clock = [&](const int minutes) { return graph_time_text(static_cast<double>(simulator.start_s()) / 60.0 + minutes); };
    const auto time = [&](const int minutes) { return static_cast<double>(simulator.start_s()) / 60.0 + minutes; };
    const auto threads = [](const GraphView& view) {
        std::vector<const GraphTrain*> drawn;
        for (const auto& t : view.trains)
            if (t.number == "9901" && !t.actual.empty()) drawn.push_back(&t);
        return drawn;
    };
    const auto entries = [](const GraphView& view) { return std::count_if(view.trains.begin(), view.trains.end(), [](const GraphTrain& t) { return t.number == "9901"; }); };
    const auto window = [](const char* id) -> const ImGuiWindow* {
        for (const auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(id) != std::string::npos) return w;
        return nullptr;
    };
    panels() = {};
    panels().mini = false;
    run(10);
    dsp.desk.perform("graph.open:Берёзово");
    dsp.draw(2);
    check(threads(dsp.desk.view()).empty() && entries(dsp.desk.view()) == 1, "a shunting unit that stands at its station has no thread, and is among the trains");
    dsp.desk.perform("graph.hand.put:" + clock(5) + "|Берёзово|3|9901|arrived");
    dsp.draw(2);
    check(dsp.client.marks.empty(), "nor does it arrive");
    // Formed.
    dsp.desk.perform("graph.hand.put:" + clock(4) + "|Берёзово|3|9901|formed|45|Липовая");
    dsp.draw(2);
    auto drawn = threads(dsp.desk.view());
    check(drawn.size() == 1 && std::abs(drawn.front()->actual.front().time - time(4)) < 0.01 && drawn.front()->actual.front().station == "Берёзово" && drawn.front()->actual.front().track == "3" &&
              drawn.front()->actual.back().time > time(9),
          "formed it has its thread from that moment to now, on its track of the opened station");
    dsp.desk.perform("graph.fold:Берёзово");
    dsp.draw(2);
    check(threads(dsp.desk.view()).empty() && dsp.desk.view().signs.empty(), "where the station is folded neither the thread nor the mark is seen until it sets out");
    dsp.desk.perform("graph.open:Берёзово");
    dsp.draw(2);
    check(dsp.desk.view().signs.size() == 1, "opened it is there again");
    auto sheet = train_sheet(dsp.client, "9901");
    check(sheet.operation == "СФ" && sheet.index == "Берёзово - 045 - Липовая" && sheet.formed == "Берёзово" && sheet.bound == "Липовая" && sheet.time == clock(4),
          "the card has the forming and the index: " + sheet.operation + ", " + sheet.index);
    // The tab: its form and its list.
    check(window("###graph_operations") == nullptr, "the tab is not there by itself");
    check(std::any_of(dsp.desk.view().buttons.begin(), dsp.desk.view().buttons.end(), [](const auto& b) { return b.second == "graph.operations"; }), "the graph's button opens it");
    dsp.desk.perform("graph.hand.ask:" + clock(6) + "|Берёзово|3|9901|reindexed|46|Кедровая");
    dsp.draw(3);
    const auto* tab = window("###graph_operations");
    check(tab != nullptr && !tab->ScrollbarX, "the tab is open, nothing of its form past its edge");
    type(dsp, "");
    check(dsp.client.marks.size() == 2 && dsp.client.marks.back().event == sg::GraphEvent::Kind::reindexed && sg::index_text(dsp.client.marks.back().was) == "Берёзово - 045 - Липовая",
          "its Enter changes the index, the former one stays with the operation");
    sheet = train_sheet(dsp.client, "9901");
    check(sheet.index == "Берёзово - 046 - Кедровая" && sheet.operation == "СФ" && sheet.bound == "Кедровая", "the card has the new one: " + sheet.index);
    check(window("###graph_operations") != nullptr, "the tab stays");
    // The keyboard at the time, which none has typed: it goes with the clock.
    dsp.desk.perform("graph.hand.ask:now|Берёзово|3|9901|reindexed|46|Кедровая|Сосновка");
    dsp.draw(3);
    run(3);
    type(dsp, "");
    check(dsp.client.marks.size() == 3 && std::abs(static_cast<double>(dsp.client.marks.back().tick) - static_cast<double>(simulator.tick())) < 20 * sg::ticks_per_second,
          "«Сейчас» is the moment of the writing, not of the opening");
    if (dsp.client.marks.size() == 3) {
        sg::GraphMark gone = dsp.client.marks.back();
        gone.removed = true;
        dsp.session.mark(gone);
        dsp.draw(2);
    }
    check(dsp.client.marks.size() == 2 && train_sheet(dsp.client, "9901").index == "Берёзово - 046 - Кедровая", "taken off, the index is the one before");
    // A narrow window: its controls go under one another.
    ImGui::SetWindowSize("###graph_operations", {330.0f, 560.0f});
    dsp.draw(3);
    tab = window("###graph_operations");
    check(tab && tab->ContentSize.x <= tab->WorkRect.GetWidth() + 1.0f, "in a narrow window the form is no wider than it: " + std::to_string(tab ? tab->ContentSize.x : 0.0f));
    // An older server's console: this one's marks come without the operations it has no words for, and it asks for none.
    draw_old();
    check(old_client.marks.empty() && old_session.hello().knows(14) && !old_session.hello().knows(15), "a console of an older server has none of them");
    old_desk.perform("graph.hand.put:" + clock(5) + "|Берёзово|3|9901|broken_up");
    old_desk.perform("graph.hand.ask:" + clock(5) + "|Берёзово|3|9901|formed|45|Липовая");
    draw_old();
    draw_old();
    check(old_session.asked.empty() && train_sheet(old_client, "9901").index.empty(), "nor asks that server for one");
    // Broken up.
    dsp.desk.perform("graph.hand.put:" + clock(8) + "|Берёзово|3|9901|broken_up");
    dsp.draw(2);
    drawn = threads(dsp.desk.view());
    check(drawn.size() == 1 && std::abs(drawn.front()->actual.back().time - time(8)) < 0.01 && entries(dsp.desk.view()) == 2, "broken up, its thread ends there, and the unit is among the trains");
    sheet = train_sheet(dsp.client, "9901");
    check(sheet.operation == "РФ" && sheet.index == "Берёзово - 046 - Кедровая", "the card says so: " + sheet.operation);
    run(3);
    drawn = threads(dsp.desk.view());
    check(drawn.size() == 1 && std::abs(drawn.front()->actual.back().time - time(8)) < 0.01, "and goes on no more");
    // «Формирование поезда»: a window of its own.
    dsp.desk.perform("graph.operations");
    dsp.draw(3);
    check(window("###graph_forming") == nullptr, "the forming's window is not there by itself");
    dsp.desk.perform("graph.forming");
    dsp.draw(3);
    const auto formings = [&] { return std::count_if(dsp.client.marks.begin(), dsp.client.marks.end(), [](const sg::GraphMark& m) { return m.event == sg::GraphEvent::Kind::formed; }); };
    const auto before = formings();
    dsp.client.station_codes = {{"Берёзово", "2005"}, {"Липовая", "2011"}};
    dsp.desk.perform("graph.forming.fill:Берёзово|9901||201");
    dsp.desk.perform("graph.forming.form");
    dsp.draw(4);
    check(window("###graph_forming") != nullptr && formings() == before, "a station's code not typed to its end: nothing is formed");
    // A number that the server does not give.
    std::vector<std::pair<std::uint64_t, std::string>> given;
    dsp.client.give_number = [&](const std::uint64_t id, const std::string& number) {
        given.emplace_back(id, number);
        dsp.client.number_refusal = {id, "номер занят"};
    };
    dsp.desk.perform("graph.forming.fill:Берёзово|9901|0044|2011");
    dsp.desk.perform("graph.forming.form");
    dsp.draw(4);
    check(given.size() == 1 && given.front().second == "44" && window("###graph_forming") != nullptr && formings() == before, "the number is asked for first; refused, the train is not formed");
    dsp.desk.perform("graph.forming.fill:Берёзово|9901|9901|2011");
    dsp.desk.perform("graph.forming.form");
    dsp.draw(6);
    check(given.size() == 1 && formings() == before + 1 && sg::index_text(dsp.client.marks.back().index) == "Берёзово - 046 - Липовая",
          "formed, with the next consist's number: " + sg::index_text(dsp.client.marks.back().index));
    check(window("###graph_forming") == nullptr && window("###train_sheet") != nullptr, "its window closes, the train's card opens");
    check(!threads(dsp.desk.view()).empty() && threads(dsp.desk.view()).back()->actual.back().station == "Берёзово", "and its thread is on the graph");
    // A screen of little room: nothing past its edge.
    dsp.desk.perform("graph.forming");
    ImGui::SetWindowSize("###graph_forming", {330.0f, 400.0f});
    dsp.draw(3);
    const auto* small = window("###graph_forming");
    check(small && small->ContentSize.x <= small->WorkRect.GetWidth() + 1.0f, "in a narrow window its fields go under one another");
    panels() = {};
}

// A train's card: its stations of formation and destination by its timetable, its operations shortened.
void test_card_words() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    std::erase_if(scenario.trains, [](const sim::TrainPlan& t) { return t.number != "301" && t.where.empty(); });
    sim::TrainPlan formed;
    for (const auto& t : scenario.trains)
        if (!t.where.empty()) formed = t;
    formed.number = "2501";
    formed.kind = 1;
    formed.where = "Берёзово:3П";
    formed.stops = {{"Берёзово", 100'000}};
    scenario.trains.push_back(formed);
    sim::Simulator simulator(loaded.line, scenario);
    Console dnc(simulator, sg::Role::dnc, sg::StationId::none);
    const auto& in = simulator.infra();
    std::vector<TrainFacts> facts(1);
    facts.front().number = "2501";
    facts.front().plan = {{.station = in.station("Берёзово"), .departure_s = 100'000}, {.station = in.station("Кедровая"), .arrival_s = 101'000}};
    for (const auto& plan : scenario.trains)
        if (plan.number == "301") {
            facts.emplace_back();
            facts.back().number = "301";
            facts.back().plan = sim::planned_times(*loaded.line, plan);
        }
    dnc.client.tell(facts);
    std::string words;
    for (int i = 0; i < 25 * 60 * sg::ticks_per_second; ++i) {
        dnc.session.on_step(simulator.step());
        if (i % (5 * sg::ticks_per_second) != 0) continue;
        dnc.client.pump();
        const auto sheet = train_sheet(dnc.client, "301");
        if (!sheet.operation.empty() && !words.ends_with("[" + sheet.operation + "]")) words += "[" + sheet.operation + "]";
        if (i == 60 * sg::ticks_per_second) {
            const auto stands = train_sheet(dnc.client, "2501");
            check(stands.operation == "СФ" && stands.station == "Берёзово", "a train that begins at its station of formation is formed there: " + stands.operation);
        }
    }
    const auto sheet = train_sheet(dnc.client, "301");
    check(sheet.formed == "Сосновка" && sheet.bound == "Кедровая", "the stations of formation and destination: " + sheet.formed + ", " + sheet.bound);
    check(words.find("[С]") != std::string::npos, "it passes a station: " + words);
    check(train_sheet(dnc.client, "М5").formed.empty(), "a unit with no timetable: where it is from is not known");

    // The windows with its cars, of a server that tells them: asked while they are open, written for the
    // cars marked; a table too wide or too long for the screen scrolls in a window that stays on it.
    const auto window = [](const std::string& id) -> const ImGuiWindow* {
        for (const auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(id) != std::string::npos) return w;
        return nullptr;
    };
    using What = sg::PapersAsk::What;
    std::vector<sg::PapersAsk> asked;
    dnc.client.ask_papers = [&](const sg::PapersAsk& ask) { asked.push_back(ask); };
    facts[0].id = 5;
    facts[0].present = true;
    dnc.client.tell({facts[0]});
    const auto was = ImGui::GetIO().DisplaySize;
    ImGui::GetIO().DisplaySize = {900.0f, 700.0f};
    dnc.desk.perform("graph.card:2501");
    dnc.desk.perform("graph.page:consist");
    dnc.desk.perform("graph.page:schedule");
    dnc.draw(4);
    const auto count = [&](const What what) { return std::count_if(asked.begin(), asked.end(), [&](const sg::PapersAsk& a) { return a.what == what && a.train == 5; }); };
    check(count(What::cars) == 1 && count(What::locos) == 1, "its cars and its written stations are asked for, not in every frame: " + std::to_string(asked.size()));
    sg::TrainPapers papers{.train = 5, .revision = 9, .from = "Липовая", .to = "Сосновка"};
    papers.cars.push_back({.id = 100, .name = "ЛОК-1", .kind = "locomotive", .traction = true, .tare_kg = 180'000});
    for (std::uint64_t i = 1; i <= 60; ++i)
        papers.cars.push_back({.id = 100 + i, .kind = i % 2 ? "gondola" : "tanker", .tare_kg = 24'000, .load_kg = i <= 40 ? 60'000 : i <= 50 ? 0 : -1, .cargo = i <= 40 ? "Щебень" : "",
                               .destination = i <= 30 ? "Кедровая" : "", .consignee = i == 7 ? "Очень длинное название получателя этого вагона" : ""});
    dnc.client.take(papers);
    dnc.draw(4);
    check(train_sheet(dnc.client, "2501").formed == "Липовая" && train_sheet(dnc.client, "2501").bound == "Сосновка", "the stations a dispatcher wrote go before the timetable's");
    const auto inside = [&](const char* id) {
        const auto* w = window(id);
        return w && w->Pos.x >= 0.0f && w->Pos.y >= 0.0f && w->Pos.x + w->Size.x <= 900.5f && w->Pos.y + w->Size.y <= 700.5f;
    };
    check(inside("###train_page_schedule") && inside("###train_page_consist"), "both windows are on a screen narrower than their tables");
    const auto* table = window("##page_cars");
    check(table && table->ScrollbarX && table->ScrollbarY, "the sheet of cars scrolls both ways there");
    asked.clear();
    dnc.desk.perform("graph.paper.mark:2-4");
    dnc.desk.perform("graph.paper.consignee:Завод");
    check(asked.size() == 1 && asked[0].what == What::write_cars && asked[0].ids == std::vector<std::uint64_t>{102, 103, 104} && asked[0].field == sg::CarField::consignee && asked[0].text == "Завод",
          "written for the cars marked, the locomotive has no number among them");
    // A cargo by the ЕТСНГ classifier: those it may be are under what is typed, a click writes one for the cars marked.
    dnc.desk.perform("graph.paper.find:щебень");
    dnc.draw(4);
    const auto* choice = window("##cargo_choice");
    const auto* papers_window = window("###train_page_consist");
    check(choice && papers_window && inside("###train_page_consist") && inside("##cargo_choice") &&
              choice->Pos.y + choice->Size.y <= papers_window->Pos.y + papers_window->Size.y && choice->Size.y > 100.0f,
          "the list of cargoes is in the sheet's window, on the screen" + (choice && papers_window ? ": " + std::to_string(choice->Pos.y) + " + " + std::to_string(choice->Size.y) + " in " + std::to_string(papers_window->Pos.y) + " + " + std::to_string(papers_window->Size.y) : std::string(": none")));
    asked.clear();
    // Its second row: the titles are above.
    if (choice) dnc.click({choice->Pos.x + 100.0f, choice->Pos.y + ImGui::GetTextLineHeight() * 1.6f + ImGui::GetStyle().CellPadding.y * 3.0f});
    const auto* gravel = openrts::etsng::classifier().search("щебень").front();
    const auto writes = std::find_if(asked.begin(), asked.end(), [](const sg::PapersAsk& a) { return a.writes(); });
    check(writes != asked.end() && writes->field == sg::CarField::cargo && writes->code == gravel->code && writes->text == sg::car_text(gravel->name) && writes->ids.size() == 3,
          "the row clicked is written by its code, with its name for an older server");
    asked.clear();
    dnc.desk.perform("graph.paper.cargo:11005");
    dnc.desk.perform("graph.paper.cargo:Песок с карьера");
    check(asked.size() == 2 && asked[0].code == "011005" && asked[0].text == "ПШЕНИЦА" && asked[1].code.empty() && asked[1].text == "Песок с карьера", "a code typed is one, other words are the dispatcher's own");
    dnc.desk.perform("graph.paper.find:ничего похожего");
    dnc.draw(4);
    check(!window("##cargo_choice"), "none in the classifier: no list");
    dnc.desk.perform("graph.paper.find:");
    dnc.client.take({.train = 5, .revision = 9, .same = true});
    check(dnc.client.papers(5, sg::TrainPapers::Part::cars) && dnc.client.papers(5, sg::TrainPapers::Part::cars)->cars.size() == 61, "nothing new: what was told stays");
    dnc.desk.perform("graph.page:destinations");
    dnc.desk.perform("graph.page:cargo");
    dnc.desk.perform("graph.page:locomotive");
    // Its cargoes by their groups: of codes, of several, of none.
    for (std::uint64_t i = 1; i <= 60; ++i)
        papers.cars[i].code = i <= 10 ? "161005" : i <= 20 ? "232431" : i <= 25 ? "161005, 232431" : i <= 30 ? "433205" : "";
    for (std::uint64_t i = 26; i <= 30; ++i) papers.cars[i].cargo = sg::car_text(openrts::etsng::classifier().find("433205")->name);
    papers.revision = 10;
    dnc.client.take(papers);
    dnc.draw(4);
    dnc.client.take({.train = 5, .part = sg::TrainPapers::Part::locos, .revision = 3, .locos = {{.id = 100, .name = "ЛОК-1", .depot = "ТЧ-1", .metres = 12'300, .trips = {{"2501", "Берёзово", "Липовая", 60, 900, 12'300}}}}});
    dnc.draw(4);
    check(inside("###train_page_destinations") && inside("###train_page_cargo") && inside("###train_page_locomotive"), "the sums' windows and the locomotive's too");
    ImGui::GetIO().DisplaySize = was;
}

// The cells in a window at the screen's corner, made anew: `kept` holds the former ones, so no two frames' lie in the same place.
std::vector<std::string> cells_frame(const std::vector<StretchCells>& cells, std::vector<std::vector<StretchCells>>& kept) {
    kept.push_back(cells);
    Context context;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0.0f, 0.0f});
    ImGui::SetNextWindowSize({1500.0f, 300.0f});
    ImGui::Begin("cells", nullptr, ImGuiWindowFlags_NoDecoration);
    draw_cells(kept.back(), context);
    ImGui::End();
    ImGui::Render();
    return context.actions;
}

// What a press and a release of the mouse, each in a frame of its own, ask for over the whole window.
std::multiset<std::string> clicked(const std::vector<StretchCells>& cells) {
    std::vector<std::vector<StretchCells>> kept;
    std::multiset<std::string> asked;
    std::string last;
    auto& io = ImGui::GetIO();
    for (float y = 34.0f; y < 34.0f + 28.0f * 4; y += 28.0f)
        for (float x = 10.0f; x < 1490.0f; x += 40.0f) {
            io.AddMousePosEvent(x, y);
            cells_frame(cells, kept);
            io.AddMouseButtonEvent(0, true);
            cells_frame(cells, kept);
            io.AddMouseButtonEvent(0, false);
            for (const auto& action : cells_frame(cells, kept)) {
                if (action != last) asked.insert(action);
                last = action;
            }
        }
    io.AddMousePosEvent(-1.0f, -1.0f);
    cells_frame(cells, kept);
    return asked;
}

void test_cells() {
    StretchCells left;
    left.title = "Перегон А — Б";
    for (const std::string k : {"0", "1"}) left.tracks.push_back({.track = "путь " + k, .change_action = "dir:0:" + k, .consent_action = "consent:0:" + k});
    left.keys.push_back({.text = "ключ-жезл пути I: в аппарате", .button = "Вставить ключ-жезл", .action = "key:0"});
    StretchCells right = left;
    right.title = "Перегон Б — В";
    right.right = true;
    for (auto& t : right.tracks) t.change_action[4] = t.consent_action[8] = '1';
    right.keys.front().action = "key:1";
    const std::multiset<std::string> all{"dir:0:0", "dir:0:1", "dir:1:0", "dir:1:1", "consent:0:0", "consent:0:1", "consent:1:0", "consent:1:1", "key:0", "key:1"};
    const auto asked = clicked({left, right});
    std::string said;
    for (const auto& a : asked) said += a + " ";
    check(asked == all, "every button of the cells is clicked, once a button: " + said);
}

// «Смена направления» in the cells, pressed twice, at a line where nobody sits at the next station.
// `shared`: the farther blocks by Берёзово are the neighbours', as on a real route's short stretches; its
// diagram draws them all the same, by its own names.
void test_direction(const bool shared) {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    const std::string of = shared ? ", a neighbour's block" : "";
    if (shared) {
        auto line = std::make_shared<sim::Line>(*loaded.line);
        auto infra = std::make_shared<sg::Infrastructure>(*line->infra);
        const auto here = infra->station("Берёзово");
        int given = 0;
        for (std::size_t i = 0; i < infra->sections.size(); ++i) {
            auto& s = infra->sections[i];
            if (s.station != here || s.stretch == sg::StretchId::none || !s.name.ends_with("-2")) continue;
            const auto& stretch = infra->at(s.stretch);
            const auto other = stretch.a == here ? stretch.b : stretch.a;
            std::erase(infra->stations[static_cast<std::size_t>(here)].sections, static_cast<sg::SectionId>(i));
            infra->stations[static_cast<std::size_t>(other)].sections.push_back(static_cast<sg::SectionId>(i));
            s.also.push_back(s.key);
            s.station = other;
            s.name = "соседний-" + std::to_string(++given);
            s.key = infra->at(other).name + ":" + s.name;
        }
        infra->finish();
        check(given == 4, "four farther blocks are the neighbours' now (" + std::to_string(given) + ")");
        line->infra = infra;
        loaded.line = line;
    }
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    const auto station = in.station("Берёзово");
    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, loaded.line->stations[static_cast<std::size_t>(station)].layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0]; // the program always has one (load_fonts)
    const auto draw = [&](const int frames) {
        for (int i = 0; i < frames; ++i) {
            client.pump();
            desk.update();
            ImGui::NewFrame();
            desk.draw(fonts, 0.0);
            ImGui::Render();
        }
    };
    draw(2);
    // A track this station is set to receive on.
    const auto receiving = [&]() -> StretchTrack* {
        for (auto& c : desk.console.cells)
            for (auto& t : c.tracks)
                if (t.receiving) return &t;
        return nullptr;
    };
    auto* track = receiving();
    check(track != nullptr, "the station receives on a track of its stretches");
    if (!track) return;
    const std::string choose = track->change_action;
    check(choose.starts_with("desk.dir:") && !track->confirm_change, "not pressed yet: " + choose);
    const auto same = [&]() -> const StretchTrack* {
        for (const auto& c : desk.console.cells)
            for (const auto& t : c.tracks)
                if (t.consent_action == "desk.consent:" + choose.substr(9) + ":1") return &t;
        return nullptr;
    };
    desk.perform(choose);
    draw(2);
    const auto* pressed = same();
    check(pressed && pressed->confirm_change && pressed->change_action == "desk.confirm", "pressed once, the button confirms");
    check(pressed && pressed->pending.empty(), "and nothing is sent yet");
    int others = 0;
    for (const auto& c : desk.console.cells)
        for (const auto& t : c.tracks) others += t.confirm_change || t.confirm_consent ? 1 : 0;
    check(others == 1, "that button alone");
    desk.perform("desk.confirm");
    draw(2);
    session.on_step(simulator.step());
    draw(2);
    const auto* sent = same();
    check(sent && !sent->confirm_change && sent->pending == "changing", "confirmed: nobody sits at the next station, the direction changes: " + (sent ? sent->pending : std::string("no track")));
    for (int i = 0; i < 400 && same() && same()->receiving; ++i) {
        session.on_step(simulator.step());
        draw(1);
    }
    check(same() && !same()->receiving && same()->pending.empty(), "the station sends on it now");
    check(same() && !same()->can_change && !same()->can_consent, "and both buttons are grey: the other station changes it back");
    // Every arrow of the diagram runs as its track does (testers 2026-12-25: two arrows at each other).
    int arrows = 0, wrong = 0;
    for (const auto& p : desk.console.layout->pieces) {
        if (p.stretch_dir == 0) continue;
        const auto id = in.section("Берёзово:" + p.section);
        if (id == sg::SectionId::none) continue;
        ++arrows;
        const auto& s = in.at(id);
        wrong += p.stretch_dir != client.state().stretches[static_cast<std::size_t>(s.stretch)][s.stretch_track].dir ? 1 : 0;
    }
    // The control over each track, one a track: green the way the station sends, yellow where it receives.
    int sends = 0;
    for (const auto& [block, control] : desk.console.state.stretch_controls) {
        const auto lamp = diagram::control_colour(control, true);
        sends += control.receiving ? 0 : 1;
        check(!control.busy && !control.changing && lamp == diagram::colour(control.receiving ? "lamp_yellow" : "lamp_green"), "the control over " + block + of);
    }
    check(desk.console.state.stretch_controls.size() == 4 && sends == 3, "four controls, three of them green now (" + std::to_string(sends) + ")" + of);
    diagram::StretchControl control{+1, true, true, false};
    check(diagram::control_colour(control, true) == diagram::colour("lamp_red"), "a train on the track: red, whichever way it runs");
    control.changing = true;
    check(diagram::control_colour(control, false) == diagram::colour("lamp_off"), "the direction changing: it flashes");
    check(arrows == 8 && wrong == 0, std::to_string(wrong) + " of " + std::to_string(arrows) + " arrows run the other way" + of);
}

// The wheel over the station: the place under the mouse stays under it in every
// frame, the first at the new scale too (testers 2026-12-25: each step flashed
// another part of the station, scrolled a frame late).
void test_station_zoom() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto station = simulator.infra().station("Берёзово");
    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, loaded.line->stations[static_cast<std::size_t>(station)].layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    auto& io = ImGui::GetIO();
    const auto draw = [&] {
        client.pump();
        desk.update();
        ImGui::NewFrame();
        desk.draw(fonts, 0.0);
        ImGui::Render();
        return desk.console.diagram_rect;
    };
    draw();
    draw();
    ImRect rect = draw();
    // Off its middle, towards the far corner: the old size's scroll would stop short there.
    const ImVec2 mouse{std::floor(rect.Min.x + rect.GetWidth() * 0.8f), std::floor(rect.Min.y + rect.GetHeight() * 0.7f)};
    io.AddMousePosEvent(mouse.x, mouse.y);
    draw();
    rect = draw();
    check(desk.console.diagram_hovered, "the mouse is over the station");
    float widest = rect.GetWidth(), worst = 0.0f;
    for (const float step : {1.0f, 1.0f, 1.0f, 2.0f, 1.0f, -1.0f, -2.0f, 3.0f}) {
        const ImVec2 share{(mouse.x - rect.Min.x) / rect.GetWidth(), (mouse.y - rect.Min.y) / rect.GetHeight()};
        const bool sized = rect.GetWidth() > widest * 1.01f; // it scrolls both ways by then
        io.AddMouseWheelEvent(0.0f, step);
        draw(); // reads the wheel, still at the old scale
        for (int frame = 0; frame < 3; ++frame) {
            rect = draw();
            if (!sized) continue;
            const float off = std::max(std::fabs(rect.Min.x + share.x * rect.GetWidth() - mouse.x), std::fabs(rect.Min.y + share.y * rect.GetHeight() - mouse.y));
            worst = std::max(worst, off);
            check(off < 2.5f, "wheel " + std::to_string(step) + ", frame " + std::to_string(frame) + ": the place under the mouse is " + std::to_string(off) + " px off");
        }
    }
    check(rect.GetWidth() > widest * 1.5f, "the wheel made the station larger (" + std::to_string(widest) + " to " + std::to_string(rect.GetWidth()) + " px)");
    std::cout << "station zoom: at most " << worst << " px off under the mouse\n";
    io.AddMousePosEvent(-1.0f, -1.0f);
    draw();
}

// A click on the station's ground takes the choice off; the view dragged by
// the ground, or a click on another object, does not.
void test_ground_click() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto station = simulator.infra().station("Берёзово");
    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, loaded.line->stations[static_cast<std::size_t>(station)].layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    auto& io = ImGui::GetIO();
    const auto draw = [&] {
        client.pump();
        desk.update();
        ImGui::NewFrame();
        desk.draw(fonts, 0.0);
        ImGui::Render();
    };
    draw();
    // Not docked here, the windows lie on one another: the station's in front and large, as a console has it.
    for (auto* window : ImGui::GetCurrentContext()->Windows) {
        if (!std::string_view(window->Name).ends_with("###station")) continue;
        ImGui::SetWindowPos(window, {0.0f, 0.0f});
        ImGui::SetWindowSize(window, {1600.0f, 900.0f});
        ImGui::FocusWindow(window);
        break;
    }
    for (int i = 0; i < 3; ++i) draw();
    const auto& boxes = desk.console.geometry.signal_boxes;
    check(!boxes.empty(), "the station has signals to click");
    if (boxes.empty()) return;
    // The ground: a place of the diagram with nothing under the mouse, as the diagram lies now (a hint above it moves it).
    const auto ground = [&]() -> ImVec2 {
        const ImRect rect = desk.console.diagram_rect;
        for (float y = rect.Min.y + 6.0f; y < rect.Max.y - 6.0f; y += 12.0f)
            for (float x = rect.Min.x + 40.0f; x < rect.Max.x - 60.0f; x += 40.0f) {
                io.AddMousePosEvent(std::floor(x), std::floor(y));
                draw();
                draw();
                if (desk.console.diagram_hovered && !desk.console.interaction.hovered) return {std::floor(x), std::floor(y)};
            }
        check(false, "the station has an empty place");
        return rect.Min;
    };
    const auto button = [&](const ImVec2 from, const ImVec2 to) {
        io.AddMousePosEvent(from.x, from.y);
        draw();
        io.AddMouseButtonEvent(0, true);
        draw();
        draw();
        io.AddMousePosEvent(to.x, to.y);
        draw();
        io.AddMouseButtonEvent(0, false);
        draw();
        draw();
    };
    const auto signal = [&] {
        const auto& b = desk.console.geometry.signal_boxes.begin()->second;
        const ImVec2 at{std::floor(b.GetCenter().x), std::floor(b.GetCenter().y)};
        button(at, at);
    };
    signal();
    check(desk.selected() && desk.selected()->kind == diagram::PickKind::signal, "a signal is chosen by a click");
    const bool begun = desk.escapable();
    const ImVec2 from = ground();
    button(from, {from.x + 30.0f, from.y + 10.0f});
    check(desk.selected().has_value(), "the view dragged by the ground: the choice stays");
    const ImVec2 empty = ground();
    button(empty, empty);
    check(!desk.selected(), "a click on the ground: nothing is chosen");
    check(desk.escapable() == begun, "a click on the ground: a command begun is not dropped");
    signal();
    check(desk.selected().has_value(), "and a signal is chosen again");
    io.AddMousePosEvent(-1.0f, -1.0f);
    draw();
}

// "Why so?" in a signal's card (dispatch/why_block.hpp): the conclusion with the conditions under it, unfolded by a
// click, and a condition clicked is marked on the diagram; by the console's state alone.
void test_why_card() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    const auto station = in.station("Берёзово");
    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, loaded.line->stations[static_cast<std::size_t>(station)].layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    auto& io = ImGui::GetIO();
    double time = 0.0;
    const auto draw = [&](const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            client.pump();
            desk.update();
            ImGui::NewFrame();
            desk.draw(fonts, time += 0.05);
            ImGui::Render();
        }
    };
    const auto run = [&](const int ticks) {
        for (int i = 0; i < ticks; ++i) session.on_step(simulator.step());
        draw(2);
    };
    draw();
    ImGuiWindow* card = nullptr;
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (std::string_view(window->Name) == object_window_name()) card = window;
    check(card != nullptr, "the object's window is there");
    if (!card) return;
    ImGui::SetWindowPos(card, {0.0f, 0.0f});
    ImGui::SetWindowSize(card, {420.0f, 900.0f});
    ImGui::FocusWindow(card);
    draw(3);
    const auto root = [&]() -> const Node* {
        for (const auto& block : desk.console.object.blocks)
            if (block.kind == "tree" && !block.nodes.empty()) return &block.nodes.front();
        return nullptr;
    };
    const auto says = [&](const std::string& icon, const std::string& words) {
        const auto* r = root();
        return r && std::any_of(r->children.begin(), r->children.end(), [&](const Node& n) { return n.icon == icon && n.text.find(words) != std::string::npos; });
    };
    // Clicked down the card, line by line, until `done`.
    const auto press_until = [&](const auto& done) {
        for (float y = 60.0f; y < 560.0f && !done(); y += 9.0f) {
            io.AddMousePosEvent(200.0f, y);
            draw(2);
            io.AddMouseButtonEvent(0, true);
            draw(2);
            io.AddMouseButtonEvent(0, false);
            draw(2);
        }
        return done();
    };
    desk.select({diagram::PickKind::signal, "Н"});
    draw(2);
    check(root() && root()->text == "Закрыт: маршрут не задан" && !root()->open, std::string("a signal with no route: ") + (root() ? root()->text : "no «Почему так?»"));
    check(press_until([&] { return root() && root()->open; }), "a click on the conclusion unfolds the conditions");
    check(says("fail", "Маршрут: от светофора не задан") && says("ok", "Лампы: исправны") && says("", "Правило: нет открытого маршрута"), "its conditions, marked");
    desk.perform("desk.click:signal:Н");
    desk.perform("desk.click:section:3П");
    desk.perform("desk.confirm");
    run(40);
    desk.select({diagram::PickKind::signal, "Н"});
    draw(2);
    check(root() && root()->text.starts_with("Открыт по маршруту Н → 3П") && root()->open, std::string("open by its route: ") + (root() ? root()->text : ""));
    check(says("ok", "Стрелки: лежат по маршруту") && says("ok", "Секции: путь приёма 3П свободен"), "with its points and sections");
    // A section of the route occupied: the signal closes, the first line says by what.
    sim::SimAction fault;
    fault.object = "Берёзово:9СП";
    simulator.act(fault);
    run(5);
    check(root() && root()->text.starts_with("Закрыт: секция 9СП") && says("fail", "секция 9СП"), std::string("closed by the section: ") + (root() ? root()->text : ""));
    check(!desk.object_shown(), "nothing is marked yet");
    check(press_until([&] { return desk.object_shown().has_value(); }), "a condition is clicked");
    const auto shown = desk.object_shown().value_or(sg::ObjectRef{});
    check(root() && std::any_of(root()->children.begin(), root()->children.end(), [](const Node& n) { return n.selected; }), "its line is marked");
    check(desk.selected() == diagram::Pick{diagram::PickKind::signal, "Н"}, "the card stays the signal's");
    desk.show_object(shown); // again: no more
    check(!desk.object_shown(), "clicked again: not marked");
    desk.show_object(sg::ref(in.section("Берёзово:9СП")));
    draw(2);
    const auto& marked = desk.console.state.selected;
    check(std::find(marked.begin(), marked.end(), diagram::Pick{diagram::PickKind::section, "9СП"}) != marked.end(), "the section is marked on the diagram");
    desk.select({diagram::PickKind::signal, "Ч"});
    draw(2);
    check(!desk.object_shown() && root() && root()->open, "another signal's card: nothing marked, unfolded still");
    check(!why_object("desk.show:99:1:0") && !why_object("desk.show:x") && !why_object("desk.why"), "no object of an action that names none");
    io.AddMousePosEvent(-1.0f, -1.0f);
    draw();
}

// A level crossing on a console: its road off the tracks is the crossing under the mouse, on a track the track is; its
// card and its menu have the directives ЗП and ОП, and the diagram shows how it is.
void test_crossing() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5");
    if (!loaded.ok()) return;
    auto infra = std::make_shared<sg::Infrastructure>(*loaded.line->infra);
    const auto over = [&](const char* key) {
        sg::RoadCrossing c;
        const auto section = infra->section(key);
        const auto edge = infra->at(section).edges.front();
        c.places.push_back({edge, infra->edges[edge].length_mm / 2});
        c.name = infra->at(section).name;
        c.station = infra->at(section).stretch == sg::StretchId::none ? infra->at(section).station : sg::StationId::none;
        c.notice_mm = 500000;
        return c;
    };
    infra->set_road_crossings({over("Берёзово:ЧДП"), over("Берёзово:Пр-I-2")});
    auto line = std::make_shared<sim::Line>(*loaded.line);
    line->infra = infra;
    auto scenario = line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(std::shared_ptr<const sim::Line>(line), scenario);
    const auto station = infra->station("Берёзово");
    auto layout = line->stations[static_cast<std::size_t>(station)].layout;
    const auto track = std::find_if(layout.tracks.begin(), layout.tracks.end(), [](const auto& t) { return t.section == "ЧДП"; });
    check(track != layout.tracks.end(), "the diagram has ЧДП");
    if (track == layout.tracks.end()) return;
    const diagram::Point at{(track->a.x + track->b.x) / 2, (track->a.y + track->b.y) / 2};
    layout.level_crossings.push_back({.id = 0, .at = {at}});
    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    auto& io = ImGui::GetIO();
    double time = 0.0;
    const auto draw = [&](const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            client.pump();
            desk.update();
            ImGui::NewFrame();
            desk.draw(fonts, time += 0.05);
            ImGui::Render();
        }
    };
    const auto run = [&](const int ticks) {
        for (int i = 0; i < ticks; ++i) session.on_step(simulator.step());
        draw(2);
    };
    draw();
    for (auto* window : ImGui::GetCurrentContext()->Windows) {
        if (!std::string_view(window->Name).ends_with("###station")) continue;
        ImGui::SetWindowPos(window, {0.0f, 0.0f});
        ImGui::SetWindowSize(window, {1600.0f, 900.0f});
        ImGui::FocusWindow(window);
        break;
    }
    draw(3);
    const auto press = [&](const ImVec2 where) {
        io.AddMousePosEvent(std::floor(where.x), std::floor(where.y));
        draw(2);
        io.AddMouseButtonEvent(0, true);
        draw(2);
        io.AddMouseButtonEvent(0, false);
        draw(2);
    };
    const auto& g = desk.console.geometry;
    const auto boxes = g.crossing_boxes.find(std::string_view("0"));
    check(boxes != g.crossing_boxes.end() && !boxes->second.empty(), "the crossing has its place on the diagram");
    if (boxes == g.crossing_boxes.end() || boxes->second.empty()) return;
    const ImRect road = boxes->second.front();
    const ImVec2 middle = g.to_screen(at);
    press({road.GetCenter().x, std::abs(road.Min.y - middle.y) > std::abs(road.Max.y - middle.y) ? road.Min.y + 2.0f : road.Max.y - 2.0f});
    check(desk.selected() == diagram::Pick{diagram::PickKind::crossing, "0"}, "a click on the road's end chooses the crossing");
    check(desk.console.object.title.find("ЧДП") != std::string::npos, "its card is named by its tracks: " + desk.console.object.title);
    press(middle);
    check(desk.selected() == diagram::Pick{diagram::PickKind::section, "ЧДП"}, "a click on its track chooses the track");
    // By a script as by the mouse: ЗП goes at once, ОП is confirmed.
    const auto state = [&](const int id) {
        const auto it = desk.console.state.crossings.find(id);
        return it == desk.console.state.crossings.end() ? diagram::CrossingState::open : it->second;
    };
    const auto offers = [&](const std::string& action) {
        for (const auto& block : desk.console.object.blocks)
            for (const auto& item : block.items)
                if (item.action == action) return !item.disabled;
        return false;
    };
    desk.perform("desk.click:crossing:0");
    draw(2);
    check(state(0) == diagram::CrossingState::open && offers("desk.crossing:0:1") && !offers("desk.crossing:0:0"), "open: ЗП is offered, ОП is not");
    desk.perform("desk.crossing:0:1");
    run(5);
    check(state(0) == diagram::CrossingState::closing && offers("desk.crossing:0:0") && !offers("desk.crossing:0:1"), "ЗП: it is closing, ОП is offered");
    run(700);
    check(state(0) == diagram::CrossingState::closed, "a minute: closed");
    desk.perform("desk.crossing:0:0");
    run(5);
    check(state(0) == diagram::CrossingState::closed, "ОП not confirmed yet: closed still");
    desk.perform("desk.confirm");
    run(5);
    check(state(0) == diagram::CrossingState::open, "ОП: open");
    // The stretch's: a card and no commands.
    desk.perform("desk.click:crossing:1");
    draw(2);
    check(!desk.console.object.title.empty() && !offers("desk.crossing:1:1") && !offers("desk.crossing:1:0"), "a stretch's crossing has no directives");
    // One the interlocking does not know (an older server's): a card, no commands, no harm.
    desk.perform("desk.click:crossing:7");
    draw(2);
    desk.perform("desk.crossing:7:1");
    draw(2);
    check(desk.console.object.title.find("ЧДП") == std::string::npos && !offers("desk.crossing:7:1"), "one it does not know has none either");
    io.AddMousePosEvent(-1.0f, -1.0f);
    draw();
}

// The variant buttons («В1»; signalling/variants.hpp) on a console: between Н and track II of this
// station there are three ways (tests/data/variants). The start, a button and the end take another one
// than the main; a console on which no button is pressed does by the same clicks what it always did.
void test_variant_buttons() {
    auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "tests" / "data" / "variants" / "line.json5");
    check(loaded.ok(), "the variants' line reads: " + loaded.error);
    if (!loaded.ok()) return;
    sim::Simulator simulator(loaded.line, loaded.line->scenario);
    const auto& in = simulator.infra();
    const auto station = in.station("Обходная");
    const auto route = [&](const std::string& name) { return in.route("Обходная:" + name); };
    const auto main = route("Н-IIП"), second = route("Н-IIП в2"), third = route("Н-IIП в3");
    // Three crossovers, three ways either way: a button each, the odd ways and the even ones by the same.
    check(in.variants.size() == 3 && in.variants[0].name == "В1" && in.variants[2].name == "В3",
          "three buttons tell the ways apart (" + std::to_string(in.variants.size()) + ")");
    check(main != sg::RouteId::none && second != sg::RouteId::none && third != sg::RouteId::none, "Н → II has three ways");
    if (second == sg::RouteId::none || third == sg::RouteId::none || in.at(second).via.size() != 1 || in.at(third).via.size() != 1) return;
    const std::string b1 = in.variants[sg::ix(in.at(second).via.front())].name, b2 = in.variants[sg::ix(in.at(third).via.front())].name;
    check(b1 != b2 && in.at(main).name == "Н → IIП" && in.at(second).name == "Н → IIП через " + b1 && in.at(third).name == "Н → IIП через " + b2,
          "they are named by the buttons: " + in.at(second).name + ", " + in.at(third).name);

    sim::LocalSession session(simulator, sg::Role::dsp, station);
    Client client(session);
    Desk desk(client, station, loaded.line->stations[static_cast<std::size_t>(station)].layout);
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    auto& io = ImGui::GetIO();
    double time = 0.0;
    const auto draw = [&](const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            client.pump();
            desk.update();
            ImGui::NewFrame();
            desk.draw(fonts, time += 0.05);
            ImGui::Render();
        }
    };
    const auto run = [&](const int ticks) {
        for (int i = 0; i < ticks; ++i) session.on_step(simulator.step());
        draw(2);
    };
    draw();
    for (auto* window : ImGui::GetCurrentContext()->Windows) {
        if (!std::string_view(window->Name).ends_with("###station")) continue;
        ImGui::SetWindowPos(window, {0.0f, 0.0f});
        ImGui::SetWindowSize(window, {1600.0f, 900.0f});
        ImGui::FocusWindow(window);
        break;
    }
    draw(3);
    const auto press = [&](const ImVec2 at, const int button = 0) {
        io.AddMousePosEvent(std::floor(at.x), std::floor(at.y));
        draw(2);
        io.AddMouseButtonEvent(button, true);
        draw(2);
        io.AddMouseButtonEvent(button, false);
        draw(2);
    };
    const auto& g = desk.console.geometry;
    // The strip over the diagram comes and goes: its place is taken as it lies now.
    const auto signal = [&](const char* name) {
        draw(2);
        press(g.signal_boxes.find(name)->second.GetCenter());
    };
    const auto dot = [&](const std::string& name) {
        draw(2);
        press(g.variant_boxes.find(name)->second.GetCenter());
    };
    // A track is clicked at a place of its own, away from the middle where a platform's text or a train may be.
    const auto track = [&](const char* name) {
        draw(2);
        for (const auto& t : loaded.line->stations[static_cast<std::size_t>(station)].layout.tracks)
            if (t.section == name) return press(g.to_screen({t.a.x * 0.35 + t.b.x * 0.65, t.a.y * 0.35 + t.b.y * 0.65}));
        check(false, std::string("no track ") + name);
    };
    const auto button = [&](const std::string& name) -> const diagram::VariantDot* {
        for (const auto& v : desk.console.state.variants)
            if (v.name == name) return &v;
        return nullptr;
    };
    const auto pressed = [&](const std::string& name) {
        const auto& s = desk.console.state.selected;
        return std::find(s.begin(), s.end(), diagram::Pick{diagram::PickKind::variant, name}) != s.end();
    };
    const auto says = [&](const std::string& words) { return (desk.console.hint_lead + " " + desk.console.hint).find(words) != std::string::npos; };
    const auto strip = [&] { return desk.console.hint_lead + " " + desk.console.hint; };
    const auto stands = [&](const sg::RouteId id) {
        return std::any_of(client.state().routes.begin(), client.state().routes.end(), [&](const sg::RouteInstance& i) { return i.route == id; });
    };
    const auto clear = [&] {
        desk.perform("desk.drop");
        for (const auto& i : client.state().routes) (void)session.send(sg::CancelRoute{i.id}, {});
        run(100);
        check(client.state().routes.empty(), "the route is cancelled");
    };

    // Before a start is picked: both are drawn, none is lit, a click on one is a click on its track.
    check(g.variant_boxes.size() == 3 && button(b1) && !button(b1)->open && !button(b1)->lit, "both buttons are drawn, none is lit");
    const auto& piece = button(b1)->at;
    press(g.to_screen({(piece.front().x + piece.back().x) / 2, (piece.front().y + piece.back().y) / 2}));
    check(desk.selected() && desk.selected()->kind == diagram::PickKind::section, "a button not lit: the click is the track's under it");
    desk.perform("desk.drop");
    dot(b1);
    check(!pressed(b1), "a button not lit is not pressed by a click on it");
    desk.perform("desk.drop");
    // Beside its track, not on it, and small: about the line's own width.
    for (const auto& name : {b1, b2}) {
        const ImRect d = g.variant_dots.find(name)->second, letters = g.variant_names.find(name)->second;
        const float track_y = g.to_screen(button(name)->at.front()).y, end_y = g.to_screen(button(name)->at.back()).y;
        check(d.GetWidth() <= g.line * 2.0f, name + ": a small dot, " + std::to_string(d.GetWidth()) + " px on a line of " + std::to_string(g.line));
        check(!d.Overlaps(letters), name + ": the dot is not on its name");
        if (std::abs(track_y - end_y) < 0.5f) {
            check(d.Max.y < track_y - g.line / 2 || d.Min.y > track_y + g.line / 2, name + ": the dot is off its track's line");
            check(std::abs(d.GetCenter().y - track_y) < std::abs(letters.GetCenter().y - track_y) + 0.5f, name + ": the dot is the nearer to the track of the two");
        }
    }

    // No button: the main way, by the same clicks as before.
    signal("Н");
    check(button(b1)->open && button(b1)->lit && button(b2)->lit, "after the start both are lit");
    check(says("кнопка «В…»"), "the strip names them: " + strip());
    track("IIП");
    check(says("Маршрут Н → IIП:"), "with no button the command is the main way: " + strip());
    press(g.to_screen({30.0, 6.5}), 1); // the right button confirms
    run(20);
    check(stands(main) && !stands(second), "and it is set");
    clear();

    // The start, the button, the end.
    signal("Н");
    dot(b1);
    check(pressed(b1) && says("Н через " + b1), "the button is pressed: " + strip());
    check(!button(b1)->lit && button(b1)->open, "a pressed one is outlined, not lit, and can be let go");
    check(desk.console.state.candidate_tracks.contains("IIП") && desk.console.state.candidate_tracks.contains("4П"), "the ends over it stay lit");
    track("IIП");
    check(says("Маршрут Н → IIП через " + b1 + ":"), "the command names the way: " + strip());
    check(!desk.console.state.preview.empty(), "the way is shown before it is confirmed");
    press(g.to_screen({30.0, 6.5}), 1);
    run(20);
    check(stands(second) && !stands(main), "the second way is set");
    check(!desk.console.queue.empty() && desk.console.queue.front().route == "Н → IIП через " + b1, "the queue's row names it");
    clear();

    // The place to click is larger than the drawing: a few pixels off it is the button's too, and a signal
    // and a switch keep the clicks that are theirs.
    signal("Н");
    {
        draw(2);
        const ImRect box = g.variant_boxes.find(b1)->second;
        press({box.Min.x - 3.0f, box.GetCenter().y});
        check(pressed(b1), "a click a little off the button presses it");
        press({box.Max.x + 3.0f, box.GetCenter().y});
        check(!pressed(b1), "and on its other side lets it go");
        const auto signals = g.signal_boxes; // each frame makes them anew
        check(!signals.empty(), "the station has signals drawn");
        for (const auto& [name, at] : signals) {
            io.AddMousePosEvent(std::floor(at.GetCenter().x), std::floor(at.GetCenter().y));
            draw(2);
            check(!desk.console.interaction.hovered || desk.console.interaction.hovered->kind != diagram::PickKind::variant, "signal " + name + " keeps the clicks on it");
        }
    }
    desk.perform("desk.drop");

    // A second press lets the button go; with the end picked it takes the other way there.
    signal("Н");
    dot(b1);
    dot(b1);
    check(!pressed(b1), "a second press lets the button go");
    track("IIП");
    check(says("Маршрут Н → IIП:"), "and the main way is asked: " + strip());
    dot(b2);
    check(says("Маршрут Н → IIП через " + b2 + ":"), "a button after the end: the same end by the other way: " + strip());
    dot(b2);
    check(says("Маршрут Н → IIП:"), "let go, the main way again: " + strip());
    desk.perform("desk.drop");
    draw(2);
    check(!pressed(b2) && !button(b2)->open, "Esc drops the pick with its buttons");

    // Refusals in words.
    signal("Н");
    dot(b2);
    track("ЧП");
    check(says("нет маршрута от Н через " + b2 + " до ЧП"), "no way over the button to that end: " + strip());
    check(pressed(b2), "and the pick stays");
    desk.perform("desk.drop");
    signal("Н");
    track("ЧП");
    check(says("ЧП — за светофором НII: сначала маршрут до НII, затем от него"), "with no button: the signal on the way there: " + strip());
    desk.perform("desk.drop");
    desk.perform("desk.click:signal:НД");
    desk.perform("desk.click:variant:" + b1);
    draw(2);
    check(says("от НД нет другого пути через " + b1), "a script's press of a button that gives nothing: " + strip());
    desk.perform("desk.drop");

    // The main way stands blocked, another is free: the console says which, and chooses nothing itself.
    const auto block = [&](const sg::SectionId section, const bool on = true) {
        (void)session.send(sg::Block{sg::ref(section), on}, {});
        run(3);
    };
    const auto& by_button = in.at(second).sections;
    auto own = sg::SectionId::none; // a section of the main way the second one goes round
    for (const auto s : in.at(main).sections)
        if (std::find(by_button.begin(), by_button.end(), s) == by_button.end()) own = s;
    check(own != sg::SectionId::none, "the second way goes round a section of the main one");
    if (own == sg::SectionId::none) return;
    block(own);
    signal("Н");
    track("IIП");
    draw(3);
    check(says("Сейчас был бы отказ:") && says("; есть путь через " + b1), "a refusal to come names the way round: " + strip());
    press(g.to_screen({30.0, 6.5}), 1);
    run(3);
    draw(3);
    check(says("Отказ:") && says("; есть путь через " + b1), "and the refusal does: " + strip());
    check(client.state().routes.empty(), "nothing was set by itself");
    signal("Н");
    dot(b1);
    track("IIП");
    draw(3);
    check(!says("отказ"), "over the button nothing stands against it: " + strip());
    dot(b1);
    block(in.section("Обходная:1СП")); // every way there runs over it
    desk.perform("desk.drop");
    signal("Н");
    track("IIП");
    draw(60);
    check(says("Сейчас был бы отказ:") && !says("есть путь"), "no way round: nothing is said of one: " + strip());
    desk.perform("desk.drop");
    block(own, false);
    block(in.section("Обходная:1СП"), false);

    // An invitation goes by the main way: its command names no other.
    desk.perform("desk.invite:Обходная:Н");
    draw(2);
    check(!button(b1)->open && says("только основным путём"), "an invitation lights no button and says why: " + strip());
    desk.perform("desk.directive:0"); // back to a train route

    // «Подсказывать концы маршрута» off: not framed, still pressed.
    desk.hint_ends = false;
    signal("Н");
    check(button(b1)->open && !button(b1)->lit, "with the hints off a button is not framed");
    dot(b1);
    check(pressed(b1), "but it can be pressed");
    desk.hint_ends = true;
    desk.perform("desk.drop");

    // A compound route over a button: a far end, the routes set together.
    sim::SimAction far;
    far.kind = sim::SimAction::Kind::compound;
    far.object = "Обходная";
    far.on = true;
    simulator.act(far);
    run(2);
    signal("Н");
    dot(b2);
    track("Пр-I-1");
    draw(2);
    check(says("через " + b2 + ", НII"), "a compound route over the button: " + strip());
    press(g.to_screen({30.0, 6.5}), 1);
    run(20);
    check(stands(third) && client.state().routes.size() == 2, "its first route goes by the button");
    clear();
    io.AddMousePosEvent(-1.0f, -1.0f);
    draw();
}

#ifdef OPENRTS_WITH_ROUTES
// The tracks a station's console lists under its diagram («Перегон …: путь I, приём, Смена направления»): those of
// its stretches, not the way to a works or a depot, which the diagram draws no arrows over either. A track an entry
// signal leads off, at either end, is never left out.
void stretch_rows_on(const sim::LineResult& loaded, const std::string& route) {
    auto scenario = loaded.line->scenario;
    scenario.trains.clear();
    sim::Simulator simulator(loaded.line, scenario);
    const auto& in = simulator.infra();
    Fonts fonts;
    fonts.ui = ImGui::GetIO().Fonts->Fonts[0];
    std::size_t listed = 0, left_out = 0, wrong = 0, arrows = 0, turned = 0;
    std::string out_names, wrong_names, wrong_arrows;
    for (std::size_t s = 0; s < in.stations.size(); ++s) {
        const auto station = static_cast<sg::StationId>(s);
        sim::LocalSession session(simulator, sg::Role::dsp, station);
        Client client(session);
        Desk desk(client, station, loaded.line->stations[s].layout);
        client.pump();
        desk.update();
        ImGui::NewFrame();
        desk.draw(fonts, 0.0);
        ImGui::Render();
        // Every arrow past the station's borders, and the control over it, runs off the station where the station
        // sends and to it where it receives, whichever way the diagram lies to the line's odd direction (found
        // 2026-12-29: Березовский's pointed the other way). And the list's arrow is the one over the track.
        std::map<std::string, double> middles;
        std::map<std::string, int> named; // two entry signals of one name: not told apart
        for (const auto& p : desk.console.layout->pieces)
            if (p.stretch_dir != 0) middles[p.section] = (p.a.x + p.b.x) / 2, ++named[p.section];
        for (const auto& p : desk.console.layout->pieces) {
            if (p.stretch_dir == 0 || p.section.size() < 3 || named[p.section] > 1) continue;
            const auto base = p.section.substr(0, p.section.size() - 2);
            const auto id = in.section(in.stations[s].name + ":" + base + "-1");
            if (id == sg::SectionId::none || in.at(id).stretch == sg::StretchId::none || !middles.contains(base + "-1") || !middles.contains(base + "-2")) continue;
            const auto& stretch = in.at(in.at(id).stretch);
            const auto k = in.at(id).stretch_track;
            if ((stretch.a == station) == (stretch.b == station)) continue;
            const int now = client.state().stretches[sg::ix(in.at(id).stretch)][k].dir;
            const int out = middles[base + "-2"] > middles[base + "-1"] ? +1 : -1;
            const int wanted = (now > 0 ? stretch.a : stretch.b) == station ? out : -out;
            ++arrows;
            turned += wanted != now;
            bool right_way = p.stretch_dir == wanted;
            if (const auto control = desk.console.state.stretch_controls.find(p.section); control != desk.console.state.stretch_controls.end())
                right_way = right_way && control->second.dir == wanted;
            for (const auto& c : desk.console.cells)
                for (const auto& row : c.tracks)
                    if (row.change_action == "desk.dir:" + std::to_string(sg::ix(in.at(id).stretch)) + ":" + std::to_string(k)) right_way = right_way && row.dir == wanted;
            if (!right_way) wrong_arrows += " " + in.stations[s].name + ": " + p.section + ";";
        }
        std::set<std::string> rows; // "stretch:track", as the buttons' actions have them
        for (const auto& c : desk.console.cells)
            for (const auto& t : c.tracks) rows.insert(t.change_action.substr(std::string("desk.dir:").size()));
        for (const auto id : {in.stations[s].left, in.stations[s].right}) {
            if (id == sg::StretchId::none) continue;
            const auto& stretch = in.at(id);
            for (std::size_t k = 0; k < stretch.tracks.size(); ++k) {
                if (rows.contains(std::to_string(sg::ix(id)) + ":" + std::to_string(k))) {
                    ++listed;
                    continue;
                }
                ++left_out;
                const std::string name = " " + in.stations[s].name + ": " + stretch.name + " " + stretch.tracks[k].name + ";";
                out_names += name;
                for (const auto& g : in.signals)
                    if (g.kind == sg::SignalKind::entry && g.behind != sg::SectionId::none && in.at(g.behind).stretch == id && in.at(g.behind).stretch_track == k) {
                        ++wrong;
                        wrong_names += name;
                    }
            }
        }
        for (const auto& c : desk.console.cells) // of a station turned about whole, each stretch is listed at its own side
            if (in.stations[s].name == "Казарка") check(c.right == (c.title.find("Рзд. 17 км") != std::string::npos), "Казарка: " + c.title + (c.right ? " at the right" : " at the left"));
        if (in.stations[s].name == "Немцово") {
            std::string tracks;
            for (const auto& c : desk.console.cells)
                if (c.right)
                    for (const auto& t : c.tracks) tracks += t.track + ";";
            check(tracks == "путь II;путь I;", route + ": Немцово lists its two main tracks to the line's end and no way to a works: " + tracks);
        }
    }
    std::cout << "stretch rows: " << route << ": " << listed << " tracks on the consoles, " << left_out << " left out:" << out_names << '\n';
    std::cout << "stretch arrows: " << route << ": " << arrows << ", " << turned << " of them on a diagram turned about to the line\n";
    check(wrong_arrows.empty(), route + ": every arrow runs as its track does:" + wrong_arrows);
    check(wrong == 0, route + ": no track with an entry signal is left out (" + std::to_string(wrong) + ":" + wrong_names + ")");
}

// The variant buttons of a route's stations as their consoles draw them (at the unit a station's labels
// have their room at): each has its place beside its own track (a tester 2026-12-26: a dot on the line, by a
// switch, read as a signal's lens), and neither the dot nor the name lies over a track, a signal, a
// switch, another name or another button.
void variant_names_on(const std::filesystem::path& root, const std::string& route) {
    namespace core = openrts::core;
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto path = core::VirtualPath::parse("ROUTES/" + route);
    std::string error;
    const auto network = path ? openrts::simulation::TrackNetwork::load(vfs, *path, &error) : nullptr;
    if (!network) {
        std::cout << "variant buttons: no " << route << '\n';
        return;
    }
    const auto built = sg::build_route_line(*network, openrts::formats::load_route_database(vfs, *path));
    check(built.ok(), route + " builds: " + built.error);
    if (!built.ok()) return;
    auto files = sg::console_files(*built.line, route, route, sg::RouteBuildOptions{}.search); // as the server and the console take it
    sim::LineFiles texts;
    texts.main = std::move(files.main);
    texts.texts = std::move(files.texts);
    const auto line = sim::load_line(std::move(texts));
    check(line.ok(), route + ": the consoles' line reads: " + line.error);
    if (!line.ok()) return;
    stretch_rows_on(line, route);
    const auto& in = *line.line->infra;
    std::size_t buttons = 0, undrawn = 0, under = 0, joined = 0, astray = 0;
    std::size_t dots_over = 0, names_over = 0; // over a track, a signal, a switch, a name or a button
    std::string where;
    float farthest = 0.0f, slowest = 0.0f, without = 0.0f;
    for (std::size_t s = 0; s < in.stations.size(); ++s) {
        const auto& view = line.line->stations[s];
        diagram::LiveState state;
        for (const auto& v : in.variants) {
            if (sg::ix(v.station) != s) continue;
            const auto it = view.shapes.find(v.edge);
            state.variants.push_back({v.name, it == view.shapes.end() ? std::vector<diagram::Point>{} : it->second, true, true});
        }
        if (state.variants.empty()) continue;
        const auto& box = view.layout.view;
        diagram::DrawOptions options;
        options.xscale = view.layout.xscale > 0.0 ? static_cast<float>(view.layout.xscale) : 1.0f;
        options.yscale = view.layout.yscale > 0.0 ? static_cast<float>(view.layout.yscale) : 1.0f;
        const float unit = view.layout.unit > 0.0 ? static_cast<float>(view.layout.unit) : 24.0f;
        const ImVec2 size{static_cast<float>(box[2] - box[0]) * options.xscale * unit, static_cast<float>(box[3] - box[1]) * options.yscale * unit};
        ImGui::NewFrame();
        ImGui::Begin("variants");
        {
            // Once before, so that the letters are in the fonts' texture; without the buttons, to compare.
            diagram::LiveState bare_state;
            (void)diagram::draw(ImGui::GetWindowDrawList(), ImRect{{0.0f, 0.0f}, size}, view.layout, state, options);
            const auto from = std::chrono::steady_clock::now();
            (void)diagram::draw(ImGui::GetWindowDrawList(), ImRect{{0.0f, 0.0f}, size}, view.layout, bare_state, options);
            without = std::max(without, std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - from).count());
        }
        const auto began = std::chrono::steady_clock::now();
        const auto g = diagram::draw(ImGui::GetWindowDrawList(), ImRect{{0.0f, 0.0f}, size}, view.layout, state, options);
        slowest = std::max(slowest, std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - began).count());
        ImGui::End();
        ImGui::Render();
        // How far a point is from a drawn line.
        const auto off = [](const ImVec2 p, const ImVec2 a, const ImVec2 b) {
            const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
            const float t = l2 > 0.0f ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
            return std::hypot(a.x + dx * t - p.x, a.y + dy * t - p.y);
        };
        const auto on_track = [&](const ImRect& r) { // a point of every few pixels of the box within the line's half width
            for (const auto& piece : view.layout.pieces) {
                const ImVec2 a = g.to_screen(piece.a), b = g.to_screen(piece.b);
                for (float x = r.Min.x; x <= r.Max.x; x += 1.0f)
                    for (float y = r.Min.y; y <= r.Max.y; y += 1.0f)
                        if (off({x, y}, a, b) < g.line / 2) return true;
            }
            return false;
        };
        for (const auto& v : state.variants) {
            ++buttons;
            const auto it = g.variant_names.find(v.name);
            if (it == g.variant_names.end()) {
                ++undrawn;
                continue;
            }
            const ImRect name = it->second, dot = g.variant_dots.find(v.name)->second;
            const auto over = [&](const ImRect& mine) -> std::string {
                if (on_track(mine)) return "a track";
                for (const auto& b : g.names)
                    if (mine.Overlaps(b)) return "a name or a signal";
                for (const auto& w : view.layout.switches)
                    if (const auto p = g.to_screen(w.at); mine.Overlaps({{p.x - g.line * 1.7f, p.y - g.line * 1.7f}, {p.x + g.line * 1.7f, p.y + g.line * 1.7f}})) return "switch " + w.number;
                for (const auto* boxes : {&g.variant_names, &g.variant_dots})
                    for (const auto& [other, b] : *boxes)
                        if (other != v.name && mine.Overlaps(b)) return other;
                return {};
            };
            if (const auto what = over(dot); !what.empty()) {
                ++dots_over;
                where += " " + in.stations[s].name + ":" + v.name + "'s dot/" + what;
            }
            if (const auto what = over(name); !what.empty()) {
                ++names_over;
                where += " " + in.stations[s].name + ":" + v.name + "/" + what;
            }
            // Its own track is the nearest one: the piece it is on, or the straight line that goes on from it.
            const ImVec2 c = dot.GetCenter();
            float own = FLT_MAX, any = FLT_MAX;
            ImVec2 foot{};
            for (std::size_t i = 1; i < v.at.size(); ++i) {
                const ImVec2 a = g.to_screen(v.at[i - 1]), b = g.to_screen(v.at[i]);
                const float dx = b.x - a.x, dy = b.y - a.y, l = std::max(1e-3f, std::hypot(dx, dy));
                const float straight = std::abs((c.x - a.x) * dy - (c.y - a.y) * dx) / l;
                const float along = ((c.x - a.x) * dx + (c.y - a.y) * dy) / l;
                const float past = std::max(0.0f, std::max(-along, along - l));
                if (past > g.unit * 2.3f || straight >= own) continue;
                own = straight;
                foot = {a.x + dx / l * along, a.y + dy / l * along};
            }
            for (const auto& piece : view.layout.pieces) any = std::min(any, off(c, g.to_screen(piece.a), g.to_screen(piece.b)));
            farthest = std::max(farthest, own / g.line);
            const auto leader = g.variant_leaders.find(v.name);
            if (leader != g.variant_leaders.end()) {
                // Joined by a thin line then, which begins at its own track and crosses no other.
                ++joined;
                const auto [from, to] = leader->second;
                for (float t = 0.3f; t <= 1.0f; t += 0.05f) {
                    const ImVec2 p{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
                    if (!on_track({p, p})) continue;
                    ++astray;
                    where += " " + in.stations[s].name + ":" + v.name + "'s line crosses a track";
                    break;
                }
            } else if (any < own - 0.5f) {
                ++astray;
                where += " " + in.stations[s].name + ":" + v.name + " nearer to another track";
            }
            if (c.y > foot.y + 0.5f) ++under;
        }
    }
    std::cout << "variant buttons: " << route << ": " << buttons << " on the diagrams (" << under << " under their track, " << joined << " joined to it by a line); dots over something " << dots_over << ", names " << names_over
              << ", nearer to another track " << astray << "; the farthest " << farthest << " lines' widths off its own; a station drawn in " << slowest << " ms at most, without them " << without << where << '\n';
    check(undrawn == 0, route + ": every button has its place on the diagram (" + std::to_string(undrawn) + " have none)");
    check(dots_over == 0, route + ": no dot lies over a track, a signal, a switch or a name (" + std::to_string(dots_over) + ":" + where + ")");
    check(names_over * 100 <= buttons, route + ": the buttons' names keep off them too (" + std::to_string(names_over) + " of " + std::to_string(buttons) + " do not:" + where + ")");
    check(astray == 0, route + ": each dot is nearest to its own track (" + std::to_string(astray) + " are not:" + where + ")");
}
#endif

// The overview's block signals by what the state says they show (line_desk.hpp, block_lights).
void block_signal_lights() {
    namespace sg = openrts::signalling;
    using A = sg::Aspect;
    // A stretch of five blocks with a signal at each joint, both ways.
    sg::Infrastructure in;
    in.sections.resize(5);
    in.stretches.resize(1);
    in.stretches[0].tracks.resize(1);
    auto& track = in.stretches[0].tracks[0];
    for (std::uint32_t i = 0; i < 5; ++i) track.sections.push_back(static_cast<sg::SectionId>(i));
    for (const int dir : {+1, -1})
        for (std::uint32_t joint = 1; joint < 5; ++joint) {
            sg::Signal s;
            s.kind = sg::SignalKind::block;
            s.dir = static_cast<std::int8_t>(dir);
            s.stretch = static_cast<sg::StretchId>(0);
            s.ahead = static_cast<sg::SectionId>(dir > 0 ? joint : joint - 1);
            s.behind = static_cast<sg::SectionId>(dir > 0 ? joint - 1 : joint);
            track.signals.push_back(static_cast<sg::SignalId>(in.signals.size()));
            in.signals.push_back(std::move(s));
        }
    // The order they are listed in is not the order they stand in.
    std::swap(track.signals[0], track.signals[2]);
    auto st = sg::initial_state(in);
    const auto show = [&](const std::initializer_list<A> odd, const std::initializer_list<A> even) {
        std::size_t i = 0;
        for (const auto a : odd) st.signals[i++].shown = a;
        for (const auto a : even) st.signals[i++].shown = a;
    };
    const auto lights = [&](const int blocks) {
        std::string text;
        for (const auto& l : block_lights(in, st, static_cast<sg::StretchId>(0), 0, blocks)) text += (text.empty() ? "" : " ") + l;
        return text;
    };
    show({A::green, A::yellow_green, A::yellow, A::red}, {A::off, A::off, A::off, A::off});
    st.stretches[0][0].dir = +1;
    check(lights(5) == "green yellow_green yellow red", "each joint has its own signal's light: " + lights(5));
    // The even way: the lights of that way, left to right; a burnt-out red is dark, not red.
    show({A::off, A::off, A::off, A::off}, {A::off, A::red, A::yellow_flashing, A::green});
    st.stretches[0][0].dir = -1;
    check(lights(5) == "off red yellow green", "the even way's lights: " + lights(5));
    // Another number of blocks on the picture: the nearest signal's, of two as near the one a train comes to first.
    show({A::green, A::yellow, A::red, A::green}, {});
    st.stretches[0][0].dir = +1;
    check(lights(3) == "yellow red", "three blocks for five: " + lights(3));
    check(lights(2) == "yellow", "two blocks for five, the joint between the second and the third: " + lights(2));
    check(lights(1).empty(), "one block has no joint inside");
    // A place where no block ends has no light of its own.
    in.signals[1].through = true;
    check(lights(5) == "green green red green", "the light of the signal whose block runs past it: " + lights(5));
    for (auto& s : in.signals) s.through = true;
    check(lights(5).empty(), "no signal, no light: by the occupancy as before");
}

} // namespace

int main(int argc, char** argv) {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1600.0f, 900.0f};
    io.DeltaTime = 1.0f / 60.0f;
    unsigned char* pixels = nullptr;
    int w = 0;
    int h = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);

#ifdef OPENRTS_WITH_ROUTES
    if (argc > 1) { // a game folder: its routes' stations
        for (const char* route : {"Kuban_RTS", "Pavlovsk_RTS", "Novokuznetsk", "Kievskij_hod_RTS", "Chernyshevsk_RTS", "Stepy_Priazovya", "Uspensk_RTS"}) variant_names_on(openrts::core::utf8_path(argv[1]), route);
        ImGui::DestroyContext();
        return failures == 0 ? 0 : 1;
    }
#else
    (void)argc;
    (void)argv;
#endif

    // «Поезда на участке»: the trains by number, as numbers.
    {
        std::vector<std::string> numbers{"2402", "998", "6651", "", "2001", "хоз.", "0035", "2402а", "35"};
        std::stable_sort(numbers.begin(), numbers.end(), [](const auto& a, const auto& b) { return train_number_before(a, b); });
        check(numbers == std::vector<std::string>{"0035", "35", "998", "2001", "2402", "2402а", "6651", "", "хоз."}, "the trains' numbers in order");
        check(!train_number_before("2402", "2402") && !train_number_before("", ""), "a number is not before itself");
    }

    block_signal_lights();

    // 27 stations, «все станции по окну», in a window of a laptop's height: they do not all fit at
    // the least gap, so the graph scrolls (and says so) rather than squeezing them.
    {
        GraphView view = long_line();
        GraphMini mini = mini_of(view);
        add_trains(mini);
        const Frame f = frame(view, mini, 1500.0f, 420.0f);
        check_rows(view, "27 stations by the window");
        check(view.rows.scrolls(), "27 stations in 420 px: the section scrolls rather than squeezes");
        check(view.rows.seen > 0 && view.rows.seen < 27, "27 stations in 420 px: some seen, not all (" + std::to_string(view.rows.seen) + ")");
        check_mini(view, mini, f.layout, "27 stations by the window");
        bool simpler = false;
        for (const auto& s : f.layout.stretches) simpler = simpler || s.shown != GraphMiniLayout::Blocks::all;
        check(simpler, "27 stations by the window: the tight stretches are drawn simpler");

        // The wheel over the graph scrolls it at «по окну» too (the rows need more than the window).
        const ImVec2 over{f.graph_origin.x + f.graph_size.x / 2, f.graph_origin.y + f.graph_size.y / 2};
        io.AddMousePosEvent(over.x, over.y);
        frame(view, mini, 1500.0f, 420.0f);
        io.AddMouseWheelEvent(0.0f, -1.0f);
        frame(view, mini, 1500.0f, 420.0f);
        check(view.scroll > 0.0, "the wheel scrolls the graph at «по окну»");
        // ... and over the mini-diagram: the graph's rows, the plates with them.
        const double before = view.scroll;
        const ImVec2 beside{f.mini_origin.x + f.mini_size.x / 2, f.mini_origin.y + f.mini_size.y / 2};
        io.AddMousePosEvent(beside.x, beside.y);
        frame(view, mini, 1500.0f, 420.0f);
        io.AddMouseWheelEvent(0.0f, -1.0f);
        frame(view, mini, 1500.0f, 420.0f);
        check(view.scroll > before, "the wheel over the mini-diagram scrolls the graph");
        const Frame g = frame(view, mini, 1500.0f, 420.0f);
        check_mini(view, mini, g.layout, "27 stations by the window, scrolled");
        io.AddMousePosEvent(-1.0f, -1.0f);
    }

    // The same at ×6, scrolled to the middle, with two stations opened into their tracks: the
    // plates follow the scale and the scroll, the stretches have room for all their sections.
    {
        GraphView view = long_line();
        view.height_scale = 6.0;
        view.scroll = 0.5;
        view.stations[5].opened = true;
        view.stations[6].opened = true;
        GraphMini mini = mini_of(view);
        add_trains(mini);
        const Frame f = frame(view, mini, 1500.0f, 560.0f);
        check_rows(view, "27 stations at ×6");
        check(view.rows.scrolls() && view.rows.offset > 0.0f, "×6: scrolled to the middle");
        check_mini(view, mini, f.layout, "27 stations at ×6");
        // Two stations 120 px apart or more leave room for six sections in full.
        int full = 0;
        for (std::size_t i = 0; i < f.layout.stretches.size(); ++i) {
            const bool all = f.layout.stretches[i].shown == GraphMiniLayout::Blocks::all;
            full += all ? 1 : 0;
            if (view.rows.first[i + 1] - view.rows.last[i] >= 120.0f) check(all, "×6: stretch " + std::to_string(i + 1) + " has room for its sections in full");
        }
        check(full >= 15, "×6: most stretches have all their sections (" + std::to_string(full) + " of 26)");
    }

    // Four stations (the plan's sheet 25): all of them in the window, every stretch in full.
    {
        GraphView view;
        const std::pair<const char*, double> stations[] = {{"Сосновка", 0.0}, {"Берёзово", 7.4}, {"Липовая", 16.5}, {"Кедровая", 24.8}};
        for (const auto& [name, km] : stations) {
            GraphStation s;
            s.name = name;
            s.km = km;
            view.stations.push_back(s);
        }
        GraphMini mini;
        mini.stations = view.stations;
        mini.blocks = {4, 5, 4};
        GraphMiniTrain t;
        t.number = "6814";
        t.stretch = 0;
        t.track = "II";
        t.block = 2;
        mini.trains.push_back(t);
        t.number = "2403";
        t.track = "I";
        t.block = 3;
        mini.trains.push_back(t);
        const Frame f = frame(view, mini, 1500.0f, 560.0f);
        check_rows(view, "4 stations");
        check(!view.rows.scrolls() && view.rows.seen == 4, "4 stations: all in the window, nothing to scroll");
        check_mini(view, mini, f.layout, "4 stations");
        for (const auto& s : f.layout.stretches) check(s.shown == GraphMiniLayout::Blocks::all, "4 stations: every stretch's sections in full");
        // On its own (a scene's block, no graph beside it): still no plate over another.
        GraphMini alone = mini;
        ImGui::NewFrame();
        Context context;
        const GraphMiniLayout lay = graph_mini_layout(alone, context, {0.0f, 0.0f}, {330.0f, 400.0f}, nullptr);
        ImGui::EndFrame();
        check(lay.plates.size() == 4, "on its own: four plates");
        for (std::size_t i = 0; i + 1 < lay.plates.size(); ++i) check(lay.plates[i].Max.y <= lay.plates[i + 1].Min.y, "on its own: plates apart");
    }

    test_typed_times();
    panels().mini = false; // its window would lie over the graph's clicked parts
    test_desk();
    test_card_words();
    test_desk_hand();
    test_desk_operations();
    test_cells();
    test_station_zoom();
    test_ground_click();
    test_why_card();
    test_crossing();
    test_variant_buttons();
    test_direction(false);
    test_direction(true);

    ImGui::DestroyContext();
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("dispatch graph layout: ok");
    return 0;
}
