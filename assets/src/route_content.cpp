#include <openrts/assets/route_content.hpp>

#include <openrts/assets/container.hpp>
#include <openrts/core/json5.hpp>

#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <list>
#include <mutex>
#include <set>

namespace openrts::assets {

namespace {

std::string lower(std::string s) {
    for (auto& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::optional<core::Hash128> parse_hex(const std::string& text) {
    if (text.size() != 32) return std::nullopt;
    core::Hash128 h{};
    try {
        h[1] = std::stoull(text.substr(0, 16), nullptr, 16);
        h[0] = std::stoull(text.substr(16), nullptr, 16);
    } catch (...) {
        return std::nullopt;
    }
    return h;
}

// What a file was when read: the same again means the same bytes.
struct FileStamp {
    std::size_t source = 0;
    std::uint64_t size = 0;
    std::filesystem::file_time_type written{};
    bool operator==(const FileStamp&) const = default;
};

FileStamp stamp(const core::Vfs& vfs, const core::VirtualPath& file) {
    FileStamp s;
    if (const auto origin = vfs.origin(file)) {
        s.source = origin->source_id;
        s.size = origin->size;
        std::error_code ec;
        s.written = std::filesystem::last_write_time(origin->location, ec);
    }
    return s;
}

// The shared objects, by VFS and route.
std::mutex registry_mutex;
std::map<std::pair<const core::Vfs*, std::string>, std::weak_ptr<RouteContent>>& registry() {
    static std::map<std::pair<const core::Vfs*, std::string>, std::weak_ptr<RouteContent>> map;
    return map;
}

} // namespace

std::string world_file_name(const std::int32_t tile_x, const std::int32_t tile_z) {
    char name[32];
    std::snprintf(name, sizeof name, "w%+07d%+07d.w", tile_x, tile_z);
    return name;
}

std::optional<RouteManifestInfo> read_route_manifest(const core::Vfs& vfs, const core::VirtualPath& route, std::string* error) {
    const auto file = route.resolve(std::string_view("route.orc"));
    if (!file || !vfs.exists(*file)) return std::nullopt;
    std::string e;
    const auto bytes = vfs.read(*file, &e);
    const auto fail = [&](std::string why) -> std::optional<RouteManifestInfo> {
        if (error) *error = file->str() + ": " + why;
        return std::nullopt;
    };
    if (!bytes) return fail(e);
    const auto c = read_container(*bytes, e);
    if (!c) return fail(e);
    if (c->type != AssetType::route_manifest) return fail("not a route manifest");
    const auto* section = c->find(fourcc("MANF"));
    if (!section) return fail("no MANF section");
    const auto parsed = core::json5::parse(section->bytes);
    if (!parsed.ok() || !parsed.value->is_object()) return fail("its text: " + parsed.error);
    const auto& v = *parsed.value;
    const auto text = [&](const char* key) {
        const auto* x = v.find(key);
        return x && x->is_string() ? x->string : std::string{};
    };
    RouteManifestInfo m;
    m.id = text("id");
    m.name = text("name");
    m.version = text("version");
    if (const auto* b = v.find("build"); b && b->is_number()) m.build = static_cast<std::uint32_t>(b->number);
    const auto hash = parse_hex(text("hash"));
    if (!hash) return fail("no build hash");
    m.hash = *hash;
    return m;
}

struct RouteContent::Impl {
    const core::Vfs* vfs = nullptr;
    core::VirtualPath route;

    mutable std::mutex mutex;
    mutable std::condition_variable loaded;
    mutable bool scanned = false;
    mutable std::uint64_t scanned_generation = 0;
    mutable std::optional<RouteManifestInfo> manifest;
    mutable std::shared_ptr<const formats::RouteDefinition> definition;
    mutable FileStamp definition_stamp;
    mutable std::map<TileKey, core::VirtualPath> files;

    struct Kept {
        std::shared_ptr<const formats::WorldTile> tile;
        FileStamp stamp;
        std::list<TileKey>::iterator use;
    };
    mutable std::map<TileKey, Kept> tiles;
    mutable std::list<TileKey> uses; // the latest first
    mutable std::set<TileKey> reading;
    mutable Stats stats;

    // The listing and the manifest, again when the VFS changed.
    void scan() const {
        const auto generation = vfs->generation();
        if (scanned && generation == scanned_generation) return;
        scanned = true;
        scanned_generation = generation;
        files.clear();
        if (const auto world = route.resolve(std::string_view("WORLD"))) {
            for (const auto& entry : vfs->list(*world)) {
                if (entry.directory) continue;
                if (const auto key = formats::parse_world_tile_name(entry.path.filename())) files.emplace(*key, entry.path);
            }
        }
        manifest = read_route_manifest(*vfs, route);
    }

    void touch(const TileKey key, Kept& kept) const {
        uses.erase(kept.use);
        uses.push_front(key);
        kept.use = uses.begin();
    }
};

RouteContent::RouteContent(const core::Vfs& vfs, core::VirtualPath route) : impl_(std::make_unique<Impl>()) {
    impl_->vfs = &vfs;
    impl_->route = std::move(route);
}

RouteContent::~RouteContent() = default;

std::shared_ptr<RouteContent> RouteContent::open(const core::Vfs& vfs, const core::VirtualPath& route) {
    const std::lock_guard lock(registry_mutex);
    auto& map = registry();
    // The dead ones first.
    for (auto it = map.begin(); it != map.end();) {
        if (it->second.expired()) it = map.erase(it);
        else ++it;
    }
    const auto key = std::pair{&vfs, lower(route.key())};
    if (auto alive = map[key].lock()) return alive;
    std::shared_ptr<RouteContent> made(new RouteContent(vfs, route));
    map[key] = made;
    return made;
}

std::shared_ptr<RouteContent> RouteContent::for_world_file(const core::Vfs& vfs, const core::VirtualPath& file) {
    // ROUTES/<name>/WORLD/<file>.
    return open(vfs, file.parent().parent());
}

const core::VirtualPath& RouteContent::route() const noexcept { return impl_->route; }

RouteContent::Kind RouteContent::kind() const { return manifest() ? Kind::openrts : Kind::msts; }

const std::optional<RouteManifestInfo>& RouteContent::manifest() const {
    const std::lock_guard lock(impl_->mutex);
    impl_->scan();
    return impl_->manifest;
}

std::optional<core::Hash128> RouteContent::content_hash() const {
    const auto& m = manifest();
    if (!m) return std::nullopt;
    return m->hash;
}

std::shared_ptr<const formats::RouteDefinition> RouteContent::definition() const {
    auto& impl = *impl_;
    std::unique_lock lock(impl.mutex);
    impl.scan();
    // Its .trk: <name>.trk, else the only one (load_route_definition's rule).
    const auto trk = impl.route.resolve(std::string(impl.route.filename()) + ".trk");
    const auto now = trk ? stamp(*impl.vfs, *trk) : FileStamp{};
    if (impl.definition && now == impl.definition_stamp) return impl.definition;
    lock.unlock();
    auto read = std::make_shared<const formats::RouteDefinition>(formats::load_route_definition(*impl.vfs, impl.route));
    lock.lock();
    impl.definition = read;
    impl.definition_stamp = now;
    return read;
}

std::map<RouteContent::TileKey, core::VirtualPath> RouteContent::world_tiles() const {
    const std::lock_guard lock(impl_->mutex);
    impl_->scan();
    return impl_->files;
}

std::optional<core::VirtualPath> RouteContent::world_tile_file(const std::int32_t tile_x, const std::int32_t tile_z) const {
    const std::lock_guard lock(impl_->mutex);
    impl_->scan();
    const auto it = impl_->files.find({tile_x, tile_z});
    if (it == impl_->files.end()) return std::nullopt;
    return it->second;
}

std::shared_ptr<const formats::WorldTile> RouteContent::world_tile(const std::int32_t tile_x, const std::int32_t tile_z) const {
    const auto file = world_tile_file(tile_x, tile_z);
    if (!file) return nullptr;
    return world_tile(*file);
}

std::shared_ptr<const formats::WorldTile> RouteContent::world_tile(const core::VirtualPath& file) const {
    auto& impl = *impl_;
    const auto parsed_key = formats::parse_world_tile_name(file.filename());
    if (!parsed_key) {
        // Not a tile's name: read as it is, not kept.
        return std::make_shared<const formats::WorldTile>(formats::load_world_tile(*impl.vfs, file));
    }
    const auto key = *parsed_key;
    std::unique_lock lock(impl.mutex);
    for (;;) {
        // Another thread reading it: its result.
        impl.loaded.wait(lock, [&] { return !impl.reading.contains(key); });
        const auto now = stamp(*impl.vfs, file);
        if (const auto it = impl.tiles.find(key); it != impl.tiles.end()) {
            if (it->second.stamp == now) {
                impl.touch(key, it->second);
                ++impl.stats.cached;
                return it->second.tile;
            }
            impl.uses.erase(it->second.use);
            impl.tiles.erase(it);
        }
        impl.reading.insert(key);
        lock.unlock();
        std::shared_ptr<const formats::WorldTile> tile;
        try {
            tile = std::make_shared<const formats::WorldTile>(formats::load_world_tile(*impl.vfs, file));
        } catch (...) {
            lock.lock();
            impl.reading.erase(key);
            impl.loaded.notify_all();
            throw;
        }
        lock.lock();
        impl.reading.erase(key);
        impl.uses.push_front(key);
        impl.tiles[key] = {tile, now, impl.uses.begin()};
        ++impl.stats.read;
        while (impl.tiles.size() > tiles_kept) {
            impl.tiles.erase(impl.uses.back());
            impl.uses.pop_back();
        }
        impl.loaded.notify_all();
        return tile;
    }
}

formats::TrackDatabase RouteContent::track_database() const { return formats::load_track_database(*impl_->vfs, impl_->route); }

RouteContent::Stats RouteContent::stats() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->stats;
}

} // namespace openrts::assets
