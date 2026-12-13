#include "train_displays.hpp"

#if defined(OPENRTS_HAS_WGPU) && defined(OPENRTS_HAS_RMLUI)
#include "rml_render.hpp"
#include "ui_text.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unordered_map>
#include <unordered_set>

#include <RmlUi/Core.h>
#include <openrts/assets/texture.hpp>
#include <openrts/formats/shape_override.hpp>
#include <openrts/renderer/model_assets.hpp>

namespace openrts::viewer {
namespace {

using ui::tr;
using ui::trf;

[[nodiscard]] std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// A path of the operating system's (a font of Windows'), not of the game's.
[[nodiscard]] bool system_path(const std::string& path) {
    return path.size() > 2 && path[1] == ':' && (path[2] == '/' || path[2] == '\\');
}

// A value's start text: a number when it reads whole as one.
[[nodiscard]] DisplayValue start_value(const std::string& text) {
    DisplayValue value{.text = text};
    if (!text.empty()) {
        char* end = nullptr;
        const double figure = std::strtod(text.c_str(), &end);
        if (end && *end == '\0') {
            value.number = true;
            value.figure = figure;
        }
    }
    return value;
}

void put(Rml::Variant& variant, const DisplayValue& value) {
    if (value.number) {
        variant = value.figure;
    } else {
        variant = Rml::String(value.text);
    }
}

[[nodiscard]] bool same(const DisplayValue& a, const DisplayValue& b) {
    return a.number == b.number && (a.number ? a.figure == b.figure : a.text == b.text);
}

// RmlUi's clock and its messages (to the journal, the first ones).
class SystemInterface final : public Rml::SystemInterface {
public:
    double GetElapsedTime() override {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
    }
    bool LogMessage(const Rml::Log::Type type, const Rml::String& message) override {
        if (type == Rml::Log::LT_DEBUG || type == Rml::Log::LT_INFO) return true;
        if (told_++ < 40) std::cout << trf("displays: %s", message.c_str()) << std::endl;
        return true;
    }
    // A document's links from its folder in the game's files (a "/" first:
    // from the game's root).
    void JoinPath(Rml::String& translated, const Rml::String& document_path, const Rml::String& path) override {
        if (system_path(path)) {
            translated = path;
            return;
        }
        if (!path.empty() && (path[0] == '/' || path[0] == '\\')) {
            translated = path.substr(1);
            return;
        }
        // RmlUi gives a document's path or its folder's with a '/' at the
        // end (an image's): the folder is what stands before the last '/'.
        const auto slash = document_path.find_last_of("/\\");
        const auto folder = core::VirtualPath::parse(slash == Rml::String::npos ? Rml::String{} : document_path.substr(0, slash));
        const auto joined = folder && !folder->str().empty() ? folder->resolve(path) : core::VirtualPath::parse(path);
        translated = joined ? joined->str() : path;
    }

private:
    std::chrono::steady_clock::time_point started_ = std::chrono::steady_clock::now();
    int told_ = 0;
};

// The documents, their style sheets, pictures and fonts from the game's
// files (mods over the install), a system font from its own path.
class FileInterface final : public Rml::FileInterface {
public:
    explicit FileInterface(const core::Vfs& vfs) : vfs_(vfs) {}

    Rml::FileHandle Open(const Rml::String& path) override {
        auto file = std::make_unique<File>();
        if (system_path(path)) {
            std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
            if (!in) return 0;
            file->data.assign(std::istreambuf_iterator<char>(in), {});
        } else {
            const auto at = core::VirtualPath::parse(path);
            if (!at) return 0;
            auto text = vfs_.read(*at);
            if (!text) return 0;
            file->data = std::move(*text);
        }
        return reinterpret_cast<Rml::FileHandle>(file.release());
    }
    void Close(const Rml::FileHandle handle) override { delete reinterpret_cast<File*>(handle); }
    size_t Read(void* buffer, const size_t size, const Rml::FileHandle handle) override {
        auto* file = reinterpret_cast<File*>(handle);
        const size_t count = (std::min)(size, file->data.size() - file->at);
        std::memcpy(buffer, file->data.data() + file->at, count);
        file->at += count;
        return count;
    }
    bool Seek(const Rml::FileHandle handle, const long offset, const int origin) override {
        auto* file = reinterpret_cast<File*>(handle);
        const long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? static_cast<long>(file->at) : static_cast<long>(file->data.size());
        const long to = base + offset;
        if (to < 0 || static_cast<size_t>(to) > file->data.size()) return false;
        file->at = static_cast<size_t>(to);
        return true;
    }
    size_t Tell(const Rml::FileHandle handle) override { return reinterpret_cast<File*>(handle)->at; }
    size_t Length(const Rml::FileHandle handle) override { return reinterpret_cast<File*>(handle)->data.size(); }

private:
    struct File {
        std::string data;
        size_t at = 0;
    };
    const core::Vfs& vfs_;
};

// The built-in variables (DisplayInputs) by name.
constexpr const char* builtin_names[] = {"Train", "Speed", "Time", "Hours", "Minutes", "Seconds", "Car", "Cars"};

} // namespace

struct TrainDisplays::Impl {
    // One display of one car's shape: its context, document and image.
    struct Instance {
        std::string context_name;
        Rml::Context* context = nullptr;
        Rml::DataModelHandle model;
        std::uint32_t target = 0;
        std::shared_ptr<const renderer::GpuTexture> texture;
        std::uint32_t car = 0;
        std::string display; // its name, lower case
        float rate = 30.0f;
        bool glow = true;
        // The shape's images it covers: every one of its file name (a shape
        // may list one image twice).
        std::vector<std::uint32_t> images;
        std::unordered_set<std::string> bound;   // its variables
        std::unordered_map<std::string, DisplayValue> values; // its own (declared, then the DLL's)
        DisplayInputs inputs;
        bool inputs_known = false;
        std::uint64_t seen = 0;            // the frame it was last drawn in
        double drawn_at = -1e9;            // s (steady)
        bool rebuild = false;              // a DLL set a variable it does not have
        bool broken = false;               // its document did not load: not tried again
    };
    struct ShapeDisplays {
        std::vector<formats::ShapeOverride::Display> displays;
        std::vector<std::string> documents; // resolved paths, by display
    };

    const core::Vfs& vfs;
    std::unique_ptr<RmlRender> render;
    std::unique_ptr<SystemInterface> system;
    std::unique_ptr<FileInterface> files;
    bool initialised = false;
    std::unordered_map<std::string, ShapeDisplays> shapes; // by shape key
    std::unordered_map<std::string, std::unique_ptr<Instance>> instances;
    // A DLL's values: car -> display (lower case) -> variable -> value.
    std::unordered_map<std::uint32_t, std::unordered_map<std::string, std::unordered_map<std::string, DisplayValue>>> dll_values;
    std::unordered_set<std::string> fonts_loaded;
    std::uint64_t frame = 1;
    std::size_t drawn_last = 0;
    int told_built = 0;
    std::uint32_t next_context = 1;

    explicit Impl(const core::Vfs& v) : vfs(v) {}

    ~Impl() {
        for (auto& [key, instance] : instances) destroy(*instance);
        instances.clear();
        if (initialised) Rml::Shutdown();
    }

    void destroy(Instance& instance) {
        if (instance.context) Rml::RemoveContext(instance.context_name);
        instance.context = nullptr;
        instance.texture.reset();
        if (instance.target && render) render->release_target(instance.target);
        instance.target = 0;
    }

    void load_font(const std::string& path, const bool fallback) {
        if (!fonts_loaded.insert(lower(path)).second) return;
        if (!Rml::LoadFontFace(path, fallback)) std::cout << trf("displays: font '%s' not loaded", path.c_str()) << std::endl;
    }

    const ShapeDisplays& displays_of(const core::VirtualPath& shape) {
        const auto key = shape.key();
        if (const auto it = shapes.find(key); it != shapes.end()) return it->second;
        ShapeDisplays found;
        auto over = renderer::find_shape_override(vfs, shape);
        for (auto& display : over.displays) {
            const auto document = shape.parent().resolve(display.document);
            if (!document) continue;
            for (const auto& font : display.fonts) {
                if (const auto path = shape.parent().resolve(font)) load_font(path->str(), false);
            }
            found.documents.push_back(document->str());
            found.displays.push_back(std::move(display));
        }
        return shapes.emplace(key, std::move(found)).first->second;
    }

    // The built-in variables' values.
    static DisplayValue builtin(const DisplayInputs& in, const std::string& name) {
        const auto seconds = static_cast<long long>(std::floor(std::fmod(std::fmod(in.clock, 86400.0) + 86400.0, 86400.0)));
        if (name == "Train") return {.text = in.train};
        if (name == "Speed") return {.number = true, .figure = in.speed_kmh};
        if (name == "Time") {
            char text[16];
            std::snprintf(text, sizeof text, "%02lld:%02lld", seconds / 3600, seconds / 60 % 60);
            return {.text = text};
        }
        if (name == "Hours") return {.number = true, .figure = static_cast<double>(seconds / 3600)};
        if (name == "Minutes") return {.number = true, .figure = static_cast<double>(seconds / 60 % 60)};
        if (name == "Seconds") return {.number = true, .figure = static_cast<double>(seconds % 60)};
        if (name == "Car") return {.number = true, .figure = static_cast<double>(in.car)};
        if (name == "Cars") return {.number = true, .figure = static_cast<double>(in.cars)};
        return {};
    }

    // A context, its data model and its document for `instance`.
    bool build(Instance& instance, const formats::ShapeOverride::Display& display, const std::string& document, const std::uint32_t width,
               const std::uint32_t height) {
        instance.target = render->create_target(width, height, display.samples);
        if (!instance.target) return false;
        instance.context_name = "display" + std::to_string(next_context++);
        instance.context = Rml::CreateContext(instance.context_name, {static_cast<int>(width), static_cast<int>(height)}, render.get());
        if (!instance.context) return false;
        // Its own variables: declared, with the DLL's already given.
        for (const auto& [key, start] : display.values) {
            if (!instance.values.contains(key)) instance.values[key] = start_value(start);
        }
        if (const auto car = dll_values.find(instance.car); car != dll_values.end()) {
            if (const auto values = car->second.find(instance.display); values != car->second.end()) {
                for (const auto& [key, value] : values->second) instance.values[key] = value;
            }
        }
        auto constructor = instance.context->CreateDataModel("model");
        if (!constructor) return false;
        Instance* self = &instance;
        for (const char* name : builtin_names) {
            const std::string key = name;
            if (instance.values.contains(key)) continue; // the display's own wins
            constructor.BindFunc(key, [self, key](Rml::Variant& variant) { put(variant, builtin(self->inputs, key)); });
            instance.bound.insert(key);
        }
        for (const auto& [key, value] : instance.values) {
            const std::string name = key;
            constructor.BindFunc(name, [self, name](Rml::Variant& variant) {
                if (const auto it = self->values.find(name); it != self->values.end()) put(variant, it->second);
            });
            instance.bound.insert(name);
        }
        instance.model = constructor.GetModelHandle();
        auto* loaded = instance.context->LoadDocument(document);
        if (!loaded) {
            std::cout << trf("displays: document '%s' not loaded", document.c_str()) << std::endl;
            return false;
        }
        loaded->Show();
        return true;
    }
};

TrainDisplays::TrainDisplays(const WGPUDevice device, const core::Vfs& vfs) : impl_(std::make_unique<Impl>(vfs)) {
    auto& impl = *impl_;
    const core::Vfs* files = &vfs;
    impl.render = std::make_unique<RmlRender>(device, [files](const std::string& source, std::uint32_t& width, std::uint32_t& height,
                                                              std::vector<std::uint8_t>& rgba) {
        const auto path = core::VirtualPath::parse(source);
        if (!path) return false;
        auto decoded = assets::load_texture_image(*files, *path);
        if (!decoded.ok() || decoded.image->pixels.empty()) return false;
        width = decoded.image->width;
        height = decoded.image->height;
        rgba = std::move(decoded.image->pixels);
        return true;
    });
    if (!impl.render->ready()) {
        std::cout << tr("displays: their drawing on the GPU did not start") << std::endl;
        return;
    }
    impl.system = std::make_unique<SystemInterface>();
    impl.files = std::make_unique<FileInterface>(vfs);
    Rml::SetSystemInterface(impl.system.get());
    Rml::SetFileInterface(impl.files.get());
    Rml::SetRenderInterface(impl.render.get());
    impl.initialised = Rml::Initialise();
    if (!impl.initialised) {
        std::cout << tr("displays: RmlUi did not start") << std::endl;
        return;
    }
    // Windows' fonts, the first a fallback for letters others lack; a
    // display's own (its Font) load as it is first drawn.
    for (const char* font : {"C:/Windows/Fonts/arial.ttf", "C:/Windows/Fonts/arialbd.ttf", "C:/Windows/Fonts/ariali.ttf",
                             "C:/Windows/Fonts/arialbi.ttf", "C:/Windows/Fonts/consola.ttf", "C:/Windows/Fonts/consolab.ttf",
                             "C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/times.ttf",
                             "C:/Windows/Fonts/timesbd.ttf"}) {
        if (std::filesystem::exists(std::filesystem::u8path(font))) impl.load_font(font, impl.fonts_loaded.empty());
    }
}

TrainDisplays::~TrainDisplays() = default;

bool TrainDisplays::ready() const noexcept { return impl_->initialised && impl_->render && impl_->render->ready(); }

void TrainDisplays::add_overrides(const std::uint32_t car, const core::VirtualPath& shape, const renderer::RenderModel& model,
                                  const DisplayInputs& inputs, renderer::ModelRenderer& renderer, std::vector<renderer::TextureOverride>& out) {
    if (!ready()) return;
    auto& impl = *impl_;
    const auto& found = impl.displays_of(shape);
    if (found.displays.empty()) return;
    const auto* rig = model.rig();
    for (std::size_t d = 0; d < found.displays.size(); ++d) {
        const auto& display = found.displays[d];
        const auto key = std::to_string(car) + '|' + shape.key() + '|' + std::to_string(d);
        auto& slot = impl.instances[key];
        if (!slot) {
            slot = std::make_unique<Impl::Instance>();
            slot->car = car;
            slot->display = lower(display.name);
            slot->rate = display.rate;
            slot->glow = display.glow;
            if (rig) {
                for (std::size_t i = 0; i < rig->images.size(); ++i) {
                    const auto& name = rig->images[i];
                    const auto slash = name.find_last_of("/\\");
                    if (lower(slash == std::string::npos ? name : name.substr(slash + 1)) == display.image)
                        slot->images.push_back(static_cast<std::uint32_t>(i));
                }
            }
            if (slot->images.empty()) {
                std::cout << trf("displays: '%s' has no image '%s' for display '%s'", shape.str().c_str(), display.image.c_str(),
                                 display.name.c_str())
                          << std::endl;
                slot->broken = true;
            }
        }
        auto& instance = *slot;
        if (instance.broken) continue;
        if (instance.rebuild && instance.context) {
            impl.destroy(instance);
            instance.bound.clear();
            instance.rebuild = false;
        }
        if (!instance.context) {
            // Its size: the display's Size, else 512 x 256.
            const bool sized = display.width != 0 && display.height != 0;
            const std::uint32_t width = sized ? display.width : 512, height = sized ? display.height : 256;
            if (!impl.build(instance, display, found.documents[d], width, height)) {
                impl.destroy(instance);
                instance.broken = true;
                continue;
            }
            instance.texture = renderer.wrap_texture(impl.render->target_view(instance.target));
            instance.inputs_known = false;
            if (impl.told_built++ < 20)
                std::cout << trf("displays: '%s' of car %u on image %u of '%s', %ux%u", display.name.c_str(), car, instance.images.front(),
                                 shape.str().c_str(), width, height)
                          << std::endl;
        }
        // The built-in variables that changed.
        if (!instance.inputs_known || instance.inputs.train != inputs.train || instance.inputs.car != inputs.car
            || instance.inputs.cars != inputs.cars) {
            for (const char* name : {"Train", "Car", "Cars"}) instance.model.DirtyVariable(name);
        }
        if (!instance.inputs_known || std::abs(instance.inputs.speed_kmh - inputs.speed_kmh) > 0.01f) instance.model.DirtyVariable("Speed");
        if (!instance.inputs_known || std::floor(instance.inputs.clock) != std::floor(inputs.clock)) {
            for (const char* name : {"Time", "Hours", "Minutes", "Seconds"}) instance.model.DirtyVariable(name);
        }
        instance.inputs = inputs;
        instance.inputs_known = true;
        instance.seen = impl.frame;
        if (instance.texture)
            for (const auto image : instance.images) out.push_back({.image = image, .texture = instance.texture, .unlit = instance.glow});
    }
}

void TrainDisplays::set_value(const std::uint32_t car, const std::string_view display, const std::string_view key, DisplayValue value) {
    auto& impl = *impl_;
    const auto name = lower(display);
    const std::string variable(key);
    // The DLLs send theirs every step: only a change goes further.
    auto& values = impl.dll_values[car][name];
    if (const auto found = values.find(variable); found != values.end() && same(found->second, value)) return;
    values[variable] = value;
    for (auto& [instance_key, instance] : impl.instances) {
        if (instance->car != car || instance->display != name) continue;
        auto& own = instance->values[variable];
        if (same(own, value)) continue;
        own = value;
        if (!instance->context) continue;
        if (instance->bound.contains(variable)) {
            instance->model.DirtyVariable(variable);
        } else {
            instance->rebuild = true; // its data model is made anew with it
        }
    }
}

void TrainDisplays::forget(const std::uint32_t car) {
    auto& impl = *impl_;
    impl.dll_values.erase(car);
    for (auto it = impl.instances.begin(); it != impl.instances.end();) {
        if (it->second->car == car) {
            impl.destroy(*it->second);
            it = impl.instances.erase(it);
        } else {
            ++it;
        }
    }
}

void TrainDisplays::render(const WGPUCommandEncoder encoder) {
    auto& impl = *impl_;
    impl.drawn_last = 0;
    if (!ready()) return;
    const double now = impl.system->GetElapsedTime();
    for (auto it = impl.instances.begin(); it != impl.instances.end();) {
        auto& instance = *it->second;
        // Not drawn for a while (the car far away, the cab left): let go.
        if (impl.frame - instance.seen > 600) {
            impl.destroy(instance);
            it = impl.instances.erase(it);
            continue;
        }
        ++it;
        if (!instance.context || instance.seen + 1 < impl.frame) continue;
        if (now - instance.drawn_at < 1.0 / static_cast<double>(instance.rate) - 1e-4) continue;
        instance.drawn_at = now;
        instance.context->Update();
        impl.render->begin(instance.target);
        instance.context->Render();
        impl.render->end();
        ++impl.drawn_last;
    }
    impl.render->encode(encoder);
    ++impl.frame;
}

std::size_t TrainDisplays::alive() const noexcept { return impl_->instances.size(); }

std::size_t TrainDisplays::drawn() const noexcept { return impl_->drawn_last; }

} // namespace openrts::viewer
#endif
