#include <openrts/formats/zds_route.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>

#include "cp1251.hpp"

namespace openrts::formats {
namespace {

[[nodiscard]] std::optional<std::string> read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    return zds_text(bytes);
}

[[nodiscard]] std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> out;
    std::string line;
    std::istringstream in(text);
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        out.push_back(std::move(line));
    }
    return out;
}

// Tokens split at tabs and spaces (the .dat files' columns).
[[nodiscard]] std::vector<std::string> columns(const std::string& line) {
    std::vector<std::string> out;
    std::string token;
    for (const char c : line) {
        if (c == '\t' || c == ' ' || c == ';') {
            if (!token.empty()) out.push_back(std::move(token));
            token.clear();
        } else {
            token.push_back(c);
        }
    }
    if (!token.empty()) out.push_back(std::move(token));
    return out;
}

// A line of tab-separated fields where an empty one counts (svetofor*.dat:
// "560<TAB>ab_entr<TAB>Ч<TAB><TAB>signal_enterN", no flag, a model; ZDS's
// docs, routes/signals); each field trimmed. A line without a tab: as
// columns() (spaces).
[[nodiscard]] std::vector<std::string> tab_columns(const std::string& line) {
    if (line.find('\t') == std::string::npos) return columns(line);
    std::vector<std::string> out;
    std::size_t at = 0;
    while (true) {
        const auto tab = line.find('\t', at);
        auto field = line.substr(at, tab == std::string::npos ? std::string::npos : tab - at);
        const auto a = field.find_first_not_of(" ;");
        const auto b = field.find_last_not_of(" ;");
        out.push_back(a == std::string::npos ? std::string{} : field.substr(a, b - a + 1));
        if (tab == std::string::npos) break;
        at = tab + 1;
    }
    while (!out.empty() && out.back().empty()) out.pop_back();
    return out;
}

[[nodiscard]] std::optional<long long> integer(const std::string& token) {
    if (token.empty()) return std::nullopt;
    char* end = nullptr;
    const long long value = std::strtoll(token.c_str(), &end, 10);
    if (end == token.c_str() || *end != '\0') return std::nullopt;
    return value;
}

[[nodiscard]] std::optional<double> number(const std::string& token) {
    if (token.empty()) return std::nullopt;
    char* end = nullptr;
    const double value = std::strtod(token.c_str(), &end);
    if (end == token.c_str() || *end != '\0') return std::nullopt;
    return value;
}

// route1.trk / route2.trk: "x1,y1,z1,x2,y2,z2,prev,next,command,voltage,ordinate;".
void read_track(const std::filesystem::path& path, std::vector<ZdsTrackElement>& out, ZdsRoute& route) {
    const auto text = read_text(path);
    if (!text) {
        route.error = "no " + path.filename().string();
        return;
    }
    std::size_t number_of_line = 0;
    for (auto line : lines_of(*text)) {
        ++number_of_line;
        while (!line.empty() && (line.back() == ';' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.empty()) continue;
        std::vector<std::string> fields;
        std::string field;
        for (const char c : line) {
            if (c == ',') {
                fields.push_back(field);
                field.clear();
            } else if (c != ' ' && c != '\t') {
                field.push_back(c);
            }
        }
        fields.push_back(field);
        if (fields.size() < 11) {
            route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": " +
                                     std::to_string(fields.size()) + " fields, 11 wanted");
            continue;
        }
        ZdsTrackElement e;
        double* targets[] = {&e.begin.x, &e.begin.y, &e.begin.z, &e.end.x, &e.end.y, &e.end.z};
        bool good = true;
        for (std::size_t k = 0; k < 6; ++k) {
            const auto v = number(fields[k]);
            if (!v) good = false;
            else *targets[k] = *v;
        }
        const auto previous = integer(fields[6]);
        const auto next = integer(fields[7]);
        const auto voltage = integer(fields[9]);
        const auto ordinate = number(fields[10]);
        if (!good || !previous || !next) {
            route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": not a track element");
            continue;
        }
        e.previous = static_cast<std::int32_t>(*previous);
        e.next = static_cast<std::int32_t>(*next);
        e.command = fields[8];
        e.voltage = voltage ? static_cast<std::int32_t>(*voltage) : 0;
        // Some routes give the picket negative (RRS's converter takes it
        // as positive too).
        e.ordinate = ordinate ? static_cast<std::int64_t>(std::llround(std::abs(*ordinate))) : 0;
        out.push_back(std::move(e));
    }
    if (out.empty() && route.error.empty()) route.error = path.filename().string() + ": no track elements";
}

void read_branches(const std::filesystem::path& path, const std::size_t elements, std::vector<ZdsBranch>& out, ZdsRoute& route) {
    const auto text = read_text(path);
    if (!text) return; // a route without side tracks
    ZdsBranch branch;
    std::string comment;
    std::size_t number_of_line = 0;
    for (const auto& line : lines_of(*text)) {
        ++number_of_line;
        if (line.empty()) continue;
        if (line.front() == ';') {
            comment = line.substr(1);
            while (!comment.empty() && (comment.front() == ' ' || comment.front() == '\t')) comment.erase(0, 1);
            continue;
        }
        const auto tokens = columns(line);
        if (tokens.size() < 2) continue;
        if (tokens[0] == "sh_sig") {
            // A shunting signal of the side track just given (or the one
            // being given).
            const auto element = tokens.size() > 1 ? integer(tokens[1]) : std::nullopt;
            const auto offset = tokens.size() > 2 ? number(tokens[2]) : std::nullopt;
            ZdsBranch* owner = !branch.points.empty() ? &branch : !out.empty() ? &out.back() : nullptr;
            if (!element || *element < 1 || static_cast<std::size_t>(*element) > elements || !owner) {
                route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": skipped (" + line + ")");
                continue;
            }
            owner->shunting.push_back({.element = static_cast<std::int32_t>(*element - 1),
                                       .offset = offset.value_or(0.0),
                                       .liter = tokens.size() > 3 ? tokens[3] : std::string()});
            continue;
        }
        const auto element = integer(tokens[0]);
        const auto offset = number(tokens[1]);
        if (!element || !offset || *element < 1 || static_cast<std::size_t>(*element) > elements || std::abs(*offset) > 100.0) {
            route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": skipped (" + line + ")");
            continue;
        }
        ZdsBranchPoint point{.element = static_cast<std::int32_t>(*element - 1), .offset = std::abs(*offset) < 0.01 ? 0.0 : *offset};
        if (tokens.size() > 2) point.signal = tokens[2];
        if (tokens.size() > 3) point.special = tokens[3];
        if (branch.points.empty()) branch.comment = comment;
        // The same element again after a point off the main: it replaces
        // that point (RRS's converter reads it so).
        if (!branch.points.empty() && branch.points.back().element == point.element && branch.points.back().offset != 0.0) {
            branch.points.back().offset = point.offset;
            if (!point.signal.empty()) {
                branch.points.back().signal = point.signal;
                branch.points.back().special = point.special;
            }
        } else {
            branch.points.push_back(std::move(point));
        }
        if (branch.points.back().offset == 0.0) {
            if (branch.points.size() >= 2) {
                out.push_back(std::move(branch));
            } else {
                route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": a side track that ends where it starts");
            }
            branch = {};
            comment.clear();
        }
    }
    if (!branch.points.empty()) {
        route.warnings.push_back(path.filename().string() + ": the last side track does not come back to the main track (taken as it is)");
        out.push_back(std::move(branch));
    }
}

void read_signals(const std::filesystem::path& path, const std::size_t elements, std::vector<ZdsSignal>& out, ZdsRoute& route) {
    const auto text = read_text(path);
    if (!text) return;
    std::size_t number_of_line = 0;
    for (const auto& line : lines_of(*text)) {
        ++number_of_line;
        if (line.empty() || line.front() == ';') continue;
        const auto tokens = tab_columns(line);
        if (tokens.size() < 2) continue;
        const auto element = integer(tokens[0]);
        if (!element || *element < 1 || static_cast<std::size_t>(*element) > elements) {
            route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": skipped (" + line + ")");
            continue;
        }
        ZdsSignal s{.element = static_cast<std::int32_t>(*element - 1), .type = tokens[1]};
        // ab_enter / ab_route: the same as ab_entr / ab_rout.
        if (s.type.size() >= 5 && s.type.ends_with("enter")) s.type.erase(s.type.size() - 2, 1);
        if (s.type.size() >= 5 && s.type.ends_with("route")) s.type.pop_back();
        if (tokens.size() > 2) s.liter = tokens[2];
        if (tokens.size() > 3) s.flag = tokens[3];
        if (tokens.size() > 4) s.model = tokens[4];
        out.push_back(std::move(s));
    }
}

void read_speeds(const std::filesystem::path& path, const std::size_t elements, std::vector<ZdsSpeed>& out, ZdsRoute& route) {
    const auto text = read_text(path);
    if (!text) return;
    std::size_t number_of_line = 0;
    for (const auto& line : lines_of(*text)) {
        ++number_of_line;
        if (line.empty() || line.front() == ';') continue;
        const auto tokens = columns(line);
        if (tokens.size() < 3) continue;
        const auto from = integer(tokens[0]);
        const auto to = integer(tokens[1]);
        const auto kmh = number(tokens[2]);
        if (!from || !to || !kmh || *from < 1 || *to < 1 || elements == 0) {
            route.warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": skipped (" + line + ")");
            continue;
        }
        // An end past the route (a range written for a longer version of it)
        // cut to the route.
        const auto cut = [&](const long long v) { return static_cast<std::int32_t>((std::min)(static_cast<std::size_t>(v), elements) - 1); };
        std::string note;
        for (std::size_t k = 3; k < tokens.size(); ++k) note += (k > 3 ? " " : "") + tokens[k];
        out.push_back({.from = cut(*from), .to = cut(*to), .kmh = *kmh, .note = std::move(note)});
    }
}

// The station list: the language's, else the plain one, else any. With
// `emu`, the electric trains' list (start_kilometers_EMU_<language>.dat),
// which has the stopping points as well.
[[nodiscard]] std::optional<std::filesystem::path> stations_file(const std::filesystem::path& folder, const std::string_view language,
                                                                 const bool emu = false) {
    std::error_code ec;
    const std::string base = emu ? "start_kilometers_EMU" : "start_kilometers";
    const auto named = folder / (base + "_" + std::string(language) + ".dat");
    if (std::filesystem::exists(named, ec)) return named;
    const auto plain = folder / (base + ".dat");
    if (std::filesystem::exists(plain, ec)) return plain;
    std::optional<std::filesystem::path> any;
    for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
        const auto name = entry.path().filename().string();
        const bool is_emu = name.find("_EMU") != std::string::npos;
        if (name.starts_with(base + "_") && name.ends_with(".dat") && is_emu == emu) {
            if (!any || name < any->filename().string()) any = entry.path();
        }
    }
    return any;
}

void read_stations(const std::filesystem::path& path, const ZdsRoute& route, std::vector<ZdsStation>& out, std::vector<std::string>& warnings) {
    const auto text = read_text(path);
    if (!text) return;
    std::size_t number_of_line = 0;
    for (const auto& line : lines_of(*text)) {
        ++number_of_line;
        if (line.empty() || line.front() == ';') continue;
        auto tokens = columns(line);
        if (tokens.size() < 3) continue;
        // The name may have spaces: the last two columns are the elements.
        const auto backward = integer(tokens.back());
        const auto forward = integer(tokens[tokens.size() - 2]);
        if (!forward || !backward) {
            warnings.push_back(path.filename().string() + ":" + std::to_string(number_of_line) + ": skipped (" + line + ")");
            continue;
        }
        std::string name;
        for (std::size_t k = 0; k + 2 < tokens.size(); ++k) name += (k ? " " : "") + tokens[k];
        const auto clamp = [](const long long v, const std::size_t n) {
            return static_cast<std::int32_t>(n == 0 ? 0 : (std::max)(0LL, (std::min)(v - 1, static_cast<long long>(n) - 1)));
        };
        out.push_back({.name = std::move(name), .forward = clamp(*forward, route.tracks[0].size()), .backward = clamp(*backward, route.tracks[1].size())});
    }
}

} // namespace

std::string zds_text(const std::string_view bytes) {
    return detail::valid_utf8(bytes) ? std::string(bytes) : detail::cp1251_to_utf8(bytes);
}

ZdsRoute load_zds_route(const std::filesystem::path& folder, const std::string_view language) {
    ZdsRoute route;
    route.name = folder.filename().string();
    read_track(folder / "route1.trk", route.tracks[0], route);
    if (!route.ok()) return route;
    read_track(folder / "route2.trk", route.tracks[1], route);
    if (!route.ok()) return route;
    for (int t = 0; t < 2; ++t) {
        const auto suffix = std::to_string(t + 1);
        const auto n = route.tracks[static_cast<std::size_t>(t)].size();
        read_branches(folder / ("branch_tracks" + suffix + ".dat"), n, route.branches[static_cast<std::size_t>(t)], route);
        read_signals(folder / ("svetofor" + suffix + ".dat"), n, route.signals[static_cast<std::size_t>(t)], route);
        read_speeds(folder / ("speeds" + suffix + ".dat"), n, route.speeds[static_cast<std::size_t>(t)], route);
    }
    if (const auto stations = stations_file(folder, language)) read_stations(*stations, route, route.stations, route.warnings);
    // The stopping points (з.п., о.п.): only in the electric trains' list,
    // which repeats the stations (testers 2026-12-03: the converted routes
    // had no stopping points in F6 and the track control).
    if (const auto emu = stations_file(folder, language, true)) {
        std::vector<ZdsStation> all;
        read_stations(*emu, route, all, route.warnings);
        const bool had = !route.stations.empty();
        for (auto& point : all) {
            const bool known = std::any_of(route.stations.begin(), route.stations.end(), [&](const ZdsStation& s) {
                return s.name == point.name || s.forward == point.forward;
            });
            if (known) continue;
            point.stop = had;
            route.stations.push_back(std::move(point));
        }
        std::stable_sort(route.stations.begin(), route.stations.end(),
                         [](const ZdsStation& a, const ZdsStation& b) { return a.forward < b.forward; });
    }
    return route;
}

} // namespace openrts::formats
