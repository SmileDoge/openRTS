// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The side mirrors of a car's model (assets/mirror_faces.hpp): the glass
// found by the part's name and its form, whatever the train; what is only
// called so (a mirrored half of a body, a lamp's reflector) or only looks so
// (a window) is none; a part that moves; the marks by hand of a car's
// companion (formats::CarMirror), and those marks read and written.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include <openrts/assets/mirror_faces.hpp>
#include <openrts/assets/model.hpp>
#include <openrts/formats/car_companion.hpp>
#include <openrts/formats/rolling_stock.hpp>

namespace {

using namespace openrts;
using Point = std::array<float, 3>;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (condition) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

bool near(const Point& a, const Point& b, const float by = 0.002f) {
    return std::fabs(a[0] - b[0]) < by && std::fabs(a[1] - b[1]) < by && std::fabs(a[2] - b[2]) < by;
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

// Four corners in the order they are seen from the front: a clockwise turn in
// a left-handed space.
void add_quad(assets::Model& model, const std::int32_t node, const std::array<Point, 4>& corners, const std::uint8_t level = 0) {
    const auto first = static_cast<std::uint32_t>(model.vertices.size());
    for (const auto& p : corners) {
        assets::Vertex v{};
        v.position[0] = p[0], v.position[1] = p[1], v.position[2] = p[2];
        model.vertices.push_back(v);
    }
    const auto start = static_cast<std::uint32_t>(model.indices.size());
    model.indices.insert(model.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
    model.draws.push_back({.first_index = start, .index_count = 6, .material = 0, .node = node, .level = level});
}

// A plate across the car, `width` by `height` m, looking along z to the front
// (`way` 1) or to the back (-1).
void add_plate(assets::Model& model, const std::int32_t node, const Point& c, const float width, const float height, const float way, const std::uint8_t level = 0) {
    const float w = 0.5f * width, h = 0.5f * height;
    const Point a{c[0] - w, c[1] - h, c[2]}, b{c[0] - w, c[1] + h, c[2]}, d{c[0] + w, c[1] + h, c[2]}, e{c[0] + w, c[1] - h, c[2]};
    if (way < 0.0f) add_quad(model, node, {a, b, d, e}, level);
    else add_quad(model, node, {a, e, d, b}, level);
}

// A mirror: the glass looking to the back of the car, its housing behind it.
void add_mirror(assets::Model& model, const std::int32_t node, const Point& c) {
    const float back = c[2] > 0.0f ? -1.0f : 1.0f;
    add_plate(model, node, c, 0.2f, 0.3f, back);
    add_plate(model, node, {c[0], c[1], c[2] - back * 0.04f}, 0.24f, 0.34f, -back);
    add_plate(model, node, {c[0] * 0.95f, c[1] + 0.3f, c[2] - back * 0.02f}, 0.4f, 0.02f, back); // its arm
}

assets::Model car() {
    assets::Model model;
    model.materials.emplace_back();
    const auto main = add_node(model, "MAIN");
    add_plate(model, main, {0.0f, 2.0f, 8.0f}, 3.0f, 3.0f, 1.0f);
    add_plate(model, main, {0.0f, 2.0f, -8.0f}, 3.0f, 3.0f, -1.0f);
    return model;
}

void rule() {
    auto model = car();
    check(assets::mirror_faces(model).empty(), "a car without mirrors has none");

    const auto left = add_node(model, "Mirror_L"), right = add_node(model, "MIRROR_R");
    add_mirror(model, left, {-1.6f, 3.0f, 7.0f});
    add_mirror(model, right, {1.6f, 3.0f, 7.0f});
    auto faces = assets::mirror_faces(model);
    check(faces.size() == 2, "a pair of mirrors: " + std::to_string(faces.size()));
    if (faces.size() == 2) {
        check(faces[0].node == left && faces[1].node == right && faces[0].name == "Mirror_L", "of their own nodes");
        check(near(faces[0].centre, {-1.6f, 3.0f, 7.0f}) && near(faces[0].normal, {0.0f, 0.0f, -1.0f}), "the glass, not its housing or arm, looks back");
        check(std::fabs(faces[0].area - 0.06f) < 1e-3f && faces[0].points.size() == 6 && faces[0].own_node, "its size");
    }

    // The other cab's looks the other way.
    const auto rear = add_node(model, "zerkalo_zad");
    add_mirror(model, rear, {-1.6f, 3.0f, -7.0f});
    faces = assets::mirror_faces(model);
    check(faces.size() == 3 && near(faces.back().normal, {0.0f, 0.0f, 1.0f}), "the rear cab's looks to the front");

    // The nearest level alone.
    auto levels = car();
    const auto far_node = add_node(levels, "MIRROR_L");
    add_plate(levels, far_node, {-1.6f, 3.0f, 7.0f}, 0.2f, 0.3f, -1.0f, 1);
    check(assets::mirror_faces(levels).empty(), "a farther level's is not looked at");
}

// Called a mirror, or looking like one, and none.
void no_mirrors() {
    // A half of a body copied to the other side.
    auto half = car();
    const auto body = add_node(half, "MIRRORLEFT2");
    for (int k = 0; k < 35; ++k) add_plate(half, body, {-1.5f, 1.0f + 0.05f * static_cast<float>(k), 7.5f - 0.4f * static_cast<float>(k)}, 0.3f, 0.3f, -1.0f);
    check(assets::mirror_faces(half).empty(), "a mirrored half of a body is no mirror");

    // A headlight's reflector: ahead, looking to the front, in the middle.
    auto lamp = car();
    const auto reflector = add_node(lamp, "headlight_mirror");
    add_plate(lamp, reflector, {0.0f, 3.8f, 8.1f}, 0.3f, 0.3f, 1.0f);
    add_plate(lamp, reflector, {-1.3f, 1.4f, 8.1f}, 0.3f, 0.3f, 1.0f);
    check(assets::mirror_faces(lamp).empty(), "a headlight's reflector is no side mirror");

    // A window by the cab, of a mirror's size and place.
    auto window = car();
    const auto glass = add_node(window, "GLASS_L");
    add_plate(window, glass, {-1.6f, 3.0f, 7.0f}, 0.2f, 0.3f, -1.0f);
    check(assets::mirror_faces(window).empty(), "a window is no mirror");

    // The cab's own looking glass inside.
    auto inside = car();
    add_plate(inside, add_node(inside, "mirror_cab"), {0.4f, 3.0f, 7.0f}, 0.2f, 0.3f, -1.0f);
    check(assets::mirror_faces(inside).empty(), "one within the body is no side mirror");
}

// The glass over its painted back plate, both looking back: the outer one.
void over_another() {
    auto model = car();
    const auto node = add_node(model, "MIRROR_L");
    add_plate(model, node, {-1.6f, 3.0f, 7.02f}, 0.22f, 0.32f, -1.0f);
    add_plate(model, node, {-1.6f, 3.0f, 7.0f}, 0.2f, 0.3f, -1.0f);
    const auto faces = assets::mirror_faces(model);
    check(faces.size() == 1 && std::fabs(faces[0].centre[2] - 7.0f) < 1e-3f, "of two one over the other, the outer");
}

// The part hangs on a node, moves with it: the points are its own.
void moving_part() {
    auto model = car();
    const auto arm = add_node(model, "MIRROR_ARM", 0, {-1.4f, 3.0f, 7.0f});
    const auto glass = add_node(model, "Glass01", arm, {-0.2f, 0.1f, 0.0f});
    add_plate(model, glass, {0.0f, 0.0f, 0.0f}, 0.2f, 0.3f, -1.0f);
    const auto faces = assets::mirror_faces(model);
    check(faces.size() == 1 && faces[0].node == glass, "a node under one called a mirror");
    if (faces.size() != 1) return;
    check(near(faces[0].centre, {-1.6f, 3.1f, 7.0f}), "where it is in the car at rest");
    float most = 0.0f;
    for (const auto& p : faces[0].points) most = (std::max)(most, std::fabs(p[0]) + std::fabs(p[1]) + std::fabs(p[2]));
    check(most < 0.3f, "its points in its own node's space");
}

// A node with the wipers beside its mirrors (the 2ЭС6's): they go to a node of
// their own, the mirror with its housing and arm stays, and nothing of the
// model is lost or moved.
void wipers_beside() {
    const auto drawn = [](const assets::Model& model, const std::int32_t node) {
        std::size_t count = 0;
        for (const auto& draw : model.draws)
            if (draw.node == node && draw.level == 0) count += draw.index_count / 3;
        return count;
    };
    auto alone = car();
    add_mirror(alone, add_node(alone, "MIRROR_L"), {-1.6f, 3.0f, 7.0f});
    const auto before = alone.draws.size();
    check(assets::part_mirrors(alone, assets::mirror_faces(alone)) == 0 && alone.draws.size() == before && alone.nodes.size() == 2, "a mirror with its arm alone stays one node");

    auto model = car();
    const auto node = add_node(model, "cabzerk", 0, {0.0f, 0.5f, 0.0f});
    const auto first = model.draws.size();
    add_plate(model, node, {-0.8f, 2.5f, 7.6f}, 0.03f, 0.9f, 1.0f); // the wipers, before and after the mirrors
    for (const float x : {-1.6f, 1.6f}) add_mirror(model, node, {x, 2.5f, 7.0f});
    add_plate(model, node, {0.8f, 2.5f, 7.6f}, 0.03f, 0.9f, 1.0f);
    // In one draw, as a shape has a material's.
    model.draws[first].index_count = static_cast<std::uint32_t>(model.indices.size()) - model.draws[first].first_index;
    model.draws.resize(first + 1);
    add_plate(model, node, {-0.8f, 2.5f, 7.6f}, 0.03f, 0.9f, 1.0f, 1); // a farther level's
    const auto after = add_node(model, "roof");
    add_plate(model, after, {0.0f, 4.0f, 0.0f}, 1.0f, 1.0f, 1.0f);
    const auto was = model;

    const auto faces = assets::mirror_faces(model);
    check(faces.size() == 2, "the two mirrors of one node: " + std::to_string(faces.size()));
    check(assets::part_mirrors(model, faces) == 1, "parted");
    const auto rest = static_cast<std::int32_t>(model.nodes.size() - 1);
    check(model.nodes.size() == was.nodes.size() + 1 && model.parents.back() == node && model.nodes.back().name == "cabzerk#rest", "a node of its own, on that one");
    check(assets::mirror_rest_of(model, rest) == node && assets::mirror_rest_of(model, node) == -1 && assets::mirror_rest_of(model, -1) == -1, "and it is known what it was parted from");
    check(drawn(model, node) == 12 && drawn(model, rest) == 4, "mirrors, housings and arms stay, the wipers go: " + std::to_string(drawn(model, node)) + ", " + std::to_string(drawn(model, rest)));
    check(drawn(model, after) == 2 && model.draws.back().node == after && model.draws[model.draws.size() - 2].node == node, "the other nodes' draws and the farther level's as they were");
    auto a = model.indices, b = was.indices;
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    check(a == b && model.vertices.size() == was.vertices.size(), "no triangle lost");
    const auto again = assets::mirror_faces(model);
    check(again.size() == 2 && near(again[0].centre, faces[0].centre) && again[0].node == node, "the mirrors are found where they were");
    check(assets::part_mirrors(model, again) == 0, "a second time there is nothing to part");
}

void marks() {
    auto model = car();
    const auto left = add_node(model, "MIRROR_L"), plain = add_node(model, "Box07");
    add_mirror(model, left, {-1.6f, 3.0f, 7.0f});
    add_mirror(model, plain, {1.6f, 3.0f, 7.0f});
    add_plate(model, plain, {1.6f, 2.5f, 7.0f}, 0.1f, 0.1f, -1.0f); // a small one under it

    using Mark = formats::CarMirror;
    const auto with = [&](const std::vector<Mark>& marks) { return assets::mirror_faces(model, marks); };
    check(with({}).size() == 1, "one is called so");
    check(with({{.node = "mirror_l", .mirror = false}}).empty(), "that is not a mirror: none, letters' case does not count");
    auto faces = with({{.node = "BOX07"}});
    check(faces.size() >= 2, "a node said to be a mirror: its glass too");
    faces = with({{.node = "Box07", .at = Point{1.6f, 2.5f, 7.0f}}});
    check(faces.size() == 2 && near(faces.back().centre, {1.6f, 2.5f, 7.0f}) && faces.back().node == plain, "the one face that is at the point");
    faces = with({{.node = "Box07"}, {.node = "Box07", .at = Point{1.6f, 2.5f, 7.0f}, .mirror = false}});
    bool small = false, large = false;
    for (const auto& face : faces) {
        small = small || near(face.centre, {1.6f, 2.5f, 7.0f});
        large = large || near(face.centre, {1.6f, 3.0f, 7.0f});
    }
    check(!small && large, "all of a node but the one at the point");
    check(with({{.node = "nobody"}, {.node = "Box07", .at = Point{9.0f, 9.0f, 9.0f}}}).size() == 1, "no such node, no face there: nothing");
    const auto face = assets::flat_face(model, plain, {1.62f, 3.05f, 7.0f});
    check(near(face.centre, {1.6f, 3.0f, 7.0f}) && face.points.size() == 6, "the face under a click");
    check(assets::flat_face(model, plain, {0.0f, 0.0f, 0.0f}).points.empty(), "none far from it");
}

// A cab's own shape: a wall with its windows at 1.7 m, a desk, and beside it, in the desk's node, what `more` adds.
assets::Model cab(const std::function<void(assets::Model&, std::int32_t)>& more, const float turn = 1.0f) {
    assets::Model model;
    model.materials.emplace_back();
    const auto room = add_node(model, "ROOM"), desk = add_node(model, "ZADPULT");
    for (const float side : {-1.7f, 1.7f})
        add_quad(model, room, {Point{side, 1.5f, 6.0f}, Point{side, 3.5f, 6.0f}, Point{side, 3.5f, 8.0f}, Point{side, 1.5f, 8.0f}});
    add_plate(model, room, {0.0f, 2.5f, 8.2f}, 3.4f, 2.0f, -1.0f);
    add_plate(model, desk, {0.0f, 1.8f, 7.4f}, 2.0f, 0.5f, -1.0f);
    more(model, desk);
    if (turn < 0.0f)
        for (auto& v : model.vertices) v.position[0] = -v.position[0], v.position[2] = -v.position[2];
    return model;
}

void of_a_cab() {
    const auto pair = [](assets::Model& m, const std::int32_t desk) {
        for (const float side : {-1.85f, 1.85f}) add_plate(m, desk, {side, 2.7f, 7.6f}, 0.14f, 0.3f, -1.0f);
    };
    for (const float turn : {1.0f, -1.0f}) {
        const auto model = cab(pair, turn);
        check(assets::mirror_faces(model).empty(), "not called so: the outside's rule finds none");
        const auto faces = assets::cab_mirror_faces(model);
        check(faces.size() == 2, "a pair past the cab's windows: " + std::to_string(faces.size()));
        if (faces.size() != 2) continue;
        check(near(faces[0].centre, {-1.85f * turn, 2.7f, 7.6f * turn}) && near(faces[0].normal, {0.0f, 0.0f, -turn}) && !faces[0].own_node && faces[0].name == "ZADPULT",
              "the glass alone, whichever way the cab is turned");
    }
    const auto none = [](const std::string& what, const std::function<void(assets::Model&, std::int32_t)>& more) {
        check(assets::cab_mirror_faces(cab(more)).empty(), what);
    };
    none("a cab without them has none", [](assets::Model&, std::int32_t) {});
    none("within the wall", [](assets::Model& m, const std::int32_t n) { add_plate(m, n, {1.6f, 2.7f, 7.6f}, 0.14f, 0.3f, -1.0f); });
    none("looking ahead", [](assets::Model& m, const std::int32_t n) { add_plate(m, n, {1.85f, 2.7f, 7.6f}, 0.14f, 0.3f, 1.0f); });
    none("a wall between two rooms", [](assets::Model& m, const std::int32_t n) { add_plate(m, n, {1.8f, 2.9f, 7.6f}, 0.14f, 2.0f, -1.0f); });
    none("a handrail", [](assets::Model& m, const std::int32_t n) { add_plate(m, n, {1.85f, 2.7f, 7.6f}, 0.03f, 0.6f, -1.0f); });
    none("in the machine room", [](assets::Model& m, const std::int32_t n) { add_plate(m, n, {1.85f, 2.7f, 2.4f}, 0.14f, 0.3f, -1.0f); });
    // A little domed: two flat halves 2 cm off one plane at the edge are one glass; drawn twice, one as well.
    const auto domed = [&](assets::Model& m, const std::int32_t n) {
        add_quad(m, n, {Point{1.78f, 2.55f, 7.6f}, Point{1.78f, 2.85f, 7.6f}, Point{1.85f, 2.85f, 7.6f}, Point{1.85f, 2.55f, 7.6f}});
        add_quad(m, n, {Point{1.85f, 2.55f, 7.6f}, Point{1.85f, 2.85f, 7.6f}, Point{1.95f, 2.85f, 7.61f}, Point{1.95f, 2.55f, 7.61f}});
    };
    check(assets::cab_mirror_faces(cab(domed)).size() == 1, "a little domed");
    const auto twice = [&](assets::Model& m, const std::int32_t n) { pair(m, n), pair(m, n); };
    check(assets::cab_mirror_faces(cab(twice)).size() == 2, "drawn twice, one glass a side");
}

void names() {
    for (const auto* name : {"MIRROR_L", "a01mirr", "Zerkalo1", "ZERK_PR", "rearview", "\xD0\x97\xD0\xB5\xD1\x80\xD0\xBA\xD0\xB0\xD0\xBB\xD0\xBE"})
        check(assets::mirror_name(name), std::string("called a mirror: ") + name);
    for (const auto* name : {"MAIN", "GLASS_L", "HEADLIGHT", "miror", ""}) check(!assets::mirror_name(name), std::string("not called a mirror: ") + name);
}

void words() {
    const std::string wag = "Wagon ( \"a\"\n Type ( Freight )\n ORTSMirror ( \"Mirror_L\" )\n ORTSMirror ( \"Box 07\" 1.6 -2.5 7 )\n ORTSMirror ( \"MIRROR_R\" not )\n"
                            " ORTSMirror ( \"mirror_l\" not )\n ORTSMirror ( )\n)";
    const auto car = formats::parse_wagon(wag);
    check(car.mirrors.size() == 3, "three marks read: " + std::to_string(car.mirrors.size()));
    if (car.mirrors.size() == 3) {
        check(car.mirrors[0].mirror && !car.mirrors[0].at, "a node: the first of its words counts");
        check(car.mirrors[1].at && near(*car.mirrors[1].at, {1.6f, -2.5f, 7.0f}) && car.mirrors[1].node == "box 07", "a node and a point");
        check(!car.mirrors[2].mirror && !car.mirrors[2].at, "not a mirror");
    }
    check(formats::write_mirror({.node = "Box07", .at = Point{1.6f, -2.5f, 7.0f}, .mirror = false}) == "ORTSMirror ( \"Box07\" 1.6 -2.5 7 not )",
          "written: " + formats::write_mirror({.node = "Box07", .at = Point{1.6f, -2.5f, 7.0f}, .mirror = false}));

    std::string why;
    auto companion = formats::CarCompanion::parse("Wagon (\n    # by hand\n    Mass ( 60t )\n)\n", why).value();
    const auto before = companion.text();
    const formats::CarMirror one{.node = "MIRROR_L", .mirror = false}, two{.node = "Box07", .at = Point{1.6f, 2.5f, 7.0f}};
    companion.put_mirror(one);
    companion.put_mirror(two);
    auto read = formats::parse_wagon(companion.text());
    check(read.mirrors.size() == 2 && !read.mirrors[0].mirror && read.mirrors[1].mirror, "two put into a companion: " + companion.text());
    companion.put_mirror({.node = "mirror_l"});
    read = formats::parse_wagon(companion.text());
    check(read.mirrors.size() == 2 && read.mirrors[0].mirror, "the same one again: its words in their place");
    companion.drop_mirror(one);
    companion.drop_mirror(two);
    check(companion.text() == before, "both taken back: the text as it was: " + companion.text());
}

} // namespace

int main() {
    rule();
    no_mirrors();
    over_another();
    moving_part();
    wipers_beside();
    marks();
    of_a_cab();
    names();
    words();
    if (failures == 0) std::cout << "mirror faces: all checks passed" << std::endl;
    return failures == 0 ? 0 : 1;
}
