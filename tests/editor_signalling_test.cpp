// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's Signalling window (editor/src/signalling_tools.hpp, docs/editor.md "Signalling"): two stations laid from
// nothing by the editor's own commands (points, tracks, signals, labels), the interlocking built of them, its questions
// answered, a station's lights checked against the lamps of the masts, saved, opened again; edits through a rebuild, a
// signal moved, points taken away, a conflict; the undo; the same line as the server makes of the built route.
//
// `--pictures <folder>`: its windows too, in Russian.

#include <openrts/assets/route_content.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/signalling/author.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/signalling/signalling_file.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "editor_host.hpp"
#include "imgui_picture.hpp"
#include "test_temp.hpp"

using namespace openrts;
namespace fs = std::filesystem;
namespace json5 = core::json5;
using tests::Editor;

namespace {

int failures = 0;
void check(const bool condition, const std::string& text) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << text << '\n';
}

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}
std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

// A straight of 25 m, points of a 10 m straight and a 5 degree arc of 300 m to the right.
constexpr const char* sections_text =
    "SIMISA@@@@@@@@@@JINX0T0t______\r\n\r\nTrackSections ( 3\r\n"
    "\tTrackSection ( 1 SectionSize ( 1.5 25 ) )\r\n\tTrackSection ( 2 SectionSize ( 1.5 26.15 ) )\r\n\tTrackSection ( 3 SectionSize ( 1.5 26.18 ) SectionCurve ( 300 5 ) )\r\n)\r\n"
    "TrackShapes ( 2\r\n"
    "\tTrackShape ( 1 FileName ( A1t25mStrt.s ) NumPaths ( 1 ) SectionIdx ( 1 0 0 0 0 1 ) )\r\n"
    "\tTrackShape ( 7 FileName ( A1tPnt5dRgt.s ) NumPaths ( 2 ) SectionIdx ( 1 0 0 0 0 2 ) SectionIdx ( 1 0 0 0 0 3 ) MainRoute ( 0 ) )\r\n)\r\n";

// The masts of the map: a head of five lamps (yellow, green, red, yellow, white) and a dwarf of two (blue, white).
std::string signal_config_text() {
    const auto state = [](const int index, const std::string& name, const std::vector<std::string>& lamps) {
        std::string out = " SignalDrawState ( " + std::to_string(index) + " \"" + name + "\" DrawLights ( " + std::to_string(lamps.size());
        for (const auto& lamp : lamps) out += " DrawLight ( " + lamp + " )";
        return out + " ) )";
    };
    const auto lamp = [](const int index, const std::string& colour, const std::string& height) {
        return " SignalLight ( " + std::to_string(index) + " \"" + colour + " Light\" Position ( 0 " + height + " 0.2 ) Radius ( 0.1 ) )";
    };
    const std::string flashing = " SignalFlags ( FLASHING )";
    return "SIMISA@@@@@@@@@@JINX0G0t______\r\n\r\n"
           "LightTextures ( 1 LightTex ( \"t\" \"t.ace\" 0 0 1 1 ) )\r\n"
           "LightsTab ( 5 LightsTabEntry ( \"Red Light\" Colour ( 255 255 0 0 ) ) LightsTabEntry ( \"Yellow Light\" Colour ( 255 255 200 0 ) )"
           " LightsTabEntry ( \"Green Light\" Colour ( 255 0 255 0 ) ) LightsTabEntry ( \"White Light\" Colour ( 255 255 255 255 ) )"
           " LightsTabEntry ( \"Blue Light\" Colour ( 255 0 0 255 ) ) )\r\n"
           "SignalTypes ( 2\r\n"
           "SignalType ( \"T_Main\" SignalFnType ( NORMAL ) SignalLightTex ( \"t\" ) SignalLights ( 5"
           + lamp(0, "Yellow", "6.0") + lamp(1, "Green", "5.7") + lamp(2, "Red", "5.4") + lamp(3, "Yellow", "5.1") + lamp(4, "White", "4.8")
           + " ) SignalDrawStates ( 8" + state(0, "Red", {"2"}) + state(1, "Yellow", {"0"}) + state(2, "Green", {"1"}) + state(3, "TwoYellow", {"0", "3"})
           + state(4, "FlashYellow", {"0" + flashing, "3"}) + state(5, "White", {"4"}) + state(6, "Call", {"2", "4" + flashing}) + state(7, "OneFlash", {"0" + flashing})
           + " ) SignalAspects ( 6 SignalAspect ( STOP \"Red\" ) SignalAspect ( RESTRICTING \"White\" ) SignalAspect ( APPROACH_1 \"TwoYellow\" )"
             " SignalAspect ( APPROACH_2 \"Yellow\" ) SignalAspect ( APPROACH_3 \"FlashYellow\" ) SignalAspect ( CLEAR_2 \"Green\" ) ) SignalNumClearAhead ( 3 ) )\r\n"
             "SignalType ( \"T_Shunt\" SignalFnType ( NORMAL ) SignalLightTex ( \"t\" ) SignalLights ( 2"
           + lamp(0, "Blue", "1.0") + lamp(1, "White", "0.7") + " ) SignalDrawStates ( 2" + state(0, "Blue", {"0"}) + state(1, "White", {"1"})
           + " ) SignalAspects ( 2 SignalAspect ( STOP \"Blue\" ) SignalAspect ( RESTRICTING \"White\" ) ) SignalNumClearAhead ( 1 ) )\r\n)\r\n"
             "SignalShapes ( 2\r\n"
             "SignalShape ( \"main.s\" \"Mast\" SignalSubObjs ( 1 SignalSubObj ( 0 \"HEAD\" \"Head\" SigSubType ( SIGNAL_HEAD ) SigSubSType ( \"T_Main\" ) ) ) )\r\n"
             "SignalShape ( \"dwarf.s\" \"Dwarf\" SignalSubObjs ( 1 SignalSubObj ( 0 \"HEAD\" \"Head\" SigSubType ( SIGNAL_HEAD ) SigSubSType ( \"T_Shunt\" ) ) ) )\r\n)\r\n"
             "ScriptFiles ( )\r\n";
}

std::string place(const double x, const double z) {
    const int tile = static_cast<int>(std::floor((z + 1024.0) / 2048.0));
    return R"({"tile_x":0,"tile_z":)" + std::to_string(tile) + R"(,"x":)" + std::to_string(x) + R"(,"z":)" + std::to_string(z - tile * 2048.0) + R"(,"y":100})";
}

// A tool's answer as its JSON.
struct Said {
    bool error = true;
    std::string text;
    json5::Value value;
    [[nodiscard]] std::string string(const char* name) const {
        const auto* v = value.is_object() ? value.find(name) : nullptr;
        return v && v->is_string() ? v->string : std::string();
    }
    [[nodiscard]] double number(const char* name) const {
        const auto* v = value.is_object() ? value.find(name) : nullptr;
        return v && v->is_number() ? v->number : -1.0;
    }
    [[nodiscard]] bool find_true(const char* name) const {
        const auto* v = value.is_object() ? value.find(name) : nullptr;
        return v && v->is_boolean() && v->boolean;
    }
    [[nodiscard]] const std::vector<json5::Value>& list(const char* name) const {
        static const std::vector<json5::Value> none;
        const auto* v = value.is_object() ? value.find(name) : nullptr;
        return v && v->is_array() ? v->items : none;
    }
};
std::string string_in(const json5::Value& value, const char* name) {
    const auto* v = value.find(name);
    return v && v->is_string() ? v->string : std::string();
}
double number_in(const json5::Value& value, const char* name) {
    const auto* v = value.find(name);
    return v && v->is_number() ? v->number : -1.0;
}

struct Hand {
    std::unique_ptr<Editor> e;

    Said ask(const std::string& tool, const std::string& arguments) {
        Said out;
        const auto body = e->call(tool, arguments);
        const auto parsed = json5::parse(body);
        const auto* result = parsed.ok() ? parsed.value->find("result") : nullptr;
        if (!result) {
            out.text = body;
            return out;
        }
        const auto* failed = result->find("isError");
        out.error = failed && failed->boolean;
        if (const auto* content = result->find("content"); content && !content->items.empty()) out.text = string_in(content->items[0], "text");
        if (const auto answer = json5::parse(out.text); answer.ok()) out.value = *answer.value;
        return out;
    }
    Said make(const std::string& tool, const std::string& arguments) {
        auto said = ask(tool, arguments);
        check(!said.error, tool + " " + arguments + ": " + said.text.substr(0, 400));
        return said;
    }
    static std::string id_of(const Said& said) {
        for (const char* name : {"object", "id"})
            if (const auto* o = said.value.is_object() ? said.value.find(name) : nullptr) {
                if (o->is_number()) return std::to_string(static_cast<std::uint64_t>(o->number));
                if (o->is_object()) return std::to_string(static_cast<std::uint64_t>(number_in(*o, "id")));
            }
        check(false, "an object: " + said.text.substr(0, 300));
        return "0";
    }
    std::string points(const double x, const double z, const double heading, const bool mirrored) {
        return id_of(make("track_lay_piece", R"({"shape":7,"magnet":false,"mirrored":)" + std::string(mirrored ? "true" : "false") + R"(,"heading":)" + std::to_string(heading) + R"(,"at":)" + place(x, z) + "}"));
    }
    static std::string end(const std::string& id, const int index) { return R"({"id":)" + id + R"(,"index":)" + std::to_string(index) + "}"; }
    std::string track(const std::string& from, const std::string& to, const std::string& points) {
        std::string arguments = R"({"radius":300,"transition":0,"profile":"straight","points":[)" + points + "]";
        if (!from.empty()) arguments += R"(,"from":)" + from;
        if (!to.empty()) arguments += R"(,"to":)" + to;
        return id_of(make("track_draw", arguments + "}"));
    }
    // A signal for the trains running north (`odd`) or south, on its trains' right.
    std::string signal(const std::string& shape, const double x, const double z, const bool odd, const std::string& letter, const std::string& on = {}) {
        return id_of(make("track_place_signal", R"({"shape":")" + shape + R"(","letter":")" + letter + R"(","place":)" + place(x + (odd ? 2.0 : -2.0), z) +
                                                    (on.empty() ? std::string() : R"(,"track":)" + on) + "}"));
    }
};

struct Yard { // a station's objects
    std::string south, north, main, side;
};

// The questions of a kind.
std::vector<json5::Value> of_kind(const Said& questions, const std::string& kind) {
    std::vector<json5::Value> out;
    for (const auto& q : questions.list("questions"))
        if (string_in(q, "kind") == kind) out.push_back(q);
    return out;
}
const json5::Value* station(const Said& built, const std::string& name) {
    for (const auto& s : built.list("stations"))
        if (string_in(s, "name") == name) return &s;
    return nullptr;
}

} // namespace

int main(int argc, char** argv) {
    const fs::path pictures = argc >= 3 && std::string_view(argv[1]) == "--pictures" ? fs::path(argv[2]) : fs::path();
    if (!pictures.empty()) fs::create_directories(pictures);
    ui::set_ui_language(pictures.empty() ? ui::UiLanguage::english : ui::UiLanguage::russian);
    std::error_code ec;
    const auto scratch = tests::test_temp_folder("openrts_editor_signalling_test");
    fs::remove_all(scratch, ec);
    const auto game = scratch / "game", root = scratch / "Scb_a", out = game / "ROUTES_OPENRTS" / "Scb_a";
    write(game / "GLOBAL" / "tsection.dat", sections_text);
    std::string error;
    {
        const auto made = project::create_project(root, "Scb_a", "Scb_a", error);
        check(made.has_value(), "a project: " + error);
        if (!made) return 1;
        write(made->content() / "Scb_a.trk", "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Scb_a ) )\n");
        write(made->content() / "sigcfg.dat", signal_config_text());
        check(project::write_route_scene(*made, error), "its route scene: " + error);
        const auto built = project::build_project(*made, {.installation = game, .output = out, .jobs = 2, .version = "test"});
        check(built.ok(), "it builds: " + built.error);
    }

    tests::overwrite_freed_imgui();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    ui::look::install(1.0f);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    std::shared_ptr<const editor::SignalsShown> lamps; // what the viewer was given to draw
    std::optional<json5::Value> camera;
    const auto open = [&] {
        Hand h;
        h.e = std::make_unique<Editor>();
        auto& e = *h.e;
        e.check = check;
        e.vfs.mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Scb_a")});
        e.vfs.mount_directory(game / "GLOBAL", {.mount_point = *core::VirtualPath::parse("GLOBAL")});
        e.vfs.build_index();
        e.content = assets::RouteContent::open(e.vfs, *core::VirtualPath::parse("ROUTES/Scb_a"));
        e.port = tests::free_port();
        e.bridge.vfs = [&e] { return std::shared_ptr<const core::Vfs>(&e.vfs, [](const core::Vfs*) {}); };
        e.bridge.show_signals = [&](std::shared_ptr<const editor::SignalsShown> shown) { lamps = std::move(shown); };
        e.bridge.set_camera = [&](const json5::Value& at) {
            camera = at;
            return std::string();
        };
        e.host = std::make_unique<editor::Host>(editor::Options{
            .layout_file = scratch / "layout.ini",
            .settings_file = scratch / "editor.json5",
            .version = "test",
            .mcp_port = e.port,
            .mcp_token = Editor::token,
            .installation = game,
            .project = root,
            .autosave_seconds = 0.0,
        });
        e.host->set_bridge(e.bridge);
        e.settle();
        return h;
    };
    const auto window = [] { return ImGui::FindWindowByName("###editor_signalling"); };
    const auto shot = [&](Hand& h, const std::string& name, const std::vector<ImVec2>& sizes = {{1920.0f, 1080.0f}}) {
        if (pictures.empty()) return;
        for (const auto size : sizes) {
            h.e->display = size;
            h.e->step(12);
            const auto file = pictures / (name + "_" + std::to_string(static_cast<int>(size.x)) + ".png");
            check(tests::write_imgui_picture(file, IM_COL32(96, 112, 96, 255)), file.string());
        }
        h.e->display = {1600.0f, 900.0f};
        h.e->step(4);
    };

    auto h = open();
    // The window before anything is built.
    h.e->menu("Tools", ui::tr("Signalling"));
    h.e->step(3);
    check(window() && window()->WasActive, "Tools > Signalling opens the window");
    shot(h, "1_pusto", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    {
        const auto nothing = h.ask("signalling_build", "{}");
        check(!nothing.text.empty(), "nothing laid yet: it says so: " + nothing.text);
    }

    // Two stations of a main track and a side one, laid by the editor's own commands.
    const auto yard = [&](const double from, const double to) {
        Yard y;
        y.south = h.points(0.0, from, 0.0, false);
        y.north = h.points(0.0, to, 180.0, true);
        y.main = h.track(Hand::end(y.south, 1), Hand::end(y.north, 1), "");
        y.side = h.track(Hand::end(y.south, 2), Hand::end(y.north, 2), place(5.3, from + 80.0) + "," + place(5.3, to - 80.0));
        return y;
    };
    const auto a = yard(-3000.0, -1800.0), b = yard(1800.0, 3000.0);
    const auto west = h.track(Hand::end(a.south, 0), "", place(0.0, -5000.0));
    const auto middle = h.track(Hand::end(a.north, 0), Hand::end(b.south, 0), "");
    const auto east = h.track(Hand::end(b.north, 0), "", place(0.0, 5000.0));
    std::map<std::string, std::string> masts; // "Берёзово Н" -> id
    const auto station_signals = [&](const std::string& name, const Yard& y, const double from, const double to, const std::string& before, const std::string& after) {
        masts[name + " Н"] = h.signal("main.s", 0.0, from - 200.0, true, "Н", before);
        masts[name + " Ч"] = h.signal("main.s", 0.0, to + 200.0, false, "Ч", after);
        masts[name + " Н1"] = h.signal("main.s", 0.0, to - 60.0, true, "Н1", y.main);
        masts[name + " Н2"] = h.signal("main.s", 5.3, to - 90.0, true, "Н2", y.side);
        masts[name + " Ч1"] = h.signal("main.s", 0.0, from + 60.0, false, "Ч1", y.main);
        masts[name + " Ч2"] = h.signal("main.s", 5.3, from + 90.0, false, "Ч2", y.side);
        // The main track's platform names the station.
        h.make("track_place_platform", R"({"name":"1","station":")" + name + R"(","length":300,"track":)" + y.main + R"(,"place":)" + place(2.0, (from + to) / 2.0) + "}");
    };
    station_signals("Берёзово", a, -3000.0, -1800.0, west, middle);
    station_signals("Сосновка", b, 1800.0, 3000.0, middle, east);
    // Block signals between them, one of each way; a dwarf with no letter at the points of Берёзово.
    masts["1"] = h.signal("main.s", 0.0, -100.0, true, "1", middle);
    masts["2"] = h.signal("main.s", 0.0, 100.0, false, "2", middle);
    masts["dwarf"] = h.signal("dwarf.s", 0.0, -3040.0, true, "", west);

    // Its platforms name the stations, and no track has a number: said, with the numbers proposed.
    auto built = h.ask("signalling_build", "{}");
    check(built.error && !built.text.empty(), "no track with a number: no signalling yet: " + built.text);
    auto asked = h.make("signalling_questions", "{}");
    auto theirs = of_kind(asked, "no_tracks");
    check(theirs.size() == 2 && string_in(theirs[0], "place") == "Берёзово" && theirs[0].find("answers")->items[0].string == ui::trf("Track %s", "1"), "both stations' tracks asked for: " + asked.text);
    shot(h, "2_bez_nomerov");
    for (const auto& q : theirs) h.make("signalling_answer", R"({"key":")" + string_in(q, "key") + "\"}");

    const auto build = [&] { return h.make("signalling_build", "{}"); };
    const auto ask = [&] { return h.make("signalling_questions", "{}"); };
    const auto history = [&](const char* what) { h.make("objects_history", std::string(R"({"action":")") + what + "\"}"); };
    const auto edit = [&](const std::string& id, const std::string& more = {}) { return h.make("signalling_edit", R"({"id":)" + id + (more.empty() ? "" : "," + more) + "}"); };
    const auto answered = [&](const json5::Value& q, const int number = 0) { h.make("signalling_answer", R"({"key":")" + string_in(q, "key") + R"(","answer":)" + std::to_string(number) + "}"); };
    const auto key_of = [](const std::vector<json5::Value>& list, const std::string& place) -> std::optional<json5::Value> {
        for (const auto& q : list)
            if (string_in(q, "place") == place) return q;
        return std::nullopt;
    };

    // The stations with every route their tracks and signals give: in from either end, out to either, a train a track.
    built = build();
    check(built.list("stations").size() == 2 && built.number("routes") == 16.0, "two stations: " + built.text);
    for (const char* name : {"Берёзово", "Сосновка"}) {
        const auto* s = station(built, name);
        check(s && number_in(*s, "trains_in") == 4.0 && number_in(*s, "trains_out") == 4.0 && number_in(*s, "left_out") == 0.0, std::string(name) + ": four ways in, four out: " + built.text);
    }
    const std::string between = "Берёзово — Сосновка";
    check(std::any_of(built.list("stretches").begin(), built.list("stretches").end(), [&](const json5::Value& s) { return string_in(s, "name") == between && string_in(s, "block") == "ab3"; }),
          "the stretch between them by its block signals: " + built.text);
    const std::map<std::string, std::string> found{{"1", "block"}, {"2", "block"}, {"dwarf", "none"}, {"Берёзово Н", "entry"}, {"Берёзово Ч", "entry"}, {"Берёзово Н1", "exit"}, {"Берёзово Ч2", "exit"}, {"Сосновка Ч", "entry"}, {"Сосновка Н2", "exit"}};
    for (const auto& [name, purpose] : found) {
        const auto now = edit(masts[name]);
        check(now.string("purpose") == purpose && now.string("found") == purpose, name + ": what it is for is found: " + now.text);
    }

    // What it asks: the side tracks' numbers, the dwarf's letter.
    asked = ask();
    std::cout << "asked: " << asked.text << "\n";
    theirs = of_kind(asked, "no_number");
    auto unnamed = of_kind(asked, "no_letter");
    check(theirs.size() == 2 && unnamed.size() == 1 && string_in(unnamed[0], "place") == "Берёзово" && asked.number("count") == 3.0, "three questions: " + asked.text);
    check(!unnamed.empty() && number_in(unnamed[0], "id") == std::stod(masts["dwarf"]), "the dwarf's own object: " + asked.text);
    // A click goes there.
    camera.reset();
    if (!unnamed.empty()) h.make("signalling_questions", R"({"go_to":")" + string_in(unnamed[0], "key") + "\"}");
    check(camera.has_value(), "the camera is taken to a question's place");
    shot(h, "3_sobrano", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});

    // The number proposed goes onto the map, one step of the undo, and the interlocking has it.
    if (const auto q = key_of(theirs, "Берёзово")) answered(*q);
    asked = ask();
    check(of_kind(asked, "no_number").size() == 1 && !key_of(of_kind(asked, "no_number"), "Берёзово"), "answered: asked no more: " + asked.text);
    auto lights = h.make("signalling_check", R"({"station":"Берёзово","signal":"Н"})");
    check(lights.list("ends").size() == 2 && string_in(lights.list("ends")[1], "to") == "2П", "the track is «2П» now: " + lights.text);
    history("undo");
    check(of_kind(ask(), "no_number").size() == 2, "undone: asked again");
    history("redo");
    check(of_kind(ask(), "no_number").size() == 1, "done again");
    // The dwarf's letter, and what a letter М is for.
    if (!unnamed.empty()) {
        check(string_in(unnamed[0], "key").find("no_letter") != std::string::npos && unnamed[0].find("answers")->items.size() == 2, "a letter is proposed: " + asked.text);
        answered(unnamed[0]);
    }
    auto dwarf = edit(masts["dwarf"]);
    check(dwarf.string("letter") == "М1" && dwarf.string("purpose") == "shunting", "the dwarf is «М1»: " + dwarf.text);
    built = build();
    check(station(built, "Берёзово") && number_in(*station(built, "Берёзово"), "shunting") > 0.0, "shunting routes from it: " + built.text);

    // Set aside, asked again.
    if (const auto q = key_of(of_kind(ask(), "no_number"), "Сосновка")) answered(*q, 1);
    asked = ask();
    check(asked.number("set_aside") == 1.0 && of_kind(asked, "no_number").empty(), "«Не важно»: set aside: " + asked.text);
    h.make("signalling_answer", R"({"ask_again":true})");
    check(ask().number("set_aside") == 0.0, "asked again");
    if (const auto q = key_of(of_kind(ask(), "no_number"), "Сосновка")) answered(*q, 1);
    check(ask().number("count") == 0.0, "no question is left");
    shot(h, "5_bez_voprosov");

    // The lights: what the signal shows, what burns on its mast in the picture, as in the game.
    const auto burning = [&](const double x, const double z, const bool odd) {
        std::string out;
        if (!lamps) return std::string("the game's own");
        for (const auto& object : lamps->system->objects()) {
            const auto& p = object.placement.position;
            if (std::abs(p.tile_x * 2048.0 + p.x - (x + (odd ? 2.5 : -2.5))) > 1.5 || std::abs(p.tile_z * 2048.0 + p.z - z) > 3.0) continue;
            if (!lamps->objects.contains({p.tile_x, p.tile_z, object.placement.uid})) return std::string("not drawn");
            for (const auto head : object.heads)
                for (const auto& light : simulation::head_lights(lamps->system->heads()[head], lamps->system->config())) {
                    static constexpr const char* names[] = {"red", "yellow", "green", "white", "blue", "other"};
                    out += (out.empty() ? "" : "+") + std::string(names[static_cast<std::size_t>(light.colour)]) + (light.flashing ? " flashing" : "");
                }
            return out.empty() ? std::string("dark") : out;
        }
        return std::string("no such mast");
    };
    struct Case {
        const char *signal, *to;
        int ahead;
        const char *lamps;
        double x, z;
        bool odd;
    };
    const Case cases[] = {
        {"Н", "", 1, "red", 0.0, -3200.0, true},
        {"Н", "1П", 0, "red", 0.0, -3200.0, true},
        {"Н", "1П", 1, "yellow", 0.0, -3200.0, true},
        {"Н", "1П", 2, "green", 0.0, -3200.0, true},
        {"Н", "1П", 3, "green", 0.0, -3200.0, true},
        {"Н", "2П", 1, "yellow+yellow", 0.0, -3200.0, true},
        {"Н", "2П", 2, "yellow flashing+yellow", 0.0, -3200.0, true},
        {"Н1", "Сосновка", 1, "yellow", 0.0, -1860.0, true},
        {"Н1", "Сосновка", 2, "green", 0.0, -1860.0, true},
        {"Н2", "Сосновка", 1, "yellow", 5.3, -1890.0, true},
        {"Ч", "2П", 1, "yellow+yellow", 0.0, -1600.0, false},
        {"М1", "1П", 1, "white", 0.0, -3040.0, true},
    };
    for (const auto& c : cases) {
        const auto now = h.make("signalling_check", R"({"station":"Берёзово","signal":")" + std::string(c.signal) + (*c.to ? R"(","to":")" + std::string(c.to) : std::string()) + R"(","ahead":)" + std::to_string(c.ahead) + "}");
        h.e->step(2);
        const auto on = burning(c.x, c.z, c.odd);
        const auto name = std::string(c.signal) + " → " + c.to + ", " + std::to_string(c.ahead) + " free";
        check(on == c.lamps, name + ": " + c.lamps + " on the mast, not " + on + ": " + now.text);
        check(!now.string("why").empty() && !now.string("aspect").empty() && !now.string("lamps").empty(), name + ": what and why: " + now.text);
        std::cout << name << ": " << now.string("aspect") << " | " << now.string("lamps") << " | " << now.string("why") << "\n";
        if (std::string_view(c.to) == "2П" && c.ahead == 2) shot(h, "4_proverka", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
        if (std::string_view(c.to) == "1П" && c.ahead == 0) shot(h, "4_proverka_zanyato");
    }
    // The next signals burn as the train will meet them.
    h.make("signalling_check", R"({"station":"Берёзово","signal":"Н","to":"1П","ahead":3})");
    h.e->step(2);
    check(burning(0.0, -1860.0, true) == "green" && burning(0.0, -1600.0, false) == "red", "past it «Н1» is open, «Ч» against it is not: " + burning(0.0, -1860.0, true) + ", " + burning(0.0, -1600.0, false));
    check(h.ask("signalling_check", R"({"station":"Берёзово","signal":"Н","to":"9П"})").error, "a track no route goes to is refused");
    // Esc puts the signal down, then the check, and the map has its own lights back.
    h.make("set_tool", R"({"tool":"select"})");
    h.e->key(ImGuiKey_Escape);
    check(lamps != nullptr, "Esc: the signal is put down, the station stays");
    h.e->key(ImGuiKey_Escape);
    check(lamps == nullptr, "Esc again: the game's own lights are back");
    h.make("signalling_check", R"({"station":"Берёзово"})");
    h.e->step(3);
    check(lamps != nullptr, "checked again");
    h.make("signalling_check", R"({"stop":true})");
    h.e->step(3);
    check(lamps == nullptr, "stopped: the game's own lights are back");

    // The author's own values: a stretch's block, a signal's purpose; undone, done again, given back.
    auto stretch = h.make("signalling_edit", R"({"stretch":")" + between + R"(","block":"pab"})");
    check(stretch.string("block") == "pab" && stretch.string("block_found") == "ab3" && stretch.string("block_origin") == "by hand", "a semi-automatic block by hand: " + stretch.text);
    history("undo");
    check(edit(masts["1"]).string("block") == "ab3", "undone");
    history("redo");
    check(edit(masts["1"]).string("block") == "pab", "done again");
    check(edit(masts["1"], R"("block":"found")").string("block_origin") == "found", "the found one taken back");
    h.make("signalling_edit", R"({"stretch":")" + between + R"(","block":"ab4"})");
    auto exit2 = edit(masts["Берёзово Н2"], R"("purpose":"route")");
    check(exit2.string("purpose") == "route" && exit2.string("found") == "exit" && exit2.find_true("by_hand"), "«Н2» a route signal by hand: " + exit2.text);
    // Said to be a group signal beside its purpose: one step of the undo, in the list of what is set by hand. No tracks
    // without signals lead to it here, so it is not taken.
    edit(masts["Берёзово Н2"], R"("group":"2, 3")");
    const auto grouped = h.make("signalling_edits", R"({})");
    check(grouped.text.find("2, 3") != std::string::npos && grouped.text.find("\"taken\": false") != std::string::npos, "a group signal by hand: " + grouped.text);
    if (!pictures.empty()) {
        h.make("objects_choose", R"({"keys":[{"track":true,"id":)" + masts["Берёзово Н2"] + "}]}");
        shot(h, "6_inspektor_gruppovoj", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});
    }
    history("undo");
    check(h.make("signalling_edits", R"({})").text.find("2, 3") == std::string::npos, "undone, the purpose stays");
    if (!pictures.empty()) {
        h.make("objects_choose", R"({"keys":[{"track":true,"id":)" + masts["1"] + "}]}");
        shot(h, "6_inspektor_perehod_vverhu");
        // The rows shown are the window's own scroll.
        if (auto* inspector = ImGui::FindWindowByName("###inspector_properties")) ImGui::SetScrollY(inspector, 0.0f);
        shot(h, "6_inspektor_perehod", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});
        h.make("objects_choose", R"({"keys":[{"track":true,"id":)" + masts["Берёзово Н2"] + "}]}");
        shot(h, "6_inspektor", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    }

    // The station in detail: its routes, tracks, what its signals show; the edits of each kind, one step of the undo each.
    const auto detail = [&](const std::string& more) { return h.make("signalling_station", R"({"station":"Берёзово")" + (more.empty() ? "" : "," + more) + "}"); };
    const auto rule = [&](const std::string& what) { return h.make("signalling_rule", R"({"station":"Берёзово",)" + what + "}"); };
    const std::string to_side = "Н → 2П", to_main = "Н → 1П";
    auto detailed = detail("");
    check(detailed.number("count") >= 8.0 && detailed.list("routes").size() == static_cast<std::size_t>(detailed.number("count")), "its routes: " + detailed.text);
    check(detail(R"("find":"Н → 2")").number("count") == 1.0 && detail(R"("find":"ничего такого")").number("count") == 0.0, "found by the words");
    check(detail(R"("limit":2,"offset":1)").list("routes").size() == 2, "a page of them");
    shot(h, "8_podrobno", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    auto route = detail(R"("route":")" + to_side + "\"");
    const auto speed_found = route.number("speed_found");
    camera.reset();
    detail(R"("go_to":true,"route":")" + to_side + "\"");
    check(camera.has_value(), "the camera is taken to a route");
    check(route.string("name") == to_side && !route.list("sections").empty() && !route.list("not_together").empty() && !route.find_true("by_hand"), "one in full: " + route.text);
    shot(h, "8_marshrut", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    detail(R"("page":"tracks")");
    shot(h, "8_puti", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    auto shows = detail(R"("page":"aspects")");
    check(!shows.list("signals").empty() && shows.list("lamps_missing").size() == 1, "what its signals show: " + shows.text);
    shot(h, "8_pokazaniya", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    detail(R"("page":"bans")");
    shot(h, "8_zapretov_net", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});

    route = rule(R"("route":")" + to_side + R"(","speed":25)");
    check(route.number("speed") == 25.0 && route.number("speed_found") == speed_found && route.find_true("by_hand"), "its speed by hand: " + route.text);
    history("undo");
    check(!detail(R"("route":")" + to_side + "\"").find_true("by_hand"), "undone");
    history("redo");
    route = rule(R"("route":")" + to_main + R"(","enabled":false)");
    check(!route.find_true("enabled"), "switched off: " + route.text);
    check(h.ask("signalling_rule", R"({"station":"Берёзово","route":"Н → 9П","enabled":false})").error, "no such route: refused");
    {
        // A flank switch of its own: the other end's points, in minus.
        std::string other, why;
        const auto areas = detail(R"("page":"tracks")");
        for (const auto& s : areas.list("sections"))
            if (const auto* list = s.find("switches"))
                for (const auto& w : list->items) {
                    const auto said = h.ask("signalling_rule", R"({"station":"Берёзово","route":")" + to_side + R"(","flank":")" + w.string + R"(","at":"minus"})");
                    if (!said.error) other = w.string, route = said;
                    else why += said.text + "; ";
                }
        check(!other.empty() && route.list("flank").size() == 1 && route.list("flank")[0].string == other + "-", "a flank switch by hand: " + why + route.text);
    }
    auto track = rule(R"("track":"2","use":["freight","shunting"],"coded":"yes")");
    check(track.list("use").size() == 2 && track.find_true("coded") && track.find_true("by_hand"), "whom the track is for, its codes: " + track.text);
    check(h.ask("signalling_rule", R"({"station":"Берёзово","ban":{"signal":"Берёзово:Н","if":[{"section":"Берёзово:НЕТ"}],"text":"Причина"}})").error, "a ban of what there is not is refused");
    check(h.ask("signalling_rule", R"({"station":"Берёзово","ban":{"signal":"Берёзово:Н","if":[{"section":"Берёзово:2П"}]}})").error, "a ban with no reason is refused");
    const std::string reason = "На втором пути стоят вагоны";
    auto bans = rule(R"("ban":{"signal":"Берёзово:Н","if":[{"section":"Берёзово:2П"}],"text":")" + reason + "\"}");
    check(bans.list("bans").size() == 1 && string_in(bans.list("bans")[0], "text") == reason && !bans.list("bans")[0].find("problem"), "a ban: " + bans.text);
    bans = rule(R"("ban_number":0,"ban":{"route":"Берёзово:Н-2П","if":[{"route":"Берёзово:Ч-1П"},{"section":"Берёзово:1П"}],"text":")" + reason + "\"}");
    if (bans.list("bans").empty() || bans.list("bans")[0].find("problem")) std::cout << bans.text << "\n";
    history("undo");
    detail(R"("page":"bans")");
    shot(h, "9_zaprety", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    if (!pictures.empty()) {
        detail(R"("ban_form":0)");
        shot(h, "9_zapret_forma", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
        // The window by itself, as large as a second screen gives it: the diagram and its layers.
        h.make("signalling_station", R"({"close":true})");
        ImGui::DockContextQueueUndockWindow(ImGui::GetCurrentContext(), window());
        h.e->step(2);
        const auto large = [&](const std::string& what, const std::string& name) {
            detail(what);
            for (const auto size : {ImVec2{1920.0f, 1080.0f}, ImVec2{2560.0f, 1440.0f}}) {
                h.e->display = size;
                h.e->step(2);
                ImGui::SetWindowPos(window(), {size.x * 0.08f, size.y * 0.1f});
                ImGui::SetWindowSize(window(), {size.x * 0.8f, size.y * 0.8f});
                shot(h, name, {size});
            }
        };
        large(R"("sections":true,"route":")" + to_side + "\"", "10_bolshoe_marshrut");
        large(R"("sections":true,"page":"tracks","track":"2П")", "10_bolshoe_put");
        large(R"("ban_form":-1)", "10_bolshoe_zapret");
        large(R"("page":"aspects")", "10_bolshoe_pokazaniya");
        ImGui::DockBuilderDockWindow("###editor_signalling", ImGui::FindWindowByName("###editor_assets")->DockId);
        h.e->step(3);
    }
    detail(R"("sections":true)");
    detail(R"("route":")" + to_side + "\"");
    shot(h, "9_marshrut_vruchnuyu", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    detail(R"("sections":false,"page":"tracks","track":"2П")");
    shot(h, "9_put_vruchnuyu", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    auto by_hand = h.make("signalling_edits", R"({"show":true})");
    // The stretch, «Н2», two routes, the track, the ban.
    check(by_hand.number("count") == 6.0, "all that is by hand: " + by_hand.text);
    std::cout << by_hand.text << "\n";
    shot(h, "9_vruchnuyu", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}, {2560.0f, 1440.0f}});
    h.make("signalling_edits", R"({"show":false})");
    h.make("signalling_station", R"({"close":true})");
    shot(h, "9_spisok_s_pravkami", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});
    // The lights: a route off is refused; the ban says its author's words while the track is taken, and lets go.
    lights = h.make("signalling_check", R"({"station":"Берёзово","signal":"Н","to":"2П","ahead":2})");
    check(!lights.string("why").empty() && lights.string("why").find(reason) == std::string::npos, "the ban does not hold with the track free: " + lights.text);
    {
        const auto off = h.ask("signalling_check", R"({"station":"Берёзово","signal":"Н","to":"1П"})");
        check(off.error || off.string("why").find(ui::tr("The route is switched off by the map's author.")) != std::string::npos || off.list("ends").size() < 2, "a route switched off cannot be tried: " + off.text);
    }
    h.make("signalling_check", R"({"stop":true})");

    // Saved: the project's file; opened again: all of it is there, and the server makes the same line of the built route.
    const auto file = root / "Content" / "signalling.json5";
    check(!fs::exists(file), "nothing is written before a save");
    const auto before = build();
    history("save");
    h.e->settle();
    const auto text = read(file);
    std::cout << text;
    check(text.find("\"route\"") != std::string::npos && text.find("ab4") != std::string::npos && text.find("hidden_doubts") != std::string::npos, "the file has the edits:\n" + text);
    h.e.reset();
    h = open();
    {
        core::Vfs vfs;
        vfs.mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Scb_a")});
        vfs.mount_directory(game / "GLOBAL", {.mount_point = *core::VirtualPath::parse("GLOBAL")});
        vfs.build_index();
        const auto path = *core::VirtualPath::parse("ROUTES/Scb_a");
        std::vector<std::string> wrong;
        const auto author = signalling::load_signalling_file(vfs, path, wrong);
        const auto network = simulation::TrackNetwork::load(vfs, path, &error);
        check(network && author && wrong.empty(), "the built route has the track and the file: " + error);
        if (network && author) {
            const auto database = formats::load_route_database(vfs, path);
            const auto config = formats::load_signal_config(vfs, path);
            const auto places = signalling::signal_places(assets::signal_objects(vfs, path, signalling::signal_tiles(author->edits)));
            const auto made = signalling::build_route_line(*network, database, {}, {}, &config, nullptr, nullptr, 0.0f, {}, {.author = &author->edits, .places = &places});
            check(made.ok(), "the server's line: " + made.error);
            if (made.ok()) {
                const auto& in = *made.line->infra;
                const auto routes = static_cast<std::size_t>(std::count_if(in.routes.begin(), in.routes.end(), [](const auto& r) { return !r.beyond_entry; }));
                check(routes == static_cast<std::size_t>(before.number("routes")), "as many routes as the editor said: " + std::to_string(routes) + ", " + before.text);
                const auto n2 = in.signal("Берёзово:Н2");
                check(n2 != signalling::SignalId::none && in.at(n2).kind == signalling::SignalKind::route, "the edit counts there");
                const auto side = in.route("Берёзово:" + to_side), direct = in.route("Берёзово:" + to_main);
                const auto find = [&](const std::string& name) {
                    for (std::size_t i = 0; i < in.routes.size(); ++i)
                        if (!in.routes[i].beyond_entry && in.routes[i].name == name && in.at(in.routes[i].station).name == "Берёзово") return static_cast<signalling::RouteId>(i);
                    return signalling::RouteId::none;
                };
                const auto side_route = side != signalling::RouteId::none ? side : find(to_side), direct_route = direct != signalling::RouteId::none ? direct : find(to_main);
                check(side_route != signalling::RouteId::none && direct_route != signalling::RouteId::none && in.switched_off(direct_route) && !in.switched_off(side_route), "the route switched off is so there");
                check(in.author.bans.size() == 1 && in.author.bans[0].text == reason, "and the ban");
                check(!made.line->report.stretch_natures.empty() && std::any_of(made.line->report.stretch_natures.begin(), made.line->report.stretch_natures.end(), [](const auto& n) { return n.block_now() == signalling::BlockType::ab4; }), "the stretch's too");
            }
        }
    }
    built = build();
    check(built.number("routes") == before.number("routes") && built.number("questions") == 0.0 && built.number("set_aside") == 1.0, "opened again: the same signalling: " + built.text + " / " + before.text);
    check(edit(masts["Берёзово Н2"]).string("purpose") == "route" && edit(masts["1"]).string("block") == "ab4", "with the edits");

    const auto all_there = [&](const std::string& when) {
        const auto one = detail(R"("route":")" + to_side + "\""), two = detail(R"("route":")" + to_main + "\"");
        const auto tracks = detail(R"("page":"tracks")");
        const auto theirs_now = detail(R"("page":"bans")");
        h.make("signalling_station", R"({"close":true})");
        const auto list = tracks.list("sections");
        const auto second = std::find_if(list.begin(), list.end(), [](const json5::Value& s) { return string_in(s, "track") == "2"; });
        check(one.number("speed") == 25.0 && one.list("flank").size() == 1 && !two.find_true("enabled"), when + ": the routes' edits: " + one.text + two.text);
        check(second != list.end() && second->find("use")->items.size() == 2 && second->find("coded")->boolean, when + ": the track's: " + tracks.text);
        check(theirs_now.list("bans").size() == 1 && !theirs_now.list("bans")[0].find("problem"), when + ": the ban: " + theirs_now.text);
    };
    all_there("opened again");

    // The signal moved, into another tile too: the edit goes with it.
    h.make("track_object_attach", R"({"id":)" + masts["Берёзово Н2"] + R"(,"along":-250})");
    exit2 = edit(masts["Берёзово Н2"]);
    check(exit2.string("purpose") == "route" && exit2.find_true("by_hand"), "moved: the edit is still its: " + exit2.text);
    h.make("track_object_attach", R"({"id":)" + masts["Берёзово Н"] + R"(,"place":)" + place(2.0, -3380.0) + "}");
    all_there("the entry signal moved");
    // The main track gets another number: the edit of the route to it has no route, which is said; the rest stay, and with
    // the number back all of it is there again.
    const auto tree = h.make("objects_tree", R"({"track":true,"limit":500})");
    std::string label;
    for (const auto& o : tree.list("objects"))
        if (string_in(o, "name") == "Берёзово п.1" || string_in(o, "label") == "Берёзово п.1") label = std::to_string(static_cast<std::uint64_t>(number_in(o, "id")));
    check(!label.empty(), "the track's label: " + tree.text.substr(0, 600));
    h.make("track_platform", R"({"id":)" + label + R"(,"name":"Берёзово п.5"})");
    asked = ask();
    check(asked.number("count") == 1.0 && !asked.list("questions").empty() && string_in(asked.list("questions")[0], "kind") == "route_gone", "a route's edit with no route is a question: " + asked.text);
    check(detail(R"("route":"Н → 5П")").find_true("enabled") && detail(R"("route":")" + to_side + "\"").number("speed") == 25.0, "the others' edits stay");
    h.make("signalling_station", R"({"close":true})");
    shot(h, "9_marshruta_net", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});
    history("undo");
    check(ask().number("count") == 0.0, "the number back: nothing to ask");
    all_there("the number back");
    // Taken back, one by one, from the list of what is by hand: what openRTS finds counts again.
    {
        auto list = h.make("signalling_edits", "{}");
        const auto all = list.number("count");
        for (int left = static_cast<int>(all); left > 0; --left) {
            std::string which;
            for (const auto& e : list.list("edits"))
                if (string_in(e, "kind") != "signal" && string_in(e, "kind") != "stretch") which = std::to_string(static_cast<int>(number_in(e, "number")));
            if (which.empty()) break;
            list = h.make("signalling_edits", R"({"take_back":)" + which + "}");
        }
        check(list.number("count") == 2.0, "the stretch and the signal are left: " + list.text);
        const auto one = detail(R"("route":")" + to_side + "\""), two = detail(R"("route":")" + to_main + "\"");
        check(!one.find_true("by_hand") && one.number("speed") == speed_found && one.list("flank").empty() && two.find_true("enabled") && !two.find_true("by_hand"), "the found values are back: " + one.text + two.text);
        check(detail(R"("page":"bans")").list("bans").empty(), "no ban is left");
        h.make("signalling_station", R"({"close":true})");
        for (int i = static_cast<int>(all) - 2; i > 0; --i) history("undo");
        all_there("undone, step by step");
    }
    // Points taken away: the station is less, the edits stay and say so.
    h.make("objects_edit", R"({"action":"delete","keys":[{"track":true,"id":)" + a.north + "}]}");
    built = build();
    check(station(built, "Берёзово") && number_in(*station(built, "Берёзово"), "routes") < number_in(*station(before, "Берёзово"), "routes"), "the points gone: fewer routes: " + built.text);
    history("undo");
    built = build();
    check(built.number("routes") == before.number("routes"), "put back: as it was: " + built.text);
    // The signal itself taken away: the edit has no signal, and it is said; undone it is its again.
    h.make("objects_edit", R"({"action":"delete","keys":[{"track":true,"id":)" + masts["Берёзово Н2"] + "}]}");
    asked = ask();
    check(of_kind(asked, "signal_gone").size() == 1, "an edit with no signal is a question: " + asked.text);
    history("undo");
    check(of_kind(ask(), "signal_gone").empty() && edit(masts["Берёзово Н2"]).string("purpose") == "route", "undone: it is its again");

    // The map changed under the edit: neither is taken for the right one.
    edit(masts["Берёзово Н2"], R"("letter":"М3")");
    asked = ask();
    auto conflict = of_kind(asked, "function_conflict");
    check(conflict.size() == 1 && conflict[0].find("answers")->items.size() == 2, "a conflict is asked: " + asked.text);
    exit2 = edit(masts["Берёзово Н2"]);
    check(exit2.find_true("conflict") && exit2.string("purpose") == "shunting", "the map's value till then: " + exit2.text);
    h.make("show_window", R"({"window":"signalling"})");
    shot(h, "7_konflikt", {{1280.0f, 720.0f}, {1920.0f, 1080.0f}});
    if (!conflict.empty()) answered(conflict[0]);
    exit2 = edit(masts["Берёзово Н2"]);
    check(!exit2.find_true("conflict") && exit2.string("purpose") == "route", "mine kept: " + exit2.text);
    history("undo");
    if (!conflict.empty()) answered(conflict[0], 1);
    exit2 = edit(masts["Берёзово Н2"]);
    check(!exit2.find_true("by_hand") && exit2.string("purpose") == "shunting", "the map's taken: " + exit2.text);

    h.e.reset();
    fs::remove_all(scratch, ec);
    if (failures == 0) std::cout << "all checks passed\n";
    return failures == 0 ? 0 : 1;
}
