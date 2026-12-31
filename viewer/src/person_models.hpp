#pragma once

// The figures of people (renderer/person_shape.hpp) as the scene draws them:
// asked for by name, read one after another off the frame, handed to the
// model library. Shared by the players' figures and the platforms' people.

#include <cstdint>
#include <deque>
#include <future>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <openrts/core/vfs.hpp>
#include <openrts/renderer/model_library.hpp>
#include <openrts/renderer/person_shape.hpp>

namespace openrts::viewer {

class PersonModels {
public:
    explicit PersonModels(std::shared_ptr<const core::Vfs> vfs) : vfs_(std::move(vfs)) {}
    ~PersonModels();
    PersonModels(const PersonModels&) = delete;
    PersonModels& operator=(const PersonModels&) = delete;

    // The model when it is in; asked for otherwise (null meanwhile, and for good without the pack).
    [[nodiscard]] renderer::RenderModel* find(renderer::ModelLibrary& library, std::string_view figure, std::uint32_t colours = 0, std::uint32_t frame = 0);
    // Asked for ahead: all the frames of a figure's steps.
    void ask_steps(std::string_view figure, std::uint32_t frames);
    // Each frame: what was read goes to the library, the next ones are read.
    void update(renderer::ModelLibrary& library);

private:
    struct Asked {
        core::VirtualPath path;
        bool given = false; // to the library
    };
    [[nodiscard]] Asked& ask(std::string_view figure, std::uint32_t colours, std::uint32_t frame);

    std::shared_ptr<const core::Vfs> vfs_;
    std::unordered_map<std::string, Asked> asked_; // by "<figure>.<colours>.<frame>"
    std::deque<core::VirtualPath> queue_;
    std::future<std::vector<renderer::StreamedModelAsset>> reading_;
    bool told_ = false;
};

} // namespace openrts::viewer
