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

#include <openrts/dispatch/desk.hpp>
#include <openrts/dispatch/graph.hpp>
#include <openrts/dispatch/line_desk.hpp>
#include <openrts/signalling/graph_marks.hpp>
#include <openrts/signalling/sim/local_session.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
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
    bool noted = false;
    for (const auto& row : sheet.schedule) noted = noted || row.back().find("вручную") != std::string::npos;
    check(noted, "and so does its schedule's note");
    bool by_hand = false;
    for (const auto& word : sheet.sources) by_hand = by_hand || word == "вручную";
    check(sheet.sources.size() == sheet.schedule.size() && by_hand, "and the source of the station's times");
    // The card: a button for each part, which opens in a window of its own, nothing in it scrolled.
    const auto window = [](const std::string& id) -> const ImGuiWindow* {
        for (const auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->Active && std::string(w->Name).find(id) != std::string::npos) return w;
        return nullptr;
    };
    far.desk.perform("graph.card:2501");
    far.draw(8); // its size settles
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
    for (const auto* w : ImGui::GetCurrentContext()->Windows) form = form || (w->Active && std::string(w->Name).find("###graph_form") != std::string::npos);
    check(form, "the ДСП has the form of a train's mark");
    type(dsp, "");
    check(hands(dsp) == 2 && dsp.client.marks.back().event == sg::GraphEvent::Kind::departed, "its Enter puts the departure after the arrival");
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

} // namespace

int main() {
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
    test_desk();
    test_desk_hand();
    test_cells();
    test_station_zoom();
    test_ground_click();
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
