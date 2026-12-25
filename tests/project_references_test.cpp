// Which of a project's files use which (docs/editor.md, "Asset
// references"): the references in every kind of file, where each leads,
// both ways round, names with blanks, Cyrillic letters, another case and
// the other slash; the names rewritten in a file with every other byte kept.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>

#include <openrts/assets/scatter.hpp>
#include <openrts/assets/terrain_tile.hpp>
#include <openrts/assets/world_scene.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/project/project.hpp>
#include <openrts/project/references.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/scene_file.hpp>
#include <openrts/track/components.hpp>
#include <openrts/track/piece.hpp>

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

fs::path path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

// A text shape with these images (nothing to draw: only its names are read).
std::string shape(const std::vector<std::string>& images) {
    std::string list;
    for (const auto& i : images) list += " image ( \"" + i + "\" )";
    return formats::utf16_file_bytes("SIMISA@@@@@@@@@@JINX0s1t______\n\nshape (\n\tshape_header ( 00000000 00000000 )\n\tvolumes ( 0 )\n\tshader_names ( 1 named_shader ( TexDiff ) )\n"
           "\ttexture_filter_names ( 1 named_filter_mode ( MipLinear ) )\n\tpoints ( 0 )\n\tuv_points ( 0 )\n\tnormals ( 0 )\n\tsort_vectors ( 0 )\n"
           "\tcolours ( 0 )\n\tmatrices ( 0 )\n\timages ( " + std::to_string(images.size()) + list + " )\n\ttextures ( 0 )\n)\n");
}

std::string glb(std::string json) {
    while (json.size() % 4 != 0) json += ' ';
    const auto u32 = [](const std::size_t v) {
        std::string s;
        for (int i = 0; i < 4; ++i) s += static_cast<char>((v >> (8 * i)) & 0xFF);
        return s;
    };
    const std::string bin = u32(4) + std::string("BIN\0", 4) + std::string("\1\2\3\4", 4);
    return "glTF" + u32(2) + u32(12 + 8 + json.size() + bin.size()) + u32(json.size()) + "JSON" + json + bin;
}

// Every kind of file, in one project.
project::Project make_project(const fs::path& root) {
    std::string error;
    auto made = project::create_project(root, "Ссылки", "Links", error);
    check(made.has_value(), "the project: " + error);
    auto p = *made;
    const auto c = p.content();
    write(c / "SHAPES" / path("Дом 1.s"), shape({"wall OF the house.ace", "roof.ace"}));
    write(c / "SHAPES" / path("Дом 1.sd"), "SIMISA@@@@@@@@@@JINX0t1t______\nshape ( \"Дом 1.s\" ESD_Detail_Level ( 0 ) )\n");
    write(c / "SHAPES" / path("Дом 1.s.openrts"),
          "OpenRTSShapeOverride (\n  Display ( \"screen\" Image ( \"roof.ace\" ) Document ( \"ui/main page.rml\" ) Script ( ui/main.luau )\n"
          "    Font ( \"ui/my font.ttf\" ) Rate ( 30 ) )\n)\n");
    write(c / "SHAPES" / "ui" / "main page.rml",
          "<rml><head><link type=\"text/rcss\" href=\"main.rcss\"/></head><body>It's <img src=\"pics/a&amp;b.png\"/></body></rml>\n");
    write(c / "SHAPES" / "ui" / "main.rcss", "body { decorator: image( pics/a&b.png ); }\n@font-face { src: \"my font.ttf\"; }\n");
    write(c / "SHAPES" / "ui" / "main.luau", "local picture = 'pics/a&b.png'\n");
    write(c / "SHAPES" / "ui" / "my font.ttf", "font");
    write(c / "SHAPES" / "ui" / "pics" / "a&b.png", "png");
    write(c / "SHAPES" / path("Дом 1.s.material.json5"),
          "{ format: \"openrts-shape-material/1\", primitives: [\n  { match: { image: \"roof.ace\" }, orm: { texture: \"..\\\\TEXTURES\\\\roof_orm.png\", uv: 1 } },\n] }\n");
    write(c / "TEXTURES" / "Wall of the house.ace", "ace1");
    write(c / "TEXTURES" / "SNOW" / "Wall of the house.ace", "ace1 in the snow");
    write(c / "TEXTURES" / "Wall of the house.material.json5",
          "// мой материал\n{ format: \"openrts-material/1\", normal: 'Стена дома_n.png', height: \"no such.png\" }\n");
    write(c / "TEXTURES" / path("Стена дома_n.png"), "png normal");
    write(c / "TEXTURES" / "roof.ace", "ace2");
    write(c / "TEXTURES" / "roof_orm.png", "png orm");
    write(c / "TEXTURES" / "tree.ace", "ace3");
    write(c / "TEXTURES" / "digits.ace", "ace4");
    write(c / "Models" / "bench" / "bench.gltf",
          "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":4,\"uri\":\"bench.bin\"}],\"images\":["
          "{\"uri\":\"../%D0%94%D0%B5%D1%80%D0%B5%D0%B2%D0%BE%20%D1%81%D0%B2%D0%B5%D1%82%D0%BB%D0%BE%D0%B5.png\"},{\"uri\":\"data:image/png;base64,AAAA\"}]}");
    write(c / "Models" / "bench" / "bench.bin", "bin!");
    write(c / "Models" / path("Дерево светлое.png"), "png wood");
    write(c / "Models" / "lamp.glb", glb("{\"asset\":{\"version\":\"2.0\"},\"images\":[{\"uri\":\"bench/lamp.png\"}]}"));
    write(c / "Models" / "bench" / "lamp.png", "png lamp");
    write(c / "TERRTEX" / "grass.material.json5", "{ format: \"openrts-material/1\", base_color: \"grass.ace\" }");
    write(c / "TERRTEX" / "grass.ace", "ace5");
    write(c / "TERRTEX" / "micro.ace", "ace6");
    write(c / "ENVFILES" / "sun.env", "SIMISA@@@@@@@@@@JINX0e1t______\nworld ( world_sky ( world_sky_layer ( Fractal ( sky.ace ) ) ) )\n");
    write(c / "ENVFILES" / "TEXTURES" / "sky.ace", "ace7");
    write(c / "Track" / "Straight.trackpiece.json5", "{ format: \"openrts.trackpiece\", version: 1, piece: { name: \"x\", model: \"Models/bench/bench.gltf\" } }");
    write(c / "Links.trk", formats::utf16_file_bytes("SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile (\n\tRouteID ( Links )\n\tGraphic ( Обложка.ace )\n"
                                                     "\tEnvironment ( SummerClear ( sun.env ) )\n)\n"));
    write(c / path("Обложка.ace"), "ace8");
    write(c / "WORLD" / "w-006085+014945.w",
          formats::utf16_file_bytes("SIMISA@@@@@@@@@@JINX0w0t______\nTr_Worldfile (\n\tStatic (\n\t\tUiD ( 17 )\n\t\tFileName ( \"дом 1.S\" )\n\t)\n"
                                    "\tForest (\n\t\tUiD ( 18 )\n\t\tTreeTexture ( TREE.ACE )\n\t)\n)\n"));
    write(c / "ssource.dat", "SIMISA@@@@@@@@@@JINX0s0t______\nTr_ServicePoint ( \"horn.sms\" )\n");
    write(c / "SOUND" / "horn.sms", "Tr_SMS ( FileName ( 1 \"Гудок.wav\" ) )\n");
    write(c / "SOUND" / path("Гудок.wav"), "wav");

    scene::Scene s;
    s.create("Дом у пути").add<scene::Model>().file.path = "дом 1.s"; // another case
    auto& bench = s.create("bench");
    bench.add<scene::Model>().file.path = "models\\BENCH\\bench.gltf"; // the other slash
    s.create("a GLOBAL one").add<scene::Model>().file.path = "pole.s";
    s.create("gone").add<scene::Model>().file.path = "nothing.s";
    s.create("wood").add<assets::Forest>().tree_texture = "tree.ace";
    s.create("post").add<assets::MstsSpeedPost>().digit_texture = "digits.ace";
    auto& kept = s.create("kept").add<assets::MstsObject>();
    kept.other = {"FileName ( \"roof.ace\" )"};
    s.create("piece").add<track::TrackPiece>().piece.path = "Track/Straight.trackpiece.json5";
    write(p.scenes() / "tiles" / "one.scene.json5", scene::save_scene(s));
    write(p.terrain() / "0_0.terrain.json5",
          "{ format: \"openrts.terrain\", layers: [ { material: \"TERRTEX/grass.material.json5\", tiling: 4 } ],\n"
          "  patches: { per_side: 1, shaders: [ { name: \"x\", textures: [\"grass.ace\", \"micro.ace\"] } ], list: [] } }\n");
    p.new_ground.material = "TERRTEX/grass.material.json5";
    check(project::save_project(p, error), "saved: " + error);
    return p;
}

std::vector<std::string> users(const project::References& all, const std::string& file) {
    std::vector<std::string> out;
    for (const auto& use : all.used_by(file)) out.push_back(project::shown_name(use.file->file));
    std::sort(out.begin(), out.end());
    return out;
}

std::string list(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& n : names) out += (out.empty() ? "" : " | ") + n;
    return out;
}

void expect_users(const project::References& all, const std::string& file, std::vector<std::string> wanted) {
    std::sort(wanted.begin(), wanted.end());
    const auto got = users(all, file);
    check(got == wanted, file + " is used by " + list(wanted) + ", got " + list(got));
}

void kinds_checks(const project::Project& p) {
    project::ScanOptions options;
    options.in_game = [](const core::VirtualPath& at) { return at.key() == "global/shapes/pole.s"; };
    const auto all = project::References::scan(p, options);
    check(all != nullptr, "scanned");
    if (!all) return;
    for (const auto* f : all->files())
        check(f->error.empty(), project::shown_name(f->file) + ": " + f->error);

    const std::string scene = "Scenes/tiles/one.scene.json5", tile = "Terrain/0_0.terrain.json5";
    const auto scene_file = project::source_named(scene);
    expect_users(*all, "SHAPES/Дом 1.s", {scene, "WORLD/w-006085+014945.w"});
    expect_users(*all, "shapes/ДОМ 1.S", {scene, "WORLD/w-006085+014945.w"});
    expect_users(*all, "Models/bench/bench.gltf", {scene, "Track/Straight.trackpiece.json5"});
    expect_users(*all, "Models/bench/bench.bin", {"Models/bench/bench.gltf"});
    expect_users(*all, "Models/Дерево светлое.png", {"Models/bench/bench.gltf"});
    expect_users(*all, "Models/bench/lamp.png", {"Models/lamp.glb"});
    expect_users(*all, "TEXTURES/Wall of the house.ace", {"SHAPES/Дом 1.s"});
    expect_users(*all, "TEXTURES/roof.ace", {"SHAPES/Дом 1.s", "SHAPES/Дом 1.s.material.json5", scene});
    expect_users(*all, "TEXTURES/roof_orm.png", {"SHAPES/Дом 1.s.material.json5"});
    expect_users(*all, "TEXTURES/Стена дома_n.png", {"TEXTURES/Wall of the house.material.json5"});
    expect_users(*all, "TEXTURES/tree.ace", {scene, "WORLD/w-006085+014945.w"});
    expect_users(*all, "TEXTURES/digits.ace", {scene});
    expect_users(*all, "Track/Straight.trackpiece.json5", {scene});
    expect_users(*all, "TERRTEX/grass.material.json5", {tile, "project.json5"});
    expect_users(*all, "TERRTEX/grass.ace", {"TERRTEX/grass.material.json5", tile});
    expect_users(*all, "TERRTEX/micro.ace", {tile});
    expect_users(*all, "ENVFILES/sun.env", {"Links.trk"});
    expect_users(*all, "ENVFILES/TEXTURES/sky.ace", {"ENVFILES/sun.env"});
    expect_users(*all, "Обложка.ace", {"Links.trk"});
    expect_users(*all, "SOUND/horn.sms", {"ssource.dat"});
    expect_users(*all, "SOUND/Гудок.wav", {"SOUND/horn.sms"});
    expect_users(*all, "SHAPES/ui/main page.rml", {"SHAPES/Дом 1.s.openrts"});
    expect_users(*all, "SHAPES/ui/main.luau", {"SHAPES/Дом 1.s.openrts"});
    expect_users(*all, "SHAPES/ui/my font.ttf", {"SHAPES/Дом 1.s.openrts", "SHAPES/ui/main.rcss"});
    expect_users(*all, "SHAPES/ui/main.rcss", {"SHAPES/ui/main page.rml"});
    expect_users(*all, "SHAPES/ui/pics/a&b.png", {"SHAPES/ui/main page.rml", "SHAPES/ui/main.rcss", "SHAPES/ui/main.luau"});

    // Where in the file, and which object.
    bool object = false, uid = false;
    for (const auto& use : all->used_by("SHAPES/Дом 1.s")) {
        if (use.file->file == scene_file) object = use.file->own && use.reference->object_name == "Дом у пути" && use.reference->object != 0 && use.reference->what == "Model";
        else uid = !use.file->own && use.reference->object == 17 && use.reference->line == 5;
    }
    check(object, "a scene's use names its object");
    check(uid, "a .w's use: its UiD and line, read only");

    // What a file needs: Content's, the game's, not found.
    std::map<std::string, project::Found> found;
    for (const auto& need : all->needs(scene_file)) found[need.reference->text] = *need.found;
    check(found["pole.s"] == project::Found{project::Found::Where::game, "GLOBAL/SHAPES/pole.s"}, "the installation's shape: " + found["pole.s"].path);
    check(found["nothing.s"].where == project::Found::Where::missing, "a shape that is not there");
    check(found["дом 1.s"] == project::Found{project::Found::Where::content, "SHAPES/Дом 1.s"}, "found in any case, its own spelling: " + found["дом 1.s"].path);
    check(all->missing() == 2, "references that lead nowhere: " + std::to_string(all->missing()));
    check(all->needs({project::Root::content, "TEXTURES/roof.ace"}).empty(), "a picture needs nothing");

    check(all->used_by("global/shapes/POLE.s", true).size() == 1 && all->used_by("GLOBAL/SHAPES/pole.s").empty(), "the installation's file: who uses it");
    check(all->named("BENCH.gltf") == std::vector<project::Found>{{project::Found::Where::content, "Models/bench/bench.gltf"}}
              && all->named("pole.s") == std::vector<project::Found>{{project::Found::Where::game, "GLOBAL/SHAPES/pole.s"}},
          "files by their name alone");

    // What goes by its name.
    const auto& content = all->content();
    check(content.belongings("SHAPES/Дом 1.s") == std::vector<std::string>{"SHAPES/Дом 1.sd", "SHAPES/Дом 1.s.openrts", "SHAPES/Дом 1.s.material.json5"},
          "a shape's belongings: " + list(content.belongings("SHAPES/Дом 1.s")));
    check(content.belongings("TEXTURES/Wall of the house.ace") == std::vector<std::string>{"TEXTURES/Wall of the house.material.json5", "TEXTURES/SNOW/Wall of the house.ace"},
          "an image's belongings: " + list(content.belongings("TEXTURES/Wall of the house.ace")));
    check(content.owners("TEXTURES/SNOW/Wall of the house.ace") == std::vector<std::string>{"TEXTURES/Wall of the house.ace"}
              && content.owners("TEXTURES/Wall of the house.material.json5") == std::vector<std::string>{"TEXTURES/Wall of the house.ace"}
              && content.owners("SHAPES/Дом 1.sd") == std::vector<std::string>{"SHAPES/Дом 1.s"},
          "and whose they are");

    // Read again: only what changed; a scene held in memory instead of its file.
    write(p.content() / "TEXTURES" / "Wall of the house.material.json5", "{ format: \"openrts-material/1\" }");
    scene::Scene unsaved;
    unsaved.create("новый").add<scene::Model>().file.path = "Models/lamp.glb";
    options.unsaved.push_back(project::scene_references(scene_file, unsaved));
    const auto again = project::References::scan(p, options, all.get());
    check(again && again->used_by("TEXTURES/Стена дома_n.png").empty(), "a changed file read again");
    const project::Source house{project::Root::content, "SHAPES/Дом 1.s"};
    check(again && again->file(house) == all->file(house), "the others taken from before");
    if (again) {
        expect_users(*again, "Models/lamp.glb", {scene});
        expect_users(*again, "SHAPES/Дом 1.s", {"WORLD/w-006085+014945.w"});
    }
    options.unsaved.clear();
    const auto after = project::References::scan(p, options, again.get());
    if (after) expect_users(*after, "SHAPES/Дом 1.s", {scene, "WORLD/w-006085+014945.w"});
}

// Every text a component has, at any depth: "environments[].file".
void each_text_field(const reflect::TypeInfo& type, const std::string& before, const std::function<void(const std::string& field, bool asset)>& take) {
    for (const auto& member : type.members) {
        const auto one = [&](const reflect::ValueType& value, const std::string& name) {
            if (value.kind == reflect::Kind::text || value.kind == reflect::Kind::asset) take(name, value.kind == reflect::Kind::asset);
            else if (value.structure) each_text_field(*value.structure, name + ".", take);
        };
        if (member.type.kind == reflect::Kind::list && member.type.element) one(*member.type.element, before + member.name + "[]");
        else one(member.type, before + member.name);
    }
}

// The components' texts that name no file of the project a move follows. A
// text not here, and not in naming_fields() or kept_blocks(), fails the test:
// a new field belongs to one of the three.
const std::set<std::string> not_files{
    "EditorState.note",
    "ModelLamp.name", // ORTSName, a word
    "ModelLamp.flags",
    "Route.file", // of the .trk the build writes
    "Route.route_id",
    "Route.name",
    "Route.environments[].condition", // the season and the weather
    "Route.mounted_routes[]",         // other routes, by their folders in ROUTES
    "TrackFormula.curvature",         // formulas
    "TrackFormula.cant",
    "TrackFormula.grade",
    "TrackFormula.preset",
    "TrackItemsOwned.kinds[]",
    "TrackPlatform.name",
    "TrackPlatform.station",
    "TrackSiding.name",
    "TrackSignal.heads[].type", // of the route's sigcfg
    "TrackTrainPath.end_name",
    "TrackTrainPath.file", // the .pat the build writes
    "TrackTrainPath.start_name",
};

// The list a scene is read and rewritten by has every field that names a file.
void registry_checks() {
    std::set<std::string> known, there;
    for (const auto& f : project::naming_fields()) known.insert(std::string(f.component) + "." + std::string(f.field));
    for (const auto& b : project::kept_blocks()) known.insert(std::string(b.component) + "." + std::string(b.field) + "[]");
    for (const auto* type : assets::world_registry().types())
        each_text_field(*type, {}, [&](const std::string& field, const bool asset) {
            const auto name = std::string(type->name) + "." + field;
            there.insert(name);
            if (known.contains(name)) return;
            check(!asset, name + ": an asset's path that naming_fields() has not");
            check(asset || not_files.contains(name), name + ": a text of a component. Does it name a file? Then it goes to naming_fields() in references.cpp, else to not_files here");
        });
    for (const auto& name : known) check(there.contains(name), name + ": in the list, but no component has it");
    for (const auto& name : not_files) check(there.contains(name) && !known.contains(name), name + ": not a component's text any more, or in both lists");
}

// The texts of a naming field in a component in memory, a list's made two long.
void put_text(const reflect::TypeInfo& type, void* in, const std::string& field, const std::string& text) {
    const auto dot = field.find('.');
    auto name = field.substr(0, dot);
    const bool list = name.ends_with("[]");
    if (list) name.resize(name.size() - 2);
    const auto* member = type.find(name);
    check(member && member->address, field + ": a field");
    if (!member || !member->address) return;
    const auto one = [&](const reflect::ValueType& value, void* at) {
        if (dot != std::string::npos) put_text(*value.structure, at, field.substr(dot + 1), text);
        else if (value.kind == reflect::Kind::asset) static_cast<reflect::AssetPath*>(at)->path = text;
        else *static_cast<std::string*>(at) = text;
    };
    void* at = member->address(in);
    if (!list) return one(member->type, at);
    member->type.resize(at, 2);
    for (std::size_t i = 0; i < 2; ++i) one(*member->type.element, member->type.item(at, i));
}

// Every such field: read, rewritten in the file and in memory, and the two
// say the same after it, the names back too.
void naming_checks() {
    check(!project::naming_fields().empty(), "there are some");
    for (const auto& field : project::naming_fields()) {
        const auto what = std::string(field.component) + "." + std::string(field.field);
        scene::Scene s;
        s.create("before");
        auto& component = s.create("x").add(assets::world_registry().make(field.component));
        put_text(component.type(), component.data(), std::string(field.field), "old name.x");
        const project::Source file{project::Root::scenes, "x.scene.json5"};
        const auto text = scene::save_scene(s);
        const auto on_disk = project::read_references(file, text), held = project::scene_references(file, s);
        const auto count = std::string(field.field).find("[]") == std::string::npos ? std::size_t{1} : std::size_t{2};
        check(on_disk.references.size() == count && held.references.size() == count, what + ": read on the disk and in memory");
        if (on_disk.references.size() != count || held.references.size() != count) continue;
        for (std::size_t i = 0; i < count; ++i) {
            const auto &a = on_disk.references[i], &b = held.references[i];
            check(a.look == field.look && a.look == b.look && a.what == b.what && a.nth == b.nth && a.nth == i && a.object == b.object && a.text == "old name.x" && b.text == a.text,
                  what + ": the same reference");
        }
        std::string error;
        const auto rewritten = project::rewrite_references(file, text, std::vector<std::optional<std::string>>(count, "Новая папка/new.x"), error);
        check(rewritten && *rewritten != text, what + ": rewritten on the disk: " + error);
        const auto changed = project::rename_in_scene(s, [](const project::Reference& r) { return r.text == "old name.x" ? std::optional<std::string>("Новая папка/new.x") : std::nullopt; });
        // Through a scene: the lines are broken anew by their length.
        const auto read = scene::load_scene(rewritten.value_or(""), assets::world_registry());
        check(changed.size() == 1 && read.ok() && scene::save_scene(s) == scene::save_scene(*read.scene), what + ": an open scene saved is as its file was rewritten");
        (void)project::rename_in_scene(s, project::names_by_place(project::scene_references(file, s).references, std::vector<std::optional<std::string>>(count, "old name.x")));
        check(scene::save_scene(s) == text, what + ": and back");
    }
    // A ground tile's too.
    const std::string tile = "{ format: \"openrts.terrain\", layers: [ { material: \"\" }, { material: \"a.json5\" } ],\n"
                             "  patches: { per_side: 1, shaders: [ { name: \"x\", textures: [\"g.ace\", \"g.ace\"] } ], list: [] } }\n";
    assets::TerrainTile held;
    held.layers = {{}, {.material = "a.json5"}};
    held.patch_shaders.push_back({.name = "x", .textures = {"g.ace", "g.ace"}});
    const auto a = project::read_references({project::Root::terrain, "0_0.terrain.json5"}, tile).references, b = project::ground_references({}, held).references;
    check(a.size() == 3 && a.size() == b.size(), "a tile's references on the disk and in memory: " + std::to_string(a.size()) + " " + std::to_string(b.size()));
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        check(a[i].text == b[i].text && a[i].what == b[i].what && a[i].nth == b[i].nth && a[i].look == b[i].look, "the same one: " + a[i].what + " " + b[i].what);
    check(project::rename_in_ground(held, project::names_by_place(b, {std::nullopt, std::nullopt, "second.ace"})) == 1 && held.patch_shaders[0].textures[0] == "g.ace"
              && held.patch_shaders[0].textures[1] == "second.ace",
          "one of two the same");
}

void rewrite_check(const project::Source& file, const std::string& bytes, const std::vector<std::optional<std::string>>& names, const std::string& wanted,
                   const std::string& returns = {});

// A tile's scattered instances: its models as a scene's Model names them, how
// many of each, those of no instance apart; the same on the disk and in memory.
void scatter_checks() {
    const project::Source file{project::Root::scatter, "0_-1.scatter.json5"};
    const std::string text = "// Лес у станции: \"pine.s\"\r\n{ format: \"openrts-scatter\", version: 1, tile: [0, -1],\r\n"
                             "  models: [ \"pine.s\", 'Старая ель.s', \"stone.s\", \"pine.s\", ], // без 'stone.s'\r\n"
                             "  instances: [ [1,0,1,2,3,0], [2,1,1,2,9,0], [5,3,8,2,3,0,1.5], [7,1,-4,2,3,0], [8,1,-9,2,3,0], ] }\r\n";
    const auto read = project::read_references(file, text);
    auto tile = assets::parse_scatter_tile(text, file.path);
    check(read.own && read.error.empty() && tile.ok(), "a file of openRTS's: " + read.error + tile.error);
    const auto held = project::scatter_references(file, tile);
    std::string has;
    for (const auto& r : read.references) has += r.text + " " + r.what + " " + std::to_string(r.nth) + " " + std::to_string(r.planted) + " " + std::to_string(r.line) + "\n";
    check(has == "pine.s models 0 1 3\nСтарая ель.s models 1 3 3\nstone.s models without instances 0 0 3\npine.s models 2 1 3\n", "read:\n" + has);
    check(held.references.size() == read.references.size(), "as many in memory");
    for (std::size_t i = 0; i < std::min(read.references.size(), held.references.size()); ++i) {
        const auto &a = read.references[i], &b = held.references[i];
        check(a.look == project::LookIn::shapes && a.text == b.text && a.look == b.look && a.what == b.what && a.nth == b.nth && a.planted == b.planted && a.object == b.object,
              "the same reference: " + a.what + " " + b.what);
    }
    // Renamed in the file and in memory: their order (an instance has its model's number) stays.
    const std::vector<std::optional<std::string>> names{std::nullopt, "Лес/ель.s", "Лес/stone.s", "Лес/pine.s"};
    rewrite_check(file, text, names,
                  "// Лес у станции: \"pine.s\"\r\n{ format: \"openrts-scatter\", version: 1, tile: [0, -1],\r\n"
                  "  models: [ \"pine.s\", 'Лес/ель.s', \"Лес/stone.s\", \"Лес/pine.s\", ], // без 'stone.s'\r\n"
                  "  instances: [ [1,0,1,2,3,0], [2,1,1,2,9,0], [5,3,8,2,3,0,1.5], [7,1,-4,2,3,0], [8,1,-9,2,3,0], ] }\r\n");
    const auto instances = tile.instances;
    check(project::rename_in_scatter(tile, project::names_by_place(held.references, names)) == 3
              && tile.models == std::vector<std::string>{"pine.s", "Лес/ель.s", "Лес/stone.s", "Лес/pine.s"} && tile.instances == instances,
          "renamed in memory");
    check(project::rename_in_scatter(tile, project::names_by_place(held.references, names)) == 0, "nothing the second time");
    // Elsewhere such a name is a file like any other.
    check(project::read_references({project::Root::content, "SHAPES/0_0.scatter.json5"}, text).references.empty(), "not in Content");
}

// Content's folders called as the project's own are not them.
void roots_checks() {
    using project::Root;
    for (const auto& [shown, source] : std::map<std::string, project::Source>{{"SHAPES/a.s", {Root::content, "SHAPES/a.s"}},
                                                                              {"Scenes/tiles/a.scene.json5", {Root::scenes, "tiles/a.scene.json5"}},
                                                                              {"Terrain/0_0.terrain.json5", {Root::terrain, "0_0.terrain.json5"}},
                                                                              {"Scatter/0_-1.scatter.json5", {Root::scatter, "0_-1.scatter.json5"}},
                                                                              {"Content/Scatter/a.s", {Root::content, "Scatter/a.s"}},
                                                                              {"project.json5", {Root::project, "project.json5"}},
                                                                              {"Content/Scenes/a.s", {Root::content, "Scenes/a.s"}},
                                                                              {"Content/terrain/a.s", {Root::content, "terrain/a.s"}},
                                                                              {"Content/project.json5", {Root::content, "project.json5"}},
                                                                              {"Content/Content/a.s", {Root::content, "Content/a.s"}},
                                                                              {"Scenes", {Root::scenes, ""}},
                                                                              {"Content", {Root::content, ""}},
                                                                              {"Scenes.s", {Root::content, "Scenes.s"}}}) {
        check(project::shown_name(source) == shown, "shown as " + shown + ": " + project::shown_name(source));
        check(project::source_named(shown) == source, shown + ": the source of that name");
    }
}

void rewrite_check(const project::Source& file, const std::string& bytes, const std::vector<std::optional<std::string>>& names, const std::string& wanted,
                   const std::string& returns) {
    std::string error;
    const auto name = project::shown_name(file);
    const auto got = project::rewrite_references(file, bytes, names, error);
    check(got.has_value() && *got == wanted, name + ": rewritten as\n" + (got ? *got : error) + "\nwanted\n" + wanted);
    if (!got) return;
    // And back.
    const auto read = project::read_references(file, bytes);
    std::vector<std::optional<std::string>> back;
    for (std::size_t i = 0; i < names.size(); ++i) back.push_back(names[i] ? std::optional(read.references[i].text) : std::nullopt);
    const auto returned = project::rewrite_references(file, *got, back, error);
    check(returned && *returned == (returns.empty() ? bytes : returns), name + ": the names back give the bytes back: " + (returned ? *returned : error));
}

void rewrite_check(const std::string& name, const std::string& bytes, const std::vector<std::optional<std::string>>& names, const std::string& wanted,
                   const std::string& returns = {}) {
    rewrite_check(project::Source{project::Root::content, name}, bytes, names, wanted, returns);
}

void rewrite_checks() {
    rewrite_check("a.material.json5",
                  "\xEF\xBB\xBF// Комментарий \"не трогать.png\"\r\n{ format: \"openrts-material/1\",  normal : 'Старая.png', /* п */ orm: {texture:\"b.png\",uv:1}, }\r\n",
                  {"Новая папка/Старая.png", "c \"d\".png"},
                  "\xEF\xBB\xBF// Комментарий \"не трогать.png\"\r\n{ format: \"openrts-material/1\",  normal : 'Новая папка/Старая.png', /* п */ orm: {texture:\"c \\\"d\\\".png\",uv:1}, }\r\n");
    rewrite_check("a.material.json5", "{ format: \"openrts-material/1\", normal: \"a.png\", orm: \"a.png\" }", {std::nullopt, "b.png"},
                  "{ format: \"openrts-material/1\", normal: \"a.png\", orm: \"b.png\" }");
    rewrite_check("m.gltf", "{\"images\":[{\"uri\":\"a%20b.png\"},{\"uri\":\"c.png\"}]}", {"Дуб/100%.png", std::nullopt},
                  "{\"images\":[{\"uri\":\"%D0%94%D1%83%D0%B1/100%25.png\"},{\"uri\":\"c.png\"}]}");
    rewrite_check("m.gltf", "{\"images\":[{\"uri\":\"старый дуб.png\"}]}", {"новый дуб.png"}, "{\"images\":[{\"uri\":\"новый дуб.png\"}]}");
    rewrite_check("m.glb", glb("{\"images\":[{\"uri\":\"a.png\"}]}"), {"longer name.png"}, glb("{\"images\":[{\"uri\":\"longer%20name.png\"}]}"));
    rewrite_check("x.s.openrts", "Display ( Document ( a.rml ) Script(\"b.luau\") )", {"new page.rml", "c.luau"},
                  "Display ( Document ( \"new page.rml\" ) Script(\"c.luau\") )", "Display ( Document ( \"a.rml\" ) Script(\"b.luau\") )");
    rewrite_check("x.s.openrts", formats::utf16_file_bytes("Display ( Document ( \"стр.rml\" ) )"), {"Другая.rml"},
                  formats::utf16_file_bytes("Display ( Document ( \"Другая.rml\" ) )"));
    rewrite_check("p.rml", "<img src=\"a.png\"/> it's <img src='b.png'/>", {"c&d.png", std::nullopt}, "<img src=\"c&amp;d.png\"/> it's <img src='b.png'/>");
    std::string error;
    check(!project::rewrite_references({project::Root::content, "x.s"}, shape({"a.ace"}), {std::string("b.ace")}, error), "an MSTS shape is never rewritten");
    check(!project::rewrite_references({project::Root::content, "a.material.json5"}, "{ format: \"openrts-material/1\", normal: \"a.png\" }", {}, error), "another number of names: refused");
}

} // namespace

int main() {
    const auto work = tests::test_temp_folder("openrts-project-references");
    std::error_code ec;
    fs::remove_all(work, ec);
    kinds_checks(make_project(work / path("Проект со ссылками")));
    registry_checks();
    naming_checks();
    scatter_checks();
    roots_checks();
    rewrite_checks();
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "project references: ok\n";
    return failures == 0 ? 0 : 1;
}
