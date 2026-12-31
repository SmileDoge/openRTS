// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The view in a side mirror (renderer/side_mirrors.hpp): the image laid on
// the glass shows each thing where a real mirror does, its left and right
// with it; nothing behind the mirror is in it; which mirrors are drawn, and
// whose turn it is. No graphics.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <string>
#include <vector>

#include <glm/ext/matrix_clip_space.hpp>
#include <glm/geometric.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <openrts/renderer/side_mirrors.hpp>

namespace {

using namespace openrts::renderer;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (condition) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

// A glass `width` by `height` m, looking along `normal`.
MirrorGlass glass_at(const glm::vec3& centre, const glm::vec3& normal, const float width = 0.2f, const float height = 0.3f, const std::uint64_t id = 1) {
    MirrorGlass glass{.id = id, .centre = centre, .normal = glm::normalize(normal), .area = width * height};
    glass.plane = glass.normal;
    const auto up = glm::normalize(glm::vec3{0.0f, 1.0f, 0.0f} - glass.normal * glass.normal.y);
    const auto right = glm::cross(up, glass.normal);
    const auto corner = [&](const float x, const float y) { return centre + right * (x * 0.5f * width) + up * (y * 0.5f * height); };
    glass.points = {corner(-1, -1), corner(-1, 1), corner(1, 1), corner(-1, -1), corner(1, 1), corner(1, -1)};
    return glass;
}

glm::vec3 through(const MirrorView& view, const glm::vec3& point, float* depth = nullptr) {
    const auto clip = view.projection * view.view * glm::vec4{point, 1.0f};
    if (depth) *depth = clip.z / clip.w;
    return {0.5f + 0.5f * clip.x / clip.w, 0.5f - 0.5f * clip.y / clip.w, clip.w};
}

// A thing behind the eye is seen in the glass where the ray from the eye to
// its image (it, mirrored) meets the plane: there the picture has to have it.
void where_a_mirror_shows_it(const MirrorGlass& glass, const glm::vec3& eye, const std::string& what) {
    const auto view = mirror_view(glass, eye, 2000.0f);
    check(view.has_value(), what + ": seen");
    if (!view) return;
    const auto n = glass.plane;
    check(glm::length(view->eye - (eye - 2.0f * glm::dot(eye - glass.centre, n) * n)) < 1e-4f, what + ": the eye mirrored");
    check(std::fabs(glm::determinant(glm::mat3{view->view}) + 1.0f) < 1e-4f, what + ": mirrored in x as the scene's view is (the triangles' turn)");
    float worst = 0.0f;
    for (const float x : {-6.0f, -1.7f, 0.0f, 4.0f}) {
        for (const float y : {0.0f, 2.0f, 5.0f}) {
            for (const float along : {3.0f, 20.0f, 300.0f}) {
                const glm::vec3 thing = glass.centre + n * along + glm::vec3{x * along * 0.05f, (y - 3.0f) * along * 0.02f, 0.0f};
                const auto image = thing - 2.0f * glm::dot(thing - glass.centre, n) * n;
                const auto way = image - eye;
                const auto met = eye + way * (glm::dot(glass.centre - eye, n) / glm::dot(way, n));
                const auto on_glass = mirror_uv(view->window, eye, met);
                const auto in_picture = through(*view, thing);
                worst = (std::max)(worst, glm::length(on_glass - glm::vec2{in_picture}));
                check(in_picture.z > 0.0f, what + ": it is ahead of the mirrored eye");
            }
        }
    }
    check(worst < 2e-3f, what + ": each thing where a mirror shows it, off by " + std::to_string(worst));
    // The glass whole in its image.
    glm::vec2 low{1e9f}, high{-1e9f};
    for (const auto& p : glass.points) {
        const auto uv = mirror_uv(view->window, eye, p);
        low = glm::min(low, uv);
        high = glm::max(high, uv);
    }
    check(low.x >= 0.0f && low.y >= 0.0f && high.x <= 1.0f && high.y <= 1.0f, what + ": the glass is within the image");
    check(low.x < 0.06f && low.y < 0.06f && high.x > 0.94f && high.y > 0.94f, what + ": and takes nearly all of it");
    // The mirror is the near plane: what is behind it is not drawn.
    float at = 0.0f;
    (void)through(*view, glass.centre, &at);
    check(std::fabs(at - 1.0f) < 1e-3f, what + ": the mirror's plane is the nearest depth");
    (void)through(*view, glass.centre - n * (0.1f * glm::dot(eye - glass.centre, n)), &at);
    check(at > 1.0f, what + ": what is behind the mirror is cut off");
    (void)through(*view, glass.centre + n * 1900.0f, &at);
    check(at > 0.0f && at < 0.01f, what + ": far away is near 0");
}

void views() {
    // The left mirror of a car looking along +z, its driver to the right of it.
    const glm::vec3 left{-1.6f, 3.0f, 7.0f}, right{1.6f, 3.0f, 7.0f}, seat{0.9f, 2.9f, 5.4f};
    where_a_mirror_shows_it(glass_at(right, {0.0f, 0.0f, -1.0f}), seat, "straight");
    where_a_mirror_shows_it(glass_at(right, {-0.423f, 0.0f, -0.906f}), seat, "turned to the seat");
    where_a_mirror_shows_it(glass_at(left, {0.3f, 0.12f, -0.9f}), {-0.8f, 3.4f, 4.0f}, "turned and tipped");
    // A glass the driver turned: its own way is another than it reflects by.
    auto aimed = glass_at(right, {0.0f, 0.0f, -1.0f});
    aimed.plane = glm::normalize(glm::vec3{-0.35f, 0.0f, -0.93f});
    const auto view = mirror_view(aimed, seat, 2000.0f);
    check(view.has_value(), "a turned one is seen");
    if (view)
        for (const auto& p : aimed.points) {
            const auto uv = mirror_uv(view->window, seat, p);
            check(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f, "a turned one: its glass within the image");
        }

    // Left and right, plainly: from the seat, a post to the car's right side
    // behind stands to the right of the car's own wall in the right mirror.
    const auto glass = glass_at(right, aimed_mirror(right, {0.0f, 0.0f, -1.0f}, seat, {0.0f, 0.0f, -1.0f}), 0.4f, 0.4f);
    const auto seen = mirror_view(glass, seat, 2000.0f);
    if (seen) {
        const auto wall = through(*seen, {1.5f, 2.9f, -8.0f}), post = through(*seen, {4.0f, 2.9f, -8.0f});
        // Where on the glass the image has it, across the car.
        const auto across = [&](const glm::vec3& at) {
            const auto& window = seen->window;
            return window.centre.x + window.right.x * (window.low.x + at.x * (window.high.x - window.low.x));
        };
        check(across(post) > across(wall), "in the right mirror the car's side is at the left, the lineside at the right");
        check(std::fabs(wall.x - 0.5f) < 0.5f, "the car's own side is in it");
    } else {
        check(false, "the turned right mirror is seen");
    }

    check(!mirror_view(glass_at(right, {0.0f, 0.0f, 1.0f}), seat, 2000.0f), "not from behind");
    check(!mirror_view(glass_at(right, {0.0f, 0.0f, -1.0f}), {1.0f, 3.0f, 7.0f}, 2000.0f), "not along it");
}

void aiming() {
    const glm::vec3 right{1.6f, 3.0f, 7.0f}, seat{0.9f, 2.9f, 5.4f}, back{0.0f, 0.0f, -1.0f};
    const auto n = aimed_mirror(right, back, seat, back);
    // Along the ray from the seat, thrown back by it: along the train.
    const auto in = glm::normalize(right - seat);
    const auto out = in - 2.0f * glm::dot(in, n) * n;
    check(glm::length(out - back) < 1e-3f, "a straight glass turned: the driver looks back along the train");
    const auto far = aimed_mirror(right, back, {-1.0f, 2.9f, 6.9f}, back);
    check(std::fabs(glm::degrees(std::acos(glm::dot(far, back))) - 35.0f) < 0.5f || glm::degrees(std::acos(glm::dot(far, back))) < 35.0f, "turned no farther than its arm lets it");
    check(aimed_mirror(right, -back, seat, back) == -back, "one looking the other way is left as it is");
}

void choice() {
    const glm::vec3 eye{0.0f, 3.0f, 0.0f};
    // Looking along +z, mirrored in x as the scene's.
    const auto view = glm::scale(glm::mat4{1.0f}, {-1.0f, 1.0f, 1.0f}) * glm::lookAt(eye, eye + glm::vec3{0.0f, 0.0f, 1.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
    const auto projection = glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 2000.0f);
    const float pixels = 1440.0f / (2.0f * std::tan(glm::radians(30.0f)));
    const auto limits = side_mirror_limits(SideMirrorQuality::ordinary);
    const auto chosen = [&](const std::vector<MirrorGlass>& glasses) { return choose_mirrors(glasses, eye, projection * view, pixels, limits); };

    check(chosen({glass_at({1.0f, 3.0f, 3.0f}, {0.0f, 0.0f, -1.0f})}).size() == 1, "one ahead looking at the eye");
    check(chosen({glass_at({1.0f, 3.0f, 3.0f}, {0.0f, 0.0f, 1.0f})}).empty(), "its back: none");
    check(chosen({glass_at({1.0f, 3.0f, -3.0f}, {0.0f, 0.0f, 1.0f})}).empty(), "behind the eye: none");
    check(chosen({glass_at({30.0f, 3.0f, 3.0f}, {-1.0f, 0.0f, 0.0f})}).empty(), "past the picture's edge or too far: none");
    check(chosen({glass_at({0.0f, 3.0f, limits.distance + 1.0f}, {0.0f, 0.0f, -1.0f}, 2.0f, 2.0f)}).empty(), "past its distance: none, however large");
    check(chosen({glass_at({0.0f, 3.0f, 20.0f}, {0.0f, 0.0f, -1.0f}, 0.05f, 0.05f)}).empty(), "too small on the screen: none");
    const auto fading = chosen({glass_at({0.0f, 3.0f, limits.distance * 0.9f}, {0.0f, 0.0f, -1.0f}, 1.0f, 1.0f)});
    check(fading.size() == 1 && fading[0].share > 0.3f && fading[0].share < 0.7f, "fading into its own material before its distance");
    std::vector<MirrorGlass> many;
    for (int k = 0; k < 7; ++k) many.push_back(glass_at({0.3f * static_cast<float>(k - 3), 3.0f, 9.0f - static_cast<float>(k)}, {0.0f, 0.0f, -1.0f}, 0.2f, 0.3f, static_cast<std::uint64_t>(k + 1)));
    const auto some = chosen(many);
    check(some.size() == side_mirror_images && some.front().glass == 6, "the largest first, no more than there are images");
    check(choose_mirrors(many, eye, projection * view, pixels, side_mirror_limits(SideMirrorQuality::off)).empty(), "switched off: none");
}

void behind() {
    // A locomotive 16 m long, its right mirror by the front cab.
    const glm::vec3 low{-1.6f, 0.2f, -8.0f}, high{1.6f, 5.0f, 8.0f}, right{1.7f, 2.8f, 6.5f};
    check(!behind_body({4.0f, 1.8f, -2.0f}, right, low, high), "from its own side");
    check(behind_body({-4.0f, 1.8f, -4.0f}, right, low, high), "from the other: the body in between");
    check(!behind_body({-4.0f, 2.5f, 6.0f}, right, low, high), "from the other, through the cab's windows");
    check(!behind_body({-4.0f, 9.0f, -2.0f}, right, low, high), "over the roof");
    check(!behind_body({-2.0f, 1.8f, -40.0f}, {1.7f, 2.8f, -6.5f}, low, high), "past its end");
}

void turns() {
    std::vector<MirrorGlass> glasses;
    for (std::uint64_t id = 1; id <= 5; ++id) glasses.push_back(glass_at({0.0f, 3.0f, 3.0f}, {0.0f, 0.0f, -1.0f}, 0.2f, 0.3f, id));
    const std::vector<MirrorChoice> four{{.glass = 0}, {.glass = 1}, {.glass = 2}, {.glass = 3}};
    MirrorTurns turns;
    std::vector<int> drawn(5, 0);
    for (int frame = 0; frame < 10; ++frame) {
        const auto now = turns.next(four, glasses, 2);
        check(now.size() == 2, "two a frame");
        for (const auto& turn : now) ++drawn[four[turn.choice].glass];
        if (frame >= 1)
            for (std::uint64_t id = 1; id <= 4; ++id) check(turns.image_of(id).has_value(), "each has its image from the second frame on");
    }
    check(drawn[0] == 5 && drawn[1] == 5 && drawn[2] == 5 && drawn[3] == 5, "in turn, each every other frame");
    // One goes, another comes: into the image of the one that went.
    const auto freed = turns.image_of(2);
    const std::vector<MirrorChoice> others{{.glass = 0}, {.glass = 2}, {.glass = 3}, {.glass = 4}};
    const auto kept = turns.image_of(1);
    const auto now = turns.next(others, glasses, 2);
    check(!now.empty() && now.front().choice == 3 && turns.image_of(5) == freed && !turns.image_of(2), "a new one first, into the image let go");
    check(turns.image_of(1) == kept, "the others keep theirs");
    turns.clear();
    check(!turns.image_of(1), "cleared");
    check(turns.next(four, glasses, 8).size() == 4, "all at once where that is allowed");
}

void sizes() {
    const auto limits = side_mirror_limits(SideMirrorQuality::ordinary), fine = side_mirror_limits(SideMirrorQuality::detailed);
    check(mirror_image_side(20.0f, limits) == 64 && mirror_image_side(1e6f, limits) == limits.most_side && mirror_image_side(1e6f, fine) == fine.most_side, "an image's least and most");
    std::uint32_t before = 0;
    bool grows = true;
    for (float pixels = 10.0f; pixels < 2000.0f; pixels += 7.0f) {
        const auto side = mirror_image_side(pixels, limits);
        grows = grows && side >= before;
        before = side;
    }
    check(grows, "it grows with the mirror's size on the screen");
    check(side_mirror_limits(SideMirrorQuality::off).in_a_frame == 0 && limits.in_a_frame == 2 && fine.in_a_frame == 2, "two a frame at most, none switched off");
}

} // namespace

int main() {
    views();
    aiming();
    choice();
    behind();
    turns();
    sizes();
    if (failures == 0) std::cout << "side mirror view: all checks passed" << std::endl;
    return failures == 0 ? 0 : 1;
}
