// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A map's signalling file (signalling/signalling_file.hpp, docs/signalling-file.md): what is read and what is wrong with
// one; an aspect table of the map's own, checked and not used; its zones on the training line; a signal others light, seen past a zone's
// border (signalling::Seen), on that line's block signals and routes.
//
//   openrts_signalling_file_test

#include <openrts/core/sha1.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/signalling/aspect_table.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/signalling_file.hpp>
#include <openrts/signalling/sim/line.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "test_temp.hpp"

namespace {

using namespace openrts;
namespace sg = openrts::signalling;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

std::string joined(const std::vector<std::string>& list) {
    std::string text;
    for (const auto& one : list) text += "\n    " + one;
    return text;
}

constexpr const char* zeros = "0000000000000000000000000000000000000000";

// The least a file has, with `more` beside it and `zones` in its list.
std::string file(const std::string& zones, const std::string& more = {}) {
    const std::string hash = std::string("\"sha1:") + zeros + "\"";
    return "{\n  format: \"openrts.signalling\", version: 1,\n  profile: \"cis\",\n  base: { tdb: " + hash + ", world: " + hash + ", sigcfg: " + hash + " },\n  zones: [" + zones + "],\n" + more + "}\n";
}

void hashes() {
    check(core::sha1_hex("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709", "SHA-1 of nothing");
    check(core::sha1_hex("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1 of abc");
    check(core::sha1_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983e441c3bd26ebaae4aa1f95129e5e54670f1", "SHA-1 of two blocks");
    check(core::sha1_hex(std::string(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f", "SHA-1 of a million letters");
}

void reading() {
    std::vector<std::string> errors;
    const auto none = sg::parse_signalling_file(file(""), errors);
    check(none && errors.empty() && none->zones.empty() && none->notes.empty() && none->profile == "cis", "a file without zones" + joined(errors));
    const auto one = sg::parse_signalling_file(file(R"({ name: "Полигон", stations: ["А", "Б"], tracks: ["А — Б:I"] })"), errors);
    check(one && errors.empty() && one->zones.size() == 1 && one->zones[0].stations.size() == 2 && one->zones[0].tracks == std::vector<std::string>{"А — Б:I"} && one->zones[0].line == 5,
          "a zone" + joined(errors));

    // The author's edits, of every kind.
    const std::string later = R"(
  stations: { "А": { esr: "524001", tracks: { "3": { coded: true, use: ["freight", "shunting"] }, "4": { coded: { set: false, was: true } } } } },
  signals: { "-4539,14592#10957": { functions: { set: ["exit", "shunting"], was: ["exit"] } } },
  routes: { "А:Н-3П": { speed: { set: 40, was: null }, flank: { add: [{ switch: "7", at: "plus" }] } }, "А:Ч-I": { way: "1+ 3-", enabled: { set: false, was: true } } },
  stretches: { "А — Б": { block: "ab3", one_way: false } },
  bans: [
    { signal: "А:Н", if: [ { section: "А:3П" }, { switch: "А:7", at: "minus" } ], text: "На 3 пути грузят" },
    { route: "А:Ч-I", if: [ { route: "А:Н-3П" }, { stretch: "А — Б:I", toward: "Б" } ], text: "Ждём" },
  ],
  hidden_doubts: ["А:Ч5:no-white-lens"],
)";
    const auto more = sg::parse_signalling_file(file("", later), errors);
    check(more && errors.empty() && more->notes.empty(), "the author's sections are read" + joined(errors) + (more ? joined(more->notes) : ""));
    using Flank = sg::AuthorEdits::FlankSwitch;
    using What = sg::AuthorRules::When::What;
    if (more) {
        const auto& e = more->edits;
        check(e.routes.size() == 2 && e.routes.at("А:Н-3П").speed->set == 40 && !e.routes.at("А:Н-3П").speed->was && e.routes.at("А:Н-3П").add == std::vector{Flank{"7", false}} && e.routes.at("А:Ч-I").way == "1+ 3-" && !e.routes.at("А:Ч-I").enabled->set, "the routes");
        check(more->esr.at("А") == "524001" && e.tracks.at("А").size() == 2 && e.tracks.at("А").at("3").coded->set && !e.tracks.at("А").at("3").coded->was && e.tracks.at("А").at("4").coded->was == true &&
                  e.tracks.at("А").at("3").use == (sg::AuthorRules::freight | sg::AuthorRules::shunting), "the stations' tracks");
        check(e.bans.size() == 2 && e.bans[0].signal == "А:Н" && e.bans[0].when.size() == 2 && e.bans[0].when[1].what == What::position && e.bans[0].when[1].minus && e.bans[1].route == "А:Ч-I" &&
                  e.bans[1].when[0].what == What::route_set && e.bans[1].when[1].toward == "Б" && e.bans[0].text == "На 3 пути грузят", "the bans");
    }
    check(more && more->edits.signals.size() == 1 && more->edits.signals.at({-4539, 14592, 10957}).set == std::vector{sg::SignalKind::exit, sg::SignalKind::shunt} &&
              more->edits.stretches.at("А — Б").block->set == sg::BlockType::ab3 && more->edits.hidden_doubts.size() == 1,
          "the author's edits");
    // A group signal, by itself or beside the purpose; written, changed and taken back.
    using Group = sg::AuthorEdits::Group;
    const auto grouped = sg::parse_signalling_file(file("", R"(  signals: { "1,2#3": { group: true }, "1,2#4": { functions: { set: ["shunting"], was: null }, group: ["28", "30"] }, "1,2#5": { group: false } },
)"), errors);
    check(grouped && errors.empty() && grouped->notes.empty() && grouped->edits.signals.size() == 1 && grouped->edits.groups.size() == 3 && grouped->edits.groups.at({1, 2, 3}) == Group{} &&
              grouped->edits.groups.at({1, 2, 4}) == Group{true, {"28", "30"}} && !grouped->edits.groups.at({1, 2, 5}).on,
          "the group signals" + joined(errors));
    if (grouped) {
        auto edits = grouped->edits;
        const auto written = [&](const std::string& from) {
            const auto text = sg::write_author_edits(from, edits);
            const auto back = text ? sg::parse_signalling_file(*text, errors) : std::nullopt;
            check(back && errors.empty() && back->edits == edits, "written and read again" + joined(errors));
            return text.value_or("");
        };
        auto text = written(file(""));
        edits.groups.erase({1, 2, 4});
        edits.groups[{1, 2, 3}] = {true, {"5"}};
        text = written(text);
        check(text.find("28") == std::string::npos && text.find("functions") != std::string::npos, "one taken back, the purpose beside it stays: " + text);
        edits = {};
        check(written(text).find("signals") == std::string::npos, "all of them taken back");
    }
    const auto least = sg::parse_signalling_file("{ format: \"openrts.signalling\", version: 1, profile: \"cis\" }", errors);
    check(least && errors.empty() && least->zones.empty() && sg::base_differences(least->base, one->base).empty(), "a map's own file needs neither the map's hashes nor zones" + joined(errors));
    const auto unknown = sg::parse_signalling_file(file(R"({ name: "Х", stations: ["А"], colour: 1 })", "  weather: 1,\n"), errors);
    check(unknown && errors.empty() && unknown->notes.size() == 2, "a word not known is told of and does no harm" + joined(errors));
}

// Each wrong file: not taken, and what is said of it names the line and the thing.
void mistakes() {
    struct Case {
        std::string text;
        std::string says;
    };
    const std::string head = "{ format: \"openrts.signalling\", version: 1, profile: \"cis\",\n";
    const std::string base = "  base: { tdb: \"sha1:" + std::string(zeros) + "\", world: \"sha1:" + zeros + "\", sigcfg: \"sha1:" + zeros + "\" },\n";
    const std::vector<Case> cases{
        {"", "line"},
        {"{ format: \"openrts.signalling\",, }", "line 1"},
        {"[]", "not an object"},
        {"{ format: \"openrts.route\", version: 1 }", "format"},
        {"{ format: \"openrts.signalling\", version: 2 }", "version"},
        {"{ format: \"openrts.signalling\", version: 1 }", "«profile» is missing"},
        {head + "  base: { tdb: \"sha1:12\", world: \"sha1:" + zeros + "\" }, zones: [] }", "base.tdb"},
        {head + "  base: { tdb: \"sha1:12\", world: \"sha1:" + zeros + "\" }, zones: [] }", "«sigcfg» is missing"},
        {file("{ stations: [\"А\"] }"), "«name» is missing"},
        {file("{ name: \"Х\" }"), "neither a station"},
        {file("{ name: \"Х\", stations: \"А\" }"), "a list"},
        {file("{ name: \"Х\", stations: [\"А\", \"А\"] }"), "written twice"},
        {file("{ name: \"Х\", tracks: [\"А — Б\"] }"), "«А — Б»"},
        {file("{ name: \"Х\", stations: [\"А\"] }, { name: \"Ц\", stations: [\"А\"] }"), "already"},
        {file("{ name: \"Х\", stations: [\"А\"] }, { name: \"Х\", stations: [\"Б\"] }"), "another zone"},
        {file("", "  profile: \"cis\",\n"), "written twice"},
        {file("", "  signals: { \"10957\": { } },\n"), "signals «10957»"},
        {file("", "  signals: { \"1,2#3\": { group: 5 } },\n"), "group: true, false"},
        {file("", "  signals: { \"1,2#3\": { group: [] } },\n"), "group: true, false"},
        {file("", "  signals: { \"1,2#3\": { group: [28] } },\n"), "signals «1,2#3».group"},
        {file("", "  signals: { \"1,2#3\": { functions: { set: [\"exit\"] } } },\n"), "«was» is missing"},
        {file("", "  signals: { \"1,2#3\": { functions: { set: [\"depot\"], was: [] } } },\n"), "one of these"},
        {file("", "  routes: { \"А:Н-3П\": { speed: { set: 1000, was: null } } },\n"), "from 5 to 400"},
        {file("", "  routes: { \"А:Н-3П\": { flank: { add: [{ switch: \"7\" }] } } },\n"), "«at» is missing"},
        {file("", "  stretches: { \"А — Б\": { one_way: 1 } },\n"), "true or false"},
        {file("", "  stretches: { \"А — Б\": { block: { set: null, was: \"ab3\" } } },\n"), "one of these"},
        {file("", "  stretches: { \"А — Б\": { block: { set: \"pab\" } } },\n"), "«was» is missing"},
        {file("", "  stations: { \"А\": { tracks: { \"3\": { use: [\"cargo\"] } } } },\n"), "one of these"},
        {file("", "  stations: { \"А\": { tracks: { \"3\": { coded: { set: true } } } } },\n"), "«was» is missing"},
        {file("", "  routes: { \"А:Н-3П\": { speed: { set: null, was: 40 } } },\n"), "a value is expected"},
        {file("", "  routes: { \"А:Н-3П\": { enabled: 0 } },\n"), "true or false"},
        {file("", "  routes: { \"А:Н-3П\": { flank: { add: [{ switch: \"7\", at: \"plus\" }], remove: [{ switch: \"7\", at: \"plus\" }] } } },\n"), "written twice"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { section: \"А:3П\" } ] } ],\n"), "«text» is missing"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [], text: \"т\" } ],\n"), "from 1 to 8"},
        {file("", "  bans: [ { signal: \"А:Н\", route: \"А:Н-3П\", if: [ { section: \"А:3П\" } ], text: \"т\" } ],\n"), "either «signal» or «route»"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { time: \"12:00\" } ], text: \"т\" } ],\n"), "one of these"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { section: \"А:3П\", switch: \"А:7\" } ], text: \"т\" } ],\n"), "one of these"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { switch: \"А:7\" } ], text: \"т\" } ],\n"), "«at» is missing"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { stretch: \"А — Б:I\" } ], text: \"т\" } ],\n"), "«toward» is missing"},
        {file("", "  bans: [ { signal: \"А:Н\", if: [ { section: \"А:3П\" } ], text: \"" + std::string(201, 'x') + "\" } ],\n"), "one line of 200"},
        {file("", "  aspects: 5,\n"), "a text in quotes"},
    };
    for (const auto& c : cases) {
        std::vector<std::string> errors;
        const auto read = sg::parse_signalling_file(c.text, errors);
        const bool said = std::any_of(errors.begin(), errors.end(), [&](const std::string& e) { return e.find(c.says) != std::string::npos; });
        check(!read && said, "a wrong file is refused and says «" + c.says + "»: " + c.text + joined(errors));
    }
}

// Through the file system of the map, a mod's over the map's own; what of the map is another than the file's.
void on_the_map() {
    const auto folder = openrts::tests::test_temp_folder("openrts_signalling_file_test");
    struct Clean {
        std::filesystem::path folder;
        ~Clean() {
            std::error_code e;
            std::filesystem::remove_all(folder, e);
        }
    } clean{folder};
    const auto write = [&](const char* path, const std::string& text) {
        const auto file_path = folder / path;
        std::filesystem::create_directories(file_path.parent_path());
        std::ofstream(file_path, std::ios::binary) << text;
    };
    write("map/ROUTES/Line/line.tdb", "tdb");
    write("map/ROUTES/Line/sigcfg.dat", "sigcfg");
    write("map/ROUTES/Line/WORLD/w-1.w", "one");
    write("map/ROUTES/Line/WORLD/w-2.w", "two");
    write("mod/ROUTES/Line/signalling.json5", file("{ name: \"Х\", stations: [\"А\"] }"));
    core::Vfs vfs;
    vfs.mount_directory(folder / "map");
    vfs.build_index();
    const auto route = *core::VirtualPath::parse("ROUTES/Line");
    std::vector<std::string> errors;
    check(!sg::load_signalling_file(vfs, route, errors) && errors.empty(), "a map without the file: nothing is said");
    vfs.mount_directory(folder / "mod", {.layer = core::VfsLayer::mod});
    vfs.build_index();
    const auto read = sg::load_signalling_file(vfs, route, errors);
    check(read && errors.empty() && read->zones.size() == 1, "the file of a mod over the map" + joined(errors));
    const auto base = sg::signalling_base(vfs, route);
    check(base.tdb == "sha1:" + core::sha1_hex("tdb") && base.sigcfg == "sha1:" + core::sha1_hex("sigcfg") && base.world.size() == 45, "the map's own files are named");
    check(read && sg::base_differences(read->base, base).size() == 3 && sg::base_differences(base, base).empty(), "another map is told of");
    write("map/ROUTES/Line/WORLD/w-2.w", "TWO");
    vfs.build_index();
    const auto after = sg::signalling_base(vfs, route);
    check(after.world != base.world && after.tdb == base.tdb, "a WORLD file changed is another WORLD");
}

// An aspect table of the map's own: read, checked, told of, and nothing more.
void own_aspects() {
    const auto folder = openrts::tests::test_temp_folder("openrts_signalling_file_test_aspects");
    const auto write = [&](const char* path, const std::string& text) {
        std::filesystem::create_directories((folder / path).parent_path());
        std::ofstream(folder / path, std::ios::binary) << text;
    };
    const auto notes = [&](const std::string& table) {
        write("map/ROUTES/Line/signalling.json5", file("", "  aspects: \"own-aspects.json5\",\n"));
        if (!table.empty()) write("map/ROUTES/Line/own-aspects.json5", table);
        core::Vfs vfs;
        vfs.mount_directory(folder / "map");
        vfs.build_index();
        std::vector<std::string> errors;
        const auto read = sg::load_signalling_file(vfs, *core::VirtualPath::parse("ROUTES/Line"), errors);
        check(read && errors.empty() && read->aspects == "own-aspects.json5", "a file that names a table is read, whatever the table is" + joined(errors));
        return read ? read->notes : std::vector<std::string>{};
    };
    const auto says = [&](const std::string& table, const std::string& what) {
        const auto list = notes(table);
        check(std::any_of(list.begin(), list.end(), [&](const std::string& n) { return n.find(what) != std::string::npos; }), "of the table it says «" + what + "»:" + joined(list));
    };
    says("", "there is no file own-aspects.json5");
    std::string table(sg::AspectTable::built_in_text());
    says(table, "other lights than openRTS's in 0 situations");
    says("{ }", "own-aspects.json5: ");
    std::error_code e;
    std::filesystem::remove_all(folder, e);
}

std::shared_ptr<const sg::sim::Line> learning_line() {
    return sg::sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5").line;
}

void zones() {
    const auto line = learning_line();
    check(line != nullptr, "the learning line is read");
    if (!line) return;
    const auto& in = *line->infra;
    const auto& stretch = in.stretches[1];
    const auto& a = in.at(stretch.a);
    const auto& b = in.at(stretch.b);
    const std::string name = stretch.name + ":" + stretch.tracks[0].name, turned = b.name + " — " + a.name + ":" + stretch.tracks[0].name;
    const auto zone_of = [&](const std::string& text, std::vector<std::string>& notes) {
        std::vector<std::string> errors;
        const auto read = sg::parse_signalling_file(file(text), errors);
        check(read && errors.empty(), "the zones' file is read" + joined(errors));
        return read ? sg::resolve_zones(*read, in, notes) : std::vector<sg::SignallingZone>{};
    };
    std::vector<std::string> notes;
    const auto whole = zone_of("{ name: \"Х\", stations: [\"" + a.name + "\"], tracks: [\"" + name + "\"] }", notes);
    check(whole.size() == 1 && notes.empty() && whole[0].stations.size() == 1 && whole[0].tracks.size() == 1, "a station and a track" + joined(notes));
    if (whole.size() != 1) return;
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto& s = in.signals[i];
        const bool has = std::find(whole[0].signals.begin(), whole[0].signals.end(), static_cast<sg::SignalId>(i)) != whole[0].signals.end();
        const bool ours = s.kind == sg::SignalKind::block ? s.stretch == static_cast<sg::StretchId>(1) && s.stretch_track == 0 : s.station == stretch.a;
        check(has == ours, "every signal of the station, the entry ones too, and the track's block signals, no others: " + s.key);
    }
    const auto other = zone_of("{ name: \"Х\", tracks: [\"" + turned + "\"] }", notes);
    check(other.size() == 1 && notes.empty() && other[0].tracks == whole[0].tracks, "a stretch by either of its ends first" + joined(notes));
    const auto wrong = zone_of("{ name: \"Х\", stations: [\"" + a.name + "\", \"Нет такой\"], tracks: [\"" + stretch.name + ":9\"] }, { name: \"Ц\", stations: [\"" + b.name + "\"] }", notes);
    check(wrong.size() == 1 && wrong[0].name == "Ц" && notes.size() == 2, "a zone that names what the line has not is left to the map whole, the others stand" + joined(notes));
}

// A block signal before one that others light: the stricter of the two words counts.
void seen() {
    const auto line = learning_line();
    if (!line) return;
    const auto& in = *line->infra;
    sg::World world(line->infra, {}, 28);
    sg::TickOutput out;
    sg::Field field;
    for (int i = 0; i < 5; ++i) world.tick(field, out);
    const auto shown = [&](const sg::SignalId id) { return world.state().signals[ix(id)].shown; };
    std::size_t looked = 0;
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto id = static_cast<sg::SignalId>(i);
        const auto& s = in.signals[i];
        if (s.kind != sg::SignalKind::block || s.block_next == sg::SignalId::none || shown(id) != sg::Aspect::green) continue;
        ++looked;
        const auto with = [&](const sg::Seen what) {
            field.seen = {{s.block_next, what}};
            world.tick(field, out);
            return shown(id);
        };
        const auto next = shown(s.block_next);
        check(with(sg::Seen::closed) == sg::Aspect::yellow, "the next one closed: yellow (" + s.key + ")");
        check(shown(s.block_next) == next, "the next one's own lights stay ours");
        check(with(sg::Seen::reduced) == sg::Aspect::yellow_flashing, "the next one with two yellows: the yellow flashing (" + s.key + ")");
        check(with(sg::Seen::open) == sg::Aspect::green, "the next one open: as we have it");
        field.seen.clear();
        world.tick(field, out);
        check(shown(id) == sg::Aspect::green, "nobody else lights any: as it was");
    }
    check(looked > 0, "there are open block signals on the line");
    // Closed by us and seen open: closed all the same.
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto& s = in.signals[i];
        if (s.kind != sg::SignalKind::block || shown(static_cast<sg::SignalId>(i)) != sg::Aspect::yellow) continue;
        field.seen = {{s.block_next, sg::Seen::open}};
        world.tick(field, out);
        check(shown(static_cast<sg::SignalId>(i)) == sg::Aspect::yellow, "seen open, closed by our own word: closed (" + s.key + ")");
        break;
    }
    // What is seen is not the state's own: no hash and no console knows it.
    auto copy = world.state();
    copy.seen = {{static_cast<sg::SignalId>(0), sg::Seen::closed}};
    check(sg::state_hash(copy, in) == sg::state_hash(world.state(), in), "what is seen is not in the state's hash");
}

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::english);
    hashes();
    reading();
    mistakes();
    on_the_map();
    own_aspects();
    zones();
    seen();
    if (failures == 0) std::cout << "signalling file: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
