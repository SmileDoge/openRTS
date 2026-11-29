#include <openrts/simulation/train_run.hpp>

#include <cmath>

#include <openrts/simulation/dispatcher.hpp>

namespace openrts::simulation {

void step_sleep(const std::span<TrainRun* const> runs) {
    for (auto* run : runs) {
        if (!run || !run->train || run->remote) continue;
        auto& train = *run->train;
        if (train.asleep()) {
            if (run->role != TrainRole::standing || std::abs(train.speed()) > 0.01) {
                train.set_asleep(false);
                run->still = 0.0f;
            }
            continue;
        }
        if (run->role != TrainRole::standing || !train.placed() || train.derailed()) {
            run->still = 0.0f;
            continue;
        }
        run->still = std::abs(train.speed()) < 0.3 ? run->still + static_cast<float>(train_step) : 0.0f;
        if (run->still > 30.0f) train.set_asleep(true);
    }
}

std::vector<TrafficCouple> step_traffic(const std::span<TrainRun* const> runs, const TrainWorld& world) {
    std::vector<Train*> placed;
    for (auto* run : runs)
        if (run && run->train && run->train->placed()) placed.push_back(run->train.get());
    std::vector<TrafficCouple> couplings;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (!runs[r] || !runs[r]->train) continue;
        auto& run = *runs[r];
        if (run.role != TrainRole::ai || !run.traffic || !run.train->placed() || run.remote) continue;
        auto orders = traffic_orders(*run.train, world.dispatcher, world.signals, world.limits, run.speed_category(), run.traffic->settings(),
                                     run.wait_left, placed);
        if (run.tuning.stop_at_platforms)
            platform_stop_orders(*run.train, world.dispatcher, (std::max)(run.tuning.platform_wait, 1.0f), run.platform_stops, orders);
        // Coupling to a train standing ahead (Track control's "couples"):
        // no stop 10 m short of it, a creep at 1 m/s over the last 15 m, the
        // couplers met (coupled after the step by the caller).
        if (run.tuning.couple && !orders.hold) {
            const auto* progress = world.dispatcher.progress(run.train->id());
            const bool lead = progress ? progress->front_leads : true;
            if (const auto contact = end_contact(*run.train, lead, placed, 80.0); contact && std::abs(contact->other->speed()) < 0.01) {
                const double gap = contact->gap;
                std::erase_if(orders.targets, [&](const TrafficTarget& t) { return t.speed <= 0.0f && t.distance >= gap - 15.0 && t.distance <= gap + 1.0; });
                orders.targets.push_back({1.0f, gap - 15.0});
                orders.targets.push_back({0.0f, gap - 0.2});
                if (gap < 1.0 && std::abs(run.train->speed()) < 0.02) couplings.push_back({r, lead});
            }
        }
        if (run.wait_here > 0.0) {
            orders.hold = true;
            if (std::abs(run.train->speed()) < 0.05) run.wait_here -= train_step;
        }
        run.traffic->step(train_step, *run.train, orders);
    }
    return couplings;
}

std::vector<RunEvent> step_physics(const std::span<TrainRun* const> runs) {
    std::vector<RunEvent> events;
    for (std::size_t r = 0; r < runs.size(); ++r) {
        if (!runs[r] || !runs[r]->train || runs[r]->remote) continue;
        runs[r]->train->step();
        for (auto& event : runs[r]->train->take_events()) events.push_back({r, event});
    }
    return events;
}

} // namespace openrts::simulation
