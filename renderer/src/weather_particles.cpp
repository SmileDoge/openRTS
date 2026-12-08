#include <openrts/renderer/weather_particles.hpp>

#ifdef OPENRTS_HAS_WGPU
#include <openrts/renderer/depth.hpp>
#include <openrts/renderer/gpu_pass_timer.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <glm/geometric.hpp>
#include "shader_code.hpp"

namespace openrts::renderer {

namespace {

struct Uniform {
    glm::mat4 view_projection;
    glm::mat4 view;
    float eye[4];      // xyz the eye, w the time
    float flow[4];     // xyz the wind (m/s, world), w 1: snow
    float eye_vel[4];  // xyz the camera's velocity, w the projection's y scale
    float light[4];    // rgb the light (display), a 1: the frame is linear
    float params[4];   // x the box's half width, y its half height, z the count, w the viewport's height
    glm::mat4 to_room;
    float room_lower[4]; // w 1: there is a room
    float room_upper[4];
    float origin[4];     // the origin's shift, within the box
    // Each lamp: apex and reach, axis and the tangent of its half angle, colour.
    float lamps[WeatherParticles::max_lamps][3][4];
    float lamp_count[4];
    float mode[4]; // x 1: snow in the wind's eddies (the flakes kept)
};

// weather_flow.wgsl's Flow.
struct FlowUniform {
    float eye[4];
    float wind[4];
    float box[4];
    float shift[4];
    float large[4];
    float small[4];
    float gusts[4];
    float origin[4];
};

WGPUStringView name(const char* text) {
    return {text, std::strlen(text)};
}

// The eddies' noise texture: its side, texels (1 m each for the large ones).
constexpr std::uint32_t eddy_size = 32;
// The noise's eddies kept at 1/2.5 in 8 bits (weather_flow.wgsl's eddy_scale).
constexpr float eddy_scale = 2.5f;
// Where the noise repeats, m: the gusts' 64 m (the large eddies 32, the
// small 8): offsets and the origin kept within it.
constexpr double eddy_repeat = 64.0;

// The box round the eye, half its width and height (m): snow's or rain's.
glm::vec2 box_half(const bool snow) {
    const float wide = std::clamp(precipitation_reach(), 18.0f, 60.0f) / 18.0f;
    return {(snow ? 18.0f : 22.0f) * wide, (snow ? 10.0f : 14.0f) * std::sqrt(wide)};
}

// A gradient noise repeating every `period` lattice cells (Perlin's: a
// random unit gradient at each corner, a quintic blend between).
struct PeriodicNoise {
    std::uint32_t period = 4;
    std::uint32_t seed = 1;

    [[nodiscard]] glm::vec3 gradient(const std::int64_t x, const std::int64_t y, const std::int64_t z) const {
        const auto wrap = [&](const std::int64_t v) {
            const auto p = static_cast<std::int64_t>(period);
            return static_cast<std::uint32_t>(((v % p) + p) % p);
        };
        std::uint32_t h = wrap(x) * 73856093u ^ wrap(y) * 19349663u ^ wrap(z) * 83492791u ^ seed * 2654435761u;
        glm::vec3 g;
        for (int k = 0; k < 3; ++k) {
            h = (h ^ (h >> 16)) * 2246822519u;
            h = (h ^ (h >> 13)) * 3266489917u;
            h ^= h >> 16;
            g[k] = static_cast<float>(h & 0xFFFFFFu) / 8388608.0f - 1.0f;
        }
        const float l = glm::length(g);
        return l > 1e-6f ? g / l : glm::vec3{1.0f, 0.0f, 0.0f};
    }

    [[nodiscard]] float at(const glm::vec3& p) const {
        const glm::vec3 base = glm::floor(p);
        const glm::vec3 f = p - base;
        const glm::vec3 s = f * f * f * (f * (f * 6.0f - 15.0f) + 10.0f);
        float corners[8];
        for (int c = 0; c < 8; ++c) {
            const glm::vec3 o{static_cast<float>(c & 1), static_cast<float>((c >> 1) & 1), static_cast<float>((c >> 2) & 1)};
            const auto g = gradient(static_cast<std::int64_t>(base.x + o.x), static_cast<std::int64_t>(base.y + o.y),
                                    static_cast<std::int64_t>(base.z + o.z));
            corners[c] = glm::dot(g, f - o);
        }
        const auto mix = [](const float a, const float b, const float t) { return a + (b - a) * t; };
        const float x00 = mix(corners[0], corners[1], s.x), x10 = mix(corners[2], corners[3], s.x);
        const float x01 = mix(corners[4], corners[5], s.x), x11 = mix(corners[6], corners[7], s.x);
        return mix(mix(x00, x10, s.y), mix(x01, x11, s.y), s.z);
    }
};

} // namespace

std::vector<glm::vec4> eddy_noise(const std::uint32_t size) {
    std::vector<glm::vec4> out;
    if (size < 4) return out;
    const std::size_t n = static_cast<std::size_t>(size) * size * size;
    // The air's potential: three noises, 4 cells a repeat (eddies some 8
    // texels across); the gusts' one coarser, 2 cells.
    constexpr std::uint32_t cells = 4;
    const PeriodicNoise psi[3] = {{cells, 11u}, {cells, 23u}, {cells, 37u}};
    const PeriodicNoise gusts{2u, 51u};
    const auto index = [&](const std::uint32_t x, const std::uint32_t y, const std::uint32_t z) {
        return (static_cast<std::size_t>(z) * size + y) * size + x;
    };
    std::vector<glm::vec3> potential(n);
    for (std::uint32_t z = 0; z < size; ++z)
        for (std::uint32_t y = 0; y < size; ++y)
            for (std::uint32_t x = 0; x < size; ++x) {
                const glm::vec3 q = (glm::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} + 0.5f)
                    * (static_cast<float>(cells) / static_cast<float>(size));
                potential[index(x, y, z)] = {psi[0].at(q), psi[1].at(q), psi[2].at(q)};
            }
    // Its curl by central differences on the repeating grid: no divergence
    // (the same differences taken again cancel).
    out.resize(n);
    double square = 0.0;
    float gust_most = 1e-6f;
    for (std::uint32_t z = 0; z < size; ++z)
        for (std::uint32_t y = 0; y < size; ++y)
            for (std::uint32_t x = 0; x < size; ++x) {
                const auto at = [&](const std::uint32_t i, const std::uint32_t j, const std::uint32_t k) {
                    return potential[index(i % size, j % size, k % size)];
                };
                const glm::vec3 dx = (at(x + 1, y, z) - at(x + size - 1, y, z)) * 0.5f;
                const glm::vec3 dy = (at(x, y + 1, z) - at(x, y + size - 1, z)) * 0.5f;
                const glm::vec3 dz = (at(x, y, z + 1) - at(x, y, z + size - 1)) * 0.5f;
                const glm::vec3 curl{dy.z - dz.y, dz.x - dx.z, dx.y - dy.x};
                square += glm::dot(curl, curl);
                const glm::vec3 q = (glm::vec3{static_cast<float>(x), static_cast<float>(y), static_cast<float>(z)} + 0.5f)
                    * (2.0f / static_cast<float>(size));
                const float g = gusts.at(q);
                gust_most = (std::max)(gust_most, std::abs(g));
                out[index(x, y, z)] = {curl, g};
            }
    const float rms = static_cast<float>(std::sqrt(square / static_cast<double>(n)));
    for (auto& v : out) {
        if (rms > 1e-9f) v = {glm::vec3{v} / rms, v.w};
        v.w /= gust_most;
    }
    return out;
}

namespace {

std::int8_t snorm8(const float v) {
    return static_cast<std::int8_t>(std::lround(std::clamp(v, -1.0f, 1.0f) * 127.0f));
}

} // namespace

struct WeatherParticleRenderer::Impl {
    WGPUDevice device = nullptr;
    WGPUBindGroupLayout layout = nullptr;
    WGPUBuffer uniform = nullptr;
    WGPUBindGroup group = nullptr;
    WGPURenderPipeline pipeline = nullptr;
    WGPURenderPipeline mask_pipeline = nullptr; // render_mask: R8, one sample
    WGPURenderPipeline single_pipeline = nullptr; // render(..., single_sample): over an upscaler's output
    std::uint32_t drawn = 0;                    // render()'s particles this frame
    // Snow in the wind's eddies: the flakes kept (two vec4 each; a small
    // one bound while there are none), the noise, the pass moving them.
    WGPUBuffer flakes = nullptr;
    std::uint32_t capacity = 0; // flakes the buffer holds
    WGPUBuffer no_flakes = nullptr;
    WGPUBuffer flow_uniform = nullptr;
    WGPUBindGroupLayout flow_layout = nullptr;
    WGPUComputePipeline flow_pipeline = nullptr;
    WGPUBindGroup flow_group = nullptr;
    WGPUTexture noise = nullptr;
    WGPUTextureView noise_view = nullptr;
    WGPUSampler noise_sampler = nullptr;
    bool flowing = false; // update() moved them: render() draws them
    bool has_last = false;
    float last_time = 0.0f;
    glm::dvec3 last_origin{0.0};
    // Where the eddies have been carried (m, within eddy_repeat).
    glm::dvec3 large_carried{0.0}, small_carried{0.0}, gusts_carried{0.0};

    // The drawing's bindings: the uniform and the flakes (or none).
    void bind() {
        if (group) wgpuBindGroupRelease(group);
        group = nullptr;
        std::array<WGPUBindGroupEntry, 2> bound{};
        bound[0].binding = 0;
        bound[0].buffer = uniform;
        bound[0].size = sizeof(Uniform);
        bound[1].binding = 1;
        bound[1].buffer = flakes ? flakes : no_flakes;
        bound[1].size = flakes ? static_cast<std::uint64_t>(capacity) * 32u : 32u;
        const WGPUBindGroupDescriptor descriptor{.layout = layout, .entryCount = bound.size(), .entries = bound.data()};
        group = wgpuDeviceCreateBindGroup(device, &descriptor);
        if (flow_group) wgpuBindGroupRelease(flow_group);
        flow_group = nullptr;
        if (!flakes || !flow_layout || !noise_view || !noise_sampler) return;
        std::array<WGPUBindGroupEntry, 4> flow{};
        flow[0].binding = 0;
        flow[0].buffer = flow_uniform;
        flow[0].size = sizeof(FlowUniform);
        flow[1].binding = 1;
        flow[1].buffer = flakes;
        flow[1].size = static_cast<std::uint64_t>(capacity) * 32u;
        flow[2].binding = 2;
        flow[2].textureView = noise_view;
        flow[3].binding = 3;
        flow[3].sampler = noise_sampler;
        const WGPUBindGroupDescriptor flow_descriptor{.layout = flow_layout, .entryCount = flow.size(), .entries = flow.data()};
        flow_group = wgpuDeviceCreateBindGroup(device, &flow_descriptor);
    }

    ~Impl() {
        if (flow_group) wgpuBindGroupRelease(flow_group);
        if (flow_pipeline) wgpuComputePipelineRelease(flow_pipeline);
        if (flow_layout) wgpuBindGroupLayoutRelease(flow_layout);
        if (flow_uniform) wgpuBufferRelease(flow_uniform);
        if (flakes) wgpuBufferRelease(flakes);
        if (no_flakes) wgpuBufferRelease(no_flakes);
        if (noise_sampler) wgpuSamplerRelease(noise_sampler);
        if (noise_view) wgpuTextureViewRelease(noise_view);
        if (noise) wgpuTextureRelease(noise);
        if (mask_pipeline) wgpuRenderPipelineRelease(mask_pipeline);
        if (single_pipeline) wgpuRenderPipelineRelease(single_pipeline);
        if (pipeline) wgpuRenderPipelineRelease(pipeline);
        if (group) wgpuBindGroupRelease(group);
        if (uniform) wgpuBufferRelease(uniform);
        if (layout) wgpuBindGroupLayoutRelease(layout);
    }
};

std::uint32_t WeatherParticleRenderer::count(const float amount, const bool snow) noexcept {
    // A blizzard (snow past 2) thickens fast: 3 is 300 000 flakes.
    const float a = std::clamp(amount, 0.0f, snow ? 3.0f : 2.0f);
    float n = (snow ? 40000.0f : 60000.0f) * a * (snow && a > 2.0f ? 1.0f + 1.5f * (a - 2.0f) : 1.0f);
    // The box grows with the reach: as many more as its volume (the
    // density kept), at most 1.2 million.
    const float wide = std::clamp(precipitation_reach(), 18.0f, 60.0f) / 18.0f;
    n *= wide * wide * std::sqrt(wide);
    return static_cast<std::uint32_t>((std::min)(n, 1200000.0f));
}

WeatherParticleRenderer::WeatherParticleRenderer(const WGPUDevice device, const WGPUTextureFormat target_format)
    : impl_(std::make_unique<Impl>()) {
    auto& impl = *impl_;
    impl.device = device;
    std::array<WGPUBindGroupLayoutEntry, 2> entries{};
    entries[0].binding = 0;
    entries[0].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    entries[0].buffer.type = WGPUBufferBindingType_Uniform;
    entries[0].buffer.minBindingSize = sizeof(Uniform);
    entries[1].binding = 1;
    entries[1].visibility = WGPUShaderStage_Vertex;
    entries[1].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
    entries[1].buffer.minBindingSize = 32;
    const WGPUBindGroupLayoutDescriptor layout_descriptor{.entryCount = entries.size(), .entries = entries.data()};
    impl.layout = wgpuDeviceCreateBindGroupLayout(device, &layout_descriptor);
    const WGPUBufferDescriptor buffer{.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = sizeof(Uniform)};
    impl.uniform = wgpuDeviceCreateBuffer(device, &buffer);
    const WGPUBufferDescriptor none{.usage = WGPUBufferUsage_Storage, .size = 32};
    impl.no_flakes = wgpuDeviceCreateBuffer(device, &none);
    impl.bind();

    // Snow in the wind's eddies: its pass, its noise.
    {
        const WGPUBufferDescriptor flow_buffer{.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, .size = sizeof(FlowUniform)};
        impl.flow_uniform = wgpuDeviceCreateBuffer(device, &flow_buffer);
        std::array<WGPUBindGroupLayoutEntry, 4> flow{};
        flow[0].binding = 0;
        flow[0].visibility = WGPUShaderStage_Compute;
        flow[0].buffer.type = WGPUBufferBindingType_Uniform;
        flow[0].buffer.minBindingSize = sizeof(FlowUniform);
        flow[1].binding = 1;
        flow[1].visibility = WGPUShaderStage_Compute;
        flow[1].buffer.type = WGPUBufferBindingType_Storage;
        flow[1].buffer.minBindingSize = 32;
        flow[2].binding = 2;
        flow[2].visibility = WGPUShaderStage_Compute;
        flow[2].texture.sampleType = WGPUTextureSampleType_Float;
        flow[2].texture.viewDimension = WGPUTextureViewDimension_3D;
        flow[3].binding = 3;
        flow[3].visibility = WGPUShaderStage_Compute;
        flow[3].sampler.type = WGPUSamplerBindingType_Filtering;
        const WGPUBindGroupLayoutDescriptor flow_layout{.entryCount = flow.size(), .entries = flow.data()};
        impl.flow_layout = wgpuDeviceCreateBindGroupLayout(device, &flow_layout);
        const WGPUShaderSourceWGSL flow_source{.chain = {.sType = WGPUSType_ShaderSourceWGSL}, .code = name(detail::shader_code("world/weather_flow"))};
        const WGPUShaderModuleDescriptor flow_module_descriptor{.nextInChain = &flow_source.chain};
        const auto flow_module = wgpuDeviceCreateShaderModule(device, &flow_module_descriptor);
        const WGPUPipelineLayoutDescriptor flow_pipeline_layout_descriptor{.bindGroupLayoutCount = 1, .bindGroupLayouts = &impl.flow_layout};
        const auto flow_pipeline_layout = wgpuDeviceCreatePipelineLayout(device, &flow_pipeline_layout_descriptor);
        const WGPUComputePipelineDescriptor flow_descriptor{.layout = flow_pipeline_layout, .compute = {.module = flow_module, .entryPoint = name("cs_main")}};
        impl.flow_pipeline = wgpuDeviceCreateComputePipeline(device, &flow_descriptor);
        wgpuPipelineLayoutRelease(flow_pipeline_layout);
        wgpuShaderModuleRelease(flow_module);

        const WGPUTextureDescriptor texture{
            .label = name("snow-eddies"),
            .usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
            .dimension = WGPUTextureDimension_3D,
            .size = {.width = eddy_size, .height = eddy_size, .depthOrArrayLayers = eddy_size},
            .format = WGPUTextureFormat_RGBA8Snorm,
            .mipLevelCount = 1,
            .sampleCount = 1,
        };
        impl.noise = wgpuDeviceCreateTexture(device, &texture);
        if (impl.noise) {
            const auto field = eddy_noise(eddy_size);
            std::vector<std::int8_t> bytes(field.size() * 4);
            for (std::size_t i = 0; i < field.size(); ++i) {
                for (int k = 0; k < 3; ++k) bytes[i * 4 + static_cast<std::size_t>(k)] = snorm8(field[i][k] / eddy_scale);
                bytes[i * 4 + 3] = snorm8(field[i].w);
            }
            const auto queue = wgpuDeviceGetQueue(device);
            const WGPUTexelCopyTextureInfo target{.texture = impl.noise, .mipLevel = 0, .origin = {}, .aspect = WGPUTextureAspect_All};
            const WGPUTexelCopyBufferLayout layout{.offset = 0, .bytesPerRow = eddy_size * 4u, .rowsPerImage = eddy_size};
            const WGPUExtent3D extent{.width = eddy_size, .height = eddy_size, .depthOrArrayLayers = eddy_size};
            wgpuQueueWriteTexture(queue, &target, bytes.data(), bytes.size(), &layout, &extent);
            wgpuQueueRelease(queue);
            impl.noise_view = wgpuTextureCreateView(impl.noise, nullptr);
        }
        const WGPUSamplerDescriptor sampler{
            .addressModeU = WGPUAddressMode_Repeat,
            .addressModeV = WGPUAddressMode_Repeat,
            .addressModeW = WGPUAddressMode_Repeat,
            .magFilter = WGPUFilterMode_Linear,
            .minFilter = WGPUFilterMode_Linear,
            .mipmapFilter = WGPUMipmapFilterMode_Nearest,
            .lodMaxClamp = 1.0f,
            .maxAnisotropy = 1,
        };
        impl.noise_sampler = wgpuDeviceCreateSampler(device, &sampler);
    }

    const WGPUShaderSourceWGSL source{.chain = {.sType = WGPUSType_ShaderSourceWGSL}, .code = name(detail::shader_code("world/weather_particles"))};
    const WGPUShaderModuleDescriptor shader_descriptor{.nextInChain = &source.chain};
    const auto module = wgpuDeviceCreateShaderModule(device, &shader_descriptor);
    const WGPUPipelineLayoutDescriptor pipeline_layout_descriptor{.bindGroupLayoutCount = 1, .bindGroupLayouts = &impl.layout};
    const auto pipeline_layout = wgpuDeviceCreatePipelineLayout(device, &pipeline_layout_descriptor);
    constexpr WGPUStencilFaceState keep{
        .compare = WGPUCompareFunction_Always,
        .failOp = WGPUStencilOperation_Keep,
        .depthFailOp = WGPUStencilOperation_Keep,
        .passOp = WGPUStencilOperation_Keep,
    };
    const WGPUDepthStencilState depth{
        .format = depth_format,
        .depthWriteEnabled = WGPUOptionalBool_False,
        .depthCompare = depth_nearer_or_equal,
        .stencilFront = keep,
        .stencilBack = keep,
        .stencilReadMask = ~0u,
        .stencilWriteMask = ~0u,
    };
    const WGPUBlendState over{
        .color = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_One, .dstFactor = WGPUBlendFactor_OneMinusSrcAlpha},
        .alpha = {.operation = WGPUBlendOperation_Add, .srcFactor = WGPUBlendFactor_Zero, .dstFactor = WGPUBlendFactor_One},
    };
    const WGPUColorTargetState target{.format = target_format, .blend = &over, .writeMask = WGPUColorWriteMask_All};
    const WGPUFragmentState fragment{.module = module, .entryPoint = name("fs_main"), .targetCount = 1, .targets = &target};
    const WGPURenderPipelineDescriptor descriptor{
        .layout = pipeline_layout,
        .vertex = {.module = module, .entryPoint = name("vs_main")},
        .primitive = {.topology = WGPUPrimitiveTopology_TriangleList},
        .depthStencil = &depth,
        .multisample = scene_multisample(),
        .fragment = &fragment,
    };
    impl.pipeline = wgpuDeviceCreateRenderPipeline(device, &descriptor);
    // The mask: the most a pixel's drops cover, over the camera's depth
    // pre-pass (one sample).
    const WGPUBlendState most{
        .color = {.operation = WGPUBlendOperation_Max, .srcFactor = WGPUBlendFactor_One, .dstFactor = WGPUBlendFactor_One},
        .alpha = {.operation = WGPUBlendOperation_Max, .srcFactor = WGPUBlendFactor_One, .dstFactor = WGPUBlendFactor_One},
    };
    const WGPUColorTargetState mask_target{.format = WGPUTextureFormat_R8Unorm, .blend = &most, .writeMask = WGPUColorWriteMask_All};
    const WGPUFragmentState mask_fragment{.module = module, .entryPoint = name("fs_mask"), .targetCount = 1, .targets = &mask_target};
    WGPURenderPipelineDescriptor mask_descriptor = descriptor;
    mask_descriptor.multisample = {.count = 1, .mask = ~0u};
    mask_descriptor.fragment = &mask_fragment;
    impl.mask_pipeline = wgpuDeviceCreateRenderPipeline(device, &mask_descriptor);
    // Over DLAA's output (one sample) against the camera's depth pre-pass.
    WGPURenderPipelineDescriptor single_descriptor = descriptor;
    single_descriptor.multisample = {.count = 1, .mask = ~0u};
    impl.single_pipeline = wgpuDeviceCreateRenderPipeline(device, &single_descriptor);
    wgpuPipelineLayoutRelease(pipeline_layout);
    wgpuShaderModuleRelease(module);
}

WeatherParticleRenderer::~WeatherParticleRenderer() = default;

bool WeatherParticleRenderer::ready() const noexcept {
    return impl_->pipeline && impl_->group;
}

void WeatherParticleRenderer::update(const WGPUCommandEncoder encoder, const WeatherParticles& weather) {
    auto& impl = *impl_;
    const auto n = count(weather.amount, true);
    if (!weather.snow || !weather.eddies || n == 0 || !impl.flow_pipeline || !impl.noise_view || !impl.noise_sampler) {
        impl.flowing = false;
        impl.has_last = false;
        return;
    }
    if (n > impl.capacity) {
        // Room for more (a blizzard, a wider reach): new flakes, all made again.
        const std::uint32_t capacity = (n + 65535u) / 65536u * 65536u;
        const WGPUBufferDescriptor descriptor{.label = name("snow-flakes"), .usage = WGPUBufferUsage_Storage,
                                              .size = static_cast<std::uint64_t>(capacity) * 32u};
        const auto flakes = wgpuDeviceCreateBuffer(impl.device, &descriptor);
        if (!flakes) {
            impl.flowing = false;
            return;
        }
        if (impl.flakes) wgpuBufferRelease(impl.flakes);
        impl.flakes = flakes;
        impl.capacity = capacity;
        impl.bind();
    }
    if (!impl.flow_group) {
        impl.flowing = false;
        return;
    }
    // The step: the clock since the last (none the first time or after a pause).
    const float step = impl.has_last ? std::clamp(weather.time - impl.last_time, 0.0f, 0.1f) : 0.0f;
    const glm::dvec3 shift = impl.has_last ? weather.origin_shift - impl.last_origin : glm::dvec3{0.0};
    impl.last_time = weather.time;
    impl.last_origin = weather.origin_shift;
    impl.has_last = true;

    // The air: the wind, gusts of up to 45 % with it, eddies the stronger
    // the stronger it blows (still some in a calm), each carried by it and
    // drifting a little on its own so they change.
    const glm::dvec3 wind{weather.wind};
    const double speed = glm::length(wind);
    const auto carry = [&](glm::dvec3& carried, const glm::dvec3& own) {
        carried += (wind + own) * static_cast<double>(step);
        for (int k = 0; k < 3; ++k) carried[k] = std::fmod(carried[k], eddy_repeat);
    };
    carry(impl.large_carried, {0.13, 0.21, -0.17});
    carry(impl.small_carried, {-0.31, 0.11, 0.27});
    carry(impl.gusts_carried, {0.0, 0.0, 0.0});
    const auto half = box_half(true);
    FlowUniform u{};
    const auto put = [](float (&to)[4], const glm::dvec3& v, const double w) {
        to[0] = static_cast<float>(v.x);
        to[1] = static_cast<float>(v.y);
        to[2] = static_cast<float>(v.z);
        to[3] = static_cast<float>(w);
    };
    put(u.eye, glm::dvec3{weather.eye}, step);
    put(u.wind, wind, weather.time);
    put(u.box, {half.x, half.y, half.x}, n);
    put(u.shift, shift, 0.0);
    put(u.large, impl.large_carried, 0.3 + 0.25 * speed);
    put(u.small, impl.small_carried, 0.15 + 0.1 * speed);
    put(u.gusts, impl.gusts_carried, 0.45 * std::clamp(speed / 3.0, 0.0, 1.0));
    put(u.origin, {std::fmod(weather.origin_shift.x, eddy_repeat), std::fmod(weather.origin_shift.y, eddy_repeat),
                   std::fmod(weather.origin_shift.z, eddy_repeat)}, 0.0);
    const auto queue = wgpuDeviceGetQueue(impl.device);
    if (!queue) return;
    wgpuQueueWriteBuffer(queue, impl.flow_uniform, 0, &u, sizeof(u));
    wgpuQueueRelease(queue);
    const auto timestamps = compute_pass_timestamps(GpuPass::snow_eddies);
    const WGPUComputePassDescriptor descriptor{.label = name("snow-eddies"), .timestampWrites = timestamps ? &*timestamps : nullptr};
    const auto pass = wgpuCommandEncoderBeginComputePass(encoder, &descriptor);
    wgpuComputePassEncoderSetPipeline(pass, impl.flow_pipeline);
    wgpuComputePassEncoderSetBindGroup(pass, 0, impl.flow_group, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass, (n + 63u) / 64u, 1, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    impl.flowing = true;
}

void WeatherParticleRenderer::render(const WGPURenderPassEncoder pass, const glm::mat4& projection, const glm::mat4& view,
                                     const WeatherParticles& weather, const bool single_sample) {
    auto& impl = *impl_;
    const auto n = count(weather.amount, weather.snow);
    impl.drawn = 0;
    if (!ready() || n == 0 || weather.viewport_height <= 0.0f) return;
    Uniform u{};
    u.view_projection = projection * view;
    u.view = view;
    u.eye[0] = weather.eye.x;
    u.eye[1] = weather.eye.y;
    u.eye[2] = weather.eye.z;
    u.eye[3] = weather.time;
    u.flow[0] = weather.wind.x;
    u.flow[1] = weather.wind.y;
    u.flow[2] = weather.wind.z;
    u.flow[3] = weather.snow ? 1.0f : 0.0f;
    u.eye_vel[0] = weather.eye_velocity.x;
    u.eye_vel[1] = weather.eye_velocity.y;
    u.eye_vel[2] = weather.eye_velocity.z;
    u.eye_vel[3] = projection[1][1];
    for (int k = 0; k < 3; ++k) u.light[k] = std::clamp(weather.light[k], 0.0f, 1.0f);
    u.light[3] = frame_linear() ? 1.0f : 0.0f;
    const auto half = box_half(weather.snow);
    u.params[0] = half.x;
    u.params[1] = half.y;
    // Snow in the wind's eddies: the flakes as update() moved them.
    u.mode[0] = weather.snow && weather.eddies && impl.flowing && n <= impl.capacity ? 1.0f : 0.0f;
    // The viewport's aspect (projection's x over y scale, inverted).
    u.params[2] = projection[0][0] != 0.0f ? projection[1][1] / projection[0][0] : 1.0f;
    u.params[3] = weather.viewport_height;
    u.to_room = weather.to_room;
    {
        const double box[3] = {2.0 * u.params[0], 2.0 * u.params[1], 2.0 * u.params[0]};
        for (int k = 0; k < 3; ++k) u.origin[k] = static_cast<float>(std::fmod(weather.origin_shift[k], box[k]));
    }
    if (weather.has_room) {
        for (int k = 0; k < 3; ++k) {
            u.room_lower[k] = weather.room_lower[k];
            u.room_upper[k] = weather.room_upper[k];
        }
        u.room_lower[3] = 1.0f;
    }
    const auto lamps = (std::min)(weather.lamp_count, WeatherParticles::max_lamps);
    for (std::size_t i = 0; i < lamps; ++i) {
        const auto& l = weather.lamps[i];
        const glm::vec4 rows[3] = {{l.cone.apex, l.cone.reach}, {l.cone.axis, l.cone.tangent}, {l.colour, 1.0f}};
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k) u.lamps[i][r][k] = rows[r][k];
    }
    u.lamp_count[0] = static_cast<float>(lamps);
    const auto queue = wgpuDeviceGetQueue(impl.device);
    if (!queue) return;
    wgpuQueueWriteBuffer(queue, impl.uniform, 0, &u, sizeof(u));
    wgpuQueueRelease(queue);
    const auto pipeline = single_sample ? impl.single_pipeline : impl.pipeline;
    if (!pipeline) return;
    wgpuRenderPassEncoderSetPipeline(pass, pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, impl.group, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, n * 6u, 1, 0, 0);
    impl.drawn = n;
}

bool WeatherParticleRenderer::render_mask(const WGPURenderPassEncoder pass) {
    auto& impl = *impl_;
    if (!impl.mask_pipeline || impl.drawn == 0) return false;
    wgpuRenderPassEncoderSetPipeline(pass, impl.mask_pipeline);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, impl.group, 0, nullptr);
    wgpuRenderPassEncoderDraw(pass, impl.drawn * 6u, 1, 0, 0);
    impl.drawn = 0;
    return true;
}

} // namespace openrts::renderer
#endif
