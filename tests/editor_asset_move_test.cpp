// The editor's moves of files (docs/editor.md, "Moving assets"): the
// change shown first, done over the scenes and the ground it holds, saved
// and not, one step of the undo that returns every file byte for byte and
// every name in memory to the letter; refused when the files changed since
// it was shown.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>

#include <imgui.h>

#include <openrts/assets/route_content.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/editor/world.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/ui/text.hpp>

#include "asset_move.hpp"
#include "project_work.hpp"
#include "terrain_tools.hpp"
#include "track_tools.hpp"

#include "test_temp.hpp"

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

fs::path path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::string utf8(const fs::path& p) {
    const auto text = p.generic_u8string();
    return std::string(text.begin(), text.end());
}

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return std::move(text).str();
}

// The project's own files (Library is the build's).
std::map<std::string, std::string> picture_of(const fs::path& root) {
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        const auto name = utf8(entry.path().lexically_relative(root));
        if (!name.starts_with("Library") && entry.is_regular_file()) out[name] = read(entry.path());
    }
    return out;
}

void expect_same(const std::map<std::string, std::string>& was, const std::map<std::string, std::string>& now, const std::string& when) {
    for (const auto& [name, bytes] : was) {
        const auto it = now.find(name);
        check(it != now.end(), when + ": " + name + " is gone");
        if (it != now.end()) check(it->second == bytes, when + ": " + name + " is not as it was:\n" + it->second + "\nwas\n" + bytes);
    }
    for (const auto& [name, _] : now) check(was.contains(name), when + ": " + name + " is new");
}

struct Editor {
    ProjectWork work;
    World world;
    TerrainTools terrain;
    TrackTools track;
    AssetLinks links;
    AssetMoves moves;
    std::shared_ptr<const core::Vfs> vfs;

    void frame() {
        work.update();
        links.update({.work = &work, .world = &world, .ground = &terrain.tiles(), .vfs = vfs});
        moves.update({.work = &work, .world = &world, .terrain = &terrain, .track = &track, .links = &links, .vfs = vfs});
    }
    void settle() {
        for (int i = 0; i < 4000 && work.building(); ++i) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        frame();
        check(!work.building(), "the build ends");
    }
    AssetMoves::Preview plan(const AssetMoves::Request& request) {
        std::optional<AssetMoves::Preview> out;
        moves.plan(request, [&](AssetMoves::Preview p) { out = std::move(p); });
        for (int i = 0; i < 4000 && !out; ++i) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(out.has_value(), "worked out");
        return out ? std::move(*out) : AssetMoves::Preview{};
    }
    // A build, then what it found moved outside the editor.
    void build() {
        work.build();
        settle();
        for (int i = 0; i < 400; ++i) { // the references are read by a worker
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (!links.links() || i < 40) continue;
            break;
        }
    }
    std::string model(const ObjectKey& key) {
        const auto* object = world.find(key);
        const auto* m = object ? object->get<scene::Model>() : nullptr;
        return m ? m->file.path : "(none)";
    }
};

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::english);
    const auto work = tests::test_temp_folder("openrts-editor-asset-move");
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work / "inst");
    std::string error;
    const auto made = project::create_project(work / path("Проект"), "Moves", "Moves_test", error);
    check(made.has_value(), "a project is made: " + error);
    if (!made) return 1;
    write(made->content() / "Moves_test.trk", "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Moves_test ) )\n");
    write(made->content() / "SHAPES" / path("Дом.s.material.json5"), "{ format: \"openrts-shape-material/1\", primitives: [ { match: { image: \"x.ace\" }, normal: '../TEXTURES/n.png' } ] }\n");
    write(made->content() / "TEXTURES" / "n.png", "a picture");
    write(made->content() / "SHAPES" / path("Дом.s"), "a shape that does not read");
    write(made->content() / "TERRTEX" / "grass.material.json5", "{ format: \"openrts-material/1\" }\n");
    const auto out = work / "inst" / "ROUTES_OPENRTS" / "Moves_test";
    check(project::build_project(*made, {.output = out, .jobs = 2, .version = "test"}).error.empty(), "the project builds");
    auto vfs = std::make_shared<core::Vfs>();
    vfs->mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Moves_test")});
    vfs->build_index();
    std::shared_ptr<assets::RouteContent> content = assets::RouteContent::open(*vfs, *core::VirtualPath::parse("ROUTES/Moves_test"));
    check(content != nullptr, "the built route opens");

    ImGui::CreateContext();
    {
        Editor e;
        e.vfs = vfs;
        e.work.set_installation(work / "inst");
        e.work.auto_build = false;
        check(e.work.open(made->root, error), "the project opens: " + error);
        check(e.world.attach(*made, content, error), "the world attaches: " + error);

        // Two saved tiles; one of them changed since, with a new object.
        const auto a = e.world.create_model("ДОМ.s", {.tile_x = 0, .tile_z = 0, .position = {10.0, 0.0, 20.0}}, "A", error);
        const auto b = e.world.create_model("SHAPES\\Дом.s", {.tile_x = 1, .tile_z = 0, .position = {10.0, 0.0, 20.0}}, "B", error);
        check(a && b, "models placed: " + error);
        if (!a || !b) return 1;
        check(e.world.save(error) && e.world.unsaved().empty(), "saved: " + error);
        const auto c = e.world.create_model("Дом.s", {.tile_x = 1, .tile_z = 0, .position = {30.0, 0.0, 20.0}}, "C, not saved", error);
        check(c && e.world.unsaved().size() == 1, "one scene is not saved");
        if (!c) return 1;
        // The ground: a tile as its file has it, one changed.
        for (const int x : {0, 1}) {
            auto tile = std::make_shared<assets::TerrainTile>();
            tile->tile_x = x;
            tile->layers.push_back({.material = "TERRTEX/grass.material.json5"});
            e.terrain.tiles().put(std::move(tile));
        }
        e.terrain.tiles().mark_changed(0, 0, false);
        e.terrain.brush().layer.material = "TERRTEX/grass.material.json5";
        const auto steps = e.world.undo().size();
        const auto was = picture_of(made->root);

        // Shown first, nothing written.
        const AssetMoves::Request request{.moves = {{"SHAPES/Дом.s", "SHAPES/Старые/Дом 2.s"}}};
        auto preview = e.plan(request);
        check(preview.plan.ok() && preview.plan.changes.size() == 3 && preview.plan.files.size() == 2,
              "two scenes and the material are rewritten: " + preview.plan.error + std::to_string(preview.plan.changes.size()));
        check(preview.unsaved.size() == 1 && preview.unsaved[0].second == 2, "the scene not saved: two references of it in memory");
        expect_same(was, picture_of(made->root), "shown");

        // A file changed since it was shown: not done, the new change given.
        write(made->content() / "New.trackpiece.json5", "{ format: \"openrts.trackpiece\", version: 1, piece: { name: \"x\", model: \"Дом.s\" } }");
        std::optional<project::MovePlan> now;
        check(!e.moves.apply(request, preview.plan, error, &now) && now && now->changes.size() == 4, "changed since: shown again: " + error);
        fs::remove(made->content() / "New.trackpiece.json5");
        expect_same(was, picture_of(made->root), "changed since");

        // Done: the files, the memory, one step.
        check(e.moves.apply(request, preview.plan, error), "done: " + error);
        check(e.model(*a) == "Старые/Дом 2.s" && e.model(*b) == "SHAPES\\Старые\\Дом 2.s" && e.model(*c) == "Старые/Дом 2.s",
              "the names in memory: " + e.model(*a) + " " + e.model(*b) + " " + e.model(*c));
        check(e.world.unsaved().size() == 1, "the saved scene stays saved, the other not: " + std::to_string(e.world.unsaved().size()));
        check(e.world.undo().size() == steps + 1, "one step");
        const auto scene_text = [&](const ObjectKey& key) { return read(e.world.file_of(key.scene)); };
        check(scene_text(*b).find("C, not saved") == std::string::npos && scene_text(*b).find("Старые\\\\Дом 2.s") != std::string::npos,
              "the file of the scene not saved has its reference alone changed: " + scene_text(*b));
        e.settle();
        const auto moved = picture_of(made->root);
        // The shape itself does not read; its material is built.
        check(fs::exists(out / "SHAPES" / path("Старые/Дом 2.s.material.json5")) && !fs::exists(out / "SHAPES" / path("Дом.s.material.json5")), "built under its new name");

        // Undone: byte for byte, and in memory as it was written.
        check(e.world.undo().undo(), "undone");
        expect_same(was, picture_of(made->root), "undone");
        check(e.model(*a) == "ДОМ.s" && e.model(*b) == "SHAPES\\Дом.s" && e.model(*c) == "Дом.s", "the names back to the letter: " + e.model(*a) + " " + e.model(*b));
        check(e.world.unsaved().size() == 1, "saved and not, as before");
        e.settle();
        check(e.world.undo().redo(), "done again");
        expect_same(moved, picture_of(made->root), "done again");
        e.settle();
        // Saved after it: the scene not saved has the new names on the disk; then undone all the same.
        check(e.world.save(error), "saved: " + error);
        check(scene_text(*c).find("ДОМ") == std::string::npos && scene_text(*c).find("C, not saved") != std::string::npos, "saved with the new names");
        check(e.world.undo().undo(), "undone after a save");
        check(e.model(*c) == "Дом.s" && scene_text(*c).find("Старые") == std::string::npos && scene_text(*c).find("C, not saved") != std::string::npos,
              "the names go back in what was saved since: " + scene_text(*c));
        check(read(made->content() / "SHAPES" / path("Дом.s.material.json5")) == was.at("Content/SHAPES/Дом.s.material.json5"), "the material byte for byte");
        e.settle();

        // A material of the ground: the tiles in memory and the brush.
        const AssetMoves::Request ground{.moves = {{"TERRTEX/grass.material.json5", "TERRTEX/Трава/grass.material.json5"}}};
        preview = e.plan(ground);
        check(preview.unsaved.size() == 1, "the changed tile alone is not saved");
        check(e.moves.apply(ground, preview.plan, error), "done: " + error);
        const auto layer = [&](const int x) { return e.terrain.tiles().loaded(x, 0)->layers[0].material; };
        check(layer(0) == "TERRTEX/Трава/grass.material.json5" && layer(1) == layer(0) && e.terrain.brush().layer.material == layer(0), "the tiles and the brush: " + layer(0));
        check(e.terrain.unsaved() == 1, "the tile saved stays so");
        e.settle();
#ifdef _WIN32
        // A file held by another program: the step stays, nothing half done.
        {
            const auto before = picture_of(made->root);
            const auto count = e.world.undo().size();
            std::ifstream held(made->content() / "TERRTEX" / path("Трава/grass.material.json5"), std::ios::binary);
            check(!e.world.undo().undo() && e.world.undo().size() == count, "it cannot be undone now: the step stays");
            check(layer(0) == "TERRTEX/Трава/grass.material.json5", "the memory too");
            held.close();
            expect_same(before, picture_of(made->root), "not undone");
        }
#endif
        check(e.world.undo().undo() && layer(0) == "TERRTEX/grass.material.json5" && e.terrain.brush().layer.material == layer(0), "undone: " + layer(0));
        e.settle();

        // Moved in Explorer: offered after a build, nothing written by itself.
        const auto shapes = made->content() / "SHAPES";
        e.build();
        check(e.moves.offers().empty(), "nothing moved outside so far");
        fs::create_directories(shapes / path("Руками"));
        fs::rename(shapes / path("Дом.s"), shapes / path("Руками/Дом 3.s"));
        const auto by_hand = picture_of(made->root);
        e.build();
        const auto offered = [&] {
            std::string text;
            for (const auto& o : e.moves.offers()) {
                text += o.from + " >";
                for (const auto& to : o.to) text += " " + to;
                text += " [" + std::to_string(o.chosen) + "]\n";
            }
            return text;
        };
        check(offered() == "SHAPES/Дом.s > SHAPES/Руками/Дом 3.s [0]\n", "offered: " + offered());
        expect_same(by_hand, picture_of(made->root), "offered, not agreed to");
        check(e.model(*a) == "ДОМ.s", "the memory too: " + e.model(*a));
        // Two the same: nobody chooses for the person.
        fs::copy_file(shapes / path("Руками/Дом 3.s"), shapes / path("Руками/Ещё.s"));
        e.build();
        check(offered() == "SHAPES/Дом.s > SHAPES/Руками/Дом 3.s SHAPES/Руками/Ещё.s [-1]\n", "two the same: " + offered());
        const auto two = picture_of(made->root);
        // Agreed to: the references alone, one step; undone byte for byte.
        const AssetMoves::Request fix{.moves = {{"SHAPES/Дом.s", "SHAPES/Руками/Ещё.s"}}, .files_there = true};
        preview = e.plan(fix);
        const auto before_fix = e.world.undo().size();
        check(preview.plan.ok() && e.moves.apply(fix, preview.plan, error), "agreed to: " + preview.plan.error + error);
        check(e.model(*a) == "Руками/Ещё.s" && e.model(*b) == "SHAPES\\Руками\\Ещё.s", "they lead there: " + e.model(*a) + " " + e.model(*b));
        check(fs::exists(shapes / path("Руками/Дом 3.s")) && fs::exists(shapes / path("Руками/Ещё.s")) && !fs::exists(shapes / path("Дом.s")), "the files stay where they were put");
        check(e.world.undo().size() == before_fix + 1, "one step");
        e.settle();
        e.build();
        check(e.moves.offers().empty(), "no reference leads nowhere: no offer: " + offered());
        check(e.world.undo().undo(), "undone");
        expect_same(two, picture_of(made->root), "the fix undone");
        check(e.model(*a) == "ДОМ.s", "the memory as it was: " + e.model(*a));
        e.settle();
        e.build();
        check(e.moves.offers().size() == 1, "offered again");
        // Not wanted: not said again.
        check(e.work.forget_moved({"SHAPES/Дом.s"}), "forgotten");
        e.build();
        check(e.moves.offers().empty(), "not offered again: " + offered());

        // Not while an edit is open.
        e.world.touch(*a);
        check(!e.moves.apply(ground, preview.plan, error) && !error.empty(), "not during an edit");
        e.world.cancel();
        e.work.close();
    }
    ImGui::DestroyContext();
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "editor asset move: ok\n";
    return failures == 0 ? 0 : 1;
}
