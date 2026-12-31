#pragma once

// Where a hump's retarders are to the cars coming down to them (signalling/hump.hpp, HumpCars::Reach): how far each is
// yet, or how far the cars are over it. Along the line's graph, whichever way the switches between lie: a hump's
// tracks part down the slope, so back up it a retarder has one way to every place above.

#include <openrts/signalling/hump.hpp>
#include <openrts/signalling/hump_data.hpp>

#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace openrts::signalling {

class HumpGround {
public:
    // Of the retarders those of the hump's brakes are taken, each point of one: RetarderPlace::reach_mm of track before
    // it and after it a car's centre is braked on.
    HumpGround(const Infrastructure& in, const Hump& hump, std::span<const RetarderPlace> retarders);

    struct Lie { // a piece of track cars stand on, mm from the edge's a
        std::uint32_t edge = no_edge;
        std::int32_t low = 0, high = 0;
    };
    // For `cars` coupled together that lie on `under`, the piece farthest down the slope first; `first` and `last`: from
    // the ends of them to the centres of the first and the last one, mm. Those between are taken for evenly spaced.
    [[nodiscard]] std::vector<HumpCars::Reach> reaches(std::span<const Lie> under, std::int32_t first, std::int32_t last, std::int32_t cars = 1) const;

private:
    struct Point {
        std::uint16_t brake = 0;
        std::uint32_t edge = no_edge;
        std::int32_t at = 0; // down the slope along it
        std::int32_t reach = 0, full = 0;
        float force = 0.0f;
        std::unordered_map<std::uint32_t, std::int64_t> above; // the edges up the slope: from their lower end to the point
    };
    const Infrastructure& in_;
    std::int8_t dir_;
    std::vector<Point> points_; // by brake
};

} // namespace openrts::signalling
