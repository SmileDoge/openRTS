// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The directory of the stations' codes (docs/cargo.md, "The stations' ЕСР
// codes"): a route's stations each by a code of its own, for the train papers,
// as the cargoes have the ЕТСНГ's. GLOBAL/OPENRTS/SIGNALLING/STATIONS/<route
// folder>.json5, from openRTS's own pack (packs/signalling/stations), the
// route's pack or a mod:
//
//   { codes: { "<station>": "523108" },  // the railway's own
//     own: { "<station>": "1804" } }     // openRTS's, made up: no railway has them for these stations
//
// Openrts's are four figures: two of the route's, then the station's place along it from the line's beginning.
// A code the map's author gives (a platform's marker "Берёзово [523108]", signalling.json5's `esr`) comes before
// both. A station with no code anywhere gets one too: 9 and three figures of its name, so that it is the same in
// every session; no other of the route's has it.

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace openrts::core {
class Vfs;
}

namespace openrts::signalling {

struct StationCodeFile {
    std::map<std::string, std::string> codes, own; // by the station's name
};
// The file's text read; what is no code of 4 to 6 figures, or another station's too, is left out and noted.
[[nodiscard]] StationCodeFile parse_station_codes(std::string_view text, std::vector<std::string>* notes = nullptr);
[[nodiscard]] std::string station_codes_path(std::string_view route); // a folder's name, or its path
[[nodiscard]] StationCodeFile load_station_codes(const core::Vfs& vfs, std::string_view route, std::vector<std::string>* notes = nullptr);

// Codes by station_key: the file's for those not in `by_key` yet, the railway's before openRTS's.
void add_station_codes(std::map<std::string, std::string>& by_key, const StationCodeFile& file);
// And one of 9 and three figures for each of `stations` that has none still.
void make_station_codes(std::map<std::string, std::string>& by_key, const std::vector<std::string>& stations);

} // namespace openrts::signalling
