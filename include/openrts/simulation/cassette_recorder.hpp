#pragma once

// The cassette recorder: the simulation-side owner of a registration
// cassette (docs/cassette.md). It samples the values the caller already
// has, records discrete edges and control actions, and hands serialised
// chunks to a writer thread so the simulation step never waits for the
// disk. It knows nothing about Train, KLUB or the viewer: the caller
// fills a CassetteSnapshot from those systems, which keeps one source of
// truth for every channel.
//
// Use: start() -> advance(dt, snapshot) every step -> stop(final_session).
// The file is created at start; every flush commits what it wrote, so a
// crash keeps the trip up to the last flush. abort() closes an
// unfinished file.

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <openrts/formats/cassette.hpp>

namespace openrts::simulation {

// The channels the specification requires. The ids are the index + 1;
// the session's descriptors are built from these by
// cassette_session_template().
enum class CassetteAnalog : std::size_t {
    actual_speed,
    allowed_speed,
    brake_pipe_pressure,
    equalizing_reservoir_pressure,
    brake_cylinder_pressure,
    main_reservoir_pressure,
    loco_brake_pipe_pressure,
    loco_brake_cylinder_pressure,
    traction_motor_current,
    overhead_line_voltage,
    traction_force,
    brake_force,
    controller_position,
    acceleration,
    direction,
    vigilance_level,
    ept_mode,
    count
};
inline constexpr std::size_t cassette_analog_count =
    static_cast<std::size_t>(CassetteAnalog::count);

enum class CassetteDiscrete : std::size_t {
    epk,
    rb,
    saut,
    tskbm,
    compressor,
    fan,
    sand,
    traction,
    regen,
    emergency_brake,
    delayed_action,
    horn,
    doors,
    lights,
    heater,
    roof_equipment,
    bv,
    control_generator,
    epk_key,
    whistle,
    count
};
inline constexpr std::size_t cassette_discrete_count =
    static_cast<std::size_t>(CassetteDiscrete::count);

// The interactive cab controls in the separate button log. Momentary
// controls get a hold duration; position controls get their new position
// as the parameter and a zero duration.
enum class CassetteControl : std::size_t {
    rb,
    whistle,
    typhon,
    epk_key,
    controller,
    brake_valve,
    kvt,
    reverser,
    sandbox,
    lighting,
    heater,
    doors,
    light_switch,
    tskbm,
    saut,
    count
};
inline constexpr std::size_t cassette_control_count =
    static_cast<std::size_t>(CassetteControl::count);

struct CassetteControlInfo {
    formats::CassetteAction action;
    bool momentary = false;
};

[[nodiscard]] const std::array<CassetteControlInfo, cassette_control_count>&
cassette_controls() noexcept;
[[nodiscard]] std::vector<formats::CassetteAnalogChannel> cassette_analog_channels();
[[nodiscard]] std::vector<formats::CassetteDiscreteChannel> cassette_discrete_channels();
[[nodiscard]] std::vector<formats::CassetteAction> cassette_actions();

// A session with the standard channel and action tables, an empty serial
// and no crew or route data. The caller fills the locomotive, crew, train
// and route fields.
[[nodiscard]] formats::CassetteSession cassette_session_template();

struct CassetteButtonSnapshot {
    std::array<std::int32_t, cassette_control_count> values{};
    std::array<bool, cassette_control_count> available{};
    std::uint8_t source = 0; // 0 player, 1 automation, 2 multiplayer, 3 server

    void set(CassetteControl control, std::int32_t value) noexcept {
        const auto index = static_cast<std::size_t>(control);
        values[index] = value;
        available[index] = true;
    }
};

struct CassetteSnapshot {
    double coordinate_m = 0.0;
    std::array<float, cassette_analog_count> analog{};
    std::array<bool, cassette_analog_count> analog_available{};
    std::uint32_t discrete_mask = 0;
    CassetteButtonSnapshot buttons;
    bool path_available = false;
    float gradient_permille = 0.0f;
    float curvature_radius_m = 0.0f;
    float speed_limit_kmh = 0.0f;
    std::uint8_t path_flags = 0;

    void set(CassetteAnalog channel, float value) noexcept {
        const auto index = static_cast<std::size_t>(channel);
        analog[index] = value;
        analog_available[index] = true;
    }
    [[nodiscard]] float get(CassetteAnalog channel) const noexcept {
        return analog[static_cast<std::size_t>(channel)];
    }
    void set_discrete(CassetteDiscrete channel, bool on) noexcept {
        const auto index = static_cast<std::size_t>(channel);
        if (on) {
            discrete_mask |= (1u << index);
        } else {
            discrete_mask &= ~(1u << index);
        }
    }
    [[nodiscard]] bool discrete(CassetteDiscrete channel) const noexcept {
        return (discrete_mask & (1u << static_cast<std::size_t>(channel))) != 0;
    }
};

struct CassetteRecorderConfig {
    double flush_interval_s = 5.0;
    double path_interval_s = 1.0;
    // How much of one channel a chunk holds before it is queued, so a
    // long trip does not keep the whole channel in memory.
    double analog_buffer_seconds = 10.0;
    std::uint64_t max_file_bytes = 50ull * 1024ull * 1024ull;
    // 0: use the descriptor's rate.
    std::array<float, cassette_analog_count> sample_rates{};
    bool enabled = true;
};

enum class CassetteRecorderState {
    idle,
    initializing,
    recording,
    flushing,
    finalizing,
    completed,
    error
};

// Diffs the cab controls and produces one log record per change. It has
// no dependency on the recorder; tests can drive it alone.
class ButtonPressLogger {
public:
    void reset() noexcept;
    void observe(double t, double coordinate_m, float speed_kmh,
                 const CassetteButtonSnapshot& snapshot,
                 std::vector<formats::CassetteButtonEvent>& out);
    [[nodiscard]] std::size_t count() const noexcept { return count_; }

private:
    std::array<std::int32_t, cassette_control_count> previous_{};
    std::array<double, cassette_control_count> pressed_at_{};
    bool initialized_ = false;
    std::size_t count_ = 0;
};

class CassetteRecorder {
public:
    CassetteRecorder() = default;
    ~CassetteRecorder();

    CassetteRecorder(const CassetteRecorder&) = delete;
    CassetteRecorder& operator=(const CassetteRecorder&) = delete;
    CassetteRecorder(CassetteRecorder&&) = delete;
    CassetteRecorder& operator=(CassetteRecorder&&) = delete;

    // Creates the file and starts the writer thread. Fails when the file
    // exists, the key is missing for an encrypted cassette, or the
    // directory cannot be created.
    [[nodiscard]] bool start(const std::filesystem::path& path, CassetteRecorderConfig config,
                             formats::CassetteSession session, formats::CassetteKey key,
                             std::string& error);

    // The simulation step. dt is the frame's time; samples are scheduled
    // at the channel's nominal rate, independent of the frame rate. If a
    // frame is long, the current value is repeated for the missed
    // samples.
    void advance(double dt, const CassetteSnapshot& snapshot);

    // Explicit observations; the caller calls them on change rather than
    // every frame.
    void observe_path(const formats::CassettePathRecord& record);
    void observe_signal(const formats::CassetteSignalRecord& record);
    void observe_restriction(const formats::CassetteRestriction& record);
    void observe_station(const formats::CassetteStation& record);
    void observe_diagnostic(const formats::CassetteDiagnostic& record);

    // Drains the queue, writes the session end and the integrity block
    // and closes the file. Returns false with error when the writer
    // failed or the file size limit was reached.
    [[nodiscard]] bool stop(const formats::CassetteSession& final_session, std::string& error);

    // Closes an unfinished file; safe after stop().
    void abort();

    [[nodiscard]] CassetteRecorderState state() const noexcept { return state_.load(); }
    [[nodiscard]] std::string last_error() const;
    [[nodiscard]] std::uint64_t bytes_written() const noexcept { return bytes_written_.load(); }
    [[nodiscard]] std::size_t button_count() const noexcept { return button_count_.load(); }
    [[nodiscard]] std::size_t sample_count() const noexcept { return sample_count_.load(); }
    [[nodiscard]] const formats::CassetteSession& session() const noexcept { return session_; }

private:
    struct Task {
        enum class Kind {
            analog,
            discrete,
            buttons,
            path,
            signals,
            restrictions,
            stations,
            diagnostics,
            flush,
            stop
        } kind = Kind::flush;
        formats::CassetteAnalogChunk analog;
        std::vector<formats::CassetteDiscreteEvent> discrete;
        std::vector<formats::CassetteButtonEvent> buttons;
        std::vector<formats::CassettePathRecord> path;
        std::vector<formats::CassetteSignalRecord> signals;
        std::vector<formats::CassetteRestriction> restrictions;
        std::vector<formats::CassetteStation> stations;
        std::vector<formats::CassetteDiagnostic> diagnostics;
    };

    void run();
    [[nodiscard]] bool enqueue(Task&& task, std::string& error);
    void flush_analog(std::size_t channel);
    void flush_buffers();
    void set_error(std::string error);
    [[nodiscard]] static std::vector<std::uint32_t> mask_words(std::uint32_t mask);

    CassetteRecorderConfig config_;
    formats::CassetteSession session_;
    std::unique_ptr<formats::CassetteWriter> writer_;
    std::thread worker_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Task> queue_;
    bool stop_requested_ = false;
    bool failed_ = false;
    std::string error_;
    std::atomic<CassetteRecorderState> state_{CassetteRecorderState::idle};
    std::atomic<std::uint64_t> bytes_written_{0};
    std::atomic<std::size_t> button_count_{0};
    std::atomic<std::size_t> sample_count_{0};

    double time_s_ = 0.0;
    double last_flush_ = 0.0;
    double last_path_ = 0.0;
    std::array<std::vector<float>, cassette_analog_count> analog_buffers_;
    std::array<double, cassette_analog_count> analog_t0_{};
    std::array<double, cassette_analog_count> analog_next_{};
    std::array<bool, cassette_analog_count> analog_started_{};
    std::array<float, cassette_analog_count> analog_rates_{};
    std::vector<formats::CassetteDiscreteEvent> discrete_pending_;
    std::vector<formats::CassetteButtonEvent> button_pending_;
    std::vector<formats::CassettePathRecord> path_pending_;
    std::vector<formats::CassetteSignalRecord> signal_pending_;
    std::vector<formats::CassetteRestriction> restriction_pending_;
    std::vector<formats::CassetteStation> station_pending_;
    std::vector<formats::CassetteDiagnostic> diagnostic_pending_;
    std::uint32_t discrete_mask_ = 0;
    bool discrete_initialized_ = false;
    ButtonPressLogger button_logger_;
};

} // namespace openrts::simulation
