#pragma once

// Whether the route's level crossings are closed, for the dispatchers' consoles
// (docs/native-signalling-implementation.md, "The diagram"; a dispatcher among
// the testers, 2026-12-28). The rule is the game's own (simulation/crossings.hpp,
// its approach sections), asked here for the trains' places a server or a
// trainer knows, so that a console tells what stands on the road. Nobody closes
// or opens a crossing from a console.
//
// openrts_signalling_route: it links the simulation.

#include <openrts/diagram/layout.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/state.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace openrts::formats {
struct WorldObjectPlacement;
}
namespace openrts::simulation {
struct CrossingTrain;
class TrackNetwork;
} // namespace openrts::simulation

namespace openrts::signalling {

class CrossingWatch {
public:
    // `crossings`: the line's (RouteLine::crossings), made of `world`'s objects; `route_limit`: the
    // route's own speed limit (its .trk), m/s: the approach sections are as long as the speeds there
    // ask. The network outlives it.
    CrossingWatch(const simulation::TrackNetwork& network, std::span<const RouteCrossing> crossings, std::span<const formats::WorldObjectPlacement> world,
                  float route_limit);
    ~CrossingWatch();
    CrossingWatch(const CrossingWatch&) = delete;
    CrossingWatch& operator=(const CrossingWatch&) = delete;

    // The trains as they are now, `elapsed` seconds of the game's time after the last call.
    void step(std::span<const simulation::CrossingTrain> trains, double elapsed);
    // Those not open, by their place in `crossings` (diagram::LevelCrossing::id).
    [[nodiscard]] const diagram::CrossingStates& states() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The branches of a switch's junction for its plus and its minus (RouteBinding::switch_ways); nothing: the
// junction does not tell the two apart.
[[nodiscard]] std::optional<std::array<std::uint32_t, 2>> switch_branches(const simulation::TrackNetwork& network, const RouteBinding& binding, std::size_t sw);
// The track's switches as the interlocking has them: on a network nobody else runs trains on (a trainer's).
void set_switches(simulation::TrackNetwork& network, const RouteBinding& binding, const State& state);

// The route's track under each edge of the graph (`node` 0: none).
struct EdgePlace {
    std::uint32_t node = 0;
    RouteBinding::Span span;
};
[[nodiscard]] std::vector<EdgePlace> edge_places(const Infrastructure& infra, const RouteBinding& binding);
// A train given by the graph's edges (a trainer's: its head's edge first, `head_mm` along that one the way it
// runs) as its ends on the route's track; it runs with its front ahead. An end off the track has none.
[[nodiscard]] simulation::CrossingTrain train_on_track(const Infrastructure& infra, std::span<const EdgePlace> places, std::uint64_t id, std::int8_t dir,
                                                       std::span<const std::uint32_t> edges, std::int64_t head_mm, std::int64_t length_mm, std::int64_t speed_mm_s);

} // namespace openrts::signalling
