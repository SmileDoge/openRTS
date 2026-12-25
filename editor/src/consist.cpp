#include <openrts/editor/consist.hpp>

#include <openrts/core/core.hpp>
#include <openrts/project/build.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

namespace openrts::editor {

using ui::tr;
using ui::trf;

namespace {

constexpr const char* trainset = "TRAINS/TRAINSET";

std::string lower_extension(const core::VirtualPath& path) {
    return core::fold_case(path.extension());
}

void collect_consists(const core::Vfs& vfs, const core::VirtualPath& folder, std::vector<std::string>& out, const int depth) {
    for (const auto& entry : vfs.list(folder)) {
        if (entry.directory) {
            if (depth < 8) collect_consists(vfs, entry.path, out, depth + 1);
        } else if (lower_extension(entry.path) == ".con") {
            out.push_back(entry.path.str());
        }
    }
}

std::vector<std::string> words_of(const std::string_view text) {
    std::vector<std::string> words;
    const auto folded = core::fold_case(text);
    std::size_t at = 0;
    while (at < folded.size()) {
        while (at < folded.size() && folded[at] == ' ') ++at;
        auto end = at;
        while (end < folded.size() && folded[end] != ' ') ++end;
        if (end > at) words.push_back(folded.substr(at, end - at));
        at = end;
    }
    return words;
}

std::string car_label(const formats::ConsistCar& car) {
    return car.folder + "/" + car.name;
}

} // namespace

std::vector<StockItem> list_stock(const core::Vfs& vfs) {
    std::vector<StockItem> stock;
    const auto root = core::VirtualPath::parse(trainset);
    if (!root) return stock;
    for (const auto& folder : vfs.list(*root)) {
        if (!folder.directory) continue;
        const std::string folder_name(folder.path.filename());
        for (const auto& entry : vfs.list(folder.path)) {
            if (entry.directory) continue;
            const auto extension = lower_extension(entry.path);
            if (extension != ".eng" && extension != ".wag") continue;
            const auto file = entry.path.filename();
            stock.push_back({.folder = folder_name, .name = std::string(file.substr(0, file.size() - 4)), .engine = extension == ".eng"});
        }
    }
    std::sort(stock.begin(), stock.end(), [](const StockItem& a, const StockItem& b) {
        const auto fa = core::fold_case(a.folder), fb = core::fold_case(b.folder);
        if (fa != fb) return fa < fb;
        return core::fold_case(a.name) < core::fold_case(b.name);
    });
    return stock;
}

std::vector<std::string> list_consists(const core::Vfs& vfs) {
    std::vector<std::string> consists;
    for (const char* folder : {"TRAINS/CONSISTS_RTS", "TRAINS/CONSISTS"})
        if (const auto path = core::VirtualPath::parse(folder)) collect_consists(vfs, *path, consists, 0);
    return consists;
}

std::vector<const StockItem*> find_stock(const std::vector<StockItem>& stock, const std::string_view search, const bool engines, const bool wagons,
                                         const std::size_t limit) {
    std::vector<const StockItem*> found;
    const auto words = words_of(search);
    for (const auto& item : stock) {
        if (found.size() >= limit) break;
        if (item.engine ? !engines : !wagons) continue;
        if (!words.empty()) {
            const auto text = core::fold_case(item.folder + "/" + item.name);
            if (!std::all_of(words.begin(), words.end(), [&](const std::string& word) { return text.find(word) != std::string::npos; })) continue;
        }
        found.push_back(&item);
    }
    return found;
}

ConsistCarInfo car_info(const core::Vfs& vfs, const std::string_view folder, const std::string_view name, const bool engine) {
    ConsistCarInfo info;
    const auto path = formats::wagon_path(folder, name, engine);
    info.file_there = !path.empty() && vfs.exists(path);
    if (!info.file_there) return info;
    const auto car = formats::load_wagon(vfs, folder, name, engine);
    if (!car.ok()) {
        info.error = car.error;
        return info;
    }
    info.title = car.display_name;
    info.kind = car.kind;
    info.has_engine = car.engine.has_value();
    info.length = car.length;
    info.mass = car.mass;
    // As the simulation counts them (simulation/train.cpp).
    info.axles = car.engine && car.engine->num_axles > 0 ? static_cast<int>(car.engine->num_axles)
                 : car.wheels >= 2 && car.wheels <= 12 ? car.wheels
                                                       : 4;
    info.shape = car.shape;
    if (!car.shape.empty()) {
        const auto shape = core::VirtualPath::parse(std::string(trainset) + "/" + std::string(folder) + "/" + car.shape);
        info.shape_there = shape && vfs.exists(*shape);
    }
    // RTS: couplings[0] at the joint behind the car, [1] at the one ahead.
    info.coupler_front = car.couplings[1].type;
    info.coupler_rear = car.couplings[0].type;
    return info;
}

std::string coupler_name(const std::uint8_t type) {
    switch (type) {
    case 0: return tr("automatic coupler");
    case 1: return tr("bar coupling");
    case 2: return tr("chain coupling");
    default: return tr("another coupling");
    }
}

std::string consist_issue_text(const ConsistIssue& issue) {
    const auto number = issue.car + 1;
    switch (issue.kind) {
    case ConsistIssueKind::empty: return tr("The consist is empty: add a car");
    case ConsistIssueKind::no_engine: return tr("No locomotive in the consist");
    case ConsistIssueKind::unnamed: return trf("Car %zu: its block names no file", number);
    case ConsistIssueKind::no_file: return trf("Car %zu (%s): its file is not there: %s", number, issue.name.c_str(), issue.detail.c_str());
    case ConsistIssueKind::unreadable: return trf("Car %zu (%s): its file cannot be read: %s", number, issue.name.c_str(), issue.detail.c_str());
    case ConsistIssueKind::no_model: return trf("Car %zu (%s): its file names no model", number, issue.name.c_str());
    case ConsistIssueKind::model_missing: return trf("Car %zu (%s): its model is not there: %s", number, issue.name.c_str(), issue.detail.c_str());
    case ConsistIssueKind::couplers: return trf("Cars %zu and %zu: different couplers (%s)", number, number + 1, issue.detail.c_str());
    }
    return {};
}

std::vector<ConsistIssue> check_consist(const std::vector<formats::ConsistCar>& cars, const std::vector<ConsistCarInfo>& infos) {
    std::vector<ConsistIssue> issues;
    if (cars.empty()) {
        issues.push_back({.kind = ConsistIssueKind::empty});
        return issues;
    }
    bool engine = false;
    for (std::size_t i = 0; i < cars.size(); ++i) {
        const auto& car = cars[i];
        engine = engine || car.engine;
        if (car.name.empty()) {
            issues.push_back({.kind = ConsistIssueKind::unnamed, .car = i});
            continue;
        }
        if (i >= infos.size()) continue;
        const auto& info = infos[i];
        const auto label = car_label(car);
        if (!info.file_there) {
            issues.push_back({.kind = ConsistIssueKind::no_file, .car = i, .name = label, .detail = formats::wagon_path(car.folder, car.name, car.engine).str()});
        } else if (!info.error.empty()) {
            issues.push_back({.kind = ConsistIssueKind::unreadable, .car = i, .name = label, .detail = info.error});
        } else if (info.shape.empty()) {
            issues.push_back({.kind = ConsistIssueKind::no_model, .car = i, .name = label});
        } else if (!info.shape_there) {
            issues.push_back({.kind = ConsistIssueKind::model_missing, .car = i, .name = label, .detail = info.shape});
        }
    }
    // Each joint: the rear end of the car ahead against the front end of the
    // car behind (a turned car's ends change places).
    for (std::size_t i = 0; i + 1 < cars.size() && i + 1 < infos.size(); ++i) {
        if (!infos[i].read() || !infos[i + 1].read()) continue;
        const auto ahead = cars[i].flipped ? infos[i].coupler_front : infos[i].coupler_rear;
        const auto behind = cars[i + 1].flipped ? infos[i + 1].coupler_rear : infos[i + 1].coupler_front;
        if (ahead == behind) continue;
        issues.push_back({.kind = ConsistIssueKind::couplers, .warning = true, .car = i, .detail = coupler_name(ahead) + " / " + coupler_name(behind)});
    }
    if (!engine) issues.push_back({.kind = ConsistIssueKind::no_engine, .warning = true});
    return issues;
}

ConsistTotals consist_totals(const std::vector<formats::ConsistCar>& cars, const std::vector<ConsistCarInfo>& infos) {
    ConsistTotals totals;
    totals.cars = cars.size();
    for (std::size_t i = 0; i < cars.size(); ++i) {
        totals.engines += cars[i].engine ? 1 : 0;
        if (i >= infos.size() || !infos[i].read()) {
            ++totals.unread;
            continue;
        }
        totals.length += infos[i].length;
        totals.mass += infos[i].mass;
        totals.axles += infos[i].axles;
    }
    return totals;
}

bool path_inside(const std::filesystem::path& file, const std::filesystem::path& root) {
    if (root.empty()) return false;
    std::error_code error;
    const auto full = std::filesystem::weakly_canonical(file, error);
    if (error) return true; // not to be told apart: taken as inside
    const auto base = std::filesystem::weakly_canonical(root, error);
    if (error) return true;
    const auto a = core::fold_case(core::path_text(full.lexically_normal()));
    auto b = core::fold_case(core::path_text(base.lexically_normal()));
    while (!b.empty() && (b.back() == '/' || b.back() == '\\')) b.pop_back();
    if (a.size() < b.size() || a.compare(0, b.size(), b) != 0) return false;
    return a.size() == b.size() || a[b.size()] == '/' || a[b.size()] == '\\';
}

struct ConsistModel::Session {
    ConsistModel* model = nullptr;
};

ConsistModel::ConsistModel() = default;

ConsistModel::~ConsistModel() {
    if (session_) session_->model = nullptr;
}

void ConsistModel::set_vfs(const core::Vfs* vfs) {
    if (vfs_ == vfs) return;
    vfs_ = vfs;
    cache_.clear();
    cache_generation_ = ~std::uint64_t{0};
    refreshed_ = ~std::uint64_t{0};
}

void ConsistModel::choose(const std::size_t index) noexcept {
    chosen_ = cars().empty() ? 0 : (std::min)(index, cars().size() - 1);
}

void ConsistModel::set_document(formats::ConsistDocument document, const std::size_t chosen) {
    document_ = std::move(document);
    ++revision_;
    choose(chosen);
}

void ConsistModel::opened(formats::ConsistDocument document, std::filesystem::path file, std::string from) {
    if (session_) session_->model = nullptr;
    session_ = std::make_shared<Session>();
    session_->model = this;
    saved_ = document;
    file_ = std::move(file);
    from_ = std::move(from);
    set_document(std::move(document), 0);
}

std::string ConsistModel::make_new(const std::string_view name) {
    auto document = formats::ConsistDocument::make(name.empty() ? std::string_view("consist") : name);
    if (!document.ok()) return document.error();
    opened(std::move(document), {}, {});
    // Nothing of it is on the disk yet.
    saved_ = {};
    return {};
}

std::string ConsistModel::open_bytes(const std::string_view bytes, std::string from) {
    auto document = formats::ConsistDocument::parse(bytes);
    if (!document.ok()) return trf("%s is not a consist: %s", from.c_str(), document.error().c_str());
    opened(std::move(document), {}, std::move(from));
    return {};
}

std::string ConsistModel::open_file(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) return trf("%s cannot be opened", core::path_text(file).c_str());
    const std::string bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (const auto error = open_bytes(bytes, core::path_text(file)); !error.empty()) return error;
    file_ = file;
    return {};
}

std::string ConsistModel::open_game(const std::string_view name) {
    if (!vfs_) return tr("the game's files are not read yet");
    const auto path = formats::find_consist(*vfs_, name);
    if (!path) return trf("no consist %s among the game's files", std::string(name).c_str());
    std::string error;
    const auto bytes = vfs_->read(*path, &error);
    if (!bytes) return trf("%s cannot be opened", path->str().c_str()) + (error.empty() ? std::string() : ": " + error);
    return open_bytes(*bytes, path->str());
}

void ConsistModel::close() {
    if (session_) session_->model = nullptr;
    session_.reset();
    document_ = {};
    saved_ = {};
    file_.clear();
    from_.clear();
    chosen_ = 0;
    ++revision_;
}

bool ConsistModel::own_file() const {
    return !file_.empty() && !path_inside(file_, installation_);
}

std::string ConsistModel::save(const std::filesystem::path& file) {
    if (!open()) return tr("no consist is open");
    if (file.empty()) return tr("give the consist's file a name");
    if (path_inside(file, installation_))
        return trf("%s is inside the game's folder: the consist editor never writes there", core::path_text(file).c_str());
    std::error_code error;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), error);
    if (!project::write_file_atomically(file, document_.bytes())) return trf("%s cannot be written", core::path_text(file).c_str());
    saved_ = document_;
    file_ = file;
    from_ = core::path_text(file);
    return {};
}

template <typename Edit> std::string ConsistModel::step(const char* name, const std::size_t chosen_after, Edit&& edit) {
    if (!open()) return tr("no consist is open");
    auto after = document_;
    edit(after);
    if (after == document_) return {};
    if (undo_) {
        auto was = std::make_shared<const formats::ConsistDocument>(document_);
        auto now = std::make_shared<const formats::ConsistDocument>(after);
        const std::weak_ptr<Session> session = session_;
        const auto chosen_before = chosen_;
        const auto put = [session](const std::shared_ptr<const formats::ConsistDocument>& document, const std::size_t chosen) {
            return [session, document, chosen] {
                if (const auto held = session.lock(); held && held->model) held->model->set_document(*document, chosen);
            };
        };
        undo_->push({.name = name, .undo = put(was, chosen_before), .redo = put(now, chosen_after), .bytes = was->text().size() + now->text().size() + 256});
    }
    set_document(std::move(after), chosen_after);
    return {};
}

std::string ConsistModel::add(std::size_t at, const StockItem& car, const bool flipped) {
    if (car.name.empty() || car.folder.empty()) return tr("choose a car to add");
    at = (std::min)(at, cars().size());
    return step(tr("Add a car"), at, [&](formats::ConsistDocument& document) { document.insert(at, car.engine, car.name, car.folder, flipped); });
}

std::string ConsistModel::remove(const std::size_t index) {
    if (index >= cars().size()) return tr("no such car in the consist");
    return step(tr("Remove a car"), index, [&](formats::ConsistDocument& document) { document.remove(index); });
}

std::string ConsistModel::move(const std::size_t from, const std::size_t to) {
    if (from >= cars().size() || to >= cars().size()) return tr("no such car in the consist");
    return step(tr("Move a car"), to, [&](formats::ConsistDocument& document) { document.move(from, to); });
}

std::string ConsistModel::flip(const std::size_t index) {
    if (index >= cars().size()) return tr("no such car in the consist");
    return step(tr("Turn a car round"), index, [&](formats::ConsistDocument& document) { document.set_flipped(index, !document.cars()[index].flipped); });
}

std::string ConsistModel::duplicate(const std::size_t index) {
    if (index >= cars().size()) return tr("no such car in the consist");
    return step(tr("Copy a car"), index + 1, [&](formats::ConsistDocument& document) { document.duplicate(index); });
}

std::string ConsistModel::rename(const std::string_view name) {
    if (name.empty()) return tr("give the consist a name");
    return step(tr("Rename the consist"), chosen_, [&](formats::ConsistDocument& document) { document.set_name(name); });
}

void ConsistModel::refresh() {
    const auto generation = vfs_ ? vfs_->generation() : 0;
    if (refreshed_ == revision_ && cache_generation_ == generation) return;
    if (cache_generation_ != generation) {
        cache_.clear();
        cache_generation_ = generation;
    }
    refreshed_ = revision_;
    infos_.clear();
    for (const auto& car : cars()) {
        if (!vfs_) break; // nothing to read them from: the files are not checked
        if (car.name.empty()) {
            infos_.emplace_back();
            continue;
        }
        const auto key = core::fold_case(car.folder + "/" + car.name + (car.engine ? ".eng" : ".wag"));
        auto it = cache_.find(key);
        if (it == cache_.end()) it = cache_.emplace(key, car_info(*vfs_, car.folder, car.name, car.engine)).first;
        infos_.push_back(it->second);
    }
    issues_ = open() ? check_consist(cars(), infos_) : std::vector<ConsistIssue>{};
}

const std::vector<ConsistCarInfo>& ConsistModel::infos() {
    refresh();
    return infos_;
}

ConsistTotals ConsistModel::totals() {
    refresh();
    return consist_totals(cars(), infos_);
}

const std::vector<ConsistIssue>& ConsistModel::issues() {
    refresh();
    return issues_;
}

} // namespace openrts::editor
