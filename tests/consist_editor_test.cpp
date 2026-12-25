// The consist editor's model (docs/consist-editor.md, stage 1): a consist
// opened from the game's files, its cars added, moved, turned, copied and
// removed as steps of the editor's undo, walked back and forth; the totals
// and the problems in plain words; saving (never inside the installation)
// and opening again with nothing lost.

#include <openrts/core/core.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/consist.hpp>
#include <openrts/editor/undo.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/ui/text.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace editor = openrts::editor;
namespace formats = openrts::formats;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void write(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

[[nodiscard]] std::string read(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}

[[nodiscard]] std::string wagon(const char* type, const char* shape, const double length, const double tonnes, const char* coupling, const int wheels = 4) {
    return std::string("Wagon ( car Type ( ") + type + " ) " + (shape[0] ? std::string("WagonShape ( ") + shape + " ) " : std::string()) + "Size ( 3 4 " +
           std::to_string(length) + " ) Mass ( " + std::to_string(tonnes) + "t ) NumWheels ( " + std::to_string(wheels) + " ) TripleValveRatio ( 2.5 ) Coupling ( Type ( " + coupling + " ) ) )";
}

[[nodiscard]] std::string names(const editor::ConsistModel& model) {
    std::string out;
    for (const auto& car : model.cars()) out += (out.empty() ? "" : " ") + car.name + (car.flipped ? "'" : "");
    return out;
}

[[nodiscard]] bool has(const std::vector<editor::ConsistIssue>& issues, const editor::ConsistIssueKind kind, const std::size_t car = editor::ConsistIssue::whole) {
    for (const auto& issue : issues)
        if (issue.kind == kind && issue.car == car) return true;
    return false;
}

} // namespace

int main() {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::english);
    const auto root = std::filesystem::temp_directory_path() / "openrts_consist_editor_test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const auto game = root / "game";
    const auto own = root / "own";
    const auto set = game / "TRAINS" / "TRAINSET";
    write(set / "Loco" / "vl.eng", wagon("Engine", "vl.s", 32.0, 180.0, "Automatic", 8) + " Engine ( vl Type ( Electric ) )");
    write(set / "Loco" / "vl.s", "shape");
    write(set / "Wag" / "box.wag", wagon("Freight", "box.s", 14.0, 22.0, "Automatic"));
    write(set / "Wag" / "box.s", "shape");
    write(set / "Wag" / "old.wag", wagon("Freight", "old.s", 10.0, 12.5, "Chain"));
    write(set / "Wag" / "old.s", "shape");
    write(set / "Wag" / "ghost.wag", wagon("Carriage", "nowhere.s", 25.0, 55.0, "Automatic"));
    write(set / "Wag" / "bare.wag", wagon("Freight", "", 12.0, 20.0, "Automatic"));
    write(set / "Wag" / "broken.wag", "Wagon ( broken Size ( 0 0 0 ) TripleValveRatio ( 2.5 ) )");
    const std::string consist = "Train (\r\n\tTrainCfg ( \"Test\"\r\n\t\tSerial ( 3 )\r\n\t\tNextWagonUID ( 2 )\r\n\t\tOtherTool ( kept ( as it is ) )\r\n"
                                "\t\tEngine (\r\n\t\t\tUiD ( 0 )\r\n\t\t\tEngineData ( vl Loco )\r\n\t\t)\r\n"
                                "\t\tWagon (\r\n\t\t\tWagonData ( box Wag )\r\n\t\t\tUiD ( 1 )\r\n\t\t\tMystery ( 42 )\r\n\t\t)\r\n\t)\r\n)\r\n";
    write(game / "TRAINS" / "CONSISTS" / "test.con", consist);

    openrts::core::Vfs vfs;
    vfs.mount_directory(game);
    vfs.build_index();

    // The lists.
    const auto stock = editor::list_stock(vfs);
    check(stock.size() == 6, "six cars listed: " + std::to_string(stock.size()));
    check(!stock.empty() && stock.front().engine && stock.front().folder == "Loco" && stock.front().name == "vl", "the locomotive first (by folder)");
    check(editor::find_stock(stock, "wag bo", true, true, 100).size() == 1, "a search by words of the folder and the name");
    check(editor::find_stock(stock, "", false, true, 100).size() == 5 && editor::find_stock(stock, "", true, false, 100).size() == 1, "locomotives or wagons only");
    check(editor::find_stock(stock, "", true, true, 2).size() == 2, "the limit");
    const auto consists = editor::list_consists(vfs);
    check(consists.size() == 1 && consists.front() == "TRAINS/CONSISTS/test.con", "the consist listed");

    // What a car's files say.
    const auto loco = editor::car_info(vfs, "Loco", "vl", true);
    check(loco.read() && loco.has_engine && std::abs(loco.length - 32.0f) < 1e-3f && std::abs(loco.mass - 180000.0f) < 1.0f && loco.axles == 8 && loco.shape_there,
          "the locomotive's length, mass, axles, model: " + loco.error + " " + std::to_string(loco.length) + " " + std::to_string(loco.mass) + " " +
              std::to_string(loco.axles) + " " + loco.shape + (loco.shape_there ? " there" : " missing") + (loco.has_engine ? " engine" : ""));
    check(!editor::car_info(vfs, "Wag", "missing", false).file_there, "a file that is not there");
    check(!editor::car_info(vfs, "Wag", "broken", false).read(), "a file that cannot be read");

    editor::UndoStack undo;
    editor::ConsistModel model;
    model.set_undo(&undo);
    model.set_vfs(&vfs);
    model.set_installation(game);
    check(!model.open() && !model.add(0, stock.front()).empty(), "nothing open: an edit refused");
    check(!model.open_game("nothing").empty(), "a consist that is not there: refused");
    check(model.open_game("test").empty() && model.open() && names(model) == "vl box", "opened by its name: " + names(model));
    check(!model.unsaved() && model.file().empty() && model.from() == "TRAINS/CONSISTS/test.con" && !model.own_file(), "from the game's files: no file of its own");
    for (const auto& issue : model.issues()) std::cerr << "  " << editor::consist_issue_text(issue) << '\n';
    check(model.issues().empty(), "no problems in it");
    auto totals = model.totals();
    check(totals.cars == 2 && totals.engines == 1 && std::abs(totals.length - 46.0) < 1e-3 && std::abs(totals.mass - 202000.0) < 1.0 && totals.axles == 12 && totals.unread == 0,
          "the totals: 2 cars, 46 m, 202 t, 12 axles");

    // Edits, each a step.
    const editor::StockItem box{.folder = "Wag", .name = "box"}, old{.folder = "Wag", .name = "old"}, ghost{.folder = "Wag", .name = "ghost"},
        bare{.folder = "Wag", .name = "bare"}, broken{.folder = "Wag", .name = "broken"}, missing{.folder = "Wag", .name = "missing"};
    std::vector<std::string> history{names(model)};
    const auto did = [&](const std::string& error, const char* what) {
        check(error.empty(), std::string(what) + ": " + error);
        history.push_back(names(model));
    };
    did(model.add(2, old), "add at the end");
    check(names(model) == "vl box old" && model.chosen() == 2, "added at the end, chosen: " + names(model));
    check(undo.undo_name() == "Add a car", "the step's name: " + undo.undo_name());
    did(model.add(1, ghost, true), "add in the middle, turned");
    check(names(model) == "vl ghost' box old", "added in the middle: " + names(model));
    did(model.move(0, 3), "move");
    check(names(model) == "ghost' box old vl" && model.chosen() == 3, "the locomotive moved to the tail: " + names(model));
    did(model.flip(1), "flip");
    check(names(model) == "ghost' box' old vl", "the second car turned: " + names(model));
    did(model.duplicate(1), "copy");
    check(names(model) == "ghost' box' box' old vl", "the second car copied: " + names(model));
    check(model.document().car_text(2).find("Mystery ( 42 )") != std::string_view::npos, "the copy has the car's unknown block");
    did(model.remove(0), "remove");
    check(names(model) == "box' box' old vl", "the first car removed: " + names(model));
    did(model.rename("Другой"), "rename");
    check(model.document().name() == "Другой", "renamed");
    check(model.unsaved(), "changed: unsaved");
    check(model.move(0, 9) != "" && model.remove(9) != "" && model.flip(9) != "" && history.back() == names(model), "edits out of range refused, nothing changed");
    check(undo.size() == 7, "seven steps: " + std::to_string(undo.size()));

    // The whole history back and forth.
    const auto final_text = model.document().text();
    for (std::size_t i = history.size() - 1; i > 0; --i) {
        check(undo.undo(), "undo " + std::to_string(i));
        check(names(model) == history[i - 1], "after undo " + std::to_string(i) + ": " + names(model));
    }
    check(!undo.can_undo() && !model.unsaved(), "all undone: as opened, nothing unsaved");
    check(model.document().bytes() == consist, "all undone: the file byte for byte");
    for (std::size_t i = 1; i < history.size(); ++i) {
        check(undo.redo(), "redo " + std::to_string(i));
        check(names(model) == history[i], "after redo " + std::to_string(i) + ": " + names(model));
    }
    check(model.document().text() == final_text && !undo.can_redo(), "all redone: the text as it was");
    check(model.document().text().find("OtherTool ( kept ( as it is ) )") != std::string::npos && model.document().text().find("Serial ( 3 )") != std::string::npos,
          "the unknown blocks stayed through it all");

    // The problems.
    (void)model.add(99, ghost);
    (void)model.add(99, bare);
    (void)model.add(99, broken);
    (void)model.add(99, missing);
    // box' box' old vl ghost bare broken missing
    const auto& issues = model.issues();
    check(has(issues, editor::ConsistIssueKind::model_missing, 4), "a model that is not there");
    check(has(issues, editor::ConsistIssueKind::no_model, 5), "no model named");
    check(has(issues, editor::ConsistIssueKind::unreadable, 6), "a file that cannot be read");
    check(has(issues, editor::ConsistIssueKind::no_file, 7), "a file that is not there");
    check(has(issues, editor::ConsistIssueKind::couplers, 1) && has(issues, editor::ConsistIssueKind::couplers, 2), "different couplers at the chain-coupled car's two joints");
    check(!has(issues, editor::ConsistIssueKind::couplers, 0) && !has(issues, editor::ConsistIssueKind::no_engine), "no other warnings");
    for (const auto& issue : issues) {
        const auto text = editor::consist_issue_text(issue);
        check(!text.empty() && text.find("%") == std::string::npos, "a problem in words: " + text);
    }
    check(model.totals().unread == 2 && model.totals().cars == 8, "two cars not counted in the totals");
    check(editor::consist_issue_text({.kind = editor::ConsistIssueKind::no_file, .car = 7, .name = "Wag/missing", .detail = "TRAINS/TRAINSET/Wag/missing.wag"}) ==
              "Car 8 (Wag/missing): its file is not there: TRAINS/TRAINSET/Wag/missing.wag",
          "the text names the car from 1");
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
    check(editor::consist_issue_text({.kind = editor::ConsistIssueKind::no_file, .car = 7, .name = "Wag/missing", .detail = "x.wag"}) ==
              "Вагон 8 (Wag/missing): его файла нет: x.wag" &&
              editor::consist_issue_text({.kind = editor::ConsistIssueKind::empty}) == "Состав пуст: добавьте вагон",
          "the problems in Russian");
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::english);

    // Saving: never inside the installation; the rest kept; opened again.
    check(!model.save(game / "TRAINS" / "CONSISTS" / "mine.con").empty() && !std::filesystem::exists(game / "TRAINS" / "CONSISTS" / "mine.con"),
          "saving inside the installation refused");
    check(!model.save(game / "MODS_OPENRTS" / "x" / "mine.con").empty(), "and anywhere under it");
    check(read(game / "TRAINS" / "CONSISTS" / "test.con") == consist, "the game's consist untouched");
    const auto file = own / "Consists" / "mine.con";
    check(model.save(file).empty() && !model.unsaved() && model.own_file() && model.file() == file, "saved to a folder of one's own");
    const auto saved_bytes = read(file);
    check(saved_bytes == model.document().bytes() && !saved_bytes.empty(), "the file is the document");
    const auto read_back = formats::parse_consist(saved_bytes);
    check(read_back.ok() && read_back.entries.size() == 8 && read_back.entries[0].name == "box" && read_back.entries[0].flipped && read_back.entries[3].engine,
          "the game reads the saved consist");
    const auto steps = undo.size();
    editor::ConsistModel again;
    again.set_vfs(&vfs);
    check(again.open_file(file).empty() && again.document() == model.document() && again.own_file(), "opened again: the same document");
    check(again.add(0, box).empty() && again.unsaved(), "edited with no undo stack");

    // Another consist opened: the old one's steps do nothing.
    check(model.make_new("Новый").empty() && model.cars().empty() && model.unsaved() && model.document().name() == "Новый", "a new consist");
    check(has(model.issues(), editor::ConsistIssueKind::empty), "an empty consist says so");
    check(undo.size() == steps && undo.undo() && model.cars().empty(), "the consist before's step undone changes nothing here");
    (void)model.add(0, box);
    check(has(model.issues(), editor::ConsistIssueKind::no_engine) && model.issues().size() == 1, "no locomotive: a warning");
    check(undo.undo() && model.cars().empty() && undo.redo() && model.cars().size() == 1, "the new consist's own step undone and redone");

    // No game's files: nothing read, no false problems.
    editor::ConsistModel bare_model;
    check(bare_model.open_bytes(consist, "memory").empty() && bare_model.issues().empty() && bare_model.totals().unread == 2, "with no game's files nothing is checked");

    check(editor::path_inside(game / "a" / "b.con", game) && editor::path_inside(game, game) && !editor::path_inside(own / "b.con", game) &&
              !editor::path_inside(root / "game2" / "b.con", game) && !editor::path_inside(own, {}),
          "inside a folder or not");

    std::filesystem::remove_all(root, error);
    if (failures == 0) std::cout << "consist_editor_test: ok\n";
    return failures == 0 ? 0 : 1;
}
