// The level crossings' states for the consoles (include/openrts/signalling/crossing_watch.hpp).

#include <openrts/signalling/crossing_watch.hpp>

#include <openrts/formats/route_world.hpp>
#include <openrts/simulation/crossings.hpp>
#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/track_network.hpp>

#include <algorithm>
#include <utility>

namespace openrts::signalling {

struct CrossingWatch::Impl {
    simulation::SpeedLimits limits;
    simulation::CrossingSystem system;
    std::vector<std::vector<std::uint32_t>> objects; // by crossing: its objects in the system
    diagram::CrossingStates states;

    Impl(const simulation::TrackNetwork& network, const float route_limit) : limits(network, route_limit), system(network) {}
};

CrossingWatch::CrossingWatch(const simulation::TrackNetwork& network, const std::span<const RouteCrossing> crossings,
                             const std::span<const formats::WorldObjectPlacement> world, const float route_limit)
    : impl_(std::make_unique<Impl>(network, route_limit)) {
    impl_->system.set_speed_limits(&impl_->limits);
    impl_->objects.resize(crossings.size());
    for (std::size_t i = 0; i < crossings.size(); ++i)
        for (const auto n : crossings[i].objects) {
            if (n >= world.size()) continue;
            auto object = world[n];
            // The world's uids are a tile's own: two tiles may have the same one.
            object.uid = static_cast<std::uint32_t>(n);
            impl_->system.add(object);
            impl_->objects[i].push_back(object.uid);
        }
}

CrossingWatch::~CrossingWatch() = default;

void CrossingWatch::step(const std::span<const simulation::CrossingTrain> trains, const double elapsed) {
    impl_->system.step(trains, elapsed);
    impl_->states.clear();
    for (std::size_t i = 0; i < impl_->objects.size(); ++i) {
        // Closed when a side of it is.
        auto most = simulation::CrossingState::open;
        for (const auto uid : impl_->objects[i])
            if (const auto* info = impl_->system.info(uid)) most = std::max(most, info->state);
        if (most == simulation::CrossingState::open) continue;
        impl_->states.emplace(static_cast<int>(i), most == simulation::CrossingState::closed ? diagram::CrossingState::closed : diagram::CrossingState::closing);
    }
}

const diagram::CrossingStates& CrossingWatch::states() const noexcept {
    return impl_->states;
}

std::optional<std::array<std::uint32_t, 2>> switch_branches(const simulation::TrackNetwork& network, const RouteBinding& binding, const std::size_t sw) {
    if (sw >= binding.switch_junction.size() || sw >= binding.switch_ways.size()) return std::nullopt;
    const auto* node = network.node(binding.switch_junction[sw]);
    if (!node || node->kind != formats::TrackNodeKind::junction) return std::nullopt;
    const auto& ways = binding.switch_ways[sw];
    // A way joined to the junction by both its ends names no branch.
    if (ways[0] == ways[1]) return std::nullopt;
    std::optional<std::uint32_t> plus, minus;
    for (std::size_t k = 1; k < node->pins.size(); ++k) {
        if (node->pins[k].node == ways[0]) plus = static_cast<std::uint32_t>(k - 1);
        if (node->pins[k].node == ways[1]) minus = static_cast<std::uint32_t>(k - 1);
    }
    if (!plus || !minus) return std::nullopt;
    return std::array{*plus, *minus};
}

void set_switches(simulation::TrackNetwork& network, const RouteBinding& binding, const State& state) {
    for (std::size_t i = 0; i < state.switches.size(); ++i) {
        const auto branches = switch_branches(network, binding, i);
        if (!branches) continue;
        if (auto* junction = network.junction(binding.switch_junction[i])) junction->selected = (*branches)[state.switches[i].minus ? 1 : 0];
    }
}

std::vector<EdgePlace> edge_places(const Infrastructure& infra, const RouteBinding& binding) {
    std::vector<EdgePlace> out(infra.edges.size());
    for (const auto& [node, spans] : binding.pieces)
        for (const auto& span : spans)
            if (span.edge < out.size()) out[span.edge] = {node, span};
    return out;
}

simulation::CrossingTrain train_on_track(const Infrastructure& infra, const std::span<const EdgePlace> places, const std::uint64_t id, const std::int8_t dir,
                                         const std::span<const std::uint32_t> edges, const std::int64_t head_mm, const std::int64_t length_mm,
                                         const std::int64_t speed_mm_s) {
    simulation::CrossingTrain train{.id = id, .speed = static_cast<float>(speed_mm_s) / 1000.0f, .length = static_cast<double>(length_mm) / 1000.0};
    if (edges.empty()) return train;
    // `along`: from the edge's end the train came in by, the way it runs.
    const auto place = [&](const std::uint32_t edge, const std::int64_t along) -> std::optional<simulation::CrossingTrain::End> {
        if (edge >= infra.edges.size() || edge >= places.size() || places[edge].node == 0) return std::nullopt;
        const auto& [node, span] = places[edge];
        const double from_a = static_cast<double>(dir > 0 ? along : infra.edges[edge].length_mm - along) / 1000.0;
        return simulation::CrossingTrain::End{.node = node,
                                              .offset = std::clamp(span.forward ? span.from + from_a : span.to - from_a, span.from, span.to),
                                              .forward = (dir > 0) == span.forward};
    };
    train.front = place(edges.front(), head_mm);
    std::int64_t behind = head_mm; // of the edges up to the one its tail is on
    std::size_t last = 0;
    while (behind < length_mm && last + 1 < edges.size()) {
        ++last;
        if (edges[last] < infra.edges.size()) behind += infra.edges[edges[last]].length_mm;
    }
    train.rear = place(edges[last], std::max<std::int64_t>(0, behind - length_mm));
    return train;
}

} // namespace openrts::signalling
