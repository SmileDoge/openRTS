#pragma once

// The registration cassette: the binary container a locomotive's safety
// device writes while a trip runs (docs/cassette.md). The format is
// deliberately split from the recorder: this header knows bytes and
// blocks, the simulation knows channels and sampling.
//
// Version 1 is the layout the prototype decoder and test generator in
// Downloads already use, so existing files stay readable. Version 2
// keeps the same header, block framing, key derivation, AES-256-CBC
// encryption and CRC chain, and adds the fields the full specification
// needs: a key id, double timestamps, explicit sample intervals, track
// coordinate, ALSN frequency, restrictions, stations, diagnostics and a
// final session block. The writer emits version 2; the reader accepts
// both.
//
// No key is ever compiled in. A caller supplies a CassetteKey (the game
// gets it from its build configuration, the server from its environment)
// and the writer refuses to create an encrypted cassette without one.

#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <openrts/core/crypto.hpp>

namespace openrts::formats {

inline constexpr std::array<std::uint8_t, 16> cassette_magic{
    'R', 'R', 'S', '-', 'K', 'R', '-', 'C', 'A', 'S', 'S', 'E', 'T', 'T', 'E', '\0'};
inline constexpr std::array<std::uint8_t, 8> cassette_end_marker{'K', 'R', '-', 'E', 'N', 'D', '\0', '\0'};

inline constexpr std::uint16_t cassette_format_v1 = 1;
inline constexpr std::uint16_t cassette_format = 2;
inline constexpr std::size_t cassette_key_size = 32;
inline constexpr std::size_t cassette_iv_size = 16;
inline constexpr std::size_t cassette_master_hash_size = 32;
inline constexpr std::size_t cassette_key_fingerprint_size = 8;

// The physical order of blocks is not fixed: a recorder appends chunks
// as it flushes. These ids say what a block means.
inline constexpr std::uint32_t cassette_block_bootstrap = 0;
inline constexpr std::uint32_t cassette_block_session = 1;
inline constexpr std::uint32_t cassette_block_session_end = 4;
inline constexpr std::uint32_t cassette_block_analog = 5;
inline constexpr std::uint32_t cassette_block_discrete = 6;
inline constexpr std::uint32_t cassette_block_button = 7;
inline constexpr std::uint32_t cassette_block_path = 8;
inline constexpr std::uint32_t cassette_block_integrity = 9;
inline constexpr std::uint32_t cassette_block_signals = 10;
inline constexpr std::uint32_t cassette_block_diagnostics = 11;
inline constexpr std::uint32_t cassette_block_restrictions = 12;
inline constexpr std::uint32_t cassette_block_stations = 13;

using CassetteKeyBytes = std::array<std::uint8_t, cassette_key_size>;

struct CassetteKey {
    std::uint8_t id = 0;
    CassetteKeyBytes bytes{};
    [[nodiscard]] bool empty() const noexcept;
};

// Builds 32 bytes from 64 hex digits; nothing is stored or printed by
// this function. The caller owns the string.
[[nodiscard]] std::optional<CassetteKey> cassette_key_from_hex(std::string_view hex,
                                                               std::uint8_t id = 0);

// A fresh cassette serial (UUID v4 text) for a new recording.
[[nodiscard]] std::string make_cassette_serial();

// `<date>_<series>-<number>.kr`: the date is YYYY-MM-DD, the series and
// number are the locomotive's own. Path separators and characters
// Windows forbids in a file name become underscores.
[[nodiscard]] std::string cassette_file_name(std::string_view date, std::string_view series,
                                             std::string_view number);

struct CassetteAnalogChannel {
    std::uint16_t id = 0;
    std::string name;
    std::string unit;
    float minimum = 0.0f;
    float maximum = 0.0f;
    float sample_rate = 1.0f;
    // The delta codec stores round(value / quantum). 0.01 keeps two
    // decimals, which is what the prototype used and what pressures
    // and speeds need.
    float quantum = 0.01f;
};

struct CassetteDiscreteChannel {
    std::uint16_t id = 0;
    std::string name;
};

struct CassetteAction {
    std::uint16_t id = 0;
    std::string name;
    std::string parameter_kind;
};

struct CassetteSession {
    std::uint16_t format_version = cassette_format;
    std::string cassette_serial;
    std::string locomotive_series;
    std::string locomotive_number;
    std::string locomotive_section;
    std::string depot_number;
    std::string driver_tab;
    std::string driver_name;
    std::string assistant_tab;
    std::string assistant_name;
    std::string train_number;
    std::string route_start;
    std::string route_end;
    std::string route_name;
    std::string category;
    double train_mass_t = 0.0;
    std::uint32_t car_count = 0;
    std::uint32_t axle_count = 0;
    double conventional_wagons = 0.0;
    std::int64_t record_start_unix_ms = 0;
    std::int64_t record_end_unix_ms = 0;
    double total_distance_m = 0.0;
    double total_duration_s = 0.0;
    double max_speed_kmh = 0.0;
    bool tskbm_present = false;
    bool saut_present = false;
    // Version 1 stored the start as a human-readable string; keep it for
    // display when reading such a file.
    std::string record_start_text;
    std::string recorder_version;
    std::vector<CassetteAnalogChannel> analog_channels;
    std::vector<CassetteDiscreteChannel> discrete_channels;
    std::vector<CassetteAction> actions;
};

struct CassetteAnalogChunk {
    std::uint16_t channel_id = 0;
    double t0 = 0.0;
    double dt = 0.0;
    std::vector<float> values;
};

struct CassetteDiscreteEvent {
    double t = 0.0;
    std::vector<std::uint32_t> mask; // one bit per discrete channel
};

struct CassetteButtonEvent {
    double t = 0.0;
    double coordinate_m = 0.0;
    float speed_kmh = 0.0f;
    std::uint16_t action_id = 0;
    std::int32_t previous = 0;
    std::int32_t next = 0;
    float duration_s = 0.0f;
    std::string name; // resolved from the session table (or the v1 event)
    std::string parameter;
    std::uint8_t source = 0; // 0 player, 1 automation, 2 multiplayer, 3 server
};

struct CassettePathRecord {
    double t = 0.0;
    double coordinate_m = 0.0;
    float gradient_permille = 0.0f;
    float curvature_radius_m = 0.0f;
    float speed_limit_kmh = 0.0f;
    std::uint8_t flags = 0; // bit 0 temporary, bit 1 station, bit 2 warning
};

struct CassetteSignalRecord {
    double t = 0.0;
    double coordinate_m = 0.0;
    std::uint8_t aspect = 0; // 0 K, 1 KZh, 2 B, 3..5 Zh, 6..7 Z
    std::uint16_t frequency_hz = 0; // 0 off, 50, 75
    float distance_m = 0.0f;
    float permitted_kmh = 0.0f;
    std::uint32_t warning_number = 0;
    std::uint8_t kind = 0;
};

struct CassetteRestriction {
    double start_m = 0.0;
    double end_m = 0.0;
    float speed_kmh = 0.0f;
    std::string number;
    std::uint8_t kind = 0; // 0 permanent, 1 temporary, 2 warning
};

struct CassetteStation {
    double coordinate_m = 0.0;
    std::string name;
    bool stop = false;
};

struct CassetteDiagnostic {
    double t = 0.0;
    double coordinate_m = 0.0;
    std::uint32_t code = 0;
    std::string device;
    std::string text;
};

struct CassetteIntegrityIssue {
    std::string block;
    std::string message;
    std::uint32_t expected = 0;
    std::uint32_t actual = 0;
};

struct CassetteIntegrity {
    bool encrypted = false;
    bool header_ok = false;
    bool blocks_ok = false;
    bool master_ok = false;
    bool signature_ok = false;
    bool footer_ok = false;
    bool complete = false;
    std::vector<CassetteIntegrityIssue> issues;

    [[nodiscard]] bool ok() const noexcept {
        return header_ok && blocks_ok && master_ok && signature_ok && footer_ok && complete;
    }
};

struct CassetteFile {
    CassetteSession session;
    std::vector<CassetteAnalogChunk> analog_chunks;
    std::vector<CassetteDiscreteEvent> discrete_events;
    std::vector<CassetteButtonEvent> buttons;
    std::vector<CassettePathRecord> path;
    std::vector<CassetteSignalRecord> signals;
    std::vector<CassetteRestriction> restrictions;
    std::vector<CassetteStation> stations;
    std::vector<CassetteDiagnostic> diagnostics;
    CassetteIntegrity integrity;
    std::uint16_t format_version = 0;
    std::uint8_t key_id = 0;
    std::uint64_t file_size = 0;
};

struct CassetteReadOptions {
    std::vector<CassetteKey> keys;
    bool allow_unencrypted = false;
    // A damaged block is reported and skipped, so the rest of a trip can
    // still be inspected. False stops at the first damage.
    bool continue_on_error = true;
};

struct CassetteReadResult {
    std::optional<CassetteFile> file;
    std::string error;
    [[nodiscard]] bool ok() const noexcept { return file.has_value(); }
};

[[nodiscard]] CassetteReadResult read_cassette(const std::filesystem::path& path,
                                               const CassetteReadOptions& options);
[[nodiscard]] CassetteReadResult read_cassette(std::string_view bytes,
                                               const CassetteReadOptions& options);

class CassetteWriter {
public:
    CassetteWriter(std::filesystem::path path, CassetteSession session, CassetteKey key = {},
                   bool encrypt = true);
    ~CassetteWriter();

    CassetteWriter(const CassetteWriter&) = delete;
    CassetteWriter& operator=(const CassetteWriter&) = delete;
    CassetteWriter(CassetteWriter&&) = delete;
    CassetteWriter& operator=(CassetteWriter&&) = delete;

    [[nodiscard]] bool open(std::string& error);
    [[nodiscard]] bool write_analog(const CassetteAnalogChunk& chunk, std::string& error);
    [[nodiscard]] bool write_discrete(const CassetteDiscreteEvent& event, std::string& error);
    [[nodiscard]] bool write_discrete(std::span<const CassetteDiscreteEvent> events,
                                      std::string& error);
    [[nodiscard]] bool write_buttons(std::span<const CassetteButtonEvent> events,
                                     std::string& error);
    [[nodiscard]] bool write_path(std::span<const CassettePathRecord> records, std::string& error);
    [[nodiscard]] bool write_signals(std::span<const CassetteSignalRecord> records,
                                     std::string& error);
    [[nodiscard]] bool write_restrictions(std::span<const CassetteRestriction> records,
                                         std::string& error);
    [[nodiscard]] bool write_stations(std::span<const CassetteStation> records, std::string& error);
    [[nodiscard]] bool write_diagnostics(std::span<const CassetteDiagnostic> records,
                                         std::string& error);

    // Flushes the C library buffer and asks the OS to commit it, so a
    // crash keeps everything written so far.
    [[nodiscard]] bool flush(std::string& error);

    // Writes the final session stats, the master hash, the signature and
    // the footer, then closes the file. Without it the file is a valid
    // prefix and reads as incomplete.
    [[nodiscard]] bool finish(const CassetteSession& final_session, std::string& error);

    // Closes without finalising. Safe to call more than once.
    [[nodiscard]] bool abort();

    [[nodiscard]] bool is_open() const noexcept { return file_ != nullptr; }
    [[nodiscard]] std::uint64_t bytes_written() const noexcept { return offset_; }
    [[nodiscard]] const CassetteSession& session() const noexcept { return session_; }

private:
    [[nodiscard]] const CassetteAnalogChannel* analog_channel(std::uint16_t id) const noexcept;
    [[nodiscard]] const CassetteAction* action(std::uint16_t id) const noexcept;
    [[nodiscard]] bool write_raw(std::span<const std::uint8_t> bytes, std::string& error);
    [[nodiscard]] bool write_block(std::uint32_t id, bool plaintext,
                                   std::span<const std::uint8_t> payload, std::string& error);
    [[nodiscard]] bool write_payload(std::uint32_t id, const std::vector<std::uint8_t>& payload,
                                     std::string& error);
    [[nodiscard]] bool flush_file(std::string& error);
    void close_file() noexcept;
    [[nodiscard]] std::array<std::uint8_t, cassette_iv_size> block_iv() const noexcept;
    [[nodiscard]] std::array<std::uint8_t, 32> session_key() const noexcept;
    [[nodiscard]] std::vector<std::uint8_t> session_payload() const;

    std::filesystem::path path_;
    CassetteSession session_;
    CassetteKey key_;
    bool encrypt_ = true;
    std::FILE* file_ = nullptr;
    std::string serial_;
    std::array<std::uint8_t, 32> session_key_{};
    std::uint64_t offset_ = 0;
    std::uint32_t file_crc_ = 0;
    core::Sha256 master_hash_;
    bool finished_ = false;
};

} // namespace openrts::formats
