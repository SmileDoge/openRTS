// Models brought into the editor from elsewhere (docs/editor.md 2.3, "Files
// dropped in from Explorer"): a .gltf copied with the files it names,
// whatever their letters, never one from another disk or machine and never
// a fall.

#include "project_work.hpp"

#include <openrts/core/core.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "test_temp.hpp"

namespace fs = std::filesystem;
using namespace openrts;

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

// The names under a folder, in order.
std::string names(const fs::path& folder) {
    std::vector<std::string> list;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(folder, ec))
        if (entry.is_regular_file()) list.push_back(core::path_text(fs::relative(entry.path(), folder)));
    std::sort(list.begin(), list.end());
    std::string out;
    for (auto& name : list) {
        std::replace(name.begin(), name.end(), '\\', '/');
        out += (out.empty() ? "" : ", ") + name;
    }
    return out;
}

void dropped_checks(const fs::path& work) {
    const auto from = work / "from", to = work / "to";
    // As exporters write them, and as nobody should.
    write(from / "wall.gltf",
          R"({"asset":{"version":"2.0"},"buffers":[{"uri":"wall.bin","byteLength":4},{"uri":"%C4%E2%E5%F0%FC.bin","byteLength":4},{"uri":"//server/share/a.bin","byteLength":4},)"
          R"({"uri":"%5C%5Cserver%5Cshare%5Cb.bin","byteLength":4}],"images":[{"uri":"100%.png"},{"uri":"Metal_50%.png"},{"uri":"maps/a%20b.png"},{"uri":"../outside.png"},)"
          R"({"uri":"C:/work/c.png"},{"uri":"file:///C:/work/d.png"},{"uri":"con.png"},{"uri":"gone.png"},{"uri":"maps"},{"uri":"data:image/png;base64,AAAA"}]})");
    for (const char* name : {"wall.bin", "Дверь.bin", "100%.png", "Metal_50%.png", "maps/a b.png", "other.png"}) write(from / core::utf8_path(name), name);
    write(work / "outside.png", "outside");
    const auto ask_nothing = [](const fs::path&) {
        check(false, "nothing is taken yet");
        return editor::Clash::skip;
    };
    const auto result = editor::copy_dropped({from / "wall.gltf"}, to, ask_nothing);
    check(names(to) == "100%.png, Metal_50%.png, maps/a b.png, wall.bin, wall.gltf, Дверь.bin", "a .gltf with the files it names: " + names(to));
    check(result.copied.size() == 6 && result.errors.empty(), "copied: " + std::to_string(result.copied.size()) + (result.errors.empty() ? "" : " " + result.errors[0]));
    check(read(to / "maps" / "a b.png") == "maps/a b.png", "each with its own bytes");
    std::string missing;
    for (const auto& m : result.missing) missing += m + "\n";
    for (const char* name : {"wall.gltf: //server/share/a.bin\n", "wall.gltf: \\\\server\\share\\b.bin\n", "wall.gltf: ../outside.png\n", "wall.gltf: C:/work/c.png\n", "wall.gltf: file:///C:/work/d.png\n",
                             "wall.gltf: con.png\n", "wall.gltf: gone.png\n", "wall.gltf: maps\n"})
        check(missing.find(name) != std::string::npos, "said to be missing: " + std::string(name));
    check(result.missing.size() == 8, "and nothing more: " + missing);
    // Its name taken.
    const auto again = editor::copy_dropped({from / "wall.gltf"}, to, [](const fs::path& taken) { return taken.extension() == ".gltf" ? editor::Clash::keep_both : editor::Clash::skip; });
    check(again.copied.size() == 1 && fs::exists(to / "wall (2).gltf"), "both kept: " + names(to));
    // One that is no glTF is copied as it is.
    write(from / "words.gltf", "{\"images\":[{\"uri\":\"100%");
    check(editor::copy_dropped({from / "words.gltf"}, to, ask_nothing).copied.size() == 1, "a broken .gltf");
}

} // namespace

int main() {
    const auto work = tests::test_temp_folder("openrts-editor-import-test");
    fs::remove_all(work);
    dropped_checks(work / "dropped");
    std::error_code ec;
    fs::remove_all(work, ec);
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "editor import checks passed\n";
    return 0;
}
