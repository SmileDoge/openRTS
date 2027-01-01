// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The stations' codes (station_codes.hpp).

#include <openrts/signalling/station_codes.hpp>

#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/signalling/derive_stations.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <set>

namespace openrts::signalling {

namespace {

bool is_code(const std::string_view text) {
    return text.size() >= 4 && text.size() <= 6 && std::all_of(text.begin(), text.end(), [](const char c) { return c >= '0' && c <= '9'; });
}

} // namespace

StationCodeFile parse_station_codes(const std::string_view text, std::vector<std::string>* const notes) {
    StationCodeFile out;
    const auto note = [&](std::string line) {
        if (notes) notes->push_back(std::move(line));
    };
    const auto parsed = core::json5::parse(text);
    if (!parsed.ok() || !parsed.value->is_object()) {
        note(parsed.ok() ? std::string("not an object") : parsed.error);
        return out;
    }
    std::set<std::string> taken;
    for (const auto& [member, to] : {std::pair{"codes", &out.codes}, std::pair{"own", &out.own}}) {
        const auto* stations = parsed.value->find(member);
        if (!stations || !stations->is_object()) continue;
        for (const auto& [station, code] : stations->members) {
            if (!code.is_string() || !is_code(code.string)) note(code.where() + ": " + station + ": a code is 4 to 6 figures in quotes");
            else if (!taken.insert(code.string).second) note(code.where() + ": " + station + ": " + code.string + " is another station's");
            else to->insert_or_assign(station, code.string);
        }
    }
    return out;
}

std::string station_codes_path(const std::string_view route) {
    const auto slash = route.find_last_of("/\\");
    return "GLOBAL/OPENRTS/SIGNALLING/STATIONS/" + std::string(slash == std::string_view::npos ? route : route.substr(slash + 1)) + ".json5";
}

StationCodeFile load_station_codes(const core::Vfs& vfs, const std::string_view route, std::vector<std::string>* const notes) {
    const auto name = station_codes_path(route);
    const auto path = core::VirtualPath::parse(name);
    if (!path || !vfs.exists(*path)) return {};
    std::string error;
    std::vector<std::string> wrong;
    StationCodeFile out;
    if (const auto text = vfs.read(*path, &error)) out = parse_station_codes(*text, &wrong);
    else wrong.push_back(error);
    if (notes)
        for (const auto& line : wrong) notes->push_back(name + ": " + line);
    return out;
}

void add_station_codes(std::map<std::string, std::string>& by_key, const StationCodeFile& file) {
    for (const auto* codes : {&file.codes, &file.own})
        for (const auto& [station, code] : *codes) by_key.try_emplace(station_key(station), code);
}

void make_station_codes(std::map<std::string, std::string>& by_key, const std::vector<std::string>& stations) {
    // A longer code begins with its station's four figures.
    std::set<std::string> taken;
    for (const auto& [station, code] : by_key) taken.insert(code.substr(0, 4));
    std::set<std::string> without; // in one order, whatever the line's is
    for (const auto& station : stations)
        if (auto key = station_key(station); !key.empty() && !by_key.contains(key)) without.insert(std::move(key));
    for (const auto& key : without) {
        std::uint32_t figures = 2166136261u; // FNV-1a
        for (const char c : key) figures = (figures ^ static_cast<unsigned char>(c)) * 16777619u;
        for (std::uint32_t more = 0; more < 1000; ++more) {
            char code[8];
            std::snprintf(code, sizeof code, "9%03u", static_cast<unsigned>((figures % 1000 + more) % 1000));
            if (!taken.insert(code).second) continue;
            by_key.emplace(key, code);
            break;
        }
    }
}

} // namespace openrts::signalling
