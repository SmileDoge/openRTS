// Which of a project's files use which (docs/editor.md, "Asset
// references"): the references in every kind of file, where each leads,
// both ways round, names with blanks, Cyrillic letters, another case and
// the other slash; the names rewritten in a file with every other byte kept.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <string>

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
    for (const auto& use : all.used_by(file)) out.push_back(use.file->file);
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
        check(f->error.empty(), f->file + ": " + f->error);

    const std::string scene = "Scenes/tiles/one.scene.json5", tile = "Terrain/0_0.terrain.json5";
    expect_users(*all, "SHAPES/Дом 1.s", {scene, "WORLD/w-006085+014945.w"});
    expect_users(*all, "shapes/ДОМ 1.S", {scene, "WORLD/w-006085+014945.w"});
    expect_users(*all, "Models/bench/bench.gltf", {scene, "Track/Straight.trackpiece.json5"});
    expect_users(*all, "Models/bench/bench.bin", {"Models/bench/bench.gltf"});
    expect_users(*all, "Models/Дерево светлое.png", {"Models/bench/bench.gltf"});
    expect_users(*all, "Models/bench/lamp.png", {"Models/lamp.glb"});
    expect_users(*all, "TEXTURES/Wall of the house.ace", {"SHAPES/Дом 1.s"});
    expect_users(*all, "TEXTURES/roof.ace", {"SHAPES/Дом 1.s", scene});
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
        if (use.file->file == scene) object = use.file->own && use.reference->object_name == "Дом у пути" && use.reference->object != 0 && use.reference->what == "Model";
        else uid = !use.file->own && use.reference->object == 17 && use.reference->line == 5;
    }
    check(object, "a scene's use names its object");
    check(uid, "a .w's use: its UiD and line, read only");

    // What a file needs: Content's, the game's, not found.
    std::map<std::string, project::Found> found;
    for (const auto& need : all->needs(scene)) found[need.reference->text] = *need.found;
    check(found["pole.s"] == project::Found{project::Found::Where::game, "GLOBAL/SHAPES/pole.s"}, "the installation's shape: " + found["pole.s"].path);
    check(found["nothing.s"].where == project::Found::Where::missing, "a shape that is not there");
    check(found["дом 1.s"] == project::Found{project::Found::Where::content, "SHAPES/Дом 1.s"}, "found in any case, its own spelling: " + found["дом 1.s"].path);
    check(all->missing() == 2, "references that lead nowhere: " + std::to_string(all->missing()));
    check(all->needs("TEXTURES/roof.ace").empty(), "a picture needs nothing");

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
    options.unsaved.push_back(project::scene_references(scene, unsaved));
    const auto again = project::References::scan(p, options, all.get());
    check(again && again->used_by("TEXTURES/Стена дома_n.png").empty(), "a changed file read again");
    check(again && again->file("SHAPES/Дом 1.s") == all->file("SHAPES/Дом 1.s"), "the others taken from before");
    if (again) {
        expect_users(*again, "Models/lamp.glb", {scene});
        expect_users(*again, "SHAPES/Дом 1.s", {"WORLD/w-006085+014945.w"});
    }
    options.unsaved.clear();
    const auto after = project::References::scan(p, options, again.get());
    if (after) expect_users(*after, "SHAPES/Дом 1.s", {scene, "WORLD/w-006085+014945.w"});
}

// Every asset field a component describes is read: a new one must be added
// to references.cpp.
void registry_checks() {
    for (const auto* type : assets::world_registry().types()) {
        for (const auto& field : type->members) {
            if (field.type.kind != reflect::Kind::asset) continue;
            scene::Scene s;
            auto& component = s.create("x").add(assets::world_registry().make(type->name));
            static_cast<reflect::AssetPath*>(field.address(component.data()))->path = "probe.x";
            const auto read = project::scene_references("Scenes/x.scene.json5", s);
            check(read.references.size() == 1, type->name + "." + std::string(field.name) + ": an asset's path that references.cpp does not read");
        }
    }
}

void rewrite_check(const std::string& file, const std::string& bytes, const std::vector<std::optional<std::string>>& names, const std::string& wanted,
                   const std::string& returns = {}) {
    std::string error;
    const auto got = project::rewrite_references(file, bytes, names, error);
    check(got.has_value() && *got == wanted, file + ": rewritten as\n" + (got ? *got : error) + "\nwanted\n" + wanted);
    if (!got) return;
    // And back.
    const auto read = project::read_references(file, bytes);
    std::vector<std::optional<std::string>> back;
    for (std::size_t i = 0; i < names.size(); ++i) back.push_back(names[i] ? std::optional(read.references[i].text) : std::nullopt);
    const auto returned = project::rewrite_references(file, *got, back, error);
    check(returned && *returned == (returns.empty() ? bytes : returns), file + ": the names back give the bytes back: " + (returned ? *returned : error));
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
    check(!project::rewrite_references("x.s", shape({"a.ace"}), {std::string("b.ace")}, error), "an MSTS shape is never rewritten");
    check(!project::rewrite_references("a.material.json5", "{ format: \"openrts-material/1\", normal: \"a.png\" }", {}, error), "another number of names: refused");
}

} // namespace

int main() {
    const auto work = tests::test_temp_folder("openrts-project-references");
    std::error_code ec;
    fs::remove_all(work, ec);
    kinds_checks(make_project(work / path("Проект со ссылками")));
    registry_checks();
    rewrite_checks();
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "project references: ok\n";
    return failures == 0 ? 0 : 1;
}
