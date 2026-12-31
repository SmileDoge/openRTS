// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The ground's covers (docs/editor.md 3.3): a new project's first ground
// under its grid of metres, a picture that becomes a cover (put into the
// folder, or brought in by the window), a set of maps one cover, a tile
// filled, all of it a step of the undo; the MCP tools.

#include <openrts/assets/route_content.hpp>
#include <openrts/assets/terrain_tile.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/editor/terrain_edit.hpp>
#include <openrts/editor/world.hpp>
#include <openrts/formats/material.hpp>
#include <openrts/formats/png_file.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>

#include "ground_covers.hpp"
#include "terrain_tools.hpp"

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace openrts;
using namespace openrts::editor;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const bool ok, const std::string& message) {
    if (ok) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

std::string text_of(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return std::move(text).str();
}

std::string picture(const std::uint8_t red) {
    std::vector<std::uint8_t> pixels;
    for (int i = 0; i < 16; ++i) pixels.insert(pixels.end(), {red, 90, 40, 255});
    return formats::encode_png(4, 4, pixels);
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

// ---- One layer over everything -----------------------------------------------

void a_tile_filled() {
    TerrainTiles tiles([](const std::int32_t x, const std::int32_t z) -> std::shared_ptr<assets::TerrainTile> {
        if (x > 1 || x < 0 || z != 0) return nullptr;
        auto tile = std::make_shared<assets::TerrainTile>(assets::flat_terrain_tile(x, z, 10.0));
        if (x == 1) return tile; // grey
        tile->layers = {{.material = "a.material.json5", .tiling = 3.0f}, {.material = "b.material.json5", .tiling = 5.0f}};
        tile->weights[0].assign(std::size_t{assets::terrain_cells} * assets::terrain_cells * 4, 0);
        for (std::size_t i = 0; i < tile->weights[0].size(); i += 4) tile->weights[0][i] = 100, tile->weights[0][i + 1] = 155;
        assets::set_cell_bit(tile->holes, 5, 5, true);
        return tile;
    });
    const assets::TerrainLayer moss{.material = "moss.material.json5", .tiling = 6.0f};
    BrushSettings brush;
    brush.kind = BrushKind::paint;
    brush.layer = moss;
    std::string error;
    for (const int x : {0, 1}) {
        const auto before = *tiles.get(x, 0);
        TerrainEdit edit(tiles, brush);
        check(edit.fill_tile(x, 0, moss, error), "filled: " + error);
        const auto changes = edit.take_changes();
        check(changes.size() == 1 && changes[0].whole, "the game takes the tile whole");
        const auto step = edit.finish();
        const auto& tile = *tiles.get(x, 0);
        bool full = true;
        for (std::size_t i = 0; i < tile.weights[0].size(); ++i) full = full && tile.weights[0][i] == (i % 4 == 0 ? 255 : 0);
        check(tile.layers == std::vector{moss} && full && tile.heights == before.heights && tile.holes == before.holes, "one layer all over, the heights and the holes stay");
        const auto after = tile;
        (void)apply_terrain_patches(tiles, step.before);
        check(tiles.get(x, 0)->layers == before.layers && tiles.get(x, 0)->weights == before.weights, "undone: as it was painted");
        (void)apply_terrain_patches(tiles, step.after);
        check(tiles.get(x, 0)->layers == after.layers && tiles.get(x, 0)->weights == after.weights, "redone");
        TerrainEdit again(tiles, brush);
        check(again.fill_tile(x, 0, moss, error) && again.finish().empty(), "so already: no step");
    }
    TerrainEdit nowhere(tiles, brush);
    check(!nowhere.fill_tile(7, 7, moss, error) && !error.empty(), "no ground: refused");
}

// ---- The project's folder ----------------------------------------------------

struct Fixture {
    fs::path work;
    std::optional<project::Project> project;
    std::shared_ptr<core::Vfs> vfs;
    std::shared_ptr<assets::RouteContent> content;

    Fixture() {
        work = fs::temp_directory_path() / "openrts-editor-ground-covers-test";
        std::error_code ec;
        fs::remove_all(work, ec);
        std::string error;
        project = project::create_project(work / "p", "Covers", "Covers_test", error);
        check(project.has_value(), "a project is made: " + error);
        if (!project) return;
        check(fs::is_directory(project->ground()) && project->ground() == project->content() / "Ground", "its covers' folder is there");
        check(project->new_ground.empty() && !fs::exists(project->terrain() / "0_0.terrain.json5"), "no ground of itself");
        check(project::write_route_scene(*project, error) && project::write_first_ground(*project, error), "its first ground: " + error);
        const auto read = project::load_project(project->root, error);
        check(read && read->new_ground.material == "Ground/grid.material.json5" && read->new_ground.tiling == project::ground_grid_repeat, "written in project.json5: " + error);
        const auto out = work / "out" / "Covers_test";
        const auto built = project::build_project(*project, {.output = out, .jobs = 2, .version = "test"});
        check(built.ok(), "the project builds: " + built.error);
        vfs = std::make_shared<core::Vfs>();
        vfs->mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Covers_test")});
        vfs->build_index();
        content = assets::RouteContent::open(*vfs, *core::VirtualPath::parse("ROUTES/Covers_test"));
        check(content != nullptr, "its route opens");
    }
};

void in_world() {
    Fixture f;
    if (!f.project || !f.content) return;
    std::string error;
    ImGui::CreateContext();
    {
        World world;
        check(world.attach(*f.project, f.content, error) && world.active(), "the world attaches: " + error);
        FrameState frame;
        frame.route_content = f.content;
        const Bridge bridge;
        TerrainTools terrain;
        std::uint64_t version = 1;
        std::vector<project::Source> built;
        const auto update = [&] {
            terrain.update({.frame = &frame, .bridge = &bridge, .project = &*f.project, .world = &world, .tab = Tab::edit, .tool = Tool::terrain,
                            .files_version = version, .build = [&](std::vector<project::Source> files) { built.insert(built.end(), files.begin(), files.end()); }});
        };
        // The folder is read on a worker: till `done`.
        const auto until = [&](const auto& done) {
            for (int i = 0; i < 500 && !done(); ++i) {
                update();
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            return done();
        };
        auto& covers = terrain.covers();
        check(until([&] { return covers.listed(); }), "the covers are read");
        check(covers.items().size() == 1 && covers.items()[0].grid && covers.items()[0].own, "a new project's: the grid alone");
        const auto* first = terrain.tiles().get(0, 0);
        check(first && first->layers.size() == 1 && first->layers[0].material == "Ground/grid.material.json5" && first->height(3, 3) == 0.0f, "its start tile flat under it");
        check(terrain.project_without_ground(), "still a project with no ground of its own (relief takes its place)");
        check(terrain.fallback_cover().layer && terrain.fallback_cover().layer->material == "Ground/grid.material.json5", "Add ground gives the grid too");

        // A picture put into the folder by hand.
        const auto folder = f.project->ground();
        write(folder / "moss.png", picture(80));
        ++version;
        check(until([&] { return covers.find("Ground/moss.material.json5") != nullptr; }), "a picture in the folder is a cover");
        const auto moss = formats::parse_material(text_of(folder / "moss.material.json5"), "moss.material.json5", true);
        check(moss.error.empty() && moss.patch.base_color && moss.patch.base_color->path == "moss.png" && moss.patch.metallic == 0.0f, "its material beside it: " + moss.error);
        check(built.size() == 1 && built[0].path == "Ground/moss.material.json5", "built: " + (built.empty() ? std::string("none") : built[0].path) + " of " + std::to_string(built.size()));
        check(covers.items().front().name == "moss" && covers.items().back().grid, "the project's own before the grid");
        const auto brush = terrain.brush();
        terrain.brush().kind = BrushKind::paint;
        terrain.brush().layer.material = "TERRTEX/of_another_project.material.json5";
        update();
        check(terrain.brush().layer.material == "Ground/moss.material.json5", "the brush paints with what there is");

        // Pictures let go on the window: a set of maps is one cover, a name taken gets a number.
        const auto disk = f.work / "disk";
        write(disk / "rock_color.png", picture(120));
        write(disk / "rock_normal.png", picture(121));
        write(disk / "rock_roughness.png", picture(122));
        write(disk / "moss.png", picture(123));
        built.clear();
        const auto steps = world.undo().size();
        check(terrain.take_files("###editor_terrain", {disk / "rock_color.png", disk / "rock_normal.png", disk / "rock_roughness.png", disk / "moss.png"}), "taken by the Ground window");
        check(!terrain.take_files("###editor_assets", {disk / "moss.png"}) && !terrain.take_files("###editor_terrain", {disk / "wagon.fbx"}), "not another window's, not a model");
        check(covers.find("Ground/rock_color.material.json5") && covers.find("Ground/moss 2.material.json5") && covers.items().size() == 4,
              "two covers more: " + std::to_string(covers.items().size()));
        const auto rock = formats::parse_material(text_of(folder / "rock_color.material.json5"), "rock.material.json5", true).patch;
        check(rock.normal && rock.normal->path == "rock_normal.png" && !rock.roughness_map && rock.roughness == 0.9f, "a terrain layer's maps only");
        check(terrain.brush().layer.material == "Ground/rock_color.material.json5" && world.undo().size() == steps + 1, "the brush has it, one step");
        check(text_of(folder / "moss.png") == picture(80), "the one there stays");
        world.undo().undo();
        check(!fs::exists(folder / "rock_color.png") && !fs::exists(folder / "moss 2.png") && fs::exists(folder / "moss.png"), "undone: taken out");
        world.undo().redo();
        check(fs::exists(folder / "rock_color.material.json5"), "redone");
        ++version;
        check(until([&] { return covers.items().size() == 4; }), "listed again");

        // The tile filled, by the tool.
        mcp::Endpoint endpoint({.name = "openrts-editor", .title = "test", .version = "0", .instructions = "test"}, "t", 1);
        terrain.add_tools(endpoint);
        bool refused = false;
        auto answer = call_tool(endpoint, "terrain_fill", R"({"tile_x":0,"tile_z":0,"material":"Ground/moss.material.json5","tiling":6})", &refused);
        check(!refused && answer.find("\"changed\": true") != std::string::npos, "MCP terrain_fill: " + answer);
        check(terrain.tiles().get(0, 0)->layers == std::vector{assets::TerrainLayer{.material = "Ground/moss.material.json5", .tiling = 6.0f}}, "covered");
        check(!terrain.project_without_ground() && terrain.unsaved() == 1, "ground of its own now");
        check(terrain.tiling_of("Ground/moss.material.json5") == 6.0f, "a cover's repeat as the ground has it");
        world.undo().undo();
        check(terrain.tiles().get(0, 0)->layers[0].material == "Ground/grid.material.json5" && terrain.unsaved() == 0, "undone: the grid");
        answer = call_tool(endpoint, "terrain_fill", R"({"tile_x":9,"tile_z":9})", &refused);
        check(refused, "no ground there: refused");
        answer = call_tool(endpoint, "terrain_covers", R"({"choose":"Ground/moss.material.json5"})", &refused);
        check(!refused && answer.find("Ground/rock_color.material.json5") != std::string::npos && terrain.brush().layer.material == "Ground/moss.material.json5", "MCP terrain_covers: " + answer);
        answer = call_tool(endpoint, "terrain_covers", R"({"add":["no_such_file.png"]})", &refused);
        check(refused, "a file that is not there: refused");
        terrain.brush() = brush;
    }
    ImGui::DestroyContext();
}

} // namespace

int main() {
    a_tile_filled();
    in_world();
    if (failures == 0) std::cout << "editor ground covers: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
