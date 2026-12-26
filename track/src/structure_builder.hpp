#pragma once

// What the meshes of openRTS's own roads and platforms are put together
// with (road_shape.cpp, platform_shape.cpp). Internal to openrts_track.

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <openrts/formats/route_world.hpp>

namespace openrts::track {

using formats::StructureShape;
using formats::StructureStuff;

struct Hash {
    std::uint64_t value = 1469598103934665603ull;
    void bytes(const void* data, const std::size_t count) {
        const auto* b = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < count; ++i) {
            value ^= b[i];
            value *= 1099511628211ull;
        }
    }
    void add(const double v) { bytes(&v, sizeof v); }
    void add(const std::uint64_t v) { bytes(&v, sizeof v); }
    void add(const std::string& s) {
        add(std::uint64_t{s.size()});
        bytes(s.data(), s.size());
    }
};

// A shape made of vertices and buckets of triangles by what they are of.
class Builder {
public:
    Builder(StructureShape& shape, const glm::dvec3& origin) : shape_(shape), origin_(origin) {}

    std::uint32_t vertex(const glm::dvec3& p, const glm::dvec3& n, const glm::dvec2& uv, const glm::dvec2& across) {
        const auto at = p - origin_;
        shape_.vertices.push_back({{static_cast<float>(at.x), static_cast<float>(at.y), static_cast<float>(at.z)},
                                   {static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)},
                                   {static_cast<float>(uv.x), static_cast<float>(uv.y)},
                                   {static_cast<float>(across.x), static_cast<float>(across.y)}});
        return static_cast<std::uint32_t>(shape_.vertices.size() - 1);
    }
    void triangle(const StructureStuff stuff, const int material, const std::uint32_t a, const std::uint32_t b, const std::uint32_t c) {
        const auto at = [&](const std::uint32_t i) {
            const auto& p = shape_.vertices[i].position;
            return glm::vec3{p[0], p[1], p[2]};
        };
        const auto normal = [&](const std::uint32_t i) {
            const auto& n = shape_.vertices[i].normal;
            return glm::vec3{n[0], n[1], n[2]};
        };
        const auto face = glm::cross(at(b) - at(a), at(c) - at(a));
        if (glm::dot(face, face) < 1e-12f) return; // nothing of it
        auto& to = buckets_[{static_cast<int>(stuff), material}];
        if (glm::dot(face, normal(a) + normal(b) + normal(c)) < 0.0f) to.insert(to.end(), {a, c, b});
        else to.insert(to.end(), {a, b, c});
    }
    // a, b along one edge, c, d over against b, a.
    void quad(const StructureStuff stuff, const int material, const std::uint32_t a, const std::uint32_t b, const std::uint32_t c, const std::uint32_t d) {
        triangle(stuff, material, a, b, c);
        triangle(stuff, material, a, c, d);
    }
    void end_level(const int level) {
        for (auto& [key, indices] : buckets_) {
            if (indices.empty()) continue;
            shape_.parts.push_back({.stuff = static_cast<StructureStuff>(key.first),
                                    .level = static_cast<std::uint8_t>(level),
                                    .material = static_cast<std::uint8_t>(key.second),
                                    .first = static_cast<std::uint32_t>(shape_.indices.size()),
                                    .count = static_cast<std::uint32_t>(indices.size())});
            shape_.indices.insert(shape_.indices.end(), indices.begin(), indices.end());
        }
        buckets_.clear();
    }

private:
    StructureShape& shape_;
    glm::dvec3 origin_;
    std::map<std::pair<int, int>, std::vector<std::uint32_t>> buckets_;
};

// All a shape is made of, as one number.
[[nodiscard]] inline std::uint64_t shape_hash(const StructureShape& shape) {
    Hash hash;
    hash.bytes(shape.vertices.data(), shape.vertices.size() * sizeof(formats::StructureVertex));
    hash.bytes(shape.indices.data(), shape.indices.size() * sizeof(std::uint32_t));
    for (const auto& part : shape.parts) hash.add((std::uint64_t{static_cast<unsigned>(part.stuff)} << 40) | (std::uint64_t{part.material} << 32) | part.count);
    for (const auto& m : shape.materials) hash.add(m.file), hash.add(static_cast<double>(m.metres));
    return hash.value;
}

} // namespace openrts::track
