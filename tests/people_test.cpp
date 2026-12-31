// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// People in the world (docs/passengers.md): the platforms' motionless crowd
// stands at the same places for the same seed, on the platform and nowhere
// else; the pack's figures read; another player's figure between its words
// (net/player_figures.hpp), none for the free camera.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>

#include <openrts/anim/crowd.hpp>
#include <openrts/anim/program.hpp>
#include <openrts/anim/schema.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/graph/document.hpp>
#include <openrts/net/player_figures.hpp>
#include <openrts/renderer/person_shape.hpp>

#include "../viewer/src/people_places.hpp"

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

// A made-up station: the track along +z, a platform to its right, 6 m wide,
// 1.1 m over the rails, with a kiosk, a row of poles, a bench and a canopy.
struct Station {
    float length = 200.0f;
    float edge = 1.75f, width = 6.0f, top = 1.1f;
    float from = 0.0f, to = 200.0f; // the platform's stretch
    float other = 1000.0f;          // another track's axis
    bool kiosk = true;

    static constexpr float kiosk_x0 = 4.0f, kiosk_x1 = 7.0f, kiosk_z0 = 90.0f, kiosk_z1 = 96.0f;

    [[nodiscard]] bool platform(const float x, const float z) const { return x >= edge && x <= edge + width && z >= from && z <= to; }
    [[nodiscard]] bool in_kiosk(const float x, const float z, const float grown = 0.0f) const {
        return kiosk && x > kiosk_x0 - grown && x < kiosk_x1 + grown && z > kiosk_z0 - grown && z < kiosk_z1 + grown;
    }
    // Whether something stands at a point.
    [[nodiscard]] bool solid(const glm::vec3& p) const {
        if (in_kiosk(p.x, p.z) && p.y > top && p.y < top + 2.6f) return true;
        const float k = std::round(p.z / 10.0f) * 10.0f;
        return p.y > top && std::hypot(p.x - 3.6f, p.z - k) < 0.12f; // poles
    }
    [[nodiscard]] PlatformLine line(const std::uint64_t seed) const {
        PlatformLine line{.seed = seed};
        for (float z = 0.0f; z <= length; z += 1.0f) line.axis.push_back({0.0f, 0.0f, z});
        return line;
    }
    [[nodiscard]] PlatformGround ground() const {
        PlatformGround g;
        g.surface = [this](const float x, const float z, const float low, const float high) -> std::optional<float> {
            std::optional<float> best;
            const auto offer = [&](const float y) {
                if (y >= low && y <= high && (!best || y > *best)) best = y;
            };
            if (platform(x, z)) offer(top);
            if (in_kiosk(x, z)) offer(top + 2.6f);
            if (platform(x, z)) offer(top + 3.5f); // the canopy
            return best;
        };
        g.between = [this](const glm::vec3& a, const glm::vec3& b) {
            const int steps = (std::max)(1, static_cast<int>(glm::distance(a, b) / 0.02f));
            for (int k = 0; k <= steps; ++k)
                if (solid(a + (b - a) * (static_cast<float>(k) / static_cast<float>(steps)))) return true;
            return false;
        };
        g.other_track = [this](const float x, float) { return std::abs(other - x); };
        return g;
    }
};

bool same(const StandingPerson& a, const StandingPerson& b) {
    return a.at == b.at && a.heading == b.heading && a.number == b.number && a.looks == b.looks;
}

void platforms() {
    const Station station;
    const auto line = station.line(platform_seed("Kuban_RTS", 17));
    const auto ground = station.ground();
    const auto few = stand_people(line, ground, PeopleAmount::few);
    const auto many = stand_people(line, ground, PeopleAmount::many);
    check(few.size() == people_wanted(PeopleAmount::few, 200.0f), "a free platform has as many as wanted, few: " + std::to_string(few.size()));
    check(many.size() == people_wanted(PeopleAmount::many, 200.0f), "a free platform has as many as wanted, many: " + std::to_string(many.size()));
    check(stand_people(line, ground, PeopleAmount::none).empty(), "none: nobody");

    // The same seed, the same people: by another client too (its own copies).
    const Station theirs;
    const auto again = stand_people(theirs.line(platform_seed("KUBAN_rts", 17)), theirs.ground(), PeopleAmount::many);
    check(again.size() == many.size() && std::equal(again.begin(), again.end(), many.begin(), same), "one seed: the same people at the same places");
    check(few.size() < many.size() && std::equal(few.begin(), few.end(), many.begin(), same), "the few are the first of the many");
    const auto next = stand_people(station.line(platform_seed("Kuban_RTS", 18)), ground, PeopleAmount::many);
    std::size_t common = 0;
    for (const auto& a : next)
        for (const auto& b : many) common += same(a, b) ? 1 : 0;
    check(common == 0, "another platform: other places");
    check(platform_seed("nowokuzneck", 17) != platform_seed("Kuban_RTS", 17), "another route: another seed");

    // Many platforms: nobody off them, by their edge, in a kiosk, in a pole, in another.
    for (std::uint32_t marker = 1; marker <= 60; ++marker) {
        Station s;
        s.width = 2.6f + 0.1f * static_cast<float>(marker % 40);
        s.from = static_cast<float>(marker % 7) * 9.0f;
        s.to = 200.0f - static_cast<float>(marker % 5) * 11.0f;
        s.top = marker % 3 == 0 ? 0.2f : marker % 3 == 1 ? 0.55f : 1.1f;
        if (marker % 4 == 0) s.other = 2.0f * s.edge + s.width; // an island between two tracks
        const auto people = stand_people(s.line(platform_seed("route", marker)), s.ground(), PeopleAmount::many);
        const std::string which = "platform " + std::to_string(marker) + ": ";
        check(!people.empty(), which + "somebody");
        for (std::size_t k = 0; k < people.size(); ++k) {
            const auto& p = people[k].at;
            check(s.platform(p.x, p.z) && p.y == s.top, which + "on the platform");
            check(p.x > s.edge + 0.5f && p.x < s.edge + s.width - 0.5f && p.z > s.from + 0.5f && p.z < s.to - 0.5f, which + "over half a metre from each edge");
            check(!s.in_kiosk(p.x, p.z, 0.3f), which + "not in the kiosk nor its wall");
            check(!s.solid(p + glm::vec3{0.0f, 1.0f, 0.0f}), which + "not in a pole");
            if (s.other < 100.0f) check(std::abs(p.x) < std::abs(s.other - p.x), which + "on its own track's half of the island");
            check(std::isfinite(people[k].heading), which + "a heading");
            for (std::size_t j = 0; j < k; ++j)
                check(glm::distance(glm::vec2{p.x, p.z}, glm::vec2{people[j].at.x, people[j].at.z}) > 0.85f, which + "not in one another");
        }
    }

    // Nobody where the surface says no: bare track, a hut's roof by the track,
    // a ledge too narrow, a roof too high.
    Station bare;
    bare.from = 500.0f;
    bare.to = 600.0f;
    bare.kiosk = false;
    check(!find_platform_edge(bare.line(1), bare.ground()).any() && stand_people(bare.line(1), bare.ground(), PeopleAmount::many).empty(), "no platform: nobody");
    Station hut;
    hut.from = 50.0f;
    hut.to = 55.0f;
    hut.kiosk = false;
    check(stand_people(hut.line(1), hut.ground(), PeopleAmount::many).empty(), "a hut's roof beside the track: nobody");
    Station ledge;
    ledge.width = 1.0f;
    ledge.kiosk = false;
    check(stand_people(ledge.line(1), ledge.ground(), PeopleAmount::many).empty(), "a narrow ledge: nobody");
    Station roof;
    roof.top = 2.5f;
    roof.kiosk = false;
    check(stand_people(roof.line(1), roof.ground(), PeopleAmount::many).empty(), "a surface over the cars' floors: nobody");
    check(people_wanted(PeopleAmount::few, 5.0f) == 0 && people_wanted(PeopleAmount::few, 1000.0f) == 14 && people_wanted(PeopleAmount::many, 1000.0f) == 45,
          "how many are wanted");
}

std::string bytes_of(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

glm::vec3 place_of(const anim::Figure& figure, const std::string_view joint) {
    return figure.joint(joint).point({0.0f, 0.0f, 0.0f});
}

// How far a knee is from straight, degrees.
float knee_of(const anim::Figure& figure, const std::string& side) {
    const auto hip = place_of(figure, "thigh_" + side), knee = place_of(figure, "shin_" + side), foot = place_of(figure, "foot_" + side);
    return glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(knee - hip), glm::normalize(foot - knee)), -1.0f, 1.0f)));
}

// A figure's bones and its graph: it stands as it was made, lives, its feet
// where they were.
void plays(const core::Vfs& vfs, const std::string& name) {
    const auto figure = renderer::load_person_figure(vfs, name);
    check(figure && figure->ok(), "the figure " + name + (figure ? ": " + figure->error : ""));
    if (!figure || !figure->ok()) return;
    check(figure->rig && figure->rig->bones.size() == 18 && figure->rig->clips.size() >= 4, name + ": its bones and clips");
    if (!figure->rig) return;
    for (const auto& level : figure->levels) check(level.bones.size() * 3 == level.places.size(), name + ": every corner held by bones");
    const auto text = vfs.read(*core::VirtualPath::parse(std::string(renderer::people_folder) + "/" + figure->graph + std::string(anim::graph_extension)));
    check(text.has_value(), name + ": its graph " + figure->graph);
    if (!text) return;
    std::vector<graph::Message> messages;
    const auto document = graph::read(*text, messages);
    const auto program = document ? anim::make_program(*document, figure->rig, messages) : nullptr;
    check(program && messages.empty(), name + ": its graph does" + (messages.empty() ? "" : ": " + messages.front().shown()));
    if (!program) return;

    anim::Figure one(program, 7), other(program, 8);
    // Standing (sitting): its head moves, the feet stay.
    const auto foot = place_of(one, "foot_l");
    float head = 0.0f, feet = 0.0f, apart = 0.0f;
    glm::vec3 first{0.0f};
    for (int k = 0; k < 60 * 60; ++k) {
        anim::Figure* const both[] = {&one, &other};
        anim::update(both, 1.0f / 60.0f);
        const auto at = place_of(one, "head");
        if (k == 0) first = at;
        head = (std::max)(head, glm::distance(at, first));
        if (name != "driver" && name != "driver_winter") feet = (std::max)(feet, glm::distance(place_of(one, "foot_l"), foot));
        apart = (std::max)(apart, glm::distance(at, place_of(other, "head")));
    }
    check(head > 0.01f && head < 0.4f, name + ": it lives: " + std::to_string(head));
    check(feet < 0.004f, name + ": its feet stay: " + std::to_string(feet));
    check(apart > 0.005f, name + ": two of them are not one");
    if (figure->graph != "driver") return;

    // It sets off, walks at some speeds, runs, goes back: the foot on the
    // ground stays there while the body goes over it. Then it stops.
    for (const float speed : {0.6f, 0.9f, 1.6f, 4.5f, -0.7f}) {
        one.animator.set("goes", 1.0f);
        one.animator.set("speed", speed);
        double slid = 0.0, way = 0.0, bent = 0.0;
        int looked = 0;
        constexpr float dt = 1.0f / 120.0f;
        std::array<glm::vec3, 4> last{};
        for (int k = 0; k < 120 * 6; ++k) {
            anim::Figure* const alone[] = {&one};
            anim::update(alone, dt);
            const auto left = one.joint("foot_l"), right = one.joint("foot_r");
            constexpr glm::vec3 heel{0.0f, -0.085f, -0.063f}, toe{0.0f, -0.085f, 0.177f};
            const std::array<glm::vec3, 4> soles{left.point(heel), left.point(toe), right.point(heel), right.point(toe)};
            if (k > 120 * 2) {
                // The lowest heel or toe is what stands.
                const auto lower = static_cast<std::size_t>(std::min_element(soles.begin(), soles.end(), [](const auto& a, const auto& b) { return a.y < b.y; }) - soles.begin());
                if (soles[lower].y < 0.02f) slid += std::abs(speed * dt + (soles[lower].z - last[lower].z));
                way += std::abs(speed) * dt;
                bent += (std::min)(knee_of(one, "l"), knee_of(one, "r"));
                ++looked;
            }
            last = soles;
        }
        check(slid < 0.10 * way, name + " at " + std::to_string(speed) + " m/s: its feet slide " + std::to_string(slid / way) + " of its way");
        // Upright: the leg that carries is nearly straight, but for a run.
        bent /= looked;
        check(bent < (speed > 2.0f ? 40.0 : 16.0), name + " at " + std::to_string(speed) + " m/s: goes on bent knees: " + std::to_string(bent));
        std::cout << name << " at " << speed << " m/s: the standing foot slides " << slid / way << " of the way, the straighter knee " << bent << " degrees\n";
    }
    check(one.animator.state("body") == "go", name + ": on the go");
    one.animator.set("goes", 0.0f);
    for (int k = 0; k < 60; ++k) {
        anim::Figure* const alone[] = {&one};
        anim::update(alone, 1.0f / 60.0f);
    }
    check(one.animator.state("body") == "stand", name + ": stopped");
}

void pack(const std::filesystem::path& folder) {
    auto vfs = std::make_shared<core::Vfs>();
    vfs->mount_directory(folder, {.mount_point = *core::VirtualPath::parse(renderer::people_folder)});
    vfs->build_index();
    const auto platform = renderer::load_platform_people(*vfs);
    check(platform.error.empty(), "people.json5 reads: " + platform.error);
    std::array<std::size_t, 4> seasons{};
    std::vector<std::string> names;
    for (const auto& who : platform.people) {
        names.push_back(who.figure);
        const auto figure = renderer::load_person_figure(*vfs, who.figure);
        check(figure && figure->ok(), "the figure of " + who.figure + " reads" + (figure ? ": " + figure->error : ""));
        if (!figure || !figure->ok()) continue;
        check(figure->colour_sets >= who.colours && who.colours > 0, who.figure + ": its sets of colours");
        check(figure->levels.size() == 3 && figure->levels.back().indices.size() / 3 < 400, who.figure + ": a light level for far off");
        // A person's size, the feet on the ground.
        float low = 1e9f, high = -1e9f, across = 0.0f;
        for (std::size_t k = 0; k + 2 < figure->levels.front().places.size(); k += 3) {
            low = (std::min)(low, figure->levels.front().places[k + 1]);
            high = (std::max)(high, figure->levels.front().places[k + 1]);
            across = (std::max)(across, std::abs(figure->levels.front().places[k]));
        }
        check(std::abs(low) < 0.03f && high > 1.5f && high < 2.05f && across < 0.7f, who.figure + ": a person's size");
        const bool worn[] = {who.spring, who.summer, who.autumn, who.winter};
        for (std::size_t k = 0; k < 4; ++k) seasons[k] += worn[k] ? who.colours : 0;
    }
    for (const auto count : seasons) check(count >= 12, "people for every season");
    for (const char* name : {"driver", "driver_sit", "driver_winter"}) names.emplace_back(name);
    for (const auto& name : names) plays(*vfs, name);
    // A broken file says so.
    const auto whole = bytes_of(folder / "driver.figure");
    for (const std::size_t size : {std::size_t{0}, std::size_t{3}, std::size_t{40}, whole.size() / 3, whole.size() - 1})
        check(!renderer::parse_person_figure(std::string_view(whole).substr(0, size)).ok(), "a file cut at " + std::to_string(size) + " bytes: an error");
}

void figures() {
    using Body = net::v2::PlayerBody;
    using Stance = Body::Stance;
    net::FigureTrail trail;
    check(!trail.at(0.0), "nothing told: no figure");
    const auto walking = [](const double t) { return Body{.stance = Stance::standing, .tile_x = 5, .tile_z = -3, .x = 1020.0f + static_cast<float>(1.4 * t), .y = 12.0f, .z = 4.0f, .heading = 1.5f}; };
    for (double t = 0.0; t <= 2.0 + 1e-9; t += 0.25) trail.told(walking(t), 100.0 + t);
    for (double t = 1.0; t <= 1.8; t += 0.05) {
        const auto now = trail.at(100.0 + t);
        check(now && std::abs(now->body.x - (1020.0 + 1.4 * (t - net::FigureTrail::delay))) < 0.02 && std::abs(now->speed - 1.4) < 0.05,
              "walks evenly between the words");
    }
    // The free camera: the figure ends at once.
    trail.told(Body{.stance = Stance::none}, 102.1);
    check(!trail.at(102.1) && !trail.at(105.0), "the free camera: no figure");
    // Not heard of for long: gone.
    trail.told(walking(0.0), 200.0);
    check(trail.at(200.5).has_value() && !trail.at(200.0 + net::FigureTrail::silence + 0.5), "silence: no figure");
    // Teleported: there, not walked across.
    trail.told(walking(0.0), 300.0);
    auto far = walking(0.0);
    far.x += 500.0f;
    trail.told(far, 300.25);
    const auto there = trail.at(300.3);
    check(there && there->body.x == far.x && there->speed == 0.0, "a long way at once: put there");
    // Into a car: its own space, there at once.
    trail.told(Body{.stance = Stance::seated, .train = 7, .car = 1, .x = 0.5f, .y = 1.7f, .z = 6.0f}, 300.5);
    const auto sits = trail.at(300.6);
    check(sits && sits->body.stance == Stance::seated && sits->body.train == 7 && sits->body.x == 0.5f, "in the cab: at the seat");
    check(!net::way_between(far, sits ? sits->body : far) || !sits, "no way between the ground and a car");
}

} // namespace

int main(const int argc, char** argv) {
    platforms();
    figures();
    if (argc > 1) pack(argv[1]);
    if (failures == 0) std::cout << "people: ok\n";
    return failures == 0 ? 0 : 1;
}
