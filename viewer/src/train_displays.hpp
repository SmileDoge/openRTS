#pragma once

// Trains' displays drawn by RmlUi (docs/train-displays.md): a shape's
// `<shape>.openrts` names a display (Display ( ... ), formats::ShapeOverride)
// over one of its images; each car showing that shape (its body, or its cab)
// gets the document drawn into an image of its own, laid over the
// primitives with that image, glowing unless it says otherwise. Its data
// model ("model") has the built-in variables (Train, Speed, Time, ...) and
// the display's own Values, which the car's DLL sets through openRTS's
// extension of the RTS DLL interface (include/openrts/dllhost/openrts_ts.h).

#if defined(OPENRTS_HAS_WGPU) && defined(OPENRTS_HAS_RMLUI)
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <openrts/core/vfs.hpp>
#include <openrts/renderer/model_renderer.hpp>
#include <webgpu/webgpu.h>

namespace openrts::viewer {

// The built-in variables of a car's displays this frame.
struct DisplayInputs {
    std::string train;          // its train's name (number) as shown
    float speed_kmh = 0.0f;     // the train's, unsigned
    double clock = 0.0;         // the game's time of day, s
    std::uint32_t car = 0;      // its place in the train, 1 first
    std::uint32_t cars = 0;     // the train's cars
};

// A value a DLL gave a display's variable: a number or a text.
struct DisplayValue {
    bool number = false;
    double figure = 0.0;
    std::string text;
};

class TrainDisplays {
public:
    TrainDisplays(WGPUDevice device, const core::Vfs& vfs);
    ~TrainDisplays();
    TrainDisplays(const TrainDisplays&) = delete;
    TrainDisplays& operator=(const TrainDisplays&) = delete;

    [[nodiscard]] bool ready() const noexcept;

    // Car `car` draws `model` (made from `shape`) this frame, its body or its
    // cab: its displays' images over their primitives, added to `out`.
    void add_overrides(std::uint32_t car, const core::VirtualPath& shape, const renderer::RenderModel& model, const DisplayInputs& inputs,
                       renderer::ModelRenderer& renderer, std::vector<renderer::TextureOverride>& out);
    // A DLL's value for the variable `key` of car `car`'s displays named
    // `display` (case not minded), kept till changed.
    void set_value(std::uint32_t car, std::string_view display, std::string_view key, DisplayValue value);
    // The car is gone: its displays and values.
    void forget(std::uint32_t car);
    // Before the frame's main pass: the documents due drawn into their images.
    void render(WGPUCommandEncoder encoder);
    // Displays alive and drawn in the last render(), for the panel.
    [[nodiscard]] std::size_t alive() const noexcept;
    [[nodiscard]] std::size_t drawn() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace openrts::viewer
#endif
