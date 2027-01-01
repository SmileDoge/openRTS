// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The interlocking's infrastructure of a real route
// (signalling/route_infrastructure.hpp, stage 1 of
// docs/native-signalling-implementation.md): a station and a stretch written
// by hand as the derivation gives them, built into the graph the World runs
// on: the sections and their kinds, the switches, the signals, the stretch
// and its blocks, the routes found by the same search as on a drawn line
// (rules 5 among them), the variants and their limit, a wye's twist, the
// place of a train among the edges; then a route set on it, a train run
// through it by its extents and the route released.
//
// With a game folder (argv[1]): Kuban built whole (every station with its
// routes, within bounds of time and size), receptions set on it.
//
//   openrts_signalling_route_test --report <game> [route] [--slack N] [--variants N] [station…]
//       the numbers of a route: per station, the variants, the times, the
//       snapshot's size; with a station, its sections, signals and routes.


#include <openrts/assets/route_content.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/chain.hpp>
#include <openrts/signalling/crossing_watch.hpp>
#include <openrts/signalling/route_infrastructure.hpp>
#include <openrts/signalling/occupancy.hpp>
#include <openrts/signalling/route_crossings.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/route_profile.hpp>
#include <openrts/signalling/session.hpp>
#include <openrts/signalling/sim/line.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/signalling/sim/timetable_line.hpp>
#include <openrts/signalling/variants.hpp>
#include <openrts/signalling/way.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/simulation/crossings.hpp>
#include <openrts/simulation/electrification.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "signalling_hand_line.hpp"

namespace {

using namespace openrts;
using namespace openrts::tests;
namespace sg = openrts::signalling;
using sg::ix;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

double since(const std::chrono::steady_clock::time_point from) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

const sg::Section* section(const sg::Infrastructure& in, const std::string& key) {
    const auto id = in.section(key);
    return id == sg::SectionId::none ? nullptr : &in.at(id);
}

bool has_route(const sg::Infrastructure& in, const std::string& key) { return in.route(key) != sg::RouteId::none; }

std::string routes_of(const sg::Infrastructure& in, const sg::StationId station) {
    std::string text;
    for (const auto id : in.at(station).routes) text += " [" + in.at(id).key + "]";
    return text;
}

void test_station() {
    auto l = double_track(false);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "the hand-made line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto& r = built.report;
    check(in.stations.size() == 2 && in.stations[0].name == "А" && in.stations[1].name == "Б", "two stations, the even end's first");
    check(in.switches.size() == 6, "six switches (" + std::to_string(in.switches.size()) + ")");
    check(r.twists == 0 && r.slot_errors == 0 && r.bad_junctions == 0, "no twist, no bad junction on a plain station");
    check(r.orientation_classes == 1, "one class of directions (" + std::to_string(r.orientation_classes) + ")");
    const auto a = in.station("А");
    // The sections and their kinds.
    for (const auto* key : {"А:IП", "А:IIП", "А:3П", "А:НП", "А:НДП", "А:ЧП", "А:ЧДП"}) {
        const auto* s = section(in, key);
        check(s && s->kind == sg::SectionKind::track, std::string("section ") + key + " is a track");
    }
    check(section(in, "А:IП") && section(in, "А:IП")->track == "I", "IП is track I's section");
    check(in.at(a).tracks.size() == 3, "the station's three tracks have their sections");
    std::size_t switch_sections = 0, plain_sections = 0;
    for (const auto id : in.at(a).sections)
        if (in.at(id).kind == sg::SectionKind::switch_area) ++(in.at(id).switches.empty() ? plain_sections : switch_sections);
    check(switch_sections == 6 && r.switch_sections == 6, "a section a switch (" + std::to_string(switch_sections) + ")");
    check(plain_sections == 2 && r.plain_sections == 2, "the 200 m between two switches, stem to stem, have a part of their own in each throat (" + std::to_string(plain_sections) + ")");
    for (const auto& w : in.switches) {
        check(w.stem != sg::no_edge && w.plus != sg::no_edge && w.minus != sg::no_edge, "switch " + w.number + " has its three ways");
        for (const auto e : {w.stem, w.plus, w.minus}) check(in.edges[e].section == w.section, "switch " + w.number + ": its ways begin in its own section");
        check(in.at(w.section).name == w.number + "СП", "switch " + w.number + " lies in " + w.number + "СП");
    }
    // The numbers by the CIS rule: odd from the even end.
    {
        std::set<std::string> numbers;
        for (const auto& w : in.switches) numbers.insert(w.number);
        check(numbers == std::set<std::string>{"1", "3", "5", "2", "4", "6"}, "the switches are numbered 1, 3, 5 and 2, 4, 6");
    }
    std::size_t paired = 0;
    for (const auto& w : in.switches)
        if (w.pair != sg::SwitchId::none) ++paired;
    check(paired == 4, "two crossovers: four switches in pairs (" + std::to_string(paired) + ")");
    // The signals.
    const auto n = in.signal("А:Н");
    check(n != sg::SignalId::none && in.at(n).kind == sg::SignalKind::entry && in.at(n).dir == +1, "Н is an entry signal for odd trains");
    const auto ch = in.signal("А:Ч");
    check(ch != sg::SignalId::none && in.at(ch).dir == -1, "Ч serves even trains");
    check(in.signal("А:НД") != sg::SignalId::none && in.at(in.signal("А:НД")).wrong_track, "НД is the entry from the wrong track");
    check(in.signal("Б:Н") != sg::SignalId::none && in.signal("Б:Н") != n, "station Б has its own Н");
    if (n != sg::SignalId::none) {
        check(in.at(n).ahead == in.section("А:НП"), "past Н lies НП");
        check(!in.at(n).approach.empty() && in.at(in.at(n).approach.front()).kind == sg::SectionKind::block, "before Н lies a block of the stretch");
    }
    // The stretches: the line's end — А and А — Б; two tracks each, I odd and II even.
    check(in.stretches.size() == 2, "two stretches (" + std::to_string(in.stretches.size()) + ")");
    const auto ab = in.stretch("А — Б");
    check(ab != sg::StretchId::none, "the stretch А — Б");
    if (ab != sg::StretchId::none) {
        const auto& st = in.at(ab);
        check(st.tracks.size() == 2, "А — Б has two tracks");
        if (st.tracks.size() == 2) {
            check(st.tracks[0].name == "I" && st.tracks[0].normal_dir == +1, "its track I runs the odd way");
            check(st.tracks[1].name == "II" && st.tracks[1].normal_dir == -1, "its track II runs the even way");
            check(st.tracks[0].sections.size() == 2 && st.tracks[1].sections.size() == 2, "each cut in two blocks at its signal");
            check(st.tracks[0].signals.size() == 2, "a border each way between two blocks");
            for (const auto& tr : st.tracks)
                for (const auto id : tr.sections) check(in.at(id).kind == sg::SectionKind::block, "a stretch's section is a block");
        }
        check(in.at(a).right == ab && in.at(in.station("Б")).left == ab, "it is А's right and Б's left");
    }
    check(r.signals_made == 4, "a border made for the other way at each of the four block signals (" + std::to_string(r.signals_made) + ")");
    // The blocks next to a station under the names its diagram draws them by, the other station's too.
    check(section(in, "А:ЧД-1") != nullptr, "the first block past ЧД is «ЧД-1» of А");
    check(section(in, "Б:Н-1") != nullptr, "the first block before Б's Н is «Н-1» of Б");
    check(section(in, "Б:Н-2") == section(in, "А:ЧД-1") && section(in, "Б:Н-2") != nullptr, "a block both diagrams draw answers to both names");
    // The routes.
    const auto text = routes_of(in, a);
    for (const auto* key : {"А:Н-IП", "А:Н-3П", "А:НД-IIП", "А:НД-IП", "А:НД-3П", "А:Ч-IIП", "А:Ч-IП", "А:Ч-3П", "А:ЧД-IП", "А:ЧД-3П", "А:НI-Б",
                            "А:Н3-Б", "А:НII-Б", "А:ЧI-перегон", "А:ЧII-перегон"})
        check(has_route(in, key), std::string("route ") + key + " is found among:" + text);
    check(has_route(in, "А:НI-Б по II"), "from НI by the wrong track of the stretch:" + text);
    if (const auto id = in.route("А:НI-Б по II"); id != sg::RouteId::none) check(in.at(id).wrong_track && in.at(id).diverging, "it is by the wrong track, over a minus");
    if (const auto id = in.route("А:Н-3П"); id != sg::RouteId::none) {
        const auto& route = in.at(id);
        check(route.cls == sg::RouteClass::reception && route.diverging && route.track_end, "Н → 3П is a reception over a minus");
        check(route.end_signal == in.signal("А:Ч3") && route.next_signal == in.signal("А:Н3"), "it ends at Ч3 as clicked, Н3 the next signal");
        check(route.sections.size() == 5 && route.sections.front() == in.section("А:НП") && route.sections.back() == in.section("А:3П"),
              "it locks НП, two switch sections with the part between them and 3П (" + std::to_string(route.sections.size()) + ")");
    }
    // Rules 5: no shunting signal at the throat's edge, no shunting route toward the stretch.
    std::size_t shunting = 0;
    for (const auto id : in.at(a).routes) {
        const auto& route = in.at(id);
        if (route.kind != sg::RouteKind::shunting) continue;
        ++shunting;
        check(!route.behind_signal, "no shunting route behind a signal where none stands: " + route.key);
        for (const auto* key : {"А:НП", "А:НДП", "А:ЧП", "А:ЧДП"}) check(route.destination != in.section(key), "no shunting route toward the stretch: " + route.key);
    }
    check(shunting == 0, "every shunting move here would run out toward a stretch: none is found (" + std::to_string(shunting) + ")");
    // A train's place among the edges.
    const auto piece_i = l.m.t.pieces[l.p_i].tdb;
    const auto e = built.binding.edge_at(piece_i, 500.0);
    check(e != sg::no_edge && in.edges[e].section == in.section("А:IП"), "500 m along track I's piece is in IП");
    const auto near = built.binding.edge_at(piece_i, 5.0);
    check(near != sg::no_edge && in.at(in.edges[near].section).kind == sg::SectionKind::switch_area, "5 m from the switch is in its section");
    check(built.binding.edge_at(999999, 0.0) == sg::no_edge, "no edge for a piece the route has not");
    check(built.binding.switch_junction.size() == in.switches.size() && built.binding.signal_items.size() == in.signals.size(),
          "every switch has its junction, every signal its items");
    {
        std::int64_t mm = 0;
        for (const auto& span : built.binding.pieces.at(piece_i)) mm += in.edges[span.edge].length_mm;
        check(mm == 1000000, "the edges of a piece add up to its length (" + std::to_string(mm) + " mm)");
    }
}

// A park of a station joining a stretch's main track out on the line (testers 2026-12-21, Kuban's
// Краснодар-1 — Краснодар-2: Краснодар-2's yard of tracks 31–35 on main track I took the track as
// its area, the stretch kept only track II). The stations derived from labels, the line built:
//
//   II  ─НД──────[А II]──────Ч────────────────2────────────────НД──────[Б II]──────Ч──
//   I   ─Н──<a1>─[А I]─<a2>──ЧД─────────<j>─────────1──────────Н──<b1>─[Б I]─<b2>──ЧД──
//            \──[А 3]──/                /                          \──[Б 3]──/
//                          [Б 31]──<p>─/
//                          [Б 32]──/
void test_park_on_stretch() {
    Maker m;
    using F = sg::SignalFunction;
    // Track I.
    const auto w1 = m.end(0, 0);
    const auto a1 = m.sw(1200, 0); // its stem west, track 3 on its minus
    const auto a2 = m.sw(1800, 0); // its stem east
    const auto j = m.sw(5000, 0);  // the park's junction: its stem east, the line west on its plus, the park on its minus
    const auto b1 = m.sw(9200, 0);
    const auto b2 = m.sw(9800, 0);
    const auto e1 = m.end(11000, 0);
    const auto p_w1 = m.piece(w1, 0, a1, 0);
    const auto p_ai = m.piece(a1, 1, a2, 1);
    const auto p_a3 = m.piece(a1, 2, a2, 2, 610);
    const auto p_line_w = m.piece(a2, 0, j, 1);
    const auto p_line_e = m.piece(j, 0, b1, 0);
    const auto p_bi = m.piece(b1, 1, b2, 1);
    const auto p_b3 = m.piece(b1, 2, b2, 2, 610);
    const auto p_e1 = m.piece(b2, 0, e1, 0);
    // The park: its switch 300 m off the junction, its two tracks.
    const auto p = m.sw(4700, -40); // its stem toward the junction
    const auto end31 = m.end(4400, -40);
    const auto end32 = m.end(4400, -46);
    const auto p_conn = m.piece(j, 2, p, 0);
    const auto p_31 = m.piece(p, 1, end31, 0);
    const auto p_32 = m.piece(p, 2, end32, 0);
    // Track II, no switch.
    const auto w2 = m.end(0, 5);
    const auto e2 = m.end(11000, 5);
    const auto p_ii = m.piece(w2, 0, e2, 0);
    // The entry signals; a block signal on each track of the stretch, track I's between the junction and Б.
    m.signal(p_w1, 900, +1, "Н", F::entry);
    m.signal(p_line_w, 300, -1, "ЧД", F::entry, true);
    m.signal(p_line_e, 2000, +1, "1", F::block);
    m.signal(p_line_e, 3900, +1, "Н", F::entry);
    m.signal(p_line_e, 7, -1, "МС", F::shunt); // the junction's shunting signal, 7 m before it
    m.signal(p_e1, 300, -1, "ЧД", F::entry, true);
    m.signal(p_ii, 900, +1, "НД", F::entry, true);
    m.signal(p_ii, 2100, -1, "Ч", F::entry);
    m.signal(p_ii, 5500, -1, "2", F::block);
    m.signal(p_ii, 8900, +1, "НД", F::entry, true);
    m.signal(p_ii, 10100, -1, "Ч", F::entry);
    m.signal(p_ai, 550, +1, "НI", F::exit);
    m.signal(p_ai, 50, -1, "ЧI", F::exit);
    m.signal(p_bi, 550, +1, "НI", F::exit);
    m.signal(p_bi, 50, -1, "ЧI", F::exit);
    // The labels the stations are derived from.
    const auto label = [&](const std::string& text, const std::uint32_t piece, const double from, const double to) {
        sg::RouteTrack::Mark mark;
        mark.kind = sg::RouteTrack::Mark::Kind::siding;
        mark.text = text;
        mark.spans = {{piece, from, to}};
        m.t.marks.push_back(mark);
    };
    label("А п.I", p_ai, 50, 550);
    label("А п.3", p_a3, 50, 560);
    label("А п.II", p_ii, 1000, 2000);
    label("Б п.I", p_bi, 50, 550);
    label("Б п.3", p_b3, 50, 560);
    label("Б п.II", p_ii, 9000, 10000);
    label("Б п.31", p_31, 0, m.t.pieces[p_31].length);
    label("Б п.32", p_32, 0, m.t.pieces[p_32].length);
    const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
    const formats::RouteDatabase database;
    const auto rs = sg::derive_stations(m.t, network, database);
    const auto* b = rs.find("Б");
    check(rs.find("А") != nullptr && b != nullptr, "the park on the stretch: stations А and Б derived");
    if (!b) return;
    // Б's area: its park and its switch at the junction, the main track from Б's Н on; not the line.
    bool park = false, line = false;
    for (const auto& a : b->area) {
        park = park || a.piece == p_conn || a.piece == p_31;
        if (a.piece == p_line_w || (a.piece == p_line_e && a.from < 3899.0)) line = true;
    }
    check(park, "the park on the stretch: Б's area has its park");
    check(!line, "the park on the stretch: Б's area takes no main track past its Н, from the junction neither way");
    check(b->line_junctions == std::vector<std::uint32_t>{j}, "the park on the stretch: its junction is Б's one out on the line");
    const auto* a_st = rs.find("А");
    check(a_st != nullptr && a_st->line_junctions.empty(), "the park on the stretch: А has none");
    const auto built = sg::build_route(m.t, rs);
    check(built.ok(), "the park on the stretch: the line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto sb = in.station("Б");
    check(sb != sg::StationId::none, "the park on the stretch: Б built");
    if (sb == sg::StationId::none) return;
    check(in.at(sb).switches.size() == 4, "the park on the stretch: Б keeps its two switches, its park's and the junction's (" +
                                              std::to_string(in.at(sb).switches.size()) + ")");
    bool has_31 = false;
    for (const auto& tr : in.at(sb).tracks) has_31 = has_31 || tr.number == "31";
    check(has_31, "the park on the stretch: track 31 is Б's");
    // The junction's shunting signal stays the park's: the few metres to the switch are its section.
    const auto ms = in.signal("Б:МС");
    check(ms != sg::SignalId::none && in.at(ms).station == sb, "the park on the stretch: МС at the junction is Б's");
    if (ms != sg::SignalId::none) {
        bool into_park = false;
        for (const auto id : in.at(sb).routes) into_park = into_park || (in.at(id).start == ms && in.at(id).destination == in.section("Б:31П"));
        check(into_park, "the park on the stretch: a shunting route from МС into track 31:" + routes_of(in, sb));
    }
    check(built.report.chains_joined == 1, "the park on the stretch: track I's blocks joined through the junction (" +
                                               std::to_string(built.report.chains_joined) + ")");
    const auto ab = in.stretch("А — Б");
    check(ab != sg::StretchId::none, "the park on the stretch: the stretch А — Б");
    if (ab == sg::StretchId::none) return;
    const auto& st = in.at(ab);
    check(st.tracks.size() == 2, "the park on the stretch: А — Б has both tracks (" + std::to_string(st.tracks.size()) + ")");
    if (st.tracks.size() != 2) return;
    check(st.tracks[0].name == "I" && st.tracks[0].normal_dir == +1, "the park on the stretch: track I runs the odd way");
    check(st.tracks[1].name == "II" && st.tracks[1].normal_dir == -1 && st.tracks[1].sections.size() == 2,
          "the park on the stretch: track II, the even way, two blocks");
    // Track I: a block from А's ЧД to the junction, two on from it past the block signal 1 to Б's Н.
    check(st.tracks[0].sections.size() == 3, "the park on the stretch: track I's three blocks (" + std::to_string(st.tracks[0].sections.size()) + ")");
    for (const auto& tr : st.tracks)
        for (const auto id : tr.sections) check(in.at(id).kind == sg::SectionKind::block, "the park on the stretch: a stretch's section is a block");
    check(in.at(in.station("А")).right == ab && in.at(sb).left == ab, "the park on the stretch: it is А's right and Б's left");
}

// One station under two spellings (docs "One station under two names": the platforms' «Водный»,
// the route database's «рзд. Водный» on Novokuznetsk; «Каспийск - Курорт» and «Каспийск-Курорт» on
// Chernyshevsk were two consoles each). Two places of the name, each with its own entries:
//
//   ─Н──<a1>─[Водный I = рзд. Водный 1]─<a2>──Ч─────1────2─────Н──<b1>─[ст. Водный I]─<b2>──Ч──
//        \──────[рзд. Водный 3]────────/                            \──[ст. Водный 3]──/
void test_two_spellings() {
    const auto core = [](const char* a, const char* b, const bool same) {
        check((sg::station_name_core(a) == sg::station_name_core(b)) == same,
              std::string("the names «") + a + "» and «" + b + "»: " + (same ? "one" : "two") + " («" + sg::station_name_core(a) + "», «" +
                  sg::station_name_core(b) + "»)");
    };
    core("Каспийск - Курорт", "Каспийск-Курорт", true);
    core("Каспийск – Курорт", "КАСПИЙСК -Курорт", true);
    core("Водный", "рзд. Водный", true);
    core("Водный", "рзд.Водный", true);
    core("Водный", "Разъезд Водный", true);
    core("ст.Стрий", "Станція Стрий", true);
    core("о.п. Лесная", "ст. Лесная", true);
    core("Рзд. 1412Км", "Рзд. 1412 км", true);
    core("Б/п 1466км", "Б/п 1466 км", true);
    core("\x43ибирь", "Сибирь", true); // a Latin C
    core("\x43\x41\x42", "САВ", false); // a word all in Latin
    // Other places: a number, a hyphen or a space in the name, a word that only begins as a kind.
    core("Успенская", "Успенская-II", false);
    core("Успенская II", "Успенская-II", false);
    core("Краснодар-1", "Краснодар-2", false);
    core("Нижневолжск", "Нижневолжск ЭЧ", false);
    core("Степная", "епная", false);
    core("Опорная", "орная", false);
    core("Рзд. 17 км", "Рзд. 35 км", false);
    core("Б/п 1466 км", "1466 км", false);
    check(!sg::station_name_core("Станция").empty(), "a kind alone is a name");

    Maker m;
    using F = sg::SignalFunction;
    const auto w = m.end(0, 0);
    const auto a1 = m.sw(1200, 0);
    const auto a2 = m.sw(1800, 0);
    const auto b1 = m.sw(9200, 0);
    const auto b2 = m.sw(9800, 0);
    const auto e = m.end(11000, 0);
    const auto p_w = m.piece(w, 0, a1, 0);
    const auto p_ai = m.piece(a1, 1, a2, 1);
    const auto p_a3 = m.piece(a1, 2, a2, 2, 610);
    const auto p_line = m.piece(a2, 0, b1, 0);
    const auto p_bi = m.piece(b1, 1, b2, 1);
    const auto p_b3 = m.piece(b1, 2, b2, 2, 610);
    const auto p_e = m.piece(b2, 0, e, 0);
    m.signal(p_w, 900, +1, "Н", F::entry);
    m.signal(p_line, 300, -1, "Ч", F::entry);
    m.signal(p_line, 7100, +1, "Н", F::entry);
    m.signal(p_e, 300, -1, "Ч", F::entry);
    const auto mark = [&](const bool platform, const std::string& station, const std::string& text, const std::uint32_t piece, const double from,
                          const double to) {
        sg::RouteTrack::Mark made;
        made.kind = platform ? sg::RouteTrack::Mark::Kind::platform : sg::RouteTrack::Mark::Kind::siding;
        made.station = station;
        made.text = text;
        made.spans = {{piece, from, to}};
        m.t.marks.push_back(made);
    };
    mark(true, "Водный", "Водный п.I", p_ai, 100, 500);
    mark(true, "ст. Водный", "ст. Водный п.I", p_bi, 100, 500);
    mark(true, "рзд.Водный", "рзд.Водный п.3", p_a3, 50, 560);
    mark(false, "", "рзд.Водный п.1", p_ai, 50, 550);
    mark(false, "", "разъезд Водный п.5", p_w, 1000, 1100); // of the label alone: no «разъезд» park
    mark(false, "", "ст. Водный п.3", p_b3, 50, 560);
    const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
    const formats::RouteDatabase database;
    const auto rs = sg::derive_stations(m.t, network, database);
    std::string names;
    for (const auto& s : rs.stations) names += " «" + s.name + "»";
    check(rs.stations.size() == 2, "two spellings: the place under two is one station, the other place of the name stays:" + names);
    const auto* here = rs.find("Водный");
    const auto* there = rs.find("ст. Водный");
    check(here != nullptr && here == rs.find("рзд.Водный"), "two spellings: either finds the station");
    check(here != nullptr && there != nullptr && here != there, "two spellings: the same name past the entry signals is another station");
    if (!here || !there || here == there) return;
    check(here->name == "Водный", "two spellings: the platforms' name shown («" + here->name + "»)");
    std::string numbers;
    std::size_t platforms = 0;
    for (const auto& tr : here->tracks) {
        numbers += " " + tr.number;
        platforms += tr.platform ? 1 : 0;
    }
    check(here->tracks.size() == 3 && platforms == 2, "two spellings: its tracks I (and 1, the same rails), 3 and 5:" + numbers);
    check(here->parks.empty(), "two spellings: the place's kind is no park of it");
    std::size_t open = 0;
    for (const auto* s : {here, there})
        for (const auto& c : s->cuts) open += c.signal < 0 ? 1 : 0;
    check(here->cuts.size() == 2 && there->cuts.size() == 2 && open == 0, "two spellings: each area ends at its two entries");
    bool said = false;
    for (const auto& n : rs.notes) said = said || n.find("рзд.Водный") != std::string::npos;
    check(said, "two spellings: a note says so");

    // The platforms' halt on a station's main track (Malohitovka_V's «ОП. НОВОРОДНИКОВЫЙ»), the
    // station named by its labels only: one station, by its own name.
    m.t.marks.clear();
    mark(true, "ОП. ЛЕСНАЯ", "ОП. ЛЕСНАЯ п.I", p_ai, 100, 500);
    mark(false, "", "Лесная п.3", p_a3, 50, 560);
    mark(true, "Водный", "Водный п.I", p_bi, 100, 500);
    const auto halted = sg::derive_stations(m.t, network, database);
    const auto* station = halted.find("Лесная");
    check(halted.stations.size() == 2 && station != nullptr && station == halted.find("ОП. ЛЕСНАЯ"), "a station and its halt: one");
    check(station && station->name == "Лесная" && station->key == sg::station_key("Лесная"),
          "a station and its halt: the station's name («" + (station ? station->name : std::string()) + "»)");
    check(station && station->tracks.size() == 2, "a station and its halt: the tracks of both");
    said = false;
    for (const auto& n : halted.notes) said = said || (n.find("«Лесная»") != std::string::npos && n.find("«ОП. ЛЕСНАЯ»") != std::string::npos);
    check(said, "a station and its halt: the note names both");
}

void test_rules5() {
    auto l = double_track(true);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "the line with М1 builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto a = in.station("А");
    const auto m1 = in.signal("А:М1");
    check(m1 != sg::SignalId::none && in.at(m1).kind == sg::SignalKind::shunt, "М1 is a shunting signal of А");
    const auto text = routes_of(in, a);
    // An even shunting move from track I toward the stretch ends behind М1, which brings it back.
    check(has_route(in, "А:ЧI-за М1 м"), "ЧI → за М1 is found among:" + text);
    if (const auto id = in.route("А:ЧI-за М1 м"); id != sg::RouteId::none) {
        const auto& route = in.at(id);
        check(route.behind_signal && route.end_signal == m1, "it ends behind М1");
        check(route.destination == in.section("А:НП"), "its end is the section before the entry signal");
        for (const auto s : route.sections) check(in.at(s).kind == sg::SectionKind::switch_area, "it locks the throat only");
        check(in.find_route(route.start, m1, sg::SectionId::none, sg::RouteKind::shunting) == &route, "it is picked by its signal");
        check(in.find_route(route.start, sg::SignalId::none, in.section("А:НП"), sg::RouteKind::shunting) == nullptr, "and never by the section");
    }
    check(has_route(in, "А:М1-IП м"), "М1 → IП is found among:" + text);
    // The other throat has no such signal: still no route toward the stretch there.
    for (const auto id : in.at(a).routes) {
        const auto& route = in.at(id);
        if (route.kind == sg::RouteKind::shunting && route.behind_signal) check(route.end_signal == m1, "only М1 ends a move toward a stretch: " + route.key);
    }
}

// The variant buttons of a line (signalling/variants.hpp), whatever its stations: every way that is not
// the main one is told from each better one by a button; its own buttons and its ends give it back; no
// button is there for nothing; the numbers go from В1 with no gap; a second count gives the same.
void variant_buttons(const sg::Infrastructure& in, const std::string& what) {
    std::size_t ways = 0, untold = 0, not_found = 0, unnamed = 0, dark = 0, spare = 0, lost = 0;
    std::set<sg::VariantId> needed;
    std::set<std::pair<std::uint16_t, std::string>> names;
    std::string example;
    const auto note = [&](std::size_t& count, const std::string& key) {
        if (count++ == 0 && example.empty()) example = key;
    };
    const auto has = [](const std::vector<sg::VariantId>& list, const sg::VariantId v) { return std::find(list.begin(), list.end(), v) != list.end(); };
    for (std::size_t i = 0; i < in.table_routes(); ++i) {
        const auto id = static_cast<sg::RouteId>(i);
        const auto& r = in.at(id);
        const auto others = sg::other_ways(in, id);
        const auto better = std::count_if(others.begin(), others.end(), [&](const sg::RouteId o) { return o < id; });
        if (better == 0) {
            if (!r.via.empty()) note(unnamed, r.key);
            continue;
        }
        ++ways;
        for (const auto o : others) {
            if (o > id) continue;
            const auto& theirs = in.at(o).buttons;
            std::vector<sg::VariantId> tell;
            for (const auto b : r.buttons)
                if (!has(theirs, b)) tell.push_back(b);
            if (tell.empty()) note(untold, r.key);
            if (tell.size() == 1) needed.insert(tell.front());
        }
        if (r.via.empty() || !r.name.ends_with(" через " + sg::variant_names(in, r.via))) note(unnamed, r.key);
        const auto end = sg::end_of(r);
        check(r.ends_at(end.signal, end.section), what + ": a command can name the end of " + r.key);
        const auto* found = sg::find_route(in, r.start, r.via, end.signal, end.section, r.kind);
        // Another pair of ends under one click (two junction signals of one track) may have a way there of its own.
        if (!found || (found != &r && sg::same_ends(in, *found, r))) note(not_found, r.key + " by " + sg::variant_names(in, r.via) + " gives " + (found ? found->key : "nothing"));
        const auto lit = sg::variants_ahead(in, r.start, r.kind, {});
        for (const auto b : r.via)
            if (!has(lit, b)) note(dark, r.key);
        // Its own piece of track is on the way, and not on a better one's.
        for (const auto b : r.via)
            if (const auto e = in.variants[ix(b)].edge; std::find(r.path.begin(), r.path.end(), e) == r.path.end()) note(lost, r.key);
    }
    for (std::size_t v = 0; v < in.variants.size(); ++v) {
        if (!needed.contains(static_cast<sg::VariantId>(v))) note(spare, in.variants[v].name);
        names.insert({static_cast<std::uint16_t>(in.variants[v].station), in.variants[v].name});
    }
    check(untold == 0, what + ": every way is told from the better ones by a button (" + std::to_string(untold) + " of " + std::to_string(ways) + " not: " + example + ")");
    check(unnamed == 0, what + ": the buttons are in the names of the ways that need them, and only there (" + std::to_string(unnamed) + ": " + example + ")");
    check(not_found == 0, what + ": the start, its buttons and the end give each way back (" + std::to_string(not_found) + " not: " + example + ")");
    check(dark == 0, what + ": each way's buttons are lit from its start (" + std::to_string(dark) + " not: " + example + ")");
    check(lost == 0, what + ": a way runs over its buttons (" + std::to_string(lost) + " not: " + example + ")");
    check(spare == 0, what + ": no button is there for nothing (" + std::to_string(spare) + " of " + std::to_string(in.variants.size()) + ": " + example + ")");
    std::map<sg::StationId, std::size_t> per;
    for (const auto& v : in.variants) check(v.name == "В" + std::to_string(++per[v.station]), what + ": the buttons are numbered from В1 with no gap");
    check(names.size() == in.variants.size(), what + ": no two buttons of a station have one name");
    // Counted again from the same table, the same.
    auto again = in;
    sg::place_variants(again);
    bool same = again.variants.size() == in.variants.size();
    for (std::size_t v = 0; same && v < in.variants.size(); ++v) same = again.variants[v].edge == in.variants[v].edge && again.variants[v].name == in.variants[v].name;
    for (std::size_t i = 0; same && i < in.routes.size(); ++i) same = again.routes[i].name == in.routes[i].name && again.routes[i].via == in.routes[i].via;
    check(same, what + ": the buttons come out the same each time");
}

// Crossovers up and down between two parallel tracks, six times over: many ways between two ends.
void test_variants() {
    Maker m;
    const auto station = m.station("В");
    const int rungs = 6;
    const auto a0 = m.end(0, 0), a1 = m.end(0, 5);
    std::uint32_t prev0 = a0, prev1 = a1;
    int port0 = 0, port1 = 0;
    std::uint32_t first0 = 0, first1 = 0;
    std::vector<std::uint32_t> inner;
    for (int i = 0; i < rungs; ++i) {
        const double x = 1000 + 400.0 * i;
        const auto up_from = m.sw(x, 0);         // lower: its stem west, the way up on its minus
        const auto up_to = m.sw(x + 100, 5);     // upper: its stem east
        const auto down_from = m.sw(x + 200, 5); // upper: its stem west, the way down on its minus
        const auto down_to = m.sw(x + 300, 0);   // lower: its stem east
        const auto p0 = m.piece(prev0, port0, up_from, 0);
        const auto p1 = m.piece(prev1, port1, up_to, 1);
        if (i == 0) {
            first0 = p0;
            first1 = p1;
        } else {
            inner.push_back(p0);
            inner.push_back(p1);
        }
        inner.push_back(m.piece(up_from, 2, up_to, 2, 110));
        inner.push_back(m.piece(up_to, 0, down_from, 0));
        inner.push_back(m.piece(up_from, 1, down_to, 1));
        inner.push_back(m.piece(down_from, 2, down_to, 2, 110));
        prev0 = down_to;
        port0 = 0;
        prev1 = down_from;
        port1 = 1;
    }
    const double far = 1000 + 400.0 * rungs + 2000;
    const auto b0 = m.end(far, 0), b1 = m.end(far, 5);
    const auto last0 = m.piece(prev0, port0, b0, 0);
    const auto last1 = m.piece(prev1, port1, b1, 0);
    using F = sg::SignalFunction;
    m.signal(first0, 500, +1, "Н", F::entry);
    m.signal(first1, 500, +1, "НД", F::entry, true);
    m.signal(last0, 300, -1, "ЧI", F::exit);
    m.signal(last1, 300, -1, "ЧII", F::exit);
    m.signal(last0, 1300, +1, "НI", F::exit);
    m.signal(last1, 1300, +1, "НII", F::exit);
    m.area(station, first0, 500, m.t.pieces[first0].length);
    m.area(station, first1, 500, m.t.pieces[first1].length);
    for (const auto p : inner) m.whole(station, p);
    m.area(station, last0, 0, 1300);
    m.area(station, last1, 0, 1300);
    m.track(station, "I", last0, 300, 1300);
    m.track(station, "II", last1, 300, 1300);
    sg::RouteBuildOptions options;
    {
        // By default every way with up to two crossovers more than the best one is kept, and nothing found is left out.
        const auto t = std::chrono::steady_clock::now();
        const auto all = sg::build_route(m.t, m.rs, {}, options);
        const double took = since(t);
        check(all.ok(), "the ladder builds with every way kept: " + all.error);
        if (all.ok()) {
            const auto& c = all.report.search.stations[0];
            check(c.variants_dropped == 0 && c.most_ways > 6, "every way found is kept (" + std::to_string(c.most_ways) + " between two ends, " + std::to_string(c.variants_dropped) + " left out)");
            check(has_route(*all.infra, "В:Н-IП в2"), "a way off the straight track and back is one of them");
            check(all.infra->routes.size() < 400, "the table stays small (" + std::to_string(all.infra->routes.size()) + " routes)");
            check(took < 1000.0, "and builds fast (" + std::to_string(took) + " ms)");
            variant_buttons(*all.infra, "the ladder, every way");
        }
    }
    // What a limit does: the best three, one crossover more at most.
    options.search.max_variants = 3;
    options.search.variant_slack = 2;
    const auto t0 = std::chrono::steady_clock::now();
    const auto built = sg::build_route(m.t, m.rs, {}, options);
    const double ms = since(t0);
    check(built.ok(), "the ladder builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto& counts = built.report.search.stations[0];
    const auto text = routes_of(in, sg::StationId{0});
    check(in.switches.size() == 24, "its 24 switches stand (" + std::to_string(in.switches.size()) + ")");
    check(has_route(in, "В:Н-IП") && has_route(in, "В:Н-IIП"), "Н leads onto both tracks:" + text);
    // Six crossovers lead up: the best three ways are kept, the main one under the plain name.
    check(has_route(in, "В:Н-IIП в2") && has_route(in, "В:Н-IIП в3") && !has_route(in, "В:Н-IIП в4"), "two variants of Н → IIП and no more:" + text);
    if (const auto id = in.route("В:Н-IIП"); id != sg::RouteId::none) {
        const auto& main = in.at(id);
        check(in.find_route(in.signal("В:Н"), sg::SignalId::none, in.section("В:IIП"), sg::RouteKind::train) == &main, "the main way is the one a request finds");
        if (const auto v = in.route("В:Н-IIП в2"); v != sg::RouteId::none) {
            std::int64_t main_mm = 0, variant_mm = 0;
            for (const auto e : main.path) main_mm += in.edges[e].length_mm;
            for (const auto e : in.at(v).path) variant_mm += in.edges[e].length_mm;
            check(main_mm <= variant_mm, "of ways with as many switches on the minus the shortest is the main one");
        }
        // The three ways up told apart: the second one's name is one button, the third's another.
        const auto second = in.route("В:Н-IIП в2"), third = in.route("В:Н-IIП в3");
        if (second != sg::RouteId::none && third != sg::RouteId::none) {
            const auto &a = in.at(second), &b = in.at(third);
            check(main.via.empty() && main.name == "Н → IIП", "the main way has no button in its name: " + main.name);
            check(a.via.size() == 1 && a.name == "Н → IIП через " + sg::variant_names(in, a.via), "a variant's name says its button: " + a.name);
            check(!b.via.empty() && b.name == "Н → IIП через " + sg::variant_names(in, b.via) && b.name != a.name, "and another's its own: " + b.name);
            check(sg::plain_name(in, a) == "Н → IIП", "the name without it is the main way's");
            check(sg::other_ways(in, second) == std::vector<sg::RouteId>{in.route("В:Н-IIП"), third}, "the other ways, the main one first");
            const auto start = in.signal("В:Н");
            const auto track = in.section("В:IIП");
            check(sg::find_route(in, start, a.via, sg::SignalId::none, track, sg::RouteKind::train) == &a, "the start, the button and the end give the way");
            const auto lit = sg::variants_ahead(in, start, sg::RouteKind::train, {}, sg::SignalId::none, track);
            check(std::find(lit.begin(), lit.end(), a.via.front()) != lit.end(), "its button is lit after the start");
            for (const auto v : lit) check(sg::find_route(in, start, std::vector{v}, sg::SignalId::none, track, sg::RouteKind::train) != &main, "a lit button gives another way than the main one");
        }
    }
    variant_buttons(in, "the ladder");
    // A way off the straight track and back costs four switches on the minus: more than two allowed.
    check(!has_route(in, "В:Н-IП в2"), "no detour from the straight way within the limit:" + text);
    if (const auto id = in.route("В:Н-IП"); id != sg::RouteId::none) check(!in.at(id).diverging, "the main way Н → IП is the straight one");
    check(counts.most_ways > 3 && counts.variants_dropped > 0, "more ways were found than kept (" + std::to_string(counts.most_ways) + ")");
    check(counts.walks_dropped > 0, "walks with too many switches on the minus were cut (" + std::to_string(counts.walks_dropped) + ")");
    check(in.routes.size() < 200, "the table stays small (" + std::to_string(in.routes.size()) + " routes)");
    check(ms < 1000.0, "the ladder builds fast (" + std::to_string(ms) + " ms)");
    // The table by start signal holds every route once.
    std::size_t indexed = 0;
    for (std::size_t i = 0; i < in.signals.size(); ++i)
        for (const auto id : in.routes_from(static_cast<sg::SignalId>(i))) {
            check(in.at(id).start == static_cast<sg::SignalId>(i), "the index names the route's own start");
            ++indexed;
        }
    check(indexed == in.table_routes(), "every route is in the index by its start");
    // A wider allowance lets the detours in; a limit of one keeps the main ways only.
    options.search.variant_slack = 4;
    const auto wide = sg::build_route(m.t, m.rs, {}, options);
    check(wide.ok() && has_route(*wide.infra, "В:Н-IП в2"), "with four more switches allowed, a detour is a variant");
    if (wide.ok())
        if (const auto id = wide.infra->route("В:Н-IП в2"); id != sg::RouteId::none) {
            std::size_t minus = 0;
            for (const auto& w : wide.infra->at(id).switches)
                if (w.minus && !w.flank) ++minus;
            check(minus == 4, "it leaves the straight track once and comes back (" + std::to_string(minus) + " switches on the minus)");
        }
    options.search.max_variants = 1;
    const auto single = sg::build_route(m.t, m.rs, {}, options);
    check(single.ok() && !has_route(*single.infra, "В:Н-IIП в2") && has_route(*single.infra, "В:Н-IIП"), "a limit of one keeps the main ways only");
}

void same_graph(const sg::Infrastructure& in, const sg::RouteSearch& search, const std::string& what);

// The switches' sides no route passes, "Березовский:12−": every one a train can take stands in some route.
std::vector<std::string> sides_without_routes(const sg::Infrastructure& in) {
    std::vector<std::array<bool, 2>> passed(in.switches.size());
    for (const auto& r : in.routes)
        for (const auto& s : r.switches)
            if (!s.flank) passed[ix(s.sw)][s.minus ? 1 : 0] = true;
    std::vector<std::string> out;
    for (std::size_t i = 0; i < in.switches.size(); ++i)
        for (const int minus : {0, 1})
            if (!passed[i][minus] && !(in.switches[i].trap && minus == 0)) out.push_back(in.switches[i].key + (minus ? "−" : "+"));
    return out;
}

// A wye: three junctions joined in a triangle. On one of its legs the odd way turns, in its middle.
void test_wye() {
    Maker m;
    const auto st = m.station("Г");
    const auto west = m.end(0, 0), east = m.end(3000, 0), north = m.end(1500, 2000);
    const auto a = m.sw(1000, 0), b = m.sw(2000, 0), c = m.sw(1500, 800);
    const auto p_w = m.piece(west, 0, a, 0);
    const auto p_e = m.piece(b, 0, east, 0);
    const auto p_n = m.piece(c, 0, north, 0);
    const auto p_ab = m.piece(a, 1, b, 1);
    const auto p_ac = m.piece(a, 2, c, 1);
    const auto p_bc = m.piece(b, 2, c, 2);
    for (const auto p : {p_w, p_e, p_n, p_ab, p_ac, p_bc}) m.whole(st, p);
    m.track(st, "I", p_ab, 100, 900);
    m.signal(p_w, 500, +1, "Н", sg::SignalFunction::entry);
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "the wye builds: " + built.error);
    if (!built.ok()) return;
    check(built.report.twists == 1, "one leg of the wye is cut by a twist (" + std::to_string(built.report.twists) + ")");
    check(built.report.slot_errors == 0, "and every point keeps at most two ways each way");
    check(built.report.notes.empty(), "and no side of a switch is shut for it");
    check(std::count_if(built.infra->nodes.begin(), built.infra->nodes.end(), [](const sg::Node& n) { return n.turns; }) == 1,
          "the odd way turns at one point");
    check(built.infra->switches.size() == 3, "its three switches stand");
    // Every edge is found by its place on the track: a train on the cut leg still occupies it.
    std::size_t spans = 0;
    for (const auto& [tdb, list] : built.binding.pieces) spans += list.size();
    check(spans == built.infra->edges.size(), "every edge is found by its place on the track");
}

// A wye whose cut the signals' names move (dispatchers 2026-12-24, Павловск's Ильичёвск-I): the
// main track I between the throats a and b, track 1Б from a up to c, track 2Б from c down to b, the
// line on from c to the north. The union cuts at a's minus, the way of 1Б onto the line west: Ч1Б
// would take the odd way and have no departure. The names say the direction turns at c, where the
// only signal facing the turn is a shunting one: the cut goes there. The routes run over it.
//
//                  north
//                    │ ЧБ
//            1Б     <c>     2Б
//      Ч1Б ──/  Н1Б     ЧМ2Б  \── Н2Б
//   ─Н──<a>──────────[I]──────────<b>──Ч─
void test_wye_by_names() {
    Maker m;
    using F = sg::SignalFunction;
    const auto st = m.station("Г");
    // The junctions c, b, a in this order: the union closes the loop at a.
    const auto c = m.sw(3000, 1000), b = m.sw(4000, 0), a = m.sw(2000, 0);
    const auto west = m.end(0, 0), east = m.end(6000, 0), north = m.end(3000, 3000);
    const auto p_w = m.piece(west, 0, a, 0);
    const auto p_e = m.piece(b, 0, east, 0);
    const auto p_n = m.piece(c, 0, north, 0);
    const auto p_ab = m.piece(a, 1, b, 1);
    const auto p_ac = m.piece(a, 2, c, 1);
    const auto p_bc = m.piece(b, 2, c, 2);
    const double leg = m.t.pieces[p_ac].length;
    m.signal(p_w, 1500, +1, "Н", F::entry);
    m.signal(p_e, 500, -1, "Ч", F::entry);
    m.signal(p_n, 500, -1, "ЧБ", F::entry);
    m.signal(p_ab, 1900, +1, "НI", F::exit);
    m.signal(p_ab, 100, -1, "ЧI", F::exit);
    m.signal(p_ac, 100, -1, "Ч1Б", F::exit);
    m.signal(p_ac, leg - 100, +1, "Н1Б", F::exit);
    m.signal(p_bc, 100, -1, "Н2Б", F::exit);
    m.signal(p_bc, leg - 100, +1, "ЧМ2Б", F::shunt);
    m.area(st, p_w, 1500, 2000);
    m.area(st, p_e, 0, 500);
    m.area(st, p_n, 0, 500);
    for (const auto p : {p_ab, p_ac, p_bc}) m.whole(st, p);
    m.track(st, "I", p_ab, 100, 1900);
    m.track(st, "1Б", p_ac, 100, leg - 100);
    m.track(st, "2Б", p_bc, 100, leg - 100);
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "the wye with names builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto& r = built.report;
    check(r.twists == 1 && r.twists_by_names == 1, "one leg cut, the cut moved by the names (" + std::to_string(r.twists) + ", " +
                                                       std::to_string(r.twists_by_names) + ")");
    std::string at_c;
    for (std::size_t i = 0; i < in.switches.size() && i < built.binding.switch_junction.size(); ++i)
        if (built.binding.switch_junction[i] == m.t.nodes[c].tdb) at_c = in.switches[i].number;
    const auto g = in.station("Г");
    const auto c_id = in.sw("Г:" + at_c);
    check(!at_c.empty() && c_id != sg::SwitchId::none, "c is a switch of the station");
    if (c_id == sg::SwitchId::none) return;
    std::vector<std::uint32_t> turns;
    for (std::uint32_t n = 0; n < in.nodes.size(); ++n)
        if (in.nodes[n].turns) turns.push_back(n);
    const auto& leg_2b = in.edges[in.at(c_id).minus];
    check(turns.size() == 1 && (leg_2b.a == turns[0] || leg_2b.b == turns[0]), "the odd way turns on c's minus, the way of 2Б (switch " + at_c + ")");
    check(r.notes.empty(), "and c is not shut for it");
    std::string shut;
    for (const auto& side : sides_without_routes(in)) shut += " " + side;
    check(shut.empty(), "routes pass both sides of all three switches, not of" + shut);
    const auto departs = [&](const std::string& name) {
        const auto s = in.signal("Г:" + name);
        if (s == sg::SignalId::none) return false;
        for (const auto id : in.at(g).routes)
            if (in.at(id).start == s && in.at(id).cls == sg::RouteClass::departure) return true;
        return false;
    };
    const auto ch1 = in.signal("Г:Ч1Б");
    check(ch1 != sg::SignalId::none && in.at(ch1).dir == -1, "Ч1Б serves even trains");
    const auto text = routes_of(in, g);
    for (const auto* name : {"Ч1Б", "Н1Б", "Н2Б", "НI", "ЧI"}) check(departs(name), std::string("a departure from ") + name + " among:" + text);
    // From the north onto 2Б: over the turn, so an even train at ЧБ is an odd one on the track, at Н2Б.
    const auto* onto = in.find_route(in.signal("Г:ЧБ"), sg::SignalId::none, in.section("Г:2БП"), sg::RouteKind::train);
    check(onto != nullptr, "ЧБ → 2Б is a route among:" + text);
    if (!onto) return;
    const auto n2b = in.signal("Г:Н2Б");
    const auto signal_name = [&](const sg::SignalId id) { return id == sg::SignalId::none ? std::string("-") : in.at(id).name; };
    check(onto->turns.size() == 1 && onto->dir == in.at(in.signal("Г:ЧБ")).dir && onto->end_dir() == in.at(n2b).dir && onto->next_signal == n2b,
          "ЧБ → 2Б turns once and ends the way Н2Б faces (turns " + std::to_string(onto->turns.size()) + ", way " + std::to_string(onto->dir) + " then " +
              std::to_string(onto->end_dir()) + ", Н2Б's " + std::to_string(in.at(n2b).dir) + ", to " + signal_name(onto->next_signal) + ")");
    // Its edges join end to end the way it runs.
    bool joined = true;
    for (std::size_t i = 0; i + 1 < onto->path.size(); ++i) {
        const auto far = in.far_node(onto->path[i], onto->dir_at(i));
        joined = joined && far == in.far_node(onto->path[i + 1], -onto->dir_at(i + 1));
    }
    check(joined, "the route's edges join one after another over the turn");
    same_graph(in, sg::RouteBuildOptions{}.search, "a wye");
    // The route set, a train over it: ЧБ opens and closes behind the train, the throat is released after it, the
    // train stands on 2Б and goes on from Н2Б.
    sg::World world(built.infra, sg::game_settings(), 5);
    world.set_control(g, sg::Control::dsp, 1);
    sg::Field field;
    sg::TickOutput tick;
    world.tick(field, tick);
    sg::Command set;
    set.id = 1;
    set.actor = sg::Actor{1, 1, sg::Role::dsp};
    set.body = sg::SetRoute{onto->start, sg::RouteEnd{sg::SignalId::none, onto->destination}, sg::RouteKind::train, true, false};
    world.submit(set);
    for (int i = 0; i < 100; ++i) world.tick(field, tick);
    const auto cb = ix(onto->start);
    check(world.state().signals[cb].shown != sg::Aspect::red, "ЧБ opens onto 2Б");
    check(in.at(onto->destination).edges.size() >= 1, "2Б has its edges");
    // The way of the train: the route's edges, then the track's.
    std::vector<std::uint32_t> way = onto->path;
    for (int guard = 0, d = onto->end_dir(); guard < 32; ++guard) {
        const auto node = in.far_node(way.back(), d);
        const auto on = in.ways(node, d, way.back());
        if (on[0] == sg::no_edge || on[1] != sg::no_edge || in.edges[on[0]].section != onto->destination) break;
        way.push_back(on[0]);
    }
    sg::TrainExtent train;
    train.train = sg::TrainId{2002};
    train.number = "2002";
    train.kind = 1;
    for (std::size_t i = 0; i < way.size(); ++i) {
        train.dir = static_cast<std::int8_t>(onto->dir_at(i));
        train.edges = {way[i]};
        if (i > 0) train.edges.push_back(way[i - 1]);
        field.extents = {train};
        for (int k = 0; k < 100; ++k) world.tick(field, tick);
        if (i == 0) check(world.state().signals[cb].shown == sg::Aspect::red, "ЧБ closes behind the train");
    }
    train.edges = {way.back()};
    train.standing = true;
    field.extents = {train};
    for (int k = 0; k < 300; ++k) world.tick(field, tick);
    check(world.state().from_signal(in, onto->start) == nullptr, "the route over the turn is released behind the train");
    check(world.state().sections[ix(onto->destination)].occupancy != sg::Occupancy::free, "the train stands on 2Б");
}

// What the files get wrong and the builder puts right: an area that reaches past its entry
// signal, a repeater read as a block signal in the middle of a track.
void test_repairs() {
    auto l = double_track(false);
    const auto plain = sg::build_route(l.m.t, l.m.rs);
    check(plain.ok(), "the line builds: " + plain.error);
    if (!plain.ok()) return;
    auto& area = l.m.rs.stations[l.a].area[0]; // on the piece of Н: from the signal at 2000 m
    check(area.piece == l.p_in && area.from == 2000.0, "the fixture's first area is the one behind Н");
    area.from = 1500.0;
    l.m.signal(l.p_i, 500, +1, "ПНI", sg::SignalFunction::block);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "the line builds with them: " + built.error);
    if (!built.ok()) return;
    check(built.report.areas_trimmed == 1, "the area is cut at Н (" + std::to_string(built.report.areas_trimmed) + ")");
    check(built.report.signals_repeaters == 1, "the repeater is left out");
    check(built.infra->hash == plain.infra->hash, "and the station is the same as without them");
    // A repeater by its lights, whatever its name (Kuban's Ведмидивка: «НЧ1»): the track stays one section.
    l.m.signal(l.p_3, 700, -1, "НЧ3", sg::SignalFunction::block);
    l.m.t.signals.back().lenses = "З";
    const auto lit = sg::build_route(l.m.t, l.m.rs);
    check(lit.ok() && lit.report.signals_repeaters == 2 && lit.infra->hash == plain.infra->hash, "a green light alone ends no section");
    // With a red lens it is a signal that can stop a train: a joint.
    l.m.t.signals.back().lenses = "ЖЗК";
    const auto stops = sg::build_route(l.m.t, l.m.rs);
    check(stops.ok() && stops.report.signals_repeaters == 1 && stops.infra->hash != plain.infra->hash, "with a red one it does");
}

// Two stations' areas that lie over one another: the end of one inside the other cuts no track in two.
void test_overlapping_areas() {
    Maker m;
    const auto a = m.station("А"), b = m.station("Б");
    const auto west = m.end(0, 0), east = m.end(4000, 0);
    const auto p = m.piece(west, 0, east, 0);
    m.track(a, "I", p, 300, 1900);
    m.signal(p, 200, +1, "Н", sg::SignalFunction::entry);
    m.signal(p, 2000, +1, "НI", sg::SignalFunction::exit);
    m.area(a, p, 200, 2000);
    m.area(b, p, 1200, 2000); // inside А's
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "the line with areas over one another builds: " + built.error);
    if (!built.ok()) return;
    std::size_t tracks = 0;
    for (const auto& s : built.infra->sections) tracks += s.name.starts_with("IП") ? 1 : 0;
    check(tracks == 1, "track I is one section (" + std::to_string(tracks) + ")");
}

// The author's names: a section renamed, two under one name made one; the diagram's numbers.
void test_names() {
    auto l = double_track(false);
    const auto plain = sg::build_route(l.m.t, l.m.rs);
    check(plain.ok(), "the line builds: " + plain.error);
    if (!plain.ok()) return;
    {
        sg::RouteNames names;
        auto& a = names.stations["А"];
        a.sections.emplace_back("3П", "3АП");
        a.sections.emplace_back("99СП", "нет");
        for (const auto& n : l.m.t.nodes)
            if (n.junction) a.switches.emplace(n.tdb, std::to_string(100 + n.tdb));
        const auto built = sg::build_route(l.m.t, l.m.rs, names);
        check(built.ok(), "the line builds with the author's names: " + built.error);
        if (built.ok()) {
            const auto& in = *built.infra;
            for (const auto& w : in.switches) check(w.number.size() == 3 && w.number[0] == '1', "the switches carry the numbers given: " + w.number);
            check(built.report.switches_unnumbered == 0, "every switch got its number");
            check(built.report.renames_applied == 1 && built.report.renames_lost == 1, "a name for a section that is not there is reported");
            check(section(in, "А:3АП") != nullptr && section(in, "А:3П") == nullptr, "3П is renamed 3АП");
            check(has_route(in, "А:Н-3АП"), "the routes take the section's new name:" + routes_of(in, in.station("А")));
            check(in.hash != plain.infra->hash, "other names, another hash");
        }
    }
    // Two sections under one name are one.
    sg::RouteNames merge;
    merge.stations["А"].sections.emplace_back("1СП", "1-3СП");
    merge.stations["А"].sections.emplace_back("3СП", "1-3СП");
    const auto merged = sg::build_route(l.m.t, l.m.rs, merge);
    check(merged.ok(), "the line builds with two sections made one: " + merged.error);
    if (!merged.ok()) return;
    const auto* joined = section(*merged.infra, "А:1-3СП");
    check(joined && joined->switches.size() == 2 && joined->kind == sg::SectionKind::switch_area, "1-3СП holds both switches");
    check(merged.infra->sections.size() + 1 == plain.infra->sections.size() && merged.report.plain_sections == plain.report.plain_sections, "one section fewer");
    // The two switches of one way, 200 m apart: the part with no switch between them goes along.
    sg::RouteNames row;
    row.stations["А"].sections.emplace_back("3СП", "3-5СП");
    row.stations["А"].sections.emplace_back("5СП", "3-5СП");
    const auto along = sg::build_route(l.m.t, l.m.rs, row);
    check(along.ok(), "the line builds with a way's two sections made one: " + along.error);
    if (!along.ok()) return;
    const auto* both = section(*along.infra, "А:3-5СП");
    check(both && both->switches.size() == 2 && !both->plain(), "3-5СП holds both switches");
    check(along.infra->sections.size() + 2 == plain.infra->sections.size() && along.report.plain_sections + 1 == plain.report.plain_sections,
          "two sections fewer: the part between the two switches is in it too");
    const auto again = sg::build_route(l.m.t, l.m.rs, merge);
    check(again.ok() && again.infra->hash == merged.infra->hash, "the build is the same each time");
}

// A train as the server reports it: the edges under it, the head's first. `way` is the
// pieces it runs over (all of them a → b), `head` metres along them.
sg::TrainExtent extent(const sg::RouteBuildResult& built, const sg::RouteTrack& t, const std::vector<std::uint32_t>& way, const double head,
                       const double length) {
    sg::TrainExtent e;
    e.train = sg::TrainId{2001};
    e.number = "2001";
    e.kind = 1;
    e.dir = +1;
    for (double at = head; at >= std::max(head - length, 0.0); at -= 5.0) {
        double left = at;
        for (const auto p : way) {
            if (left <= t.pieces[p].length) {
                const auto edge = built.binding.edge_at(t.pieces[p].tdb, left);
                if (edge != sg::no_edge && std::find(e.edges.begin(), e.edges.end(), edge) == e.edges.end()) e.edges.push_back(edge);
                break;
            }
            left -= t.pieces[p].length;
        }
    }
    return e;
}

// A reception set by a command, the train run in by its extents, the route used and released.
void test_world() {
    auto l = double_track(false, false);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "the one-station line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    sg::World world(built.infra, sg::game_settings(), 7);
    const auto station = in.station("А");
    world.set_control(station, sg::Control::dsp, 1);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    sg::Command command;
    command.id = 1;
    command.actor = sg::Actor{1, 1, sg::Role::dsp};
    command.body = sg::SetRoute{in.signal("А:Н"), sg::RouteEnd{sg::SignalId::none, in.section("А:3П")}, sg::RouteKind::train, true, false};
    world.submit(command);
    world.tick(field, out);
    check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::done,
          "Н → 3П is set: " + (out.replies.empty() ? std::string("no reply") : sg::describe(out.replies[0].reasons, in, &world.state())));
    for (int i = 0; i < 40; ++i) world.tick(field, out);
    const auto n = in.signal("А:Н");
    const auto np = in.section("А:НП"), track3 = in.section("А:3П");
    check(world.state().signals[ix(n)].shown == sg::Aspect::two_yellow, "Н shows two yellows onto the side track");
    check(world.state().sections[ix(np)].locked_by != sg::RouteInstanceId::none, "НП is locked by the route");
    check(world.state().sections[ix(in.section("А:IП"))].locked_by == sg::RouteInstanceId::none, "track I is not");
    // Train 2001, 200 m long: from the stretch past Н, over switches 3 and 5 onto track 3.
    const std::vector<std::uint32_t> way{l.p_in, l.p_13, l.p_3};
    bool closed_behind = false;
    for (double head = 1500.0; head <= 3100.0; head += 20.0) {
        field.extents = {extent(built, l.m.t, way, head, 200.0)};
        world.tick(field, out);
        if (head > 2100.0 && head < 2200.0) closed_behind = world.state().signals[ix(n)].shown == sg::Aspect::red;
    }
    check(closed_behind, "Н closes behind the train's head");
    field.extents[0].standing = true;
    for (int i = 0; i < 5; ++i) world.tick(field, out);
    const auto& state = world.state();
    check(state.sections[ix(track3)].occupancy == sg::Occupancy::occupied, "the train stands on track 3");
    check(state.sections[ix(np)].locked_by == sg::RouteInstanceId::none && state.sections[ix(np)].occupancy == sg::Occupancy::free, "НП is free and released");
    for (const auto id : in.at(station).sections)
        if (in.at(id).kind == sg::SectionKind::switch_area) check(state.sections[ix(id)].locked_by == sg::RouteInstanceId::none, in.at(id).name + " is released");
    check(state.from_signal(in, n) == nullptr, "no route stands from Н");
    check(state.trains.size() == 1 && state.trains[0].number == "2001" && state.train_in(track3) != nullptr, "the consoles see train 2001 on track 3");
    // The state saves and loads on the same infrastructure.
    const auto saved = world.save();
    sg::World other(built.infra, sg::game_settings(), 8);
    const auto error = other.load(saved);
    check(error.empty(), "the state loads back: " + error);
    check(sg::state_hash(other.state(), in) == sg::state_hash(world.state(), in), "to the same hash");
}

// A train's place as the game has it (TDB vector nodes and metres) becomes the same edges, the
// head's first, whichever end it runs with; a switch thrown in the field closes the signal over it.
// A stretch's block ends where the game's own does (rules 20): the double track's stretch from А to Б with its
// block signal 3 made a barrier signal, at which none of the game's blocks ends. The departure waits for the whole
// stretch, its exit signal looks on to Б's entry signal, and 3 stands dark. The other way the border at 3 is a head
// with no name, some metres off.
void test_blocks() {
    using End = sg::RouteTrack::Signal::BlockEnd;
    auto l = double_track(false);
    const auto plain = sg::build_route(l.m.t, l.m.rs);
    for (auto& s : l.m.t.signals) s.block_end = s.name == "3" && s.function == sg::SignalFunction::block ? End::no : End::yes;
    sg::RouteTrack::Signal head;
    head.piece = l.p_out;
    head.offset = 1312;
    head.dir = -1;
    head.items = {l.m.next_tdb++};
    head.block_end = End::yes;
    l.m.t.signals.push_back(head);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(plain.ok() && built.ok(), "the line with a barrier signal builds: " + built.error);
    if (!plain.ok() || !built.ok()) return;
    const auto& in = *built.infra;
    check(plain.infra->through.empty(), "with no word of the game's blocks a block ends at every joint");
    check(in.hash == plain.infra->hash, "the blocks are not in the hash: a console before rules 20 takes the line");
    const auto exit = in.signal("А:НI"), entry = in.signal("Б:Н");
    auto barrier = sg::SignalId::none, back = sg::SignalId::none;
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto& s = in.signals[i];
        if (s.kind != sg::SignalKind::block || s.stretch == sg::StretchId::none) continue;
        if (s.name == "3" && s.dir > 0) barrier = static_cast<sg::SignalId>(i);
    }
    check(barrier != sg::SignalId::none && exit != sg::SignalId::none && entry != sg::SignalId::none, "the barrier signal, the exit and the entry signal are there");
    if (barrier == sg::SignalId::none || exit == sg::SignalId::none || entry == sg::SignalId::none) return;
    for (std::size_t i = 0; i < in.signals.size(); ++i)
        if (in.signals[i].node == in.at(barrier).node && in.signals[i].dir < 0) back = static_cast<sg::SignalId>(i);
    check(in.at(barrier).through, "no block ends at the barrier signal");
    check(back != sg::SignalId::none && !in.at(back).through, "against it the head with no name ends one");
    const sg::Route* out_route = nullptr;
    for (const auto& r : in.routes)
        if (r.start == exit && r.cls == sg::RouteClass::departure && !r.wrong_track) out_route = &r;
    check(out_route != nullptr, "НI has its departure");
    if (!out_route) return;
    check(out_route->block.size() == 2 && out_route->block[0] == out_route->beyond && out_route->block_signal == entry && out_route->next_signal == barrier,
          "the departure's block is the whole stretch, up to Б's Н (" + std::to_string(out_route->block.size()) + ")");
    for (const auto& r : plain.infra->routes)
        if (r.cls == sg::RouteClass::departure)
            check(r.block == std::vector<sg::SectionId>{r.beyond} && r.block_signal == r.next_signal, "with a border at every joint the block is the first section: " + r.key);
    const sg::RouteBuildOptions options;
    same_graph(in, options.search, "the text with the blocks");
    check(core::json5::write(sg::infrastructure_value(in, options.search)).find("through") != std::string::npos &&
              core::json5::write(sg::infrastructure_value(*plain.infra, options.search)).find("through") == std::string::npos,
          "the text has the word only where there is such a place");
    // The World: with a train past the barrier signal the departure is not opened, with it gone it is.
    const auto run = [&](const std::shared_ptr<const sg::Infrastructure>& infra, const bool train) {
        sg::World world(infra, sg::game_settings(), 3);
        world.set_control(infra->station("А"), sg::Control::dsp, 1);
        world.set_control(infra->station("Б"), sg::Control::dsp, 2);
        sg::Field field;
        if (train) field.extents = {extent(built, l.m.t, {l.p_out}, 2600.0, 200.0)};
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command command;
        command.id = 1;
        command.actor = sg::Actor{1, 1, sg::Role::dsp};
        sg::SetRoute ask;
        ask.start = exit;
        ask.kind = sg::RouteKind::train;
        ask.route = infra->route(out_route->key);
        command.body = ask;
        world.submit(command);
        for (int i = 0; i < 400; ++i) world.tick(field, out);
        return std::pair{world.state().signals[ix(exit)].shown, world.state().signals[ix(barrier)].shown};
    };
    check(run(built.infra, true).first == sg::Aspect::red, "НI stays red with a train past the barrier signal");
    check(run(plain.infra, true).first != sg::Aspect::red, "by the joints alone it opened");
    const auto [open, dark] = run(built.infra, false);
    check(open == sg::Aspect::yellow, "НI opens with the stretch free, yellow before the closed Н of Б (" + std::to_string(static_cast<int>(open)) + ")");
    check(dark == sg::Aspect::off, "the barrier signal stands dark");
}

// The infrastructure as the text a console is sent: read back, it is the same graph with the same routes.
void same_graph(const sg::Infrastructure& in, const sg::RouteSearch& search, const std::string& what) {
    const auto text = core::json5::write(sg::infrastructure_value(in, search));
    const auto parsed = core::json5::parse(text);
    check(parsed.ok(), what + ": the infrastructure's text parses");
    if (!parsed.ok()) return;
    std::shared_ptr<sg::Infrastructure> back;
    const auto error = sg::infrastructure_from(*parsed.value, back);
    check(error.empty() && back, what + ": the infrastructure reads back: " + error);
    if (!back) return;
    check(back->hash == in.hash, what + ": the same hash after the text");
    check(back->routes.size() == in.routes.size(), what + ": as many routes (" + std::to_string(back->routes.size()) + " of " + std::to_string(in.routes.size()) + ")");
    bool same = back->routes.size() == in.routes.size() && back->signals.size() == in.signals.size() && back->switches.size() == in.switches.size();
    for (std::size_t i = 0; same && i < in.routes.size(); ++i) {
        const auto &a = in.routes[i], &b = back->routes[i];
        same = a.key == b.key && a.name == b.name && a.start == b.start && a.end_signal == b.end_signal && a.sections == b.sections && a.path == b.path &&
               a.destination == b.destination && a.beyond == b.beyond && a.stretch == b.stretch && a.behind_signal == b.behind_signal && a.buttons == b.buttons &&
               a.via == b.via && a.three_yellows == b.three_yellows && a.block == b.block && a.block_signal == b.block_signal;
    }
    // The variant buttons are not in the text: each end places them itself, the same.
    bool buttons = back->variants.size() == in.variants.size();
    for (std::size_t i = 0; buttons && i < in.variants.size(); ++i) {
        const auto &a = in.variants[i], &b = back->variants[i];
        buttons = a.name == b.name && a.station == b.station && a.edge == b.edge;
    }
    check(buttons, what + ": the same variant buttons after the text (" + std::to_string(back->variants.size()) + " of " + std::to_string(in.variants.size()) + ")");
    for (std::size_t i = 0; same && i < in.signals.size(); ++i) {
        const auto &a = in.signals[i], &b = back->signals[i];
        same = a.key == b.key && a.ahead == b.ahead && a.behind == b.behind && a.approach == b.approach && a.next == b.next && a.lenses == b.lenses &&
               a.through == b.through && a.block == b.block && a.block_next == b.block_next;
    }
    for (std::size_t i = 0; same && i < in.switches.size(); ++i)
        same = in.switches[i].pair == back->switches[i].pair && in.switches[i].key == back->switches[i].key && in.switches[i].straight_minus == back->switches[i].straight_minus;
    for (std::size_t i = 0; same && i < in.stations.size(); ++i)
        same = in.stations[i].routes == back->stations[i].routes && in.stations[i].left == back->stations[i].left && in.stations[i].right == back->stations[i].right &&
               in.stations[i].at_mm == back->stations[i].at_mm;
    check(same, what + ": the routes, the signals' links and the crossovers are the same after the text");
    // A broken text is an error, not a crash.
    auto broken = *parsed.value;
    for (auto& [key, value] : broken.members)
        if (key == "edges" && !value.items.empty()) value.items.front().items.resize(2);
    std::shared_ptr<sg::Infrastructure> none;
    check(!sg::infrastructure_from(broken, none).empty() && !none, what + ": a broken row is refused");
}

// A long piece of a throat with no label has its joints by its switches' fouling points, not in its middle (testers
// 2026-12-28, Kievskij_hod's Сухиничи-Главные: two cars on a depot's track of 250 m between switches 56 and 36 held
// both, no shunting route over either). Cars past those points stand on a section with no switch; short of them they
// hold the switch as ever.
//
//   ─Н──[1]──М1──<s0>──М3──<s1>────[250 m]────<s2>──М2──[2]──Ч─
//                  \          \──[the cars]──/
//                   \──────300 m──────М5/М6──|
// The semi-automatic block (rules 27): a track whose only masts between the stations have no red lens, distant signals,
// has it; one with a red mast has the automatic one; the corrections have the last word.
void test_semi_automatic_block() {
    using End = sg::RouteTrack::Signal::BlockEnd;
    auto l = double_track(false);
    l.m.signal(l.p_out, 2300, -1, "ПЧД", sg::SignalFunction::block);
    for (auto& s : l.m.t.signals) {
        s.block_end = End::yes;
        if (s.name == "3" || s.name == "ПЧД") s.lenses = "ЖЗ";
    }
    const auto semi = [&](const sg::RouteBuildOptions& options, std::vector<std::string>* unknown = nullptr) {
        const auto built = sg::build_route(l.m.t, l.m.rs, {}, options);
        check(built.ok(), "semi-automatic: the line builds: " + built.error);
        std::string text;
        if (!built.ok()) return text;
        if (unknown) *unknown = built.report.unknown_stretches;
        for (const auto& s : built.infra->stretches)
            for (const auto& t : s.tracks)
                if (t.semi_automatic) text += (text.empty() ? "" : ", ") + t.name;
        same_graph(*built.infra, options.search, "semi-automatic: the text");
        return text;
    };
    check(semi({}) == "I", "semi-automatic: track I by its distant signals, track II with its red masts not: " + semi({}));
    sg::RouteBuildOptions options;
    options.automatic = {"Б — А"};
    check(semi(options).empty(), "semi-automatic: none where the file says the automatic one, its ends either way");
    options = {};
    options.semi_automatic = {"А — Б", "А — В"};
    std::vector<std::string> unknown;
    check(semi(options, &unknown) == "II, I" || semi(options) == "I, II", "semi-automatic: both tracks where the file says so: " + semi(options));
    check(unknown.size() == 1 && unknown.front().find("А — В") != std::string::npos, "semi-automatic: a stretch the route has not is said");
    std::string error;
    const auto file = sg::parse_route_corrections("{ semi_automatic_block: [\"А — Б\"], automatic_block: [\"Б — В\"] }", &error);
    check(file && file->semi_automatic_block == std::vector<std::string>{"А — Б"} && file->automatic_block == std::vector<std::string>{"Б — В"},
          "semi-automatic: the corrections file reads: " + error);
    check(!sg::parse_route_corrections("{ semi_automatic_block: \"А — Б\" }", &error) && !error.empty(), "semi-automatic: a list is wanted");
}

// The four-aspect block (rules 28): the stretch from А to Б with six blocks on track I, a train on the fifth. Its passing
// signals light a yellow and a green together, all but 7, so it is found to have one; the lights change only where the
// block is turned on, and never on the mast that cannot give them.
void test_four_aspect_block() {
    using A = sg::Aspect;
    auto l = double_track(false);
    double x = 1300; // 3 stands here, Б's Н at 3300
    for (const char* name : {"5", "7", "9", "11"}) l.m.signal(l.p_out, x += 400, +1, name, sg::SignalFunction::block);
    for (auto& s : l.m.t.signals) {
        s.block_end = sg::RouteTrack::Signal::BlockEnd::yes;
        s.yellow_green = s.piece == l.p_out && s.dir > 0 && s.function == sg::SignalFunction::block && s.name != "7";
    }
    struct Seen {
        std::string lights, rows;
        std::size_t masts = 0;
        std::vector<std::string> unknown;
        std::string hash;
    };
    // The lights of 3 to 11 and of Б's Н; the train's head at `head` on the piece, none: no train.
    const auto look = [&](const sg::RouteBuildOptions& options, const double head, const bool entry_open = false) {
        Seen out;
        const auto built = sg::build_route(l.m.t, l.m.rs, {}, options);
        check(built.ok(), "four aspects: the line builds: " + built.error);
        if (!built.ok()) return out;
        const auto& in = *built.infra;
        same_graph(in, options.search, "four aspects: the text");
        std::shared_ptr<sg::Infrastructure> back;
        if (const auto parsed = core::json5::parse(core::json5::write(sg::infrastructure_value(in, options.search))); parsed.ok()) (void)sg::infrastructure_from(*parsed.value, back);
        check(back && back->four_aspect == in.four_aspect && std::equal(in.signals.begin(), in.signals.end(), back->signals.begin(), back->signals.end(),
                                                                        [](const auto& a, const auto& b) { return a.four_aspect == b.four_aspect; }),
              "four aspects: the masts are in the text");
        for (const auto& row : built.report.block_masts)
            out.rows += (out.rows.empty() ? "" : ", ") + in.at(row.stretch).tracks[row.track].name + " " + std::to_string(row.yellow_green) + "/" + std::to_string(row.masts) + (row.four_aspect ? "*" : "");
        out.masts = in.four_aspect.size();
        out.unknown = built.report.unknown_stretches;
        out.hash = in.hash;
        sg::World world(built.infra, sg::game_settings(), 3);
        sg::Field field;
        if (head > 0.0) field.extents = {extent(built, l.m.t, {l.p_out}, head, 200.0)};
        sg::TickOutput ticked;
        const auto entry = in.signal("Б:Н");
        if (entry_open) {
            world.set_control(in.station("Б"), sg::Control::dsp, 1);
            world.tick(field, ticked);
            for (const auto id : in.routes_from(entry)) {
                const auto& r = in.at(id);
                if (r.kind != sg::RouteKind::train || r.diverging) continue;
                sg::SetRoute ask;
                ask.start = entry;
                ask.kind = sg::RouteKind::train;
                ask.route = id;
                sg::Command command;
                command.id = 1;
                command.actor = sg::Actor{1, 1, sg::Role::dsp};
                command.body = ask;
                world.submit(command);
                break;
            }
        }
        for (int i = 0; i < 300; ++i) world.tick(field, ticked);
        for (const char* name : {"3", "5", "7", "9", "11", "Н"}) {
            auto at = std::string(name) == "Н" ? entry : sg::SignalId::none;
            for (std::size_t i = 0; i < in.signals.size() && at == sg::SignalId::none; ++i)
                if (in.signals[i].name == name && in.signals[i].dir > 0 && in.signals[i].kind == sg::SignalKind::block) at = static_cast<sg::SignalId>(i);
            check(at != sg::SignalId::none, std::string("four aspects: signal ") + name + " is there");
            if (at == sg::SignalId::none) continue;
            const auto shown = world.state().signals[ix(at)].shown;
            out.lights += (out.lights.empty() ? "" : " ") +
                          std::string(shown == A::red ? "R" : shown == A::yellow ? "Y" : shown == A::green ? "G" : shown == A::yellow_green ? "YG" : shown == A::two_yellow ? "YY" : "?");
        }
        return out;
    };
    const double past_9 = 2800, past_11 = 3200; // the train's head
    const auto off = look({}, past_11);
    check(off.rows.find("I 4/5*") != std::string::npos && std::count(off.rows.begin(), off.rows.end(), '*') == 1, "four aspects: track I has them by its masts: " + off.rows);
    check(off.masts == 0 && off.lights == "G G G Y R R", "four aspects: turned off, the lights are as before: " + off.lights);
    sg::RouteBuildOptions on;
    on.four_aspects = true;
    const auto lit = look(on, past_11);
    check(lit.masts == 4 && lit.lights == "G G G Y R R", "four aspects: 7 is no such mast, two blocks before the train a green: " + lit.lights);
    check(lit.hash == off.hash, "four aspects: not in the hash, an older console takes the line");
    // On the block past 9: 7 is yellow, 5 has two free blocks, 3 three.
    check(look(on, past_9).lights == "G YG Y R Y R", "four aspects: two blocks are free at 5: " + look(on, past_9).lights);
    check(look({}, past_9).lights == "G G Y R Y R", "four aspects: off, a green there: " + look({}, past_9).lights);
    // No train: before Б's closed Н, and before it open with one yellow.
    check(look(on, 0).lights == "G G G YG Y R", "four aspects: two free blocks before a closed entry signal: " + look(on, 0).lights);
    const auto open = look(on, 0, true).lights;
    check(open == "G G G G YG Y", "four aspects: the last one looks at the entry signal's own word: " + open);
    // The corrections have the last word.
    auto options = on;
    options.three_aspect = {"Б — А", "А — В"};
    const auto three = look(options, past_9);
    check(three.masts == 0 && three.lights == "G G Y R Y R", "four aspects: none where the file says three: " + three.lights);
    check(three.unknown.size() == 1 && three.unknown.front().find("А — В") != std::string::npos, "four aspects: a stretch the route has not is said");
    for (auto& s : l.m.t.signals)
        if (s.name != "5") s.yellow_green = false;
    check(look(on, past_9).masts == 0, "four aspects: one such mast of five is not enough");
    options = on;
    options.four_aspect = {"А — Б"};
    const auto named = look(options, past_9);
    check(named.masts == 1 && named.lights == "G YG Y R Y R", "four aspects: by the file, on the mast that can: " + named.lights);
    std::string error;
    const auto file = sg::parse_route_corrections("{ four_aspect_block: [\"А — Б\"], three_aspect_block: [\"Б — В\"] }", &error);
    check(file && file->four_aspect_block == std::vector<std::string>{"А — Б"} && file->three_aspect_block == std::vector<std::string>{"Б — В"} && !file->empty(),
          "four aspects: the corrections file reads: " + error);
}

// The joint assumed on a track before its switch's points stands past a retarder there.
void test_joint_past_a_retarder() {
    using F = sg::SignalFunction;
    Maker m;
    const auto s0 = m.sw(3000, 0), s1 = m.sw(3800, 0);
    const auto p_in = m.piece(m.end(0, 0), 0, s0, 0);
    const auto p_track = m.piece(s0, 1, s1, 0); // from a branch to points: 800 m
    m.piece(s0, 2, m.end(3800, -40), 0);
    const auto p_out = m.piece(s1, 1, m.end(6000, 0), 0);
    m.piece(s1, 2, m.end(4400, 40), 0);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_out, 1000, -1, "Ч", F::entry);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 3000);
    m.whole(a, p_track);
    m.area(a, p_out, 0, 1000);
    m.track(a, "37", p_track, 60, 740);
    // Where track 37 begins and ends, from its two switches.
    const auto joints = [&](const std::vector<std::array<double, 2>>& retarders) {
        m.t.retarders.clear();
        for (const auto& [at, full] : retarders) m.t.retarders.push_back({p_track, at, full});
        const auto built = sg::build_route(m.t, m.rs);
        std::array<double, 2> out{-1.0, -1.0};
        check(built.ok(), "a joint past a retarder: the yard builds: " + built.error);
        if (!built.ok()) return out;
        for (const auto& span : built.binding.pieces.at(m.t.pieces[p_track].tdb))
            if (built.infra->at(built.infra->edges[span.edge].section).track == "37") {
                if (out[0] < 0) out[0] = span.from;
                out[1] = 800.0 - span.to;
            }
        return out;
    };
    const auto are = [&](const std::array<double, 2>& got, const double from, const double to, const char* what) {
        check(std::abs(got[0] - from) < 0.01 && std::abs(got[1] - to) < 0.01,
              std::string("a joint past a retarder: ") + what + " (" + std::to_string(got[0]) + ", " + std::to_string(got[1]) + ")");
    };
    are(joints({}), 50.0, 50.0, "none there, 50 m from both switches");
    are(joints({{781.6, 10.0}}), 50.0, 8.4, "18.4 m before the points: the joint is past its 10 m");
    are(joints({{20.0, 10.0}}), 50.0, 50.0, "on the branch the ways have to clear");
    are(joints({{700.0, 10.0}}), 50.0, 50.0, "a retarder wholly on the track moves nothing");
    are(joints({{795.0, 10.0}}), 50.0, 3.0, "not nearer than 3 m to the points");
    are(joints({{799.0, 10.0}}), 50.0, 50.0, "one on the points is the switch's");
    m.signal(p_track, 400, +1, "М37", F::shunt);
    are(joints({{781.6, 10.0}}), 400.0, 8.4, "the same between a signal, where the track begins, and the points");
}

void test_plain_sections() {
    using F = sg::SignalFunction;
    Maker m;
    const auto s0 = m.sw(3000, 0), s1 = m.sw(3100, 0), s2 = m.sw(3350, 0);
    const auto p_in = m.piece(m.end(0, 0), 0, s0, 0);
    const auto p_01 = m.piece(s0, 1, s1, 0);
    const auto p_main = m.piece(s1, 1, s2, 1);
    const auto p_side = m.piece(s1, 2, s2, 2);
    const auto p_dead = m.piece(s0, 2, m.end(3398, 40), 0);
    const auto p_out = m.piece(s2, 0, m.end(6000, 0), 0);
    {
        // 5 m aside of the straight one, off it and back by 1/12: the axes are 4.1 m apart 49.4 m from the switch.
        auto& p = m.t.pieces[p_side];
        const double slant = std::hypot(60.0, 5.0);
        p.line = {{3100.0, 0.0}, {3160.0, -5.0}, {3290.0, -5.0}, {3350.0, 0.0}};
        p.offsets = {0.0, slant, slant + 130.0, 2 * slant + 130.0};
        p.length = p.offsets.back();
    }
    m.signal(p_in, 1000, +1, "1", F::block);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_in, 2960, +1, "М1", F::shunt);
    m.signal(p_01, 50, -1, "М3", F::shunt);
    m.signal(p_out, 40, -1, "М2", F::shunt);
    m.signal(p_out, 1000, -1, "Ч", F::entry);
    m.signal(p_dead, 300, -1, "М5", F::shunt);
    m.signal(p_dead, 300, +1, "М6", F::shunt);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 3000);
    for (const auto p : {p_01, p_main, p_side, p_dead}) m.whole(a, p);
    m.area(a, p_out, 0, 1000);
    m.track(a, "1", p_in, 2050, 2950);
    m.track(a, "2", p_out, 50, 950);
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "plain sections: the yard builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto at = [&](const std::uint32_t piece, const double metres) { return in.edges[built.binding.edge_at(m.t.pieces[piece].tdb, metres)].section; };
    const auto one = in.section("А:1СП"), three = in.section("А:3СП"), two = in.section("А:2СП");
    const auto straight = at(p_main, 125.0), side = at(p_side, 125.0), dead = at(p_dead, 150.0);
    check(one != sg::SectionId::none && three != sg::SectionId::none && two != sg::SectionId::none, "plain sections: the switches' sections 1СП, 3СП, 2СП");
    if (one == sg::SectionId::none || three == sg::SectionId::none || two == sg::SectionId::none) return;
    for (const auto id : {straight, side, dead})
        check(in.at(id).switches.empty() && in.at(id).kind == sg::SectionKind::switch_area && in.at(id).track.empty(),
              "plain sections: the middle of a long piece is no switch's: " + in.at(id).name);
    check(straight != side && at(p_main, 5.0) == three && at(p_main, 245.0) == two && at(p_side, 5.0) == three && at(p_side, 245.0) == two && at(p_dead, 5.0) == one,
          "plain sections: a switch's ways begin in its own section");
    // The joint stands past the fouling point, where the axes are 4.1 m apart, and not far past it.
    for (const auto& span : built.binding.pieces.at(m.t.pieces[p_side].tdb))
        if (in.edges[span.edge].section == side)
            check(std::abs(m.t.point(p_side, span.from)[1]) >= 4.1 && std::abs(m.t.point(p_side, span.to)[1]) >= 4.1 && span.from <= 60.0 &&
                      m.t.pieces[p_side].length - span.to <= 60.0,
                  "plain sections: its joints stand past both switches' fouling points (" + std::to_string(span.from) + " to " + std::to_string(span.to) + ")");
    // Shunting routes run over it as over a switch's section, to the ends they had.
    const auto m1 = in.signal("А:М1"), m2 = in.signal("А:М2"), m3 = in.signal("А:М3"), m6 = in.signal("А:М6");
    const auto text = routes_of(in, in.station("А"));
    for (const auto* key : {"А:М1-за М2 м", "А:М1-за М2 м в2", "А:М1-М6 м", "А:М2-М3 м", "А:М3-за М1 м", "А:М5-за М1 м"})
        check(has_route(in, key), std::string("plain sections: route ") + key + " among:" + text);
    const auto* over = in.find_route(m1, m2, sg::SectionId::none, sg::RouteKind::shunting);
    const auto* back = in.find_route(m3, m1, sg::SectionId::none, sg::RouteKind::shunting);
    const auto* from_dead = in.find_route(in.signal("А:М5"), m1, sg::SectionId::none, sg::RouteKind::shunting);
    check(over && back && from_dead, "plain sections: М1 → за М2, М3 → за М1 and М5 → за М1 by their ends");
    if (!over || !back || !from_dead) return;
    check(over->sections == std::vector<sg::SectionId>{one, three, straight, two}, "plain sections: М1 → за М2 locks it in its place");
    // The approach of a signal is no shorter for it: a cancel's time delay is reckoned by both.
    check(in.at(m6).approach == std::vector<sg::SectionId>{dead, one}, "plain sections: before М6 lie the section and the switch's behind it");
    same_graph(in, sg::RouteBuildOptions{}.search, "plain sections");

    const sg::OccupancyBuilder builder(in, built.binding);
    using Spans = std::vector<sg::TrainPlace::Span>;
    const auto cars = [&](Spans spans, const bool rear_first = false) {
        sg::TrainPlace p;
        p.train = sg::TrainId{101};
        p.number = "101";
        p.kind = 3;
        p.standing = true;
        p.rear_first = rear_first;
        p.spans = std::move(spans);
        return p;
    };
    const auto on = [&](const std::uint32_t piece, const double low, const double high) { return cars({{m.t.pieces[piece].tdb, low, high, true}}); };
    struct Yard {
        std::unique_ptr<sg::World> world;
        sg::Field field;
        sg::TickOutput out;
        std::uint64_t next = 1;
    };
    // The yard with the cars standing, its switches the other way than the route asked wants them.
    const auto yard = [&](const sg::TrainPlace& place, const sg::Route& r) {
        Yard y;
        y.world = std::make_unique<sg::World>(built.infra, sg::game_settings(), 11);
        y.world->set_control(in.station("А"), sg::Control::dsp, 1);
        for (const auto& w : r.switches) y.world->set_switch(w.sw, !w.minus);
        builder.build(std::vector<sg::TrainPlace>{place}, y.field);
        y.world->tick(y.field, y.out);
        return y;
    };
    const auto set = [&](Yard& y, const sg::Route& r) {
        sg::Command c;
        c.id = y.next++;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::SetRoute{r.start, sg::RouteEnd{r.end_signal, sg::SectionId::none}, sg::RouteKind::shunting, true, false};
        y.world->submit(c);
        y.world->tick(y.field, y.out);
        const auto reply = y.out.replies.empty() ? sg::Reply{} : y.out.replies[0];
        for (int i = 0; i < 60; ++i) y.world->tick(y.field, y.out);
        return reply;
    };
    const auto busy = [&](const Yard& y, const sg::SectionId s) { return y.world->state().sections[ix(s)].occupancy != sg::Occupancy::free; };
    const auto why = [&](const Yard& y, const sg::Reply& reply) { return sg::describe(reply.reasons, in, &y.world->state()); };
    {
        // The testers' cars: 33 m over the middle of the side way.
        auto y = yard(on(p_side, 109.0, 142.0), *over);
        check(busy(y, side) && !busy(y, three) && !busy(y, two), "plain sections: cars in the middle of the way hold neither switch");
        const auto reply = set(y, *over);
        check(reply.outcome == sg::Outcome::done && y.world->state().signals[ix(m1)].shown == sg::Aspect::white,
              "plain sections: both switches are thrown past them, М1 → за М2 is set: " + why(y, reply));
    }
    for (const auto& [low, high] : {std::pair{5.0, 38.0}, std::pair{49.0, 82.0}}) {
        // With an end short of the fouling point they hold the switch.
        auto y = yard(on(p_side, low, high), *over);
        check(busy(y, three), "plain sections: cars short of the fouling point hold switch 3 (from " + std::to_string(low) + " m)");
        const auto reply = set(y, *over);
        check(reply.outcome == sg::Outcome::refused, "plain sections: it is not thrown under them: " + why(y, reply));
    }
    {
        // The joint in the piece's middle, as it was: the cars over it hold both switches.
        sg::RouteBuildOptions whole;
        whole.plain_m = 0.0;
        const auto old = sg::build_route(m.t, m.rs, {}, whole);
        check(old.ok() && old.report.plain_sections == 0, "plain sections: none with plain_m 0: " + old.error);
        if (old.ok()) {
            const auto e = sg::OccupancyBuilder(*old.infra, old.binding).extent(on(p_side, 109.0, 142.0));
            std::set<std::string> under;
            for (const auto edge : e.edges) under.insert(old.infra->at(old.infra->edges[edge].section).name);
            check(under == std::set<std::string>{"2СП", "3СП"}, "plain sections: and the same cars stand on both switches' sections there");
        }
    }
    {
        // On the way to М6 past switch 1: the way by its plus stays open to others.
        auto y = yard(on(p_dead, 150.0, 183.0), *over);
        const auto reply = set(y, *over);
        check(!busy(y, one) && reply.outcome == sg::Outcome::done, "plain sections: cars 150 m past switch 1 do not hold it: " + why(y, reply));
    }
    {
        // From М5 the first section is the one with no switch, the switch's behind it: free both, as when they were one.
        auto y = yard(on(p_in, 2962.0, 2995.0), *from_dead);
        y.world->set_switch(from_dead->switches.front().sw, from_dead->switches.front().minus);
        const auto reply = set(y, *from_dead);
        check(busy(y, one) && !busy(y, dead) && reply.outcome == sg::Outcome::refused, "plain sections: М5 opens onto no occupied switch: " + why(y, reply));
    }
    {
        // A move over switch 3 that turns back behind М3 lets go what it never came to.
        auto y = yard(on(p_in, 2900.0, 2933.0), *over);
        const auto reply = set(y, *over);
        check(reply.outcome == sg::Outcome::done, "plain sections: М1 → за М2 for the move: " + why(y, reply));
        const std::vector<std::uint32_t> way{p_in, p_01, p_main};
        const auto run = [&](const double tail, const bool rear_first) {
            Spans spans;
            double from = 0.0;
            for (const auto p : way) {
                const double len = m.t.pieces[p].length, low = std::max(tail - from, 0.0), high = std::min(tail + 33.0 - from, len);
                if (high > low) spans.push_back({m.t.pieces[p].tdb, low, high, true});
                from += len;
            }
            auto place = cars(std::move(spans), rear_first);
            place.standing = false;
            builder.build(std::vector<sg::TrainPlace>{place}, y.field);
            y.world->tick(y.field, y.out);
        };
        const auto locked = [&](const sg::SectionId s) { return y.world->state().sections[ix(s)].locked_by != sg::RouteInstanceId::none; };
        for (double tail = 2900.0; tail <= 3160.0; tail += 5.0) run(tail, false);
        for (int i = 0; i < 5; ++i) run(3160.0, true);
        check(!locked(one) && !locked(three) && locked(straight) && locked(two), "plain sections: the switch behind the move is released, the rest is its route's");
        const auto returned = set(y, *back);
        check(returned.outcome == sg::Outcome::done && y.world->state().signals[ix(m3)].shown == sg::Aspect::white, "plain sections: М3 → за М1 brings it back: " + why(y, returned));
        for (double tail = 3160.0; tail >= 2900.0; tail -= 5.0) run(tail, true);
        for (int i = 0; i < 20; ++i) run(2900.0, true);
        check(!locked(straight) && !locked(two) && y.world->state().routes.empty(), "plain sections: gone back past М3, the move leaves nothing locked");
    }
}

void test_text() {
    auto l = double_track(false);
    const sg::RouteBuildOptions options;
    const auto built = sg::build_route(l.m.t, l.m.rs, {}, options);
    check(built.ok(), "the hand-made line builds for the text: " + built.error);
    if (built.ok()) same_graph(*built.infra, options.search, "the hand-made line");
}

// A station with a divided track, derived from its labels and its route's database: from track 1 past the
// route signal НМ onto track 3, or onto part Б of track 2, up to the signal НМ2Б that divides it from part А
// (Krasnodar-1's 1БП–6БП; docs/native-signalling.md, "Route-dividing signals"). The database marks its ways
// «[три желтых]»:
//
//   ─1──Н─[1П]─НМ─<s1>─[2БП]─НМ2Б─[2АП]─Н2А─<s2>─Ч──
//                   \────────[3П]────────Н3──/
//
// `over_minus`: part Б on switch s1's minus, track 3 on its plus; else the other way round.
void test_three_yellows() {
    for (const bool over_minus : {false, true}) {
        const std::string how = over_minus ? "three yellows, over the minus: " : "three yellows, straight: ";
        Maker m;
        using F = sg::SignalFunction;
        const auto w = m.end(0, 0);
        const auto s1 = m.sw(3500, 0); // its stem west
        const auto s2 = m.sw(5700, 0); // its stem east
        const auto e = m.end(8000, 0);
        const int two = over_minus ? 2 : 1, three = over_minus ? 1 : 2;
        const auto p_in = m.piece(w, 0, s1, 0);
        const auto p_2 = m.piece(s1, two, s2, two);
        const auto p_3 = m.piece(s1, three, s2, three, 2210);
        const auto p_out = m.piece(s2, 0, e, 0);
        m.signal(p_in, 1000, +1, "1", F::block);
        m.signal(p_in, 2000, +1, "Н", F::entry);
        m.signal(p_in, 3400, +1, "НМ", F::route);
        m.signal(p_2, 1000, +1, "НМ2Б", F::route);
        m.signal(p_2, 2100, +1, "Н2А", F::exit);
        m.signal(p_3, 2100, +1, "Н3", F::exit);
        m.signal(p_out, 300, -1, "Ч", F::entry);
        const auto label = [&](const std::string& text, const std::uint32_t piece, const double from, const double to) {
            sg::RouteTrack::Mark mark;
            mark.kind = sg::RouteTrack::Mark::Kind::siding;
            mark.text = text;
            mark.spans = {{piece, from, to}};
            m.t.marks.push_back(mark);
        };
        label("Узловая п.1", p_in, 2050, 3350);
        label("Узловая п.2Б", p_2, 100, 950);
        label("Узловая п.2А", p_2, 1050, 2050);
        label("Узловая п.3", p_3, 100, 2050);
        // The database: the tracks' points and the ways between them. The mark on the way onto track 3, whose
        // signal at the end is an exit one, and on a way from the stretch's border mean nothing.
        formats::RouteDatabase database;
        for (const char* number : {"1", "2БП", "2АП", "3П"}) {
            formats::RoutePoint point;
            point.name = number;
            point.type = 2;
            point.station = "Узловая";
            database.points.push_back(point);
        }
        {
            formats::RoutePoint border;
            border.name = "Ч Соседняя";
            border.type = 1;
            border.station = "Узловая";
            database.points.push_back(border);
        }
        const auto way = [&](const std::string& name, const std::string& from, const std::string& to) {
            formats::StationRoute route;
            route.id = static_cast<std::uint32_t>(database.routes.size() + 1);
            route.name = name;
            route.station = "Узловая";
            route.start = from;
            route.end = to;
            database.routes.push_back(route);
        };
        way("НМ => 2БП путь", "1", "2БП");
        way("НМ => 3 путь", "1", "3П");
        way("Н => НМ => 2БП путь", "Ч Соседняя", "2БП");
        const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
        const auto plain_rs = sg::derive_stations(m.t, network, database);
        check(plain_rs.three_yellows.empty(), how + "no mark in the database, none derived");
        const auto plain = sg::build_route(m.t, plain_rs);
        database.routes[0].name += over_minus ? " [три жёлтых]" : " [три желтых]"; // both spellings are met
        database.routes[1].name += " [Три желтых]";
        database.routes[2].name += " [три желтых]";
        const auto rs = sg::derive_stations(m.t, network, database);
        check(rs.three_yellows.size() == 3, how + "the database's three marks are read (" + std::to_string(rs.three_yellows.size()) + ")");
        // The signals its routes bring trains onto a track by (the tracks with no signal at the far end).
        for (const auto& tr : rs.stations.front().tracks)
            check(tr.received_from == (tr.number == "2Б" || tr.number == "3" ? std::vector<std::string>{"НМ"} : std::vector<std::string>{}),
                  how + "track " + tr.number + " is come onto by НМ as the database says");
        const auto built = sg::build_route(m.t, rs);
        check(plain.ok() && built.ok(), how + "the station builds: " + built.error);
        if (!plain.ok() || !built.ok()) return;
        const auto& in = *built.infra;
        const auto station = in.station("Узловая");
        const auto nm = in.signal("Узловая:НМ"), divides = in.signal("Узловая:НМ2Б");
        const auto part = in.section("Узловая:2БП");
        for (const char* key : {"Узловая:Н-1П", "Узловая:НМ-2БП", "Узловая:НМ-3П", "Узловая:НМ2Б-2АП"})
            check(has_route(in, key), how + "route " + key + " among" + routes_of(in, station));
        check(in.three_yellows.size() == 1 && in.three_yellows[0].signal == nm && in.three_yellows[0].part == part,
              how + "the one reception, НМ → 2БП, by the mark and the route signal at its end (" + std::to_string(in.three_yellows.size()) + ")");
        for (const auto& r : in.routes)
            check(r.three_yellows == (r.kind == sg::RouteKind::train && r.start == nm && r.destination == part), how + "the mark is on its routes alone: " + r.key);
        check(plain.infra->three_yellows.empty() && in.hash == plain.infra->hash, how + "the hash is as without the mark: a console before rules 18 takes the line");
        const sg::RouteBuildOptions options;
        same_graph(in, options.search, how + "the text");
        check(core::json5::write(sg::infrastructure_value(*plain.infra, options.search)).find("three_yellows") == std::string::npos &&
                  core::json5::write(sg::infrastructure_value(in, options.search)).find("three_yellows") != std::string::npos,
              how + "the text has the word only where there is such a reception");
        // Shown in the World: НМ's aspect with the routes set one after another, and Н's before it.
        const auto n = in.signal("Узловая:Н");
        if (station == sg::StationId::none || nm == sg::SignalId::none || divides == sg::SignalId::none || n == sg::SignalId::none) return;
        const auto shown = [&](const std::shared_ptr<const sg::Infrastructure>& infra, const char* to, const bool past, const sg::SignalId at) {
            sg::World world(infra, sg::game_settings(), 5);
            world.set_control(station, sg::Control::dsp, 1);
            sg::Field field;
            sg::TickOutput out;
            world.tick(field, out);
            std::uint64_t id = 1;
            const auto set = [&](const sg::SignalId from, const char* onto) {
                sg::Command command;
                command.id = id++;
                command.actor = sg::Actor{1, 1, sg::Role::dsp};
                command.body = sg::SetRoute{from, sg::RouteEnd{sg::SignalId::none, infra->section(onto)}, sg::RouteKind::train, true, false};
                world.submit(command);
                world.tick(field, out);
                check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::done,
                      how + infra->at(from).name + " → " + onto + ": " +
                          (out.replies.empty() ? std::string("no reply") : sg::describe(out.replies[0].reasons, *infra, &world.state())));
                for (int i = 0; i < 80; ++i) world.tick(field, out);
            };
            set(n, "Узловая:1П");
            set(nm, to);
            if (past) set(divides, "Узловая:2АП");
            return world.state().signals[ix(at)].shown;
        };
        using A = sg::Aspect;
        check(shown(built.infra, "Узловая:2БП", false, nm) == A::three_yellow, how + "НМ up to the closed НМ2Б");
        check(shown(built.infra, "Узловая:2БП", false, n) == A::yellow_flashing, how + "Н before it: the yellow flashing");
        check(shown(built.infra, "Узловая:2БП", true, nm) == (over_minus ? A::two_yellow_flashing : A::green), how + "НМ2Б open: as before");
        check(shown(built.infra, "Узловая:3П", false, nm) == (over_minus ? A::yellow : A::two_yellow), how + "НМ onto track 3, marked or not: as before");
        check(shown(plain.infra, "Узловая:2БП", false, nm) == (over_minus ? A::two_yellow : A::yellow), how + "no mark: as before");
        check(sg::lenses_shown(in, nm) == "ЖЗКЖЖ" && sg::lenses_shown(in, divides) == "ЖЗК", how + "НМ is drawn with three yellow lenses, НМ2Б with its own");
    }
}

// A yard's tracks that trains leave to the west only: track 1 up to a buffer, track 2 up to a shunting signal
// with a red light, track 3 up to one with a blue light (a reception where the route's database has it), and
// track 5 with its exit signal, as ever (a dispatcher among the testers, 2026-12-27: no route from Околицы's
// НМ32 onto tracks 14 to 26):
//
//   ──Н──<s1>─ЧМ1─[1П]─|
//           \<s2>─ЧМ2─[2П]─М2(red)──|
//               \<s3>─ЧМ3─[3П]─М3(blue)──|
//                   \──ЧМ5─[5П]─Н5──|
void test_open_ends() {
    using F = sg::SignalFunction;
    Maker m;
    const auto w = m.end(0, 0);
    const auto s1 = m.sw(2200, 0), s2 = m.sw(2300, -5), s3 = m.sw(2400, -10);
    const auto p_in = m.piece(w, 0, s1, 0);
    const auto p_1 = m.piece(s1, 1, m.end(4000, 0), 0);
    m.piece(s1, 2, s2, 0);
    const auto p_2 = m.piece(s2, 1, m.end(4500, -5), 0);
    m.piece(s2, 2, s3, 0);
    const auto p_3 = m.piece(s3, 1, m.end(4500, -10), 0);
    const auto p_5 = m.piece(s3, 2, m.end(4500, -15), 0);
    m.signal(p_in, 1000, +1, "1", F::block);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_1, 50, -1, "ЧМ1", F::exit);
    m.signal(p_2, 50, -1, "ЧМ2", F::exit);
    m.signal(p_2, 1500, +1, "М2", F::shunt);
    m.t.signals.back().lenses = "БК";
    m.signal(p_3, 50, -1, "ЧМ3", F::exit);
    m.signal(p_3, 1500, +1, "М3", F::shunt);
    m.signal(p_5, 50, -1, "ЧМ5", F::exit);
    m.signal(p_5, 1500, +1, "Н5", F::exit);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 2200);
    for (std::uint32_t p = p_1; p <= p_5; ++p) m.whole(a, p);
    m.track(a, "1", p_1, 60, 1790);
    m.track(a, "2", p_2, 60, 1490);
    m.track(a, "3", p_3, 60, 1490);
    m.track(a, "5", p_5, 60, 1490);
    const auto plain = sg::build_route(m.t, m.rs);
    m.rs.stations[a].tracks[2].received_from = {"Н"}; // the database's «Н => 3 путь»
    m.rs.stations[a].tracks[3].received_from = {"Н"};
    const auto built = sg::build_route(m.t, m.rs);
    auto shut = sg::RouteBuildOptions{};
    shut.search.open_ends = false;
    const auto before = sg::build_route(m.t, m.rs, {}, shut);
    check(plain.ok() && built.ok() && before.ok(), "open ends: the yard builds: " + plain.error + built.error + before.error);
    if (!plain.ok() || !built.ok() || !before.ok()) return;
    const auto& in = *built.infra;
    const auto listed = [](const sg::Infrastructure& of) { return " among" + routes_of(of, of.station("А")); };
    check(has_route(*before.infra, "А:Н-5П") && !has_route(*before.infra, "А:Н-1П") && !has_route(*before.infra, "А:Н-2П") && !has_route(*before.infra, "А:Н-3П"),
          "open ends off: a reception onto track 5 alone" + listed(*before.infra));
    check(has_route(*plain.infra, "А:Н-1П") && has_route(*plain.infra, "А:Н-2П") && !has_route(*plain.infra, "А:Н-3П") && plain.infra->open_tracks.empty(),
          "open ends: up to a buffer and to a red light, not to a blue one" + listed(*plain.infra));
    check(has_route(in, "А:Н-3П") && in.open_tracks.size() == 1 && in.open_tracks[0].track == in.section("А:3П") && in.open_tracks[0].dir == +1,
          "open ends: up to the blue light where the database has the route" + listed(in));
    for (const char* track : {"1П", "2П", "3П"}) {
        const auto* r = in.find_route(in.signal("А:Н"), sg::SignalId::none, in.section(std::string("А:") + track), sg::RouteKind::train);
        check(r && r->cls == sg::RouteClass::reception && r->destination == in.section(std::string("А:") + track) && r->next_signal == sg::SignalId::none,
              std::string("open ends: Н → ") + track + " ends with the track, no signal to go on by");
    }
    const auto count = std::count_if(in.routes.begin(), in.routes.end(), [&](const sg::Route& r) { return r.kind == sg::RouteKind::train && r.start == in.signal("А:Н"); });
    check(count == 4, "open ends: one reception onto each track (" + std::to_string(count) + ")" + listed(in));
    const sg::RouteBuildOptions options;
    same_graph(in, options.search, "open ends");
    same_graph(*before.infra, shut.search, "open ends off");
    // Set: the entry signal opens over the switches as for any side track, and the train stops at the end.
    const auto shown = [&](const char* track) {
        sg::World world(built.infra, sg::game_settings(), 5);
        world.set_control(in.station("А"), sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command c;
        c.id = 1;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::SetRoute{in.signal("А:Н"), sg::RouteEnd{sg::SignalId::none, in.section(track)}, sg::RouteKind::train, true, false};
        world.submit(c);
        world.tick(field, out);
        check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::done, std::string("open ends: Н → ") + track + " is taken");
        for (int i = 0; i < 80; ++i) world.tick(field, out);
        return world.state().signals[ix(in.signal("А:Н"))].shown;
    };
    const auto one = shown("А:1П"), two = shown("А:2П"), three = shown("А:3П");
    check(one == sg::Aspect::yellow, "open ends: onto track 1, straight: one yellow (" + std::to_string(static_cast<int>(one)) + ")");
    check(two == sg::Aspect::two_yellow && three == sg::Aspect::two_yellow,
          "open ends: onto tracks 2 and 3, by the minus: two yellows (" + std::to_string(static_cast<int>(two)) + ", " + std::to_string(static_cast<int>(three)) + ")");
}

// The tracks behind one such signal (Боровицкая's НМ8, a dispatcher among the testers, 2026-12-30: «ЧМ2 => 8 путь» with no
// route): ЧМ2 stands before the switches of tracks 2 and 4, and only the database tells which of them trains arrive on.
//
//   ──Н──<s1>──────────[1П]─Н1──|
//           \─ЧМ2──<s2>─[2П]─|
//                      \─[4П]─|
void test_open_ends_behind_switches() {
    using F = sg::SignalFunction;
    Maker m;
    const auto s1 = m.sw(2200, 0), s2 = m.sw(2500, -5);
    const auto p_in = m.piece(m.end(0, 0), 0, s1, 0);
    const auto p_1 = m.piece(s1, 1, m.end(4000, 0), 0);
    const auto p_way = m.piece(s1, 2, s2, 0);
    const auto p_2 = m.piece(s2, 1, m.end(4000, -5), 0);
    const auto p_4 = m.piece(s2, 2, m.end(4000, -10), 0);
    m.signal(p_in, 1000, +1, "1", F::block);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_1, 1700, +1, "Н1", F::exit);
    m.signal(p_way, 100, -1, "ЧМ2", F::exit);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 2200);
    for (const auto p : {p_1, p_way, p_2, p_4}) m.whole(a, p);
    m.track(a, "1", p_1, 60, 1690);
    m.track(a, "2", p_2, 60, 1490);
    m.track(a, "4", p_4, 60, 1490);
    const auto plain = sg::build_route(m.t, m.rs);
    m.rs.stations[a].tracks[2].received_from = {"Н"}; // «Н => 4 путь»
    const auto built = sg::build_route(m.t, m.rs);
    check(plain.ok() && built.ok(), "open ends behind switches: builds: " + plain.error + built.error);
    if (!plain.ok() || !built.ok()) return;
    const auto listed = [](const sg::Infrastructure& of) { return " among" + routes_of(of, of.station("А")); };
    check(has_route(*plain.infra, "А:Н-1П") && !has_route(*plain.infra, "А:Н-2П") && !has_route(*plain.infra, "А:Н-4П"),
          "open ends behind switches: none the database has not" + listed(*plain.infra));
    check(has_route(*built.infra, "А:Н-4П") && !has_route(*built.infra, "А:Н-2П"), "open ends behind switches: the one it has" + listed(*built.infra));
    same_graph(*built.infra, sg::RouteBuildOptions{}.search, "open ends behind switches");
}

// A signal right behind the switch that ends a track (testers 2026-12-28, Pavlovsk's Немцово: «Такого маршрута нет:
// нет маршрута от НД до IIП», НМ2А 4 m behind switch 44): a reception leads up to it, asked for by it; the train
// stands with its head in the switch's section, which stays locked till the train has left it.
//
//   ─Н──<s1>─[1А]──<s2>─НМ1──[1Б]──Н1Б──Ч─
//          \─[3]───/
void test_signal_behind_a_switch() {
    using F = sg::SignalFunction;
    Maker m;
    const auto s1 = m.sw(2300, 0), s2 = m.sw(3500, 0);
    const auto p_in = m.piece(m.end(0, 0), 0, s1, 0);
    const auto p_a = m.piece(s1, 1, s2, 1);
    const auto p_3 = m.piece(s1, 2, s2, 2, 1210);
    const auto p_b = m.piece(s2, 0, m.end(7000, 0), 0);
    m.signal(p_in, 1000, +1, "1", F::block);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_a, 60, -1, "Ч1", F::exit);
    m.signal(p_3, 60, -1, "Ч3", F::exit);
    m.signal(p_b, 4, +1, "НМ1", F::route);
    m.signal(p_b, 1000, +1, "Н1Б", F::exit);
    m.signal(p_b, 1300, -1, "Ч", F::entry);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 2300);
    m.whole(a, p_a);
    m.whole(a, p_3);
    m.area(a, p_b, 0, 1300);
    m.track(a, "1А", p_a, 60, 1180);
    m.track(a, "3", p_3, 60, 1190);
    m.track(a, "1Б", p_b, 20, 1000);
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "behind a switch: the line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto n = in.signal("А:Н"), nm = in.signal("А:НМ1");
    const auto id = in.route("А:Н-НМ1");
    check(n != sg::SignalId::none && nm != sg::SignalId::none && id != sg::RouteId::none, "behind a switch: Н → НМ1 is found among:" + routes_of(in, in.station("А")));
    check(has_route(in, "А:НМ1-1БП"), "behind a switch: and НМ1 → 1БП goes on from it:" + routes_of(in, in.station("А")));
    if (id == sg::RouteId::none || nm == sg::SignalId::none) return;
    const auto& r = in.at(id);
    check(r.to_signal() && r.cls == sg::RouteClass::reception && r.next_signal == nm && r.destination == in.section("А:1АП") &&
              in.at(r.sections.back()).kind == sg::SectionKind::switch_area,
          "behind a switch: up to the signal, the train on 1АП and in the switch's section");
    const auto end = sg::end_of(r);
    check(end.signal == nm && end.section == sg::SectionId::none, "behind a switch: its end is the signal");
    const auto last = r.sections.back();
    sg::World world(built.infra, sg::game_settings(), 9);
    world.set_control(in.station("А"), sg::Control::dsp, 1);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    const auto set = [&](const sg::SignalId from, const sg::RouteEnd to, const std::string& what) {
        sg::Command c;
        c.id = 1;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::SetRoute{from, to, sg::RouteKind::train, true, false};
        world.submit(c);
        world.tick(field, out);
        check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::done,
              "behind a switch: " + what + " is taken: " + (out.replies.empty() ? std::string("no reply") : sg::describe(out.replies[0].reasons, in, &world.state())));
        for (int i = 0; i < 80; ++i) world.tick(field, out);
    };
    const auto shown = [&](const sg::SignalId s) { return world.state().signals[ix(s)].shown; };
    const auto locked = [&](const sg::SectionId s) { return world.state().sections[ix(s)].locked_by != sg::RouteInstanceId::none; };
    set(n, sg::RouteEnd{nm, sg::SectionId::none}, "Н → НМ1");
    check(shown(n) == sg::Aspect::yellow && shown(nm) == sg::Aspect::red, "behind a switch: Н yellow, НМ1 red");
    const std::vector<std::uint32_t> way{p_in, p_a, p_b};
    const auto run = [&](const double from, const double to) {
        for (double head = from; head <= to; head += 20.0) {
            field.extents = {extent(built, m.t, way, head, 200.0)};
            world.tick(field, out);
        }
        for (int i = 0; i < 20; ++i) world.tick(field, out);
    };
    run(1500.0, 3480.0);
    field.extents = {extent(built, m.t, way, 3502.0, 200.0)};
    field.extents[0].standing = true;
    for (int i = 0; i < 40; ++i) world.tick(field, out);
    check(locked(last) && !locked(in.section("А:НП")), "behind a switch: before НМ1 the switch under the head stays locked, the throat behind the train is free");
    set(nm, sg::RouteEnd{sg::SignalId::none, in.section("А:1БП")}, "НМ1 → 1БП");
    check(shown(nm) != sg::Aspect::red, "behind a switch: НМ1 opens on");
    run(3520.0, 4300.0);
    check(!locked(last) && !locked(in.section("А:1АП")) && world.state().routes.empty(), "behind a switch: all is free once the train has gone on");
}

// A depot's tracks behind masts of a green and a red (testers 2026-12-28, Pavlovsk's Околицы: «попутный светофор
// П9, который является въездным, не открывается; а если открывать отдельно — лунно-белым»): the green for a
// shunting route onto the track, from before the mast or its own.
//
//   ─Н──[1]──М1──<s1>──П2─[2]─|
//                  \──П3─[3]─|
void test_depot_signals() {
    using F = sg::SignalFunction;
    Maker m;
    const auto s1 = m.sw(3500, 0);
    const auto p_in = m.piece(m.end(0, 0), 0, s1, 0);
    const auto p_2 = m.piece(s1, 1, m.end(4100, 0), 0);
    const auto p_3 = m.piece(s1, 2, m.end(4100, 5), 0);
    m.signal(p_in, 1000, +1, "1", F::block);
    m.signal(p_in, 2000, +1, "Н", F::entry);
    m.signal(p_in, 3400, +1, "М1", F::shunt);
    m.signal(p_2, 100, +1, "П2", F::exit);
    m.t.signals.back().lenses = "ЗК";
    m.signal(p_3, 100, +1, "П3", F::exit);
    m.t.signals.back().lenses = "ЗК";
    m.signal(p_3, 110, -1, "М3", F::shunt);
    const auto a = m.station("А");
    m.area(a, p_in, 2000, 3500);
    m.whole(a, p_2);
    m.whole(a, p_3);
    m.track(a, "1", p_in, 2100, 3400);
    m.track(a, "2", p_2, 110, 590);
    m.track(a, "3", p_3, 120, 590);
    const auto built = sg::build_route(m.t, m.rs);
    check(built.ok(), "depot signals: the yard builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto m1 = in.signal("А:М1"), p2 = in.signal("А:П2"), p3 = in.signal("А:П3");
    const auto t2 = in.section("А:2П");
    check(m1 != sg::SignalId::none && p2 != sg::SignalId::none && p3 != sg::SignalId::none && t2 != sg::SectionId::none, "depot signals: the masts and the track are there");
    if (m1 == sg::SignalId::none || p2 == sg::SignalId::none || p3 == sg::SignalId::none) return;
    check(in.at(p2).inward && in.at(p3).inward && !in.at(m1).inward && !in.at(in.signal("А:Н")).inward, "depot signals: П2 and П3 let onto the depot's tracks, no other");
    for (const auto& r : in.routes) check(r.kind == sg::RouteKind::shunting || (r.start != p2 && r.next_signal != p2), "depot signals: no train route by П2: " + r.key);
    const auto stand = [&](const sg::SignalId from) {
        auto made = std::make_unique<sg::World>(built.infra, sg::game_settings(), 3);
        auto& world = *made;
        world.set_control(in.station("А"), sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command c;
        c.id = 1;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::SetRoute{from, sg::RouteEnd{sg::SignalId::none, t2}, sg::RouteKind::shunting, true, false};
        world.submit(c);
        world.tick(field, out);
        check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::done,
              "depot signals: " + in.at(from).name + " → 2П is taken: " + (out.replies.empty() ? std::string("no reply") : sg::describe(out.replies[0].reasons, in, &world.state())));
        for (int i = 0; i < 80; ++i) world.tick(field, out);
        return made;
    };
    {
        const auto made = stand(m1);
        auto& world = *made;
        const auto shown = [&](const sg::SignalId s) { return world.state().signals[ix(s)].shown; };
        check(shown(m1) == sg::Aspect::white && shown(p2) == sg::Aspect::green && shown(p3) == sg::Aspect::red,
              "depot signals: М1 white, П2 on its way green, П3 red (" + std::to_string(static_cast<int>(shown(m1))) + ", " + std::to_string(static_cast<int>(shown(p2))) + ")");
        sg::Field field;
        sg::TickOutput out;
        for (double head = 3300.0; head <= 4060.0; head += 10.0) {
            field.extents = {extent(built, m.t, {p_in, p_2}, head, 60.0)};
            world.tick(field, out);
            if (head > 3450.0 && head < 3500.0) check(shown(p2) == sg::Aspect::green, "depot signals: П2 stays green before the move");
        }
        for (int i = 0; i < 40; ++i) world.tick(field, out);
        check(shown(p2) == sg::Aspect::red && shown(m1) == sg::Aspect::blue, "depot signals: both closed once the move is on the track");
    }
    {
        check(stand(p2)->state().signals[ix(p2)].shown == sg::Aspect::green, "depot signals: П2's own route: green, not the white it has not");
    }
}

// A way to a works with no entry signal on either side (testers 2026-12-28, Pavlovsk's Немцово and its «п/п
// Мебельный комбинат»): an access track. The station's signal that leads back from it is the station's; the two
// part past it, and a shunting route leads out onto it.
//
//   ─Н──<s1>─[I]──<s2>──Ч──                  the works' track 1 is 1200 m off
//            \─[3]─/ \ (М2)───────<w>─[1]
void test_access_track() {
    using F = sg::SignalFunction;
    // `far`: the works' track begins that far past its switch, so that the station's walk takes the whole way.
    // `works`: its name; `by_hand`: its switch is thrown on foot; `own`: a shunting signal of its own past the switch.
    const auto make = [](const bool entry, const double length = 2000, const double far = 50, const std::string& works = "Комбинат", const bool by_hand = false,
                         const bool own = false) {
        Maker m;
        const auto s1 = m.sw(1200, 0), s2 = m.sw(1800, 0), s3 = m.sw(1900, 0), w1 = m.sw(1900 + length, 50);
        m.t.nodes[w1].by_hand = by_hand;
        const auto p_w = m.piece(m.end(0, 0), 0, s1, 0);
        const auto p_1 = m.piece(s1, 1, s2, 1);
        const auto p_3 = m.piece(s1, 2, s2, 2, 610);
        m.piece(s2, 0, s3, 0);
        const auto p_e = m.piece(s3, 1, m.end(6000, 0), 0);
        const auto p_way = m.piece(s3, 2, w1, 0, length);
        const auto p_wk = m.piece(w1, 1, m.end(2500 + length, 50), 0);
        m.piece(w1, 2, m.end(2500 + length, 55), 0);
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_e, 300, -1, "Ч", F::entry);
        m.signal(p_1, 40, -1, "Ч1", F::exit);
        m.signal(p_1, 560, +1, "Н1", F::exit);
        m.signal(p_3, 40, -1, "Ч3", F::exit);
        m.signal(p_3, 560, +1, "Н3", F::exit);
        m.signal(p_way, 200, -1, entry ? "ЧП" : "М2", entry ? F::entry : F::shunt);
        if (own) m.signal(p_wk, 30, -1, "М1", F::shunt);
        const auto mark = [&](const std::string& text, const std::uint32_t piece, const double from, const double to) {
            sg::RouteTrack::Mark made;
            made.kind = sg::RouteTrack::Mark::Kind::siding;
            made.text = text;
            made.spans = {{piece, from, to}};
            m.t.marks.push_back(made);
        };
        mark("Водный п.I", p_1, 50, 550);
        mark("Водный п.3", p_3, 50, 550);
        mark(works + " п.1", p_wk, far, 550);
        const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
        m.rs = sg::derive_stations(m.t, network, formats::RouteDatabase{});
        return std::pair{m, p_way};
    };
    const auto cut_on = [](const sg::RouteStations& rs, const char* station, const std::uint32_t piece) -> const sg::StationCut* {
        const auto* st = rs.find(station);
        if (!st) return nullptr;
        for (const auto& c : st->cuts)
            if (c.piece == piece) return &c;
        return nullptr;
    };
    // The works of a station with no signal of its own (2026-12-29: «Все эти подъездные пути отходят от станции Немцово, значит и
    // руководит ими ДСП Немцово»): no station, its tracks and switches listed as the station's works.
    const auto works_of = [&](const Maker& m, const std::uint32_t way, const std::string& name) {
        return m.rs.stations.size() == 1 && m.rs.works.size() == 1 && m.rs.works[0].name == name && m.rs.works[0].station == "Водный" &&
               m.rs.works[0].switches == std::vector<std::uint32_t>{m.t.pieces[way].b};
    };
    {
        const auto [m, way] = make(false);
        const auto* here = cut_on(m.rs, "Водный", way);
        check(here && here->access, "access track: no entry signal on either side, no stretch");
        check(works_of(m, way, "Комбинат"), "access track: with no signal of its own it is no station but the station's works, its switch listed");
        check(here && here->at > 200.0 && here->at < 300.0 && here->beyond == "Комбинат",
              "access track: the station's part ends past М2 (" + (here ? std::to_string(here->at) + ", " + here->beyond : std::string("no cut")) + ")");
        check(!m.rs.works.empty() && std::any_of(m.rs.works[0].area.begin(), m.rs.works[0].area.end(), [&](const auto& sp) {
                  return here && sp.piece == way && std::abs(sp.from - here->at) < 0.01 && std::abs(sp.to - m.t.pieces[way].length) < 0.01;
              }),
              "access track: the works' part begins there");
        const auto built = sg::build_route(m.t, m.rs);
        check(built.ok(), "access track: builds: " + built.error);
        if (!built.ok()) return;
        const auto& in = *built.infra;
        const auto m2 = in.signal("Водный:М2");
        check(m2 != sg::SignalId::none, "access track: М2 is the station's");
        bool out = false, back = false;
        for (const auto& r : in.routes) {
            if (r.beyond_entry || r.kind != sg::RouteKind::shunting) continue;
            out = out || (r.start == in.signal("Водный:Н1") && r.behind_signal && r.end_signal == m2);
            back = back || (m2 != sg::SignalId::none && r.start == m2);
        }
        check(out && back, "access track: a move goes out behind М2 and back by it:" + routes_of(in, in.station("Водный")));
        for (const auto& s : in.stretches) check(s.name.find("Комбинат") == std::string::npos, "access track: no stretch to the works: " + s.name);
        // Its switch is no console's, a train goes out onto it by a route of its name.
        check(in.stations.size() == 1 && in.switches.size() == 3 && built.report.works_switches == 1 && built.report.bad_junctions == 0,
              "access track: the works has no place on the consoles, its switch no key (" + std::to_string(in.switches.size()) + ")");
        check(has_route(in, "Водный:Н1-Комбинат"), "access track: a train goes out onto it:" + routes_of(in, in.station("Водный")));
        std::size_t parts = 0;
        for (const auto& s : in.sections) {
            if (s.access.empty()) continue;
            ++parts;
            check(s.access == "Комбинат" && s.kind == sg::SectionKind::block && s.stretch == sg::StretchId::none && s.station == sg::StationId::none,
                  "access track: a block of no stretch: " + s.key);
        }
        check(parts == 4, "access track: the way, the switch and its two tracks are the works' (" + std::to_string(parts) + ")");
        same_graph(in, {}, "access track");
    }
    {
        const auto [m, way] = make(false, 2000, 50, "Комбинат", false, true);
        const auto* there = cut_on(m.rs, "Комбинат", way);
        check(there && there->access && m.rs.stations.size() == 2 && m.rs.works.empty(), "access track: a place with a signal of its own stays one");
    }
    {
        const auto [m, way] = make(true);
        const auto* here = cut_on(m.rs, "Водный", way);
        check(here && !here->access && std::abs(here->at - 200.0) < 0.01, "access track: with the station's entry signal there it is a stretch's end, at the signal");
    }
    // The way and its М2 the station's by its walk («п/п Фанерный комбинат», 2 km past М7): it ends past М2 all the same.
    {
        const auto [m, way] = make(false, 2000, 500);
        const auto* here = cut_on(m.rs, "Водный", way);
        check(here && here->access && std::abs(here->at - 250.0) < 0.01 && works_of(m, way, "Комбинат"), "access track: a works far past М2 begins 50 m past it");
    }
    // A base just past the throat is the station's sidings, a signal before it or not.
    {
        const auto [m, way] = make(false, 450, 500);
        const auto* st = m.rs.find("Водный");
        check(st && m.rs.stations.size() == 1 && st->parks.size() == 1 && st->parks[0] == "Комбинат", "access track: a base 250 m past М2 is the station's park");
    }
    // One under the station's own name (Немцово's «Немцово В/Ч 38765», 2026-12-29): with its switches thrown on
    // foot it is its works too, «п/п …» on the station's diagram; with one that is not it is its park.
    for (const bool by_hand : {true, false}) {
        const auto [m, way] = make(false, 2000, 500, "Водный В/Ч 1", by_hand);
        const auto* here = cut_on(m.rs, "Водный", way);
        if (!by_hand) {
            const auto* st = m.rs.find("Водный");
            check(st && m.rs.stations.size() == 1 && st->parks.size() == 1 && st->parks[0] == "В/Ч 1", "access track: a park by its name with a switch not thrown on foot stays the station's");
            continue;
        }
        check(here && here->access && std::abs(here->at - 250.0) < 0.01 && here->beyond == "Водный В/Ч 1" && works_of(m, way, "Водный В/Ч 1"),
              "access track: a park by its name with hand switches, far past М2, is the station's works");
        if (const auto* st = m.rs.find("Водный")) {
            const auto sl = diagram::slice(m.t, *st);
            check(std::any_of(sl.nodes.begin(), sl.nodes.end(), [](const auto& n) { return n.beyond == "п/п В/Ч 1"; }), "access track: the station's diagram names it «п/п В/Ч 1»");
        }
    }
}

// A works with no numbered track of its own (Pavlovsk's «п/п ООО», a dispatcher among the testers, 2026-12-29:
// «второй стрелки уже не должно быть в централизации»): `length` metres past the throat's last switch one more
// switch and two dead ends, perhaps a red lamp with no name at the buffers.
//
//   ─Н──<s1>─[I]──<s2>──Ч──
//            \─[3]─/ \────────<w>─
void test_works_without_tracks() {
    using F = sg::SignalFunction;
    const auto make = [](const double length, const std::string& label, const char* signal = nullptr) {
        Maker m;
        const auto s1 = m.sw(1200, 0), s2 = m.sw(1800, 0), s3 = m.sw(1900, 0), w1 = m.sw(1900 + length, 50);
        const auto p_w = m.piece(m.end(0, 0), 0, s1, 0);
        const auto p_1 = m.piece(s1, 1, s2, 1);
        const auto p_3 = m.piece(s1, 2, s2, 2, 610);
        m.piece(s2, 0, s3, 0);
        const auto p_e = m.piece(s3, 1, m.end(6000, 0), 0);
        const auto p_way = m.piece(s3, 2, w1, 0, length);
        const auto p_wk = m.piece(w1, 1, m.end(2500 + length, 50), 0);
        m.piece(w1, 2, m.end(2500 + length, 55), 0);
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_e, 300, -1, "Ч", F::entry);
        m.signal(p_1, 40, -1, "Ч1", F::exit);
        m.signal(p_1, 560, +1, "Н1", F::exit);
        m.signal(p_3, 40, -1, "Ч3", F::exit);
        m.signal(p_3, 560, +1, "Н3", F::exit);
        m.signal(p_wk, 595, +1, "", F::other); // at the buffer stop
        if (signal) m.signal(p_way, 200, -1, signal, F::shunt);
        const auto mark = [&](const std::string& text, const std::uint32_t piece, const double from, const double to) {
            sg::RouteTrack::Mark made;
            made.kind = sg::RouteTrack::Mark::Kind::siding;
            made.text = text;
            made.spans = {{piece, from, to}};
            m.t.marks.push_back(made);
        };
        mark("Водный п.I", p_1, 50, 550);
        mark("Водный п.3", p_3, 50, 550);
        if (!label.empty()) mark(label, p_wk, 50, 550);
        const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
        m.rs = sg::derive_stations(m.t, network, formats::RouteDatabase{});
        return std::tuple{m, p_way, w1};
    };
    const auto cut_of = [](const Maker& m, const std::uint32_t piece) -> const sg::StationCut* {
        const auto* st = m.rs.find("Водный");
        if (!st) return nullptr;
        for (const auto& c : st->cuts)
            if (c.piece == piece) return &c;
        return nullptr;
    };
    for (const auto& [label, name, shown] : {std::tuple{"п/п ООО ", "п/п ООО", "п/п ООО"}, std::tuple{"", "", "п/п"}}) {
        const auto [m, way, w1] = make(900, label);
        const auto* cut = cut_of(m, way);
        check(cut && cut->access && cut->signal < 0 && std::abs(cut->at - 50.0) < 0.01 && cut->beyond == name,
              std::string("works without tracks: the station ends 50 m past its last switch, «") + name + "» past it (" +
                  (cut ? std::to_string(cut->at) + ", " + cut->beyond : std::string("no cut")) + ")");
        const auto* st = m.rs.find("Водный");
        if (!st) continue;
        const auto sl = diagram::slice(m.t, *st);
        check(std::any_of(sl.nodes.begin(), sl.nodes.end(), [&, shown = shown](const auto& n) { return n.access && n.beyond == shown; }), std::string("works without tracks: named «") + shown + "» on the diagram");
        check(std::count_if(sl.nodes.begin(), sl.nodes.end(), [](const auto& n) { return n.kind == diagram::Slice::Node::Kind::switch_; }) == 3,
              "works without tracks: its switch is not the station's");
        const auto built = sg::build_route(m.t, m.rs);
        check(built.ok(), "works without tracks: builds: " + built.error);
        if (!built.ok()) continue;
        // The line's two ends past Н and Ч, and none to the works.
        std::string names;
        for (const auto& s : built.infra->stretches) names += " «" + s.name + "»";
        check(built.infra->stretches.size() == 2 && names.find("ООО") == std::string::npos && names.find("п/п") == std::string::npos,
              "works without tracks: no stretch to it:" + names);
        std::printf("  works without tracks: stretches%s\n", names.c_str());
    }
    // Nearer than 500 m, with a named signal on the way, or with a numbered track: the station's as ever.
    for (const auto& [length, label, signal] : {std::tuple{450.0, "п/п ООО ", (const char*)nullptr}, std::tuple{900.0, "п/п ООО ", "М2"}, std::tuple{900.0, "Водный п.7", (const char*)nullptr}}) {
        const auto [m, way, w1] = make(length, label, signal);
        check(!cut_of(m, way), std::string("works without tracks: not one ") + (signal ? "with a signal of its own" : length < 500 ? "450 m off" : "with a numbered track"));
    }
}

// The boundary of an access track marked by the map's author (2026-12-31: «%P граница подъездного пути», «для АРМа быть
// границей, дальше которой он не будет рисовать пути»; a switch of the interlocking past it: «чтобы этот маркер игнорировался»).
//
//   ─Н──<s1>─[I]──<s2>──Ч──
//            \─[3]─/ \──М2──%P──<w>─[7]
//                               \───
void test_access_marker() {
    using F = sg::SignalFunction;
    struct Made {
        Maker m;
        std::uint32_t way = 0, dead = 0;
    };
    const auto make = [](const std::string& text, const bool by_hand, const std::string& label, const bool turned = false) {
        Made out;
        auto& m = out.m;
        const auto s1 = m.sw(1200, 0), s2 = m.sw(1800, 0), s3 = m.sw(1900, 0), w1 = m.sw(2300, 50);
        m.t.nodes[w1].by_hand = by_hand;
        const auto p_w = m.piece(m.end(0, 0), 0, s1, 0);
        const auto p_1 = m.piece(s1, 1, s2, 1);
        const auto p_3 = m.piece(s1, 2, s2, 2, 610);
        m.piece(s2, 0, s3, 0);
        const auto p_e = m.piece(s3, 1, m.end(6000, 0), 0);
        out.way = turned ? m.piece(w1, 0, s3, 2, 400) : m.piece(s3, 2, w1, 0, 400);
        out.dead = m.piece(w1, 1, m.end(2900, 50), 0, 600);
        m.piece(w1, 2, m.end(2900, 55), 0, 600);
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_e, 300, -1, "Ч", F::entry);
        m.signal(p_1, 40, -1, "Ч1", F::exit);
        m.signal(p_1, 560, +1, "Н1", F::exit);
        m.signal(p_3, 40, -1, "Ч3", F::exit);
        m.signal(p_3, 560, +1, "Н3", F::exit);
        m.signal(out.way, turned ? 300 : 100, turned ? +1 : -1, "М2", F::shunt);
        const auto mark = [&](const std::string& name, const std::uint32_t piece, const double from, const double to) {
            sg::RouteTrack::Mark made;
            made.kind = sg::RouteTrack::Mark::Kind::siding;
            made.text = name;
            made.spans = {{piece, from, to}};
            m.t.marks.push_back(made);
        };
        mark("Водный п.I", p_1, 50, 550);
        mark("Водный п.3", p_3, 50, 550);
        if (!label.empty()) mark(label, out.dead, 50, 550);
        if (!text.empty()) mark(text, out.way, turned ? 198 : 200, turned ? 200 : 202);
        const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
        m.rs = sg::derive_stations(m.t, network, formats::RouteDatabase{});
        return out;
    };
    const auto cut_of = [](const Made& x) -> const sg::StationCut* {
        const auto* st = x.m.rs.find("Водный");
        if (!st) return nullptr;
        for (const auto& c : st->cuts)
            if (c.piece == x.way) return &c;
        return nullptr;
    };
    const auto noted = [](const Made& x) { return std::any_of(x.m.rs.notes.begin(), x.m.rs.notes.end(), [](const std::string& n) { return n.find("%P") != std::string::npos; }); };
    check(!cut_of(make("", true, "")), "access marker: without it a track of 400 m is the station's");
    for (const auto& [text, label, turned, name] : {
             std::tuple{"%P граница подъездного пути ООО Фанера", "Водный п.7", false, "п/п ООО Фанера"},
             std::tuple{"%P граница подъездного пути ООО Фанера", "Водный п.7", true, "п/п ООО Фанера"},
             std::tuple{"%P Граница подъездного пути", "", false, ""},
             std::tuple{"%П п/п Фанерный", "", false, "п/п Фанерный"},
             std::tuple{"%P граница подъездного пути", "Комбинат п.7", false, "Комбинат"},
         }) {
        const auto x = make(text, true, label, turned);
        const std::string what = std::string("access marker «") + text + "»" + (turned ? ", the track laid the other way: " : ": ");
        const auto* cut = cut_of(x);
        check(cut && cut->access && cut->signal < 0 && std::abs(cut->at - 200.0) < 0.01 && cut->beyond == name,
              what + "the station ends at it, «" + name + "» past it (" + (cut ? std::to_string(cut->at) + ", " + cut->beyond : std::string("no cut")) + ")");
        check(x.m.rs.stations.size() == 1 && x.m.rs.works.size() == 1 && x.m.rs.works[0].switches.size() == 1 && !noted(x), what + "a works with its switch, no station");
        const auto* st = x.m.rs.find("Водный");
        if (!st) continue;
        check(std::none_of(st->tracks.begin(), st->tracks.end(), [](const auto& tr) { return tr.number == "7"; }), what + "the track with a number past it is not the station's");
        const auto built = sg::build_route(x.m.t, x.m.rs);
        check(built.ok() && built.infra->switches.size() == 3 && built.infra->stretches.size() == 2, what + "builds, its switch on no console, no stretch to it: " + built.error);
        check(built.ok() && built.infra->signal("Водный:М2") != sg::SignalId::none, what + "М2 before it stays the station's");
    }
    {
        const auto x = make("%P граница подъездного пути ООО Фанера", false, "Водный п.7");
        const auto* st = x.m.rs.find("Водный");
        check(!cut_of(x) && noted(x) && st && st->tracks.size() == 3, "access marker: not taken with a switch past it that is not thrown on foot, and the journal says so");
    }
    {
        const auto x = make("%3 мост", true, "");
        check(!cut_of(x) && !noted(x) && x.m.rs.saut_marks == 1, "access marker: a bridge's is another");
    }
}

// A works reached by two tracks that meet at its first switch (Немцово's «п/п ООО»: switches 8 and 4 on the console, 2 past
// them thrown on foot; the dispatchers among the testers, 2026-12-29, of the real console: «Там её нет», two tracks out to its
// edge under one name).
//
//   ─Н──<s1>─[I]──<s2>──Ч──          x1: 8, x2: 4 (its dead end 80 m), w: 2
//            \─[3]─/ \─<x1>───────<w>────<w2>═
//                      |─<x2>─/
void test_works_by_two_tracks() {
    using F = sg::SignalFunction;
    struct Made {
        Maker m;
        std::uint32_t p_long = 0, p_short = 0, x1 = 0, x2 = 0, w = 0;
    };
    // `far`: x1 to w, x2 to w 75 m less.
    const auto make = [](const double far, const bool by_hand) {
        Made out;
        auto& m = out.m;
        const auto s1 = m.sw(1200, 0), s2 = m.sw(1800, 0), s3 = m.sw(1900, 0);
        const auto x1 = out.x1 = m.sw(2100, 30), x2 = out.x2 = m.sw(2175, 40), w = out.w = m.sw(2100 + far, 30), w2 = m.sw(3100 + far, 30);
        m.t.nodes[w].by_hand = by_hand;
        const auto p_w = m.piece(m.end(0, 0), 0, s1, 0);
        const auto p_1 = m.piece(s1, 1, s2, 1);
        const auto p_3 = m.piece(s1, 2, s2, 2, 610);
        m.piece(s2, 0, s3, 0);
        const auto p_e = m.piece(s3, 1, m.end(6000, 0), 0);
        const auto p_way = m.piece(s3, 2, x1, 0, 200);
        out.p_long = m.piece(x1, 1, w, 1, far);
        m.piece(x1, 2, x2, 1, 75);
        m.piece(m.end(2095, 40), 0, x2, 2, 80);
        out.p_short = m.piece(x2, 0, w, 2, far - 75);
        m.piece(w, 0, w2, 0, 1000);
        const auto p_wk = m.piece(w2, 1, m.end(3700 + far, 30), 0);
        m.piece(w2, 2, m.end(3700 + far, 35), 0);
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_e, 300, -1, "Ч", F::entry);
        m.signal(p_1, 40, -1, "Ч1", F::exit);
        m.signal(p_1, 560, +1, "Н1", F::exit);
        m.signal(p_3, 40, -1, "Ч3", F::exit);
        m.signal(p_3, 560, +1, "Н3", F::exit);
        m.signal(p_way, 180, -1, "М6", F::shunt);
        const auto mark = [&](const std::string& text, const std::uint32_t piece, const double from, const double to) {
            sg::RouteTrack::Mark made;
            made.kind = sg::RouteTrack::Mark::Kind::siding;
            made.text = text;
            made.spans = {{piece, from, to}};
            m.t.marks.push_back(made);
        };
        mark("Водный п.I", p_1, 50, 550);
        mark("Водный п.3", p_3, 50, 550);
        mark("п/п ООО ", p_wk, 50, 550);
        const simulation::TrackNetwork network(formats::TrackDatabase{}, formats::TrackSectionLibrary{});
        m.rs = sg::derive_stations(m.t, network, formats::RouteDatabase{});
        return out;
    };
    const auto cut_of = [](const Made& x, const std::uint32_t piece) -> const sg::StationCut* {
        const auto* st = x.m.rs.find("Водный");
        if (!st) return nullptr;
        for (const auto& c : st->cuts)
            if (c.piece == piece) return &c;
        return nullptr;
    };
    for (const auto& [far, by_hand] : {std::pair{400.0, false}, std::pair{400.0, true}, std::pair{200.0, true}}) {
        const auto x = make(far, by_hand);
        const std::string what = "works by two tracks, " + std::to_string(static_cast<int>(far)) + " m" + (by_hand ? ", a hand switch: " : ": ");
        const auto *a = cut_of(x, x.p_long), *b = cut_of(x, x.p_short);
        check(a && b && a->access && b->access && a->beyond == "п/п ООО" && b->beyond == "п/п ООО" && a->left_out == x.w && b->left_out == x.w,
              what + "the station ends on both tracks before the switch they meet at");
        check(x.m.rs.works.size() == 1 && x.m.rs.works[0].switches.size() == 2 && x.m.rs.works[0].name == "п/п ООО", what + "that switch and the next are the works'");
        const auto* st = x.m.rs.find("Водный");
        if (!st || !a || !b) continue;
        const auto drawn = diagram::build(diagram::slice(x.m.t, *st), {}, diagram::console_spacing);
        std::map<std::uint32_t, std::string> numbers;
        for (std::size_t i = 0; i < drawn.layout.switches.size() && i < drawn.source.switches.size(); ++i) numbers[drawn.source.switches[i].tdb] = drawn.layout.switches[i].number;
        const auto number = [&](const std::uint32_t v) { return numbers[x.m.t.nodes[v].tdb]; };
        check(drawn.layout.switches.size() == 5, what + "five switches on the console (" + std::to_string(drawn.layout.switches.size()) + ")");
        check(number(x.x2) == "4" && number(x.x1) == "6", what + "the one past its edge has its number all the same: 4 and 6 (" + number(x.x2) + ", " + number(x.x1) + ")");
        const auto names = std::count_if(drawn.layout.stretch_ends.begin(), drawn.layout.stretch_ends.end(), [](const auto& e) { return e.name == "п/п ООО →"; });
        check(names == 1, what + "one name for the two tracks (" + std::to_string(names) + ")");
        const auto built = sg::build_route(x.m.t, x.m.rs);
        check(built.ok(), what + "builds: " + built.error);
        if (!built.ok()) continue;
        const auto& in = *built.infra;
        const auto by = [&](const std::uint32_t piece) { return "К" + std::to_string(x.m.t.pieces[piece].tdb); };
        bool all = in.switches.size() == 5 && in.stretches.size() == 2;
        for (const auto p : {x.p_long, x.p_short})
            for (const std::string from : {"Н1", "Н3"})
                all = all && has_route(in, "Водный:" + from + "-" + by(p) + " м") && has_route(in, "Водный:" + from + "-п/п ООО по " + by(p));
        check(all, what + "shunting moves and trains go out onto each of the two:" + routes_of(in, in.station("Водный")));
        same_graph(in, {}, what);
    }
    // An ordinary switch near: on the console, the station ends past it.
    {
        const auto x = make(200, false);
        const auto *a = cut_of(x, x.p_long), *b = cut_of(x, x.p_short);
        check(!a && !b && x.m.rs.works.size() == 1 && x.m.rs.works[0].switches.size() == 1, "works by two tracks: an ordinary switch 200 m off is the station's");
    }
    check(sg::works_title("", "Немцово") == "п/п" && sg::works_title("Немцово В/Ч 38765", "Немцово") == "п/п В/Ч 38765" &&
              sg::works_title("п/п Фанерный комбинат", "Немцово") == "п/п Фанерный комбинат" && sg::works_title("Немцово", "Немцово") == "Немцово",
          "works: their names on the diagram");
}

// A trap switch T by track 3's east end (testers 2026-12-29: Немцово 3, Березовский 6 and 10): its normal position leads
// into a dead end of 20 m, no route goes there, and it goes back by itself a minute after a throw or a route.
//
//   ─Н─<s1>───────[I]────────<s2>─Ч─
//          \───────[3]───<T>──/
//                           \─|
void test_trap_switches() {
    using F = sg::SignalFunction;
    struct Made {
        Maker m;
        std::uint32_t t = 0, dead = 0, p_3 = 0;
    };
    // `crossover`: T's way on is s2's minus, else its plus; `side`: which of T's pieces the dead end is; `longer`: too long for a
    // trap; `named`: a dead end of 95 m with a track's number of its own (Данилово's 20 «улавливающий тупик»).
    const auto make = [](const bool crossover, const int side, const bool longer = false, const bool named = false) {
        Made out;
        auto& m = out.m;
        const auto s1 = m.sw(1200, 0), s2 = m.sw(1800, 0), t = out.t = m.sw(1700, 5);
        m.t.nodes[t].tile_x = -6159;
        m.t.nodes[t].tile_z = 14840;
        m.t.nodes[t].uid = 26;
        const auto p_w = m.piece(m.end(0, 0), 0, s1, 0);
        const auto p_1 = m.piece(s1, 1, s2, crossover ? 1 : 2);
        const auto p_3 = out.p_3 = m.piece(s1, 2, t, 0, 510);
        const auto p_on = m.piece(t, 3 - side, s2, crossover ? 2 : 1, 100);
        out.dead = m.piece(t, side, m.end(1720, 10), 0, longer ? 200 : named ? 95 : 20);
        const auto p_e = m.piece(s2, 0, m.end(6000, 0), 0);
        const auto st = m.station("Т");
        m.signal(p_w, 900, +1, "Н", F::entry);
        m.signal(p_e, 300, -1, "Ч", F::entry);
        m.signal(p_1, 40, -1, "Ч1", F::exit);
        m.signal(p_1, 560, +1, "Н1", F::exit);
        m.signal(p_3, 40, -1, "Ч3", F::exit);
        m.signal(p_3, 450, +1, "Н3", F::exit);
        m.area(st, p_w, 900, 1200);
        for (const auto p : {p_1, p_3, p_on, out.dead}) m.whole(st, p);
        m.area(st, p_e, 0, 300);
        m.track(st, "I", p_1, 40, 560);
        m.track(st, "3", p_3, 40, 450);
        if (named) m.track(st, "20", out.dead, 0, 95);
        return out;
    };
    std::string error;
    const auto file = sg::parse_route_corrections("{ trap_switches: { \"Т\": [\"-6159,14840,26\"] } }", &error);
    check(file && file->trap_switches.size() == 1, "traps: the corrections file reads: " + error);
    if (!file) return;
    for (const char* wrong : {"{ traps: {} }", "{ trap_switches: { \"Т\": [] } }", "{ trap_switches: { \"Т\": [\"1,2\"] } }", "{ trap_switches: { \"Т\": [3] } }", "[]"})
        check(!sg::parse_route_corrections(wrong, &error) && !error.empty(), std::string("traps: refused: ") + wrong);
    {
        const auto numbers = sg::parse_route_corrections("{ switch_numbers: { \"Т\": { \"7\": \"-6159,14840,26\" } } }", &error);
        check(numbers && !numbers->empty() && numbers->switch_numbers.at("Т").at("7").uid == 26, "switch numbers: the corrections file reads: " + error);
        for (const char* wrong : {"{ switch_numbers: [] }", "{ switch_numbers: { \"Т\": {} } }", "{ switch_numbers: { \"Т\": { \"7\": \"1,2\" } } }",
                                  "{ switch_numbers: { \"Т\": { \"7\": \"1,2,3\", \"9\": \"1,2,3\" } } }"})
            check(!sg::parse_route_corrections(wrong, &error) && !error.empty(), std::string("switch numbers: refused: ") + wrong);
        auto x = make(true, 2);
        check(numbers && sg::give_switch_numbers(x.m.t, x.m.rs, *numbers).empty() && x.m.t.nodes[x.t].number == "7", "switch numbers: given by the place");
        auto other = make(true, 2);
        other.m.t.nodes[other.t].uid = 27;
        check(numbers && sg::give_switch_numbers(other.m.t, other.m.rs, *numbers).size() == 1, "switch numbers: one that is not on the map is said");
        auto renamed = make(true, 2);
        for (auto& s : renamed.m.rs.stations) s.name = "Д";
        check(numbers && sg::give_switch_numbers(renamed.m.t, renamed.m.rs, *numbers).size() == 1 && renamed.m.t.nodes[renamed.t].number.empty(),
              "switch numbers: none where the map has no such station");
    }
    check(sg::route_corrections_path("ROUTES/Pavlovsk_RTS") == "GLOBAL/OPENRTS/SIGNALLING/Pavlovsk_RTS.json5", "traps: the route's file");
    {
        auto x = make(true, 2, true);
        check(sg::mark_trap_switches(x.m.t, *file).size() == 1 && x.m.t.nodes[x.t].trap == 0, "traps: a dead end of 200 m is a track: said, left an ordinary switch");
        x.m.t.nodes[x.t].uid = 27;
        check(sg::mark_trap_switches(x.m.t, *file).size() == 1, "traps: one that is not on the map is said");
    }
    // Found with nothing in a file (the dispatchers among the testers, 2026-12-30).
    {
        const auto found = [&](const std::string& what, const bool trap, const bool longer, const bool named, const auto& change, const sg::RouteCorrections& corrections = {}) {
            auto x = make(true, 2, longer, named);
            change(x);
            const auto notes = sg::find_trap_switches(x.m.t, x.m.rs, corrections);
            std::size_t marked = 0;
            for (const auto& n : x.m.t.nodes) marked += n.trap != 0 ? 1 : 0;
            check(notes.empty() && marked == (trap ? 1u : 0u) && (x.m.t.nodes[x.t].trap == 2) == trap, "traps found: " + what);
        };
        const auto as_is = [](Made&) {};
        const auto length = [](const double metres) { return [metres](Made& x) { x.m.t.pieces[x.dead].length = metres; }; };
        const auto label = [](const char* text) {
            return [text](Made& x) { x.m.t.marks.push_back({.text = text, .spans = {{x.dead, 0.0, x.m.t.pieces[x.dead].length}}}); };
        };
        found("a dead end of 20 m", true, false, false, as_is);
        found("one of 200 m is a track", false, true, false, as_is);
        found("one of 95 m, another switch's branch 100 m on", true, false, false, length(95));
        found("one of 95 m that is the station's track 20", false, false, true, as_is);
        found("track 20 the label calls a catch one", true, false, true, label("Т п.20 [улавливающий тупик]"));
        found("20 m a label calls a shed", false, false, false, label("Т п.7 (депо)"));
        found("САУТ's mark says nothing", true, false, false, label("%3 100"));
        found("what is left of a track taken up", false, false, false, length(1.5));
        found("a switch thrown on foot", false, false, false, [](Made& x) { x.m.t.nodes[x.t].by_hand = true; });
        found("no signal lets a train over it", false, false, false, [](Made& x) { std::erase_if(x.m.t.signals, [&](const auto& s) { return s.dir > 0 && s.name != "Ч"; }); });
        found("a signal out of the dead end", false, false, false, [](Made& x) { x.m.signal(x.dead, 10, -1, "М1", F::shunt); });
        sg::RouteCorrections ordinary;
        ordinary.ordinary_switches["Т"] = {{-6159, 14840, 26}};
        found("the route's file says it is none", false, false, false, as_is, ordinary);
        ordinary.ordinary_switches["Т"] = {{-6159, 14840, 27}};
        auto x = make(true, 2);
        check(sg::find_trap_switches(x.m.t, x.m.rs, ordinary).size() == 1 && x.m.t.nodes[x.t].trap == 2, "traps found: one of the file that is not on the map is said");
        const auto said = sg::parse_route_corrections("{ ordinary_switches: { \"Т\": [\"-6159,14840,26\"] } }", &error);
        check(said && said->ordinary_switches.size() == 1 && said->trap_switches.empty() && !said->empty(), "traps found: the file's word for it reads: " + error);
    }
    // Two that face each other, a dead end by each: a trap switch for the trains of either way (Pavlovsk's ИВЦЖТ, a
    // dispatcher among the testers, 2026-12-31).
    {
        Maker m;
        const auto one = m.sw(1000, 0), other = m.sw(1030, 5);
        const auto p_w = m.piece(m.end(0, 0), 0, one, 0), p_between = m.piece(one, 2, other, 2, 30);
        const auto p_a = m.piece(one, 1, m.end(1010, 0), 0, 10), p_b = m.piece(other, 1, m.end(1020, 5), 0, 10);
        const auto p_e = m.piece(other, 0, m.end(3000, 5), 0);
        const auto st = m.station("И");
        m.signal(p_w, 700, +1, "Н", F::entry);
        m.signal(p_e, 900, -1, "Ч", F::entry);
        for (const auto p : {p_w, p_between, p_a, p_b, p_e}) m.whole(st, p);
        check(sg::find_trap_switches(m.t, m.rs, {}).empty() && m.t.nodes[one].trap == 1 && m.t.nodes[other].trap == 1, "traps found: both of two switches that face each other");
    }
    for (const auto& [crossover, side, named] : {std::tuple{true, 2, false}, std::tuple{false, 2, false}, std::tuple{false, 1, false},
                                                 std::tuple{false, 2, true}, std::tuple{false, 1, true}}) {
        const std::string what = std::string("traps, ") + (crossover ? "of a crossover" : "alone") + (named ? ", a numbered track" : "") +
                                 (side == 2 ? ": " : ", the dead end straight on: ");
        auto x = make(crossover, side, false, named);
        check(sg::mark_trap_switches(x.m.t, *file).empty() && x.m.t.nodes[x.t].trap == side, what + "marked");
        const auto built = sg::build_route(x.m.t, x.m.rs);
        check(built.ok() && built.report.traps == 1, what + "builds: " + built.error);
        if (!built.ok()) continue;
        const auto& in = *built.infra;
        auto id = sg::SwitchId::none, other = sg::SwitchId::none;
        for (std::size_t i = 0; i < in.switches.size(); ++i) {
            if (in.switches[i].trap) id = static_cast<sg::SwitchId>(i);
            if (built.binding.switch_junction[i] == x.m.t.nodes[1].tdb) other = static_cast<sg::SwitchId>(i);
        }
        if (id == sg::SwitchId::none || other == sg::SwitchId::none) {
            check(false, what + "the switches are there");
            continue;
        }
        const auto& trap = in.at(id);
        check(in.edges[trap.plus].length_mm <= (named ? 95000 : 20000) && trap.straight_minus == (side == 2), what + "its plus is the dead end");
        check(built.binding.switch_ways[ix(id)][0] == x.m.t.pieces[x.dead].tdb, what + "in the game too");
        check(trap.pair == (crossover ? other : sg::SwitchId::none), what + "its pair");
        bool into = false;
        for (const auto& r : in.routes) into = into || r.dead_end || std::find(r.path.begin(), r.path.end(), trap.plus) != r.path.end();
        check(!into, what + "no route into the dead end:" + routes_of(in, in.station("Т")));
        check(sides_without_routes(in).empty(), what + "every other side of a switch is in a route");
        const auto reception = in.route("Т:Ч-3П");
        check(reception != sg::RouteId::none, what + "Ч → 3П:" + routes_of(in, in.station("Т")));
        if (reception == sg::RouteId::none) continue;
        // Straight on over its minus, two yellows only for a real turn off.
        check(in.at(reception).diverging == (crossover || side == 1), what + "a turn off is where the track turns off");
        same_graph(in, {}, what);
        {
            std::string why;
            sg::RouteSearch search;
            std::shared_ptr<sg::Infrastructure> back;
            why = sg::infrastructure_from(sg::infrastructure_value(in, search), back);
            check(why.empty() && back && back->at(id).trap && back->at(id).straight_minus == trap.straight_minus, what + "the consoles are told of it: " + why);
        }
        const auto settings = sg::game_settings();
        sg::World world(built.infra, settings, 9);
        const auto station = in.station("Т");
        world.set_control(station, sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        std::uint64_t number = 0;
        std::size_t said = 0;
        const auto run = [&](const std::uint32_t ticks) {
            for (std::uint32_t i = 0; i < ticks; ++i) {
                world.tick(field, out);
                for (const auto& j : out.journal) said += j.text.find("сама возвращается") != std::string::npos ? 1 : 0;
            }
        };
        const auto order = [&](sg::CommandBody body) {
            sg::Command c;
            c.id = ++number;
            c.actor = sg::Actor{1, 1, sg::Role::dsp};
            c.body = std::move(body);
            world.submit(c);
            world.tick(field, out);
            const bool ok = out.replies.size() == 1 && out.replies[0].outcome != sg::Outcome::refused;
            if (!ok) std::fprintf(stderr, "  %s\n", out.replies.empty() ? "no reply" : sg::describe(out.replies[0].reasons, in, &world.state()).c_str());
            return ok;
        };
        const auto at = [&](const sg::SwitchId s) { return world.state().switches[ix(s)]; };
        run(50);
        check(!at(id).minus && at(id).return_at == 0, what + "it stands into the dead end");
        // A directive.
        check(order(sg::ThrowSwitch{id, true, false}), what + "thrown to the track by a directive");
        run(60);
        check(at(id).minus && at(other).minus == crossover && at(id).return_at > world.state().tick && at(id).return_at <= world.state().tick + settings.trap_return,
              what + "it lies to the track and counts its minute");
        {
            auto older = world.state();
            sg::for_level(9, older);
            check(older.switches[ix(id)].return_at == 0, what + "a console of level 9 is not told when");
            const auto saved = world.save();
            sg::World copy(built.infra, settings, 10);
            check(copy.load(saved).empty() && copy.state().switches[ix(id)].return_at == at(id).return_at, what + "the minute is saved with the state");
        }
        run(settings.trap_return - 100);
        check(at(id).minus && said == 0, what + "not before the minute is out");
        run(150);
        check(!at(id).minus && at(id).position != sg::Position::moving && !at(other).minus && at(id).return_at == 0 && said == 1, what + "then both are back, the journal says so");
        // Blocked: it stays, and counts anew once unblocked.
        check(order(sg::ThrowSwitch{id, true, false}), what + "thrown again");
        run(60);
        check(order(sg::Block{sg::ref(id), true}), what + "blocked");
        run(settings.trap_return + 100);
        check(at(id).minus && at(id).return_at == 0, what + "blocked: it stays");
        check(order(sg::Block{sg::ref(id), false}), what + "unblocked");
        run(settings.trap_return - 50);
        check(at(id).minus, what + "a whole minute from then");
        run(100);
        check(!at(id).minus, what + "and it is back");
        // A route over it holds it, its release starts the minute; a train on its section holds it too.
        said = 0;
        const auto entry = in.signal("Т:Ч");
        check(order(sg::SetRoute{entry, sg::end_of(in.at(reception)), sg::RouteKind::train, false, false}), what + "a route over it");
        run(settings.trap_return + 200);
        const auto* set = world.state().from_signal(in, entry);
        check(set && at(id).minus && said == 0, what + "under a set route it stays");
        check(set && order(sg::CancelRoute{set->id}), what + "the route is cancelled");
        for (int i = 0; i < 3000 && world.state().from_signal(in, entry); ++i) run(1);
        check(at(id).minus, what + "it does not go back at once");
        field.extents = {extent(built, x.m.t, {x.p_3}, 509.0, 100.0)};
        field.extents[0].standing = true;
        run(settings.trap_return + 100);
        check(at(id).minus && at(id).return_at == 0, what + "not under a train");
        field.extents.clear();
        run(settings.trap_return + 100);
        check(!at(id).minus && said == 1, what + "a minute after nothing holds it");
        // The drawing: its plus is the stub with no stop, the number's «СС».
        const auto drawn = diagram::build(diagram::slice(x.m.t, x.m.rs.stations[0]), {}, diagram::console_spacing);
        const diagram::SwitchGlyph* glyph = nullptr;
        for (const auto& s : drawn.layout.switches)
            if (s.trap) glyph = &s;
        check(glyph && glyph->text() == glyph->number + "СС" && drawn.layout.buffers.empty(), what + "its number with «СС», no stop at the dead end");
        if (!glyph) continue;
        const double off = std::hypot(glyph->plus.x - glyph->at.x, glyph->plus.y - glyph->at.y);
        // Nothing goes on from its end (a numbered one has a joint on the stub itself).
        const bool ends = std::none_of(drawn.layout.tracks.begin(), drawn.layout.tracks.end(), [&](const diagram::TrackPiece& p) {
            const auto same = [&](const diagram::Point q) { return std::hypot(q.x - glyph->plus.x, q.y - glyph->plus.y) < 1e-6; };
            return (same(p.a) || same(p.b)) && std::min(std::hypot(p.a.x - glyph->at.x, p.a.y - glyph->at.y), std::hypot(p.b.x - glyph->at.x, p.b.y - glyph->at.y)) > off - 1e-6;
        });
        check(off > 0.3 && off <= 1.01 && ends, what + "a short stub (" + std::to_string(off) + ")");
        check(std::none_of(drawn.layout.track_labels.begin(), drawn.layout.track_labels.end(), [](const diagram::Label& l) { return l.text == "20"; }) &&
                  std::any_of(drawn.layout.track_labels.begin(), drawn.layout.track_labels.end(), [](const diagram::Label& l) { return l.text == "3"; }),
              what + "no track number at the stub");
        const auto read = diagram::parse_layout(diagram::write_layout(drawn.layout, &drawn.source));
        check(read.ok() && std::count_if(read.layout->switches.begin(), read.layout->switches.end(), [](const auto& s) { return s.trap; }) == 1, what + "the layout file keeps it");
    }
}

// The server's own routes are ways on the track; the interlocking is asked the table's routes along them.
void test_way() {
    auto l = double_track(false, true);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "way: the two-station line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto tdb = [&](const std::uint32_t piece) { return l.m.t.pieces[piece].tdb; };
    using Spans = std::vector<sg::WaySpan>;
    const auto names = [&](const sg::Way& w) {
        std::string out;
        for (const auto& s : w.steps) {
            if (!out.empty()) out += "; ";
            if (s.route != sg::RouteId::none) out += in.at(s.route).key;
            else out += "стрелка " + in.at(s.sw).number + (s.minus ? " минус" : " плюс");
        }
        if (w.no_route != sg::SignalId::none) out += " | нет маршрута от " + in.at(w.no_route).key;
        if (w.broken) out += " | разрыв";
        return out;
    };
    // Train 2001 from the stretch (its head 500 m before Н) onto track 3, to Н3.
    const Spans onto3{{tdb(l.p_in), 1500, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 900}};
    const auto a = sg::way_over(in, built.binding, onto3, sg::RouteKind::train, false);
    check(a.steps.size() == 1 && a.steps[0].route == in.route("А:Н-3П") && a.no_route == sg::SignalId::none && !a.broken && a.on_line(),
          "way: from the stretch onto track 3 is the reception Н → 3П: " + names(a));
    // On through the station to the next one's track I: the reception, the departure, the next station's reception.
    auto through = onto3;
    through.back().to = 1010;
    through.push_back({tdb(l.p_56), 0, 200});
    through.push_back({tdb(l.p_out), 0, 5000});
    const auto b = sg::way_over(in, built.binding, through, sg::RouteKind::train, false);
    bool chain = b.steps.size() == 3 && b.no_route == sg::SignalId::none;
    if (chain) {
        const auto& r0 = in.at(b.steps[0].route);
        const auto& r1 = in.at(b.steps[1].route);
        const auto& r2 = in.at(b.steps[2].route);
        chain = r0.key == "А:Н-3П" && r1.start == in.signal("А:Н3") && r1.cls == sg::RouteClass::departure && r2.start == in.signal("Б:Н") &&
                r2.cls == sg::RouteClass::reception;
    }
    check(chain, "way: through the station to the next one's track: three routes in the way's order: " + names(b));
    // A route without a train begins at its signal: the same reception.
    const Spans from_signal{{tdb(l.p_in), 2000, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 900}};
    const auto c = sg::way_over(in, built.binding, from_signal, sg::RouteKind::train, true);
    check(c.steps.size() == 1 && c.steps[0].route == in.route("А:Н-3П"), "way: a route from signal Н (no train) is the same reception: " + names(c));
    // A train past the signal, in the throat: no route covers the way, its switch is thrown by itself.
    const Spans throat{{tdb(l.p_13), 100, 200}, {tdb(l.p_3), 0, 900}};
    const auto d = sg::way_over(in, built.binding, throat, sg::RouteKind::train, false);
    check(d.steps.size() == 1 && d.steps[0].route == sg::RouteId::none && d.steps[0].sw != sg::SwitchId::none && d.steps[0].minus &&
              d.no_route == sg::SignalId::none,
          "way: from the throat onto track 3 is one switch to the minus, no route: " + names(d));
    // No shunting route from an entry signal: the way stops there.
    const auto e = sg::way_over(in, built.binding, onto3, sg::RouteKind::shunting, false);
    check(e.steps.empty() && e.no_route == in.signal("А:Н"), "way: a shunting order past the entry signal has no route: " + names(e));
    // The other way along the same track, from track 3 out past Ч3: the routes of that direction.
    const Spans back{{tdb(l.p_3), 500, 0}, {tdb(l.p_13), 200, 0}, {tdb(l.p_in), 2300, 2050}};
    const auto f = sg::way_over(in, built.binding, back, sg::RouteKind::train, false);
    check(!f.dirs.empty() && f.dirs.front() == -1 && (f.no_route == in.signal("А:Ч3") || (!f.steps.empty() && in.at(f.steps[0].route).start == in.signal("А:Ч3"))),
          "way: run the even way, it is Ч3 that starts its route: " + names(f));
    // Which of these ways stand set by the routes locked now (standing_over), whoever set them.
    using Ids = std::vector<sg::RouteId>;
    const auto over = [&](const sg::Way& w, const Ids& standing) { return sg::standing_over(in, w, standing); };
    const auto reception = in.route("А:Н-3П");
    check(over(a, {reception}) == Ids{reception}, "standing: from the stretch onto track 3 with Н → 3П set");
    check(over(a, {}).empty() && over(d, {}).empty(), "standing: nothing set, nothing stands");
    check(over(c, {reception}) == Ids{reception} && over(d, {reception}) == Ids{reception}, "standing: a way that begins at the signal, or past it in the throat, the same");
    check(over(a, {in.route("А:Н-IП")}).empty(), "standing: a route from the same signal onto another track is not this way's");
    if (chain) {
        const Ids all{b.steps[0].route, b.steps[1].route, b.steps[2].route};
        check(over(b, {all[2], all[0], all[1]}) == all, "standing: a way through two stations over its three routes, in the way's order");
        check(over(b, {all[0], all[1]}).empty() && over(b, {all[0], all[2]}).empty() && over(b, {all[1], all[2]}).empty(), "standing: one of the three missing, the way does not stand");
        // Shorter than what is set: up to the middle of track 3, the reception set.
        const Spans half{{tdb(l.p_in), 1500, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 400}};
        check(over(sg::way_over(in, built.binding, half, sg::RouteKind::train, false), all) == Ids{reception}, "standing: a way that ends inside the route");
    }
    check(over(f, {reception}).empty(), "standing: run the other way, the reception is not its route");
    // Off the line's track.
    const Spans off{{999999, 0, 50}};
    check(!sg::way_over(in, built.binding, off, sg::RouteKind::train, false).on_line(), "way: a way off the graph is not the interlocking's");

    // The steps asked: each route by its own number (a way may be the second of two between the same ends).
    sg::World world(built.infra, sg::game_settings(), 7);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    std::uint64_t next = 1;
    for (const auto& s : b.steps) {
        sg::Command command;
        command.id = next++;
        command.actor = sg::Actor{0, 0, sg::Role::server};
        sg::SetRoute ask;
        ask.start = in.at(s.route).start;
        ask.route = s.route;
        check(world.preview(ask).route == s.route, "way: the preview of a route by its number finds it: " + in.at(s.route).key);
        command.body = ask;
        world.submit(command);
    }
    world.tick(field, out);
    std::size_t set = 0;
    for (const auto& reply : out.replies)
        if (reply.outcome == sg::Outcome::done || reply.outcome == sg::Outcome::queued) ++set;
    std::size_t live = 0;
    for (const auto& inst : world.state().routes)
        for (const auto& s : b.steps)
            if (inst.route == s.route) ++live;
    check(set == 3 && live == 3, "way: the three routes are asked by their numbers and stand (" + std::to_string(set) + " answered, " + std::to_string(live) + " live)");
    sg::Command wrong;
    wrong.id = next++;
    wrong.actor = sg::Actor{0, 0, sg::Role::server};
    sg::SetRoute other;
    other.start = in.signal("А:Ч3");
    other.route = in.route("А:Н-3П");
    wrong.body = other;
    world.submit(wrong);
    world.tick(field, out);
    check(out.replies.size() == 1 && out.replies[0].outcome == sg::Outcome::refused, "way: a route's number with another signal for its start is refused");
    // The command's text keeps the number, by the route's key.
    sg::Command written;
    written.body = sg::SetRoute{in.signal("А:Н"), {}, sg::RouteKind::train, true, false, in.route("А:Н-3П")};
    sg::Command read;
    const auto error = sg::command_from(sg::command_value(written, in), in, read);
    const auto* got = std::get_if<sg::SetRoute>(&read.body);
    check(error.empty() && got && got->route == in.route("А:Н-3П"), "way: the command's text keeps the route's number: " + error);
}

// A way that begins inside a route set for its train, past the route's signal (testers' question of
// 2026-12-26, Краснодар-1 — Краснодар-2: a way drawn on for a train in the throat was a shunting one,
// and the exit signal onto the stretch opened with the lunar white alone).
void test_way_inside_a_route() {
    auto l = double_track(true, true); // М1 stands between Н and the throat
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "way in a route: the line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const auto tdb = [&](const std::uint32_t piece) { return l.m.t.pieces[piece].tdb; };
    using Spans = std::vector<sg::WaySpan>;
    const auto reception = in.route("А:Н-3П");
    check(reception != sg::RouteId::none, "way in a route: Н → 3П is in the table");
    if (reception == sg::RouteId::none) return;
    // The head past Н and short of М1, on through track 3 onto the stretch.
    const Spans on{{tdb(l.p_in), 2050, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 1010}, {tdb(l.p_56), 0, 200}, {tdb(l.p_out), 0, 2000}};
    const auto bare = sg::way_over(in, built.binding, on, sg::RouteKind::train, false);
    check(bare.no_route == in.signal("А:М1") && bare.under == sg::RouteId::none, "way in a route: with no route set, the train stands before a shunting signal");
    const std::vector<sg::RouteId> standing{reception};
    const auto w = sg::way_over(in, built.binding, on, sg::RouteKind::train, false, standing);
    check(w.under == reception && w.no_route == sg::SignalId::none && !w.broken && w.steps.size() == 2 && w.steps[0].route == reception &&
              w.steps[1].route != sg::RouteId::none && in.at(w.steps[1].route).start == in.signal("А:Н3") &&
              in.at(w.steps[1].route).cls == sg::RouteClass::departure,
          "way in a route: the rest of the reception, then the departure from Н3 as a train");
    // Its end inside the same route: that route alone, no switch thrown by itself.
    const Spans within{{tdb(l.p_in), 2050, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 500}};
    const auto part = sg::way_over(in, built.binding, within, sg::RouteKind::train, false, standing);
    check(part.under == reception && part.steps.size() == 1 && part.no_route == sg::SignalId::none, "way in a route: its end on the route's track is that route alone");
    // Another way than the route's: the route is not the way's.
    const Spans aside{{tdb(l.p_in), 2050, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_i), 0, 800}};
    check(sg::way_over(in, built.binding, aside, sg::RouteKind::train, false, standing).under == sg::RouteId::none, "way in a route: a way that leaves the route is not inside it");
    // Before its signal, and the other way along the same track: not inside it either.
    const Spans before{{tdb(l.p_in), 1500, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 900}};
    const auto whole = sg::way_over(in, built.binding, before, sg::RouteKind::train, false, standing);
    check(whole.under == sg::RouteId::none && whole.steps.size() == 1 && whole.steps[0].route == reception, "way in a route: before Н it is the reception itself, asked as ever");
    const Spans back{{tdb(l.p_3), 500, 0}, {tdb(l.p_13), 200, 0}};
    check(sg::way_over(in, built.binding, back, sg::RouteKind::train, false, standing).under == sg::RouteId::none, "way in a route: run the other way it is not in it");
    // A way from a signal is no train's: it keeps to the signal's own routes.
    const Spans from{{tdb(l.p_in), 2000, 2300}, {tdb(l.p_13), 0, 200}, {tdb(l.p_3), 0, 900}};
    const auto free = sg::way_over(in, built.binding, from, sg::RouteKind::train, true, standing);
    check(free.under == sg::RouteId::none && free.steps.size() == 1 && free.steps[0].route == reception, "way in a route: a way from the signal is not under the train");
}

void test_occupancy() {
    auto l = double_track(false, false);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(built.ok(), "occupancy: the one-station line builds: " + built.error);
    if (!built.ok()) return;
    const auto& in = *built.infra;
    const sg::OccupancyBuilder builder(in, built.binding);
    const std::vector<std::uint32_t> way{l.p_in, l.p_13, l.p_3};
    // The train's place: from `head - length` to `head` along the way, every piece run a → b.
    const auto place = [&](const double head, const double length, const bool rear_first) {
        sg::TrainPlace p;
        p.train = sg::TrainId{2001};
        p.number = "2001";
        p.kind = 1;
        p.rear_first = rear_first;
        double from = std::max(head - length, 0.0), at = 0.0;
        for (const auto piece : way) {
            const double len = l.m.t.pieces[piece].length;
            const double low = std::max(from - at, 0.0), high = std::min(head - at, len);
            if (high > low) p.spans.push_back({l.m.t.pieces[piece].tdb, low, high, true});
            at += len;
        }
        return p;
    };
    std::size_t same = 0, tried = 0;
    for (double head = 300.0; head <= 3100.0; head += 35.0) {
        const auto sampled = extent(built, l.m.t, way, head, 200.0);
        const auto e = builder.extent(place(head, 200.0, false));
        ++tried;
        auto a = sampled.edges, b = e.edges;
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        if (a == b && !e.edges.empty() && e.edges.front() == sampled.edges.front() && e.dir == +1) ++same;
    }
    check(same == tried, "occupancy: a train's place gives the edges under it, the head's first (" + std::to_string(same) + " of " + std::to_string(tried) + ")");
    const auto ahead = builder.extent(place(2400.0, 200.0, false)), back = builder.extent(place(2400.0, 200.0, true));
    check(back.dir == -1 && !back.edges.empty() && back.edges.front() == ahead.edges.back() && back.edges.back() == ahead.edges.front(),
          "occupancy: running rear first its head is its rear end and its direction the other");
    // Several trains on one track: their places grow to the right, whichever way each runs, and those
    // standing close up too (a locomotive and the cars it left: their heads at one point).
    {
        const auto behind = builder.extent(place(2300.0, 100.0, true)), left = builder.extent(place(2400.0, 100.0, false));
        const auto right = builder.extent(place(2500.0, 100.0, true)), front = builder.extent(place(2560.0, 40.0, false));
        check(behind.at_mm < left.at_mm && left.at_mm < right.at_mm && right.at_mm < front.at_mm,
              "occupancy: trains on one track are placed in the order they stand");
        // On track 3, no joint between them (over one a place is the middle of the train's part past it).
        const auto near = builder.extent(place(2800.0, 100.0, false)), far = builder.extent(place(2900.0, 100.0, true));
        check(std::llabs(far.at_mm - near.at_mm - 100000) <= 2000, "occupancy: and as far from each other as they are (" + std::to_string(far.at_mm - near.at_mm) + " mm)");
    }
    sg::TrainPlace off;
    off.train = sg::TrainId{7};
    off.spans.push_back({999999, 0.0, 50.0, true});
    check(builder.extent(off).edges.empty(), "occupancy: a train off the graph takes no edge");
    check(sg::train_kind_of_number(2001) == 1 && sg::train_kind_of_number(302) == 0 && sg::train_kind_of_number(6402) == 2 &&
              sg::train_kind_of_number(0, 1) == 1 && sg::train_kind_of_number(4501) == 4,
          "occupancy: a train's kind by its number");
    // Every switch of the binding names its two ways.
    bool ways = built.binding.switch_ways.size() == in.switches.size();
    for (const auto& w : built.binding.switch_ways) ways = ways && w[0] != w[1];
    check(ways, "the binding names each switch's plus and minus way");

    // The field's throw: the world starts where the game's points lie, and a switch moved under an open signal closes it.
    sg::World world(built.infra, sg::game_settings(), 3);
    const auto station = in.station("А");
    const auto n = in.signal("А:Н");
    const auto* route = in.find_route(n, sg::SignalId::none, in.section("А:3П"), sg::RouteKind::train);
    check(route != nullptr && !route->switches.empty(), "occupancy: Н → 3П has switches");
    if (!route) return;
    // The route's switches already lie its way: no throw, the signal opens at once.
    for (const auto& w : route->switches) world.set_switch(w.sw, w.minus);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    sg::Command command;
    command.id = 1;
    command.actor = sg::Actor{0, 0, sg::Role::server};
    command.body = sg::SetRoute{n, sg::RouteEnd{sg::SignalId::none, in.section("А:3П")}, sg::RouteKind::train, true, false};
    world.submit(command);
    world.tick(field, out);
    world.tick(field, out);
    check(world.state().signals[ix(n)].shown != sg::Aspect::red, "the switches set at the start as the game has them: Н opens with no throw");
    (void)station;
    const auto first = route->switches.front();
    field.thrown = {{first.sw, !first.minus}};
    world.tick(field, out);
    field.thrown.clear();
    world.tick(field, out);
    check(world.state().switches[ix(first.sw)].minus == !first.minus, "a switch thrown in the field lies where the field says");
    check(world.state().signals[ix(n)].shown == sg::Aspect::red, "and the signal over it closes");
    // A train whose place is not known for sure (its player went silent on the move): its sections are unknown.
    auto silent = place(3000.0, 200.0, false);
    silent.certain = false;
    builder.build(std::vector<sg::TrainPlace>{silent}, field);
    world.tick(field, out);
    check(world.state().sections[ix(in.section("А:3П"))].occupancy == sg::Occupancy::unknown, "a silent train's sections are unknown, not occupied");
}

// The tracks with no overhead wire (signalling/route_wire.hpp, 2026-12-27): the scraps of the data's
// wire out, and the places on a diagram.
void test_wire() {
    using Runs = std::vector<std::vector<std::array<double, 2>>>;
    // A line 0-1-2-3 of switches at 1 and 2, a siding off 1 to a buffer stop 4, a short spur off 2 to 5.
    sg::RouteTrack track;
    const auto node = [&](const bool junction) {
        sg::RouteTrack::Node n;
        n.junction = junction;
        track.nodes.push_back(n);
    };
    for (const bool junction : {false, true, true, false, false, false}) node(junction);
    const auto piece = [&](const std::uint32_t tdb, const std::uint32_t a, const std::uint32_t b, const double length) {
        sg::RouteTrack::Piece p;
        p.tdb = tdb;
        p.a = a;
        p.b = b;
        p.length = length;
        track.pieces.push_back(p);
    };
    piece(10, 0, 1, 500.0);
    piece(11, 1, 2, 400.0);
    piece(12, 2, 3, 500.0);
    piece(13, 1, 4, 300.0);
    piece(14, 2, 5, 40.0);
    const auto smooth = [&](Runs runs) {
        sg::smooth_bare(track, runs);
        return runs;
    };
    const auto metres = [](const Runs& runs, const std::size_t p) {
        double sum = 0.0;
        for (const auto& r : runs[p]) sum += r[1] - r[0];
        return sum;
    };
    {
        const auto out = smooth({{}, {}, {}, {{0.0, 300.0}}, {}});
        check(metres(out, 3) == 300.0 && metres(out, 0) + metres(out, 1) + metres(out, 2) + metres(out, 4) == 0.0, "a siding with no wire is bare whole, the line is not");
    }
    {
        const auto out = smooth({{{200.0, 230.0}}, {}, {}, {}, {}});
        check(metres(out, 0) == 0.0, "a gap of 30 m in the wire is no track without one");
        const auto over = smooth({{{470.0, 500.0}}, {{0.0, 45.0}}, {}, {}, {}});
        check(metres(over, 0) == 30.0 && metres(over, 1) == 45.0, "two gaps that meet at a switch are one of 75 m");
        const auto end = smooth({{}, {}, {}, {{260.0, 300.0}}, {}});
        check(metres(end, 3) == 0.0, "the wire's end before a buffer stop is not hatched");
        const auto spur = smooth({{}, {}, {}, {}, {{0.0, 40.0}}});
        check(metres(spur, 4) == 40.0, "a spur of 40 m with no wire at all is");
    }
    {
        // The wire over the switch reaches 25 m into the siding.
        const auto out = smooth({{}, {}, {}, {{25.0, 300.0}}, {}});
        check(metres(out, 3) == 300.0, "a bare siding is hatched from its switch");
        const auto half = smooth({{}, {}, {}, {{150.0, 300.0}}, {}});
        check(metres(half, 3) == 150.0 && half[3].front()[0] == 150.0, "a wire that ends half-way ends half-way");
        const auto scrap = smooth({{}, {}, {}, {{0.0, 100.0}, {120.0, 300.0}}, {}});
        check(scrap[3].size() == 1 && metres(scrap, 3) == 300.0, "20 m of wire amid a bare siding is a scrap");
    }
    {
        // A wire in no electrosection: a neutral insert between two fed ones, the wire's end where one side is fed.
        const auto unfed = [&](const Runs& idle, Runs bare) {
            sg::add_unfed(track, idle, bare);
            return bare;
        };
        const auto insert = unfed({{{200.0, 350.0}}, {}, {}, {}, {}}, {});
        check(metres(insert, 0) == 0.0, "a neutral insert has its wire");
        const auto over = unfed({{{400.0, 500.0}}, {{0.0, 100.0}}, {}, {}, {}}, {{}, {}, {}, {{0.0, 300.0}}, {}});
        check(metres(over, 0) == 0.0 && metres(over, 1) == 0.0, "and so has one over a switch");
        const auto end = unfed({{}, {}, {}, {{40.0, 300.0}}, {}}, {});
        check(metres(end, 3) == 260.0, "past the last fed wire of a siding there is none");
        const auto half = unfed({{}, {}, {}, {{40.0, 200.0}}, {}}, {{}, {}, {}, {{200.0, 300.0}}, {}});
        check(metres(half, 3) == 260.0, "nor between it and a track with none (Немцово, past М6)");
        const auto yard = unfed({{}, {}, {}, {{0.0, 300.0}}, {}}, {});
        check(metres(yard, 3) == 300.0, "a siding whose wire no electrosection feeds has none");
        const auto between = unfed({{}, {{0.0, 400.0}}, {}, {}, {}}, {});
        check(metres(between, 1) == 0.0, "a track between two fed ends keeps its wire");
    }

    // On the diagram: by the drawn piece's metres, its corners too, either way about; joined where straight.
    diagram::BuildResult built;
    const auto draw_piece = [&](const diagram::Point a, const diagram::Point b, const std::uint32_t tdb, const double from, const double to, const int stretch = 0) {
        diagram::TrackPiece t;
        t.a = a;
        t.b = b;
        t.stretch_dir = stretch;
        built.layout.tracks.push_back(t);
        auto& s = built.source.pieces.emplace_back();
        s.edge = 1;
        s.tdb = tdb;
        s.from = from;
        s.to = to;
        if (stretch != 0) s.edge = diagram::no_edge;
    };
    draw_piece({-3, 0}, {0, 0}, 0, 0.0, 0.0, -1);   // the stretch's arrow
    draw_piece({0, 0}, {10, 0}, 20, 0.0, 500.0);    // bare to its middle
    draw_piece({10, 0}, {20, 0}, 21, 400.0, 0.0);   // the node runs the other way; bare past 100 m of it
    draw_piece({20, 0}, {22, 2}, 22, 0.0, 300.0);   // a corner: one place on the track between the two
    draw_piece({22, 2}, {30, 2}, 22, 0.0, 300.0);
    sg::RouteWire wire;
    wire.cover = diagram::WireCover::parts;
    wire.bare[20] = {{0.0, 250.0}};
    wire.bare[21] = {{100.0, 400.0}};
    wire.bare[22] = {{0.0, 300.0}};
    const auto lines = sg::bare_lines(built, wire);
    const auto has = [&](const diagram::Point a, const diagram::Point b) {
        return std::any_of(lines.begin(), lines.end(), [&](const diagram::BareLine& l) {
            return std::hypot(l.a.x - a.x, l.a.y - a.y) < 1e-6 && std::hypot(l.b.x - b.x, l.b.y - b.y) < 1e-6;
        });
    };
    check(lines.size() == 5 && has({0, 0}, {5, 0}) && has({10, 0}, {17.5, 0}) && has({20, 0}, {22, 2}) && has({22, 2}, {30, 2}) && has({-3, 0}, {0, 0}),
          "the wire's ends lie on the diagram by the metres, and the stretch's arrow is as the track at the border (" + std::to_string(lines.size()) + " lines)");
    wire.cover = diagram::WireCover::none;
    check(sg::bare_lines(built, wire).empty(), "a route with no wire at all hatches nothing");
}

// What a signal is for, by the route's files (route_track): a shunting mast that starts on automatic block
// (UnitFlags 4) is a shunting signal all the same (Немцово's М5; a tester, 2026-12-28: not on the console); one
// for trains by any name but a station's own is the stretch's.
void test_shunting_on_automatic() {
    struct Mast {
        int metres;
        const char* name;
        std::uint32_t flags;
        const char* type;
        sg::SignalFunction wanted;
    };
    using F = sg::SignalFunction;
    const std::vector<Mast> masts{{300, "М5", 4, "T_Head_WR", F::shunt}, {500, "М7", 0, "T_Head_WR", F::shunt}, {700, "М3", 4, "T_Head_YGR", F::block}, {900, "14", 4, "T_Head_YGR", F::block}};
    std::string sections, refs, items;
    for (int i = 0; i < 2; ++i) sections += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(i * 500) + " 0 0 0 ";
    formats::RouteDatabase database;
    for (std::size_t i = 0; i < masts.size(); ++i) {
        const auto id = std::to_string(i), at = std::to_string(masts[i].metres);
        refs += "TrItemRef ( " + id + " ) ";
        items += "SignalItem ( TrItemId ( " + id + " ) TrItemSData ( " + at + " 00000002 ) TrItemRData ( 0 0 " + at + " 0 0 ) TrSignalType ( 00000000 0 0 " + masts[i].type + " ) )\n";
        formats::RouteSignalUnit unit;
        unit.position.z = masts[i].metres;
        unit.items = 1;
        unit.name = masts[i].name;
        unit.flags = masts[i].flags;
        unit.default_aspect = "STOP";
        database.signal_units.push_back(unit);
    }
    auto tdb = formats::parse_track_database("SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
                                             "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 2 " + sections + ") TrItemRefs ( 4 " + refs + ") ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
                                             "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
                                             "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
                                             ") TrItemTable ( 4\n" + items + ") )\n");
    auto library = formats::parse_track_sections("SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n");
    check(tdb.ok() && library.ok(), "the masts' track reads");
    if (!tdb.ok() || !library.ok()) return;
    const simulation::TrackNetwork network(std::move(tdb), std::move(library));
    const auto track = sg::route_track(network, database);
    for (const auto& mast : masts) {
        const auto s = std::find_if(track.signals.begin(), track.signals.end(), [&](const auto& x) { return x.name == mast.name; });
        check(s != track.signals.end(), std::string(mast.name) + " is on the track");
        if (s == track.signals.end()) continue;
        check(s->function == mast.wanted, std::string(mast.name) + " (" + s->lenses + ", UnitFlags " + std::to_string(mast.flags) + ") is a signal of the kind " +
                                              sg::to_string(mast.wanted) + ", not " + sg::to_string(s->function));
    }
}

// The level crossings (signalling/route_crossings.hpp, 2026-12-28): the world's objects made crossings, and
// their signs on a diagram.
void test_level_crossings() {
    check(sg::crossing_model("ROUTES/X/SHAPES/r-rrcros_2tracks_with_bar.s") && sg::crossing_model("SHLAGBAUM.s"), "a crossing and its barrier are crossings by their models");
    check(!sg::crossing_model("RM_Vorota5.s") && !sg::crossing_model("TKG_zamedl.s"), "gates over a track and a retarder are not");
    formats::TrackDatabase tdb;
    tdb.nodes.resize(4);
    for (std::uint32_t n = 1; n < 4; ++n) {
        tdb.nodes[n].index = n;
        tdb.nodes[n].kind = formats::TrackNodeKind::vector;
    }
    const auto item = [&](const std::uint32_t node, const float metres, const float x, const float y, const float z) {
        formats::TrackItem made;
        made.id = static_cast<std::uint32_t>(tdb.items.size());
        made.kind = formats::TrackItemKind::level_crossing;
        made.distance = metres;
        made.has_position = true;
        made.x = x;
        made.y = y;
        made.z = z;
        tdb.items.push_back(made);
        tdb.nodes[node].items.push_back(made.id);
        return made.id;
    };
    std::vector<formats::WorldObjectPlacement> objects;
    const auto object = [&](const char* shape, std::vector<std::uint32_t> items, const formats::WorldObjectKind kind = formats::WorldObjectKind::level_crossing) {
        formats::WorldObjectPlacement made;
        made.kind = kind;
        made.shape_file = shape;
        made.rail_items = std::move(items);
        objects.push_back(std::move(made));
    };
    object("cross.s", {item(1, 100.0f, 0, 0, 0), item(2, 200.0f, 5, 0, 0)});  // a road's one side,
    object("cross.s", {item(1, 103.0f, 0, 0, 3), item(2, 203.0f, 5, 0, 3)});  // and its other
    object("rm_vorota1.s", {item(3, 50.0f, 8, 0, 0)});                       // gates beside it
    object("cross.s", {item(3, 100.0f, 0, 6, 0)});                           // a crossing on the bridge over it
    object("cross.s", {item(3, 500.0f, 0, 0, 400)});                         // another, away
    object("cross.s", {99});                                                 // an item the database has not
    object("house.s", {0}, formats::WorldObjectKind::static_object);
    const auto crossings = sg::route_crossings(tdb, objects);
    check(crossings.size() == 3, "three crossings of the objects (" + std::to_string(crossings.size()) + ")");
    if (crossings.size() == 3) {
        const auto& p = crossings[0].places;
        check(p.size() == 2 && p[0].tdb == 1 && p[0].metres == 101.5 && p[1].tdb == 2 && p[1].metres == 201.5, "the two sides of a road are one, with a place on each track");
        check(crossings[1].places.size() == 1 && crossings[1].places[0].metres == 100.0 && crossings[2].places[0].metres == 500.0, "the one on the bridge and the one away are their own");
        using Objects = std::vector<std::size_t>;
        check(crossings[0].objects == Objects{0, 1} && crossings[1].objects == Objects{3} && crossings[2].objects == Objects{4}, "each knows the objects that make it");
    }

    // On a diagram: tracks on rows 3, 2, 1 and 0, a shunting signal at (6, 2), a joint at (3, 1).
    diagram::BuildResult built;
    const auto draw_piece = [&](const diagram::Point a, const diagram::Point b, const std::uint32_t node, const double from, const double to) {
        diagram::TrackPiece t;
        t.a = a;
        t.b = b;
        built.layout.tracks.push_back(t);
        auto& s = built.source.pieces.emplace_back();
        s.edge = node;
        s.tdb = node;
        s.from = from;
        s.to = to;
    };
    draw_piece({0, 2}, {20, 2}, 1, 0.0, 1000.0);
    draw_piece({0, 1}, {20, 1}, 2, 1000.0, 0.0); // the node runs the other way
    draw_piece({10, 0}, {30, 0}, 3, 0.0, 1000.0);
    draw_piece({30, 0}, {31, 1}, 4, 0.0, 100.0); // on the slant
    draw_piece({0, 3}, {10, 3}, 5, 0.0, 100.0);  // a corner: one place on the track between the two
    draw_piece({10, 3}, {12, 5}, 5, 0.0, 100.0);
    auto shown = built.layout;
    shown.xscale = 1.5;
    shown.yscale = 2.2;
    shown.unit = 20.0;
    diagram::SignalGlyph m1;
    m1.name = "М1";
    m1.at = {6, 2};
    m1.dir = -1; // its head to the left of it, over the line
    m1.kind = diagram::SignalKind::shunt;
    m1.lenses = "БС";
    shown.signals.push_back(m1);
    shown.joints.push_back({3, 1});
    std::vector<sg::RouteCrossing> wanted(3);
    wanted[0].places = {{1, 250.0}, {2, 600.0}, {3, 900.0}, {4, 50.0}, {99, 10.0}};
    wanted[1].places = {{5, 30.0}};
    wanted[2].places = {{98, 10.0}}; // another station's
    const auto signs = sg::crossing_signs(built, shown, wanted);
    check(signs.size() == 2, "a crossing with no track here has no sign (" + std::to_string(signs.size()) + ")");
    if (signs.size() != 2) return;
    check(signs[0].id == 0 && signs[1].id == 1, "a sign has its crossing's number");
    const auto& at = signs[0].at;
    std::string where;
    for (const auto& p : at) where += " " + std::to_string(p.x) + "," + std::to_string(p.y);
    check(at.size() == 4 && at[0].y == 2.0 && at[1].y == 1.0 && at[2].y == 0.5 && at[3].y == 0.0, "a place on each of its tracks, from the top down:" + where);
    if (at.size() == 4) {
        // Its places are at 5 and 8 on these two tracks; М1 ends the one's stretch, the joint begins the other's.
        check(at[0].x == at[1].x, "on two tracks a row apart the road takes one column:" + where);
        check(at[0].x > 3.3 && at[0].x < 5.1, "past the joint and clear of М1's lamps:" + where);
        check(std::abs(at[2].x - 30.5) < 1e-6, "on a slant it stands where the track has it:" + where);
        check(std::abs(at[3].x - 29.65) < 1e-6 && diagram::LevelCrossing::goes_on(at[2], at[3]), "a track whose stretch has no column in common leans to the next one's:" + where);
        check(!diagram::LevelCrossing::goes_on(at[1], at[2]), "far along the diagram the road is another piece:" + where);
    }
    check(signs[1].at.size() == 1 && std::abs(signs[1].at[0].x - 3.849) < 0.01 && signs[1].at[0].y == 3.0, "a piece with a corner is one stretch of the track");

    // One straight road over tracks with a column in common past the joints, however far apart, over a slant
    // too; a signal between its places is never passed.
    diagram::BuildResult wide;
    std::swap(built, wide);
    draw_piece({0, 9}, {4, 9}, 1, 0.0, 400.0);
    draw_piece({4, 9}, {10, 9}, 1, 400.0, 1000.0); // the other side of a joint at 4
    draw_piece({0, 0}, {10, 0}, 2, 0.0, 1000.0);
    draw_piece({3, 3}, {9, 6}, 3, 0.0, 100.0);
    std::swap(built, wide);
    auto drawn = wide.layout;
    drawn.xscale = 1.5;
    drawn.yscale = 2.2;
    drawn.unit = 20.0;
    drawn.joints = {{4, 9}, {5, 0}};
    std::vector<sg::RouteCrossing> road(1);
    road[0].places = {{1, 300.0}, {2, 600.0}, {3, 50.0}};
    auto one = sg::crossing_signs(wide, drawn, road);
    check(one.size() == 1 && one[0].at.size() == 3, "a road over three tracks");
    if (one.size() == 1 && one[0].at.size() == 3) {
        const auto& p = one[0].at;
        check(std::abs(p[0].x - p[1].x) < 1e-9 && std::abs(p[1].x - p[2].x) < 1e-9, "one straight line, the joints passed");
        check(p[0].y == 9.0 && p[2].y == 0.0 && std::abs(p[1].y - (3.0 + (p[1].x - 3.0) / 2.0)) < 1e-9, "on the slant it lies on the track's line there");
    }
    diagram::SignalGlyph between = m1;
    between.at = {4.5, 9};
    drawn.signals.push_back(between);
    between.name = "М2";
    between.at = {5.2, 0};
    between.dir = 1;
    drawn.signals.push_back(between);
    one = sg::crossing_signs(wide, drawn, road);
    check(one.size() == 1 && one[0].at.size() == 3 && one[0].at.front().x < 4.5 && one[0].at.back().x > 5.2, "each place stays on its side of a signal");
}

// Whether a crossing is closed, for the consoles (signalling/crossing_watch.hpp, 2026-12-28): the game's rule
// for trains told by their places.
void test_crossing_watch() {
    const std::vector<double> metres{1000.0, 1006.0, 4500.0}; // a crossing of two objects, and one far away
    std::string sections, refs, items;
    for (int i = 0; i < 10; ++i) sections += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(i * 500) + " 0 0 0 ";
    for (std::size_t i = 0; i < metres.size(); ++i) {
        const auto id = std::to_string(i), at = std::to_string(metres[i]);
        refs += "TrItemRef ( " + id + " ) ";
        items += "LevelCrItem ( TrItemId ( " + id + " ) TrItemSData ( " + at + " 00000002 ) TrItemRData ( 0 0 " + at + " 0 0 ) )\n";
    }
    auto tdb = formats::parse_track_database("SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
                                             "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 10 " + sections + ") TrItemRefs ( 3 " + refs + ") ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
                                             "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
                                             "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
                                             ") TrItemTable ( 3\n" + items + ") )\n");
    auto library = formats::parse_track_sections("SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n");
    check(tdb.ok() && library.ok(), "the crossings' track reads");
    if (!tdb.ok() || !library.ok()) return;
    const simulation::TrackNetwork network(std::move(tdb), std::move(library));
    std::vector<formats::WorldObjectPlacement> world(3);
    for (std::uint32_t i = 0; i < 3; ++i) {
        world[i].kind = formats::WorldObjectKind::level_crossing;
        world[i].uid = 42; // of three tiles: the same number
        world[i].shape_file = "cross.s";
        world[i].rail_items = {i};
    }
    const auto crossings = sg::route_crossings(network.database(), world);
    check(crossings.size() == 2 && crossings[0].objects.size() == 2, "a crossing of two objects and another");
    if (crossings.size() != 2) return;

    using State = diagram::CrossingState;
    using States = diagram::CrossingStates;
    using End = simulation::CrossingTrain::End;
    const auto train = [](const double front, const double length, const float speed) {
        return simulation::CrossingTrain{.id = 7, .speed = speed, .length = length, .front = End{1, front, true}, .rear = End{1, front - length, true}};
    };
    sg::CrossingWatch watch(network, crossings, world, 25.0f);
    const auto step = [&](sg::CrossingWatch& w, const simulation::CrossingTrain& t, const int seconds) {
        for (int i = 0; i < seconds; ++i) w.step(std::span(&t, 1), 1.0);
        return w.states();
    };
    check(watch.states().empty(), "no train: all open");
    check(step(watch, train(500.0, 100.0, 10.0f), 1) == States{{0, State::closing}}, "a train nears it: closing, the far one open");
    check(step(watch, train(600.0, 100.0, 10.0f), 14) == States{{0, State::closed}}, "then closed");
    check(step(watch, train(1003.0, 100.0, 10.0f), 1) == States{{0, State::closed}}, "the train on it: closed");
    check(step(watch, train(1200.0, 100.0, 10.0f), 7) == States{{0, State::closed}}, "past it, the release delay runs");
    check(step(watch, train(1300.0, 100.0, 10.0f), 2).empty(), "open again");
    // Standing on the first object alone, none of its number taken by another tile's.
    sg::CrossingWatch standing(network, crossings, world, 25.0f);
    check(step(standing, train(1002.0, 12.0, 0.0f), 1) == States{{0, State::closed}}, "a train standing on one side of the road");

}

// ---------------------------------------------------------------- with the game's files

struct Loaded {
    std::shared_ptr<const sg::RouteLine> line;
    std::shared_ptr<const simulation::TrackNetwork> network;
    float route_limit = 0.0f; // the route's own speed limit, m/s
    double load_ms = 0.0;
    std::string error;
};

Loaded load(const std::filesystem::path& root, const std::string& route_name, const sg::RouteBuildOptions& options = {}) {
    Loaded out;
    const auto t0 = std::chrono::steady_clock::now();
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/" + route_name);
    std::string error;
    auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    if (!network) {
        out.error = "the route's track does not load: " + error;
        return out;
    }
    const auto database = formats::load_route_database(vfs, *route);
    const auto wire = simulation::Electrification::load(vfs, *route, *network);
    const auto lamps = formats::load_signal_config(vfs, *route); // as the server and the console: lenses, blocks' ends
    const auto crossings = assets::level_crossing_objects(vfs, *route, network->database());
    // openRTS's own corrections of the route, as its pack beside the programs has them.
    sg::RouteCorrections corrections;
    if (std::ifstream file(core::utf8_path(std::string(OPENRTS_SOURCE_DIR) + "/packs/signalling/" + route_name + ".json5"), std::ios::binary); file) {
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::string wrong;
        if (auto read = sg::parse_route_corrections(text, &wrong)) corrections = std::move(*read);
        check(wrong.empty(), route_name + ": its corrections read: " + wrong);
    }
    out.load_ms = since(t0);
    auto built = sg::build_route_line(*network, database, {}, options, lamps.ok() ? &lamps : nullptr, wire.get(), &crossings, 0.0f, corrections);
    if (!built.ok()) {
        out.error = built.error;
        return out;
    }
    out.line = std::move(built.line);
    for (const auto& note : out.line->correction_notes) check(false, route_name + ": " + note);
    if (const auto definition = formats::load_route_definition(vfs, *route); definition.ok()) out.route_limit = definition.speed_limit;
    out.network = std::move(network);
    return out;
}

// The trainer on the real route (openrts-arm «Файл» → «Маршрут RTS…»): the line the consoles take, run
// by the trainer's own simulator in place of a server. The automation keeps the stations nobody
// holds, the person's station takes his routes, the trainer's trains come from the line's ends and
// run by the signals.
void trainer_on_route(const std::shared_ptr<const sg::sim::Line>& console) {
    namespace sim = sg::sim;
    // As the program hands it to the trainer: its own line, not a server's.
    auto own = std::make_shared<sim::Line>(*console);
    own->route.clear();
    own->scenario = {};
    const std::shared_ptr<const sim::Line> line = own;
    const auto& in = *line->infra;
    sim::Simulator simulator(line, line->scenario);
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 600; ++i) simulator.step();
    const double idle_ms = since(t0);
    const std::size_t automatic = simulator.world().state().routes.size();
    check(automatic > 0, "the trainer's automation sets the through routes of the stations nobody holds");
    const std::string at = "Титаровка";
    const auto station = in.station(at);
    check(station != sg::StationId::none, "the route has Титаровка");
    if (station == sg::StationId::none) return;
    sim::SimAction hold;
    hold.kind = sim::SimAction::Kind::set_control;
    hold.object = at;
    hold.control = sg::Control::dsp;
    hold.user = sim::player_user;
    simulator.act(hold);
    simulator.step();
    const auto& taken = simulator.world().state().stations[ix(station)];
    check(taken.control == sg::Control::dsp && taken.user == sim::player_user, "the person holds Титаровка");
    // The person's own route there: a shunting route from the first shunting signal that has one, by hand.
    const sg::Actor dsp{sim::player_user, 1, sg::Role::dsp};
    std::string asked;
    std::uint64_t command = 0;
    for (const auto rid : in.at(station).routes) {
        const auto& r = in.at(rid);
        if (r.kind != sg::RouteKind::shunting || r.beyond_entry || r.destination == sg::SectionId::none) continue;
        if (!simulator.world().preview(sg::SetRoute{r.start, sg::RouteEnd{sg::SignalId::none, r.destination}, sg::RouteKind::shunting, false, false}).reasons.empty())
            continue;
        asked = r.name;
        command = simulator.submit(dsp, sg::SetRoute{r.start, sg::RouteEnd{sg::SignalId::none, r.destination}, sg::RouteKind::shunting, false, false}, {}, 0);
        break;
    }
    check(command != 0, "Титаровка has a shunting route that can be set");
    bool done = false;
    for (const auto& reply : simulator.step().world.replies) done = done || (reply.command == command && reply.outcome == sg::Outcome::done);
    check(done, "the person's route " + asked + " is set by the trainer's interlocking");
    // A train from each end of the line.
    for (const int dir : {+1, -1}) {
        sim::SimAction add;
        add.kind = sim::SimAction::Kind::add_train;
        add.train.number = dir > 0 ? "2001" : "2002";
        add.train.kind = 1;
        add.train.dir = static_cast<std::int8_t>(dir);
        add.train.length_m = 600;
        add.train.speed_kmh = 70;
        simulator.act(add);
    }
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 6000; ++i) simulator.step();
    const double busy_ms = since(t0);
    std::string where;
    std::size_t entered = 0;
    for (const auto& t : simulator.trains()) {
        const auto& sec = in.at(in.edges[t.edges.front()].section);
        where += " " + t.number + " in " + sec.key;
        // Ten minutes on: off the line's first block section, on the line.
        entered += sec.station != sg::StationId::none || sec.kind == sg::SectionKind::block ? 1 : 0;
    }
    check(simulator.trains().size() == 2 && entered == 2, "the trainer's trains come from both ends of the line and run on it:" + where);
    std::printf("  the trainer on the route: %zu routes set by its automation; 600 idle ticks in %.0f ms, 6000 with two trains in %.0f ms; after ten "
                "minutes:%s\n",
                automatic, idle_ms, busy_ms, where.c_str());
    check(busy_ms < 6000.0, "the trainer runs the route faster than its time (a tick is a tenth of a second)");
    // A shunting engine sent into Краснодар-1's dead end 57 (277 m) by a shunting route, as the
    // trainer's ДСП does (testers 2026-12-23): alone it stands on 57 only; with a freight train's
    // 400 m, as the new train's form gave every kind, its body lies back over switches 7 and 9.
    const auto k1 = in.station("Краснодар-1");
    sg::SectionId dead_end = sg::SectionId::none;
    if (k1 != sg::StationId::none)
        for (const auto s : in.at(k1).sections)
            if (in.at(s).name == "57П") dead_end = s;
    check(dead_end != sg::SectionId::none, "Краснодар-1 has its track 57");
    if (dead_end == sg::SectionId::none) return;
    const auto occupied_with = [&](const int length_m) {
        sim::Simulator one(line, line->scenario);
        sim::SimAction take = hold;
        take.object = "Краснодар-1";
        one.act(take);
        one.step();
        const sg::Actor me{sim::player_user, 1, sg::Role::dsp};
        for (const auto rid : in.at(k1).routes) {
            const auto& r = in.at(rid);
            if (r.kind != sg::RouteKind::shunting || r.destination != dead_end || r.start == sg::SignalId::none) continue;
            const auto& from = in.at(r.start);
            if (from.behind == sg::SectionId::none) continue;
            sim::SimAction add;
            add.kind = sim::SimAction::Kind::add_train;
            add.train.number = "7014";
            add.train.kind = 3;
            add.train.dir = from.dir;
            add.train.length_m = length_m;
            add.train.speed_kmh = 40;
            add.train.where = in.at(from.behind).key;
            one.act(add);
            one.step();
            const sg::SetRoute set{r.start, sg::RouteEnd{sg::SignalId::none, r.destination}, sg::RouteKind::shunting, false, false};
            if (!one.world().preview(set).reasons.empty()) continue;
            one.submit(me, set, {}, 0);
            for (int i = 0; i < 6000; ++i) one.step();
            std::string names = r.name + ":";
            for (const auto s : in.at(k1).sections)
                if (one.world().state().sections[ix(s)].occupancy != sg::Occupancy::free) names += " " + in.at(s).name;
            return names;
        }
        return std::string("no shunting route into 57 could be set");
    };
    const auto alone = occupied_with(20), long_one = occupied_with(400);
    check(alone.find(" 57П") != std::string::npos && alone.find("7СП") == std::string::npos && alone.find("9СП") == std::string::npos,
          "a shunting engine alone sent into Краснодар-1's 57 stands on it only: " + alone);
    check(long_one.find(" 57П") != std::string::npos && long_one.find(" 7СП") != std::string::npos && long_one.find(" 9СП") != std::string::npos,
          "400 m sent there lie back over switches 7 and 9: " + long_one);
    std::printf("  Краснодар-1's dead end 57: 20 m %s; 400 m %s\n", alone.c_str(), long_one.c_str());
}

struct Timing {
    double tick_idle_us = 0.0, tick_busy_us = 0.0;
    std::size_t snapshot_fresh = 0, snapshot_busy = 0, trains = 0;
    std::size_t routes_set = 0, routes_asked = 0;
    std::map<std::string, std::size_t> refusals;
};

// The World on the line: its tick with nothing on it, then with a train on every tenth
// track and a reception asked at every entry signal; the snapshot's size.
Timing time_world(const sg::RouteLine& line) {
    Timing timing;
    const auto& in = *line.infra;
    sg::World world(line.infra, sg::game_settings(), 1);
    for (std::size_t i = 0; i < in.stations.size(); ++i) world.set_control(static_cast<sg::StationId>(i), sg::Control::dsp, 1);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    timing.snapshot_fresh = sg::canonical_text(world.save()).size();
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 2000; ++i) world.tick(field, out);
    timing.tick_idle_us = since(t0) * 1000.0 / 2000.0;
    std::uint64_t train = 1;
    for (std::size_t si = 0; si < in.stations.size(); ++si) {
        const auto& tracks = in.stations[si].tracks;
        for (std::size_t k = 1; k < tracks.size(); k += 10) {
            sg::TrainExtent e;
            e.train = static_cast<sg::TrainId>(train);
            e.number = std::to_string(2000 + train * 2 - 1);
            e.kind = 1;
            e.dir = +1;
            e.standing = true;
            e.edges = in.at(tracks[k].section).edges;
            field.extents.push_back(std::move(e));
            ++train;
        }
    }
    timing.trains = field.extents.size();
    world.tick(field, out);
    std::uint64_t command_id = 1;
    for (std::size_t si = 0; si < in.stations.size(); ++si)
        for (const auto id : in.stations[si].signals) {
            if (in.at(id).kind != sg::SignalKind::entry) continue;
            for (const auto rid : in.routes_from(id)) {
                const auto& r = in.at(rid);
                if (r.cls != sg::RouteClass::reception) continue;
                sg::Command c;
                c.id = command_id++;
                c.actor = sg::Actor{1, 1, sg::Role::dsp};
                c.body = sg::SetRoute{id, sg::RouteEnd{sg::SignalId::none, r.destination}, sg::RouteKind::train, false, false};
                world.submit(c);
                ++timing.routes_asked;
                break;
            }
        }
    world.tick(field, out);
    for (const auto& reply : out.replies) {
        if (reply.outcome == sg::Outcome::done) ++timing.routes_set;
        else ++timing.refusals[sg::describe(reply.reasons, in, &world.state())];
    }
    for (int i = 0; i < 100; ++i) world.tick(field, out);
    timing.snapshot_busy = sg::canonical_text(world.save()).size();
    t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 2000; ++i) world.tick(field, out);
    timing.tick_busy_us = since(t0) * 1000.0 / 2000.0;
    return timing;
}

void print_station(const sg::RouteLine& line, const std::string& name) {
    const auto& in = *line.infra;
    const auto id = in.station(name);
    if (id == sg::StationId::none) {
        std::printf("no station %s\n", name.c_str());
        return;
    }
    const auto& st = in.at(id);
    std::printf("\n%s: sections\n", st.name.c_str());
    for (const auto sid : st.sections) {
        const auto& s = in.at(sid);
        std::int64_t mm = 0;
        for (const auto e : s.edges) mm += in.edges[e].length_mm;
        std::string switches;
        for (const auto w : s.switches) switches += " " + in.at(w).number;
        std::printf("  %-14s %-6s %7.1f m  %zu edges%s%s%s%s\n", s.name.c_str(),
                    s.kind == sg::SectionKind::track ? "track" : s.kind == sg::SectionKind::block ? "block" : "switch", static_cast<double>(mm) / 1000.0,
                    s.edges.size(), s.track.empty() ? "" : "  track ", s.track.c_str(), switches.empty() ? "" : "  switches", switches.c_str());
    }
    std::printf("%s: signals\n", st.name.c_str());
    static const char* const kinds[] = {"entry", "exit", "block", "shunt", "route"};
    for (const auto gid : st.signals) {
        const auto& g = in.at(gid);
        std::printf("  %-10s %-5s %-4s%s  behind %s, ahead %s; routes %zu\n", g.name.c_str(), kinds[static_cast<int>(g.kind)], g.dir > 0 ? "odd" : "even",
                    g.wrong_track ? " wrong-track" : "", g.behind == sg::SectionId::none ? "-" : in.at(g.behind).name.c_str(),
                    g.ahead == sg::SectionId::none ? "-" : in.at(g.ahead).name.c_str(), in.routes_from(gid).size());
    }
    std::printf("%s: routes\n", st.name.c_str());
    for (const auto rid : st.routes) {
        const auto& r = in.at(rid);
        std::int64_t mm = 0;
        for (const auto e : r.path) mm += in.edges[e].length_mm;
        std::size_t minus = 0;
        for (const auto& w : r.switches)
            if (w.minus && !w.flank) ++minus;
        std::printf("  %-44s %-9s %6.0f m, %2zu sections, %2zu switches (%zu on the minus)\n", r.key.c_str(),
                    r.cls == sg::RouteClass::reception ? "reception" : r.cls == sg::RouteClass::departure ? "departure" : "shunting",
                    static_cast<double>(mm) / 1000.0, r.sections.size(), r.switches.size(), minus);
    }
}

void print_report(const Loaded& loaded, const std::string& route_name) {
    const auto& line = *loaded.line;
    const auto& in = *line.infra;
    const auto& r = line.report;
    std::printf("%s: loaded in %.0f ms; derived in %.0f ms, diagrams in %.0f ms, the infrastructure and its routes in %.0f ms\n", route_name.c_str(),
                loaded.load_ms, line.derive_ms, line.diagrams_ms, line.build_ms);
    std::printf("  %.1f km of track; nodes %zu, edges %zu, sections %zu (tracks %zu, switches' %zu, with no switch %zu, blocks %zu), switches %zu, signals %zu, routes %zu\n",
                r.total_km, r.nodes, r.edges, r.sections, r.track_sections, r.switch_sections, r.plain_sections, r.block_sections, r.switches, r.signals, r.routes);
    std::printf("  stations %zu (left out %zu), stretches %zu with %zu tracks; crossovers %zu; hash %s\n", r.stations, r.stations_empty, r.stretches,
                r.stretch_tracks, r.search.pairs, in.hash.c_str());
    std::printf("  signals: taken %zu, no name %zu, no function %zu, repeaters %zu, doubled %zu, renamed %zu, made (ALS borders) %zu, off every station %zu\n",
                r.signals_named, r.signals_unnamed, r.signals_other, r.signals_repeaters, r.signals_doubled, r.renamed_signals, r.signals_made,
                r.signals_off_station);
    std::printf("  direction classes %zu, twists %zu (moved by names %zu), bad junctions %zu, slot errors %zu; switches off every area %zu, with no number %zu\n",
                r.orientation_classes, r.twists, r.twists_by_names, r.bad_junctions, r.slot_errors, r.switches_off_station, r.switches_unnumbered);
    std::printf("  borders with no entry signal %zu, stations joined with no stretch %zu, areas cut at an entry signal %zu; renames applied %zu, lost %zu\n",
                r.borders_unsignalled, r.borders_joined, r.areas_trimmed, r.renames_applied, r.renames_lost);
    std::printf("  diamond crossings %zu, left out (off the graph) %zu\n", r.diamonds, r.diamonds_left_out);
    std::printf("\n  %-28s %4s %4s %4s %4s %5s %5s %5s %5s %5s  %s\n", "station", "sw", "sig", "sect", "trk", "rec", "dep", "shunt", "var", "cut",
                "most ways between two ends; walks cut");
    std::size_t total = 0;
    for (std::size_t i = 0; i < in.stations.size(); ++i) {
        const auto& st = in.stations[i];
        const auto& c = r.search.stations[i];
        total += st.routes.size();
        std::printf("  %-28s %4zu %4zu %4zu %4zu %5zu %5zu %5zu %5zu %5zu  %zu (%s); %zu\n", st.name.c_str(), st.switches.size(), st.signals.size(),
                    st.sections.size(), st.tracks.size(), c.receptions, c.departures, c.shunting, c.variants, c.variants_dropped, c.most_ways,
                    c.most_ways_route.c_str(), c.walks_dropped);
    }
    std::printf("  total routes %zu\n", total);
    std::printf("\n  stretches:\n");
    for (const auto& st : in.stretches) {
        std::printf("  %-56s", st.name.c_str());
        for (const auto& tr : st.tracks) {
            std::int64_t mm = 0;
            for (const auto s : tr.sections)
                for (const auto e : in.at(s).edges) mm += in.edges[e].length_mm;
            std::printf(" [%s %s %zu blocks %.1f km]", tr.name.c_str(), tr.normal_dir > 0 ? "odd" : "even", tr.sections.size(), static_cast<double>(mm) / 1e6);
        }
        std::printf("\n");
    }
    // What the aspects' rules (rules 7, РУ-56-2018) meet on this route: the exit signals of main tracks
    // (two yellows over a switch's minus) and of side tracks (one light), the departures onto the wrong
    // track with no masts that way (the lunar white) and with them (the ordinary aspects), the entry
    // signals with a block signal before them (the yellow flashing before two yellows).
    std::printf("\n  aspects: %-20s %5s %5s %6s %6s %6s %6s %6s\n", "station", "main", "side", "dep", "wrong", "white", "masts", "pre");
    for (const auto& st : in.stations) {
        std::size_t main_exits = 0, side_exits = 0, departures = 0, wrong = 0, white = 0, masts = 0, pre = 0;
        bool roman = false;
        for (const auto& tr : st.tracks) roman = roman || tr.number.find_first_of("IVX") == 0;
        std::set<sg::SignalId> starts;
        for (const auto id : st.routes) {
            const auto& route = in.at(id);
            if (route.kind != sg::RouteKind::train || route.cls != sg::RouteClass::departure) continue;
            ++departures;
            if (starts.insert(route.start).second) {
                const auto behind = in.at(route.start).behind;
                const bool side = behind != sg::SectionId::none && !in.at(behind).track.empty() && in.at(behind).track.find_first_of("IVX") != 0;
                ++(side ? side_exits : main_exits);
            }
            if (!route.wrong_track || route.stretch == sg::StretchId::none || in.at(route.stretch).tracks.size() < 2) continue;
            ++wrong;
            bool mast = false;
            for (const auto g : in.at(route.stretch).tracks[route.stretch_track].signals)
                mast = mast || (in.at(g).kind == sg::SignalKind::block && in.at(g).dir == route.end_dir() && !in.at(g).als_only);
            ++(mast ? masts : white);
        }
        for (const auto id : st.signals) {
            if (in.at(id).kind != sg::SignalKind::entry) continue;
            for (const auto& g : in.signals)
                if (g.kind == sg::SignalKind::block && !g.als_only && g.next == id) {
                    ++pre;
                    break;
                }
        }
        std::printf("           %-20s %5zu %5zu %6zu %6zu %6zu %6zu %6zu%s\n", st.name.c_str(), main_exits, side_exits, departures, wrong, white, masts, pre,
                    roman ? "" : "  no main track by its number: every exit signal is a side track's");
    }
    std::printf("\n  receptions with three yellows (rules 18): %zu\n", in.three_yellows.size());
    for (const auto& d : in.three_yellows) std::printf("    %s → %s\n", in.at(d.signal).key.c_str(), in.at(d.part).name.c_str());
    const auto timing = time_world(line);
    std::printf("\n  World: a tick %.1f us idle, %.1f us with %zu trains and %zu routes set (of %zu asked)\n", timing.tick_idle_us, timing.tick_busy_us,
                timing.trains, timing.routes_set, timing.routes_asked);
    for (const auto& [why, count] : timing.refusals) std::printf("    refused %zu: %s\n", count, why.c_str());
    std::printf("  snapshot: %zu bytes fresh, %zu bytes with them\n", timing.snapshot_fresh, timing.snapshot_busy);
    const auto shut = sides_without_routes(in);
    std::printf("  switches' sides no route passes: %zu:", shut.size());
    for (const auto& side : shut) std::printf(" %s;", side.c_str());
    std::printf("\n");
    for (const auto& n : r.notes) std::printf("  note: %s\n", n.c_str());
}

// The route's speeds, grades and timetable in the trainer (docs/timetables.md, "The trainer"): the
// limits from the speed posts and the grades from the track's heights, the running times counted from
// them, a timetable made from those, and its trains run as trains by the trainer's simulator.
void timetable_on_route(const Loaded& loaded, const std::shared_ptr<const sg::sim::Line>& console, const bool print) {
    namespace sim = sg::sim;
    namespace tt = openrts::timetables;
    sg::RouteProfileReport report;
    auto profile = std::make_shared<sg::LineProfile>(sg::route_profile(*loaded.network, *loaded.line, loaded.route_limit, &report));
    const auto& in = *console->infra;
    check(profile->edges.size() == in.edges.size() && !profile->hash.empty(), "the route's profile has every edge of the graph");
    check(report.posts > 100, "Kuban has its speed posts (" + std::to_string(report.posts) + ")");
    check(report.edges_unbound * 50 < report.edges, "nearly every edge has its place on the route's track (" + std::to_string(report.edges_unbound) + " have none)");
    check(report.most_kmh >= 80 && report.most_kmh <= 200 && report.least_kmh >= 5, "the limits are a railway's: from " + std::to_string(report.least_kmh) +
                                                                                              " to " + std::to_string(report.most_kmh) + " km/h");
    check(report.no_height * 50 < report.edges, "nearly every edge has heights (" + std::to_string(report.no_height) + " have none)");
    check(report.ms < 3000.0, "the profile is read in under 3 s (" + std::to_string(report.ms) + " ms)");
    {
        sg::RouteProfileReport again;
        const auto twice = sg::route_profile(*loaded.network, *loaded.line, loaded.route_limit, &again);
        check(twice.hash == profile->hash, "the profile reads to the same hash each time");
    }
    std::printf("  speeds and grades: %zu posts, the route's limit %d km/h, %zu limit steps from %d to %d km/h, %zu edges unlimited some way, %zu side-track "
                "edges at 40; %zu grade steps, the steepest %.1f per mille, %zu cut at 40, %zu edges without heights, %zu unbound; %.0f ms\n",
                report.posts, report.route_limit_kmh, report.limit_steps, report.least_kmh, report.most_kmh, report.edges_unlimited, report.side_capped,
                report.grade_steps, report.steepest, report.steep, report.no_height, report.edges_unbound, report.ms);

    auto own = std::make_shared<sim::Line>(*console);
    own->route.clear();
    own->scenario = {};
    own->profile = profile;
    for (std::size_t i = 0; i < loaded.line->stations.stations.size() && i < loaded.line->binding.stations.size(); ++i) {
        const auto id = loaded.line->binding.stations[i];
        if (id == sg::StationId::none) continue;
        for (const auto& track : loaded.line->stations.stations[i].tracks)
            if (track.platform) own->stations[ix(id)].platforms.push_back(track.number);
    }
    std::vector<sim::DataIssue> issues;
    auto t0 = std::chrono::steady_clock::now();
    const auto model = sim::line_model(*own, &issues);
    const double model_ms = since(t0);
    own->running = sim::running_of(*own, model);
    check(model.stations.size() == in.stations.size() && model.stretches.size() + 1 == model.stations.size(), "the timetables' line has Kuban's stations and the stretches between");
    std::size_t with_norms = 0;
    for (std::size_t i = 0; i < model.stretches.size(); ++i) {
        const auto& s = model.stretches[i];
        const double km = std::abs(static_cast<double>(model.stations[i + 1].at_mm - model.stations[i].at_mm)) / 1e6;
        const bool has = s.norms[1][0].run_s > 0 || s.norms[1][1].run_s > 0;
        with_norms += has ? 1 : 0;
        if (print)
            std::printf("    %-46s %5.1f km  passenger %4d/%4d s  freight %4d/%4d s (+%d start, +%d stop)  suburban %4d/%4d s\n",
                        (model.stations[i].name + " — " + model.stations[i + 1].name).c_str(), km, s.norms[0][0].run_s, s.norms[0][1].run_s, s.norms[1][0].run_s,
                        s.norms[1][1].run_s, s.norms[1][0].start_s, s.norms[1][0].stop_s, s.norms[2][0].run_s, s.norms[2][1].run_s);
        for (const int way : {0, 1}) {
            const auto run = s.norms[1][static_cast<std::size_t>(way)].run_s;
            if (run <= 0) continue;
            const double kmh = km / (run / 3600.0);
            check(kmh > 20.0 && kmh <= 85.0, model.stations[i].name + " — " + model.stations[i + 1].name + ": a freight train's running time gives " +
                                                 std::to_string(kmh) + " km/h");
        }
    }
    check(with_norms + 2 >= model.stretches.size(), "nearly every stretch has its running times (" + std::to_string(with_norms) + " of " +
                                                         std::to_string(model.stretches.size()) + ")");
    std::size_t serious = 0;
    for (const auto& issue : issues) serious += issue.serious ? 1 : 0;
    std::printf("  the timetables' line: %zu stations, %zu of %zu stretches with running times, counted in %.0f ms; the route's data: %zu remarks, %zu serious\n",
                model.stations.size(), with_norms, model.stretches.size(), model_ms, issues.size(), serious);
    if (print)
        for (const auto& issue : issues) std::printf("    [%s%s] %s\n", sim::area_word(issue.area), issue.serious ? ", !" : "", issue.text.c_str());

    // A timetable made from the running times, and its trains in the trainer.
    tt::GenerateOptions options;
    options.from_s = 8 * 3600;
    options.to_s = 10 * 3600;
    auto timetable = tt::generate(model, options);
    timetable.route = "Kuban_RTS";
    check(timetable.trains.size() >= 6, "a timetable is made for the route (" + std::to_string(timetable.trains.size()) + " trains)");
    std::size_t bad = 0;
    for (const auto& issue : tt::check(timetable, model.station_names()))
        if (issue.kind != tt::Issue::Kind::station_unserved) {
            if (bad++ == 0) check(false, "the made timetable is sound: " + issue.text);
        }
    const auto conflicts = tt::conflicts(timetable, model);
    std::size_t hard = 0;
    for (const auto& c : conflicts) hard += c.kind == tt::Conflict::Kind::opposing || c.kind == tt::Conflict::Kind::too_fast ? 1 : 0;
    if (print)
        for (const auto& c : conflicts) std::printf("    conflict: %s: %s\n", tt::conflict_word(c.kind), c.text.c_str());
    check(hard == 0, "the made timetable has no train faster than its running time and none against another (" + std::to_string(hard) + ")");
    std::vector<std::string> notes;
    const std::int64_t start_s = 8 * 3600 - 600;
    const auto plans = sim::plans_of(*own, model, timetable, start_s, &notes);
    check(plans.size() * 10 >= timetable.trains.size() * 9, "nearly every train of the timetable becomes a plan of the trainer (" + std::to_string(plans.size()) +
                                                                " of " + std::to_string(timetable.trains.size()) + ")");
    for (const auto& note : notes) std::printf("    not run: %s\n", note.c_str());

    sim::Scenario scenario;
    scenario.start_s = static_cast<std::uint32_t>(start_s);
    scenario.dynamics = true;
    scenario.profile = profile->hash;
    scenario.trains = plans;
    const std::shared_ptr<const sim::Line> line = own;
    sim::Simulator simulator(line, scenario);
    check(simulator.dynamics(), "the trainer runs the timetable's trains as trains");
    t0 = std::chrono::steady_clock::now();
    std::map<std::string, std::int32_t> fastest;
    std::map<std::string, std::int64_t> arrived; // number|station: the tick
    std::size_t over_limit = 0, seen = 0, departed_early = 0;
    std::string over;
    const int ticks = 3 * 60 * 60 * sg::ticks_per_second;
    for (int i = 0; i < ticks; ++i) {
        const auto& out = simulator.step();
        for (const auto& e : out.graph) {
            if (e.station == sg::StationId::none) continue;
            if (e.kind == sg::GraphEvent::Kind::arrived || e.kind == sg::GraphEvent::Kind::passed) arrived.try_emplace(e.number + "|" + in.at(e.station).name, e.tick);
            if (e.kind == sg::GraphEvent::Kind::departed) {
                // Not before its timetable's time.
                for (const auto& plan : plans)
                    if (plan.number == e.number)
                        for (const auto& stop : plan.stops)
                            if (stop.station == in.at(e.station).name && stop.depart_s > 0 && e.tick < static_cast<sg::Tick>(stop.depart_s) * sg::ticks_per_second) ++departed_early;
            }
        }
        if (i % 10 != 0) continue;
        for (const auto& t : simulator.trains()) {
            if (!t.loco) continue;
            ++seen;
            fastest[t.number] = std::max(fastest[t.number], t.speed_mm_s);
            const auto under = simulator.under(t);
            if (under.limit_mm_s > 0 && t.speed_mm_s > under.limit_mm_s + 300) {
                if (over_limit++ < 12 && print)
                    std::printf("    over: tick %d %s at %d mm/s under %d in %s head %d edges %zu\n", i, t.number.c_str(), t.speed_mm_s, under.limit_mm_s,
                                in.at(in.edges[t.edges.front()].section).key.c_str(), t.head_mm, t.edges.size());
                if (over.empty()) over = t.number + " at " + std::to_string(t.speed_mm_s) + " mm/s under " + std::to_string(under.limit_mm_s);
            }
        }
    }
    const double run_ms = since(t0);
    if (print) {
        for (const auto& plan : plans) {
            std::printf("    plan %s kind %d dir %+d at %u s where «%s» length %d m:", plan.number.c_str(), plan.kind, plan.dir, plan.at_s, plan.where.c_str(), plan.length_m);
            for (const auto& stop : plan.stops)
                std::printf(" %s[%s%d..%d dwell %u%s]", stop.station.c_str(), stop.pass ? "pass " : "", stop.arrive_s, stop.depart_s, stop.dwell_s, stop.end ? " end" : "");
            std::printf("\n");
        }
        for (const auto& t : simulator.trains())
            std::printf("    at the end: %s in %s at %d mm/s%s%s%s\n", t.number.c_str(), in.at(in.edges[t.edges.front()].section).key.c_str(), t.speed_mm_s,
                        t.held ? " held" : "", t.dwelling ? " dwelling" : "", t.stood ? " stood" : "");
        for (const auto& [key, tick] : arrived) std::printf("    %s at %lld s\n", key.c_str(), static_cast<long long>(tick / sg::ticks_per_second));
        // Why a train that stands does not go: the departures from the signal before it.
        for (const auto& t : simulator.trains()) {
            if (t.speed_mm_s != 0 || t.dwelling) continue;
            const auto sig = in.signal_at(in.far_node(t.edges.front(), t.dir), t.dir);
            if (sig == sg::SignalId::none) {
                std::printf("    %s: no signal before it\n", t.number.c_str());
                continue;
            }
            std::printf("    %s stands before %s (kind %d, aspect %d, lenses %s, wrong %d, ahead %s, behind %s, head %d of %d, edges %zu):\n", t.number.c_str(),
                        in.at(sig).name.c_str(), static_cast<int>(in.at(sig).kind), static_cast<int>(simulator.world().state().signals[ix(sig)].shown),
                        in.at(sig).lenses.c_str(), in.at(sig).wrong_track ? 1 : 0, in.at(sig).ahead == sg::SectionId::none ? "-" : in.at(in.at(sig).ahead).key.c_str(),
                        in.at(sig).behind == sg::SectionId::none ? "-" : in.at(in.at(sig).behind).key.c_str(), t.head_mm, in.edges[t.edges.front()].length_mm,
                        t.edges.size());
            for (const auto& r : in.routes)
                if (r.kind == sg::RouteKind::train && r.next_signal == sig) std::printf("      comes by %s\n", r.key.c_str());
            for (const auto& r : in.routes) {
                if (r.start != sig || r.kind != sg::RouteKind::train) continue;
                sg::SetRoute request;
                request.start = r.start;
                request.kind = r.kind;
                request.end.section = r.cls == sg::RouteClass::departure ? r.beyond : r.destination;
                const auto preview = simulator.world().preview(request);
                std::printf("      %s%s%s: %s\n", r.name.c_str(), r.wrong_track ? " (wrong track)" : "", r.diverging ? " (diverging)" : "",
                            sg::describe(preview.reasons, in, &simulator.world().state()).c_str());
            }
        }
    }
    check(over_limit == 0, "no train runs over the limit in force over its length: " + over);
    check(departed_early == 0, "no train leaves a stop before its timetable's time (" + std::to_string(departed_early) + ")");
    check(seen > 0 && !fastest.empty(), "the timetable's trains run on the route");
    // How they kept the timetable: the first hour's arrivals against the plan.
    std::size_t compared = 0, late3 = 0, early = 0;
    std::int64_t worst = 0;
    std::string worst_at;
    for (const auto& plan : plans)
        for (const auto& stop : plan.stops) {
            const auto at = arrived.find(plan.number + "|" + stop.station);
            const std::int32_t planned = stop.pass ? stop.depart_s : stop.arrive_s;
            if (at == arrived.end() || planned < 0) continue;
            const std::int64_t late = static_cast<std::int64_t>(at->second / sg::ticks_per_second) - planned;
            ++compared;
            late3 += late > 180 ? 1 : 0;
            early += late < -180 ? 1 : 0;
            if (std::abs(late) > std::abs(worst)) {
                worst = late;
                worst_at = plan.number + " at " + stop.station;
            }
        }
    std::string top;
    for (const auto& [number, v] : fastest) top += " " + number + ":" + std::to_string(v * 9 / 2500);
    std::printf("  the timetable in the trainer: %zu trains made, %zu plans; three hours (%d ticks) in %.0f ms; %zu arrivals and passes compared with the plan: "
                "%zu over 3 min late, %zu over 3 min early, the worst %+lld s (%s); the greatest speeds, km/h:%s\n",
                timetable.trains.size(), plans.size(), ticks, run_ms, compared, late3, early, static_cast<long long>(worst), worst_at.c_str(), top.c_str());
    check(compared >= 60, "the trains reach the stations of their timetable (" + std::to_string(compared) + " arrivals and passes in three hours)");
    check(late3 * 10 <= compared, "nine arrivals of ten are within three minutes of the timetable (" + std::to_string(late3) + " of " + std::to_string(compared) + " are later)");
    check(run_ms < 60000.0, "three hours of the route's timetable run in under a minute (" + std::to_string(run_ms) + " ms)");
    // The state with the trains' dynamics goes through a snapshot whole.
    std::string error;
    const auto copy = sim::Simulator::restore(line, simulator.snapshot(), error);
    check(copy != nullptr && copy->hash() == simulator.hash(), "a snapshot of the route's session restores to the same state: " + error);
    // Another profile is not this recording's.
    auto other = std::make_shared<sim::Line>(*own);
    other->profile.reset();
    const auto refused = sim::Simulator::restore(other, simulator.snapshot(), error);
    check(refused == nullptr && !error.empty(), "a snapshot made with the route's speeds is refused on a line without them");
}

void block_posts(const std::filesystem::path& root);
void no_stretch_to_itself(const std::filesystem::path& root);

// Compound routes on a real station (chain.hpp): every far end of every train signal is found, by a way that
// holds together, and is set by one command and taken off by one cancel.
void compound_on_route(const sg::RouteLine& line, const std::string& name) {
    const auto& in = *line.infra;
    const auto station = in.station(name);
    if (station == sg::StationId::none) return;
    // What one route after another leads to, walked plainly: the search must find the same ends.
    const auto walked = [&](const sg::SignalId start) {
        std::set<sg::RouteId> last;
        sg::RouteChain chain;
        std::size_t steps = 0;
        const std::function<void(sg::SignalId)> go = [&](const sg::SignalId from) {
            if (++steps > 200000) return;
            for (const auto id : in.routes_from(from)) {
                const auto& r = in.at(id);
                if (r.kind != sg::RouteKind::train) continue;
                chain.push_back(id);
                const bool holds = chain.size() == 1 || sg::is_chain(in, chain, start, sg::SignalId::none, r.sections.back());
                if (holds && chain.size() > 1) last.insert(id);
                if (holds && chain.size() < sg::chain_limit && r.track_end && r.next_signal != sg::SignalId::none && in.at(r.next_signal).station == station)
                    go(r.next_signal);
                chain.pop_back();
            }
        };
        go(start);
        check(steps <= 200000, name + ": the plain walk from " + in.at(start).name + " comes to its end");
        return last;
    };
    sg::World world(line.infra, sg::game_settings(), 1);
    for (std::size_t i = 0; i < in.stations.size(); ++i) world.set_control(static_cast<sg::StationId>(i), sg::Control::dsp, 1);
    world.set_compound(station, true);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    std::uint64_t command_id = 1;
    const auto give = [&](sg::CommandBody body) {
        sg::Command c;
        c.id = command_id++;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = std::move(body);
        world.submit(std::move(c));
        world.tick(field, out);
        return out.replies.empty() ? sg::Reply{} : out.replies.front();
    };
    struct Pairs {
        std::size_t all = 0, set = 0, direction = 0;
    };
    Pairs tracks, departures;
    std::size_t starts = 0, most_ways = 0, longest = 0;
    double worst_find = 0.0, worst_far = 0.0, worst_preview = 0.0, worst_buttons = 0.0;
    std::size_t far_buttons = 0;
    std::map<std::string, std::size_t> refusals;
    for (const auto start : in.at(station).signals) {
        auto t0 = std::chrono::steady_clock::now();
        const auto far = sg::far_routes(in, start);
        worst_far = std::max(worst_far, since(t0));
        const auto plain = walked(start);
        check(std::set<sg::RouteId>(far.begin(), far.end()) == plain,
              name + ": the far ends from " + in.at(start).name + ": " + std::to_string(far.size()) + ", walked " + std::to_string(plain.size()));
        if (far.empty()) continue;
        ++starts;
        // The buttons a console lights past the first signal: each on a way there is.
        t0 = std::chrono::steady_clock::now();
        const auto buttons = sg::far_variants(in, start, {});
        worst_buttons = std::max(worst_buttons, since(t0));
        far_buttons += buttons.size();
        for (const auto b : buttons) {
            const std::vector<sg::VariantId> one{b};
            for (const auto id : sg::far_routes(in, start, one)) {
                const auto& r = in.at(id);
                const auto way = sg::find_chains(in, start, sg::SignalId::none, r.destination != sg::SectionId::none ? r.destination : r.beyond, 1, {}, one);
                check(!way.empty() && std::any_of(way.front().begin(), way.front().end(), [&](const sg::RouteId p) { return sg::runs_over(in.at(p), one); }),
                      name + ": the way from " + in.at(start).name + " over " + in.variants[ix(b)].name + " to " + r.name + " runs over the button");
            }
        }
        std::set<std::pair<sg::SignalId, sg::SectionId>> ends;
        for (const auto id : far) {
            const auto& r = in.at(id);
            // The end as a console clicks it: the track, or the first block of the stretch.
            const auto section = r.destination != sg::SectionId::none ? r.destination : r.beyond;
            if (section == sg::SectionId::none || !ends.insert({sg::SignalId::none, section}).second) continue;
            // An end one route leads to as well is set by it, as before.
            if (in.find_route(start, sg::SignalId::none, section, sg::RouteKind::train)) continue;
            auto& pairs = r.cls == sg::RouteClass::departure ? departures : tracks;
            ++pairs.all;
            t0 = std::chrono::steady_clock::now();
            const auto ways = sg::find_chains(in, start, sg::SignalId::none, section);
            worst_find = std::max(worst_find, since(t0));
            most_ways = std::max(most_ways, ways.size());
            const std::string what = in.at(start).name + " → " + in.at(section).name;
            check(!ways.empty(), name + ": " + what + " has a way");
            for (const auto& way : ways) {
                check(sg::is_chain(in, way, start, sg::SignalId::none, section), name + ": a way of " + what + " holds together");
                longest = std::max(longest, way.size());
            }
            sg::SetRoute ask{start, sg::RouteEnd{sg::SignalId::none, section}, sg::RouteKind::train, true, false};
            ask.compound = true;
            t0 = std::chrono::steady_clock::now();
            const auto preview = world.preview(ask);
            worst_preview = std::max(worst_preview, since(t0));
            if (!preview.reasons.empty()) {
                // The station is empty: only a stretch running the other way stands against a departure.
                const bool direction = std::all_of(preview.reasons.begin(), preview.reasons.end(), [](const sg::Reason& why) { return why.code == sg::ReasonCode::stretch_direction; });
                if (direction) ++pairs.direction;
                else ++refusals[sg::describe(preview.reasons, in, &world.state())];
                continue;
            }
            ask.chain = preview.chain;
            const auto reply = give(ask);
            const auto ids = world.state().chain(reply.instance);
            check(reply.outcome == sg::Outcome::done && ids.size() == preview.chain.size(), name + ": " + what + " is set whole: " + sg::describe(reply.reasons, in, &world.state()));
            sg::Aspect first = sg::Aspect::red;
            for (int i = 0; i < 40; ++i) {
                world.tick(field, out);
                const auto shown = world.state().signals[ix(start)].shown;
                if (first == sg::Aspect::red) first = shown;
            }
            bool open = true;
            for (const auto id : ids) open = open && world.state().instance(id) && world.state().instance(id)->signal_open;
            check(open && first != sg::Aspect::red && first == world.state().signals[ix(start)].shown, name + ": " + what + ": its signals are open, the first aspect of the start is the right one");
            (void)give(sg::CancelRoute{reply.instance});
            for (int i = 0; i < 45; ++i) world.tick(field, out);
            check(world.state().routes.empty(), name + ": " + what + " is taken off by one cancel");
            if (open) ++pairs.set;
        }
    }
    // A section of the best way occupied: the interlocking takes the best of the ways round it, however many
    // ways there are, and refuses only where there is none.
    std::size_t round = 0, shut = 0, whole_ways = 0;
    double worst_round = 0.0;
    for (const auto start : in.at(station).signals) {
        for (const auto id : sg::far_routes(in, start)) {
            const auto section = in.at(id).destination;
            if (section == sg::SectionId::none || in.find_route(start, sg::SignalId::none, section, sg::RouteKind::train)) continue;
            const auto ways = sg::find_chains(in, start, sg::SignalId::none, section, 1000000);
            whole_ways = std::max(whole_ways, ways.size());
            if (ways.empty()) continue;
            // The track between the first route and the second.
            const auto taken = in.at(ways.front().front()).sections.back();
            sg::TrainExtent stands;
            for (std::size_t e = 0; e < in.edges.size(); ++e)
                if (in.edges[e].section == taken) stands.edges.push_back(static_cast<std::uint32_t>(e));
            field.extents = {stands};
            world.tick(field, out);
            check(world.state().sections[ix(taken)].occupancy == sg::Occupancy::occupied, name + ": " + in.at(taken).name + " is occupied");
            const auto free = std::find_if(ways.begin(), ways.end(), [&](const sg::RouteChain& way) {
                return std::none_of(way.begin(), way.end(), [&](const sg::RouteId piece) {
                    const auto& s = in.at(piece).sections;
                    return std::find(s.begin(), s.end(), taken) != s.end();
                });
            });
            sg::SetRoute ask{start, sg::RouteEnd{sg::SignalId::none, section}, sg::RouteKind::train, true, false};
            ask.compound = true;
            const auto t0 = std::chrono::steady_clock::now();
            const auto preview = world.preview(ask);
            worst_round = std::max(worst_round, since(t0));
            const std::string what = name + ": " + in.at(start).name + " → " + in.at(section).name + ", " + in.at(taken).name + " occupied: ";
            if (free != ways.end()) check(preview.reasons.empty() && preview.chain == *free, what + "the best way round it");
            else check(!preview.reasons.empty() && preview.chain == ways.front(), what + "no way");
            ++(free != ways.end() ? round : shut);
        }
    }
    field.extents.clear();
    world.tick(field, out);
    std::printf("  %s, the first track of the best way occupied: %zu ends by another way, %zu by none; up to %zu ways to an end; a preview in %.2f ms at most\n",
                name.c_str(), round, shut, whole_ways, worst_round);
    std::printf("  %s, compound routes: %zu start signals; far tracks %zu (set and cancelled %zu), far stretches %zu (set %zu, the stretch runs the other way %zu); "
                "up to %zu ways to an end, up to %zu routes in one; the far ends in %.2f ms, the ways in %.2f ms, a preview in %.2f ms at most\n",
                name.c_str(), starts, tracks.all, tracks.set, departures.all, departures.set, departures.direction, most_ways, longest, worst_far, worst_find, worst_preview);
    std::printf("  %s, the variant buttons past the first signal: %zu over the start signals, a signal's in %.2f ms at most\n", name.c_str(), far_buttons, worst_buttons);
    for (const auto& [why, count] : refusals) std::printf("    %zu: %s\n", count, why.c_str());
    check(tracks.all > 0 && tracks.set == tracks.all, name + ": every far track is set on an empty station");
}

// Krasnodar-1 in the World (rules 18): its parts Б up to the dividing signals with three yellows, over a
// switch's minus and straight, its whole tracks with two.
void three_yellows_shown(const sg::RouteLine& line) {
    const auto& in = *line.infra;
    const auto station = in.station("Краснодар-1");
    const auto from = in.signal("Краснодар-1:ЧМI");
    check(station != sg::StationId::none && from != sg::SignalId::none, "Краснодар-1 has its ЧМI");
    if (station == sg::StationId::none || from == sg::SignalId::none) return;
    for (const auto& [to, wanted] : {std::pair{"4БП", sg::Aspect::three_yellow}, std::pair{"3БП", sg::Aspect::three_yellow}, std::pair{"18П", sg::Aspect::two_yellow}}) {
        sg::World world(line.infra, sg::game_settings(), 1);
        world.set_control(station, sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command command;
        command.id = 1;
        command.actor = sg::Actor{1, 1, sg::Role::dsp};
        command.body = sg::SetRoute{from, sg::RouteEnd{sg::SignalId::none, in.section(std::string("Краснодар-1:") + to)}, sg::RouteKind::train, true, false};
        world.submit(command);
        for (int i = 0; i < 1200 && world.state().signals[ix(from)].shown == sg::Aspect::red; ++i) world.tick(field, out);
        check(world.state().signals[ix(from)].shown == wanted, std::string("Краснодар-1: ЧМI → ") + to + (wanted == sg::Aspect::three_yellow ? ": three yellows" : ": two yellows"));
    }
}

// The masts of Krasnodar-1 with no green lens (rules 19) show what the game's own signal does: НII from its side
// two yellows, the upper one flashing (a dispatcher among the testers, 2026-12-27: no lamp lit on the console), НД
// with its yellow, red, yellow two yellows straight, НМ1АП of one yellow and a blue the yellow.
void masts_shown(const sg::RouteLine& line) {
    const auto& in = *line.infra;
    const auto station = in.station("Краснодар-1");
    if (station == sg::StationId::none) return;
    for (const auto& [from, to, wanted] : {std::tuple{"НII", "Краснодар-2", sg::Aspect::two_yellow_flashing}, std::tuple{"НД", "IIАП", sg::Aspect::two_yellow},
                                           std::tuple{"НМ1АП", "1БП", sg::Aspect::yellow}}) {
        const auto start = in.signal(std::string("Краснодар-1:") + from);
        const auto id = in.route(std::string("Краснодар-1:") + from + "-" + to);
        check(start != sg::SignalId::none && id != sg::RouteId::none, std::string("Краснодар-1 has its route ") + from + " → " + to);
        if (start == sg::SignalId::none || id == sg::RouteId::none) continue;
        sg::World world(line.infra, sg::game_settings(), 1);
        world.set_control(station, sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command command;
        command.id = 1;
        command.actor = sg::Actor{1, 1, sg::Role::dsp};
        sg::SetRoute ask;
        ask.start = start;
        ask.kind = sg::RouteKind::train;
        ask.route = id;
        command.body = ask;
        world.submit(command);
        for (int i = 0; i < 1200 && world.state().signals[ix(start)].shown == sg::Aspect::red; ++i) world.tick(field, out);
        const auto shown = world.state().signals[ix(start)].shown;
        check(shown == wanted, std::string("Краснодар-1: ") + from + " (" + in.at(start).lenses + ") → " + to + " opens as its mast can; it shows " + std::to_string(static_cast<int>(shown)));
    }
}

// Краснодар-1's НII onto the stretch to Краснодар-2 waits as the game's own signal does (a dispatcher among the
// testers, 2026-12-27: open on the console, red in the game): with a train on ЧД-2, past the switch 9 on the
// stretch and short of the block signal 1. The barrier signals of the crossings end no block.
void blocks_on_route(const sg::RouteLine& line) {
    const auto& in = *line.infra;
    const auto station = in.station("Краснодар-1");
    const auto start = in.signal("Краснодар-1:НII");
    const auto id = in.route("Краснодар-1:НII-Краснодар-2");
    check(id != sg::RouteId::none, "Краснодар-1 has its route НII → Краснодар-2");
    if (id == sg::RouteId::none || start == sg::SignalId::none) return;
    const auto& r = in.at(id);
    std::string names;
    for (const auto sec : r.block) names += " " + in.at(sec).name;
    check(names == " ЧД-1 9СП ЧД-2" && r.block_signal != sg::SignalId::none && in.at(r.block_signal).name == "1", "its block runs up to the signal 1:" + names);
    std::size_t barriers = 0;
    for (const auto& s : in.signals)
        if (s.kind == sg::SignalKind::block && s.stretch != sg::StretchId::none && (s.name == "З1" || s.name == "З2" || s.name == "З3" || s.name == "З4")) {
            ++barriers;
            check(s.through, "no block ends at the barrier signal " + s.key);
        }
    check(barriers >= 8, "Kuban's crossings have their barrier signals (" + std::to_string(barriers) + ")");
    for (const bool train : {true, false}) {
        sg::World world(line.infra, sg::game_settings(), 1);
        world.set_control(station, sg::Control::dsp, 1);
        sg::Field field;
        if (train)
            for (std::size_t e = 0; e < in.edges.size(); ++e)
                if (in.edges[e].section == r.block.back()) {
                    sg::TrainExtent x;
                    x.train = sg::TrainId{61};
                    x.number = "61";
                    x.dir = +1;
                    x.edges = {static_cast<std::uint32_t>(e)};
                    field.extents = {x};
                }
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command command;
        command.id = 1;
        command.actor = sg::Actor{1, 1, sg::Role::dsp};
        sg::SetRoute ask;
        ask.start = start;
        ask.kind = sg::RouteKind::train;
        ask.route = id;
        command.body = ask;
        world.submit(command);
        for (int i = 0; i < 1200; ++i) world.tick(field, out);
        check((world.state().signals[ix(start)].shown == sg::Aspect::red) == train, std::string("НII ") + (train ? "stays red with a train on ЧД-2" : "opens with the block free"));
    }
}

// A station's own signals the route's files leave on automatic block (UnitFlags 4) are its route and
// exit signals, not a stretch's: Околицы's on its main tracks, with the routes from them and no route
// that runs past them (testers 2026-12-27: none on 2А, 2БВ on the console). The repeaters stay out.
void automatic_station_signals(const sg::Infrastructure& in) {
    const auto kind = [&](const char* name) {
        const auto s = in.signal(std::string("Околицы:") + name);
        return s == sg::SignalId::none ? std::optional<sg::SignalKind>{} : std::optional(in.at(s).kind);
    };
    for (const char* name : {"НМ1", "НМ1Б", "НМ1В", "ЧМ2А", "ЧМ2Б", "ЧМ2В"})
        check(kind(name) == sg::SignalKind::route, std::string("Околицы: ") + name + " is a route signal");
    check(kind("Н1А") == sg::SignalKind::exit, "Околицы: Н1А is an exit signal");
    check(!kind("ПНМ30") && !kind("ПНМ32"), "Околицы: the repeaters end no route");
    for (const char* key : {"Ч-2АП", "ЧМ2А-2БВП(2)", "ЧМ2Б-2БВП", "ЧМ2В-IIП", "Н-IП", "НМ1-1БВП", "НМ1Б-1АП", "Н1А-Немцово"})
        check(has_route(in, std::string("Околицы:") + key), std::string("Околицы: ") + key + " is a route");
    for (const char* key : {"Ч-IIП", "Н-2БВП", "НМ2-Немцово"})
        check(!has_route(in, std::string("Околицы:") + key), std::string("Околицы: ") + key + " would run past a signal of the station");
}

// A track between its own signals is one section on every installed route: a signal with no red or blue lens (a
// repeater: Ведмидивка's «НЧ1», Ростов-Западный's «ПЧ4») ends none and no route, and no joint stands inside a
// track with nothing at it. Every way the search finds is in the table.
void tracks_whole(const std::string& route, const sg::RouteLine& line) {
    const auto& in = *line.infra;
    std::string wrong;
    std::size_t count = 0;
    for (const auto& s : in.signals) {
        const auto has = [&](const char* lens) { return s.lenses.find(lens) != std::string::npos; };
        if (s.station == sg::StationId::none || s.kind == sg::SignalKind::shunt || s.lenses.empty() || has("К") || has("С")) continue;
        if (s.ahead == sg::SectionId::none || s.behind == sg::SectionId::none) continue;
        if (in.at(s.ahead).kind != sg::SectionKind::track || in.at(s.behind).kind != sg::SectionKind::track) continue;
        ++count;
        wrong += " " + s.key;
    }
    check(count == 0, route + ": no repeater stands between two parts of a track:" + wrong);
    // Nor does a route begin or end at one (Ростов-Западный's track 4, «ПЧ4» and «ПН4»; the testers, 2026-12-27-17).
    count = 0;
    wrong.clear();
    for (const auto& r : in.routes)
        for (const auto id : {r.start, sg::end_of(r).signal}) {
            if (id == sg::SignalId::none) continue;
            const auto& s = in.at(id);
            if (s.kind == sg::SignalKind::shunt || s.lenses.empty() || s.lenses.find("К") != std::string::npos || s.lenses.find("С") != std::string::npos) continue;
            if (++count <= 8) wrong += " " + r.key;
        }
    check(count == 0, route + ": no route begins or ends at a repeater (" + std::to_string(count) + "):" + wrong);
    std::set<std::uint32_t> stands;
    for (const auto& s : in.signals) stands.insert(s.node);
    const auto base = [](const std::string& name) { return name.substr(0, name.find('(')); };
    count = 0;
    wrong.clear();
    for (std::uint32_t n = 0; n < in.nodes.size(); ++n) {
        const auto *odd = in.out(n, +1), *even = in.out(n, -1);
        if (stands.contains(n) || odd[0] == sg::no_edge || even[0] == sg::no_edge || odd[1] != sg::no_edge || even[1] != sg::no_edge) continue;
        const auto &x = in.at(in.edges[even[0]].section), &y = in.at(in.edges[odd[0]].section);
        if (&x == &y || x.station != y.station || x.track.empty() == y.track.empty() || base(x.name) != base(y.name)) continue;
        ++count;
        wrong += " " + x.key + "|" + y.name;
    }
    check(count == 0, route + ": no joint inside a track with no signal at it:" + wrong);
    std::size_t dropped = 0;
    for (const auto& s : line.report.search.stations) dropped += s.variants_dropped;
    check(dropped == 0, route + ": every way found is in the table (" + std::to_string(dropped) + " are not)");
}

// The dispatchers' ways on Kuban (testers 2026-12-27): the switches on the minus, in the train's order, of a way
// the table must have; and its buttons give it.
void ways_of_the_dispatchers(const sg::Infrastructure& in) {
    struct Way {
        const char* from;
        const char* to; // a part of the route's name
        std::vector<std::string> minus;
    };
    const std::vector<Way> wanted{{"Краснодар-1:НМ5БП", "→ 1П", {"122", "100", "50", "44"}},
                                  {"Краснодар-1:НМ5БП", "→ 1П", {"122", "100", "82", "76"}},
                                  {"Ведмидивка:Н5", "→ Тимашевский обход", {"30", "24", "22", "20"}}};
    for (const auto& w : wanted) {
        const auto start = in.signal(w.from);
        const sg::Route* found = nullptr;
        if (start != sg::SignalId::none)
            for (const auto id : in.routes_from(start)) {
                const auto& r = in.at(id);
                std::vector<std::string> minus;
                for (const auto& s : r.switches)
                    if (s.minus && !s.flank) minus.push_back(in.at(s.sw).number);
                if (r.kind == sg::RouteKind::train && r.name.find(w.to) != std::string::npos && minus == w.minus) found = &r;
            }
        const std::string what = std::string(w.from) + " " + w.to + " by " + w.minus.front() + ", " + w.minus[1];
        check(found != nullptr && !found->via.empty(), what + " is in the table, by its buttons");
        if (!found) continue;
        const auto end = sg::end_of(*found);
        check(sg::find_route(in, start, found->via, end.signal, end.section, found->kind) == found, what + ": the start, " + sg::variant_names(in, found->via) + " and the end give it");
    }
    const auto whole = in.station("Ведмидивка");
    for (const auto* track : {"IП", "IIП", "3П", "4П", "5П", "6П"})
        check(in.section(std::string("Ведмидивка:") + track) != sg::SectionId::none && in.section(std::string("Ведмидивка:") + track + "(2)") == sg::SectionId::none,
              std::string("Ведмидивка's ") + track + " is one section");
    check(whole != sg::StationId::none, "Ведмидивка is a station of the line");
}

// The testers' places on Pavlovsk (2026-12-28), where that route is installed: Немцово's reception from НД onto track
// II by НМ2А, its М6 named and М10 at the way to the works; Околицы's П9 a signal onto a park's track, on the
// route from М46 onto track 9.
void requests_of_the_dispatchers(const std::string& route, const sg::Infrastructure& in) {
    std::size_t to_signal = 0, inward = 0;
    for (const auto& r : in.routes) to_signal += r.to_signal() ? 1 : 0;
    for (const auto& s : in.signals) inward += s.inward ? 1 : 0;
    std::printf("  %s: %zu receptions up to a signal behind a switch, %zu signals onto a depot's track\n", route.c_str(), to_signal, inward);
    for (const auto& r : in.routes) {
        if (!r.to_signal()) continue;
        check(r.next_signal != sg::SignalId::none && in.at(r.sections.back()).kind != sg::SectionKind::track, r.key + " ends at a signal behind a switch");
        const auto end = sg::end_of(r);
        check(sg::find_route(in, r.start, r.via, end.signal, end.section, r.kind) == &r, r.key + ": its start, buttons and signal give it");
    }
    for (const auto& r : in.routes)
        if (r.kind == sg::RouteKind::train)
            check(!in.at(r.start).inward && (r.next_signal == sg::SignalId::none || !in.at(r.next_signal).inward), r.key + ": no train route by a signal onto a depot's track");
    if (route != "Pavlovsk_RTS") return;
    check(has_route(in, "Немцово:НД-НМ2А"), "Немцово: НД → НМ2А" + routes_of(in, in.station("Немцово")));
    bool onto_two = false;
    for (const auto& r : in.routes) onto_two = onto_two || (r.start == in.signal("Немцово:НМ2А") && r.destination == in.section("Немцово:IIП") && r.cls == sg::RouteClass::reception);
    check(onto_two, "Немцово: and from НМ2А onto IIП");
    const auto chains = sg::find_chains(in, in.signal("Немцово:НД"), sg::SignalId::none, in.section("Немцово:IIП"), 1);
    check(chains.size() == 1 && chains[0].size() == 2 && in.at(chains[0][0]).key == "Немцово:НД-НМ2А", "Немцово: НД → IIП, a compound route by НМ2А");
    for (const char* name : {"Немцово:М6", "Немцово:М10"}) {
        const auto id = in.signal(name);
        check(id != sg::SignalId::none && !in.routes_from(id).empty(), std::string(name) + " is on the station, with routes");
    }
    const auto p9 = in.signal("Околицы:П9");
    check(p9 != sg::SignalId::none && in.at(p9).inward, "Околицы: П9 lets onto the park's track");
    bool by = false;
    for (const auto& r : in.routes) by = by || (r.start == in.signal("Околицы:М46") && r.next_signal == p9 && r.destination == in.section("Околицы:9П"));
    check(by, "Околицы: М46 → 9П passes П9");
}

// The receptions with three yellows on the installed routes: Krasnodar-1's onto the parts Б by its ЧМI and ЧМII,
// Павловск-I's onto its parts by НМ1Г, НМ2Г, ЧМ1А and ЧМ2А. None where the database marks none (Новокузнецк-Пассажирский's
// divided tracks 6 and 9, Krasnodar-1's parts А from НМI and НМII) or where a mark has no such route.
void three_yellows_on_route(const std::string& route, const sg::Infrastructure& in) {
    std::set<std::string> found, wanted;
    std::string text;
    for (const auto& d : in.three_yellows) found.insert(in.at(d.signal).key + " → " + in.at(d.part).name);
    for (const auto& f : found) text += " [" + f + "]";
    std::printf("  %s: %zu receptions with three yellows%s\n", route.c_str(), found.size(), text.c_str());
    if (route == "Kuban_RTS") {
        for (const char* from : {"ЧМI", "ЧМII"})
            for (const char* part : {"1БП", "2БП", "3БП", "4БП", "5БП", "6БП"}) wanted.insert(std::string("Краснодар-1:") + from + " → " + part);
    } else if (route == "Pavlovsk_RTS") {
        for (const char* from : {"НМ1Г", "НМ2Г"})
            for (const char* part : {"7БП", "8БП", "9БП", "10БП"}) wanted.insert(std::string("Павловск-I:") + from + " → " + part);
        for (const char* from : {"ЧМ1А", "ЧМ2А"})
            for (const char* part : {"7АП", "8АП", "9АП", "10АП"}) wanted.insert(std::string("Павловск-I:") + from + " → " + part);
    } else if (route != "Novokuznetsk" && route != "Uspensk_RTS") {
        return;
    }
    check(found == wanted, route + ": the receptions with three yellows, " + std::to_string(wanted.size()) + " wanted, found:" + text);
}

// Every level crossing's place lies on a drawn track (Kuban).
void crossings_on_consoles(const sg::sim::Line& console) {
    std::size_t crossings = 0, places = 0, off = 0, unnumbered = 0;
    for (const auto& view : console.stations)
        for (const auto& c : view.layout.level_crossings) {
            ++crossings;
            if (c.id < 0) ++unnumbered;
            for (const auto& p : c.at) {
                ++places;
                const bool on = std::any_of(view.layout.tracks.begin(), view.layout.tracks.end(), [&](const diagram::TrackPiece& t) {
                    const double dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, l2 = dx * dx + dy * dy;
                    const double at = l2 > 0.0 ? std::clamp(((p.x - t.a.x) * dx + (p.y - t.a.y) * dy) / l2, 0.0, 1.0) : 0.0;
                    return std::hypot(t.a.x + dx * at - p.x, t.a.y + dy * at - p.y) < 0.02;
                });
                if (!on) ++off;
            }
        }
    std::printf("  the level crossings: %zu on the diagrams, over %zu tracks\n", crossings, places);
    check(unnumbered == 0, "each has its number for the server's word of its state");
    check(crossings > 0 && off == 0, "the crossings' signs lie on the tracks (" + std::to_string(off) + " of " + std::to_string(places) + " do not)");
}

// Немцово's crossing over four tracks, each sign between the signals it has on site; the gates of the military
// unit on the same track are no crossing.
void crossing_of_nemtsovo(const sg::RouteLine& line) {
    for (std::size_t d = 0; d < line.diagrams.size(); ++d) {
        if (line.stations.stations[d].name != "Немцово") continue;
        const auto layout = sg::console_layout(line, d);
        check(layout.level_crossings.size() == 1 && layout.level_crossings[0].at.size() == 4,
              "Немцово has one level crossing, over four tracks (" + std::to_string(layout.level_crossings.size()) + ")");
        if (layout.level_crossings.empty()) return;
        const auto& places = layout.level_crossings[0].at;
        check(std::all_of(places.begin(), places.end(), [&](const diagram::Point p) { return std::abs(p.x - places.front().x) < 1e-6; }), "Немцово: its road is one straight line");
        // The signals abreast before the throats, each group in one column (a tester, 2026-12-28).
        for (const auto& group : std::vector<std::vector<const char*>>{{"М1", "М3", "М5", "М7"}, {"Н", "НД"}, {"М2", "М4"}, {"Ч", "ЧД"}}) {
            const auto* first = layout.find_signal(group.front());
            for (const auto* name : group) {
                const auto* g = layout.find_signal(name);
                check(first && g && std::abs(g->at.x - first->at.x) < 1e-6, std::string("Немцово: ") + name + " in one column with " + group.front());
            }
        }
        // Its odd throat's switches odd, its even one's even, though its last dead ends lie far past the even throat.
        const auto *west = layout.find_signal("ЧМ1"), *east = layout.find_signal("Н1");
        check(west && east, "Немцово: track I's signals are on the diagram");
        for (const auto& s : layout.switches) {
            const bool odd = (std::stoi(s.number) % 2) != 0;
            check(west && east && odd == (s.at.x < (west->at.x + east->at.x) / 2), "Немцово: switch " + s.number + " is numbered by its throat");
        }
        // The access tracks: each named past its end, none longer than to the entries; the works' own switch where the
        // two tracks past 8 and 4 meet on none (a tester, 2026-12-29).
        for (const auto* name : {"← п/п В/Ч 38765", "← п/п Фанерный комбинат", "п/п Мебельный комбинат →", "п/п ООО →"}) {
            const auto end = std::find_if(layout.stretch_ends.begin(), layout.stretch_ends.end(), [&](const auto& e) { return e.name == name; });
            check(end != layout.stretch_ends.end(), std::string("Немцово: the way to «") + name + "» is named");
            if (end == layout.stretch_ends.end()) continue;
            const bool left = end->at.x < west->at.x;
            const auto* entry = layout.find_signal(left ? "Н" : "ЧД");
            check(entry && end->right == left, std::string("Немцово: «") + name + "» stands past the track's end");
            for (const auto& t : layout.tracks)
                if (std::abs(t.a.y - std::round(end->at.y)) < 1e-6 && std::abs(t.b.y - t.a.y) < 1e-6)
                    check(entry && (left ? std::min(t.a.x, t.b.x) >= entry->at.x - 1e-6 : std::max(t.a.x, t.b.x) <= entry->at.x + 1e-6),
                          std::string("Немцово: the way to «") + name + "» ends by the entries");
        }
        check(layout.switches.size() == 22, "Немцово: 22 switches, none of the works' (" + std::to_string(layout.switches.size()) + ")");
        for (const auto* number : {"4", "8"})
            check(std::any_of(layout.switches.begin(), layout.switches.end(), [&](const auto& s) { return s.number == number; }), std::string("Немцово: switch ") + number + " on the console");
        check(std::none_of(layout.switches.begin(), layout.switches.end(), [](const auto& s) { return s.number == "2"; }), "Немцово: switch 2, past them, is thrown on foot");
        for (const auto& [a, b] : {std::pair{"М7", "М11"}, std::pair{"М5", "М23"}, std::pair{"М1", "Ч1А"}, std::pair{"М3", "Ч2А"}}) {
            const auto *from = layout.find_signal(a), *to = layout.find_signal(b);
            check(from && to, std::string("Немцово: ") + a + " and " + b + " are on the diagram");
            if (!from || !to) continue;
            const auto& at = layout.level_crossings[0].at;
            check(std::any_of(at.begin(), at.end(), [&](const diagram::Point p) { return p.y == from->at.y && p.x > std::min(from->at.x, to->at.x) && p.x < std::max(from->at.x, to->at.x); }),
                  std::string("Немцово: the crossing is between ") + a + " and " + b);
        }
        return;
    }
    check(false, "Немцово has a diagram");
}

// The wire on the consoles' diagrams (Кубань's .electrodb): the depot and the yards with none are hatched,
// the main tracks are not.
void wire_on_consoles(const sg::RouteLine& line, const sg::sim::Line& console) {
    check(line.wire.cover == diagram::WireCover::parts && !line.wire.bare.empty(), "Kuban has its wire by parts");
    std::size_t runs = 0, off = 0, mains = 0, mains_bare = 0;
    std::string where;
    for (const auto& view : console.stations) {
        check(view.layout.wire == diagram::WireCover::parts, view.name + ": the console knows of the wire");
        runs += view.layout.bare.size();
        // Every hatched line lies on a drawn piece.
        const auto on = [](const diagram::Point p, const diagram::TrackPiece& t) {
            const double dx = t.b.x - t.a.x, dy = t.b.y - t.a.y, l2 = dx * dx + dy * dy;
            const double at = l2 > 0.0 ? std::clamp(((p.x - t.a.x) * dx + (p.y - t.a.y) * dy) / l2, 0.0, 1.0) : 0.0;
            return std::hypot(t.a.x + dx * at - p.x, t.a.y + dy * at - p.y) < 0.02;
        };
        for (const auto& b : view.layout.bare) {
            const diagram::Point middle{(b.a.x + b.b.x) / 2, (b.a.y + b.b.y) / 2};
            if (std::none_of(view.layout.tracks.begin(), view.layout.tracks.end(), [&](const diagram::TrackPiece& t) { return on(middle, t); })) ++off;
        }
        for (const auto& t : view.layout.tracks) {
            if (t.section != "IП" && t.section != "IIП") continue;
            ++mains;
            const diagram::Point middle{(t.a.x + t.b.x) / 2, (t.a.y + t.b.y) / 2};
            for (const auto& b : view.layout.bare)
                if (on(middle, {.a = b.a, .b = b.b})) {
                    ++mains_bare;
                    where += " " + view.name + ":" + t.section;
                    break;
                }
        }
    }
    std::printf("  the wire: %zu track nodes with a part of no wire, %zu hatched lines on the diagrams; %zu pieces of the main tracks, %zu of them hatched\n",
                line.wire.bare.size(), runs, mains, mains_bare);
    check(runs > 50, "the tracks with no wire are on the diagrams (" + std::to_string(runs) + ")");
    check(off == 0, "every hatched line lies on a track (" + std::to_string(off) + " do not)");
    check(mains > 20 && mains_bare == 0, "no main track is hatched (" + std::to_string(mains_bare) + " of " + std::to_string(mains) + ":" + where + ")");
}

// A map with triangles (dispatchers 2026-12-29, Pavlovsk's Ильичёвск-I — Березовский — Ильичёвск-II): every side
// of a switch is in a route where the odd way turns by it, and a train runs over such a turn by a route.
void triangles_on_route(const std::filesystem::path& root) {
    namespace sim = sg::sim;
    const auto loaded = load(root, "Pavlovsk_RTS");
    check(loaded.line != nullptr, "Pavlovsk builds: " + loaded.error);
    if (!loaded.line) return;
    const auto& in = *loaded.line->infra;
    check(loaded.line->report.slot_errors == 0, "Pavlovsk has no point with more than two ways one way");
    // Its trap switches: Немцово 3, Березовский 6 with 10, Данилово 3 into its track 20, and those the rule finds.
    check(loaded.line->report.traps == 31, "Pavlovsk's trap switches: 31, not " + std::to_string(loaded.line->report.traps));
    // Боровицкая — Новоданилово — Данилово (the testers' «оборудован ПАБ»), Угольная — Карьер — Коромыслово.
    check(loaded.line->report.semi_automatic == 4, "Pavlovsk's semi-automatic blocks: 4, not " + std::to_string(loaded.line->report.semi_automatic));
    for (const auto* key : {"Ильичёвск-I:1", "Ильичёвск-I:14", "Ильичёвск-I:36", "Игнатово:1"}) {
        const auto sw = in.sw(key);
        check(sw != sg::SwitchId::none && in.at(sw).trap, std::string(key) + " is a trap switch");
        bool on = false;
        for (const auto& r : in.routes)
            for (const auto& s : r.switches) on = on || (s.sw == sw && s.minus && !s.flank);
        check(on, std::string(key) + ": a route runs over it");
    }
    // Six pairs on the main tracks of ИВЦЖТ, one switch of each for the trains of either way: every train route over one
    // goes over both, and throws both (two more on ИВЦЖТ МТБ).
    for (const auto& [one, other] : {std::pair{"13", "17"}, std::pair{"8", "6"}, std::pair{"27", "31"}, std::pair{"24", "20"}, std::pair{"15", "19"}, std::pair{"16", "12"}}) {
        const auto a = in.sw(std::string("ИВЦЖТ:") + one), b = in.sw(std::string("ИВЦЖТ:") + other);
        const std::string what = std::string("ИВЦЖТ: ") + one + " and " + other;
        check(a != sg::SwitchId::none && b != sg::SwitchId::none && in.at(a).trap && in.at(b).trap && in.at(a).pair == b && in.at(b).pair == a, what + " are trap switches, thrown together");
        if (a == sg::SwitchId::none || b == sg::SwitchId::none) continue;
        std::size_t both = 0;
        for (const auto& r : in.routes) {
            const auto over = [&](const sg::SwitchId sw) { return std::any_of(r.switches.begin(), r.switches.end(), [&](const auto& s) { return s.sw == sw && s.minus && !s.flank; }); };
            if (r.kind != sg::RouteKind::train) continue;
            check(over(a) == over(b), what + ": " + r.key + " goes over one of them only");
            both += over(a) ? 1 : 0;
        }
        check(both > 0, what + ": train routes go over them");
    }
    const auto dan3 = in.sw("Данилово:3");
    check(dan3 != sg::SwitchId::none && in.at(dan3).trap, "Данилово: 3 is a trap switch");
    const auto nem3 = in.sw("Немцово:3"), ber6 = in.sw("Березовский:6"), ber10 = in.sw("Березовский:10");
    check(nem3 != sg::SwitchId::none && in.at(nem3).trap && in.at(nem3).straight_minus && in.at(nem3).pair == sg::SwitchId::none, "Немцово: 3 is a trap switch, thrown alone");
    check(ber6 != sg::SwitchId::none && in.at(ber6).trap && in.at(ber6).pair == ber10 && ber10 != sg::SwitchId::none && !in.at(ber10).trap, "Березовский: 6 is one, thrown with 10");
    for (const auto& r : in.routes)
        for (const auto id : {nem3, ber6, dan3})
            check(id == sg::SwitchId::none || std::find(r.path.begin(), r.path.end(), in.at(id).plus) == r.path.end(), r.key + " does not lead into a trap");
    std::size_t turned = 0;
    std::set<std::uint32_t> over; // the points of a turn some route runs over
    for (const auto& r : in.routes) {
        turned += r.turns.empty() ? 0 : 1;
        for (const auto t : r.turns) over.insert(in.far_node(r.path[t], r.dir_at(t)));
        bool joined = true;
        for (std::size_t i = 0; i + 1 < r.path.size(); ++i)
            joined = joined && in.far_node(r.path[i], r.dir_at(i)) == in.far_node(r.path[i + 1], -r.dir_at(i + 1));
        check(joined, r.key + "'s edges join one after another");
    }
    std::map<std::string, std::array<std::size_t, 2>> at; // of a station's turns: all, those with a route over them
    for (std::uint32_t n = 0; n < in.nodes.size(); ++n) {
        if (!in.nodes[n].turns) continue;
        const auto e = in.nodes[n].odd[0] != sg::no_edge ? in.nodes[n].odd[0] : in.nodes[n].even[0];
        const auto station = in.at(in.edges[e].section).station;
        if (station == sg::StationId::none) continue;
        auto& count = at[in.at(station).name];
        ++count[0];
        count[1] += over.contains(n) ? 1 : 0;
    }
    for (const auto* name : {"Березовский", "Ильичёвск-I"})
        check(at[name][0] > 0 && at[name][1] == at[name][0], std::string(name) + ": routes run over every turn of the odd way (" + std::to_string(at[name][1]) +
                                                                 " of " + std::to_string(at[name][0]) + ")");
    const sg::RouteBuildOptions options;
    same_graph(in, options.search, "Pavlovsk");
    const auto files = sg::console_files(*loaded.line, "Pavlovsk_RTS", "pavlovsk_rts", options.search);
    sim::LineFiles line_files;
    line_files.main = files.main;
    line_files.texts = files.texts;
    const auto console = sim::load_line(line_files);
    check(console.ok(), "Pavlovsk's line reads from its texts: " + console.error);
    if (!console.ok()) return;
    auto own = std::make_shared<sim::Line>(*console.line);
    own->route.clear();
    own->scenario = {};
    const std::shared_ptr<const sim::Line> line = own;
    // A train standing before the signal goes by its route onto the track, or out of the station.
    const auto drive = [&](const std::string& station, const std::string& from, const std::string& to) {
        sim::Simulator one(line, line->scenario);
        sim::SimAction hold;
        hold.kind = sim::SimAction::Kind::set_control;
        hold.object = station;
        hold.control = sg::Control::dsp;
        hold.user = sim::player_user;
        one.act(hold);
        one.step();
        const auto signal = in.signal(station + ":" + from);
        const auto track = in.section(station + ":" + to);
        if (signal == sg::SignalId::none || track == sg::SectionId::none) return "no " + from + " or " + to;
        const auto* r = in.find_route(signal, sg::SignalId::none, track, sg::RouteKind::train);
        if (!r) return "no route " + from + " → " + to;
        if (r->turns.empty()) return from + " → " + to + " does not turn";
        sim::SimAction add;
        add.kind = sim::SimAction::Kind::add_train;
        add.train.number = "2001";
        add.train.kind = 1;
        add.train.dir = in.at(signal).dir;
        add.train.length_m = 300;
        add.train.speed_kmh = 40;
        add.train.where = in.at(in.at(signal).behind).key;
        one.act(add);
        one.step();
        const sg::SetRoute set{signal, sg::RouteEnd{sg::SignalId::none, track}, sg::RouteKind::train, false, false};
        const auto preview = one.world().preview(set);
        if (!preview.reasons.empty()) return "refused: " + sg::describe(preview.reasons, in, &one.world().state());
        one.submit(sg::Actor{sim::player_user, 1, sg::Role::dsp}, set, {}, 0);
        for (int i = 0; i < 6000; ++i) one.step();
        if (one.world().state().from_signal(in, signal)) return std::string("the route still stands");
        std::string where;
        for (const auto s : in.at(in.station(station)).sections)
            if (one.world().state().sections[ix(s)].occupancy != sg::Occupancy::free) where += " " + in.at(s).name;
        return where;
    };
    const auto b2 = drive("Ильичёвск-I", "ЧМ2Б", "2ВП");
    check(b2 == " 2ВП", "a train from ЧМ2Б stands on track 2В, the way behind it released:" + b2);
    const auto b4 = drive("Березовский", "Н", "4П");
    check(b4 == " 4П", "a train from Березовский's Н stands on track 4, the way behind it released:" + b4);
    std::printf("  Pavlovsk's triangle: %zu routes of %zu turn on their way; ЧМ2Б → 2В and Н → 4 driven:%s,%s\n", turned, in.routes.size(), b2.c_str(), b4.c_str());
}

void content(const std::filesystem::path& root) {
    const auto loaded = load(root, "Kuban_RTS");
    check(loaded.line != nullptr, "Kuban builds: " + loaded.error);
    if (!loaded.line) return;
    const auto& line = *loaded.line;
    const auto& in = *line.infra;
    const auto& r = line.report;
    check(in.stations.size() == 14, "Kuban has 14 stations (" + std::to_string(in.stations.size()) + ")");
    check(r.slot_errors == 0, "no point with more than two ways one way (" + std::to_string(r.slot_errors) + ")");
    check(line.build_ms < 3000.0, "the infrastructure and its routes build in under 3 s (" + std::to_string(line.build_ms) + " ms)");
    for (std::size_t i = 0; i < in.stations.size(); ++i) {
        const auto& st = in.stations[i];
        const auto& c = r.search.stations[i];
        check(c.receptions > 0, st.name + " has receptions");
        check(c.departures > 0, st.name + " has departures");
        check(!st.tracks.empty(), st.name + " has tracks with sections");
        check(st.left != sg::StretchId::none || st.right != sg::StretchId::none, st.name + " has a stretch");
    }
    for (std::size_t e = 0; e < in.edges.size(); ++e) check(in.edges[e].section != sg::SectionId::none, "an edge with no section");
    for (const auto& st : in.stations)
        for (const auto& tr : st.tracks) check(in.at(tr.section).kind != sg::SectionKind::block, st.name + ": track " + tr.number + " is a station's section");
    variant_buttons(in, "Kuban");
    // Rules 5 on the real stations: a shunting route toward a stretch ends behind a shunting signal.
    for (const auto& route : in.routes)
        if (route.behind_signal)
            check(route.end_signal != sg::SignalId::none && in.at(route.end_signal).kind != sg::SignalKind::entry, route.key + " ends behind a shunting signal");
    const auto k1 = in.station("Краснодар-1");
    check(k1 != sg::StationId::none, "Краснодар-1 is a station of the line");
    if (k1 != sg::StationId::none) {
        check(in.at(k1).switches.size() >= 140, "Краснодар-1 has its switches (" + std::to_string(in.at(k1).switches.size()) + ")");
        const auto buttons = std::count_if(in.variants.begin(), in.variants.end(), [&](const sg::VariantPoint& v) { return v.station == k1; });
        check(buttons >= 5 && buttons <= 30, "Краснодар-1 has a few variant buttons (" + std::to_string(buttons) + ")");
        check(in.at(k1).routes.size() < 6000, "Краснодар-1's table stays within 6000 routes (" + std::to_string(in.at(k1).routes.size()) + ")");
    }
    compound_on_route(line, "Краснодар-1");
    three_yellows_shown(line);
    masts_shown(line);
    blocks_on_route(line);
    ways_of_the_dispatchers(in);
    const auto timing = time_world(line);
    check(timing.tick_busy_us < 2000.0, "a tick of the World takes under 2 ms (" + std::to_string(timing.tick_busy_us) + " us)");
    check(timing.routes_set > 0, "receptions lock on the real stations (" + std::to_string(timing.routes_set) + " of " + std::to_string(timing.routes_asked) + ")");
    check(timing.snapshot_busy < 400000, "the snapshot stays small (" + std::to_string(timing.snapshot_busy) + " bytes)");
    const auto again = load(root, "Kuban_RTS");
    check(again.line && again.line->infra->hash == in.hash, "Kuban builds to the same hash each time");
    // The line as the consoles take it.
    const sg::RouteBuildOptions options;
    same_graph(in, options.search, "Kuban");
    auto t0 = std::chrono::steady_clock::now();
    auto files = sg::console_files(line, "Kuban_RTS", "kuban_rts", options.search);
    const double files_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::size_t bytes = 0;
    for (const auto& [name, text] : files.texts) bytes += text.size();
    sg::sim::LineFiles line_files;
    line_files.main = files.main;
    line_files.texts = files.texts;
    t0 = std::chrono::steady_clock::now();
    const auto console = sg::sim::load_line(line_files);
    const double read_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    check(console.ok(), "the consoles' line reads from its texts: " + console.error);
    std::printf("  the consoles' line: %zu texts, %.0f kB, written in %.0f ms, read in %.0f ms; pieces %zu (cut %zu, off the graph %zu), signals %zu "
                "(not drawn %zu), switches %zu (unbound %zu), stations without a diagram %zu\n",
                files.texts.size(), static_cast<double>(bytes) / 1000.0, files_ms, read_ms, files.pieces, files.pieces_cut, files.pieces_unbound,
                files.signals, files.signals_dropped, files.switches, files.switches_unbound, files.stations_without);
    if (console.ok()) {
        const auto& cl = *console.line;
        check(cl.infra->hash == in.hash, "the consoles' line has the server's graph");
        check(cl.route == "kuban_rts" && cl.stations.size() == in.stations.size(), "it names its route and every station");
        wire_on_consoles(line, cl);
        crossings_on_consoles(cl);
        check(files_ms + read_ms < 2000.0, "the consoles' line is written and read in under 2 s");
        trainer_on_route(console.line);
        timetable_on_route(loaded, console.line, std::getenv("OPENRTS_ROUTE_TIMES") != nullptr);
        std::size_t pieces = 0, unknown = 0, signals = 0, unknown_signals = 0, switches = 0, unknown_switches = 0, lit = 0;
        std::set<sg::SectionId> drawn;
        for (std::size_t i = 0; i < cl.stations.size(); ++i) {
            const auto& view = cl.stations[i];
            check(view.name == in.stations[i].name, "station " + std::to_string(i) + " keeps its name");
            for (const auto& t : view.layout.tracks) {
                ++pieces;
                const auto id = in.section(view.name + ":" + t.section);
                if (id == sg::SectionId::none) ++unknown;
                else drawn.insert(id);
            }
            for (const auto& s : view.layout.signals) {
                ++signals;
                if (in.signal(view.name + ":" + s.name) == sg::SignalId::none) ++unknown_signals;
            }
            for (const auto& w : view.layout.switches) {
                ++switches;
                if (in.sw(view.name + ":" + w.number) == sg::SwitchId::none) ++unknown_switches;
            }
        }
        // The routes' bands: each edge of a station's route has its place on that station's diagram, and the
        // places of a route's edges join into one line.
        {
            std::size_t edges = 0, placed = 0, table = 0, whole = 0, joined = 0, shapes = 0;
            for (const auto& view : cl.stations) shapes += view.shapes.size();
            for (const auto& r : in.routes) {
                if (r.beyond_entry) continue;
                ++table;
                const auto& places = cl.stations[ix(r.station)].shapes;
                bool all = true, one = true;
                const diagram::Point* last = nullptr;
                for (std::size_t i = 0; i < r.path.size(); ++i) {
                    const auto e = r.path[i];
                    const bool odd = r.dir_at(i) > 0;
                    if (in.at(in.edges[e].section).station != r.station) continue;
                    ++edges;
                    const auto it = places.find(e);
                    if (it == places.end() || it->second.size() < 2) {
                        all = false;
                        continue;
                    }
                    ++placed;
                    const auto& first = odd ? it->second.front() : it->second.back();
                    if (last && (std::abs(last->x - first.x) > 0.05f || std::abs(last->y - first.y) > 0.05f)) one = false;
                    last = odd ? &it->second.back() : &it->second.front();
                }
                if (all) ++whole;
                if (all && one) ++joined;
            }
            for (const auto& v : in.variants) {
                const auto& places = cl.stations[ix(v.station)].shapes;
                const auto it = places.find(v.edge);
                check(it != places.end() && it->second.size() >= 2, "button " + v.name + " of " + in.at(v.station).name + " has its place on the diagram");
            }
            std::printf("  the routes' bands: %zu edges placed on the diagrams; of the routes' %zu station edges %zu have a place; %zu of %zu routes "
                        "are drawn whole, %zu of them in one line\n",
                        shapes, edges, placed, whole, table, joined);
            check(placed * 100 >= edges * 97, "nearly every edge of a route has its place on the diagram");
            check(whole * 100 >= table * 90, "nine routes of ten are drawn whole");
            check(joined * 100 >= whole * 90, "and their edges join into one line");
            std::size_t out = 0;
            std::set<sg::SignalId> entries;
            for (const auto& r : in.routes)
                if (r.beyond_entry) {
                    ++out;
                    entries.insert(r.end_signal);
                }
            std::printf("  ways out past an entry signal («Выезд за входной»): %zu, past %zu entry signals\n", out, entries.size());
            // What stands behind the entry signals of this route, for the count above.
            std::size_t all = 0, track = 0, switches = 0, block = 0, with_shunt = 0;
            for (const auto& sgn : in.signals) {
                if (sgn.kind != sg::SignalKind::entry) continue;
                ++all;
                if (sgn.ahead == sg::SectionId::none) continue;
                const auto kind = in.at(sgn.ahead).kind;
                if (kind == sg::SectionKind::track) ++track;
                else if (kind == sg::SectionKind::switch_area) ++switches;
                else ++block;
                bool back = false;
                for (const auto& r : in.routes) back = back || (r.behind_signal && r.destination == sgn.ahead);
                if (back) ++with_shunt;
                else std::printf("    no shunting signal behind %s of %s (section %s)\n", sgn.name.c_str(), in.at(sgn.station).name.c_str(), in.at(sgn.ahead).name.c_str());
            }
            std::printf("  entry signals: %zu; behind them a track %zu (a shunting signal brings a move back at %zu), a switch section %zu, "
                        "a block section %zu\n",
                        all, track, with_shunt, switches, block);
            check(out + in.table_routes() == in.routes.size(), "the ways out stand after the table's routes");
        }
        std::size_t station_sections = 0;
        for (std::size_t i = 0; i < in.sections.size(); ++i)
            if (in.sections[i].station != sg::StationId::none) {
                ++station_sections;
                if (drawn.contains(static_cast<sg::SectionId>(i))) ++lit;
            }
        std::printf("  on the diagrams: %zu pieces (%zu of no section), %zu signals (%zu unknown), %zu switches (%zu unknown); %zu of %zu station "
                    "sections are drawn\n",
                    pieces, unknown, signals, unknown_signals, switches, unknown_switches, lit, station_sections);
        check(pieces > 1000 && unknown * 20 < pieces, "nearly every drawn piece is a section of the interlocking (" + std::to_string(unknown) + " of " + std::to_string(pieces) + " are not)");
        check(unknown_signals == 0, "every drawn signal is the interlocking's (" + std::to_string(unknown_signals) + " are not)");
        check(unknown_switches * 20 < switches + 1, "nearly every drawn switch is the interlocking's (" + std::to_string(unknown_switches) + " of " + std::to_string(switches) + " are not)");
        check(lit * 10 >= station_sections * 9, "nine station sections of ten are on a diagram (" + std::to_string(lit) + " of " + std::to_string(station_sections) + ")");
    }
    block_posts(root);
    no_stretch_to_itself(root);
}

// The block posts (2026-12-20, docs "Block posts"): Uspensk's «Путевой пост N км» platforms, each a
// place with its switch and its own signals; a post splits its stretch in two (Усть-Богородск — пост
// 1009 км on two tracks, I and II, пост 1009 км — Красная Горка on one); no stretch runs from a
// station back to itself.
void block_posts(const std::filesystem::path& root) {
    const auto loaded = load(root, "Uspensk_RTS");
    if (!loaded.line) {
        std::printf("  Uspensk_RTS: not built (%s), its block posts not checked\n", loaded.error.c_str());
        return;
    }
    const auto& in = *loaded.line->infra;
    // The scissors before the hump: 190 is thrown with 192, 186 with 188, by the numbers of the route's file (a dispatcher
    // among the testers, 2027-01-01).
    if (const auto yard = in.station("Успенская"); yard != sg::StationId::none) {
        const auto named = [&](const std::string& name) {
            for (const auto id : in.at(yard).switches)
                if (in.at(id).number == name) return id;
            return sg::SwitchId::none;
        };
        for (const auto& [one, other] : {std::pair{"190", "192"}, std::pair{"186", "188"}}) {
            const auto a = named(one), b = named(other);
            check(a != sg::SwitchId::none && b != sg::SwitchId::none && in.at(a).pair == b && in.at(b).pair == a, std::string("Успенская: switches ") + one + " and " + other + " are one crossover's");
        }
    }
    std::size_t posts = 0;
    for (const auto& st : in.stations) {
        if (st.name.rfind("Путевой пост ", 0) != 0) continue;
        ++posts;
        std::size_t train = 0;
        for (const auto s : st.signals)
            if (in.at(s).kind != sg::SignalKind::shunt) ++train;
        check(st.switches.size() == 1 && train >= 3, st.name + ": its switch and its signals (" + std::to_string(st.switches.size()) + ", " + std::to_string(train) + ")");
        check(st.left != sg::StretchId::none && st.right != sg::StretchId::none, st.name + " splits its stretch");
    }
    std::printf("  Uspensk: %zu block posts of %zu places\n", posts, in.stations.size());
    check(posts == 6, "Uspensk has its six block posts (" + std::to_string(posts) + ")");
    for (const auto& stretch : in.stretches) {
        check(stretch.a == sg::StationId::none || stretch.a != stretch.b, stretch.name + ": a stretch from a station back to itself");
        std::set<std::string> names;
        for (const auto& tr : stretch.tracks) names.insert(tr.name);
        if (stretch.tracks.size() == 2) check(names.contains("I") && names.contains("II"), stretch.name + ": two tracks, I and II");
    }
    const auto find = [&](const std::string& name) {
        for (const auto& st : in.stretches)
            if (st.name == name) return &st;
        return static_cast<const sg::Stretch*>(nullptr);
    };
    const auto* two = find("Усть-Богородск — Путевой пост 1009 км");
    const auto* one = find("Путевой пост 1009 км — Красная Горка");
    check(two && two->tracks.size() == 2, "Усть-Богородск — пост 1009 км: two tracks");
    check(one && one->tracks.size() == 1, "пост 1009 км — Красная Горка: one track");
}

// A route's parks under their station's name (docs "Parks under a station's name"): on Chernyshevsk
// «Нижневолжск (Порт)», «Нижневолжск ЭЧ», «Нижневолжск ППЖТ.2» and «…ППЖТ1» are parks of Нижневолжск, their
// tracks «Порт 40»…; stations a hyphen names stay apart (Краснодар-1 and -2, Москва-Пасс- and
// Москва-Сорт-Киевская, Успенская and Успенская-II), but a depot's place after it is a park («Сеченово-МВПС»).
// A place with no signal and one neighbour is its neighbour's park whatever its name: «Околицы-ПМС»; past an access track
// it is that station's works, with no console of its own (2026-12-29).
void parks_by_name(const std::string& route, const sg::RouteLine& line) {
    const auto& in = *line.infra;
    const auto station = [&](const std::string& name) {
        for (std::size_t i = 0; i < in.stations.size(); ++i)
            if (in.stations[i].name == name) return static_cast<sg::StationId>(i);
        return sg::StationId::none;
    };
    const auto apart = [&](const std::string& a, const std::string& b) {
        check(station(a) != sg::StationId::none && station(b) != sg::StationId::none, route + ": «" + a + "» and «" + b + "» stay two stations");
    };
    if (route == "Chernyshevsk_RTS") {
        const auto* st = line.stations.find("Нижневолжск");
        check(st != nullptr, "Chernyshevsk: Нижневолжск");
        if (!st) return;
        for (const char* park : {"Порт", "ЭЧ", "ППЖТ.2", "ППЖТ1"})
            check(std::find(st->parks.begin(), st->parks.end(), park) != st->parks.end(), std::string("Нижневолжск has its park «") + park + "»");
        check(station("Нижневолжск ЭЧ") == sg::StationId::none && station("Нижневолжск (Порт)") == sg::StationId::none,
              "the parks are no stations of their own");
        check(line.stations.find("Нижневолжск ЭЧ") == st, "a park's own name finds its station");
        bool port = false;
        for (const auto& tr : st->tracks) port = port || (tr.park == "Порт" && tr.number.rfind("Порт ", 0) == 0);
        check(port, "the port's tracks are «Порт N»");
        const auto id = station("Нижневолжск");
        bool section = false;
        for (const auto& sec : in.sections) section = section || (sec.station == id && sec.name.rfind("Порт ", 0) == 0 && sec.name.ends_with("П"));
        check(section, "a port track's section is «Порт NП»");
    }
    if (route == "Pavlovsk_RTS") {
        for (const auto& [place, of] : std::vector<std::pair<std::string, std::string>>{
                 {"Околицы-ПМС", "Околицы"}, {"Павловск ВЧДЭ", "Павловск-I"}})
            check(station(place) == sg::StationId::none && station(of) != sg::StationId::none && line.stations.find(place) == line.stations.find(of),
                  "«" + place + "» is a park of «" + of + "»");
        check(in.section("Околицы:ПМС 1П") != sg::SectionId::none, "the works' base has its tracks at Околицы, «ПМС 1»");
        // A depot's place after a hyphen is its station's park, signals of its own or not (a dispatcher, 2026-12-30).
        check(station("Сеченово-МВПС") == sg::StationId::none && line.stations.find("Сеченово-МВПС") == line.stations.find("Сеченово"),
              "«Сеченово-МВПС» is a park of «Сеченово»");
        check(in.section("Сеченово:МВПС 3ДП") != sg::SectionId::none && in.signal("Сеченово:Д3") != sg::SignalId::none,
              "Сеченово has the depot's tracks, «МВПС 3Д», and its signals");
        // Past its access tracks (2 km past М7, 1.8 km past М5…): no stations, their switches thrown on foot, those on no console.
        for (const auto& [name, count] : std::vector<std::pair<std::string, std::size_t>>{
                 {"п/п Фанерный комбинат", 1}, {"п/п Мебельный комбинат", 3}, {"Немцово В/Ч 38765", 3}, {"п/п ООО", 2}}) {
            const auto works = std::find_if(line.stations.works.begin(), line.stations.works.end(), [&](const auto& w) { return w.name == name; });
            check(station(name) == sg::StationId::none && works != line.stations.works.end() && works->station == "Немцово" && works->switches.size() == count,
                  "«" + name + "» is a works of «Немцово», its switches thrown on foot");
            const auto title = sg::works_title(name, "Немцово");
            check(std::any_of(in.sections.begin(), in.sections.end(), [&](const auto& s) { return s.access == title && s.stretch == sg::StretchId::none; }),
                  "«" + title + "»: its track is known by its name");
        }
        for (const auto* name : {"Немцово:Н3-К1180 м", "Немцово:Н3-К2558 м", "Немцово:Н5-К1180 м", "Немцово:Н5-К2558 м"}) check(has_route(in, name), std::string("a shunting route ") + name);
        for (const auto* name : {"Немцово:М7", "Немцово:М11"}) check(in.signal(name) != sg::SignalId::none, std::string(name) + " stays the station's");
        // The other side of the crossing from М23 (a tester, 2026-12-28): it starts on automatic block.
        const auto m5 = in.signal("Немцово:М5");
        check(m5 != sg::SignalId::none && in.at(m5).kind == sg::SignalKind::shunt, "Немцово: М5 is a shunting signal");
        crossing_of_nemtsovo(line);
        check(std::none_of(in.stretches.begin(), in.stretches.end(), [](const auto& s) { return s.name.find("Фанерный") != std::string::npos; }),
              "no stretch to the works: an access track");
        // The receptions the dispatchers asked for, onto the tracks with no signal for trains at the far end.
        const auto onto = [&](const char* signal, const std::vector<const char*>& tracks) {
            for (const auto* track : tracks) {
                const std::string at = std::string(signal).substr(0, std::string(signal).find(':'));
                const auto* r = in.find_route(in.signal(signal), sg::SignalId::none, in.section(at + ":" + track), sg::RouteKind::train);
                check(r != nullptr && r->next_signal == sg::SignalId::none, std::string(signal) + " receives onto " + track);
            }
        };
        onto("Околицы:НМ32", {"14П", "16П", "18П", "20П", "22П", "24П", "26П"});
        onto("Калачи:НМ1", {"3П"});
        // Over the switches behind НМ8 and the others, as the route's database has them (a dispatcher, 2026-12-30).
        for (const auto* from : {"Боровицкая:ЧМ2", "Боровицкая:ЧМ12"}) onto(from, {"4П", "2АП", "8П"});
    }
    if (route == "Chernyshevsk_RTS")
        check(station("Михаиловское-Депо") == sg::StationId::none && line.stations.find("Михаиловское-Депо") == line.stations.find("Михаиловское"),
              "«Михаиловское-Депо» is a park of «Михаиловское»");
    // One station under two spellings (derive_stations' doubles): one console, either name finds it.
    const auto one = [&](const std::string& a, const std::string& b) {
        const auto* st = line.stations.find(a);
        check(st != nullptr && st == line.stations.find(b), route + ": «" + a + "» and «" + b + "» are one station");
        check((station(a) != sg::StationId::none) != (station(b) != sg::StationId::none), route + ": «" + a + "», «" + b + "»: one of the two names on the line");
    };
    if (route == "Chernyshevsk_RTS") {
        one("Каспийск - Курорт", "Каспийск-Курорт");
        one("Каспийск - Грузовой", "Каспийск-Грузовой");
        one("Рзд. 1412Км", "Рзд. 1412 км");
        apart("Каспийск - Курорт", "Каспийск - Грузовой");
    }
    if (route == "Novokuznetsk") {
        one("Водный", "рзд. Водный");
        one("Космический", "рзд. Космический");
        one("Абагуровский", "рзд. Абагуровский");
        one("Атамановский", "рзд. Атамановский");
    }
    if (route == "Kuban_RTS") {
        apart("Краснодар-1", "Краснодар-2");
        // No departure round a track's exit signal over a park's tracks (testers 2026-12-22: НМIС to
        // «ЧД» offered over the park's 14 or 12 and 12А, round НI); the reception onto 1н stays.
        std::size_t round = 0, onto_1n = 0;
        for (const auto& r : in.routes) {
            if (r.key.rfind("Краснодар-2:НМIС-Витаминкомбинат", 0) == 0) ++round;
            if (r.key == "Краснодар-2:НМIС-1нП") ++onto_1n;
        }
        check(round == 0, "Краснодар-2: no departure from НМIС round НI (" + std::to_string(round) + ")");
        check(onto_1n == 1, "Краснодар-2: НМIС receives onto 1н");
    }
    if (route == "Kievskij_hod_RTS") apart("Москва-Пасс-Киевская", "Москва-Сорт-Киевская");
    if (route == "Uspensk_RTS") apart("Успенская", "Успенская-II");
}

// No stretch from a place back to itself on any installed route (2026-12-20: Kievskij's «Сухиничи-Главные —
// Сухиничи-Главные», «Ямполь — Ямполь» to a crossover out on the line; docs "Stretches"). Each station's
// sections have names of their own (a park's tracks carry its name: «Порт 40П» beside «40П»).
void no_stretch_to_itself(const std::filesystem::path& root) {
    std::error_code ec;
    std::vector<std::string> routes;
    for (const auto& entry : std::filesystem::directory_iterator(root / "ROUTES", ec))
        if (entry.is_directory(ec)) routes.push_back(entry.path().filename().string());
    std::sort(routes.begin(), routes.end());
    std::size_t built = 0;
    for (const auto& name : routes) {
        const auto loaded = load(root, name);
        if (!loaded.line) {
            std::printf("  %s: not built (%s)\n", name.c_str(), loaded.error.c_str());
            continue;
        }
        ++built;
        const auto& in = *loaded.line->infra;
        std::size_t loops = 0;
        for (const auto& stretch : in.stretches)
            if (stretch.a != sg::StationId::none && stretch.a == stretch.b) {
                ++loops;
                std::printf("    %s: %s\n", name.c_str(), stretch.name.c_str());
            }
        std::printf("  %s: %zu places, %zu stretches, %zu from a place back to itself\n", name.c_str(), in.stations.size(), in.stretches.size(), loops);
        check(loops == 0, name + ": no stretch from a place back to itself (" + std::to_string(loops) + ")");
        std::set<std::pair<sg::StationId, std::string>> names;
        std::set<std::string> keys;
        std::size_t twice = 0;
        for (const auto& sec : in.sections) {
            if (sec.station != sg::StationId::none && !names.insert({sec.station, sec.name}).second) {
                ++twice;
                std::printf("    %s: «%s» twice at «%s»\n", name.c_str(), sec.name.c_str(), in.stations[static_cast<std::size_t>(sec.station)].name.c_str());
            }
            if (!keys.insert(sec.key).second) ++twice;
        }
        check(twice == 0, name + ": each station's section names and every key once (" + std::to_string(twice) + " twice)");
        parks_by_name(name, *loaded.line);
        three_yellows_on_route(name, *loaded.line->infra);
        requests_of_the_dispatchers(name, *loaded.line->infra);
        tracks_whole(name, *loaded.line);
        if (std::string(name) == "Pavlovsk_RTS") automatic_station_signals(*loaded.line->infra);
        variant_buttons(*loaded.line->infra, name);
    }
    std::printf("  stretches checked on %zu of %zu installed routes\n", built, routes.size());
}

} // namespace

// A diamond crossing (Infrastructure::crossings, docs "Diamonds"): track 3 and track II made to cross at
// grade between their exit signals (on a real route the derivation finds such a crossing on the
// track; here it is written in). One route over it at a time, the second waits; a train on either
// track holds it; the sections stay as they were.
void test_diamond() {
    auto l = double_track(false, false);
    const auto plain = sg::build_route(l.m.t, l.m.rs);
    sg::RouteTrack::Diamond d;
    d.piece[0] = l.p_3;
    d.at[0] = 500.0;
    d.from[0] = 470.0;
    d.to[0] = 530.0;
    d.piece[1] = l.p_ii;
    d.at[1] = 800.0;
    d.from[1] = 770.0;
    d.to[1] = 830.0;
    d.angle_deg = 8.0;
    l.m.t.diamonds.push_back(d);
    const auto built = sg::build_route(l.m.t, l.m.rs);
    check(plain.ok() && built.ok(), "the line with a diamond builds: " + built.error);
    if (!plain.ok() || !built.ok()) return;
    const auto& in = *built.infra;
    check(built.report.diamonds == 1 && in.crossings.size() == 1 && plain.infra->crossings.empty(), "the diamond is the interlocking's crossing");
    bool cut = in.crossings.size() == 1;
    for (int k = 0; cut && k < 2; ++k) {
        const auto tdb = l.m.t.pieces[d.piece[k]].tdb;
        cut = !in.crossings[0].sides[k].empty();
        for (const auto e : in.crossings[0].sides[k])
            for (const auto& span : built.binding.pieces.at(tdb))
                if (span.edge == e) cut = cut && span.from >= d.from[k] - 1.0 && span.to <= d.to[k] + 1.0;
    }
    check(cut, "each side is the track's edges within its span, cut at its ends");
    std::set<std::string> before, after;
    for (const auto& s : plain.infra->sections) before.insert(s.key);
    for (const auto& s : in.sections) after.insert(s.key);
    check(before == after, "the sections are the same as with no diamond");
    same_graph(in, sg::RouteBuildOptions{}.search, "a line with a diamond");
    const auto n = in.signal("А:Н"), nd = in.signal("А:НД");
    const auto* over_3 = in.find_route(n, sg::SignalId::none, in.section("А:3П"), sg::RouteKind::train);
    const auto* over_ii = in.find_route(nd, sg::SignalId::none, in.section("А:IIП"), sg::RouteKind::train);
    check(over_3 && over_ii, "Н → 3П and НД → IIП are routes");
    if (!over_3 || !over_ii) return;
    check(in.crossings_of(static_cast<sg::RouteId>(over_3 - in.routes.data())).size() == 1 &&
              in.crossings_of(static_cast<sg::RouteId>(over_ii - in.routes.data())).size() == 1,
          "both run over the diamond, each over its own side");
    sg::World world(built.infra, sg::game_settings(), 7);
    const auto station = in.station("А");
    world.set_control(station, sg::Control::dsp, 1);
    sg::Field field;
    sg::TickOutput out;
    world.tick(field, out);
    std::uint64_t next_id = 1;
    const auto ask = [&](const sg::SignalId start, const std::string& track) {
        sg::Command c;
        c.id = next_id++;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::SetRoute{start, sg::RouteEnd{sg::SignalId::none, in.section(track)}, sg::RouteKind::train, true, false};
        world.submit(c);
        world.tick(field, out);
        return out.replies.empty() ? sg::Reply{} : out.replies[0];
    };
    const auto standing = [&](const sg::SignalId start) {
        const auto* inst = world.state().from_signal(in, start);
        return inst && (inst->phase == sg::Phase::open || inst->phase == sg::Phase::locked_full || inst->phase == sg::Phase::throwing);
    };
    const auto first = ask(n, "А:3П");
    check(first.outcome == sg::Outcome::done, "Н → 3П is set");
    for (int i = 0; i < 40; ++i) world.tick(field, out);
    const auto second = ask(nd, "А:IIП");
    const auto words = sg::describe(second.reasons, in, &world.state());
    // A console's route is refused, as over a section another route holds.
    check(second.outcome == sg::Outcome::refused && !standing(nd), "НД → IIП over the other track of the diamond is refused: " + words);
    check(words.find("враждебный маршрут Н → 3П") != std::string::npos, "the reason names the route that holds the diamond: " + words);
    for (int i = 0; i < 20; ++i) world.tick(field, out);
    check(!standing(nd) && world.state().signals[ix(nd)].shown == sg::Aspect::red, "НД stays closed while Н → 3П stands");
    // Н → 3П cancelled: НД → IIП, queued, is set.
    if (const auto* inst = world.state().from_signal(in, n)) {
        sg::Command c;
        c.id = next_id++;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::CancelRoute{inst->id};
        world.submit(c);
    }
    for (int i = 0; i < 120; ++i) world.tick(field, out);
    const auto again = ask(nd, "А:IIП");
    for (int i = 0; i < 40; ++i) world.tick(field, out);
    check(world.state().from_signal(in, n) == nullptr && again.outcome == sg::Outcome::done && standing(nd),
          "with Н → 3П cancelled, НД → IIП takes the diamond");
    // A train come onto track 3's side of it: НД closes.
    sg::TrainExtent on_3;
    on_3.train = sg::TrainId{2002};
    on_3.number = "2002";
    on_3.kind = 1;
    on_3.dir = +1;
    on_3.standing = true;
    for (double at = 490.0; at <= 515.0; at += 5.0)
        if (const auto e = built.binding.edge_at(l.m.t.pieces[l.p_3].tdb, at);
            e != sg::no_edge && std::find(on_3.edges.begin(), on_3.edges.end(), e) == on_3.edges.end())
            on_3.edges.push_back(e);
    field.extents = {on_3};
    for (int i = 0; i < 5; ++i) world.tick(field, out);
    check(world.state().signals[ix(nd)].shown == sg::Aspect::red, "a train on the other track of the diamond closes НД");
    // The server's own route over the other side waits while the train stands there, and is set once it is gone.
    sg::World fresh(built.infra, sg::game_settings(), 9);
    fresh.tick(field, out);
    sg::Command c;
    c.id = 1;
    c.actor = sg::Actor{0, 0, sg::Role::server};
    c.body = sg::SetRoute{nd, sg::RouteEnd{sg::SignalId::none, in.section("А:IIП")}, sg::RouteKind::train, true, false};
    fresh.submit(c);
    fresh.tick(field, out);
    const auto under = out.replies.empty() ? sg::Reply{} : out.replies[0];
    const auto under_words = sg::describe(under.reasons, in, &fresh.state());
    check(under.outcome == sg::Outcome::queued, "the server's НД → IIП waits while a train stands on the diamond's other track: " + under_words);
    check(under_words.find("секция 3П занята (поезд 2002)") != std::string::npos,
          "the reason names the other track's section and the train: " + under_words);
    field.extents.clear();
    for (int i = 0; i < 40; ++i) fresh.tick(field, out);
    const auto* got = fresh.state().from_signal(in, nd);
    check(got && got->phase != sg::Phase::waiting, "the train gone, it is set");
}

// A train signal's white lens its heads' type names do not say is read from the route's sigcfg
// (sg::add_white_lenses, rules 16: the invitation is asked only where the mast has that lens). The
// types as the routes' own are: T_Head_YR_Gx_N has a white lens under its green and a route indicator's
// small lamps, T_Head_YR_G_N the indicator alone, T_Head_YRY is an additional entry signal's yellow,
// red, yellow.
void test_white_lenses() {
    const auto config = formats::parse_signal_config(R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 6
	LightsTabEntry ( "Red Light" colour ( 255 255 20 28 ) )
	LightsTabEntry ( "Yellow Light" colour ( 255 255 142 13 ) )
	LightsTabEntry ( "Green Light" colour ( 255 0 255 130 ) )
	LightsTabEntry ( "White Light" colour ( 255 215 243 255 ) )
	LightsTabEntry ( "Blue Light" colour ( 255 31 117 254 ) )
	LightsTabEntry ( "Route Light" colour ( 255 255 215 183 ) )
)
SignalTypes ( 6
	SignalType ( "T_Head_YR_Gx_N"
		SignalFnType ( NORMAL )
		SignalLights ( 5
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Green Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "Route Light" Position ( 0.1 1.5 0 ) Radius ( 0.048 ) )
			SignalLight ( 4 "White Light" Position ( 0 2.1 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 4 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "T_Head_YR_G_N"
		SignalFnType ( NORMAL )
		SignalLights ( 4
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Green Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "Route Light" Position ( 0.1 1.5 0 ) Radius ( 0.048 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 3 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "T_Head_YRY"
		SignalFnType ( NORMAL )
		SignalLights ( 3
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Yellow Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 1
			SignalDrawState ( 0 "Stop" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Stop" )
			SignalAspect ( RESTRICTING "Stop" )
		)
	)
	SignalType ( "T_Small_WB"
		SignalFnType ( NORMAL )
		SignalLights ( 2
			SignalLight ( 0 "White Light" Position ( 0 1 0 ) Radius ( 0.3 ) )
			SignalLight ( 1 "Blue Light" Position ( 0 0.7 0 ) Radius ( 0.3 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Blue" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Blue" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "T_Head_I"
		SignalFnType ( DISTANCE )
		SignalLights ( 1
			SignalLight ( 0 "White Light" Position ( 0 1.8 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 1
			SignalDrawState ( 0 "White" DrawLights ( 1 DrawLight ( 0 SignalFlags ( FLASHING ) ) ) )
		)
		SignalAspects ( 1
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "T_Head_Route_1"
		SignalFnType ( INFO )
		SignalLights ( 1
			SignalLight ( 0 "Route Light" Position ( 0 4 0 ) Radius ( 0.048 ) )
		)
		SignalDrawStates ( 1
			SignalDrawState ( 0 "On" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 1
			SignalAspect ( CLEAR_2 "On" )
		)
	)
)
)");
    check(config.ok() && config.types.size() == 6, "the white lenses' sigcfg parses: " + config.error);
    formats::TrackDatabase tdb;
    const auto item = [&](const char* type) {
        formats::TrackItem made;
        made.kind = formats::TrackItemKind::signal;
        made.name = type;
        tdb.items.push_back(made);
        return static_cast<std::uint32_t>(tdb.items.size() - 1);
    };
    sg::RouteTrack track;
    const auto placed = [&](const std::uint32_t piece, const double offset, const int dir, const std::string& lenses, std::vector<std::uint32_t> items) {
        sg::RouteTrack::Signal s;
        s.piece = piece;
        s.offset = offset;
        s.dir = dir;
        s.lenses = lenses;
        s.items = std::move(items);
        track.signals.push_back(std::move(s));
    };
    // Each on a piece of its own: nothing stands beside it.
    const auto mast = [&](const std::string& lenses, std::vector<std::uint32_t> items) {
        placed(static_cast<std::uint32_t>(track.signals.size()), 0.0, +1, lenses, std::move(items));
    };
    mast("ЖКЗ", {item("T_Head_YR_Gx_N")});                   // 0: the white lens the name does not say
    mast("ЖКЖ", {item("T_Head_YRY")});                       // 1: an additional entry signal, no white lens
    mast("ЖКЗ", {item("T_Head_YR_G_N")});                    // 2: a route indicator's lamps alone
    mast("ЗЖКБ", {item("t_head_yr_gx_n")});                  // 3: the white among its letters already
    mast("", {item("T_Head_YR_Gx_N")});                      // 4: no letters read
    mast("СБ", {item("T_Small_WB")});                        // 5: a shunting signal
    mast("ЖКЖ", {item("T_Head_YRY"), item("T_Small_WB")});   // 6: a shunting head with the white on the same mast
    mast("ЖКЖ", {item("T_Head_YRY"), item("T_Missing"), 99}); // 7: a type sigcfg has not, an item that is not there
    mast("ЖКЗ", {item("t_head_YR_GX_n")});                   // 8: the type's name in another case
    // The white lens standing apart: a head of one white lamp (the routes' T_Head_I), a signal item of
    // its own beside the mast's.
    placed(100, 250.0, +1, "ЖКЖ", {item("T_Head_YRY")});     // 9: its white head 1.3 m along the piece
    placed(100, 251.3, +1, "Б", {item("T_Head_I")});         // 10
    placed(101, 250.0, +1, "ЖКЖ", {item("T_Head_YRY")});     // 11: the white head beside it faces the other way
    placed(101, 251.3, -1, "Б", {item("T_Head_I")});         // 12
    placed(102, 250.0, +1, "ЖКЖ", {item("T_Head_YRY")});     // 13: the white head 12 m along
    placed(102, 262.0, +1, "Б", {item("T_Head_I")});         // 14
    placed(103, 250.0, +1, "ЖКЖ", {item("T_Head_YRY")});     // 15: the white head of another piece
    placed(104, 251.3, +1, "Б", {item("T_Head_I")});         // 16
    placed(105, 250.0, -1, "ЖКЖ", {item("T_Head_YRY")});     // 17: a shunting signal and a route indicator beside it
    placed(105, 248.0, -1, "СБ", {item("T_Small_WB")});      // 18
    placed(105, 252.0, -1, "", {item("T_Head_Route_1")});    // 19
    placed(106, 250.0, -1, "ЖКЖ", {item("T_Head_YRY")});     // 20: beside it a signal of a white and a blue head
    placed(106, 247.0, -1, "СБ", {item("T_Head_I"), item("T_Small_WB")}); // 21
    sg::add_white_lenses(track, tdb, config);
    const auto lenses = [&](const std::size_t i) { return track.signals[i].lenses; };
    check(lenses(0) == "ЖКЗБ", "a white lens the type's name does not say is added below the others: " + lenses(0));
    check(lenses(1) == "ЖКЖ", "yellow, red, yellow stays without one: " + lenses(1));
    check(lenses(2) == "ЖКЗ", "a route indicator's small lamps are no lens: " + lenses(2));
    check(lenses(3) == "ЗЖКБ", "letters with the white already are left as they are: " + lenses(3));
    check(lenses(4).empty(), "a signal with no letters read gets none: " + lenses(4));
    check(lenses(5) == "СБ", "a shunting signal is left as it is: " + lenses(5));
    check(lenses(6) == "ЖКЖБ", "a white lens of another head on the mast counts: " + lenses(6));
    check(lenses(7) == "ЖКЖ", "an unknown type and an item that is not there add nothing: " + lenses(7));
    check(lenses(8) == "ЖКЗБ", "the type is found whatever the case of its name: " + lenses(8));
    check(lenses(9) == "ЖКЖБ" && lenses(10) == "Б", "a white head beside the mast, on its piece and facing its way, is the mast's lens: " + lenses(9));
    check(lenses(11) == "ЖКЖ", "a white head facing the other way is not: " + lenses(11));
    check(lenses(13) == "ЖКЖ", "nor one 12 m along: " + lenses(13));
    check(lenses(15) == "ЖКЖ", "nor one of another piece: " + lenses(15));
    check(lenses(17) == "ЖКЖ", "a shunting signal and a route indicator beside the mast are no lens of it: " + lenses(17));
    check(lenses(20) == "ЖКЖ", "nor the white lamp of a signal that has a blue one: " + lenses(20));
    // The interlocking's question by those letters (rules 16).
    sg::Signal with, without, unread;
    with.lenses = lenses(0);
    without.lenses = lenses(1);
    check(sg::invitation_light(with) && !sg::invitation_light(without) && sg::invitation_light(unread),
          "the invitation's light by the letters: there, not there, not refused where no letters were read");
}

// A scissors crossover: two crossovers between two tracks that cross each other on a diamond. Its joints cut the track
// between a crossover's two switches, and they were thrown each by itself (Успенская's 186, 188, 190, 192; a dispatcher
// among the testers, 2027-01-01). `over`: the plus of the fourth switch goes over the crossing, as one of them may on a
// map; it stands along its track all the same. `slip`: the two ways across are the tracks' own, no crossovers.
//
//   ─Н───<one>──<three>──Ч1─[1П]─Н1──Ч─
//             ╲╱
//             ╱╲
//   ─НД──<two>──<four>───Ч2─[2П]─Н2──ЧД─
void test_scissors() {
    using F = sg::SignalFunction;
    struct Made {
        Maker m;
        std::array<std::uint32_t, 4> sw{};
        std::uint32_t along = 0; // the lower track's piece between its two switches
    };
    const auto make = [](const bool over, const double apart = 50.0) {
        Made out;
        auto& m = out.m;
        const auto one = m.sw(1000, 0), two = m.sw(1000, 5), three = m.sw(1000 + apart, 0), four = m.sw(1000 + apart, 5);
        out.sw = {one, two, three, four};
        const auto p_w1 = m.piece(m.end(0, 0), 0, one, 0), p_w2 = m.piece(m.end(0, 5), 0, two, 0);
        const auto a = m.piece(one, 1, three, 1), b = out.along = m.piece(two, 1, four, over ? 2 : 1);
        const auto c = m.piece(one, 2, four, over ? 1 : 2), d = m.piece(two, 2, three, 2);
        const auto p_e1 = m.piece(three, 0, m.end(4000, 0), 0), p_e2 = m.piece(four, 0, m.end(4000, 5), 0);
        sg::RouteTrack::Diamond cross;
        cross.piece[0] = c;
        cross.piece[1] = d;
        for (int k = 0; k < 2; ++k) {
            cross.at[k] = apart / 2;
            cross.from[k] = apart / 2 - 10.0;
            cross.to[k] = apart / 2 + 10.0;
        }
        cross.angle_deg = 11.0;
        m.t.diamonds.push_back(cross);
        const auto st = m.station("Т");
        for (const auto& [west, east, h, ch, track] : {std::tuple{p_w1, p_e1, "Н", "Ч", "1"}, std::tuple{p_w2, p_e2, "НД", "ЧД", "2"}}) {
            m.signal(west, 900, +1, h, F::entry);
            m.signal(east, 100, -1, std::string("Ч") + track, F::exit);
            m.signal(east, 900, +1, std::string("Н") + track, F::exit);
            m.signal(east, 1200, -1, ch, F::entry);
            m.area(st, west, 900, 1000);
            m.area(st, east, 0, 1200);
            m.track(st, track, east, 100, 900);
        }
        for (const auto p : {a, b, c, d}) m.whole(st, p);
        sg::find_crossovers(m.t);
        return out;
    };
    for (const bool over : {false, true}) {
        const std::string what = over ? "scissors, a plus over the crossing: " : "scissors: ";
        const auto x = make(over);
        check(x.m.t.crossovers.size() == 2, what + "its two crossovers found (" + std::to_string(x.m.t.crossovers.size()) + ")");
        for (std::size_t k = 0; k < 4; ++k) check(x.m.t.nodes[x.sw[k]].turned == (over && k == 3), what + "only the switch with its plus over the crossing is turned");
        const auto built = sg::build_route(x.m.t, x.m.rs);
        check(built.ok(), what + "builds: " + built.error);
        if (!built.ok()) continue;
        const auto& in = *built.infra;
        std::array<sg::SwitchId, 4> id{};
        id.fill(sg::SwitchId::none);
        for (std::size_t i = 0; i < in.switches.size(); ++i)
            for (std::size_t k = 0; k < 4; ++k)
                if (built.binding.switch_junction[i] == x.m.t.nodes[x.sw[k]].tdb) id[k] = static_cast<sg::SwitchId>(i);
        if (std::find(id.begin(), id.end(), sg::SwitchId::none) != id.end()) {
            check(false, what + "the switches are there");
            continue;
        }
        check(in.crossings.size() == 1 && in.crossovers.size() == 2, what + "its crossing and its crossovers in the interlocking");
        check(in.at(id[0]).pair == id[3] && in.at(id[3]).pair == id[0] && in.at(id[1]).pair == id[2] && in.at(id[2]).pair == id[1], what + "each crossover's two switches are a pair");
        check(built.binding.switch_ways[ix(id[3])][0] == x.m.t.pieces[x.along].tdb, what + "the fourth's plus is along its track, in the game too");
        // A turned switch's rails stay as they lie: its straight way is the one over the crossing, a train along the track
        // turns off at it, as it did before.
        for (std::size_t k = 0; k < 4; ++k) {
            const bool turned = over && k == 3;
            check(in.diverges(id[k], true) == !turned && in.diverges(id[k], false) == turned, what + "a train turns off where the rails do");
        }
        const auto *straight = in.find_route(in.signal("Т:Н"), sg::SignalId::none, in.section("Т:1П"), sg::RouteKind::train), *off = in.find_route(in.signal("Т:Н"), sg::SignalId::none, in.section("Т:2П"), sg::RouteKind::train);
        const auto *beside = in.find_route(in.signal("Т:НД"), sg::SignalId::none, in.section("Т:2П"), sg::RouteKind::train);
        check(straight && !straight->diverging && beside && beside->diverging == over, what + "along the tracks no train turns off but at the turned switch");
        check(off && off->diverging, what + "over the crossover it does");
        same_graph(in, {}, what + "its text");
        std::shared_ptr<sg::Infrastructure> back;
        const auto value = sg::infrastructure_value(in, {});
        check(sg::infrastructure_from(value, back).empty() && back && back->crossovers == in.crossovers, what + "its crossovers read back");
        for (const int wrong : {0, 1}) {
            auto broken = value;
            for (auto& [key, list] : broken.members)
                if (key == "crossovers") {
                    if (wrong == 0) list.items[0].items.resize(1);
                    else list.items[0].items[1] = list.items[0].items[0];
                }
            std::shared_ptr<sg::Infrastructure> none;
            check(!sg::infrastructure_from(broken, none).empty() && !none, what + "a broken crossover is refused");
        }
        // Thrown by hand: both go over, the other crossover stays.
        sg::World world(built.infra, sg::game_settings(), 7);
        world.set_control(in.station("Т"), sg::Control::dsp, 1);
        sg::Field field;
        sg::TickOutput out;
        world.tick(field, out);
        sg::Command c;
        c.id = 1;
        c.actor = sg::Actor{1, 1, sg::Role::dsp};
        c.body = sg::ThrowSwitch{id[0], true, false};
        world.submit(c);
        world.tick(field, out);
        check(!out.replies.empty() && out.replies[0].outcome == sg::Outcome::done, what + "the first switch is thrown by hand");
        for (int i = 0; i < 200; ++i) world.tick(field, out);
        const auto stands = [&](const sg::SwitchId s) { return world.state().switches[ix(s)].position; };
        check(stands(id[0]) == sg::Position::minus && stands(id[3]) == sg::Position::minus, what + "the other end of its crossover goes with it");
        check(stands(id[1]) == sg::Position::plus && stands(id[2]) == sg::Position::plus, what + "the other crossover stays");
    }
    // None of these is a crossover's: its tracks too far apart along the line, or a track itself over the crossing.
    check(make(false, 400.0).m.t.crossovers.empty() && make(true, 400.0).m.t.crossovers.empty(), "scissors: two switches 400 m apart are no crossover");
    {
        auto x = make(false);
        for (const auto s : x.sw) std::swap(x.m.t.nodes[s].pieces[1], x.m.t.nodes[s].pieces[2]);
        sg::find_crossovers(x.m.t);
        check(x.m.t.crossovers.empty() && std::none_of(x.m.t.nodes.begin(), x.m.t.nodes.end(), [](const auto& n) { return n.turned; }),
              "scissors: with every plus over the crossing its switches are left as they are");
    }
}

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    ui::set_ui_language(ui::UiLanguage::russian);
    if (argc > 2 && std::string(argv[1]) == "--report") {
        std::string route = "Kuban_RTS";
        sg::RouteBuildOptions options;
        std::vector<std::string> stations;
        bool route_given = false;
        for (int i = 3; i < argc; ++i) {
            const std::string a = argv[i];
            if (a == "--slack" && i + 1 < argc) options.search.variant_slack = static_cast<std::uint32_t>(std::atoi(argv[++i]));
            else if (a == "--variants" && i + 1 < argc) options.search.max_variants = static_cast<std::uint32_t>(std::atoi(argv[++i]));
            else if (!route_given) {
                route = a;
                route_given = true;
            } else stations.push_back(a);
        }
        const auto loaded = load(core::utf8_path(argv[2]), route, options);
        if (!loaded.line) {
            std::fprintf(stderr, "%s\n", loaded.error.c_str());
            return 1;
        }
        print_report(loaded, route);
        for (const auto& name : stations) print_station(*loaded.line, name);
        return 0;
    }
    test_station();
    test_park_on_stretch();
    test_two_spellings();
    test_three_yellows();
    test_open_ends();
    test_open_ends_behind_switches();
    test_signal_behind_a_switch();
    test_depot_signals();
    test_access_track();
    test_works_without_tracks();
    test_access_marker();
    test_works_by_two_tracks();
    test_trap_switches();
    test_plain_sections();
    test_joint_past_a_retarder();
    test_diamond();
    test_scissors();
    test_rules5();
    test_variants();
    test_wye();
    test_wye_by_names();
    test_repairs();
    test_overlapping_areas();
    test_names();
    test_world();
    test_occupancy();
    test_way();
    test_way_inside_a_route();
    test_text();
    test_blocks();
    test_semi_automatic_block();
    test_four_aspect_block();
    test_white_lenses();
    test_wire();
    test_shunting_on_automatic();
    test_level_crossings();
    test_crossing_watch();
    if (argc > 1) {
        content(core::utf8_path(argv[1]));
        triangles_on_route(core::utf8_path(argv[1]));
    }
    if (failures == 0) std::printf("signalling route: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
