#pragma once

// A map's signalling file (docs/signalling-file.md): ROUTES/<route>/signalling.json5, of the map or of a mod over it.
// What its author says of the map's signalling beside what openRTS derives of the map by itself. For now it does one
// thing: it names the zones where the signals' lights are lit by the interlocking and not by the map's scripts
// (server/src/signalling_lights.cpp). Its other sections are read and checked and say in the journal that they have no
// effect yet. No file: nothing is other than without this program part.
//
//   {
//     format: "openrts.signalling", version: 1,
//     profile: "cis",
//     base: { tdb: "sha1:…", world: "sha1:…", sigcfg: "sha1:…" },
//     zones: [ { name: "Полигон", stations: ["Титаровка", "Ведмидивка"],
//                tracks: ["Титаровка — Ведмидивка:I", "Титаровка — Ведмидивка:II"] } ],
//   }
//
// openRTS's own corrections of the installed maps (route_corrections.hpp, packs/signalling) are another thing: what
// openRTS says of maps it does not own. They lie in GLOBAL/OPENRTS/SIGNALLING and stay as they are.

#include <openrts/signalling/infrastructure.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace openrts::core {
class Vfs;
class VirtualPath;
}

namespace openrts::signalling {

// The files of the map the author had, each as "sha1:" and 40 hex digits.
struct SignallingBase {
    std::string tdb;    // the route's track database
    std::string world;  // the files of its WORLD folder: of the list of their names and hashes
    std::string sigcfg; // sigcfg.dat
    friend bool operator==(const SignallingBase&, const SignallingBase&) = default;
};

struct SignallingFile {
    struct Zone {
        std::string name;
        std::vector<std::string> stations;
        std::vector<std::string> tracks; // "Титаровка — Ведмидивка:I"
        int line = 0;
        friend bool operator==(const Zone&, const Zone&) = default;
    };
    std::string profile;
    SignallingBase base;
    std::vector<Zone> zones;
    // What it has besides: said in the journal (a section with no effect yet, a word not known), in the interface's
    // language.
    std::vector<std::string> notes;
    std::string hash; // of the file's text
};

// The file's text read. None when anything is wrong with it, and `errors` says what, all of it, each with its line.
[[nodiscard]] std::optional<SignallingFile> parse_signalling_file(std::string_view text, std::vector<std::string>& errors);
// Where route folder `route` ("ROUTES/Kuban_RTS") has it.
[[nodiscard]] std::string signalling_file_path(std::string_view route);
// Route `route`'s file; none without one, or with a wrong one (`errors`).
[[nodiscard]] std::optional<SignallingFile> load_signalling_file(const core::Vfs& vfs, const core::VirtualPath& route, std::vector<std::string>& errors);

// The installed map's own.
[[nodiscard]] SignallingBase signalling_base(const core::Vfs& vfs, const core::VirtualPath& route);
// What of the map is not what the file was made for, a line each: it is said and nothing more, as the zones are named by
// stations and tracks.
[[nodiscard]] std::vector<std::string> base_differences(const SignallingBase& file, const SignallingBase& map);

// A zone on the line: its stations, its tracks of stretches, their signals.
struct SignallingZone {
    std::string name;
    std::vector<StationId> stations;
    std::vector<std::pair<StretchId, std::uint8_t>> tracks;
    std::vector<SignalId> signals; // in the line's order
};
// A station whole, or one track of a stretch. A zone that names anything this map has not is left out, and `notes`
// says what: a zone cut short would have other borders than its author meant.
[[nodiscard]] std::vector<SignallingZone> resolve_zones(const SignallingFile& file, const Infrastructure& in, std::vector<std::string>& notes);

} // namespace openrts::signalling
