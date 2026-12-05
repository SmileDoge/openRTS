#include <openrts/simulation/cassette_recorder.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <system_error>
#include <type_traits>
#include <utility>

#include <openrts/core/core.hpp>

namespace openrts::simulation {
namespace {

std::int64_t now_ms() noexcept {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::uint32_t mask_for(std::uint32_t mask) noexcept {
    return mask;
}

} // namespace

const std::array<CassetteControlInfo, cassette_control_count>& cassette_controls() noexcept {
    static const std::array<CassetteControlInfo, cassette_control_count> controls{{
        CassetteControlInfo{{1, "РБ", "кнопка"}, true},
        CassetteControlInfo{{2, "Свисток", "кнопка"}, true},
        CassetteControlInfo{{3, "Тифон", "кнопка"}, true},
        CassetteControlInfo{{4, "Ключ ЭПК", "положение"}, false},
        CassetteControlInfo{{5, "КМ", "позиция"}, false},
        CassetteControlInfo{{6, "Кран машиниста", "положение"}, false},
        CassetteControlInfo{{7, "КВТ", "положение"}, false},
        CassetteControlInfo{{8, "Реверсор", "положение"}, false},
        CassetteControlInfo{{9, "Песочница", "кнопка"}, true},
        CassetteControlInfo{{10, "Освещение", "кнопка"}, true},
        CassetteControlInfo{{11, "Отопление", "кнопка"}, true},
        CassetteControlInfo{{12, "Двери", "кнопка"}, true},
        CassetteControlInfo{{13, "Переключатель света", "положение"}, false},
        CassetteControlInfo{{14, "ТСКБМ", "кнопка"}, true},
        CassetteControlInfo{{15, "САУТ", "кнопка"}, true},
    }};
    return controls;
}

std::vector<formats::CassetteAnalogChannel> cassette_analog_channels() {
    static const std::array<formats::CassetteAnalogChannel, cassette_analog_count> channels{{
        {1, "ActualSpeed", "km/h", 0.0f, 400.0f, 2.0f, 0.01f},
        {2, "AllowedSpeed", "km/h", 0.0f, 400.0f, 2.0f, 0.01f},
        {3, "BrakePipePressure", "kgf/cm2", 0.0f, 10.0f, 2.0f, 0.001f},
        {4, "EqualizingReservoirPressure", "kgf/cm2", 0.0f, 10.0f, 2.0f, 0.001f},
        {5, "BrakeCylinderPressure", "kgf/cm2", 0.0f, 10.0f, 2.0f, 0.001f},
        {6, "MainReservoirPressure", "kgf/cm2", 0.0f, 15.0f, 2.0f, 0.001f},
        {7, "LocoBrakePipePressure", "kgf/cm2", 0.0f, 10.0f, 2.0f, 0.001f},
        {8, "LocoBrakeCylinderPressure", "kgf/cm2", 0.0f, 10.0f, 2.0f, 0.001f},
        {9, "TractionMotorCurrent", "A", -2000.0f, 2000.0f, 1.0f, 1.0f},
        {10, "OverheadLineVoltage", "V", 0.0f, 40000.0f, 1.0f, 1.0f},
        {11, "TractionForce", "tf", -1000.0f, 1000.0f, 1.0f, 0.1f},
        {12, "BrakeForce", "tf", 0.0f, 1000.0f, 1.0f, 0.1f},
        {13, "ControllerPosition", "position", 0.0f, 16.0f, 1.0f, 1.0f},
        {14, "Acceleration", "m/s2", -10.0f, 10.0f, 1.0f, 0.001f},
        {15, "Direction", "direction", -1.0f, 1.0f, 1.0f, 1.0f},
        {16, "VigilanceLevel", "%", 0.0f, 100.0f, 1.0f, 1.0f},
        {17, "EPTMode", "mode", 0.0f, 2.0f, 1.0f, 1.0f},
    }};
    return std::vector<formats::CassetteAnalogChannel>(channels.begin(), channels.end());
}

std::vector<formats::CassetteDiscreteChannel> cassette_discrete_channels() {
    static const std::array<formats::CassetteDiscreteChannel, cassette_discrete_count> channels{{
        {0, "EPK"},
        {1, "RB"},
        {2, "SAUT"},
        {3, "TSKBM"},
        {4, "CompressorOn"},
        {5, "FanOn"},
        {6, "SandSystem"},
        {7, "TractionMode"},
        {8, "RegenMode"},
        {9, "EmergencyBrake"},
        {10, "DelayedAction"},
        {11, "Horn"},
        {12, "Doors"},
        {13, "LightsOn"},
        {14, "HeaterOn"},
        {15, "RoofEquipment"},
        {16, "BV"},
        {17, "ControlGenerator"},
        {18, "EPKKey"},
        {19, "Whistle"},
    }};
    return std::vector<formats::CassetteDiscreteChannel>(channels.begin(), channels.end());
}

std::vector<formats::CassetteAction> cassette_actions() {
    std::vector<formats::CassetteAction> actions;
    actions.reserve(cassette_control_count);
    for (const auto& control : cassette_controls()) {
        actions.push_back(control.action);
    }
    return actions;
}

formats::CassetteSession cassette_session_template() {
    formats::CassetteSession session;
    session.analog_channels = cassette_analog_channels();
    session.discrete_channels = cassette_discrete_channels();
    session.actions = cassette_actions();
    session.recorder_version = core::version_text();
    return session;
}

void ButtonPressLogger::reset() noexcept {
    previous_.fill(0);
    pressed_at_.fill(0.0);
    initialized_ = false;
    count_ = 0;
}

void ButtonPressLogger::observe(double t, double coordinate_m, float speed_kmh,
                                const CassetteButtonSnapshot& snapshot,
                                std::vector<formats::CassetteButtonEvent>& out) {
    const auto& controls = cassette_controls();
    for (std::size_t i = 0; i < cassette_control_count; ++i) {
        if (!snapshot.available[i]) {
            continue;
        }
        const std::int32_t value = snapshot.values[i];
        if (value == previous_[i]) {
            continue;
        }
        if (!initialized_ && value == 0) {
            previous_[i] = 0;
            continue;
        }

        formats::CassetteButtonEvent event;
        event.t = t;
        event.coordinate_m = coordinate_m;
        event.speed_kmh = speed_kmh;
        event.action_id = controls[i].action.id;
        event.name = controls[i].action.name;
        event.previous = previous_[i];
        event.next = value;
        event.source = snapshot.source;
        if (controls[i].momentary) {
            if (value != 0) {
                pressed_at_[i] = t;
            } else if (previous_[i] != 0) {
                event.duration_s = static_cast<float>(std::max(0.0, t - pressed_at_[i]));
            }
        } else {
            event.parameter = std::to_string(value);
        }
        out.push_back(std::move(event));
        ++count_;
        previous_[i] = value;
    }
    initialized_ = true;
}

CassetteRecorder::~CassetteRecorder() {
    if (state_.load() != CassetteRecorderState::idle &&
        state_.load() != CassetteRecorderState::completed) {
        abort();
    }
}

bool CassetteRecorder::start(const std::filesystem::path& path, CassetteRecorderConfig config,
                             formats::CassetteSession session, formats::CassetteKey key,
                             std::string& error) {
    if (state_.load() == CassetteRecorderState::recording ||
        state_.load() == CassetteRecorderState::initializing ||
        state_.load() == CassetteRecorderState::flushing ||
        state_.load() == CassetteRecorderState::finalizing) {
        error = "the cassette recorder is already running";
        return false;
    }
    if (!config.enabled) {
        error = "cassette recording is disabled";
        return false;
    }

    if (worker_.joinable()) {
        worker_.join();
    }
    writer_.reset();
    queue_.clear();
    failed_ = false;
    error_.clear();

    if (session.analog_channels.empty()) {
        session.analog_channels = cassette_analog_channels();
    }
    if (session.discrete_channels.empty()) {
        session.discrete_channels = cassette_discrete_channels();
    }
    if (session.actions.empty()) {
        session.actions = cassette_actions();
    }
    if (session.cassette_serial.empty()) {
        session.cassette_serial = formats::make_cassette_serial();
    }
    if (session.record_start_unix_ms == 0) {
        session.record_start_unix_ms = now_ms();
    }
    session.format_version = formats::cassette_format;

    for (std::size_t i = 0; i < cassette_analog_count; ++i) {
        const float requested = config.sample_rates[i];
        if (requested <= 0.0f) {
            continue;
        }
        for (auto& channel : session.analog_channels) {
            if (channel.id == i + 1) {
                channel.sample_rate = requested;
                break;
            }
        }
    }

    analog_rates_.fill(0.0f);
    for (const auto& channel : session.analog_channels) {
        if (channel.id >= 1 && channel.id <= cassette_analog_count) {
            analog_rates_[channel.id - 1] = channel.sample_rate;
        }
    }

    std::error_code directory_error;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), directory_error);
        if (directory_error) {
            error = "could not create the cassette directory: " + directory_error.message();
            return false;
        }
    }
    if (std::filesystem::exists(path)) {
        error = "the cassette file already exists: " + path.string();
        return false;
    }

    config_ = std::move(config);
    writer_ = std::make_unique<formats::CassetteWriter>(path, session, key);
    state_.store(CassetteRecorderState::initializing);
    if (!writer_->open(error)) {
        writer_.reset();
        state_.store(CassetteRecorderState::error);
        error_ = error;
        return false;
    }

    session_ = std::move(session);
    time_s_ = 0.0;
    last_flush_ = 0.0;
    last_path_ = 0.0;
    for (auto& buffer : analog_buffers_) {
        buffer.clear();
    }
    analog_t0_.fill(0.0);
    analog_next_.fill(0.0);
    analog_started_.fill(false);
    discrete_pending_.clear();
    button_pending_.clear();
    path_pending_.clear();
    signal_pending_.clear();
    restriction_pending_.clear();
    station_pending_.clear();
    diagnostic_pending_.clear();
    discrete_mask_ = 0;
    discrete_initialized_ = false;
    button_logger_.reset();
    button_count_.store(0);
    sample_count_.store(0);
    bytes_written_.store(writer_->bytes_written());
    stop_requested_ = false;
    failed_ = false;

    try {
        worker_ = std::thread([this] { run(); });
    } catch (const std::exception& exception) {
        writer_->abort();
        writer_.reset();
        state_.store(CassetteRecorderState::error);
        error_ = std::string("could not start the cassette writer: ") + exception.what();
        error = error_;
        return false;
    }
    state_.store(CassetteRecorderState::recording);
    return true;
}

void CassetteRecorder::advance(double dt, const CassetteSnapshot& snapshot) {
    if (state_.load() != CassetteRecorderState::recording) {
        return;
    }
    if (!(dt > 0.0) || !std::isfinite(dt)) {
        return;
    }
    time_s_ += dt;
    constexpr std::size_t max_samples_per_advance = 10000;

    for (std::size_t i = 0; i < cassette_analog_count; ++i) {
        const float rate = analog_rates_[i];
        if (rate <= 0.0f || !snapshot.analog_available[i]) {
            continue;
        }
        if (!analog_started_[i]) {
            analog_started_[i] = true;
            analog_next_[i] = 0.0;
        }

        const double period = 1.0 / static_cast<double>(rate);
        std::size_t emitted = 0;
        while (analog_next_[i] <= time_s_ + 1e-9 && emitted < max_samples_per_advance) {
            if (analog_buffers_[i].empty()) {
                analog_t0_[i] = analog_next_[i];
            }
            analog_buffers_[i].push_back(snapshot.analog[i]);
            analog_next_[i] += period;
            ++emitted;
        }
        if (emitted == max_samples_per_advance) {
            analog_next_[i] = time_s_ + period;
        }
        if (emitted != 0) {
            sample_count_.fetch_add(emitted, std::memory_order_relaxed);
        }

        const auto max_buffer = static_cast<std::size_t>(
            std::max(1.0, std::round(config_.analog_buffer_seconds * static_cast<double>(rate))));
        if (analog_buffers_[i].size() >= max_buffer) {
            flush_analog(i);
        }
    }

    if (!discrete_initialized_) {
        discrete_pending_.push_back(
            formats::CassetteDiscreteEvent{0.0, mask_words(snapshot.discrete_mask)});
        discrete_mask_ = snapshot.discrete_mask;
        discrete_initialized_ = true;
    } else if (snapshot.discrete_mask != discrete_mask_) {
        discrete_pending_.push_back(
            formats::CassetteDiscreteEvent{time_s_, mask_words(snapshot.discrete_mask)});
        discrete_mask_ = snapshot.discrete_mask;
    }

    const auto speed_index = static_cast<std::size_t>(CassetteAnalog::actual_speed);
    const float speed = snapshot.analog_available[speed_index] ? snapshot.analog[speed_index]
                                                               : 0.0f;
    const std::size_t buttons_before = button_pending_.size();
    button_logger_.observe(time_s_, snapshot.coordinate_m, speed, snapshot.buttons,
                           button_pending_);
    if (button_pending_.size() != buttons_before) {
        button_count_.fetch_add(button_pending_.size() - buttons_before,
                                std::memory_order_relaxed);
    }

    if (snapshot.path_available &&
        (config_.path_interval_s <= 0.0 ||
         time_s_ - last_path_ >= config_.path_interval_s - 1e-9)) {
        path_pending_.push_back(formats::CassettePathRecord{
            time_s_, snapshot.coordinate_m, snapshot.gradient_permille,
            snapshot.curvature_radius_m, snapshot.speed_limit_kmh, snapshot.path_flags});
        last_path_ = time_s_;
    }

    if (config_.flush_interval_s <= 0.0 ||
        time_s_ - last_flush_ >= config_.flush_interval_s - 1e-9) {
        flush_buffers();
    }
}

void CassetteRecorder::observe_path(const formats::CassettePathRecord& record) {
    if (state_.load() == CassetteRecorderState::recording) {
        path_pending_.push_back(record);
    }
}

void CassetteRecorder::observe_signal(const formats::CassetteSignalRecord& record) {
    if (state_.load() == CassetteRecorderState::recording) {
        signal_pending_.push_back(record);
    }
}

void CassetteRecorder::observe_restriction(const formats::CassetteRestriction& record) {
    if (state_.load() == CassetteRecorderState::recording) {
        restriction_pending_.push_back(record);
    }
}

void CassetteRecorder::observe_station(const formats::CassetteStation& record) {
    if (state_.load() == CassetteRecorderState::recording) {
        station_pending_.push_back(record);
    }
}

void CassetteRecorder::observe_diagnostic(const formats::CassetteDiagnostic& record) {
    if (state_.load() == CassetteRecorderState::recording) {
        diagnostic_pending_.push_back(record);
    }
}

bool CassetteRecorder::stop(const formats::CassetteSession& final_session,
                            std::string& error) {
    if (state_.load() == CassetteRecorderState::idle) {
        error = "the cassette recorder is not running";
        return false;
    }
    if (state_.load() == CassetteRecorderState::completed) {
        return true;
    }

    if (worker_.joinable()) {
        flush_buffers();
        {
            std::lock_guard lock(mutex_);
            stop_requested_ = true;
            Task task;
            task.kind = Task::Kind::stop;
            queue_.push_back(std::move(task));
        }
        wake_.notify_all();
        worker_.join();
    }

    if (state_.load() == CassetteRecorderState::error || failed_) {
        if (writer_) {
            writer_->abort();
        }
        error = last_error();
        if (error.empty()) {
            error = "the cassette writer failed";
        }
        return false;
    }
    if (!writer_) {
        error = "the cassette writer is not available";
        return false;
    }

    state_.store(CassetteRecorderState::finalizing);
    formats::CassetteSession final = final_session;
    if (final.cassette_serial.empty()) {
        final.cassette_serial = session_.cassette_serial;
    }
    if (final.record_end_unix_ms == 0) {
        final.record_end_unix_ms = now_ms();
    }
    std::string finish_error;
    if (!writer_->finish(final, finish_error)) {
        set_error(finish_error);
        error = finish_error;
        return false;
    }
    bytes_written_.store(writer_->bytes_written());
    state_.store(CassetteRecorderState::completed);
    return true;
}

void CassetteRecorder::abort() {
    if (state_.load() == CassetteRecorderState::completed) {
        return;
    }
    if (state_.load() == CassetteRecorderState::idle && !writer_) {
        return;
    }

    if (worker_.joinable()) {
        {
            std::lock_guard lock(mutex_);
            stop_requested_ = true;
            Task task;
            task.kind = Task::Kind::stop;
            queue_.push_back(std::move(task));
        }
        wake_.notify_all();
        worker_.join();
    }
    if (writer_) {
        writer_->abort();
        writer_.reset();
    }
    state_.store(CassetteRecorderState::error);
    {
        std::lock_guard lock(mutex_);
        if (error_.empty()) {
            error_ = "recording aborted";
        }
    }
}

std::string CassetteRecorder::last_error() const {
    std::lock_guard lock(mutex_);
    return error_;
}

void CassetteRecorder::set_error(std::string error) {
    {
        std::lock_guard lock(mutex_);
        if (error_.empty()) {
            error_ = std::move(error);
        }
        failed_ = true;
    }
    state_.store(CassetteRecorderState::error);
}

bool CassetteRecorder::enqueue(Task&& task, std::string& error) {
    std::lock_guard lock(mutex_);
    if (failed_) {
        error = error_.empty() ? "the cassette recorder has failed" : error_;
        return false;
    }
    constexpr std::size_t max_queue = 1024;
    if (queue_.size() >= max_queue) {
        error = "the cassette writer cannot keep up (queue full)";
        return false;
    }
    queue_.push_back(std::move(task));
    wake_.notify_one();
    return true;
}

std::vector<std::uint32_t> CassetteRecorder::mask_words(std::uint32_t mask) {
    const std::size_t words = (cassette_discrete_count + 31) / 32;
    std::vector<std::uint32_t> result(words, 0);
    if (!result.empty()) {
        result[0] = mask_for(mask);
    }
    return result;
}

void CassetteRecorder::flush_analog(std::size_t channel) {
    if (channel >= cassette_analog_count || analog_buffers_[channel].empty()) {
        return;
    }
    if (analog_rates_[channel] <= 0.0f) {
        analog_buffers_[channel].clear();
        return;
    }
    Task task;
    task.kind = Task::Kind::analog;
    task.analog.channel_id = static_cast<std::uint16_t>(channel + 1);
    task.analog.t0 = analog_t0_[channel];
    task.analog.dt = 1.0 / static_cast<double>(analog_rates_[channel]);
    task.analog.values = std::move(analog_buffers_[channel]);
    analog_buffers_[channel].clear();

    std::string error;
    if (!enqueue(std::move(task), error)) {
        set_error(std::move(error));
    }
}

void CassetteRecorder::flush_buffers() {
    for (std::size_t channel = 0; channel < cassette_analog_count; ++channel) {
        flush_analog(channel);
        if (failed_) {
            return;
        }
    }

    const auto push = [this](Task::Kind kind, auto& values) -> bool {
        if (values.empty()) {
            return true;
        }
        Task task;
        task.kind = kind;
        if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                     std::vector<formats::CassetteDiscreteEvent>>) {
            task.discrete = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassetteButtonEvent>>) {
            task.buttons = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassettePathRecord>>) {
            task.path = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassetteSignalRecord>>) {
            task.signals = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassetteRestriction>>) {
            task.restrictions = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassetteStation>>) {
            task.stations = std::move(values);
        } else if constexpr (std::is_same_v<std::decay_t<decltype(values)>,
                                            std::vector<formats::CassetteDiagnostic>>) {
            task.diagnostics = std::move(values);
        }
        values.clear();
        std::string error;
        if (!enqueue(std::move(task), error)) {
            set_error(std::move(error));
            return false;
        }
        return true;
    };

    if (!push(Task::Kind::discrete, discrete_pending_) ||
        !push(Task::Kind::buttons, button_pending_) ||
        !push(Task::Kind::path, path_pending_) ||
        !push(Task::Kind::signals, signal_pending_) ||
        !push(Task::Kind::restrictions, restriction_pending_) ||
        !push(Task::Kind::stations, station_pending_) ||
        !push(Task::Kind::diagnostics, diagnostic_pending_)) {
        return;
    }

    Task flush;
    flush.kind = Task::Kind::flush;
    std::string error;
    if (!enqueue(std::move(flush), error)) {
        set_error(std::move(error));
        return;
    }
    last_flush_ = time_s_;
}

void CassetteRecorder::run() {
    while (true) {
        Task task;
        {
            std::unique_lock lock(mutex_);
            wake_.wait(lock, [this] { return stop_requested_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stop_requested_) {
                    break;
                }
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
        }

        if (task.kind == Task::Kind::stop) {
            break;
        }
        if (task.kind == Task::Kind::flush) {
            state_.store(CassetteRecorderState::flushing);
            std::string error;
            const bool ok = writer_->flush(error);
            {
                std::lock_guard lock(mutex_);
                if (failed_) {
                    writer_->abort();
                    break;
                }
            }
            if (!ok) {
                set_error(error.empty() ? "could not flush the cassette" : std::move(error));
                writer_->abort();
                break;
            }
            state_.store(CassetteRecorderState::recording);
            bytes_written_.store(writer_->bytes_written());
            continue;
        }

        bool ok = true;
        std::string error;
        switch (task.kind) {
        case Task::Kind::analog: ok = writer_->write_analog(task.analog, error); break;
        case Task::Kind::discrete:
            ok = writer_->write_discrete(task.discrete, error);
            break;
        case Task::Kind::buttons: ok = writer_->write_buttons(task.buttons, error); break;
        case Task::Kind::path: ok = writer_->write_path(task.path, error); break;
        case Task::Kind::signals: ok = writer_->write_signals(task.signals, error); break;
        case Task::Kind::restrictions:
            ok = writer_->write_restrictions(task.restrictions, error);
            break;
        case Task::Kind::stations: ok = writer_->write_stations(task.stations, error); break;
        case Task::Kind::diagnostics:
            ok = writer_->write_diagnostics(task.diagnostics, error);
            break;
        case Task::Kind::flush:
        case Task::Kind::stop:
            break;
        }

        if (!ok) {
            set_error(error.empty() ? "could not write a cassette block" : std::move(error));
            writer_->abort();
            break;
        }
        bytes_written_.store(writer_->bytes_written());
        if (bytes_written_.load() > config_.max_file_bytes) {
            set_error("the cassette file size limit was reached");
            writer_->abort();
            break;
        }
    }
}

} // namespace openrts::simulation
