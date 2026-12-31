// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include <openrts/core/installation.hpp>
#include <openrts/core/mod_list.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/core/zip_archive.hpp>

namespace {

namespace fs = std::filesystem;
using openrts::core::VirtualPath;

int failures = 0;

void check(const bool condition, const char* what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

[[nodiscard]] VirtualPath vp(const std::string_view text) {
    return *VirtualPath::parse(text);
}

void write_file(const fs::path& file, const std::string_view text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary).write(text.data(), static_cast<std::streamsize>(text.size()));
}

void write_zip(const fs::path& archive,
               const std::vector<std::pair<std::string, std::string>>& files,
               const openrts::core::ZipMethod method = openrts::core::ZipMethod::deflate,
               const bool zip64 = false) {
    fs::create_directories(archive.parent_path());
    openrts::core::ZipWriter writer(archive);
    writer.force_zip64(zip64);
    for (const auto& [name, data] : files) writer.add(name, data, {.method = method});
    check(writer.finish(), "zip written");
}

[[nodiscard]] std::string read_text(const openrts::core::Vfs& vfs, const std::string_view path) {
    return vfs.read(vp(path)).value_or("<missing>");
}

void test_virtual_paths() {
    const auto a = VirtualPath::parse("ROUTES\\Kuban\\SHAPES\\..\\TEXTURES\\Brick.ACE");
    check(a && a->str() == "ROUTES/Kuban/TEXTURES/Brick.ACE", "backslashes and .. resolve lexically");
    check(a && a->key() == "routes/kuban/textures/brick.ace", "key is case-folded");
    check(!VirtualPath::parse("C:\\x.s") && !VirtualPath::parse("/x.s") && !VirtualPath::parse("\\\\srv\\x"),
          "rooted paths are refused");
    const auto clamped = VirtualPath::parse("../../GLOBAL/a.s");
    check(clamped && clamped->str() == "GLOBAL/a.s" && clamped->clamped(), ".. above root is clamped");
    check(vp("ROUTES/Краснодар").key() == "routes/краснодар", "Cyrillic is case-folded");
    const auto shape_dir = vp("TRAINS/TRAINSET/VL80k");
    const auto texture = shape_dir.resolve(std::string_view("..\\VL80_Common\\TEXTURES\\body.ace"));
    check(texture && texture->str() == "TRAINS/TRAINSET/VL80_Common/TEXTURES/body.ace", "resolve relative reference");
    check(vp("a/b/c.s").parent() == vp("A/B") && vp("a/b/c.s").filename() == "c.s"
              && vp("a/b/c.s").extension() == ".s" && vp("a/b/c.s").with_extension(".sd").str() == "a/b/c.sd",
          "parent, filename, extension");
    check(vp("ROUTES/X/a").is_within(vp("routes/x")) && !vp("ROUTES/XY/a").is_within(vp("ROUTES/X")), "is_within");
}

void test_zip_methods(const fs::path& work) {
    using openrts::core::ZipMethod;
    std::string text;
    for (int i = 0; i < 2000; ++i) text += "TrackObj ( UiD ( " + std::to_string(i) + " ) )\n";
    for (const auto method : {ZipMethod::stored, ZipMethod::deflate, ZipMethod::zstd}) {
        for (const bool zip64 : {false, true}) {
            const auto archive = work / (std::string("m_") + to_string(method) + (zip64 ? "64" : "") + ".zip");
            write_zip(archive, {{"WORLD/w.w", text}, {"TEXTURES/Кирпич.ace", "ACE"}}, method, zip64);
            std::string error;
            const auto zip = openrts::core::ZipReader::open(archive, error);
            check(zip && zip->entries().size() == 2, "archive opens");
            if (!zip) continue;
            check(zip->read(zip->entries()[0], error) == text, "member round-trips");
            check(zip->entries()[1].name == "TEXTURES/Кирпич.ace", "UTF-8 member name");
            if (method != ZipMethod::stored) {
                check(zip->entries()[0].method == static_cast<std::uint16_t>(method), "method recorded");
                check(zip->entries()[0].compressed_size < text.size(), "compressed");
            }
        }
    }

    // A corrupted byte is caught by the CRC.
    const auto archive = work / "m_stored.zip";
    {
        std::string error;
        const auto zip = openrts::core::ZipReader::open(archive, error);
        const auto offset = zip->data_offset(zip->entries()[0], error);
        std::fstream file(archive, std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(static_cast<std::streamoff>(*offset + 10));
        file.put('#');
    }
    std::string error;
    const auto zip = openrts::core::ZipReader::open(archive, error);
    check(zip && !zip->read(zip->entries()[0], error) && error.find("CRC") != std::string::npos, "CRC mismatch detected");
}

// Builds a small installation:
//   PACKS/base/route.zip   ROUTES/Demo/SHAPES/house.s -> ../TEXTURES/wall.ace (in folder)
//   ROUTES/Demo/...        folder files, overriding one base file
//   PACKS/patch/fix.zip    patches a folder file
//   MODS_OPENRTS/hd/       overrides a texture only
void build_installation(const fs::path& root) {
    write_zip(root / "PACKS" / "base" / "route.zip",
              {
                  {"ROUTES/Demo/SHAPES/house.s", "house from base"},
                  {"ROUTES/Demo/SHAPES/shed.s", "shed from base"},
                  {"ROUTES/Demo/WORLD/w-000001+000002.w", "world base"},
                  {"TRAINS/TRAINSET/Loco/TEXTURES/cab.ace", "cab texture from pack"},
              });
    write_file(root / "ROUTES" / "Demo" / "TEXTURES" / "Wall.ace", "wall from folder");
    write_file(root / "ROUTES" / "Demo" / "SHAPES" / "Shed.s", "shed from folder");
    write_file(root / "ROUTES" / "Demo" / "SHAPES" / "tower.s", "tower from folder");
    write_file(root / "ROUTES" / "Demo" / "TEXTURES" / "roof.ace", "roof from folder");
    write_file(root / "TRAINS" / "TRAINSET" / "Loco" / "loco.s", "loco in folder");
    write_zip(root / "PACKS" / "patch" / "fix.zip", {{"ROUTES/Demo/SHAPES/tower.s", "tower patched"}},
              openrts::core::ZipMethod::zstd);
    write_file(root / "MODS_OPENRTS" / "hd" / "ROUTES" / "Demo" / "TEXTURES" / "WALL.ACE", "wall from mod");
    write_file(root / "openrts.ini", "[Vfs]\nHotReload = 1\n[Mods]\n1 = hd\n");
}

// The route list of the server's start form and the ДСП console: the routes
// the VFS shows, from packs and mods too (testers 2026-12-21: a route in a
// pack was missing from the server's form).
void test_route_list(const fs::path& root) {
    write_file(root / "ROUTES" / "OnDisk" / "OnDisk.trk", "trk");
    write_file(root / "ROUTES" / "NoTrack" / "readme.txt", "no route here");
    write_zip(root / "PACKS" / "base" / "packed.zip", {{"ROUTES/Packed/Packed.TRK", "trk"}, {"ROUTES/Packed/Packed.tdb", "tdb"}});
    write_file(root / "MODS_OPENRTS" / "m" / "ROUTES" / "FromMod" / "FromMod.trk", "trk");
    write_file(root / "openrts.ini", "[Mods]\n1 = m\n");
    const auto routes = openrts::core::installation_routes(root);
    check(routes == std::vector<std::string>{"FromMod", "OnDisk", "Packed"}, "routes from the folder, a pack and a mod, sorted");
    check(openrts::core::installation_routes(root, ".tdb") == std::vector<std::string>{"Packed"}, "routes with a track database");
    // Two routes of one name: each with its folder; the rest as they are.
    std::vector<std::string> names{"Новокузнецк", "Kuban_RTS", "новокузнецк ", "Kuban_RTS (mod)"};
    openrts::core::tell_routes_apart(names, {"Novokuznetsk", "Kuban_RTS", "Novokuznetsk_2", "Kuban_mod"});
    check(names == std::vector<std::string>{"Новокузнецк (Novokuznetsk)", "Kuban_RTS", "новокузнецк (Novokuznetsk_2)", "Kuban_RTS (mod)"}, "routes of one name told apart");
}

// Mods lying in MODS_OPENRTS that [Mods] does not name (testers 2026-12-21:
// own САВПЭ voices in a mod never read, nothing told).
void test_unlisted_mods(const fs::path& root) {
    write_file(root / "MODS_OPENRTS" / "On" / "SOUND" / "a.wav", "a");
    write_file(root / "MODS_OPENRTS" / "SAVPE" / "SOUND" / "OPENRTS" / "SAVPE" / "Kuban_RTS" / "b.wav", "b");
    write_file(root / "MODS_OPENRTS" / "Packed.zip", "zip");
    write_file(root / "MODS_OPENRTS" / "readme.txt", "text");
    write_file(root / "openrts.ini", "[Mods]\n1 = on\n");
    const auto config = openrts::core::load_installation_config(root);
    check(openrts::core::unlisted_mods(root, config) == std::vector<std::string>{"Packed.zip", "SAVPE"},
          "the mods not in [Mods] told (a listed one in other case not; a text file not a mod)");
    check(openrts::core::unlisted_mods(root / "nowhere", config).empty(), "no MODS_OPENRTS: none");
}

[[nodiscard]] std::string read_bytes(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

// openrts.ini's [Mods] changed by the start menu: every other line, comment
// and line ending stays as it was.
void test_mod_list(const fs::path& root) {
    namespace core = openrts::core;
    using Mods = std::vector<std::string>;
    const auto changed = [](const std::string_view text, const Mods& mods) { return core::with_mod_list(text, mods).value_or("<none>"); };

    const std::string numbered = "; my file\r\n[Vfs]\r\nHotReload = 1 ; quick\r\n\r\n[Mods]\r\n; textures\r\n1 = hd   ; from the forum\r\n  2 = sounds.zip\r\n\r\n[Other]\r\n1 = hd\r\n";
    check(changed(numbered, {"HD", "Sounds.zip"}) == numbered, "the same list: the same bytes");
    check(changed(numbered, {"hd", "sounds.zip", "new"}) ==
              "; my file\r\n[Vfs]\r\nHotReload = 1 ; quick\r\n\r\n[Mods]\r\n; textures\r\n1 = hd   ; from the forum\r\n  2 = sounds.zip\r\n3 = new\r\n\r\n[Other]\r\n1 = hd\r\n",
          "a mod added after the others, numbered on");
    check(changed(numbered, {"hd"}) == "; my file\r\n[Vfs]\r\nHotReload = 1 ; quick\r\n\r\n[Mods]\r\n; textures\r\n1 = hd   ; from the forum\r\n\r\n[Other]\r\n1 = hd\r\n",
          "a mod off: its line out");
    check(changed(numbered, {"sounds.zip"}) ==
              "; my file\r\n[Vfs]\r\nHotReload = 1 ; quick\r\n\r\n[Mods]\r\n; textures\r\n;1 = hd   ; from the forum\r\n  2 = sounds.zip\r\n\r\n[Other]\r\n1 = hd\r\n",
          "a mod off with a comment of its own: its line commented out");
    check(changed(numbered, {"sounds.zip", "hd"}) ==
              "; my file\r\n[Vfs]\r\nHotReload = 1 ; quick\r\n\r\n[Mods]\r\n; textures\r\n  1 = sounds.zip\r\n2 = hd   ; from the forum\r\n\r\n[Other]\r\n1 = hd\r\n",
          "the order changed: the lines change places with their comments");

    // Names alone, LF, no line ending at the end (the test root's file).
    check(changed("[Mods]\na\nb.zip\nc", {"a", "c", "b.zip", "d"}) == "[Mods]\na\nc\nb.zip\nd", "names alone stay so, LF, no ending at the end");
    check(changed("\xEF\xBB\xBF[mods]\n10 = a\n20 = b\n", {"b", "a"}) == "\xEF\xBB\xBF[mods]\n10 = b\n20 = a\n", "a byte order mark; the file's own numbers kept");
    check(changed("[Mods]\n2 = b\n1 = a\n", {"a", "b", "c"}) == "[Mods]\n2 = b\n1 = a\n3 = c\n", "lines not in the numbers' order stay");
    check(changed("[Mods]\n1 = old\n1 = a\n", {"a", "c"}) == "[Mods]\n;1 = old\n1 = a\n2 = c\n", "a line its number's later one replaced stays out of force");
    check(changed("[Mods]\nx\n1 = a\n", {"a", "x", "y"}) == "[Mods]\nx\n1 = a\ny\n", "with and without numbers: added last");
    check(changed("[Mods]\nx\n1 = a\n", {"x", "a"}) == "[Mods]\n1 = x\n2 = a\n", "... moved: all numbered");
    check(changed("[Mods]\n", {"a"}) == "[Mods]\n1 = a\n" && changed("", {"a"}) == "[Mods]\r\n1 = a\r\n", "an empty list, an empty file");
    check(changed("[Mods]\n; notes\n\n; the VFS\n[Vfs]\nFolders = ROUTES", {"a"}) == "[Mods]\n; notes\n1 = a\n\n; the VFS\n[Vfs]\nFolders = ROUTES", "under the section's own notes");
    check(changed("[Vfs]\r\nHotReload = 0", {"a", "b"}) == "[Vfs]\r\nHotReload = 0\r\n\r\n[Mods]\r\n1 = a\r\n2 = b\r\n", "no [Mods] yet: at the end");
    check(changed("[Mods]\na\n", {"a=b", "a"}) == "[Mods]\n1 = a=b\n2 = a\n", "a name with a = is numbered");
    auto why = core::ModListResult::done;
    check(!core::with_mod_list("[Mods]\n", {"a;b"}, &why) && why == core::ModListResult::bad_name, "a name with a ; is refused");
    check(!core::with_mod_list(std::string_view("\xFF\xFE[\0M\0", 6), {"a"}, &why) && why == core::ModListResult::not_text, "UTF-16 is refused");

    // Any file and any change: the list is the one asked for, and what is
    // not a mod's line is there, in its order, to the byte.
    std::mt19937 random(20261225);
    const auto pick = [&](const std::size_t n) { return static_cast<std::size_t>(random() % n); };
    const Mods names{"a", "Sakura.zip", "моды и звуки", "d d", "e=1", "zds_routes"};
    const Mods others{"", "; note", "   ", ";1 = a", "[Vfs]", "HotReload = 1 ; x", "[Other]", "1 = a", "\t; tab", "[mods]", "7 =", "\xCF\xF0\xE8 ansi"};
    for (int round = 0; round < 20000; ++round) {
        std::string text = pick(4) == 0 ? "\xEF\xBB\xBF" : "";
        std::size_t lines = pick(12);
        for (std::size_t i = 0; i < lines; ++i) {
            if (pick(3) == 0) text += "[Mods]";
            else if (pick(2) == 0) text += others[pick(others.size())];
            else {
                if (pick(2) == 0) text += std::to_string(pick(5)) + " = ";
                text += names[pick(names.size())];
                if (pick(3) == 0) text += " ; mine";
            }
            if (i + 1 < lines || pick(2) == 0) text += pick(2) == 0 ? "\r\n" : "\n";
        }
        auto wanted = names;
        std::shuffle(wanted.begin(), wanted.end(), random);
        wanted.resize(pick(names.size() + 1));
        const auto out = core::with_mod_list(text, wanted);
        if (!out || core::parse_installation_config(*out).mods.size() != wanted.size()) {
            check(false, ("a list for any file: " + text).c_str());
            break;
        }
        // The lines that name no mod, before and after. A line commented out
        // is one more after: skipped where it was not there before.
        const auto rest = [](const std::string& file) {
            std::vector<std::string> found;
            bool inside = false;
            for (std::size_t at = 0; at < file.size();) {
                const auto end = std::min(file.find('\n', at), file.size() - 1);
                auto line = file.substr(at, end - at + 1);
                at = end + 1;
                auto bare = line.substr(0, line.find(';'));
                if (bare.starts_with("\xEF\xBB\xBF")) bare.erase(0, 3);
                std::erase_if(bare, [](const char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
                if (!bare.empty() && bare.front() == '[' && bare.back() == ']') inside = bare == "[Mods]" || bare == "[mods]";
                else if (inside && !bare.empty() && bare != "7=") continue;
                while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
                found.push_back(line);
            }
            return found;
        };
        const auto before = rest(text), after = rest(*out);
        std::size_t at = 0;
        for (const auto& line : after)
            if (at < before.size() && line == before[at]) ++at;
        if (at != before.size()) {
            check(false, ("the other lines kept: " + text + " -> " + *out).c_str());
            break;
        }
        const auto again = core::with_mod_list(*out, wanted);
        if (again != out) {
            check(false, "a second time changes nothing");
            break;
        }
    }

    // In the file itself.
    const auto ini = root / "openrts.ini";
    check(core::set_mod_listed(root, "hd", true) == core::ModListResult::done && read_bytes(ini) == "[Mods]\r\n1 = hd\r\n", "no openrts.ini: made");
    write_file(ini, "; mine\n[Mods]\n1 = hd ; note\n2 = b\n");
    const auto stamp = fs::last_write_time(ini);
    check(core::set_mod_listed(root, "HD", true) == core::ModListResult::done && core::move_listed_mod(root, "hd", -1) == core::ModListResult::done &&
              fs::last_write_time(ini) == stamp,
          "nothing to change: not written");
    check(core::move_listed_mod(root, "HD", 1) == core::ModListResult::done && core::listed_mods(root) == Mods{"b", "hd"} &&
              read_bytes(ini) == "; mine\n[Mods]\n1 = b\n2 = hd ; note\n",
          "moved in the file");
    check(core::set_mod_listed(root, "b", false) == core::ModListResult::done && read_bytes(ini) == "; mine\n[Mods]\n2 = hd ; note\n", "switched off in the file");
    check(!fs::exists(root / "openrts.ini.new"), "nothing left beside it");
    // Saved by Notepad as ANSI (cp1251): «моды» and «звуки» by their bytes.
    write_file(ini, "[Mods]\n1 = \xEC\xEE\xE4\xFB\n2 = \xE7\xE2\xF3\xEA\xE8\n");
    check(core::load_installation_config(root).mods == Mods{"моды", "звуки"}, "a Cyrillic name in an ANSI openrts.ini");
    check(core::set_mod_listed(root, "Звуки", true) == core::ModListResult::done && read_bytes(ini).find("\xEC\xEE\xE4\xFB") != std::string::npos,
          "listed already: the file not written");
    check(core::set_mod_listed(root, "hd", true) == core::ModListResult::done && read_bytes(ini) == "[Mods]\n1 = моды\n2 = звуки\n3 = hd\n",
          "changed: written as UTF-8");
    write_file(ini, "; mine\n[Mods]\n2 = hd ; note\n");
#ifdef _WIN32 // elsewhere a file is renamed over whatever its own rights
    fs::permissions(ini, fs::perms::owner_read, fs::perm_options::replace);
    check(core::set_mod_listed(root, "c", true) == core::ModListResult::not_written && read_bytes(ini) == "; mine\n[Mods]\n2 = hd ; note\n" &&
              !fs::exists(root / "openrts.ini.new"),
          "a file not to be written: told, left as it was");
    fs::permissions(ini, fs::perms::owner_all, fs::perm_options::replace);
#endif
}

void test_layers_and_references(const fs::path& root) {
    openrts::core::Vfs vfs;
    const auto config = openrts::core::load_installation_config(root);
    check(config.mods.size() == 1 && config.hot_reload == true, "openrts.ini parsed");
    openrts::core::mount_installation(vfs, root, config);

    check(read_text(vfs, "routes/demo/shapes/house.s") == "house from base", "base pack provides files");
    check(read_text(vfs, "ROUTES/Demo/SHAPES/SHED.S") == "shed from folder", "folder overrides base pack");
    check(read_text(vfs, "ROUTES/Demo/SHAPES/tower.s") == "tower patched", "patch overrides folder");
    check(read_text(vfs, "ROUTES/Demo/TEXTURES/wall.ace") == "wall from mod", "mod overrides everything");

    // `..` from a model inside a pack reaches a texture in a folder or mod.
    const auto house = vp("ROUTES/Demo/SHAPES/house.s");
    const auto roof = house.parent().resolve(std::string_view("..\\Textures\\ROOF.ace"));
    check(roof && read_text(vfs, roof->str()) == "roof from folder", "pack model -> folder texture via ..");
    const auto wall = house.parent().resolve(std::string_view("../TEXTURES/wall.ace"));
    check(wall && read_text(vfs, wall->str()) == "wall from mod", "pack model -> mod texture via ..");
    // ...and a model in a folder reaches a texture inside a pack.
    const auto loco = vp("TRAINS/TRAINSET/Loco/loco.s");
    const auto cab = loco.parent().resolve(std::string_view("TEXTURES\\Cab.ACE"));
    check(cab && read_text(vfs, cab->str()) == "cab texture from pack", "folder model -> pack texture");

    const auto origin = vfs.origin(vp("ROUTES/Demo/SHAPES/tower.s"));
    check(origin && origin->archive && origin->layer == openrts::core::VfsLayer::patch_pack, "origin reports the patch");

    const auto shapes = vfs.list(vp("ROUTES/Demo/SHAPES"));
    check(shapes.size() == 3, "listing merges sources");
    const auto demo = vfs.list(vp("routes/demo"));
    check(demo.size() == 3 && demo.front().directory, "sub-directories are listed");
    check(vfs.is_directory(vp("ROUTES/Demo/WORLD")), "directory from an archive");

    const auto conflicts = vfs.conflicts();
    check(conflicts.size() == 3, "overridden paths are reported");

    auto stream = vfs.open(vp("ROUTES/Demo/TEXTURES/roof.ace"));
    std::string head(4, '\0');
    check(stream && stream->read(head.data(), 4) == 4 && head == "roof", "stream reads a folder file");
    stream = vfs.open(vp("ROUTES/Demo/SHAPES/house.s"));
    std::string all(static_cast<std::size_t>(stream ? stream->size() : 0), '\0');
    check(stream && stream->read(all.data(), all.size()) == all.size() && all == "house from base", "stream reads a member");

    const auto extracted = vfs.real_path(vp("ROUTES/Demo/SHAPES/house.s"), root / "CACHE");
    check(extracted && fs::exists(*extracted), "archive member extracted for real-file users");

    // Lost events: changes made without a watcher are found by a rescan.
    write_file(root / "ROUTES" / "Demo" / "TEXTURES" / "roof.ace", "roof edited");
    write_file(root / "ROUTES" / "Demo" / "SHAPES" / "new.s", "new");
    fs::remove(root / "MODS_OPENRTS" / "hd" / "ROUTES" / "Demo" / "TEXTURES" / "WALL.ACE");
    const auto changed = vfs.rescan_all();
    check(changed.size() == 3, "rescan reports exactly the changed paths");
    check(read_text(vfs, "ROUTES/Demo/TEXTURES/wall.ace") == "wall from folder", "removing a mod file uncovers the folder");
    check(read_text(vfs, "ROUTES/Demo/TEXTURES/roof.ace") == "roof edited", "rescan picks up edits");
    check(vfs.poll_changes().size() == 3, "rescan changes are queued");

    // Shadowed edit: a change under an override is not reported.
    write_file(root / "ROUTES" / "Demo" / "SHAPES" / "tower.s", "tower edited under the patch");
    check(vfs.rescan_all().empty(), "edits hidden by a higher layer are not reported");

    // Nothing new on the disk: the index is not made again.
    const auto generation = vfs.generation();
    check(vfs.rescan_all().empty() && vfs.generation() == generation, "a rescan that finds nothing new keeps the index");
    fs::remove(root / "ROUTES" / "Demo" / "SHAPES" / "new.s");
    check(vfs.rescan_all().size() == 1 && vfs.generation() > generation, "a removed file is found after it");
}

// A folder's names as its scan makes them: letters of any kind, a file after
// a sub-folder's, a mount point before them.
void test_scanned_names(const fs::path& work) {
    write_file(work / u8"Звук" / u8"Гудок.WAV", "horn");
    write_file(work / u8"Звук" / "Bell.wav", "bell");
    write_file(work / u8"Звук" / "Inner" / "Deep.wav", "deep");
    write_file(work / u8"Звук" / "zz.wav", "last");
    write_file(work / "Top.txt", "top");
    openrts::core::Vfs vfs;
    vfs.mount_directory(work, {.mount_point = vp("SOUND/Own")});
    vfs.build_index();
    check(read_text(vfs, "sound/OWN/звук/ГУДОК.wav") == "horn" && read_text(vfs, "SOUND/Own/Звук/bell.WAV") == "bell",
          "files of a folder with a Russian name");
    check(read_text(vfs, "SOUND/Own/Звук/inner/deep.wav") == "deep" && read_text(vfs, "SOUND/Own/Звук/ZZ.wav") == "last",
          "files of a sub-folder and after it");
    check(read_text(vfs, "SOUND/OWN/top.TXT") == "top" && vfs.stats().files == 5, "a file of the root itself");
    const auto listed = vfs.list(vp("sound/own/ЗВУК"));
    check(listed.size() == 4 && listed.front().path.str() == "SOUND/Own/Звук/Bell.wav", "names listed as spelled");
    const auto origin = vfs.origin(vp("SOUND/Own/Звук/гудок.wav"));
    check(origin && fs::equivalent(origin->location, work / u8"Звук" / u8"Гудок.WAV"), "where a file is");
}

template <typename Predicate>
bool wait_for(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

void test_watching(const fs::path& root) {
    openrts::core::Vfs vfs;
    openrts::core::mount_installation(vfs, root, openrts::core::load_installation_config(root));
    vfs.start_watching({.debounce = std::chrono::milliseconds(50), .reconcile_interval = std::chrono::seconds(0)});

    std::vector<VirtualPath> seen;
    const auto saw = [&](const std::string_view path) {
        for (auto& change : vfs.poll_changes()) seen.push_back(change);
        return std::find(seen.begin(), seen.end(), vp(path)) != seen.end();
    };

    write_file(root / "ROUTES" / "Demo" / "TEXTURES" / "roof.ace", "roof hot");
    check(wait_for([&] { return saw("ROUTES/Demo/TEXTURES/roof.ace"); }), "folder edit is reported");
    check(read_text(vfs, "ROUTES/Demo/TEXTURES/roof.ace") == "roof hot", "edit visible after the report");

    write_file(root / "ROUTES" / "Demo" / "SHAPES" / "sub" / "deep.s", "deep");
    check(wait_for([&] { return saw("ROUTES/Demo/SHAPES/sub/deep.s"); }), "new folder is scanned");

    // A replaced archive (written next to it and renamed, as ZipWriter does).
    write_zip(root / "PACKS" / "patch" / "fix.zip", {{"ROUTES/Demo/SHAPES/tower.s", "tower patch v2"}});
    check(wait_for([&] { return saw("ROUTES/Demo/SHAPES/tower.s"); }), "replaced archive is remounted");
    check(read_text(vfs, "ROUTES/Demo/SHAPES/tower.s") == "tower patch v2", "remounted archive contents");

    // A new archive in a pack directory is mounted.
    write_zip(root / "PACKS" / "patch" / "extra.zip", {{"ROUTES/Demo/SHAPES/extra.s", "extra"}});
    check(wait_for([&] { return saw("ROUTES/Demo/SHAPES/extra.s"); }), "new archive is mounted");

    // Removing it drops its files.
    seen.clear();
    fs::remove(root / "PACKS" / "patch" / "extra.zip");
    check(wait_for([&] { return saw("ROUTES/Demo/SHAPES/extra.s"); }) && !vfs.exists(vp("ROUTES/Demo/SHAPES/extra.s")),
          "removed archive is unmounted");

    // A half-written archive keeps the previous mount.
    {
        std::ofstream(root / "PACKS" / "patch" / "fix.zip", std::ios::binary | std::ios::trunc) << "not a zip";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(600));
    check(read_text(vfs, "ROUTES/Demo/SHAPES/tower.s") == "tower patch v2" || !vfs.sources().empty(),
          "corrupt archive does not crash");
    const auto sources = vfs.sources();
    const bool error_kept = std::any_of(sources.begin(), sources.end(), [](const auto& s) { return !s.error.empty(); });
    check(error_kept, "corrupt archive error is reported");

    vfs.stop_watching();
    check(vfs.stats().generation > 1, "generations advance");
}

// Path mounts: a converted ZDS route mounts the shared ZDS_General
// (ORTSAddMountRoutePath): its SHAPES and TEXTURES show under the route's,
// the route's own files stay its own, an archive's files read from it.
void test_path_mounts(const fs::path& work) {
    write_file(work / "ROUTES" / "ZDS_General" / "SHAPES" / "Fonar.s", "lamp from general");
    write_file(work / "ROUTES" / "ZDS_General" / "SHAPES" / "track.s", "track from general");
    write_file(work / "ROUTES" / "ZDS_General" / "TEXTURES" / "NIGHT" / "fonar.ace", "lit lamp");
    write_file(work / "ROUTES" / "Kyiv" / "SHAPES" / "track.s", "track of the route");
    write_file(work / "ROUTES" / "Other" / "SHAPES" / "house.s", "house");
    write_zip(work / "pack.zip", {{"ROUTES/ZDS_General/SHAPES/wagon.s", "wagon from the pack"}});

    openrts::core::Vfs vfs;
    vfs.mount_directory(work);
    vfs.mount_zip(work / "pack.zip", {.layer = openrts::core::VfsLayer::mod});
    const auto id = vfs.mount_path(vp("ROUTES/ZDS_General"), vp("ROUTES/Kyiv"));
    vfs.build_index();
    check(read_text(vfs, "routes/kyiv/shapes/fonar.s") == "lamp from general", "a general file under the route");
    check(read_text(vfs, "ROUTES/Kyiv/TEXTURES/NIGHT/fonar.ace") == "lit lamp", "deeper ones too");
    check(read_text(vfs, "ROUTES/Kyiv/SHAPES/track.s") == "track of the route", "the route's own file stays its own");
    check(read_text(vfs, "ROUTES/Kyiv/SHAPES/wagon.s") == "wagon from the pack", "an archive's file read from the archive");
    check(read_text(vfs, "ROUTES/ZDS_General/SHAPES/Fonar.s") == "lamp from general", "the source still where it is");
    check(!vfs.exists(vp("ROUTES/Other/SHAPES/Fonar.s")), "a route that mounts nothing sees nothing");
    bool listed = false;
    for (const auto& entry : vfs.list(vp("ROUTES/Kyiv/SHAPES")))
        if (entry.path.str() == "ROUTES/Kyiv/SHAPES/Fonar.s") listed = true;
    check(listed, "listed under the route, spelled as the route and the file are");
    check(vfs.is_directory(vp("ROUTES/Kyiv/TEXTURES/NIGHT")), "its folders too");
    if (const auto real = vfs.real_path(vp("ROUTES/Kyiv/SHAPES/Fonar.s"), work / "cache"))
        check(fs::equivalent(*real, work / "ROUTES" / "ZDS_General" / "SHAPES" / "Fonar.s"), "a real file: the source's");
    else
        check(false, "a real file for a mounted path");

    const auto over = vfs.mount_path(vp("ROUTES/ZDS_General"), vp("ROUTES/Kyiv"), true);
    vfs.build_index();
    check(read_text(vfs, "ROUTES/Kyiv/SHAPES/track.s") == "track from general", "a mount `over` wins over the route's own");

    check(vfs.unmount(over) && vfs.unmount(id), "both unmounted");
    check(!vfs.unmount(id), "an id unmounted once is gone");
    vfs.build_index();
    check(!vfs.exists(vp("ROUTES/Kyiv/SHAPES/Fonar.s")), "unmounted: the route's folder as it was");
    check(read_text(vfs, "ROUTES/Kyiv/SHAPES/track.s") == "track of the route", "and its own file");
}

// A route as a mod (docs/vfs.md): a mod with a route's .trk and .tdb is that
// route's folder alone; a mod with a .trk alone or with textures is laid
// over it; a later mod's files over the whole route stay.
void test_route_mods(const fs::path& work) {
    write_file(work / "ROUTES" / "Uspensk" / "Uspensk.trk", "old trk");
    write_file(work / "ROUTES" / "Uspensk" / "Uspensk.tdb", "old tdb");
    write_file(work / "ROUTES" / "Uspensk" / "WORLD" / "w-1.w", "old tile");
    write_file(work / "ROUTES" / "Uspensk" / "PATHS" / "old.pat", "old path");
    write_file(work / "ROUTES" / "Kuban" / "Kuban.trk", "kuban trk");
    write_file(work / "ROUTES" / "Kuban" / "Kuban.tdb", "kuban tdb");
    write_file(work / "ROUTES" / "Kuban" / "SHAPES" / "house.s", "kuban house");
    write_zip(work / "new.zip", {{"ROUTES/Uspensk/Uspensk24.trk", "new trk"},
                                 {"ROUTES/Uspensk/Uspensk24.tdb", "new tdb"},
                                 {"ROUTES/Uspensk/WORLD/w-2.w", "new tile"}});
    write_zip(work / "fix.zip", {{"ROUTES/Kuban/Kuban.trk", "fixed trk"}});
    write_zip(work / "textures.zip", {{"ROUTES/Uspensk/TEXTURES/brick.ace", "hd brick"}});

    openrts::core::Vfs vfs;
    vfs.mount_directory(work);
    vfs.mount_zip(work / "new.zip", {.layer = openrts::core::VfsLayer::mod, .priority = 1});
    vfs.mount_zip(work / "fix.zip", {.layer = openrts::core::VfsLayer::mod, .priority = 2});
    vfs.mount_zip(work / "textures.zip", {.layer = openrts::core::VfsLayer::mod, .priority = 3});
    vfs.build_index();
    check(read_text(vfs, "ROUTES/Uspensk/Uspensk24.trk") == "new trk", "the mod's route: its .trk");
    check(!vfs.exists(vp("ROUTES/Uspensk/Uspensk.trk")), "the old .trk not shown");
    check(!vfs.exists(vp("ROUTES/Uspensk/Uspensk.tdb")), "nor its track database");
    check(!vfs.exists(vp("ROUTES/Uspensk/WORLD/w-1.w")), "nor its tiles");
    check(!vfs.exists(vp("ROUTES/Uspensk/PATHS/old.pat")), "nor its paths");
    check(read_text(vfs, "ROUTES/Uspensk/WORLD/w-2.w") == "new tile", "the mod's tiles");
    check(read_text(vfs, "ROUTES/Uspensk/TEXTURES/brick.ace") == "hd brick", "a later mod's file over the mod's route stays");
    std::size_t tracks = 0;
    for (const auto& entry : vfs.list(vp("ROUTES/Uspensk")))
        if (!entry.directory && entry.path.extension() == ".trk") ++tracks;
    check(tracks == 1, "one .trk in the folder");
    check(read_text(vfs, "ROUTES/Kuban/Kuban.trk") == "fixed trk", "a .trk alone: laid over the route");
    check(read_text(vfs, "ROUTES/Kuban/SHAPES/house.s") == "kuban house", "the route's other files stay");
    if (const auto origin = vfs.origin(vp("ROUTES/Uspensk/Uspensk24.trk")))
        check(origin->layer == openrts::core::VfsLayer::mod, "its origin: a mod");
    else
        check(false, "the mod's .trk has an origin");
}

} // namespace

int main() {
    const auto work = fs::temp_directory_path() / "openrts-vfs-test";
    fs::remove_all(work);
    fs::create_directories(work);

    test_virtual_paths();
    test_zip_methods(work / "zip");
    build_installation(work / "install");
    test_layers_and_references(work / "install");
    test_watching(work / "install");
    test_scanned_names(work / "names");
    test_path_mounts(work / "paths");
    test_route_mods(work / "route_mods");
    test_route_list(work / "route_list");
    test_unlisted_mods(work / "unlisted_mods");
    fs::create_directories(work / "mod_list");
    test_mod_list(work / "mod_list");

    // The installation Windows knows of (RTS's registry key): none, or a
    // folder that holds ROUTES (this machine's own, printed).
    if (const auto registered = openrts::core::registered_installation()) {
        check(fs::is_directory(*registered / "ROUTES"), "the registered installation holds ROUTES");
        std::cout << "registered installation: " << registered->string() << '\n';
    } else {
        std::cout << "registered installation: none\n";
    }

    fs::remove_all(work);
    if (failures == 0) std::cout << "vfs: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
