// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Blocks in the built route (project/block_models.hpp, docs/editor.md,
// "Figures"): the ones near one another one model by their materials, the
// faces hidden in others left out, those one sees through hiding nothing;
// a project with them built, a material changed, a block taken away, a
// scene without any as it was; the editor's shape of one block.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <numbers>
#include <string>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <openrts/assets/block_model.hpp>
#include <openrts/assets/container.hpp>
#include <openrts/assets/gltf_import.hpp>
#include <openrts/assets/model_loader.hpp>
#include <openrts/assets/texture.hpp>
#include <openrts/assets/world_scene.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/project/block_models.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/project/references.hpp>
#include <openrts/scene/block.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/prefab.hpp>
#include <openrts/scene/scene_file.hpp>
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

scene::Object& put(scene::Scene& scene, const scene::BlockShape& shape, const glm::dvec3& at, const std::uint32_t uid, const std::string& material = {},
                   scene::Object* parent = nullptr) {
    auto& object = scene.create("block " + std::to_string(uid), parent, uid + 100u);
    object.transform().position = at;
    auto& block = object.add<scene::Block>();
    static_cast<scene::BlockShape&>(block) = shape;
    if (!material.empty()) {
        scene::BlockLook look;
        look.material.path = material;
        scene::set_look(block, look);
    }
    object.add<assets::MstsObject>();
    auto& link = object.add<scene::MstsLink>();
    link.uid = uid;
    return object;
}
constexpr const char* brick = "Materials/brick.material.json5";
constexpr const char* glass = "Materials/glass.material.json5";
std::optional<std::string> materials(const std::string_view file) {
    if (file == brick) return "{ format: \"openrts-material/1\", base_color: \"../Textures/brick.png\", roughness: 0.9 }";
    if (file == glass) return "{ format: \"openrts-material/1\", base_color: null, base_color_factor: [0.2, 0.3, 0.4, 0.4], alpha_mode: \"blend\" }";
    return std::nullopt;
}
project::BlockModels merged(scene::Scene& s) { return project::merge_blocks(s, 0, 0, materials); }

double area(const assets::Model& m) {
    double sum = 0.0;
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
        const auto p = [&](const std::size_t k) {
            const auto& v = m.vertices[m.indices[k]].position;
            return glm::dvec3{v[0], v[1], v[2]};
        };
        sum += glm::length(glm::cross(p(i + 1) - p(i), p(i + 2) - p(i))) * 0.5;
    }
    return sum;
}

// The blocks as a file of their own: read back as any glTF model is.
void saved_as_model() {
    const auto cube = scene::box_block({2, 2, 2});
    auto wall = cube;
    scene::BlockLook look;
    look.material.path = brick;
    scene::set_look(wall, look);
    const project::StandingBlock blocks[] = {{&cube, glm::dmat4{1.0}}, {&wall, glm::translate(glm::dmat4{1.0}, glm::dvec3{2, 0, 0})}};
    const auto parts = project::joined_blocks(blocks, [](const std::string&) { return false; });
    std::size_t corners = 0;
    for (const auto& part : parts) corners += part.vertices.size();
    check(parts.size() == 2 && parts[0].material.empty() && parts[1].material == brick && corners == 40, "two parts, the faces between them left out: " + std::to_string(corners));
    check(assets::block_material_name(brick) == "Materials/brick" && assets::block_material_name("") == "plain", "their materials' names");
    const auto file = assets::block_model_glb(parts, "kiosk", {});
    const auto read = assets::import_gltf(file, "kiosk.glb", {});
    check(read.model.ok() && read.model.materials.size() == 2, "read as a glTF: " + read.model.error);
    if (!read.model.ok()) return;
    glm::dvec3 low{1e9}, high{-1e9};
    double out_of_it = 0.0;
    for (const auto& v : read.model.vertices)
        for (int k = 0; k < 3; ++k) {
            low[k] = (std::min)(low[k], static_cast<double>(v.position[k]));
            high[k] = (std::max)(high[k], static_cast<double>(v.position[k]));
        }
    check(glm::distance(low, {-1, 0, -1}) < 1e-4 && glm::distance(high, {3, 2, 1}) < 1e-4, "of the same place");
    // Its triangles turned as the blocks' (out along their normals).
    for (std::size_t i = 0; i + 2 < read.model.indices.size(); i += 3) {
        const auto& a = read.model.vertices[read.model.indices[i]];
        const auto& b = read.model.vertices[read.model.indices[i + 1]];
        const auto& c = read.model.vertices[read.model.indices[i + 2]];
        const auto p = [](const auto& v) { return glm::dvec3{v.position[0], v.position[1], v.position[2]}; };
        out_of_it += glm::dot(glm::normalize(glm::cross(p(b) - p(a), p(c) - p(a))), glm::dvec3{a.normal[0], a.normal[1], a.normal[2]}) > 0.99 ? 0.0 : 1.0;
    }
    check(out_of_it == 0.0, "turned out: " + std::to_string(out_of_it));
    check(assets::block_model_glb({}, "nothing", {}).empty(), "nothing of nothing");
}

void merging() {
    {
        // Two cubes side by side: the faces between them are not drawn.
        scene::Scene s;
        put(s, scene::box_block({2, 2, 2}), {10, 1, 10}, 1);
        put(s, scene::box_block({2, 2, 2}), {12, 1, 10}, 2, brick);
        const auto out = merged(s);
        check(out.blocks == 2 && out.faces == 12 && out.hidden == 2 && out.files.size() == 1, "two cubes, one model, two faces hidden: " + std::to_string(out.hidden));
        if (out.files.size() != 1) return;
        const auto& m = out.files[0].model;
        check(m.ok() && m.materials.size() == 2 && m.draws.size() == 2 && m.material_patches.size() == 2, "a draw a material");
        check(std::abs(area(m) - 40.0) < 1e-4, "what is seen of them: " + std::to_string(area(m)));
        check(m.material_patches.size() == 2 && !m.material_patches[0].base_color && m.material_patches[1].base_color
                  && m.material_patches[1].base_color->path == "../Textures/brick.png" && m.material_patches[1].base_color->from.empty(),
              "its texture from Blocks/");
        check(s.size() == 1 && s.roots()[0]->get<scene::Model>() && s.roots()[0]->get<scene::Model>()->file.path == "Blocks/0_0_0.s", "the blocks' objects gone, the model's there");
        const auto place = assets::placement_of(*s.roots()[0], 0, 0);
        check(place && assets::merged_blocks_uid(place->uid) && !place->structure && place->shape_file == "Blocks/0_0_0.s", "an ordinary model of the .w");
        // Where they stood.
        glm::dvec3 low{1e9}, high{-1e9};
        for (const auto& v : m.vertices)
            for (int k = 0; k < 3; ++k) {
                low[k] = (std::min)(low[k], v.position[k] + s.roots()[0]->transform().position[k]);
                high[k] = (std::max)(high[k], v.position[k] + s.roots()[0]->transform().position[k]);
            }
        check(glm::distance(low, glm::dvec3{9, 1, 9}) < 1e-4 && glm::distance(high, glm::dvec3{13, 3, 11}) < 1e-4, "where they stood");
    }
    {
        // A small one against a large one: its face hidden, the large one's
        // drawn whole; one inside another, not drawn at all.
        scene::Scene s;
        put(s, scene::box_block({4, 4, 4}), {0, 0, 0}, 1);
        put(s, scene::box_block({1, 1, 1}), {2.5, 1, 0}, 2);
        put(s, scene::box_block({1, 1, 1}), {0, 1, 0}, 3);
        const auto out = merged(s);
        check(out.hidden == 7, "a small one against a large one, one inside: " + std::to_string(out.hidden));
    }
    {
        // A large one's face under four small ones; under three it is drawn.
        for (const int n : {4, 3}) {
            scene::Scene s;
            put(s, scene::box_block({2, 1, 2}), {0, 0, 0}, 1);
            for (int i = 0; i < n; ++i) put(s, scene::box_block({1, 1, 1}), {i % 2 - 0.5, 1, i / 2 - 0.5}, 2u + static_cast<std::uint32_t>(i));
            const auto out = merged(s);
            // Each small one's bottom and its two sides at the others.
            check(out.hidden == (n == 4 ? 1u + 4u + 8u : 3u + 4u), std::to_string(n) + " on top: " + std::to_string(out.hidden));
        }
    }
    {
        // Glass hides nothing; its own face against a wall is hidden.
        scene::Scene s;
        put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1);
        put(s, scene::box_block({2, 2, 2}), {2, 0, 0}, 2, glass);
        const auto out = merged(s);
        check(out.hidden == 1, "glass beside a cube: " + std::to_string(out.hidden));
        check(out.files.size() == 1 && out.files[0].model.material_patches.size() == 2
                  && out.files[0].model.material_patches[1].alpha_mode == formats::AlphaMode::blend
                  && out.files[0].model.material_patches[1].base_color->path == "../Materials/glass.material.png",
              "a colour alone: its picture made beside the material");
    }
    {
        // Two in the same place: one is drawn.
        scene::Scene s;
        put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1, brick);
        put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 2);
        const auto out = merged(s);
        check(out.hidden == 6 && out.files.size() == 1 && out.files[0].model.materials.size() == 1, "the same place twice: the first one's");
    }
    {
        // Turned, of another scale, under a parent; far apart: two models.
        scene::Scene s;
        auto& parent = s.create("group", nullptr, 50);
        parent.transform().position = {100, 5, 100};
        parent.transform().rotation = glm::angleAxis(static_cast<float>(std::numbers::pi / 6.0), glm::vec3{0, 1, 0});
        parent.transform().scale = {2, 2, 2};
        put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1, {}, &parent);
        put(s, scene::box_block({2, 2, 2}), {2, 0, 0}, 2, {}, &parent);
        put(s, scene::cylinder_block({2, 2, 2}), {-400, 0, 0}, 3);
        put(s, scene::box_block({1, 1, 1}), {-400, 2, 0}, 4);
        const auto out = merged(s);
        // The cube on the cylinder: its bottom hidden, the cylinder's top not.
        check(out.files.size() == 2 && out.hidden == 3, "under a turned parent, far apart: " + std::to_string(out.files.size()) + " models, " + std::to_string(out.hidden) + " hidden");
        double total = 0.0;
        for (const auto& f : out.files) total += area(f.model);
        const double tower = 24.0 * 2.0 * 2.0 * std::sin(std::numbers::pi / 24.0) + 2.0 * 12.0 * std::sin(std::numbers::pi / 12.0);
        check(std::abs(total - (160.0 + tower + 5.0)) < 1e-3, "their areas: " + std::to_string(total));
        check(s.find(50) && s.find(50)->children().empty(), "the group stays");
    }
    {
        // A mirrored one's triangles still look outwards.
        scene::Scene s;
        put(s, scene::wedge_block({2, 2, 2}), {0, 0, 0}, 1).transform().scale = {-1, 1, 1};
        const auto out = merged(s);
        const auto& m = out.files.at(0).model;
        double volume = 0.0;
        for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const auto p = [&](const std::size_t k) {
                const auto& v = m.vertices[m.indices[k]].position;
                return glm::dvec3{v[0], v[1], v[2]};
            };
            volume += glm::dot(p(i), glm::cross(p(i + 1), p(i + 2))) / 6.0;
        }
        check(std::abs(volume - 4.0) < 1e-4, "a mirrored wedge is not inside out: " + std::to_string(volume));
    }
    {
        // Not placed: turned off; broken ones told. A lamp's object stays.
        scene::Scene s;
        put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1).active = false;
        auto open = scene::box_block({2, 2, 2});
        open.faces.pop_back();
        put(s, open, {5, 0, 0}, 2);
        put(s, scene::box_block({2, 2, 2}), {9, 0, 0}, 3).add<scene::Light>();
        const auto out = merged(s);
        check(out.blocks == 1 && out.empty.size() == 1 && out.empty[0] == "block 2", "one turned off, one with no end");
        const auto* lamp = s.find(103);
        check(lamp && lamp->get<scene::Light>() && lamp->get<assets::MstsObject>() && !lamp->get<scene::Block>() && s.size() == 2, "a block with a lamp: its lamp stays");
    }
}

void shapes() {
    const auto cube = scene::box_block({2, 3, 4});
    const auto one = assets::block_shape(cube), two = assets::block_shape(cube);
    check(one && one == two && one->block && one->hash != 0, "the same block, the same shape");
    if (!one) return;
    check(one->vertices.size() == 24 && one->indices.size() == 36 && one->parts.size() == 1 && one->materials.size() == 1 && one->materials[0].file.empty(), "a plain cube: one part");
    auto painted = cube;
    painted.faces[0].material.path = brick;
    const auto other = assets::block_shape(painted);
    check(other && other->hash != one->hash && other->parts.size() == 2, "a face of its own material: two parts");
    auto broken = cube;
    broken.faces.clear();
    check(!assets::block_shape(broken), "nothing of it: no shape");
    const auto& plain = *assets::plain_block_picture();
    check(plain.width == plain.height && plain.pixels.size() == std::size_t{plain.width} * plain.height * 4, "the plain picture");
}

void building(const fs::path& work) {
    std::string error;
    const auto p = *project::create_project(work / "p", "Blocks", "Blocks_route", error);
    const auto content = p.content();
    write(content / "Materials" / "brick.material.json5", *materials(brick));
    write(content / "Materials" / "glass.material.json5", *materials(glass));
    const auto tiles = p.scenes() / "tiles";
    const auto save = [&](const scene::Scene& s, const char* name) { write(tiles / name, scene::save_scene(s)); };
    scene::Scene s;
    put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1, brick);
    put(s, scene::box_block({2, 2, 2}), {2, 0, 0}, 2, glass);
    put(s, scene::box_block({2, 2, 2}), {900, 0, 0}, 3);
    save(s, "+000000+000000.scene.json5");
    const auto tile_name = assets::tile_scene_name(0, 0);
    if (tile_name != "+000000+000000.scene.json5") fs::rename(tiles / "+000000+000000.scene.json5", tiles / tile_name);
    // Another tile, without blocks.
    scene::Scene bare;
    auto& house = bare.create("house", nullptr, 9);
    house.add<scene::Model>().file.path = "Models/house.s";
    house.add<assets::MstsObject>();
    house.add<scene::MstsLink>().uid = 1;
    bare.find(9)->get<scene::MstsLink>()->tile_x = 1;
    const auto bare_name = assets::tile_scene_name(1, 0);
    write(tiles / bare_name, scene::save_scene(bare));

    const auto out = work / "game" / "ROUTES" / "Blocks_route";
    project::BuildOptions options{.output = out, .jobs = 2, .version = "test"};
    auto r = project::build_project(p, options);
    check(r.failed == 0, "built");
    for (const auto& state : r.sources)
        if (!state.message.empty()) std::cout << state.source.path << ": " << state.message << "\n";
    const auto files = [&] {
        std::vector<std::string> names;
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(out / "Blocks", ec)) names.push_back(e.path().filename().string());
        std::sort(names.begin(), names.end());
        return names;
    };
    check(files() == std::vector<std::string>{"0_0_0.s.orc", "0_0_1.s.orc", "openrts-plain.png.orc"}, "two models and the plain picture");
    check(fs::exists(out / "Materials" / "glass.material.png.orc"), "the glass's colour");
    // As the game loads them.
    // (The index is made anew after each build.)
    core::Vfs vfs;
    vfs.mount_directory(work / "game");
    vfs.build_index();
    const auto model_path = core::VirtualPath::parse("ROUTES/Blocks_route/Blocks/0_0_0.s");
    check(assets::exists(vfs, *model_path), "found as a .s");
    const auto loaded = assets::load_msts_shape(vfs, *model_path);
    check(loaded.model.ok() && loaded.model.draws.size() == 2 && loaded.from == assets::LoadedModel::From::built, "loaded as any model: " + loaded.model.error);
    // Nothing changed: nothing built.
    const auto scene_file = [&] {
        for (const auto& e : fs::recursive_directory_iterator(out))
            if (e.path().filename().string().starts_with(tile_name.substr(0, 10))) return e.path();
        return fs::path{};
    }();
    const auto bare_bytes = [&] {
        for (const auto& e : fs::recursive_directory_iterator(out))
            if (e.path().filename().string().starts_with(bare_name)) return read(e.path());
        return std::string{};
    };
    const auto bare_before = bare_bytes();
    check(!bare_before.empty(), "the tile without blocks is built");
    const auto first = read(scene_file);
    r = project::build_project(p, options);
    check(r.built == 0 && r.failed == 0, "nothing changed, nothing built: " + std::to_string(r.built));
    // A material changed: its scene's models again, a partial build of it too.
    write(content / "Materials" / "brick.material.json5", "{ format: \"openrts-material/1\", base_color: \"../Textures/brick.png\", roughness: 0.5 }");
    auto partial = options;
    partial.only = {{project::Root::content, "Materials/brick.material.json5"}};
    r = project::build_project(p, partial);
    vfs.build_index();
    const auto rebuilt = assets::load_msts_shape(vfs, *model_path);
    check(r.failed == 0 && rebuilt.model.ok() && !rebuilt.model.material_patches.empty() && rebuilt.model.material_patches[0].roughness == 0.5f, "a material changed: the models follow");
    r = project::build_project(p, options);
    check(r.built == 0, "and nothing is left for the whole build");
    // A material not there: told, plain.
    fs::rename(content / "Materials" / "glass.material.json5", content / "Materials" / "other.txt");
    r = project::build_project(p, options);
    check(r.failed == 0 && std::any_of(r.sources.begin(), r.sources.end(), [](const auto& e) { return e.message.find("glass.material.json5") != std::string::npos; }), "a material gone is told");
    fs::rename(content / "Materials" / "other.txt", content / "Materials" / "glass.material.json5");
    // The faces' materials are among what a scene names, and change with a move.
    const auto named = project::scene_references({project::Root::scenes, "tiles/" + tile_name}, s);
    check(std::count_if(named.references.begin(), named.references.end(), [](const auto& n) { return n.text == brick; }) == 6, "a face's material is a reference");
    const auto text = read(tiles / tile_name);
    const auto by_text = project::read_references({project::Root::scenes, "tiles/" + tile_name}, text);
    check(by_text.references.size() == named.references.size() && by_text.own, "by the file's text too");
    // Blocks taken away: their models go, then the picture.
    s.destroy(*s.find(103));
    write(tiles / tile_name, scene::save_scene(s));
    r = project::build_project(p, options);
    check(files() == std::vector<std::string>{"0_0_0.s.orc", "openrts-plain.png.orc"}, "a block taken away: its model too");
    s.destroy(*s.find(101));
    s.destroy(*s.find(102));
    write(tiles / tile_name, scene::save_scene(s));
    r = project::build_project(p, options);
    check(!fs::exists(out / "Blocks"), "none left: nothing in the route");
    check(bare_bytes() == bare_before, "the tile without blocks is as it was");
    // The same project twice gives the same bytes.
    put(s, scene::box_block({2, 2, 2}), {0, 0, 0}, 1, brick);
    put(s, scene::box_block({2, 2, 2}), {2, 0, 0}, 2, glass);
    put(s, scene::box_block({2, 2, 2}), {900, 0, 0}, 3);
    write(tiles / tile_name, scene::save_scene(s));
    write(content / "Materials" / "brick.material.json5", *materials(brick));
    r = project::build_project(p, options);
    check(read(scene_file) == first, "built again: the same bytes");

    // In a prefab: its copies' blocks.
    scene::Scene prefab;
    auto& root = prefab.create("arch", nullptr, 1);
    auto& part = put(prefab, scene::box_block({1, 1, 1}), {0, 0, 0}, 1, brick, &root);
    for (const auto& component : part.components())
        if (component->type_name() == "MstsLink") {
            part.remove(*component);
            break;
        }
    write(content / "Prefabs" / "arch.prefab.json5", scene::save_scene(prefab));
    scene::Scene copies;
    for (int i = 0; i < 2; ++i) {
        auto& copy = copies.create("arch", nullptr, static_cast<scene::ObjectId>(20 + i));
        copy.transform().position = {i * 1.0, 0, 0};
        copy.add<scene::Prefab>().file.path = "Prefabs/arch.prefab.json5";
    }
    write(tiles / tile_name, scene::save_scene(copies));
    r = project::build_project(p, options);
    for (const auto& state : r.sources)
        if (state.state == project::SourceState::State::failed) std::cout << state.source.path << ": " << state.message << "\n";
    vfs.build_index();
    const auto arch = assets::load_msts_shape(vfs, *model_path);
    check(r.failed == 0 && arch.model.ok() && std::abs(area(arch.model) - 10.0) < 1e-4, "two copies of a prefab with a block: one model, the faces between them hidden: " + std::to_string(area(arch.model)));
}

} // namespace

int main() {
    const auto work = tests::test_temp_folder("openrts-block-models");
    std::error_code ec;
    fs::remove_all(work, ec);
    merging();
    saved_as_model();
    shapes();
    building(work);
    fs::remove_all(work, ec);
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "block models: OK\n";
    return 0;
}
