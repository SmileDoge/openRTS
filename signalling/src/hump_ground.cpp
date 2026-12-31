// The retarders of a hump and the cars coming down to them (include/openrts/signalling/hump_ground.hpp).

#include <openrts/signalling/hump_ground.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace openrts::signalling {

HumpGround::HumpGround(const Infrastructure& in, const Hump& hump, const std::span<const RetarderPlace> retarders) : in_(in), dir_(hump.dir) {
    // As far up as the hump has track of its own, the approach tracks with it.
    const auto mine = [&](const SectionId sec) {
        return std::find(hump.sections.begin(), hump.sections.end(), sec) != hump.sections.end() ||
               std::any_of(hump.approaches.begin(), hump.approaches.end(), [&](const Hump::Approach& a) { return a.section == sec; });
    };
    for (std::size_t b = 0; b < hump.brakes.size(); ++b)
        for (const auto& place : retarders) {
            const auto& ids = hump.brakes[b].retarders;
            if (place.edge >= in.edges.size() || std::find(ids.begin(), ids.end(), place.id) == ids.end()) continue;
            Point p;
            p.brake = static_cast<std::uint16_t>(b);
            p.edge = place.edge;
            p.at = dir_ > 0 ? place.at_mm : in.edges[place.edge].length_mm - place.at_mm;
            p.reach = place.reach_mm;
            p.full = std::min(place.full_mm, place.reach_mm);
            p.force = place.force;
            struct Next {
                std::uint32_t node, came;
                int dir;
                std::int64_t to;
            };
            std::vector<Next> open{{in.far_node(p.edge, -dir_), p.edge, -dir_, p.at}};
            while (!open.empty()) {
                auto n = open.back();
                open.pop_back();
                for (const auto edge : in.ways(n.node, n.dir, n.came)) {
                    if (edge == no_edge || !mine(in.edges[edge].section)) continue;
                    if (const auto it = p.above.find(edge); it != p.above.end() && it->second <= n.to) continue;
                    p.above[edge] = n.to;
                    open.push_back({in.far_node(edge, n.dir), edge, n.dir, n.to + in.edges[edge].length_mm});
                }
            }
            points_.push_back(std::move(p));
        }
}

namespace {

// The force on a car's centre so far from a point, and what it takes from the car from there to where it ends, by the
// share of the greatest force: all of it within `full`, less and less from there to `reach` (simulation/retarders.hpp).
[[nodiscard]] double share_at(const double off, const double full, const double reach) {
    const double d = std::abs(off);
    return d > reach ? 0.0 : d <= full || reach <= full ? 1.0 : (reach - d) / (reach - full);
}
[[nodiscard]] double metres_left(const double ahead, const double full, const double reach) {
    const double slope = reach - full; // of the force, on each side
    const double x = std::clamp(ahead, -reach, reach);
    if (x <= -full) return slope > 0.0 ? (x + reach) * (x + reach) / (2.0 * slope) : 0.0;
    if (x <= full) return slope / 2.0 + full + x;
    return slope / 2.0 + 2.0 * full + (slope > 0.0 ? slope / 2.0 - (reach - x) * (reach - x) / (2.0 * slope) : 0.0);
}

} // namespace

std::vector<HumpCars::Reach> HumpGround::reaches(const std::span<const Lie> under, const std::int32_t first, const std::int32_t last, const std::int32_t cars) const {
    std::vector<HumpCars::Reach> out;
    if (under.empty()) return out;
    // A place on an edge as so far down it from its upper end; the lower end of what lies on it.
    const auto lowest = [&](const Lie& l) { return dir_ > 0 ? l.high : in_.edges[l.edge].length_mm - l.low; };
    std::int64_t whole = 0;
    for (const auto& l : under) whole += l.high - l.low;
    for (std::size_t i = 0; i < points_.size();) {
        std::int64_t to = std::numeric_limits<std::int64_t>::max(), left = std::numeric_limits<std::int64_t>::min();
        const auto brake = points_[i].brake;
        double force = 0.0, work = 0.0;
        for (; i < points_.size() && points_[i].brake == brake; ++i) {
            const auto& p = points_[i];
            // From the cars' lower end to the point: below zero, it is past it.
            std::optional<std::int64_t> ahead;
            std::int64_t covered = 0; // of the cars, before this piece
            for (const auto& l : under) {
                if (l.edge == p.edge) ahead = p.at - lowest(l) - covered;
                covered += l.high - l.low;
            }
            if (!ahead)
                if (const auto it = p.above.find(under.front().edge); it != p.above.end()) ahead = it->second + in_.edges[under.front().edge].length_mm - lowest(under.front());
            if (!ahead) continue;
            to = std::min(to, *ahead + first - p.reach);
            left = std::max(left, *ahead + whole - last + p.reach);
            const double apart = cars > 1 ? static_cast<double>(whole - first - last) / (cars - 1) : 0.0;
            for (std::int32_t c = 0; c < cars; ++c) {
                const double off = (static_cast<double>(*ahead + first) + apart * c) / 1000.0, full = p.full / 1000.0, reach = p.reach / 1000.0;
                force += p.force * share_at(off, full, reach);
                work += p.force * metres_left(off, full, reach);
            }
        }
        if (left <= 0) continue;
        const auto mm = [](const std::int64_t v) { return static_cast<std::int32_t>(std::clamp<std::int64_t>(v, std::numeric_limits<std::int32_t>::min() / 2, std::numeric_limits<std::int32_t>::max() / 2)); };
        out.push_back({.brake = brake, .to = mm(to), .left = mm(left), .force = static_cast<float>(force), .work = static_cast<float>(work)});
    }
    return out;
}

} // namespace openrts::signalling
