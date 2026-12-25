#pragma once

// Which of a project's files use which (docs/editor.md, "Asset references"):
// the references are paths, so they are read out of the files: openRTS's own
// (scenes, materials, terrain, track pieces, glTF and GLB, .openrts, .rml and
// .rcss, project.json5), which a move rewrites (move.hpp), and MSTS's carried
// in Content (.s, .w, .t, .trk, .env, .sms, .dat ...), which are read only.
//
// A file is called by its source's name, as the build calls it: its path in
// Content ("SHAPES/box.s"), "Scenes/..." for a scene, "Terrain/..." for a
// terrain tile, and "project.json5".

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <openrts/core/virtual_path.hpp>
#include <openrts/project/project.hpp>

namespace openrts::scene {
class Scene;
}

namespace openrts::project {

// Where the game looks for a name, in this order.
enum class LookIn : std::uint8_t {
    content,              // the route's folder
    shapes,               // SHAPES, GLOBAL/SHAPES, then (a path with a folder) the route's folder
    textures,             // TEXTURES, GLOBAL/TEXTURES
    terrain_textures,     // TERRTEX
    environments,         // ENVFILES
    environment_textures, // ENVFILES/TEXTURES, GLOBAL/TEXTURES
    sounds,               // the file's folder, SOUND, GLOBAL/SOUND
    beside,               // the file's folder
    shape_images,         // a shape's image: TEXTURES, GLOBAL/TEXTURES, the shape's folder, its TEXTURES, the one beside it
};

// How the name stands in the file.
enum class Written : std::uint8_t {
    binary, // not in a text: read only
    json5,  // a JSON5 (JSON) string
    uri,    // the same, percent-encoded (glTF)
    msts,   // a word or a "quoted" one of an MSTS text
    markup, // the same in .rml and .rcss
};

struct Reference {
    std::string text; // the name as the file means it (its escapes read)
    LookIn look = LookIn::content;
    Written written = Written::binary;
    std::string what;          // the field: "Model", "base_color", "images[0]"
    std::uint64_t object = 0;  // a scene's: the object's id (a .w's: its UiD)
    std::string object_name;
    int line = 0;              // 1 the first; 0 when not in a text
    std::uint32_t begin = 0, end = 0; // its bytes in the text, quotes with it
};

struct FileReferences {
    std::string file; // the source's name
    bool own = false; // openRTS's: a move rewrites it; MSTS's (and scripts): listed only
    std::vector<Reference> references;
    std::string error; // it did not read: no references known
};

// Whether files of this name are read for references, and whether a move
// rewrites them.
[[nodiscard]] bool holds_references(std::string_view file);
[[nodiscard]] bool own_references(std::string_view file);

// The references of one file. A terrain tile .t reads its files from
// `folder` (the others nothing but `bytes`).
[[nodiscard]] FileReferences read_references(std::string file, std::string_view bytes, const std::filesystem::path& folder = {});
// A scene as it is in memory: its names' places in the text are not known.
[[nodiscard]] FileReferences scene_references(std::string file, const scene::Scene& scene);

// The names in a scene in memory given anew: `name` is asked for each a
// move rewrites (where it is looked for, as it is written, its object's
// id), nullopt leaves it. Returns the ids of the objects changed.
std::vector<std::uint64_t> rename_in_scene(scene::Scene& scene,
                                           const std::function<std::optional<std::string>(LookIn, const std::string&, std::uint64_t)>& name);

// The file's bytes with its references (as read_references gives them, in
// their order) saying `texts` instead, where one is given: the names alone
// change, every other byte stays. nullopt with `error` when that cannot be
// done (read only, not the text it was).
[[nodiscard]] std::optional<std::string> rewrite_references(std::string_view file, std::string_view bytes,
                                                            const std::vector<std::optional<std::string>>& texts, std::string& error);

// What a reference leads to.
struct Found {
    enum class Where : std::uint8_t { missing, content, game } where = Where::missing;
    std::string path; // Content's: its source's name as the disk has it; the game's: "GLOBAL/SHAPES/x.s"; missing: as written
    bool operator==(const Found&) const = default;
};

// Content's files by their names in any case: what a reference is looked up
// in. A move asks the same of the files as they will be.
class ContentFiles {
public:
    // Whether the installation has a file ("GLOBAL/...", "ROUTES/<mount>/...").
    using InGame = std::function<bool(const core::VirtualPath&)>;

    ContentFiles() = default;
    ContentFiles(std::string route, std::vector<std::string> mounts, InGame in_game)
        : route_(std::move(route)), mounts_(std::move(mounts)), in_game_(std::move(in_game)) {}

    void add(const std::string& path);
    void remove(const std::string& path);
    // The file's name as the disk has it; nullopt: not there.
    [[nodiscard]] std::optional<std::string> spelled(std::string_view path) const;
    [[nodiscard]] bool has(const std::string_view path) const { return spelled(path).has_value(); }
    [[nodiscard]] std::size_t size() const noexcept { return files_.size(); }
    [[nodiscard]] const std::map<std::string, std::string>& all() const noexcept { return files_; } // by the folded name

    // Where a name of `file` leads.
    [[nodiscard]] Found find(std::string_view file, LookIn look, std::string_view text) const;
    // The places it is looked for, in order: {the source's name or the
    // game's path, whether it is the game's}.
    [[nodiscard]] std::vector<std::pair<std::string, bool>> places(std::string_view file, LookIn look, std::string_view text) const;

    // The files that belong to `path` by its name alone (no reference says
    // so) and go where it goes: a shape's .sd, .openrts and material, an
    // image's material and its season's and night's variants, the import
    // settings.
    [[nodiscard]] std::vector<std::string> belongings(std::string_view path) const;
    // The other way round: whose belonging `path` is.
    [[nodiscard]] std::vector<std::string> owners(std::string_view path) const;

private:
    std::string route_;
    std::vector<std::string> mounts_;
    InGame in_game_;
    std::map<std::string, std::string> files_;
};

struct ScanOptions {
    ContentFiles::InGame in_game; // asked on the caller's thread
    // Files the editor holds changed and not saved, read by it: these
    // instead of the disk's.
    std::vector<FileReferences> unsaved;
    unsigned jobs = 4;
    const std::atomic<bool>* cancel = nullptr;
};

// Every file of a project with what it names, and who names each.
class References {
public:
    // One file's reference, with where it leads.
    struct Use {
        const FileReferences* file = nullptr;
        const Reference* reference = nullptr;
        const Found* found = nullptr;
    };

    // The project's files read; those of `before` whose size and time are
    // the same are taken from it. Null when cancelled.
    [[nodiscard]] static std::shared_ptr<const References> scan(const Project& project, const ScanOptions& options,
                                                                const References* before = nullptr);

    // «Что ему нужно»: the file's own references, as they stand in it.
    [[nodiscard]] std::vector<Use> needs(std::string_view path) const;
    // «Где используется»: every reference that leads to it, by file. `game`:
    // the path is an installation's file ("GLOBAL/SHAPES/x.s").
    [[nodiscard]] std::vector<Use> used_by(std::string_view path, bool game = false) const;
    // Content's files, and the installation's ones referred to, of this file
    // name in any case.
    [[nodiscard]] std::vector<Found> named(std::string_view file_name) const;
    // The file's reading (its error); null when it holds none.
    [[nodiscard]] const FileReferences* file(std::string_view path) const;
    [[nodiscard]] const ContentFiles& content() const noexcept { return content_; }
    // Every file with references, by its name.
    [[nodiscard]] std::vector<const FileReferences*> files() const;
    // References that lead nowhere.
    [[nodiscard]] std::size_t missing() const noexcept { return missing_; }

private:
    struct Entry {
        std::shared_ptr<const FileReferences> read;
        std::uintmax_t size = 0;
        std::int64_t time = 0;
        bool unsaved = false;
        std::vector<std::uint32_t> found; // per reference, in found_
    };
    std::vector<Entry> entries_;
    std::unordered_map<std::string, std::uint32_t> by_name_; // folded
    std::vector<Found> found_;
    std::unordered_map<std::string, std::vector<std::pair<std::uint32_t, std::uint32_t>>> users_; // by the file led to (user_key): entry, reference
    ContentFiles content_;
    std::size_t missing_ = 0;
};

// Where a source is on the disk.
[[nodiscard]] std::filesystem::path source_file(const Project& project, std::string_view source);

} // namespace openrts::project
