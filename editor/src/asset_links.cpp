#include "asset_links.hpp"

#include "project_work.hpp"

#include <openrts/assets/model_loader.hpp>
#include <openrts/assets/world_scene.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/load_budget.hpp>
#include <openrts/editor/terrain_edit.hpp>

#include <algorithm>
#include <chrono>
#include <map>

namespace openrts::editor {

namespace json5 = core::json5;

namespace {

double seconds_now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string utf8(const std::filesystem::path& path) {
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

} // namespace

std::vector<project::FileReferences> AssetLinks::unsaved(const Frame& frame) {
    std::vector<project::FileReferences> out;
    const auto* project = frame.world ? frame.world->project() : nullptr;
    if (!project) return out;
    for (const auto& key : frame.world->unsaved()) {
        const auto* scene = frame.world->scene(key);
        if (!scene) continue;
        out.push_back(project::scene_references("Scenes/" + utf8(frame.world->file_of(key).lexically_relative(project->scenes())), *scene));
    }
    if (!frame.ground) return out;
    for (const auto& [x, z] : frame.ground->unsaved()) {
        const auto* tile = frame.ground->loaded(x, z);
        if (!tile) continue;
        project::FileReferences file{.file = "Terrain/" + std::to_string(x) + "_" + std::to_string(z) + ".terrain.json5", .own = true};
        for (std::size_t i = 0; i < tile->layers.size(); ++i)
            file.references.push_back({.text = tile->layers[i].material, .look = project::LookIn::content, .what = "layers[" + std::to_string(i) + "]"});
        for (std::size_t i = 0; i < tile->patch_shaders.size(); ++i)
            for (const auto& texture : tile->patch_shaders[i].textures)
                file.references.push_back(
                    {.text = texture, .look = project::LookIn::terrain_textures, .what = "patches.shaders[" + std::to_string(i) + "]"});
        std::erase_if(file.references, [](const project::Reference& r) { return r.text.empty(); });
        out.push_back(std::move(file));
    }
    return out;
}

project::ContentFiles::InGame AssetLinks::in_game(std::shared_ptr<const core::Vfs> vfs, std::filesystem::path root) {
    return [vfs = std::move(vfs), root = std::move(root)](const core::VirtualPath& path) {
        if (vfs) return assets::exists(*vfs, path);
        std::error_code ec;
        return std::filesystem::is_regular_file(root / path.to_filesystem(), ec);
    };
}

AssetLinks::~AssetLinks() {
    cancel_ = true;
    if (thread_.joinable()) thread_.join();
}

std::optional<SceneKey> AssetLinks::scene_of(const std::string_view source) {
    const auto key = core::fold_case(source);
    if (key == "scenes/route.scene.json5") return SceneKey::route_scene();
    if (key == "scenes/track.scene.json5") return SceneKey::track_scene();
    if (key.rfind("scenes/tiles/", 0) != 0) return std::nullopt;
    const auto tile = assets::parse_tile_scene_name(source.substr(13));
    return tile ? std::optional(SceneKey::tile(tile->first, tile->second)) : std::nullopt;
}

std::string AssetLinks::state_of(const Frame& frame) {
    const auto& project = frame.work ? frame.work->project() : std::optional<project::Project>{};
    if (!project) return {};
    std::string state = utf8(project->root) + "|" + std::to_string(frame.work->files_version());
    if (frame.world && frame.world->active()) state += "|" + std::to_string(frame.world->undo().revision());
    state += frame.vfs ? "|v" : "|"; // GLOBAL's files known, or not yet
    return state;
}

void AssetLinks::start(const Frame& frame, const std::string& state) {
    started_state_ = state;
    done_ = false;
    cancel_ = false;
    project::ScanOptions options;
    options.unsaved = unsaved(frame);
    options.cancel = &cancel_;
    options.jobs = 4;
    options.in_game = in_game(frame.vfs, frame.work->installation());
    thread_ = std::jthread([this, project = *frame.work->project(), options = std::move(options), before = links_] {
        const core::LoadSlot load_slot;
        finished_ = project::References::scan(project, options, before.get());
        done_ = true;
    });
}

void AssetLinks::update(const Frame& frame) {
    route_id_ = frame.work && frame.work->project() ? frame.work->project()->id : std::string();
    const auto state = state_of(frame);
    if (thread_.joinable()) {
        // Another project: not wanted any more.
        if (state.substr(0, state.find('|')) != started_state_.substr(0, started_state_.find('|'))) cancel_ = true;
        if (done_) {
            thread_.join();
            if (auto links = std::exchange(finished_, nullptr); links && !cancel_) {
                links_ = std::move(links);
                links_state_ = started_state_;
            }
        }
    }
    if (state.empty()) {
        links_.reset();
        links_state_.clear();
        for (auto& then : std::exchange(waiting_, {})) then(nullptr);
        return;
    }
    if (!thread_.joinable() && state == links_state_) {
        for (auto& then : std::exchange(waiting_, {})) then(links_);
    } else if (!thread_.joinable() && (wanted_ || !waiting_.empty())) {
        // A window's: once the changes settled (a brush, a copy of many files).
        const auto now = seconds_now();
        if (settling_ != state) {
            settling_ = state;
            settle_ = now;
        }
        if (!waiting_.empty() || !links_ || now - settle_ > 0.5) start(frame, state);
    }
    wanted_ = false;
}

void AssetLinks::when_ready(std::function<void(const Links&)> then) { waiting_.push_back(std::move(then)); }

// ---- MCP -------------------------------------------------------------------

namespace {

json5::Value text_value(std::string text) { return mcp::string_value(std::move(text)); }
json5::Value count_value(const std::size_t n) { return mcp::number_value(static_cast<double>(n)); }

// The file an argument names: a path in Content, ROUTES/<id>/..., a game's
// GLOBAL/..., or a file name alone (the one of that name).
std::optional<project::Found> file_named(const project::References& links, const std::string& route, std::string text, std::string& error) {
    std::replace(text.begin(), text.end(), '\\', '/');
    const auto prefix = core::fold_case("ROUTES/" + route + "/");
    if (core::fold_case(text).rfind(prefix, 0) == 0) text = text.substr(prefix.size());
    if (core::fold_case(text).ends_with(".orc")) text.resize(text.size() - 4);
    using Where = project::Found::Where;
    if (auto there = links.content().spelled(text)) return project::Found{Where::content, *there};
    if (links.file(text)) return project::Found{Where::content, links.file(text)->file};
    if (!links.used_by(text, true).empty()) return project::Found{Where::game, text};
    if (text.find('/') == std::string::npos) {
        const auto named = links.named(text);
        if (named.size() == 1) return named.front();
        if (named.size() > 1) {
            error = "several files of that name, give the path:";
            for (std::size_t i = 0; i < named.size() && i < 20; ++i) error += "\n" + named[i].path;
            return std::nullopt;
        }
    }
    error = "no such file in the project, and nothing refers to it: " + text;
    return std::nullopt;
}

json5::Value names_value(const std::vector<std::string>& names) {
    std::vector<json5::Value> items;
    for (const auto& n : names) items.push_back(text_value(n));
    return mcp::array_value(std::move(items));
}

// The files whose references could not be read: their uses are not known.
json5::Value unread_value(const project::References& links) {
    std::vector<json5::Value> items;
    for (const auto* f : links.files())
        if (!f->error.empty() && items.size() < 50) items.push_back(text_value(f->file + ": " + f->error));
    return mcp::array_value(std::move(items));
}

} // namespace

void AssetLinks::add_tools(mcp::Endpoint& endpoint) {
    using mcp::object_schema;
    using mcp::typed_schema;
    const auto with_file = [this](const json5::Value& args, const mcp::Reply& reply,
                                  std::function<json5::Value(const project::References&, const project::Found&, std::size_t limit)> answer) {
        const auto* file = args.find("file");
        if (!file || !file->is_string() || file->string.empty()) return reply(mcp::text_result("file: a file's path or name", true));
        const auto* most = args.find("limit");
        const auto limit = static_cast<std::size_t>(std::clamp(most && most->is_number() ? most->number : 200.0, 1.0, 5000.0));
        when_ready([this, reply, name = file->string, limit, answer = std::move(answer)](const Links& links) {
            if (!links) return reply(mcp::text_result("no project is open (File > Open project)", true));
            std::string error;
            const auto found = file_named(*links, route_id_, name, error);
            if (!found) return reply(mcp::text_result(error, true));
            reply(mcp::text_result(json5::write(answer(*links, *found, limit), {.strict = true})));
        });
    };
    endpoint.add_tool({
        .name = "asset_used_by",
        .title = "Where a file is used",
        .description = "Where a file is used in the open project (docs/editor.md, \"Asset references\"): every reference to it in "
                       "openRTS's files (scenes, materials, terrain, track pieces, glTF, .openrts, .rml, project.json5) and in the MSTS "
                       "files carried in Content (.s, .w, .t, .trk, .env, .sms, .dat: read_only, a move does not rewrite them). file: its "
                       "path in Content (\"SHAPES/box.s\"), a ROUTES/... or GLOBAL/... path, or its name alone. Answers files: each with "
                       "its uses (the field, the line, a scene's object with the key for object_read; objects: how many), belongs_to: the "
                       "files it goes with by its name (a shape's .sd, an image's material), unread: files whose references are not "
                       "known. Changes not saved yet are counted.",
        .input_schema = object_schema({{"file", typed_schema("string", "The file's path or name.")},
                                       {"limit", typed_schema("integer", "How many uses at most (1..5000, default 200).")}},
                                      {"file"}),
        .call =
            [with_file](const json5::Value& args, const mcp::Reply& reply) {
                with_file(args, reply, [](const project::References& links, const project::Found& found, const std::size_t limit) {
                    const auto uses = links.used_by(found.path, found.where == project::Found::Where::game);
                    std::map<const project::FileReferences*, std::vector<const project::Reference*>> by_file;
                    std::vector<const project::FileReferences*> order;
                    for (const auto& use : uses) {
                        auto& list = by_file[use.file];
                        if (list.empty()) order.push_back(use.file);
                        list.push_back(use.reference);
                    }
                    std::vector<json5::Value> files;
                    std::size_t shown = 0;
                    for (const auto* file : order) {
                        const auto scene = scene_of(file->file);
                        std::vector<json5::Value> list;
                        for (const auto* r : by_file[file]) {
                            if (shown >= limit) break;
                            ++shown;
                            auto item = mcp::object_value({});
                            if (!r->what.empty()) mcp::set_member(item, "field", text_value(r->what));
                            if (r->line > 0) mcp::set_member(item, "line", count_value(static_cast<std::size_t>(r->line)));
                            mcp::set_member(item, "written", text_value(r->text));
                            if (r->object != 0 && scene) {
                                auto key = mcp::object_value({});
                                if (scene->track) mcp::set_member(key, "track", mcp::boolean_value(true));
                                else if (!scene->route) {
                                    mcp::set_member(key, "tile_x", mcp::number_value(scene->tile_x));
                                    mcp::set_member(key, "tile_z", mcp::number_value(scene->tile_z));
                                }
                                mcp::set_member(key, "id", mcp::number_value(static_cast<double>(r->object)));
                                mcp::set_member(item, "object", std::move(key));
                                mcp::set_member(item, "label", text_value(r->object_name));
                            } else if (r->object != 0) {
                                mcp::set_member(item, "uid", mcp::number_value(static_cast<double>(r->object)));
                            }
                            list.push_back(std::move(item));
                        }
                        files.push_back(mcp::object_value({{"file", text_value(file->file)},
                                                           {"read_only", mcp::boolean_value(!file->own)},
                                                           {"count", count_value(by_file[file].size())},
                                                           // A model's: how many times it is placed itself.
                                                           {"used", count_value(links.used_by(file->file).size())},
                                                           {"uses", mcp::array_value(std::move(list))}}));
                        if (shown >= limit) break;
                    }
                    return mcp::object_value({{"file", text_value(found.path)},
                                              {"uses", count_value(uses.size())},
                                              {"files_using", count_value(order.size())},
                                              {"files", mcp::array_value(std::move(files))},
                                              {"belongs_to", names_value(links.content().owners(found.path))},
                                              {"unread", unread_value(links)}});
                });
            },
    });
    endpoint.add_tool({
        .name = "asset_needs",
        .title = "What a file needs",
        .description = "The files a project's file names (docs/editor.md, \"Asset references\"): a model's images, a material's maps, a glTF's "
                       "buffers and images, a scene's models. file: as asset_used_by's (\"Scenes/tiles/<x>_<z>.scene.json5\", "
                       "\"Terrain/<x>_<z>.terrain.json5\" too). Each with where it leads: content (its path in the project), game (the "
                       "installation's), missing. goes_with: what goes by the file's name (its .sd, .openrts, material, seasons' variants).",
        .input_schema = object_schema({{"file", typed_schema("string", "The file's path or name.")},
                                       {"limit", typed_schema("integer", "How many at most (1..5000, default 200).")}},
                                      {"file"}),
        .call =
            [with_file](const json5::Value& args, const mcp::Reply& reply) {
                with_file(args, reply, [](const project::References& links, const project::Found& found, const std::size_t limit) {
                    // The same file named many times (a scene's trees): once.
                    std::vector<json5::Value> list;
                    std::map<std::string, std::size_t> counts;
                    const auto needs = links.needs(found.path);
                    for (const auto& need : needs) ++counts[std::to_string(static_cast<int>(need.found->where)) + need.found->path];
                    std::size_t missing = 0;
                    const auto names = counts.size();
                    for (const auto& need : needs) {
                        auto it = counts.find(std::to_string(static_cast<int>(need.found->where)) + need.found->path);
                        if (it == counts.end()) continue;
                        const auto where = need.found->where;
                        if (where == project::Found::Where::missing) ++missing;
                        if (list.size() < limit)
                            list.push_back(mcp::object_value(
                                {{"where", text_value(where == project::Found::Where::content ? "content" : where == project::Found::Where::game ? "game" : "missing")},
                                 {"path", text_value(need.found->path)},
                                 {"written", text_value(need.reference->text)},
                                 {"field", text_value(need.reference->what)},
                                 {"count", count_value(it->second)}}));
                        counts.erase(it);
                    }
                    const auto* read = links.file(found.path);
                    return mcp::object_value({{"file", text_value(found.path)},
                                              {"names", count_value(names)},
                                              {"missing", count_value(missing)},
                                              {"needs", mcp::array_value(std::move(list))},
                                              {"goes_with", names_value(links.content().belongings(found.path))},
                                              {"error", text_value(read ? read->error : std::string())}});
                });
            },
    });
}

} // namespace openrts::editor
