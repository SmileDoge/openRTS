// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Blocks (docs/scene.md, "Blocks"; scene/block.hpp): the figures' corners,
// edges and faces, the pictures on them in metres, a block moved, sized,
// cut, made higher, made hollow, bent only outwards; the ones that cannot be
// refused; a block in a scene's file and back, a newer build's members in it
// kept.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <string>

#include <glm/geometric.hpp>

#include <openrts/scene/block.hpp>
#include <openrts/scene/components.hpp>
#include <openrts/scene/scene_file.hpp>

using namespace openrts;
using scene::Block;
using scene::BlockShape;
using scene::BlockGeometry;
using scene::BlockRefusal;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}
bool near(const double a, const double b, const double eps = 1e-5) { return std::abs(a - b) <= eps; }
bool near(const glm::dvec3& a, const glm::dvec3& b, const double eps = 1e-5) { return glm::distance(a, b) <= eps; }

std::string text(const glm::dvec3& v) { return "(" + std::to_string(v.x) + ", " + std::to_string(v.y) + ", " + std::to_string(v.z) + ")"; }

// Closed and convex: Euler's count, each edge of two faces, each corner on
// the inner side of every face, each face's order round its normal.
void whole(const BlockGeometry& g, const std::string& what) {
    check(g.ok(), what + ": a block");
    check(g.points.size() + g.faces.size() == g.edges.size() + 2,
          what + ": closed (" + std::to_string(g.points.size()) + " corners, " + std::to_string(g.faces.size()) + " faces, " + std::to_string(g.edges.size()) + " edges)");
    for (const auto& e : g.edges)
        if (e.left == e.right) return check(false, what + ": an edge of one face");
    for (const auto& f : g.faces) {
        for (const auto& p : g.points)
            if (glm::dot(f.normal, p) > f.distance + 2e-4) return check(false, what + ": a corner outside a face");
        const auto &a = g.points[f.corners[0]], &b = g.points[f.corners[1]], &c = g.points[f.corners[2]];
        if (glm::dot(glm::cross(b - a, c - a), f.normal) <= 0.0) return check(false, what + ": a face's order");
    }
}

double volume(const BlockGeometry& g) {
    double out = 0.0;
    for (const auto& f : g.faces)
        for (std::size_t k = 1; k + 1 < f.corners.size(); ++k)
            out += glm::dot(g.points[f.corners[0]], glm::cross(g.points[f.corners[k]], g.points[f.corners[k + 1]])) / 6.0;
    return out;
}
double volume(const BlockShape& b) { return volume(scene::block_geometry(b)); }

std::size_t face_towards(const BlockShape& b, const glm::dvec3& normal) {
    for (std::size_t i = 0; i < b.faces.size(); ++i)
        if (glm::dot(b.faces[i].normal, normal) > 0.999) return i;
    return 999;
}
const BlockGeometry::Face& part_of(const BlockGeometry& g, const std::size_t face) {
    return *std::find_if(g.faces.begin(), g.faces.end(), [&](const auto& f) { return f.face == face; });
}

void figures() {
    const glm::dvec3 size{2.0, 3.0, 4.0};
    const auto box = scene::block_geometry(scene::box_block(size));
    whole(box, "a cube");
    check(box.points.size() == 8 && box.faces.size() == 6 && box.edges.size() == 12, "a cube: 8 corners, 6 faces, 12 edges");
    check(near(box.low, {-1.0, 0.0, -2.0}) && near(box.high, {1.0, 3.0, 2.0}), "a cube stands on its origin: " + text(box.low) + text(box.high));
    check(near(volume(box), 24.0), "a cube's volume");
    const auto plane = scene::block_geometry(scene::figure_block(scene::Figure::plane, size));
    whole(plane, "a plane");
    check(near(plane.size(), {2.0, scene::plane_thickness, 4.0}), "a plane is thin");
    const auto wedge = scene::block_geometry(scene::wedge_block(size));
    whole(wedge, "a wedge");
    check(wedge.points.size() == 6 && wedge.faces.size() == 5 && near(volume(wedge), 12.0) && near(wedge.size(), size), "a wedge: half a cube");
    const auto round = scene::block_geometry(scene::cylinder_block(size, 24));
    whole(round, "a cylinder");
    check(round.points.size() == 48 && round.faces.size() == 26 && near(round.size(), size), "a cylinder of 24 sides: " + text(round.size()));
    const auto ball = scene::block_geometry(scene::ball_block(size, 24));
    whole(ball, "a ball");
    check(ball.faces.size() == 24 * 12 && ball.points.size() == 24 * 11 + 2 && near(ball.size(), size), "a ball of 24 sides: " + std::to_string(ball.faces.size()) + " faces, " + std::to_string(ball.points.size()) + " corners");
    const double true_ball = 4.0 / 3.0 * 3.14159265 * 1.0 * 1.5 * 2.0;
    check(volume(ball) > true_ball * 0.95 && volume(ball) < true_ball, "a ball's volume");
    for (const auto figure : {scene::Figure::box, scene::Figure::plane, scene::Figure::wedge, scene::Figure::cylinder, scene::Figure::ball})
        check(scene::figure_of(scene::figure_block(figure, {1.0, 2.0, 3.0})) == figure, "a figure is what it was made as");
    {
        const auto slanted = scene::cut_block(scene::box_block({2.0, 2.0, 2.0}), glm::normalize(glm::dvec3{1.0, 1.0, 1.0}), 1.0, {});
        check(slanted && !scene::figure_of(*slanted), "a cut one is a block");
    }
    for (const std::uint32_t sides : {3u, 4u, 5u, 7u, 16u, 64u}) whole(scene::block_geometry(scene::cylinder_block({1.0, 1.0, 1.0}, sides)), "a cylinder of " + std::to_string(sides));
    for (const std::uint32_t sides : {4u, 5u, 6u, 11u, 48u}) whole(scene::block_geometry(scene::ball_block({1.0, 2.0, 0.5}, sides)), "a ball of " + std::to_string(sides));
    // Lying cylinders.
    for (int axis = 0; axis < 3; ++axis) {
        BlockShape b = scene::box_block({2.0, 2.0, 2.0});
        std::erase_if(b.faces, [&](const auto& f) { return std::abs(f.normal[axis]) < 0.5; });
        scene::BlockRound r;
        r.centre = {0.0, 1.0, 0.0};
        r.radius = glm::dvec3{1.0};
        r.radius[axis] = 0.0;
        b.rounds.push_back(r);
        whole(scene::block_geometry(b), "a cylinder along axis " + std::to_string(axis));
    }
    // The ones that are no block.
    BlockShape none;
    check(!scene::block_geometry(none).ok(), "no faces: no block");
    auto open = scene::box_block(size);
    open.faces.erase(open.faces.begin());
    check(scene::block_geometry(open).open, "a cube without its top has no end");
    auto empty = scene::box_block(size);
    empty.faces[0].distance = -1.0;
    check(!scene::block_geometry(empty).ok(), "a cube with its top under its bottom: nothing");
    auto twice = scene::box_block(size);
    twice.faces.push_back(twice.faces[0]);
    twice.faces.push_back(twice.faces[3]);
    const auto g = scene::block_geometry(twice);
    whole(g, "a cube with faces said twice");
    check(g.faces.size() == 6, "the same face twice is one");
    auto touching = scene::box_block(size); // a plane that only touches an edge
    scene::BlockFace f;
    f.normal = glm::normalize(glm::dvec3{1.0, 1.0, 0.0});
    f.distance = glm::dot(f.normal, glm::dvec3{1.0, 3.0, 0.0});
    touching.faces.push_back(f);
    whole(scene::block_geometry(touching), "a plane along an edge");
    check(scene::block_geometry(touching).faces.size() == 6, "a plane along an edge is no face");
}

void pictures() {
    // A cube 3 m wide with a picture of 1 m: three of them across, upright,
    // not mirrored, from every side.
    auto box = scene::box_block({3.0, 2.0, 5.0});
    const auto g = scene::block_geometry(box);
    for (const auto& part : g.faces) {
        glm::dvec3 right, up;
        scene::face_axes(part.normal, right, up);
        check(near(glm::cross(right, up), -part.normal) || near(glm::cross(up, right), part.normal) || near(glm::cross(up, right), -part.normal), "axes across a face");
        // As one looks along -normal: right is east when one looks north.
        const auto p = g.points[part.corners[0]];
        const auto uv = scene::block_uv(box, part, p), r = scene::block_uv(box, part, p + right), u = scene::block_uv(box, part, p + up);
        check(near(r.x - uv.x, 1.0) && near(r.y, uv.y) && near(u.y - uv.y, -1.0) && near(u.x, uv.x), "a metre is one picture on each face");
    }
    glm::dvec3 right, up;
    scene::face_axes({0.0, 0.0, -1.0}, right, up); // seen looking north
    check(near(right, {1.0, 0.0, 0.0}) && near(up, {0.0, 1.0, 0.0}), "a south wall: right is east " + text(right));
    scene::face_axes({0.0, 1.0, 0.0}, right, up); // seen from above
    check(near(right, {1.0, 0.0, 0.0}) && near(up, {0.0, 0.0, 1.0}), "a floor: right is east, up is north " + text(right));

    // The step, the shift, the turn.
    const auto south = face_towards(box, {0.0, 0.0, -1.0});
    auto& look = *scene::face_look(box, south);
    look.step = {2.0, 0.5};
    look.shift = {0.25, 0.5};
    const auto low_left = scene::block_uv(box, part_of(g, south), {-1.5 + 0.25, 0.5, -2.5});
    check(near(low_left.x, 0.0) && near(low_left.y, 0.0), "the shift: the picture's low left corner there");
    const auto on = scene::block_uv(box, part_of(g, south), {-1.5 + 0.25 + 2.0, 0.5 + 0.5, -2.5});
    check(near(on.x, 1.0) && near(on.y, -1.0), "the step: one picture on");
    look.step = {1.0, 1.0};
    look.shift = {0.0, 0.0};
    look.turn = 90.0;
    const auto turned = scene::block_uv(box, part_of(g, south), {-1.5, 1.0, -2.5});
    check(near(turned.x, 1.0) && near(turned.y, 0.0), "the turn: its right goes up");

    // Fitted to the face.
    check(scene::fit_face(box, g, south), "fitted");
    const auto low = scene::block_uv(box, part_of(g, south), {-1.5, 0.0, -2.5}), high = scene::block_uv(box, part_of(g, south), {1.5, 2.0, -2.5});
    check(near(low.x, 0.0) && near(low.y, 0.0) && near(high.x, 1.0) && near(high.y, -1.0) && look.turn == 0.0, "fitted: one picture over the whole face");
    check(scene::fit_face(box, g, south, {3.0, 2.0}) && near(look.step.x, 1.0) && near(look.step.y, 1.0), "fitted three times across");

    // Larger: more pictures, not a stretched one; the same corner.
    auto grown = scene::box_block({3.0, 2.0, 5.0});
    check(scene::resize_block(grown, {6.0, 2.0, 5.0}) == BlockRefusal::none, "resized");
    const auto after = scene::block_geometry(grown);
    const auto wall = face_towards(grown, {0.0, 0.0, -1.0});
    check(near(after.size(), {6.0, 2.0, 5.0}) && near(after.low, {-3.0, 0.0, -2.5}), "its new size, on its origin");
    const auto a = scene::block_uv(grown, part_of(after, wall), {-3.0, 0.0, -2.5}), b = scene::block_uv(grown, part_of(after, wall), {3.0, 0.0, -2.5});
    check(near(a.x, 0.0) && near(b.x - a.x, 6.0), "six pictures now, from the same corner");
    // A side alone moved: the picture stays.
    auto pushed = scene::box_block({3.0, 2.0, 5.0});
    const auto west = face_towards(pushed, {-1.0, 0.0, 0.0});
    const auto before = scene::block_uv(pushed, part_of(scene::block_geometry(pushed), face_towards(pushed, {0.0, 0.0, -1.0})), {0.5, 1.0, -2.5});
    check(scene::move_face(pushed, west, 1.5) == BlockRefusal::none, "pushed");
    const auto now = scene::block_geometry(pushed);
    check(near(now.low.x, -3.0) && near(now.high.x, 1.5), "one side moved");
    const auto same = scene::block_uv(pushed, part_of(now, face_towards(pushed, {0.0, 0.0, -1.0})), {0.5, 1.0, -2.5});
    check(near(before.x, same.x) && near(before.y, same.y), "the picture did not move with it");
    // The origin put elsewhere: the picture stays on the block.
    auto moved = pushed;
    scene::move_block(moved, {10.0, -4.0, 2.0});
    const auto there = scene::block_uv(moved, part_of(scene::block_geometry(moved), face_towards(moved, {0.0, 0.0, -1.0})), {10.5, -3.0, -0.5});
    check(near(there.x, same.x) && near(there.y, same.y), "moved with its origin: the same picture");

    // Round it: as long as the circle, going on from side to side, light as
    // the curve's.
    const auto round = scene::cylinder_block({2.0, 3.0, 2.0}, 24);
    const auto rg = scene::block_geometry(round);
    const auto extent = scene::face_extent(round, rg, round.faces.size());
    check(extent && near(extent->second.x, 2.0 * 3.14159265, 0.05) && near(extent->second.y, 3.0), "a cylinder's side unrolled");
    for (const auto& part : rg.faces) {
        if (!part.round) continue;
        double low_u = 1e9, high_u = -1e9;
        for (const auto c : part.corners) {
            const auto uv = scene::block_uv(round, part, rg.points[c]);
            low_u = (std::min)(low_u, uv.x);
            high_u = (std::max)(high_u, uv.x);
            const auto n = scene::block_normal(round, part, rg.points[c]);
            check(near(n, glm::normalize(glm::dvec3{rg.points[c].x, 0.0, rg.points[c].z})), "a cylinder is lit as a round one");
        }
        const double side = extent->second.x / 24.0;
        check(near(low_u, part.side * side, 1e-4) && near(high_u, (part.side + 1) * side, 1e-4), "side by side round it");
    }
    // Made flat sides: the pictures as they were.
    for (const int axis : {1, 0, 2}) {
        BlockShape b2 = scene::box_block({2.0, 2.0, 2.0});
        std::erase_if(b2.faces, [&](const auto& f) { return std::abs(f.normal[axis]) < 0.5; });
        scene::BlockRound r;
        r.centre = {0.1, 1.0, 0.0};
        r.radius = glm::dvec3{0.9};
        r.radius[axis] = 0.0;
        r.sides = 9;
        r.step = {0.7, 1.3};
        r.shift = {0.2, -0.4};
        r.turn = 20.0;
        b2.rounds.push_back(r);
        const auto before_flat = scene::block_geometry(b2);
        auto flat = b2;
        check(scene::flatten_rounds(flat) == BlockRefusal::none && flat.rounds.empty() && flat.faces.size() == 11, "its sides made flat");
        const auto flat_g = scene::block_geometry(flat);
        whole(flat_g, "made flat");
        for (const auto& part : before_flat.faces) {
            if (!part.round) continue;
            for (const auto& f : flat_g.faces) {
                if (glm::dot(f.normal, part.normal) < 1.0 - 1e-6) continue;
                for (const auto c : part.corners) {
                    const auto u1 = scene::block_uv(b2, part, before_flat.points[c]), u2 = scene::block_uv(flat, f, before_flat.points[c]);
                    check(near(u1.x, u2.x, 1e-4) && near(u1.y, u2.y, 1e-4), "flat sides look as the round one did (axis " + std::to_string(axis) + ")");
                }
            }
        }
    }
}

void changes() {
    auto box = scene::box_block({2.0, 2.0, 2.0});
    const auto top = face_towards(box, {0.0, 1.0, 0.0});
    check(scene::move_face(box, top, -3.0) == BlockRefusal::gone && near(volume(box), 8.0), "a face pushed past the other side: refused, nothing changed");
    check(scene::move_face(box, top, 1e6) == BlockRefusal::size, "too high: refused");
    check(scene::move_face(box, top, 1.0) == BlockRefusal::none && near(volume(box), 12.0), "higher");

    // A corner out: its faces bend outwards into more of them.
    auto g = scene::block_geometry(box);
    auto points = g.points;
    const auto corner = static_cast<std::size_t>(std::find_if(points.begin(), points.end(), [](const auto& p) { return near(p, {1.0, 3.0, 1.0}); }) - points.begin());
    points[corner] += glm::dvec3{0.5, 0.5, 0.5};
    auto bent = box;
    check(scene::move_corners(bent, g, points) == BlockRefusal::none, "a corner pulled out");
    const auto bent_g = scene::block_geometry(bent);
    whole(bent_g, "a corner pulled out");
    check(bent_g.points.size() == 8 && bent_g.faces.size() == 9 && volume(bent_g) > 12.0, "three faces made six: " + std::to_string(bent_g.faces.size()));
    // In a little: still outwards nowhere, three cut corners.
    points[corner] = g.points[corner] - glm::dvec3{0.25, 0.25, 0.25};
    auto dented = box;
    check(scene::move_corners(dented, g, points) == BlockRefusal::none, "a corner pushed in");
    whole(scene::block_geometry(dented), "a corner pushed in");
    // Past the middle: the block would bend inwards.
    points[corner] = {-0.5, 0.5, -0.5};
    auto hollow = box;
    check(scene::move_corners(hollow, g, points) == BlockRefusal::hollow && hollow.faces.size() == 6, "a corner past the others: refused, nothing changed");
    // An edge: both its corners, the faces stay flat.
    points = g.points;
    for (auto& p : points)
        if (near(p.y, 3.0) && near(p.x, 1.0)) p.x = 0.0;
    auto roof = box;
    check(scene::move_corners(roof, g, points) == BlockRefusal::none, "an edge moved");
    const auto roof_g = scene::block_geometry(roof);
    whole(roof_g, "an edge moved");
    check(roof_g.faces.size() == 6 && near(volume(roof_g), 9.0), "still six faces");
    // Down onto the other: a wedge.
    for (std::size_t i = 0; i < points.size(); ++i) points[i] = near(g.points[i].y, 3.0) && near(g.points[i].x, 1.0) ? glm::dvec3{-1.0, 3.0, g.points[i].z} : g.points[i];
    auto wedge = box;
    check(scene::move_corners(wedge, g, points) == BlockRefusal::none && scene::block_geometry(wedge).points.size() == 6, "an edge put on another: they are one");
    // The looks stay with the faces.
    auto painted = box;
    for (std::size_t i = 0; i < painted.faces.size(); ++i) painted.faces[i].material.path = "Materials/" + std::to_string(i) + ".material.json5";
    points = g.points;
    for (auto& p : points)
        if (near(p.y, 3.0) && near(p.x, 1.0)) p.x = 0.5;
    check(scene::move_corners(painted, g, points) == BlockRefusal::none, "painted, an edge moved");
    std::set<std::string> looks;
    for (const auto& f : painted.faces) looks.insert(f.material.path);
    check(looks.size() == 6, "each face its material still");

    auto round = scene::cylinder_block({2.0, 2.0, 2.0});
    const auto rg = scene::block_geometry(round);
    check(scene::move_corners(round, rg, rg.points) == BlockRefusal::round, "a round one's corners: refused");
    {
        // Moved there and back many times: the corners stay on the grid.
        auto worn = scene::box_block({2.0, 1.5, 2.5});
        for (int i = 0; i < 40; ++i) {
            const auto now = scene::block_geometry(worn);
            auto to = now.points;
            const auto top = std::max_element(to.begin(), to.end(), [](const auto& a, const auto& b) { return a.x + a.y * 3.0 + a.z * 7.0 < b.x + b.y * 3.0 + b.z * 7.0; });
            top->y += i % 2 == 0 ? 0.5 : -0.5;
            check(scene::move_corners(worn, now, to) == BlockRefusal::none, "up and down");
        }
        const auto end = scene::block_geometry(worn);
        check(glm::length(end.size() - glm::dvec3{2.0, 1.5, 2.5}) < 1e-6, "the size it had");
        for (const auto& p : end.points)
            for (int k = 0; k < 3; ++k) check(std::abs(p[k] * 4.0 - std::round(p[k] * 4.0)) < 1e-6, "on the grid");
    }
    check(scene::move_face(round, round.faces.size(), 0.5) == BlockRefusal::none && near(scene::block_geometry(round).size(), {3.0, 2.0, 3.0}), "a round face pulled out: a wider one");
    check(scene::move_face(round, round.faces.size(), -2.0) == BlockRefusal::gone, "pushed past its middle: refused");
    check(scene::move_face(round, 0, 1.0) == BlockRefusal::none && near(scene::block_geometry(round).size().y, 3.0), "its top higher");

    // Cut.
    scene::BlockLook look;
    look.material.path = "Materials/cut.material.json5";
    const auto cube = scene::box_block({2.0, 2.0, 2.0});
    const glm::dvec3 slant = glm::normalize(glm::dvec3{1.0, 1.0, 0.0});
    const auto below = scene::cut_block(cube, slant, glm::dot(slant, glm::dvec3{0.0, 1.0, 0.0}), look);
    const auto above = scene::cut_block(cube, -slant, -glm::dot(slant, glm::dvec3{0.0, 1.0, 0.0}), look);
    check(below && above && near(volume(*below) + volume(*above), 8.0) && near(volume(*below), 4.0), "cut in two halves");
    if (below) {
        whole(scene::block_geometry(*below), "a cut half");
        check(below->faces.size() == 5 && below->faces.back().material.path == look.material.path, "its lost faces gone, the cut its own look: " + std::to_string(below->faces.size()));
    }
    check(!scene::cut_block(cube, slant, -10.0, look), "a cut that leaves nothing");
    const auto whole_one = scene::cut_block(cube, slant, 10.0, look);
    check(whole_one && whole_one->faces.size() == 6, "a cut past the block leaves it as it was");
    // A cylinder cut stays round.
    const auto half = scene::cut_block(scene::cylinder_block({2.0, 2.0, 2.0}), {1.0, 0.0, 0.0}, 0.3, look);
    check(half && half->rounds.size() == 1 && half->faces.size() == 3, "a cut cylinder is round still");
    if (half) whole(scene::block_geometry(*half), "a cut cylinder");
    const auto cap = scene::cut_block(scene::ball_block({2.0, 2.0, 2.0}), {0.1, -1.0, 0.2}, -1.2, look);
    check(cap.has_value(), "a ball's cap");
    if (cap) whole(scene::block_geometry(*cap), "a ball's cap");

    // Made higher into another block.
    const auto wedge_block = scene::wedge_block({2.0, 2.0, 2.0});
    const auto wg = scene::block_geometry(wedge_block);
    for (std::size_t i = 0; i < wedge_block.faces.size(); ++i) {
        const auto made = scene::extrude_face(wedge_block, wg, i, 0.5);
        check(made.has_value(), "a block on a face");
        if (!made) continue;
        const auto mg = scene::block_geometry(*made);
        whole(mg, "a block on a face");
        double area = 0.0;
        const auto& part = part_of(wg, i);
        for (std::size_t k = 1; k + 1 < part.corners.size(); ++k)
            area += glm::length(glm::cross(wg.points[part.corners[k]] - wg.points[part.corners[0]], wg.points[part.corners[k + 1]] - wg.points[part.corners[0]])) * 0.5;
        check(near(volume(mg), area * 0.5), "as large as the face, as high as asked");
    }
    const auto tower = scene::cylinder_block({2.0, 2.0, 2.0});
    const auto on_top = scene::extrude_face(tower, scene::block_geometry(tower), 0, 1.0);
    check(on_top && on_top->rounds.size() == 1 && on_top->faces.size() == 2, "a cylinder's top goes on as a cylinder");
    check(!scene::extrude_face(tower, scene::block_geometry(tower), 2, 1.0), "a round face has no block of its own");

    // Hollow.
    const auto room = scene::hollow_block(cube, 0.2);
    double walls = 0.0;
    for (const auto& w : room) {
        whole(scene::block_geometry(w), "a wall");
        walls += volume(w);
    }
    check(room.size() == 6 && near(walls, 8.0 - 1.6 * 1.6 * 1.6), "a room of six walls, nowhere twice: " + std::to_string(room.size()) + ", " + std::to_string(walls));
    const std::size_t roof_open[] = {face_towards(cube, {0.0, 1.0, 0.0})};
    walls = 0.0;
    const auto pit = scene::hollow_block(cube, 0.2, roof_open);
    for (const auto& w : pit) walls += volume(w);
    check(pit.size() == 5 && near(walls, 8.0 - 1.6 * 1.6 * 1.8), "one without its roof");
    check(scene::hollow_block(cube, 1.5).empty(), "walls thicker than the block: none");
    const auto pipe_from = scene::cylinder_block({2.0, 3.0, 2.0}, 12);
    const std::size_t ends[] = {0, 1};
    const auto pipe = scene::hollow_block(pipe_from, 0.2, ends);
    walls = 0.0;
    for (const auto& w : pipe) {
        walls += volume(w);
        whole(scene::block_geometry(w), "a pipe's side");
        check(w.rounds.size() == 1, "a pipe is round outside: " + std::to_string(w.rounds.size()) + " round, " + std::to_string(w.faces.size()) + " flat, " + std::to_string(volume(w)));
    }
    const double chord = std::cos(3.14159265358979 / 12.0);
    const double inner = 1.0 - 0.2 / chord;
    check(pipe.size() == 12 && near(walls, volume(pipe_from) * (1.0 - inner * inner), 1e-3), "a pipe of 12 sides: " + std::to_string(pipe.size()) + ", " + std::to_string(walls));
    check(scene::hollow_block(scene::ball_block({2.0, 2.0, 2.0}), 0.1).empty(), "a ball has too many sides for walls");

    // A ray.
    const auto cg = scene::block_geometry(cube);
    const auto hit = scene::ray_block(cg, {0.0, 1.0, -10.0}, {0.0, 0.0, 2.0});
    check(hit && near(hit->at, 4.5) && cg.faces[hit->part].face == face_towards(cube, {0.0, 0.0, -1.0}), "a ray from the south hits the south face");
    check(!scene::ray_block(cg, {5.0, 1.0, -10.0}, {0.0, 0.0, 1.0}) && !scene::ray_block(cg, {0.0, 1.0, -10.0}, {0.0, 0.0, -1.0}), "past it, away from it: none");
}

void files() {
    scene::Registry registry;
    scene::register_scene_components(registry);
    scene::Scene s;
    auto& object = s.create("cylinder", nullptr, 7);
    auto& b = object.add<Block>();
    b.faces = scene::cylinder_block({1.0, 2.0, 1.0}).faces;
    b.rounds = scene::cylinder_block({1.0, 2.0, 1.0}).rounds;
    b.anchor = {-0.5, 0.0, -0.5};
    b.faces[0].material.path = "Materials/brick.material.json5";
    b.faces[0].step = {0.3, 0.1};
    const auto text = scene::save_scene(s);
    std::cout << text;
    check(text.find("0000000") == std::string::npos && text.find("99999") == std::string::npos, "its numbers are short");
    check(std::count(text.begin(), text.end(), '\n') < 25, "a face a line");
    // A newer build's members: of a face, of the block.
    auto newer = text;
    newer.replace(newer.find("turn: 0"), 7, "turn: 0, glow: { colour: [1, 0.5, 0] }");
    newer.replace(newer.find("anchor:"), 7, "sky: true,\n          anchor:");
    const auto loaded = scene::load_scene(newer, registry);
    check(loaded.ok() && loaded.warnings.empty(), "read back: " + loaded.error + (loaded.warnings.empty() ? "" : loaded.warnings.front()));
    if (!loaded.ok()) return;
    const auto again = scene::save_scene(*loaded.scene);
    check(again.find("glow: { colour: [1, 0.5, 0] }") != std::string::npos && again.find("sky: true") != std::string::npos, "what a newer build put there stays");
    const auto* back = loaded.scene->find(7)->get<Block>();
    check(back && back->faces.size() == 2 && back->rounds.size() == 1 && back->faces[0].same_look(b.faces[0]) && back->rounds[0].sides == 24, "the same block");
    // Undo's way (object_to_json5) and the built one.
    scene::Scene other;
    scene::object_from_json5(other, scene::object_to_json5(*loaded.scene->find(7)), registry);
    check(scene::save_scene(other) == again, "through the undo's state");
    const auto built = scene::load_built_scene(scene::build_scene(*loaded.scene), registry);
    check(built.ok() && scene::save_scene(*built.scene) == again, "through the built scene");
    auto old = again;
    old.replace(old.find("smooth: true, "), 14, "");
    const auto older = scene::load_scene(old, registry);
    check(older.ok() && older.warnings.empty() && older.scene->find(7)->get<Block>()->rounds[0].smooth, "a member left out has its default");
}

void speed() {
    const auto began = std::chrono::steady_clock::now();
    std::size_t parts = 0;
    for (int i = 0; i < 1000; ++i) parts += scene::block_geometry(scene::box_block({1.0 + i * 0.01, 2.0, 3.0})).faces.size();
    const auto boxes = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) parts += scene::block_geometry(scene::ball_block({1.0 + i * 0.01, 2.0, 3.0}, 24)).faces.size();
    const auto balls = std::chrono::steady_clock::now();
    parts += scene::block_geometry(scene::ball_block({1.0, 2.0, 3.0}, 48)).faces.size();
    const auto end = std::chrono::steady_clock::now();
    const auto us = [](const auto a, const auto b) { return std::chrono::duration<double, std::micro>(b - a).count(); };
    std::cout << "a cube " << us(began, boxes) / 1000.0 << " us, a ball of 24 " << us(boxes, balls) / 20.0 << " us, of 48 " << us(balls, end) << " us (" << parts << ")\n";
}

} // namespace

int main() {
    figures();
    pictures();
    changes();
    files();
    speed();
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "blocks: OK\n";
    return 0;
}
