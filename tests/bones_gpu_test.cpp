// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Models held by bones on the video card (docs/animation.md): a figure drawn
// by its bones beside the same figure whose vertices were put there here, in
// both renderers. Once a graphics API: where the first instance of a draw or
// the vertices' colours are read otherwise, the two pictures differ (DX12,
// 2026-12-31).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec4.hpp>

#include <openrts/anim/clip.hpp>
#include <openrts/anim/pose.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/renderer/depth.hpp>
#include <openrts/renderer/model_assets.hpp>
#include <openrts/renderer/model_renderer.hpp>
#include <openrts/renderer/person_shape.hpp>
#include <openrts/renderer/webgpu_context.hpp>

#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

namespace {

using namespace openrts;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (condition) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}

constexpr std::uint32_t size = 512;

struct Card {
    WGPUInstance instance = nullptr;
    WGPUDevice device = nullptr;
    WGPUQueue queue = nullptr;
};

WGPUTexture target(const Card& card, const WGPUTextureFormat format, const WGPUTextureUsage usage) {
    const WGPUTextureDescriptor descriptor{
        .usage = usage, .dimension = WGPUTextureDimension_2D, .size = {size, size, 1}, .format = format, .mipLevelCount = 1, .sampleCount = 1};
    return wgpuDeviceCreateTexture(card.device, &descriptor);
}

// The picture's texels, RGBA8 row by row; empty: not read.
std::vector<std::uint8_t> texels(const Card& card, const WGPUTexture texture) {
    constexpr std::uint64_t bytes = std::uint64_t{size} * size * 4;
    const WGPUBufferDescriptor read_descriptor{.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, .size = bytes};
    const auto read = wgpuDeviceCreateBuffer(card.device, &read_descriptor);
    const auto encoder = wgpuDeviceCreateCommandEncoder(card.device, nullptr);
    const WGPUTexelCopyTextureInfo from{.texture = texture, .aspect = WGPUTextureAspect_All};
    const WGPUTexelCopyBufferInfo to{.layout = {.offset = 0, .bytesPerRow = size * 4, .rowsPerImage = size}, .buffer = read};
    const WGPUExtent3D extent{size, size, 1};
    wgpuCommandEncoderCopyTextureToBuffer(encoder, &from, &to, &extent);
    const auto commands = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(card.queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(encoder);
    struct State {
        bool done = false, mapped = false;
    } state;
    const WGPUBufferMapCallbackInfo callback{
        .mode = WGPUCallbackMode_AllowProcessEvents,
        .callback = [](const WGPUMapAsyncStatus status, WGPUStringView, void* data, void*) {
            auto* s = static_cast<State*>(data);
            s->mapped = status == WGPUMapAsyncStatus_Success;
            s->done = true;
        },
        .userdata1 = &state,
    };
    wgpuBufferMapAsync(read, WGPUMapMode_Read, 0, bytes, callback);
    for (int i = 0; i < 10000 && !state.done; ++i) {
        wgpuDevicePoll(card.device, true, nullptr);
        wgpuInstanceProcessEvents(card.instance);
    }
    std::vector<std::uint8_t> out;
    if (state.mapped) {
        out.resize(bytes);
        std::memcpy(out.data(), wgpuBufferGetConstMappedRange(read, 0, bytes), bytes);
        wgpuBufferUnmap(read);
    }
    wgpuBufferRelease(read);
    return out;
}

// The figure as its bones put it, without them: what the card has to draw.
void put(assets::Model& model, const std::vector<anim::Matrix34>& bones) {
    for (std::size_t v = 0; v < model.vertices.size(); ++v) {
        const auto& by = model.influences[v];
        anim::Matrix34 m;
        for (auto& row : m.rows) row = glm::vec4(0.0f);
        for (std::size_t k = 0; k < 4; ++k)
            for (std::size_t r = 0; r < 3; ++r) m.rows[r] += bones[by.bones[k]].rows[r] * (static_cast<float>(by.shares[k]) / 255.0f);
        auto& vertex = model.vertices[v];
        const glm::vec3 place = m.point({vertex.position[0], vertex.position[1], vertex.position[2]});
        const glm::vec3 a(m.rows[0]), b(m.rows[1]), c(m.rows[2]), n(vertex.normal[0], vertex.normal[1], vertex.normal[2]);
        const glm::vec3 turned(glm::dot(glm::cross(b, c), n), glm::dot(glm::cross(c, a), n), glm::dot(glm::cross(a, b), n));
        const glm::vec3 normal = turned * (glm::length(n) / (std::max)(glm::length(turned), 1e-9f));
        for (int k = 0; k < 3; ++k) {
            vertex.position[k] = place[k];
            vertex.normal[k] = normal[k];
        }
    }
    model.rig.reset();
    model.influences.clear();
}

} // namespace

int main(const int argc, char** argv) {
    const std::string api = argc > 1 ? argv[1] : "vulkan";
    const auto backend = renderer::parse_graphics_backend(api);
    auto created = renderer::create_wgpu_device(backend ? *backend : renderer::GraphicsBackend::automatic);
    if (!created.ok()) {
        std::cout << "bones (" << api << "): no GPU here (" << created.error << "), skipped\n";
        return 0;
    }
    const bool gl = api == "opengl";
    if (gl) {
        renderer::experimental_path_possible() = false;
        renderer::texture_kinds_by_layers() = true;
    }
    Card card{.instance = created.context.instance(), .device = created.context.device()};
    card.queue = wgpuDeviceGetQueue(card.device);
    std::cout << "bones: on " << renderer::adapter_backend_name(created.context.adapter()) << '\n';

    core::Vfs vfs;
    vfs.mount_directory(std::filesystem::path(OPENRTS_SOURCE_DIR) / "packs" / "people", {.mount_point = *core::VirtualPath::parse("GLOBAL/OPENRTS/PEOPLE")});
    vfs.build_index();
    const auto path = renderer::person_path("driver", 0);
    auto figure = renderer::load_model_asset(vfs, path, {});
    check(figure.ok() && figure.model.rig, "the figure is read: " + figure.error);
    if (!figure.ok() || !figure.model.rig) return 1;
    const auto rig = figure.model.rig;

    // In the middle of a step.
    const auto clip = rig->clip("walk");
    check(clip != nullptr, "it has a walk");
    if (!clip) return 1;
    anim::Pose pose;
    anim::rest_pose(*rig, pose);
    clip->sample(clip->duration * 0.3f, pose);
    std::vector<anim::Matrix34> joints(rig->joints.size()), bones(rig->bones.size());
    anim::place_joints(*rig, pose, joints);
    anim::skin_matrices(*rig, joints, bones);
    auto reference = figure;
    put(reference.model, bones);
    reference.source_path = *core::VirtualPath::parse("GLOBAL/OPENRTS/PEOPLE/reference.0.person");

    constexpr auto format = WGPUTextureFormat_RGBA8Unorm;
    const auto colour = target(card, format, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc);
    const auto colour_view = wgpuTextureCreateView(colour, nullptr);
    const auto depth = target(card, renderer::depth_format, WGPUTextureUsage_RenderAttachment);
    const auto depth_view = wgpuTextureCreateView(depth, nullptr);
    {
        renderer::ModelRenderer drawing(card.device, format);
        check(drawing.ready(), "the renderer is ready");
        // Three figures in a row, seen from a step before them and a little
        // aside; reversed Z.
        const glm::vec3 eye{0.8f, 1.5f, 4.2f};
        auto lens = glm::perspectiveRH_ZO(glm::radians(38.0f), 1.0f, 100.0f, 0.1f);
        const auto view = glm::lookAtRH(eye, glm::vec3{0.0f, 0.95f, 0.0f}, glm::vec3{0.0f, 1.0f, 0.0f});
        for (const auto shading : {renderer::ShadingPath::rts_compatible, renderer::ShadingPath::experimental}) {
            const bool experimental = shading == renderer::ShadingPath::experimental;
            if (experimental && !renderer::experimental_path_possible()) continue;
            const std::string which = api + (experimental ? ", the new renderer" : ", RTS's renderer");
            drawing.set_shading_path(shading);
            auto by_bones = drawing.create_model(renderer::StreamedModelAsset(figure));
            auto put_here = drawing.create_model(renderer::StreamedModelAsset(reference));
            check(by_bones && put_here && by_bones.skeleton() == rig && !put_here.skeleton(), which + ": both models are made");
            enum class Middle { by_bones, by_hand, at_rest };
            const auto picture = [&](const Middle middle) {
                const auto encoder = wgpuDeviceCreateCommandEncoder(card.device, nullptr);
                drawing.begin_frame({.view_projection = lens * view, .camera_position = eye});
                const auto at = [](const float x, const float turn) { return glm::rotate(glm::translate(glm::mat4{1.0f}, {x, 0.0f, 0.0f}), turn, glm::vec3{0.0f, 1.0f, 0.0f}); };
                const renderer::BonePose posed{.bones = bones, .stamp = 7};
                // At both sides the same in both pictures: the middle one is
                // not the first instance of its draws.
                drawing.submit(put_here, at(-0.9f, 0.4f));
                drawing.submit(by_bones, at(0.9f, -2.0f), posed);
                if (middle == Middle::by_bones) drawing.submit(by_bones, at(0.0f, 1.0f), posed);
                else if (middle == Middle::by_hand) drawing.submit(put_here, at(0.0f, 1.0f));
                else drawing.submit(by_bones, at(0.0f, 1.0f));
                drawing.prepare();
                const WGPURenderPassColorAttachment attachment{.view = colour_view, .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED, .loadOp = WGPULoadOp_Clear,
                                                               .storeOp = WGPUStoreOp_Store, .clearValue = {0.0, 0.0, 1.0, 1.0}};
                const WGPURenderPassDepthStencilAttachment depths{.view = depth_view, .depthLoadOp = WGPULoadOp_Clear, .depthStoreOp = WGPUStoreOp_Store,
                                                                  .depthClearValue = renderer::depth_clear_value};
                const WGPURenderPassDescriptor descriptor{.colorAttachmentCount = 1, .colorAttachments = &attachment, .depthStencilAttachment = &depths};
                const auto pass = wgpuCommandEncoderBeginRenderPass(encoder, &descriptor);
                drawing.render(pass);
                wgpuRenderPassEncoderEnd(pass);
                wgpuRenderPassEncoderRelease(pass);
                const auto commands = wgpuCommandEncoderFinish(encoder, nullptr);
                wgpuQueueSubmit(card.queue, 1, &commands);
                wgpuCommandBufferRelease(commands);
                wgpuCommandEncoderRelease(encoder);
                drawing.frame_submitted(card.queue);
                return texels(card, colour);
            };
            const auto by_card = picture(Middle::by_bones), by_hand = picture(Middle::by_hand), at_rest = picture(Middle::at_rest);
            check(by_card.size() == by_hand.size() && !by_card.empty(), which + ": the pictures are read");
            if (by_card.empty() || by_card.size() != by_hand.size() || at_rest.size() != by_hand.size()) continue;
            const auto apart_at = [](const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, const std::size_t i) {
                int apart = 0;
                for (std::size_t k = 0; k < 3; ++k) apart = (std::max)(apart, std::abs(static_cast<int>(a[i + k]) - static_cast<int>(b[i + k])));
                return apart > 12;
            };
            std::size_t covered = 0, middle = 0, other = 0, moved = 0;
            for (std::size_t i = 0; i < by_card.size(); i += 4) {
                const auto x = (i / 4) % size;
                const bool empty = by_hand[i] == 0 && by_hand[i + 1] == 0 && by_hand[i + 2] == 255;
                covered += empty ? 0 : 1;
                middle += !empty && x > size * 2 / 5 && x < size * 3 / 5 ? 1 : 0;
                other += apart_at(by_card, by_hand, i) ? 1 : 0;
                moved += apart_at(at_rest, by_hand, i) ? 1 : 0;
            }
            check(covered > 15000 && middle > 4000, which + ": three figures in it: " + std::to_string(covered) + " and " + std::to_string(middle) + " texels");
            // (Their edges: the vertices are rounded otherwise.)
            check(other * 200 < covered, which + ": as put by hand: " + std::to_string(other) + " texels of " + std::to_string(covered) + " differ");
            // The comparison sees a pose at all: at rest it is another picture.
            check(moved * 50 > covered, which + ": at rest it looks otherwise: " + std::to_string(moved) + " texels");
            std::cout << "  " << which << ": " << other << " texels of " << covered << " differ, at rest " << moved << '\n';
        }
    }
    wgpuTextureViewRelease(colour_view);
    wgpuTextureViewRelease(depth_view);
    wgpuTextureRelease(colour);
    wgpuTextureRelease(depth);
    wgpuQueueRelease(card.queue);
    if (failures == 0) std::cout << "bones: ok\n";
    return failures == 0 ? 0 : 1;
}
