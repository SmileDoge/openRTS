// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The platforms' people on an installed route: worked out twice they are the
// same, somebody is found, everybody stands beside their own track within a
// platform's reach. `--list <route> [marker]` prints every platform's people
// (where to look at them).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <openrts/assets/content_resolver.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/simulation/track_network.hpp>

#include "../viewer/src/platform_people.hpp"

namespace {

using namespace openrts;
using namespace openrts::viewer;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

float from_axis(const std::vector<glm::vec3>& axis, const glm::vec3& at) {
    float best = 1e9f;
    for (const auto& p : axis) best = (std::min)(best, glm::distance(glm::vec2{p.x, p.z}, glm::vec2{at.x, at.z}));
    return best;
}

} // namespace

int main(const int argc, char** argv) {
    if (argc < 2) return 2;
    const bool list = argc > 3 && std::string_view(argv[2]) == "--list";
    const std::string name = list ? argv[3] : "Kuban_RTS";
    const auto marker = argc > 4 ? static_cast<std::uint32_t>(std::stoul(argv[4])) : 0u;
    const assets::ContentResolver resolver(assets::ContentRoots{.installation_root = argv[1]});
    const auto& vfs = resolver.vfs();
    const auto route = core::VirtualPath::parse("ROUTES/" + name);
    if (!route) return 2;
    auto database = formats::load_track_database(vfs, *route);
    auto sections = formats::load_track_sections(vfs, *route);
    if (!database.ok() || !sections.ok()) {
        std::cout << name << " not installed: skipped\n";
        return 0;
    }
    const simulation::TrackNetwork network(std::move(database), std::move(sections));
    // The tracks' axes, as the game has them (route_way_axes).
    renderer::ForestClearance ways;
    for (std::uint32_t n = 1; n < network.node_count(); ++n) {
        const auto* node = network.node(n);
        if (!node || node->kind != formats::TrackNodeKind::vector) continue;
        auto last = network.point(n, 0.0);
        for (double s = 4.0; last && s < node->length + 4.0; s += 4.0) {
            const auto next = network.point(n, s);
            if (!next) break;
            ways.add(last->tile_x * simulation::tile_size + last->x, last->tile_z * simulation::tile_size + last->z, next->tile_x * simulation::tile_size + next->x,
                     next->tile_z * simulation::tile_size + next->z, 1.5f);
            last = next;
        }
    }
    const auto platforms = PlatformPeopleView::platforms_of(network, name);
    check(!platforms.empty(), "the route has platforms");
    std::size_t stood = 0, people = 0;
    double longest = 0.0, all = 0.0;
    for (std::size_t from = 0; from < platforms.size(); from += list ? 1 : (std::max)(std::size_t{1}, platforms.size() / 12)) {
        const auto& platform = platforms[from];
        if (marker != 0 && platform.marker != marker) continue;
        const auto started = std::chrono::steady_clock::now();
        const auto found = PlatformPeopleView::work_out(vfs, *route, {&platform}, &ways, PeopleAmount::many).front();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
        longest = (std::max)(longest, ms);
        all += ms;
        stood += found.empty() ? 0 : 1;
        people += found.size();
        for (const auto& person : found) {
            const float off = from_axis(platform.line.axis, person.at);
            check(off > 1.3f + 0.5f && off < 3.2f + 8.0f, platform.name + ": beside the track, " + std::to_string(off) + " m");
            check(std::isfinite(person.at.y) && std::abs(person.at.y) < 40.0f, platform.name + ": the height");
        }
        if (list) {
            std::printf("%u\t%s\t%zu m\t%zu people\t%.0f ms\ttile %d %d\t%.1f %.1f %.1f\n", platform.marker, platform.name.c_str(), platform.line.axis.size(),
                        found.size(), ms, platform.middle.tile_x, platform.middle.tile_z, platform.middle.x, platform.middle.y, platform.middle.z);
            const simulation::TrackPoint middle{.tile_x = platform.middle.tile_x, .tile_z = platform.middle.tile_z, .x = platform.middle.x, .y = platform.middle.y, .z = platform.middle.z};
            if (const auto on = marker != 0 ? network.locate(middle, 1.0) : std::nullopt) std::printf("its middle: node %u, %.0f m\n", on->node, on->offset);
            if (marker != 0)
                for (const auto& person : found)
                    std::printf("  %u\t%.2f %.2f %.2f\t%.2f\toff %.2f\n", person.number, person.at.x, person.at.y, person.at.z, person.heading,
                                from_axis(platform.line.axis, person.at));
        } else if (!found.empty() && stood < 3) {
            const auto again = PlatformPeopleView::work_out(vfs, *route, {&platform}, &ways, PeopleAmount::few).front();
            check(again.size() <= found.size(), "the few no more than the many");
            for (std::size_t k = 0; k < again.size(); ++k)
                check(again[k].at == found[k].at && again[k].heading == found[k].heading && again[k].looks == found[k].looks, platform.name + ": the same people again");
        }
    }
    check(list || stood > 0, "somebody stands on some platform");
    std::cout << name << ": " << platforms.size() << " platforms, " << stood << " with people, " << people << " people; longest " << longest << " ms, all " << all
              << " ms\n";
    return failures == 0 ? 0 : 1;
}
