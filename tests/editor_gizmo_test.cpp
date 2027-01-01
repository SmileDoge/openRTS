// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's gizmo worked with the mouse (editor/src/objects.cpp,
// draw_gizmo): its arrows, rings and handles over the Edit picture, which is
// itself a button of ImGui's. The whole editor is drawn without a screen;
// the pointer goes over the picture, presses and drags, as a person's does
// (a tester, 2026-12-28: a drag of an arrow only drew the choosing box).

#include <openrts/assets/route_content.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/game_view.hpp>
#include <openrts/ui/look.hpp>

#include <imgui.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "editor_host.hpp"

using namespace openrts;
namespace fs = std::filesystem;

namespace {

int failures = 0;
void check(const bool condition, const std::string& text) {
    if (condition) return;
    ++failures;
    std::cerr << "failed: " << text << '\n';
}

[[nodiscard]] std::string text_of(const glm::vec3& v) {
    return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z);
}

struct Place {
    glm::vec3 at{0.0f};
    glm::quat turned{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
};

struct Editor : tests::Editor {
    // From the north-east: ImGuizmo turns its arrows towards the eye.
    glm::vec3 eye{16.0f, 9.0f, 24.0f}, target{10.0f, 0.0f, 10.0f};
    float aspect = 1.0f;
    int picks = 0;         // the choosing box or click asked what is there
    std::string object;    // its key, as the tools take it

    Editor() {
        check = ::check;
        bridge.pick = [this](float, float, float, float, editor::PickReply) { ++picks; };
        frame = [this](editor::FrameState& state) {
            const auto view = ui::game_view();
            if (view.size.y > 0.0f) aspect = view.size.x / view.size.y;
            state.edit_camera.eye = eye;
            state.edit_camera.fov = 1.0f;
            state.edit_camera.aspect = aspect;
            state.edit_camera.view = glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f});
        };
    }

    // Where a point of the scene is in the picture.
    [[nodiscard]] ImVec2 seen(const glm::vec3& point) const {
        const auto clip = glm::perspective(1.0f, aspect, 0.05f, 10000.0f) * glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f}) * glm::vec4{point, 1.0f};
        return ui::game_view().at(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f);
    }
    void move(const ImVec2 to) {
        ImGui::GetIO().AddMousePosEvent(to.x, to.y);
        step();
    }
    void hold(const bool down, const int button = 0) {
        ImGui::GetIO().AddMouseButtonEvent(button, down);
        step(2);
    }
    void tool(const char* name) {
        made("set_tool", std::string(R"({"tool":")") + name + R"("})");
        step(3);
    }
    [[nodiscard]] core::json5::Value answer(const std::string& tool, const std::string& arguments) {
        const auto body = core::json5::parse(call(tool, arguments));
        const auto* result = body.ok() ? body.value->find("result") : nullptr;
        const auto* said = result ? result->find("content") : nullptr;
        const auto* text = said && said->is_array() && !said->items.empty() ? said->items[0].find("text") : nullptr;
        auto inner = core::json5::parse(text && text->is_string() ? text->string : std::string());
        check(inner.ok(), tool + " answers");
        return inner.ok() ? std::move(*inner.value) : core::json5::Value{};
    }
    [[nodiscard]] Place place() { return place_of(object); }
    [[nodiscard]] Place place_of(const std::string& key) {
        const auto said = answer("object_read", key);
        const auto* on_route = said.find("route_place");
        const auto number = [&](const char* name) {
            const auto* value = on_route ? on_route->find(name) : nullptr;
            check(value && value->is_number(), std::string("the place has ") + name);
            return value && value->is_number() ? static_cast<float>(value->number) : 0.0f;
        };
        Place out;
        out.at = {number("x"), number("y"), number("z")};
        // (A member at its default is not written.)
        const core::json5::Value* transform = nullptr;
        if (const auto* components = said.find("components"); components && components->is_array())
            for (const auto& component : components->items)
                if (const auto* type = component.find("type"); type && type->is_string() && type->string == "Transform") transform = &component;
        const auto list = [&](const char* name, const std::size_t size) {
            std::vector<float> numbers;
            if (const auto* value = transform ? transform->find(name) : nullptr; value && value->is_array())
                for (const auto& item : value->items) numbers.push_back(static_cast<float>(item.number));
            check(numbers.size() == size || numbers.empty(), std::string("Transform's ") + name);
            return numbers.size() == size ? numbers : std::vector<float>{};
        };
        if (const auto r = list("rotation", 4); !r.empty()) out.turned = {r[3], r[0], r[1], r[2]};
        if (const auto s = list("scale", 3); !s.empty()) out.scale = {s[0], s[1], s[2]};
        return out;
    }
    [[nodiscard]] std::string undo_next() {
        // Undone and done again: what the next step back is called.
        const auto undone = answer("objects_history", R"({"action":"undo"})");
        const auto* name = undone.find("redo_next");
        const std::string found = name && name->is_string() ? name->string : std::string();
        made("objects_history", R"({"action":"redo"})");
        return found;
    }
    [[nodiscard]] std::size_t objects() {
        const auto said = answer("objects_tree", R"({"tile_x":0,"tile_z":0})");
        const auto* list = said.find("objects");
        return list && list->is_array() ? list->items.size() : 0;
    }
    void undo() {
        made("objects_history", R"({"action":"undo"})");
        step(2);
    }
    // How far along `way` from `from` the pointer is over the gizmo, near the
    // end of that stretch (the editor says so: the game gets no click).
    [[nodiscard]] std::optional<float> handle(const glm::vec3& from, const glm::vec3& way, const float first, const float last) {
        std::optional<float> begins, ends;
        for (int i = 0; i <= 60; ++i) {
            const float t = first + (last - first) * static_cast<float>(i) / 60.0f;
            move(seen(from + way * t));
            step();
            if (host->objects_have_mouse()) {
                if (!begins) begins = t;
                ends = t;
            } else if (begins) {
                break;
            }
        }
        if (!begins) return std::nullopt;
        return *begins + (*ends - *begins) * 0.8f;
    }
};

[[nodiscard]] float degrees_about_up(const glm::quat& turned) {
    const auto north = turned * glm::vec3{0.0f, 0.0f, 1.0f};
    return glm::degrees(std::atan2(north.x, north.z));
}

} // namespace

int main() {
    std::error_code ec;
    const fs::path scratch = fs::temp_directory_path(ec) / "openrts_editor_gizmo_test";
    fs::remove_all(scratch, ec);
    const fs::path game = scratch / "game";
    fs::create_directories(game / "ROUTES_OPENRTS", ec);

    std::string error;
    auto made = project::create_project(scratch / "projects" / "Gizmo", "Gizmo", "Gizmo", error);
    check(made.has_value(), "a project: " + error);
    if (!made) return 1;
    std::ofstream(made->content() / "Gizmo.trk", std::ios::binary) << "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Gizmo ) )\n";
    const auto built = project::build_project(*made, {.output = game / "ROUTES_OPENRTS" / "Gizmo", .jobs = 2, .version = "test"});
    check(built.ok(), "it builds: " + built.error);

    tests::overwrite_freed_imgui();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    ui::look::install(1.0f);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    {
        Editor e;
        e.vfs.mount_directory(game / "ROUTES_OPENRTS" / "Gizmo", {.mount_point = *core::VirtualPath::parse("ROUTES/Gizmo")});
        e.vfs.build_index();
        e.content = assets::RouteContent::open(e.vfs, *core::VirtualPath::parse("ROUTES/Gizmo"));
        check(e.content != nullptr, "the built route opens");
        e.port = tests::free_port();
        e.host = std::make_unique<editor::Host>(editor::Options{
            .layout_file = scratch / "layout.ini",
            .settings_file = scratch / "editor.json5",
            .version = "test",
            .mcp_port = e.port,
            .mcp_token = Editor::token,
            .installation = game,
            .project = made->root,
        });
        e.host->set_bridge(e.bridge);
        e.settle();

        const auto created = e.answer("object_create", R"({"name":"Hut","tile_x":0,"tile_z":0,"x":10,"y":0,"z":10})");
        const auto* id = created.find("id");
        if (!id && created.find("key")) id = created.find("key")->find("id");
        check(id && id->is_number(), "an object is made and chosen");
        if (!id) return 1;
        e.object = R"({"tile_x":0,"tile_z":0,"id":)" + std::to_string(static_cast<std::uint64_t>(id->number)) + "}";
        const glm::vec3 from{10.0f, 0.0f, 10.0f}, east{1.0f, 0.0f, 0.0f}, up{0.0f, 1.0f, 0.0f}, north{0.0f, 0.0f, 1.0f};

        // From a point of the scene to another, in steps.
        const auto drag = [&](const glm::vec3& a, const glm::vec3& b, const bool let_go = true) {
            e.move(e.seen(a));
            e.step(2);
            e.hold(true);
            for (int i = 1; i <= 10; ++i) e.move(e.seen(a + (b - a) * (static_cast<float>(i) / 10.0f)));
            e.step(2);
            if (let_go) e.hold(false);
        };

        // The arrows: the object goes with the pointer, along its axis only.
        e.tool("move");
        for (const auto& [way, name] : {std::pair{east, "east"}, std::pair{up, "up"}, std::pair{north, "north"}}) {
            const std::string what = std::string("the arrow ") + name;
            const auto at = e.handle(from, way, 0.5f, 6.0f);
            check(at.has_value(), what + " is under the pointer");
            if (!at) continue;
            const int picks = e.picks;
            drag(from + way * *at, from + way * (*at + 2.0f));
            const auto now = e.place();
            // About 2 m: the arrow's point stays under the pointer, and the
            // arrow, as large on the screen as before, is shorter nearer the eye.
            const float along = glm::dot(now.at - from, way);
            check(std::abs(along - 2.0f) < 0.3f && glm::length(now.at - from - way * along) < 1e-3f, what + " moves it by 2 m along itself: " + text_of(now.at));
            check(e.picks == picks, what + ": no choosing box");
            if (glm::length(now.at - from) > 0.01f) {
                check(e.undo_next() == ui::tr("Move"), what + ": one step, \"" + e.undo_next() + "\"");
                e.undo();
            }
            check(glm::length(e.place().at - from) < 1e-3f, what + ": undone at once: " + text_of(e.place().at));
        }

        // Esc with the button held: back where it was, nothing to undo.
        if (const auto at = e.handle(from, east, 0.5f, 6.0f)) {
            drag(from + east * *at, from + east * (*at + 2.0f), false);
            check(e.place().at.x > 11.0f, "moved while held: " + text_of(e.place().at));
            e.key(ImGuiKey_Escape);
            e.hold(false);
            check(glm::length(e.place().at - from) < 1e-3f, "Esc puts it back: " + text_of(e.place().at));
        }
        // Ctrl: the other way than the toolbar's snapping, which is off: by whole metres.
        if (const auto at = e.handle(from, east, 0.5f, 6.0f)) {
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            drag(from + east * *at, from + east * (*at + 2.3f));
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            e.step(2);
            check(glm::length(e.place().at - (from + east * 2.0f)) < 1e-3f, "Ctrl: by steps of 1 m: " + text_of(e.place().at));
            e.undo();
        }
        // Shift: a copy goes with the pointer, the object stays.
        if (const auto at = e.handle(from, east, 0.5f, 6.0f)) {
            const auto before = e.objects();
            io.AddKeyEvent(ImGuiMod_Shift, true);
            drag(from + east * *at, from + east * (*at + 2.0f));
            io.AddKeyEvent(ImGuiMod_Shift, false);
            e.step(2);
            check(e.objects() == before + 1 && glm::length(e.place().at - from) < 1e-3f, "Shift: a copy, the object where it was: " + text_of(e.place().at));
            e.undo();
            const bool two = e.objects() != before;
            if (two) e.undo();
            check(!two, "the copy and its way are one step of the undo");
            check(e.objects() == before, "and undone");
            e.made("objects_choose", R"({"keys":[)" + e.object + "]}");
            e.step(2);
            // Esc: no copy, the object chosen again (the gizmo is at it).
            io.AddKeyEvent(ImGuiMod_Shift, true);
            drag(from + east * *at, from + east * (*at + 2.0f), false);
            io.AddKeyEvent(ImGuiMod_Shift, false);
            e.step(2);
            check(e.objects() == before + 1, "a copy while held");
            e.key(ImGuiKey_Escape);
            e.hold(false);
            check(e.objects() == before && glm::length(e.place().at - from) < 1e-3f, "Esc: no copy left");
            check(e.handle(from, east, 0.5f, 6.0f).has_value(), "and the object is the chosen one again");
        }
        // With Alt the left button is the view's, over an arrow too.
        if (const auto at = e.handle(from, east, 0.5f, 6.0f)) {
            io.AddKeyEvent(ImGuiMod_Alt, true);
            drag(from + east * *at, from + east * (*at + 2.0f));
            io.AddKeyEvent(ImGuiMod_Alt, false);
            e.step(2);
            check(glm::length(e.place().at - from) < 1e-3f, "Alt: the view's, not the arrow's: " + text_of(e.place().at));
        }

        // The rings: round the upward axis by as much as the pointer goes.
        e.tool("rotate");
        const auto round = [&](const float radius, const float degrees) {
            return from + radius * glm::vec3{std::sin(glm::radians(degrees)), 0.0f, std::cos(glm::radians(degrees))};
        };
        // On the near side, between the other two rings.
        const float begins = 25.0f;
        const auto radius = e.handle(from, (round(1.0f, begins) - from), 0.5f, 6.0f);
        check(radius.has_value(), "the ring is under the pointer");
        const auto turn = [&](const float by, const bool let_go = true) {
            e.move(e.seen(round(*radius, begins)));
            e.step(2);
            e.hold(true);
            for (int i = 1; i <= 20; ++i) e.move(e.seen(round(*radius, begins + by * static_cast<float>(i) / 20.0f)));
            e.step(2);
            if (let_go) e.hold(false);
        };
        if (radius) {
            const int picks = e.picks;
            turn(40.0f);
            const auto now = e.place();
            check(std::abs(degrees_about_up(now.turned) - 40.0f) < 2.0f, "the ring turns it by 40 degrees: " + std::to_string(degrees_about_up(now.turned)));
            check(glm::length(now.at - from) < 1e-3f, "turned where it stands: " + text_of(now.at));
            check(e.picks == picks, "the ring: no choosing box");
            if (std::abs(degrees_about_up(now.turned)) > 0.1f) {
                check(e.undo_next() == ui::tr("Turn"), "one step, \"" + e.undo_next() + "\"");
                e.undo();
            }
            check(std::abs(degrees_about_up(e.place().turned)) < 0.01f, "undone at once");

            // Let go outside the picture: the turn is over there.
            turn(40.0f, false);
            e.move({3.0f, 3.0f});
            e.step(2);
            e.hold(false);
            const float left = degrees_about_up(e.place().turned);
            check(!e.host->objects_have_mouse(), "let go outside the picture: the mouse is free");
            e.move(e.seen(round(*radius, begins + 60.0f)));
            e.step(3);
            check(std::abs(degrees_about_up(e.place().turned) - left) < 0.01f, "and it turns no more: " + std::to_string(left) + ", " + std::to_string(degrees_about_up(e.place().turned)));
            if (std::abs(left) > 0.1f) e.undo();
        }

        // The scale's handles.
        e.tool("scale");
        if (const auto at = e.handle(from, east, 0.8f, 6.0f)) {
            const int picks = e.picks;
            drag(from + east * *at, from + east * (*at * 2.0f));
            const auto now = e.place();
            check(std::abs(now.scale.x - 2.0f) < 0.1f && std::abs(now.scale.y - 1.0f) < 0.01f && std::abs(now.scale.z - 1.0f) < 0.01f, "twice as wide: " + text_of(now.scale));
            check(e.picks == picks, "the scale: no choosing box");
            if (std::abs(now.scale.x - 1.0f) > 0.01f) e.undo();
        } else {
            check(false, "the scale's handle is under the pointer");
        }

        // Two turned together: the other goes round the active one.
        {
            const auto second = e.answer("object_create", R"({"name":"Shed","tile_x":0,"tile_z":0,"x":14,"y":0,"z":10})");
            const auto* key = second.find("key");
            const auto* number = key ? key->find("id") : nullptr;
            const std::string shed = R"({"tile_x":0,"tile_z":0,"id":)" + std::to_string(number ? static_cast<std::uint64_t>(number->number) : 0) + "}";
            e.made("objects_choose", R"({"keys":[)" + shed + "," + e.object + "]}");
            e.tool("rotate");
            if (radius) {
                turn(40.0f);
                const float by = degrees_about_up(e.place().turned);
                const auto other = e.place_of(shed);
                const float r = glm::radians(by);
                check(std::abs(by - 40.0f) < 2.0f && std::abs(degrees_about_up(other.turned) - by) < 0.1f
                          && glm::length(other.at - (from + 4.0f * glm::vec3{std::cos(r), 0.0f, -std::sin(r)})) < 0.01f,
                      "both turned by " + std::to_string(by) + ", the other round this one: " + text_of(other.at));
                e.undo();
                check(glm::length(e.place_of(shed).at - glm::vec3{14.0f, 0.0f, 10.0f}) < 1e-3f, "one step for both");
            }
            e.undo(); // the shed
            e.made("objects_choose", R"({"keys":[)" + e.object + "]}");
        }

        // The arrow keys: along the axes as they are seen (the eye looks
        // north to south: away is south, to the right is east).
        {
            const glm::vec3 south = -north;
            const auto moved = [&](const ImGuiKey key, const glm::vec3& by, const std::string& what) {
                e.key(key);
                check(glm::length(e.place().at - from - by) < 1e-4f, what + ": " + text_of(e.place().at));
                if (glm::length(e.place().at - from) < 1e-4f) return;
                check(e.undo_next() == ui::tr("Move"), what + ": one step, \"" + e.undo_next() + "\"");
                e.undo();
                check(glm::length(e.place().at - from) < 1e-4f, what + ": undone at once");
            };
            for (const char* tool : {"select", "move"}) {
                e.tool(tool);
                const std::string with = std::string(" (") + tool + ")";
                moved(ImGuiKey_RightArrow, east * 0.1f, "the right arrow key" + with);
                moved(ImGuiKey_LeftArrow, east * -0.1f, "the left arrow key" + with);
                moved(ImGuiKey_UpArrow, south * 0.1f, "the up arrow key" + with);
                moved(ImGuiKey_DownArrow, north * 0.1f, "the down arrow key" + with);
                moved(ImGuiKey_PageUp, up * 0.1f, "Page Up" + with);
                moved(ImGuiKey_PageDown, up * -0.1f, "Page Down" + with);
                moved(ImGuiKey_Keypad6, east * 0.1f, "the number pad's 6" + with);
                moved(ImGuiKey_Keypad8, south * 0.1f, "the number pad's 8" + with);
                moved(ImGuiKey_Keypad9, up * 0.1f, "the number pad's 9" + with);
            }
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            e.key(ImGuiKey_RightArrow);
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            e.step(2);
            check(glm::length(e.place().at - from - east) < 1e-4f, "with Ctrl by the snapping's step: " + text_of(e.place().at));
            e.undo();

            // Held, another pressed meanwhile: one step; Esc takes it back.
            const auto held = [&](const bool escape) {
                io.AddKeyEvent(ImGuiKey_RightArrow, true);
                e.step(60);
                io.AddKeyEvent(ImGuiKey_UpArrow, true);
                e.step(2);
                io.AddKeyEvent(ImGuiKey_UpArrow, false);
                e.step(2);
                const auto there = e.place().at - from;
                check(there.x > 0.25f && std::abs(there.z + 0.1f) < 1e-3f && std::abs(there.y) < 1e-4f, "held: on and on, and the other key's way: " + text_of(there));
                if (escape) e.key(ImGuiKey_Escape);
                e.step(30);
                io.AddKeyEvent(ImGuiKey_RightArrow, false);
                e.step(3);
            };
            held(false);
            e.undo();
            check(glm::length(e.place().at - from) < 1e-4f, "all of it one step: " + text_of(e.place().at));
            held(true);
            check(glm::length(e.place().at - from) < 1e-4f, "Esc puts it back while the key is held: " + text_of(e.place().at));
            e.key(ImGuiKey_RightArrow);
            check(glm::length(e.place().at - from - east * 0.1f) < 1e-4f, "and the next press moves it again");
            e.undo();

            // The Rotate tool: to the left and to the right, away and over.
            e.tool("rotate");
            const auto top = [&] { return e.place().turned * up; };
            e.key(ImGuiKey_LeftArrow);
            check(std::abs(degrees_about_up(e.place().turned) - 1.0f) < 0.01f && glm::length(e.place().at - from) < 1e-4f,
                  "turned to the left by a degree: " + std::to_string(degrees_about_up(e.place().turned)));
            check(e.undo_next() == ui::tr("Turn"), "a turn in the undo");
            e.undo();
            e.key(ImGuiKey_RightArrow);
            check(std::abs(degrees_about_up(e.place().turned) + 1.0f) < 0.01f, "to the right: " + std::to_string(degrees_about_up(e.place().turned)));
            e.undo();
            const float s = std::sin(glm::radians(1.0f));
            e.key(ImGuiKey_UpArrow);
            check(glm::length(top() - glm::vec3{0.0f, 1.0f, -s}) < 1e-3f, "its top goes away: " + text_of(top()));
            e.undo();
            e.key(ImGuiKey_PageDown);
            check(glm::length(top() - glm::vec3{s, 1.0f, 0.0f}) < 1e-3f, "its top goes to the right: " + text_of(top()));
            e.undo();
            check(std::abs(degrees_about_up(e.place().turned)) < 0.01f && glm::length(top() - up) < 1e-4f, "and back");

            // The Scale tool has no use for them; nor have they with nothing chosen.
            e.tool("scale");
            e.key(ImGuiKey_RightArrow);
            check(glm::length(e.place().at - from) < 1e-4f, "the Scale tool: nothing moves");
            e.tool("move");
            e.made("objects_choose", R"({"keys":[]})");
            e.key(ImGuiKey_RightArrow);
            check(glm::length(e.place().at - from) < 1e-4f, "nothing chosen: nothing moves");
            e.made("objects_choose", R"({"keys":[)" + e.object + "]}");
            e.step(2);
        }

        // Beside the gizmo the drag is the choosing box, as before.
        e.tool("move");
        const int picks = e.picks;
        drag(from + east * -8.0f, from + east * -6.0f + north * 3.0f);
        check(e.picks == picks + 1, "a drag beside it is the choosing box");
        check(glm::length(e.place().at - from) < 1e-3f, "and moves nothing");
    }
    ImGui::DestroyContext();
    fs::remove_all(scratch, ec);
    if (failures == 0) std::cout << "editor gizmo: ok\n";
    return failures == 0 ? 0 : 1;
}
