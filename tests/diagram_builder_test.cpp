// The station diagram's builder (diagram/builder.hpp, stage 1a of
// docs/native-signalling-implementation.md): synthetic stations (through,
// junction, terminal, a hump's ladder) laid out with no crossing the track
// does not force and the main tracks I/II between the others; edits that
// stay true when the station is built again and one whose object is gone
// reported; the author's section names; a park's view with stubs to its
// neighbours; the layout read back by the consoles' reader; a double slip
// (английская стрелка) drawn as one symbol, the level piece behind it joined
// at both its ends, no crossing but its centre.
//
// With a game folder (argv[1]): Краснодар-1 on Kuban laid out with no hand
// edits (every switch and track, both real crossings kept, no bad switch,
// its size, time and its parks' labels within bounds), and every station of
// Kuban and Uspensk (Kuban's with no bad switch); Kuban's consoles where
// the testers found faults (2026-12-21: Ведмидивка, Староминская-Тимашевская,
// Титаровка, the platforms); on Chernyshevsk no place with tracks and no
// switch taken for a station («Снятая К/С Лопухи»).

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

#if defined(_WIN32)
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#undef far
#undef near
#endif
#include <optional>
#include <string>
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
    m.edge(st.dw, 1, st.de, 1);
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

void synthetic() {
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
        // The same slice, the same layout.
        const auto again = diagram::build(m.s);
        check(diagram::write_layout(again.layout) == diagram::write_layout(built.layout), "through station: built twice, the same layout");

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
        check(o->report.columns <= 120, "Староминская-Тимашевская: within 120 columns (" + std::to_string(o->report.columns) + ")");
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
    // named track a bar beside its line, along it, in the band next to its row, no text when the
    // name only says the station and the track; an island over most of the band; read back from
    // the layout's file.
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
                const double y = t.a.y, x0 = std::min(t.a.x, t.b.x), x1 = std::max(t.a.x, t.b.x);
                for (const auto& p : platforms) {
                    const double lo = std::min(p.a.y, p.b.y), hi = std::max(p.a.y, p.b.y);
                    const bool beside = (lo >= y && hi <= y + 1.0) || (hi <= y && lo >= y - 1.0);
                    if (beside && std::min(p.a.x, p.b.x) < x1 && std::max(p.a.x, p.b.x) > x0) found = true;
                }
            }
            check(found, std::string(name) + ": a platform beside track " + number);
        }
    }
    // Its length: the platform's metres on its track's own columns per metre (Тимашевская-1's п.5).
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
                double drawn = -1.0;
                for (const auto& p : built.layout.platforms) {
                    const double lo = std::min(p.a.y, p.b.y), hi = std::max(p.a.y, p.b.y);
                    if (((lo >= t.a.y && hi <= t.a.y + 1.0) || (hi <= t.a.y && lo >= t.a.y - 1.0)) && std::min(p.a.x, p.b.x) >= std::min(t.a.x, t.b.x) - 1e-6 &&
                        std::max(p.a.x, p.b.x) <= std::max(t.a.x, t.b.x) + 1e-6)
                        drawn = std::abs(p.b.x - p.a.x);
                }
                std::printf("Тимашевская-1: п.5 %.0f m of track 5's %.0f m (5П), drawn %.2f of its %.0f columns (on its scale %.2f)\n", span.to - span.from,
                            metres, drawn, columns, want);
                check(std::abs(drawn - want) < 0.05, "Тимашевская-1: п.5 drawn its length on track 5's scale (" + std::to_string(drawn) + ", " +
                                                         std::to_string(want) + ")");
            }
        }
    }
    // No text, signal or line under a platform's bar (testers 2026-12-21: the bars covered the
    // numbers of tracks I, 4 and 9 at Тимашевская-1 and ran into М13), at the unit the
    // console's labels have their room at.
    const auto bars_clear = [&](const std::string& name, const diagram::Layout& l) {
        diagram::LabelView view;
        view.xscale = l.xscale;
        view.yscale = l.yscale;
        view.width = (l.view[2] - l.view[0]) * l.xscale * l.unit;
        view.height = (l.view[3] - l.view[1]) * l.yscale * l.unit;
        view.switch_numbers = true;
        const auto count = diagram::count_labels(l, view);
        std::size_t under = 0;
        for (const auto& p : l.platforms) {
            const double x0 = std::min(p.a.x, p.b.x), x1 = std::max(p.a.x, p.b.x), y0 = std::min(p.a.y, p.b.y), y1 = std::max(p.a.y, p.b.y);
            for (const auto& b : count.boxes)
                if (b[2] > x0 && b[0] < x1 && b[3] > y0 && b[1] < y1) ++under;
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
        check(under == 0, name + ": no text, signal or line under a platform's bar (" + std::to_string(under) + ")");
    };
    std::size_t with_platforms = 0;
    for (const auto& st : stations.stations) {
        const auto sl = diagram::slice(track, st);
        if (sl.edges.empty() || sl.platforms.empty()) continue;
        const auto built = diagram::build(sl, {}, diagram::console_spacing);
        if (!built.layout.platforms.empty()) ++with_platforms;
        bars_clear(st.name, built.layout);
    }
    std::printf("Kuban: %zu stations with platforms on their consoles\n", with_platforms);
    check(with_platforms >= 8, "Kuban: platforms on 8 stations' consoles or more (" + std::to_string(with_platforms) + ")");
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
            std::size_t labels = 0, clashes = 0;
            for (const auto& st : stations.stations) {
                const auto sl = diagram::slice(track, st);
                if (sl.edges.empty()) continue;
                const auto built = diagram::build(sl, {}, diagram::console_spacing);
                const auto& r = built.report;
                check(r.switches_placed == r.switches && r.signals_placed == r.signals && r.bad_switches == 0,
                      "Kuban " + st.name + ", a console's layout: every switch and signal placed");
                labels += r.whole.labels;
                clashes += r.whole.overlaps;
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
        // extra crossing, for some more rows (44, were 34).
        check(r.extra_crossings <= 4, "Краснодар-1: extra crossings within 4 (" + std::to_string(r.extra_crossings) + ")");
        check(r.bad_switches == 0, "Краснодар-1: no bad switch (" + std::to_string(r.bad_switches) + ")");
        check(r.rows <= 46, "Краснодар-1: within 46 rows (" + std::to_string(r.rows) + ")");
        check(r.columns <= 150, "Краснодар-1: within 150 columns (" + std::to_string(r.columns) + ")");
        check(r.milliseconds < 1000.0, "Краснодар-1: built within a second (" + std::to_string(r.milliseconds) + " ms)");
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
        check(k1->parks.size() == 4, "Краснодар-1: four parks");
        for (const auto& park : k1->parks) {
            const auto view = diagram::park_view(built, sl, park);
            const auto count = diagram::count_labels(view, {});
            check(count.overlaps == 0, "Краснодар-1, " + park + ": no labels overlap (" + std::to_string(count.overlaps) + ")");
            check(count.over_tracks == 0, "Краснодар-1, " + park + ": no neighbour's name across a track");
        }
    }
    std::printf("stations laid out %zu, with no track %zu\n", laid_out, empty);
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

#if defined(_WIN32)
LONG WINAPI report_crash(EXCEPTION_POINTERS* e) {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto at = reinterpret_cast<std::uintptr_t>(e->ExceptionRecord->ExceptionAddress);
    std::fprintf(stderr, "CRASH 0x%08lX at +0x%llX after check %d: %s\n", static_cast<unsigned long>(e->ExceptionRecord->ExceptionCode),
                 static_cast<unsigned long long>(at - base), checks_done, last_check.c_str());
    // What it touched, the registers and the code there, for a disassembler.
    const auto* record = e->ExceptionRecord;
    if (record->NumberParameters >= 2)
        std::fprintf(stderr, "  access %llu at 0x%llX\n", static_cast<unsigned long long>(record->ExceptionInformation[0]),
                     static_cast<unsigned long long>(record->ExceptionInformation[1]));
    const CONTEXT& r = *e->ContextRecord;
    std::fprintf(stderr, "  rax %llX rbx %llX rcx %llX rdx %llX rsi %llX rdi %llX rbp %llX rsp %llX\n", r.Rax, r.Rbx, r.Rcx, r.Rdx, r.Rsi,
                 r.Rdi, r.Rbp, r.Rsp);
    std::fprintf(stderr, "  r8 %llX r9 %llX r10 %llX r11 %llX r12 %llX r13 %llX r14 %llX r15 %llX\n", r.R8, r.R9, r.R10, r.R11, r.R12,
                 r.R13, r.R14, r.R15);
    std::fprintf(stderr, "  code at rip-64:");
    for (int i = -64; i < 32; ++i) std::fprintf(stderr, "%s%02X", i == 0 ? " | " : " ", static_cast<const unsigned char*>(record->ExceptionAddress)[i]);
    std::fprintf(stderr, "\n");
    // Its stack, by the PDB beside the program (tests/CMakeLists.txt gives this test one).
    const HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    if (SymInitialize(process, nullptr, TRUE)) {
        CONTEXT context = *e->ContextRecord;
        STACKFRAME64 frame{};
        frame.AddrPC.Offset = context.Rip;
        frame.AddrFrame.Offset = context.Rbp;
        frame.AddrStack.Offset = context.Rsp;
        frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;
        for (int i = 0; i < 32 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context, nullptr,
                                              SymFunctionTableAccess64, SymGetModuleBase64, nullptr); ++i) {
            alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 512] = {};
            auto* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
            symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
            symbol->MaxNameLen = 511;
            DWORD64 into = 0;
            DWORD column = 0;
            IMAGEHLP_LINE64 line{};
            line.SizeOfStruct = sizeof(line);
            const bool named = SymFromAddr(process, frame.AddrPC.Offset, &into, symbol);
            const bool lined = SymGetLineFromAddr64(process, frame.AddrPC.Offset, &column, &line);
            std::fprintf(stderr, "  #%d %s+0x%llX %s:%lu\n", i, named ? symbol->Name : "?", static_cast<unsigned long long>(into),
                         lined ? line.FileName : "?", lined ? static_cast<unsigned long>(line.LineNumber) : 0ul);
        }
    }
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int main(const int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#if defined(_WIN32)
    ULONG guarantee = 64 * 1024; // room for the report after a stack overflow
    SetThreadStackGuarantee(&guarantee);
    SetUnhandledExceptionFilter(report_crash);
#endif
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
