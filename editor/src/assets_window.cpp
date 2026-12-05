#include "assets_window.hpp"

#include <openrts/ui/text.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace openrts::editor {

using ui::tr;
using ui::trf;

namespace {

[[nodiscard]] std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

[[nodiscard]] const char* layer_name(const core::VfsLayer layer) {
    switch (layer) {
    case core::VfsLayer::base_pack: return tr("base pack");
    case core::VfsLayer::folder: return tr("installation");
    case core::VfsLayer::patch_pack: return tr("patch pack");
    case core::VfsLayer::mod: return tr("mod");
    }
    return "";
}

[[nodiscard]] std::string size_text(const std::uint64_t bytes) {
    char text[32];
    if (bytes >= 1024 * 1024) std::snprintf(text, sizeof text, "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    else if (bytes >= 1024) std::snprintf(text, sizeof text, "%.1f KB", static_cast<double>(bytes) / 1024.0);
    else std::snprintf(text, sizeof text, "%llu B", static_cast<unsigned long long>(bytes));
    return text;
}

void relist(AssetsBrowser& browser, const core::Vfs& vfs) {
    browser.rows.clear();
    browser.chosen = -1;
    auto entries = vfs.list(browser.folder);
    std::sort(entries.begin(), entries.end(), [](const core::VfsEntry& a, const core::VfsEntry& b) {
        if (a.directory != b.directory) return a.directory;
        return a.path.key() < b.path.key();
    });
    for (auto& entry : entries) {
        std::string source;
        if (!entry.directory) {
            if (const auto origin = vfs.origin(entry.path)) source = std::string(layer_name(origin->layer)) + ": " + origin->source_name;
        }
        browser.rows.push_back({std::move(entry), std::move(source)});
    }
    browser.listed = browser.folder;
    browser.listed_generation = vfs.generation();
    browser.listed_vfs = &vfs;
}

void show_in_explorer([[maybe_unused]] const std::filesystem::path& file) {
#ifdef _WIN32
    const std::wstring arguments = L"/select,\"" + file.wstring() + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
#endif
}

} // namespace

void draw_assets_window(const char* title, bool* open, AssetsBrowser& browser, const core::Vfs* vfs) {
    ImGui::SetNextWindowSize({620.0f, 320.0f}, ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(title, open)) {
        ImGui::End();
        return;
    }
    if (!vfs) {
        ImGui::TextDisabled("%s", tr("No files: the scene has no file system."));
        ImGui::End();
        return;
    }
    if (browser.listed_vfs != vfs || browser.listed.key() != browser.folder.key() || browser.listed_generation != vfs->generation())
        relist(browser, *vfs);
    // Where: a button per folder up the path.
    if (ImGui::SmallButton(tr("Root##assets_root"))) browser.folder = {};
    {
        std::string so_far;
        const std::string& path = browser.folder.str();
        std::size_t at = 0;
        while (at < path.size()) {
            const auto slash = path.find('/', at);
            const auto part = path.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
            so_far += (so_far.empty() ? "" : "/") + part;
            ImGui::SameLine();
            ImGui::TextDisabled("/");
            ImGui::SameLine();
            const std::string label = part + "##crumb" + so_far;
            if (ImGui::SmallButton(label.c_str())) {
                if (auto parsed = core::VirtualPath::parse(so_far)) browser.folder = *parsed;
            }
            if (slash == std::string::npos) break;
            at = slash + 1;
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##assets_filter", tr("Filter by name"), browser.filter, sizeof browser.filter);
    const std::string filter = lower(browser.filter);
    ImGui::TextDisabled("%s", tr("Double click: into a folder. Files from GLOBAL, TRAINS and packs are read only here."));
    if (ImGui::BeginTable("##assets_table", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("Name"), ImGuiTableColumnFlags_WidthStretch, 0.5f);
        ImGui::TableSetupColumn(tr("Size"), ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableSetupColumn(tr("From"), ImGuiTableColumnFlags_WidthStretch, 0.4f);
        ImGui::TableHeadersRow();
        std::optional<core::VirtualPath> enter;
        if (!browser.folder.empty()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::Selectable(tr(".. (up)##assets_up"), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)
                && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                enter = browser.folder.parent();
        }
        for (int i = 0; i < static_cast<int>(browser.rows.size()); ++i) {
            const auto& row = browser.rows[static_cast<std::size_t>(i)];
            const auto name = std::string(row.entry.path.filename());
            if (!filter.empty() && lower(name).find(filter) == std::string::npos) continue;
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string label = (row.entry.directory ? "[" + name + "]" : name) + "##asset" + std::to_string(i);
            if (ImGui::Selectable(label.c_str(), browser.chosen == i, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick)) {
                browser.chosen = i;
                if (row.entry.directory && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) enter = row.entry.path;
            }
            if (ImGui::BeginPopupContextItem()) {
                if (ImGui::MenuItem(tr("Copy the path"))) ImGui::SetClipboardText(row.entry.path.str().c_str());
                // A file on disk (not in a pack): its place shown.
                const auto origin = row.entry.directory ? std::nullopt : vfs->origin(row.entry.path);
                const bool on_disk = origin && !origin->archive;
                if (ImGui::MenuItem(tr("Show in Explorer"), nullptr, false, on_disk)) show_in_explorer(origin->location);
                ImGui::EndPopup();
            }
            ImGui::TableNextColumn();
            if (!row.entry.directory) ImGui::TextUnformatted(size_text(row.entry.size).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.source.c_str());
        }
        ImGui::EndTable();
        if (enter) browser.folder = *enter;
    }
    ImGui::End();
}

} // namespace openrts::editor
