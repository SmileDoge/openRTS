#include <openrts/formats/cassette.hpp>

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

using openrts::formats::CassetteFile;

void usage() {
    std::cout << "usage: openrts-cassette-dump <file.kr> [options]\n"
                 "\n"
                 "  --key <hex>      32-byte key as 64 hex digits (or OPENRTS_CASSETTE_KEY)\n"
                 "  --key-id <n>     key id stored in the cassette header (default 0)\n"
                 "  --allow-open     read an unencrypted development cassette\n"
                 "  --json           print the result as JSON\n"
                 "  --verify-only    print only the integrity report\n"
                 "\n"
                 "The key is never printed. Prefer OPENRTS_CASSETTE_KEY so it does not\n"
                 "appear in the process list.\n";
}

std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    for (const char raw : text) {
        const auto byte = static_cast<unsigned char>(raw);
        switch (raw) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (byte < 0x20) {
                constexpr char hex[] = "0123456789abcdef";
                out += "\\u00";
                out.push_back(hex[byte >> 4]);
                out.push_back(hex[byte & 0x0f]);
            } else {
                out.push_back(raw);
            }
            break;
        }
    }
    return out;
}

const char* yes_no(bool value) {
    return value ? "yes" : "no";
}

const char* json_bool(bool value) {
    return value ? "true" : "false";
}

void print_integrity_text(const CassetteFile& file) {
    const auto& integrity = file.integrity;
    std::cout << "integrity:\n"
              << "  header:    " << yes_no(integrity.header_ok) << "\n"
              << "  blocks:    " << yes_no(integrity.blocks_ok) << "\n"
              << "  master:    " << yes_no(integrity.master_ok) << "\n"
              << "  signature: " << yes_no(integrity.signature_ok) << "\n"
              << "  footer:    " << yes_no(integrity.footer_ok) << "\n"
              << "  complete:  " << yes_no(integrity.complete) << "\n";
    for (const auto& issue : integrity.issues) {
        std::cout << "  issue [" << issue.block << "]: " << issue.message;
        if (issue.expected != 0 || issue.actual != 0) {
            std::cout << " (expected " << issue.expected << ", actual " << issue.actual << ")";
        }
        std::cout << "\n";
    }
}

void print_integrity_json(const CassetteFile& file) {
    const auto& integrity = file.integrity;
    std::cout << "\"integrity\":{\"encrypted\":" << json_bool(integrity.encrypted)
              << ",\"header\":" << json_bool(integrity.header_ok)
              << ",\"blocks\":" << json_bool(integrity.blocks_ok)
              << ",\"master\":" << json_bool(integrity.master_ok)
              << ",\"signature\":" << json_bool(integrity.signature_ok)
              << ",\"footer\":" << json_bool(integrity.footer_ok)
              << ",\"complete\":" << json_bool(integrity.complete) << ",\"issues\":[";
    for (std::size_t i = 0; i < integrity.issues.size(); ++i) {
        if (i != 0) {
            std::cout << ',';
        }
        const auto& issue = integrity.issues[i];
        std::cout << "{\"block\":\"" << json_escape(issue.block) << "\",\"message\":\""
                  << json_escape(issue.message) << "\",\"expected\":" << issue.expected
                  << ",\"actual\":" << issue.actual << '}';
    }
    std::cout << "]}";
}

void print_text(const std::filesystem::path& path, const CassetteFile& file) {
    const auto& session = file.session;
    std::size_t analog_samples = 0;
    for (const auto& chunk : file.analog_chunks) {
        analog_samples += chunk.values.size();
    }

    std::cout << "file: " << path.string() << "\n"
              << "format: " << file.format_version << "\n"
              << "key id: " << static_cast<unsigned>(file.key_id) << "\n"
              << "encrypted: " << yes_no(file.integrity.encrypted) << "\n"
              << "size: " << file.file_size << " bytes\n"
              << "serial: " << session.cassette_serial << "\n"
              << "locomotive: " << session.locomotive_series;
    if (!session.locomotive_number.empty()) {
        std::cout << '-' << session.locomotive_number;
    }
    std::cout << "\n"
              << "driver: " << session.driver_name << " (" << session.driver_tab << ")\n"
              << "train: " << session.train_number << "\n"
              << "route: " << session.route_name << "\n"
              << "start: " << session.record_start_unix_ms << "\n"
              << "end: " << session.record_end_unix_ms << "\n"
              << "distance: " << session.total_distance_m << " m\n"
              << "max speed: " << session.max_speed_kmh << " km/h\n";

    std::cout << "analog channels: " << session.analog_channels.size() << "\n";
    for (const auto& channel : session.analog_channels) {
        std::cout << "  " << channel.id << "  " << channel.name << " [" << channel.unit
                  << "] " << channel.sample_rate << " Hz, quantum " << channel.quantum << "\n";
    }
    std::cout << "discrete channels: " << session.discrete_channels.size() << "\n";
    for (const auto& channel : session.discrete_channels) {
        std::cout << "  " << channel.id << "  " << channel.name << "\n";
    }
    std::cout << "actions: " << session.actions.size() << "\n"
              << "data: " << file.analog_chunks.size() << " analog chunks (" << analog_samples
              << " samples), " << file.discrete_events.size() << " discrete events, "
              << file.buttons.size() << " button events, " << file.path.size() << " path records, "
              << file.signals.size() << " signal records, " << file.restrictions.size()
              << " restrictions, " << file.stations.size() << " stations, "
              << file.diagnostics.size() << " diagnostics\n";
    print_integrity_text(file);
}

void print_json(const std::filesystem::path& path, const CassetteFile& file) {
    const auto& session = file.session;
    std::size_t analog_samples = 0;
    for (const auto& chunk : file.analog_chunks) {
        analog_samples += chunk.values.size();
    }

    std::cout << "{\"file\":\"" << json_escape(path.string()) << "\",\"format_version\":"
              << file.format_version << ",\"key_id\":" << static_cast<unsigned>(file.key_id)
              << ",\"size\":" << file.file_size << ",\"session\":{\"serial\":\""
              << json_escape(session.cassette_serial) << "\",\"locomotive_series\":\""
              << json_escape(session.locomotive_series) << "\",\"locomotive_number\":\""
              << json_escape(session.locomotive_number) << "\",\"driver_tab\":\""
              << json_escape(session.driver_tab) << "\",\"driver_name\":\""
              << json_escape(session.driver_name) << "\",\"train_number\":\""
              << json_escape(session.train_number) << "\",\"route_name\":\""
              << json_escape(session.route_name) << "\",\"record_start_unix_ms\":"
              << session.record_start_unix_ms << ",\"record_end_unix_ms\":"
              << session.record_end_unix_ms << ",\"total_distance_m\":"
              << session.total_distance_m << ",\"total_duration_s\":"
              << session.total_duration_s << ",\"max_speed_kmh\":" << session.max_speed_kmh
              << "},\"channels\":{\"analog\":" << session.analog_channels.size()
              << ",\"discrete\":" << session.discrete_channels.size()
              << ",\"actions\":" << session.actions.size() << "},\"data\":{\"analog_chunks\":"
              << file.analog_chunks.size() << ",\"analog_samples\":" << analog_samples
              << ",\"discrete_events\":" << file.discrete_events.size() << ",\"buttons\":"
              << file.buttons.size() << ",\"path\":" << file.path.size() << ",\"signals\":"
              << file.signals.size() << ",\"restrictions\":" << file.restrictions.size()
              << ",\"stations\":" << file.stations.size() << ",\"diagnostics\":"
              << file.diagnostics.size() << "},";
    print_integrity_json(file);
    std::cout << "}\n";
}

} // namespace

int main(int argc, char** argv) {
    std::filesystem::path path;
    std::string key_hex;
    std::uint8_t key_id = 0;
    bool allow_open = false;
    bool json = false;
    bool verify_only = false;

    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--key") {
            if (i + 1 >= argc) {
                std::cerr << "error: --key needs a value\n";
                return 2;
            }
            key_hex = argv[++i];
        } else if (argument == "--key-id") {
            if (i + 1 >= argc) {
                std::cerr << "error: --key-id needs a value\n";
                return 2;
            }
            char* end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == nullptr || *end != '\0' || value > 255) {
                std::cerr << "error: --key-id must be 0..255\n";
                return 2;
            }
            key_id = static_cast<std::uint8_t>(value);
        } else if (argument == "--allow-open") {
            allow_open = true;
        } else if (argument == "--json") {
            json = true;
        } else if (argument == "--verify-only") {
            verify_only = true;
        } else if (argument == "--help" || argument == "-h") {
            usage();
            return 0;
        } else if (!argument.empty() && argument.front() == '-') {
            std::cerr << "error: unknown option " << argument << "\n";
            return 2;
        } else if (path.empty()) {
            path = argument;
        } else {
            std::cerr << "error: more than one cassette file given\n";
            return 2;
        }
    }

    if (path.empty()) {
        usage();
        return 2;
    }
    if (key_hex.empty()) {
        if (const char* environment = std::getenv("OPENRTS_CASSETTE_KEY")) {
            key_hex = environment;
        }
    }

    openrts::formats::CassetteReadOptions options;
    options.allow_unencrypted = allow_open;
    if (!key_hex.empty()) {
        const auto key = openrts::formats::cassette_key_from_hex(key_hex, key_id);
        if (!key.has_value()) {
            std::cerr << "error: the cassette key is not 32 bytes of hex\n";
            return 2;
        }
        options.keys.push_back(*key);
    }

    const auto result = openrts::formats::read_cassette(path, options);
    if (!result.ok()) {
        std::cerr << "error: " << result.error << "\n";
        return 2;
    }

    const CassetteFile& file = *result.file;
    if (verify_only) {
        if (json) {
            std::cout << '{';
            print_integrity_json(file);
            std::cout << "}\n";
        } else {
            print_integrity_text(file);
        }
    } else if (json) {
        print_json(path, file);
    } else {
        print_text(path, file);
    }
    return file.integrity.ok() ? 0 : 1;
}
