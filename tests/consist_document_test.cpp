// The consist editor's document (docs/consist-editor.md, stage 1): a .con
// kept whole. Unchanged it is written back byte for byte; a car added,
// removed, moved, copied or turned changes only that car's text, and what
// the editor does not understand stays. With an installation's folder as
// the first argument: every .con under its TRAINS read there, written to
// a scratch folder (the second argument, else the temporary folder) and
// read again.

#include <openrts/core/core.hpp>
#include <openrts/formats/consist_document.hpp>
#include <openrts/formats/rolling_stock.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace {

namespace formats = openrts::formats;
using formats::ConsistDocument;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

[[nodiscard]] std::string utf16(const std::string& ascii) {
    std::string out = "\xFF\xFE";
    for (const char c : ascii) {
        out.push_back(c);
        out.push_back('\0');
    }
    return out;
}

// The cars as the game reads the same bytes.
[[nodiscard]] std::vector<formats::ConsistCar> game_cars(const std::string& bytes) {
    std::vector<formats::ConsistCar> cars;
    for (const auto& entry : formats::parse_consist(bytes).entries)
        cars.push_back({.engine = entry.engine, .name = entry.name, .folder = entry.folder, .flipped = entry.flipped, .uid = entry.uid});
    return cars;
}

[[nodiscard]] std::vector<formats::ConsistCar> named(const ConsistDocument& document) {
    std::vector<formats::ConsistCar> cars;
    for (const auto& car : document.cars())
        if (!car.name.empty()) cars.push_back(car);
    return cars;
}

// The text outside the cars' blocks, blanks dropped, NextWagonUID's number
// left out (a new car raises it).
[[nodiscard]] std::string rest_of(const ConsistDocument& document) {
    const auto& text = document.text();
    std::string rest;
    std::size_t at = 0;
    for (std::size_t i = 0; i < document.cars().size(); ++i) {
        const auto car = document.car_text(i);
        const auto begin = static_cast<std::size_t>(car.data() - text.data());
        rest.append(text, at, begin - at);
        at = begin + car.size();
    }
    rest.append(text, at, std::string::npos);
    std::string out;
    for (const char c : rest)
        if (static_cast<unsigned char>(c) > 0x20) out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (const auto next = out.find("nextwagonuid("); next != std::string::npos) {
        const auto from = next + 13;
        auto to = from;
        while (to < out.size() && out[to] != ')') ++to;
        out.erase(from, to - from);
    }
    return out;
}

[[nodiscard]] std::vector<std::string> sorted_cars(const ConsistDocument& document) {
    std::vector<std::string> cars;
    for (std::size_t i = 0; i < document.cars().size(); ++i) cars.emplace_back(document.car_text(i));
    std::sort(cars.begin(), cars.end());
    return cars;
}

const char* const sample =
    "SIMISA@@@@@@@@@@JINX0D0t______\r\n\r\nTrain (\r\n\tTrainCfg ( \"Test (one)\"\r\n\t\tName ( \"A test\" )\r\n\t\tSerial ( 7 )\r\n"
    "\t\tMaxVelocity ( 33.3 1 )\r\n\t\tNextWagonUID ( 3 )\r\n\t\tDurability ( 1 )\r\n\t\tSomeTool ( 1 2 ( 3 ) )\r\n"
    "\t\tEngine (\r\n\t\t\tUiD ( 0 )\r\n\t\t\tEngineData ( vl10-1 VL10 )\r\n\t\t\tCold ( )\r\n\t\t)\r\n"
    "\t\tComment ( Wagon ( WagonData ( ghost Ghosts ) UiD ( 9 ) ) )\r\n"
    "\t\tWagon (\r\n\t\t\tFlip ( )\r\n\t\t\tWagonData ( \"11-217 a\" Krytye )\r\n\t\t\tUiD ( 1 )\r\n\t\t\tUnknown ( 5 )\r\n\t\t)\r\n"
    "\t\tWagon (\r\n\t\t\tWagonData ( plat Platformy )\r\n\t\t\tUiD ( 2 )\r\n\t\t\tFreightAnim ( FreightAnimShape ( load.s 0 ) )\r\n\t\t)\r\n"
    "\t\tTail ( kept )\r\n\t)\r\n)\r\n";

void unit_checks() {
    const auto bytes = utf16(sample);
    auto document = ConsistDocument::parse(bytes);
    check(document.ok(), "the sample is read: " + document.error());
    check(document.bytes() == bytes, "unchanged, the bytes are the file's");
    check(document.name() == "Test (one)", "the name: " + document.name());
    check(document.cars().size() == 3, "three cars (the commented one is none)");
    check(named(document) == game_cars(bytes), "the cars are the game's");
    if (document.cars().size() != 3) return;
    check(document.cars()[0].engine && document.cars()[0].name == "vl10-1" && document.cars()[0].folder == "vl10", "the engine");
    check(document.cars()[1].flipped && document.cars()[1].name == "11-217 a" && document.cars()[1].uid == 1, "the turned wagon");
    const auto rest = rest_of(document);

    // Turned there and back: the same text.
    auto turned = document;
    turned.set_flipped(2, true);
    check(turned.cars()[2].flipped, "the third car turned");
    check(named(turned) == game_cars(turned.bytes()), "turned: the game reads the same");
    check(turned.car_text(2).find("FreightAnim") != std::string_view::npos, "turned: its load kept");
    turned.set_flipped(2, false);
    check(turned == document, "turned back: the text as it was");
    turned.set_flipped(1, false);
    check(!turned.cars()[1].flipped && turned.car_text(1).find("Unknown ( 5 )") != std::string_view::npos, "the second car turned back, its unknown block kept");
    turned.set_flipped(1, true);
    check(turned.cars()[1].flipped && named(turned) == game_cars(turned.bytes()), "and turned again");

    // Moved there and back.
    auto moved = document;
    moved.move(0, 2);
    check(moved.cars()[2].engine && moved.cars()[0].name == "11-217 a" && moved.cars()[1].name == "plat", "the engine moved to the tail");
    check(rest_of(moved) == rest, "moved: the rest untouched");
    check(sorted_cars(moved) == sorted_cars(document), "moved: every car's block as it was");
    check(moved.text().find("Comment ( Wagon ( WagonData ( ghost Ghosts ) UiD ( 9 ) ) )") != std::string::npos, "moved: the comment kept");
    check(named(moved) == game_cars(moved.bytes()), "moved: the game reads the same");
    moved.move(2, 0);
    check(moved == document, "moved back: the text as it was");

    // Added and removed.
    auto added = document;
    const auto at = added.insert(1, false, "новый вагон", "Папка", true);
    check(at == 1 && added.cars().size() == 4, "a car added before the second");
    check(added.cars()[1].name == "новый вагон" && added.cars()[1].folder == "Папка" && added.cars()[1].flipped && added.cars()[1].uid == 3,
          "the new car: its name, folder, turn and UiD");
    check(added.text().find("NextWagonUID ( 4 )") != std::string::npos, "NextWagonUID raised");
    check(rest_of(added) == rest, "added: the rest untouched");
    check(named(added) == game_cars(added.bytes()), "added: the game reads the same");
    added.insert(99, true, "chs2", "CHS2");
    check(added.cars().size() == 5 && added.cars()[4].engine && added.cars()[4].uid == 4, "an engine added at the end");
    check(added.text().find("Tail ( kept )") > added.text().find("chs2"), "the new last car stands before what follows the cars");
    added.remove(4);
    added.remove(1);
    check(named(added) == named(document) && rest_of(added) == rest, "removed again: the cars and the rest as they were");

    // Copied.
    auto copied = document;
    check(copied.duplicate(2) == 3 && copied.cars().size() == 4, "the third car copied");
    check(copied.cars()[3].name == "plat" && copied.cars()[3].uid == 3 && copied.car_text(3).find("FreightAnim") != std::string_view::npos,
          "the copy: its file, a UiD of its own, its load");
    check(copied.cars()[2].uid == 2, "the copied car keeps its UiD");

    // Removed down to nothing, then filled again.
    auto emptied = document;
    emptied.remove(0);
    emptied.remove(0);
    emptied.remove(0);
    check(emptied.ok() && emptied.cars().empty() && rest_of(emptied) == rest, "emptied");
    check(emptied.text().find("Tail ( kept )") != std::string::npos && emptied.text().find("SomeTool ( 1 2 ( 3 ) )") != std::string::npos, "emptied: the rest kept");
    emptied.insert(0, true, "vl80", "VL80");
    check(emptied.cars().size() == 1 && game_cars(emptied.bytes()).size() == 1, "a car into the emptied consist");

    // The name.
    auto renamed = document;
    renamed.set_name("Другое имя");
    check(renamed.name() == "Другое имя" && named(renamed) == named(document), "renamed");

    // A new one.
    auto fresh = ConsistDocument::make("Новый состав");
    check(fresh.ok() && fresh.cars().empty() && fresh.name() == "Новый состав", "a new consist: " + fresh.error());
    fresh.insert(0, true, "vl10-1", "VL10");
    fresh.insert(1, false, "plat", "Platformy");
    fresh.insert(1, false, "krytyj", "Krytye", true);
    const auto read = formats::parse_consist(fresh.bytes());
    check(read.ok() && read.name == "Новый состав" && read.entries.size() == 3 && read.entries[1].name == "krytyj" && read.entries[1].flipped &&
              read.entries[0].engine && read.entries[2].uid == 1,
          "the new consist as the game reads it");
    check(ConsistDocument::parse(fresh.bytes()) == fresh, "the new consist read again is itself");

    // On one line, 8-bit.
    const std::string line = "Train ( TrainCfg ( one Engine ( UiD ( 0 ) EngineData ( a A ) ) Wagon ( UiD ( 1 ) WagonData ( b B ) ) ) )";
    auto inline_document = ConsistDocument::parse(line);
    check(inline_document.ok() && inline_document.bytes() == line && inline_document.cars().size() == 2, "an 8-bit file on one line");
    inline_document.insert(1, false, "c", "C");
    inline_document.set_flipped(0, true);
    check(inline_document.text() ==
              "Train ( TrainCfg ( one Engine ( Flip ( ) UiD ( 0 ) EngineData ( a A ) ) Wagon ( WagonData ( c C ) UiD ( 2 ) ) Wagon ( UiD ( 1 ) WagonData ( b B ) ) ) )",
          "edited on its line: " + inline_document.text());
    check(inline_document.bytes() == inline_document.text(), "it stays 8-bit");
    inline_document.insert(0, false, "вагон", "B");
    check(inline_document.bytes().starts_with("\xFF\xFE") && named(inline_document) == game_cars(inline_document.bytes()), "UTF-16LE once a name needs it");

    // Not a consist.
    auto wrong = ConsistDocument::parse("Wagon ( Name ( x ) )");
    check(!wrong.ok(), "no TrainCfg: refused");
    wrong.insert(0, false, "a", "b");
    check(wrong.bytes() == "Wagon ( Name ( x ) )", "a refused document is not edited");
}

[[nodiscard]] std::string read_file(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input), {});
}

void content_checks(const std::filesystem::path& root, const std::filesystem::path& scratch) {
    std::error_code error;
    std::filesystem::remove_all(scratch, error);
    std::filesystem::create_directories(scratch, error);
    std::size_t files = 0, refused = 0, same = 0, cars_same = 0, edits_back = 0, text_back = 0, edited_read = 0, written = 0, cars = 0, unnamed = 0;
    std::vector<std::string> bad;
    const auto note = [&](const std::filesystem::path& file, const char* what) {
        if (bad.size() < 20) bad.push_back(std::string(what) + ": " + openrts::core::path_text(file));
    };
    for (auto it = std::filesystem::recursive_directory_iterator(root / "TRAINS", std::filesystem::directory_options::skip_permission_denied, error);
         !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        if (!it->is_regular_file(error)) continue;
        auto extension = it->path().extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (extension != ".con") continue;
        ++files;
        const auto bytes = read_file(it->path());
        const auto document = ConsistDocument::parse(bytes);
        if (!document.ok()) {
            // What the game refuses too is none of the editor's.
            ++refused;
            if (formats::parse_consist(bytes).ok()) note(it->path(), "refused, but the game reads it");
            continue;
        }
        cars += document.cars().size();
        for (const auto& car : document.cars()) unnamed += car.name.empty() ? 1 : 0;
        // 1. Unchanged: byte for byte, also through a file.
        const auto out = scratch / (std::to_string(files) + ".con");
        {
            std::ofstream output(out, std::ios::binary);
            const auto again = document.bytes();
            output.write(again.data(), static_cast<std::streamsize>(again.size()));
        }
        ++written;
        if (read_file(out) == bytes) ++same;
        else note(it->path(), "not byte for byte");
        // 2. The cars are the game's.
        if (named(document) == game_cars(bytes)) ++cars_same;
        else note(it->path(), "other cars than the game reads");
        if (document.cars().empty()) continue;
        // 3. Edits and their way back: the text as it was.
        const auto rest = rest_of(document);
        const auto count = document.cars().size();
        auto edited = document;
        edited.move(0, count - 1);
        edited.set_flipped(count / 2, !edited.cars()[count / 2].flipped);
        bool fine = rest_of(edited) == rest && named(edited) == game_cars(edited.bytes());
        edited.set_flipped(count / 2, !edited.cars()[count / 2].flipped);
        edited.move(count - 1, 0);
        // (A turned car's Flip goes back as its block's first word: the
        // same consist, the very text only where it stood first.)
        fine = fine && edited.cars() == document.cars() && rest_of(edited) == rest;
        if (fine) ++edits_back;
        else note(it->path(), "an edit and its way back changed the consist");
        if (edited == document) ++text_back;
        // 4. A car added in the middle, one copied, the first removed, the
        // rest turned round; written, read from the file: the game reads
        // exactly that, nothing outside the cars changed, every old car's
        // block there.
        auto changed = document;
        changed.insert(count / 2, false, "editor test car", "Editor Test", true);
        changed.duplicate(0);
        std::vector<formats::ConsistCar> expected = changed.cars();
        const auto old_blocks = sorted_cars(document);
        changed.move(0, changed.cars().size() - 1);
        std::rotate(expected.begin(), expected.begin() + 1, expected.end());
        {
            std::ofstream output(out, std::ios::binary);
            const auto again = changed.bytes();
            output.write(again.data(), static_cast<std::streamsize>(again.size()));
        }
        const auto reread = ConsistDocument::parse(read_file(out));
        std::vector<formats::ConsistCar> expected_named;
        for (const auto& car : expected)
            if (!car.name.empty()) expected_named.push_back(car);
        const auto new_blocks = sorted_cars(reread);
        const bool blocks_kept = std::includes(new_blocks.begin(), new_blocks.end(), old_blocks.begin(), old_blocks.end());
        if (reread == changed && reread.cars() == expected && game_cars(reread.bytes()) == expected_named && rest_of(reread) == rest && blocks_kept) ++edited_read;
        else note(it->path(), "edited, written and read: not what was made");
    }
    std::cout << "consists under " << openrts::core::path_text(root / "TRAINS") << ": " << files << " files, " << cars << " cars (" << unnamed
              << " blocks naming no file)\n"
              << "  refused (no TrainCfg): " << refused << "\n"
              << "  written unchanged to the scratch folder, byte for byte the same: " << same << " of " << written << "\n"
              << "  the cars are the ones the game reads: " << cars_same << " of " << written << "\n"
              << "  moved and turned, then back: the consist as it was: " << edits_back << " (the very text: " << text_back << ")\n"
              << "  a car added, one copied, one moved; written, read again: as made, the rest untouched: " << edited_read << "\n";
    for (const auto& line : bad) std::cerr << "FAIL: " << line << '\n';
    failures += static_cast<int>(bad.size());
    check(files > 0, "no .con under the installation's TRAINS");
    std::filesystem::remove_all(scratch, error);
}

} // namespace

int main(const int argc, char** argv) {
    unit_checks();
    if (argc > 1) {
        const std::filesystem::path root(argv[1]);
        const auto scratch = argc > 2 ? std::filesystem::path(argv[2])
                                      : std::filesystem::temp_directory_path() / "openrts_consist_document_test";
        content_checks(root, scratch);
    }
    if (failures == 0) std::cout << "consist_document_test: ok\n";
    return failures == 0 ? 0 : 1;
}
