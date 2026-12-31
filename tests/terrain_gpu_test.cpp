// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The terrain's pipelines on the GPU, once a graphics API: an openRTS tile's
// (renderer/src/terrain_cdlod.hpp) bind the most textures together, and wgpu's
// OpenGL has 16 places for a pipeline's and aborts at one more.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include <openrts/assets/container.hpp>
#include <openrts/assets/terrain_tile.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/renderer/depth.hpp>
#include <openrts/renderer/scene_effects.hpp>
#include <openrts/renderer/terrain_renderer.hpp>
#include <openrts/renderer/webgpu_context.hpp>

using namespace openrts;
namespace fs = std::filesystem;

int main(const int argc, char** argv) {
    const std::string api = argc > 1 ? argv[1] : "vulkan";
    const auto backend = renderer::parse_graphics_backend(api);
    auto created = renderer::create_wgpu_device(backend ? *backend : renderer::GraphicsBackend::automatic);
    if (!created.ok()) {
        std::cout << "terrain (" << api << "): no GPU here (" << created.error << "), skipped\n";
        return 0;
    }
    if (api == "opengl") { // as the window sets them
        renderer::experimental_path_possible() = false;
        renderer::texture_kinds_by_layers() = true;
    }

    const auto folder = fs::temp_directory_path() / ("openrts-terrain-gpu-" + api);
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder / "Terrain");
    {
        auto tile = assets::flat_terrain_tile(0, 0, 20.0);
        assets::update_terrain_min_max(tile);
        std::ofstream out(folder / "Terrain" / "0_0.terrain.json5.orc", std::ios::binary);
        out << assets::write_container(assets::terrain_tile_container(tile));
    }
    int failures = 0;
    const auto check = [&](const bool condition, const std::string& what) {
        if (condition) return;
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    };
    {
        auto vfs = std::make_shared<core::Vfs>();
        const auto route = *core::VirtualPath::parse("ROUTES/test");
        vfs->mount_directory(folder, {.mount_point = route});
        vfs->build_index();
        const renderer::GpuErrorCheck errors;
        const renderer::SceneEffects effects(created.context.device());
        const formats::RoutePosition middle{};
        renderer::TerrainRenderer terrain(created.context.device(), WGPUTextureFormat_RGBA8Unorm, vfs, route, middle, 0);
        check(terrain.ready(), "the terrain's renderer is ready");
        for (int i = 0; i < 1000 && terrain.own_tiles() == 0; ++i) {
            terrain.update(middle);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        check(terrain.own_tiles() == 1, "the own tile is taken");
        check(!errors.failed(), "no error of the graphics API: " + errors.message());
    }
    fs::remove_all(folder, ec);
    if (failures == 0) std::cout << "terrain (" << api << "): all checks passed\n";
    return failures == 0 ? 0 : 1;
}
