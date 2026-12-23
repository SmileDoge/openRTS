#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <openrts/simulation/savpe.hpp>
#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/train_route.hpp>

// openRTS's САВПЭ, stage 4 (docs/savpe.md): a timetable made in the game
// for the train's path. The running times come from the permanent limits
// along the path (the speed posts and the switches taken off the
// straight), the train speeding up and slowing down at one rate for every
// train; the player ticks the stops, sets the standing (in steps of 30 s),
// the start and the train's number. openRTS keeps them in a file of its
// own per route (the route's files untouched); the number entered on the
// САВПЭ's keys takes one again.
namespace openrts::simulation {

class TrackNetwork;

// One stop of the path in a timetable: every platform the path passes,
// ticked or not.
struct SavpeTimetableStop {
    std::string name;
    float km = -1.0f;
    bool station = false;
    bool stops = true; // ticked: the train stops there; else it passes at speed
    int standing = 30; // s
    double arrival = -1.0, departure = -1.0; // s of the day, -1: none (passed, the first's arrival, the last's departure)
    // The arrival set by hand (s of the day, 0..86399; -1: worked out from
    // the limits): the departure is it and the standing (2026-12-20,
    // testers: the arrival could not be changed). Saved as an `arrive` line
    // after the stop's (older openRTS skips it).
    double set_arrival = -1.0;
    // Worked out with the times (savpe_make_times, not saved): the earliest
    // arrival the limits allow; a hand-set one before it cannot be kept to.
    double earliest = -1.0;
    [[nodiscard]] bool too_early() const noexcept { return set_arrival >= 0.0 && arrival >= 0.0 && earliest >= 0.0 && arrival + 0.5 < earliest; }
};

struct SavpeTimetable {
    std::uint32_t number{};
    std::string path;    // the path it was made on (its .pat file)
    bool strict = true;  // strict: the limit less 10 km/h, 0.6 m/s²; else easy: less 20 km/h, 0.45 m/s²
    double start{};      // s of the day: the departure from the first stop
    std::vector<SavpeTimetableStop> stops;
    // An express (testers 2026-12-22): its welcome "с остановками" and the
    // stops it makes; only with more stops passed than made between its
    // first and its last (savpe_express_allowed). Saved as an `express`
    // line (older openRTS skips it).
    bool express = false;
};
// The stops between a timetable's first and its last ticked one: made
// (ticked) and passed (not).
struct SavpeStopCounts {
    std::size_t made{};
    std::size_t passed{};
};
[[nodiscard]] SavpeStopCounts savpe_stop_counts(const SavpeTimetable& timetable) noexcept;
[[nodiscard]] inline bool savpe_express_allowed(const SavpeTimetable& timetable) noexcept {
    const auto counts = savpe_stop_counts(timetable);
    return counts.passed > counts.made;
}

// How the timetable's train is driven: its speed up and down (m/s²) and
// how far under the limit it runs (m/s).
struct SavpeDriving {
    float acceleration{};
    float under{};
};
inline constexpr SavpeDriving savpe_strict{0.6f, 10.0f / 3.6f};
inline constexpr SavpeDriving savpe_easy{0.45f, 20.0f / 3.6f};
[[nodiscard]] constexpr SavpeDriving savpe_driving(const bool strict) noexcept { return strict ? savpe_strict : savpe_easy; }
inline constexpr int savpe_standing_step = 30;   // s
inline constexpr int savpe_halt_standing = 30;   // s at a halt (о.п.)
inline constexpr int savpe_station_standing = 60; // s at a station
inline constexpr int savpe_standing_most = 600;   // s

// The permanent limits along the route: from `at` metres along it on, the
// speed (m/s; the speed posts' without the routes' +3 km/h); `turns` the
// switches taken off the straight (their speed at that point).
struct SavpeLimit {
    double at{};
    float speed{};
};
struct SavpeLimits {
    std::vector<SavpeLimit> posts; // by `at`
    std::vector<SavpeLimit> turns; // by `at`
};
[[nodiscard]] SavpeLimits savpe_route_limits(const TrackNetwork& network, const SpeedLimits& limits, const TrainRoute& route,
                                             TrainCategory category);

// Seconds from standing at `from` to standing at `to` (metres along the
// route), the train `train_length` m long at most `max_speed` (m/s, 0: no
// own limit): a lower limit from its front on, a higher one once all of it
// has passed, as the train obeys them.
[[nodiscard]] double savpe_running_time(const SavpeLimits& limits, double from, double to, double train_length, float max_speed,
                                        SavpeDriving driving);

// A new timetable of the path's stops: all ticked, standing 30 s at a
// halt, 60 s at a station.
[[nodiscard]] SavpeTimetable savpe_new_timetable(const std::vector<SavpeStop>& stops);
// Its times from its start: each ticked stop its arrival and departure
// (`along`: each stop's far end, metres along the route). A stop's arrival
// set by hand is kept (the day it falls in: the one nearest the earliest
// arrival), the times after it go on from there.
void savpe_make_times(SavpeTimetable& timetable, const std::vector<double>& along, const SavpeLimits& limits, double train_length,
                      float max_speed);
// A worked-out arrival on the timetable's 30 s (testers 2026-12-21): down
// when less than 5 s past one, else up (14:05:03 to 14:05:00, 14:05:12 to
// 14:05:30).
[[nodiscard]] double savpe_round_arrival(double seconds) noexcept;

// A suburban train's number: four digits from 6 or 7; odd when
// `direction` > 0, even when < 0, either when 0 (the line's odd way times
// savpe_direction: the kilometres alone say nothing of it).
enum class SavpeNumberCheck : std::uint8_t { fits, not_four_digits, not_suburban, odd_wanted, even_wanted };
[[nodiscard]] SavpeNumberCheck savpe_check_number(std::uint32_t number, int direction) noexcept;
// +1 the kilometres rise from the first stop to the last, -1 they fall, 0 not known.
[[nodiscard]] int savpe_direction(const std::vector<SavpeStop>& stops) noexcept;

// The route's file of timetables (UTF-8 text, a block a train).
[[nodiscard]] std::string savpe_write_timetables(const std::vector<SavpeTimetable>& timetables);
[[nodiscard]] std::vector<SavpeTimetable> savpe_read_timetables(std::string_view text);

// A saved timetable on the path's stops as they are now: per stop of the
// path the timetable's stop (its index) or -1; `missing` gets the names of
// the timetable's stops the path no longer has.
[[nodiscard]] std::vector<int> savpe_match_stops(const SavpeTimetable& timetable, const std::vector<SavpeStop>& stops,
                                                 std::vector<std::string>* missing = nullptr);
// The path's stops the timetable leaves out (unticked in the maker),
// between its first and its last ticked stop (before the start and after
// the end are not left out), in order; `matched` as savpe_match_stops gives
// it for `stops`.
// A timetable's stops matched to the path's take the path's names (one made
// before a station stopped at twice was told by its platforms' names,
// 2026-12-21). True if a name changed.
bool savpe_take_names(SavpeTimetable& timetable, const std::vector<SavpeStop>& stops);

[[nodiscard]] std::vector<SavpeStop> savpe_left_out(const SavpeTimetable& timetable, const std::vector<SavpeStop>& stops,
                                                    const std::vector<int>& matched);

// "hh:mm:ss" of a time of day; "-" for none (< 0).
[[nodiscard]] std::string savpe_clock_text(double seconds);
// "hh:mm" or "hh:mm:ss" back; -1 when it is not one.
[[nodiscard]] double savpe_parse_clock(std::string_view text);

} // namespace openrts::simulation
