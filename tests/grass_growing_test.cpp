// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The grass grown by a thread of its own (renderer/src/terrain_grass,
// docs/grass.md): the same field whatever the order it grew in, off and on,
// a tile taken away, and at speed nothing in reach left bare ahead of the
// eye (testers 2026-12-28: at speed it did not grow in time).
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <thread>
#include <tuple>

#include "../renderer/src/terrain_grass.hpp"

namespace {

using namespace openrts;
using renderer::detail::GrassField;
using renderer::detail::GrassGrower;
using renderer::detail::GrassWish;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cout << "FAIL: " << what << '\n';
    }
}

// A level tile: 16 x 16 patches of 17 x 17 vertices, 8 m apart, 2048 m a side.
renderer::TerrainTileMesh level_tile(const std::int32_t x, const std::int32_t z) {
    renderer::TerrainTileMesh mesh;
    mesh.tile_x = x;
    mesh.tile_z = z;
    for (int pr = 0; pr < 16; ++pr) {
        for (int pc = 0; pc < 16; ++pc) {
            for (int i = 0; i < 17; ++i) {
                for (int j = 0; j < 17; ++j) {
                    renderer::TerrainVertex v{};
                    v.position[0] = -1024.0f + static_cast<float>(pc * 16 + j) * 8.0f;
                    v.position[1] = 100.0f;
                    v.position[2] = 1024.0f - static_cast<float>(pr * 16 + i) * 8.0f;
                    mesh.vertices.push_back(v);
                }
            }
            mesh.patches.emplace_back().texture = "grass.ace";
        }
    }
    return mesh;
}

formats::RoutePosition at(const double x, const double z) {
    formats::RoutePosition p{};
    p.x = x;
    p.z = z;
    return p;
}

// The tufts of a field: where and which.
using Tufts = std::set<std::tuple<float, float, float>>;
template <class Field> Tufts tufts_of(Field& field) {
    Tufts out;
    for (const auto& b : field.instances()) out.emplace(b.position[0], b.position[2], b.seed);
    return out;
}

constexpr auto summer = renderer::rts::Season::summer;
constexpr auto winter = renderer::rts::Season::winter;
constexpr auto clear = renderer::rts::Weather::clear;

// All of it grown and taken.
void take_all(GrassGrower& grower, const formats::RoutePosition& eye, const renderer::rts::Season season, const float reach, const float density) {
    grower.update(eye, season, clear, reach, density, 0.0);
    grower.settle();
    grower.update(eye, season, clear, reach, density, 0.0);
}

void test_same_field() {
    const auto mesh = level_tile(0, 0);
    // In one go, and a cell or so at a time.
    GrassField whole, slow;
    whole.add_tile(0, 0, *renderer::detail::grass_ground(mesh));
    slow.add_tile(0, 0, *renderer::detail::grass_ground(mesh));
    const GrassWish wish{.eye = at(100.0, 50.0), .season = summer, .weather = clear, .radius = 60.0f, .density = 0.5f};
    check(whole.update(wish, 1e6) && !whole.pending(), "a whole field in one update");
    int updates = 0;
    for (; updates == 0 || slow.pending(); ++updates) slow.update(wish, 0.0);
    check(updates > 10, "no time to spend: a few cells an update");
    check(whole.instances().size() > 1000 && tufts_of(whole) == tufts_of(slow), "the same tufts, however many updates it took");
    check(!whole.update(wish, 1e6), "the eye where it was: nothing new");

    GrassGrower grower;
    grower.add_tile(mesh);
    take_all(grower, wish.eye, summer, wish.radius, wish.density);
    check(tufts_of(grower) == tufts_of(whole), "the thread's field: the same tufts");
    check(!grower.update(wish.eye, summer, clear, wish.radius, wish.density, 0.02), "nothing new taken twice");

    // Another way there: from afar, by steps.
    GrassGrower come;
    come.add_tile(mesh);
    for (int i = 20; i >= 0; --i) take_all(come, at(100.0 + 4.0 * i, 50.0), summer, wish.radius, wish.density);
    check(tufts_of(come) == tufts_of(whole), "the same tufts, come there from afar");
}

void test_off_and_tiles() {
    GrassGrower grower;
    grower.add_tile(level_tile(0, 0));
    grower.add_tile(level_tile(1, 0));
    const auto eye = at(1020.0, 0.0); // by the tiles' edge
    take_all(grower, eye, summer, 60.0f, 0.5f);
    const auto both = grower.instances().size();
    check(both > 0 && grower.groups().size() >= 2, "grass on both tiles");
    grower.remove_tile(1, 0);
    take_all(grower, eye, summer, 60.0f, 0.5f);
    bool gone = true;
    for (const auto& g : grower.groups()) gone = gone && g.tile.first == 0;
    check(gone && !grower.instances().empty() && grower.instances().size() < both, "a tile taken away: its grass gone, the other's stays");
    take_all(grower, eye, winter, 60.0f, 0.5f);
    check(grower.instances().empty() && grower.groups().empty(), "winter: none");
    take_all(grower, eye, summer, 60.0f, 0.5f);
    check(!grower.instances().empty(), "summer again: grown again");
    take_all(grower, eye, summer, 60.0f, 0.0f);
    check(grower.instances().empty(), "switched off: none");
    grower.add_tile(level_tile(1, 0)); // while off
    take_all(grower, eye, summer, 60.0f, 0.0f);
    take_all(grower, eye, summer, 60.0f, 0.5f);
    check(grower.instances().size() == both, "on again, with the tile come meanwhile");
}

// At speed: how much of the ground ahead has its grass. The eye's frames as
// the game's; the thread has a frame's time to itself.
void test_speed(const double speed, const float reach, const float density) {
    GrassGrower grower;
    for (int x = 0; x < 2; ++x) grower.add_tile(level_tile(x, 0));
    take_all(grower, at(-900.0, 0.0), summer, reach, density);
    constexpr double frame = 1.0 / 60.0;
    std::size_t looks = 0, bare = 0;
    auto next = std::chrono::steady_clock::now();
    for (int i = 0; i < 180; ++i) {
        const double x = -900.0 + speed * frame * i;
        grower.update(at(x, 0.0), summer, clear, reach, density, frame);
        next += std::chrono::microseconds(16667);
        std::this_thread::sleep_until(next);
        if (i < 60 || i % 10 != 0) continue;
        // Squares of 8 m ahead, out to where the grass is still tall enough
        // to be seen (the shader shortens it to nothing over the last quarter).
        const double far = 0.9 * reach;
        std::set<std::pair<int, int>> grown;
        for (const auto& b : grower.instances()) grown.emplace(static_cast<int>(std::floor(b.position[0] / 8.0f)), static_cast<int>(std::floor(b.position[2] / 8.0f)));
        for (int cx = static_cast<int>(x / 8.0) + 1; cx * 8.0 + 8.0 < x + far; ++cx) {
            for (int cz = -6; cz < 6; ++cz) {
                if (std::hypot(cx * 8.0 + 8.0 - x, cz * 8.0) > far) continue;
                ++looks;
                if (!grown.contains({cx, cz})) ++bare;
            }
        }
    }
    const double share = looks ? static_cast<double>(bare) / static_cast<double>(looks) : 1.0;
    std::cout << "  " << std::lround(speed * 3.6) << " km/h, " << reach << " m, density " << density << ": " << bare << " of " << looks << " squares ahead bare\n";
    check(share < 0.05, "at speed the ground ahead has its grass");
}

} // namespace

int main() {
    test_same_field();
    test_off_and_tiles();
    test_speed(44.0, 120.0f, 0.25f);
    test_speed(70.0, 120.0f, 1.0f);
    if (failures == 0) std::cout << "grass growing: ok\n";
    return failures == 0 ? 0 : 1;
}
