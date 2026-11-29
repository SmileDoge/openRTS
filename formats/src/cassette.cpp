#include <openrts/formats/cassette.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <utility>

#include <zlib.h>

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace openrts::formats {
namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint8_t cassette_block_plaintext = 1;

void put_u8(Bytes& out, std::uint8_t value) {
    out.push_back(value);
}

void put_u16(Bytes& out, std::uint16_t value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}

void put_u32(Bytes& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }
}

void put_u64(Bytes& out, std::uint64_t value) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
    }
}

void put_i64(Bytes& out, std::int64_t value) {
    put_u64(out, std::bit_cast<std::uint64_t>(value));
}

void put_f32(Bytes& out, float value) {
    put_u32(out, std::bit_cast<std::uint32_t>(value));
}

void put_f64(Bytes& out, double value) {
    put_u64(out, std::bit_cast<std::uint64_t>(value));
}

void put_str(Bytes& out, std::string_view text) {
    const auto size = static_cast<std::uint16_t>(
        std::min<std::size_t>(text.size(), std::numeric_limits<std::uint16_t>::max()));
    put_u16(out, size);
    out.insert(out.end(), text.begin(), text.begin() + size);
}

void put_varint(Bytes& out, std::uint64_t value) {
    while (value >= 0x80) {
        out.push_back(static_cast<std::uint8_t>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<std::uint8_t>(value));
}

void put_svarint(Bytes& out, std::int64_t value) {
    const std::uint64_t zigzag =
        (static_cast<std::uint64_t>(value) << 1) ^ static_cast<std::uint64_t>(value >> 63);
    put_varint(out, zigzag);
}

std::uint32_t crc32_bytes(std::span<const std::uint8_t> bytes,
                          std::uint32_t seed = 0) noexcept {
    uLong crc = seed;
    std::size_t offset = 0;
    while (offset < bytes.size()) {
        const std::size_t chunk =
            std::min<std::size_t>(bytes.size() - offset, std::size_t{1} << 30);
        crc = ::crc32(crc, bytes.data() + offset, static_cast<uInt>(chunk));
        offset += chunk;
    }
    return static_cast<std::uint32_t>(crc);
}

std::string block_name(std::uint32_t id) {
    switch (id) {
    case cassette_block_bootstrap: return "bootstrap";
    case cassette_block_session: return "session";
    case cassette_block_session_end: return "session end";
    case cassette_block_analog: return "analog";
    case cassette_block_discrete: return "discrete";
    case cassette_block_button: return "button log";
    case cassette_block_path: return "path";
    case cassette_block_integrity: return "integrity";
    case cassette_block_signals: return "signals";
    case cassette_block_diagnostics: return "diagnostics";
    case cassette_block_restrictions: return "restrictions";
    case cassette_block_stations: return "stations";
    default: return "block " + std::to_string(id);
    }
}

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> data) : data_(data) {}

    [[nodiscard]] bool ok() const noexcept { return ok_; }
    [[nodiscard]] bool done() const noexcept { return pos_ >= data_.size(); }
    [[nodiscard]] std::size_t remaining() const noexcept { return data_.size() - pos_; }
    [[nodiscard]] std::size_t position() const noexcept { return pos_; }

    [[nodiscard]] bool need(std::size_t count) noexcept {
        if (count > data_.size() - pos_) {
            ok_ = false;
            return false;
        }
        return true;
    }

    [[nodiscard]] std::uint8_t u8() noexcept {
        if (!need(1)) {
            return 0;
        }
        return data_[pos_++];
    }

    [[nodiscard]] std::uint16_t u16() noexcept {
        if (!need(2)) {
            return 0;
        }
        const auto value = static_cast<std::uint16_t>(data_[pos_]) |
                           static_cast<std::uint16_t>(data_[pos_ + 1] << 8);
        pos_ += 2;
        return value;
    }

    [[nodiscard]] std::uint32_t u32() noexcept {
        if (!need(4)) {
            return 0;
        }
        std::uint32_t value = 0;
        for (int i = 0; i < 4; ++i) {
            value |= static_cast<std::uint32_t>(data_[pos_ + static_cast<std::size_t>(i)])
                     << (i * 8);
        }
        pos_ += 4;
        return value;
    }

    [[nodiscard]] std::uint64_t u64() noexcept {
        if (!need(8)) {
            return 0;
        }
        std::uint64_t value = 0;
        for (int i = 0; i < 8; ++i) {
            value |= static_cast<std::uint64_t>(data_[pos_ + static_cast<std::size_t>(i)])
                     << (i * 8);
        }
        pos_ += 8;
        return value;
    }

    [[nodiscard]] std::int64_t i64() noexcept {
        return std::bit_cast<std::int64_t>(u64());
    }

    [[nodiscard]] float f32() noexcept {
        return std::bit_cast<float>(u32());
    }

    [[nodiscard]] double f64() noexcept {
        return std::bit_cast<double>(u64());
    }

    [[nodiscard]] std::string str() noexcept {
        const std::uint16_t size = u16();
        if (!ok_ || !need(size)) {
            return {};
        }
        std::string text(reinterpret_cast<const char*>(data_.data() + pos_), size);
        pos_ += size;
        return text;
    }

    [[nodiscard]] std::span<const std::uint8_t> bytes(std::size_t count) noexcept {
        if (!need(count)) {
            return {};
        }
        const auto result = data_.subspan(pos_, count);
        pos_ += count;
        return result;
    }

    [[nodiscard]] std::uint64_t varint() noexcept {
        std::uint64_t value = 0;
        int shift = 0;
        for (int i = 0; i < 10; ++i) {
            const std::uint8_t byte = u8();
            if (!ok_) {
                return 0;
            }
            if (shift == 63 && (byte & 0x7e) != 0) {
                ok_ = false;
                return 0;
            }
            value |= static_cast<std::uint64_t>(byte & 0x7f) << shift;
            if ((byte & 0x80) == 0) {
                return value;
            }
            shift += 7;
            if (shift >= 64) {
                ok_ = false;
                return 0;
            }
        }
        ok_ = false;
        return 0;
    }

    [[nodiscard]] std::int64_t svarint() noexcept {
        const std::uint64_t zigzag = varint();
        return std::bit_cast<std::int64_t>((zigzag >> 1) ^ (~(zigzag & 1) + 1));
    }

    void skip(std::size_t count) noexcept {
        if (need(count)) {
            pos_ += count;
        }
    }

private:
    std::span<const std::uint8_t> data_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

struct BlockView {
    std::uint32_t id = 0;
    std::uint32_t flags = 0;
    std::uint32_t length = 0;
    std::size_t start = 0;
    std::size_t crc_offset = 0;
    std::span<const std::uint8_t> cipher;
    std::uint32_t stored_crc = 0;
    bool plaintext = false;
};

[[nodiscard]] bool read_block(Reader& reader, std::uint16_t version, BlockView& block) {
    block.start = reader.position();
    block.id = reader.u32();
    if (version >= cassette_format) {
        block.flags = reader.u32();
    } else {
        block.flags = cassette_block_plaintext;
    }
    block.length = reader.u32();
    if (!reader.ok() || reader.remaining() < 4) {
        return false;
    }
    if (block.length > reader.remaining() - 4) {
        return false;
    }
    block.cipher = reader.bytes(block.length);
    if (!reader.ok()) {
        return false;
    }
    block.stored_crc = reader.u32();
    if (!reader.ok()) {
        return false;
    }
    block.crc_offset = reader.position() - 4;
    block.plaintext = version >= cassette_format
                          ? (block.flags & cassette_block_plaintext) != 0
                          : block.id == cassette_block_bootstrap;
    return true;
}

[[nodiscard]] bool block_crc_ok(const BlockView& block, std::span<const std::uint8_t> data) {
    return crc32_bytes(data.subspan(block.start, block.crc_offset - block.start)) ==
           block.stored_crc;
}

[[nodiscard]] std::array<std::uint8_t, 32> derive_session_key(
    std::span<const std::uint8_t> master_key, std::string_view serial) noexcept {
    core::Sha256 hash;
    hash.update(master_key);
    hash.update(serial);
    return hash.finish();
}

[[nodiscard]] std::array<std::uint8_t, cassette_iv_size> derive_iv(
    std::string_view serial, std::uint64_t block_offset) noexcept {
    std::array<std::uint8_t, 8> offset_bytes{};
    for (int i = 0; i < 8; ++i) {
        offset_bytes[static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>(block_offset >> (i * 8));
    }

    core::Sha256 hash;
    hash.update(serial);
    hash.update(offset_bytes);
    const auto digest = hash.finish();
    std::array<std::uint8_t, cassette_iv_size> iv{};
    std::copy_n(digest.begin(), iv.size(), iv.begin());
    return iv;
}

[[nodiscard]] const CassetteAnalogChannel* find_analog(const CassetteSession& session,
                                                       std::uint16_t id) noexcept {
    for (const auto& channel : session.analog_channels) {
        if (channel.id == id) {
            return &channel;
        }
    }
    return nullptr;
}

[[nodiscard]] const CassetteAction* find_action(const CassetteSession& session,
                                                std::uint16_t id) noexcept {
    for (const auto& action : session.actions) {
        if (action.id == id) {
            return &action;
        }
    }
    return nullptr;
}

bool add_overflow(std::int64_t left, std::int64_t right, std::int64_t& result) noexcept {
    if ((right > 0 && left > std::numeric_limits<std::int64_t>::max() - right) ||
        (right < 0 && left < std::numeric_limits<std::int64_t>::min() - right)) {
        return true;
    }
    result = left + right;
    return false;
}

[[nodiscard]] std::int64_t quantize(double value, double quantum) noexcept {
    if (!std::isfinite(value) || !std::isfinite(quantum) || quantum <= 0.0) {
        return 0;
    }
    const double scaled = std::clamp(value / quantum, -4.0e18, 4.0e18);
    return static_cast<std::int64_t>(std::llround(scaled));
}

bool parse_session_v2(Reader& reader, CassetteSession& session) {
    session.cassette_serial = reader.str();
    session.locomotive_series = reader.str();
    session.locomotive_number = reader.str();
    session.locomotive_section = reader.str();
    session.depot_number = reader.str();
    session.driver_tab = reader.str();
    session.driver_name = reader.str();
    session.assistant_tab = reader.str();
    session.assistant_name = reader.str();
    session.train_number = reader.str();
    session.route_start = reader.str();
    session.route_end = reader.str();
    session.route_name = reader.str();
    session.category = reader.str();
    session.train_mass_t = reader.f64();
    session.car_count = reader.u32();
    session.axle_count = reader.u32();
    session.conventional_wagons = reader.f64();
    session.record_start_unix_ms = reader.i64();
    session.record_end_unix_ms = reader.i64();
    session.total_distance_m = reader.f64();
    session.total_duration_s = reader.f64();
    session.max_speed_kmh = reader.f64();
    session.tskbm_present = reader.u8() != 0;
    session.saut_present = reader.u8() != 0;

    const std::uint16_t analog_count = reader.u16();
    for (std::uint16_t i = 0; i < analog_count && reader.ok(); ++i) {
        CassetteAnalogChannel channel;
        channel.id = reader.u16();
        channel.name = reader.str();
        channel.unit = reader.str();
        channel.minimum = reader.f32();
        channel.maximum = reader.f32();
        channel.sample_rate = reader.f32();
        channel.quantum = reader.f32();
        session.analog_channels.push_back(std::move(channel));
    }

    const std::uint16_t discrete_count = reader.u16();
    for (std::uint16_t i = 0; i < discrete_count && reader.ok(); ++i) {
        CassetteDiscreteChannel channel;
        channel.id = reader.u16();
        channel.name = reader.str();
        session.discrete_channels.push_back(std::move(channel));
    }

    const std::uint16_t action_count = reader.u16();
    for (std::uint16_t i = 0; i < action_count && reader.ok(); ++i) {
        CassetteAction action;
        action.id = reader.u16();
        action.name = reader.str();
        action.parameter_kind = reader.str();
        session.actions.push_back(std::move(action));
    }

    session.recorder_version = reader.str();
    session.format_version = cassette_format;
    return reader.ok();
}

bool parse_session_v1(Reader& reader, CassetteSession& session) {
    session.cassette_serial = reader.str();
    session.locomotive_series = reader.str();
    session.record_start_text = reader.str();
    session.train_mass_t = reader.f64();
    session.axle_count = static_cast<std::uint32_t>(std::llround(reader.f64()));

    const std::uint16_t analog_count = reader.u16();
    for (std::uint16_t i = 0; i < analog_count && reader.ok(); ++i) {
        CassetteAnalogChannel channel;
        channel.id = reader.u16();
        channel.name = reader.str();
        channel.unit = reader.str();
        channel.minimum = reader.f32();
        channel.maximum = reader.f32();
        channel.sample_rate = reader.f32();
        channel.quantum = 0.01f;
        session.analog_channels.push_back(std::move(channel));
    }

    const std::uint16_t discrete_count = reader.u16();
    for (std::uint16_t i = 0; i < discrete_count && reader.ok(); ++i) {
        CassetteDiscreteChannel channel;
        channel.id = i;
        channel.name = reader.str();
        session.discrete_channels.push_back(std::move(channel));
    }

    session.train_number = reader.str();
    session.driver_tab = reader.str();
    session.category = reader.str();
    session.locomotive_number = reader.str();
    session.conventional_wagons = reader.f64();
    session.format_version = cassette_format_v1;
    return reader.ok();
}

bool parse_analog_v2(Reader& reader, const CassetteSession& session,
                     CassetteFile& file) {
    const std::uint16_t channel_id = reader.u16();
    CassetteAnalogChunk chunk;
    chunk.channel_id = channel_id;
    chunk.t0 = reader.f64();
    chunk.dt = reader.f64();
    const std::uint32_t count = reader.u32();
    const std::uint8_t codec = reader.u8();
    if (!reader.ok() || codec != 0) {
        return false;
    }

    const auto* channel = find_analog(session, channel_id);
    if (channel == nullptr || count > reader.remaining()) {
        return false;
    }
    const double quantum = channel->quantum > 0.0f ? channel->quantum : 0.01;
    chunk.values.reserve(count);

    std::int64_t accumulated = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::int64_t delta = reader.svarint();
        if (!reader.ok() || add_overflow(accumulated, delta, accumulated)) {
            return false;
        }
        chunk.values.push_back(static_cast<float>(static_cast<double>(accumulated) * quantum));
    }
    file.analog_chunks.push_back(std::move(chunk));
    return true;
}

bool parse_analog_v1(Reader& reader, const CassetteSession& session,
                     CassetteFile& file) {
    const std::uint16_t channel_id = reader.u16();
    CassetteAnalogChunk chunk;
    chunk.channel_id = channel_id;
    chunk.t0 = reader.f32();
    const std::uint32_t count = reader.u32();
    if (!reader.ok()) {
        return false;
    }

    const auto* channel = find_analog(session, channel_id);
    if (channel == nullptr || count > reader.remaining()) {
        return false;
    }
    chunk.dt = channel->sample_rate > 0.0f ? 1.0 / channel->sample_rate : 1.0;
    chunk.values.reserve(count);

    std::int64_t accumulated = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::int64_t delta = reader.svarint();
        if (!reader.ok() || add_overflow(accumulated, delta, accumulated)) {
            return false;
        }
        chunk.values.push_back(static_cast<float>(static_cast<double>(accumulated) * 0.01));
    }
    file.analog_chunks.push_back(std::move(chunk));
    return true;
}

bool parse_discrete_v2(Reader& reader, const CassetteSession& session,
                       CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    const std::size_t words = (session.discrete_channels.size() + 31) / 32;
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteDiscreteEvent event;
        event.t = reader.f64();
        event.mask.resize(words);
        for (std::size_t word = 0; word < words && reader.ok(); ++word) {
            event.mask[word] = reader.u32();
        }
        if (!reader.ok()) {
            return false;
        }
        file.discrete_events.push_back(std::move(event));
    }
    return true;
}

bool parse_discrete_v1(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteDiscreteEvent event;
        event.t = reader.f32();
        event.mask.push_back(reader.u32());
        if (!reader.ok()) {
            return false;
        }
        file.discrete_events.push_back(std::move(event));
    }
    return true;
}

bool parse_buttons_v2(Reader& reader, const CassetteSession& session,
                      CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteButtonEvent event;
        event.t = reader.f64();
        event.coordinate_m = reader.f64();
        event.speed_kmh = reader.f32();
        event.action_id = reader.u16();
        event.previous = std::bit_cast<std::int32_t>(reader.u32());
        event.next = std::bit_cast<std::int32_t>(reader.u32());
        event.duration_s = reader.f32();
        event.source = reader.u8();
        event.parameter = reader.str();
        if (!reader.ok()) {
            return false;
        }
        if (const auto* action = find_action(session, event.action_id)) {
            event.name = action->name;
        }
        file.buttons.push_back(std::move(event));
    }
    return true;
}

bool parse_buttons_v1(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteButtonEvent event;
        event.t = reader.f64();
        event.coordinate_m = reader.f64();
        event.speed_kmh = reader.f32();
        event.action_id = reader.u16();
        event.name = reader.str();
        event.parameter = reader.str();
        event.previous = reader.u8();
        event.next = reader.u8();
        event.duration_s = reader.f32();
        event.source = 0;
        if (!reader.ok()) {
            return false;
        }
        file.buttons.push_back(std::move(event));
    }
    return true;
}

bool parse_path_v2(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassettePathRecord record;
        record.t = reader.f64();
        record.coordinate_m = reader.f64();
        record.gradient_permille = reader.f32();
        record.curvature_radius_m = reader.f32();
        record.speed_limit_kmh = reader.f32();
        record.flags = reader.u8();
        if (!reader.ok()) {
            return false;
        }
        file.path.push_back(record);
    }
    return true;
}

bool parse_path_v1(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassettePathRecord record;
        record.t = reader.f64();
        record.coordinate_m = reader.f64();
        record.gradient_permille = reader.f32();
        record.curvature_radius_m = reader.f32();
        record.speed_limit_kmh = reader.f32();
        if (!reader.ok()) {
            return false;
        }
        file.path.push_back(record);
    }
    return true;
}

bool parse_signals_v2(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteSignalRecord record;
        record.t = reader.f64();
        record.coordinate_m = reader.f64();
        record.aspect = reader.u8();
        record.frequency_hz = reader.u16();
        record.distance_m = reader.f32();
        record.permitted_kmh = reader.f32();
        record.warning_number = reader.u32();
        record.kind = reader.u8();
        if (!reader.ok()) {
            return false;
        }
        file.signals.push_back(record);
    }
    return true;
}

bool parse_signals_v1(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteSignalRecord record;
        record.t = reader.f32();
        record.coordinate_m = reader.f64();
        record.aspect = reader.u8();
        record.frequency_hz = 0;
        record.distance_m = static_cast<float>(reader.u32());
        record.permitted_kmh = 0.0f;
        record.warning_number = 0;
        record.kind = reader.u8();
        if (!reader.ok()) {
            return false;
        }
        file.signals.push_back(record);
    }
    return true;
}

bool parse_restrictions(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteRestriction record;
        record.start_m = reader.f64();
        record.end_m = reader.f64();
        record.speed_kmh = reader.f32();
        record.number = reader.str();
        record.kind = reader.u8();
        if (!reader.ok()) {
            return false;
        }
        file.restrictions.push_back(std::move(record));
    }
    return true;
}

bool parse_stations(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteStation record;
        record.coordinate_m = reader.f64();
        record.name = reader.str();
        record.stop = reader.u8() != 0;
        if (!reader.ok()) {
            return false;
        }
        file.stations.push_back(std::move(record));
    }
    return true;
}

bool parse_diagnostics(Reader& reader, CassetteFile& file) {
    const std::uint32_t count = reader.u32();
    if (!reader.ok() || count > reader.remaining()) {
        return false;
    }
    for (std::uint32_t i = 0; i < count; ++i) {
        CassetteDiagnostic record;
        record.t = reader.f64();
        record.coordinate_m = reader.f64();
        record.code = reader.u32();
        record.device = reader.str();
        record.text = reader.str();
        if (!reader.ok()) {
            return false;
        }
        file.diagnostics.push_back(std::move(record));
    }
    return true;
}

void add_issue(CassetteIntegrity& integrity, std::string block, std::string message,
               std::uint32_t expected = 0, std::uint32_t actual = 0) {
    integrity.issues.push_back(
        CassetteIntegrityIssue{std::move(block), std::move(message), expected, actual});
}

[[nodiscard]] std::FILE* open_binary_file(const std::filesystem::path& path) {
#if defined(_WIN32)
    return _wfopen(path.c_str(), L"wb");
#else
    return std::fopen(path.string().c_str(), "wb");
#endif
}

} // namespace

std::optional<CassetteKey> cassette_key_from_hex(std::string_view hex, std::uint8_t id) {
    if (hex.size() >= 2 && hex[0] == '0' && (hex[1] == 'x' || hex[1] == 'X')) {
        hex.remove_prefix(2);
    }
    if (hex.size() != cassette_key_size * 2) {
        return std::nullopt;
    }

    const auto nibble = [](char value) -> int {
        if (value >= '0' && value <= '9') {
            return value - '0';
        }
        if (value >= 'a' && value <= 'f') {
            return value - 'a' + 10;
        }
        if (value >= 'A' && value <= 'F') {
            return value - 'A' + 10;
        }
        return -1;
    };

    CassetteKey key;
    key.id = id;
    for (std::size_t i = 0; i < cassette_key_size; ++i) {
        const int high = nibble(hex[i * 2]);
        const int low = nibble(hex[i * 2 + 1]);
        if (high < 0 || low < 0) {
            return std::nullopt;
        }
        key.bytes[i] = static_cast<std::uint8_t>((high << 4) | low);
    }
    return key;
}

std::string make_cassette_serial() {
    std::array<std::uint8_t, 16> bytes{};
    if (!core::random_bytes(bytes)) {
        return {};
    }
    bytes[6] = static_cast<std::uint8_t>((bytes[6] & 0x0f) | 0x40);
    bytes[8] = static_cast<std::uint8_t>((bytes[8] & 0x3f) | 0x80);

    constexpr char hex[] = "0123456789abcdef";
    std::string serial;
    serial.reserve(36);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) {
            serial.push_back('-');
        }
        serial.push_back(hex[bytes[i] >> 4]);
        serial.push_back(hex[bytes[i] & 0x0f]);
    }
    return serial;
}

std::string cassette_file_name(std::string_view date, std::string_view series,
                               std::string_view number) {
    const auto clean = [](std::string_view text) {
        std::string result;
        result.reserve(text.size());
        for (const char raw : text) {
            const auto byte = static_cast<unsigned char>(raw);
            const bool forbidden = byte < 0x20 || raw == '<' || raw == '>' || raw == ':' ||
                                   raw == '"' || raw == '/' || raw == '\\' || raw == '|' ||
                                   raw == '?' || raw == '*';
            result.push_back(forbidden ? '_' : raw);
        }
        return result;
    };

    std::string result = clean(date);
    if (result.empty()) {
        result = "0000-00-00";
    }
    result.push_back('_');

    std::string locomotive = clean(series);
    const std::string number_text = clean(number);
    if (!number_text.empty()) {
        if (!locomotive.empty() && locomotive.back() != '-' && number_text.front() != '-') {
            locomotive.push_back('-');
        }
        locomotive += number_text;
    }
    if (locomotive.empty()) {
        locomotive = "unknown";
    }
    result += locomotive;
    result += ".kr";
    return result;
}

CassetteWriter::CassetteWriter(std::filesystem::path path, CassetteSession session,
                               CassetteKey key, bool encrypt)
    : path_(std::move(path)), session_(std::move(session)), key_(key), encrypt_(encrypt) {}

CassetteWriter::~CassetteWriter() {
    if (!finished_) {
        abort();
    }
}

bool CassetteKey::empty() const noexcept {
    return std::all_of(bytes.begin(), bytes.end(),
                       [](std::uint8_t byte) { return byte == 0; });
}

bool CassetteWriter::open(std::string& error) {
    if (file_ != nullptr) {
        error = "the cassette file is already open";
        return false;
    }
    if (encrypt_ && key_.empty()) {
        error = "no cassette key is configured; refusing to write an unencrypted cassette";
        return false;
    }
    if (session_.cassette_serial.empty()) {
        session_.cassette_serial = make_cassette_serial();
    }
    if (session_.cassette_serial.empty()) {
        error = "could not generate a cassette serial number";
        return false;
    }
    if (session_.analog_channels.size() > std::numeric_limits<std::uint16_t>::max() ||
        session_.discrete_channels.size() > std::numeric_limits<std::uint16_t>::max() ||
        session_.actions.size() > std::numeric_limits<std::uint16_t>::max()) {
        error = "too many channels or actions for the cassette format";
        return false;
    }

    serial_ = session_.cassette_serial;
    session_key_ = encrypt_ ? derive_session_key(key_.bytes, serial_)
                            : std::array<std::uint8_t, 32>{};

    file_ = open_binary_file(path_);
    if (file_ == nullptr) {
        error = "could not create " + path_.string();
        return false;
    }
    offset_ = 0;
    file_crc_ = 0;
    master_hash_ = core::Sha256{};
    finished_ = false;

    Bytes header;
    header.insert(header.end(), cassette_magic.begin(), cassette_magic.end());
    put_u16(header, cassette_format);
    put_u8(header, encrypt_ ? 1 : 0);
    put_u8(header, encrypt_ ? key_.id : 0);
    put_u32(header, crc32_bytes(header));
    if (!write_raw(header, error)) {
        close_file();
        return false;
    }

    Bytes bootstrap;
    put_str(bootstrap, serial_);
    if (!write_block(cassette_block_bootstrap, true, bootstrap, error)) {
        close_file();
        return false;
    }

    const Bytes payload = session_payload();
    if (!write_block(cassette_block_session, false, payload, error)) {
        close_file();
        return false;
    }

    return flush_file(error);
}

const CassetteAnalogChannel* CassetteWriter::analog_channel(std::uint16_t id) const noexcept {
    return find_analog(session_, id);
}

const CassetteAction* CassetteWriter::action(std::uint16_t id) const noexcept {
    return find_action(session_, id);
}

std::array<std::uint8_t, cassette_iv_size> CassetteWriter::block_iv() const noexcept {
    return derive_iv(serial_, offset_);
}

std::array<std::uint8_t, 32> CassetteWriter::session_key() const noexcept {
    return session_key_;
}

std::vector<std::uint8_t> CassetteWriter::session_payload() const {
    Bytes payload;
    put_str(payload, session_.cassette_serial);
    put_str(payload, session_.locomotive_series);
    put_str(payload, session_.locomotive_number);
    put_str(payload, session_.locomotive_section);
    put_str(payload, session_.depot_number);
    put_str(payload, session_.driver_tab);
    put_str(payload, session_.driver_name);
    put_str(payload, session_.assistant_tab);
    put_str(payload, session_.assistant_name);
    put_str(payload, session_.train_number);
    put_str(payload, session_.route_start);
    put_str(payload, session_.route_end);
    put_str(payload, session_.route_name);
    put_str(payload, session_.category);
    put_f64(payload, session_.train_mass_t);
    put_u32(payload, session_.car_count);
    put_u32(payload, session_.axle_count);
    put_f64(payload, session_.conventional_wagons);
    put_i64(payload, session_.record_start_unix_ms);
    put_i64(payload, session_.record_end_unix_ms);
    put_f64(payload, session_.total_distance_m);
    put_f64(payload, session_.total_duration_s);
    put_f64(payload, session_.max_speed_kmh);
    put_u8(payload, session_.tskbm_present ? 1 : 0);
    put_u8(payload, session_.saut_present ? 1 : 0);

    put_u16(payload, static_cast<std::uint16_t>(session_.analog_channels.size()));
    for (const auto& channel : session_.analog_channels) {
        put_u16(payload, channel.id);
        put_str(payload, channel.name);
        put_str(payload, channel.unit);
        put_f32(payload, channel.minimum);
        put_f32(payload, channel.maximum);
        put_f32(payload, channel.sample_rate);
        put_f32(payload, channel.quantum);
    }

    put_u16(payload, static_cast<std::uint16_t>(session_.discrete_channels.size()));
    for (const auto& channel : session_.discrete_channels) {
        put_u16(payload, channel.id);
        put_str(payload, channel.name);
    }

    put_u16(payload, static_cast<std::uint16_t>(session_.actions.size()));
    for (const auto& action_entry : session_.actions) {
        put_u16(payload, action_entry.id);
        put_str(payload, action_entry.name);
        put_str(payload, action_entry.parameter_kind);
    }

    put_str(payload, session_.recorder_version);
    return payload;
}

bool CassetteWriter::write_raw(std::span<const std::uint8_t> bytes, std::string& error) {
    if (file_ == nullptr) {
        error = "the cassette file is not open";
        return false;
    }
    if (!bytes.empty() &&
        std::fwrite(bytes.data(), 1, bytes.size(), file_) != bytes.size()) {
        error = "could not write to " + path_.string();
        return false;
    }
    offset_ += bytes.size();
    file_crc_ = crc32_bytes(bytes, file_crc_);
    master_hash_.update(bytes);
    return true;
}

bool CassetteWriter::write_block(std::uint32_t id, bool plaintext,
                                 std::span<const std::uint8_t> payload, std::string& error) {
    if (file_ == nullptr) {
        error = "the cassette file is not open";
        return false;
    }

    const bool stored_plaintext = plaintext || !encrypt_;
    Bytes stored;
    if (stored_plaintext) {
        stored.assign(payload.begin(), payload.end());
    } else {
        const auto encrypted = core::aes256_cbc_encrypt(session_key_, block_iv(), payload);
        if (!encrypted.has_value()) {
            error = "could not encrypt a cassette block";
            return false;
        }
        stored = *encrypted;
    }

    Bytes block;
    put_u32(block, id);
    put_u32(block, stored_plaintext ? cassette_block_plaintext : 0u);
    put_u32(block, static_cast<std::uint32_t>(stored.size()));
    block.insert(block.end(), stored.begin(), stored.end());
    put_u32(block, crc32_bytes(block));
    return write_raw(block, error);
}

bool CassetteWriter::write_payload(std::uint32_t id, const std::vector<std::uint8_t>& payload,
                                   std::string& error) {
    return write_block(id, false, payload, error);
}

bool CassetteWriter::write_analog(const CassetteAnalogChunk& chunk, std::string& error) {
    const auto* channel = analog_channel(chunk.channel_id);
    if (channel == nullptr) {
        error = "analog channel " + std::to_string(chunk.channel_id) + " is not in the session";
        return false;
    }
    if (chunk.values.empty()) {
        return true;
    }
    if (chunk.values.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "an analog chunk is too large";
        return false;
    }

    const double quantum = channel->quantum > 0.0f ? channel->quantum : 0.01;
    const double dt = chunk.dt > 0.0
                          ? chunk.dt
                          : (channel->sample_rate > 0.0f ? 1.0 / channel->sample_rate : 1.0);

    Bytes payload;
    put_u16(payload, chunk.channel_id);
    put_f64(payload, chunk.t0);
    put_f64(payload, dt);
    put_u32(payload, static_cast<std::uint32_t>(chunk.values.size()));
    put_u8(payload, 0);

    std::int64_t previous = 0;
    for (const float value : chunk.values) {
        const std::int64_t current = quantize(value, quantum);
        put_svarint(payload, current - previous);
        previous = current;
    }
    return write_payload(cassette_block_analog, payload, error);
}

bool CassetteWriter::write_discrete(const CassetteDiscreteEvent& event, std::string& error) {
    return write_discrete(std::span<const CassetteDiscreteEvent>(&event, 1), error);
}

bool CassetteWriter::write_discrete(std::span<const CassetteDiscreteEvent> events,
                                    std::string& error) {
    if (events.empty()) {
        return true;
    }
    if (events.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a discrete chunk is too large";
        return false;
    }

    const std::size_t words = (session_.discrete_channels.size() + 31) / 32;
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(events.size()));
    for (const auto& event : events) {
        put_f64(payload, event.t);
        if (event.mask.size() > words) {
            error = "a discrete event has more mask words than the session's channels";
            return false;
        }
        for (std::size_t word = 0; word < words; ++word) {
            put_u32(payload, word < event.mask.size() ? event.mask[word] : 0u);
        }
    }
    return write_payload(cassette_block_discrete, payload, error);
}

bool CassetteWriter::write_buttons(std::span<const CassetteButtonEvent> events,
                                   std::string& error) {
    if (events.empty()) {
        return true;
    }
    if (events.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a button-log chunk is too large";
        return false;
    }
    for (const auto& event : events) {
        if (action(event.action_id) == nullptr) {
            error = "button action " + std::to_string(event.action_id) +
                    " is not in the session";
            return false;
        }
    }

    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(events.size()));
    for (const auto& event : events) {
        put_f64(payload, event.t);
        put_f64(payload, event.coordinate_m);
        put_f32(payload, event.speed_kmh);
        put_u16(payload, event.action_id);
        put_u32(payload, static_cast<std::uint32_t>(event.previous));
        put_u32(payload, static_cast<std::uint32_t>(event.next));
        put_f32(payload, event.duration_s);
        put_u8(payload, event.source);
        put_str(payload, event.parameter);
    }
    return write_payload(cassette_block_button, payload, error);
}

bool CassetteWriter::write_path(std::span<const CassettePathRecord> records,
                                std::string& error) {
    if (records.empty()) {
        return true;
    }
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a path chunk is too large";
        return false;
    }
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) {
        put_f64(payload, record.t);
        put_f64(payload, record.coordinate_m);
        put_f32(payload, record.gradient_permille);
        put_f32(payload, record.curvature_radius_m);
        put_f32(payload, record.speed_limit_kmh);
        put_u8(payload, record.flags);
    }
    return write_payload(cassette_block_path, payload, error);
}

bool CassetteWriter::write_signals(std::span<const CassetteSignalRecord> records,
                                   std::string& error) {
    if (records.empty()) {
        return true;
    }
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a signal chunk is too large";
        return false;
    }
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) {
        put_f64(payload, record.t);
        put_f64(payload, record.coordinate_m);
        put_u8(payload, record.aspect);
        put_u16(payload, record.frequency_hz);
        put_f32(payload, record.distance_m);
        put_f32(payload, record.permitted_kmh);
        put_u32(payload, record.warning_number);
        put_u8(payload, record.kind);
    }
    return write_payload(cassette_block_signals, payload, error);
}

bool CassetteWriter::write_restrictions(std::span<const CassetteRestriction> records,
                                        std::string& error) {
    if (records.empty()) {
        return true;
    }
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a restriction chunk is too large";
        return false;
    }
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) {
        put_f64(payload, record.start_m);
        put_f64(payload, record.end_m);
        put_f32(payload, record.speed_kmh);
        put_str(payload, record.number);
        put_u8(payload, record.kind);
    }
    return write_payload(cassette_block_restrictions, payload, error);
}

bool CassetteWriter::write_stations(std::span<const CassetteStation> records,
                                    std::string& error) {
    if (records.empty()) {
        return true;
    }
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a station chunk is too large";
        return false;
    }
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) {
        put_f64(payload, record.coordinate_m);
        put_str(payload, record.name);
        put_u8(payload, record.stop ? 1 : 0);
    }
    return write_payload(cassette_block_stations, payload, error);
}

bool CassetteWriter::write_diagnostics(std::span<const CassetteDiagnostic> records,
                                       std::string& error) {
    if (records.empty()) {
        return true;
    }
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        error = "a diagnostics chunk is too large";
        return false;
    }
    Bytes payload;
    put_u32(payload, static_cast<std::uint32_t>(records.size()));
    for (const auto& record : records) {
        put_f64(payload, record.t);
        put_f64(payload, record.coordinate_m);
        put_u32(payload, record.code);
        put_str(payload, record.device);
        put_str(payload, record.text);
    }
    return write_payload(cassette_block_diagnostics, payload, error);
}

bool CassetteWriter::flush(std::string& error) {
    return flush_file(error);
}

bool CassetteWriter::flush_file(std::string& error) {
    if (file_ == nullptr) {
        error = "the cassette file is not open";
        return false;
    }
    if (std::fflush(file_) != 0) {
        error = "could not flush the cassette file";
        return false;
    }
#if defined(_WIN32)
    if (_commit(_fileno(file_)) != 0) {
        error = "could not commit the cassette file to disk";
        return false;
    }
#else
    if (fsync(fileno(file_)) != 0) {
        error = "could not commit the cassette file to disk";
        return false;
    }
#endif
    return true;
}

bool CassetteWriter::finish(const CassetteSession& final_session, std::string& error) {
    if (file_ == nullptr) {
        error = "the cassette file is not open";
        return false;
    }
    if (finished_) {
        error = "the cassette file is already finished";
        return false;
    }

    Bytes end;
    put_i64(end, final_session.record_end_unix_ms);
    put_f64(end, final_session.total_distance_m);
    put_f64(end, final_session.total_duration_s);
    put_f64(end, final_session.max_speed_kmh);
    put_u8(end, 1);
    if (!write_payload(cassette_block_session_end, end, error)) {
        return false;
    }

    const auto master = master_hash_.finish();
    std::array<std::uint8_t, cassette_key_fingerprint_size> fingerprint{};
    std::array<std::uint8_t, 32> signature{};
    if (encrypt_) {
        const auto key_digest = core::sha256(session_key_);
        std::copy_n(key_digest.begin(), fingerprint.size(), fingerprint.begin());

        Bytes signed_data(master.begin(), master.end());
        constexpr std::string_view signature_context = "RRS-KR-SIG-V2";
        signed_data.insert(signed_data.end(), signature_context.begin(),
                           signature_context.end());
        signature = core::hmac_sha256(session_key_, signed_data);
    }

    Bytes integrity;
    put_u8(integrity, 1);
    put_u8(integrity, 1);
    put_u16(integrity, key_.id);
    integrity.insert(integrity.end(), master.begin(), master.end());
    integrity.insert(integrity.end(), fingerprint.begin(), fingerprint.end());
    integrity.insert(integrity.end(), signature.begin(), signature.end());
    put_u64(integrity, offset_);

    if (!write_payload(cassette_block_integrity, integrity, error)) {
        return false;
    }
    if (!write_raw(cassette_end_marker, error)) {
        return false;
    }

    Bytes footer_crc;
    put_u32(footer_crc, file_crc_);
    if (std::fwrite(footer_crc.data(), 1, footer_crc.size(), file_) != footer_crc.size()) {
        error = "could not write the cassette footer";
        return false;
    }
    offset_ += footer_crc.size();

    if (!flush_file(error)) {
        close_file();
        finished_ = true;
        return false;
    }
    close_file();
    finished_ = true;
    return true;
}

bool CassetteWriter::abort() {
    if (file_ == nullptr) {
        finished_ = true;
        return true;
    }
    std::string ignored;
    flush_file(ignored);
    close_file();
    finished_ = true;
    return true;
}

void CassetteWriter::close_file() noexcept {
    if (file_ != nullptr) {
        std::fclose(file_);
        file_ = nullptr;
    }
}

CassetteReadResult read_cassette(const std::filesystem::path& path,
                                 const CassetteReadOptions& options) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        return CassetteReadResult{std::nullopt, "could not open " + path.string()};
    }
    const std::streamoff size = file.tellg();
    if (size < 0) {
        return CassetteReadResult{std::nullopt, "could not measure " + path.string()};
    }
    file.seekg(0, std::ios::beg);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (size > 0 && !file.read(bytes.data(), size)) {
        return CassetteReadResult{std::nullopt, "could not read " + path.string()};
    }
    return read_cassette(std::string_view(bytes), options);
}

CassetteReadResult read_cassette(std::string_view bytes, const CassetteReadOptions& options) {
    if (bytes.size() < 23) {
        return CassetteReadResult{std::nullopt, "the file is too short to be a cassette"};
    }

    const auto data = std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    Reader reader(data);

    const auto magic = reader.bytes(cassette_magic.size());
    if (!std::equal(magic.begin(), magic.end(), cassette_magic.begin())) {
        return CassetteReadResult{std::nullopt, "this is not an RRS cassette (.kr)"};
    }

    const std::uint16_t version = reader.u16();
    if (version != cassette_format_v1 && version != cassette_format) {
        return CassetteReadResult{std::nullopt,
                                  "cassette format version " + std::to_string(version) +
                                      " is not supported"};
    }
    const std::uint8_t ciphertext_flag = reader.u8();
    std::uint8_t key_id = 0;
    std::size_t header_size = 23;
    if (version >= cassette_format) {
        key_id = reader.u8();
        header_size = 24;
    }
    const std::uint32_t header_crc = reader.u32();
    if (!reader.ok()) {
        return CassetteReadResult{std::nullopt, "the cassette header is truncated"};
    }

    CassetteFile file;
    file.format_version = version;
    file.key_id = key_id;
    file.file_size = bytes.size();
    CassetteIntegrity& integrity = file.integrity;
    integrity.encrypted = ciphertext_flag != 0;
    integrity.header_ok = crc32_bytes(data.first(header_size - 4)) == header_crc;
    if (!integrity.header_ok) {
        add_issue(integrity, "header", "header checksum mismatch", header_crc,
                  crc32_bytes(data.first(header_size - 4)));
        if (!options.continue_on_error) {
            return CassetteReadResult{std::nullopt, "the cassette header is damaged"};
        }
    }
    if (!integrity.encrypted && !options.allow_unencrypted) {
        return CassetteReadResult{std::nullopt,
                                  "the cassette is not encrypted; pass allow_unencrypted to "
                                  "inspect development files"};
    }

    BlockView bootstrap;
    if (!read_block(reader, version, bootstrap)) {
        return CassetteReadResult{std::nullopt, "the cassette bootstrap block is missing"};
    }
    if (bootstrap.id != cassette_block_bootstrap) {
        return CassetteReadResult{std::nullopt, "the first cassette block is not the bootstrap"};
    }
    integrity.blocks_ok = true;
    if (!block_crc_ok(bootstrap, data)) {
        add_issue(integrity, "bootstrap", "block checksum mismatch", bootstrap.stored_crc,
                  crc32_bytes(data.subspan(bootstrap.start,
                                           bootstrap.crc_offset - bootstrap.start)));
        integrity.blocks_ok = false;
        if (!options.continue_on_error) {
            return CassetteReadResult{std::nullopt, "the cassette bootstrap block is damaged"};
        }
    }
    if (!bootstrap.plaintext) {
        return CassetteReadResult{std::nullopt, "the cassette bootstrap block is encrypted"};
    }

    Reader bootstrap_reader(bootstrap.cipher);
    const std::string serial = bootstrap_reader.str();
    if (!bootstrap_reader.ok() || serial.empty()) {
        return CassetteReadResult{std::nullopt, "the cassette serial number is missing"};
    }
    file.session.cassette_serial = serial;

    std::array<std::uint8_t, 32> session_key{};
    const CassetteKey* selected_key = nullptr;
    if (integrity.encrypted) {
        for (const auto& key : options.keys) {
            if (key.id == key_id && !key.empty()) {
                selected_key = &key;
                break;
            }
        }
        if (selected_key == nullptr) {
            return CassetteReadResult{
                std::nullopt, "the cassette key with id " + std::to_string(key_id) +
                                  " is not configured"};
        }
        session_key = derive_session_key(selected_key->bytes, serial);
    }

    bool session_seen = false;
    bool session_end_complete = true;
    bool integrity_seen = false;
    bool footer_seen = false;

    while (reader.remaining() > 0) {
        if (reader.remaining() >= cassette_end_marker.size() &&
            std::equal(cassette_end_marker.begin(), cassette_end_marker.end(),
                       data.begin() + static_cast<std::ptrdiff_t>(reader.position()))) {
            const std::size_t marker_position = reader.position();
            reader.skip(cassette_end_marker.size());
            if (reader.remaining() < 4) {
                add_issue(integrity, "footer", "the footer checksum is truncated");
                break;
            }
            const std::uint32_t stored = reader.u32();
            const std::uint32_t computed =
                crc32_bytes(data.first(marker_position + cassette_end_marker.size()));
            footer_seen = true;
            integrity.footer_ok = stored == computed;
            if (!integrity.footer_ok) {
                add_issue(integrity, "footer", "footer checksum mismatch", stored, computed);
            }
            if (!reader.done()) {
                add_issue(integrity, "footer", "the file has trailing data");
                integrity.footer_ok = false;
            }
            break;
        }

        BlockView block;
        if (!read_block(reader, version, block)) {
            add_issue(integrity, "block", "a block header is truncated");
            integrity.blocks_ok = false;
            break;
        }

        if (!block_crc_ok(block, data)) {
            const std::uint32_t computed =
                crc32_bytes(data.subspan(block.start, block.crc_offset - block.start));
            add_issue(integrity, block_name(block.id), "block checksum mismatch",
                      block.stored_crc, computed);
            integrity.blocks_ok = false;
            if (!options.continue_on_error) {
                return CassetteReadResult{std::nullopt,
                                          "cassette block " + block_name(block.id) +
                                              " is damaged"};
            }
            continue;
        }

        Bytes decrypted;
        std::span<const std::uint8_t> payload = block.cipher;
        if (!block.plaintext) {
            if (!integrity.encrypted) {
                add_issue(integrity, block_name(block.id),
                          "an encrypted block is inside an open cassette");
                integrity.blocks_ok = false;
                if (!options.continue_on_error) {
                    return CassetteReadResult{std::nullopt,
                                              "cassette block " + block_name(block.id) +
                                                  " is encrypted in an open cassette"};
                }
                continue;
            }
            const auto iv = derive_iv(serial, block.start);
            auto plain = core::aes256_cbc_decrypt(session_key, iv, block.cipher);
            if (!plain.has_value()) {
                add_issue(integrity, block_name(block.id), "block decryption failed");
                integrity.blocks_ok = false;
                if (!options.continue_on_error) {
                    return CassetteReadResult{std::nullopt,
                                              "could not decrypt cassette block " +
                                                  block_name(block.id)};
                }
                continue;
            }
            decrypted = std::move(*plain);
            payload = decrypted;
        }

        Reader block_reader(payload);
        bool parsed = true;
        switch (block.id) {
        case cassette_block_session:
            if (session_seen) {
                add_issue(integrity, "session", "duplicate session block");
                parsed = false;
                break;
            }
            parsed = version >= cassette_format ? parse_session_v2(block_reader, file.session)
                                                : parse_session_v1(block_reader, file.session);
            if (parsed && !file.session.cassette_serial.empty() &&
                file.session.cassette_serial != serial) {
                add_issue(integrity, "session", "session serial does not match the bootstrap");
                parsed = false;
            }
            session_seen = parsed;
            break;
        case cassette_block_session_end: {
            const std::int64_t end_ms = block_reader.i64();
            file.session.record_end_unix_ms = end_ms;
            file.session.total_distance_m = block_reader.f64();
            file.session.total_duration_s = block_reader.f64();
            file.session.max_speed_kmh = block_reader.f64();
            session_end_complete = block_reader.u8() != 0;
            parsed = block_reader.ok();
            break;
        }
        case cassette_block_analog:
            parsed = version >= cassette_format ? parse_analog_v2(block_reader, file.session, file)
                                               : parse_analog_v1(block_reader, file.session, file);
            break;
        case cassette_block_discrete:
            parsed = version >= cassette_format ? parse_discrete_v2(block_reader, file.session, file)
                                               : parse_discrete_v1(block_reader, file);
            break;
        case cassette_block_button:
            parsed = version >= cassette_format ? parse_buttons_v2(block_reader, file.session, file)
                                               : parse_buttons_v1(block_reader, file);
            break;
        case cassette_block_path:
            parsed = version >= cassette_format ? parse_path_v2(block_reader, file)
                                               : parse_path_v1(block_reader, file);
            break;
        case cassette_block_signals:
            parsed = version >= cassette_format ? parse_signals_v2(block_reader, file)
                                               : parse_signals_v1(block_reader, file);
            break;
        case cassette_block_restrictions:
            parsed = version >= cassette_format && parse_restrictions(block_reader, file);
            break;
        case cassette_block_stations:
            parsed = version >= cassette_format && parse_stations(block_reader, file);
            break;
        case cassette_block_diagnostics:
            parsed = version >= cassette_format && parse_diagnostics(block_reader, file);
            break;
        case cassette_block_integrity: {
            if (integrity_seen) {
                add_issue(integrity, "integrity", "duplicate integrity block");
                parsed = false;
                break;
            }
            std::uint8_t hash_algorithm = 1;
            std::uint8_t signature_algorithm = 1;
            std::uint16_t block_key_id = key_id;
            std::uint64_t signed_size = block.start;
            if (version >= cassette_format) {
                hash_algorithm = block_reader.u8();
                signature_algorithm = block_reader.u8();
                block_key_id = block_reader.u16();
            }
            const auto stored_master = block_reader.bytes(cassette_master_hash_size);
            const auto stored_fingerprint =
                block_reader.bytes(cassette_key_fingerprint_size);
            const auto stored_signature = block_reader.bytes(32);
            if (version >= cassette_format) {
                signed_size = block_reader.u64();
            }
            parsed = block_reader.ok() && hash_algorithm == 1 && signature_algorithm == 1;
            if (!parsed) {
                add_issue(integrity, "integrity", "the integrity block is malformed");
                break;
            }
            integrity_seen = true;
            if (block_key_id != key_id) {
                add_issue(integrity, "integrity", "the integrity key id does not match the header");
            }
            if (signed_size != block.start) {
                add_issue(integrity, "integrity", "the signed file size does not match",
                          static_cast<std::uint32_t>(signed_size),
                          static_cast<std::uint32_t>(block.start));
            }
            const auto computed_master = core::sha256(data.first(block.start));
            integrity.master_ok =
                core::equal_constant_time(computed_master, stored_master);
            if (!integrity.master_ok) {
                add_issue(integrity, "integrity", "the master hash does not match");
            }

            if (integrity.encrypted) {
                const auto key_digest = core::sha256(session_key);
                integrity.signature_ok = core::equal_constant_time(
                    std::span<const std::uint8_t>(key_digest.data(),
                                                  cassette_key_fingerprint_size),
                    stored_fingerprint);
                if (!integrity.signature_ok) {
                    add_issue(integrity, "integrity", "the key fingerprint does not match");
                }

                std::array<std::uint8_t, 32> expected_signature{};
                if (version >= cassette_format) {
                    Bytes signed_data(computed_master.begin(), computed_master.end());
                    constexpr std::string_view context = "RRS-KR-SIG-V2";
                    signed_data.insert(signed_data.end(), context.begin(), context.end());
                    expected_signature = core::hmac_sha256(session_key, signed_data);
                } else {
                    core::Sha256 signature_hash;
                    signature_hash.update(selected_key->bytes);
                    signature_hash.update(computed_master);
                    constexpr std::string_view context = "RRS-KR-SIG";
                    signature_hash.update(context);
                    expected_signature = signature_hash.finish();
                }
                integrity.signature_ok =
                    integrity.signature_ok &&
                    core::equal_constant_time(expected_signature, stored_signature);
                if (!integrity.signature_ok) {
                    add_issue(integrity, "integrity", "the cassette signature does not match");
                }
            } else {
                integrity.signature_ok = true;
            }
            break;
        }
        case cassette_block_bootstrap:
            add_issue(integrity, "bootstrap", "duplicate bootstrap block");
            parsed = false;
            break;
        default:
            add_issue(integrity, block_name(block.id), "unknown block id");
            parsed = false;
            break;
        }

        if (!parsed) {
            integrity.blocks_ok = false;
            if (!options.continue_on_error) {
                return CassetteReadResult{std::nullopt,
                                          "cassette block " + block_name(block.id) +
                                              " could not be parsed"};
            }
        }
    }

    if (!session_seen) {
        return CassetteReadResult{std::nullopt, "the cassette has no session block"};
    }
    if (!footer_seen) {
        add_issue(integrity, "footer", "the file is not finalized (no footer)");
    }
    if (!integrity_seen) {
        add_issue(integrity, "integrity", "the integrity block is missing");
    }

    integrity.complete = integrity.header_ok && integrity.blocks_ok && integrity.master_ok &&
                         integrity.signature_ok && integrity.footer_ok && session_end_complete;
    return CassetteReadResult{std::move(file), {}};
}

} // namespace openrts::formats
