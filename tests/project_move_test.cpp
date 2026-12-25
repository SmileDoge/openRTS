// Moving and renaming a project's files (docs/editor.md, "Moving assets"):
// the references follow, what is MSTS's is listed and not touched, the move
// taken back returns every file byte for byte, a failure in the middle and
// a program killed midway leave nothing half done, a file moved by hand
// has its references led to the new place.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>

#include <openrts/formats/route_world.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/move.hpp>
#include <openrts/project/project.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/scene_file.hpp>
#include <openrts/ui/text.hpp>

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

// Every file and folder of the project with its bytes.
std::map<std::string, std::string> picture_of(const fs::path& root) {
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(root))
        out[utf8(entry.path().lexically_relative(root))] = entry.is_regular_file() ? read(entry.path()) : "(folder)";
    return out;
}

void expect_same(const std::map<std::string, std::string>& was, const fs::path& root, const std::string& when) {
    const auto now = picture_of(root);
    for (const auto& [name, bytes] : was) {
        const auto it = now.find(name);
        if (it == now.end()) check(false, when + ": " + name + " is gone");
        else check(it->second == bytes, when + ": " + name + " is not as it was:\n" + it->second + "\nwas\n" + bytes);
    }
    for (const auto& [name, bytes] : now)
        check(was.contains(name) || name.starts_with("Library"), when + ": " + name + " is new");
}

std::string shape(const std::string& image) {
    return formats::utf16_file_bytes("SIMISA@@@@@@@@@@JINX0s1t______\n\nshape (\n\tshape_header ( 00000000 00000000 )\n\tvolumes ( 0 )\n\tshader_names ( 1 named_shader ( TexDiff ) )\n"
           "\ttexture_filter_names ( 1 named_filter_mode ( MipLinear ) )\n\tpoints ( 0 )\n\tuv_points ( 0 )\n\tnormals ( 0 )\n\tsort_vectors ( 0 )\n"
           "\tcolours ( 0 )\n\tmatrices ( 0 )\n\timages ( 1 image ( \"" + image + "\" ) )\n\ttextures ( 0 )\n)\n");
}

const std::string scene_name = "tiles/w-006085+014945.scene.json5";

project::Project make_project(const fs::path& root) {
    std::error_code ec;
    fs::remove_all(root, ec);
    std::string error;
    auto made = project::create_project(root, "Перенос", "Move", error);
    check(made.has_value(), "the project: " + error);
    auto p = *made;
    const auto c = p.content();
    write(c / "SHAPES" / path("Дом 1.s"), shape("wall.ace"));
    write(c / "SHAPES" / path("Дом 1.sd"), "SIMISA@@@@@@@@@@JINX0t1t______\nshape ( \"Дом 1.s\" ESD_Detail_Level ( 0 ) )\n");
    write(c / "SHAPES" / path("Дом 1.s.material.json5"),
          "// Материал дома, \"wall.png\" не здесь\r\n{ format: \"openrts-shape-material/1\", primitives: [\r\n"
          "  { match: { image: \"wall.ace\" }, orm: { texture: '..\\\\TEXTURES\\\\wall_orm.png', uv: 1 } },\r\n] }\r\n");
    write(c / "TEXTURES" / "wall.ace", "ace1");
    write(c / "TEXTURES" / "SNOW" / "wall.ace", "ace1 in the snow");
    write(c / "TEXTURES" / "wall.material.json5", "{ format: \"openrts-material/1\",   normal: 'wall_n.png' } // хвост");
    write(c / "TEXTURES" / "wall_n.png", "png normal");
    write(c / "TEXTURES" / "wall_orm.png", "png orm");
    write(c / "Models" / "bench" / "bench.gltf",
          "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":4,\"uri\":\"bench.bin\"}],\"images\":[{\"uri\":\"../%D0%94%D1%83%D0%B1.png\"}]}");
    write(c / "Models" / "bench" / "bench.bin", "bin!");
    write(c / "Models" / path("Дуб.png"), "png oak");
    write(c / "WORLD" / "w-006085+014945.w",
          formats::utf16_file_bytes("SIMISA@@@@@@@@@@JINX0w0t______\nTr_Worldfile (\n\tStatic (\n\t\tUiD ( 17 )\n\t\tFileName ( \"дом 1.S\" )\n\t)\n)\n"));
    scene::Scene s;
    s.create("Дом у пути").add<scene::Model>().file.path = "дом 1.s"; // another case
    s.create("Второй").add<scene::Model>().file.path = "Дом 1.s";
    s.create("bench").add<scene::Model>().file.path = "models\\BENCH\\bench.gltf"; // the other slash
    s.create("a GLOBAL one").add<scene::Model>().file.path = "pole.s";
    auto text = scene::save_scene(s);
    text.insert(text.find('\n') + 1, "// рукой: 'дом 1.s' остаётся в примечании\n");
    write(p.scenes() / path(scene_name), text);
    return p;
}

project::MoveOptions options() {
    project::MoveOptions o;
    o.in_game = [](const core::VirtualPath& at) { return at.key() == "global/shapes/pole.s"; };
    return o;
}

std::string files_of(const project::MovePlan& plan) {
    std::vector<std::string> names;
    for (const auto& m : plan.files) names.push_back(m.from + " > " + m.to);
    std::sort(names.begin(), names.end());
    std::string out;
    for (const auto& n : names) out += n + "\n";
    return out;
}

std::string changed_of(const project::MovePlan& plan) {
    std::vector<std::string> names;
    for (const auto& c : plan.changes) names.push_back(c.file + " " + std::to_string(c.references));
    std::sort(names.begin(), names.end());
    std::string out;
    for (const auto& n : names) out += n + "\n";
    return out;
}

void expect(const std::string& got, const std::string& wanted, const std::string& what) {
    check(got == wanted, what + ":\n" + got + "\nwanted\n" + wanted);
}

// Every reference leads where it led, in the files of now.
void expect_leads(const project::Project& p, const std::map<std::string, std::string>& wanted) {
    project::ScanOptions scan;
    scan.in_game = options().in_game;
    const auto all = project::References::scan(p, scan);
    check(all != nullptr, "scanned");
    if (!all) return;
    for (const auto& [use, target] : wanted) {
        const auto bar = use.find('|');
        const auto file = use.substr(0, bar), text = use.substr(bar + 1);
        bool found = false;
        for (const auto& need : all->needs(file))
            if (need.reference->text == text) {
                found = true;
                check(need.found->path == target, use + " leads to " + need.found->path + ", not " + target);
            }
        std::string has;
        for (const auto& need : all->needs(file)) has += " " + need.reference->text;
        check(found, use + ": no such reference; it has" + has);
    }
}

void move_checks(const fs::path& work) {
    const auto p = make_project(work / path("Перенос с пробелом"));
    const auto was = picture_of(p.root);
    const std::string scene = "Scenes/" + scene_name;

    // The shape into another folder under another name.
    auto plan = project::plan_move(p, {{"shapes/ДОМ 1.s", "Models/Старые дома/Дом №1.s"}}, options());
    check(plan.ok(), "planned: " + plan.error);
    expect_same(was, p.root, "a plan writes nothing");
    expect(files_of(plan),
           "SHAPES/Дом 1.s > Models/Старые дома/Дом №1.s\n"
           "SHAPES/Дом 1.s.material.json5 > Models/Старые дома/Дом №1.s.material.json5\n"
           "SHAPES/Дом 1.sd > Models/Старые дома/Дом №1.sd\n",
           "what goes");
    check(plan.asked == 1, "one of them asked for");
    expect(changed_of(plan), "Models/Старые дома/Дом №1.s.material.json5 1\n" + scene + " 2\n", "what is rewritten");
    check(plan.left.size() == 1 && plan.left[0].file == "WORLD/w-006085+014945.w" && plan.left[0].object == 17 && plan.left[0].leads_now == "SHAPES/Дом 1.s"
              && plan.left[0].leads_after.empty(),
          "the .w is listed: " + std::to_string(plan.left.size()));
    std::string error;
    check(project::apply_move(p, plan, error), "moved: " + error);
    check(!fs::exists(p.library() / "move"), "no journal left");
    expect_leads(p, {{scene + "|Models/Старые дома/Дом №1.s", "Models/Старые дома/Дом №1.s"},
                     {scene + "|models\\BENCH\\bench.gltf", "Models/bench/bench.gltf"},
                     {scene + "|pole.s", "GLOBAL/SHAPES/pole.s"},
                     {"Models/Старые дома/Дом №1.s.material.json5|..\\..\\TEXTURES\\wall_orm.png", "TEXTURES/wall_orm.png"},
                     {"Models/Старые дома/Дом №1.s|wall.ace", "TEXTURES/wall.ace"}});
    check(read(p.scenes() / path(scene_name)).find("// рукой: 'дом 1.s' остаётся в примечании\n") != std::string::npos, "a comment stays as it is");
    check(read(p.content() / "WORLD" / "w-006085+014945.w") == was.at("Content/WORLD/w-006085+014945.w"), "the .w is not touched");

    // Back, forth and back: byte for byte.
    const auto moved = picture_of(p.root);
    const auto back = project::plan_back(p, plan, options());
    check(back.ok() && project::apply_move(p, back, error), "back: " + back.error + error);
    expect_same(was, p.root, "taken back");
    const auto again = project::plan_back(p, back, options());
    check(again.ok() && project::apply_move(p, again, error), "again: " + again.error + error);
    expect_same(moved, p.root, "done again");
    // A file saved since: its references go back, the rest stays.
    const auto material = p.content() / path("Models/Старые дома/Дом №1.s.material.json5");
    auto edited = read(material);
    edited.insert(0, "// новое\n");
    write(material, edited);
    const auto late = project::plan_back(p, again, options());
    check(late.ok() && project::apply_move(p, late, error), "back after an edit: " + late.error + error);
    auto wanted = was;
    wanted["Content/SHAPES/Дом 1.s.material.json5"].insert(0, "// новое\n");
    expect_same(wanted, p.root, "taken back after an edit");
}

void more_checks(const fs::path& work) {
    std::string error;
    {
        // An image: its material and its snowy variant with it; the shape's image name is MSTS's.
        const auto p = make_project(work / "image");
        const auto was = picture_of(p.root);
        const auto plan = project::plan_move(p, {{"TEXTURES/wall.ace", "TEXTURES/Дома/стена.ace"}}, options());
        expect(files_of(plan),
               "TEXTURES/SNOW/wall.ace > TEXTURES/Дома/SNOW/стена.ace\nTEXTURES/wall.ace > TEXTURES/Дома/стена.ace\n"
               "TEXTURES/wall.material.json5 > TEXTURES/Дома/стена.material.json5\n",
               "an image goes with");
        check(plan.left.size() == 1 && plan.left[0].file == "SHAPES/Дом 1.s", "the shape's own image name is listed: " + std::to_string(plan.left.size()));
        check(project::apply_move(p, plan, error), "moved: " + error);
        expect_leads(p, {{"TEXTURES/Дома/стена.material.json5|../wall_n.png", "TEXTURES/wall_n.png"}});
        const auto back = project::plan_back(p, plan, options());
        check(project::apply_move(p, back, error), "back: " + error);
        expect_same(was, p.root, "the image taken back");
    }
    {
        // Two images of one material: it stays, and is said to.
        const auto p = make_project(work / "shared");
        write(p.content() / "TEXTURES" / "wall.png", "png");
        const auto plan = project::plan_move(p, {{"TEXTURES/wall.ace", "TEXTURES/old/wall.ace"}}, options());
        check(plan.ok() && files_of(plan).find("material") == std::string::npos && !plan.warnings.empty(), "a shared material stays: " + files_of(plan));
    }
    {
        // A whole folder; what is relative inside it stays as written.
        const auto p = make_project(work / "folder");
        const auto was = picture_of(p.root);
        const auto plan = project::plan_move(p, {{"models", "Модели/мебель"}}, options());
        check(plan.files.size() == 3, "the folder's files: " + files_of(plan));
        expect(changed_of(plan), "Scenes/" + scene_name + " 1\n", "only the scene is rewritten");
        check(project::apply_move(p, plan, error), "moved: " + error);
        check(!fs::exists(p.content() / "Models"), "the empty folder goes");
        expect_leads(p, {{"Scenes/" + scene_name + "|Модели\\мебель\\bench\\bench.gltf", "Модели/мебель/bench/bench.gltf"}});
        check(project::apply_move(p, project::plan_back(p, plan, options()), error), "back: " + error);
        expect_same(was, p.root, "the folder taken back");
    }
    {
        // A glTF with its own buffer; another case of the same name; two names exchanged.
        const auto p = make_project(work / "names");
        auto plan = project::plan_move(p, {{"Models/bench/bench.gltf", "Models/seat.gltf"}}, options());
        expect(files_of(plan), "Models/bench/bench.bin > Models/bench.bin\nModels/bench/bench.gltf > Models/seat.gltf\n", "the buffer goes along");
        check(project::apply_move(p, plan, error), "moved: " + error);
        expect_leads(p, {{"Models/seat.gltf|Дуб.png", "Models/Дуб.png"}, {"Models/seat.gltf|bench.bin", "Models/bench.bin"}});
        const auto was = picture_of(p.root);
        plan = project::plan_move(p, {{"TEXTURES/wall_n.png", "TEXTURES/Wall_N.png"}}, options());
        check(plan.ok() && plan.changes.empty() && project::apply_move(p, plan, error), "another case: " + plan.error + error);
        check(picture_of(p.root).contains("Content/TEXTURES/Wall_N.png"), "the new case is on the disk");
        check(project::apply_move(p, project::plan_back(p, plan, options()), error), "back: " + error);
        expect_same(was, p.root, "the case taken back");
        plan = project::plan_move(p, {{"TEXTURES/wall_n.png", "TEXTURES/wall_orm.png"}, {"TEXTURES/wall_orm.png", "TEXTURES/wall_n.png"}}, options());
        check(plan.ok() && project::apply_move(p, plan, error), "exchanged: " + plan.error + error);
        check(read(p.content() / "TEXTURES" / "wall_orm.png") == "png normal", "one in the other's place");
        expect_leads(p, {{"TEXTURES/wall.material.json5|wall_orm.png", "TEXTURES/wall_orm.png"}});
        check(project::apply_move(p, project::plan_back(p, plan, options()), error), "back: " + error);
        expect_same(was, p.root, "the exchange taken back");
    }
    {
        // Refused, with nothing done.
        const auto p = make_project(work / "refused");
        const auto was = picture_of(p.root);
        const std::vector<std::pair<project::FileMove, std::string>> bad{
            {{"TEXTURES/wall.ace", "TEXTURES/wall_n.ace.png"}, "another extension"}, {{"TEXTURES/wall_n.png", "TEXTURES/wall_orm.png"}, "a name taken"},
            {{"TEXTURES/wall_n.png", "TEXTURES/WALL_ORM.PNG"}, "a name taken, another case"}, {{"TEXTURES/wall_n.png", "../wall_n.png"}, "out of Content"},
            {{"TEXTURES/wall_n.png", "TEXTURES/../../x.png"}, "out of Content by a way round"}, {{"TEXTURES/wall_n.png", "C:/x.png"}, "a disk"},
            {{"TEXTURES/wall_n.png", "/x.png"}, "from the disk's root"}, {{"TEXTURES/wall_n.png", "TEXTURES/a?.png"}, "a letter Windows refuses"},
            {{"TEXTURES/wall_n.png", "TEXTURES/nul.png"}, "a name Windows keeps"}, {{"TEXTURES/wall_n.png", "TEXTURES/ .png"}, "a blank first"},
            {{"TEXTURES/wall_n.png", "Scenes/x.png"}, "the scenes' folder"}, {{"TEXTURES/none.png", "TEXTURES/x.png"}, "no such file"},
            {{"Scenes/" + scene_name, "x.scene.json5"}, "a scene"}, {{"Models", "Models/in/itself"}, "a folder into itself"},
            {{"TEXTURES/wall_n.png", "TEXTURES/wall_n.png"}, "the same name"}, {{"TEXTURES/wall_n.png", "TEXTURES/wall.ace/x.png"}, "a file for a folder"}};
        for (const auto& [move, what] : bad) {
            const auto plan = project::plan_move(p, {move}, options());
            check(!plan.ok(), what + ": refused");
            check(!project::apply_move(p, plan, error) && !error.empty(), what + ": not done");
        }
        expect_same(was, p.root, "refused");
        // The project's shape in the place of the installation's.
        const auto plan = project::plan_move(p, {{"SHAPES/Дом 1.s", "SHAPES/pole.s"}}, options());
        check(plan.ok() && plan.warnings.size() == 1, "a name of the game's: said " + std::to_string(plan.warnings.size()));
    }
}

// A failure in the middle; a program killed there.
void failure_checks(const fs::path& work) {
    const auto p = make_project(work / "failure");
    std::string error;
    auto plan = project::plan_move(p, {{"SHAPES/Дом 1.s", "New/house.s"}, {"Models", "Other"}}, options());
    check(plan.ok(), "planned: " + plan.error);
    // The place of the new folder taken meanwhile: the last files cannot go.
    write(p.content() / "Other", "a file here");
    auto was = picture_of(p.root);
    check(!project::apply_move(p, plan, error) && !error.empty(), "it fails in the middle");
    expect_same(was, p.root, "a failure in the middle");
    check(!fs::exists(p.library() / "move"), "no journal left after a failure");
    fs::remove(p.content() / "Other");
#ifdef _WIN32
    // A file another program holds: the references written before it are put back.
    was = picture_of(p.root);
    {
        std::ifstream held(p.content() / "Models" / "bench" / "bench.bin", std::ios::binary);
        check(!project::apply_move(p, plan, error), "a file held by another program");
    }
    expect_same(was, p.root, "a file held");
    {
        std::ifstream held(p.scenes() / path(scene_name), std::ios::binary);
        check(!project::apply_move(p, plan, error), "a scene held by another program");
    }
    expect_same(was, p.root, "a scene held");
#endif
    // A file changed since the plan.
    const auto written = p.scenes() / path(scene_name);
    const auto text = read(written);
    write(written, text + " ");
    was = picture_of(p.root);
    check(!project::apply_move(p, plan, error), "changed since the plan: refused");
    expect_same(was, p.root, "changed since the plan");
    write(written, text);

    // Killed midway: the scene written, one file gone to its new name, one aside.
    was = picture_of(p.root);
    const auto journal = p.library() / "move";
    const auto scene = p.scenes() / path(scene_name);
    const auto change = std::find_if(plan.changes.begin(), plan.changes.end(), [](const auto& c) { return c.file.starts_with("Scenes/"); });
    check(change != plan.changes.end(), "the scene is changed");
    if (change == plan.changes.end()) return;
    write(journal / "0.before", change->before);
    write(journal / "0.after", change->after);
    write(journal / "journal.json5", "{ format: \"openrts-move/1\", files: [ { from: \"SHAPES/Дом 1.s\", to: \"New/house.s\" }, { from: \"SHAPES/Дом 1.sd\", to: \"New/house.sd\" } ],\n"
                                     "  changes: [ { file: \"Scenes/" + scene_name + "\", bytes: \"0\" } ] }\n");
    write(scene, change->after);
    fs::create_directories(p.content() / "New");
    fs::rename(p.content() / "SHAPES" / path("Дом 1.s"), p.content() / "New" / "house.s");
    fs::rename(p.content() / "SHAPES" / path("Дом 1.sd"), p.content() / "SHAPES" / path("Дом 1.sd.tmp-move-1"));
    check(!project::recover_move(p).empty(), "said that it was put back");
    fs::remove(p.content() / "New"); // an empty folder of it may stay
    expect_same(was, p.root, "killed midway");
    check(!fs::exists(journal) && project::recover_move(p).empty(), "nothing to do the next time");
    // And it can be done after that.
    check(project::apply_move(p, plan, error), "done after all: " + error);
    check(project::apply_move(p, project::plan_back(p, plan, options()), error), "and back: " + error);
    expect_same(was, p.root, "after all of it");
}

// Killed after every step in turn, and once more while it is being put back:
// the project is as before the move or as after it, never between.
void killed_checks(const fs::path& work) {
    const int failed_before = failures;
    struct Killed {};
    const auto p = make_project(work / "killed");
    write(p.content() / "SHAPES" / "second.s", shape("wall.ace"));
    const auto sources_now = [&] { // the folders aside: an empty new one may stay
        auto all = picture_of(p.root);
        std::erase_if(all, [](const auto& f) { return f.second == "(folder)" || f.first.starts_with("Library"); });
        return all;
    };
    const auto killed_after = [&](const int steps, const std::function<void()>& what) {
        int n = 0;
        project::on_move_step([&, steps] {
            if (++n == steps) throw Killed{};
        });
        bool killed = false;
        try {
            what();
        } catch (const Killed&) {
            killed = true;
        }
        project::on_move_step({});
        return killed;
    };
    const std::vector<std::pair<std::string, std::vector<project::FileMove>>> moves = {
        {"a plain move", {{"SHAPES/Дом 1.s", "New/house.s"}}},
        {"names exchanged", {{"SHAPES/Дом 1.s", "SHAPES/second.s"}, {"SHAPES/second.s", "SHAPES/Дом 1.s"}}},
        {"another case", {{"SHAPES/Дом 1.s", "SHAPES/дом 1.S"}}},
    };
    for (const auto& [what, move] : moves) {
        const auto was = sources_now();
        const auto plan = project::plan_move(p, move, options());
        check(plan.ok(), what + ": planned: " + plan.error);
        std::string error;
        check(project::apply_move(p, plan, error), what + ": done: " + error);
        const auto after = sources_now();
        check(after != was, what + ": something changed");
        const auto back = project::plan_back(p, plan, options());
        check(back.ok() && project::apply_move(p, back, error), what + ": back: " + back.error + error);
        check(sources_now() == was, what + ": as before");
        int points = 0, whole = 0;
        for (int step = 1; step < 200; ++step) {
            for (int again = 0; again < 200; ++again) { // killed in the recovery too; 0: not
                const bool killed = killed_after(step, [&] { (void)project::apply_move(p, plan, error); });
                const auto where = what + ", killed after step " + std::to_string(step) + " and " + std::to_string(again);
                bool killed_again = false;
                if (killed && again > 0) killed_again = killed_after(again, [&] { (void)project::recover_move(p); });
                (void)project::recover_move(p);
                const auto now = sources_now();
                check(now == was || now == after, where + ": neither before nor after");
                check(!fs::exists(p.library() / "move"), where + ": the journal is left");
                ++points;
                if (now == after) {
                    ++whole;
                    const auto undo = project::plan_back(p, plan, options());
                    check(undo.ok() && project::apply_move(p, undo, error), where + ": back: " + undo.error + error);
                }
                check(sources_now() == was, where + ": as before");
                if (failures > failed_before + 5) return;
                if (!killed) step = 1000; // it ran to its end
                if (!killed || (again > 0 && !killed_again)) break;
            }
        }
        check(points > 10 && whole > 0 && whole < points, what + ": killed in many places");
        std::cout << what << ": killed in " << points << " places, " << whole << " after its end\n";
    }
#ifdef _WIN32
    // The journal held by another program when the move ends: over all the same.
    {
        const auto was = sources_now();
        const auto plan = project::plan_move(p, moves[0].second, options());
        std::string error;
        std::optional<std::ifstream> held;
        project::on_move_step([&] {
            if (!held && fs::exists(p.library() / "move" / "journal.json5")) held.emplace(p.library() / "move" / "journal.json5", std::ios::binary);
        });
        check(project::apply_move(p, plan, error), "the journal held: " + error);
        project::on_move_step({});
        const auto after = sources_now();
        check(held && fs::exists(p.library() / "move" / "journal.json5"), "it was held");
        held.reset();
        check(project::recover_move(p).empty() && sources_now() == after, "a finished move is not put back");
        check(!fs::exists(p.library() / "move"), "its journal goes the next time");
        check(project::apply_move(p, project::plan_back(p, plan, options()), error) && sources_now() == was, "back: " + error);
    }
    // It fails and cannot be put back: another move does not lose what was.
    {
        const auto was = sources_now();
        const auto plan = project::plan_move(p, moves[0].second, options());
        std::string error;
        std::optional<std::ifstream> held;
        int n = 0;
        project::on_move_step([&] {
            // The scene is written: held, and the way of the first file barred.
            if (held || read(p.scenes() / path(scene_name)) == was.at("Scenes/" + scene_name)) return;
            held.emplace(p.scenes() / path(scene_name), std::ios::binary);
            write(p.content() / "New", "a file here");
            ++n;
        });
        check(!project::apply_move(p, plan, error) && n == 1, "it fails: " + error);
        project::on_move_step({});
        check(fs::exists(p.library() / "move" / "journal.json5"), "the journal stays");
        held.reset();
        fs::remove(p.content() / "New");
        check(!project::apply_move(p, plan, error) && !error.empty(), "the one before is put back first");
        check(sources_now() == was, "as before both");
        check(project::apply_move(p, plan, error), "then it can be done: " + error);
        check(project::apply_move(p, project::plan_back(p, plan, options()), error) && sources_now() == was, "back: " + error);
    }
#endif
    // Edited between the crash and the opening: that file is left, and named.
    {
        const auto plan = project::plan_move(p, moves[0].second, options());
        std::string error;
        const auto scene = p.scenes() / path(scene_name);
        const auto text = read(scene);
        for (int step = 1; read(scene) == text && step < 50; ++step) {
            (void)project::recover_move(p);
            check(killed_after(step, [&] { (void)project::apply_move(p, plan, error); }), "killed");
        }
        write(scene, read(scene) + "// mine\n");
        const auto mine = read(scene);
        const auto said = project::recover_move(p);
        check(said.find(scene_name) != std::string::npos, "named: " + said);
        check(read(scene) == mine && fs::exists(p.content() / "SHAPES" / path("Дом 1.s")), "the edit is kept");
    }
}

// Files moved by hand: only the references change.
void by_hand_checks(const fs::path& work) {
    const auto p = make_project(work / "by hand");
    fs::create_directories(p.content() / path("Новое"));
    fs::rename(p.content() / "SHAPES" / path("Дом 1.s"), p.content() / path("Новое/Дом 1.s"));
    fs::rename(p.content() / "Models" / "bench" / "bench.gltf", p.content() / path("Новое/скамья.gltf"));
    const auto was = picture_of(p.root);
    auto how = options();
    how.files_there = true;
    const auto plan = project::plan_move(p, {{"SHAPES/Дом 1.s", "Новое/Дом 1.s"}, {"Models/bench/bench.gltf", "Новое/скамья.gltf"}}, how);
    check(plan.ok(), "planned: " + plan.error);
    expect(changed_of(plan), "Scenes/" + scene_name + " 3\nНовое/скамья.gltf 2\n", "the references only");
    check(plan.left.size() == 1 && plan.left[0].file == "WORLD/w-006085+014945.w", "the .w is listed");
    std::string error;
    check(project::apply_move(p, plan, error), "done: " + error);
    expect_leads(p, {{"Scenes/" + scene_name + "|Новое/Дом 1.s", "Новое/Дом 1.s"},
                     {"Scenes/" + scene_name + "|Новое\\скамья.gltf", "Новое/скамья.gltf"},
                     {"Новое/скамья.gltf|../Models/bench/bench.bin", "Models/bench/bench.bin"},
                     {"Новое/скамья.gltf|../Models/Дуб.png", "Models/Дуб.png"}});
    const auto back = project::plan_back(p, plan, how);
    check(back.ok() && project::apply_move(p, back, error), "back: " + back.error + error);
    expect_same(was, p.root, "the references taken back, the files where the hand put them");
    check(!project::plan_move(p, {{"SHAPES/Дом 1.s", "Новое/нет.s"}}, how).ok(), "no file at the new place: refused");
}

std::string moved_of(const project::BuildReport& report) {
    std::string out;
    for (const auto& m : report.moved) {
        out += m.from + " >";
        for (const auto& to : m.to) out += " " + to;
        out += "\n";
    }
    return out;
}

// A file moved in Explorer: the build knows it by its bytes and says so;
// nothing changes till it is agreed to.
void outside_checks(const fs::path& work) {
    const auto p = make_project(work / "outside");
    project::BuildOptions build{.output = work / "outside-built", .jobs = 2, .version = "test"};
    auto report = project::build_project(p, build);
    check(report.error.empty() && report.moved.empty(), "nothing moved at first: " + report.error + moved_of(report));

    // Moved and renamed: known. A new file with other bytes: not taken for it.
    fs::create_directories(p.content() / path("Новые дома"));
    fs::rename(p.content() / "SHAPES" / path("Дом 1.s"), p.content() / path("Новые дома/Дом №1.s"));
    write(p.content() / "SHAPES" / "other.s", shape("other.ace"));
    const auto was = picture_of(p.content());
    report = project::build_project(p, build);
    expect(moved_of(report), "SHAPES/Дом 1.s > Новые дома/Дом №1.s\n", "found by its bytes");
    expect_same(was, p.content(), "the build changes no source");
    project::ScanOptions scan;
    scan.in_game = options().in_game;
    auto all = project::References::scan(p, scan);
    auto lost = project::lost_files(*all, {"SHAPES/Дом 1.s", "TEXTURES/never was.ace"});
    check(lost.size() == 1 && lost[0].file == "SHAPES/Дом 1.s" && lost[0].references == 2 && lost[0].left == 1,
          "who still names it: " + (lost.empty() ? std::string("none") : std::to_string(lost[0].references) + " " + std::to_string(lost[0].left)));
    // Said again by the next builds, a partial one, one into another folder.
    build.only = {"SHAPES/other.s"};
    check(moved_of(project::build_project(p, build)) == moved_of(report), "a partial build says it too");
    build.only.clear();
    auto elsewhere = build;
    elsewhere.output = work / "outside-built-2";
    check(moved_of(project::build_project(p, elsewhere)) == moved_of(report), "another output folder: known all the same");

    // Two of the same bytes: both named, neither chosen.
    fs::copy_file(p.content() / path("Новые дома/Дом №1.s"), p.content() / path("Новые дома/Копия.s"));
    report = project::build_project(p, build);
    check(report.moved.size() == 1 && report.moved[0].to == std::vector<std::string>{"Новые дома/Дом №1.s", "Новые дома/Копия.s"}, "two the same: " + moved_of(report));

    // Agreed to: the references led there; then nobody names the old one.
    auto how = options();
    how.files_there = true;
    std::string error;
    const auto plan = project::plan_move(p, {{"SHAPES/Дом 1.s", "Новые дома/Копия.s"}}, how);
    check(plan.ok() && project::apply_move(p, plan, error), "agreed to: " + plan.error + error);
    expect_leads(p, {{"Scenes/" + scene_name + "|Новые дома/Копия.s", "Новые дома/Копия.s"}});
    all = project::References::scan(p, scan);
    lost = project::lost_files(*all, {"SHAPES/Дом 1.s"});
    check(lost.size() == 1 && lost[0].references == 0 && lost[0].left == 1, "the .w's alone is left");

    // Back where it was: the old name no more said. The other one gone now:
    // the copy made since might be it as well, so both are named.
    fs::rename(p.content() / path("Новые дома/Дом №1.s"), p.content() / "SHAPES" / path("Дом 1.s"));
    report = project::build_project(p, build);
    expect(moved_of(report), "Новые дома/Дом №1.s > SHAPES/Дом 1.s Новые дома/Копия.s\n", "it went back: the other way round");
    check(project::forget_gone(p, {"Новые дома/Дом №1.s"}), "forgotten");
    expect(moved_of(project::build_project(p, build)), "", "not said again");

    // A copy that was there all along is not where a deleted file went.
    const auto q = make_project(work / "copies");
    write(q.content() / "TEXTURES" / "copy.png", "png normal");
    build.output = work / "copies-built";
    (void)project::build_project(q, build);
    fs::remove(q.content() / "TEXTURES" / "wall_n.png");
    expect(moved_of(project::build_project(q, build)), "", "a copy there before");
    // Copies of the same bytes made one: both old names lead there.
    fs::remove(q.content() / "TEXTURES" / "copy.png");
    write(q.content() / "TEXTURES" / "one.png", "png normal");
    report = project::build_project(q, build);
    expect(moved_of(report), "TEXTURES/copy.png > TEXTURES/one.png\nTEXTURES/wall_n.png > TEXTURES/one.png\n", "two gone, one new");
    const auto both = project::plan_move(q, {{"TEXTURES/copy.png", "TEXTURES/one.png"}, {"TEXTURES/wall_n.png", "TEXTURES/one.png"}}, how);
    check(both.ok() && project::apply_move(q, both, error), "both led there: " + both.error + error);
    expect_leads(q, {{"TEXTURES/wall.material.json5|one.png", "TEXTURES/one.png"}});
}

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::english);
    const auto work = tests::test_temp_folder("openrts-project-move");
    std::error_code ec;
    fs::remove_all(work, ec);
    move_checks(work);
    more_checks(work);
    failure_checks(work);
    killed_checks(work);
    by_hand_checks(work);
    outside_checks(work);
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "project move: ok\n";
    return failures == 0 ? 0 : 1;
}
