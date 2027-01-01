// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The station diagram's builder (diagram/builder.hpp, stage 1a of
// docs/native-signalling-implementation.md): synthetic stations (through,
// junction, terminal, a hump's ladder) laid out with no crossing the track
// does not force and the main tracks I/II between the others; edits that
// stay true when the station is built again and one whose object is gone
// reported; the author's section names; a park's view with stubs to its
// neighbours; the layout read back by the consoles' reader; a double slip
// (английская стрелка) drawn as one symbol, the level piece behind it joined
// at both its ends, no crossing but its centre; a hump's bowl drawn at the
// station's scale (each track at least 0.75 of a column to 90 m); two tracks
// side by side on the ground with no empty row between them where a line may
// step at a switch, and why a row stays where none may.
//
// With a game folder (argv[1]): Краснодар-1 on Kuban laid out with no hand
// edits (every switch and track, both real crossings kept, no bad switch,
// its size, time and its parks' labels within bounds, its sorting park 19-24
// at the station's scale), and every station of
// Kuban and Uspensk (Kuban's with no bad switch); Kuban's consoles where
// the testers found faults (2026-12-21: Ведмидивка, Староминская-Тимашевская,
// Титаровка, the platforms); on Chernyshevsk no place with tracks and no
// switch taken for a station («Снятая К/С Лопухи»).

#include "crash_stack.hpp"

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/diagram/builder.hpp>
#include <openrts/diagram/layout.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/signalling/derive_stations.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

using namespace openrts;
using diagram::SignalKind;
using diagram::Slice;

int failures = 0;
// The last check passed, for a crash's report (CI's Windows runner crashed in this test with
// nothing printed, 2026-12-21; it did not crash here).
int checks_done = 0;
std::string last_check;

void check(const bool ok, const std::string& what) {
    ++checks_done;
    last_check = what;
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

// A slice written by hand: nodes at metres, pieces as polylines between them.
struct Maker {
    Slice s;
    std::uint32_t next_tdb = 1;
    std::uint32_t next_uid = 100;
    std::array<std::uint32_t, 4> scissors{}; // scissors_station's switches

    std::uint32_t node(const Slice::Node::Kind kind, const double x, const double z, const std::string& beyond = {}) {
        Slice::Node n;
        n.kind = kind;
        n.x = x;
        n.z = z;
        n.beyond = beyond;
        if (kind == Slice::Node::Kind::switch_) {
            n.tdb = next_tdb++;
            n.uid = next_uid++;
        }
        s.nodes.push_back(n);
        return static_cast<std::uint32_t>(s.nodes.size() - 1);
    }
    std::uint32_t sw(const double x, const double z) { return node(Slice::Node::Kind::switch_, x, z); }
    std::uint32_t end(const double x, const double z) { return node(Slice::Node::Kind::end, x, z); }
    std::uint32_t cut(const double x, const double z, const std::string& beyond) { return node(Slice::Node::Kind::cut, x, z, beyond); }

    int track(const std::string& number, const bool main = false, const std::string& park = {}) {
        s.tracks.push_back({number, park, {}, main, false});
        if (!park.empty() && std::find(s.parks.begin(), s.parks.end(), park) == s.parks.end()) s.parks.push_back(park);
        return static_cast<int>(s.tracks.size() - 1);
    }

    // A piece from a to b through `via`; its node ports: `pa`, `pb` (0 stem, 1 plus, 2 minus).
    std::uint32_t edge(const std::uint32_t a, const int pa, const std::uint32_t b, const int pb, const int track = -1,
                       const std::vector<std::array<double, 2>>& via = {}) {
        Slice::Edge e;
        e.a = a;
        e.b = b;
        e.line.push_back({s.nodes[a].x, s.nodes[a].z});
        for (const auto& p : via) e.line.push_back(p);
        e.line.push_back({s.nodes[b].x, s.nodes[b].z});
        for (std::size_t i = 1; i < e.line.size(); ++i)
            e.length += std::hypot(e.line[i][0] - e.line[i - 1][0], e.line[i][1] - e.line[i - 1][1]);
        e.tdb = next_tdb++;
        e.from = 0.0;
        e.to = e.length;
        e.track = track;
        if (track >= 0) e.parts.push_back({track, 0.0, e.length});
        s.edges.push_back(e);
        const auto id = static_cast<std::uint32_t>(s.edges.size() - 1);
        s.nodes[a].edges[pa] = id;
        s.nodes[b].edges[pb] = id;
        return id;
    }

    void signal(const std::uint32_t edge, const double at, const int dir, const std::string& name, const SignalKind kind,
                const std::string& lenses = "ЖЗКБ") {
        Slice::Signal g;
        g.edge = edge;
        g.at = at;
        g.dir = dir;
        g.name = name;
        g.kind = kind;
        g.lenses = lenses;
        s.signals.push_back(g);
    }
};

// The row a track's number stands on.
std::optional<double> track_row(const diagram::Layout& layout, const std::string& number) {
    for (const auto& l : layout.track_labels)
        if (l.text == number) return l.at.y;
    return std::nullopt;
}

void expect_clean(const diagram::BuildResult& built, const std::string& name) {
    const auto& r = built.report;
    check(r.switches_placed == r.switches, name + ": every switch placed");
    check(r.tracks_placed == r.tracks, name + ": every track placed (" + std::to_string(r.tracks_placed) + "/" + std::to_string(r.tracks) + ")");
    check(r.signals_placed == r.signals, name + ": every signal placed");
    check(r.extra_crossings == 0, name + ": no crossing the track does not force (" + std::to_string(r.extra_crossings) + ")");
    check(r.overlaps == 0, name + ": no pieces over one another (" + std::to_string(r.overlaps) + ")");
    check(r.bad_switches == 0, name + ": every switch's ways part (" + std::to_string(r.bad_switches) + ")");
    check(r.whole.overlaps == 0, name + ": no labels overlap at 1920 × 1080 (" + std::to_string(r.whole.overlaps) + ")");
    // Read back as the consoles read their layouts.
    const auto text = diagram::write_layout(built.layout, &built.source, name);
    const auto back = diagram::parse_layout(text);
    check(back.ok(), name + ": its layout reads back: " + back.error);
    if (back.ok()) {
        check(back.layout->tracks.size() == built.layout.tracks.size(), name + ": the same pieces read back");
        check(back.layout->switches.size() == built.layout.switches.size(), name + ": the same switches read back");
        check(back.layout->signals.size() == built.layout.signals.size(), name + ": the same signals read back");
    }
}

// A double-track through station: main I (odd, west to east) and II, track 3
// south of I, track 4 north of II, a crossover I–II at each end.
Maker through_station(const bool with_track_6 = false) {
    Maker m;
    const int tI = m.track("I", true), tII = m.track("II", true), t3 = m.track("3"), t4 = m.track("4");
    const auto cIw = m.cut(-900, 0, "Западная"), cIe = m.cut(900, 0, "Восточная");
    const auto cIIw = m.cut(-900, 5, "Западная"), cIIe = m.cut(900, 5, "Восточная");
    // On I: the crossover's switch, then track 3's; on II the same mirrored.
    const auto x1 = m.sw(-600, 0), s3w = m.sw(-450, 0), s3e = m.sw(450, 0), x3 = m.sw(600, 0);
    const auto x2 = m.sw(-560, 5), s4w = m.sw(-420, 5), s4e = m.sw(420, 5), x4 = m.sw(560, 5);
    const auto eIw = m.edge(cIw, 0, x1, 0);
    m.edge(x1, 1, s3w, 0);
    const auto eI = m.edge(s3w, 1, s3e, 1, tI);
    m.edge(s3e, 0, x3, 1);
    const auto eIe = m.edge(x3, 0, cIe, 0);
    const auto e3 = m.edge(s3w, 2, s3e, 2, t3, {{-400, -5}, {400, -5}});
    m.edge(cIIw, 0, x2, 1);
    m.edge(x2, 0, s4w, 0);
    const auto eII = m.edge(s4w, 1, s4e, 1, tII);
    m.edge(s4e, 0, x4, 0);
    const auto eIIe = m.edge(x4, 1, cIIe, 0);
    std::uint32_t e4 = 0;
    if (with_track_6) {
        // A siding off track 4: the station grows, the edits must still hold.
        const int t6 = m.track("6");
        const auto s6 = m.sw(-300, 10);
        const auto end6 = m.end(200, 15);
        e4 = m.edge(s4w, 2, s6, 0, t4, {{-370, 10}});
        m.edge(s6, 1, s4e, 2, t4, {{370, 10}});
        m.edge(s6, 2, end6, 0, t6, {{-250, 15}});
    } else
        e4 = m.edge(s4w, 2, s4e, 2, t4, {{-370, 10}, {370, 10}});
    m.edge(x1, 2, x2, 2);
    m.edge(x4, 2, x3, 2);
    // Entry signals at the cuts (odd on I eastward, even on II westward), exits at the tracks' ends.
    m.signal(eIw, 10, +1, "Н", SignalKind::entry);
    m.signal(eIIe, m.s.edges[eIIe].length - 10, -1, "Ч", SignalKind::entry);
    m.s.nodes[cIw].signal = 0;
    m.s.nodes[cIIe].signal = 1;
    m.signal(eI, m.s.edges[eI].length - 20, +1, "НI", SignalKind::exit);
    m.signal(e3, m.s.edges[e3].length - 20, +1, "Н3", SignalKind::exit);
    m.signal(eII, 20, -1, "ЧII", SignalKind::exit);
    m.signal(e4, 20, -1, "Ч4", SignalKind::exit);
    m.signal(eI, 20, -1, "ЧI", SignalKind::exit);
    m.signal(eII, m.s.edges[eII].length - 20, +1, "НII", SignalKind::exit);
    (void)eIe;
    return m;
}

// A junction station: from the west a single line, past the station two
// lines, to the north-east and the south-east; track 3 alongside.
Maker junction_station() {
    Maker m;
    const int tI = m.track("I", true), t3 = m.track("3");
    const auto cw = m.cut(-900, 0, "Западная");
    const auto cne = m.cut(1200, 300, "Северная");
    const auto cse = m.cut(1200, -300, "Южная");
    const auto s1 = m.sw(-400, 0), s2 = m.sw(400, 0), sj = m.sw(700, 0);
    const auto ew = m.edge(cw, 0, s1, 0);
    m.edge(s1, 1, s2, 1, tI);
    m.edge(s1, 2, s2, 2, t3, {{-350, -5}, {350, -5}});
    m.edge(s2, 0, sj, 0);
    const auto en = m.edge(sj, 1, cne, 0, -1, {{900, 60}});
    const auto es = m.edge(sj, 2, cse, 0, -1, {{900, -60}});
    m.signal(ew, 10, +1, "Н", SignalKind::entry);
    m.signal(en, m.s.edges[en].length - 10, -1, "ЧС", SignalKind::entry);
    m.signal(es, m.s.edges[es].length - 10, -1, "ЧЮ", SignalKind::entry);
    m.s.nodes[cw].signal = 0;
    m.s.nodes[cne].signal = 1;
    m.s.nodes[cse].signal = 2;
    return m;
}

// A terminal: from the west a line into a fan of four dead-end tracks.
Maker terminal_station() {
    Maker m;
    const auto cw = m.cut(-800, 0, "Западная");
    const auto a = m.sw(-300, 0), b = m.sw(-250, -5), c = m.sw(-250, 5);
    const auto ew = m.edge(cw, 0, a, 0);
    m.edge(a, 2, b, 0, -1, {{-280, -5}});
    m.edge(a, 1, c, 0, -1, {{-280, 5}});
    const double zs[4] = {-10, -5, 5, 10};
    const std::uint32_t from[4] = {b, b, c, c};
    const int port[4] = {2, 1, 2, 1};
    for (int i = 0; i < 4; ++i) {
        const int t = m.track(std::to_string(i + 1));
        const auto e = m.end(400, zs[i]);
        m.edge(from[i], port[i], e, 0, t, {{-200, zs[i]}});
    }
    m.signal(ew, 10, +1, "Н", SignalKind::entry);
    m.s.nodes[cw].signal = 0;
    return m;
}

// A hump's bowl: a lead from the west, a ladder of switches running down to
// the south-east, each sending one track on east at its own row.
Maker hump_station() {
    Maker m;
    const auto cw = m.cut(-600, 0, "Горка");
    std::uint32_t prev = m.sw(-200, 0);
    const auto lead = m.edge(cw, 0, prev, 0);
    for (int k = 0; k < 5; ++k) {
        const int t = m.track(std::to_string(k + 1), false, "Сортировочный парк");
        m.edge(prev, 1, m.end(900, -5.0 * k), 0, t);
        if (k < 4) {
            const auto next = m.sw(-200 + 45.0 * (k + 1), -5.0 * (k + 1));
            m.edge(prev, 2, next, 0);
            prev = next;
        } else {
            const int t6 = m.track("6", false, "Сортировочный парк");
            m.edge(prev, 2, m.end(900, -25.0), 0, t6, {{-200 + 45.0 * 5, -25.0}});
        }
    }
    m.signal(lead, 10, +1, "М1", SignalKind::shunt, "БС");
    return m;
}

// A throat off a main line, as Краснодар-1's 25 and 37-55: a way of 255 m with a signal to a ladder of
// five switches, each sending a track off by its minus and going on by its plus, 45 m apart but for the
// third, 152 m past the second with a signal between them (a line of its own by its length).
struct LadderStation {
    Maker m;
    std::vector<std::uint32_t> ladder; // its switches' nodes, in order
    std::uint32_t joint = 1;           // the signal between two of them is past this one (by number, from 0)
};

LadderStation ladder_station(const int switches = 5) {
    LadderStation st;
    auto& m = st.m;
    const int tI = m.track("I", true);
    const auto cw = m.cut(-900, 0, "Западная"), ce = m.cut(1500, 0, "Восточная");
    const auto a = m.sw(-700, 0);
    const auto ew = m.edge(cw, 0, a, 0);
    m.edge(a, 1, ce, 0, tI);
    const double xs[5] = {-445, -400, -248, -203, -158};
    std::uint32_t before = a;
    for (int k = 0; k < switches; ++k) {
        const auto s = m.sw(xs[k], -5.0 * (k + 1));
        const auto link = m.edge(before, k == 0 ? 2 : 1, s, 0);
        if (k == 0) m.signal(link, 60, +1, "М25", SignalKind::shunt, "БС");
        if (k == 2) m.signal(link, 70, +1, "М37", SignalKind::shunt, "БС");
        m.edge(s, 2, m.end(1100, -5.0 * (k + 1)), 0, m.track(std::to_string(k + 2)));
        st.ladder.push_back(s);
        before = s;
    }
    const double last = -5.0 * (switches + 1);
    m.edge(before, 1, m.end(1100, last), 0, m.track(std::to_string(switches + 2)), {{xs[switches - 1] + 45, last}});
    m.signal(ew, 10, +1, "Н", SignalKind::entry);
    m.s.nodes[cw].signal = 0;
    return st;
}

// A dead end of 130 m off the station's west switch, its only signal `off` metres from the switch.
Maker dead_end_station(const double off) {
    Maker m;
    const auto cw = m.cut(-900, 0, "Западная"), ce = m.cut(900, 0, "Восточная");
    const auto a = m.sw(-300, 0), b = m.sw(300, 0);
    m.edge(cw, 0, a, 1);
    m.edge(a, 0, b, 1, m.track("I", true));
    m.edge(b, 0, ce, 0);
    m.signal(m.edge(a, 2, m.end(-430, -5), 0, m.track("7")), off, -1, "М5", SignalKind::shunt, "БК");
    m.edge(b, 2, m.end(600, -5), 0, m.track("8"));
    return m;
}

// A road over a station's two tracks at x -300 (Slice::roads), between two signals of each: on track I the
// first two past the switch, on track 3 with four more before them. By their own things alone the first pair
// is drawn at the switch, the other one a dozen columns on.
Maker crossed_station(const bool road) {
    Maker m;
    const int t1 = m.track("I", true), t3 = m.track("3");
    const auto cw = m.cut(-1500, 0, "Западная"), ce = m.cut(1500, 0, "Восточная");
    const auto a = m.sw(-900, 0), b = m.sw(900, 0);
    m.edge(cw, 0, a, 0);
    const auto one = m.edge(a, 1, b, 1, t1);
    const auto three = m.edge(a, 2, b, 2, t3, {{-850, -5}, {850, -5}});
    m.edge(b, 0, ce, 0);
    m.signal(one, 550, +1, "М1", SignalKind::shunt, "БС");
    m.signal(one, 650, -1, "М2", SignalKind::shunt, "БС");
    for (int k = 0; k < 4; ++k) m.signal(three, 150 + 100 * k, +1, "М" + std::to_string(11 + 2 * k), SignalKind::shunt, "БС");
    m.signal(three, 550, +1, "М3", SignalKind::shunt, "БС");
    m.signal(three, 650, -1, "М4", SignalKind::shunt, "БС");
    if (road) m.s.roads.push_back({{{m.s.edges[one].tdb, 600.0}, {m.s.edges[three].tdb, 600.0}, {9999, 5.0}}});
    return m;
}

// Two tracks with a scissors crossover between them, 45 m long, at their east, and a dead end between the two west of it;
// the south one goes on past it to a long track of its own. With `over` the plus of the south track's switch there goes
// over the crossing.
Maker scissors_station(const bool over) {
    Maker m;
    const int t50 = m.track("50"), t51 = m.track("51"), t52 = m.track("52"), t27 = m.track("27"), t28 = m.track("28"), t29 = m.track("29");
    const auto w = m.cut(-1200, 0, "Западная"), e = m.cut(1500, 0, "Восточная");
    const auto fan = m.sw(-900, 0), one = m.sw(-100, 0), two = m.sw(-100, -5), three = m.sw(-55, 0), four = m.sw(-55, -5);
    m.scissors = {one, two, three, four};
    m.edge(w, 0, fan, 0);
    m.edge(fan, 1, one, 0, t50);
    const auto off = m.sw(-850, -5);
    m.edge(fan, 2, off, 0);
    m.edge(off, 1, m.end(-300, -5), 0, t52);
    m.edge(off, 2, two, 0, t51, {{-800, -10}, {-250, -10}, {-150, -5}});
    m.edge(one, 1, three, 1);
    m.edge(two, 1, four, over ? 2 : 1);
    m.edge(one, 2, four, over ? 1 : 2);
    m.edge(two, 2, three, 2);
    const auto park = m.sw(200, 0), end = m.sw(900, 0), join = m.sw(1000, 0);
    m.edge(three, 0, park, 0);
    const auto long_one = m.edge(park, 1, end, 1, t28);
    for (int k = 0; k < 4; ++k) m.signal(long_one, 100 + 150 * k, +1, "М" + std::to_string(11 + 2 * k), SignalKind::shunt, "БС"); // the widest place
    m.edge(park, 2, end, 2, t29, {{250, 5}, {850, 5}});
    m.edge(end, 0, join, 1);
    const auto line = m.edge(four, 0, join, 2, t27, {{950, -5}});
    m.signal(line, 80, -1, "М44", SignalKind::shunt, "БС");
    m.edge(join, 0, e, 0);
    return m;
}

// Two ways into a station side by side, each with its entry and its shunting signal at one place on the ground
// (`apart` metres between the two ways' signals), two signals more on the lower one between them.
Maker abreast_station(const double apart) {
    Maker m;
    const int t1 = m.track("I", true), t2 = m.track("II", true);
    const auto w1 = m.cut(-2000, 0, "Западная"), w2 = m.cut(-2000, -5, "Западная"), e1 = m.cut(1500, 0, "Восточная"), e2 = m.cut(1500, -5, "Восточная");
    const auto a1 = m.sw(-900, 0), a2 = m.sw(-850, -5), b1 = m.sw(850, 0), b2 = m.sw(900, -5);
    const auto in1 = m.edge(w1, 0, a1, 0), in2 = m.edge(w2, 0, a2, 1);
    m.edge(a1, 2, a2, 2);
    m.edge(a1, 1, b1, 1, t1);
    m.edge(a2, 0, b2, 0, t2);
    m.edge(b1, 2, b2, 2);
    const auto out1 = m.edge(b1, 0, e1, 0);
    m.edge(b2, 1, e2, 0);
    m.signal(in1, 10, +1, "НД", SignalKind::entry);
    m.signal(in1, 600, +1, "М1", SignalKind::shunt, "БС");
    m.signal(in2, 10, +1, "Н", SignalKind::entry);
    m.signal(in2, 200, -1, "М21", SignalKind::shunt, "БС");
    m.signal(in2, 300, -1, "М23", SignalKind::shunt, "БС");
    m.signal(in2, 600 + apart, +1, "М3", SignalKind::shunt, "БС");
    m.signal(out1, 600, -1, "М2", SignalKind::shunt, "БС");
    return m;
}

// A station with an entry on the west and an access track (Slice::Node::access) to a works with a long name,
// off its second track: it ends on the ground 100 m before the entry's place.
Maker access_station(const std::string& works) {
    Maker m;
    const int t1 = m.track("I", true), t2 = m.track("2");
    const auto w1 = m.cut(-1500, 0, "Западная"), w2 = m.cut(-1400, -5, works), e1 = m.cut(1500, 0, "Восточная");
    m.s.nodes[w2].access = true;
    const auto a1 = m.sw(-900, 0), a2 = m.sw(-850, -5), b1 = m.sw(900, 0);
    const auto in = m.edge(w1, 0, a1, 0), way = m.edge(w2, 0, a2, 1);
    m.edge(a1, 2, a2, 2);
    m.edge(a1, 1, b1, 1, t1);
    m.edge(a2, 0, b1, 2, t2);
    m.edge(b1, 0, e1, 0);
    m.signal(in, 0, +1, "Н", SignalKind::entry); // the station's area ends at it, as in a route's slice
    m.s.nodes[w1].signal = 0;
    m.signal(way, 100, +1, "М7", SignalKind::shunt, "БС");
    m.signal(way, 250, -1, "М11", SignalKind::shunt, "БС");
    return m;
}

// Two parks one after the other on a line: park А with tracks 1 and 2, then
// park Б with tracks 3 and 4.
Maker two_parks() {
    Maker m;
    const auto cw = m.cut(-1500, 0, "Западная"), ce = m.cut(1500, 0, "Восточная");
    const int t1 = m.track("1", false, "Парк А"), t2 = m.track("2", false, "Парк А");
    const int t3 = m.track("3", false, "Парк Б"), t4 = m.track("4", false, "Парк Б");
    const auto a1 = m.sw(-1100, 0), a2 = m.sw(-300, 0), b1 = m.sw(300, 0), b2 = m.sw(1100, 0);
    m.edge(cw, 0, a1, 0);
    m.edge(a1, 1, a2, 1, t1);
    m.edge(a1, 2, a2, 2, t2, {{-1050, -5}, {-350, -5}});
    m.edge(a2, 0, b1, 0);
    m.edge(b1, 1, b2, 1, t3);
    m.edge(b1, 2, b2, 2, t4, {{350, 5}, {1050, 5}});
    m.edge(b2, 0, ce, 0);
    return m;
}

// A big yard: parks one after the other along the main track, each of `tracks` tracks between a ladder of
// switches at either end, with a signal at both ends of every track and a platform along every other one, as
// long as the track: the signals' names go over to their lines' other side for it.
Maker big_yard(const int parks, const int tracks) {
    Maker m;
    const int main = m.track("I", true);
    auto before = m.cut(-900, 0, "Западная");
    int number = 3;
    for (int k = 0; k < parks; ++k) {
        const double west = 2600.0 * k, east = west + 2200.0;
        const auto a = m.sw(west, 0), b = m.sw(east, 0);
        m.edge(before, k == 0 ? 0 : 1, a, 0);
        m.edge(a, 1, b, 0, main);
        before = b;
        std::uint32_t from = a, to = b;
        for (int i = 0; i < tracks; ++i) {
            const double z = -5.0 * (i + 1);
            const int t = m.track(std::to_string(number++), false, "Парк " + std::to_string(k + 1));
            const bool last = i + 1 == tracks;
            const auto l = last ? from : m.sw(west + 60 + 45.0 * i, z), r = last ? to : m.sw(east - 60 - 45.0 * i, z);
            if (!last) {
                m.edge(from, i == 0 ? 2 : 1, l, 0);
                m.edge(to, i == 0 ? 2 : 1, r, 0);
            }
            const auto e = last ? m.edge(l, 1, r, 1, t, {{west + 60 + 45.0 * i, z}, {east - 60 - 45.0 * i, z}}) : m.edge(l, 2, r, 2, t);
            if (i % 2 != 0) m.s.platforms.push_back({"Платформа " + std::to_string(number), t, {{m.s.edges[e].tdb, 10.0, m.s.edges[e].length - 10.0}}});
            const auto name = m.s.tracks[static_cast<std::size_t>(t)].number;
            m.signal(e, m.s.edges[e].length - 60, +1, "Н" + name, SignalKind::exit);
            m.signal(e, 60, -1, "Ч" + name, SignalKind::exit);
            from = l;
            to = r;
        }
    }
    m.edge(before, 1, m.cut(2600.0 * parks + 500.0, 0, "Восточная"), 0);
    return m;
}

// What a drawing took (Report::Effort) within what it takes now and half as much again. By the counts, not the
// clock: a busy PC tells nothing by that, and a big station drew ten times longer for three days before anybody
// saw it (2026-12-31: every label of every park's window measured anew for each side of each label). Another try
// of a drawing is worth its time or not: a bound raised for it is a decision, not a repair.
void within_effort(const std::string& name, const diagram::Report& r, const diagram::Report::Effort& now) {
    const auto& e = r.effort;
    std::printf("%s: took %zu drawings, %zu layouts, %zu solutions, %zu constraints looked at, %zu labels measured\n", name.c_str(), e.drawings, e.layouts, e.solutions,
                e.constraints, e.labels);
    const auto within = [&](const char* what, const std::size_t is, const std::size_t was) {
        check(is > 0 && is <= was + was / 2, name + ": " + what + " " + std::to_string(is) + ", within half as many again as " + std::to_string(was));
    };
    within("drawings", e.drawings, now.drawings);
    within("layouts", e.layouts, now.layouts);
    within("solutions of the columns", e.solutions, now.solutions);
    within("constraints looked at", e.constraints, now.constraints);
    within("labels measured", e.labels, now.labels);
}

// A double slip (английская стрелка) between three lines, as a route's author
// lays one: four switches about 21 m apart, the two through pieces crossing
// at its centre at 1/9, the two slip curves beside them. Its level line (z 0)
// runs east into track 5 and west, past a piece of 129.5 m (shorter than a
// body), to switch S on a ladder from track 3 down to track 7, whose minus
// it is; its crossing line comes from track 7 (z −5) and goes on up to track
// 3 (z 5).
struct SlipStation {
    Maker m;
    std::uint32_t lw = 0, le = 0, dw = 0, de = 0, s = 0;
    std::uint32_t level_west = 0; // the piece S–Lw
    std::uint32_t across = 0;     // the crossing line's piece Dw–De
};

SlipStation slip_station() {
    SlipStation st;
    auto& m = st.m;
    const int t3 = m.track("3"), t5 = m.track("5"), t7 = m.track("7");
    const auto cw = m.cut(-900, 5, "Западная"), ce = m.cut(900, 5, "Восточная");
    const auto a = m.sw(-500, 5), p = m.sw(-185, 5), x = m.sw(45, 5), b = m.sw(500, 5);
    st.s = m.sw(-140, 0);
    const auto q = m.sw(-95, -5), c = m.sw(-45, -5);
    st.lw = m.sw(-10.5, 0);
    st.le = m.sw(10.5, 0);
    st.dw = m.sw(-10.5, -1.17);
    st.de = m.sw(10.5, 1.17);
    const auto end5 = m.end(500, 0), end7 = m.end(500, -5);
    const auto ew = m.edge(cw, 0, a, 0);
    m.edge(a, 1, p, 0, t3);
    m.edge(p, 1, x, 1, t3);
    m.edge(x, 0, b, 1, t3);
    const auto ee = m.edge(b, 0, ce, 0);
    m.edge(a, 2, q, 1, -1, {{-460, -5}});
    m.edge(q, 0, c, 0);
    m.edge(c, 1, end7, 0, t7);
    // The ladder through S, and S's minus: the level piece on to the slip.
    m.edge(p, 2, st.s, 0);
    m.edge(st.s, 1, q, 2);
    st.level_west = m.edge(st.s, 2, st.lw, 0);
    // The slip: its through pieces (plus to plus), its curves (minus to minus).
    m.edge(st.lw, 1, st.le, 1);
    st.across = m.edge(st.dw, 1, st.de, 1);
    m.edge(st.lw, 2, st.de, 2);
    m.edge(st.dw, 2, st.le, 2);
    m.edge(st.le, 0, end5, 0, t5);
    m.edge(c, 2, st.dw, 0);
    m.edge(st.de, 0, x, 2);
    m.signal(ew, 10, +1, "Н", SignalKind::entry);
    m.signal(ee, m.s.edges[ee].length - 10, -1, "Ч", SignalKind::entry);
    m.s.nodes[cw].signal = 0;
    m.s.nodes[ce].signal = 1;
    return st;
}

// Two mains 5 m apart along their east part and 10 m along their west one, a dead end, 5, between
// them there, and a crossover by each end. With `with_switches` track 4 leaves II between the two
// parts and track 3 leaves I there, 12 m off on its other side with an island platform between them:
// a line may step a row at those switches. `east`: metres the part 5 m apart is longer by.
Maker close_mains(const bool with_switches, const double east = 0.0) {
    Maker m;
    const int tI = m.track("I", true), tII = m.track("II", true), t5 = m.track("5");
    const auto cIw = m.cut(-1200, 0, "Западная"), cIe = m.cut(1300 + east, 0, "Восточная");
    const auto cIIw = m.cut(-1200, 10, "Западная"), cIIe = m.cut(1300 + east, 5, "Восточная");
    const auto x1 = m.sw(-1000, 0), x2 = m.sw(-900, 10), s5 = m.sw(-750, 0), x3 = m.sw(1100 + east, 0), x4 = m.sw(1060 + east, 5);
    m.edge(cIw, 0, x1, 0);
    m.edge(x1, 2, x2, 2);
    m.edge(x1, 1, s5, 0);
    m.edge(cIIw, 0, x2, 1);
    m.edge(s5, 2, m.end(-250, 5), 0, t5, {{-700, 5}});
    m.edge(x3, 0, cIe, 0);
    m.edge(x4, 1, cIIe, 0);
    m.edge(x4, 2, x3, 2);
    if (!with_switches) {
        m.edge(s5, 1, x3, 1, tI);
        m.edge(x2, 0, x4, 0, tII, {{-40, 10}, {60, 5}});
        return m;
    }
    const int t3 = m.track("3"), t4 = m.track("4");
    const auto s3w = m.sw(100, 0), s3e = m.sw(900 + east, 0), s4w = m.sw(-100, 10), s4e = m.sw(980 + east, 5);
    m.edge(s5, 1, s3w, 0);
    const auto eI = m.edge(s3w, 1, s3e, 1, tI);
    const auto e3 = m.edge(s3w, 2, s3e, 2, t3, {{160, -12}, {840 + east, -12}});
    m.edge(s3e, 0, x3, 1);
    m.edge(x2, 0, s4w, 0);
    m.edge(s4w, 1, s4e, 1, tII, {{-40, 10}, {60, 5}});
    m.edge(s4w, 2, s4e, 2, t4, {{-40, 14}, {60, 10}, {920 + east, 10}});
    m.edge(s4e, 0, x4, 0);
    for (const auto& [edge, track, text] : {std::tuple{eI, tI, "Платформа 1"}, std::tuple{e3, t3, "Платформа 2"}}) {
        Slice::Platform p;
        p.text = text;
        p.track = track;
        p.spans.push_back({m.s.edges[edge].tdb, 200.0, 600.0});
        m.s.platforms.push_back(p);
    }
    return m;
}

// A main line I and a park of 10 and 11 beside it: the way from the park's east throat goes on east and comes
// round to the main line's, so that the loop of the two cannot be drawn without its line going back somewhere.
// `letter`: of the signal by the park's throat on it. With `straight_round` the main line's switch there goes on round
// by the plus, and the main track is its branch. With `road` its line is track 1Б, a level crossing on it so many metres
// from the main line's switch, and a signal 40 m from there, between the switch and the turn.
Maker round_station(const std::string& letter = "Ч", const bool straight_round = false, const double road = 0.0) {
    Maker m;
    const int tI = m.track("I", true), t10 = m.track("10"), t11 = m.track("11"), t1b = road > 0.0 ? m.track("1Б") : -1;
    const auto w = m.cut(-1200, 0, "Западная"), e = m.cut(1200, 0, "Восточная");
    const auto a = m.sw(-600, 0), d = m.sw(600, 0), p = m.sw(400, 60), q = m.sw(-300, 60);
    const auto in = m.edge(w, 0, a, 0);
    const auto one = m.edge(a, 1, d, straight_round ? 2 : 0, tI);
    const auto out = m.edge(d, straight_round ? 0 : 1, e, 0);
    m.edge(a, 2, q, 0, -1, {{-500, 30}});
    const auto e10 = m.edge(q, 1, p, 1, t10);
    const auto e11 = m.edge(q, 2, p, 2, t11, {{-250, 65}, {350, 65}});
    const auto round = m.edge(d, straight_round ? 1 : 2, p, 0, t1b, {{900, 10}, {1000, 35}, {900, 60}});
    if (road > 0.0) {
        m.signal(round, 40, -1, "Н1Б", SignalKind::route);
        m.s.roads.push_back({{{m.s.edges[round].tdb, road}}});
    }
    m.signal(in, 10, +1, "Н", SignalKind::entry);
    m.signal(out, m.s.edges[out].length - 10, -1, "Ч", SignalKind::entry);
    m.s.nodes[w].signal = 0;
    m.s.nodes[e].signal = 1;
    for (const auto& [edge, number] : {std::pair{one, "I"}, std::pair{e10, "10"}, std::pair{e11, "11"}}) {
        m.signal(edge, 40, -1, std::string("Ч") + number, SignalKind::exit);
        m.signal(edge, m.s.edges[edge].length - 40, +1, std::string("Н") + number, SignalKind::exit);
    }
    m.signal(round, m.s.edges[round].length - 60, +1, letter + "1Б", SignalKind::exit);
    return m;
}

// Where a drawn line turns back amid a track: its outermost point, and from there each way the points of the line up to
// where it is level again, then on to the next joint or switch.
struct DrawnLoop {
    diagram::Point at;
    std::vector<std::vector<diagram::Point>> ways;
};
std::vector<DrawnLoop> drawn_loops(const diagram::Layout& layout) {
    const auto same = [](const diagram::Point a, const diagram::Point b) { return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6; };
    const auto stop = [&](const diagram::Point p) {
        return layout.switch_at(p) != nullptr || std::any_of(layout.joints.begin(), layout.joints.end(), [&](const auto j) { return same(j, p); }) ||
               std::any_of(layout.signals.begin(), layout.signals.end(), [&](const auto& s) { return same(s.at, p); });
    };
    std::vector<DrawnLoop> out;
    for (const auto& t : layout.tracks)
        for (const auto& [p, far] : {std::pair{t.a, t.b}, std::pair{t.b, t.a}}) {
            if (stop(p)) continue;
            std::vector<diagram::Point> on;
            for (const auto& o : layout.tracks)
                if (same(o.a, p) || same(o.b, p)) on.push_back(same(o.a, p) ? o.b : o.a);
            if (on.size() != 2 || !same(on[0], far) || (on[0].x > p.x) != (on[1].x > p.x) || std::abs(on[0].x - p.x) < 1e-9) continue;
            DrawnLoop loop;
            loop.at = p;
            for (const auto next : on) {
                std::vector<diagram::Point> way{p, next};
                while (!stop(way.back()) && way.size() < 100) {
                    const auto before = way[way.size() - 2], here = way.back();
                    for (const auto& o : layout.tracks)
                        if ((same(o.a, here) && !same(o.b, before)) || (same(o.b, here) && !same(o.a, before))) {
                            way.push_back(same(o.a, here) ? o.b : o.a);
                            break;
                        }
                    if (same(way.back(), here)) break;
                }
                loop.ways.push_back(std::move(way));
            }
            out.push_back(std::move(loop));
        }
    return out;
}

// A lead that leaves the station's throat under the main line and runs straight on to a dead end, 16, over two switches,
// 29 and 21, 16 beside the main line: 13 turns off back towards the station, 14 and 15 off to the far side.
struct StraightLead {
    Maker m;
    std::uint32_t s29 = 0, s21 = 0;
};
StraightLead straight_lead() {
    StraightLead st;
    auto& m = st.m;
    const int tI = m.track("I", true), t3 = m.track("3"), t5 = m.track("5"), t7 = m.track("7"), t13 = m.track("13"), t14 = m.track("14"), t15 = m.track("15"),
              t16 = m.track("16");
    const auto w = m.cut(-900, 0, "Западная"), e = m.cut(1500, 0, "Восточная");
    const auto s27 = m.sw(0, 0), s33 = m.sw(50, 0), s39 = m.sw(75, -9), s45 = m.sw(120, -9.5), s50 = m.sw(1200, -10), s48 = m.sw(1250, 0), s44 = m.sw(1320, 0);
    const auto s29 = st.s29 = m.sw(-5, -8), s21 = st.s21 = m.sw(-72, -7), s15 = m.sw(-155, -13);
    const auto in = m.edge(w, 0, s27, 0);
    m.edge(s27, 1, s33, 0);
    m.edge(s33, 1, s48, 1, tI);
    m.edge(s48, 0, s44, 1);
    const auto out = m.edge(s44, 0, e, 0);
    m.edge(s33, 2, s48, 2, t3, {{110, -5}, {1190, -5}});
    m.edge(s27, 2, s39, 1);
    m.edge(s39, 0, s45, 0);
    m.edge(s45, 1, s50, 1, t5);
    m.edge(s45, 2, s50, 2, t7, {{180, -15}, {1140, -15}});
    m.edge(s50, 0, s44, 2);
    m.edge(s39, 2, s29, 1);
    const auto lead = m.edge(s29, 0, s21, 0);
    m.edge(s29, 2, m.end(150, -20), 0, t13);
    m.edge(s21, 1, m.end(-350, -6), 0, t16);
    m.edge(s21, 2, s15, 0);
    m.edge(s15, 1, m.end(-395, -14), 0, t14);
    m.edge(s15, 2, m.end(-395, -20), 0, t15);
    m.signal(in, 10, +1, "Н", SignalKind::entry);
    m.signal(out, m.s.edges[out].length - 10, -1, "Ч", SignalKind::entry);
    m.s.nodes[w].signal = 0;
    m.s.nodes[e].signal = 1;
    m.signal(lead, 5, -1, "М15", SignalKind::shunt, "СБ");
    // The main line's own signals there: the lead is not what the drawing's width goes by.
    for (const auto& [at, dir, name] : {std::tuple{250.0, +1, "М1"}, {400.0, -1, "М3"}, {550.0, +1, "М5"}, {700.0, -1, "М7"}}) m.signal(in, at, dir, name, SignalKind::shunt, "СБ");
    return st;
}

// A line, 1Б, that leaves the main one at a switch, has a trap switch and its signal 149 and 163 m past it there, and
// goes on over a yard of `tracks` dead ends to join the main line by the other throat.
struct LineOverYard {
    Maker m;
    std::uint32_t from = 0, throat = 0;
};
LineOverYard line_over_yard(const int tracks) {
    LineOverYard st;
    auto& m = st.m;
    const int tI = m.track("I", true), t1 = m.track("1Б");
    const auto w = m.cut(-1300, 0, "Западная"), e = m.cut(1300, 0, "Восточная");
    const auto a = st.from = m.sw(-1000, 0), b = m.sw(-940, 0), d = m.sw(1000, 0), t = st.throat = m.sw(-853, 20);
    const double top = 15.0 + 5.0 * tracks;
    const auto in = m.edge(w, 0, a, 0);
    m.edge(a, 1, b, 0);
    m.edge(b, 1, d, 1, tI);
    const auto out = m.edge(d, 0, e, 0);
    m.edge(a, 2, t, 1);
    m.edge(t, 2, m.end(-868, 21), 0);
    m.s.nodes[t].trap = 2;
    const auto line = m.edge(t, 0, d, 2, t1, {{-700, top}, {800, top}});
    // The yard's fan: each switch sends a track off and goes on to the next.
    std::uint32_t at = b;
    int port = 2;
    for (int k = 1; k < tracks; ++k) {
        const double z = 5.0 + 5.0 * k, x = -640.0 + 40.0 * k;
        const auto s = m.sw(x, z);
        m.edge(at, port, s, 0);
        m.edge(s, 1, m.end(300, z), 0, m.track(std::to_string(k + 1)), {{x + 40, z}});
        at = s;
        port = 2;
    }
    const double z = 5.0 + 5.0 * tracks;
    m.edge(at, port, m.end(300, z), 0, m.track(std::to_string(tracks + 1)), {{-600.0 + 40.0 * tracks, z}});
    m.signal(in, 10, +1, "Н", SignalKind::entry);
    m.signal(out, m.s.edges[out].length - 10, -1, "Ч", SignalKind::entry);
    m.s.nodes[w].signal = 0;
    m.s.nodes[e].signal = 1;
    m.signal(line, 14, -1, "Ч1Б", SignalKind::exit);
    m.signal(line, m.s.edges[line].length - 60, +1, "Н1Б", SignalKind::exit);
    return st;
}

// A park off the main line, as Коромыслово's: off switch 65 the way on past 16 to 71, from it to 77 with 18 and 20
// and to 79 with 21, the farthest.
Maker park_beside_21() {
    Maker m;
    const int tI = m.track("I", true), t16 = m.track("16"), t18 = m.track("18"), t20 = m.track("20"), t21 = m.track("21");
    const auto w = m.cut(-1200, 0, "Западная"), e = m.cut(1200, 0, "Восточная");
    const auto a = m.sw(-800, 0), b = m.sw(800, 0), s65 = m.sw(-600, 10), s71 = m.sw(-370, 15), s77 = m.sw(-312, 18), s79 = m.sw(-199, 25);
    const auto s87 = m.sw(520, 15), s89 = m.sw(580, 10);
    m.edge(w, 0, a, 0);
    m.edge(a, 1, b, 1, tI);
    m.edge(b, 0, e, 0);
    m.edge(a, 2, s65, 0);
    m.edge(b, 2, s89, 0);
    m.edge(s65, 1, s89, 1, t16);
    m.edge(s65, 2, s71, 0);
    m.edge(s71, 2, s77, 0);
    m.edge(s71, 1, s79, 0);
    m.edge(s77, 1, s87, 1, t18, {{-252, 15}});
    m.edge(s77, 2, s87, 2, t20, {{-252, 20}, {460, 20}});
    m.edge(s79, 1, m.end(550, 25), 0, t21);
    m.edge(s79, 2, m.end(101, 30), 0, -1, {{-119, 30}});
    m.edge(s87, 0, s89, 2);
    return m;
}

// Краснодарская's side of dead ends: 27, of 880 m, turns away from the station and back; on the ground nothing
// crosses it.
Maker dead_end_turning_away() {
    Maker m;
    const int t3 = m.track("3А", true), t23 = m.track("23"), t27 = m.track("27"), t29 = m.track("29");
    const auto w = m.cut(-600, 26, "Западная"), e = m.cut(2000, -60, "Восточная");
    const auto s17 = m.sw(153, 8), s21 = m.sw(226, -7), s23 = m.sw(244, -9), s27 = m.sw(317, -26), s29 = m.sw(328, -22);
    const auto s31 = m.sw(927, -86), s33 = m.sw(943, -86), s37 = m.sw(1018, -81), s43 = m.sw(1063, -80), s53 = m.sw(1153, -80);
    m.edge(w, 0, s17, 0);
    m.edge(s17, 1, s53, 1, t3, {{500, -35}, {1033, -74}});
    m.edge(s53, 0, e, 0);
    m.edge(s17, 2, s21, 1);
    m.edge(s21, 2, m.end(23, 14), 0, m.track("31"));
    m.edge(s21, 0, s23, 0);
    m.edge(s23, 1, s29, 0);
    m.edge(s23, 2, s27, 1);
    m.edge(s27, 2, m.end(67, 0), 0, m.track("33"));
    const auto dead = m.edge(s27, 0, m.end(141, -499), 0, t27, {{324, -27}, {468, -111}, {526, -268}, {471, -426}, {325, -513}});
    const auto e23 = m.edge(s29, 1, s31, 1, t23, {{524, -60}, {798, -81}});
    m.edge(s29, 2, m.end(531, -123), 0, m.track("25"), {{367, -31}, {490, -94}});
    const auto e29 = m.edge(s31, 2, m.end(720, -620), 0, t29, {{918, -100}, {850, -250}, {800, -400}, {760, -520}});
    m.edge(s31, 0, s33, 0);
    m.edge(s33, 2, m.end(1154, -101), 0, m.track("21"));
    m.edge(s33, 1, s37, 1);
    m.edge(s37, 2, m.end(772, -70), 0, m.track("17"));
    m.edge(s37, 0, s43, 1);
    m.edge(s43, 2, m.end(858, -70), 0, m.track("5А"));
    m.edge(s43, 0, s53, 2);
    m.signal(dead, 45, -1, "М17", SignalKind::shunt, "БК");
    m.signal(e23, 40, -1, "М21", SignalKind::shunt, "БК");
    m.signal(e23, 560, +1, "М56", SignalKind::shunt, "БК");
    m.signal(e29, 40, +1, "М58", SignalKind::shunt, "БК");
    return m;
}

void synthetic() {
    {
        const auto m = big_yard(4, 8);
        const auto built = diagram::build(m.s, {}, diagram::console_spacing);
        check(built.report.switches_placed == built.report.switches && built.report.switches == 64, "big yard: every switch placed");
        within_effort("big yard", built.report, {3, 53, 753, 9182254, 58142});
        const auto again = diagram::build(m.s, {}, diagram::console_spacing);
        const auto &a = built.report.effort, &b = again.report.effort;
        check(std::tie(a.drawings, a.layouts, a.solutions, a.constraints, a.labels) == std::tie(b.drawings, b.layouts, b.solutions, b.constraints, b.labels),
              "big yard: drawn again, the same work");
        check(diagram::write_layout(built.layout, &built.source) == diagram::write_layout(again.layout, &again.source), "big yard: drawn again, the same drawing");
    }
    {
        // Two tracks side by side on the ground with an empty row between them (testers 2026-12-25,
        // Краснодар-1's throat, 2 and 1: «зачем увеличил междупутье?»): the counter first, on a
        // layout with II and what is over it a row up.
        const auto m = through_station();
        const auto built = diagram::build(m.s, {}, diagram::console_spacing);
        check(diagram::spacing_gaps(m.s, built.layout, built.source).empty(), "through station: no empty row between near neighbours");
        const auto rI = track_row(built.layout, "I");
        auto apart = built.layout;
        const auto up = [&](double& y) {
            if (rI && y > *rI + 0.5) y += 1.0;
        };
        for (auto& t : apart.tracks) {
            up(t.a.y);
            up(t.b.y);
        }
        const auto gaps = diagram::spacing_gaps(m.s, apart, built.source);
        const auto wide = std::find_if(gaps.begin(), gaps.end(), [](const auto& g) { return g.upper == "II" && g.lower == "I"; });
        check(wide != gaps.end(), "through station, II a row up: the empty row between I and II found (" + std::to_string(gaps.size()) + ")");
        if (wide != gaps.end())
            check(wide->rows == 1 && wide->upper_row - wide->lower_row == 2 && std::abs(wide->across - 5.0) < 0.5 && wide->metres > 700.0,
                  "through station, II a row up: one row, 5 m apart, its metres (" + std::to_string(wide->metres) + ")");
        // A platform's bar there: the row is its own.
        apart.platforms.push_back({{-1000.0, *rI + 0.7}, {1000.0, *rI + 1.3}, {}});
        check(diagram::spacing_gaps(m.s, apart, built.source).empty(), "through station, a platform between I and II: no empty row");
    }
    for (const bool console : {true, false}) {
        // The builder: II and I a row apart past the switches, one of them stepping a row there,
        // the island between I and 3 as narrow as before, 5 still between them on the west side.
        const std::string name = console ? "close mains, a console's layout" : "close mains";
        const auto options = console ? diagram::console_spacing : diagram::BuildOptions{};
        const auto m = close_mains(true, 2000.0);
        const auto built = diagram::build(m.s, {}, options);
        expect_clean(built, name);
        const auto& g = built.report.near_gaps;
        std::printf("%s: empty rows between near neighbours %zu (%.0f m), left %zu (%.0f m), moves %zu, steps %zu, drawings %zu; islands' gaps %zu left %zu\n", name.c_str(),
                    g.wide, g.metres, g.left, g.metres_left, g.moves, g.steps, g.tries, built.report.island_gaps.wide, built.report.island_gaps.left);
        check(g.wide >= 1 && g.metres > 300.0, name + ": II and I two rows apart before (" + std::to_string(g.metres) + " m)");
        check(g.result == diagram::Report::NearGaps::Result::kept && g.left == 0 && g.steps >= 1, name + ": closed, a line stepping at a switch");
        check(diagram::spacing_gaps(m.s, built.layout, built.source).empty(), name + ": no empty row left between near neighbours");
        const auto rI = track_row(built.layout, "I"), rII = track_row(built.layout, "II"), r3 = track_row(built.layout, "3"), r4 = track_row(built.layout, "4"),
                   r5 = track_row(built.layout, "5");
        check(rI && rII && r3 && r4 && r5, name + ": every track numbered");
        if (rI && rII && r3 && r4 && r5) {
            check(std::abs(*rII - *rI) < 1.5, name + ": II on the row over I (" + std::to_string(*rI) + ", " + std::to_string(*rII) + ")");
            check(std::abs(*rI - *r3) < 1.5, name + ": the island between I and 3 a row apart (" + std::to_string(*r3) + ")");
            check(*r5 > *rI && *r4 > *rII, name + ": 5 over I, 4 over II");
        }
        for (const auto& c : diagram::check_platforms(m.s, built))
            check(c.fault == diagram::PlatformCheck::Fault::none, name + ": its platform drawn on its side (" + diagram::to_string(c.fault) + ")");
        check(diagram::write_layout(diagram::build(m.s, {}, options).layout) == diagram::write_layout(built.layout), name + ": built twice, the same layout");
        // The main lines (a dispatcher, 2026-12-27: they may bend, «а вот стрелками и по стрелкам
        // ломать нельзя»): I and II, the one that steps doing it between its switches.
        const auto& lines = built.report.main_lines;
        check(lines.lines == 2 && lines.steps_left >= 1 && lines.turns == 0,
              name + ": two main lines, a bend and none at a switch (" + std::to_string(lines.lines) + ", " + std::to_string(lines.steps_left) + ", " +
                  std::to_string(lines.turns) + ")");
        // Some hundred metres of it are not worth a main line's bend: both stay level, the row stays.
        const auto brief = close_mains(true);
        const auto level = diagram::build(brief.s, {}, options);
        expect_clean(level, name + ", a short stretch");
        check(level.report.main_lines.steps_left == 0 && level.report.main_lines.turns == 0 && level.report.near_gaps.left == 1,
              name + ", a short stretch: both main lines level, the empty row left (" + std::to_string(level.report.main_lines.steps_left) + ", " +
                  std::to_string(level.report.near_gaps.left) + ")");
        // With no switch between the two parts neither line can step: the row stays, 5 what keeps it.
        const auto whole = close_mains(false);
        auto asked = options;
        asked.explain = true;
        const auto kept = diagram::build(whole.s, {}, asked);
        const auto& left = kept.report.near_gaps.gaps;
        check(left.size() == 1 && left.front().why == diagram::SpacingGap::Why::between && left.front().by == "5",
              name + ", no switch there: one empty row left, track 5 between them elsewhere (" + std::to_string(left.size()) + ", " +
                  (left.empty() ? std::string() : std::to_string(static_cast<int>(left.front().why)) + " " + left.front().by) + ")");
        check(diagram::write_layout(diagram::build(whole.s, {}, options).layout) == diagram::write_layout(kept.layout), name + ": asking why changes nothing");
    }
    {
        const auto m = through_station();
        const auto built = diagram::build(m.s);
        expect_clean(built, "through station");
        const auto rI = track_row(built.layout, "I"), rII = track_row(built.layout, "II");
        const auto r3 = track_row(built.layout, "3"), r4 = track_row(built.layout, "4");
        check(rI && rII && r3 && r4, "through station: all four track numbers drawn");
        if (rI && rII && r3 && r4) {
            check(*rI < *rII, "through station: I below II");
            check(*r3 < *rI && *rII < *r4, "through station: I and II in the middle, 3 below, 4 above");
        }
        // Its main lines: I and II, neither over the crossovers.
        auto lines = built.report.main_lines.tracks;
        std::sort(lines.begin(), lines.end());
        check(lines == std::vector<std::vector<std::string>>{{"I"}, {"II"}} && built.report.main_lines.turns == 0 && built.report.main_lines.steps_left == 0,
              "through station: the main lines I and II, level (" + std::to_string(lines.size()) + ")");
        // The same slice, the same layout.
        const auto again = diagram::build(m.s);
        check(diagram::write_layout(again.layout) == diagram::write_layout(built.layout), "through station: built twice, the same layout");

        // A number the route's file gives (signalling::RouteCorrections::switch_numbers): the two switches change theirs over.
        {
            auto given = m.s;
            const auto& first = built.source.switches.front();
            const std::string one = built.layout.switches.front().number, other = built.layout.switches.back().number;
            for (auto& n : given.nodes)
                if (n.kind == diagram::Slice::Node::Kind::switch_ && n.tdb == first.tdb) n.number = other;
            const auto renumbered = diagram::build(given);
            std::map<std::uint32_t, std::string> before, after;
            for (std::size_t k = 0; k < built.layout.switches.size(); ++k) before[built.source.switches[k].tdb] = built.layout.switches[k].number;
            for (std::size_t k = 0; k < renumbered.layout.switches.size(); ++k) after[renumbered.source.switches[k].tdb] = renumbered.layout.switches[k].number;
            std::swap(before[first.tdb], before[built.source.switches.back().tdb]);
            check(one != other && after == before, "through station: a number given to a switch, the one that had it takes the other's");
        }

        // Edits: track 3 one row down, the first switch two columns along.
        std::vector<diagram::Edit> edits;
        edits.push_back({"track:3", diagram::EditKind::row, -1, {}, {}});
        const auto& sw0 = built.source.switches.front();
        const std::string number = built.layout.switches.front().number;
        edits.push_back({"switch:" + number, diagram::EditKind::column, 2, {},
                         std::to_string(sw0.tile_x) + "," + std::to_string(sw0.tile_z) + "," + std::to_string(sw0.uid)});
        const auto edited = diagram::build(m.s, edits);
        check(edited.report.edits_applied == 2 && edited.report.edits_lost == 0,
              "through station: both edits applied (" + std::to_string(edited.report.edits_applied) + ")");
        // Rows from track I's (the lowest row is 0 in every layout).
        const auto r3e = track_row(edited.layout, "3"), rIe = track_row(edited.layout, "I");
        check(r3 && rI && r3e && rIe && std::abs((*r3e - *rIe) - (*r3 - *rI - 1)) < 1e-6, "through station: track 3 one row down");
        const auto column_of = [&](const diagram::BuildResult& b, const std::uint32_t uid) -> std::optional<double> {
            for (std::size_t i = 0; i < b.source.switches.size(); ++i)
                if (b.source.switches[i].uid == uid) return b.layout.switches[i].at.x;
            return std::nullopt;
        };
        // From the station's west end (nothing west of the switch moves).
        const auto west = [](const diagram::Layout& l) {
            double x = 1e300;
            for (const auto& t : l.tracks) x = std::min({x, t.a.x, t.b.x});
            return x;
        };
        const auto c0 = column_of(built, sw0.uid), c1 = column_of(edited, sw0.uid);
        check(c0 && c1 && std::abs((*c1 - west(edited.layout)) - (*c0 - west(built.layout)) - 2.0) < 0.01,
              "through station: the switch two columns along");

        // The station grows a siding: the edits still hold (by the track's
        // number and the switch's place, whatever its number now).
        const auto grown = through_station(true);
        const auto rebuilt_plain = diagram::build(grown.s);
        const auto rebuilt = diagram::build(grown.s, edits);
        check(rebuilt.report.edits_applied == 2 && rebuilt.report.edits_lost == 0, "grown station: both edits still applied");
        const auto g3 = track_row(rebuilt_plain.layout, "3"), g3e = track_row(rebuilt.layout, "3");
        const auto gI = track_row(rebuilt_plain.layout, "I"), gIe = track_row(rebuilt.layout, "I");
        check(g3 && g3e && gI && gIe && std::abs((*g3e - *gIe) - (*g3 - *gI - 1)) < 1e-6, "grown station: track 3 still one row down");
        const auto g0 = column_of(rebuilt_plain, sw0.uid), g1 = column_of(rebuilt, sw0.uid);
        check(g0 && g1 && std::abs((*g1 - west(rebuilt.layout)) - (*g0 - west(rebuilt_plain.layout)) - 2.0) < 0.01,
              "grown station: the switch still two columns along");
        check(track_row(rebuilt.layout, "6").has_value(), "grown station: the new siding drawn");

        // An edit whose object is gone: reported, applied nowhere.
        std::vector<diagram::Edit> gone{{"track:9", diagram::EditKind::row, 1, {}, {}}, {"signal:НМ99", diagram::EditKind::hide, 0, {}, {}}};
        const auto lost = diagram::build(m.s, gone);
        check(lost.report.edits_lost == 2 && lost.report.edits_applied == 0, "an edit of a removed object is reported as lost");
        check(std::any_of(lost.report.lines.begin(), lost.report.lines.end(), [](const std::string& l) { return l.find("track:9") != std::string::npos; }),
              "the lost edit is named in the report");
        check(diagram::write_layout(lost.layout) == diagram::write_layout(built.layout), "a lost edit changes nothing");

        // A hidden signal.
        std::vector<diagram::Edit> hide{{"signal:Н3", diagram::EditKind::hide, 0, {}, {}}};
        const auto hidden = diagram::build(m.s, hide);
        check(hidden.layout.signals.size() + 1 == built.layout.signals.size(), "a hidden signal is not drawn");

        // The author's section names: two switches' sections as one, and one
        // the station has not.
        check(built.layout.switches.size() >= 2, "through station: two switches to name");
        if (built.layout.switches.size() >= 2) {
            const std::string a = built.layout.switches[0].number + "СП", b = built.layout.switches[1].number + "СП";
            const auto pieces_of = [](const diagram::Layout& l, const std::string& section) {
                return std::count_if(l.tracks.begin(), l.tracks.end(), [&](const diagram::TrackPiece& t) { return t.section == section; });
            };
            const auto before = pieces_of(built.layout, a) + pieces_of(built.layout, b);
            std::vector<diagram::Edit> names{{"section:" + a, diagram::EditKind::label, 0, "1-3СП", {}},
                                             {"section:" + b, diagram::EditKind::label, 0, "1-3СП", {}},
                                             {"section:99СП", diagram::EditKind::label, 0, "99-101СП", {}}};
            const auto named = diagram::build(m.s, names);
            check(named.report.edits_applied == 2 && named.report.edits_lost == 1,
                  "section names: two applied, one lost (" + std::to_string(named.report.edits_applied) + "/" + std::to_string(named.report.edits_lost) + ")");
            check(pieces_of(named.layout, a) == 0 && pieces_of(named.layout, b) == 0 && pieces_of(named.layout, "1-3СП") == before && before > 0,
                  "section names: the two switches' pieces carry the author's name");
            check(std::any_of(named.report.lines.begin(), named.report.lines.end(), [](const std::string& l) { return l.find("section:99СП") != std::string::npos; }),
                  "section names: the lost one is named in the report");
            check(named.layout.switches.size() == built.layout.switches.size() && named.report.columns == built.report.columns,
                  "section names: the drawing itself unchanged");
        }
    }
    {
        // A console's own layout (the ДСП's console of a real route): the columns and the rows
        // far apart beside the lamps and the texts, every label with its room at its unit, the
        // neighbours' names over their stubs; the station itself the same.
        const auto m = through_station();
        const auto plain = diagram::build(m.s);
        const auto built = diagram::build(m.s, {}, diagram::console_spacing);
        expect_clean(built, "through station, a console's layout");
        check(plain.layout.xscale == 0.0 && plain.layout.yscale == 0.0, "the overview carries no spacing of its own");
        check(built.layout.xscale == diagram::console_spacing.xscale && built.layout.yscale == diagram::console_spacing.yscale &&
                  built.layout.unit == diagram::console_spacing.unit,
              "a console's layout carries its spacing");
        const auto back = diagram::parse_layout(diagram::write_layout(built.layout, &built.source));
        check(back.ok() && back.layout->xscale == built.layout.xscale && back.layout->yscale == built.layout.yscale &&
                  back.layout->unit == built.layout.unit,
              "and it reads back with the layout");
        check(built.report.whole.labels > plain.report.whole.labels, "its label count takes the switches' numbers too");
        const auto names = [](const diagram::Layout& l) {
            std::vector<std::string> out;
            for (const auto& sw : l.switches) out.push_back("sw " + sw.number);
            for (const auto& sig : l.signals) out.push_back("sig " + sig.name);
            for (const auto& t : l.tracks) out.push_back("sec " + t.section);
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
            return out;
        };
        check(names(built.layout) == names(plain.layout), "the same switches, signals and sections as the overview");
        double x0 = 1e300, x1 = -1e300;
        for (const auto& t : built.layout.tracks) {
            x0 = std::min({x0, t.a.x, t.b.x});
            x1 = std::max({x1, t.a.x, t.b.x});
        }
        check(built.layout.stretch_ends.size() == 2, "both neighbours named");
        for (const auto& e : built.layout.stretch_ends) {
            check(e.at.x >= x0 - 1e-6 && e.at.x <= x1 + 1e-6, "a neighbour's name begins at its stub's end, not past it: " + e.name);
            check(e.at.y - std::floor(e.at.y) > 0.4, "and stands over the stub, clear of the entry signal: " + e.name);
        }
        check(built.layout.view[0] >= x0 - 1.0 && built.layout.view[2] <= x1 + 1.0, "the view keeps no room beside the stubs for the names");
        // In a window as wide as its own unit asks, and in a wider one: nothing overlaps.
        for (const double scale : {1.0, 1.6}) {
            diagram::LabelView view;
            view.xscale = built.layout.xscale;
            view.yscale = built.layout.yscale;
            view.width = (built.layout.view[2] - built.layout.view[0]) * built.layout.xscale * built.layout.unit * scale;
            view.height = (built.layout.view[3] - built.layout.view[1]) * built.layout.yscale * built.layout.unit * scale;
            view.switch_numbers = true;
            const auto count = diagram::count_labels(built.layout, view);
            check(std::abs(count.glyph - built.layout.unit * scale) < 0.01, "the count's unit is the window's");
            check(count.overlaps == 0 && count.over_lamps == 0,
                  "a console's layout: no label over another at " + std::to_string(count.glyph) + " px (" + std::to_string(count.overlaps) + ")");
        }
    }
    {
        // A double slip laid as its author builds one (four switches, four
        // short pieces, the level line on past a piece shorter than a body):
        // one symbol, not two switches drawn as two strokes at once.
        const auto st = slip_station();
        for (const bool console : {false, true}) {
            const auto built = console ? diagram::build(st.m.s, {}, diagram::console_spacing) : diagram::build(st.m.s);
            const std::string name = console ? "double slip, a console's layout" : "double slip";
            expect_clean(built, name);
            const auto& r = built.report;
            check(r.real_crossings == 1 && r.kept_crossings == 1,
                  name + ": its centre the one crossing, kept (" + std::to_string(r.real_crossings) + "/" + std::to_string(r.kept_crossings) + ")");
            const auto at = [&](const std::uint32_t v) -> std::optional<diagram::Point> {
                for (std::size_t i = 0; i < built.source.switches.size(); ++i)
                    if (built.source.switches[i].node == v) return built.layout.switches[i].at;
                return std::nullopt;
            };
            const auto lw = at(st.lw), le = at(st.le), dw = at(st.dw), de = at(st.de), sw = at(st.s);
            check(lw && le && dw && de && sw, name + ": its four switches and S drawn");
            if (!(lw && le && dw && de && sw)) continue;
            check(std::abs(lw->y - le->y) < 1e-6, name + ": its level line's two switches on one row");
            check(dw->y < lw->y && de->y > lw->y && std::abs((de->y - lw->y) - (lw->y - dw->y)) < 1e-6,
                  name + ": the crossing line a row under it at the west end (it comes from track 7), over it at the east");
            check(std::abs(dw->x - lw->x) < 1e-6 && std::abs(de->x - le->x) < 1e-6, name + ": each end's two switches in one column");
            check(le->x > lw->x, name + ": its ends apart, the X between them");
            // The crossing line runs a step along the level one in the middle (a slip, not a crossing).
            double step = 0.0;
            for (std::size_t i = 0; i < built.layout.tracks.size(); ++i) {
                const auto& t = built.layout.tracks[i];
                if (built.source.pieces[i].edge != st.across || std::abs(t.a.y - lw->y) > 1e-6 || std::abs(t.b.y - lw->y) > 1e-6) continue;
                step += std::abs(t.b.x - t.a.x);
                check(std::abs((t.a.x + t.b.x) / 2 - (lw->x + le->x) / 2) < 0.21, name + ": the crossing line's step in its middle");
            }
            check(step > 0.3 && step < 0.5, name + ": the crossing line a step along the level one (" + std::to_string(step) + " columns)");
            // The level piece behind it: on the level line's row, S on it, joined at both its ends.
            check(std::abs(sw->y - lw->y) < 1e-6, name + ": S on the level line's row (the piece S–slip level)");
            bool from_s = false, to_slip = false, level = true;
            for (std::size_t i = 0; i < built.layout.tracks.size(); ++i) {
                if (built.source.pieces[i].edge != st.level_west) continue;
                const auto& t = built.layout.tracks[i];
                for (const auto& pnt : {t.a, t.b}) {
                    if (std::abs(pnt.x - sw->x) < 1e-6 && std::abs(pnt.y - sw->y) < 1e-6) from_s = true;
                    if (std::abs(pnt.x - lw->x) < 1e-6 && std::abs(pnt.y - lw->y) < 1e-6) to_slip = true;
                }
                level = level && std::abs(t.a.y - lw->y) < 1e-6 && std::abs(t.b.y - lw->y) < 1e-6;
            }
            check(from_s && to_slip, name + ": the piece S–slip joined at both its ends");
            check(level, name + ": and drawn level");
        }
        // Built again: the same symbol (no order of the switches in it).
        check(diagram::write_layout(diagram::build(st.m.s).layout) == diagram::write_layout(diagram::build(st.m.s).layout), "double slip: built twice, the same layout");
    }
    expect_clean(diagram::build(junction_station().s, {}, diagram::console_spacing), "junction station, a console's layout");
    expect_clean(diagram::build(junction_station().s), "junction station");
    {
        const auto built = diagram::build(terminal_station().s);
        expect_clean(built, "terminal");
        check(built.layout.buffers.size() == 4, "terminal: four buffers (" + std::to_string(built.layout.buffers.size()) + ")");
    }
    {
        const auto built = diagram::build(hump_station().s);
        expect_clean(built, "hump's bowl");
        // The tracks in their order down the ladder.
        bool ordered = true;
        for (int i = 1; i < 6; ++i) {
            const auto a = track_row(built.layout, std::to_string(i)), b = track_row(built.layout, std::to_string(i + 1));
            if (!a || !b || !(*b < *a)) ordered = false;
        }
        check(ordered, "hump's bowl: tracks 1–6 one under another");
    }
    {
        // Every numbered track at the station's scale (dispatchers 2026-12-24: Краснодар-1's
        // sorting tracks a column or two long for 330-710 m, «лучше пусть станция не влезает, чем
        // будет каша»). The bowl's six tracks, 880-1100 m behind its ladder (an access group's dead
        // ends: five columns at most before), each drawn along its level line at least 0.75 of a
        // column to 90 m, with no crossing, overlap or bad switch for it; in the overview and in a
        // console's layout.
        const auto m = hump_station();
        for (const bool console : {false, true}) {
            const auto built = console ? diagram::build(m.s, {}, diagram::console_spacing) : diagram::build(m.s);
            const std::string name = console ? "hump's bowl at the station's scale, a console's layout" : "hump's bowl at the station's scale";
            const auto& r = built.report;
            check(r.extra_crossings == 0 && r.overlaps == 0 && r.bad_switches == 0,
                  name + ": a clean drawing (" + std::to_string(r.extra_crossings) + ", " + std::to_string(r.overlaps) + ", " +
                      std::to_string(r.bad_switches) + ")");
            for (std::size_t t = 0; t < m.s.tracks.size(); ++t) {
                double metres = 0.0, level = 0.0;
                for (const auto& e : m.s.edges)
                    if (e.track == static_cast<int>(t)) metres += e.length;
                const std::string section = m.s.tracks[t].number + "П";
                for (const auto& p : built.layout.tracks)
                    if (p.section == section && std::abs(p.a.y - p.b.y) < 1e-9) level += std::abs(p.b.x - p.a.x);
                const double least = std::floor(0.75 * metres / 90.0) - 1.0;
                std::printf("%s: track %s, %.0f m, %.1f columns level\n", name.c_str(), m.s.tracks[t].number.c_str(), metres, level);
                check(level >= least, name + ": track " + m.s.tracks[t].number + " at least " + std::to_string(least) + " columns (" +
                                          std::to_string(level) + ")");
            }
        }
    }
    {
        // On a console a ladder of switches is one slanting line, its tracks on rows one after another from
        // it (a tester, 2026-12-28, Краснодар-1's west throat: tracks 13-18 were drawn so, 7-12 climbed each
        // by a step of its own from switches on one row; streets.cpp).
        // Two switches are one as well (testers 2026-12-29, Березовский's 29-33 and 20-24: tracks 3 and 5).
        for (const int switches : {5, 2}) {
            const std::string name = "a ladder of " + std::to_string(switches) + " switches, a console's layout";
            const auto st = ladder_station(switches);
            const auto built = diagram::build(st.m.s, {}, diagram::console_spacing);
            expect_clean(built, name);
            const auto& r = built.report.streets;
            check(r.found == 1 && r.before == 0 && r.straight == 1 && r.result == diagram::Report::Streets::Result::kept,
                  name + ": one found, level before, one line now (" + std::to_string(r.found) + ", " + std::to_string(r.before) + ", " +
                      std::to_string(r.straight) + ")");
            std::vector<diagram::Point> at;
            for (const auto v : st.ladder)
                for (std::size_t i = 0; i < built.source.switches.size(); ++i)
                    if (built.source.switches[i].node == v) at.push_back(built.layout.switches[i].at);
            check(at.size() == st.ladder.size(), name + ": its switches drawn");
            for (std::size_t k = 0; k < at.size(); ++k) {
                const auto own = track_row(built.layout, std::to_string(k + 2)), next = track_row(built.layout, std::to_string(k + 3));
                check(own && std::abs(at[k].y - *own) < 1e-9,
                      name + ": switch " + std::to_string(k + 1) + " on the row of track " + std::to_string(k + 2) + " (" + std::to_string(at[k].y) + ", " +
                          std::to_string(own.value_or(-1.0)) + ")");
                check(own && next && std::abs(*own - *next - 1.0) < 1e-9, name + ": track " + std::to_string(k + 3) + " on the next row");
                if (k == 0) continue;
                const double dx = at[k].x - at[k - 1].x, dy = at[k - 1].y - at[k].y;
                // A column to a row; at the signal between two of them a level step for it.
                check(k - 1 == st.joint ? dx > dy : std::abs(dx - dy) < 1e-9,
                      name + ": from switch " + std::to_string(k) + " on by the slanting line (" + std::to_string(dx) + ", " + std::to_string(dy) + ")");
            }
            check(built.report.climbs.rows_left == 0, name + ": no track climbs to its row (" + std::to_string(built.report.climbs.rows_left) + ")");
            check(built.report.main_lines.steps_left == 0 && built.report.main_lines.turns == 0, name + ": the main line level");
        }
    }
    {
        // A dead end's only signal stands by its switch wherever it is on the ground, past the dead end's
        // middle too (a tester, 2026-12-29, Ильичёвская ГРЭС's М5 at switch 13; columns.cpp).
        for (const double off : {40.0, 69.0, 110.0}) {
            const std::string name = "a dead end, its signal " + std::to_string(static_cast<int>(off)) + " m from the switch";
            const auto built = diagram::build(dead_end_station(off).s, {}, diagram::console_spacing);
            expect_clean(built, name);
            const auto signal = std::find_if(built.layout.signals.begin(), built.layout.signals.end(), [](const auto& s) { return s.name == "М5"; });
            check(signal != built.layout.signals.end() && built.layout.switches.size() == 2, name + ": drawn");
            if (signal == built.layout.signals.end()) continue;
            double nearest = 1e9;
            for (const auto& sw : built.layout.switches) nearest = std::min(nearest, std::abs(sw.at.x - signal->at.x));
            check(nearest < 3.5, name + ": by the switch (" + std::to_string(nearest) + " columns)");
        }
    }
    {
        // A level crossing's road is one line (a tester, 2026-12-28, on Немцово's four pieces of one: «переезд
        // должен быть в одну линию»; columns.cpp, road_rule): its signals on every track stand on their sides of
        // one column.
        const std::string name = "a road over two tracks, a console's layout";
        const auto common = [&](const diagram::BuildResult& built) {
            const auto x = [&](const char* signal) {
                const auto* g = built.layout.find_signal(signal);
                check(g != nullptr, name + ": " + signal + " is drawn");
                return g ? g->at.x : 0.0;
            };
            return std::min(x("М2"), x("М4")) - std::max(x("М1"), x("М3"));
        };
        const auto apart = diagram::build(crossed_station(false).s, {}, diagram::console_spacing);
        const auto built = diagram::build(crossed_station(true).s, {}, diagram::console_spacing);
        expect_clean(built, name);
        check(common(apart) < 0.0, name + ": with no road the two places have no column in common (" + std::to_string(common(apart)) + ")");
        check(common(built) > 0.9, name + ": with it they have (" + std::to_string(common(built)) + ")");
        check(apart.report.roads.found == 0 && built.report.roads.found == 1 && built.report.roads.straight == 1 && built.report.roads.kept, name + ": the report says so");
        // An overview has no roads and is laid out as ever.
        check(diagram::write_layout(diagram::build(crossed_station(true).s).layout) == diagram::write_layout(diagram::build(crossed_station(false).s).layout), name + ": an overview is as without it");
    }
    {
        // The signals abreast before a throat in one column (a dispatcher among the testers, 2026-12-28, Немцово:
        // «М1 поставь в один ряд с М3, М5 и М7»; columns.cpp, abreast_rule).
        const std::string name = "signals abreast, a console's layout";
        const auto off = [&](const diagram::BuildResult& built, const char* one, const char* other) {
            const auto *a = built.layout.find_signal(one), *b = built.layout.find_signal(other);
            check(a && b, name + ": " + one + " and " + other + " are drawn");
            return a && b ? std::abs(a->at.x - b->at.x) : 1e9;
        };
        const auto built = diagram::build(abreast_station(20.0).s, {}, diagram::console_spacing);
        expect_clean(built, name);
        check(off(built, "М1", "М3") < 1e-6 && off(built, "Н", "НД") < 1e-6, name + ": М1 by М3, Н by НД (" + std::to_string(off(built, "М1", "М3")) + ", " + std::to_string(off(built, "Н", "НД")) + ")");
        check(built.report.abreast.found == 2 && built.report.abreast.straight == 2 && built.report.abreast.before < 2 && built.report.abreast.kept,
              name + ": the report says so (" + std::to_string(built.report.abreast.found) + ", " + std::to_string(built.report.abreast.before) + " > " +
                  std::to_string(built.report.abreast.straight) + ")");
        const auto far = diagram::build(abreast_station(200.0).s, {}, diagram::console_spacing);
        check(far.report.abreast.found == 1, name + ": 200 m apart they are no group (" + std::to_string(far.report.abreast.found) + ")");
    }
    {
        // An access track no longer than to the entry, its name past its end however long (a dispatcher among the
        // testers, 2026-12-29, Немцово: «ПНП не должны выходить за входные по расстоянию»; columns.cpp, ends_access).
        const std::string name = "an access track, a console's layout";
        double first = 0.0;
        for (const std::string works : {"п/п", "п/п Фанерный комбинат имени кого-то"}) {
            const auto built = diagram::build(access_station(works).s, {}, diagram::console_spacing);
            expect_clean(built, name);
            const auto* entry = built.layout.find_signal("Н");
            const auto end = std::find_if(built.layout.stretch_ends.begin(), built.layout.stretch_ends.end(), [&](const auto& e) { return e.name == "← " + works; });
            check(entry && end != built.layout.stretch_ends.end() && end->right, name + ": «" + works + "» stands past the end");
            if (!entry || end == built.layout.stretch_ends.end()) continue;
            double outer = 1e9;
            for (const auto& t : built.layout.tracks)
                if (std::abs(t.a.y - std::round(end->at.y)) < 1e-6 && std::abs(t.b.y - t.a.y) < 1e-6) outer = std::min({outer, t.a.x, t.b.x});
            check(outer >= entry->at.x - 1e-6 && end->at.x < outer, name + ": it ends by Н (" + std::to_string(outer) + ", Н " + std::to_string(entry->at.x) + ")");
            if (first == 0.0) first = built.layout.find_signal("М11")->at.x - outer;
            check(std::abs(built.layout.find_signal("М11")->at.x - outer - first) < 1e-6, name + ": no longer for a longer name");
            check(built.layout.view[0] < end->at.x - 1.0, name + ": the window has room for the name");
        }
    }
    {
        // A line that comes round goes back amid a track, not at a switch (a dispatcher among the testers,
        // 2026-12-30, Ильичёвск-I: «Ч1Б далеко от своего места»; slice.cpp, Node::Kind::turn).
        const std::string name = "a line that comes round, a console's layout";
        const auto built = diagram::build(round_station().s, {}, diagram::console_spacing);
        expect_clean(built, name);
        for (const auto& s : built.layout.signals)
            check(s.dir == (s.name.starts_with("Н") ? +1 : -1), name + ": " + s.name + " faces its way (" + std::to_string(s.dir) + ")");
        const auto *own = built.layout.find_signal("Ч1Б"), *beside = built.layout.find_signal("Н10");
        check(own && beside && own->at.x > beside->at.x && own->at.x - beside->at.x < 8.0, name + ": Ч1Б by the park's throat");
    }
    {
        // It goes back at the line's middle, not in the short piece between a signal and the switch it stands by, though
        // the signal's letter would face its way so (a dispatcher among the testers, 2026-12-31, Ильичёвск-I's ЧМ2Б,
        // drawn at the other end of its line: «если по факту стоит у 55 стрелки, перенеси его тоже туда ближе»).
        const std::string name = "a line that comes round, its signal's letter the other way's, a console's layout";
        const auto built = diagram::build(round_station("Н").s, {}, diagram::console_spacing);
        expect_clean(built, name);
        const auto *own = built.layout.find_signal("Н1Б"), *beside = built.layout.find_signal("Н10");
        check(own && beside && own->dir == -1 && own->at.x > beside->at.x && own->at.x - beside->at.x < 8.0,
              name + ": Н1Б by the park's throat (" + (own ? std::to_string(own->dir) + ", " + std::to_string(own->at.x) : "none") + ")");
    }
    {
        // A main line does not end where a line goes back amid its track: the way through the station is the main one.
        const std::string name = "a line that comes round by the straight way, a console's layout";
        const auto built = diagram::build(round_station("Ч", true).s, {}, diagram::console_spacing);
        expect_clean(built, name);
        const auto& lines = built.report.main_lines;
        check(!lines.tracks.empty() && lines.tracks.front() == std::vector<std::string>{"I"} && lines.steps_left == 0 && lines.turns == 0, name + ": I level through the station");
    }
    {
        // The line that goes back does it by an arc, from the one row to the other, and its loop is as long as what
        // stands on it asks, not as the ground has it (a dispatcher among the testers, 2026-12-31, Ильичёвск-I's 2Б:
        // «Петлю надо скруглить и покороче сделать»; crossings.cpp, turn_arc).
        for (const double road : {0.0, 60.0, 200.0}) {
            const std::string name = std::string("a loop") + (road > 0.0 ? ", a road " + std::to_string(static_cast<int>(road)) + " m on it" : "") + ", a console's layout";
            const auto built = diagram::build(round_station("Ч", false, road).s, {}, diagram::console_spacing);
            expect_clean(built, name);
            const auto loops = drawn_loops(built.layout);
            check(loops.size() == 1, name + ": one line goes back (" + std::to_string(loops.size()) + ")");
            if (loops.size() != 1) continue;
            const auto& loop = loops.front();
            const auto screen = [](const diagram::Point p) { return diagram::Point{p.x * diagram::console_spacing.xscale, p.y * diagram::console_spacing.yscale}; };
            double sharpest = 0.0; // degrees
            std::vector<double> rows, lengths;
            for (const auto& way : loop.ways) {
                diagram::Point u{0.0, way[1].y > way[0].y ? 1.0 : -1.0}; // it leaves its outermost point upright
                double level = 1e9;
                for (std::size_t i = 1; i < way.size() && level > 1e8; ++i) {
                    const auto a = screen(way[i - 1]), b = screen(way[i]);
                    const double l = std::hypot(b.x - a.x, b.y - a.y);
                    const diagram::Point v{(b.x - a.x) / l, (b.y - a.y) / l};
                    sharpest = std::max(sharpest, std::acos(std::clamp(u.x * v.x + u.y * v.y, -1.0, 1.0)) * 180.0 / 3.14159265358979);
                    u = v;
                    if (std::abs(way[i].y - way[i - 1].y) < 1e-6) level = way[i].y;
                }
                rows.push_back(level);
                lengths.push_back(std::abs(way.back().x - way.front().x));
            }
            check(sharpest < 20.0, name + ": no corner on it (" + std::to_string(sharpest) + " degrees)");
            check(rows[0] < 1e8 && rows[1] < 1e8 && std::abs(rows[0] - rows[1]) > 0.5 && std::abs((rows[0] + rows[1]) / 2 - loop.at.y) < 1e-6, name + ": from one row to the other");
            check(std::max(lengths[0], lengths[1]) <= (road > 0.0 ? 4.0 : 3.0),
                  name + ": short, " + std::to_string(lengths[0]) + " and " + std::to_string(lengths[1]) + " columns");
        }
    }
    {
        // A line that runs straight on over a switch on the ground does not climb to it and send a way back down beside
        // itself (a dispatcher among the testers, 2026-12-31, on Ильичёвск-I's 29-21 to track 16: «если в мире она
        // прямая, то лучше сделать прямой»; near_rows.cpp, straight_ways).
        const std::string name = "a lead straight on over its switches, a console's layout";
        const auto st = straight_lead();
        const auto built = diagram::build(st.m.s, {}, diagram::console_spacing);
        expect_clean(built, name);
        const auto& r = built.report;
        const auto at = [&](const std::uint32_t v) {
            for (std::size_t i = 0; i < built.source.switches.size(); ++i)
                if (built.source.switches[i].node == v) return built.layout.switches[i].at;
            return diagram::Point{1e9, 1e9};
        };
        const auto row = track_row(built.layout, "16");
        check(r.back_switches == 0, name + ": no way goes back (" + std::to_string(r.back_switches) + ")");
        check(r.straight_ways.found == 1 && r.straight_ways.level == 1,
              name + ": found and drawn level (" + std::to_string(r.straight_ways.found) + ", " + std::to_string(r.straight_ways.level) + ")");
        check(row && std::abs(at(st.s21).y - at(st.s29).y) < 1e-6 && std::abs(*row - at(st.s21).y) < 1.0,
              name + ": 29, 21 and 16 on one row (" + std::to_string(at(st.s29).y) + ", " + std::to_string(at(st.s21).y) + ")");
    }
    {
        // A line's own switch and signal, by the switch it comes from on the ground, stand by it on the drawing too: the
        // line goes up to its row past them (a dispatcher among the testers, 2026-12-31, Ильичёвск-I: «13СС и Ч1Б
        // перенеси ближе к стрелке 9»; rows.cpp, low_throats). Not where it has only a row or two to go up.
        for (const int tracks : {7, 2}) {
            const std::string name = "a line over a yard of " + std::to_string(tracks) + ", a console's layout";
            const auto st = line_over_yard(tracks);
            const auto built = diagram::build(st.m.s, {}, diagram::console_spacing);
            expect_clean(built, name);
            const auto at = [&](const std::uint32_t v) {
                for (std::size_t i = 0; i < built.source.switches.size(); ++i)
                    if (built.source.switches[i].node == v) return built.layout.switches[i].at;
                return diagram::Point{1e9, 1e9};
            };
            const auto from = at(st.from), throat = at(st.throat);
            const auto* signal = built.layout.find_signal("Ч1Б");
            const auto row = track_row(built.layout, "1Б");
            check(signal && row, name + ": Ч1Б and its track drawn");
            if (!signal || !row) continue;
            const double up = *row - from.y;
            const bool low = tracks > 2;
            check(built.report.low_throats.drawn == (low ? 1u : 0u), name + ": drawn by the switch it comes from (" + std::to_string(built.report.low_throats.drawn) + ")");
            if (low)
                check(up > 6.0 && throat.y - from.y < 2.5 && std::abs(signal->at.y - throat.y) < 1.0 && signal->at.x - from.x < 9.0,
                      name + ": its own switch and signal by the switch it comes from (" + std::to_string(throat.y - from.y) + " rows of " + std::to_string(up) + ", " +
                          std::to_string(signal->at.x - from.x) + " columns)");
        }
    }
    {
        // A switch a line comes to by a slant stands on the nearer way's row: no way goes back beside the slant (a
        // dispatcher among the testers, 2026-12-28 and 2026-12-31: «сделай везде как на первом»; rows.cpp).
        const std::string name = "a park beside a longer track, a console's layout";
        const auto built = diagram::build(park_beside_21().s, {}, diagram::console_spacing);
        expect_clean(built, name);
        check(built.report.back_switches == 0, name + ": no way goes back (" + std::to_string(built.report.back_switches) + ")");
    }
    {
        // A dead end stops before a line it does not cross on the ground (a tester, 2026-12-31, Краснодарская's 27:
        // «это что за не существующее пересечение?»; build.cpp, dead_ends_across).
        const std::string name = "a dead end that turns away, a console's layout";
        const auto built = diagram::build(dead_end_turning_away().s, {}, diagram::console_spacing);
        expect_clean(built, name);
    }
    {
        // Two tracks of one number (Успенская's 43: a yard's and a depot's): each line of it has the number.
        auto m = crossed_station(false);
        const auto d = m.sw(-1200, 0); // a siding off the line before the station, its track «3» too
        m.s.edges[0].b = d;
        m.s.edges[0].line.back() = {-1200, 0};
        m.s.edges[0].length = m.s.edges[0].to = 300;
        const std::uint32_t a = 2;
        m.s.nodes[d].edges[0] = 0;
        m.edge(d, 1, a, 0);
        m.edge(d, 2, m.end(-950, 10), 0, 1, {{-1150, 10}});
        const auto built = diagram::build(m.s, {}, diagram::console_spacing);
        expect_clean(built, "two tracks of one number");
        std::vector<double> rows;
        for (const auto& l : built.layout.track_labels)
            if (l.text == "3") rows.push_back(l.at.y);
        check(rows.size() == 2 && rows[0] != rows[1], "two tracks of one number: the number over each (" + std::to_string(rows.size()) + ")");
    }
    {
        // Between a level plus and a minus at 45 degrees: a number 14 wide, 10 high, its middle 12 off the plus's line.
        // Its near corner on the minus's line where along - 7 = 12 + 5.
        const double at = diagram::SwitchGlyph::clear_of_minus({1.0, 0.0}, {std::sqrt(0.5), std::sqrt(0.5)}, 12.0, {7.0, 5.0});
        check(std::abs(at - 24.0) < 1e-9, "a number between its plus and its minus clears the minus's line (" + std::to_string(at) + ")");
        const double other = diagram::SwitchGlyph::clear_of_minus({-1.0, 0.0}, {-std::sqrt(0.5), -std::sqrt(0.5)}, 12.0, {7.0, 5.0});
        check(std::abs(other - 24.0) < 1e-9, "the same the other way round");
        diagram::Layout l;
        diagram::SwitchGlyph s;
        s.number = "4";
        s.stem = {1.0, 0.0};
        s.plus = {-1.0, 0.0};
        s.minus = {-1.0, 1.0};
        s.between = true;
        l.switches.push_back(s);
        const auto read = diagram::parse_layout(diagram::write_layout(l)).layout;
        check(read && read->switches.size() == 1 && read->switches[0].between && !read->switches[0].other_side, "a number between its plus and its minus, written and read back");
    }
    // Two switches of one row with their plus ways toward one another, a column apart: their numbers side by side, neither
    // past the other switch.
    {
        diagram::Layout l;
        const auto put = [&](const char* number, const double x, const double dir) {
            diagram::SwitchGlyph s;
            s.number = number;
            s.at = {x, 0.0};
            s.stem = {x - dir, 0.0};
            s.plus = {x + dir, 0.0};
            s.minus = {x + dir, 1.0};
            l.switches.push_back(s);
        };
        put("192", 10.0, 1.0);
        put("188", 11.0, -1.0);
        check(l.faces(l.switches[0]) == &l.switches[1] && l.faces(l.switches[1]) == &l.switches[0], "two switches that face one another");
        check(diagram::count_labels(l, {}).overlaps == 0, "their numbers do not overlap");
        check(diagram::SwitchGlyph::facing_most(30.0, 10.0) == 5.0 && diagram::SwitchGlyph::facing_most(30.0, 20.0) < 0.0, "a number ends by the middle between the two");
        check(diagram::SwitchGlyph::facing_tries(false)[1] < 0.0, "the second one's goes away from the first's");
        l.switches[1].plus = {13.0, 0.0};
        check(!l.faces(l.switches[0]) && !l.faces(l.switches[1]), "one facing another that does not");
    }
    for (const bool over : {false, true}) {
        const auto m = scissors_station(over);
        const auto built = diagram::build(m.s, {}, diagram::console_spacing);
        const std::string name = over ? "scissors, a plus over the crossing" : "scissors, every plus along its track";
        expect_clean(built, name);
        const auto& l = built.layout;
        // By the ends of their tracks: 50's and 51's switches, west and east of the crossing.
        const diagram::SwitchGlyph *at[4] = {};
        for (std::size_t i = 0; i < l.switches.size(); ++i)
            for (std::size_t k = 0; k < 4; ++k)
                if (built.source.switches[i].node == m.scissors[k]) at[k] = &l.switches[i];
        check(at[0] && at[1] && at[2] && at[3], name + ": its four switches");
        if (!at[0] || !at[1] || !at[2] || !at[3]) continue;
        std::printf("%s: bent %zu, straight %zu; %d x %d\n", name.c_str(), built.report.scissors.found, built.report.scissors.drawn, built.report.columns, built.report.rows);
        check(at[0]->at.y == at[2]->at.y && at[1]->at.y == at[3]->at.y && at[0]->at.y != at[1]->at.y, name + ": both tracks straight through it");
        const double other = at[0]->at.y - at[1]->at.y;
        const auto across = [&](const diagram::Point& p) { return (p.y - at[3]->at.y) * other > 0.0; };
        check(across(over ? at[3]->plus : at[3]->minus) && !across(over ? at[3]->minus : at[3]->plus), name + ": the plus and the minus as they are");
        check(at[3]->stem.y == at[3]->at.y, name + ": the line level past it");
        check(built.report.scissors.found == (over ? 1u : 0u) && built.report.scissors.drawn == built.report.scissors.found, name + ": bent only with the plus over the crossing");
    }
    {
        const auto m = two_parks();
        const auto built = diagram::build(m.s);
        expect_clean(built, "two parks");
        for (const char* park : {"Парк А", "Парк Б"}) {
            const auto view = diagram::park_view(built, m.s, park);
            std::size_t stubs = 0;
            for (const auto& t : view.tracks) {
                const bool whole = std::any_of(built.layout.tracks.begin(), built.layout.tracks.end(), [&](const auto& u) {
                    return std::abs(u.a.x - t.a.x) < 1e-6 && std::abs(u.a.y - t.a.y) < 1e-6 && std::abs(u.b.x - t.b.x) < 1e-6 &&
                           std::abs(u.b.y - t.b.y) < 1e-6;
                });
                if (!whole) ++stubs;
            }
            check(stubs > 0, std::string(park) + ": a stub toward its neighbour");
            const std::string other = std::string(park) == "Парк А" ? "Парк Б" : "Парк А";
            check(std::any_of(view.stretch_ends.begin(), view.stretch_ends.end(), [&](const auto& e) { return e.name.find(other) != std::string::npos; }),
                  std::string(park) + ": its stub names " + other);
            const auto count = diagram::count_labels(view, {});
            check(count.overlaps == 0, std::string(park) + ": no labels overlap");
            const auto own = std::string(park) == "Парк А" ? std::vector<std::string>{"1", "2"} : std::vector<std::string>{"3", "4"};
            for (const auto& n : own) check(track_row(view, n).has_value(), std::string(park) + ": its track " + n + " numbered");
        }
    }
}

// Uspensk's consoles (testers 2026-12-20, docs "State (2026-12-20, round 3)"): the route and exit
// signals by the throats they guard; Озёрное-I's wye (27, 27А, 27Б, 27В) a triangle, its apex between
// its two switches on the line and off their row; Усть-Богородск's double slips drawn along their X;
// no label over a track's line at Власово (М4 by the crossover 2-4 was), few on the whole route.
void uspensk_consoles(const signalling::RouteTrack& track, const signalling::RouteStations& stations) {
    const auto console = [&](const char* name) -> std::optional<diagram::BuildResult> {
        const auto* st = stations.find(name);
        check(st != nullptr, std::string("Uspensk: ") + name + " found");
        if (!st) return std::nullopt;
        return diagram::build(diagram::slice(track, *st), {}, diagram::console_spacing);
    };
    const auto columns_apart = [](const diagram::Layout& l, const char* signal, const char* sw) {
        const auto* a = l.find_signal(signal);
        const auto* b = l.find_switch(sw);
        return a && b ? std::abs(a->at.x - b->at.x) : 1e9;
    };
    if (const auto o = console("Озёрное-I")) {
        const auto& l = o->layout;
        for (const auto& [signal, sw] : {std::pair{"НI", "8"}, std::pair{"Н2", "12"}}) {
            const double d = columns_apart(l, signal, sw);
            std::printf("Озёрное-I: %s %.1f columns from switch %s\n", signal, d, sw);
            check(d <= 4.0, std::string("Озёрное-I: ") + signal + " by switch " + sw + " (" + std::to_string(d) + " columns)");
        }
        const auto* s11 = l.find_switch("11");
        const auto* s13 = l.find_switch("13");
        const auto* s15 = l.find_switch("15");
        check(s11 && s13 && s15, "Озёрное-I: the wye's switches 11, 13, 15");
        if (s11 && s13 && s15)
            check(std::min(s11->at.x, s13->at.x) < s15->at.x && s15->at.x < std::max(s11->at.x, s13->at.x) && s15->at.y != s11->at.y &&
                      s15->at.y != s13->at.y,
                  "Озёрное-I: the wye a triangle, its apex 15 between 11 and 13, off their row");
        check(o->report.extra_crossings == 0 && o->report.bad_switches == 0, "Озёрное-I: no extra crossing, no bad switch");
    }
    if (const auto l = console("Лесногорск"))
        for (const auto& [signal, sw] : {std::pair{"ЧI", "11"}, std::pair{"НМI", "38"}}) {
            const double d = columns_apart(l->layout, signal, sw);
            std::printf("Лесногорск: %s %.1f columns from switch %s\n", signal, d, sw);
            check(d <= 4.0, std::string("Лесногорск: ") + signal + " by switch " + sw + " (" + std::to_string(d) + " columns)");
        }
    if (const auto u = console("Усть-Богородск"))
        check(u->report.extra_crossings == 0 && u->report.bad_switches == 0,
              "Усть-Богородск: its double slips along their X, no extra crossing, no bad switch (" + std::to_string(u->report.extra_crossings) + ", " +
                  std::to_string(u->report.bad_switches) + ")");
    // Its scissors crossover 186, 188, 190, 192 («это 4 стрелки и глухое между ними»): the map has 186's plus over the
    // crossing, the switch is turned (signalling::find_crossovers). The two tracks straight through it, the crossovers
    // across; past 186 the line goes off to track 27's row.
    if (const auto u = console("Успенская")) {
        within_effort("Успенская", u->report, {7, 123, 2547, 393377944, 3117948});
        const auto& l = u->layout;
        const auto *s186 = l.find_switch("186"), *s188 = l.find_switch("188"), *s190 = l.find_switch("190"), *s192 = l.find_switch("192");
        check(s186 && s188 && s190 && s192, "Успенская: switches 186, 188, 190, 192");
        if (s186 && s188 && s190 && s192) {
            check(s186->at.y == s190->at.y && s188->at.y == s192->at.y && s186->at.y != s188->at.y, "Успенская: 190 and 186 on one row, 192 and 188 on the other");
            const double over = s188->at.y - s186->at.y;
            for (const auto* s : {s186, s190})
                check((s->minus.y - s->at.y) * over > 0.0 && s->plus.y == s->at.y, "Успенская: " + s->number + "'s plus along the track, its minus over the crossing");
            check(s186->stem.y == s186->at.y, "Успенская: the line level past 186");
            const auto on_row = [&](const char* track, const diagram::Point& at) { // it has another 50 and 51 elsewhere
                return std::any_of(l.track_labels.begin(), l.track_labels.end(), [&](const auto& t) { return t.text == track && std::abs(t.at.y - at.y) < 1.0 && std::abs(t.at.x - at.x) < 30.0; });
            };
            check(on_row("51", s190->at) && on_row("50", s192->at), "Успенская: tracks 51 and 50 on the rows of their switches");
        }
        check(u->report.scissors.found == 1 && u->report.scissors.drawn == 1, "Успенская: its one bent scissors crossover drawn straight");
    }
    // Switch 4's number away from НIА's lamps, and its stroke with it.
    if (const auto u = console("Успенская-II")) {
        const auto* s4 = u->layout.find_switch("4");
        check(s4 && s4->between && !s4->other_side, "Успенская-II: switch 4's number and its stroke on one side of the line");
    }
    if (const auto v = console("Власово")) {
        diagram::LabelView window;
        window.width = 2400;
        window.height = 1200;
        window.xscale = v->layout.xscale;
        window.yscale = v->layout.yscale;
        window.switch_numbers = true;
        const auto count = diagram::count_labels(v->layout, window);
        check(count.on_tracks == 0 && count.overlaps == 0, "Власово: no label over a track's line or another label (" + std::to_string(count.on_tracks) + ", " +
                                                               std::to_string(count.overlaps) + ")");
    }
    std::size_t on_tracks = 0, labels = 0;
    for (const auto& st : stations.stations) {
        const auto sl = diagram::slice(track, st);
        if (sl.edges.empty()) continue;
        const auto built = diagram::build(sl, {}, diagram::console_spacing);
        on_tracks += built.report.whole.on_tracks;
        labels += built.report.whole.labels;
    }
    std::printf("Uspensk, the consoles' layouts: %zu labels, %zu over a track's line\n", labels, on_tracks);
    check(on_tracks * 50 <= labels, "Uspensk: labels over a track's line, one in 50 at most (" + std::to_string(on_tracks) + " of " + std::to_string(labels) + ")");
}

// Kuban's consoles (testers 2026-12-21, docs "State (2026-12-21)"): at Ведмидивка track 12 leaves
// switch 28 by its minus through 32 with no crossing (the connector 28-34 drawn past its signal М20
// on the row between); at Староминская-Тимашевская the line 47-49-53 together (49 went down to its
// track 13Д, a huge «V»), 2Д (47's other branch, beside the line on site) crossing nothing, and
// tracks 9, 10 not pulled short beside 7, 8; at Титаровка track 4 as long
// as I beside it, its switch 8 past 22 as on site; the platforms drawn (Тимашевская-1, Деревянковка,
// Староминская-Тимашевская) and read back.
// The rows' second way (build.cpp, lines that may step a row): what decided it, printed for the
// checks by eye (dispatchers 2026-12-24, the spacing between rows).
void print_soft_rows(const std::string& name, const diagram::Report& r) {
    using Result = diagram::Report::SoftRows::Result;
    const auto& s = r.soft_rows;
    const char* why = s.result == Result::kept          ? "kept"
                      : s.result == Result::no_links    ? "no tail or curve"
                      : s.result == Result::taller      ? "taller"
                      : s.result == Result::not_closer  ? "rows not closer"
                      : s.result == Result::more_faults ? "more faults"
                      : s.result == Result::more_labels ? "more labels over one another"
                                                        : "not tried";
    std::printf("%s: soft rows %s: links %zu (joined again %zu), step %d, rows %d / %d, energy %.2f / %.2f, %s seed, %zu block moves, "
                "faults %zu %zu %zu / %zu %zu %zu, labels %zu / %zu; last pass %d\n",
                name.c_str(), why, s.links, s.rejoined, s.step, s.rows, s.rows_whole, s.energy, s.energy_whole, s.from_top ? "top" : "bottom",
                s.block_moves, s.extra, s.bad, s.overlaps, s.extra_whole, s.bad_whole, s.overlaps_whole, s.labels, s.labels_whole, r.last_pass);
    for (const auto& o : s.overlap_places) std::printf("%s:   its overlap %s\n", name.c_str(), o.c_str());
    for (const auto& o : r.overlap_places) std::printf("%s:   overlap %s\n", name.c_str(), o.c_str());
    using GapResult = diagram::Report::PlatformGaps::Result;
    const auto said = [](const diagram::Report::PlatformGaps& g) {
        return g.result == GapResult::kept           ? "kept"
               : g.result == GapResult::more_faults  ? "not kept: more faults"
               : g.result == GapResult::more_labels  ? "not kept: more labels over one another"
               : g.result == GapResult::lengths_lost ? "not kept: the tracks' lengths lost"
               : g.result == GapResult::no_closer    ? "not kept: no island closer"
                                                     : "no block to move";
    };
    const auto& g = r.platform_gaps;
    if (g.wide > 0)
        std::printf("%s: platforms' gaps over two rows %zu, blocks moved a row %zu, left %zu, %s\n", name.c_str(), g.wide, g.moves, g.left, said(g));
    const auto& ig = r.island_gaps;
    if (ig.wide > 0)
        std::printf("%s: islands' gaps over one row %zu, blocks moved a row %zu, left %zu, %s\n", name.c_str(), ig.wide, ig.moves, ig.left, said(ig));
}

// A platform's bar beside a level piece of its track (dispatchers 2026-12-24, «сделаны криво»):
// wholly on one side of the line, no other level line between them over their common columns, its
// near edge within 2.5 rows (diagram::platform_margin off it: a side bar's, an island's in a gap of one
// row; 0.72 off it: an island's in the middle of a gap of two).
// The side: +1 above the line, -1 below, 0 not beside.
int bar_beside(const diagram::Layout& l, const diagram::TrackPiece& t, const diagram::Platform& p) {
    const double y = t.a.y;
    const double lo = std::min(p.a.y, p.b.y), hi = std::max(p.a.y, p.b.y);
    const double x0 = std::max(std::min(t.a.x, t.b.x), std::min(p.a.x, p.b.x));
    const double x1 = std::min(std::max(t.a.x, t.b.x), std::max(p.a.x, p.b.x));
    if (x1 <= x0 || std::abs(t.a.y - t.b.y) > 1e-9) return 0;
    const int side = lo >= y - 1e-9 ? +1 : hi <= y + 1e-9 ? -1 : 0;
    if (side == 0) return 0;
    const double near_edge = std::abs((side > 0 ? lo : hi) - y);
    if (near_edge > 2.5) return 0;
    for (const auto& o : l.tracks) {
        if (std::abs(o.a.y - o.b.y) > 1e-9 || std::max(o.a.x, o.b.x) <= x0 || std::min(o.a.x, o.b.x) >= x1) continue;
        const double d = (o.a.y - y) * side;
        if (d > 1e-9 && d < near_edge - 1e-9) return 0;
    }
    return side;
}

void kuban_consoles(const signalling::RouteTrack& track, const signalling::RouteStations& stations) {
    const auto console = [&](const char* name) -> std::optional<diagram::BuildResult> {
        const auto* st = stations.find(name);
        check(st != nullptr, std::string("Kuban: ") + name + " found");
        if (!st) return std::nullopt;
        return diagram::build(diagram::slice(track, *st), {}, diagram::console_spacing);
    };
    const auto same = [](const diagram::Point a, const diagram::Point b) { return std::abs(a.x - b.x) < 1e-6 && std::abs(a.y - b.y) < 1e-6; };
    // From a switch along one of its ways (toward its next corner), piece by piece, to the next
    // switch: its number, "" at an end, "?" where the line branches with no switch.
    const auto next_switch = [&](const diagram::Layout& l, const diagram::Point from, const diagram::Point toward) -> std::string {
        const double dx = toward.x - from.x, dy = toward.y - from.y, dl = std::hypot(dx, dy);
        if (dl < 1e-9) return "?";
        std::size_t piece = l.tracks.size();
        for (std::size_t i = 0; i < l.tracks.size() && piece == l.tracks.size(); ++i) {
            const auto& t = l.tracks[i];
            const auto far = same(t.a, from) ? t.b : same(t.b, from) ? t.a : from;
            const double fx = far.x - from.x, fy = far.y - from.y, fl = std::hypot(fx, fy);
            if (fl > 1e-9 && std::abs(fx / fl - dx / dl) < 1e-6 && std::abs(fy / fl - dy / dl) < 1e-6) piece = i;
        }
        diagram::Point at = from;
        for (int steps = 0; piece < l.tracks.size() && steps < 1000; ++steps) {
            const auto& t = l.tracks[piece];
            at = same(t.a, at) ? t.b : t.a;
            if (const auto* sw = l.switch_at(at)) return sw->number;
            std::size_t next = l.tracks.size(), count = 0;
            for (std::size_t i = 0; i < l.tracks.size(); ++i)
                if (i != piece && (same(l.tracks[i].a, at) || same(l.tracks[i].b, at))) {
                    next = i;
                    ++count;
                }
            if (count == 0) return "";
            if (count > 1) return "?";
            piece = next;
        }
        return "?";
    };
    // A section's drawn length along x (its pieces' extent).
    const auto drawn = [](const diagram::Layout& l, const std::string& section) {
        double lo = 1e300, hi = -1e300;
        for (const auto& t : l.tracks)
            if (t.section == section) {
                lo = std::min({lo, t.a.x, t.b.x});
                hi = std::max({hi, t.a.x, t.b.x});
            }
        return hi > lo ? hi - lo : 0.0;
    };
    if (const auto o = console("Ведмидивка")) {
        const auto& l = o->layout;
        const auto* s28 = l.find_switch("28");
        check(s28 != nullptr, "Ведмидивка: switch 28");
        if (s28) {
            const auto minus = next_switch(l, s28->at, s28->minus), plus = next_switch(l, s28->at, s28->plus);
            std::printf("Ведмидивка: switch 28's minus leads to %s, its plus to %s\n", minus.c_str(), plus.c_str());
            check(minus == "32", "Ведмидивка: track 12 leaves switch 28 by its minus, through 32 (" + minus + ")");
            check(plus == "34", "Ведмидивка: switch 28's plus leads to 34 (" + plus + ")");
        }
        check(o->report.extra_crossings == 0 && o->report.bad_switches == 0, "Ведмидивка: no extra crossing, no bad switch (" +
                                                                                  std::to_string(o->report.extra_crossings) + ", " +
                                                                                  std::to_string(o->report.bad_switches) + ")");
    }
    if (const auto o = console("Староминская-Тимашевская")) {
        const auto& l = o->layout;
        const auto* s47 = l.find_switch("47");
        const auto* s49 = l.find_switch("49");
        const auto* s53 = l.find_switch("53");
        check(s47 && s49 && s53, "Староминская-Тимашевская: switches 47, 49, 53");
        if (s47 && s49 && s53) {
            std::printf("Староминская-Тимашевская: 47 at (%.1f, %.1f), 49 at (%.1f, %.1f), 53 at (%.1f, %.1f)\n", s47->at.x, s47->at.y, s49->at.x,
                        s49->at.y, s53->at.x, s53->at.y);
            check(s49->at.y == s53->at.y && std::abs(s47->at.y - s49->at.y) <= 2.0 && std::abs(s53->at.x - s47->at.x) <= 8.0,
                  "Староминская-Тимашевская: 47, 49, 53 (90 m on site) together, 49 and 53 on one row");
        }
        // 2Д leaves 47 on the side of the station's tracks, the branches of 49 and 53 on the other:
        // no piece of it crosses another line (testers 2026-12-21: «2Д пересекает пути, которые
        // отходят от 49СП, 53СП»).
        std::size_t crossed = 0;
        const auto side = [](const diagram::Point a, const diagram::Point b, const diagram::Point c) {
            const double o = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            return o > 1e-9 ? 1 : o < -1e-9 ? -1 : 0;
        };
        for (const auto& t : l.tracks) {
            if (t.section != "2ДП") continue;
            for (const auto& u : l.tracks)
                if (u.section != "2ДП" && side(t.a, t.b, u.a) * side(t.a, t.b, u.b) < 0 && side(u.a, u.b, t.a) * side(u.a, u.b, t.b) < 0) {
                    std::printf("Староминская-Тимашевская: 2Д crosses %s\n", u.section.c_str());
                    ++crossed;
                }
        }
        check(crossed == 0, "Староминская-Тимашевская: 2Д crosses no other line (" + std::to_string(crossed) + ")");
        const double t8 = drawn(l, "8П"), t9 = drawn(l, "9П"), t10 = drawn(l, "10П");
        std::printf("Староминская-Тимашевская: tracks 8, 9, 10 drawn %.1f, %.1f, %.1f columns\n", t8, t9, t10);
        check(t8 > 0.0 && t9 >= 0.4 * t8 && t10 >= 0.4 * t8, "Староминская-Тимашевская: tracks 9 and 10 (780, 740 m) not pulled short beside 8 (1081 m)");
        check(o->report.overlaps == 0 && o->report.bad_switches == 0 && o->report.extra_crossings == 0,
              "Староминская-Тимашевская: no overlap, no bad switch, no extra crossing (" + std::to_string(o->report.extra_crossings) + ")");
        // 140 columns since 2026-12-24 (its tracks at the station's scale; 113 before).
        check(o->report.columns <= 140, "Староминская-Тимашевская: within 140 columns (" + std::to_string(o->report.columns) + ")");
    }
    if (const auto o = console("Титаровка")) {
        const auto& l = o->layout;
        const auto* s8 = l.find_switch("8");
        const auto* s9 = l.find_switch("9");
        const auto* s11 = l.find_switch("11");
        const auto* s12 = l.find_switch("12");
        const auto* s22 = l.find_switch("22");
        check(s8 && s9 && s11 && s12 && s22, "Титаровка: switches 8, 9, 11, 12, 22");
        if (s8 && s9 && s11 && s12 && s22) {
            const double four = s8->at.x - s11->at.x, one = s12->at.x - s9->at.x;
            std::printf("Титаровка: track 4 (11-8) %.1f columns, track I (9-12) %.1f\n", four, one);
            check(four >= 0.8 * one, "Титаровка: track 4 drawn about as long as I beside it (" + std::to_string(four) + ", " + std::to_string(one) + ")");
            check(s8->at.x >= s22->at.x, "Титаровка: switch 8 past 22, as on site");
        }
        check(o->report.extra_crossings == 0 && o->report.bad_switches == 0 && o->report.overlaps == 0, "Титаровка: a clean drawing");
    }
    // A stretch goes on past its cut on the cut's row (testers 2026-12-22: Краснодар-2's dead end
    // 19-27, 50 m off main track I past its «ЧД», drawn on I's row right after the stretch's
    // arrows): no level piece of 19, 21 or 27 on a stretch's row within 6 columns of its arrows.
    // They and 17 are access tracks off switch 22 (testers, from the ТРА's station plans: such
    // tracks have nothing to do with the entry signals): drawn by their switch, before «ЧД», 19
    // and 21 (350 m) as long as tracks.
    if (const auto o = console("Краснодар-2")) {
        const auto& l = o->layout;
        double chd = 1e300;
        for (const auto& t : l.tracks)
            if (t.section == "ЧД-1") chd = std::min({chd, t.a.x, t.b.x});
        std::size_t pieces = 0, on_row = 0;
        double far = -1e300, len19 = 0.0, len21 = 0.0;
        for (const auto& u : l.tracks) {
            if (u.section != "17П" && u.section != "19П" && u.section != "21П" && u.section != "27П") continue;
            far = std::max({far, u.a.x, u.b.x});
            if (u.section == "17П") continue;
            ++pieces;
            if (std::abs(u.a.y - u.b.y) > 1e-9) continue;
            if (u.section == "19П") len19 += std::abs(u.b.x - u.a.x);
            if (u.section == "21П") len21 += std::abs(u.b.x - u.a.x);
            for (const auto& t : l.tracks)
                if (t.stretch_dir != 0 && std::abs(t.a.y - u.a.y) < 1e-9 &&
                    std::max(std::min(t.a.x, t.b.x) - std::max(u.a.x, u.b.x), std::min(u.a.x, u.b.x) - std::max(t.a.x, t.b.x)) < 6.0)
                    ++on_row; // right after a stretch's arrows, as if the line went on
        }
        std::printf("Краснодар-2: 19, 21, 27: %zu pieces, %zu on a stretch's row; 17-27 end %.1f columns from «ЧД»; 19 %.1f, 21 %.1f "
                    "columns\n",
                    pieces, on_row, far - chd, len19, len21);
        check(pieces >= 3 && chd < 1e300, "Краснодар-2: tracks 19, 21, 27 and «ЧД»'s stretch drawn");
        check(on_row == 0, "Краснодар-2: 19, 21, 27 off the stretches' rows (" + std::to_string(on_row) + ")");
        check(far < chd - 1.0, "Краснодар-2: the access tracks 17-27 drawn by their switch, before «ЧД»");
        check(len19 >= 3.0 && len21 >= 3.0, "Краснодар-2: 19 and 21 drawn as long as 350 m tracks");
        check(o->report.extra_crossings == 0 && o->report.bad_switches == 0 && o->report.overlaps == 0, "Краснодар-2: a clean drawing");
    }
    // The platforms (testers 2026-12-21: «платформа для карликов», «п.6, п.4» «дичь»): by each
    // named track a bar beside its line (bar_beside), along it, no text when the name only says the
    // station and the track; an island in the middle of the gap between its two tracks; read back
    // from the layout's file.
    for (const auto& [name, wanted] : {std::pair<const char*, std::vector<std::string>>{"Тимашевская-1", {"I", "II", "4", "5", "7", "9"}},
                                       std::pair<const char*, std::vector<std::string>>{"Деревянковка", {"I", "II", "3"}},
                                       std::pair<const char*, std::vector<std::string>>{"Староминская-Тимашевская", {"I", "II", "IV", "3", "5"}}}) {
        const auto o = console(name);
        if (!o) continue;
        const auto back = diagram::parse_layout(diagram::write_layout(o->layout, &o->source));
        check(back.ok(), std::string(name) + ": its layout reads back: " + back.error);
        const auto& platforms = back.ok() ? back.layout->platforms : o->layout.platforms;
        for (const auto& p : platforms) {
            const double lo = std::min(p.a.y, p.b.y), hi = std::max(p.a.y, p.b.y);
            check(p.text.empty(), std::string(name) + ": no «п.N» text on a platform (" + p.text + ")");
            check(hi - lo >= 0.2, std::string(name) + ": a platform's bar seen (" + std::to_string(hi - lo) + " of a row)");
        }
        for (const auto& number : wanted) {
            bool found = false;
            for (const auto& t : o->layout.tracks) {
                if (t.section != number + "П" || std::abs(t.a.y - t.b.y) > 1e-9) continue;
                for (const auto& p : platforms)
                    if (bar_beside(o->layout, t, p) != 0) found = true;
            }
            check(found, std::string(name) + ": a platform beside track " + number);
        }
    }
    // Its length: the platform's metres on its track's own columns per metre (Тимашевская-1's п.5),
    // where they are on the track: the bars beside the track there cover it (an island's bar is
    // longer, one line for both its tracks' platforms, dispatchers 2026-12-24).
    if (const auto* st = stations.find("Тимашевская-1")) {
        const auto sl = diagram::slice(track, *st);
        const auto built = diagram::build(sl, {}, diagram::console_spacing);
        const Slice::Platform* p5 = nullptr;
        for (const auto& p : sl.platforms)
            if (p.text.size() >= 4 && p.text.substr(p.text.size() - 4) == "п.5") p5 = &p;
        check(p5 && p5->spans.size() == 1, "Тимашевская-1: platform п.5 in the slice, one stretch");
        if (p5 && p5->spans.size() == 1) {
            const auto& span = p5->spans.front();
            for (std::size_t i = 0; i < built.layout.tracks.size() && i < built.source.pieces.size(); ++i) {
                const auto& t = built.layout.tracks[i];
                const auto& src = built.source.pieces[i];
                if (t.section != "5П" || src.tdb != span.tdb || std::abs(t.a.y - t.b.y) > 1e-9) continue;
                const double metres = std::abs(src.to - src.from), columns = std::abs(t.b.x - t.a.x);
                const double want = (span.to - span.from) * columns / metres;
                // Where on the piece: its a end at src.from, its b end at src.to.
                const auto x_at = [&](const double m) { return t.a.x + (m - src.from) / (src.to - src.from) * (t.b.x - t.a.x); };
                const double lo = std::max(std::min(t.a.x, t.b.x), std::min(x_at(span.from), x_at(span.to)));
                const double hi = std::min(std::max(t.a.x, t.b.x), std::max(x_at(span.from), x_at(span.to)));
                std::vector<std::pair<double, double>> beside;
                for (const auto& p : built.layout.platforms)
                    if (bar_beside(built.layout, t, p) != 0) beside.emplace_back(std::min(p.a.x, p.b.x), std::max(p.a.x, p.b.x));
                std::sort(beside.begin(), beside.end());
                double covered = 0.0, at = lo;
                for (const auto& [b0, b1] : beside) {
                    const double c0 = std::max(at, b0), c1 = std::min(hi, b1);
                    if (c1 > c0) covered += c1 - c0;
                    at = std::max(at, b1);
                }
                std::printf("Тимашевская-1: п.5 %.0f m of track 5's %.0f m (5П), %.2f of its %.0f columns (on its scale %.2f, at %.2f-%.2f) "
                            "covered by bars beside it\n",
                            span.to - span.from, metres, covered, columns, want, lo, hi);
                check(covered >= (hi - lo) - 0.05 && std::abs((hi - lo) - want) < 0.05,
                      "Тимашевская-1: п.5 drawn its length on track 5's scale (" + std::to_string(covered) + ", " + std::to_string(want) + ")");
            }
        }
    }
    // No line under a platform's bar (testers 2026-12-21: the bars covered the numbers of tracks
    // I, 4 and 9 at Тимашевская-1 and ran into М13). Texts and signals may stand over a bar: the
    // drawing gives them a backing (dispatchers 2026-12-24: «платформы короткие», cut around them
    // a bar kept 40-60 % of its platform). Each platform drawn (diagram::check_platforms): beside
    // its track's level pieces on the side the ground puts it, platform_margin of a row off the
    // line, at least 0.75 of its metres on those pieces' own columns per metre.
    const auto bars_clear = [&](const std::string& name, const Slice& sl, const diagram::BuildResult& built) {
        const auto& l = built.layout;
        diagram::LabelView view;
        view.xscale = l.xscale;
        view.yscale = l.yscale;
        view.width = (l.view[2] - l.view[0]) * l.xscale * l.unit;
        view.height = (l.view[3] - l.view[1]) * l.yscale * l.unit;
        view.switch_numbers = true;
        const auto count = diagram::count_labels(l, view);
        std::size_t under = 0, over_texts = 0;
        for (const auto& p : l.platforms) {
            const double x0 = std::min(p.a.x, p.b.x), x1 = std::max(p.a.x, p.b.x), y0 = std::min(p.a.y, p.b.y), y1 = std::max(p.a.y, p.b.y);
            for (const auto& b : count.boxes)
                if (b[2] > x0 && b[0] < x1 && b[3] > y0 && b[1] < y1) ++over_texts;
            for (const auto& t : l.tracks) {
                const bool level = std::abs(t.a.y - t.b.y) < 1e-9;
                const double tx0 = std::min(t.a.x, t.b.x), tx1 = std::max(t.a.x, t.b.x);
                if (level && t.a.y > y0 && t.a.y < y1 && tx1 > x0 && tx0 < x1) ++under;
                if (!level && std::max(t.a.y, t.b.y) > y0 && std::min(t.a.y, t.b.y) < y1) {
                    const double ta = std::clamp((y0 - t.a.y) / (t.b.y - t.a.y), 0.0, 1.0), tb = std::clamp((y1 - t.a.y) / (t.b.y - t.a.y), 0.0, 1.0);
                    const double xa = t.a.x + (t.b.x - t.a.x) * ta, xb = t.a.x + (t.b.x - t.a.x) * tb;
                    if (std::max(xa, xb) > x0 && std::min(xa, xb) < x1) ++under;
                }
            }
        }
        check(under == 0, name + ": no line under a platform's bar (" + std::to_string(under) + ")");
        // A side platform's bar platform_bar thick, an island's island_bar thick whatever its gap, no
        // bar nearer a line than platform_margin (dispatchers 2026-12-24, «сделаны криво»: three
        // thicknesses, bars over the next track; testers 2026-12-24: «слишком широкие платформы
        // получились посередине, сделай их более узкими»: the islands filling a gap of two rows).
        std::size_t odd = 0, touching = 0;
        const double m = diagram::platform_margin;
        for (const auto& p : l.platforms) {
            const double x0 = std::min(p.a.x, p.b.x), x1 = std::max(p.a.x, p.b.x), y0 = std::min(p.a.y, p.b.y), y1 = std::max(p.a.y, p.b.y);
            const double h = y1 - y0;
            if (std::abs(h - diagram::platform_bar) > 0.01 && std::abs(h - diagram::island_bar) > 0.01) ++odd;
            for (const auto& t : l.tracks) {
                if (std::abs(t.a.y - t.b.y) > 1e-9 || std::max(t.a.x, t.b.x) <= x0 || std::min(t.a.x, t.b.x) >= x1) continue;
                const double d = t.a.y >= y1 ? t.a.y - y1 : t.a.y <= y0 ? y0 - t.a.y : 0.0;
                if (d < m - 1e-6) ++touching;
            }
        }
        check(odd == 0, name + ": every platform's bar a side one's or an island's, narrow (" + std::to_string(odd) + " not)");
        check(touching == 0, name + ": no platform's bar nearer a line than the margin (" + std::to_string(touching) + ")");
        for (const auto& c : diagram::check_platforms(sl, built)) {
            const auto& P = sl.platforms[c.platform];
            std::printf("%s: %s %.2f columns of %.2f drawn, %s\n", name.c_str(), P.text.c_str(), c.drawn, c.want, diagram::to_string(c.fault));
            check(c.fault == diagram::PlatformCheck::Fault::none, name + ": " + P.text + " drawn on its side by its line, its length (" +
                                                                      diagram::to_string(c.fault) + ", " + std::to_string(c.drawn) + " of " +
                                                                      std::to_string(c.want) + " columns)");
        }
        std::printf("%s: %zu texts and signals over platforms' bars\n", name.c_str(), over_texts);
    };
    std::size_t with_platforms = 0;
    for (const auto& st : stations.stations) {
        const auto sl = diagram::slice(track, st);
        if (sl.edges.empty() || sl.platforms.empty()) continue;
        const auto built = diagram::build(sl, {}, diagram::console_spacing);
        if (!built.layout.platforms.empty()) ++with_platforms;
        bars_clear(st.name, sl, built);
        if (st.name == "Краснодар-1") {
            // Each platform on its side on the ground (dispatchers 2026-12-24, «сделаны криво»: 1А
            // and 1Б toward 2, 4А toward 3, an island over 5 and 6, 5 m apart): 1 on its outer side
            // (above), 2 and 3 an island (2's below, 3's above), 4 and 5 one (4's below, 5's above),
            // 6 toward 7 (below): the odd ones' bars above their line, the even ones' below.
            for (const auto& P : sl.platforms) {
                if (P.track < 0 || static_cast<std::size_t>(P.track) >= sl.tracks.size()) continue;
                const std::string& number = sl.tracks[static_cast<std::size_t>(P.track)].number;
                if (number.empty() || number[0] < '1' || number[0] > '6') continue;
                const int want = (number[0] - '0') % 2 == 1 ? +1 : -1;
                int seen = 0;
                for (const auto& t : built.layout.tracks) {
                    if (t.section != number + "П") continue;
                    for (const auto& p : built.layout.platforms)
                        if (const int side = bar_beside(built.layout, t, p); side != 0) seen = side;
                }
                std::printf("Краснодар-1: %s (track %s) drawn %s its line\n", P.text.c_str(), number.c_str(),
                            seen > 0 ? "above" : seen < 0 ? "below" : "not beside");
                check(seen == want, "Краснодар-1: " + P.text + " on its side on the ground (" + std::to_string(seen) + ", " + std::to_string(want) + ")");
            }
            // One island, one line (dispatchers 2026-12-24: 2А's and 3Б's bars at two heights over
            // each other, 4А's, 4Б-5Б's and 5А's at three, floating in empty rows): every bar under
            // 2 or over 3 (under 4 or over 5) beside them on one line, in the middle between them,
            // island_bar thick (testers 2026-12-24: «слишком широкие платформы получились
            // посередине, сделай их более узкими»): platform_margin off each line in a gap of one row.
            const auto is_track = [](const std::string& section, const char digit) {
                if (section.empty() || section[0] != digit) return false; // «2П», «2АП», «2БП»
                const std::string rest = section.substr(1);
                return rest == "П" || rest == "АП" || rest == "БП";
            };
            for (const auto& [upper, lower] : {std::pair{'2', '3'}, std::pair{'4', '5'}}) {
                std::vector<double> centres;
                std::size_t off_middle = 0, off_lines = 0;
                double apart = 0.0; // the most rows between the two lines beside one bar
                double low_edge = 0.0, high_edge = 0.0;
                for (const auto& p : built.layout.platforms) {
                    const double c = (p.a.y + p.b.y) / 2;
                    double above = 1e300, below = -1e300;
                    bool by_upper = false, by_lower = false;
                    for (const auto& t : built.layout.tracks) {
                        if (std::abs(t.a.y - t.b.y) > 1e-9) continue;
                        const bool u = is_track(t.section, upper), d = is_track(t.section, lower);
                        if (!u && !d) continue;
                        const int side = bar_beside(built.layout, t, p);
                        if (u && side < 0) {
                            by_upper = true;
                            above = std::min(above, t.a.y);
                        }
                        if (d && side > 0) {
                            by_lower = true;
                            below = std::max(below, t.a.y);
                        }
                    }
                    if (!by_upper && !by_lower) continue;
                    centres.push_back(c);
                    if (by_upper && by_lower && std::abs((above - c) - (c - below)) > 0.01) ++off_middle;
                    if (by_upper && by_lower) apart = std::max(apart, above - below);
                    const double y0 = std::min(p.a.y, p.b.y), y1 = std::max(p.a.y, p.b.y);
                    if (by_upper && by_lower && std::abs(y1 - y0 - diagram::island_bar) > 0.01) ++off_lines;
                    if (by_upper && by_lower) {
                        low_edge = y0;
                        high_edge = y1;
                    }
                }
                bool one_line = !centres.empty();
                for (const double c : centres) one_line = one_line && std::abs(c - centres.front()) < 0.01;
                std::printf("Краснодар-1: %zu bars between %c and %c, at %.2f (%.2f-%.2f), %s, %zu off the middle, %zu not island_bar thick, the lines "
                            "%.0f rows apart\n",
                            centres.size(), upper, lower, centres.empty() ? 0.0 : centres.front(), low_edge, high_edge, one_line ? "one line" : "not one line",
                            off_middle, off_lines, apart);
                check(one_line && off_middle == 0, std::string("Краснодар-1: the island between ") + upper + " and " + lower + " one line in the middle");
                check(off_lines == 0, std::string("Краснодар-1: the island between ") + upper + " and " + lower + " a narrow bar, island_bar thick");
                // Two rows high at most (dispatchers 2026-12-24, «между 2 и 3 путём междупутье всё ещё
                // большое»: 2 and 3 were three rows apart; rows.cpp, close_platform_gaps).
                check(apart <= 2.0 + 1e-9, std::string("Краснодар-1: the island between ") + upper + " and " + lower + " two rows high at most (" +
                                               std::to_string(apart) + ")");
            }
        }
    }
    std::printf("Kuban: %zu stations with platforms on their consoles\n", with_platforms);
    check(with_platforms >= 8, "Kuban: platforms on 8 stations' consoles or more (" + std::to_string(with_platforms) + ")");
    // A stop's platforms in a station's area are no station's (diagram::stop_platform): no «о.п.
    // МЖК» on Краснодар-1's console, no «о.п. ЗИП» on Краснодар-2's.
    for (const char* name : {"Краснодар-1", "Краснодар-2"})
        if (const auto* st = stations.find(name)) {
            const auto sl = diagram::slice(track, *st);
            for (const auto& p : sl.platforms) check(p.text.rfind("о.п.", 0) != 0, std::string(name) + ": no stop's platform on its console (" + p.text + ")");
        }
}

// The platforms of a route whose tracks the route database names, not the platforms
// (Kievskij_hod: «Внуково 3 путь», «Москва-Пасс-Киевская 19 путь»; dispatchers 2026-12-24,
// «проверь платформы везде»): a station's platforms are the ones in its area, whatever their
// names (diagram::slice), each drawn on its side by its line (diagram::check_platforms); no
// stop's among them.
void kievskij_platforms(core::Vfs& vfs) {
    const auto route = core::VirtualPath::parse("ROUTES/Kievskij_hod_RTS");
    std::string error;
    const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    if (!network) {
        std::printf("Kievskij_hod_RTS: not in this game folder, skipped (%s)\n", error.c_str());
        return;
    }
    const auto database = formats::load_route_database(vfs, *route);
    const auto track = signalling::route_track(*network, database);
    const auto stations = signalling::derive_stations(track, *network, database);
    const std::pair<const char*, std::size_t> least[] = {{"Москва-Пасс-Киевская", 15}, {"Внуково", 3}, {"Брянск-Орловский", 10}};
    for (const auto& [name, count] : least) {
        const auto* st = stations.find(name);
        check(st != nullptr, std::string("Kievskij_hod: ") + name + " is a station");
        if (!st) continue;
        const auto sl = diagram::slice(track, *st);
        std::size_t own = 0, on_tracks = 0;
        for (const auto& p : sl.platforms) {
            if (p.text.rfind(name, 0) == 0) ++own;
            if (p.track >= 0) ++on_tracks;
        }
        std::printf("Kievskij_hod %s: %zu platforms on its console, %zu named after it, %zu on its tracks\n", name, sl.platforms.size(), own, on_tracks);
        check(own >= count, std::string("Kievskij_hod ") + name + ": its platforms on its console (" + std::to_string(own) + ", " + std::to_string(count) +
                                " at least)");
        const auto built = diagram::build(sl, {}, diagram::console_spacing);
        for (const auto& c : diagram::check_platforms(sl, built))
            check(c.fault == diagram::PlatformCheck::Fault::none, std::string("Kievskij_hod ") + name + ": «" + sl.platforms[c.platform].text +
                                                                      "» drawn on its side by its line (" + diagram::to_string(c.fault) + ")");
    }
    for (const auto& st : stations.stations) {
        const auto sl = diagram::slice(track, st);
        for (const auto& p : sl.platforms) {
            const auto& m = track.marks[p.mark];
            check(!diagram::stop_platform(m.station, m.text), "Kievskij_hod " + st.name + ": no stop's platform on its console (" + p.text + ")");
        }
    }
}

// The main tracks straight over their switches (a dispatcher among the testers, 2026-12-27, on
// Pavlovsk's Околицы: «неправильно и по первому и по второму главным путям», 2БВ and 2А turning at
// switches 94 and 66, 1БВ and 1А at 96; «стрелками и по стрелкам ломать нельзя»): the lines found
// through all their tracks, none turning at a switch, I and II side by side.
void okolicy_mains(core::Vfs& vfs) {
    const auto route = core::VirtualPath::parse("ROUTES/Pavlovsk_RTS");
    std::string error;
    const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    if (!network) {
        std::printf("Pavlovsk_RTS: not in this game folder, skipped (%s)\n", error.c_str());
        return;
    }
    const auto database = formats::load_route_database(vfs, *route);
    const auto track = signalling::route_track(*network, database);
    const auto stations = signalling::derive_stations(track, *network, database);
    const auto* st = stations.find("Околицы");
    check(st != nullptr, "Pavlovsk: Околицы is a station");
    if (!st) return;
    const auto built = diagram::build(diagram::slice(track, *st), {}, diagram::console_spacing);
    const auto& m = built.report.main_lines;
    std::printf("Околицы: main lines %zu, rows they step %zu, left %zu, turns at switches %zu\n", m.lines, m.steps, m.steps_left, m.turns);
    for (const auto& line : {std::vector<std::string>{"II", "2БВ", "2А"}, std::vector<std::string>{"I", "1БВ", "1А"}})
        check(std::find(m.tracks.begin(), m.tracks.end(), line) != m.tracks.end(), "Околицы: a main line " + line[0] + ", " + line[1] + ", " + line[2]);
    check(m.turns == 0, "Околицы: no main line turns at a switch (" + std::to_string(m.turns) + ")");
    const auto rI = track_row(built.layout, "I"), rII = track_row(built.layout, "II");
    check(rI && rII && std::abs(*rII - *rI) < 1.5, "Околицы: I and II side by side");
    // Its crossover 63/69 between the two there, not down across the park to 1БВ's row («можно левее
    // перенести и не делать его таким длинным»).
    const auto *s63 = built.layout.find_switch("63"), *s69 = built.layout.find_switch("69");
    check(s63 && s69 && std::abs(s63->at.y - s69->at.y) < 1.5, "Околицы: switches 63 and 69 on rows side by side");
    // The ways from 67 and 65 go up once, to the rows of the tracks 30 and 32 they lead to, not up over
    // nothing and down again («зачем такое корыто»), and the crossover 73/75 is no longer than from a row
    // to the next.
    const auto *s67 = built.layout.find_switch("67"), *s73 = built.layout.find_switch("73"), *s75 = built.layout.find_switch("75");
    const auto r30 = track_row(built.layout, "30"), r32 = track_row(built.layout, "32");
    check(s67 && s73 && r30 && std::abs(s73->at.y - *r30) < 0.5, "Околицы: switch 73 on track 30's row");
    check(s75 && r32 && std::abs(s75->at.y - *r32) < 0.5, "Околицы: switch 75 on track 32's row");
    check(s73 && s75 && std::abs(s73->at.y - s75->at.y) < 1.5, "Околицы: switches 73 and 75 on rows side by side");
    const auto& c = built.report.climbs;
    std::printf("Околицы: the ways climb %zu rows over one, %zu now\n", c.rows, c.rows_left);
    // 76 rows before that rule, 52 with it.
    check(c.rows_left <= 52, "Околицы: its ways climb less (" + std::to_string(c.rows_left) + ")");
    // «Ход от стрелки 128 к 112 пересекает путь у 126, на местности пересечения нет»: its crossings are
    // the ones on site, each once. The way 42-38-34-26-20 is one level line through the slip
    // 24/26/32/34, not four rows up over 22 and down again.
    const auto& r = built.report;
    std::printf("Околицы: crossings %zu on site, %zu drawn, %zu more; slips %zu, turned %zu; humps %zu\n", r.real_crossings, r.kept_crossings, r.extra_crossings,
                r.slips.found, r.slips.turned, c.humps);
    check(r.real_crossings == 6 && r.kept_crossings == 6 && r.extra_crossings == 0, "Околицы: the crossings on site and no other");
    check(r.bad_switches == 0 && r.overlaps == 0, "Околицы: no bad switch, no line over another");
    const auto* s42 = built.layout.find_switch("42");
    check(s42 != nullptr, "Околицы: switch 42");
    for (const char* number : {"38", "34", "26", "20"}) {
        const auto* sw = built.layout.find_switch(number);
        check(s42 && sw && std::abs(sw->at.y - s42->at.y) < 0.5, std::string("Околицы: switch ") + number + " level with 42");
    }
    // A slip's numbers in its wide angles: each away from the other line's switch at its end, not on the
    // side a rounding error took (112 over 110's mark in one scale, by its own line in another).
    for (const auto& [one, other] : {std::pair{"110", "112"}, std::pair{"122", "120"}, std::pair{"108", "106"}, std::pair{"124", "118"}, std::pair{"26", "24"},
                                     std::pair{"34", "32"}}) {
        const auto *a = built.layout.find_switch(one), *b = built.layout.find_switch(other);
        const auto same = [](const diagram::Point p, const diagram::Point q) { return std::hypot(p.x - q.x, p.y - q.y) < 1e-6; };
        check(a && b && same(built.layout.number_away_from(*a), b->at) && same(built.layout.number_away_from(*b), a->at),
              std::string("Околицы: the numbers of the slip's ") + one + " and " + other + " away from one another");
    }
    // Its three crossings of two crossovers, a joint in each line there; no joint inside its slips.
    std::printf("Околицы: crossings of crossovers %zu\n", built.layout.crossings.size());
    check(built.layout.crossings.size() == 3, "Околицы: 38-28 by 40-32, 126-118 by 128-120 and 70-60 by 68-62 cross at joints");
    for (const char* number : {"110", "122", "106", "108", "118", "124", "24", "26", "32", "34", "112", "120"}) {
        const auto* sw = built.layout.find_switch(number);
        const bool clear = sw && std::none_of(built.layout.joints.begin(), built.layout.joints.end(),
                                              [&](const diagram::Point j) { return std::hypot(j.x - sw->minus.x, j.y - sw->minus.y) < 0.9; });
        check(clear, std::string("Околицы: no joint inside the slip of ") + number);
    }
    // The ladders of two switches and the switches by themselves (testers, 2026-12-29; streets.cpp): Березовский's
    // tracks 3 and 5 at both ends, its 10 and 11 «просто двумя параллельными линиями»; Ильичёвская ГРЭС's 15-17,
    // and the way to it from 11 level.
    const auto rows_of = [&](const char* station, const std::vector<std::pair<const char*, const char*>>& on) {
        const auto* at = stations.find(station);
        check(at != nullptr, std::string("Pavlovsk: ") + station + " is a station");
        if (!at) return;
        const auto drawn = diagram::build(diagram::slice(track, *at), {}, diagram::console_spacing);
        const auto& s = drawn.report.streets;
        std::printf("%s: ladders %zu, on one line %zu\n", station, s.found, s.straight);
        check(s.straight == s.found, std::string(station) + ": every ladder on one line");
        for (const auto& [number, own] : on) {
            const auto* sw = drawn.layout.find_switch(number);
            const auto row = track_row(drawn.layout, own);
            check(sw && row && std::abs(sw->at.y - *row) < 0.5, std::string(station) + ": switch " + number + " on track " + own + "'s row");
        }
    };
    rows_of("Березовский", {{"33", "3"}, {"24", "3"}, {"13", "11"}, {"35", "4"}, {"37", "6"}});
    rows_of("Ильичёвская ГРЭС", {{"15", "9"}, {"11", "9"}, {"17", "10"}});
    if (const auto* gres = stations.find("Ильичёвская ГРЭС")) {
        const auto drawn = diagram::build(diagram::slice(track, *gres), {}, diagram::console_spacing);
        const auto* s13 = drawn.layout.find_switch("13");
        const auto m5 = std::find_if(drawn.layout.signals.begin(), drawn.layout.signals.end(), [](const auto& s) { return s.name == "М5"; });
        check(s13 && m5 != drawn.layout.signals.end() && std::abs(s13->at.x - m5->at.x) < 3.5, "Ильичёвская ГРЭС: М5 by switch 13");
    }
}

void content(const std::string& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    std::size_t laid_out = 0, empty = 0;
    for (const char* name : {"Kuban_RTS", "Uspensk_RTS"}) {
        const auto route = core::VirtualPath::parse(std::string("ROUTES/") + name);
        std::string error;
        const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
        if (!network) {
            std::printf("%s: not in this game folder, skipped (%s)\n", name, error.c_str());
            continue;
        }
        const auto database = formats::load_route_database(vfs, *route);
        const auto track = signalling::route_track(*network, database);
        const auto stations = signalling::derive_stations(track, *network, database);
        check(!stations.stations.empty(), std::string(name) + ": stations found");
        for (const auto& st : stations.stations) {
            try {
                const auto sl = diagram::slice(track, st);
                if (sl.edges.empty()) {
                    ++empty; // a block post or a border with no track of its own
                    continue;
                }
                const auto built = diagram::build(sl);
                check(built.report.switches_placed == built.report.switches && !built.layout.tracks.empty(),
                      std::string(name) + " " + st.name + ": laid out with every switch");
                const auto back = diagram::parse_layout(diagram::write_layout(built.layout, &built.source));
                check(back.ok(), std::string(name) + " " + st.name + ": its layout reads back: " + back.error);
                // Kuban's stations: no switch whose two ways leave it the same way.
                if (std::string(name) == "Kuban_RTS")
                    check(built.report.bad_switches == 0,
                          std::string(name) + " " + st.name + ": no bad switch (" + std::to_string(built.report.bad_switches) + ")");
                ++laid_out;
            } catch (const std::exception& e) {
                check(false, std::string(name) + " " + st.name + ": " + e.what());
            }
        }
        if (std::string(name) == "Uspensk_RTS") uspensk_consoles(track, stations);
        if (std::string(name) != "Kuban_RTS") continue;
        kuban_consoles(track, stations);
        {
            // The consoles' layouts of the whole route (signalling/route/route_line.cpp builds them so).
            std::size_t labels = 0, clashes = 0, gaps = 0, gaps_before = 0, lines = 0, turns = 0;
            double gap_metres = 0.0, gap_metres_before = 0.0;
            for (const auto& st : stations.stations) {
                const auto sl = diagram::slice(track, st);
                if (sl.edges.empty()) continue;
                const auto built = diagram::build(sl, {}, diagram::console_spacing);
                const auto& r = built.report;
                print_soft_rows(st.name + ", a console's layout", r);
                check(r.switches_placed == r.switches && r.signals_placed == r.signals && r.bad_switches == 0,
                      "Kuban " + st.name + ", a console's layout: every switch and signal placed");
                labels += r.whole.labels;
                clashes += r.whole.overlaps;
                const auto wide = diagram::spacing_gaps(sl, built.layout, built.source);
                gaps += wide.size();
                gaps_before += r.near_gaps.wide;
                lines += r.main_lines.lines;
                turns += r.main_lines.turns;
                if (st.name == "Краснодар-1") check(r.main_lines.turns == 0, "Краснодар-1: no main line turns at a switch (" + std::to_string(r.main_lines.turns) + ")");
                gap_metres_before += r.near_gaps.metres;
                for (const auto& g : wide) gap_metres += g.metres;
                if (st.name == "Краснодар-1") {
                    // Its throat (testers 2026-12-25): 2 past switch 34 and 1 past 38 stand side by
                    // side to the next switches, no platform between them; a row apart, not two.
                    const auto* s34 = built.layout.find_switch("34");
                    const auto* s38 = built.layout.find_switch("38");
                    check(s34 && s38, "Краснодар-1: switches 34 and 38 drawn");
                    if (s34 && s38)
                        for (const auto& g : wide) {
                            const bool theirs = g.x1 > std::min(s34->at.x, s38->at.x) && ((g.upper == "2" && g.lower == "1") || (g.upper == "1" && g.lower == "2"));
                            check(!theirs, "Краснодар-1: no empty row between 2 and 1 in the throat past 34 and 38");
                        }
                    if (s34 && s38) std::printf("Краснодар-1: switch 34 at %.1f, %.0f, switch 38 at %.1f, %.0f\n", s34->at.x, s34->at.y, s38->at.x, s38->at.y);
                    check(s34 && s38 && std::abs(s34->at.y - s38->at.y) == 1.0, "Краснодар-1: switches 34 and 38 on rows side by side");
                }
                if (st.name == "Брюховецкая") {
                    // The testers' first real station («каша из стрелок и светофоров»).
                    check(r.whole.overlaps == 0 && r.whole.over_lamps == 0 && r.dropped_constraints == 0,
                          "Брюховецкая: no label over another, no constraint dropped (" + std::to_string(r.whole.overlaps) + ", " +
                              std::to_string(r.dropped_constraints) + ")");
                    const double width = (built.layout.view[2] - built.layout.view[0]) * built.layout.xscale * built.layout.unit;
                    check(width <= 1480.0, "Брюховецкая: fits the console's window on a 1920 px screen at its unit (" + std::to_string(width) + " px)");
                }
            }
            std::printf("Kuban, the consoles' layouts: %zu labels, %zu overlapping pairs at their unit\n", labels, clashes);
            std::printf("Kuban, the consoles' layouts: empty rows between near neighbours %zu (%.0f m), %zu (%.0f m) before the last step\n", gaps, gap_metres,
                        gaps_before, gap_metres_before);
            // The main lines straight over their switches (a dispatcher, 2026-12-27); one place is left,
            // Староминская-Тимашевская's switch 66: IV goes to II there, 36 on along IV's row.
            std::printf("Kuban, the consoles' layouts: main lines %zu, turns at switches %zu\n", lines, turns);
            check(lines >= 30 && turns <= 1, "Kuban, the consoles' layouts: a main line turns at one switch at most (" + std::to_string(turns) + ")");
            check(gap_metres <= 2500.0 && gap_metres < gap_metres_before,
                  "Kuban, the consoles' layouts: empty rows between near neighbours over 2.5 km at most (" + std::to_string(gap_metres) + " m)");
            check(clashes <= 6, "Kuban, the consoles' layouts: labels overlap in 6 pairs at most on the whole route (" + std::to_string(clashes) + ")");
        }
        const auto* k1 = stations.find("Краснодар-1");
        check(k1 != nullptr, "Kuban: Краснодар-1 found");
        if (!k1) continue;
        const auto sl = diagram::slice(track, *k1);
        const auto built = diagram::build(sl);
        const auto& r = built.report;
        std::printf("Краснодар-1: %d x %d, %.1f ms, switches %zu/%zu, tracks %zu/%zu, crossings real %zu kept %zu extra %zu, labels %zu/%zu\n", r.columns,
                    r.rows, r.milliseconds, r.switches_placed, r.switches, r.tracks_placed, r.tracks, r.real_crossings, r.kept_crossings,
                    r.extra_crossings, r.whole.overlaps, r.whole.labels);
        check(r.switches_placed == r.switches && r.switches >= 140, "Краснодар-1: every switch placed");
        check(r.tracks_placed == r.tracks && r.tracks >= 70, "Краснодар-1: every track placed");
        check(r.signals_placed == r.signals, "Краснодар-1: every named signal placed");
        check(r.real_crossings == 2 && r.kept_crossings == 2, "Краснодар-1: both real crossings kept");
        // Bounds of what the builder does now (the plan's aims: 8 extra,
        // 151 columns; see the stage's report): a regression guard. The
        // whole station is an overview (its labels hide by the zoom); the
        // labels' room is kept where the parks' views need it. Since
        // 2026-12-20 (the lines kept whole through their short pieces) no
        // extra crossing, for some more rows (44, were 34). Since 2026-12-24
        // every numbered track at the station's scale (180 columns, were 150:
        // the dispatchers' «лучше пусть станция не влезает, чем будет каша»),
        // and the rows tried two ways (a second layout where the lines may
        // step a row: 1.5 s, was 1 s).
        check(r.extra_crossings <= 4, "Краснодар-1: extra crossings within 4 (" + std::to_string(r.extra_crossings) + ")");
        check(r.bad_switches == 0, "Краснодар-1: no bad switch (" + std::to_string(r.bad_switches) + ")");
        // No row kept for a platform's bar (dispatchers 2026-12-24: the kept rows opened empty
        // bands; the bars use the gaps, the labels go to the lines' other sides): 46 again.
        check(r.rows <= 46, "Краснодар-1: within 46 rows (" + std::to_string(r.rows) + ")");
        check(r.columns <= 180, "Краснодар-1: within 180 columns (" + std::to_string(r.columns) + ")");
        check(r.milliseconds < 1500.0, "Краснодар-1: built within 1.5 s (" + std::to_string(r.milliseconds) + " ms)");
        check(r.whole.track_px / 1.117 >= 13.0 && r.whole.signal_px / 1.117 >= 13.0, "Краснодар-1: track numbers and signal names at 13 px or more");
        // A signal by the switch it guards (testers 2026-12-22: НМ8, 82 m from switch 117 beside НМ7
        // and НМ9, drawn in the middle of track 8). The labels' order came from the quick try, whose
        // track 8 was not yet drawn at its length: НМ8's name went before switch 41's and held it there.
        {
            double nm7 = -1e300, nm8 = 1e300, nm9 = -1e300;
            for (const auto& sig : built.layout.signals) {
                if (sig.name == "НМ7") nm7 = sig.at.x;
                if (sig.name == "НМ8") nm8 = sig.at.x;
                if (sig.name == "НМ9") nm9 = sig.at.x;
            }
            std::printf("Краснодар-1: НМ7 %.1f, НМ8 %.1f, НМ9 %.1f\n", nm7, nm8, nm9);
            check(std::abs(nm8 - nm7) <= 3.0 && std::abs(nm8 - nm9) <= 3.0, "Краснодар-1: НМ8 by switch 117, beside НМ7 and НМ9");
        }
        // The sorting park at the station's scale (dispatchers 2026-12-24: tracks 19-24, 330-710 m,
        // were drawn 1-2.5 columns beside 9-16's 13-22): each of 19-24 at least 0.7 of the median
        // columns per metre of 9-16 along its level line (0.17-0.61 of 1.27 before; 0.6-1.0 at
        // 0.75 of the station's scale, «можно чуть длиннее»; about 0.9-1.0 now).
        {
            const auto per_metre = [&](const std::string& number) {
                double metres = 0.0, level = 0.0;
                for (const auto& e : sl.edges)
                    for (const auto& p : e.parts)
                        if (p.track >= 0 && static_cast<std::size_t>(p.track) < sl.tracks.size() && sl.tracks[static_cast<std::size_t>(p.track)].number == number)
                            metres += p.to - p.from;
                for (const auto& t : built.layout.tracks)
                    if (t.section == number + "П" && std::abs(t.a.y - t.b.y) < 1e-9) level += std::abs(t.b.x - t.a.x);
                return metres > 0.0 ? level / metres : 0.0;
            };
            std::vector<double> park;
            for (int n = 9; n <= 16; ++n) park.push_back(per_metre(std::to_string(n)));
            std::sort(park.begin(), park.end());
            const double median = (park[3] + park[4]) / 2;
            for (int n = 19; n <= 24; ++n) {
                const double d = per_metre(std::to_string(n));
                std::printf("Краснодар-1: track %d %.2f columns per 100 m (9-16's median %.2f)\n", n, d * 100.0, median * 100.0);
                check(d >= 0.7 * median, "Краснодар-1: sorting track " + std::to_string(n) + " drawn at the station's scale (" + std::to_string(d * 100.0) +
                                             " columns per 100 m, 9-16 " + std::to_string(median * 100.0) + ")");
            }
        }
        // The rows of the main lines and the tracks beside them (dispatchers 2026-12-24, the
        // spacing between rows): printed for the checks by eye, each track's longest level piece.
        {
            print_soft_rows("Краснодар-1", built.report);
            // The labels moved off the platforms' bars (dispatchers 2026-12-24: not both of two
            // tracks one row apart into the gap between them; none adding an overlap in a view).
            std::string moved = "Краснодар-1: labels off the platforms' bars:";
            for (const auto& s : built.layout.signals)
                if (s.other_side) moved += " " + s.name;
            for (const auto& l : built.layout.track_labels)
                if (l.below) moved += " " + l.text;
            std::printf("%s\n", moved.c_str());
            std::string rows_line = "Краснодар-1: rows of 2, 1, 3, 4, 5Б, 28:";
            for (const char* number : {"2", "1", "3", "4", "5Б", "28"}) {
                double y = 0.0, longest = -1.0;
                for (const auto& t : built.layout.tracks)
                    if (t.section == std::string(number) + "П" && std::abs(t.a.y - t.b.y) < 1e-9 && std::abs(t.b.x - t.a.x) > longest) {
                        longest = std::abs(t.b.x - t.a.x);
                        y = t.a.y;
                    }
                rows_line += " " + std::to_string(y);
            }
            std::printf("%s\n", rows_line.c_str());
        }
        check(k1->parks.size() == 4, "Краснодар-1: four parks");
        for (const auto& park : k1->parks) {
            const auto view = diagram::park_view(built, sl, park);
            const auto count = diagram::count_labels(view, {});
            for (const auto& p : count.pairs) std::printf("Краснодар-1, %s: overlap %s\n", park.c_str(), p.c_str());
            check(count.overlaps == 0, "Краснодар-1, " + park + ": no labels overlap (" + std::to_string(count.overlaps) + ")");
            check(count.over_tracks == 0, "Краснодар-1, " + park + ": no neighbour's name across a track");
        }
    }
    std::printf("stations laid out %zu, with no track %zu\n", laid_out, empty);
    kievskij_platforms(vfs);
    okolicy_mains(vfs);
    {
        // A mark the author put on a stretch («Снятая К/С Лопухи», two
        // stretch tracks, no switch) is no station; no place with tracks
        // and no switch is one.
        const auto route = core::VirtualPath::parse("ROUTES/Chernyshevsk_RTS");
        std::string error;
        const auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
        if (!network) {
            std::printf("Chernyshevsk_RTS: not in this game folder, skipped (%s)\n", error.c_str());
            return;
        }
        const auto database = formats::load_route_database(vfs, *route);
        const auto track = signalling::route_track(*network, database);
        const auto stations = signalling::derive_stations(track, *network, database);
        check(stations.find("Снятая К/С Лопухи") == nullptr, "Chernyshevsk: «Снятая К/С Лопухи» is no station");
        check(stations.find("Бёрш") != nullptr && stations.find("Чернышевск") != nullptr, "Chernyshevsk: Бёрш and Чернышевск still are");
        for (const auto& st : stations.stations) {
            if (st.tracks.empty()) continue;
            bool has_switch = false;
            for (const auto& a : st.area) {
                const auto& piece = track.pieces[a.piece];
                if ((a.from <= 0.01 && track.nodes[piece.a].junction) || (a.to >= piece.length - 0.01 && track.nodes[piece.b].junction)) has_switch = true;
            }
            check(has_switch, "Chernyshevsk " + st.name + ": a station with a switch");
        }
        std::printf("Chernyshevsk: %zu places\n", stations.stations.size());
    }
}

} // namespace

int main(const int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    tests::crash_note = [] { return " after check " + std::to_string(checks_done) + ": " + last_check; };
    tests::say_where_it_falls();
    ui::set_ui_language(ui::UiLanguage::russian);
    synthetic();
    if (argc > 1) content(argv[1]);
    if (failures) {
        std::fprintf(stderr, "%d failures\n", failures);
        return 1;
    }
    std::printf("diagram builder: ok\n");
    return 0;
}
