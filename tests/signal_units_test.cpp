// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The signals' own data in the route database (project/signal_units.hpp,
// docs/editor.md 2026-12-28): the .rtsdb edited in place, every byte beside
// a change as it was; the converter's units on their signals; the build
// writing them back (a moved signal keeps its name, a new one gets a unit, a
// removed one's goes), read again as the game reads it; a project from
// before that tells nothing; the route points a change leaves behind; a file
// the console changed in the built route kept.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <openrts/assets/world_scene.hpp>
#include <openrts/core/core.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/project/signal_units.hpp>
#include <openrts/project/train_paths.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/scene_file.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/track/components.hpp>
#include <openrts/track/convert.hpp>
#include <openrts/track/items.hpp>
#include <openrts/track/network.hpp>
#include "test_temp.hpp"

using namespace openrts;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::string replaced(std::string text, const std::string& from, const std::string& to) {
    const auto at = text.find(from);
    check(at != std::string::npos, "the test's own text has: " + from);
    return at == std::string::npos ? text : text.replace(at, from.size(), to);
}

std::string wide(const std::string& text) { return formats::utf16_file_bytes(text); }

const char* const header = "SIMISA@@@@@@@@@@JINX1R0t______\r\n\r\n";

std::string unit(const char* position, const unsigned items, const std::string& name, const char* flags, const char* aspect = "STOP") {
    return "\tSignalUnit ( \r\n\t\tPosition ( " + std::string(position) + " )\r\n\t\tNumSigItems ( " + std::to_string(items) + " )\r\n"
           + (name.empty() ? std::string() : "\t\tName ( \"" + name + "\")\r\n") + "\t\tUnitFlags ( " + flags + " )\r\n\t\tDefaultAspect ( " + aspect + " )\r\n\t)\r\n";
}

// The file edited in place.
void text_checks() {
    const std::string a = unit("-6085 14945 -12.5000 100.2500 7.0000", 2, "М14", "00000000");
    const std::string b = "\tSignalUnit ( \r\n\t\tPosition ( 1 2 3.0000 4.0000 5.0000 )\r\n\t\tNumSigItems ( 1 )\r\n\t\tUnitFlags ( 00000001 )\r\n"
                          "\t\tDefaultAspect ( CLEAR_2 )\r\n\t\tHerOwn ( \"what ( nobody ) knows\" 7 )\r\n\t)\r\n";
    const std::string c = unit("1 2 30.0000 4.0000 5.0000", 1, "Ч(2)", "00000004");
    const std::string before = std::string(header) + "SignalTypeShownAsNormal ( \"X\" )\r\nRoutePoints ( 1 \r\n\tRoutePoint (\r\n\t\tName ( \"Ч  Албаши\" )\r\n\t)\r\n)\r\n"
                               "Odd ( \"SignalUnits ( 9 )\" )\r\n";
    const std::string after = "\r\nMore ( 1 )";
    const auto file = wide(before + "SignalUnits ( 3 \r\n" + a + b + c + ")" + after);
    const auto read_units = formats::parse_route_database(file).signal_units;
    check(read_units.size() == 3 && read_units[0].name == "М14" && read_units[1].flags == 1 && read_units[2].name == "Ч(2)", "the file reads");
    if (read_units.size() != 3) return;
    std::string error;
    using Edit = formats::SignalUnitEdit;
    std::vector<Edit> edits{{0, read_units[0]}, {1, read_units[1]}, {2, read_units[2]}};
    check(formats::edit_signal_units(file, edits, error) == file && error.empty(), "nothing changed: the same bytes");
    edits[0].unit.name = "М16";
    check(formats::edit_signal_units(file, edits, error) == wide(before + "SignalUnits ( 3 \r\n" + replaced(a, "М14", "М16") + b + c + ")" + after), "a name changed: it alone");
    edits[0].unit.name.clear();
    check(formats::edit_signal_units(file, edits, error)
              == wide(before + "SignalUnits ( 3 \r\n" + unit("-6085 14945 -12.5000 100.2500 7.0000", 2, "", "00000000") + b + c + ")" + after),
          "a name cleared: its line gone");
    edits[0].unit = read_units[0];
    edits[1].unit.name = " Н\"Д\t ";
    edits[1].unit.flags = 0x23;
    edits[1].unit.default_aspect = "STOP";
    check(formats::edit_signal_units(file, edits, error)
              == wide(before + "SignalUnits ( 3 \r\n" + a
                      + replaced(replaced(replaced(b, "NumSigItems ( 1 )\r\n", "NumSigItems ( 1 )\r\n\t\tName ( \"НД\")\r\n"), "00000001", "00000023"), "CLEAR_2", "STOP") + c + ")"
                      + after),
          "a name given (its quotes and spaces off), flags, aspect: a block it does not know kept");
    formats::RouteSignalUnit fresh{.position = {.tile_x = 1, .tile_z = 2, .x = 9.0, .y = 4.0, .z = 5.0}, .items = 1, .name = "М1"};
    check(formats::edit_signal_units(file, std::vector<Edit>{{0, read_units[0]}, {-1, fresh}, {2, read_units[2]}, {-1, fresh}}, error)
              == wide(before + "SignalUnits ( 4 \r\n" + a + unit("1 2 9.0000 4.0000 5.0000", 1, "М1", "00000000") + c + unit("1 2 9.0000 4.0000 5.0000", 1, "М1", "00000000") + ")" + after),
          "one gone, two new: the others' text and the rest as they were");
    check(formats::edit_signal_units(file, {}, error) == wide(before + "SignalUnits ( 0 \r\n)" + after), "none left");
    const std::string without = std::string(header) + "RoutePoints ( 0 )";
    check(formats::edit_signal_units(wide(without), {}, error) == wide(without), "a file with no units, none to write: as it is");
    check(formats::edit_signal_units(wide(without), std::vector<Edit>{{-1, fresh}}, error)
              == wide(without + "\r\nSignalUnits ( 1 \r\n" + unit("1 2 9.0000 4.0000 5.0000", 1, "М1", "00000000") + ")"),
          "a file with no units: they go to its end");
    check(formats::edit_signal_units({}, std::vector<Edit>{{-1, fresh}}, error)
              == wide(std::string(header) + "SignalUnits ( 1 \r\n" + unit("1 2 9.0000 4.0000 5.0000", 1, "М1", "00000000") + ")"),
          "a new file");
    const std::string bytes = "SIMISA@@@@@@@@@@JINX1R0t______\r\n\r\nSignalUnits ( 1\r\n" + unit("1 2 3.0000 4.0000 5.0000", 1, "M1", "00000000") + ")\r\n";
    const auto one = formats::parse_route_database(bytes).signal_units;
    if (one.size() == 1) {
        auto renamed = one[0];
        renamed.name = "M2";
        check(formats::edit_signal_units(bytes, std::vector<Edit>{{0, renamed}}, error) == replaced(bytes, "\"M1\"", "\"M2\""), "a file of bytes stays one");
        renamed.name = "М2";
        check(formats::edit_signal_units(bytes, std::vector<Edit>{{0, renamed}}, error).empty() && !error.empty(), "a Russian name does not fit it: told");
    } else {
        check(false, "a file of bytes reads");
    }
}

constexpr const char* route_name = "Units_route";
const char* const route_text = "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Units_route ) )\n";

struct Route {
    fs::path installation;
    project::Project project;
    std::unique_ptr<scene::Scene> scene = std::make_unique<scene::Scene>();
    [[nodiscard]] fs::path out() const { return installation / "ROUTES_OPENRTS" / project.id; }
    [[nodiscard]] fs::path database() const { return out() / (project.id + ".rtsdb"); }
    project::BuildReport build(std::vector<project::Source> only = {}) {
        write(project.scenes() / "track.scene.json5", scene::save_scene(*scene));
        const auto r = project::build_project(project, {.installation = installation, .output = out(), .version = "test", .only = std::move(only)});
        check(r.error.empty() && r.failed == 0, "built: " + r.error + message(r));
        return r;
    }
    [[nodiscard]] static std::string message(const project::BuildReport& r) {
        for (const auto& s : r.sources)
            if (s.source.path == "track.scene.json5") return s.message;
        return {};
    }
    // The signals of the built route by their names, as the game has them:
    // a name's first item.
    [[nodiscard]] std::map<std::string, std::uint32_t> names() const {
        auto sections = formats::parse_track_sections(read(installation / "GLOBAL" / "tsection.dat"));
        sections.merge(formats::parse_track_sections(read(out() / "tsection.dat")));
        simulation::TrackNetwork network(formats::parse_track_database(read(out() / (project.id + ".tdb"))), std::move(sections));
        std::map<std::string, std::uint32_t> by_name;
        for (const auto& [item, name] : simulation::rts_signal_names(network, formats::parse_route_database(read(database())), &network)) by_name.emplace(name, item);
        return by_name;
    }
};

scene::Object& signal(scene::Scene& s, const char* name, const scene::Object& on, const double distance, const bool reversed, std::vector<track::SignalHead> heads) {
    auto& o = s.create(name);
    o.add<scene::Model>().file.path = "signal.s";
    auto& a = o.add<track::TrackAttachment>();
    a.track = reflect::ObjectRef{on.id()};
    a.distance = distance;
    a.reversed = reversed;
    a.sideways = 2.5;
    o.add<track::TrackSignal>().heads = std::move(heads);
    o.transform().position = {2.5, 0.0, distance};
    return o;
}

scene::Object* named(scene::Scene& s, const std::string& unit_name) {
    for (auto* o : s.ordered())
        if (auto* t = o->get<track::TrackSignal>(); t && t->unit.name == unit_name) return o;
    return nullptr;
}

void write_installation(const fs::path& installation) {
    write(installation / "GLOBAL" / "tsection.dat",
          "SIMISA@@@@@@@@@@JINX0T0t______\r\n\r\nTrackSections ( 3\r\n\tTrackSection ( 1 SectionSize ( 1.5 10 ) )\r\n\tTrackSection ( 2 SectionSize ( 1.5 26 ) )\r\n"
          "\tTrackSection ( 3 SectionSize ( 1.5 0 ) SectionCurve ( 300 5 ) )\r\n)\r\n"
          "TrackShapes ( 2\r\n\tTrackShape ( 1\r\n\t\tFileName ( straight.s )\r\n\t\tNumPaths ( 1 )\r\n\t\tSectionIdx ( 1 0 0 0 0 1 )\r\n\t)\r\n"
          "\tTrackShape ( 2\r\n\t\tFileName ( turnout.s )\r\n\t\tNumPaths ( 2 )\r\n\t\tSectionIdx ( 1 0 0 0 0 2 )\r\n\t\tSectionIdx ( 1 0 0 0 0 3 )\r\n"
          "\t\tMainRoute ( 0 )\r\n\t)\r\n)\r\n");
}

// A route of the editor's own: its signals told, the .rtsdb made.
void own_route_checks(const fs::path& work, Route& r) {
    std::string error;
    r.installation = work / "own_install";
    write_installation(r.installation);
    r.project = *project::create_project(work / "own", "Units", route_name, error);
    write(r.project.content() / "Units_route.trk", route_text);
    auto& line = r.scene->create("line");
    line.add<track::TrackAlignment>().points = {{{0.0, 0.0}}, {{0.0, 1000.0}}};
    auto& n = signal(*r.scene, "N", line, 100.0, false, {{.sub_object = 0, .type = "T1"}, {.sub_object = 1, .type = "T2"}});
    auto& m = signal(*r.scene, "M1", line, 300.0, false, {{.sub_object = 0, .type = "T3"}, {.sub_object = 1, .type = "TBack", .backward = true}});
    signal(*r.scene, "Ch", line, 700.0, true, {{.sub_object = 0, .type = "T1"}});
    // A track of the station by its label.
    auto& siding = r.scene->create("siding");
    auto& at = siding.add<track::TrackAttachment>();
    at.track = reflect::ObjectRef{line.id()};
    at.distance = 350.0;
    siding.add<track::TrackSiding>().name = "Станция п.1";
    siding.get<track::TrackSiding>()->length = 300.0;
    r.build();
    check(!fs::exists(r.database()), "signals with nothing to say: no .rtsdb");
    n.get<track::TrackSignal>()->unit = {.name = "Н", .flags = 1u, .default_aspect = "STOP"};
    m.get<track::TrackSignal>()->unit.name = " \"М1\" ";
    r.build();
    const auto made = formats::parse_route_database(read(r.database()));
    check(made.ok() && made.signal_units.size() == 4, "a name told: the .rtsdb made, a unit to each of RTS's signals (the mast's other way its own): " + std::to_string(made.signal_units.size()));
    const auto names = r.names();
    check(names.size() == 2 && names.contains("Н") && names.contains("М1"), "the game finds both names");
    std::size_t entries = 0, heads = 0;
    for (const auto& u : made.signal_units) entries += u.flags == 1 && u.name == "Н" && u.items == 2 ? 1u : 0u, heads += u.items;
    check(entries == 1 && heads == 5, "Н an entry signal of two heads; five heads in all");
    // The mark of the other way too.
    m.get<track::TrackSignal>()->unit_back.name = "Обр";
    r.build();
    check(r.names().contains("Обр") && r.names().size() == 3, "the other way's own name");
    // Nothing to say again: the file goes.
    auto n_unit = n.get<track::TrackSignal>()->unit, m_unit = m.get<track::TrackSignal>()->unit;
    n.get<track::TrackSignal>()->unit = {.name = "", .flags = 0u, .default_aspect = "STOP"};
    m.get<track::TrackSignal>()->unit = {};
    m.get<track::TrackSignal>()->unit_back = {};
    r.build();
    check(!fs::exists(r.database()), "nothing told: no .rtsdb again");
    n.get<track::TrackSignal>()->unit = n_unit;
    m.get<track::TrackSignal>()->unit = m_unit;
    m.get<track::TrackSignal>()->unit_back = {};
    r.build();
}

// That route as an RTS one, converted: its units on their signals, written
// back.
void converted_checks(const fs::path& work, const Route& own) {
    std::string error;
    Route r;
    r.installation = work / "rts_install";
    write_installation(r.installation);
    r.project = *project::create_project(work / "converted", "Units", route_name, error);
    const auto content = r.project.content();
    write(content / "Units_route.trk", route_text);
    const auto tdb_bytes = read(own.out() / "Units_route.tdb"), sections_bytes = read(own.out() / "tsection.dat");
    write(content / "Units_route.tdb", tdb_bytes);
    write(content / "tsection.dat", sections_bytes);
    // Its .rtsdb with route points and what openRTS does not know; Ч named,
    // its mast's marker with flags nobody knows; a unit where nothing stands.
    std::string text;
    {
        const auto units = formats::parse_route_database(read(own.database())).signal_units;
        const auto item_at = [&](const std::string& name) { return std::find_if(units.begin(), units.end(), [&](const auto& u) { return u.name == name; }); };
        check(units.size() == 4 && item_at("М1") != units.end(), "the own route's units");
        char line[128];
        text = std::string(header) + "JunctionDefaultStates ( 1 \r\n\tJunction ( 3 1 )\r\n)\r\nRoutePoints ( 3 \r\n";
        const auto point = [&](const char* name, const double z) {
            std::snprintf(line, sizeof line, "\t\tPoint1 ( 0 0 0.0000 0.0000 %.4f 1 )\r\n", z);
            text += "\tRoutePoint ( \r\n\t\tName ( \"" + std::string(name) + "\")\r\n\t\tPointType ( 1 )\r\n\t\tFlags ( 00000000 )\r\n\t\tStationName ( \"Станция\")\r\n" + line + "\t)\r\n";
        };
        point("Н перегон", 101.0);
        point("у М1", 303.0);
        point("Ч перегон", 960.0);
        text += ")\r\nRouteTrainRoutes ( 1 \r\n\tTrainRoute ( \r\n\t\tID ( 1 )\r\n\t\tName ( \"Н => Ч\")\r\n\t\tFlags ( 00000001 )\r\n\t\tStationName ( \"Станция\")\r\n"
                "\t\tStart ( \"Н перегон\")\r\n\t\tEnd ( \"Ч перегон\")\r\n\t)\r\n)\r\nRouteTrainPaths ( 1 \r\n\tTrainPath ( \r\n\t\tRouteID ( 1 )\r\n\t\tName ( \"\")\r\n\t\tPriority ( 0 )\r\n"
                "\t\tStart ( 00000000 )\r\n\t\tPoints ( 0 \r\n\t\t)\r\n\t)\r\n)\r\nNobodyKnows ( \"Ж\"  7 )\r\nSignalUnits ( 5 \r\n";
        for (const auto& u : units) {
            std::snprintf(line, sizeof line, "%d %d %.4f %.4f %.4f", u.position.tile_x, u.position.tile_z, u.position.x, u.position.y, u.position.z);
            text += unit(line, u.items, u.position.z > 600.0 ? "Ч" : u.name, u.name == "Н" ? "00000001" : u.name.empty() && u.position.z < 600.0 ? "00000024" : "00000004",
                         u.name == "М1" ? "RESTRICTING" : "STOP");
            if (u.name == "Н") text += unit("0 0 50.0000 0.0000 50.0000", 1, "Нигде", "00000000");
        }
        text += ")";
    }
    const auto rtsdb = wide(text);
    write(content / "Units_route.rtsdb", rtsdb);

    // Before it has a track scene the build carries the file.
    fs::remove(r.project.scenes() / "track.scene.json5");
    auto report = project::build_project(r.project, {.installation = r.installation, .output = r.out(), .version = "test"});
    check(report.failed == 0 && read(r.database()) == rtsdb, "with no track scene the .rtsdb is carried");

    // The converter.
    const auto tdb = formats::parse_track_database(tdb_bytes);
    auto sections = formats::parse_track_sections(read(r.installation / "GLOBAL" / "tsection.dat"));
    sections.merge(formats::parse_track_sections(sections_bytes));
    simulation::TrackNetwork network(tdb, sections);
    const auto of_route = project::route_signal_units(network, formats::parse_route_database(rtsdb));
    check(of_route.matched == 4 && of_route.named == 4 && of_route.named_matched == 3, "four of the five units on a signal, three of the four names");
    std::map<track::WorldKey, formats::WorldObjectPlacement> placements;
    std::uint32_t uid = 10;
    for (const auto* o : own.scene->ordered()) {
        const auto* t = o->get<track::TrackSignal>();
        if (!t) continue;
        formats::WorldObjectPlacement p;
        p.kind = formats::WorldObjectKind::signal;
        p.uid = ++uid;
        p.shape_file = "signal.s";
        p.position.x = o->transform().position.x;
        p.position.z = o->transform().position.z;
        p.signal_sub_objects = 3;
        const auto ids = track::load_track_ids(read(own.project.scenes() / track::track_ids_file_name), error);
        check(ids.has_value(), "the own route's numbers");
        for (const auto& head : t->heads) p.signal_units.push_back({head.sub_object, ids->items.at(track::signal_head_key(o->id(), head.sub_object))});
        placements.emplace(track::WorldKey{0, 0, p.uid}, p);
    }
    auto converted = track::track_scene_from_msts(tdb, sections, {}, placements, of_route.by_item());
    check(converted.signals == 3 && converted.signal_heads == 5 && converted.signal_units == 4, "three signals, their units on them, each way its own");
    r.scene = std::move(converted.scene);
    auto *n = named(*r.scene, "Н"), *m = named(*r.scene, "М1"), *ch = named(*r.scene, "Ч");
    check(n && m && ch, "each signal has its name");
    if (!n || !m || !ch) return;
    const auto& mu = *m->get<track::TrackSignal>();
    check(mu.unit == track::SignalUnit{.name = "М1", .flags = 4u, .default_aspect = "RESTRICTING"}
              && mu.unit_back == track::SignalUnit{.name = "", .flags = 0x24u, .default_aspect = "STOP"}
              && n->get<track::TrackSignal>()->unit.flags == 1u && !n->get<track::TrackSignal>()->unit_back.told(),
          "М1's values, its marker's, Н's");
    // Through the scene's file and back.
    {
        const auto saved = scene::save_scene(*r.scene);
        const auto again = scene::load_scene(saved, assets::world_registry());
        check(again.ok() && scene::save_scene(*again.scene) == saved, "the scene's file holds them");
        const auto old = replaced(saved, "unit_back", "unit_later");
        const auto loaded = scene::load_scene(old, assets::world_registry());
        check(loaded.ok(), "a scene that does not say something, or says more, opens");
    }

    // Built with nothing changed: the project's file, byte for byte. A
    // build of something else first: the file of the build before stays.
    write(content / "a.txt", "x");
    r.build({{project::Root::content, "a.txt"}});
    check(read(r.database()) == rtsdb, "the first build after the change touches it not");
    report = r.build();
    check(read(r.database()) == rtsdb, "built with nothing changed: the .rtsdb byte for byte");
    check(Route::message(report).find("Нигде") != std::string::npos, "the unit where nothing stands is told: " + Route::message(report));

    // A project from before: nothing told, the same file; its signal moved
    // keeps its name.
    const auto n_was = n->get<track::TrackSignal>()->unit, m_told = m->get<track::TrackSignal>()->unit, m_back = m->get<track::TrackSignal>()->unit_back,
               ch_was = ch->get<track::TrackSignal>()->unit;
    for (auto* o : {n, m, ch}) o->get<track::TrackSignal>()->unit = {}, o->get<track::TrackSignal>()->unit_back = {};
    r.build();
    check(read(r.database()) == rtsdb, "nothing told: the same file");
    m->get<track::TrackAttachment>()->distance += m->get<track::TrackAttachment>()->reversed ? -50.0 : 50.0;
    r.build();
    const auto moved_text = read(r.database());
    const auto position_of = [](const std::string& bytes, const std::string& name) {
        for (const auto& u : formats::parse_route_database(bytes).signal_units)
            if (u.name == name) return u.position.z;
        return -1.0;
    };
    const double m_was = position_of(rtsdb, "М1"), m_now = position_of(moved_text, "М1");
    check(std::abs(m_now - m_was - 50.0) < 0.01 && r.names().contains("М1") && formats::parse_route_database(moved_text).signal_units.size() == 5,
          "moved 50 m: its name at its new place (" + std::to_string(m_was) + " -> " + std::to_string(m_now) + ")");
    // Told again: the same bytes as untold.
    n->get<track::TrackSignal>()->unit = n_was;
    m->get<track::TrackSignal>()->unit = m_told;
    m->get<track::TrackSignal>()->unit_back = m_back;
    ch->get<track::TrackSignal>()->unit = ch_was;
    r.build();
    check(read(r.database()) == moved_text, "told the same: the same file");

    // The checks for "Problems".
    {
        const auto inputs = project::read_track_inputs(r.project, r.installation, r.out());
        const auto built = project::build_project_track(*r.scene, inputs);
        const auto on = project::built_track_network(inputs, built);
        const auto original = project::original_signal_units(inputs);
        check(inputs.ok() && built.ok() && on && original, "the inputs, the track: " + inputs.error + built.error);
        if (on && original) {
            const auto file = project::build_signal_units(project::scene_signal_units(*r.scene, built), inputs, *on, original.get());
            check(file.same == 2 && file.changed == 2 && file.added == 0 && file.removed == 0 && file.loose == 1,
                  "Н and Ч the same, М1 and its marker moved, one on no signal: " + std::to_string(file.same) + " " + std::to_string(file.changed) + " " + std::to_string(file.loose));
            const auto points = project::route_point_issues(inputs, built, *on, *original);
            check(points.size() == 1 && track::track_build_issue_message(points[0]) == "the signal \"М1\" was moved 50 m: the route point \"Станция, у М1\" stays where it stood"
                      && points[0].objects == std::vector{m->id()},
                  "the point that stood by М1 told: " + (points.empty() ? std::string("none") : track::track_build_issue_message(points[0])));
            track::TrackSignal untold;
            untold.heads = m->get<track::TrackSignal>()->heads;
            const auto values = project::signal_unit_values(untold, false, original.get());
            check(values == m_told, "a signal that tells nothing has what the project's file says");
        }
    }

    // A new signal between them, one renamed, one gone.
    auto& fresh = signal(*r.scene, "new", *r.scene->find(m->get<track::TrackAttachment>()->track.id), 500.0, m->get<track::TrackAttachment>()->reversed, {{.sub_object = 0, .type = "T1"}});
    fresh.get<track::TrackSignal>()->unit = {.name = "М3", .flags = 0u, .default_aspect = "STOP"};
    ch->get<track::TrackSignal>()->unit.name = "ЧД";
    r.scene->destroy(*n);
    r.build();
    {
        const auto now = formats::parse_route_database(read(r.database()));
        std::string order;
        for (const auto& u : now.signal_units) order += (u.name.empty() ? "-" : u.name) + " ";
        const auto names = r.names();
        check(now.signal_units.size() == 5 && names.size() == 3 && names.contains("М1") && names.contains("М3") && names.contains("ЧД"), "Н gone, М3 new, Ч now ЧД: " + order);
        const auto text_now = read(r.database());
        check(text_now.starts_with(rtsdb.substr(0, wide(text.substr(0, text.find("SignalUnits ("))).size())), "all before the units as it was");
    }

    // The console saved in the built route: its file kept before the next
    // build writes over it.
    const auto saved_by_console = read(r.database()) + wide("\r\n").substr(2);
    write(r.database(), saved_by_console);
    ch->get<track::TrackSignal>()->unit.name = "Ч";
    report = r.build();
    check(read(r.project.library() / "Units_route.built.rtsdb") == saved_by_console && Route::message(report).find("Units_route.built.rtsdb") != std::string::npos,
          "the console's file kept in Library, and said: " + Route::message(report));
    ch->get<track::TrackSignal>()->unit.name = "Ч2";
    r.build();
    check(!fs::exists(r.project.library() / "Units_route.built2.rtsdb"), "its own file is no one else's");

    // Content's file changed alone: a partial build writes the route's.
    write(content / "Units_route.rtsdb", wide(replaced(text, "NobodyKnows", "SomebodyKnows")));
    r.build({{project::Root::content, "Units_route.rtsdb"}});
    check(read(r.database()).find(wide("SomebodyKnows").substr(2)) != std::string::npos, "the project's .rtsdb changed: built into the route's");

    // The track under a point gone.
    for (auto* o : r.scene->ordered())
        if (auto* line = o->get<track::TrackAlignment>()) line->points.back().position = line->points.front().position + (line->points.back().position - line->points.front().position) * 0.9;
    const auto inputs = project::read_track_inputs(r.project, r.installation, r.out());
    const auto built = project::build_project_track(*r.scene, inputs);
    const auto on = project::built_track_network(inputs, built);
    const auto original = project::original_signal_units(inputs);
    if (on && original) {
        std::string told;
        for (const auto& i : project::route_point_issues(inputs, built, *on, *original)) told += track::track_build_issue_message(i) + "\n";
        check(told.find("the route point \"Станция, Ч перегон\" is off the track now") != std::string::npos
                  && told.find("station routes that no longer run on the track: 1, the first \"Станция, Н => Ч\"") != std::string::npos,
              "the track shorter: the point off it and its route told: " + told);
    }
}

// Two signals of a station with one name: told, with both.
void station_checks(Route& r) {
    scene::Object* line = nullptr;
    for (auto* o : r.scene->ordered())
        if (o->get<track::TrackAlignment>()) line = o;
    if (!line) return check(false, "the own route's line");
    auto& turnout = r.scene->create("turnout");
    turnout.transform().position = {0.0, 0.0, 1000.0};
    turnout.add<track::TrackPiece>().msts_shape = 2;
    track::join(*line, 1, turnout, 0);
    auto& other = signal(*r.scene, "M3", *line, 500.0, false, {{.sub_object = 0, .type = "T3"}});
    const auto told = [&](const char* name) {
        other.get<track::TrackSignal>()->unit.name = name;
        const auto inputs = project::read_track_inputs(r.project, r.installation, r.out());
        const auto built = project::build_project_track(*r.scene, inputs);
        check(inputs.ok() && built.ok(), "the station's track: " + inputs.error + built.error);
        std::string text;
        std::size_t objects = 0;
        for (const auto& i : project::check_signal_units(project::scene_signal_units(*r.scene, built), inputs, built)) text += track::track_build_issue_message(i) + " ", objects += i.objects.size();
        return text + std::to_string(objects);
    };
    check(told("М3") == "0", "different names: nothing told: " + told("М3"));
    check(told("М1") == "2 signals called \"М1\" at the station Станция 2", "two М1 of one station: " + told("М1"));
}

} // namespace

int main() {
    const auto work = openrts::tests::test_temp_folder("openrts-signal-units-test");
    std::error_code ec;
    fs::remove_all(work, ec);
    text_checks();
    Route own;
    own_route_checks(work, own);
    converted_checks(work, own);
    station_checks(own);
    fs::remove_all(work, ec);
    if (failures) {
        std::cerr << failures << " checks failed\n";
        return 1;
    }
    std::cout << "signal units: all checks passed\n";
    return 0;
}
