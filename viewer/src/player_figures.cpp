#include "player_figures.hpp"

#include <algorithm>
#include <cmath>

#include <glm/ext/matrix_transform.hpp>
#include <glm/geometric.hpp>

#include "net_session.hpp"
#include "train_view.hpp"

namespace openrts::viewer {

namespace {

constexpr float range = 300.0f;      // farther a person is a few pixels
constexpr float own_head = 0.45f;    // nearer our eye another's head is in our own
constexpr double walks_from = 0.25;  // slower it stands, m/s
constexpr float seat_eye = 0.81f;    // the eye over the seat (Engineer: engineer.Height1)

} // namespace

const PlayerFigures::Gait& PlayerFigures::gait(const char* figure) {
    const auto [it, fresh] = gaits_.try_emplace(figure);
    if (fresh) {
        if (const auto file = renderer::load_person_figure(*vfs_, figure); file && file->ok())
            it->second = {.stride = file->stride, .frames = file->frames, .eye = file->eye};
    }
    return it->second;
}

void PlayerFigures::submit(const NetSession& net, const TrainView* trains, const formats::RoutePosition& origin, const bool winter,
                           renderer::ModelRenderer& renderer, renderer::ModelLibrary& library, const renderer::Frustum* frustum, const glm::vec3& eye) {
    drawn_ = 0;
    const auto figures = net.figures();
    if (figures.empty()) {
        walks_.clear();
        return;
    }
    using Stance = net::v2::PlayerBody::Stance;
    for (auto& [_, walk] : walks_) walk.seen = false;
    for (const auto& figure : figures) {
        const auto& body = figure.shown.body;
        const bool seated = body.stance == Stance::seated;
        // Where: the car as it is drawn, or the ground.
        glm::mat4 place{1.0f};
        if (figure.key != 0) {
            const auto car = trains ? trains->drawn_car(figure.key) : std::nullopt;
            if (!car) continue;
            place = glm::translate(*car, glm::vec3{body.x, body.y, body.z});
        } else {
            place = glm::translate(place, glm::vec3{static_cast<float>((body.tile_x - origin.tile_x) * 2048.0 + body.x - origin.x),
                                                    static_cast<float>(body.y - origin.y),
                                                    static_cast<float>((body.tile_z - origin.tile_z) * 2048.0 + body.z - origin.z)});
        }
        place = glm::rotate(place, body.heading, glm::vec3{0.0f, 1.0f, 0.0f});

        // Its steps by the way it went, forwards or back.
        auto [it, fresh] = walks_.try_emplace(figure.user);
        auto& walk = it->second;
        walk.seen = true;
        const auto went = fresh ? std::nullopt : net::way_between(walk.last, body);
        const bool walks = !seated && figure.shown.speed > walks_from;
        if (went && *went < 3.0 && walks) {
            const double dx = (figure.key == 0 ? (body.tile_x - walk.last.tile_x) * 2048.0 : 0.0) + body.x - walk.last.x;
            const double dz = (figure.key == 0 ? (body.tile_z - walk.last.tile_z) * 2048.0 : 0.0) + body.z - walk.last.z;
            const double ahead = dx * std::sin(body.heading) + dz * std::cos(body.heading);
            walk.way += ahead < -0.3 * *went ? -*went : *went;
        }
        walk.last = body;

        const glm::vec3 at{place[3]};
        const float far = glm::distance(at, eye);
        if (far > range || (frustum && !frustum->intersects_sphere(at + glm::vec3{0.0f, 0.9f, 0.0f}, 1.2f))) continue;

        // At the desk the coat is off.
        const char* stand = winter ? "driver_stand_winter" : "driver_stand";
        const char* steps = winter ? "driver_walk_winter" : "driver_walk";
        const auto& how = gait(steps);
        // The steps are read ahead once a player on foot is near.
        if (!seated && far < 120.0f) models_.ask_steps(steps, how.frames);
        renderer::RenderModel* model = nullptr;
        if (seated) {
            // Its eye where the player's is: over the seat.
            const auto& sits = gait("driver_sit");
            place = glm::translate(place, glm::vec3{0.0f, seat_eye - sits.eye.y, -sits.eye.z});
            model = models_.find(library, "driver_sit");
        } else if (walks && how.stride > 0.0f && how.frames > 1) {
            const double cycle = walk.way / how.stride;
            const auto frame = static_cast<std::uint32_t>((cycle - std::floor(cycle)) * how.frames) % how.frames;
            model = models_.find(library, steps, 0, frame);
        }
        if (!model && !seated) model = models_.find(library, stand);
        if (!model) continue;
        const glm::vec3 head = seated ? glm::vec3{place * glm::vec4{gait("driver_sit").eye, 1.0f}} : at + glm::vec3{0.0f, gait(stand).eye.y, 0.0f};
        if (glm::distance(head, eye) < own_head) continue;
        renderer.submit(*model, place);
        ++drawn_;
    }
    std::erase_if(walks_, [](const auto& entry) { return !entry.second.seen; });
}

} // namespace openrts::viewer
