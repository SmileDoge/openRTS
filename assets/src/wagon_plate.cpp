// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <openrts/assets/wagon_plate.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

#include <openrts/core/virtual_path.hpp>

namespace openrts::assets {

namespace {

using Point = std::array<float, 3>;

Point operator-(const Point& a, const Point& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Point cross(const Point& a, const Point& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float length(const Point& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); }

constexpr float cell = 0.025f;             // m, the side is looked at in such squares
constexpr float longest = 60.0f;           // m, no car is longer
constexpr float least_height = 0.7f;       // of the plate's middle over the rails, m
constexpr float most_height = 3.2f;
constexpr float best_height = 1.75f;       // a standing person's eyes
constexpr float from_end = 2.7f;           // m, as RTS's own number
constexpr float upright = 0.985f;          // a wall leans at most 10 degrees
constexpr float flat = 0.012f;             // m: what it covers lies within so much
constexpr float one_surface = 0.0015f;     // m: two faces of one place
constexpr float spare = 0.03f;             // m of wall about the plate
constexpr float off_wall = 0.008f;         // m
constexpr int clear = 26, solid = 230;     // an image's alpha: nothing there below, a wall from
constexpr std::array<float, 3> scales{1.0f, 0.8f, 0.6f};

enum class Seen : std::uint8_t { nothing, wall, other };

struct Square {
    float out = -std::numeric_limits<float>::infinity(); // how far from the car's middle
    Seen seen = Seen::nothing;
};

[[nodiscard]] bool by_alpha(const Model& model, const std::uint32_t material) {
    if (material >= model.materials.size()) return false;
    const auto& m = model.materials[material];
    const auto shader = core::fold_case(m.shader);
    return m.alpha_test != 0 || shader.starts_with("blenda") || shader.starts_with("adda");
}

// Whether the keys move the node: many exporters write the same one over and
// over for every node, and some coaches' whole bodies sway by a few
// millimetres so.
template <class Key>
[[nodiscard]] bool keys_move(const std::vector<Key>& keys) {
    constexpr float sway = 0.01f; // m; of a quaternion's share, a degree
    for (const auto& key : keys)
        for (std::size_t k = 0; k < std::size(key.value); ++k)
            if (std::fabs(key.value[k] - keys.front().value[k]) > sway) return true;
    return false;
}

// The nodes that move, and all that hangs on them: an animation's, the
// wheels', the bogies'; `doors`: and those called doors.
[[nodiscard]] std::vector<char> moving_nodes(const Model& model, const bool doors) {
    std::vector<char> moves(model.nodes.size(), 0);
    for (const auto& animation : model.animations)
        for (const auto& node : animation.nodes)
            if (node.matrix_index >= 0 && static_cast<std::size_t>(node.matrix_index) < moves.size() && (keys_move(node.positions) || keys_move(node.rotations)))
                moves[static_cast<std::size_t>(node.matrix_index)] = 1;
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        const auto name = core::fold_case(model.nodes[n].name);
        if (name.starts_with("wheels") || name.starts_with("bogie")) moves[n] = 1;
        if (doors && (name.find("door") != std::string::npos || name.find("dver") != std::string::npos)) moves[n] = 1;
    }
    for (std::size_t n = 0; n < model.nodes.size(); ++n) {
        std::size_t guard = 0;
        for (auto at = static_cast<std::int32_t>(n); at >= 0 && static_cast<std::size_t>(at) < moves.size() && guard++ <= moves.size();
             at = static_cast<std::size_t>(at) < model.parents.size() ? model.parents[static_cast<std::size_t>(at)] : -1) {
            if (!moves[static_cast<std::size_t>(at)]) continue;
            moves[n] = 1;
            break;
        }
    }
    return moves;
}

// A side as seen from aside: along the car (z) by its height (y).
struct Side {
    std::size_t across = 0, rows = 0;
    float z = 0.0f; // of the first column's edge
    std::vector<Square> squares;
    [[nodiscard]] Square& at(const std::size_t column, const std::size_t row) { return squares[row * across + column]; }
    [[nodiscard]] const Square& at(const std::size_t column, const std::size_t row) const { return squares[row * across + column]; }
};

struct Piece {
    std::array<Point, 3> at{};
    std::array<std::array<float, 2>, 3> uv{};
    const AlphaImage* alpha = nullptr; // drawn by it; none: solid
    Seen seen = Seen::other;
    float way{}; // along x
};

[[nodiscard]] int alpha_at(const AlphaImage& image, const float u, const float v) {
    const auto texel = [](const float t, const std::uint32_t size) {
        const float f = t - std::floor(t);
        return (std::min)(static_cast<std::uint32_t>(f * static_cast<float>(size)), size - 1);
    };
    return image.alpha[static_cast<std::size_t>(texel(v, image.height)) * image.width + texel(u, image.width)];
}

// One triangle onto the side that looks along x by `way`.
void look_at(Side& side, const Piece& piece, const float way) {
    const auto& [a, b, c] = piece.at;
    const float area = (b[2] - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (b[1] - a[1]);
    if (!(std::fabs(area) > 1e-9f)) return;
    const auto column = [&](const float z) { return std::clamp((z - side.z) / cell, 0.0f, static_cast<float>(side.across)); };
    const auto row = [&](const float y) { return std::clamp(y / cell, 0.0f, static_cast<float>(side.rows)); };
    const auto first_column = static_cast<std::size_t>(column((std::min)({a[2], b[2], c[2]})));
    const auto last_column = static_cast<std::size_t>(std::ceil(column((std::max)({a[2], b[2], c[2]}))));
    const auto first_row = static_cast<std::size_t>(row((std::min)({a[1], b[1], c[1]})));
    const auto last_row = static_cast<std::size_t>(std::ceil(row((std::max)({a[1], b[1], c[1]}))));
    for (std::size_t r = first_row; r < last_row; ++r) {
        const float y = (static_cast<float>(r) + 0.5f) * cell;
        for (std::size_t k = first_column; k < last_column; ++k) {
            const float z = side.z + (static_cast<float>(k) + 0.5f) * cell;
            const float v = ((z - a[2]) * (c[1] - a[1]) - (c[2] - a[2]) * (y - a[1])) / area;
            const float w = ((b[2] - a[2]) * (y - a[1]) - (z - a[2]) * (b[1] - a[1])) / area;
            if (v < 0.0f || w < 0.0f || v + w > 1.0f) continue;
            const float out = way * (a[0] + v * (b[0] - a[0]) + w * (c[0] - a[0]));
            auto& square = side.at(k, r);
            if (out <= square.out - one_surface) continue;
            auto seen = piece.seen;
            if (piece.alpha) {
                const auto& [ta, tb, tc] = piece.uv;
                const int alpha = alpha_at(*piece.alpha, ta[0] + v * (tb[0] - ta[0]) + w * (tc[0] - ta[0]), ta[1] + v * (tb[1] - ta[1]) + w * (tc[1] - ta[1]));
                if (alpha < clear) continue;
                if (alpha < solid) seen = Seen::other;
            }
            if (out > square.out + one_surface) square = {out, seen};
            else if (seen == Seen::other) square.seen = Seen::other;
        }
    }
}

[[nodiscard]] std::optional<WagonPlatePlace> place_on(const Side& side, const float way, const float low_z, const float high_z) {
    // How many squares before each are no wall: a place without any is found
    // in one step.
    const std::size_t stride = side.across + 1;
    std::vector<std::uint32_t> others(stride * (side.rows + 1), 0);
    for (std::size_t r = 0; r < side.rows; ++r)
        for (std::size_t k = 0; k < side.across; ++k)
            others[(r + 1) * stride + k + 1] = others[r * stride + k + 1] + others[(r + 1) * stride + k] - others[r * stride + k] +
                                               (side.at(k, r).seen == Seen::wall ? 0u : 1u);
    // The left end as it is read: from the car's right its back, from its left its front.
    const float along = (std::min)(from_end, 0.3f * (high_z - low_z));
    const float best_z = way > 0.0f ? low_z + along : high_z - along;
    struct Found {
        float worse = std::numeric_limits<float>::infinity();
        std::size_t column{}, row{}, width{}, height{};
        float scale{}, out{};
    } found;
    for (const float scale : scales) {
        const auto width = static_cast<std::size_t>(std::ceil((wagon_plate_width * scale + 2.0f * spare) / cell));
        const auto height = static_cast<std::size_t>(std::ceil((wagon_plate_height * scale + 2.0f * spare) / cell));
        if (width > side.across || height > side.rows) continue;
        for (std::size_t r = 0; r + height <= side.rows; ++r) {
            const float y = (static_cast<float>(r) + 0.5f * static_cast<float>(height)) * cell;
            if (y < least_height || y > most_height) continue;
            const float worse_up = std::fabs(y - best_height) + 1.5f * (1.0f - scale);
            if (worse_up >= found.worse) continue;
            for (std::size_t k = 0; k + width <= side.across; ++k) {
                const float z = side.z + (static_cast<float>(k) + 0.5f * static_cast<float>(width)) * cell;
                const float worse = worse_up + 0.25f * std::fabs(z - best_z);
                if (worse >= found.worse) continue;
                if (others[(r + height) * stride + k + width] + others[r * stride + k] != others[r * stride + k + width] + others[(r + height) * stride + k])
                    continue;
                float low = std::numeric_limits<float>::infinity(), high = -low;
                for (std::size_t i = 0; i < height && high - low <= flat; ++i)
                    for (std::size_t j = 0; j < width; ++j) {
                        const float out = side.at(k + j, r + i).out;
                        low = (std::min)(low, out);
                        high = (std::max)(high, out);
                    }
                if (high - low > flat) continue;
                found = {.worse = worse, .column = k, .row = r, .width = width, .height = height, .scale = scale, .out = high};
            }
        }
    }
    if (!(found.worse < std::numeric_limits<float>::infinity())) return std::nullopt;
    WagonPlatePlace place;
    place.at = {way * (found.out + off_wall), (static_cast<float>(found.row) + 0.5f * static_cast<float>(found.height)) * cell,
                side.z + (static_cast<float>(found.column) + 0.5f * static_cast<float>(found.width)) * cell};
    place.out = {way, 0.0f, 0.0f};
    place.scale = found.scale;
    return place;
}

[[nodiscard]] WagonPlatePlaces look_for(const Model& model, const ImageAlpha& alpha, const bool doors_too) {
    WagonPlatePlaces places;
    const auto moves = moving_nodes(model, !doors_too);
    std::vector<Piece> pieces;
    float low_z = std::numeric_limits<float>::infinity(), high_z = -low_z;
    for (const auto& draw : model.draws) {
        if (draw.level != 0 || held_by_bones(model, draw)) continue;
        const bool moving = draw.node >= 0 && static_cast<std::size_t>(draw.node) < moves.size() && moves[static_cast<std::size_t>(draw.node)];
        // What is drawn by its image's alpha: the image, where a wall may be.
        const bool through = by_alpha(model, draw.material);
        const AlphaImage* image = nullptr;
        if (through && !moving && alpha)
            if (const auto* slot = model.materials[draw.material].drawn_texture()) image = alpha(slot->image);
        if (image && (image->width == 0 || image->height == 0 || image->alpha.size() < std::size_t{image->width} * image->height)) image = nullptr;
        const bool other = moving || (through && !image);
        std::vector<std::size_t> chain;
        for (auto at = draw.node; at >= 0 && static_cast<std::size_t>(at) < model.nodes.size() && chain.size() <= model.nodes.size();
             at = static_cast<std::size_t>(at) < model.parents.size() ? model.parents[static_cast<std::size_t>(at)] : -1)
            chain.push_back(static_cast<std::size_t>(at));
        for (std::uint32_t k = 0; k + 2 < draw.index_count && std::size_t{draw.first_index} + k + 2 < model.indices.size(); k += 3) {
            Piece piece;
            bool known = true;
            for (std::size_t c = 0; c < 3 && known; ++c) {
                const auto index = model.indices[draw.first_index + k + c];
                known = index < model.vertices.size();
                if (!known) break;
                const auto& from = model.vertices[index].position;
                Point p{from[0], from[1], from[2]};
                for (const auto m : chain) {
                    const auto& v = model.nodes[m].values;
                    p = {p[0] * v[0] + p[1] * v[3] + p[2] * v[6] + v[9], p[0] * v[1] + p[1] * v[4] + p[2] * v[7] + v[10],
                         p[0] * v[2] + p[1] * v[5] + p[2] * v[8] + v[11]};
                }
                known = std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
                piece.at[c] = p;
                piece.uv[c] = {model.vertices[index].uv[0], model.vertices[index].uv[1]};
            }
            if (!known) continue;
            // A front face is wound clockwise in a left-handed space: its
            // edges' product points the way it looks.
            const auto product = cross(piece.at[1] - piece.at[0], piece.at[2] - piece.at[0]);
            const float size = length(product);
            if (!(size > 1e-7f) || !std::isfinite(size)) continue;
            piece.way = product[0] / size;
            if (piece.way == 0.0f) continue; // seen from neither side
            piece.alpha = image;
            piece.seen = !other && std::fabs(piece.way) >= upright ? Seen::wall : Seen::other;
            if (!moving)
                for (const auto& p : piece.at) {
                    low_z = (std::min)(low_z, p[2]);
                    high_z = (std::max)(high_z, p[2]);
                }
            pieces.push_back(piece);
        }
    }
    if (!(high_z > low_z) || high_z - low_z > longest) return places;
    for (std::size_t s = 0; s < places.size(); ++s) {
        const float way = s == 0 ? 1.0f : -1.0f;
        Side side;
        side.z = low_z;
        side.across = static_cast<std::size_t>(std::ceil((high_z - low_z) / cell));
        side.rows = static_cast<std::size_t>(std::ceil((most_height + 0.5f) / cell));
        side.squares.assign(side.across * side.rows, {});
        for (const auto& piece : pieces)
            if (piece.way * way > 0.0f) look_at(side, piece, way);
        places[s] = place_on(side, way, low_z, high_z);
    }
    return places;
}

} // namespace

WagonPlatePlaces wagon_plate_places(const Model& model, const ImageAlpha& alpha) {
    auto places = look_for(model, alpha, false);
    // A body all of whose sides is called a door (a dump car's) has no other wall.
    if (!places[0] || !places[1]) {
        const auto doors = look_for(model, alpha, true);
        for (std::size_t s = 0; s < places.size(); ++s)
            if (!places[s]) places[s] = doors[s];
    }
    return places;
}

} // namespace openrts::assets
