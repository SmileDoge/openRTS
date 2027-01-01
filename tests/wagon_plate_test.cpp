// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Where a wagon's number plate goes on its model (assets/wagon_plate.hpp): a
// flat still wall near the left end of each side at a height easy to read;
// not on glass, a door, a rib or a ladder; smaller where the whole plate does
// not fit; nowhere on a model without a wall. And the plate itself: its number
// read from in front of either side.
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include <openrts/assets/model.hpp>
#include <openrts/assets/wagon_plate.hpp>

#include "../viewer/src/wagon_plates.hpp"

namespace {

using namespace openrts;
using Point = std::array<float, 3>;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (condition) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

enum Paint : std::uint32_t { solid, glass, net };

assets::Model empty() {
    assets::Model model;
    assets::Material material;
    material.shader = "TexDiff";
    model.materials.push_back(material);
    material.shader = "BlendATexDiff";
    model.materials.push_back(material);
    material.shader = "TexDiff";
    material.alpha_test = 1;
    model.materials.push_back(material);
    return model;
}

std::int32_t add_node(assets::Model& model, const std::string& name, const std::int32_t parent = -1, const Point& at = {}) {
    assets::NodeMatrix node{};
    node.name = name;
    node.values[0] = node.values[4] = node.values[8] = 1.0f;
    for (std::size_t k = 0; k < 3; ++k) node.values[9 + k] = at[k];
    model.nodes.push_back(node);
    model.parents.push_back(parent);
    return static_cast<std::int32_t>(model.nodes.size() - 1);
}

// A wall along the car, looking away from it: at `x` (its sign the side),
// from z0 to z1 and from y0 to y1; `lean`: its top so much farther in.
void wall(assets::Model& model, const std::int32_t node, const float x, const float z0, const float z1, const float y0, const float y1, const Paint paint = solid,
          const float lean = 0.0f) {
    const float top = x > 0.0f ? x - lean : x + lean;
    const Point a{x, y0, z0}, b{top, y1, z0}, c{top, y1, z1}, d{x, y0, z1};
    const auto first = static_cast<std::uint32_t>(model.vertices.size());
    for (const auto& p : x > 0.0f ? std::array<Point, 4>{a, b, c, d} : std::array<Point, 4>{a, d, c, b}) {
        assets::Vertex v{};
        v.position[0] = p[0], v.position[1] = p[1], v.position[2] = p[2];
        model.vertices.push_back(v);
    }
    const auto start = static_cast<std::uint32_t>(model.indices.size());
    model.indices.insert(model.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    model.draws.push_back({.first_index = start, .index_count = 6, .material = paint, .node = node, .level = 0});
}

void both(assets::Model& model, const std::int32_t node, const float x, const float z0, const float z1, const float y0, const float y1, const Paint paint = solid,
          const float lean = 0.0f) {
    wall(model, node, x, z0, z1, y0, y1, paint, lean);
    wall(model, node, -x, z0, z1, y0, y1, paint, lean);
}

// The plate on the wall at `x` covers nothing of z0..z1 by y0..y1.
bool clear_of(const assets::WagonPlatePlace& place, const float z0, const float z1, const float y0, const float y1) {
    const float half = 0.5f * assets::wagon_plate_width * place.scale, rise = 0.5f * assets::wagon_plate_height * place.scale;
    return place.at[2] + half <= z0 || place.at[2] - half >= z1 || place.at[1] + rise <= y0 || place.at[1] - rise >= y1;
}

void plain_box() {
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.5f, -7.0f, 7.0f, 1.2f, 3.6f);
    const auto places = assets::wagon_plate_places(model);
    check(places[0] && places[1], "a box: a plate on each side");
    if (!places[0] || !places[1]) return;
    check(std::fabs(places[0]->at[0] - 1.508f) < 0.003f && std::fabs(places[1]->at[0] + 1.508f) < 0.003f && places[0]->out[0] == 1.0f && places[1]->out[0] == -1.0f,
          "a box: just off its walls, looking away from it");
    check(std::fabs(places[0]->at[1] - 1.75f) < 0.05f && std::fabs(places[1]->at[1] - 1.75f) < 0.05f && places[0]->scale == 1.0f, "a box: at a person's eyes, whole");
    // As one reads it: right of the car its back is to the left, left of it its front.
    check(std::fabs(places[0]->at[2] + 4.3f) < 0.05f && std::fabs(places[1]->at[2] - 4.3f) < 0.05f, "a box: by the left end of each side");
}

void what_it_keeps_off() {
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.5f, -7.0f, 7.0f, 1.2f, 3.6f);
    // Where the plate would go: a door that slides, on the right; a window and then a ladder, on the left.
    const auto door = add_node(model, "DOOR_A", body);
    wall(model, door, 1.52f, -5.5f, -3.5f, 1.3f, 3.4f);
    model.animations.push_back({.frame_count = 2, .frame_rate = 30, .nodes = {{.name = "DOOR_A", .matrix_index = door, .positions = {{0, {}}, {1, {0.0f, 0.0f, 2.0f}}}, .rotations = {}}}});
    wall(model, body, -1.501f, 3.8f, 4.8f, 1.4f, 2.4f, glass);
    wall(model, body, -1.6f, 3.0f, 3.1f, 1.2f, 3.6f);
    const auto places = assets::wagon_plate_places(model);
    check(places[0] && clear_of(*places[0], -5.5f, -3.5f, 1.3f, 3.4f) && std::fabs(places[0]->at[0]) < 1.515f, "not on a door");
    check(places[1] && clear_of(*places[1], 3.8f, 4.8f, 1.4f, 2.4f) && clear_of(*places[1], 3.0f, 3.1f, 1.2f, 3.6f), "not on glass, nor over a ladder");
    // The same key over and over moves nothing; called a door, it is left alone still, unless there is no other wall.
    model.animations.front().nodes.front().positions = {{0, {}}, {1, {}}};
    const auto door_still = assets::wagon_plate_places(model);
    check(door_still[0] && std::fabs(door_still[0]->at[0]) < 1.515f, "not on what is called a door");
    model.nodes[static_cast<std::size_t>(door)].name = "sheet";
    const auto sheet = assets::wagon_plate_places(model);
    check(sheet[0] && std::fabs(sheet[0]->at[0] - 1.528f) < 0.003f, "a part that stays still is a wall");
    // A coach's whole body swaying by a few millimetres.
    model.animations.front().nodes.front().positions = {{0, {}}, {1, {0.006f, -0.007f, 0.0f}}};
    check(assets::wagon_plate_places(model)[0]->at == sheet[0]->at, "a part that only sways a little is a wall");
    auto tipper = empty();
    both(tipper, add_node(tipper, "DOOR_A", add_node(tipper, "MAIN")), 1.5f, -5.0f, 5.0f, 1.2f, 2.8f);
    const auto doors_alone = assets::wagon_plate_places(tipper);
    check(doors_alone[0] && doors_alone[1], "a body of doors alone: on them");
}

void ribs() {
    // Sheets of 0.6 m between ribs: the whole plate does not fit, a smaller one does.
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.45f, -6.0f, 6.0f, 1.2f, 3.2f);
    for (int k = 0; k <= 16; ++k) both(model, body, 1.55f, -6.0f + 0.72f * static_cast<float>(k), -5.88f + 0.72f * static_cast<float>(k), 1.2f, 3.2f);
    const auto places = assets::wagon_plate_places(model);
    check(places[0] && places[0]->scale < 1.0f && std::fabs(places[0]->at[0] - 1.458f) < 0.003f, "ribs: smaller, on the sheet between them");
    if (places[0])
        for (int k = 0; k <= 16; ++k) check(clear_of(*places[0], -6.0f + 0.72f * static_cast<float>(k), -5.88f + 0.72f * static_cast<float>(k), 1.2f, 3.2f), "ribs: over none");
}

void frame_only() {
    // A flat car: its side beam alone, 0.35 m high, and the wheels under it.
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.4f, -6.5f, 6.5f, 0.95f, 1.3f);
    const auto bogie = add_node(model, "BOGIE1", body, {0.0f, 0.0f, 4.0f});
    const auto wheels = add_node(model, "WHEELS11", bogie, {0.0f, 0.5f, 0.9f});
    both(model, wheels, 0.8f, -0.5f, 0.5f, -0.5f, 0.5f);
    const auto places = assets::wagon_plate_places(model);
    check(places[0] && places[1] && places[0]->at[1] > 0.95f && places[0]->at[1] < 1.3f && std::fabs(places[0]->at[0]) > 1.4f, "a flat car: on its beam");
}

// A body drawn by its image's alpha whole, as most are: the image says where
// it is solid, where one sees through and where there is nothing at all.
void by_the_image() {
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.5f, -7.0f, 7.0f, 1.2f, 3.6f, glass);
    // Letters on a sheet of their own in front of it, most of which is nothing.
    both(model, body, 1.504f, -7.0f, 7.0f, 1.2f, 3.6f, net);
    model.images = {"body.ace", "letters.ace"};
    model.materials[glass].textures.push_back({.image = 0});
    model.materials[net].textures.push_back({.image = 1});
    model.materials[glass].texture_count = model.materials[net].texture_count = 1;
    // The image over the wall: u along it from its back to its front, v down.
    for (auto& v : model.vertices) v.uv[0] = (v.position[2] + 7.0f) / 14.0f, v.uv[1] = (3.6f - v.position[1]) / 2.4f;
    assets::AlphaImage painted{.width = 140, .height = 24, .alpha = std::vector<std::uint8_t>(140 * 24, 255)};
    // A window at z -5.5..-3.5 by y 1.4..2.4: half see-through.
    for (std::size_t y = 12; y < 22; ++y)
        for (std::size_t x = 15; x < 35; ++x) painted.alpha[y * 140 + x] = 120;
    const assets::AlphaImage letters{.width = 2, .height = 1, .alpha = {0, 255}};
    const auto places = assets::wagon_plate_places(model, [&](const std::uint32_t image) { return image == 0 ? &painted : &letters; });
    check(places[0] && clear_of(*places[0], -5.5f, -3.5f, 1.4f, 2.4f) && std::fabs(places[0]->at[0] - 1.508f) < 0.003f, "by the image: on the wall, not on its window");
    check(places[1] && std::fabs(places[1]->at[2] - 4.3f) < 0.05f && std::fabs(places[1]->at[0] + 1.512f) < 0.003f, "by the image: over the letters");
    const auto unknown = assets::wagon_plate_places(model, [](std::uint32_t) { return nullptr; });
    check(!unknown[0] && !unknown[1], "by the image: it is not there, none");
}

void none() {
    auto model = empty();
    const auto body = add_node(model, "MAIN");
    both(model, body, 1.5f, -6.0f, 6.0f, 1.2f, 3.2f, solid, 1.0f); // it leans
    const auto leaning = assets::wagon_plate_places(model);
    check(!leaning[0] && !leaning[1], "a hopper's slope: none");
    auto nets = empty();
    both(nets, add_node(nets, "MAIN"), 1.5f, -6.0f, 6.0f, 1.2f, 3.2f, net);
    const auto through = assets::wagon_plate_places(nets);
    check(!through[0] && !through[1], "nets alone: none");
    const auto nothing = assets::wagon_plate_places(assets::Model{});
    check(!nothing[0] && !nothing[1], "a model with nothing: none");
}

// What the plate shows at a place of it, 0..1 across (from the left as it is
// read) and down: its triangles one over another, by the picture.
int shown(const std::vector<viewer::PlateVertex>& plate, const viewer::PlatePicture& picture, const float across, const float down) {
    int seen = -1;
    // The first quad is the whole plate: its corners are top left, top right, bottom right.
    const glm::vec3 origin = plate[0].position, right = plate[1].position - origin, low = plate[2].position - plate[1].position;
    for (std::size_t i = 0; i + 6 <= plate.size(); i += 6) {
        const auto at = [&](const glm::vec3& p) { return glm::vec2{glm::dot(p - origin, right) / glm::dot(right, right), glm::dot(p - origin, low) / glm::dot(low, low)}; };
        const auto a = at(plate[i].position), b = at(plate[i + 2].position);
        const float u = (across - a.x) / (b.x - a.x), v = (down - a.y) / (b.y - a.y);
        if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f) continue;
        const glm::vec2 uv = plate[i].uv + (plate[i + 2].uv - plate[i].uv) * glm::vec2{u, v};
        const auto x = static_cast<std::size_t>(uv.x * static_cast<float>(picture.width)), y = static_cast<std::size_t>(uv.y * static_cast<float>(picture.height));
        seen = picture.pixels[(y * picture.width + x) * 4];
    }
    return seen;
}

void the_number() {
    const auto picture = viewer::wagon_plate_picture();
    check(picture.pixels.size() == static_cast<std::size_t>(picture.width) * picture.height * 4 && !picture.mips.empty(), "the picture: whole, with its levels");
    for (const float side : {1.0f, -1.0f}) {
        std::vector<viewer::PlateVertex> plate;
        viewer::add_wagon_plate(plate, 40404044, {.at = {1.5f * side, 1.75f, -4.0f}, .out = {side, 0.0f, 0.0f}, .scale = 1.0f}, glm::mat4{1.0f});
        check(plate.size() == 11 * 6, "the plate: its edge, its black and eight figures");
        // As one stands before the side: up is up, the left of the plate is at
        // one's left. The scene is MSTS's, left-handed: across by up points
        // away from who reads.
        const glm::vec3 right = plate[1].position - plate[0].position, low = plate[2].position - plate[1].position;
        check(low.y < 0.0f && glm::dot(glm::cross(right, -low), glm::vec3{side, 0.0f, 0.0f}) < 0.0f, "the plate: neither mirrored nor upside down");
        check(shown(plate, picture, 0.002f, 0.5f) < 40 && shown(plate, picture, 0.5f, 0.07f) > 200 && shown(plate, picture, 0.5f, 0.13f) < 40, "the plate: black, a white line, black");
        for (int i = 0; i < 8; ++i) {
            const bool four = i % 2 == 0 || i == 7;
            int lit = 0, low_left = 0, low_right = 0;
            for (int y = 0; y < 40; ++y)
                for (int x = 0; x < 40; ++x) {
                    const float u = 0.035f + 0.93f * (static_cast<float>(i) + (static_cast<float>(x) + 0.5f) / 40.0f) / 8.0f, v = 0.15f + 0.7f * (static_cast<float>(y) + 0.5f) / 40.0f;
                    if (shown(plate, picture, u, v) < 128) continue;
                    ++lit;
                    if (y >= 32 && y < 35) ++(x < 20 ? low_left : low_right);
                }
            const auto what = "figure " + std::to_string(i + 1) + (side > 0.0f ? " on the right" : " on the left");
            check(lit > 160 && lit < 800, what + ": white on black, " + std::to_string(lit));
            // A 4 stands on its right leg, a 0 on its middle.
            check(four ? low_left == 0 && low_right > 0 : low_left > 0 && low_right > 0, what + ": itself, " + std::to_string(low_left) + " and " + std::to_string(low_right));
        }
    }
    std::array<int, 10> white{};
    for (std::uint32_t d = 0; d < 10; ++d)
        for (std::uint32_t y = 0; y < picture.height; ++y)
            for (std::uint32_t x = d * picture.width / 16; x < (d + 1) * picture.width / 16; ++x) white[d] += picture.pixels[(static_cast<std::size_t>(y) * picture.width + x) * 4] > 128;
    for (std::size_t d = 0; d < 10; ++d) check(white[d] > 300 && white[d] < 3500, "the picture: figure " + std::to_string(d) + " in its cell, " + std::to_string(white[d]));
}

} // namespace

int main() {
    plain_box();
    what_it_keeps_off();
    ribs();
    frame_only();
    by_the_image();
    none();
    the_number();
    if (failures == 0) std::cout << "wagon plate tests passed\n";
    return failures == 0 ? 0 : 1;
}
