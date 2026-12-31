#pragma once

// The motionless people of the platforms (docs/passengers.md): each client
// works out the same ones by the platform's seed (people_places.hpp) from
// the surfaces of the world's objects round it, off the frame, near the
// camera only.

#include <cstdint>
#include <future>
#include <memory>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/renderer/forest_clearance.hpp>
#include <openrts/renderer/frustum.hpp>
#include <openrts/renderer/model_library.hpp>
#include <openrts/renderer/model_renderer.hpp>
#include <openrts/renderer/person_shape.hpp>
#include <openrts/renderer/rts_season.hpp>
#include <openrts/simulation/track_network.hpp>

#include "people_places.hpp"
#include "person_models.hpp"

namespace openrts::viewer {

class PlatformPeopleView {
public:
    PlatformPeopleView(std::shared_ptr<const core::Vfs> vfs, core::VirtualPath route, const simulation::TrackNetwork& network, PersonModels& models);
    ~PlatformPeopleView();
    PlatformPeopleView(const PlatformPeopleView&) = delete;
    PlatformPeopleView& operator=(const PlatformPeopleView&) = delete;

    [[nodiscard]] bool ready() const noexcept { return !platforms_.empty() && !people_.empty(); }
    // Each frame: the platforms that came near are worked out, those left far let go.
    void update(const formats::RoutePosition& eye, PeopleAmount amount);
    void submit(renderer::rts::Season season, const formats::RoutePosition& origin, renderer::ModelRenderer& renderer, renderer::ModelLibrary& library,
                const renderer::Frustum* frustum, const glm::vec3& eye);
    [[nodiscard]] std::size_t drawn() const noexcept { return drawn_; }
    // The platforms near and their people, for the log.
    [[nodiscard]] std::string report() const;

    // A platform's marks on the track and the people found for it.
    struct Platform {
        std::uint32_t marker = 0;
        std::string name;
        formats::RoutePosition middle; // of `line`, whose space is metres round it
        PlatformLine line;
    };
    // The platforms of a route: its markers' pairs on one stretch of track.
    [[nodiscard]] static std::vector<Platform> platforms_of(const simulation::TrackNetwork& network, std::string_view route);
    // The people of some of them (their objects' surfaces read: long; off the frame).
    [[nodiscard]] static std::vector<std::vector<StandingPerson>> work_out(const core::Vfs& vfs, const core::VirtualPath& route,
                                                                           const std::vector<const Platform*>& platforms,
                                                                           const renderer::ForestClearance* ways, PeopleAmount amount);

private:
    struct Shown {
        std::vector<StandingPerson> people; // of `amount`
        PeopleAmount amount = PeopleAmount::none;
        bool known = false;
    };

    std::shared_ptr<const core::Vfs> vfs_;
    core::VirtualPath route_;
    PersonModels& models_;
    std::vector<Platform> platforms_;
    std::vector<Shown> shown_; // as platforms_
    std::vector<std::size_t> near_;
    std::vector<renderer::PlatformPerson> people_;
    std::vector<std::vector<std::size_t>> of_season_; // people_ by season
    struct Worked {
        std::vector<std::size_t> platforms;
        std::vector<std::vector<StandingPerson>> people;
        PeopleAmount amount = PeopleAmount::none;
    };
    std::future<Worked> working_;
    std::size_t drawn_ = 0;
};

} // namespace openrts::viewer
