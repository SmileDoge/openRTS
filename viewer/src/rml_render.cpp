#include "rml_render.hpp"

#if defined(OPENRTS_HAS_WGPU) && defined(OPENRTS_HAS_RMLUI)
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <iostream>

#include <RmlUi/Core/Vertex.h>
#include <openrts/renderer/webgpu_texture.hpp>

namespace openrts::viewer {
namespace {

constexpr WGPUTextureFormat image_format = WGPUTextureFormat_RGBA8Unorm;
// A draw's uniform: its transform (the image's projection times RmlUi's
// transform) and its translation; one slot each, dynamic offsets.
constexpr std::uint64_t uniform_slot = 256;

struct DrawUniform {
    std::array<float, 16> transform{};
    std::array<float, 4> translation{}; // x, y, unused, unused
};
static_assert(sizeof(DrawUniform) <= uniform_slot);

// The documents' geometry: colour and texture premultiplied, blended over
// what is drawn (RmlUi's own backends: One, OneMinusSrcAlpha). Colour stays
// display-encoded, blended as a web page is, as RmlUi's authors expect.
constexpr const char* draw_shader = R"(
struct Draw {
    transform: mat4x4<f32>,
    translation: vec4<f32>,
};
@group(0) @binding(0) var<uniform> draw: Draw;
@group(1) @binding(0) var image: texture_2d<f32>;
@group(1) @binding(1) var image_sampler: sampler;

struct VertexIn {
    @location(0) position: vec2<f32>,
    @location(1) colour: vec4<f32>,
    @location(2) uv: vec2<f32>,
};
struct VertexOut {
    @builtin(position) position: vec4<f32>,
    @location(0) colour: vec4<f32>,
    @location(1) uv: vec2<f32>,
};

@vertex
fn vs_main(input: VertexIn) -> VertexOut {
    let p = draw.transform * vec4<f32>(input.position + draw.translation.xy, 0.0, 1.0);
    var out: VertexOut;
    out.position = vec4<f32>(p.x, p.y, 0.0, p.w);
    out.colour = input.colour;
    out.uv = input.uv;
    return out;
}

@fragment
fn fs_main(input: VertexOut) -> @location(0) vec4<f32> {
    return textureSample(image, image_sampler, input.uv) * input.colour;
}
)";

// A mip level from the one above: the bilinear tap in the middle of each
// 2 x 2 block is their average.
constexpr const char* down_shader = R"(
@group(0) @binding(0) var above: texture_2d<f32>;
@group(0) @binding(1) var above_sampler: sampler;

struct VertexOut {
    @builtin(position) position: vec4<f32>,
    @location(0) uv: vec2<f32>,
};

@vertex
fn vs_full(@builtin(vertex_index) index: u32) -> VertexOut {
    let p = vec2<f32>(f32((index << 1u) & 2u), f32(index & 2u)) * 2.0 - 1.0;
    var out: VertexOut;
    out.position = vec4<f32>(p, 0.0, 1.0);
    out.uv = vec2<f32>(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    return out;
}

@fragment
fn fs_down(input: VertexOut) -> @location(0) vec4<f32> {
    return textureSampleLevel(above, above_sampler, input.uv, 0.0);
}
)";

[[nodiscard]] WGPUStringView name_of(const char* name) { return {.data = name, .length = WGPU_STRLEN}; }

[[nodiscard]] WGPUShaderModule shader_module(const WGPUDevice device, const char* code) {
    const WGPUShaderSourceWGSL source{.chain = {.sType = WGPUSType_ShaderSourceWGSL}, .code = name_of(code)};
    const WGPUShaderModuleDescriptor descriptor{.nextInChain = &source.chain};
    return wgpuDeviceCreateShaderModule(device, &descriptor);
}

} // namespace

struct RmlRender::Impl {
    struct Geometry {
        WGPUBuffer vertices = nullptr, indices = nullptr;
        std::uint32_t index_count = 0;
    };
    struct Texture {
        renderer::WgpuTexture texture;
        WGPUTextureView view = nullptr;
        WGPUBindGroup group = nullptr;
    };
    struct Target {
        WGPUTexture texture = nullptr; // the image, with its mipmaps
        WGPUTexture multisampled = nullptr;
        WGPUTextureView multisampled_view = nullptr;
        WGPUTextureView view = nullptr; // every level
        std::vector<WGPUTextureView> level_views;
        std::vector<WGPUBindGroup> down_groups; // [l]: level l - 1 to sample (none at 0)
        std::uint32_t width = 0, height = 0, levels = 0, samples = 1;

        void release() {
            for (auto* group : down_groups)
                if (group) wgpuBindGroupRelease(group);
            for (auto* level : level_views)
                if (level) wgpuTextureViewRelease(level);
            if (view) wgpuTextureViewRelease(view);
            if (multisampled_view) wgpuTextureViewRelease(multisampled_view);
            if (multisampled) wgpuTextureRelease(multisampled);
            if (texture) wgpuTextureRelease(texture);
            *this = {};
        }
    };
    struct Command {
        Geometry* geometry = nullptr;
        Texture* texture = nullptr;
        std::uint32_t uniform = 0;
        bool scissor = false;
        Rml::Rectanglei rect;
    };
    struct Pass {
        std::uint32_t target = 0;
        std::vector<Command> commands;
    };

    WGPUDevice device = nullptr;
    WGPUQueue queue = nullptr;
    ImageLoader loader;
    WGPUBindGroupLayout uniform_layout = nullptr, texture_layout = nullptr;
    WGPURenderPipeline pipeline_single = nullptr, pipeline_multi = nullptr, down = nullptr;
    WGPUSampler sampler = nullptr, down_sampler = nullptr;
    WGPUBuffer uniforms = nullptr;
    std::uint64_t uniform_capacity = 0; // slots
    WGPUBindGroup uniform_group = nullptr;
    Texture* white = nullptr;

    std::vector<Target> targets{1}; // [0] none
    std::vector<std::uint32_t> free_targets;
    std::vector<Pass> passes;
    std::vector<DrawUniform> frame_uniforms;
    std::vector<Geometry*> retired_geometry;
    std::vector<Texture*> retired_textures;
    Pass* current = nullptr;
    bool scissor = false;
    Rml::Rectanglei scissor_rect;
    std::array<float, 16> transform{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    bool transformed = false;
    std::size_t draws = 0;

    ~Impl() {
        for (auto& target : targets) target.release();
        for (auto* g : retired_geometry) release(g);
        for (auto* t : retired_textures) release(t);
        if (white) release(white);
        if (uniform_group) wgpuBindGroupRelease(uniform_group);
        if (uniforms) wgpuBufferRelease(uniforms);
        for (auto* s : {sampler, down_sampler})
            if (s) wgpuSamplerRelease(s);
        for (auto* p : {pipeline_single, pipeline_multi, down})
            if (p) wgpuRenderPipelineRelease(p);
        for (auto* l : {uniform_layout, texture_layout})
            if (l) wgpuBindGroupLayoutRelease(l);
        if (queue) wgpuQueueRelease(queue);
    }

    static void release(Geometry* g) {
        if (g->vertices) wgpuBufferRelease(g->vertices);
        if (g->indices) wgpuBufferRelease(g->indices);
        delete g;
    }
    static void release(Texture* t) {
        if (t->group) wgpuBindGroupRelease(t->group);
        if (t->view) wgpuTextureViewRelease(t->view);
        delete t;
    }

    [[nodiscard]] WGPUBuffer buffer_with(const WGPUBufferUsage usage, const void* data, const std::uint64_t size) const {
        const std::uint64_t padded = (std::max<std::uint64_t>)((size + 3) & ~std::uint64_t{3}, 4);
        const WGPUBufferDescriptor descriptor{.usage = usage | WGPUBufferUsage_CopyDst, .size = padded};
        const auto buffer = wgpuDeviceCreateBuffer(device, &descriptor);
        if (!buffer) return nullptr;
        if (size == padded) {
            wgpuQueueWriteBuffer(queue, buffer, 0, data, size);
        } else {
            std::vector<std::uint8_t> bytes(padded, 0);
            std::memcpy(bytes.data(), data, size);
            wgpuQueueWriteBuffer(queue, buffer, 0, bytes.data(), padded);
        }
        return buffer;
    }

    [[nodiscard]] WGPUBindGroup texture_group(const WGPUTextureView view, const WGPUSampler with) const {
        std::array<WGPUBindGroupEntry, 2> entries{};
        entries[0].binding = 0;
        entries[0].textureView = view;
        entries[1].binding = 1;
        entries[1].sampler = with;
        const WGPUBindGroupDescriptor descriptor{.layout = texture_layout, .entryCount = entries.size(), .entries = entries.data()};
        return wgpuDeviceCreateBindGroup(device, &descriptor);
    }

    // A texture from premultiplied RGBA8 pixels.
    [[nodiscard]] Texture* make_texture(const std::uint32_t width, const std::uint32_t height, const std::vector<std::uint8_t>& pixels) const {
        auto uploaded = renderer::upload_rgba8_texture(device, {.width = width, .height = height, .pixels = &pixels}, "display texture",
                                                       image_format);
        if (!uploaded.ok()) return nullptr;
        auto* texture = new Texture;
        texture->texture = std::move(uploaded.texture);
        texture->view = wgpuTextureCreateView(texture->texture.get(), nullptr);
        texture->group = texture->view ? texture_group(texture->view, sampler) : nullptr;
        if (!texture->group) {
            release(texture);
            return nullptr;
        }
        return texture;
    }

    [[nodiscard]] WGPURenderPipeline make_pipeline(const WGPUShaderModule shader, const WGPUPipelineLayout layout,
                                                   const std::uint32_t samples) const {
        const std::array<WGPUVertexAttribute, 3> attributes{{
            {.format = WGPUVertexFormat_Float32x2, .offset = offsetof(Rml::Vertex, position), .shaderLocation = 0},
            {.format = WGPUVertexFormat_Unorm8x4, .offset = offsetof(Rml::Vertex, colour), .shaderLocation = 1},
            {.format = WGPUVertexFormat_Float32x2, .offset = offsetof(Rml::Vertex, tex_coord), .shaderLocation = 2},
        }};
        const WGPUVertexBufferLayout vertex_layout{
            .stepMode = WGPUVertexStepMode_Vertex,
            .arrayStride = sizeof(Rml::Vertex),
            .attributeCount = attributes.size(),
            .attributes = attributes.data(),
        };
        const WGPUBlendState premultiplied{
            .color = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One,
                      .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha},
            .alpha = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One,
                      .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha},
        };
        const WGPUColorTargetState target{.format = image_format, .blend = &premultiplied, .writeMask = WGPUColorWriteMask_All};
        const WGPUFragmentState fragment{.module = shader, .entryPoint = name_of("fs_main"), .targetCount = 1, .targets = &target};
        const WGPURenderPipelineDescriptor descriptor{
            .layout = layout,
            .vertex = {.module = shader, .entryPoint = name_of("vs_main"), .bufferCount = 1, .buffers = &vertex_layout},
            .primitive = {.topology = WGPUPrimitiveTopology_TriangleList},
            .multisample = {.count = samples, .mask = ~0u, .alphaToCoverageEnabled = false},
            .fragment = &fragment,
        };
        return wgpuDeviceCreateRenderPipeline(device, &descriptor);
    }

    // Room for `slots` draw uniforms (the bind group made again with it).
    bool reserve_uniforms(const std::uint64_t slots) {
        if (slots <= uniform_capacity && uniforms) return true;
        std::uint64_t capacity = (std::max<std::uint64_t>)(uniform_capacity, 256);
        while (capacity < slots) capacity *= 2;
        if (uniform_group) wgpuBindGroupRelease(uniform_group);
        if (uniforms) wgpuBufferRelease(uniforms);
        uniform_group = nullptr;
        const WGPUBufferDescriptor descriptor{.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = capacity * uniform_slot};
        uniforms = wgpuDeviceCreateBuffer(device, &descriptor);
        uniform_capacity = uniforms ? capacity : 0;
        if (!uniforms) return false;
        WGPUBindGroupEntry entry{};
        entry.binding = 0;
        entry.buffer = uniforms;
        entry.size = sizeof(DrawUniform);
        const WGPUBindGroupDescriptor group{.layout = uniform_layout, .entryCount = 1, .entries = &entry};
        uniform_group = wgpuDeviceCreateBindGroup(device, &group);
        return uniform_group != nullptr;
    }
};

RmlRender::RmlRender(const WGPUDevice device, ImageLoader loader) : impl_(std::make_unique<Impl>()) {
    auto& impl = *impl_;
    impl.device = device;
    impl.loader = std::move(loader);
    if (!device) return;
    impl.queue = wgpuDeviceGetQueue(device);

    WGPUBindGroupLayoutEntry uniform_entry{};
    uniform_entry.binding = 0;
    uniform_entry.visibility = WGPUShaderStage_Vertex;
    uniform_entry.buffer.type = WGPUBufferBindingType_Uniform;
    uniform_entry.buffer.hasDynamicOffset = true;
    uniform_entry.buffer.minBindingSize = sizeof(DrawUniform);
    const WGPUBindGroupLayoutDescriptor uniform_layout{.entryCount = 1, .entries = &uniform_entry};
    impl.uniform_layout = wgpuDeviceCreateBindGroupLayout(device, &uniform_layout);

    std::array<WGPUBindGroupLayoutEntry, 2> texture_entries{};
    texture_entries[0].binding = 0;
    texture_entries[0].visibility = WGPUShaderStage_Fragment;
    texture_entries[0].texture.sampleType = WGPUTextureSampleType_Float;
    texture_entries[0].texture.viewDimension = WGPUTextureViewDimension_2D;
    texture_entries[1].binding = 1;
    texture_entries[1].visibility = WGPUShaderStage_Fragment;
    texture_entries[1].sampler.type = WGPUSamplerBindingType_Filtering;
    const WGPUBindGroupLayoutDescriptor texture_layout{.entryCount = texture_entries.size(), .entries = texture_entries.data()};
    impl.texture_layout = wgpuDeviceCreateBindGroupLayout(device, &texture_layout);

    WGPUSamplerDescriptor sampler{};
    sampler.addressModeU = WGPUAddressMode_ClampToEdge;
    sampler.addressModeV = WGPUAddressMode_ClampToEdge;
    sampler.addressModeW = WGPUAddressMode_ClampToEdge;
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    sampler.mipmapFilter = WGPUMipmapFilterMode_Nearest;
    sampler.lodMaxClamp = 0.0f;
    sampler.maxAnisotropy = 1;
    impl.sampler = wgpuDeviceCreateSampler(device, &sampler);
    impl.down_sampler = wgpuDeviceCreateSampler(device, &sampler);

    const std::array<WGPUBindGroupLayout, 2> layouts{impl.uniform_layout, impl.texture_layout};
    const WGPUPipelineLayoutDescriptor pipeline_layout_descriptor{.bindGroupLayoutCount = layouts.size(), .bindGroupLayouts = layouts.data()};
    const auto pipeline_layout = wgpuDeviceCreatePipelineLayout(device, &pipeline_layout_descriptor);
    const auto shader = shader_module(device, draw_shader);
    if (shader && pipeline_layout) {
        impl.pipeline_single = impl.make_pipeline(shader, pipeline_layout, 1);
        impl.pipeline_multi = impl.make_pipeline(shader, pipeline_layout, 4);
    }
    if (shader) wgpuShaderModuleRelease(shader);
    if (pipeline_layout) wgpuPipelineLayoutRelease(pipeline_layout);

    const WGPUPipelineLayoutDescriptor down_layout_descriptor{.bindGroupLayoutCount = 1, .bindGroupLayouts = &impl.texture_layout};
    const auto down_layout = wgpuDeviceCreatePipelineLayout(device, &down_layout_descriptor);
    if (const auto down = shader_module(device, down_shader); down && down_layout) {
        const WGPUColorTargetState target{.format = image_format, .writeMask = WGPUColorWriteMask_All};
        const WGPUFragmentState fragment{.module = down, .entryPoint = name_of("fs_down"), .targetCount = 1, .targets = &target};
        const WGPURenderPipelineDescriptor pipeline{
            .layout = down_layout,
            .vertex = {.module = down, .entryPoint = name_of("vs_full")},
            .primitive = {.topology = WGPUPrimitiveTopology_TriangleList},
            .multisample = {.count = 1, .mask = ~0u, .alphaToCoverageEnabled = false},
            .fragment = &fragment,
        };
        impl.down = wgpuDeviceCreateRenderPipeline(device, &pipeline);
        wgpuShaderModuleRelease(down);
    }
    if (down_layout) wgpuPipelineLayoutRelease(down_layout);

    // The texture of untextured geometry: one white texel.
    if (impl.texture_layout && impl.sampler) impl.white = impl.make_texture(1, 1, std::vector<std::uint8_t>{255, 255, 255, 255});
}

RmlRender::~RmlRender() = default;

bool RmlRender::ready() const noexcept {
    return impl_->pipeline_single && impl_->pipeline_multi && impl_->down && impl_->white && impl_->queue;
}

std::uint32_t RmlRender::create_target(const std::uint32_t width, const std::uint32_t height, const std::uint32_t samples) {
    auto& impl = *impl_;
    if (!ready() || width == 0 || height == 0 || width > 4096 || height > 4096) return 0;
    Impl::Target target;
    target.width = width;
    target.height = height;
    target.samples = samples >= 2 ? 4u : 1u;
    target.levels = 1;
    for (std::uint32_t side = (std::max)(width, height); side > 1; side >>= 1) ++target.levels;
    const WGPUTextureDescriptor descriptor{
        .label = name_of("train display"),
        .usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
        .dimension = WGPUTextureDimension_2D,
        .size = {.width = width, .height = height, .depthOrArrayLayers = 1},
        .format = image_format,
        .mipLevelCount = target.levels,
        .sampleCount = 1,
    };
    target.texture = wgpuDeviceCreateTexture(impl.device, &descriptor);
    if (!target.texture) return 0;
    if (target.samples > 1) {
        const WGPUTextureDescriptor multi{
            .label = name_of("train display (multisampled)"),
            .usage = WGPUTextureUsage_RenderAttachment,
            .dimension = WGPUTextureDimension_2D,
            .size = {.width = width, .height = height, .depthOrArrayLayers = 1},
            .format = image_format,
            .mipLevelCount = 1,
            .sampleCount = 4,
        };
        target.multisampled = wgpuDeviceCreateTexture(impl.device, &multi);
        target.multisampled_view = target.multisampled ? wgpuTextureCreateView(target.multisampled, nullptr) : nullptr;
        if (!target.multisampled_view) {
            target.release();
            return 0;
        }
    }
    for (std::uint32_t level = 0; level < target.levels; ++level) {
        const WGPUTextureViewDescriptor view{
            .format = image_format,
            .dimension = WGPUTextureViewDimension_2D,
            .baseMipLevel = level,
            .mipLevelCount = 1,
            .baseArrayLayer = 0,
            .arrayLayerCount = 1,
            .aspect = WGPUTextureAspect_All,
        };
        target.level_views.push_back(wgpuTextureCreateView(target.texture, &view));
        target.down_groups.push_back(level == 0 ? nullptr : impl.texture_group(target.level_views[level - 1], impl.down_sampler));
    }
    target.view = wgpuTextureCreateView(target.texture, nullptr);
    if (!target.view) {
        target.release();
        return 0;
    }
    std::uint32_t id = 0;
    if (!impl.free_targets.empty()) {
        id = impl.free_targets.back();
        impl.free_targets.pop_back();
        impl.targets[id] = std::move(target);
    } else {
        id = static_cast<std::uint32_t>(impl.targets.size());
        impl.targets.push_back(std::move(target));
    }
    return id;
}

void RmlRender::release_target(const std::uint32_t id) {
    auto& impl = *impl_;
    if (id == 0 || id >= impl.targets.size() || !impl.targets[id].texture) return;
    // Not while a pass recorded for it waits.
    impl.passes.erase(std::remove_if(impl.passes.begin(), impl.passes.end(), [&](const Impl::Pass& p) { return p.target == id; }),
                      impl.passes.end());
    impl.targets[id].release();
    impl.free_targets.push_back(id);
}

WGPUTextureView RmlRender::target_view(const std::uint32_t id) const {
    const auto& impl = *impl_;
    return id != 0 && id < impl.targets.size() ? impl.targets[id].view : nullptr;
}

void RmlRender::begin(const std::uint32_t id) {
    auto& impl = *impl_;
    impl.passes.push_back({.target = id});
    impl.current = &impl.passes.back();
    impl.scissor = false;
    impl.transformed = false;
}

void RmlRender::end() { impl_->current = nullptr; }

std::size_t RmlRender::last_draws() const noexcept { return impl_->draws; }

void RmlRender::encode(const WGPUCommandEncoder encoder) {
    auto& impl = *impl_;
    impl.draws = 0;
    impl.current = nullptr;
    const auto finish = [&] {
        impl.passes.clear();
        impl.frame_uniforms.clear();
        for (auto* g : impl.retired_geometry) Impl::release(g);
        impl.retired_geometry.clear();
        for (auto* t : impl.retired_textures) Impl::release(t);
        impl.retired_textures.clear();
    };
    if (!ready() || impl.passes.empty() || !encoder) {
        finish();
        return;
    }
    if (!impl.frame_uniforms.empty()) {
        if (!impl.reserve_uniforms(impl.frame_uniforms.size())) {
            finish();
            return;
        }
        std::vector<std::uint8_t> bytes(impl.frame_uniforms.size() * uniform_slot, 0);
        for (std::size_t i = 0; i < impl.frame_uniforms.size(); ++i)
            std::memcpy(bytes.data() + i * uniform_slot, &impl.frame_uniforms[i], sizeof(DrawUniform));
        wgpuQueueWriteBuffer(impl.queue, impl.uniforms, 0, bytes.data(), bytes.size());
    }
    for (const auto& pass : impl.passes) {
        if (pass.target == 0 || pass.target >= impl.targets.size()) continue;
        const auto& target = impl.targets[pass.target];
        if (!target.texture) continue;
        const bool multi = target.samples > 1;
        WGPURenderPassColorAttachment colour{
            .view = multi ? target.multisampled_view : target.level_views[0],
            .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
            .resolveTarget = multi ? target.level_views[0] : nullptr,
            .loadOp = WGPULoadOp_Clear,
            .storeOp = multi ? WGPUStoreOp_Discard : WGPUStoreOp_Store,
            .clearValue = {0.0, 0.0, 0.0, 0.0},
        };
        const WGPURenderPassDescriptor descriptor{.colorAttachmentCount = 1, .colorAttachments = &colour};
        const auto encoded = wgpuCommandEncoderBeginRenderPass(encoder, &descriptor);
        wgpuRenderPassEncoderSetPipeline(encoded, multi ? impl.pipeline_multi : impl.pipeline_single);
        for (const auto& command : pass.commands) {
            if (!command.geometry || !command.geometry->vertices || !command.geometry->indices || command.geometry->index_count == 0)
                continue;
            const auto offset = static_cast<std::uint32_t>(command.uniform * uniform_slot);
            wgpuRenderPassEncoderSetBindGroup(encoded, 0, impl.uniform_group, 1, &offset);
            wgpuRenderPassEncoderSetBindGroup(encoded, 1, (command.texture ? command.texture : impl.white)->group, 0, nullptr);
            if (command.scissor) {
                const int x0 = std::clamp(command.rect.Left(), 0, static_cast<int>(target.width));
                const int y0 = std::clamp(command.rect.Top(), 0, static_cast<int>(target.height));
                const int x1 = std::clamp(command.rect.Left() + command.rect.Width(), x0, static_cast<int>(target.width));
                const int y1 = std::clamp(command.rect.Top() + command.rect.Height(), y0, static_cast<int>(target.height));
                if (x1 <= x0 || y1 <= y0) continue;
                wgpuRenderPassEncoderSetScissorRect(encoded, static_cast<std::uint32_t>(x0), static_cast<std::uint32_t>(y0),
                                                    static_cast<std::uint32_t>(x1 - x0), static_cast<std::uint32_t>(y1 - y0));
            } else {
                wgpuRenderPassEncoderSetScissorRect(encoded, 0, 0, target.width, target.height);
            }
            wgpuRenderPassEncoderSetVertexBuffer(encoded, 0, command.geometry->vertices, 0, WGPU_WHOLE_SIZE);
            wgpuRenderPassEncoderSetIndexBuffer(encoded, command.geometry->indices, WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE);
            wgpuRenderPassEncoderDrawIndexed(encoded, command.geometry->index_count, 1, 0, 0, 0);
            ++impl.draws;
        }
        wgpuRenderPassEncoderEnd(encoded);
        wgpuRenderPassEncoderRelease(encoded);
        // The mipmaps, each from the one above (seen from afar: no shimmer).
        WGPURenderPassColorAttachment level_colour{
            .depthSlice = WGPU_DEPTH_SLICE_UNDEFINED,
            .loadOp = WGPULoadOp_Clear,
            .storeOp = WGPUStoreOp_Store,
            .clearValue = {0.0, 0.0, 0.0, 0.0},
        };
        const WGPURenderPassDescriptor level_descriptor{.colorAttachmentCount = 1, .colorAttachments = &level_colour};
        for (std::uint32_t level = 1; level < target.levels; ++level) {
            level_colour.view = target.level_views[level];
            const auto down = wgpuCommandEncoderBeginRenderPass(encoder, &level_descriptor);
            wgpuRenderPassEncoderSetPipeline(down, impl.down);
            wgpuRenderPassEncoderSetBindGroup(down, 0, target.down_groups[level], 0, nullptr);
            wgpuRenderPassEncoderDraw(down, 3, 1, 0, 0);
            wgpuRenderPassEncoderEnd(down);
            wgpuRenderPassEncoderRelease(down);
        }
    }
    finish();
}

Rml::CompiledGeometryHandle RmlRender::CompileGeometry(const Rml::Span<const Rml::Vertex> vertices, const Rml::Span<const int> indices) {
    auto& impl = *impl_;
    if (!ready() || vertices.empty() || indices.empty()) return 0;
    auto* geometry = new Impl::Geometry;
    geometry->vertices = impl.buffer_with(WGPUBufferUsage_Vertex, vertices.data(), vertices.size() * sizeof(Rml::Vertex));
    geometry->indices = impl.buffer_with(WGPUBufferUsage_Index, indices.data(), indices.size() * sizeof(int));
    geometry->index_count = static_cast<std::uint32_t>(indices.size());
    if (!geometry->vertices || !geometry->indices) {
        Impl::release(geometry);
        return 0;
    }
    return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry);
}

void RmlRender::RenderGeometry(const Rml::CompiledGeometryHandle geometry, const Rml::Vector2f translation, const Rml::TextureHandle texture) {
    auto& impl = *impl_;
    if (!impl.current || geometry == 0 || impl.current->target >= impl.targets.size()) return;
    const auto& target = impl.targets[impl.current->target];
    if (!target.texture) return;
    // The image's projection: x right, y down in its pixels.
    const auto projection = Rml::Matrix4f::ProjectOrtho(0.0f, static_cast<float>(target.width), static_cast<float>(target.height), 0.0f,
                                                         -10000.0f, 10000.0f);
    Rml::Matrix4f matrix = projection;
    if (impl.transformed) {
        Rml::Matrix4f user;
        std::memcpy(user.data(), impl.transform.data(), sizeof(float) * 16);
        matrix = projection * user;
    }
    DrawUniform uniform;
    std::memcpy(uniform.transform.data(), matrix.data(), sizeof(float) * 16);
    uniform.translation = {translation.x, translation.y, 0.0f, 0.0f};
    impl.frame_uniforms.push_back(uniform);
    impl.current->commands.push_back({.geometry = reinterpret_cast<Impl::Geometry*>(geometry),
                                      .texture = reinterpret_cast<Impl::Texture*>(texture),
                                      .uniform = static_cast<std::uint32_t>(impl.frame_uniforms.size() - 1),
                                      .scissor = impl.scissor,
                                      .rect = impl.scissor_rect});
}

void RmlRender::ReleaseGeometry(const Rml::CompiledGeometryHandle geometry) {
    // After the frame's draws are encoded (one may still use it).
    if (geometry) impl_->retired_geometry.push_back(reinterpret_cast<Impl::Geometry*>(geometry));
}

Rml::TextureHandle RmlRender::LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) {
    auto& impl = *impl_;
    std::uint32_t width = 0, height = 0;
    std::vector<std::uint8_t> pixels;
    if (!impl.loader || !impl.loader(source, width, height, pixels) || width == 0 || height == 0
        || pixels.size() != static_cast<std::size_t>(width) * height * 4)
        return 0;
    // Straight alpha to premultiplied, as RmlUi blends.
    for (std::size_t i = 0; i < pixels.size(); i += 4) {
        const unsigned a = pixels[i + 3];
        for (std::size_t c = 0; c < 3; ++c) pixels[i + c] = static_cast<std::uint8_t>((pixels[i + c] * a + 127) / 255);
    }
    auto* texture = impl.make_texture(width, height, pixels);
    if (!texture) return 0;
    texture_dimensions = {static_cast<int>(width), static_cast<int>(height)};
    return reinterpret_cast<Rml::TextureHandle>(texture);
}

Rml::TextureHandle RmlRender::GenerateTexture(const Rml::Span<const Rml::byte> source, const Rml::Vector2i source_dimensions) {
    auto& impl = *impl_;
    if (!ready() || source_dimensions.x <= 0 || source_dimensions.y <= 0
        || source.size() != static_cast<std::size_t>(source_dimensions.x) * static_cast<std::size_t>(source_dimensions.y) * 4)
        return 0;
    const std::vector<std::uint8_t> pixels(source.begin(), source.end()); // premultiplied already (RmlUi 6)
    auto* texture = impl.make_texture(static_cast<std::uint32_t>(source_dimensions.x), static_cast<std::uint32_t>(source_dimensions.y), pixels);
    return reinterpret_cast<Rml::TextureHandle>(texture);
}

void RmlRender::ReleaseTexture(const Rml::TextureHandle texture) {
    if (texture) impl_->retired_textures.push_back(reinterpret_cast<Impl::Texture*>(texture));
}

void RmlRender::EnableScissorRegion(const bool enable) { impl_->scissor = enable; }

void RmlRender::SetScissorRegion(const Rml::Rectanglei region) { impl_->scissor_rect = region; }

void RmlRender::SetTransform(const Rml::Matrix4f* transform) {
    auto& impl = *impl_;
    impl.transformed = transform != nullptr;
    if (transform) std::memcpy(impl.transform.data(), transform->data(), sizeof(float) * 16);
}

} // namespace openrts::viewer
#endif
