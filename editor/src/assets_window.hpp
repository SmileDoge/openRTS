#pragma once

// The editor's Assets window (stage 1.11): the game's files as the VFS
// sees them, a folder at a time, each file with the layer and the source
// it comes from (a folder of the installation, a pack, a mod).

#include <openrts/core/vfs.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace openrts::editor {

struct AssetsBrowser {
    core::VirtualPath folder; // shown; the root at first
    char filter[128]{};
    // The folder's listing as last read (again when the VFS changes).
    struct Row {
        core::VfsEntry entry;
        std::string source; // the layer and the source's name
    };
    std::vector<Row> rows;
    core::VirtualPath listed;
    std::uint64_t listed_generation = ~std::uint64_t{0};
    const core::Vfs* listed_vfs = nullptr;
    int chosen = -1;
};

void draw_assets_window(const char* title, bool* open, AssetsBrowser& browser, const core::Vfs* vfs);

} // namespace openrts::editor
