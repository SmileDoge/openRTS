#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace openrts::project {

// A file of the project as read. One that is there and cannot be read (another
// program holds it, a cloud folder is offline) is told from one that is not:
// taken for a missing one, what is made anew in its place would be saved over
// it.
struct FileText {
    std::optional<std::string> text; // its bytes; none: not there, or not read
    bool there = false;
    [[nodiscard]] bool unreadable() const noexcept { return there && !text; }
};

// Read whole. Another program that holds the file for a moment (a virus
// scanner, a backup) is waited for, 0.2 s at most.
[[nodiscard]] FileText read_file_text(const std::filesystem::path& file);

} // namespace openrts::project
