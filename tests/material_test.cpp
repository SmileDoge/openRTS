// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// openRTS's materials (PBR stage 4): the JSON5 reader (core/json5.hpp), the
// material files, their merging field by field and the shape files'
// selectors (formats/material.hpp).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <openrts/assets/msts_shape_import.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/json5_edit.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/ace_file.hpp>
#include <openrts/formats/material.hpp>
#include <openrts/formats/png_file.hpp>
#include <openrts/formats/shape_binary.hpp>
#include <openrts/renderer/model_assets.hpp>

using namespace openrts;

namespace {

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

void json5_checks() {
    namespace json5 = core::json5;
    const auto parsed = json5::parse(R"(// a comment
{
  unquoted: 'single',  /* block */
  "quoted": "a\"b\\cA",
  hex: 0x1F, lead: .5, trail: 2., plus: +3, exp: 1e2,
  list: [1, 2, 3,],
  nested: { yes: true, no: false, nothing: null, },
  line: 'one \
two',
}
)");
    check(parsed.ok(), "JSON5 parses: " + parsed.error);
    if (!parsed.ok()) return;
    const auto& root = *parsed.value;
    check(root.is_object() && root.members.size() == 10, "ten members");
    check(root.find("unquoted") && root.find("unquoted")->string == "single", "an unquoted key, a single-quoted string");
    check(root.find("quoted") && root.find("quoted")->string == "a\"b\\cA", "escapes");
    check(root.find("hex") && root.find("hex")->number == 31.0, "hexadecimal");
    check(root.find("lead") && root.find("lead")->number == 0.5, "a leading point");
    check(root.find("trail") && root.find("trail")->number == 2.0, "a trailing point");
    check(root.find("plus") && root.find("plus")->number == 3.0, "a plus sign");
    check(root.find("exp") && root.find("exp")->number == 100.0, "an exponent");
    check(root.find("list") && root.find("list")->items.size() == 3, "a comma after the last item");
    const auto* nested = root.find("nested");
    check(nested && nested->find("yes")->boolean && !nested->find("no")->boolean && nested->find("nothing")->is_null(), "true, false, null");
    check(root.find("line") && root.find("line")->string == "one two", "a string continued on the next line");
    check(root.find("hex")->line == 5 && root.find("hex")->column == 8, "where a value begins (" + root.find("hex")->where() + ")");

    const auto broken = json5::parse("{\n  a: 1,\n  b: ,\n}");
    check(!broken.ok() && broken.line == 3, "an error says its line (" + broken.error + ")");
    check(!json5::parse("{ a: 1 } x").ok(), "nothing after the value");
    check(!json5::parse("{ a: 'open").ok(), "an unclosed string");
    check(!json5::parse("/* open").ok(), "an unclosed comment");
    check(json5::number(0.5) == "0.5" && json5::number(3.0) == "3" && json5::number(0.1) == "0.1" && json5::number(0.1f, true) == "0.1", "numbers written short");
    check(json5::quote("a\"b") == "\"a\\\"b\"", "quotes written");
}

// A text changed in one place (core/json5_edit.hpp): the comments, the order
// and the line ends stay.
void json5_edit_checks() {
    namespace json5 = core::json5;
    const auto same = [](const std::optional<std::string>& now, const std::string& wanted, const std::string& what) {
        check(now.has_value() && *now == wanted, what + ": " + (now ? *now : std::string("nothing")));
    };
    const std::string hand = "// paint\n{\n  format: \"x/1\",\n  roughness: 0.450, // 0 a mirror\n  /* the\n  shine */ metallic: 0\n}\n";
    same(json5::set_member(hand, {}, "roughness", "0.3"), "// paint\n{\n  format: \"x/1\",\n  roughness: 0.3, // 0 a mirror\n  /* the\n  shine */ metallic: 0\n}\n",
         "a value in its place");
    same(json5::set_member(hand, {}, "normal", "\"n.png\""),
         "// paint\n{\n  format: \"x/1\",\n  roughness: 0.450, // 0 a mirror\n  /* the\n  shine */ metallic: 0,\n  normal: \"n.png\",\n}\n", "a member added on its own line");
    same(json5::remove_member(hand, {}, "roughness"), "// paint\n{\n  format: \"x/1\",\n  /* the\n  shine */ metallic: 0\n}\n", "a member's line taken out, its comment with it");
    same(json5::remove_member(hand, {}, "snow"), hand, "a member that is not there");
    const std::string windows = "{\r\n  a: 1, // one\r\n  b: [\r\n    { c: 1 }, // the first\r\n  ],\r\n}\r\n";
    same(json5::set_member(windows, {}, "d", "2"), "{\r\n  a: 1, // one\r\n  b: [\r\n    { c: 1 }, // the first\r\n  ],\r\n  d: 2,\r\n}\r\n", "the file's own line ends");
    same(json5::add_item(windows, {"b"}, "{ c: 2 }"), "{\r\n  a: 1, // one\r\n  b: [\r\n    { c: 1 }, // the first\r\n    { c: 2 },\r\n  ],\r\n}\r\n",
         "an item after the last one's line");
    same(json5::remove_item(windows, {"b"}, 0), "{\r\n  a: 1, // one\r\n  b: [\r\n  ],\r\n}\r\n", "an item taken out");
    same(json5::set_member(windows, {"b", std::size_t{0}}, "c", "5"), "{\r\n  a: 1, // one\r\n  b: [\r\n    { c: 5 }, // the first\r\n  ],\r\n}\r\n", "inside an item");
    same(json5::set_member(windows, {"b", std::size_t{0}}, "d", "'x'"), "{\r\n  a: 1, // one\r\n  b: [\r\n    { c: 1, d: 'x' }, // the first\r\n  ],\r\n}\r\n",
         "beside the others on a line");
    same(json5::set_member("{}", {}, "a-b", "1"), "{ \"a-b\": 1 }", "into an empty object");
    same(json5::set_member("{\n  // nothing yet\n}", {}, "a", "1"), "{\n  // nothing yet\n  a: 1,\n}", "under a comment");
    same(json5::add_item("[ 1, 2, ]", {}, "3"), "[ 1, 2, 3, ]", "an item beside the others");
    same(json5::remove_item("[ 1, 2, 3 ]", {}, 2), "[ 1, 2 ]", "the last of a line");
    same(json5::remove_item("[ 1, 2, 3 ]", {}, 0), "[ 2, 3 ]", "the first of a line");
    same(json5::remove_member("{ a: 1, /* two */ b: 2 }", {}, "b"), "{ a: 1, /* two */ }", "a comment before it stays");
    same(json5::set_member("{ 'a': \"x, } // y\", a: { b: '\\'' } }", {"a"}, "b", "2"), "{ 'a': \"x, } // y\", a: { b: 2 } }", "strings, quotes and the last of a name");
    check(!json5::set_member("{ a: ", {}, "a", "1") && !json5::set_member("[1]", {}, "a", "1") && !json5::add_item("{ a: 1 }", {"a"}, "1")
              && !json5::remove_item("[1]", {}, 1) && !json5::set_member("{ a: 1 }", {}, "b", "}"),
          "broken text, a wrong place, a wrong value: nothing");
}

// A shared material (a map editor's project's): its own fields, its file
// changed in place, laid on a part of a model.
void shared_material_checks() {
    using namespace formats;
    const auto plain = parse_material("{ format: \"openrts-material/1\", base_color: null, base_color_factor: [0.5, 0.1, 0.1] }", "Materials/red.material.json5", true);
    check(plain.ok() && plain.warnings.empty() && plain.patch.base_color && plain.patch.base_color->path.empty(), "no picture, the colour alone");
    const auto game = parse_material("{ format: \"openrts-material/1\", base_color: null }", "red.material.json5");
    check(game.ok() && game.warnings.size() == 1 && !game.patch.base_color, "the game itself leaves it out, with a warning");
    const auto whole = whole_material(plain.patch);
    check(whole.roughness == 1.0f && whole.metallic == 0.0f && whole.specular == 1.0f && whole.reflectance == 0.04f && (*whole.base_color_factor)[3] == 1.0f,
          "what it leaves out is said");
    check(whole_material({.metallic_map = MaterialMap{.path = "m.png"}}).metallic == 1.0f, "a map's factor is 1");

    const std::string hand = "// Steel, by hand.\n{\n  format: \"openrts-material/1\",\n  metallic: 1,       // bare metal\n  roughness: 0.300,  // brushed\n"
                             "  ao: \"o.png\",\n  mine: 1,\n}\n";
    auto steel = parse_material(hand, "", true).patch;
    std::string error;
    check(edit_material(hand, steel, error) == hand, "nothing changed, nothing written");
    steel.roughness = 0.5f;
    steel.normal = MaterialMap{.path = "n.png"};
    steel.ao_map = MaterialMap{.path = "o2.png"};
    const auto edited = edit_material(hand, steel, error);
    check(edited == "// Steel, by hand.\n{\n  format: \"openrts-material/1\",\n  metallic: 1,       // bare metal\n  roughness: 0.5,  // brushed\n"
                    "  ao: \"o2.png\",\n  mine: 1,\n  normal: \"n.png\",\n}\n",
          "a number, a map in their places, a new one after them: " + edited.value_or(error));
    if (edited) check(parse_material(*edited, "", true).patch == steel, "read back the same");
    check(!edit_material("{ format: \"other/1\" }", steel, error) && !error.empty(), "not a material: refused");
    const auto made = write_material(steel, "Steel");
    check(made.starts_with("// Steel\n{\n") && parse_material(made, "", true).patch == steel, "a new file reads back the same: " + made);

    // On a part.
    const PrimitiveSelector wheel{.name = "Wheel"}, frame{.image = "body.png", .matrix = "MAIN"};
    const auto first = assign_material("", wheel, "../Materials/steel.material.json5", error);
    check(first.has_value(), "a new file: " + error);
    if (!first) return;
    auto read = parse_shape_material(*first, "Models/wagon.glb.material.json5", true);
    check(read.ok() && read.warnings.empty() && read.primitives.size() == 1 && read.primitives[0].match == wheel && read.primitives[0].material
              && read.primitives[0].material->path == "../Materials/steel.material.json5" && read.primitives[0].patch.empty(),
          "its entry: " + *first);
    check(parse_shape_material(*first, "x").warnings.size() == 1, "the game's own files name none: a warning");
    const auto second = assign_material(*first, frame, "../Materials/red.material.json5", error);
    const auto third = second ? assign_material(*second, wheel, "../Materials/red.material.json5", error) : std::nullopt;
    read = parse_shape_material(third.value_or(""), "", true);
    check(read.primitives.size() == 2 && read.primitives[0].match == frame && read.primitives[1].match == wheel
              && read.primitives[1].material->path == "../Materials/red.material.json5",
          "another material on the same part: one entry, the last: " + third.value_or(error));
    const auto off = third ? assign_material(*third, wheel, "", error) : std::nullopt;
    const auto none = off ? assign_material(*off, frame, "", error) : std::nullopt;
    check(none && parse_shape_material(*none, "", true).primitives.empty(), "taken off again");
    const std::string own = "{\n  format: \"openrts-shape-material/1\",\n  primitives: [\n    // The glass.\n    { match: { name: \"Glass\" }, roughness: 0.05 },\n"
                            "    { match: { name: \"wheel\" }, roughness: 0.9 }, // by hand\n  ],\n}\n";
    const auto kept = assign_material(own, wheel, "steel.material.json5", error);
    check(kept && kept->find("// The glass.") != std::string::npos && kept->find("0.05") != std::string::npos, "the others and their comments stay: " + kept.value_or(error));
    read = parse_shape_material(kept.value_or(""), "", true);
    check(read.primitives.size() == 3 && read.primitives[2].material, "an entry that selects it otherwise stays under it");
}

void material_checks() {
    using namespace formats;
    const auto file = parse_material(R"({
  format: "openrts-material/1",
  orm: "body_orm.png",
  layout: "mrao",
  normal: "body_n.png", normal_y: "down",
  roughness: 0.8,
  metallic: 2,          // out of range: left out
  colour: 1,            // unknown
  emissive: "body_e.png", emissive_strength: 4,
  height: "body_h.png", height_scale: 0.015, height_reference: 0.11,
})", "TRAINS/TRAINSET/LOCO/body.material.json5");
    check(file.ok(), "a material file reads: " + file.error);
    check(file.patch.orm && file.patch.orm->path == "body_orm.png" && file.patch.orm->from == "TRAINS/TRAINSET/LOCO/body.material.json5",
          "a map and its file");
    check(file.patch.layout == OrmLayout::mrao && file.patch.normal_y == NormalY::down, "layout and normal_y");
    check(file.patch.roughness == 0.8f && !file.patch.metallic, "a value out of range left out");
    check(file.patch.height && file.patch.height->path == "body_h.png" && file.patch.height_scale == 0.015f
              && file.patch.height_reference == 0.11f,
          "the height map and its depth and level");
    {
        const auto resolved = resolve_material(Material{}, std::vector<MaterialPatch>{file.patch});
        check(resolved.height && resolved.height_scale == 0.015f && resolved.height_reference == 0.11f, "the height resolved");
        check(Material{}.height_scale == 0.01f && Material{}.height_reference == 1.0f, "a height map's defaults: 1 cm, white the surface");
        check(!parse_material("{ format: 'openrts-material/1', height_scale: 0.5 }", "x").patch.height_scale, "a depth over 0.1 m left out");
    }
    {
        // The mask and its layers (pbr-materials.md "Mask layers"), a map on
        // the second UV set.
        const auto masked = parse_material(R"({
            format: "openrts-material/1",
            mask: { texture: "wear.png", uv: 1 },
            normal: { texture: "n.png", uv: 1 },
            base_color: { texture: "b.png", uv: 1 },
            layers: [
                { name: "rust", channel: "r", colour: [0.36, 0.24, 0.14], roughness: 0.8, strength: 1.0 },
                { channel: "g", colour: [0.42, 0.40, 0.38], blend: "multiply", strength: 0.7 },
                { colour: [1, 0, 0] },
                { channel: "q" },
            ],
        })", "M/x.material.json5");
        const auto& p = masked.patch;
        check(p.mask && p.mask->path == "wear.png" && p.mask->uv == 1, "a mask on the second UV set");
        check(p.normal && p.normal->uv == 1, "a normal map on the second UV set");
        check(p.base_color && p.base_color->uv == 0, "the base colour stays on the first set");
        check(p.layers && p.layers->size() == 2, "two layers read, the ones without a good channel left out");
        if (p.layers && p.layers->size() == 2) {
            const auto& rust = (*p.layers)[0];
            check(rust.name == "rust" && rust.channel == MaskChannel::r && rust.colour && (*rust.colour)[0] == 0.36f && rust.roughness == 0.8f
                      && !rust.metallic && rust.blend == LayerBlend::mix,
                  "the first layer");
            const auto& dust = (*p.layers)[1];
            check(dust.channel == MaskChannel::g && dust.blend == LayerBlend::multiply && dust.strength == 0.7f, "the second layer, multiplied");
        }
        check(masked.warnings.size() == 3, "warnings: the base colour's set, a layer without its channel, a bad channel ("
                                               + std::to_string(masked.warnings.size()) + ")");
        // Written back and read again: the same.
        ShapeMaterialFile shape_file;
        shape_file.primitives.push_back({.match = {.all = true}, .patch = p});
        const auto written = write_shape_material(shape_file);
        const auto again = parse_shape_material(written, "M/x.s.material.json5");
        check(!again.primitives.empty() && again.primitives[0].patch.layers == p.layers && again.primitives[0].patch.mask
                  && again.primitives[0].patch.mask->uv == 1,
              "the mask and layers written and read back");
        const auto resolved = resolve_material(Material{}, std::vector<MaterialPatch>{p});
        check(resolved.mask && resolved.layers.size() == 2, "the mask and layers resolved");
        MaterialPatch over;
        over.layers = std::vector<MaskLayer>{};
        const auto cleared = resolve_material(Material{}, std::vector<MaterialPatch>{p, over});
        check(cleared.layers.empty(), "a later `layers` replaces the ones below as a whole");
    }
    check(file.warnings.size() == 2, "two warnings (" + std::to_string(file.warnings.size()) + ")");
    {
        // The cut-off as GL_GREATER: a texel passes over it.
        const auto cut = cutoff_byte(0.3f);
        check(!alpha_passes(static_cast<std::uint8_t>(0.29f * 255.0f + 0.5f), cut), "cut-off 0.3: alpha 0.29 left out");
        check(!alpha_passes(static_cast<std::uint8_t>(0.30f * 255.0f), cut), "cut-off 0.3: alpha 0.30 left out");
        check(alpha_passes(static_cast<std::uint8_t>(0.31f * 255.0f + 0.5f), cut), "cut-off 0.3: alpha 0.31 kept");
        check(!alpha_passes(76, cut) && alpha_passes(77, cut), "cut-off 0.3: 76 / 255 out, 77 / 255 in");
        const auto half = cutoff_byte(0.5f);
        check(!alpha_passes(127, half) && alpha_passes(128, half), "cut-off 0.5: 127 out, 128 in");
        check(!alpha_passes(51, cutoff_byte(0.2f)) && alpha_passes(52, cutoff_byte(0.2f)), "cut-off 0.2 (51 / 255 itself): 51 out, 52 in");
        check(!alpha_passes(229, cutoff_byte(0.9f)) && alpha_passes(230, cutoff_byte(0.9f)), "cut-off 0.9: 229 out, 230 in");
        check(!alpha_passes(255, cutoff_byte(1.0f)) && alpha_passes(1, cutoff_byte(0.0f)), "cut-off 1: none in; 0: any alpha in");

        // How much of a cut-out its texture keeps inside its triangles: a 4 x 4
        // texture, its left half opaque, its right half clear.
        {
            std::vector<std::uint8_t> rgba(4 * 4 * 4, 255);
            for (int y = 0; y < 4; ++y) {
                for (int x = 2; x < 4; ++x) rgba[(y * 4 + x) * 4 + 3] = 0;
            }
            const std::vector<float> left{0.0f, 0.0f, 0.45f, 0.0f, 0.0f, 1.0f};
            const std::vector<float> right{0.55f, 0.0f, 1.0f, 0.0f, 0.55f, 1.0f};
            const std::vector<float> across{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f};
            const float on_left = kept_inside(left, 4, 4, rgba, cut);
            const float on_right = kept_inside(right, 4, 4, rgba, cut);
            const float on_both = kept_inside(across, 4, 4, rgba, cut);
            check(on_left == 1.0f && on_right == 0.0f, "kept inside: a triangle on the opaque half 1, on the clear half 0");
            check(on_both > 0.3f && on_both < 0.9f, "kept inside: a triangle across both halves in between (" + std::to_string(on_both) + ")");
            std::vector<float> two = left;
            two.insert(two.end(), right.begin(), right.end());
            check(kept_inside(two, 4, 4, rgba, cut) == 0.5f, "kept inside: the triangles' mean");
            const std::vector<float> wrapped{1.0f, 2.0f, 1.45f, 2.0f, 1.0f, 3.0f};
            check(kept_inside(wrapped, 4, 4, rgba, cut) == 1.0f, "kept inside: UVs past 1 wrap as the sampler repeats them");
            check(kept_inside({}, 4, 4, rgba, cut) == 1.0f && kept_inside(left, 0, 0, {}, cut) == 1.0f,
                  "kept inside: no triangle or no texture counts as kept");
            const std::vector<float> broken{std::nanf(""), 0.0f, 0.45f, 0.0f, 0.0f, 1.0f};
            check(kept_inside(broken, 4, 4, rgba, cut) == 1.0f, "kept inside: a triangle with a broken UV left out");
            check(on_right < cut_out_lit_as_solid && on_left >= cut_out_lit_as_solid, "kept inside: the clear half is foliage, the opaque one solid");
            // A triangle stretched over the texture repeated 10 times (a
            // rail's along its length): about half kept, sampled densely.
            const std::vector<float> stretched{0.0f, 0.0f, 10.0f, 0.0f, 0.0f, 1.0f};
            const float on_stretched = kept_inside(stretched, 4, 4, rgba, cut);
            check(on_stretched > 0.4f && on_stretched < 0.6f, "kept inside: a stretched triangle sampled densely (" + std::to_string(on_stretched) + ")");
        }

        // Thin cuts kept open in the far levels (the ЭП20's key caps over
        // their backlight, testers 2026-12-09): 64 x 64, every 8th pair of
        // columns cut away from an opaque texture, then the other way round
        // (thin opaque lines on a clear one, as foliage).
        {
            const std::vector<float> square{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f};
            const auto lines = [](const std::uint8_t on, const std::uint8_t off, const int wide) {
                std::vector<std::uint8_t> rgba(64 * 64 * 4, 255);
                for (int y = 0; y < 64; ++y) {
                    for (int x = 0; x < 64; ++x) rgba[(y * 64 + x) * 4 + 3] = x % 8 >= 3 && x % 8 < 3 + wide ? on : off;
                }
                return rgba;
            };
            const auto cuts = lines(0, 255, 2);
            const auto cut_levels = formats::build_rgba_mipmaps(64, 64, cuts);
            const auto lowered = mip_cut_factors(square, 64, 64, cuts, cut_levels, cut);
            // Level 1: the cuts' columns at 127 (each with an opaque
            // neighbour), all passing; lowered just under them: 0.3 / 0.5.
            check(lowered[0] > 140 && lowered[0] < 165, "mip cut: thin cuts closed in level 1 lowered (" + std::to_string(lowered[0]) + ")");
            // Foliage as RTS's DXT1 files have it: their own levels of one-bit
            // alpha, the leaves thinning, never closing.
            const auto leaves = lines(255, 0, 2);
            auto leaf_levels = formats::build_rgba_mipmaps(64, 64, leaves);
            for (auto& level : leaf_levels) {
                for (std::size_t a = 3; a < level.size(); a += 4) level[a] = level[a] > 128 ? 255 : 0;
            }
            const auto kept = mip_cut_factors(square, 64, 64, leaves, leaf_levels, cut);
            check(std::all_of(kept.begin(), kept.end(), [](const std::uint8_t b) { return b == 255; }),
                  "mip cut: one-bit levels of thin opaque lines (foliage) never lowered");
            const std::vector<std::uint8_t> solid(64 * 64 * 4, 255);
            const auto solid_levels = formats::build_rgba_mipmaps(64, 64, solid);
            const auto none = mip_cut_factors(square, 64, 64, solid, solid_levels, cut);
            check(std::all_of(none.begin(), none.end(), [](const std::uint8_t b) { return b == 255; }), "mip cut: nothing cut away, nothing lowered");
            const auto no_levels = mip_cut_factors(square, 64, 64, cuts, {}, cut);
            check(no_levels[0] == 255, "mip cut: no levels, nothing lowered");
        }

        // How RTS's surfaces cast the ray shadows.
        using Kind = ShadowCaster::Kind;
        const auto tested = shadow_caster(nullptr, true, false, 255);
        check(tested.kind == Kind::mask && tested.cutoff == 0.3f, "an alpha-tested one: a mask over RTS's 0.3");
        const auto blended = shadow_caster(nullptr, false, true, 255);
        check(blended.kind == Kind::mask && blended.cutoff == 0.9f, "a blended one: a mask over 0.9");
        check(shadow_caster(nullptr, true, false, 204).kind == Kind::none, "a shadow drawn under a car (alpha never 0.9): none");
        check(shadow_caster(nullptr, false, true, 150).kind == Kind::none, "glass: none");
        check(shadow_caster(nullptr, false, false, 0).kind == Kind::solid, "not cut out: solid");

        // A material's.
        Material own;
        own.alpha_cutoff = 0.6f;
        const auto custom = shadow_caster(&own, true, false, 255);
        check(custom.kind == Kind::mask && custom.cutoff == 0.6f, "a material's alpha_cutoff");
        check(!alpha_passes(153, cutoff_byte(0.6f)) && alpha_passes(154, cutoff_byte(0.6f)), "cut-off 0.6: 153 out, 154 in");
        own.shadow_mode = ShadowMode::none;
        check(shadow_caster(&own, false, false, 255).kind == Kind::none, "shadow_mode none");
        own.shadow_mode = ShadowMode::opaque;
        check(shadow_caster(&own, true, false, 10).kind == Kind::solid, "shadow_mode opaque");
        own.shadow_mode = ShadowMode::mask;
        check(shadow_caster(&own, true, false, 10).kind == Kind::mask, "shadow_mode mask, even a texture never 0.9");
        own.shadow_mode = ShadowMode::automatic;
        own.alpha_mode = AlphaMode::opaque;
        check(shadow_caster(&own, true, false, 255).kind == Kind::solid, "auto with alpha_mode opaque: solid");
        own.alpha_mode = AlphaMode::mask;
        check(shadow_caster(&own, false, false, 100).kind == Kind::mask, "auto with alpha_mode mask: a mask");

        // How the alpha is drawn: RTS's own, or the material's alpha_mode.
        const DrawnAlpha solid{}, cutout{.alpha_test = true}, glass_alpha{.blend = true}, no_depth{.blend = true, .depth_write = false};
        Material drawn;
        for (const auto& rts : {solid, cutout, glass_alpha, no_depth, DrawnAlpha{.depth_write = false}}) {
            check(drawn_alpha(nullptr, rts) == rts, "without a material: RTS's alpha");
            drawn.alpha_mode.reset();
            check(drawn_alpha(&drawn, rts) == rts, "a material without alpha_mode: RTS's alpha");
            drawn.alpha_mode = AlphaMode::opaque;
            check(drawn_alpha(&drawn, rts) == solid, "alpha_mode opaque: solid, its depth written");
            drawn.alpha_mode = AlphaMode::mask;
            check(drawn_alpha(&drawn, rts) == cutout, "alpha_mode mask: cut out, its depth written");
            drawn.alpha_mode = AlphaMode::blend;
            check(drawn_alpha(&drawn, rts) == DrawnAlpha{.blend = true, .depth_write = rts.depth_write}, "alpha_mode blend: blended, depth as the shape has it");
        }
        {
            // Its cut-off and its ray shadow go by the alpha drawn.
            drawn.alpha_mode = AlphaMode::mask;
            const auto as = drawn_alpha(&drawn, solid);
            check(shadow_caster(&drawn, as.alpha_test, as.blend, 255).cutoff == 0.3f, "a solid part cut out by alpha_mode: RTS's 0.3 without an alpha_cutoff");
            drawn.alpha_mode = AlphaMode::blend;
            const auto over = drawn_alpha(&drawn, cutout);
            const auto cast = shadow_caster(&drawn, over.alpha_test, over.blend, 255);
            check(cast.kind == Kind::mask && cast.cutoff == 0.9f, "a cut-out blended by alpha_mode: its nearly opaque part casts");
        }
        const auto alpha = parse_material("{ format: 'openrts-material/1', alpha_mode: 'blend' }", "x");
        check(alpha.ok() && alpha.patch.alpha_mode == AlphaMode::blend && alpha.warnings.empty(), "alpha_mode read, no warning");
        const auto wrong = parse_material("{ format: 'openrts-material/1', alpha_mode: 'glass' }", "x");
        check(!wrong.patch.alpha_mode && wrong.warnings.size() == 1, "an unknown alpha_mode: a warning, RTS's alpha");

        const auto modes = parse_material("{ format: 'openrts-material/1', shadow_mode: 'none', alpha_cutoff: 0.4 }", "x");
        check(modes.ok() && modes.patch.shadow_mode == ShadowMode::none && modes.patch.alpha_cutoff == 0.4f && modes.warnings.empty(),
              "shadow_mode and alpha_cutoff read");
        const auto glass = parse_material("{ format: 'openrts-material/1', shadow_mode: 'transmission', shadow_transmission: [0.85, 0.9, 1] }", "x");
        check(glass.ok() && glass.patch.shadow_mode == ShadowMode::transmission && glass.warnings.empty()
                  && glass.patch.shadow_transmission == std::array<float, 3>{0.85f, 0.9f, 1.0f},
              "transmission and its colour read");
        const auto glass_resolved = resolve_material(Material{}, std::vector<MaterialPatch>{glass.patch});
        const auto through = shadow_caster(&glass_resolved, false, true, 100);
        check(through.kind == ShadowCaster::Kind::transmission && through.transmission[1] == 0.9f, "transmission: a caster letting light by, its colour");
        check(Material{}.shadow_transmission == std::array<float, 3>{0.8f, 0.8f, 0.8f}, "transmission's colour by default: 0.8 grey");
        check(!parse_material("{ format: 'openrts-material/1', shadow_transmission: [2, 0, 0] }", "x").patch.shadow_transmission,
              "a transmission over 1 left out");
        const auto resolved = resolve_material(Material{}, std::vector<MaterialPatch>{modes.patch});
        check(resolved.shadow_mode == ShadowMode::none && resolved.alpha_cutoff == 0.4f, "shadow_mode and alpha_cutoff resolved");
    }
    check(!parse_material("{ format: 'openrts-material/2' }", "x").ok(), "another major version is not taken");
    check(parse_material("{ format: 'openrts-material/1.3' }", "x").ok(), "a minor version is");
    check(!parse_material("{ roughness: 1 }", "x").ok(), "no format: not taken");
    check(!parse_material("{ format: 'openrts-material/1', orm: '/abs.png' }", "x").patch.orm, "an absolute map path is not taken");

    // Merging: a new map without its partner resets the partner; numbers
    // never drop a map; a new orm drops single maps below it.
    MaterialPatch below{.orm = MaterialMap{"a.png", "x"}, .layout = OrmLayout::mrao, .roughness_map = MaterialMap{"r.png", "x"},
                        .normal = MaterialMap{"n.png", "x"}, .normal_y = NormalY::down};
    MaterialPatch numbers{.roughness = 0.3f, .metallic = 0.0f};
    auto merged = below;
    merged.merge(numbers);
    check(merged.orm && merged.roughness_map && merged.normal && merged.roughness == 0.3f, "numbers keep the maps");
    MaterialPatch new_maps{.orm = MaterialMap{"b.png", "y"}, .normal = MaterialMap{"m.png", "y"}};
    merged.merge(new_maps);
    check(merged.layout == OrmLayout::orm, "a new orm without layout: orm, not the one below");
    check(merged.normal_y == NormalY::up, "a new normal without normal_y: up");
    check(!merged.roughness_map, "a new orm drops the single maps below");

    // Resolving over RTS's: a map makes RTS's numbers 1, set numbers stay.
    const Material rts{.roughness = 0.5f, .metallic = 0.0f, .specular = 0.1f};
    const MaterialPatch with_orm{.orm = MaterialMap{"o.png", "x"}};
    const auto m = resolve_material(rts, std::span<const MaterialPatch>(&with_orm, 1));
    check(m.roughness == 1.0f && m.metallic == 1.0f && m.specular == 1.0f, "a map takes over RTS's numbers (glTF factors)");
    const MaterialPatch layers[] = {with_orm, MaterialPatch{.roughness = 0.6f}};
    const auto m2 = resolve_material(rts, layers);
    check(m2.roughness == 0.6f && m2.metallic == 1.0f, "a number set over the map is its factor");
    const auto m3 = resolve_material(rts, std::span<const MaterialPatch>(&numbers, 1));
    check(m3.roughness == 0.3f && m3.specular == 0.1f, "without maps RTS's other numbers stay");
    const MaterialPatch glow{.emissive = MaterialMap{"e.png", "x"}};
    check(resolve_material(rts, std::span<const MaterialPatch>(&glow, 1)).emissive_factor[0] == 1.0f, "an emissive map: factor 1");
    check(resolve_material(rts, {}).emissive_factor[0] == 0.0f, "no emission by default");
    check(resolve_material(rts, {}) == rts, "no layers: RTS's material");

    check(texture_material_name("body.ace") == "body.material.json5", "body.ace -> body.material.json5");
    check(texture_material_name("TEXTURES/a.b/c") == "TEXTURES/a.b/c.material.json5", "a folder's dot is not the extension");
    check(shape_material_name("loco.s") == "loco.s.material.json5", "loco.s -> loco.s.material.json5");
}

void selector_checks() {
    using namespace formats;
    ShapeModel model;
    model.images = {"body.ace", "glass.ace"};
    model.textures = {{.image_index = 0}, {.image_index = 1}};
    model.shader_names = {"TexDiff", "BlendATexDiff"};
    model.matrices = {{.name = "MAIN"}, {.name = "DOOR"}};
    model.vertex_states = {{.matrix_index = 0, .light_material_index = -5}, {.matrix_index = 1, .light_material_index = -7}};
    model.primitive_states = {
        {.texture_index = 0, .texture_count = 1, .shader_index = 0, .vertex_state_index = 0, .name = "Body"},
        {.texture_index = 0, .texture_count = 1, .shader_index = 0, .vertex_state_index = 1, .name = "Body"},
        {.texture_index = 1, .texture_count = 1, .shader_index = 1, .vertex_state_index = 1, .name = "Glass"},
    };
    const auto signatures = primitive_signatures(model);
    check(signatures.size() == 3 && signatures[1].matrix == "DOOR" && signatures[2].image == "glass.ace" && signatures[1].light_material == -7,
          "signatures: name, image, node, light material");
    const auto file = parse_shape_material(R"({
  format: "openrts-shape-material/1",
  primitives: [
    { match: { name: "glass" }, roughness: 0.05 },
    { match: { name: "Body" }, roughness: 0.4 },
    { match: { image: "BODY.ACE", matrix: "door" }, metallic: 1 },
    { match: { index: 0, image: "body.ace" }, roughness: 0.5 },
    { match: { image: "body.ace", all: true }, specular: 0.5 },
    { match: { name: "none" }, roughness: 1 },
    { roughness: 1 },
  ],
})", "SHAPES/loco.s.material.json5");
    check(file.ok() && file.primitives.size() == 6, "six entries (one without match left out)");
    std::vector<std::string> warnings;
    const auto chosen = select_primitives(signatures, file, warnings);
    check(chosen.size() == 6, "a choice per entry");
    if (chosen.size() == 6) {
        check(chosen[0] == std::vector<std::uint32_t>{2}, "by name, case not counted");
        check(chosen[1].empty(), "an ambiguous name: none");
        check(chosen[2] == std::vector<std::uint32_t>{1}, "by image and node");
        check(chosen[3] == std::vector<std::uint32_t>{0}, "by index with its image");
        check(chosen[4] == (std::vector<std::uint32_t>{0, 1}), "all: true takes every match");
        check(chosen[5].empty(), "matching nothing");
    }
    check(warnings.size() == 2, "warnings for the ambiguous and the missing (" + std::to_string(warnings.size()) + ")");
    check(stable_selector(signatures, 2) == PrimitiveSelector{.name = "Glass"}, "a unique name is the steadiest");
    check(stable_selector(signatures, 1) == (PrimitiveSelector{.image = "body.ace", .matrix = "DOOR"}), "else image and node");
    // Written and read back.
    ShapeMaterialFile out;
    out.primitives.push_back({.match = stable_selector(signatures, 1), .patch = {.roughness = 0.25f, .metallic = 1.0f}});
    const auto text = write_shape_material(out);
    const auto back = parse_shape_material(text, "x");
    check(back.ok() && back.primitives.size() == 1 && back.primitives[0].match == out.primitives[0].match
              && back.primitives[0].patch == out.primitives[0].patch,
          "written and read back the same:\n" + text);
}

// A quad in the xy plane facing +z, the texture's top (v 0) at its top: the
// tangent along +x (u), the bitangent up the image (+y), sign +1. With a
// second quad mirrored in u sharing an edge, the shared vertices are split.
formats::ShapeModel quad_shape(const bool mirrored_half) {
    formats::ShapeModel model;
    model.images = {"body.ace"};
    model.textures = {{.image_index = 0}};
    model.shader_names = {"TexDiff"};
    model.matrices = {{.name = "MAIN"}};
    model.vertex_states = {{.matrix_index = 0, .light_material_index = -5}};
    model.primitive_states = {{.texture_index = 0, .texture_count = 1, .shader_index = 0, .vertex_state_index = 0, .name = "Body"}};
    const auto vertex = [](float x, float y, float u, float v) {
        formats::ShapeMeshVertex out;
        out.position[0] = x, out.position[1] = y, out.position[2] = 0.0f;
        out.normal[0] = 0.0f, out.normal[1] = 0.0f, out.normal[2] = 1.0f;
        out.uv[0] = u, out.uv[1] = v;
        return out;
    };
    model.vertices = {vertex(0, 0, 0, 1), vertex(1, 0, 1, 1), vertex(1, 1, 1, 0), vertex(0, 1, 0, 0)};
    model.indices = {0, 1, 2, 0, 2, 3};
    if (mirrored_half) {
        // A second quad to the right sharing the edge 1-2, its u running back.
        model.vertices.push_back(vertex(2, 0, 0, 1));
        model.vertices.push_back(vertex(2, 1, 0, 0));
        model.indices.insert(model.indices.end(), {1, 4, 5, 1, 5, 2});
    }
    model.draws = {{.first_index = 0, .index_count = static_cast<std::uint32_t>(model.indices.size()), .primitive_state_index = 0, .matrix_index = 0}};
    return model;
}

assets::Model quad_model(const bool mirrored_half) { return assets::import_msts_shape(quad_shape(mirrored_half)); }

void tangent_checks() {
    auto model = quad_model(false);
    const auto made = renderer::make_material_tangents(model, {true});
    check(!made.failed && made.tangents.size() == 4, "a tangent per vertex");
    if (made.tangents.size() == 4) {
        const auto& t = made.tangents[0];
        check(std::abs(t[0] - 1.0f) < 1e-3f && std::abs(t[1]) < 1e-3f && t[3] == 1.0f,
              "tangent along +u, the bitangent up the image (" + std::to_string(t[0]) + ", " + std::to_string(t[1]) + ", w " + std::to_string(t[3]) + ")");
    }
    auto mirrored = quad_model(true);
    const auto vertices = mirrored.vertices.size();
    const auto split = renderer::make_material_tangents(mirrored, {true});
    check(split.split == 2 && mirrored.vertices.size() == vertices + 2 && split.tangents.size() == mirrored.vertices.size(),
          "the vertices of a mirrored seam are split (" + std::to_string(split.split) + ")");
    if (split.tangents.size() == mirrored.vertices.size()) {
        const auto right = mirrored.indices[6]; // the right quad's copy of vertex 1
        check(right != 1 && split.tangents[right][0] < -0.99f, "the mirrored half's tangent runs back along -x");
    }
    auto flat = quad_model(false);
    for (auto& v : flat.vertices) v.uv[0] = v.uv[1] = 0.5f;
    const auto none = renderer::make_material_tangents(flat, {true});
    check(none.degenerate == 2 && none.tangents.empty(), "triangles without a texture area get no tangents");
}

// The whole of a model's materials from files in a folder: the texture's
// file (mrao, a normal map green down), the shape's entry by name.
void loading_checks() {
    namespace fs = std::filesystem;
    const auto work = fs::temp_directory_path() / "openrts-material-test";
    fs::remove_all(work);
    fs::create_directories(work / "SHAPES");
    const auto write = [&](const std::string& name, const std::string& text) {
        std::ofstream(work / "SHAPES" / name, std::ios::binary) << text;
    };
    // 2 x 1 maps: mrao texels (metal 10, rough 20, ao 30), (40, 50, 60).
    write("body_mrao.png", formats::encode_png(2, 1, {10, 20, 30, 255, 40, 50, 60, 255}));
    write("body_n.png", formats::encode_png(2, 1, {128, 200, 255, 255, 128, 100, 255, 255}));
    write("body.material.json5", "{ format: \"openrts-material/1\", orm: \"body_mrao.png\", layout: \"mrao\", normal: \"body_n.png\", normal_y: \"down\", roughness: 0.5 }");
    write("loco.s.material.json5", "{ format: \"openrts-shape-material/1\", primitives: [ { match: { name: \"Body\" }, metallic: 0.25 } ] }");
    core::Vfs vfs;
    vfs.mount_directory(work, {});
    vfs.build_index();

    renderer::StreamedModelAsset asset;
    asset.source_path = *core::VirtualPath::parse("SHAPES/loco.s");
    asset.model = quad_model(false);
    asset.textures.push_back({.image_name = "body.ace", .source_path = core::VirtualPath::parse("SHAPES/body.ace")});
    renderer::load_model_materials(vfs, asset);
    check(asset.materials.size() == 1, "a material per primitive state");
    if (asset.materials.size() == 1) {
        const auto& m = asset.materials[0];
        check(m.layers.size() == 2 && m.layers[0].first == formats::MaterialLayer::texture && m.layers[1].first == formats::MaterialLayer::shape,
              "the texture's layer, then the shape's");
        check(m.material.roughness == 0.5f && m.material.metallic == 0.25f && m.material.specular == 1.0f,
              "numbers from both, RTS's specular given way to the map");
        check(m.orm >= 0 && m.normal >= 0, "an ORM and a normal map");
        if (m.orm >= 0) {
            const auto& image = asset.material_maps[static_cast<std::size_t>(m.orm)].image;
            check(image && image->ok() && image->image->pixels.size() == 8, "the ORM map made");
            if (image && image->ok()) {
                const auto& px = image->image->pixels;
                check(px[0] == 30 && px[1] == 20 && px[2] == 10 && px[4] == 60 && px[5] == 50 && px[6] == 40, "mrao repacked to ORM");
            }
        }
        if (m.normal >= 0) {
            const auto& image = asset.material_maps[static_cast<std::size_t>(m.normal)].image;
            check(image && image->ok() && image->image->pixels[1] == 55 && image->image->pixels[5] == 155, "a green-down normal map flipped");
        }
    }
    check(asset.model.tangents.size() == asset.model.vertices.size(), "tangents for the normal map");
    const auto keys = asset.dependency_keys();
    check(std::find(keys.begin(), keys.end(), core::VirtualPath::parse("SHAPES/body.material.json5")->key()) != keys.end()
              && std::find(keys.begin(), keys.end(), core::VirtualPath::parse("SHAPES/body_n.png")->key()) != keys.end(),
          "the material file and its maps are dependencies (hot reload)");

    // For the RTS path (a renderer for it made): the base colours' maps
    // alone, the model marked to be made again for the experimental path,
    // the other maps' files dependencies all the same.
    renderer::rts_path_material_maps();
    check(!renderer::all_material_maps(), "the RTS path: the base colours' maps alone");
    {
        renderer::StreamedModelAsset rts;
        rts.source_path = asset.source_path;
        rts.model = quad_model(false);
        rts.textures = asset.textures;
        renderer::load_model_materials(vfs, rts);
        check(rts.materials.size() == 1 && rts.materials[0].orm < 0 && rts.materials[0].normal < 0 && rts.material_maps.empty(),
              "no ORM or normal map built for the RTS path");
        check(!rts.all_material_maps, "the model marked as made without them");
        check(rts.materials.size() == 1 && rts.materials[0].material.roughness == 0.5f, "its numbers read all the same");
        const auto rts_keys = rts.dependency_keys();
        check(std::find(rts_keys.begin(), rts_keys.end(), core::VirtualPath::parse("SHAPES/body_n.png")->key()) != rts_keys.end(),
              "a map not built still a dependency");
    }
    // The experimental path chosen: all again, for good; a map decoded once
    // while a model holds it (a rail's maps for hundreds of track shapes).
    renderer::all_material_maps_wanted();
    renderer::rts_path_material_maps();
    check(renderer::all_material_maps(), "the experimental path once chosen: all the maps, a later renderer for the RTS path or not");
    {
        renderer::StreamedModelAsset first, second;
        for (auto* each : {&first, &second}) {
            each->source_path = asset.source_path;
            each->model = quad_model(false);
            each->textures = asset.textures;
            renderer::load_model_materials(vfs, *each);
        }
        check(first.all_material_maps && second.all_material_maps, "made with all of them");
        const bool shared = first.materials.size() == 1 && second.materials.size() == 1 && first.materials[0].normal >= 0
                            && second.materials[0].normal >= 0
                            && first.material_maps[static_cast<std::size_t>(first.materials[0].normal)].image
                                   == second.material_maps[static_cast<std::size_t>(second.materials[0].normal)].image;
        check(shared, "the second model takes the first one's decoded normal map");
    }

    // A broken file keeps its last good reading.
    write("body.material.json5", "{ format: \"openrts-material/1\", roughness: }");
    vfs.build_index();
    renderer::StreamedModelAsset again;
    again.source_path = asset.source_path;
    again.model = quad_model(false);
    again.textures = asset.textures;
    renderer::load_model_materials(vfs, again);
    check(again.materials.size() == 1 && again.materials[0].material.roughness == 0.5f, "a file with an error keeps its last good reading");
    fs::remove_all(work);

    // A route's own switch texture with a material, and its winter image
    // in SNOW\ (testers 2026-12-19, request 2026-12-19-1: in the winter the
    // switches stayed summer). Drawn in the winter, the material beside the
    // summer texture gives its numbers but never the summer's picture.
    const auto seasons = fs::temp_directory_path() / "openrts-material-season-test";
    fs::remove_all(seasons);
    fs::create_directories(seasons / "TEXTURES" / "SNOW");
    std::ofstream(seasons / "TEXTURES" / "rels_1.png", std::ios::binary) << formats::encode_png(1, 1, {200, 0, 200, 255});
    std::ofstream(seasons / "TEXTURES" / "SNOW" / "rels_1.png", std::ios::binary) << formats::encode_png(1, 1, {240, 240, 250, 255});
    std::ofstream(seasons / "TEXTURES" / "rels_1.material.json5", std::ios::binary)
        << "{ format: \"openrts-material/1\", base_color: \"rels_1.png\", roughness: 0.9, metallic: 0 }";
    core::Vfs season_vfs;
    season_vfs.mount_directory(seasons, {});
    season_vfs.build_index();
    const auto load_rails = [&](const std::string& path, std::vector<std::string> folders) {
        renderer::StreamedModelAsset rails;
        rails.source_path = *core::VirtualPath::parse("SHAPES/switch.s");
        rails.model = quad_model(false);
        rails.textures.push_back({.image_name = "rels_1.ace", .source_path = core::VirtualPath::parse(path)});
        rails.texture_folders = std::move(folders);
        renderer::load_model_materials(season_vfs, rails);
        return rails;
    };
    const auto summer = load_rails("TEXTURES/rels_1.png", {});
    check(summer.materials.size() == 1 && summer.materials[0].base_color >= 0 && summer.materials[0].material.roughness == 0.9f,
          "summer: the material's picture and numbers");
    const auto winter = load_rails("TEXTURES/SNOW/rels_1.png", {"SNOW"});
    check(winter.materials.size() == 1 && winter.materials[0].base_color < 0 && winter.materials[0].material.roughness == 0.9f,
          "winter: the summer material's numbers, its picture not over the season's own image");
    fs::remove_all(seasons);
}

// The SDK's templates and the demo mod read without errors or warnings.
void sdk_checks() {
#ifdef OPENRTS_SOURCE_DIR
    namespace fs = std::filesystem;
    const fs::path folder = fs::path(OPENRTS_SOURCE_DIR) / "sdk" / "materials";
    std::size_t files = 0;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        const auto name = entry.path().filename().string();
        if (!entry.is_regular_file() || name.size() < 15 || name.substr(name.size() - 15) != ".material.json5") continue;
        std::ifstream in(entry.path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        ++files;
        if (name.size() > 17 && name.find(".s.material.json5") != std::string::npos) {
            const auto file = formats::parse_shape_material(text, name);
            check(file.ok() && file.warnings.empty() && !file.empty(), name + " reads cleanly: " + file.error + (file.warnings.empty() ? "" : file.warnings[0]));
        } else {
            const auto file = formats::parse_material(text, name);
            check(file.ok() && file.warnings.empty(), name + " reads cleanly: " + file.error + (file.warnings.empty() ? "" : file.warnings[0]));
        }
    }
    check(files >= 7, "the SDK's material files found (" + std::to_string(files) + ")");
#endif
}

} // namespace

int main() {
    json5_checks();
    json5_edit_checks();
    material_checks();
    shared_material_checks();
    selector_checks();
    tangent_checks();
    loading_checks();
    sdk_checks();
    std::cout << (failures ? "FAILED" : "materials: all checks passed") << '\n';
    return failures ? 1 : 0;
}
