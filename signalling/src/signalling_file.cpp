// A map's signalling file (include/openrts/signalling/signalling_file.hpp).

#include <openrts/signalling/signalling_file.hpp>

#include <openrts/signalling/canonical.hpp>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/sha1.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <initializer_list>
#include <map>
#include <set>
#include <span>

namespace openrts::signalling {

using core::json5::Value;
using ui::tr;
using ui::trf;

namespace {

constexpr std::string_view format_name = "openrts.signalling";
constexpr int format_number = 1;
constexpr std::string_view track_dash = " — ";

std::string listed(const std::initializer_list<std::string_view> words) {
    std::string text;
    for (const auto w : words) text += (text.empty() ? "" : ", ") + std::string(w);
    return text;
}

struct Reader {
    SignallingFile file;
    std::vector<std::string>& errors;

    void wrong(const Value& at, const std::string& what) { errors.push_back(trf("line %d: %s", at.line, what.c_str())); }
    void note(const Value& at, const std::string& what) { file.notes.push_back(trf("line %d: %s", at.line, what.c_str())); }

    // The members it knows, each once; the others are said.
    void only(const Value& v, const std::string& where, const std::initializer_list<std::string_view> known) {
        std::set<std::string_view> seen;
        for (const auto& [key, value] : v.members) {
            if (!seen.insert(key).second) wrong(value, trf("%s: «%s» is written twice", where.c_str(), key.c_str()));
            else if (std::find(known.begin(), known.end(), key) == known.end())
                note(value, trf("%s: «%s» is not known and is passed over; there are: %s", where.c_str(), key.c_str(), listed(known).c_str()));
        }
    }
    bool object(const Value& v, const std::string& where) {
        if (v.is_object()) return true;
        wrong(v, trf("%s: an object { … } is expected", where.c_str()));
        return false;
    }
    bool array(const Value& v, const std::string& where) {
        if (v.is_array()) return true;
        wrong(v, trf("%s: a list [ … ] is expected", where.c_str()));
        return false;
    }
    bool text(const Value& v, const std::string& where) {
        if (v.is_string() && !v.string.empty()) return true;
        wrong(v, trf("%s: a text in quotes is expected", where.c_str()));
        return false;
    }
    bool flag(const Value& v, const std::string& where) {
        if (v.is_boolean()) return true;
        wrong(v, trf("%s: true or false is expected", where.c_str()));
        return false;
    }
    bool whole(const Value& v, const std::string& where, const int from, const int to) {
        if (v.is_number() && std::floor(v.number) == v.number && v.number >= from && v.number <= to) return true;
        wrong(v, trf("%s: a whole number from %d to %d is expected", where.c_str(), from, to));
        return false;
    }
    bool word(const Value& v, const std::string& where, const std::initializer_list<std::string_view> words) {
        if (v.is_string() && std::find(words.begin(), words.end(), v.string) != words.end()) return true;
        wrong(v, trf("%s: one of these is expected: %s", where.c_str(), listed(words).c_str()));
        return false;
    }
    // Each a text, none twice.
    std::vector<std::string> texts(const Value& v, const std::string& where) {
        std::vector<std::string> out;
        if (!array(v, where)) return out;
        for (const auto& item : v.items) {
            if (!text(item, where)) continue;
            if (std::find(out.begin(), out.end(), item.string) != out.end()) wrong(item, trf("%s: «%s» is written twice", where.c_str(), item.string.c_str()));
            else out.push_back(item.string);
        }
        return out;
    }
    const Value* needed(const Value& v, const char* key) {
        const auto* m = v.find(key);
        if (!m) wrong(v, trf("«%s» is missing", key));
        return m;
    }

    std::string hash_of(const Value& v, const char* key, const std::string& where) {
        const auto* m = v.find(key);
        if (!m) {
            wrong(v, trf("%s: «%s» is missing", where.c_str(), key));
            return {};
        }
        constexpr std::string_view prefix = "sha1:";
        const auto here = where + "." + key;
        if (m->is_string() && m->string.starts_with(prefix) && m->string.size() == prefix.size() + 40 &&
            std::all_of(m->string.begin() + prefix.size(), m->string.end(), [](const char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }))
            return m->string;
        wrong(*m, trf("%s: «sha1:» and 40 digits 0-9, a-f are expected (the server's console gives them: signalling base)", here.c_str()));
        return {};
    }

    void zones(const Value& v) {
        if (!array(v, "zones")) return;
        std::map<std::string, std::string> taken; // by a station or a track: the zone that has it
        std::set<std::string> names;
        for (const auto& z : v.items) {
            if (!object(z, "zones")) continue;
            SignallingFile::Zone zone;
            zone.line = z.line;
            std::string where = "zones";
            if (const auto* name = z.find("name"); !name) wrong(z, trf("%s: «%s» is missing", "zones", "name"));
            else if (text(*name, "zones.name")) {
                zone.name = name->string;
                where = trf("zone «%s»", zone.name.c_str());
                if (!names.insert(zone.name).second) wrong(*name, trf("%s: another zone has this name", where.c_str()));
            }
            only(z, where, {"name", "stations", "tracks"});
            if (const auto* m = z.find("stations")) zone.stations = texts(*m, where + ".stations");
            if (const auto* m = z.find("tracks")) {
                zone.tracks = texts(*m, where + ".tracks");
                for (const auto& t : zone.tracks)
                    if (const auto dash = t.find(track_dash), colon = t.rfind(':'); dash == std::string::npos || dash == 0 || colon == std::string::npos || colon < dash || colon + 1 == t.size())
                        wrong(*m, trf("%s: a stretch's track is written «<station> — <station>:<track>», and here is «%s»", where.c_str(), t.c_str()));
            }
            if (zone.stations.empty() && zone.tracks.empty()) wrong(z, trf("%s: there is neither a station nor a stretch's track", where.c_str()));
            for (const auto* list : {&zone.stations, &zone.tracks})
                for (const auto& one : *list)
                    if (const auto [at, fresh] = taken.emplace(one, zone.name); !fresh && at->second != zone.name)
                        wrong(z, trf("%s: «%s» is in zone «%s» already", where.c_str(), one.c_str(), at->second.c_str()));
            file.zones.push_back(std::move(zone));
        }
    }

    // --- The sections with no effect yet: their form alone.

    // An edit of what openRTS derived: { set: …, was: … }, `was` the value it stands in for.
    void edit(const Value& v, const std::string& where, const auto& check) {
        if (!object(v, where)) return;
        only(v, where, {"set", "was"});
        for (const char* key : {"set", "was"}) {
            const auto* m = v.find(key);
            if (!m) wrong(v, trf("%s: «%s» is missing", where.c_str(), key));
            else if (!m->is_null()) check(*m, where + "." + key);
        }
    }
    void stations(const Value& v) {
        if (!object(v, "stations")) return;
        for (const auto& [name, s] : v.members) {
            const auto where = trf("stations «%s»", name.c_str());
            if (!object(s, where)) continue;
            only(s, where, {"esr", "tracks"});
            if (const auto* m = s.find("esr")) (void)text(*m, where + ".esr");
            const auto* tracks = s.find("tracks");
            if (!tracks || !object(*tracks, where + ".tracks")) continue;
            for (const auto& [number, t] : tracks->members) {
                const auto here = where + ".tracks «" + number + "»";
                if (!object(t, here)) continue;
                only(t, here, {"coded", "use"});
                if (const auto* m = t.find("coded")) (void)flag(*m, here + ".coded");
                if (const auto* m = t.find("use"); m && array(*m, here + ".use"))
                    for (const auto& u : m->items) (void)word(u, here + ".use", {"freight", "passenger", "suburban", "shunting"});
            }
        }
    }
    void signals(const Value& v) {
        if (!object(v, "signals")) return;
        for (const auto& [key, s] : v.members) {
            const auto where = trf("signals «%s»", key.c_str());
            std::int64_t part[3]{};
            const char* at = key.data();
            const char* const end = at + key.size();
            bool ok = true;
            for (int i = 0; i < 3 && ok; ++i) {
                const auto r = std::from_chars(at, end, part[i]);
                ok = r.ec == std::errc{} && (i == 2 ? r.ptr == end : r.ptr != end && *r.ptr == (i == 0 ? ',' : '#'));
                at = r.ptr + 1;
            }
            if (!ok || part[2] < 0) wrong(s, trf("%s: a signal is named by its object in the world: «<tile x>,<tile z>#<number>»", where.c_str()));
            if (!object(s, where)) continue;
            only(s, where, {"functions"});
            if (const auto* m = s.find("functions"))
                edit(*m, where + ".functions", [&](const Value& list, const std::string& here) {
                    if (array(list, here))
                        for (const auto& f : list.items) (void)word(f, here, {"entry", "exit", "route", "block", "shunting"});
                });
        }
    }
    void routes(const Value& v) {
        if (!object(v, "routes")) return;
        for (const auto& [key, r] : v.members) {
            const auto where = trf("routes «%s»", key.c_str());
            if (key.find(':') == std::string::npos) wrong(r, trf("%s: a route is written «<station>:<route>»", where.c_str()));
            if (!object(r, where)) continue;
            only(r, where, {"speed", "flank"});
            if (const auto* m = r.find("speed")) edit(*m, where + ".speed", [&](const Value& n, const std::string& here) { (void)whole(n, here, 5, 400); });
            const auto* flank = r.find("flank");
            if (!flank || !object(*flank, where + ".flank")) continue;
            only(*flank, where + ".flank", {"add", "remove"});
            for (const char* list : {"add", "remove"}) {
                const auto* m = flank->find(list);
                const auto here = where + ".flank." + list;
                if (!m || !array(*m, here)) continue;
                for (const auto& one : m->items) {
                    if (!object(one, here)) continue;
                    only(one, here, {"switch", "at"});
                    if (const auto* s = one.find("switch")) (void)text(*s, here + ".switch");
                    else wrong(one, trf("%s: «%s» is missing", here.c_str(), "switch"));
                    if (const auto* s = one.find("at")) (void)word(*s, here + ".at", {"plus", "minus"});
                    else wrong(one, trf("%s: «%s» is missing", here.c_str(), "at"));
                }
            }
        }
    }
    void stretches(const Value& v) {
        if (!object(v, "stretches")) return;
        for (const auto& [key, s] : v.members) {
            const auto where = trf("stretches «%s»", key.c_str());
            if (key.find(track_dash) == std::string::npos) wrong(s, trf("%s: a stretch is written «<station> — <station>»", where.c_str()));
            if (!object(s, where)) continue;
            only(s, where, {"block", "one_way"});
            if (const auto* m = s.find("block")) (void)word(*m, where + ".block", {"ab3", "ab4", "also", "pab"});
            if (const auto* m = s.find("one_way")) (void)flag(*m, where + ".one_way");
        }
    }

    void read(const Value& root) {
        if (!root.is_object()) {
            errors.push_back(tr("the file is not an object { … }"));
            return;
        }
        // Another program's file, or a newer one, is not told of its every line.
        const auto* format = root.find("format");
        const auto* version = root.find("version");
        if (!format || !format->is_string() || format->string != format_name) {
            wrong(format ? *format : root, trf("format: «%s» is expected", std::string(format_name).c_str()));
            return;
        }
        if (!version || !version->is_number() || version->number != format_number) {
            wrong(version ? *version : root, trf("version: this openRTS reads version %d", format_number));
            return;
        }
        only(root, tr("the file"), {"format", "version", "profile", "base", "zones", "stations", "signals", "routes", "stretches", "hidden_doubts"});
        if (const auto* m = needed(root, "profile"); m && word(*m, "profile", {"cis"})) file.profile = m->string;
        if (const auto* m = needed(root, "base"); m && object(*m, "base")) {
            only(*m, "base", {"tdb", "world", "sigcfg"});
            file.base = {hash_of(*m, "tdb", "base"), hash_of(*m, "world", "base"), hash_of(*m, "sigcfg", "base")};
        }
        if (const auto* m = needed(root, "zones")) zones(*m);
        const auto later = [&](const char* key, const auto& check) {
            const auto* m = root.find(key);
            if (!m) return;
            check(*m);
            if (!m->items.empty() || !m->members.empty()) note(*m, trf("«%s» is read and has no effect yet", key));
        };
        later("stations", [&](const Value& v) { stations(v); });
        later("signals", [&](const Value& v) { signals(v); });
        later("routes", [&](const Value& v) { routes(v); });
        later("stretches", [&](const Value& v) { stretches(v); });
        later("hidden_doubts", [&](const Value& v) { (void)texts(v, "hidden_doubts"); });
    }
};

std::string hash_line(const std::string& hex) { return "sha1:" + hex; }

} // namespace

std::optional<SignallingFile> parse_signalling_file(const std::string_view text, std::vector<std::string>& errors) {
    const auto before = errors.size();
    const auto parsed = core::json5::parse(text);
    if (!parsed.ok()) {
        errors.push_back(trf("line %d: %s", parsed.line, parsed.error.c_str()));
        return std::nullopt;
    }
    Reader reader{{}, errors};
    reader.read(*parsed.value);
    if (errors.size() != before) return std::nullopt;
    reader.file.hash = hash_text(text);
    return std::move(reader.file);
}

std::string signalling_file_path(const std::string_view route) { return std::string(route) + "/signalling.json5"; }

std::optional<SignallingFile> load_signalling_file(const core::Vfs& vfs, const core::VirtualPath& route, std::vector<std::string>& errors) {
    const auto path = core::VirtualPath::parse(signalling_file_path(route.str()));
    if (!path || !vfs.exists(*path)) return std::nullopt;
    std::string error;
    const auto text = vfs.read(*path, &error);
    if (!text) {
        errors.push_back(error);
        return std::nullopt;
    }
    return parse_signalling_file(*text, errors);
}

SignallingBase signalling_base(const core::Vfs& vfs, const core::VirtualPath& route) {
    const auto of = [&](const std::optional<core::VirtualPath>& path) {
        const auto bytes = path ? vfs.read(*path) : std::nullopt;
        return bytes ? hash_line(core::sha1_hex(*bytes)) : std::string();
    };
    SignallingBase base;
    auto tdb = route.resolve(std::string(route.filename()) + ".tdb");
    if (!tdb || !vfs.exists(*tdb))
        for (const auto& entry : vfs.list(route))
            if (!entry.directory && core::fold_case(entry.path.extension()) == ".tdb") {
                tdb = entry.path;
                break;
            }
    base.tdb = of(tdb);
    base.sigcfg = of(route.resolve(std::string_view("sigcfg.dat")));
    if (const auto world = route.resolve(std::string_view("WORLD"))) {
        std::map<std::string, std::string> files; // by the name in lower case
        for (const auto& entry : vfs.list(*world))
            if (!entry.directory)
                if (const auto bytes = vfs.read(entry.path)) files[core::fold_case(entry.path.filename())] = core::sha1_hex(*bytes);
        std::string list;
        for (const auto& [name, hash] : files) list += name + " " + hash + "\n";
        if (!files.empty()) base.world = hash_line(core::sha1_hex(list));
    }
    return base;
}

std::vector<std::string> base_differences(const SignallingBase& file, const SignallingBase& map) {
    std::vector<std::string> out;
    if (file.tdb != map.tdb) out.push_back(tr("the map's track database is not the one the file was made for"));
    if (file.world != map.world) out.push_back(tr("the map's WORLD folder is not the one the file was made for"));
    if (file.sigcfg != map.sigcfg) out.push_back(tr("the map's sigcfg.dat is not the one the file was made for"));
    return out;
}

std::vector<SignallingZone> resolve_zones(const SignallingFile& file, const Infrastructure& in, std::vector<std::string>& notes) {
    std::vector<SignallingZone> out;
    std::set<StationId> stations;
    std::set<std::pair<StretchId, std::uint8_t>> tracks;
    for (const auto& z : file.zones) {
        SignallingZone zone;
        zone.name = z.name;
        std::vector<std::string> wrong;
        for (const auto& name : z.stations) {
            if (const auto id = in.station(name); id == StationId::none) wrong.push_back(trf("there is no station «%s» on this map", name.c_str()));
            else if (!stations.contains(id)) zone.stations.push_back(id);
        }
        for (const auto& name : z.tracks) {
            const auto colon = name.rfind(':');
            const auto stretch_name = name.substr(0, colon), number = name.substr(colon + 1);
            auto id = in.stretch(stretch_name);
            // Either end first.
            if (const auto dash = stretch_name.find(track_dash); id == StretchId::none && dash != std::string::npos)
                id = in.stretch(stretch_name.substr(dash + track_dash.size()) + std::string(track_dash) + stretch_name.substr(0, dash));
            if (id == StretchId::none) {
                wrong.push_back(trf("there is no stretch «%s» on this map", stretch_name.c_str()));
                continue;
            }
            const auto& list = in.at(id).tracks;
            const auto at = std::find_if(list.begin(), list.end(), [&](const StretchTrack& t) { return t.name == number; });
            if (at == list.end()) {
                std::string there;
                for (const auto& t : list) there += (there.empty() ? "" : ", ") + t.name;
                wrong.push_back(trf("the stretch «%s» has no track «%s»; there are: %s", stretch_name.c_str(), number.c_str(), there.c_str()));
                continue;
            }
            const std::pair track{id, static_cast<std::uint8_t>(at - list.begin())};
            if (!tracks.contains(track)) zone.tracks.push_back(track);
        }
        if (!wrong.empty()) {
            for (const auto& what : wrong) notes.push_back(trf("zone «%s»: %s; the signals of this zone stay the map's", z.name.c_str(), what.c_str()));
            continue;
        }
        stations.insert(zone.stations.begin(), zone.stations.end());
        tracks.insert(zone.tracks.begin(), zone.tracks.end());
        for (std::size_t i = 0; i < in.signals.size(); ++i) {
            const auto& s = in.signals[i];
            const bool ours = s.kind != SignalKind::block && s.station != StationId::none
                                  ? std::find(zone.stations.begin(), zone.stations.end(), s.station) != zone.stations.end()
                                  : s.stretch != StretchId::none && std::find(zone.tracks.begin(), zone.tracks.end(), std::pair{s.stretch, s.stretch_track}) != zone.tracks.end();
            if (ours) zone.signals.push_back(static_cast<SignalId>(i));
        }
        out.push_back(std::move(zone));
    }
    return out;
}

} // namespace openrts::signalling
