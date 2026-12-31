// The retarders of a hump and the cars coming down to them (include/openrts/signalling/hump_ground.hpp).

#include <openrts/signalling/hump_ground.hpp>

#include <algorithm>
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

std::vector<HumpCars::Reach> HumpGround::reaches(const std::span<const Lie> under, const std::int32_t first, const std::int32_t last) const {
    std::vector<HumpCars::Reach> out;
    if (under.empty()) return out;
    // A place on an edge as so far down it from its upper end; the lower end of what lies on it.
    const auto lowest = [&](const Lie& l) { return dir_ > 0 ? l.high : in_.edges[l.edge].length_mm - l.low; };
    std::int64_t whole = 0;
    for (const auto& l : under) whole += l.high - l.low;
    for (std::size_t i = 0; i < points_.size();) {
        std::int64_t to = std::numeric_limits<std::int64_t>::max(), left = std::numeric_limits<std::int64_t>::min();
        const auto brake = points_[i].brake;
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
        }
        if (left <= 0) continue;
        const auto mm = [](const std::int64_t v) { return static_cast<std::int32_t>(std::clamp<std::int64_t>(v, std::numeric_limits<std::int32_t>::min() / 2, std::numeric_limits<std::int32_t>::max() / 2)); };
        out.push_back({.brake = brake, .to = mm(to), .left = mm(left)});
    }
    return out;
}

} // namespace openrts::signalling
