#include "convert.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <optional>
#include <set>
#include <sstream>

#include <openrts/core/core.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/zds_route.hpp>

#include "layout.hpp"
#include "route_writer.hpp"
#include "signal_set.hpp"

namespace openrts::zds {
namespace {

namespace fs = std::filesystem;

[[nodiscard]] std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

[[nodiscard]] std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return {text.begin(), text.end()};
}

[[nodiscard]] fs::path from_utf8(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

// A child folder whatever its letters' case (ROUTES, Routes).
[[nodiscard]] std::optional<fs::path> child(const fs::path& folder, const std::string& name) {
    std::error_code error;
    if (fs::is_directory(folder / name, error)) return folder / name;
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        if (entry.is_directory(error) && lower(utf8(entry.path().filename())) == lower(name)) return entry.path();
    }
    return std::nullopt;
}

} // namespace

std::vector<EnvironmentSource> environment_routes(const fs::path& rts_root) {
    std::vector<EnvironmentSource> out;
    const auto routes = child(rts_root, "ROUTES");
    if (!routes) return out;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(*routes, error)) {
        if (!entry.is_directory(error) || !child(entry.path(), "ENVFILES")) continue;
        const auto definition = formats::load_route_definition(entry.path());
        if (!definition.ok() || definition.environments.empty()) continue;
        out.push_back({utf8(entry.path().filename()), entry.path()});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return lower(a.name) < lower(b.name); });
    return out;
}

fs::path mod_routes_folder(const fs::path& rts_root) {
    const auto mods = child(rts_root, "MODS_OPENRTS").value_or(rts_root / "MODS_OPENRTS");
    return child(mods, mod_name).value_or(mods / mod_name) / "ROUTES";
}

bool register_mod(const fs::path& rts_root, std::string& error) {
    const auto file = rts_root / "openrts.ini";
    std::string text;
    {
        std::ifstream in(file, std::ios::binary);
        if (in) text.assign(std::istreambuf_iterator<char>(in), {});
    }
    // Already listed: a line of [Mods] naming it (bare or "n = name").
    std::istringstream lines(text);
    std::string line, section;
    bool listed = false, has_mods = false;
    const auto trim = [](std::string s) {
        const auto a = s.find_first_not_of(" \t\r\n\xEF\xBB\xBF");
        if (a == std::string::npos) return std::string();
        const auto b = s.find_last_not_of(" \t\r\n");
        return s.substr(a, b - a + 1);
    };
    while (std::getline(lines, line)) {
        auto t = trim(line.substr(0, line.find(';')));
        if (t.empty()) continue;
        if (t.front() == '[' && t.back() == ']') {
            section = lower(trim(t.substr(1, t.size() - 2)));
            has_mods = has_mods || section == "mods";
            continue;
        }
        if (section != "mods") continue;
        if (const auto equals = t.find('='); equals != std::string::npos) t = trim(t.substr(equals + 1));
        listed = listed || lower(t) == mod_name;
    }
    if (listed) return true;
    const std::string newline = text.find("\r\n") != std::string::npos || text.empty() ? "\r\n" : "\n";
    if (!text.empty() && text.back() != '\n') text += newline;
    if (!has_mods) {
        text += "[Mods]" + newline + mod_name + newline;
    } else {
        // Right after the [Mods] header: the converted routes first in the
        // load order, so a mod of the same route's name wins.
        std::string out;
        std::istringstream again(text);
        bool added = false;
        while (std::getline(again, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            out += line + newline;
            if (!added && lower(trim(line)) == "[mods]") {
                out += std::string(mod_name) + newline;
                added = true;
            }
        }
        text = out;
    }
    std::ofstream out(file, std::ios::binary);
    out << text;
    if (!out) {
        error = "cannot write " + utf8(file);
        return false;
    }
    return true;
}

Existing existing_route(const fs::path& folder) {
    std::error_code error;
    if (!fs::exists(folder, error)) return Existing::none;
    return fs::exists(folder / source_file, error) ? Existing::converted : Existing::other;
}

std::string default_route_id(const std::string& zds_name) {
    std::string id = "ZDS-" + zds_name;
    for (auto& c : id)
        if (c == ' ') c = '_';
    return id;
}

ConvertResult convert(const ConvertRequest& request) {
    ConvertResult result;
    const auto route = formats::load_zds_route(request.source.folder, request.language);
    if (!route.ok()) {
        result.error = utf8(request.source.folder) + ": " + route.error;
        return result;
    }
    if (request.route_id.empty() || request.route_id.find_first_of("\\/:*?\"<>|") != std::string::npos) {
        result.error = "the route's folder name is empty or has a character a folder cannot have";
        return result;
    }
    if (lower(request.route_id) == lower(general_route_id)) {
        result.error = std::string(general_route_id) + " is the game's content's folder: give the route another name";
        return result;
    }
    const auto layout = lay_out(route);
    const auto folder = request.routes_folder / from_utf8(request.route_id);
    result.folder = folder;
    switch (existing_route(folder)) {
    case Existing::none:
        break;
    case Existing::converted: {
        // The converter's own route: made again from scratch (an old place's
        // world files would stay otherwise).
        std::error_code error;
        fs::remove_all(folder, error);
        if (error) {
            result.error = "cannot remove the old " + utf8(folder) + ": " + error.message();
            return result;
        }
        result.lines.push_back("the route made before was replaced");
        result.replaced = true;
        break;
    }
    case Existing::other:
        result.error = utf8(folder) + " is there and is not a route the converter made: give another folder name";
        return result;
    }

    // The game's library once for every route (ZDS_General beside them):
    // made first when it is not there or is of another ZDS build.
    GeneralContent library;
    const bool shared = request.scenery && request.shared_library && request.textures == TextureTarget::openrts && !request.game_folder.empty();
    if (shared) {
        library = load_general_content(request.routes_folder);
        if (!library.ok() || library.steam_build != request.steam_build || library.target != request.textures) {
            const auto made = convert_general_content({.game_folder = request.game_folder,
                                                       .routes_folder = request.routes_folder,
                                                       .steam_build = request.steam_build,
                                                       .target = request.textures,
                                                       .progress =
                                                           [&](const std::string& stage, const double fraction) {
                                                               if (request.progress) request.progress("game content: " + stage, fraction);
                                                           }});
            if (!made.ok()) {
                result.error = "the game's content: " + made.error;
                return result;
            }
            result.library_converted = true;
            result.library_shapes = made.shapes;
            result.library_textures = made.textures + made.night_textures;
            result.lines.push_back("the game's content into " + utf8(request.routes_folder / general_route_id) + ": " + std::to_string(made.objects) +
                                   " types, " + std::to_string(made.shapes) + " shapes, " + std::to_string(made.textures) + " textures, " +
                                   std::to_string(made.lamps) + " lamps");
            library = load_general_content(request.routes_folder);
        }
        if (!library.ok()) result.lines.push_back("the game's content: " + library.error + " (the route takes what it uses itself)");
    }

    // The scenery first (it is most of the work: the textures), then the
    // route with its objects in the world files.
    SceneryResult scenery;
    // ZDS's own signal models with the scenery (signal_set.hpp).
    const auto records = request.signals ? signal_records(route) : std::set<std::string>{};
    if (request.scenery) {
        scenery = convert_scenery({.zds_folder = request.source.folder,
                                   .game_folder = request.game_folder,
                                   .route_folder = folder,
                                   .target = request.textures,
                                   .general = shared && library.ok() ? &library : nullptr,
                                   .extra_types = {records.begin(), records.end()},
                                   .progress = request.progress});
        if (!scenery.ok()) {
            result.error = "the scenery: " + scenery.error;
            return result;
        }
    }
    if (request.progress) request.progress("the track database and the world files", 0.995);
    RouteWriteOptions options{.routes_folder = request.routes_folder, .route_id = request.route_id, .name = request.name};
    options.origin_tile_x = request.origin.x;
    options.origin_tile_z = request.origin.z;
    options.environment_from = request.environment_from;
    // ZDS's own track models replace RTS's dynamic track (the track
    // database is the same either way).
    options.dynamic_track = request.dynamic_track || !request.scenery;
    if (request.scenery) options.scenery = &scenery.placements;
    if (scenery.general_objects > 0) options.mount_routes.push_back(general_route_id);
    // The signals: ZDS's own models lit by their configs; without the
    // scenery (no models), an installed RTS route's set.
    SignalSet signals;
    if (request.signals) {
        if (request.scenery && !scenery.type_shapes.empty()) {
            std::vector<std::string> notes;
            // The glow of the RTS route's signals (Kuban_RTS's), else of the
            // one the sky came from.
            auto light = request.signals_from.empty() ? fs::path{} : signal_light_texture(request.signals_from);
            if (light.empty() && !request.environment_from.empty()) light = signal_light_texture(request.environment_from);
            // The records' shapes: the extra types', and the map's signal
            // models' (their placements').
            auto shapes = scenery.type_shapes;
            for (const auto& placement : scenery.placements)
                if (scenery.type_configs.contains(placement.source)) shapes.emplace(placement.source, placement.shape);
            signals = zds_signal_set(route, shapes, scenery.type_configs, light, notes);
            for (const auto& note : notes) result.lines.push_back(note);
        }
        if (!signals.zds()) {
            signals = request.signals_from.empty() ? SignalSet{.error = "no RTS route with a signal set given"} : signal_set(request.signals_from);
        }
        if (signals.ok()) options.signals = &signals;
        else result.lines.push_back("no signals: " + signals.error);
    }
    const auto written = write_route(route, layout, options);
    if (!written.error.empty()) {
        result.error = written.error;
        return result;
    }
    if (options.signals) {
        std::vector<std::string> notes;
        if (!copy_signal_set(signals, folder, notes)) notes.push_back("the signal set was not copied whole");
        for (const auto& note : notes) result.lines.push_back(note);
        result.lines.push_back(signals.zds() ? "ZDS's own signal models, lit by their configs (" + std::to_string(signals.zds_styles.size()) + " kinds)"
                                             : "signals of " + utf8(signals.from.filename()) + " (sigcfg.dat, sigscr.dat, their shapes and images)");
    }
    result.signals = written.signals;
    result.speed_posts = written.speed_posts;
    result.platforms = written.platforms;
    if (request.scenery) {
        result.statics = written.statics;
        result.shapes = scenery.shapes;
        result.textures = scenery.textures + scenery.night_textures;
        result.bc1_textures = scenery.texture_formats.contains("DXT1") ? scenery.texture_formats.at("DXT1") : 0;
        result.bc7_textures = scenery.texture_formats.contains("BC7") ? scenery.texture_formats.at("BC7") : 0;
        result.left_out = scenery.unknown_types;
        result.lamps = scenery.lamps;
        result.shared_objects = scenery.general_objects;
        result.source_bytes = scenery.source_bytes;
        result.ace_bytes = scenery.ace_bytes;
        result.texture_report = scenery.texture_report;
        std::string formats_text;
        for (const auto& [name, count] : scenery.texture_formats) formats_text += (formats_text.empty() ? "" : ", ") + std::to_string(count) + " " + name;
        result.lines.push_back(std::to_string(written.statics) + " objects of route1.map, " + std::to_string(scenery.shapes) + " shapes, " +
                               std::to_string(scenery.textures) + " textures (" + formats_text + ") and " + std::to_string(scenery.night_textures) +
                               " night ones: " + std::to_string(scenery.source_bytes / 1048576) + " MB of images in " +
                               std::to_string(scenery.ace_bytes / 1048576) + " MB");
        if (scenery.lamps > 0) result.lines.push_back(std::to_string(scenery.lamps) + " lamps lighting at night");
        if (scenery.general_objects > 0)
            result.lines.push_back(std::to_string(scenery.general_objects) + " objects from the game's content (" + general_route_id + ", mounted by the route)");
        for (const auto& note : scenery.notes) result.lines.push_back(note);
    }
    // What it was made from: a network game needs everyone's route made from
    // the same ZDS build for the same place.
    {
        std::ofstream file(folder / source_file, std::ios::binary);
        file << "route " << route.name << "\nsteam-app " << zds_app_id << "\nsteam-build " << request.steam_build << "\n";
        if (!request.source.workshop_item.empty()) file << "workshop-item " << request.source.workshop_item << "\n";
        file << "place " << request.place << "\ntile " << request.origin.x << " " << request.origin.z << "\n";
        if (!request.environment_from.empty()) file << "environment " << utf8(request.environment_from.filename()) << "\n";
        file << "converter openRTS " << core::version() << "\n";
    }
    for (std::size_t t = 0; t < 2; ++t) {
        result.elements[t] = route.tracks[t].size();
        result.length[t] = layout.length[t];
        result.lines.push_back("track " + std::to_string(t + 1) + ": " + std::to_string(route.tracks[t].size()) + " elements, " +
                               std::to_string(std::lround(layout.length[t])) + " m");
    }
    result.lines.push_back(std::to_string(written.nodes) + " track nodes, " + std::to_string(written.sections) + " sections, " +
                           std::to_string(written.objects) + " objects in " + std::to_string(written.world_files) + " world files");
    for (const auto& note : written.notes) result.lines.push_back(note);
    result.nodes = written.nodes;
    result.sections = written.sections;
    result.objects = written.objects;
    result.world_files = written.world_files;
    result.junctions = written.junctions;
    result.skipped_lines = route.warnings.size();
    if (!route.warnings.empty()) result.lines.push_back(std::to_string(route.warnings.size()) + " lines of the ZDS files skipped");
    return result;
}

} // namespace openrts::zds
