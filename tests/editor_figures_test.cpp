// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's figures (editor/src/block_tools.cpp; docs/editor.md,
// "Figures") worked with the mouse and by MCP, the whole editor drawn without
// a screen: one put on the ground from the Create menu, its sides dragged, its
// size in the Scale tool, a face chosen, a material let go over a face; the
// undo of each; copies, stairs, a prefab of one; the shape the game is given.
// Then the Block tool ("Blocks", editor/src/block_edit.cpp): a block drawn
// over the grid, its faces, edges and corners moved, pulled out, cut, made
// hollow, saved as a model that takes its place.

#include <openrts/assets/route_content.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/game_view.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "editor_host.hpp"

using namespace openrts;
namespace fs = std::filesystem;
namespace look = ui::look;

namespace {

int failures = 0;
void check(const bool condition, const std::string& text) {
    if (condition) return;
    ++failures;
    std::cerr << "failed: " << text << '\n';
}
[[nodiscard]] std::string text_of(const glm::vec3& v) { return std::to_string(v.x) + " " + std::to_string(v.y) + " " + std::to_string(v.z); }
[[nodiscard]] bool near(const glm::vec3& a, const glm::vec3& b, const float by = 1e-3f) { return glm::length(a - b) < by; }

struct Figure {
    std::string key;
    glm::vec3 at{0.0f}, size{0.0f};
    std::vector<std::pair<std::string, std::string>> faces; // their names, their materials
    [[nodiscard]] std::string on(const std::string& face) const {
        for (const auto& [name, material] : faces)
            if (name == face) return material;
        return "no such face";
    }
};

struct Editor : tests::Editor {
    glm::vec3 eye{16.0f, 9.0f, 24.0f}, target{10.0f, 0.0f, 10.0f};
    float aspect = 1.0f;
    int picks = 0;
    std::uint32_t under = 0; // what the game says is under the pointer: its UiD
    std::shared_ptr<const core::Vfs> files; // the game's, as it is after a build

    Editor() {
        check = ::check;
        bridge.pick = [this](float, float, float, float, const editor::PickReply& reply) {
            ++picks;
            editor::PickResult result{.done = true, .ground = under == 0};
            if (under) result.objects.push_back({0, 0, under});
            reply(result);
        };
        bridge.vfs = [this] { return files; };
        // The ground: flat, at 0.
        bridge.ground_under = [this](const float x, const float y) -> std::optional<editor::SurfaceHit> {
            const auto view = glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f});
            const float high = std::tan(0.5f);
            const auto along = glm::mat3(glm::inverse(view)) * glm::vec3{(x * 2.0f - 1.0f) * high * aspect, (1.0f - y * 2.0f) * high, -1.0f};
            if (along.y >= -1e-4f) return std::nullopt;
            const auto at = eye + along * (-eye.y / along.y);
            return editor::SurfaceHit{.place = {0, 0, at.x, 0.0, at.z}};
        };
        frame = [this](editor::FrameState& state) {
            const auto view = ui::game_view();
            if (view.size.y > 0.0f) aspect = view.size.x / view.size.y;
            state.edit_camera.eye = eye;
            state.edit_camera.fov = 1.0f;
            state.edit_camera.aspect = aspect;
            state.edit_camera.view = glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f});
        };
    }
    [[nodiscard]] ImVec2 seen(const glm::vec3& point) const {
        const auto clip = glm::perspective(1.0f, aspect, 0.05f, 10000.0f) * glm::lookAt(eye, target, glm::vec3{0.0f, 1.0f, 0.0f}) * glm::vec4{point, 1.0f};
        return ui::game_view().at(clip.x / clip.w * 0.5f + 0.5f, 0.5f - clip.y / clip.w * 0.5f);
    }
    void move(const ImVec2 to) {
        ImGui::GetIO().AddMousePosEvent(to.x, to.y);
        step();
    }
    void hold(const bool down) {
        ImGui::GetIO().AddMouseButtonEvent(0, down);
        step(2);
    }
    void click(const glm::vec3& at) {
        move(seen(at));
        step(2);
        hold(true);
        hold(false);
        step(2);
    }
    [[nodiscard]] core::json5::Value answer(const std::string& tool, const std::string& arguments) {
        const auto body = core::json5::parse(call(tool, arguments));
        const auto* result = body.ok() ? body.value->find("result") : nullptr;
        const auto* said = result ? result->find("content") : nullptr;
        const auto* text = said && said->is_array() && !said->items.empty() ? said->items[0].find("text") : nullptr;
        auto inner = core::json5::parse(text && text->is_string() ? text->string : std::string());
        check(inner.ok(), tool + " answers: " + (text && text->is_string() ? text->string : "nothing"));
        return inner.ok() ? std::move(*inner.value) : core::json5::Value{};
    }
    [[nodiscard]] static Figure figure_of(const core::json5::Value& value) {
        Figure out;
        const auto number = [](const core::json5::Value* v) { return v && v->is_number() ? static_cast<float>(v->number) : 0.0f; };
        if (const auto* key = value.find("key")) out.key = core::json5::write(*key, {.strict = true});
        if (const auto* size = value.find("size"); size && size->is_array() && size->items.size() == 3) out.size = {number(&size->items[0]), number(&size->items[1]), number(&size->items[2])};
        if (const auto* at = value.find("route_place")) out.at = {number(at->find("x")), number(at->find("y")), number(at->find("z"))};
        if (const auto* faces = value.find("faces"); faces && faces->is_array())
            for (const auto& face : faces->items) out.faces.emplace_back(face.find("face")->string, face.find("material")->string);
        return out;
    }
    [[nodiscard]] std::vector<Figure> figures(const std::string& where = R"({"tile_x":0,"tile_z":0})") {
        std::vector<Figure> out;
        const auto said = answer("figures_list", where);
        if (const auto* list = said.find("figures"); list && list->is_array())
            for (const auto& one : list->items) out.push_back(figure_of(one));
        return out;
    }
    [[nodiscard]] Figure first() {
        auto all = figures();
        check(!all.empty(), "there is a figure");
        return all.empty() ? Figure{} : std::move(all.front());
    }
    [[nodiscard]] std::string undo_next() {
        const auto undone = answer("objects_history", R"({"action":"undo"})");
        const auto* name = undone.find("redo_next");
        const std::string found = name && name->is_string() ? name->string : std::string();
        made("objects_history", R"({"action":"redo"})");
        return found;
    }
    void undo() {
        made("objects_history", R"({"action":"undo"})");
        step(2);
    }
    [[nodiscard]] std::uint32_t uid(const std::string& key) {
        const auto said = answer("object_read", key);
        if (const auto* components = said.find("components"); components && components->is_array())
            for (const auto& one : components->items)
                if (const auto* type = one.find("type"); type && type->is_string() && type->string == "MstsLink")
                    if (const auto* number = one.find("uid"); number && number->is_number()) return static_cast<std::uint32_t>(number->number);
        return 0;
    }
    // A side's handle: a little out of its middle on the screen.
    [[nodiscard]] std::optional<ImVec2> handle(const glm::vec3& side, const glm::vec3& out) {
        const auto a = seen(side), b = seen(side + out * 0.25f);
        const float along = std::hypot(b.x - a.x, b.y - a.y);
        for (float px = 40.0f; px >= 4.0f; px -= 2.0f) {
            const ImVec2 at{a.x + (b.x - a.x) / along * px, a.y + (b.y - a.y) / along * px};
            move(at);
            step(2);
            if (host->objects_have_mouse()) return ImVec2{a.x + (b.x - a.x) / along * (px - 6.0f), a.y + (b.y - a.y) / along * (px - 6.0f)};
        }
        return std::nullopt;
    }
    // Dragged from there as far on the screen as `by` is at the side.
    void drag(const ImVec2 from, const glm::vec3& side, const glm::vec3& by, const bool let_go = true) {
        const auto a = seen(side);
        move(from);
        step(2);
        hold(true);
        for (int i = 1; i <= 10; ++i) {
            const auto b = seen(side + by * (static_cast<float>(i) / 10.0f));
            move({from.x + b.x - a.x, from.y + b.y - a.y});
        }
        step(2);
        if (let_go) hold(false);
    }
    void drag_points(const glm::vec3& from, const glm::vec3& to, const bool let_go = true) {
        move(seen(from));
        step(2);
        hold(true);
        for (int i = 1; i <= 12; ++i) move(seen(from + (to - from) * (static_cast<float>(i) / 12.0f)));
        step(2);
        if (let_go) hold(false);
    }
    // How far along `way` from `from` the pointer is over the gizmo's arrow.
    [[nodiscard]] std::optional<float> arrow(const glm::vec3& from, const glm::vec3& way) {
        std::optional<float> begins, ends;
        for (float t = 0.3f; t <= 6.0f; t += 0.05f) {
            move(seen(from + way * t));
            step();
            if (host->objects_have_mouse()) {
                if (!begins) begins = t;
                ends = t;
            } else if (begins) {
                break;
            }
        }
        return begins ? std::optional(*begins + (*ends - *begins) * 0.8f) : std::nullopt;
    }
    void put(const char* figure, const look::Icon icon) { menu("Create", look::label(look::Icon::cube, ui::tr("Figure")).c_str(), look::label(icon, ui::tr(figure))); }
};

// A key of a figure with more members after it.
[[nodiscard]] std::string with(const std::string& key, const std::string& more) { return key.substr(0, key.size() - 1) + "," + more + "}"; }

void blocks(Editor& e, const project::Project& project, const fs::path& built) {
    // Away from the figures, the camera as over them.
    e.eye = {116.0f, 9.0f, 24.0f};
    e.target = {110.0f, 0.0f, 10.0f};
    const auto here = [&] {
        std::vector<Figure> out;
        for (auto& f : e.figures())
            if (f.at.x > 60.0f) out.push_back(std::move(f));
        return out;
    };
    const auto only = [&](const std::string& what) {
        auto all = here();
        check(all.size() == 1, what + ": one block, not " + std::to_string(all.size()));
        return all.empty() ? Figure{} : std::move(all.front());
    };
    const auto mode = [&](const char* id) {
        e.made("set_tool", std::string(R"({"tool":"block","grid":1,"block_mode":")") + id + R"("})");
        e.step(3);
    };

    // Drawn: the base with a drag, the height by the mouse, a click.
    mode("draw");
    e.drag_points({108.1f, 0, 12.1f}, {110.9f, 0, 9.1f});
    check(here().empty(), "nothing in the scene while it is drawn");
    e.move(e.seen({110.9f, 2.1f, 9.1f}));
    e.step(2);
    e.key(ImGuiKey_Escape);
    check(here().empty(), "Esc: none");
    e.drag_points({108.1f, 0, 12.1f}, {110.9f, 0, 9.1f});
    e.move(e.seen({111.0f, 3.1f, 9.0f}));
    e.step(2);
    e.hold(true);
    e.hold(false);
    e.step(2);
    {
        const auto block = only("drawn");
        check(near(block.size, glm::vec3{3.0f}) && near(block.at, {109.5f, 0, 10.5f}), "3 by 3 by 3 m on the grid: " + text_of(block.size) + " at " + text_of(block.at));
        check(e.undo_next() == ui::tr("Draw a block"), "one step, \"" + e.undo_next() + "\"");
    }
    // Two clicks instead of a drag.
    const auto click = [&](const glm::vec3& at) {
        e.move(e.seen(at));
        e.step(2);
        e.hold(true);
        e.hold(false);
        e.step(2);
    };
    click({104.0f, 0, 10.0f});
    click({106.0f, 0, 9.0f});
    click({106.0f, 1.0f, 9.0f});
    check(here().size() == 2, "by three clicks: " + std::to_string(here().size()));
    e.undo();
    check(here().size() == 1, "undone");

    // A face dragged; with Shift a new block out of it.
    mode("faces");
    const glm::vec3 right{111.0f, 1.5f, 10.5f}, top{109.5f, 3.0f, 10.5f};
    e.drag_points(right, right + glm::vec3{1.0f, 0, 0});
    check(near(only("a face").size, {4, 3, 3}) && near(only("a face").at, {110.0f, 0, 10.5f}), "its right side a metre out: " + text_of(only("a face").size));
    check(e.undo_next() == ui::tr("Move a face"), "one step, \"" + e.undo_next() + "\"");
    e.drag_points(right + glm::vec3{1.0f, 0, 0}, right - glm::vec3{5.0f, 0, 0});
    check(only("a face").size.x < 2.0f && only("a face").size.x > 0.5f, "in as far as it goes, not through: " + text_of(only("a face").size));
    e.undo();
    e.drag_points(right + glm::vec3{1.0f, 0, 0}, right + glm::vec3{3.0f, 0, 0}, false);
    e.key(ImGuiKey_Escape);
    e.hold(false);
    check(near(only("a face").size, {4, 3, 3}), "Esc: as it was: " + text_of(only("a face").size));
    e.undo();
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
    e.drag_points(top, top + glm::vec3{0, 2.0f, 0});
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
    e.step(2);
    {
        const auto all = here();
        check(all.size() == 2 && std::any_of(all.begin(), all.end(), [](const Figure& f) { return near(f.size, {3, 2, 3}) && near(f.at, {109.5f, 3, 10.5f}); }), "pulled out of the top: " + std::to_string(all.size()));
        check(e.undo_next() == ui::tr("Pull a block out"), "one step, \"" + e.undo_next() + "\"");
    }
    e.undo();

    // A corner by the arrow up; an edge across.
    mode("corners");
    click({111.0f, 3.0f, 12.0f});
    if (const auto at = e.arrow({111.0f, 3.0f, 12.0f}, {0, 1, 0})) {
        const glm::vec3 from{111.0f, 3.0f + *at, 12.0f};
        e.drag_points(from, from + glm::vec3{0, 1.0f, 0});
        check(near(only("a corner").size, {3, 4, 3}), "a corner a metre up: " + text_of(only("a corner").size));
        check(e.undo_next() == ui::tr("Move corners"), "one step, \"" + e.undo_next() + "\"");
        // Down through the block: not let.
        const glm::vec3 now{111.0f, 4.0f + *at, 12.0f};
        e.drag_points(now, now - glm::vec3{0, 6.0f, 0});
        check(only("a corner").size.y >= 2.99f, "not past the bottom: " + text_of(only("a corner").size));
        while (!near(only("a corner").size, {3, 3, 3}) && e.undo_next() == ui::tr("Move corners")) e.undo();
    } else {
        check(false, "an arrow at the corner");
    }
    mode("edges");
    click({111.0f, 3.0f, 10.5f});
    if (const auto at = e.arrow({111.0f, 3.0f, 10.5f}, {0, 1, 0})) {
        const glm::vec3 from{111.0f, 3.0f + *at, 10.5f};
        e.drag_points(from, from + glm::vec3{0, 1.0f, 0});
        check(near(only("an edge").size, {3, 4, 3}), "an edge a metre up: a slope: " + text_of(only("an edge").size));
        e.undo();
    } else {
        check(false, "an arrow at the edge");
    }

    // Cut by a line over the top.
    mode("cut");
    e.drag_points({110.0f, 3.0f, 12.0f}, {110.0f, 3.0f, 9.0f});
    {
        const auto all = here();
        check(all.size() == 2 && std::any_of(all.begin(), all.end(), [](const Figure& f) { return near(f.size, {2, 3, 3}) && near(f.at, {109, 0, 10.5f}); })
                  && std::any_of(all.begin(), all.end(), [](const Figure& f) { return near(f.size, {1, 3, 3}) && near(f.at, {110.5f, 0, 10.5f}); }),
              "in two: " + std::to_string(all.size()));
        check(e.undo_next() == ui::tr("Cut a block"), "one step, \"" + e.undo_next() + "\"");
        e.undo();
    }

    // By the tool.
    const auto key = only("the tool").key;
    const auto corners = e.answer("block_edit", with(key, R"("action":"corners")"));
    check(corners.find("figures") && corners.find("figures")->items.size() == 1 && corners.find("figures")->items[0].find("corners")
              && corners.find("figures")->items[0].find("corners")->items.size() == 8,
          "eight corners");
    check(e.call("block_edit", with(key, R"("action":"move_corners","corners":[{"at":[1.5,3,1.5],"by":[-2,-1,-2]}])")).find("not changed") != std::string::npos, "bent inwards: refused");
    check(e.call("block_edit", with(key, R"("action":"cut","normal":[0,1,0],"distance":7)")).find("not changed") != std::string::npos, "past it: refused");
    e.made("block_edit", with(key, R"("action":"cut","normal":[0,2,0],"distance":4,"keep":"first")"));
    check(near(only("the lower part").size, {3, 2, 3}), "the lower part: " + text_of(only("the lower part").size));
    e.undo();
    e.made("block_edit", with(key, R"("action":"hollow","thickness":0.25,"open":["top"])"));
    check(here().size() == 5, "a box without a lid: " + std::to_string(here().size()));
    check(e.undo_next().ends_with(ui::tr("Make a block hollow")), "one step, \"" + e.undo_next() + "\"");
    e.undo();
    e.made("figure_edit", with(key, R"("face":"top","material":"Materials/brick.material.json5")"));

    // Saved as a model: its files, then an object of it where the block was.
    const auto saved = e.answer("block_edit", with(key, R"("action":"save_model","name":"kiosk")"));
    check(saved.find("file") && saved.find("file")->string == "Models/kiosk.glb", "its file told");
    check(fs::exists(project.content() / "Models" / "kiosk.glb") && fs::exists(project.content() / "Models" / "kiosk.glb.material.json5"), "its files there");
    for (int i = 0; i < 400 && !here().empty(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        // (The viewer looks again after a build.)
        auto files = std::make_shared<core::Vfs>();
        files->mount_directory(built, {.mount_point = *core::VirtualPath::parse("ROUTES/Figures")});
        files->build_index();
        e.files = std::move(files);
        e.step();
    }
    check(here().empty(), "the block is gone");
    const auto tree = e.call("objects_tree", R"({"tile_x":0,"tile_z":0})");
    check(tree.find("kiosk.glb") != std::string::npos, "the model is in its place");
    e.undo();
    check(here().size() == 1 && fs::exists(project.content() / "Models" / "kiosk.glb"), "one step back: the block again, the model kept");
    e.undo();
    check(!fs::exists(project.content() / "Models" / "kiosk.glb"), "another: no model");
}

} // namespace

int main() {
    std::error_code ec;
    const fs::path scratch = fs::temp_directory_path(ec) / "openrts_editor_figures_test";
    fs::remove_all(scratch, ec);
    const fs::path game = scratch / "game";
    fs::create_directories(game / "ROUTES_OPENRTS", ec);

    std::string error;
    auto made = project::create_project(scratch / "projects" / "Figures", "Figures", "Figures", error);
    check(made.has_value(), "a project: " + error);
    if (!made) return 1;
    const auto write = [&](const char* file, const std::string& text) {
        fs::create_directories((made->content() / file).parent_path(), ec);
        std::ofstream(made->content() / file, std::ios::binary) << text;
    };
    write("Figures.trk", "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Figures ) )\n");
    write("Materials/brick.material.json5", "{ format: \"openrts-material/1\", base_color: null, base_color_factor: [0.4, 0.1, 0.1, 1] }\n");
    const auto built = project::build_project(*made, {.output = game / "ROUTES_OPENRTS" / "Figures", .jobs = 2, .version = "test"});
    check(built.ok(), "it builds: " + built.error);

    tests::overwrite_freed_imgui();
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    look::install(1.0f);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    {
        Editor e;
        e.vfs.mount_directory(game / "ROUTES_OPENRTS" / "Figures", {.mount_point = *core::VirtualPath::parse("ROUTES/Figures")});
        e.vfs.build_index();
        e.content = assets::RouteContent::open(e.vfs, *core::VirtualPath::parse("ROUTES/Figures"));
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
        const glm::vec3 spot{10.0f, 0.0f, 10.0f};

        // From the menu: it follows the mouse, Esc puts it away, a click puts it.
        e.put("Cube", look::Icon::cube);
        e.move(e.seen(spot + glm::vec3{2.0f, 0.0f, 0.0f}));
        e.step(3);
        check(e.figures().size() == 1, "a cube follows the mouse");
        e.key(ImGuiKey_Escape);
        check(e.figures().empty(), "Esc: none");
        (void)e.host->take_world_changes(); // the tile is told whole the first time
        e.put("Cube", look::Icon::cube);
        e.move(e.seen(spot));
        e.step(3);
        {
            // While it is only being put the game already has its shape, and the loader finds it.
            const auto told = e.host->take_world_changes();
            const bool shown = !told.empty() && told.back().placement && told.back().placement->structure;
            check(shown && e.content->live_structure(*core::VirtualPath::parse("ROUTES/Figures/WORLD/" + assets::world_file_name(0, 0)), told.back().uid) == told.back().placement->structure,
                  "the figure following the mouse can be loaded");
        }
        e.click(spot);
        {
            const auto cube = e.first();
            check(near(cube.at, spot, 0.05f), "a cube on the ground under the mouse: " + text_of(cube.at));
            check(near(cube.size, glm::vec3{2.0f}) && cube.faces.size() == 6, "2 m, six faces");
            check(e.undo_next() == ui::tr("Place a figure"), "one step, \"" + e.undo_next() + "\"");
        }
        // Into a round place, for the numbers below.
        const auto key = e.first().key;
        e.made("object_set", key.substr(0, key.size() - 1) + R"(,"route_place":{"tile_x":0,"tile_z":0,"x":10,"y":0,"z":10}})");
        check(near(e.first().at, spot), "put at a round place: " + text_of(e.first().at));
        e.made("objects_choose", R"({"keys":[)" + key + "]}"); // (the undo took the choice)

        // The sides by their handles, in the Select tool and in the Scale tool.
        for (const char* tool : {"select", "scale"}) {
            e.made("set_tool", std::string(R"({"tool":")") + tool + R"("})");
            e.step(3);
            const std::string what = std::string("the tool ") + tool;
            for (const auto& [way, name] : {std::pair{glm::vec3{1, 0, 0}, "right"}, std::pair{glm::vec3{0, 1, 0}, "top"}, std::pair{glm::vec3{0, 0, 1}, "back"}}) {
                const auto side = spot + glm::vec3{0.0f, 1.0f, 0.0f} + way;
                const auto at = e.handle(side, way);
                check(at.has_value(), what + ": a handle at the " + name);
                if (!at) continue;
                const int picks = e.picks;
                e.drag(*at, side, way * 1.0f);
                const auto now = e.first();
                const float grown = glm::dot(now.size, way) - 2.0f;
                check(std::abs(grown - 1.0f) < 0.12f && near(now.size - way * grown, glm::vec3{2.0f}), what + ": a metre more at the " + name + ": " + text_of(now.size));
                // The other side stays: the middle of the bottom goes half as far (up: the bottom is where it was).
                check(near(now.at, spot + (way.y > 0.5f ? glm::vec3{0.0f} : way * grown * 0.5f), 2e-3f), what + ": the other side stays: " + text_of(now.at));
                check(e.picks == picks, what + ": no choosing box");
                check(e.undo_next() == ui::tr("Change a figure's size"), "one step, \"" + e.undo_next() + "\"");
                e.undo();
                check(near(e.first().size, glm::vec3{2.0f}) && near(e.first().at, spot), what + ": undone at once");
            }
        }
        // With the snapping (Ctrl) by whole metres; Esc: as it was.
        if (const auto at = e.handle(spot + glm::vec3{1, 1, 0}, {1, 0, 0})) {
            io.AddKeyEvent(ImGuiMod_Ctrl, true);
            e.drag(*at, spot + glm::vec3{1, 1, 0}, {1.3f, 0, 0});
            io.AddKeyEvent(ImGuiMod_Ctrl, false);
            e.step(2);
            check(near(e.first().size, glm::vec3{3, 2, 2}), "Ctrl: by whole metres: " + text_of(e.first().size));
            e.undo();
            e.drag(*at, spot + glm::vec3{1, 1, 0}, {1.3f, 0, 0}, false);
            check(e.first().size.x > 2.5f, "larger while held");
            e.key(ImGuiKey_Escape);
            e.hold(false);
            check(near(e.first().size, glm::vec3{2.0f}) && near(e.first().at, spot), "Esc: as it was");
        } else {
            check(false, "a handle for the snapping");
        }

        // A material let go over the top, then over all of it.
        e.made("set_tool", R"({"tool":"select"})");
        e.under = e.uid(key);
        check(e.under != 0, "it has a UiD");
        const auto view = ui::game_view();
        const auto drop = [&](const glm::vec3& at, const char* more) {
            const auto p = e.seen(at);
            return R"({"file":"Materials/brick.material.json5","drop":true,"x":)" + std::to_string((p.x - view.pos.x) / view.size.x) + ",\"y\":"
                   + std::to_string((p.y - view.pos.y) / view.size.y) + more + "}";
        };
        e.made("material_drop", drop(spot + glm::vec3{0, 2, 0}, ""));
        {
            const auto cube = e.first();
            check(cube.on("top") == "Materials/brick.material.json5" && cube.on("right").empty(), "the material on the top alone: " + cube.on("top"));
            check(e.undo_next() == ui::tr("A figure's material"), "one step, \"" + e.undo_next() + "\"");
        }
        e.made("material_drop", drop(spot + glm::vec3{0, 2, 0}, R"(,"whole":true)"));
        check(e.first().on("left") == "Materials/brick.material.json5", "whole: on all of them");
        e.undo();
        check(e.first().on("left").empty() && !e.first().on("top").empty(), "undone: the top's stays");

        // A click on the chosen one: its face (nothing in the scene changes).
        e.click(spot + glm::vec3{0, 2, 0});
        check(e.first().key == key && e.undo_next() == ui::tr("A figure's material"), "a click on it changes nothing");

        // By the tools: a ball, its size, a face of the cube, what is no face.
        const auto ball = Editor::figure_of(e.answer("figure_create", R"({"kind":"sphere","tile_x":0,"tile_z":0,"x":20,"y":1,"z":10,"size":[1,1,1],"sides":12})"));
        check(near(ball.size, glm::vec3{1.0f}, 0.05f) && ball.faces.size() == 1 && ball.faces[0].first == "round" && near(ball.at, {20, 1, 10}), "a ball by the tool: " + text_of(ball.size));
        const auto larger = Editor::figure_of(e.answer("figure_edit", ball.key.substr(0, ball.key.size() - 1) + R"(,"size":[3,2,3],"sides":24})"));
        check(near(larger.size, {3, 2, 3}, 0.05f), "larger: " + text_of(larger.size));
        const auto turned = e.call("figure_edit", key.substr(0, key.size() - 1) + R"(,"face":"front","step":[0.5,0.25],"turn":90})");
        check(turned.find("0.25") != std::string::npos, "a face's picture laid");
        check(e.call("figure_edit", key.substr(0, key.size() - 1) + R"(,"face":"nose","turn":90})").find("no such face") != std::string::npos, "no such face: said");
        check(e.call("figure_edit", key.substr(0, key.size() - 1) + R"(,"size":[0,1,1]})").find("not changed") != std::string::npos, "no size: said");

        // Stairs: a group of cubes, one step.
        const auto before = e.figures().size();
        const auto stairs = e.answer("figure_create", R"({"kind":"stairs","tile_x":0,"tile_z":0,"x":30,"y":0,"z":10})");
        check(stairs.find("figures") && stairs.find("figures")->items.size() == 10 && e.figures().size() == before + 10, "stairs of ten steps");
        e.undo();
        check(e.figures().size() == before, "undone at once");

        // Copied; a prefab of it: the file has the block, the copy its shape.
        e.made("objects_edit", R"({"action":"duplicate","keys":[)" + key + "]}");
        check(e.figures().size() == before + 1, "a copy");
        e.undo();
        e.made("prefab", R"({"action":"make","file":"Prefabs/cube.prefab.json5","keys":[)" + key + "]}");
        const auto own = e.figures(R"({"prefab":"Prefabs/cube.prefab.json5"})");
        check(own.size() == 1 && own[0].on("top") == "Materials/brick.material.json5", "a prefab of it");
        (void)e.host->take_world_changes();
        e.made("figure_edit", own[0].key.substr(0, own[0].key.size() - 1) + R"(,"size":[5,2,2]})");
        e.step(3);
        bool followed = false;
        for (const auto& change : e.host->take_world_changes())
            if (change.placement && change.placement->structure && change.placement->structure->block) followed = true;
        const auto copies = e.figures();
        check(followed && std::any_of(copies.begin(), copies.end(), [](const Figure& f) { return near(f.size, {5, 2, 2}); }), "the prefab changed, its copy in the game too");
        blocks(e, *made, game / "ROUTES_OPENRTS" / "Figures");
    }
    ImGui::DestroyContext();
    fs::remove_all(scratch, ec);
    if (failures == 0) std::cout << "editor figures: ok\n";
    return failures == 0 ? 0 : 1;
}
