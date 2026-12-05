#pragma once

// One conversion, as the command line and the window run it: a ZDS route
// read, laid out and written as an RTS route where it is asked for, with the
// sky of an installed RTS route and the place on the MSTS map chosen; the
// route's folder records what it was made from (zds-source.txt).

#include <array>
#include <filesystem>
#include <string>
#include <vector>

#include "location.hpp"
#include "scenery.hpp"
#include "steam.hpp"
#include "textures.hpp"

namespace openrts::zds {

// An installed RTS route whose sky and weather a converted route may take:
// it has ENVFILES and an Environment block in its .trk.
struct EnvironmentSource {
    std::string name;
    std::filesystem::path folder;
};
[[nodiscard]] std::vector<EnvironmentSource> environment_routes(const std::filesystem::path& rts_root);

// The openRTS mod converted routes go to: <RTS>/MODS_OPENRTS/zds_routes,
// listed in <RTS>/openrts.ini's [Mods] (core/installation.cpp mounts it, the
// menu lists its routes). RTS itself does not see it.
inline constexpr const char* mod_name = "zds_routes";
[[nodiscard]] std::filesystem::path mod_routes_folder(const std::filesystem::path& rts_root);
// Adds the mod to openrts.ini once (the file made when there is none).
[[nodiscard]] bool register_mod(const std::filesystem::path& rts_root, std::string& error);

// What is in a route's folder already: nothing, a route the converter made
// (it may be replaced) or something else (left alone).
enum class Existing { none, converted, other };
[[nodiscard]] Existing existing_route(const std::filesystem::path& folder);
inline constexpr const char* source_file = "zds-source.txt";

// "ZDS-" and the route's name, spaces as '_': not an RTS route's folder.
[[nodiscard]] std::string default_route_id(const std::string& zds_name);

struct ConvertRequest {
    RouteSource source;
    std::string language = "Russian";
    std::string steam_build;
    // The game's folder: its library of objects (data/global, data/traffic)
    // the routes' maps name too. Empty: the route's own objects only.
    std::filesystem::path game_folder;
    std::filesystem::path routes_folder; // the route's folder goes in it
    std::string route_id, name;
    std::filesystem::path environment_from; // empty: no sky taken
    // The signals (signal_set.hpp): ZDS's own models lit by their configs,
    // with the scenery; else the set of this installed RTS route
    // (Kuban_RTS's; empty: none). The speed limits and platforms come with
    // the track either way.
    bool signals = true;
    std::filesystem::path signals_from;
    Tile origin{-4963, 14872};              // Kyiv
    std::string place;                      // what the origin is: a place's key or "latitude, longitude"
    // route1.map's objects: the scenery and ZDS's own track (scenery.hpp).
    bool scenery = true;
    // RTS's dynamic track along the track database as well (a check of it;
    // without the scenery it is the only track drawn).
    bool dynamic_track = false;
    // The textures for openRTS (BC1 / BC7) or for RTS too (DXT1 / RGBA).
    TextureTarget textures = TextureTarget::openrts;
    // For openRTS: the game's library from ZDS_General beside the route
    // (converted first when it is not there or is of another ZDS build),
    // the route mounting it; else (and for RTS, which cannot mount) the
    // route takes the library's models and images it uses into its own.
    bool shared_library = true;
    Progress progress;
};

struct ConvertResult {
    std::filesystem::path folder;
    std::vector<std::string> lines; // what was made, notes and warnings
    // The same in numbers (the window says them in its language).
    std::array<std::size_t, 2> elements{};
    std::array<double, 2> length{}; // m
    std::size_t nodes{}, sections{}, objects{}, world_files{}, junctions{}, skipped_lines{};
    std::size_t statics{}, shapes{}, textures{}, bc1_textures{}, bc7_textures{}, left_out{}, lamps{};
    std::size_t shared_objects{};     // placed from ZDS_General
    std::size_t signals{}, speed_posts{}, platforms{};
    bool library_converted = false;   // ZDS_General made (again) first
    bool library_only = false;        // only the game's content was converted (the window's own button)
    std::size_t library_shapes{}, library_textures{};
    std::uintmax_t source_bytes{}, ace_bytes{};
    std::vector<std::string> texture_report; // scenery.hpp's
    bool replaced = false; // a route made before was there
    std::string error;
    [[nodiscard]] bool ok() const noexcept { return error.empty(); }
};

[[nodiscard]] ConvertResult convert(const ConvertRequest& request);

} // namespace openrts::zds
