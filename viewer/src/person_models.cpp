#include "person_models.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>

#include <openrts/core/load_budget.hpp>
#include <openrts/renderer/model_assets.hpp>

#include "ui_text.hpp"

namespace openrts::viewer {

PersonModels::~PersonModels() {
    if (reading_.valid()) reading_.wait();
}

PersonModels::Asked& PersonModels::ask(const std::string_view figure, const std::uint32_t colours, const std::uint32_t frame) {
    std::string key(figure);
    key += '.';
    key += std::to_string(colours);
    key += '.';
    key += std::to_string(frame);
    const auto [it, fresh] = asked_.try_emplace(std::move(key));
    if (fresh) {
        it->second.path = renderer::person_path(figure, colours, frame);
        queue_.push_back(it->second.path);
    }
    return it->second;
}

renderer::RenderModel* PersonModels::find(renderer::ModelLibrary& library, const std::string_view figure, const std::uint32_t colours, const std::uint32_t frame) {
    const auto& asked = ask(figure, colours, frame);
    return asked.given ? library.find(asked.path) : nullptr;
}

void PersonModels::ask_steps(const std::string_view figure, const std::uint32_t frames) {
    for (std::uint32_t frame = 0; frame < frames; ++frame) (void)ask(figure, 0, frame);
}

void PersonModels::update(renderer::ModelLibrary& library) {
    if (reading_.valid()) {
        if (reading_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        for (auto& asset : reading_.get()) {
            if (!asset.ok()) {
                if (!std::exchange(told_, true)) std::cout << trf("people: %s: %s", asset.source_path.str().c_str(), asset.error.c_str()) << std::endl;
                continue;
            }
            // Nobody waits for the people to drive.
            asset.load_rank = renderer::first_scenery_rank + 32;
            const auto path = asset.source_path;
            library.add(std::move(asset));
            for (auto& [_, asked] : asked_)
                if (asked.path == path) asked.given = true;
        }
    }
    if (queue_.empty()) return;
    // A few at a time: a figure's file is read once for all of its steps.
    std::vector<core::VirtualPath> some;
    while (!queue_.empty() && some.size() < 8) {
        some.push_back(std::move(queue_.front()));
        queue_.pop_front();
    }
    reading_ = std::async(std::launch::async, [vfs = vfs_, some = std::move(some)] {
        const core::LoadSlot load_slot;
        std::vector<renderer::StreamedModelAsset> read;
        for (const auto& path : some) read.push_back(renderer::load_model_asset(*vfs, path, {}));
        return read;
    });
}

} // namespace openrts::viewer
