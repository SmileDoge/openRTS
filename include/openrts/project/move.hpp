#pragma once

// Moving and renaming a project's files with the references to them
// (docs/editor.md, "Moving assets"). First everything is worked out and
// nothing written (plan_move): the files that go, with what belongs to them
// by its name, every openRTS file whose references change with its bytes
// before and after, the MSTS files whose references will no longer lead
// there (listed, never changed). Then it is done whole or not at all
// (apply_move): written beside, noted in Library/, replaced; a failure puts
// back what was replaced, a program killed midway is put back when the
// project is opened (recover_move). Nothing is written outside the project.

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <openrts/project/project.hpp>
#include <openrts/project/references.hpp>

namespace openrts::project {

// A file's name in Content before and after.
struct FileMove {
    std::string from, to;
    bool operator==(const FileMove&) const = default;
};

struct FileChange {
    std::string file;          // the source's name after the move
    std::string before, after; // its bytes
    std::size_t references = 0;
    std::vector<std::pair<std::string, std::string>> names; // as written, as they will be (each pair once)
};

// A reference that is not rewritten and will lead elsewhere.
struct LeftReference {
    std::string file;
    std::string text;
    int line = 0;
    std::uint64_t object = 0;
    std::string leads_now;   // the file it leads to before the move
    std::string leads_after; // and after ("": nowhere)
};

// How names are rewritten: the files before and after, and where each goes.
class NameChange {
public:
    NameChange() = default;
    NameChange(ContentFiles before, std::vector<FileMove> moves);
    // The name a reference of `file` (its name before) must have after the
    // move; nullopt: it may stay as it is.
    [[nodiscard]] std::optional<std::string> operator()(std::string_view file, LookIn look, const std::string& text) const;
    // The file's name after the move (itself when it does not go).
    [[nodiscard]] std::string moved(const std::string& file) const;
    [[nodiscard]] const ContentFiles& before() const noexcept { return before_; }
    [[nodiscard]] const ContentFiles& after() const noexcept { return after_; }
    // A name leading to `target` from `file` (its name after the move), as
    // near to how `text` was written as can be; nullopt: none does.
    [[nodiscard]] std::optional<std::string> name_for(std::string_view file, LookIn look, const std::string& text, const Found& target) const;

private:
    ContentFiles before_, after_;
    std::map<std::string, std::string> moves_; // folded: the new name
};

struct MovePlan {
    std::vector<FileMove> files;       // those asked for first, then what goes with them
    std::size_t asked = 0;             // how many of them were asked for
    std::vector<FileChange> changes;   // openRTS's files, rewritten
    std::vector<LeftReference> left;   // MSTS's and others, not rewritten
    std::vector<std::string> warnings; // translated
    std::vector<std::string> unread;   // files whose references are not known, with why
    std::string error;                 // translated; not empty: nothing can be done
    NameChange names;                  // for what the editor holds in memory
    bool files_there = false;          // the files are at their new names already
    [[nodiscard]] bool ok() const noexcept { return error.empty(); }
};

struct MoveOptions {
    ContentFiles::InGame in_game;
    const References* known = nullptr; // an earlier reading: the files not changed since are taken from it
    // The files were moved already, by hand: only the references.
    bool files_there = false;
    // Without what goes by the name (an undo names every file itself).
    bool only_these = false;
};

// What moving `moves` (files or whole folders of Content, each a new name)
// changes. Nothing is written.
[[nodiscard]] MovePlan plan_move(const Project& project, std::vector<FileMove> moves, const MoveOptions& options = {});

// Why a file may not be called so ("" it may): translated.
[[nodiscard]] std::string why_not_name(std::string_view path);

// Files gone from Content that references still name: how many a move can
// lead elsewhere, how many it cannot (MSTS's). `gone`: their names; one
// that is back is not lost.
struct Lost {
    std::string file;
    std::size_t references = 0, left = 0;
};
[[nodiscard]] std::vector<Lost> lost_files(const References& references, const std::vector<std::string>& gone);

// Does it. False with `error` (translated): nothing is changed. A file
// changed since the plan, a new name taken meanwhile: refused before
// anything is written.
bool apply_move(const Project& project, const MovePlan& plan, std::string& error);

// The plan of taking `done` back: every file not changed since gets its
// bytes of before; one changed since (saved again) has its references
// rewritten.
[[nodiscard]] MovePlan plan_back(const Project& project, const MovePlan& done, const MoveOptions& options = {});

// A move a killed program left half done: put back as it was before it.
// What was done, translated ("" nothing to do).
[[nodiscard]] std::string recover_move(const Project& project);

// For the tests: called after each write, rename and removal of the two
// above; one that throws stands for a program killed there.
void on_move_step(std::function<void()> hook);

} // namespace openrts::project
