#include <openrts/project/move.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <openrts/core/json5.hpp>
#include <openrts/project/build.hpp>
#include <openrts/ui/text.hpp>

namespace openrts::project {

namespace fs = std::filesystem;
namespace json5 = core::json5;
using ui::tr;
using ui::trf;

namespace {

std::string utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(text.begin(), text.end());
}

fs::path from_utf8(const std::string_view text) { return fs::path(std::u8string(text.begin(), text.end())); }

std::optional<std::string> read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream text;
    text << in.rdbuf();
    return std::move(text).str();
}

std::vector<std::string> parts_of(const std::string_view path) {
    std::vector<std::string> out;
    for (std::size_t at = 0; at < path.size();) {
        const auto slash = path.find('/', at);
        const auto end = slash == std::string_view::npos ? path.size() : slash;
        if (end > at) out.emplace_back(path.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::string folder_of(const std::string_view path) {
    const auto cut = path.find_last_of('/');
    return cut == std::string_view::npos ? std::string() : std::string(path.substr(0, cut));
}

std::string name_of(const std::string_view path) {
    const auto cut = path.find_last_of('/');
    return std::string(cut == std::string_view::npos ? path : path.substr(cut + 1));
}

std::string extension_of(const std::string_view path) {
    const auto name = name_of(path);
    const auto dot = name.find_last_of('.');
    return dot == std::string::npos ? std::string() : name.substr(dot);
}

// `to` from the folder `folder`, both from Content ("../Textures/a.png").
std::string relative_to(const std::string_view folder, const std::string_view to) {
    const auto a = parts_of(folder), b = parts_of(to);
    std::size_t same = 0;
    while (same < a.size() && same + 1 < b.size() && core::fold_case(a[same]) == core::fold_case(b[same])) ++same;
    std::string out;
    for (std::size_t i = same; i < a.size(); ++i) out += "../";
    for (std::size_t i = same; i < b.size(); ++i) out += (i > same ? "/" : "") + b[i];
    return out;
}

// The folders a name is counted from, in the order the game looks.
std::vector<std::string> bases_of(const LookIn look, const std::string_view file) {
    const auto folder = folder_of(file);
    switch (look) {
    case LookIn::content: return {""};
    case LookIn::shapes: return {"SHAPES", ""};
    case LookIn::textures: return {"TEXTURES"};
    case LookIn::terrain_textures: return {"TERRTEX"};
    case LookIn::environments: return {"ENVFILES"};
    case LookIn::environment_textures: return {"ENVFILES/TEXTURES"};
    case LookIn::sounds: return {folder, "SOUND"};
    case LookIn::beside: return {folder};
    case LookIn::shape_images: return {"TEXTURES", folder};
    }
    return {};
}

std::function<void()>& step_hook() {
    static std::function<void()> hook;
    return hook;
}

void step_done() {
    if (step_hook()) step_hook()();
}

// Renames, once more when another program holds the file for a moment (an
// indexer, an antivirus). Never over a file that is there (fs::rename does).
bool rename_file(const fs::path& from, const fs::path& to, std::string& why) {
    std::error_code ec;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (fs::exists(to, ec) && !fs::equivalent(from, to, ec)) {
            why = trf("there is a file of this name: %s", utf8(to).c_str());
            return false;
        }
#ifdef _WIN32
        ec = MoveFileExW(from.c_str(), to.c_str(), 0) ? std::error_code() : std::error_code(static_cast<int>(GetLastError()), std::system_category());
#else
        fs::rename(from, to, ec);
#endif
        if (!ec) {
            step_done();
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    why = ec.message();
    return false;
}

bool replace_file(const fs::path& file, const std::string_view bytes) {
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (write_file_atomically(file, bytes)) {
            step_done();
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    return false;
}

// Gone, or never there.
bool remove_file(const fs::path& file) {
    std::error_code ec;
    for (int attempt = 0; attempt < 10; ++attempt) {
        if (fs::remove(file, ec)) step_done();
        if (!fs::exists(file, ec)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    return false;
}

fs::path journal_folder(const Project& project) { return project.library() / "move"; }

} // namespace

// ---- Names ----------------------------------------------------------------

NameChange::NameChange(ContentFiles before, std::vector<FileMove> moves) : before_(std::move(before)), after_(before_) {
    for (const auto& m : moves) after_.remove(m.from);
    for (const auto& m : moves) {
        after_.add(m.to);
        moves_[core::fold_case(m.from)] = m.to;
    }
}

std::string NameChange::moved(const std::string& file) const {
    const auto it = moves_.find(core::fold_case(file));
    return it == moves_.end() ? file : it->second;
}

std::optional<std::string> NameChange::name_for(const std::string_view file, const LookIn look, const std::string& text, const Found& target) const {
    if (target.where != Found::Where::content) return std::nullopt; // the game's file: no other name for it
    // From the folder the name was counted from first.
    std::vector<std::string> bases = bases_of(look, file);
    const auto old = before_.find(file, look, text);
    if (old.where == Found::Where::content)
        for (std::size_t i = 0; i < bases.size(); ++i) {
            const auto base = core::VirtualPath::parse(bases[i]);
            const auto at = base ? base->resolve(text) : std::nullopt;
            if (at && at->key() == core::fold_case(old.path)) {
                std::rotate(bases.begin(), bases.begin() + static_cast<std::ptrdiff_t>(i), bases.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                break;
            }
        }
    std::vector<std::string> names;
    for (const bool up : {false, true}) // "../" only when nothing else leads there
        for (const auto& base : bases) {
            auto name = relative_to(base, target.path);
            if (name.starts_with("../") == up) names.push_back(std::move(name));
        }
    const bool backward = text.find('\\') != std::string::npos && text.find('/') == std::string::npos;
    for (auto& name : names) {
        if (after_.find(file, look, name) != target) continue;
        if (backward) std::replace(name.begin(), name.end(), '/', '\\');
        return name;
    }
    return std::nullopt;
}

std::optional<std::string> NameChange::operator()(const std::string_view file, const LookIn look, const std::string& text) const {
    const auto old = before_.find(file, look, text);
    if (old.where != Found::Where::content) return std::nullopt;
    const auto new_file = moved(std::string(file));
    const Found wanted{Found::Where::content, moved(old.path)};
    if (after_.find(new_file, look, text) == wanted) return std::nullopt;
    return name_for(new_file, look, text, wanted);
}

// ---- The plan -------------------------------------------------------------

std::string why_not_name(const std::string_view path) {
    const auto parts = parts_of(path);
    if (parts.empty() || path.front() == '/' || path.back() == '/' || path.find("//") != std::string_view::npos) return tr("a name is needed");
    for (const auto& part : parts) {
        if (part == "." || part == "..") return tr("the new place must be inside the project's Content folder");
        for (const char c : part)
            if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>:\"|?*\\").find(c) != std::string_view::npos)
                return trf("a file's name cannot have this in it: %s", (static_cast<unsigned char>(c) < 0x20 ? std::string("(...)") : std::string(1, c)).c_str());
        if (part.back() == '.' || part.back() == ' ' || part.front() == ' ') return tr("a name cannot begin with a blank or end with a blank or a dot");
        if (part.find(".tmp-") != std::string::npos) return tr("a name with .tmp- in it is a temporary file's");
        auto stem = core::fold_case(part.substr(0, part.find('.')));
        static constexpr std::array<std::string_view, 6> reserved{"con", "prn", "aux", "nul", "com", "lpt"};
        if (stem.size() == 4 && stem[3] >= '1' && stem[3] <= '9') stem.resize(3);
        else if (stem == "com" || stem == "lpt") stem.clear();
        if (std::find(reserved.begin(), reserved.end(), stem) != reserved.end()) return trf("Windows keeps this name for itself: %s", part.c_str());
    }
    const auto first = core::fold_case(parts.front());
    if (parts.size() > 1 && (first == "scenes" || first == "terrain")) return tr("Content/Scenes and Content/Terrain are the built scenes' and ground's names: choose another folder");
    return {};
}

MovePlan plan_move(const Project& project, std::vector<FileMove> moves, const MoveOptions& options) {
    MovePlan plan;
    plan.files_there = options.files_there;
    ScanOptions scan;
    scan.in_game = options.in_game;
    const auto all = References::scan(project, scan, options.known);
    if (!all) {
        plan.error = tr("the project's files could not be read");
        return plan;
    }
    // The files before and after: with files moved by hand the disk has the
    // new ones already, the old names are put back to know what led there.
    ContentFiles before = all->content();
    for (auto& m : moves) {
        for (auto* text : {&m.from, &m.to}) std::replace(text->begin(), text->end(), '\\', '/');
        if (auto why = why_not_name(m.to); !why.empty()) {
            plan.error = m.to + ": " + why;
            return plan;
        }
    }
    if (options.files_there) {
        for (const auto& m : moves) {
            if (!before.has(m.to)) plan.error = trf("no such file: %s", m.to.c_str());
            else if (before.has(m.from)) plan.error = trf("there is a file of this name: %s", m.from.c_str());
            if (!plan.error.empty()) return plan;
        }
        // Several old names may lead to one file (copies made one).
        for (const auto& m : moves) before.remove(m.to);
        for (const auto& m : moves) before.add(m.from);
        plan.files = std::move(moves);
        plan.asked = plan.files.size();
    } else {
        std::set<std::string> going, taken;
        const auto add = [&](const std::string& from, const std::string& to) {
            if (!going.insert(core::fold_case(from)).second) return;
            plan.files.push_back({from, to});
        };
        for (const auto& m : moves) {
            if (const auto there = before.spelled(m.from)) {
                if (core::fold_case(extension_of(m.to)) != core::fold_case(extension_of(*there))) {
                    plan.error = trf("the extension stays %s: another one is another kind of file", extension_of(*there).c_str());
                    return plan;
                }
                add(*there, m.to);
                continue;
            }
            // A folder: every file in it.
            const auto prefix = core::fold_case(m.from) + "/";
            const auto count = plan.files.size();
            if (core::fold_case(m.to).starts_with(prefix)) {
                plan.error = tr("a folder cannot go into itself");
                return plan;
            }
            for (const auto& [key, name] : before.all())
                if (key.starts_with(prefix)) add(name, m.to + "/" + name.substr(prefix.size()));
            if (plan.files.size() == count) {
                plan.error = trf("no such file: %s", m.from.c_str());
                return plan;
            }
        }
        std::erase_if(plan.files, [](const FileMove& m) { return m.from == m.to; });
        plan.asked = plan.files.size();
        if (plan.files.empty()) {
            plan.error = tr("it is there already");
            return plan;
        }
        // What belongs to them by its name.
        for (std::size_t i = 0; !options.only_these && i < plan.asked; ++i) {
            const auto [from, to] = plan.files[i];
            const auto old_stem = from.substr(0, from.size() - extension_of(from).size()), new_stem = to.substr(0, to.size() - extension_of(to).size());
            for (const auto& name : before.belongings(from)) {
                std::string there;
                if (folder_of(name).size() != folder_of(from).size()) {
                    // A season's variant: the same folder beside the new place.
                    const auto variant = name_of(folder_of(name));
                    const auto folder = folder_of(to);
                    there = (folder.empty() ? "" : folder + "/") + variant + "/" + name_of(to);
                } else if (core::fold_case(name).starts_with(core::fold_case(from))) {
                    there = to + name.substr(from.size());
                } else {
                    there = new_stem + name.substr(old_stem.size());
                }
                // Another file's too (a.ace and a.png share a.material.json5): it stays.
                const auto owners = before.owners(name);
                const bool shared = std::any_of(owners.begin(), owners.end(), [&](const std::string& o) { return !going.contains(core::fold_case(o)); });
                if (shared) plan.warnings.push_back(trf("%s stays: another file has it too", name.c_str()));
                else add(name, there);
            }
            // A glTF's own buffers beside it, no other file's, go with it into another folder.
            if (folder_of(from) == folder_of(to)) continue;
            for (const auto& need : all->needs(from)) {
                if (need.reference->what.rfind("buffers", 0) != 0 || need.found->where != Found::Where::content) continue;
                const auto& buffer = need.found->path;
                if (folder_of(buffer) != folder_of(from)) continue;
                const auto users = all->used_by(buffer);
                if (std::any_of(users.begin(), users.end(), [&](const References::Use& u) { return !going.contains(core::fold_case(u.file->file)); })) continue;
                add(buffer, (folder_of(to).empty() ? "" : folder_of(to) + "/") + name_of(buffer));
            }
        }
        for (const auto& m : plan.files) {
            const auto key = core::fold_case(m.to);
            if (!taken.insert(key).second || (before.has(m.to) && !going.contains(key))) {
                plan.error = trf("there is a file of this name: %s", m.to.c_str());
                return plan;
            }
            // A file where a folder of the new name is wanted.
            for (auto folder = folder_of(m.to); !folder.empty(); folder = folder_of(folder))
                if (before.has(folder) && !going.contains(core::fold_case(folder))) {
                    plan.error = trf("there is a file of this name: %s", folder.c_str());
                    return plan;
                }
        }
    }
    plan.names = NameChange(before, plan.files);
    const auto& names = plan.names;

    // Every reference as it leads before and after; the same name of the
    // same place decided once.
    struct Decision {
        enum class Do : std::uint8_t { nothing, rewrite, leave, shadowed } what = Do::nothing;
        std::string text;
        std::string now, after;
    };
    std::unordered_map<std::string, Decision> known;
    std::set<std::string> shadowed;
    // A moved file is read under its new name when it went by hand.
    std::map<std::string, std::string> back;
    if (options.files_there)
        for (const auto& m : plan.files) back[core::fold_case(m.to)] = m.from;
    for (const auto* read : all->files()) {
        const auto was = back.find(core::fold_case(read->file));
        const std::string old_file = was == back.end() ? read->file : was->second;
        const bool by_hand = was != back.end();
        const std::string new_file = names.moved(old_file);
        if (!read->error.empty()) {
            plan.unread.push_back(read->file + ": " + read->error);
            if (read->references.empty()) continue;
        }
        std::vector<std::optional<std::string>> texts;
        std::size_t rewritten = 0;
        for (std::size_t i = 0; i < read->references.size(); ++i) {
            const auto& r = read->references[i];
            const auto key = (by_hand ? "h|" : "") + std::to_string(static_cast<int>(r.look)) + "|" + core::fold_case(folder_of(old_file)) + "|" + core::fold_case(folder_of(new_file)) + "|" + r.text;
            auto [it, fresh] = known.try_emplace(key);
            auto& d = it->second;
            if (fresh) {
                const auto led = names.before().find(old_file, r.look, r.text);
                if (led.where != Found::Where::missing) {
                    Found wanted = led;
                    if (led.where == Found::Where::content) wanted.path = names.moved(led.path);
                    const auto leads = names.after().find(new_file, r.look, r.text);
                    // A file moved by hand: its own names that lead somewhere
                    // from its new place were seen to (or suit it).
                    if (leads != wanted && !(by_hand && leads.where != Found::Where::missing)) {
                        d.now = led.path;
                        d.after = leads.where == Found::Where::missing ? std::string() : leads.path;
                        if (led.where == Found::Where::game) {
                            d.what = Decision::Do::shadowed;
                        } else if (auto name = names.name_for(new_file, r.look, r.text, wanted)) {
                            d.what = Decision::Do::rewrite;
                            d.text = std::move(*name);
                        } else {
                            d.what = Decision::Do::leave;
                        }
                    }
                }
            }
            if (d.what == Decision::Do::nothing) continue;
            if (d.what == Decision::Do::shadowed) {
                if (shadowed.insert(d.now + "|" + d.after).second)
                    plan.warnings.push_back(trf("%s will show the project's %s instead of the game's %s", old_file.c_str(), d.after.c_str(), d.now.c_str()));
                continue;
            }
            if (d.what == Decision::Do::rewrite && read->own && r.written != Written::binary) {
                if (texts.empty()) texts.resize(read->references.size());
                texts[i] = d.text;
                ++rewritten;
                continue;
            }
            plan.left.push_back({.file = old_file, .text = r.text, .line = r.line, .object = r.object, .leads_now = d.now, .leads_after = d.after});
        }
        if (rewritten == 0) continue;
        FileChange change{.file = new_file, .references = rewritten};
        const auto bytes = read_file(source_file(project, read->file));
        std::string why;
        std::optional<std::string> after;
        if (!bytes) why = tr("it cannot be read");
        else after = rewrite_references(read->file, *bytes, texts, why);
        if (!after) {
            plan.error = trf("the references in %s cannot be rewritten: %s", read->file.c_str(), why.c_str());
            return plan;
        }
        change.before = *bytes;
        change.after = std::move(*after);
        for (std::size_t i = 0; i < texts.size(); ++i)
            if (texts[i])
                if (const std::pair name{read->references[i].text, *texts[i]}; std::find(change.names.begin(), change.names.end(), name) == change.names.end() && change.names.size() < 100)
                    change.names.push_back(name);
        plan.changes.push_back(std::move(change));
    }
    // Files the game finds by their name and place, no reference to them.
    static constexpr std::array<std::string_view, 12> by_place{".trk", ".tdb", ".rdb", ".tit", ".rit", ".w", ".ws", ".t", ".raw", ".td", ".dat", ".haz"};
    for (std::size_t i = 0; i < plan.asked; ++i)
        if (const auto extension = core::fold_case(extension_of(plan.files[i].from)); std::find(by_place.begin(), by_place.end(), extension) != by_place.end())
            plan.warnings.push_back(trf("the game finds %s by its name and place: in another it may not", plan.files[i].from.c_str()));
    for (std::size_t i = 0; i < plan.asked; ++i)
        for (const auto& owner : names.before().owners(plan.files[i].from))
            if (names.moved(owner) == owner) plan.warnings.push_back(trf("%s belongs to %s by its name: apart they are not joined", plan.files[i].from.c_str(), owner.c_str()));
    return plan;
}

// ---- Doing it ---------------------------------------------------------------

namespace {

// Library/move: what a move under way does, for a program killed midway:
// journal.json5 and each changed file's bytes before and after. Beside it:
// `done`, the move is over (another program may hold the journal, and one
// alone is a move to put back); `placing`, of files that take each other's
// names: all are aside, they are being given the new ones.
bool move_under_way(const Project& project) {
    std::error_code ec;
    return fs::exists(journal_folder(project) / "journal.json5", ec) && !fs::exists(journal_folder(project) / "done", ec);
}

void drop_journal(const Project& project) {
    const auto folder = journal_folder(project);
    std::error_code ec;
    if (!fs::exists(folder, ec)) return;
    replace_file(folder / "done", "");
    // The journal first: without it the rest means nothing.
    if (remove_file(folder / "journal.json5")) fs::remove_all(folder, ec);
}

// A journal's name that leads into the project and nowhere else (not
// why_not_name: a file there may be called as no new one should).
bool inside_project(const std::string& file) {
    const auto parts = parts_of(file);
    return !parts.empty() && file.front() != '/' && file.find(':') == std::string::npos && std::find(parts.begin(), parts.end(), "..") == parts.end();
}

// Files that take each other's names (a and b exchanged).
bool crossed_names(const std::vector<FileMove>& files) {
    std::map<std::string, std::size_t> from;
    for (std::size_t i = 0; i < files.size(); ++i) from[core::fold_case(files[i].from)] = i;
    for (std::size_t i = 0; i < files.size(); ++i)
        if (const auto it = from.find(core::fold_case(files[i].to)); it != from.end() && it->second != i) return true;
    return false;
}

// Where the file `i` of a move waits for its new name.
fs::path aside_of(const fs::path& from, const std::size_t i) {
    auto aside = from;
    aside += ".tmp-move-" + std::to_string(i);
    return aside;
}

bool write_journal(const Project& project, const MovePlan& plan) {
    const auto folder = journal_folder(project);
    std::error_code ec;
    fs::remove_all(folder, ec);
    if (fs::exists(folder / "journal.json5", ec) || fs::exists(folder / "done", ec) || fs::exists(folder / "placing", ec)) return false;
    fs::create_directories(folder, ec);
    std::ostringstream out;
    out << "// openRTS: a move of files under way; put back when the project is opened.\n{\n  format: \"openrts-move/1\",\n  files: [\n";
    if (!plan.files_there)
        for (const auto& m : plan.files) out << "    { from: " << json5::quote(m.from) << ", to: " << json5::quote(m.to) << " },\n";
    out << "  ],\n  changes: [\n";
    for (std::size_t i = 0; i < plan.changes.size(); ++i) {
        // At its name on the disk before the move.
        std::string file = plan.changes[i].file;
        if (!plan.files_there)
            for (const auto& m : plan.files)
                if (m.to == file) file = m.from;
        out << "    { file: " << json5::quote(file) << ", bytes: \"" << i << "\" },\n";
        if (!write_file_atomically(folder / (std::to_string(i) + ".before"), plan.changes[i].before)
            || !write_file_atomically(folder / (std::to_string(i) + ".after"), plan.changes[i].after))
            return false;
    }
    out << "  ],\n}\n";
    // Last: a journal there has all it names.
    return write_file_atomically(folder / "journal.json5", out.str());
}

// The folders of `file` not there yet, the topmost last.
std::vector<fs::path> missing_folders(const fs::path& file) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (auto folder = file.parent_path(); !folder.empty() && !fs::exists(folder, ec); folder = folder.parent_path()) out.push_back(folder);
    return out;
}

} // namespace

bool apply_move(const Project& project, const MovePlan& plan, std::string& error) {
    if (!plan.ok()) {
        error = plan.error;
        return false;
    }
    // One before it that could not be wholly put back: its journal has what
    // was in the files, so that first.
    if (move_under_way(project)) {
        error = recover_move(project);
        return false;
    }
    std::error_code ec;
    std::map<std::string, std::string> back; // new name: old name
    if (!plan.files_there)
        for (const auto& m : plan.files) back[m.to] = m.from;
    const auto at_now = [&](const std::string& file) { // before the move
        const auto it = back.find(file);
        return source_file(project, it == back.end() ? file : it->second);
    };
    // Still as planned?
    for (const auto& change : plan.changes)
        if (read_file(at_now(change.file)) != change.before) {
            error = trf("%s changed meanwhile: look at the changes again", change.file.c_str());
            return false;
        }
    if (!plan.files_there)
        for (const auto& m : plan.files) {
            if (!fs::is_regular_file(source_file(project, m.from), ec)) {
                error = trf("no such file: %s", m.from.c_str());
                return false;
            }
            const auto to = source_file(project, m.to);
            // Its own name in another case, or one of the files that go.
            const bool going = std::any_of(plan.files.begin(), plan.files.end(), [&](const FileMove& o) { return core::fold_case(o.from) == core::fold_case(m.to); });
            if (!going && fs::exists(to, ec)) {
                error = trf("there is a file of this name: %s", m.to.c_str());
                return false;
            }
        }
    if (!write_journal(project, plan)) {
        drop_journal(project);
        error = trf("%s cannot be written", utf8(journal_folder(project)).c_str());
        return false;
    }
    std::vector<fs::path> made;
    std::size_t changed = 0;
    // The files that go; those that take each other's names first aside.
    struct Step {
        fs::path from, to;
    };
    std::vector<Step> steps;
    const bool crossed = !plan.files_there && crossed_names(plan.files);
    const auto placing = journal_folder(project) / "placing";
    if (!plan.files_there)
        for (std::size_t i = 0; i < plan.files.size(); ++i) {
            const auto from = source_file(project, plan.files[i].from);
            steps.push_back({from, crossed ? aside_of(from, i) : source_file(project, plan.files[i].to)});
        }
    if (crossed)
        for (std::size_t i = 0; i < plan.files.size(); ++i) steps.push_back({steps[i].to, source_file(project, plan.files[i].to)});
    std::size_t stepped = 0;
    const auto put_back = [&] {
        bool whole = true, named = true; // named: each file under its old name again
        std::string why;
        while (stepped > 0) {
            if (crossed && stepped == plan.files.size() && !remove_file(placing)) {
                whole = named = false;
                break;
            }
            --stepped;
            if (rename_file(steps[stepped].to, steps[stepped].from, why)) continue;
            whole = false;
            if (!crossed) continue;
            named = false; // the names of the rest hang on this one
            break;
        }
        while (changed > 0) {
            --changed;
            const auto file = at_now(plan.changes[changed].file);
            whole = named && fs::exists(file, ec) && replace_file(file, plan.changes[changed].before) && whole;
        }
        for (const auto& folder : made) fs::remove(folder, ec); // empty ones only
        // Not all of it: the journal stays for the next opening.
        if (whole) drop_journal(project);
        else error += " " + std::string(tr("Not everything could be put back: it will be when the project is opened again."));
    };
    for (; changed < plan.changes.size(); ++changed) {
        const auto& change = plan.changes[changed];
        if (!replace_file(at_now(change.file), change.after)) {
            error = trf("%s cannot be written", change.file.c_str());
            put_back();
            return false;
        }
    }
    for (; stepped < steps.size(); ++stepped) {
        const auto& step = steps[stepped];
        if (crossed && stepped == plan.files.size() && !replace_file(placing, "")) {
            error = trf("%s cannot be written", utf8(placing).c_str());
            put_back();
            return false;
        }
        for (auto& folder : missing_folders(step.to)) made.push_back(std::move(folder));
        fs::create_directories(step.to.parent_path(), ec);
        std::string why;
        if (!rename_file(step.from, step.to, why)) {
            error = trf("%s cannot be renamed: %s", utf8(step.from).c_str(), why.c_str());
            put_back();
            return false;
        }
    }
    drop_journal(project);
    // The folders the files left empty behind them.
    if (!plan.files_there)
        for (const auto& m : plan.files)
            for (auto folder = source_file(project, m.from).parent_path(); folder != project.content() && fs::is_directory(folder, ec) && fs::is_empty(folder, ec);
                 folder = folder.parent_path())
                if (!fs::remove(folder, ec)) break;
    return true;
}

std::vector<Lost> lost_files(const References& references, const std::vector<std::string>& gone) {
    // The files as they were with them; each name of a place looked up once.
    ContentFiles before = references.content();
    std::map<std::string, Lost> lost;
    for (const auto& g : gone) {
        if (before.has(g)) continue; // back again
        before.add(g);
        lost[core::fold_case(g)].file = g;
    }
    std::unordered_map<std::string, Lost*> known;
    for (const auto* read : references.files())
        for (const auto& r : read->references) {
            auto [it, fresh] = known.try_emplace(std::to_string(static_cast<int>(r.look)) + "|" + core::fold_case(folder_of(read->file)) + "|" + r.text);
            if (fresh)
                if (const auto led = before.find(read->file, r.look, r.text); led.where == Found::Where::content)
                    if (const auto at = lost.find(core::fold_case(led.path)); at != lost.end()) it->second = &at->second;
            if (!it->second) continue;
            // One held in memory has no place in a text (scene_references).
            const bool in_memory = r.line == 0 && r.what != "other";
            if (read->own && (r.written != Written::binary || in_memory)) ++it->second->references;
            else ++it->second->left;
        }
    std::vector<Lost> out;
    for (auto& [_, l] : lost)
        if (l.references + l.left > 0) out.push_back(std::move(l));
    return out;
}

MovePlan plan_back(const Project& project, const MovePlan& done, const MoveOptions& options) {
    std::vector<FileMove> moves;
    for (const auto& m : done.files) moves.push_back({m.to, m.from});
    MoveOptions back = options;
    back.only_these = true;
    auto plan = [&] {
        if (!done.files_there) return plan_move(project, moves, back);
        // The files stay where the hand put them; the names back.
        MovePlan only;
        only.files_there = true;
        only.files = moves;
        only.asked = moves.size();
        ScanOptions scan;
        scan.in_game = options.in_game;
        if (const auto all = References::scan(project, scan, options.known)) only.names = NameChange(all->content(), moves);
        else only.error = tr("the project's files could not be read");
        return only;
    }();
    if (!plan.ok()) return plan;
    // Each file as it was left gets its bytes of before.
    for (const auto& change : done.changes) {
        std::string old_name = change.file;
        if (!done.files_there)
            for (const auto& m : done.files)
                if (m.to == change.file) old_name = m.from;
        const auto now = read_file(source_file(project, change.file));
        if (!now) continue;
        const auto planned = std::find_if(plan.changes.begin(), plan.changes.end(), [&](const FileChange& c) { return c.file == old_name; });
        if (*now == change.after) {
            FileChange exact{.file = old_name, .before = change.after, .after = change.before, .references = change.references};
            for (const auto& [a, b] : change.names) exact.names.emplace_back(b, a);
            if (planned != plan.changes.end()) *planned = std::move(exact);
            else plan.changes.push_back(std::move(exact));
        } else if (done.files_there) {
            // Written since: the names that were changed, back.
            const auto read = read_references(change.file, *now);
            std::vector<std::optional<std::string>> texts(read.references.size());
            std::size_t count = 0;
            for (std::size_t i = 0; i < read.references.size(); ++i)
                for (const auto& [a, b] : change.names)
                    if (!texts[i] && read.references[i].text == b) {
                        texts[i] = a;
                        ++count;
                    }
            std::string why;
            if (count == 0) continue;
            if (auto after = rewrite_references(change.file, *now, texts, why))
                plan.changes.push_back({.file = change.file, .before = *now, .after = std::move(*after), .references = count});
        }
    }
    // Nothing to rewrite where the bytes are the same already.
    std::erase_if(plan.changes, [](const FileChange& c) { return c.before == c.after; });
    return plan;
}

std::string recover_move(const Project& project) {
    const auto folder = journal_folder(project);
    if (!move_under_way(project)) {
        drop_journal(project); // killed before the move began, or after it ended
        return {};
    }
    const auto text = read_file(folder / "journal.json5");
    const auto parsed = json5::parse(text.value_or(""));
    if (!text || !parsed.ok() || !parsed.value->is_object())
        return trf("%s does not read: a move of files may be half done", utf8(folder / "journal.json5").c_str());
    std::error_code ec;
    std::vector<std::string> trouble, since;
    const auto text_of = [](const json5::Value& v, const char* name) {
        const auto* x = v.is_object() ? v.find(name) : nullptr;
        return x && x->is_string() ? x->string : std::string();
    };
    std::vector<FileMove> files;
    if (const auto* list = parsed.value->find("files"); list && list->is_array())
        for (const auto& item : list->items) files.push_back({text_of(item, "from"), text_of(item, "to")});
    if (std::any_of(files.begin(), files.end(), [](const FileMove& m) { return !inside_project(m.from) || !inside_project(m.to); }))
        return trf("%s does not read: a move of files may be half done", utf8(folder / "journal.json5").c_str());
    std::string why;
    const auto rename = [&](const fs::path& from, const fs::path& to, const std::string& file) {
        fs::create_directories(to.parent_path(), ec);
        if (!rename_file(from, to, why)) trouble.push_back(file);
    };
    const auto old_place = [&](const std::size_t i) { return source_file(project, files[i].from); };
    const auto new_place = [&](const std::size_t i) { return source_file(project, files[i].to); };
    if (crossed_names(files)) {
        // Being given their new names: those that have them aside again.
        // Then all are aside or never went.
        if (fs::exists(folder / "placing", ec)) {
            for (std::size_t i = 0; i < files.size(); ++i)
                if (!fs::exists(aside_of(old_place(i), i), ec) && fs::exists(new_place(i), ec)) rename(new_place(i), aside_of(old_place(i), i), files[i].from);
            if (trouble.empty() && !remove_file(folder / "placing")) trouble.push_back(utf8(folder / "placing"));
        }
    } else {
        for (std::size_t i = files.size(); i-- > 0;) {
            if (!fs::exists(new_place(i), ec)) continue;
            // Both names there: it never went. Its name in another case: back.
            if (fs::exists(old_place(i), ec) && !fs::equivalent(old_place(i), new_place(i), ec)) continue;
            rename(new_place(i), old_place(i), files[i].from);
        }
    }
    if (trouble.empty())
        for (std::size_t i = 0; i < files.size(); ++i)
            if (const auto aside = aside_of(old_place(i), i); fs::exists(aside, ec)) rename(aside, old_place(i), files[i].from);
    if (const auto* changes = parsed.value->find("changes"); trouble.empty() && changes && changes->is_array())
        for (const auto& item : changes->items) {
            const auto file = text_of(item, "file"), bytes = text_of(item, "bytes");
            const auto before = read_file(folder / (bytes + ".before")), after = read_file(folder / (bytes + ".after"));
            if (!before || !after || !inside_project(file)) continue;
            const auto now = read_file(source_file(project, file));
            if (now == *after) {
                if (!replace_file(source_file(project, file), *before)) trouble.push_back(file);
            } else if (now && now != *before) {
                since.push_back(file);
            }
        }
    const auto listed = [](const std::vector<std::string>& names) {
        std::string list;
        for (const auto& n : names) list += (list.empty() ? "" : ", ") + n;
        return list;
    };
    if (!trouble.empty()) return trf("a move of files was cut short, and these could not be put back: %s", listed(trouble).c_str());
    drop_journal(project);
    if (!since.empty()) return trf("a move of files was cut short and is put back; these changed since and stay as they are, look at their references: %s", listed(since).c_str());
    return tr("a move of files was cut short: the files and references are put back as they were");
}

void on_move_step(std::function<void()> hook) { step_hook() = std::move(hook); }

} // namespace openrts::project
