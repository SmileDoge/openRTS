// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Where a wagon's number plate goes on its model (docs/server.md, "The cars'
// index"): a flat part of each side wall, found by the body's form, the same
// rule for every wagon.

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include <openrts/assets/model.hpp>

namespace openrts::assets {

// The plate's size at scale 1, m.
inline constexpr float wagon_plate_width = 0.74f, wagon_plate_height = 0.17f;

struct WagonPlatePlace {
    std::array<float, 3> at{};   // its middle, in the car's space at rest, just off the wall
    std::array<float, 3> out{};  // away from the wall, unit, level
    float scale = 1.0f;          // smaller where the whole plate finds no flat place
};

// How see-through an image is, row by row from its top: 255 not at all.
struct AlphaImage {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> alpha;
};
// By the image's number in Model::images, asked only for what is drawn by its
// image's alpha; null: not known, and nothing drawn with it is a wall.
using ImageAlpha = std::function<const AlphaImage*(std::uint32_t)>;

// The place on the car's right (+x) and on its left (-x); none: that side has
// no flat place, or the model none at all.
using WagonPlatePlaces = std::array<std::optional<WagonPlatePlace>, 2>;

// Seen from aside, the outermost surface of each side is looked over (the
// nearest level, at rest). The plate goes where all it covers is one flat
// upright wall that stays still with the body: not on what one sees through
// (glass, nets; many bodies are drawn by their image's alpha whole, so it is
// the image that says), not on a part that moves or is called a door (the
// latter only where there is another place), not over ribs, ladders or a step
// between two sheets; over the paint and the letters, yes. Of such
// places, the one nearest to a height easy to read from the ground, by the
// left end as one stands before that side, as far from the end as RTS writes
// its own number (0x45C54C).
[[nodiscard]] WagonPlatePlaces wagon_plate_places(const Model& model, const ImageAlpha& alpha = {});

} // namespace openrts::assets
