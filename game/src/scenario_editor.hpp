#pragma once

// The scenario editor of the start menu: ROUTES/<route>/RTS_ACT/*.act, its
// services and trains, their schedules, and placing them on the route's track
// map. Scenarios are RTS's own format (docs/activities.md); the page is opened
// from the "Редактор" card next to the consist editor and keeps the game's
// UTF-16LE bytes with a .bak of the previous file.

#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace openrts {

namespace core {
class Vfs;
}

namespace game {

class ScenarioEditor {
public:
    ScenarioEditor();
    ~ScenarioEditor();

    ScenarioEditor(const ScenarioEditor&) = delete;
    ScenarioEditor& operator=(const ScenarioEditor&) = delete;

    // The installation the menu mounted. Safe to call repeatedly; the editor
    // rescans only when the VFS pointer or the root changes.
    void set_content(std::shared_ptr<core::Vfs> vfs, std::filesystem::path root);
    // Called when the editor page is opened: rescans the route's scenarios.
    void open();
    // True once, when the back button or Esc was pressed.
    [[nodiscard]] bool take_back_request();

    // A scenario to test: its route and .act stem, plus an overlay folder that
    // shadows the route's RTS_ACT with the edited copy, so the test never
    // writes into the route itself.
    struct PlayRequest {
        std::string route;
        std::string activity;
        std::filesystem::path overlay;
        int minutes = 12 * 60;
        int season = 1;
        int weather = 0;
    };
    // True once after "Проверить".
    [[nodiscard]] std::optional<PlayRequest> take_play_request();

    // Full-screen ImGui overlay of the page, drawn in the launcher's window.
    void draw();

    [[nodiscard]] bool active() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace game
} // namespace openrts
