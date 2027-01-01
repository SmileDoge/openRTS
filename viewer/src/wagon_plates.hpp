// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The number plates on the wagons (docs/server.md, "The cars' index"): white
// figures on black, drawn over the wagon's own paint, as the speed posts'
// digits are. Every plate takes its figures from one picture, made here, so
// all of them together are one draw.

#include <cstdint>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <openrts/assets/wagon_plate.hpp>
#include <openrts/core/vfs.hpp>

namespace openrts::viewer {

// Drawn so near, m: farther off a plate is a few pixels.
inline constexpr float wagon_plate_range = 60.0f;

struct PlateVertex {
    glm::vec3 position{}; // scene
    glm::vec2 uv{};
};

// The picture: sixteen cells in a row, the figures 0-9 white on black, then
// a black and a white one. RGBA8 with its mipmaps.
struct PlatePicture {
    std::uint32_t width{}, height{};
    std::vector<std::uint8_t> pixels;
    std::vector<std::vector<std::uint8_t>> mips;
};
[[nodiscard]] PlatePicture wagon_plate_picture();

// A plate with `number` (eight figures) at `place` of a car standing by
// `car`, added to `vertices`: triangles, those under first.
void add_wagon_plate(std::vector<PlateVertex>& vertices, std::uint32_t number, const assets::WagonPlatePlace& place, const glm::mat4& car);

// Where they go on a shape, read with its images (assets::wagon_plate_places).
[[nodiscard]] assets::WagonPlatePlaces wagon_plates_on(const core::Vfs& vfs, const core::VirtualPath& shape);

// The wagons' models looked over for the plates' places, each once, aside of
// the frame.
class WagonPlates {
public:
    explicit WagonPlates(std::shared_ptr<const core::Vfs> vfs) : vfs_(std::move(vfs)) {}
    ~WagonPlates();
    WagonPlates(const WagonPlates&) = delete;
    WagonPlates& operator=(const WagonPlates&) = delete;
    // Null: not known yet.
    [[nodiscard]] const assets::WagonPlatePlaces* places(const core::VirtualPath& shape);

private:
    struct Entry {
        std::future<assets::WagonPlatePlaces> looking;
        assets::WagonPlatePlaces places;
    };
    std::shared_ptr<const core::Vfs> vfs_;
    std::map<std::string, Entry> shapes_; // by VirtualPath::key
};

} // namespace openrts::viewer
