#pragma once

// Builds a person's model (openrts/renderer/person_shape.hpp). Internal to
// openrts_renderer.

#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/ace_file.hpp>
#include <openrts/formats/shape_binary.hpp>

#include <memory>
#include <string>
#include <vector>

namespace openrts::renderer {

struct PersonModel {
    formats::ShapeModel model; // a primitive and an image a level
    std::vector<std::shared_ptr<const formats::AceRgbaImage>> images;
    std::string error;
};

[[nodiscard]] PersonModel build_person_model(const core::Vfs& vfs, const core::VirtualPath& path);

} // namespace openrts::renderer
