// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "wagon_plates.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <openrts/assets/model_loader.hpp>
#include <openrts/assets/texture.hpp>
#include <openrts/core/guarded_job.hpp>
#include <openrts/core/load_budget.hpp>
#include <openrts/renderer/model_assets.hpp>

namespace openrts::viewer {

namespace {

constexpr std::uint32_t cell_width = 64, cell_height = 128, cells = 16; // pixels
constexpr std::uint32_t black_cell = 10, white_cell = 11;
// A figure in its cell: 0.6 wide by 1 high, its strokes' middle lines given
// in that box; so much of the cell's height.
constexpr float figure_height = 0.72f;
constexpr float stroke = 0.15f; // of the figure's height

using Line = std::vector<glm::vec2>; // joined by straight strokes

// Part of an oval, its angles in degrees: 0 to the right, 90 down.
void arc(Line& line, const glm::vec2 middle, const glm::vec2 radius, const float from, const float to) {
    constexpr int steps = 24;
    for (int i = 0; i <= steps; ++i) {
        const float a = glm::radians(from + (to - from) * static_cast<float>(i) / static_cast<float>(steps));
        line.push_back(middle + radius * glm::vec2{std::cos(a), std::sin(a)});
    }
}

[[nodiscard]] std::vector<Line> figure(const std::uint32_t digit) {
    Line line;
    switch (digit) {
    case 0:
        arc(line, {0.30f, 0.32f}, {0.22f, 0.24f}, 180.0f, 360.0f);
        arc(line, {0.30f, 0.68f}, {0.22f, 0.24f}, 0.0f, 180.0f);
        line.push_back(line.front());
        return {line};
    case 1: return {{{0.12f, 0.27f}, {0.34f, 0.08f}, {0.34f, 0.92f}}};
    case 2:
        arc(line, {0.30f, 0.30f}, {0.21f, 0.22f}, 185.0f, 395.0f);
        line.push_back({0.09f, 0.92f});
        line.push_back({0.52f, 0.92f});
        return {line};
    case 3: {
        arc(line, {0.29f, 0.285f}, {0.20f, 0.205f}, 200.0f, 450.0f);
        Line low;
        arc(low, {0.29f, 0.705f}, {0.23f, 0.215f}, 270.0f, 520.0f);
        return {line, low};
    }
    case 4: return {{{0.55f, 0.68f}, {0.08f, 0.68f}, {0.36f, 0.08f}}, {{0.42f, 0.42f}, {0.42f, 0.92f}}};
    case 5:
        line = {{0.49f, 0.08f}, {0.14f, 0.08f}, {0.11f, 0.46f}};
        arc(line, {0.29f, 0.645f}, {0.23f, 0.275f}, 232.0f, 515.0f);
        return {line};
    case 6:
    case 9: {
        arc(line, {0.30f, 0.66f}, {0.22f, 0.26f}, 0.0f, 360.0f);
        Line tail;
        arc(tail, {0.52f, 0.66f}, {0.44f, 0.58f}, 180.0f, 258.0f);
        std::vector<Line> lines{line, tail};
        if (digit == 9)
            for (auto& l : lines)
                for (auto& p : l) p = glm::vec2{0.60f, 1.0f} - p;
        return lines;
    }
    case 7: return {{{0.08f, 0.08f}, {0.52f, 0.08f}, {0.23f, 0.92f}}};
    default: {
        arc(line, {0.30f, 0.285f}, {0.18f, 0.205f}, 0.0f, 360.0f);
        Line low;
        arc(low, {0.30f, 0.705f}, {0.22f, 0.215f}, 0.0f, 360.0f);
        return {line, low};
    }
    }
}

[[nodiscard]] float off_line(const std::vector<Line>& lines, const glm::vec2 p) {
    float nearest = 10.0f;
    for (const auto& line : lines)
        for (std::size_t i = 1; i < line.size(); ++i) {
            const auto along = line[i] - line[i - 1];
            const float size = glm::dot(along, along);
            const float t = size > 0.0f ? std::clamp(glm::dot(p - line[i - 1], along) / size, 0.0f, 1.0f) : 0.0f;
            nearest = (std::min)(nearest, glm::distance(p, line[i - 1] + along * t));
        }
    return nearest;
}

// An image of the shape by its alpha, at its level no wider than this (a
// wagon's side takes its image's whole width, more or less: a texel of a
// centimetre or two).
constexpr std::uint32_t alpha_side = 1024;

[[nodiscard]] assets::AlphaImage image_alpha(const core::Vfs& vfs, const core::VirtualPath& shape, const std::string& name) {
    for (const auto& candidate : renderer::shape_texture_candidates(shape, name, {})) {
        if (!assets::exists(vfs, candidate)) continue;
        const auto decoded = assets::load_texture_image(vfs, candidate);
        if (!decoded.ok()) return {};
        const auto& image = *decoded.image;
        const auto* pixels = &image.pixels;
        assets::AlphaImage made{.width = image.width, .height = image.height};
        for (std::size_t level = 0; (std::max)(made.width, made.height) > alpha_side && level < image.mips.size(); ++level) {
            pixels = &image.mips[level];
            made.width = (std::max)(made.width / 2, 1u);
            made.height = (std::max)(made.height / 2, 1u);
        }
        const auto count = static_cast<std::size_t>(made.width) * made.height;
        if (pixels->size() < count * 4) return {};
        made.alpha.resize(count);
        for (std::size_t i = 0; i < count; ++i) made.alpha[i] = (*pixels)[i * 4 + 3];
        return made;
    }
    return {};
}

} // namespace

assets::WagonPlatePlaces wagon_plates_on(const core::Vfs& vfs, const core::VirtualPath& shape) {
    const auto model = assets::load_msts_shape(vfs, shape).model;
    if (!model.ok()) return {};
    std::map<std::uint32_t, assets::AlphaImage> images;
    return assets::wagon_plate_places(model, [&](const std::uint32_t image) -> const assets::AlphaImage* {
        if (image >= model.images.size()) return nullptr;
        const auto [at, fresh] = images.try_emplace(image);
        if (fresh) at->second = image_alpha(vfs, shape, model.images[image]);
        return &at->second;
    });
}

PlatePicture wagon_plate_picture() {
    PlatePicture made{.width = cell_width * cells, .height = cell_height};
    made.pixels.assign(static_cast<std::size_t>(made.width) * made.height * 4, 0);
    const float pixel = 1.0f / (static_cast<float>(cell_height) * figure_height); // in figure heights
    for (std::uint32_t c = 0; c < cells; ++c) {
        const auto lines = c < 10 ? figure(c) : std::vector<Line>{};
        for (std::uint32_t y = 0; y < cell_height; ++y)
            for (std::uint32_t x = 0; x < cell_width; ++x) {
                float white = c == white_cell ? 1.0f : 0.0f;
                if (!lines.empty()) {
                    const glm::vec2 from_middle{static_cast<float>(x) + 0.5f - 0.5f * static_cast<float>(cell_width),
                                                static_cast<float>(y) + 0.5f - 0.5f * static_cast<float>(cell_height)};
                    white = std::clamp(0.5f + (0.5f * stroke - off_line(lines, from_middle * pixel + glm::vec2{0.30f, 0.5f})) / pixel, 0.0f, 1.0f);
                }
                // Enamel's black and white, neither pure.
                const auto value = static_cast<std::uint8_t>(std::lround(14.0f + white * 226.0f));
                auto* at = &made.pixels[(static_cast<std::size_t>(y) * made.width + c * cell_width + x) * 4];
                at[0] = at[1] = at[2] = value;
                at[3] = 255;
            }
    }
    // Down to a cell one pixel wide: below that figures of two cells would mix.
    const auto* above = &made.pixels;
    for (std::uint32_t w = made.width / 2, h = made.height / 2; w >= cells; w /= 2, h /= 2) {
        std::vector<std::uint8_t> level(static_cast<std::size_t>(w) * h * 4, 255);
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x)
                for (std::uint32_t k = 0; k < 3; ++k) {
                    const auto from = [&](const std::uint32_t i, const std::uint32_t j) {
                        return static_cast<unsigned>((*above)[(static_cast<std::size_t>(y * 2 + j) * w * 2 + x * 2 + i) * 4 + k]);
                    };
                    level[(static_cast<std::size_t>(y) * w + x) * 4 + k] = static_cast<std::uint8_t>((from(0, 0) + from(1, 0) + from(0, 1) + from(1, 1) + 2) / 4);
                }
        made.mips.push_back(std::move(level));
        above = &made.mips.back();
    }
    return made;
}

void add_wagon_plate(std::vector<PlateVertex>& vertices, const std::uint32_t number, const assets::WagonPlatePlace& place, const glm::mat4& car) {
    const auto point = [](const std::array<float, 3>& p) { return glm::vec3{p[0], p[1], p[2]}; };
    const glm::vec3 middle{car * glm::vec4{point(place.at), 1.0f}};
    const glm::vec3 out{car * glm::vec4{point(place.out), 0.0f}};
    const glm::vec3 up{car * glm::vec4{0.0f, 1.0f, 0.0f, 0.0f}};
    const glm::vec3 right = glm::cross(up, -out); // as it is read from in front
    const float width = assets::wagon_plate_width * place.scale, height = assets::wagon_plate_height * place.scale;
    // `box`: left, bottom, right, top from the middle, m; `cell` with its edges left out by `inset`.
    const auto quad = [&](const glm::vec4& box, const std::uint32_t cell, const glm::vec2 inset) {
        const float u0 = (static_cast<float>(cell) + inset.x) / static_cast<float>(cells), u1 = (static_cast<float>(cell + 1) - inset.x) / static_cast<float>(cells);
        const float v0 = inset.y, v1 = 1.0f - inset.y;
        const PlateVertex bl{middle + right * box.x + up * box.y, {u0, v1}}, br{middle + right * box.z + up * box.y, {u1, v1}};
        const PlateVertex tl{middle + right * box.x + up * box.w, {u0, v0}}, tr{middle + right * box.z + up * box.w, {u1, v0}};
        for (const auto& v : {tl, tr, br, tl, br, bl}) vertices.push_back(v);
    };
    const float half = 0.5f * width, rise = 0.5f * height;
    const float edge = 0.045f * height; // the white line round it
    quad({-half, -rise, half, rise}, black_cell, {0.3f, 0.3f});
    quad({-half + edge, -rise + edge, half - edge, rise - edge}, white_cell, {0.3f, 0.3f});
    quad({-half + 2.0f * edge, -rise + 2.0f * edge, half - 2.0f * edge, rise - 2.0f * edge}, black_cell, {0.3f, 0.3f});
    // Eight figures, each cell half as wide as high.
    const float inside = 2.0f * (rise - 2.0f * edge), step = (width - 6.0f * edge) / 8.0f;
    const float figure_width = 0.5f * inside;
    std::uint32_t left = number;
    for (int i = 7; i >= 0; --i, left /= 10) {
        const float x = -4.0f * step + step * (static_cast<float>(i) + 0.5f);
        // The cell's sides are black: as much of it as its place is wide.
        const float shown = (std::min)(figure_width, step);
        quad({x - 0.5f * shown, -0.5f * inside, x + 0.5f * shown, 0.5f * inside}, left % 10, {0.5f * (1.0f - shown / figure_width), 0.0f});
    }
}

WagonPlates::~WagonPlates() {
    for (auto& [_, entry] : shapes_)
        if (entry.looking.valid()) entry.looking.wait();
}

const assets::WagonPlatePlaces* WagonPlates::places(const core::VirtualPath& shape) {
    const auto [at, fresh] = shapes_.try_emplace(shape.key());
    auto& entry = at->second;
    if (fresh) {
        entry.looking = std::async(std::launch::async, [vfs = vfs_, shape] {
            const core::LoadSlot load_slot; // the loading threads' budget
            return wagon_plates_on(*vfs, shape);
        });
    }
    if (entry.looking.valid()) {
        if (entry.looking.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
        entry.places = core::guarded_job([&] { return entry.looking.get(); }, [](const std::string&) { return assets::WagonPlatePlaces{}; });
    }
    return &entry.places;
}

} // namespace openrts::viewer
