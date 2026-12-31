// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's signals (docs/editor.md, 2026-12-28): placed by a click,
// their letter typed at once, the next one's offered; their flags, default
// aspect and shape, for one and for several; a head's type out of those that
// fit its part; both ways of a mast; each change one step, undone and
// redone; a copy without the letter; the MCP tools; the Problems list; the
// letters in the .rtsdb the build writes. The window in an ImGui of the
// test's own.
//
// `--pictures <folder>`: its pictures too, in Russian, in the editor's look.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <openrts/assets/route_content.hpp>
#include <openrts/assets/world_scene.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/editor/world.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/scene_file.hpp>
#include <openrts/track/build.hpp>
#include <openrts/track/items.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include "imgui_picture.hpp"
#include "test_temp.hpp"
#include "track_object_common.hpp"
#include "track_object_tools.hpp"
#include "track_tools.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/matrix.hpp>
#include <imgui.h>
#include <imgui_internal.h>

using namespace openrts;
using namespace openrts::editor;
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

constexpr const char* sections_text =
    "SIMISA@@@@@@@@@@JINX0T0t______\r\n\r\nTrackSections ( 1\r\n"
    "\tTrackSection ( 1 SectionSize ( 1.5 100 ) )\r\n)\r\n"
    "TrackShapes ( 1\r\n"
    "\tTrackShape ( 1 FileName ( A1t100mStrt.s ) NumPaths ( 1 ) SectionIdx ( 1 0 0 0 0 1 ) )\r\n)\r\n";

std::string type(const std::string& name, const std::string& function, const std::vector<std::string>& lamps) {
    std::string out = "SignalType ( \"" + name + "\" SignalFnType ( " + function + " ) SignalLightTex ( \"t\" ) SignalLights ( " + std::to_string(lamps.size());
    for (std::size_t i = 0; i < lamps.size(); ++i) out += " SignalLight ( " + std::to_string(i) + " \"Red Light\" Position ( " + lamps[i] + " ) Radius ( 0.1 ) )";
    return out + " ) SignalDrawStates ( 1 SignalDrawState ( 0 \"Red\" DrawLights ( 1 DrawLight ( 0 ) ) ) ) SignalAspects ( 1 SignalAspect ( STOP \"Red\" ) ) SignalNumClearAhead ( 2 ) )\r\n";
}

std::string signal_config_text() {
    const std::string head = "SigSubType ( SIGNAL_HEAD ) SigSubSType ( ";
    return "SIMISA@@@@@@@@@@JINX0G0t______\r\n\r\n"
           "LightTextures ( 1 LightTex ( \"t\" \"t.ace\" 0 0 1 1 ) )\r\nLightsTab ( 1 LightsTabEntry ( \"Red Light\" Colour ( 255 255 0 0 ) ) )\r\n"
           "SignalTypes ( 5\r\n"
           + type("T_Main", "NORMAL", {"0 5 0.2", "0 4.7 0.2", "0 4.4 0.2"}) + type("T_Main_2", "NORMAL", {"0 5 0.2", "0 4.41 0.2"})
           + type("T_Shunt", "NORMAL", {"0 1 0.2", "0 0.7 0.2"}) + type("T_Also", "DISTANCE", {"0 5 0.2"}) + type("T_Main_4", "NORMAL", {"0 5 0.2", "0 6 0.2"})
           + ")\r\nSignalShapes ( 3\r\n"
             "SignalShape ( \"T_Signal_Main.s\" \"Three lights\" SignalSubObjs ( 3 SignalSubObj ( 0 \"SIGNAL\" \"Signal\" " + head + "\"T_Main\" ) )"
             " SignalSubObj ( 1 \"FOOTING\" \"Footing\" SigSubType ( DECOR ) SignalFlags ( OPTIONAL DEFAULT ) )"
             " SignalSubObj ( 2 \"LADDER\" \"Ladder\" SigSubType ( DECOR ) SignalFlags ( OPTIONAL ) ) ) )\r\n"
             "SignalShape ( \"T_Signal_Two.s\" \"Two ways\" SignalSubObjs ( 3 SignalSubObj ( 0 \"SIGNAL\" \"Signal\" " + head + "\"T_Main\" ) )"
             " SignalSubObj ( 1 \"FOOTING\" \"Footing\" SigSubType ( DECOR ) SignalFlags ( OPTIONAL DEFAULT ) )"
             " SignalSubObj ( 3 \"BACK\" \"Back\" " + head + "\"T_Shunt\" ) SignalFlags ( BACK_FACING ) ) ) )\r\n"
             "SignalShape ( \"T_Signal_Shunt.s\" \"Dwarf\" SignalSubObjs ( 1 SignalSubObj ( 0 \"SIGNAL\" \"Signal\" " + head + "\"T_Shunt\" ) ) ) )\r\n)\r\n"
             "ScriptFiles ( )\r\n";
}

std::string call_tool(mcp::Endpoint& endpoint, const std::string& name, const std::string& arguments, bool* error = nullptr) {
    mcp::HttpRequest request{.method = "POST", .target = "/mcp",
                             .body = R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")" + name + R"(","arguments":)" + arguments + "}}"};
    request.headers.emplace_back("Content-Type", "application/json");
    request.headers.emplace_back("Authorization", "Bearer t");
    const auto response = endpoint.handle(request);
    const auto parsed = core::json5::parse(response.body);
    if (!parsed.ok()) return {};
    const auto* result = parsed.value->find("result");
    if (error) *error = result && result->find("isError") && result->find("isError")->boolean;
    const auto* content = result ? result->find("content") : nullptr;
    if (!content || !content->is_array() || content->items.empty()) return {};
    const auto* text = content->items[0].find("text");
    return text && text->is_string() ? text->string : std::string();
}

// The tool in an ImGui of the test's own: the Edit picture as the camera sees
// the flat ground at 100 m, the Track objects window beside it.
struct Hand {
    TrackTools& tools;
    TrackObjectTools& objects;
    TrackFrame tf;
    ImVec2 at{0.0f, 0.0f}, size{900.0f, 900.0f}, window{380.0f, 900.0f};
    bool map = false; // the Track map in the picture's place

    [[nodiscard]] objects_common::Picture picture() const { return objects_common::picture_of(tf.frame->edit_camera, at, size); }
    [[nodiscard]] ImVec2 pixel(const glm::dvec3& place) const { return picture().at(place).value_or(ImVec2{-1.0f, -1.0f}); }
    void step(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            auto& io = ImGui::GetIO();
            io.DisplaySize = {size.x + window.x, std::max(size.y, window.y)};
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            {
                const ui::look::Scope look;
                tools.update(tf);
                objects.update(tf);
                ImGui::SetNextWindowPos(at);
                ImGui::SetNextWindowSize(size);
                if (map) {
                    tools.draw_window();
                } else {
                    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
                    if (ImGui::Begin("picture", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar)) {
                        ImGui::SetCursorScreenPos(at);
                        ImGui::InvisibleButton("##game_picture", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
                        const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                        const auto view = picture();
                        for (const double x : {199.3, 200.8, 204.8, 206.3}) // the rails
                            for (double z = 0.0; z < 400.0; z += 5.0)
                                if (const auto a = view.at({x, 100.0, z}), b = view.at({x, 100.0, z + 5.0}); a && b)
                                    ImGui::GetWindowDrawList()->AddLine(*a, *b, IM_COL32(120, 110, 100, 255), 2.0f);
                        objects.draw_in_picture(at, size, hovered);
                    }
                    ImGui::End();
                    ImGui::PopStyleVar();
                }
                ImGui::SetNextWindowPos({size.x, 0.0f});
                ImGui::SetWindowSize("###editor_track_objects", window); // (its own first size is lower)
                objects.draw_window();
            }
            ImGui::Render();
        }
    }
    void move(const ImVec2 to) {
        ImGui::GetIO().AddMousePosEvent(to.x, to.y);
        step(2);
    }
    void click(const ImVec2 to, const int button = 0) {
        move(to);
        ImGui::GetIO().AddMouseButtonEvent(button, true);
        step();
        ImGui::GetIO().AddMouseButtonEvent(button, false);
        step(3);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        step(2);
    }
    void key(const ImGuiKey which) {
        ImGui::GetIO().AddKeyEvent(which, true);
        step(2);
        ImGui::GetIO().AddKeyEvent(which, false);
        step(2);
    }
    // Where an item of the tool's window is: the mouse down its column.
    [[nodiscard]] std::optional<ImVec2> find(const ImGuiID id, const float x) {
        for (float y = 4.0f; y < size.y; y += 5.0f) {
            move({size.x + x, y});
            if (ImGui::GetCurrentContext()->HoveredId == id) return ImVec2{size.x + x, y};
        }
        return std::nullopt;
    }
};

EditCamera camera_at(const glm::vec3 eye, const glm::vec3 to, const float aspect) {
    return {.valid = true,
            .view = glm::scale(glm::mat4(1.0f), {-1.0f, 1.0f, 1.0f}) * glm::lookAt(eye, to, {0.0f, 1.0f, 0.0f}),
            .fov = 0.9f,
            .aspect = aspect,
            .eye = eye};
}

// Where the ray through a point of the picture (0..1) meets the ground at 100 m.
std::optional<SurfaceHit> ground_at(const EditCamera& camera, const float x, const float y) {
    const auto back = glm::inverse(glm::perspective(camera.fov, camera.aspect, 0.05f, 20000.0f) * camera.view);
    const auto through = [&](const float depth) {
        const auto p = back * glm::vec4(x * 2.0f - 1.0f, 1.0f - y * 2.0f, depth, 1.0f);
        return glm::vec3(p) / p.w;
    };
    const auto a = through(0.3f), way = through(0.9f) - a;
    if (way.y * (100.0f - camera.eye.y) <= 0.0f) return std::nullopt;
    const auto p = a + way * ((100.0f - a.y) / way.y);
    return SurfaceHit{.place = {.x = p.x, .y = p.y, .z = p.z}};
}

void words() {
    check(next_signal_name("М1", "") == "М3" && next_signal_name("М14", "") == "М16" && next_signal_name("М1", "М2") == "" && next_signal_name("М3", "М2") == "М4",
          "shunting signals: odd after odd; two in a row say otherwise");
    check(next_signal_name("Ч1", "") == "Ч2" && next_signal_name("Ч3", "Ч1") == "Ч5" && next_signal_name("Ч3", "М1") == "Ч4" && next_signal_name("НМ2", "НМ1") == "НМ3",
          "the others in a row, or as the last two");
    check(next_signal_name("17", "") == "19" && next_signal_name("Ч1", "Ч9") == "Ч2" && next_signal_name("5", "7") == "3", "block signals; far apart: no row; backwards too");
    check(next_signal_name("Н", "").empty() && next_signal_name("", "").empty() && next_signal_name("Ч1А", "").empty(), "no number at its end: nothing offered");
    const auto config = formats::parse_signal_config(signal_config_text());
    check(config.ok() && config.types.size() == 5 && config.shapes.size() == 3, "the test's sigcfg reads: " + config.error);
    const auto names = [&](const char* own) {
        std::string out;
        for (const auto t : formats::fitting_signal_types(config, own)) out += config.types[t].display_name + " ";
        return out;
    };
    check(names("t_main") == "T_Main T_Main_2 ", "types that fit a part: of its function, their lights where its lamps are: " + names("t_main"));
    check(names("t_shunt") == "T_Shunt " && names("T_Main_2") == "T_Main_2 ", "a part with fewer lamps: fewer types");
    check(formats::fitting_signal_types(config, "none").size() == 5, "a type the file does not know: every one");
}

// A converted project whose scene does not tell the values (one made before
// it did): the window has them from the project's own .rtsdb, and a change
// tells only what it changed.
void untold(const fs::path& work, const fs::path& installation, const project::Project& own, const fs::path& own_out, const std::shared_ptr<assets::RouteContent>& route) {
    std::string error;
    const auto made = project::create_project(work / "converted", "Signals", "Signals_test", error);
    if (!made) return check(false, "a second project: " + error);
    const auto content = made->content();
    write(content / "Signals_test.trk", "SIMISA@@@@@@@@@@JINX0r1t______\r\n\r\nTr_RouteFile ( RouteID ( Signals_test ) Name ( \"Signals\" ) FileName ( Signals_test ) )\r\n");
    for (const char* name : {"Signals_test.tdb", "Signals_test.rtsdb", "tsection.dat"}) write(content / name, read(own_out / name));
    const auto ids = track::load_track_ids(read(own.scenes() / track::track_ids_file_name), error);
    auto scene = scene::load_scene(read(own.scenes() / "track.scene.json5"), assets::world_registry());
    if (!ids || !scene.ok()) return check(false, "the first one's scene and numbers: " + error);
    for (auto* object : scene.scene->ordered())
        if (auto* signal = object->get<track::TrackSignal>()) {
            for (auto& head : signal->heads) head.item = ids->items.at(track::signal_head_key(object->id(), head.sub_object));
            signal->unit = signal->unit_back = {};
        }
    write(made->scenes() / "track.scene.json5", scene::save_scene(*scene.scene));

    World world;
    check(world.attach(*made, route, error) && world.active(), "the second world attaches: " + error);
    FrameState frame;
    frame.route_content = route;
    Bridge bridge;
    TrackTools tools;
    tools.set_sections(std::make_shared<formats::TrackSectionLibrary>(formats::parse_track_sections(sections_text)));
    TrackObjectTools objects(tools);
    objects.set_signal_config(std::make_shared<formats::SignalConfig>(formats::parse_signal_config(signal_config_text())));
    const TrackFrame tf{.frame = &frame, .bridge = &bridge, .project = &*made, .world = &world, .tab = Tab::edit, .tool = Tool::track_objects,
                        .installation = installation, .output = work / "converted-out"};
    tools.update(tf);
    objects.update(tf);
    std::optional<ObjectKey> both;
    std::string names;
    if (const auto* track_scene = world.scene(SceneKey::track_scene()))
        for (const auto* object : track_scene->ordered())
            if (object->get<track::TrackSignal>()) {
                const ObjectKey key{SceneKey::track_scene(), object->id()};
                const auto unit = objects.signal_unit(key, false);
                names += unit.name.value_or("?") + ":" + std::to_string(unit.flags.value_or(99)) + " ";
                if (unit.name == "М1") both = key;
            }
    check(both.has_value() && names.find("М3:0 ") != std::string::npos && names.find("Ч1:1 ") != std::string::npos, "values the scene does not tell: as the project's .rtsdb has them: " + names);
    if (!both) return;
    const auto told = [&] { return world.find(*both)->get<track::TrackSignal>(); };
    check(!told()->unit.told() && objects.signal_unit(*both, true).name == "М2" && objects.signal_unit(*both, false).flags == 257u, "both ways, and reading them tells nothing");
    check(objects.set_signal_name(*both, false, "М1").empty() && world.undo().size() == 0 && !told()->unit.told(), "the same name again: no step, nothing told");
    check(objects.set_signal_name(*both, false, "М9").empty() && world.undo().size() == 1 && told()->unit == track::SignalUnit{.name = "М9"} && !told()->unit_back.told(),
          "a new name: only it is told");
    check(objects.signal_unit(*both, false).flags == 257u, "the flags still the file's");
    world.undo().undo();
    check(!told()->unit.told() && objects.signal_unit(*both, false).name == "М1", "undone: the file's again");
}

} // namespace

int main(int argc, char** argv) {
    const fs::path pictures = argc == 3 && std::string_view(argv[1]) == "--pictures" ? fs::path(argv[2]) : fs::path();
    ui::set_ui_language(pictures.empty() ? ui::UiLanguage::english : ui::UiLanguage::russian);
    words();
    const auto work = tests::test_temp_folder("openrts-editor-signal-test");
    std::error_code ec;
    fs::remove_all(work, ec);
    std::string error;
    const auto installation = work / "inst";
    write(installation / "GLOBAL" / "tsection.dat", sections_text);
    const auto made = project::create_project(work / "p", "Signals", "Signals_test", error);
    check(made.has_value(), "a project is made: " + error);
    if (!made) return 1;
    check(project::write_route_scene(*made, error), "its route scene: " + error);
    const auto out = installation / "ROUTES_OPENRTS" / "Signals_test";
    const project::BuildOptions build_options{.installation = installation, .output = out, .jobs = 2, .version = "test"};
    const auto built = project::build_project(*made, build_options);
    check(built.ok(), "the project builds: " + built.error);
    auto vfs = std::make_shared<core::Vfs>();
    vfs->mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Signals_test")});
    vfs->build_index();
    std::shared_ptr<assets::RouteContent> content = assets::RouteContent::open(*vfs, *core::VirtualPath::parse("ROUTES/Signals_test"));
    {
        World world;
        check(world.attach(*made, content, error) && world.active(), "the world attaches: " + error);
        FrameState frame;
        frame.route_content = content;
        Bridge bridge;
        bridge.ground_under = [&frame](const float x, const float y) { return ground_at(frame.edit_camera, x, y); };
        TrackTools tools;
        tools.set_sections(std::make_shared<formats::TrackSectionLibrary>(formats::parse_track_sections(sections_text)));
        TrackObjectTools objects(tools);
        objects.set_signal_config(std::make_shared<formats::SignalConfig>(formats::parse_signal_config(signal_config_text())));
        const TrackFrame tf{.frame = &frame, .bridge = &bridge, .project = &*made, .world = &world, .tab = Tab::edit, .tool = Tool::track_objects,
                            .installation = installation, .output = out};
        tools.update(tf);
        objects.update(tf);
        for (const double x : {200.0, 205.5})
            check(tools.draw_alignment(std::nullopt, std::vector<glm::dvec3>{{x, 100.0, 0.0}, {x, 100.0, 400.0}}, std::nullopt, "Draw").object.has_value(), "a track drawn");

        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        if (!pictures.empty()) {
            fs::create_directories(pictures);
            ui::look::install(1.0f);
        }
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        Hand hand{.tools = tools, .objects = objects, .tf = tf};
        frame.edit_camera = camera_at({202.0f, 125.0f, -10.0f}, {203.0f, 100.0f, 45.0f}, hand.size.x / hand.size.y);
        const auto shot = [&](const char* name) {
            if (!pictures.empty()) check(tests::write_imgui_picture(pictures / name, IM_COL32(150, 170, 190, 255)), name);
        };
        const auto signal_of = [&](const ObjectKey& key) -> const track::TrackSignal* {
            const auto* object = world.find(key);
            return object ? object->get<track::TrackSignal>() : nullptr;
        };
        const auto chosen = [&] { return world.active_choice().value_or(ObjectKey{}); };
        const auto letter = [&](const ObjectKey& key, const bool back = false) { return objects.signal_unit(key, back).name.value_or("?"); };
        const auto steps = [&] { return world.undo().size(); };

        // Placed by a click: chosen, its letter typed at once.
        objects.chosen_shape = "t_signal_main.s";
        objects.open_window();
        hand.step(4);
        shot("0_nothing.png");
        auto was = steps();
        hand.click(hand.pixel({203.0, 100.0, 20.0}));
        const auto first = chosen();
        check(signal_of(first) && steps() == was + 1, "a click places a signal, one step, chosen");
        if (!signal_of(first)) return 1;
        check(signal_of(first)->unit.name == "" && signal_of(first)->unit.flags == 0u && signal_of(first)->unit.default_aspect == "STOP" && !signal_of(first)->unit_back.told(),
              "a new one says its values: no name, 0, STOP");
        check(signal_of(first)->heads.size() == 1 && signal_of(first)->heads[0].type == "T_Main" && !signal_of(first)->heads[0].backward, "its head of the shape's type");
        check(ImGui::GetIO().WantTextInput, "its letter's field has the keys");
        hand.type("М1");
        shot("1_letter.png");
        check(letter(first).empty() && steps() == was + 1, "typed: not given yet");
        hand.key(ImGuiKey_Enter);
        check(letter(first) == "М1" && steps() == was + 2 && world.undo().undo_name() == ui::tr("Name a signal"), "Enter gives it, one step");
        check(!ImGui::GetIO().WantTextInput, "and the keys go back");
        // The next one offered: an empty field takes it by Enter.
        hand.click(hand.pixel({203.0, 100.0, 32.0}));
        const auto second = chosen();
        check(second != first && ImGui::GetIO().WantTextInput, "the next one placed");
        shot("2_next.png");
        hand.key(ImGuiKey_Enter);
        check(letter(second) == "М3", "Enter in the empty field: the name after the last one, " + letter(second));
        // Typed, then the picture clicked: given to the one it was typed for.
        hand.click(hand.pixel({203.0, 100.0, 44.0}));
        const auto third = chosen();
        hand.type("Ч1");
        was = steps();
        hand.click(hand.pixel({203.0, 100.0, 56.0}));
        const auto fourth = chosen();
        check(fourth != third && letter(third) == "Ч1" && letter(fourth).empty() && steps() == was + 2, "a click on the picture gives what was typed, then places");
        world.undo().undo();
        check(!signal_of(fourth) && letter(third) == "Ч1", "undone: the last signal first");
        world.undo().undo();
        check(letter(third).empty(), "then the name");
        world.undo().redo();
        world.undo().redo();
        check(letter(third) == "Ч1" && signal_of(fourth), "both again");
        // Esc takes a typed letter back; the right button (the camera) leaves the field.
        world.choose(std::span(&third, 1));
        hand.step(2);
        hand.click(hand.pixel({203.0, 100.0, 68.0}));
        const auto fifth = chosen();
        hand.type("Н7");
        was = steps();
        hand.key(ImGuiKey_Escape);
        check(letter(fifth).empty() && steps() == was && !ImGui::GetIO().WantTextInput, "Esc: no name given");
        world.undo().undo();
        hand.click(hand.pixel({203.0, 100.0, 68.0}));
        const auto sixth = chosen();
        hand.type("Н7");
        hand.click(hand.pixel({203.0, 100.0, 90.0}), 1);
        check(letter(sixth) == "Н7" && !ImGui::GetIO().WantTextInput, "the right button in the picture: given, the keys free for the camera");
        // Placed and left without a letter: no step more.
        world.undo().undo();
        world.undo().undo();
        check(!signal_of(sixth), "the last one gone");
        hand.step(2);

        // Flags and the aspect: by the window's ticks, one step each.
        world.choose(std::span(&first, 1));
        hand.step(3);
        const auto window_id = ImHashStr("###editor_track_objects");
        const auto box = [&](const char* text) { return ImHashStr("##box", 0, ImHashStr(ui::tr(text), 0, ImHashStr("##flags", 0, window_id))); };
        std::optional<ImVec2> entry_at;
        for (const float x : {16.0f, 24.0f, 32.0f})
            if (!entry_at) entry_at = hand.find(box("Entry signal"), x);
        check(entry_at.has_value(), "the tick is in the window");
        was = steps();
        if (entry_at) hand.click(*entry_at);
        check(objects.signal_unit(first, false).flags == track::signal_unit_flags::entry && steps() == was + 1, "a click on it: an entry signal, one step");
        // Several: each keeps what is not touched, a tick only some have is mixed.
        const std::vector<ObjectKey> two{second, first};
        const auto set = [&](const std::uint32_t bit, const bool on) {
            return objects.edit_signal_units(two, false, [&](track::SignalUnit& unit) { unit.flags = on ? *unit.flags | bit : *unit.flags & ~bit; }, "Flags");
        };
        world.choose(two);
        hand.step(3);
        shot("3_several.png");
        check(objects.chosen_signals() == two, "two chosen, the last one active");
        was = steps();
        check(set(track::signal_unit_flags::block, true).empty() && steps() == was + 1 && objects.signal_unit(first, false).flags == 5u && objects.signal_unit(second, false).flags == 4u,
              "a flag for both, one step, the others as they were");
        if (entry_at) hand.click(*entry_at);
        check(objects.signal_unit(first, false).flags == 5u && objects.signal_unit(second, false).flags == 5u, "the mixed tick clicked: both have it");
        world.undo().undo();
        check(objects.signal_unit(second, false).flags == 4u, "undone");
        was = steps();
        check(set(track::signal_unit_flags::block, true).empty() && steps() == was, "nothing to change: no step");
        // Bits nobody knows stay.
        check(objects.edit_signal_units(std::span(&first, 1), false, [](track::SignalUnit& unit) { unit.flags = 0x105u; }, "Raw").empty(), "the flags whole");
        (void)set(track::signal_unit_flags::block, false);
        check(objects.signal_unit(first, false).flags == 0x101u && objects.signal_unit(second, false).flags == 0u, "a known bit off: the unknown one kept");
        hand.step(2);

        // Another shape: its letter, item and way stay with it.
        {
            auto* object = world.find(first);
            auto* signal = object->get<track::TrackSignal>();
            signal->heads[0].item = 41u;
            signal->heads[0].flags = 1u;
            signal->sub_objects |= 0b100u; // the ladder
        }
        was = steps();
        check(objects.set_signal_shape(two, "T_Signal_Two.s", "Shape").empty() && steps() == was + 1, "another shape for both, one step");
        const auto* now = signal_of(first);
        check(now && now->sub_objects == 0b1011u && now->heads.size() == 2 && now->heads[0].item == 41u && now->heads[0].flags == 1u && now->heads[0].type == "T_Main",
              "the head both have keeps its item, the footing stays, the ladder is not this one's");
        check(now && now->heads[1].sub_object == 3 && now->heads[1].backward && now->heads[1].type == "T_Shunt" && !now->heads[1].item, "its back facing part: a head for the other way, new");
        check(world.find(first)->get<scene::Model>()->file.path == "t_signal_two.s" && letter(first) == "М1", "its model the shape's, its letter its own");
        check(objects.edit_signal_units(std::span(&first, 1), true, [](track::SignalUnit& unit) { unit.name = "М2"; }, "Back").empty() && letter(first, true) == "М2" && letter(first) == "М1",
              "the other way's letter apart");
        check(signal_letters(*signal_of(first), nullptr) == "М1 / М2", "both beside its mark");
        check(!objects.set_signal_shape(two, "none.s", "Shape").empty(), "a shape the file does not have: refused");
        world.choose(std::span(&first, 1));
        hand.step(3);
        shot("4_both_ways.png");

        // A head's type.
        was = steps();
        check(objects.set_head_type(std::span(&first, 1), 0, "t_main_2", "Type").empty() && signal_of(first)->heads[0].type == "T_Main_2" && steps() == was + 1, "a head's type, as the file writes it");
        check(objects.set_head_type(std::span(&first, 1), 0, "T_Main_2", "Type").empty() && steps() == was + 1, "the same again: no step");
        check(!objects.set_head_type(std::span(&first, 1), 0, "T_None", "Type").empty() && !objects.set_head_type(std::span(&first, 1), 1, "T_Main", "Type").empty(),
              "an unknown type, a part that is no head: refused");

        // A copy: its values, not its letters.
        const auto copies = world.duplicate(std::span(&first, 1));
        const auto* copy = copies.empty() ? nullptr : signal_of(copies.front());
        check(copy && copy->unit.name == "" && copy->unit_back.name == "" && copy->unit.flags == 0x101u && !copy->heads[0].item, "a copy: its flags, no letters");
        world.undo().undo();

        // The lists open: the shapes', a head's types; the raw values.
        const auto open_at = [&](const ImGuiID id) {
            for (const float x : {300.0f, 250.0f})
                if (const auto at = hand.find(id, x)) {
                    hand.click(*at);
                    return true;
                }
            return false;
        };
        world.choose(std::span(&first, 1));
        hand.step(3);
        check(open_at(ImHashStr("##shape", 0, ImHashStr("##signal", 0, window_id))), "the shapes' list opens");
        hand.type("dwa");
        shot("5_shapes.png");
        hand.click({hand.size.x + 100.0f, 10.0f}); // the window's title: the list shut
        const int part = 0;
        hand.step(3);
        check(open_at(ImHashStr("##type", 0, ImHashStr("##head", 0, ImHashData(&part, sizeof part, window_id)))), "a head's types open");
        shot("6_types.png");
        hand.click({hand.size.x + 100.0f, 10.0f});
        if (const auto raw = hand.find(ImHashStr(ui::tr("Raw RTS values"), 0, window_id), 60.0f)) hand.click(*raw);
        else check(false, "the raw values' heading is in the window");
        hand.window.y = 1700.0f;
        hand.step(3);
        shot("7_raw.png");
        hand.window.x = 260.0f;
        hand.step(3);
        shot("8_narrow.png");
        hand.window = {380.0f, 900.0f};
        hand.step(2);

        // Over MCP.
        mcp::Endpoint endpoint({.name = "openrts-editor", .title = "test", .version = "0", .instructions = "test"}, "t", 1);
        tools.add_tools(endpoint);
        objects.add_tools(endpoint);
        bool failed = false;
        const auto id = [](const ObjectKey& key) { return std::to_string(key.id); };
        auto answer = call_tool(endpoint, "track_signal_values", R"({"id":)" + id(first) + "}", &failed);
        check(!failed && answer.find("\"М1\"") != std::string::npos && answer.find("\"М2\"") != std::string::npos && answer.find("257") != std::string::npos, "track_signal_values reads: " + answer);
        was = steps();
        answer = call_tool(endpoint, "track_signal_values", R"({"ids":[)" + id(third) + "," + id(fourth) + R"(],"entry":true,"default_aspect":"restricting"})", &failed);
        check(!failed && steps() == was + 1 && objects.signal_unit(third, false).flags == 1u && objects.signal_unit(fourth, false).default_aspect == "RESTRICTING" && letter(third) == "Ч1",
              "sets several, one step: " + answer);
        answer = call_tool(endpoint, "track_signal_values", R"({"id":)" + id(fourth) + R"(,"letter":" Ч\"3 "})", &failed);
        check(!failed && letter(fourth) == "Ч3", "a letter, its quotes and spaces off: " + answer);
        (void)call_tool(endpoint, "track_signal_values", R"({"id":)" + id(fourth) + R"(,"default_aspect":"GREEN"})", &failed);
        check(failed, "an aspect there is not: refused");
        (void)call_tool(endpoint, "track_signal_values", R"({"id":999999})", &failed);
        check(failed, "no such signal: refused");
        answer = call_tool(endpoint, "track_place_signal", R"({"shape":"T_Signal_Shunt.s","place":{"tile_x":0,"tile_z":0,"x":208,"z":100},"letter":"М5"})", &failed);
        const auto fifth_key = chosen();
        check(!failed && letter(fifth_key) == "М5" && !objects.signal_unit(fifth_key, false).flags.value_or(9), "track_place_signal with its letter: " + answer);
        answer = call_tool(endpoint, "track_signal_head", R"({"id":)" + id(first) + R"(,"sub_object":0,"type":"T_Main"})", &failed);
        check(!failed && signal_of(first)->heads[0].type == "T_Main", "track_signal_head: its type: " + answer);
        signal_of(first); // (its item was the test's)
        world.find(first)->get<track::TrackSignal>()->heads[0].item.reset();
        world.changed(SceneKey::track_scene());

        // The Problems: two at one place, one way.
        answer = call_tool(endpoint, "track_check", R"({"kinds":["signal_values"]})", &failed);
        check(!failed && answer.find("\"matched\": 0") != std::string::npos && answer.find("\"signals\": \"done\"") != std::string::npos, "no problem with the letters: " + answer.substr(0, 400));
        (void)call_tool(endpoint, "track_place_signal", R"({"shape":"T_Signal_Shunt.s","place":{"tile_x":0,"tile_z":0,"x":208,"z":100},"letter":"М7"})", &failed);
        answer = call_tool(endpoint, "track_check", R"({"kinds":["signal_values"]})", &failed);
        check(!failed && answer.find("\"matched\": 1") != std::string::npos && answer.find("stand at one place") != std::string::npos, "two at one place: told: " + answer.substr(0, 1400));
        world.undo().undo();

        // The Track map: the letters by their signals.
        if (!pictures.empty()) {
            (void)call_tool(endpoint, "track_map", R"({"at":{"tile_x":0,"tile_z":0,"x":203,"z":60},"open":true,"choose":true})", &failed);
            hand.map = true;
            hand.step(60);
            shot("9_map.png");
            hand.map = false;
            hand.step(2);
        }

        // Saved and built: the .rtsdb has them.
        check(world.save(error), "saved: " + error);
        ImGui::DestroyContext();
    }
    const auto again = project::build_project(*made, build_options);
    check(again.ok(), "it builds: " + again.error);
    fs::path file;
    for (const auto& entry : fs::directory_iterator(out, ec))
        if (entry.path().extension() == ".rtsdb") file = entry.path();
    const auto database = formats::parse_route_database(read(file));
    std::string names;
    for (const auto& unit : database.signal_units) names += unit.name + ":" + std::to_string(unit.flags) + ":" + unit.default_aspect + " ";
    for (const char* wanted : {"М1:257:STOP ", "М2:0:STOP ", "М3:0:STOP ", "Ч1:1:RESTRICTING ", "Ч3:1:RESTRICTING ", "М5:0:STOP "})
        check(names.find(wanted) != std::string::npos, std::string("the built .rtsdb has ") + wanted + "in " + names);
    untold(work, installation, *made, out, content);
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "editor signals: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
