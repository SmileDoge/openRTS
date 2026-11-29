#pragma once

// The consist editor of the start menu: TRAINS/TRAINSET vehicles, .con files
// of TRAINS/CONSISTS and TRAINS/CONSISTS_RTS, a live 3-D preview and saving
// back in the RTS UTF-16LE format. The page is opened from the "Редактор"
// card; the menu keeps it alive while the editor is shown.

#include <filesystem>
#include <memory>
#include <string>

namespace openrts {

namespace core {
class Vfs;
}

namespace renderer {
class ModelRenderer;
}

namespace viewer {
struct FrameView;
struct SceneGpu;
struct SceneInput;
struct ViewerCamera;
}

namespace game {

class ConsistEditor {
public:
    ConsistEditor();
    ~ConsistEditor();

    ConsistEditor(const ConsistEditor&) = delete;
    ConsistEditor& operator=(const ConsistEditor&) = delete;

    // The installation the menu mounted. Safe to call repeatedly; the editor
    // rescans only when the VFS pointer or the root changes.
    void set_content(std::shared_ptr<core::Vfs> vfs, std::filesystem::path root);
    // Called when the editor page is opened: rescans and resets the preview.
    void open();
    // True once, when the back button or Esc was pressed.
    [[nodiscard]] bool take_back_request();

    void attach(const viewer::SceneGpu& gpu);
    void detach();
    void update(renderer::ModelRenderer& renderer, viewer::ViewerCamera& camera, const viewer::SceneInput& input);
    void submit(renderer::ModelRenderer& renderer, const viewer::FrameView& frame);
    [[nodiscard]] bool wants_3d() const;

    // Full-screen ImGui overlay of the page.
    void draw();

    // The lighting the preview wants while the editor is open.
    [[nodiscard]] bool active() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace game
} // namespace openrts
