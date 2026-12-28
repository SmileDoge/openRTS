// A route's level crossings and their signs on the station diagrams
// (include/openrts/signalling/route_crossings.hpp).

#include <openrts/signalling/route_crossings.hpp>

#include <openrts/core/core.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/track_database.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <numeric>
#include <optional>
#include <string>
#include <utility>

namespace openrts::signalling {

namespace {

using diagram::Point;
using Box = std::array<double, 4>; // x0, y0, x1, y1 on the grid, as LabelCount::boxes

constexpr double tile_metres = 2048.0;
constexpr double end_margin = 0.35;  // columns a sign keeps from a joint, a signal, a switch
constexpr double half_width = 0.35;  // the road with the red bars at its ends, columns (draw.cpp)
constexpr double half_height = 0.45; // from a track to the road's end with that bar, rows
constexpr double line_edge = 0.05;   // the track's own line, rows
constexpr double column_step = 0.1;

bool over(const Box& a, const Box& b) {
    return std::min(a[2], b[2]) - std::max(a[0], b[0]) > 1e-3 && std::min(a[3], b[3]) - std::max(a[1], b[1]) > 1e-3;
}

// A segment through a box (Liang-Barsky).
bool crosses(const Box& b, const Point p, const Point q) {
    double t0 = 0.0, t1 = 1.0;
    const double dx = q.x - p.x, dy = q.y - p.y;
    const double pk[4] = {-dx, dx, -dy, dy};
    const double qk[4] = {p.x - b[0], b[2] - p.x, p.y - b[1], b[3] - p.y};
    for (int k = 0; k < 4; ++k) {
        if (std::abs(pk[k]) < 1e-12) {
            if (qk[k] < 0) return false;
            continue;
        }
        const double t = qk[k] / pk[k];
        if (pk[k] < 0) t0 = std::max(t0, t);
        else t1 = std::min(t1, t);
        if (t0 > t1) return false;
    }
    return true;
}

// A crossing's place on a drawn track, and the columns its sign may take there.
struct Mark {
    Point at;
    double lo = 0.0, hi = 0.0;
    bool level = false;
};
// Marks on rows near one another with a column in common, from the top: a straight piece of the road.
struct Sign {
    std::vector<Mark> marks;
    double lo = 0.0, hi = 0.0;
    double x = 0.0; // the column taken
    bool placed = false;
};
// The road can go on from a row to one so far under it.
bool rows_near(const double upper, const double lower) {
    return upper - lower > diagram::LevelCrossing::least_rows - 1e-6 && upper - lower < diagram::LevelCrossing::rows + 1e-6;
}
// How far apart two pieces' columns are (0: they meet).
double columns_between(const double lo, const double hi, const Sign& sign) {
    return std::max({0.0, sign.lo - hi, lo - sign.hi});
}

// The boxes of a piece of road at `x`: over its upper track, between its tracks, under its lower one.
std::vector<Box> strokes(const Sign& sign, const double x) {
    const auto& m = sign.marks;
    std::vector<Box> out;
    out.push_back({x - half_width, m.front().at.y + line_edge, x + half_width, m.front().at.y + half_height});
    for (std::size_t i = 1; i < m.size(); ++i) out.push_back({x - half_width, m[i].at.y + line_edge, x + half_width, m[i - 1].at.y - line_edge});
    out.push_back({x - half_width, m.back().at.y - half_height, x + half_width, m.back().at.y - line_edge});
    return out;
}

std::optional<Mark> mark_of(const diagram::BuildResult& built, const std::vector<Point>& stops, const RouteCrossing::Place& place) {
    const auto& tracks = built.layout.tracks;
    const auto& source = built.source.pieces;
    const auto same = [](const Point p, const Point q) { return std::abs(p.x - q.x) < 1e-6 && std::abs(p.y - q.y) < 1e-6; };
    const auto length = [](const diagram::TrackPiece& t) { return std::hypot(t.b.x - t.a.x, t.b.y - t.a.y); };
    for (std::size_t k = 0; k < tracks.size() && k < source.size();) {
        const auto& src = source[k];
        // The pieces a corner parts have one place on the track between them (as in bare_lines).
        std::size_t end = k + 1;
        while (end < tracks.size() && end < source.size() && source[end].edge == src.edge && source[end].from == src.from && source[end].to == src.to &&
               same(tracks[end - 1].b, tracks[end].a))
            ++end;
        const std::size_t first = std::exchange(k, end);
        if (src.edge == diagram::no_edge || src.tdb != place.tdb || std::abs(src.to - src.from) < 1e-6) continue;
        const double t = (place.metres - src.from) / (src.to - src.from);
        if (t < -1e-6 || t > 1.0 + 1e-6) continue;
        double at = 0.0;
        for (std::size_t i = first; i < end; ++i) at += t * length(tracks[i]);
        for (std::size_t i = first; i < end; ++i) {
            const auto& piece = tracks[i];
            const double l = length(piece);
            if (at > l && i + 1 < end) {
                at -= l;
                continue;
            }
            const double s = l > 1e-9 ? std::clamp(at / l, 0.0, 1.0) : 0.0;
            Mark mark;
            mark.at = {piece.a.x + (piece.b.x - piece.a.x) * s, piece.a.y + (piece.b.y - piece.a.y) * s};
            mark.level = std::abs(piece.a.y - piece.b.y) < 1e-6;
            mark.lo = mark.hi = mark.at.x;
            if (!mark.level) return mark;
            double lo = std::min(piece.a.x, piece.b.x), hi = std::max(piece.a.x, piece.b.x);
            for (const auto& p : stops) {
                if (std::abs(p.y - mark.at.y) > 1e-6) continue;
                if (p.x <= mark.at.x) lo = std::max(lo, p.x);
                else hi = std::min(hi, p.x);
            }
            const bool room = hi - lo > 2 * end_margin;
            mark.lo = room ? lo + end_margin : (lo + hi) / 2;
            mark.hi = room ? hi - end_margin : mark.lo;
            return mark;
        }
    }
    return std::nullopt;
}

} // namespace

bool crossing_model(const std::string_view file) {
    const auto name = core::fold_case(file);
    return name.find("vorota") == std::string::npos && name.find("zamedl") == std::string::npos;
}

std::vector<RouteCrossing> route_crossings(const formats::TrackDatabase& tdb, const std::span<const formats::WorldObjectPlacement> objects) {
    struct Item {
        std::uint32_t node = 0;
        double metres = 0.0;
        bool placed = false;
        double x = 0.0, y = 0.0, z = 0.0;
    };
    std::map<std::uint32_t, Item> items;
    for (const auto& node : tdb.nodes) {
        if (node.kind != formats::TrackNodeKind::vector) continue;
        for (const auto id : node.items) {
            if (id >= tdb.items.size() || tdb.items[id].kind != formats::TrackItemKind::level_crossing) continue;
            const auto& it = tdb.items[id];
            items.emplace(id, Item{node.index, it.distance, it.has_position, it.tile_x * tile_metres + it.x, it.y, it.tile_z * tile_metres + it.z});
        }
    }
    std::vector<std::vector<const Item*>> found; // by object, its rail items
    std::vector<std::size_t> number;             // and its place in `objects`
    for (std::size_t n = 0; n < objects.size(); ++n) {
        const auto& o = objects[n];
        if (o.kind != formats::WorldObjectKind::level_crossing || !crossing_model(core::path_text(o.shape_file))) continue;
        std::vector<const Item*> own;
        for (const auto id : o.rail_items)
            if (const auto it = items.find(id); it != items.end()) own.push_back(&it->second);
        if (own.empty()) continue;
        found.push_back(std::move(own));
        number.push_back(n);
    }
    // The objects of one crossing together. A bridge's crossing over or under it is another.
    std::vector<std::size_t> parent(found.size());
    std::iota(parent.begin(), parent.end(), std::size_t{0});
    const auto root = [&](std::size_t i) {
        while (parent[i] != i) i = parent[i] = parent[parent[i]];
        return i;
    };
    const auto near = [](const Item* a, const Item* b) {
        if (a == b) return true;
        return a->placed && b->placed && std::abs(a->y - b->y) < 3.0 && std::hypot(a->x - b->x, a->z - b->z) <= crossing_reach;
    };
    for (std::size_t i = 0; i < found.size(); ++i)
        for (std::size_t j = 0; j < i; ++j) {
            if (root(i) == root(j)) continue;
            if (std::any_of(found[i].begin(), found[i].end(), [&](const Item* a) { return std::any_of(found[j].begin(), found[j].end(), [&](const Item* b) { return near(a, b); }); }))
                parent[root(i)] = root(j);
        }
    std::map<std::size_t, std::map<std::uint32_t, std::vector<double>>> on; // by crossing and node, the items' metres
    std::map<std::size_t, std::vector<std::size_t>> made_of;
    for (std::size_t i = 0; i < found.size(); ++i) {
        for (const auto* item : found[i]) on[root(i)][item->node].push_back(item->metres);
        made_of[root(i)].push_back(number[i]);
    }
    std::vector<RouteCrossing> out;
    for (auto& [first, nodes] : on) {
        auto& crossing = out.emplace_back();
        crossing.objects = std::move(made_of[first]);
        for (auto& [node, metres] : nodes) {
            std::sort(metres.begin(), metres.end());
            for (std::size_t i = 0; i < metres.size();) {
                std::size_t end = i + 1;
                while (end < metres.size() && metres[end] - metres[end - 1] <= crossing_width) ++end;
                crossing.places.push_back({node, (metres[i] + metres[end - 1]) / 2});
                i = end;
            }
        }
    }
    return out;
}

std::vector<diagram::LevelCrossing> crossing_signs(const diagram::BuildResult& built, const diagram::Layout& shown, const std::span<const RouteCrossing> crossings) {
    std::vector<diagram::LevelCrossing> out;
    std::vector<Point> stops = shown.joints;
    for (const auto& s : shown.signals) stops.push_back(s.at);
    for (const auto& s : shown.switches) stops.push_back(s.at);
    std::vector<Box> taken;
    bool counted = false;
    for (std::size_t number = 0; number < crossings.size(); ++number) {
        const auto& crossing = crossings[number];
        std::vector<Mark> marks;
        for (const auto& place : crossing.places)
            if (const auto mark = mark_of(built, stops, place)) marks.push_back(*mark);
        if (marks.empty()) continue;
        if (!counted) { // the texts, the lamps and the platforms, at the scale the console's layout is made for
            counted = true;
            diagram::LabelView view;
            view.xscale = shown.xscale > 0.0 ? shown.xscale : 1.0;
            view.yscale = shown.yscale > 0.0 ? shown.yscale : 1.22;
            const double unit = shown.unit > 0.0 ? shown.unit : diagram::console_spacing.unit;
            view.width = (shown.view[2] - shown.view[0]) * view.xscale * unit;
            view.height = (shown.view[3] - shown.view[1]) * view.yscale * unit;
            view.switch_numbers = true;
            taken = diagram::count_labels(shown, view).boxes;
            for (const auto& p : shown.platforms) taken.push_back({std::min(p.a.x, p.b.x), std::min(p.a.y, p.b.y), std::max(p.a.x, p.b.x), std::max(p.a.y, p.b.y)});
        }
        std::sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.at.y != b.at.y ? a.at.y > b.at.y : a.at.x < b.at.x; });
        std::vector<Sign> signs;
        for (const auto& mark : marks) {
            Sign* best = nullptr;
            double most = 0.0;
            for (auto& sign : signs) {
                if (!rows_near(sign.marks.back().at.y, mark.at.y)) continue;
                const double common = std::min(sign.hi, mark.hi) - std::max(sign.lo, mark.lo);
                if (common < 0.0 || (best && common <= most)) continue;
                best = &sign;
                most = common;
            }
            if (!best) {
                signs.push_back({{mark}, mark.lo, mark.hi});
                continue;
            }
            best->marks.push_back(mark);
            best->lo = std::max(best->lo, mark.lo);
            best->hi = std::min(best->hi, mark.hi);
        }
        // The nearest piece the road can go on to, over this one or under it; null: none.
        const auto beside = [&](const Sign& sign, const bool under) {
            Sign* best = nullptr;
            double least = 0.0;
            for (auto& other : signs) {
                if (&other == &sign) continue;
                const double upper = under ? sign.marks.back().at.y : other.marks.back().at.y;
                const double lower = under ? other.marks.front().at.y : sign.marks.front().at.y;
                const double apart = columns_between(sign.lo, sign.hi, other);
                if (!rows_near(upper, lower) || apart > diagram::LevelCrossing::columns || (best && apart >= least)) continue;
                best = &other;
                least = apart;
            }
            return best;
        };
        diagram::LevelCrossing made;
        made.id = static_cast<int>(number);
        for (auto& sign : signs) {
            double wanted = 0.0;
            for (const auto& mark : sign.marks) wanted += mark.at.x / static_cast<double>(sign.marks.size());
            for (const bool under : {true, false}) // the one over it last: it has its column already
                if (const auto* other = beside(sign, under)) wanted = other->placed ? other->x : std::clamp(wanted, other->lo, other->hi);
            wanted = std::clamp(wanted, sign.lo, sign.hi);
            sign.x = wanted;
            // The fewest of its boxes over something, then the nearest to its place.
            double least = 0.0;
            bool any = false;
            const auto consider = [&](const double at) {
                double cost = std::abs(at - wanted);
                if (any && cost >= least) return;
                for (const auto& box : strokes(sign, at)) {
                    const bool blocked = std::any_of(taken.begin(), taken.end(), [&](const Box& b) { return over(b, box); }) ||
                                         std::any_of(shown.tracks.begin(), shown.tracks.end(), [&](const diagram::TrackPiece& t) { return crosses(box, t.a, t.b); });
                    if (blocked) cost += 1000.0;
                }
                if (any && cost >= least) return;
                any = true;
                least = cost;
                sign.x = at;
            };
            consider(wanted);
            for (double at = sign.lo; at < sign.hi; at += column_step) consider(at);
            consider(sign.hi);
            sign.placed = true;
        }
        // The pieces the road goes on through one after the other, from the top.
        std::vector<const Sign*> given;
        for (const auto& first : signs)
            for (const Sign* sign = &first; sign && std::find(given.begin(), given.end(), sign) == given.end(); sign = beside(*sign, true)) {
                given.push_back(sign);
                for (const auto& mark : sign->marks) made.at.push_back({sign->x, mark.at.y});
            }
        // The next crossing's signs keep off this one's.
        for (const auto& p : made.at) taken.push_back({p.x - half_width, p.y - half_height, p.x + half_width, p.y + half_height});
        out.push_back(std::move(made));
    }
    return out;
}

} // namespace openrts::signalling
