// A map's signalling file (include/openrts/signalling/signalling_file.hpp).

#include <openrts/signalling/signalling_file.hpp>

#include <openrts/signalling/canonical.hpp>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/json5_edit.hpp>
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

    // An edit of what openRTS derived: { set: …, was: … }, `was` the value it stands in for. `check` reads either one,
    // told which.
    void edit(const Value& v, const std::string& where, const auto& check) {
        if (!object(v, where)) return;
        only(v, where, {"set", "was"});
        for (const char* key : {"set", "was"}) {
            const auto* m = v.find(key);
            if (!m) wrong(v, trf("%s: «%s» is missing", where.c_str(), key));
            else if (!m->is_null()) check(*m, where + "." + key);
        }
    }

    // --- The author's edits (AuthorEdits).

    void signals(const Value& v) {
        if (!object(v, "signals")) return;
        for (const auto& [name, s] : v.members) {
            const auto where = trf("signals «%s»", name.c_str());
            const auto key = parse_signal_key(name);
            if (!key) wrong(s, trf("%s: a signal is named by its object in the world: «<tile x>,<tile z>#<number>»", where.c_str()));
            if (!object(s, where)) continue;
            only(s, where, {"functions"});
            const auto* m = s.find("functions");
            if (!m) continue;
            AuthorEdits::Functions functions;
            edit(*m, where + ".functions", [&](const Value& list, const std::string& here) {
                if (!array(list, here)) return;
                auto& into = &list == m->find("set") ? functions.set : functions.was;
                for (const auto& f : list.items) {
                    if (!word(f, here, {"entry", "exit", "route", "block", "shunting"})) continue;
                    for (const auto kind : {SignalKind::entry, SignalKind::exit, SignalKind::route, SignalKind::block, SignalKind::shunt})
                        if (f.string == function_word(kind) && std::find(into.begin(), into.end(), kind) == into.end()) into.push_back(kind);
                }
            });
            if (key) file.edits.signals.insert_or_assign(*key, std::move(functions));
        }
    }
    // One value of a stretch: { set: …, was: … }, or the value alone.
    void stretch_value(const Value& v, const std::string& where, const auto& read) {
        if (v.is_object()) edit(v, where, [&](const Value& one, const std::string& here) { read(one, here, &one == v.find("set")); });
        else read(v, where, true);
    }
    void stretches(const Value& v) {
        if (!object(v, "stretches")) return;
        for (const auto& [name, s] : v.members) {
            const auto where = trf("stretches «%s»", name.c_str());
            if (name.find(track_dash) == std::string::npos) wrong(s, trf("%s: a stretch is written «<station> — <station>»", where.c_str()));
            if (!object(s, where)) continue;
            only(s, where, {"block", "one_way"});
            AuthorEdits::Stretch stretch;
            if (const auto* m = s.find("block")) {
                AuthorEdits::Block block;
                stretch_value(*m, where + ".block", [&](const Value& one, const std::string& here, const bool set) {
                    if (!word(one, here, {"ab3", "ab4", "also", "pab"})) return;
                    for (const auto type : {BlockType::ab3, BlockType::ab4, BlockType::also, BlockType::pab})
                        if (one.string == block_word(type)) set ? void(block.set = type) : void(block.was = type);
                });
                if (m->is_object())
                    if (const auto* set = m->find("set"); set && set->is_null()) wrong(*set, trf("%s: one of these is expected: %s", (where + ".block.set").c_str(), "ab3, ab4, also, pab"));
                stretch.block = block;
            }
            if (const auto* m = s.find("one_way")) {
                AuthorEdits::OneWay one_way;
                stretch_value(*m, where + ".one_way", [&](const Value& one, const std::string& here, const bool set) {
                    if (flag(one, here)) set ? void(one_way.set = one.boolean) : void(one_way.was = one.boolean);
                });
                if (m->is_object())
                    if (const auto* set = m->find("set"); set && set->is_null()) wrong(*set, trf("%s: true or false is expected", (where + ".one_way.set").c_str()));
                stretch.one_way = one_way;
            }
            if (stretch.block || stretch.one_way) file.edits.stretches.insert_or_assign(name, stretch);
        }
    }

    // --- The codes in the rails (`coding`, and a track's own `coded`), and what of `stations` has no effect yet.

    // Coded: a track by itself. The rest has no effect yet.
    bool more_of_stations = false;
    void stations(const Value& v) {
        if (!object(v, "stations")) return;
        for (const auto& [name, s] : v.members) {
            const auto where = trf("stations «%s»", name.c_str());
            if (!object(s, where)) continue;
            only(s, where, {"esr", "tracks"});
            if (const auto* m = s.find("esr")) more_of_stations = text(*m, where + ".esr") || more_of_stations;
            const auto* tracks = s.find("tracks");
            if (!tracks || !object(*tracks, where + ".tracks")) continue;
            for (const auto& [number, t] : tracks->members) {
                const auto here = where + ".tracks «" + number + "»";
                if (!object(t, here)) continue;
                only(t, here, {"coded", "use"});
                if (const auto* m = t.find("coded"); m && flag(*m, here + ".coded")) file.coded[name][number] = m->boolean;
                if (const auto* m = t.find("use"); m && (more_of_stations = true) && array(*m, here + ".use"))
                    for (const auto& u : m->items) (void)word(u, here + ".use", {"freight", "passenger", "suburban", "shunting"});
            }
        }
    }
    void coding(const Value& v) {
        if (!object(v, "coding")) return;
        only(v, "coding", {"side_tracks", "diverging", "invitation", "semi_automatic"});
        for (const auto& [key, to] : {std::pair{"side_tracks", &file.coding.side_tracks}, std::pair{"diverging", &file.coding.diverging},
                                      std::pair{"invitation", &file.coding.invitation}, std::pair{"semi_automatic", &file.coding.semi_automatic}})
            if (const auto* m = v.find(key); m && flag(*m, std::string("coding.") + key)) *to = m->boolean;
    }

    // --- The section with no effect yet: its form alone.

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
        only(root, tr("the file"), {"format", "version", "profile", "base", "zones", "coding", "stations", "signals", "routes", "stretches", "hidden_doubts"});
        if (const auto* m = needed(root, "profile"); m && word(*m, "profile", {"cis"})) file.profile = m->string;
        if (const auto* m = root.find("base"); m && object(*m, "base")) {
            only(*m, "base", {"tdb", "world", "sigcfg"});
            file.base = {hash_of(*m, "tdb", "base"), hash_of(*m, "world", "base"), hash_of(*m, "sigcfg", "base")};
        }
        if (const auto* m = root.find("zones")) zones(*m);
        if (const auto* m = root.find("signals")) signals(*m);
        if (const auto* m = root.find("stretches")) stretches(*m);
        if (const auto* m = root.find("hidden_doubts")) file.edits.hidden_doubts = texts(*m, "hidden_doubts");
        const auto later = [&](const char* key, const auto& check) {
            const auto* m = root.find(key);
            if (!m) return;
            check(*m);
            if (!m->items.empty() || !m->members.empty()) note(*m, trf("«%s» is read and has no effect yet", key));
        };
        if (const auto* m = root.find("coding")) coding(*m);
        if (const auto* m = root.find("stations")) {
            stations(*m);
            if (more_of_stations) note(*m, tr("«stations»: «esr» and «use» are read and have no effect yet"));
        }
        later("routes", [&](const Value& v) { routes(v); });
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

std::string SignalKey::text() const { return std::to_string(tile_x) + "," + std::to_string(tile_z) + "#" + std::to_string(uid); }

std::optional<SignalKey> parse_signal_key(const std::string_view text) {
    SignalKey key;
    const char* at = text.data();
    const char* const end = at + text.size();
    const auto number = [&](auto& into, const char after) {
        const auto r = std::from_chars(at, end, into);
        if (r.ec != std::errc{} || (after ? r.ptr == end || *r.ptr != after : r.ptr != end)) return false;
        at = r.ptr + 1;
        return true;
    };
    if (!number(key.tile_x, ',') || !number(key.tile_z, '#') || !number(key.uid, 0)) return std::nullopt;
    return key;
}

std::optional<SignalKind> main_function(const std::vector<SignalKind>& functions) {
    for (const auto kind : {SignalKind::entry, SignalKind::route, SignalKind::exit, SignalKind::block, SignalKind::shunt})
        if (std::find(functions.begin(), functions.end(), kind) != functions.end()) return kind;
    return std::nullopt;
}

const char* block_word(const BlockType type) {
    switch (type) {
    case BlockType::ab3: return "ab3";
    case BlockType::ab4: return "ab4";
    case BlockType::also: return "also";
    case BlockType::pab: return "pab";
    }
    return "ab3";
}

const char* function_word(const SignalKind kind) {
    switch (kind) {
    case SignalKind::entry: return "entry";
    case SignalKind::exit: return "exit";
    case SignalKind::route: return "route";
    case SignalKind::block: return "block";
    case SignalKind::shunt: return "shunting";
    }
    return "exit";
}

std::optional<std::string> write_author_edits(const std::string_view before, const AuthorEdits& edits) {
    std::string text(before);
    if (text.find_first_not_of(" \t\r\n") == std::string::npos)
        text = "// The map's signalling: what its author set by hand (docs/signalling-file.md). The map editor writes it.\n"
               "{\n  format: \"openrts.signalling\",\n  version: 1,\n  profile: \"cis\",\n}\n";
    std::vector<std::string> errors;
    const auto now = parse_signalling_file(text, errors);
    if (!now) return std::nullopt;
    using core::json5::Path;
    bool ok = true;
    const auto set = [&](const Path& path, const std::string_view name, const std::string& value) {
        if (!ok) return;
        auto next = core::json5::set_member(text, path, name, value);
        ok = next.has_value();
        if (next) text = std::move(*next);
    };
    const auto remove = [&](const Path& path, const std::string_view name) {
        if (!ok) return;
        auto next = core::json5::remove_member(text, path, name);
        ok = next.has_value();
        if (next) text = std::move(*next);
    };
    // A member of a section with these of its own members changed, the others left; the member and the section go with the
    // last of them.
    struct Change {
        std::string section, name;
        std::vector<std::pair<std::string, std::optional<std::string>>> values;
    };
    const auto change = [&](const Change& c) {
        enum class There { no, empty, yes };
        const auto at = [&](const std::initializer_list<std::string_view> path) {
            const auto root = core::json5::parse(text).value;
            const Value* v = root ? &*root : nullptr;
            for (const auto step : path) v = v ? v->find(step) : nullptr;
            return !v ? There::no : v->members.empty() ? There::empty : There::yes;
        };
        const bool any = std::any_of(c.values.begin(), c.values.end(), [](const auto& v) { return v.second.has_value(); });
        if (any && at({c.section}) == There::no) set({}, c.section, "{\n  }");
        if (any && at({c.section, c.name}) == There::no) set({c.section}, c.name, "{ }");
        if (at({c.section, c.name}) == There::no) return;
        for (const auto& [name, value] : c.values)
            if (value) set({c.section, c.name}, name, *value);
            else remove({c.section, c.name}, name);
        if (at({c.section, c.name}) == There::empty) remove({c.section}, c.name);
        if (at({c.section}) == There::empty) remove({}, c.section);
    };
    const auto kinds = [](const std::vector<SignalKind>& list) {
        std::string out;
        for (const auto k : list) out += (out.empty() ? "" : ", ") + core::json5::quote(function_word(k));
        return "[" + out + "]";
    };
    const auto functions = [&](const AuthorEdits::Functions& f) {
        return "{ set: " + kinds(f.set) + ", was: " + (f.was.empty() ? std::string("null") : kinds(f.was)) + " }";
    };
    for (const auto& [key, was] : now->edits.signals)
        if (!edits.signals.contains(key)) change({"signals", key.text(), {{"functions", std::nullopt}}});
    for (const auto& [key, f] : edits.signals)
        if (const auto it = now->edits.signals.find(key); it == now->edits.signals.end() || !(it->second == f)) change({"signals", key.text(), {{"functions", functions(f)}}});
    const auto stretch = [&](const std::string& name, const AuthorEdits::Stretch& s) {
        Change c{"stretches", name, {}};
        const auto edit = [](const std::string& value, const std::string& was) { return "{ set: " + value + ", was: " + was + " }"; };
        const auto word = [](const BlockType t) { return core::json5::quote(block_word(t)); };
        const auto flag = [](const bool on) { return std::string(on ? "true" : "false"); };
        c.values.emplace_back("block", s.block ? std::optional(edit(word(s.block->set), s.block->was ? word(*s.block->was) : "null")) : std::nullopt);
        c.values.emplace_back("one_way", s.one_way ? std::optional(edit(flag(s.one_way->set), s.one_way->was ? flag(*s.one_way->was) : "null")) : std::nullopt);
        change(c);
    };
    for (const auto& [name, was] : now->edits.stretches)
        if (!edits.stretches.contains(name)) stretch(name, {});
    for (const auto& [name, s] : edits.stretches)
        if (const auto it = now->edits.stretches.find(name); it == now->edits.stretches.end() || !(it->second == s)) stretch(name, s);
    if (edits.hidden_doubts != now->edits.hidden_doubts) {
        if (edits.hidden_doubts.empty()) remove({}, "hidden_doubts");
        else {
            std::string list;
            for (const auto& one : edits.hidden_doubts) list += "\n    " + core::json5::quote(one) + ",";
            set({}, "hidden_doubts", "[" + list + "\n  ]");
        }
    }
    if (!ok) return std::nullopt;
    // What is written says what was asked, or nothing is written.
    const auto again = parse_signalling_file(text, errors);
    if (!again || !(again->edits == edits)) return std::nullopt;
    return text;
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
    if (file == SignallingBase{}) return out; // the file does not say (the map's own, by its author)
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

CodingSettings coding_settings(const SignallingFile& file, const Infrastructure& in, CodingSettings settings, std::vector<std::string>& notes) {
    settings.side_tracks = file.coding.side_tracks.value_or(settings.side_tracks);
    settings.diverging = file.coding.diverging.value_or(settings.diverging);
    settings.invitation = file.coding.invitation.value_or(settings.invitation);
    settings.semi_automatic = file.coding.semi_automatic.value_or(settings.semi_automatic);
    for (const auto& [name, tracks] : file.coded) {
        const auto id = in.station(name);
        if (id == StationId::none) {
            notes.push_back(trf("stations: there is no station «%s» on this map", name.c_str()));
            continue;
        }
        for (const auto& [number, coded] : tracks) {
            bool found = false;
            // A track of several sections (a signal divides it): every one of them.
            for (const auto s : in.at(id).sections)
                if (in.at(s).track == number) settings.tracks[s] = coded, found = true;
            if (!found) notes.push_back(trf("stations: station «%s» has no track «%s»", name.c_str(), number.c_str()));
        }
    }
    return settings;
}

} // namespace openrts::signalling
