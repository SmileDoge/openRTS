#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/traffic.hpp>
#include <openrts/simulation/train.hpp>

// A train as the simulation runs it, without a window (docs/car-
// architecture.md, step 5: the step leaves the viewer, so that the openRTS
// server can run the same trains). The viewer's train (TrainView::Unit) is
// one of these and its drawing beside; the server's will be one without.
namespace openrts::simulation {

class Dispatcher;
class SignalSystem;

enum class TrainRole : std::uint8_t { driven, ai, standing };

// A Track control traffic train's own settings (testers 2026-11-27), kept
// in placements and situations ("traffic=" line): its top speed (m/s) and
// rates (m/s^2), 0: the defaults (default_traffic_settings).
struct TrafficTuning {
    float max_speed{}, acceleration{}, deceleration{};
    // Stopping at every platform its path passes, for this long (s).
    bool stop_at_platforms = false;
    float platform_wait = 30.0f;
    // Coupling to a train standing ahead on its way: it creeps up to it,
    // couples and goes on with it (the cars its own).
    bool couple = false;
    [[nodiscard]] bool empty() const noexcept {
        return max_speed <= 0.0f && acceleration <= 0.0f && deceleration <= 0.0f && !stop_at_platforms && !couple;
    }
};

struct TrainRun {
    std::unique_ptr<Train> train;
    TrainRole role = TrainRole::standing;
    std::string name;
    bool freight = true; // no passenger cars: freight speed limits
    // The server's category in a network game (0x4607 / 0x4605); without
    // one, from the cars (`freight`).
    std::optional<TrainCategory> category;
    // Put down from Track control as cold, on or running (TrainView::spawn):
    // its DLLs' start when the player takes it; none: the Train window's.
    std::optional<int> start_state;
    // RTS's "Cast to PLAYER" (2026-11-22): a standing train whose DLLs run
    // in the host beside the driven one (as its cut-off parts' do), so it
    // stays as it was left and the player can get in. Track control puts
    // trains down so; "Static" ends it (the DLLs keep their state parked).
    bool live = false;
    [[nodiscard]] TrainCategory speed_category() const noexcept { return category.value_or(category_from_cars(freight)); }
    // TrainRole::ai: RTS's traffic (docs/traffic.md), one body on its path;
    // the scenario's speeds and rates, else default_traffic_settings.
    std::unique_ptr<TrafficDriver> traffic;
    std::optional<TrafficSettings> traffic_settings;
    TrafficTuning tuning; // Track control's own (not a scenario's)
    TrafficPlatformStops platform_stops;
    // A scenario's traffic train: removed at its path's end (not NO_REMOVE)
    // or at its remove time, and then only away from the player unless
    // FORCE_REMOVAL; WaitHere's time left (infinity: for good).
    bool scenario_traffic = false;
    bool remove_at_end = true;
    bool force_removal = false;
    std::optional<std::int32_t> remove_time;
    double wait_here = 0.0;
    float wait_left = -1.0f; // s still to wait at a waiting point
    float still = 0.0f;      // s standing still (RTS: a LOOSE train becomes STATIC after 30 s)
    // Its cars are in the DLL host (the driven train, or a part cut off from
    // it): host_train is its train there (0: the driven one).
    bool host = false;
    std::size_t host_train = SIZE_MAX;
    // Driven by another computer: moved by the network, no physics.
    bool remote = false;
    // A scenario's train: its service and number in it.
    std::optional<std::pair<std::uint32_t, std::uint32_t>> activity_id;
};

// The world a step reads.
struct TrainWorld {
    Dispatcher& dispatcher;
    const SignalSystem* signals = nullptr;
    const SpeedLimits& limits;
};

// The step's parts, each 0.05 s after the meetings (couplings), in this
// order; the caller answers what they return (sounds, messages, couplings
// and cuts, which touch more than the trains).
// 1. STATIC consists: a standing train with nobody at its handles sleeps
//    after 30 s below 0.3 m/s, as RTS turns a LOOSE train STATIC
//    (0x424488); a meeting that moved it, or another role, wakes it.
void step_sleep(std::span<TrainRun* const> runs);
// 2. Traffic (RTS's TRAFFIC trains, docs/traffic.md): each AI train's
//    orders and its controller's step. The ones up against a train they
//    are to couple to (TrafficTuning::couple): the run and its leading end
//    (the front), to be coupled by the caller.
struct TrafficCouple {
    std::size_t run{};
    bool front = true;
};
[[nodiscard]] std::vector<TrafficCouple> step_traffic(std::span<TrainRun* const> runs, const TrainWorld& world);
// 3. Physics: every train not another computer's steps; its events, in
//    order, with the run they are of.
struct RunEvent {
    std::size_t run{};
    TrainEvent event;
};
[[nodiscard]] std::vector<RunEvent> step_physics(std::span<TrainRun* const> runs);

} // namespace openrts::simulation
