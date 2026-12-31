// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A cab screen's text as a vacuum fluorescent display's (viewer/src/
// screen_glow, the САВПЭ's: docs/savpe.md, "Its colour"): the font's dots in
// the phosphor's colour, a halo for each glyph, both on the text's quads of
// the one display asked for, everything else as the cab has it. On a 5 x 7
// dot font drawn here.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

#include <openrts/core/vfs.hpp>
#include <openrts/dllhost/protocol.hpp>
#include <openrts/formats/ace_writer.hpp>
#include <openrts/formats/cab_description.hpp>

#include "../viewer/src/cab_screens.hpp"

namespace {

namespace fs = std::filesystem;
using namespace openrts;
using viewer::GlyphGrid;
using viewer::GlyphImage;
using viewer::ScreenBatch;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

[[nodiscard]] bool near_to(const float a, const float b, const float within = 1e-4f) { return std::abs(a - b) <= within; }

// Dots of 3 x 3 px, 4 px apart, a glyph's cell 20 x 28 px, the cells 24 px
// apart in one row.
constexpr int dot = 3, pitch = 4, cell_w = 20, cell_h = 28, step = 24, image_w = 128, image_h = 32;
const std::u32string alphabet = U"ТН."; // the point: one dot
const char* const patterns[] = {
    "XXXXX..X....X....X....X....X....X..",
    "X...XX...XX...XXXXXXX...XX...XX...X",
    "................................X..",
};

GlyphImage dot_font() {
    GlyphImage image{.width = image_w, .height = image_h};
    image.coverage.assign(std::size_t{image.width} * image.height, 0);
    for (int g = 0; g < 3; ++g) {
        const std::string pattern = patterns[g];
        for (std::size_t i = 0; i < pattern.size(); ++i) {
            if (pattern[i] != 'X') continue;
            const int col = static_cast<int>(i % 5), row = static_cast<int>(i / 5);
            for (int y = 0; y < dot; ++y)
                for (int x = 0; x < dot; ++x)
                    image.coverage[static_cast<std::size_t>((row * pitch + y) * image_w + g * step + col * pitch + x)] = 255;
        }
    }
    return image;
}

GlyphGrid dot_grid() {
    return {.alphabet = alphabet,
            .per_row = 5,
            .width = static_cast<float>(cell_w) / image_w,
            .height = static_cast<float>(cell_h) / image_h,
            .step_u = static_cast<float>(step) / image_w,
            .step_v = 1.0f};
}

// The halo's strength 0..1 at a place of glyph k's box (0..1 across and down it, past it too).
float halo_at(const viewer::GlowFont& font, const std::uint32_t k, const float x, const float y) {
    const auto uv = font.halo_uv(k);
    const float u = uv[0] + (x + font.reach_x) / (1.0f + 2.0f * font.reach_x) * (uv[2] - uv[0]);
    const float v = uv[1] + (y + font.reach_y) / (1.0f + 2.0f * font.reach_y) * (uv[3] - uv[1]);
    return viewer::screen_texel(font.halo->rgba.data(), font.halo->width, font.halo->height, u, v)[3];
}

void test_font() {
    const auto image = dot_font();
    const auto grid = dot_grid();
    const auto font = viewer::glow_font(grid, image, "a/font.ace");
    check(font.has_value(), "a glowing font made");
    if (!font) return;

    // The dots: the font's own picture in the phosphor's colour.
    bool same = font->dots->width == image.width && font->dots->height == image.height;
    for (std::size_t i = 0; same && i < image.coverage.size(); ++i) {
        const auto* p = &font->dots->rgba[i * 4];
        same = p[0] == viewer::glow_dot_colour[0] && p[1] == viewer::glow_dot_colour[1] && p[2] == viewer::glow_dot_colour[2] &&
               p[3] == image.coverage[i];
    }
    check(same && !font->dots->halo, "the dots: the font's coverage, one colour (the clear texels too)");
    check(viewer::glow_dot_colour[2] > viewer::glow_dot_colour[0] && viewer::glow_dot_colour[1] > viewer::glow_dot_colour[0],
          "the colour: blue-green, not the fonts' green");

    // The halo: strongest on the dots, less and less away from them, none at its cell's edge.
    const auto& halo = *font->halo;
    check(halo.halo && halo.width == font->across * font->cell_width && halo.height >= font->cell_height && font->reach_x > 0.5f && font->reach_y > 0.5f,
          "the halo: a cell for each glyph, past its box");
    const float middle = 2.5f * pitch / cell_w - 0.5f / cell_w; // Т's stem, across
    const float on = halo_at(*font, 0, middle, 0.05f), beside = halo_at(*font, 0, middle, -0.15f), further = halo_at(*font, 0, middle, -0.45f);
    std::cout << "  Т's halo: on its bar " << on << ", over it " << beside << ", further " << further << '\n';
    check(on > 0.35f && on > 2.0f * beside && beside > 5.0f * further && beside > 0.1f && further > 0.0f, "the light falls off from the dots");
    const float point = halo_at(*font, 2, middle, 0.9f), away = halo_at(*font, 2, middle, 0.1f);
    std::cout << "  the point's: on it " << point << ", far from it " << away << '\n';
    check(point > 0.08f && away < 0.02f && on > point, "one dot: light about it alone, weaker than a stroke's");
    bool edges = true, coloured = true;
    for (std::uint32_t k = 0; k < 3; ++k) {
        const std::uint32_t x0 = k % font->across * font->cell_width, y0 = k / font->across * font->cell_height;
        const auto alpha = [&](const std::uint32_t x, const std::uint32_t y) { return halo.rgba[(std::size_t{y0 + y} * halo.width + x0 + x) * 4 + 3]; };
        for (std::uint32_t x = 0; x < font->cell_width; ++x) edges = edges && alpha(x, 0) == 0 && alpha(x, font->cell_height - 1) == 0;
        for (std::uint32_t y = 0; y < font->cell_height; ++y) edges = edges && alpha(0, y) == 0 && alpha(font->cell_width - 1, y) == 0;
    }
    for (std::size_t i = 0; i < halo.rgba.size(); i += 4)
        coloured = coloured && halo.rgba[i] == viewer::glow_halo_colour[0] && halo.rgba[i + 1] == viewer::glow_halo_colour[1] &&
                   halo.rgba[i + 2] == viewer::glow_halo_colour[2];
    check(edges, "nothing at the cells' edges: no step, none of a neighbour's");
    check(coloured, "the halo: one colour");

    // The frame in linear light: the halo's alpha to the 2.2, the dots' as they are.
    check(viewer::screen_image_pixels(halo, false) == halo.rgba && viewer::screen_image_pixels(*font->dots, true) == font->dots->rgba,
          "a frame in the display's encoding, and the dots in any: as made");
    const auto linear = viewer::screen_image_pixels(halo, true);
    bool powered = linear.size() == halo.rgba.size();
    for (std::size_t i = 3; powered && i < linear.size(); i += 4)
        powered = std::abs(static_cast<float>(linear[i]) / 255.0f - std::pow(static_cast<float>(halo.rgba[i]) / 255.0f, 2.2f)) < 0.003f &&
                  linear[i - 1] == halo.rgba[i - 1];
    check(powered, "a frame in linear light: the halo's alpha to the 2.2");

    // Names: one for the same font cut the same way.
    auto other = grid;
    other.step_u *= 2.0f;
    check(viewer::glow_name(grid, "a/font.ace") == halo.name && viewer::glow_name(other, "a/font.ace") != halo.name &&
              viewer::glow_name(grid, "b/font.ace") != halo.name && font->dots->name != halo.name,
          "the images' names");
    // Nothing to make it of.
    auto none = grid;
    none.alphabet = {};
    auto no_row = grid;
    no_row.per_row = 0;
    check(!viewer::glow_font(none, image, "x") && !viewer::glow_font(no_row, image, "x") && !viewer::glow_font(grid, GlyphImage{}, "x"),
          "no alphabet, no row or no image: none");
}

// Display `id`: a face over the whole screen, a text, a label left empty, a
// text under the first, a lamp's picture over all, a text after it.
formats::CabDisplay display(const std::uint32_t id, const std::string& font) {
    formats::CabDisplay d;
    d.id = id;
    d.type = formats::CabDisplayType::screen;
    d.initial_state = 1;
    d.screen.present = true;
    d.screen.top_left = {0.0f, 1.0f, 0.0f};
    d.screen.top_right = {1.0f, 1.0f, 0.0f};
    d.screen.bottom_right = {1.0f, 0.0f, 0.0f};
    formats::ScreenObject face;
    face.type = formats::ScreenObjectType::frame;
    face.textures = {"face.ace"};
    face.shader = 1;
    face.area = {0.0f, 0.0f, 1.0f, 1.0f};
    face.uv = {0.0f, 0.0f, 1.0f, 1.0f};
    formats::ScreenObject text;
    text.type = formats::ScreenObjectType::label;
    text.textures = {font};
    text.shader = 4;
    text.flags = formats::screen_has_colour;
    text.colour = 0x80FF0000u; // half as strong, red
    text.uv = {0.0f, 0.0f, 1.0f, 1.0f};
    text.alphabet = alphabet;
    text.chars_per_row = 5;
    text.max_length = 16;
    text.char_width = {0.1f, static_cast<float>(cell_w) / image_w};
    text.char_height = {0.2f, static_cast<float>(cell_h) / image_h};
    text.char_spacing = {0.02f, static_cast<float>(step - cell_w) / image_w};
    text.line_spacing = {0.0f, static_cast<float>(image_h - cell_h) / image_h};
    text.area = {0.3f, 0.3f, 0.9f, 0.5f};
    auto empty = text;
    auto below = text;
    below.area = {0.0f, 0.55f, 0.9f, 0.75f}; // from the screen's left edge
    auto lamp = face;
    lamp.textures = {"lamp.ace"};
    lamp.shader = 4;
    d.screen.objects = {face, text, empty, below, lamp, text};
    return d;
}

dllhost::ScreenOutput shown(const formats::CabDisplay& d) {
    dllhost::ScreenOutput out;
    out.display = d.id;
    out.objects.resize(d.screen.objects.size());
    for (std::size_t k = 0; k < out.objects.size(); ++k) std::copy_n(d.screen.objects[k].area.begin(), 4, out.objects[k].area);
    out.texts = {u"", u"ТН", u"", u"Н.", u"", u"Т"};
    return out;
}

[[nodiscard]] bool same_vertices(const ScreenBatch& a, const ScreenBatch& b, const bool colours) {
    if (a.vertices.size() != b.vertices.size()) return false;
    for (std::size_t i = 0; i < a.vertices.size(); ++i) {
        const auto &p = a.vertices[i], &q = b.vertices[i];
        if (p.position != q.position || p.uv != q.uv || p.local != q.local || (colours && p.colour != q.colour)) return false;
    }
    return true;
}
[[nodiscard]] bool same_batches(const std::vector<ScreenBatch>& a, const std::vector<ScreenBatch>& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (!(a[i].texture == b[i].texture) || a[i].blend != b[i].blend || a[i].screen != b[i].screen || a[i].image != b[i].image ||
            !same_vertices(a[i], b[i], true))
            return false;
    return true;
}
[[nodiscard]] std::vector<ScreenBatch> of_screen(const std::vector<ScreenBatch>& batches, const std::uint32_t screen) {
    std::vector<ScreenBatch> out;
    for (const auto& b : batches)
        if (b.screen == screen) out.push_back(b);
    return out;
}

void test_screens() {
    const auto folder = fs::temp_directory_path() / "openrts_screen_glow_test";
    std::error_code error;
    fs::remove_all(folder, error);
    fs::create_directories(folder / "CAB");
    {
        const auto image = dot_font();
        std::vector<std::uint8_t> rgba;
        for (const auto c : image.coverage) rgba.insert(rgba.end(), {std::uint8_t{54}, std::uint8_t{172}, std::uint8_t{39}, c}); // the САВПЭ font's green
        const auto ace = formats::encode_ace(image.width, image.height, rgba, {.format = formats::AceFormat::rgba, .mipmaps = false, .zlib = false});
        check(ace.ok(), "the font written");
        std::ofstream(folder / "CAB" / "font.ace", std::ios::binary) << ace.bytes;
    }
    {
        core::Vfs vfs;
        vfs.mount_directory(folder);
        vfs.build_index();
        const auto shape = core::VirtualPath::parse("CAB/cab.s");
        check(shape.has_value(), "the cab's path");
        if (!shape) return;

        // 499 the one that glows, 500 the same beside it, 501 showing 499's,
        // 502 with a font that is not there.
        formats::CabDescription cab;
        cab.displays = {display(499, "font.ace"), display(500, "font.ace"), display(501, "font.ace"), display(502, "none.ace")};
        cab.displays[2].screen.reference_screen = 499;
        cab.displays[2].screen.objects.clear();
        dllhost::CarOutput out;
        out.displays.resize(503);
        for (auto& d : out.displays) d.state = 1;
        for (const std::size_t k : {std::size_t{0}, std::size_t{1}, std::size_t{3}}) out.screens.push_back(shown(cab.displays[k]));

        viewer::CabScreens screens(cab, *shape, &vfs);
        const auto build = [&](const std::optional<std::uint32_t> glow) {
            screens.set_glow(glow);
            std::vector<ScreenBatch> batches;
            std::vector<viewer::ScreenPlane> planes;
            screens.build(&out, 0.0f, batches, nullptr, &planes);
            check(planes.size() == 4, "four screens drawn");
            return batches;
        };
        const auto plain = build(std::nullopt);
        check(std::none_of(plain.begin(), plain.end(), [](const auto& b) { return b.image != nullptr; }), "none asked for: the cab's textures alone");
        const auto lit = build(499);
        const auto before = of_screen(plain, 0), now = of_screen(lit, 0);
        // As the cab has it: the face, the texts, the lamp, the text after it.
        check(before.size() == 4 && before[1].vertices.size() == 4 * 6 && before[3].vertices.size() == 6, "without: the face, four glyphs, the lamp, a glyph");
        // Glowing: the face, the light of both texts, their dots, the lamp, light, dots.
        check(now.size() == 6, "with it: the texts' light and dots, " + std::to_string(now.size()) + " batches");
        if (before.size() == 4 && now.size() == 6) {
            check(!now[0].image && !now[3].image && same_batches({before[0], before[2]}, {now[0], now[3]}), "the face and the lamp as they were");
            check(now[1].image && now[1].image->halo && now[2].image && !now[2].image->halo && now[4].image == now[1].image && now[5].image == now[2].image,
                  "the light first, the dots over it, before what comes after; one font for all the labels");
            check(same_vertices(before[1], now[2], false) && same_vertices(before[3], now[5], false), "the dots where the text was, letter for letter");
            const auto white = [](const ScreenBatch& b) {
                return std::all_of(b.vertices.begin(), b.vertices.end(), [](const auto& v) { return v.colour == 0x80FFFFFFu; });
            };
            check(before[1].vertices[0].colour == 0x800000FFu && white(now[1]) && white(now[2]) && now[1].blend && now[2].blend,
                  "the label's colour: only how strong");
            check(now[1].vertices.size() == before[1].vertices.size(), "a halo for each glyph");
            // The first glyph's halo: past its box on every side.
            const auto font = viewer::glow_font(dot_grid(), dot_font(), "x");
            const auto &box = now[2].vertices, &light = now[1].vertices;
            if (font && light.size() == 24 && box.size() == 24) {
                check(near_to(light[0].local.x, box[0].local.x - 0.1f * font->reach_x) && near_to(light[0].local.y, box[0].local.y - 0.2f * font->reach_y) &&
                          near_to(light[2].local.x, box[2].local.x + 0.1f * font->reach_x) && near_to(light[2].local.y, box[2].local.y + 0.2f * font->reach_y),
                      "a halo reaches past its character");
                // The third (Н at the screen's left edge): cut there, its picture not squeezed.
                const auto uv = font->halo_uv(1);
                const float edge = uv[0] + font->reach_x / (1.0f + 2.0f * font->reach_x) * (uv[2] - uv[0]);
                check(near_to(light[12].local.x, 0.0f) && near_to(light[12].uv.x, edge) && near_to(light[14].uv.x, uv[2]), "a halo cut at the screen's edge");
                check(std::all_of(light.begin(), light.end(),
                                  [](const auto& v) { return v.local.x >= 0.0f && v.local.x <= 1.0f && v.local.y >= 0.0f && v.local.y <= 1.0f; }),
                      "no light off the screen");
            }
        }
        check(same_batches(of_screen(plain, 1), of_screen(lit, 1)), "another display: as it was");
        const auto reference = of_screen(lit, 2);
        check(reference.size() == 6 && reference[1].image && reference[2].image, "a screen showing that display's objects: as that display");
        check(same_batches(of_screen(plain, 3), of_screen(lit, 3)), "a third display: as it was");
        check(same_batches(plain, build(std::nullopt)), "turned off again: as the cab has it");
        check(same_batches(plain, build(502)), "its font cannot be read: as the cab has it");

        // A screen turned about by its texts' parent (ParentSub, area 1 1 0 0), as
        // the ЭД4М's cab has the САВПЭ's: the light where the letters are.
        auto turned = display(499, "font.ace");
        auto parent = turned.screen.objects[0];
        parent.area = {1.0f, 1.0f, 0.0f, 0.0f};
        for (const std::size_t k : {std::size_t{1}, std::size_t{3}, std::size_t{5}}) turned.screen.objects[k].parent = 6;
        turned.screen.objects.push_back(parent);
        cab.displays = {turned};
        out.screens = {shown(turned)};
        viewer::CabScreens about(cab, *shape, &vfs);
        about.set_glow(499);
        std::vector<ScreenBatch> batches;
        about.build(&out, 0.0f, batches, nullptr, nullptr);
        const auto light = std::find_if(batches.begin(), batches.end(), [](const auto& b) { return b.image && b.image->halo; });
        const auto dots = std::find_if(batches.begin(), batches.end(), [](const auto& b) { return b.image && !b.image->halo; });
        check(light != batches.end() && dots != batches.end() && light->vertices.size() == 24 && dots->vertices.size() == 24,
              "a screen turned about: a halo for each glyph");
        if (light != batches.end() && dots != batches.end() && light->vertices.size() == 24 && dots->vertices.size() == 24) {
            const auto font = viewer::glow_font(dot_grid(), dot_font(), "x");
            const auto uv = font ? font->halo_uv(0) : std::array<float, 4>{};
            // Corner 0 is the near one of the light, the far one of the letter.
            const auto &l = light->vertices, &d = dots->vertices;
            check(font && near_to(l[0].local.x, d[2].local.x - 0.1f * font->reach_x) && near_to(l[0].local.y, d[2].local.y - 0.2f * font->reach_y) &&
                      near_to(l[2].local.x, d[0].local.x + 0.1f * font->reach_x) && near_to(l[2].local.y, d[0].local.y + 0.2f * font->reach_y),
                  "a screen turned about: the halo round its letter");
            check(near_to(l[0].uv.x, uv[2]) && near_to(l[0].uv.y, uv[3]) && near_to(l[2].uv.x, uv[0]) && near_to(l[2].uv.y, uv[1]),
                  "a screen turned about: the halo turned with it");
        }
    }
    fs::remove_all(folder, error);
}

} // namespace

int main() {
    test_font();
    test_screens();
    std::cout << (failures ? "FAILED" : "passed") << '\n';
    return failures ? 1 : 0;
}
