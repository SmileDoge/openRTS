#pragma once

// The network's other players drawn as people (docs/net.md, player_body): on
// the ground, walking, in a cab, on a car's steps. The figure is openRTS's
// own (packs/people): a driver, in winter in a coat; at the desk the coat is
// off. Who has no figure (the free camera, an older openRTS) has a name alone.

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <openrts/core/vfs.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/net/player_figures.hpp>
#include <openrts/renderer/frustum.hpp>
#include <openrts/renderer/model_library.hpp>
#include <openrts/renderer/model_renderer.hpp>
#include <openrts/renderer/person_shape.hpp>

#include "person_models.hpp"

namespace openrts::viewer {

class NetSession;
class TrainView;

class PlayerFigures {
public:
    PlayerFigures(std::shared_ptr<const core::Vfs> vfs, PersonModels& models) : vfs_(std::move(vfs)), models_(models) {}

    // `eye`: ours; a figure whose head is there would shut the view: not drawn.
    void submit(const NetSession& net, const TrainView* trains, const formats::RoutePosition& origin, bool winter, renderer::ModelRenderer& renderer,
                renderer::ModelLibrary& library, const renderer::Frustum* frustum, const glm::vec3& eye);
    [[nodiscard]] std::size_t drawn() const noexcept { return drawn_; }

private:
    struct Walk {
        net::v2::PlayerBody last;
        double way = 0.0;     // of the steps, m
        bool seen = false;
    };
    // What a figure's file says of it: read once, off the frame it is first wanted in.
    struct Gait {
        float stride = 0.0f;
        std::uint32_t frames = 1;
        glm::vec3 eye{0.0f};
    };
    [[nodiscard]] const Gait& gait(const char* figure);

    std::shared_ptr<const core::Vfs> vfs_;
    PersonModels& models_;
    std::unordered_map<std::uint32_t, Walk> walks_;
    std::unordered_map<std::string, Gait> gaits_;
    std::size_t drawn_ = 0;
};

} // namespace openrts::viewer
