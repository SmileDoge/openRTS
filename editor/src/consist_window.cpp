#include "consist_window.hpp"

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/game_view.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <set>

namespace openrts::editor {

using ui::tr;
using ui::trf;
namespace json5 = core::json5;

namespace {

constexpr const char* window_id = "###editor_consist";
constexpr const char* car_payload = "OPENRTS_CONSIST_CAR";
constexpr float unread_length = 14.0f; // m: a car whose file is not read, in the side view
constexpr std::size_t most_shown = 5000;

const ImVec4 error_colour{1.0f, 0.45f, 0.40f, 1.0f};
const ImVec4 warning_colour{1.0f, 0.78f, 0.35f, 1.0f};

// A caption on its own line, then the field as wide as its place.
bool text_field(const char* caption, const char* id, char* buffer, const std::size_t size, const ImGuiInputTextFlags flags = 0) {
    ui::wrapped_text(caption);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::InputText(id, buffer, size, flags);
}

void put(char* buffer, const std::size_t size, const std::string& text) {
    std::snprintf(buffer, size, "%s", text.c_str());
}

// A problem's few words for the table's column.
const char* short_issue(const ConsistIssueKind kind) {
    switch (kind) {
    case ConsistIssueKind::empty: return tr("empty");
    case ConsistIssueKind::no_engine: return tr("no locomotive");
    case ConsistIssueKind::unnamed: return tr("names no file");
    case ConsistIssueKind::no_file: return tr("no file");
    case ConsistIssueKind::unreadable: return tr("file not read");
    case ConsistIssueKind::no_model: return tr("no model named");
    case ConsistIssueKind::model_missing: return tr("model missing");
    case ConsistIssueKind::couplers: return tr("another coupler behind");
    }
    return "";
}

const char* kind_name(const ConsistCarInfo& info, const bool engine) {
    if (engine || info.has_engine) return tr("locomotive");
    switch (info.kind) {
    case formats::WagonKind::passenger: return tr("passenger car");
    case formats::WagonKind::freight: return tr("freight car");
    case formats::WagonKind::tender: return tr("tender");
    default: return tr("car");
    }
}

std::string file_name_of(const std::string& path) {
    const auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

} // namespace

void ConsistWindow::update(const ConsistFrame& frame) {
    frame_ = frame;
    model_.set_undo(frame.undo);
    model_.set_vfs(frame.vfs);
    model_.set_installation(frame.installation);
    if (!frame.vfs) return;
    if (!window_open_ && listed_vfs_ == nullptr) return; // listed when first wanted (the window, a tool)
    const auto generation = frame.vfs->generation();
    if (listed_vfs_ == frame.vfs && listed_generation_ == generation) return;
    listed_vfs_ = frame.vfs;
    listed_generation_ = generation;
    stock_ = list_stock(*frame.vfs);
    consists_ = list_consists(*frame.vfs);
    stock_infos_.clear();
    found_key_.clear();
    stock_choice_ = -1;
    consist_choice_ = -1;
}

namespace {

// A consist's name as its file's: none of the characters a file's may not have.
[[nodiscard]] std::filesystem::path file_name(std::string name) {
    for (auto& c : name)
        if (static_cast<unsigned char>(c) < 0x20 || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos) c = '_';
    if (name.empty()) name = "consist";
    return core::utf8_path(name + ".con");
}

} // namespace

std::filesystem::path ConsistWindow::default_folder() const {
    if (frame_.project) return frame_.project->root / "Trains" / "CONSISTS";
    return project::default_projects_folder().parent_path() / "Consists";
}

void ConsistWindow::say(std::string text, const bool error) {
    message_ = std::move(text);
    message_error_ = error;
}

const ConsistCarInfo& ConsistWindow::stock_info(const StockItem& item) {
    const auto key = item.folder + "/" + item.name + (item.engine ? ".eng" : ".wag");
    auto it = stock_infos_.find(key);
    if (it == stock_infos_.end())
        it = stock_infos_.emplace(key, frame_.vfs ? car_info(*frame_.vfs, item.folder, item.name, item.engine) : ConsistCarInfo{}).first;
    return it->second;
}

std::string ConsistWindow::save_to(const std::filesystem::path& file) {
    auto target = file;
    if (core::fold_case(core::path_text(target.extension())) != ".con") target += ".con";
    const auto error = model_.save(target);
    if (error.empty()) say(trf("Saved: %s", core::path_text(target).c_str()));
    else say(error, true);
    return error;
}

std::string ConsistWindow::show_on_track(const bool show) {
    if (!frame_.bridge || !frame_.bridge->show_consist) return tr("the game cannot show a consist here");
    if (!show) {
        const bool was = on_track_;
        on_track_ = false;
        return was ? frame_.bridge->show_consist({}) : std::string();
    }
    if (!model_.open() || model_.cars().empty()) {
        if (on_track_) (void)frame_.bridge->show_consist({});
        on_track_ = false;
        return tr("the consist is empty: nothing to show");
    }
    const auto file = frame_.user_data / "consist_preview" / "preview.con";
    std::error_code made;
    std::filesystem::create_directories(file.parent_path(), made);
    shown_revision_ = model_.revision();
    if (!project::write_file_atomically(file, model_.document().bytes())) {
        on_track_ = false;
        return trf("%s cannot be written", core::path_text(file).c_str());
    }
    const auto error = frame_.bridge->show_consist(file);
    on_track_ = error.empty();
    return error;
}

void ConsistWindow::ask(const Ask what, std::string argument) {
    asked_ = what;
    asked_argument_ = std::move(argument);
    if (model_.unsaved()) confirm_open_ = true;
    else run_asked();
}

void ConsistWindow::run_asked() {
    std::string error;
    switch (asked_) {
    case Ask::make_new: error = model_.make_new(asked_argument_); break;
    case Ask::open_game: error = model_.open_game(asked_argument_); break;
    case Ask::open_file: error = model_.open_file(core::utf8_path(asked_argument_)); break;
    case Ask::none: break;
    }
    if (!error.empty()) say(error, true);
    else if (asked_ == Ask::make_new) say(tr("A new consist: add cars from the list on the left."));
    else if (asked_ != Ask::none) say(trf("Opened: %s", model_.from().c_str()));
    asked_ = Ask::none;
    asked_argument_.clear();
}

void ConsistWindow::toolbar() {
    if (ImGui::Button(tr("New consist"))) {
        put(new_name_, sizeof new_name_, "");
        new_open_ = true;
    }
    ui::same_line_for(tr("Open a consist..."));
    if (ImGui::Button(tr("Open a consist..."))) open_open_ = true;
    ImGui::BeginDisabled(!model_.open());
    ui::same_line_for(tr("Save the consist"));
    if (ImGui::Button(tr("Save the consist"))) {
        if (model_.own_file()) {
            (void)save_to(model_.file());
        } else {
            save_open_ = true;
        }
    }
    ui::same_line_for(tr("Save as..."));
    if (ImGui::Button(tr("Save as..."))) save_open_ = true;
    ImGui::EndDisabled();
    const bool can_show = frame_.bridge && frame_.bridge->show_consist && model_.open() && !model_.cars().empty();
    ImGui::BeginDisabled(!can_show && !on_track_);
    const char* label = on_track_ ? tr("Take off the track") : tr("Show on the track");
    ui::same_line_for(label);
    if (ImGui::Button(label)) {
        const auto error = show_on_track(!on_track_);
        if (!error.empty()) say(trf("Not shown on the track: %s", error.c_str()), true);
        else say(on_track_ ? tr("The consist stands on the track beside the Edit camera.") : tr("The consist is taken off the track."));
    }
    ImGui::EndDisabled();
}

void ConsistWindow::stock_pane(const float height) {
    ImGui::BeginChild("##stock", {0.0f, height});
    ImGui::SeparatorText(tr("Cars to take"));
    text_field(tr("Search (a name or a folder)"), "##stock_search", search_, sizeof search_);
    ImGui::Checkbox(tr("Locomotives"), &show_engines_);
    ui::same_line_for(tr("Wagons"));
    ImGui::Checkbox(tr("Wagons"), &show_wagons_);
    const auto key = std::string(search_) + (show_engines_ ? "|e" : "|") + (show_wagons_ ? "w|" : "|") + std::to_string(listed_generation_);
    if (key != found_key_) {
        found_key_ = key;
        found_ = find_stock(stock_, search_, show_engines_, show_wagons_, most_shown);
        stock_choice_ = -1;
    }
    if (!frame_.vfs) ui::wrapped_hint(tr("The game's files are not read yet."));
    else if (found_.size() >= most_shown) ui::wrapped_hint(trf("The first %zu shown: narrow the search.", most_shown).c_str());
    else ui::wrapped_hint(trf("Found: %zu of %zu", found_.size(), stock_.size()).c_str());
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float below = line * 3.4f + ImGui::GetFrameHeightWithSpacing() * 2.0f;
    const float list_height = (std::max)(ImGui::GetContentRegionAvail().y - below, line * 4.0f);
    std::optional<StockItem> add_now;
    if (ImGui::BeginChild("##stock_list", {0.0f, list_height}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(found_.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& item = *found_[static_cast<std::size_t>(i)];
                ImGui::PushID(i);
                const std::string label = item.name + "   (" + item.folder + ")";
                if (item.engine) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.62f, 0.80f, 1.0f, 1.0f});
                if (ImGui::Selectable(label.c_str(), i == stock_choice_, ImGuiSelectableFlags_AllowDoubleClick)) {
                    stock_choice_ = i;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) add_now = item;
                }
                if (item.engine) ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();
    const StockItem* chosen = stock_choice_ >= 0 && static_cast<std::size_t>(stock_choice_) < found_.size() ? found_[static_cast<std::size_t>(stock_choice_)] : nullptr;
    if (chosen) {
        const auto& info = stock_info(*chosen);
        std::string text = chosen->name + " (" + chosen->folder + "): ";
        if (!info.file_there) text += tr("its file is not there");
        else if (!info.error.empty()) text += trf("not read: %s", info.error.c_str());
        else text += trf("%s, %.2f m, %.1f t, %d axles", kind_name(info, chosen->engine), static_cast<double>(info.length), static_cast<double>(info.mass) / 1000.0, info.axles);
        ui::wrapped_text(text.c_str());
    } else {
        ui::wrapped_hint(tr("Double click: to the end."));
    }
    ImGui::BeginDisabled(!chosen || !model_.open());
    if (ui::wrapped_button(tr("Add to the end")) && chosen) add_now = *chosen;
    const bool before = ui::wrapped_button(tr("Put before the chosen car"));
    ImGui::EndDisabled();
    if (before && chosen && model_.open()) {
        const auto error = model_.add(model_.chosen(), *chosen);
        if (!error.empty()) say(error, true);
    } else if (add_now && model_.open()) {
        const auto error = model_.add(model_.cars().size(), *add_now);
        if (!error.empty()) say(error, true);
    }
    ImGui::EndChild();
}

void ConsistWindow::side_view(const float height) {
    const auto& cars = model_.cars();
    const auto& infos = model_.infos();
    const auto& issues = model_.issues();
    std::set<std::size_t> errors, warnings;
    for (const auto& issue : issues) {
        if (issue.car == ConsistIssue::whole) continue;
        (issue.warning ? warnings : errors).insert(issue.car);
    }
    ImGui::BeginChild("##side", {0.0f, height}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    double total = 0.0;
    for (std::size_t i = 0; i < cars.size(); ++i) total += i < infos.size() && infos[i].read() && infos[i].length > 1.0f ? infos[i].length : unread_length;
    const float em = ImGui::GetFontSize();
    const float width = ImGui::GetContentRegionAvail().x;
    // The whole consist in the width when its cars stay readable, else to
    // scroll sideways.
    const float scale = std::clamp(total > 0.0 ? width / static_cast<float>(total) : 1.0f, em * 0.16f, em * 0.8f);
    const float box = (std::max)(em * 1.9f, height - em * 2.4f);
    auto* draw = ImGui::GetWindowDrawList();
    std::optional<std::pair<std::size_t, std::size_t>> moved;
    for (std::size_t i = 0; i < cars.size(); ++i) {
        const bool read = i < infos.size() && infos[i].read() && infos[i].length > 1.0f;
        const float length = read ? infos[i].length : unread_length;
        const float w = (std::max)(length * scale - 2.0f, em * 0.5f);
        ImGui::PushID(static_cast<int>(i));
        if (i > 0) ImGui::SameLine(0.0f, 2.0f);
        if (ImGui::InvisibleButton("##car", {w, box})) model_.choose(i);
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const bool chosen = i == model_.chosen();
        const ImU32 fill = !read ? IM_COL32(110, 70, 70, 255) : cars[i].engine ? IM_COL32(52, 96, 150, 255) : IM_COL32(88, 96, 104, 255);
        draw->AddRectFilled(a, b, ImGui::IsItemHovered() ? IM_COL32(120, 132, 150, 255) : fill, 3.0f);
        // The car's own front end: a wedge (a turned car's looks to the tail).
        const float tip = (std::min)(em * 0.45f, w * 0.4f);
        const float mid = (a.y + b.y) * 0.5f;
        if (cars[i].flipped) draw->AddTriangleFilled({b.x - 1.0f, mid}, {b.x - 1.0f - tip, mid - tip}, {b.x - 1.0f - tip, mid + tip}, IM_COL32(255, 210, 120, 255));
        else draw->AddTriangleFilled({a.x + 1.0f, mid}, {a.x + 1.0f + tip, mid - tip}, {a.x + 1.0f + tip, mid + tip}, IM_COL32(210, 220, 230, 255));
        const std::string number = std::to_string(i + 1);
        const auto size = ImGui::CalcTextSize(number.c_str());
        if (size.x + tip * 2.0f + 6.0f < w) draw->AddText({(a.x + b.x - size.x) * 0.5f, a.y + 2.0f}, IM_COL32(235, 235, 235, 255), number.c_str());
        if (errors.contains(i)) draw->AddRect(a, b, ImGui::GetColorU32(error_colour), 3.0f, 0, 2.0f);
        else if (warnings.contains(i)) draw->AddLine({b.x + 1.0f, a.y}, {b.x + 1.0f, b.y}, ImGui::GetColorU32(warning_colour), 3.0f);
        if (chosen) draw->AddRect({a.x - 1.0f, a.y - 1.0f}, {b.x + 1.0f, b.y + 1.0f}, IM_COL32(255, 235, 90, 255), 3.0f, 0, 2.5f);
        if (ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload(car_payload, &i, sizeof i);
            ImGui::TextUnformatted(trf("Car %zu: drop it on the car whose place it takes", i + 1).c_str());
            ImGui::EndDragDropSource();
        }
        if (ImGui::BeginDragDropTarget()) {
            if (const auto* payload = ImGui::AcceptDragDropPayload(car_payload); payload && payload->DataSize == sizeof(std::size_t)) {
                std::size_t from = 0;
                std::memcpy(&from, payload->Data, sizeof from);
                moved = std::pair{from, i};
            }
            ImGui::EndDragDropTarget();
        }
        ImGui::PopID();
    }
    if (cars.empty()) ui::wrapped_hint(tr("No cars yet: add one from the list on the left."));
    ImGui::EndChild();
    if (moved) {
        const auto error = model_.move(moved->first, moved->second);
        if (!error.empty()) say(error, true);
    }
}

void ConsistWindow::cars_table(const float height) {
    const auto& cars = model_.cars();
    const auto& infos = model_.infos();
    const auto& issues = model_.issues();
    constexpr ImGuiTableFlags flags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_BordersOuter | ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit;
    if (!ImGui::BeginTable("##consist_cars", 7, flags, {0.0f, height})) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn(tr("No."));
    ImGui::TableSetupColumn(tr("Car"));
    ImGui::TableSetupColumn(tr("Folder"));
    ImGui::TableSetupColumn(tr("Length, m"));
    ImGui::TableSetupColumn(tr("Mass, t"));
    ImGui::TableSetupColumn(tr("Turned"));
    ImGui::TableSetupColumn(tr("Problem"));
    ImGui::TableHeadersRow();
    for (std::size_t i = 0; i < cars.size(); ++i) {
        const auto& car = cars[i];
        const ConsistCarInfo* info = i < infos.size() ? &infos[i] : nullptr;
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(static_cast<int>(i));
        const bool chosen = i == model_.chosen();
        if (ImGui::Selectable(std::to_string(i + 1).c_str(), chosen, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) model_.choose(i);
        if (chosen && table_choice_ != i) {
            ImGui::SetScrollHereY(0.5f);
            table_choice_ = i;
        }
        ImGui::PopID();
        ImGui::TableNextColumn();
        if (car.engine) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.62f, 0.80f, 1.0f, 1.0f});
        ImGui::TextUnformatted(car.name.empty() ? tr("(no file named)") : car.name.c_str());
        if (car.engine) ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(car.folder.c_str());
        ImGui::TableNextColumn();
        if (info && info->read()) ImGui::Text("%.2f", static_cast<double>(info->length));
        else ImGui::TextDisabled("—");
        ImGui::TableNextColumn();
        if (info && info->read()) ImGui::Text("%.1f", static_cast<double>(info->mass) / 1000.0);
        else ImGui::TextDisabled("—");
        ImGui::TableNextColumn();
        if (car.flipped) ImGui::TextUnformatted(tr("yes"));
        else ImGui::TextDisabled("—");
        ImGui::TableNextColumn();
        const ConsistIssue* issue = nullptr;
        for (const auto& candidate : issues)
            if (candidate.car == i && (!issue || (issue->warning && !candidate.warning))) issue = &candidate;
        if (issue) ImGui::TextColored(issue->warning ? warning_colour : error_colour, "%s", short_issue(issue->kind));
    }
    ImGui::EndTable();
}

void ConsistWindow::totals_and_issues() {
    const auto count = model_.cars().size();
    const auto chosen = model_.chosen();
    std::string error;
    ImGui::BeginDisabled(count == 0);
    if (ImGui::Button(tr("Towards the head")) && chosen > 0) error = model_.move(chosen, chosen - 1);
    ui::same_line_for(tr("Towards the tail"));
    if (ImGui::Button(tr("Towards the tail")) && chosen + 1 < count) error = model_.move(chosen, chosen + 1);
    ui::same_line_for(tr("Turn round"));
    if (ImGui::Button(tr("Turn round"))) error = model_.flip(chosen);
    ui::same_line_for(tr("Copy the car"));
    if (ImGui::Button(tr("Copy the car"))) error = model_.duplicate(chosen);
    ui::same_line_for(tr("Remove the car"));
    if (ImGui::Button(tr("Remove the car"))) error = model_.remove(chosen);
    ImGui::EndDisabled();
    if (!error.empty()) say(error, true);

    const auto totals = model_.totals();
    auto text = trf("Cars: %zu, of them locomotives: %zu. Length: %.1f m. Mass: %.1f t. Axles: %d.", totals.cars, totals.engines, totals.length,
                    totals.mass / 1000.0, totals.axles);
    if (totals.unread > 0 && frame_.vfs) text += " " + trf("Not counted (files not read): %zu.", totals.unread);
    ui::wrapped_text(text.c_str());

    const auto& issues = model_.issues();
    if (issues.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{0.55f, 0.85f, 0.55f, 1.0f});
        ui::wrapped_text(tr("No problems found."));
        ImGui::PopStyleColor();
        return;
    }
    ui::wrapped_text(trf("Problems: %zu (a click chooses the car)", issues.size()).c_str());
    ImGui::BeginChild("##issues", {0.0f, 0.0f}, ImGuiChildFlags_Borders);
    for (std::size_t i = 0; i < issues.size(); ++i) {
        const auto& issue = issues[i];
        ImGui::PushStyleColor(ImGuiCol_Text, issue.warning ? warning_colour : error_colour);
        ui::wrapped_text(consist_issue_text(issue).c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemClicked() && issue.car != ConsistIssue::whole) model_.choose(issue.car);
    }
    ImGui::EndChild();
}

void ConsistWindow::shortcuts() {
    if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) || ImGui::GetIO().WantTextInput) return;
    if (frame_.undo) {
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z)) frame_.undo->undo();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y) || ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z)) frame_.undo->redo();
    }
    if (!model_.open()) return;
    if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S)) {
        if (model_.own_file()) (void)save_to(model_.file());
        else save_open_ = true;
    }
    const auto count = model_.cars().size();
    if (count == 0) return;
    const auto chosen = model_.chosen();
    std::string error;
    if (ImGui::Shortcut(ImGuiKey_Delete)) error = model_.remove(chosen);
    else if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D)) error = model_.duplicate(chosen);
    else if (ImGui::Shortcut(ImGuiMod_Alt | ImGuiKey_LeftArrow) && chosen > 0) error = model_.move(chosen, chosen - 1);
    else if (ImGui::Shortcut(ImGuiMod_Alt | ImGuiKey_RightArrow) && chosen + 1 < count) error = model_.move(chosen, chosen + 1);
    else if (ImGui::Shortcut(ImGuiKey_F)) error = model_.flip(chosen);
    else if (ImGui::Shortcut(ImGuiKey_LeftArrow) && chosen > 0) model_.choose(chosen - 1);
    else if (ImGui::Shortcut(ImGuiKey_RightArrow)) model_.choose(chosen + 1);
    if (!error.empty()) say(error, true);
}

void ConsistWindow::dialogs() {
    const auto centre = ImGui::GetMainViewport()->GetCenter();
    const float em = ImGui::GetFontSize();

    if (new_open_) {
        ImGui::OpenPopup("###consist_new");
        new_open_ = false;
    }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({em * 28.0f, 0.0f}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal((std::string(tr("New consist")) + "###consist_new").c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        const bool enter = text_field(tr("The consist's name"), "##new_name", new_name_, sizeof new_name_, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(new_name_[0] == '\0');
        const bool create = ImGui::Button(tr("Create")) || (enter && new_name_[0] != '\0');
        ImGui::EndDisabled();
        ui::same_line_for(tr("Cancel"));
        const bool cancel = ImGui::Button(tr("Cancel"));
        if (create || cancel) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (create) ask(Ask::make_new, new_name_);
    }

    if (open_open_) {
        ImGui::OpenPopup("###consist_open");
        open_open_ = false;
    }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({em * 44.0f, em * 34.0f}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal((std::string(tr("Open a consist")) + "###consist_open").c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        std::string open_game, open_file;
        text_field(tr("Search among the game's consists"), "##open_search", open_search_, sizeof open_search_);
        const auto folded = core::fold_case(open_search_);
        std::vector<int> rows;
        for (int i = 0; i < static_cast<int>(consists_.size()); ++i)
            if (folded.empty() || core::fold_case(consists_[static_cast<std::size_t>(i)]).find(folded) != std::string::npos) rows.push_back(i);
        ui::wrapped_hint(trf("Found: %zu of %zu", rows.size(), consists_.size()).c_str());
        const float below = ImGui::GetFrameHeightWithSpacing() * 4.0f + ImGui::GetTextLineHeightWithSpacing() * 2.5f;
        if (ImGui::BeginChild("##consist_list", {0.0f, (std::max)(ImGui::GetContentRegionAvail().y - below, em * 6.0f)}, ImGuiChildFlags_Borders,
                              ImGuiWindowFlags_HorizontalScrollbar)) {
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(rows.size()));
            while (clipper.Step()) {
                for (int r = clipper.DisplayStart; r < clipper.DisplayEnd; ++r) {
                    const int i = rows[static_cast<std::size_t>(r)];
                    const auto& path = consists_[static_cast<std::size_t>(i)];
                    const auto slash = path.find_last_of('/');
                    const std::string label = file_name_of(path) + "   (" + (slash == std::string::npos ? std::string() : path.substr(0, slash)) + ")";
                    ImGui::PushID(i);
                    if (ImGui::Selectable(label.c_str(), i == consist_choice_, ImGuiSelectableFlags_AllowDoubleClick | ImGuiSelectableFlags_NoAutoClosePopups)) {
                        consist_choice_ = i;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) open_game = path;
                    }
                    ImGui::PopID();
                }
            }
        }
        ImGui::EndChild();
        const bool any = consist_choice_ >= 0 && static_cast<std::size_t>(consist_choice_) < consists_.size();
        ImGui::BeginDisabled(!any);
        if (ImGui::Button(tr("Open the chosen consist")) && any) open_game = consists_[static_cast<std::size_t>(consist_choice_)];
        ImGui::EndDisabled();
        const bool enter = text_field(tr("Or a .con file on the disk (its full path)"), "##open_path", open_path_, sizeof open_path_, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(open_path_[0] == '\0');
        if (ImGui::Button(tr("Open the file")) || (enter && open_path_[0] != '\0')) open_file = open_path_;
        ImGui::EndDisabled();
        ui::same_line_for(tr("Cancel"));
        const bool cancel = ImGui::Button(tr("Cancel"));
        if (cancel || !open_game.empty() || !open_file.empty()) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (!open_game.empty()) ask(Ask::open_game, open_game);
        else if (!open_file.empty()) ask(Ask::open_file, open_file);
    }

    if (save_open_) {
        // Its own file's place, else the default folder with its name.
        const auto file = model_.own_file() ? model_.file() : default_folder() / file_name(model_.document().name());
        put(save_path_, sizeof save_path_, core::path_text(file));
        message_.clear();
        ImGui::OpenPopup("###consist_save");
        save_open_ = false;
    }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({em * 44.0f, 0.0f}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal((std::string(tr("Save the consist as")) + "###consist_save").c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        const bool enter = text_field(tr("The file (its full path)"), "##save_path", save_path_, sizeof save_path_, ImGuiInputTextFlags_EnterReturnsTrue);
        ui::wrapped_hint(tr("Never inside the game's folder: its files are only read."));
        if (message_error_ && !message_.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, error_colour);
            ui::wrapped_text(message_.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::BeginDisabled(save_path_[0] == '\0');
        const bool save = ImGui::Button(tr("Save the consist")) || (enter && save_path_[0] != '\0');
        ImGui::EndDisabled();
        ui::same_line_for(tr("Cancel"));
        const bool cancel = ImGui::Button(tr("Cancel"));
        if (cancel || (save && save_to(core::utf8_path(save_path_)).empty())) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    if (confirm_open_) {
        ImGui::OpenPopup("###consist_confirm");
        confirm_open_ = false;
    }
    ImGui::SetNextWindowPos(centre, ImGuiCond_Appearing, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({em * 30.0f, 0.0f}, ImGuiCond_Appearing);
    if (ImGui::BeginPopupModal((std::string(tr("Unsaved changes")) + "###consist_confirm").c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings)) {
        ui::wrapped_text(tr("The consist has changes that are not saved. Go on without them?"));
        const bool go = ui::wrapped_button(tr("Go on without saving"));
        const bool cancel = ui::wrapped_button(tr("Back to the consist"));
        if (go || cancel) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        if (go) run_asked();
        else if (cancel) asked_ = Ask::none;
    }
}

void ConsistWindow::draw_window() {
    if (!window_open_) {
        if (on_track_) (void)show_on_track(false);
        return;
    }
    ui::dockable_next_window();
    ImGui::SetNextWindowSize({1040.0f, 620.0f}, ImGuiCond_FirstUseEver);
    const std::string title = std::string(tr("Consist")) + (model_.unsaved() ? " *" : "") + window_id;
    if (!ImGui::Begin(title.c_str(), &window_open_)) {
        ImGui::End();
        return;
    }
    toolbar();
    if (!message_.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, message_error_ ? error_colour : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ui::wrapped_text(message_.c_str());
        ImGui::PopStyleColor();
    }
    if (!model_.open()) {
        ui::wrapped_hint(tr("No consist is open."));
    } else {
        // The name; where it is kept.
        if (name_revision_ != model_.revision() && !ImGui::IsAnyItemActive()) {
            put(name_, sizeof name_, model_.document().name());
            name_revision_ = model_.revision();
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(tr("Name:"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth((std::min)(ImGui::GetFontSize() * 22.0f, ImGui::GetContentRegionAvail().x));
        ImGui::InputText("##consist_name", name_, sizeof name_);
        if (ImGui::IsItemDeactivatedAfterEdit() && name_[0] != '\0') {
            const auto error = model_.rename(name_);
            if (!error.empty()) say(error, true);
        }
        std::string where = model_.unsaved() ? tr("Changed, not saved.") : tr("Saved.");
        where += " ";
        where += model_.from().empty() ? std::string(tr("A new consist, in no file yet.")) : trf("File: %s", model_.from().c_str());
        ui::wrapped_hint(where.c_str());

        const float em = ImGui::GetFontSize();
        const float height = (std::max)(ImGui::GetContentRegionAvail().y - 2.0f, em * 24.0f);
        if (ImGui::BeginTable("##consist_panes", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_BordersInnerV, {0.0f, height})) {
            ImGui::TableSetupColumn("##stock", ImGuiTableColumnFlags_WidthFixed, em * 19.0f);
            ImGui::TableSetupColumn("##consist", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            stock_pane(height);
            ImGui::TableNextColumn();
            ImGui::BeginChild("##consist", {0.0f, height});
            ImGui::SeparatorText(tr("The consist from the side: its head on the left"));
            const float side = em * 4.6f;
            side_view(side);
            const float below = ImGui::GetFrameHeightWithSpacing() * 2.2f + ImGui::GetTextLineHeightWithSpacing() * 7.5f;
            cars_table((std::max)(ImGui::GetContentRegionAvail().y - below, em * 7.0f));
            totals_and_issues();
            ImGui::EndChild();
            ImGui::EndTable();
        }
    }
    shortcuts();
    dialogs();
    ImGui::End();
    // The train on the track follows the consist.
    if (on_track_ && shown_revision_ != model_.revision()) {
        const auto error = show_on_track(true);
        if (!error.empty()) say(trf("Not shown on the track: %s", error.c_str()), true);
        else if (message_error_) say({});
    }
}

std::string ConsistWindow::state_json() {
    auto state = mcp::object_value();
    mcp::set_member(state, "open", mcp::boolean_value(model_.open()));
    mcp::set_member(state, "window", mcp::boolean_value(window_open_));
    mcp::set_member(state, "on_track", mcp::boolean_value(on_track_));
    mcp::set_member(state, "save_folder", mcp::string_value(core::path_text(default_folder())));
    if (frame_.undo) {
        mcp::set_member(state, "undo_next", mcp::string_value(frame_.undo->undo_name()));
        mcp::set_member(state, "redo_next", mcp::string_value(frame_.undo->redo_name()));
    }
    if (!message_.empty()) mcp::set_member(state, "message", mcp::string_value(message_));
    if (!model_.open()) return json5::write(state, {.strict = true});
    mcp::set_member(state, "name", mcp::string_value(model_.document().name()));
    mcp::set_member(state, "from", mcp::string_value(model_.from()));
    mcp::set_member(state, "file", mcp::string_value(core::path_text(model_.file())));
    mcp::set_member(state, "unsaved", mcp::boolean_value(model_.unsaved()));
    mcp::set_member(state, "chosen", mcp::number_value(static_cast<double>(model_.chosen())));
    const auto& infos = model_.infos();
    auto cars = mcp::array_value();
    for (std::size_t i = 0; i < model_.cars().size(); ++i) {
        const auto& car = model_.cars()[i];
        auto item = mcp::object_value({{"index", mcp::number_value(static_cast<double>(i))},
                                       {"engine", mcp::boolean_value(car.engine)},
                                       {"car", mcp::string_value(car.name)},
                                       {"folder", mcp::string_value(car.folder)},
                                       {"flipped", mcp::boolean_value(car.flipped)},
                                       {"uid", mcp::number_value(car.uid)}});
        if (i < infos.size()) {
            mcp::set_member(item, "read", mcp::boolean_value(infos[i].read()));
            if (infos[i].read()) {
                mcp::set_member(item, "length", mcp::number_value(infos[i].length));
                mcp::set_member(item, "mass", mcp::number_value(infos[i].mass));
                mcp::set_member(item, "axles", mcp::number_value(infos[i].axles));
            }
        }
        cars.items.push_back(std::move(item));
    }
    mcp::set_member(state, "cars", std::move(cars));
    const auto totals = model_.totals();
    mcp::set_member(state, "totals",
                    mcp::object_value({{"cars", mcp::number_value(static_cast<double>(totals.cars))},
                                       {"engines", mcp::number_value(static_cast<double>(totals.engines))},
                                       {"unread", mcp::number_value(static_cast<double>(totals.unread))},
                                       {"length", mcp::number_value(totals.length)},
                                       {"mass", mcp::number_value(totals.mass)},
                                       {"axles", mcp::number_value(totals.axles)}}));
    auto issues = mcp::array_value();
    for (const auto& issue : model_.issues()) {
        auto item = mcp::object_value({{"warning", mcp::boolean_value(issue.warning)}, {"text", mcp::string_value(consist_issue_text(issue))}});
        if (issue.car != ConsistIssue::whole) mcp::set_member(item, "car", mcp::number_value(static_cast<double>(issue.car)));
        issues.items.push_back(std::move(item));
    }
    mcp::set_member(state, "issues", std::move(issues));
    return json5::write(state, {.strict = true});
}

void ConsistWindow::add_tools(mcp::Endpoint& endpoint) {
    using mcp::object_schema;
    using mcp::typed_schema;
    const auto text_of = [](const json5::Value& args, const char* key) {
        const auto* value = args.find(key);
        return value && value->is_string() ? value->string : std::string();
    };
    const auto index_of = [](const json5::Value* value) -> std::optional<std::size_t> {
        if (!value || !value->is_number() || value->number < 0.0) return std::nullopt;
        return static_cast<std::size_t>(value->number);
    };
    // The lists the tools need, made when first asked for.
    const auto listed = [this] {
        if (!frame_.vfs || (listed_vfs_ == frame_.vfs && listed_generation_ == frame_.vfs->generation())) return;
        const bool was = window_open_;
        window_open_ = true;
        update(frame_);
        window_open_ = was;
    };

    endpoint.add_tool({
        .name = "consist_state",
        .title = "The consist editor's state",
        .description = "The consist open in the consist editor (docs/consist-editor.md): its name, where it came from, its file, whether it has "
                       "unsaved changes, its cars front to back (index from 0, car = the file's name, folder, engine, flipped, uid, and from "
                       "the car's files: length m, mass kg, axles), the totals, the problems in plain words, the undo's next step, whether "
                       "it stands on the track. save_folder: where consists are saved by default.",
        .input_schema = object_schema({}),
        .changes = false,
        .call = [this](const json5::Value&, const mcp::Reply& reply) { reply(mcp::text_result(state_json())); },
    });
    endpoint.add_tool({
        .name = "consist_open",
        .title = "Open or start a consist",
        .description = "Opens a consist in the consist editor and shows its window. One of: new (a name: an empty consist), game (a name as "
                       "the game takes it, or a virtual path such as TRAINS/CONSISTS/x.con), path (a .con file on the disk). Unsaved "
                       "changes of the consist open before are dropped. The game's files are only read. Or dialog (new, open or save): "
                       "the window's own dialog put before the user, who chooses there.",
        .input_schema = object_schema({{"new", typed_schema("string", "A new consist's name.")},
                                       {"game", typed_schema("string", "A consist of the game's files.")},
                                       {"path", typed_schema("string", "A .con file on the disk.")},
                                       {"dialog", typed_schema("string", "new, open or save: the window's dialog for the user.")}}),
        .changes = true,
        .call =
            [this, text_of](const json5::Value& args, const mcp::Reply& reply) {
                std::string error;
                if (const auto name = text_of(args, "new"); !name.empty()) error = model_.make_new(name);
                else if (const auto game = text_of(args, "game"); !game.empty()) error = model_.open_game(game);
                else if (const auto path = text_of(args, "path"); !path.empty()) error = model_.open_file(core::utf8_path(path));
                else if (const auto dialog = text_of(args, "dialog"); !dialog.empty()) {
                    if (dialog == "new") new_open_ = true;
                    else if (dialog == "open") open_open_ = true;
                    else if (dialog == "save" && model_.open()) save_open_ = true;
                    else return reply(mcp::text_result("dialog: new, open, or save with a consist open", true));
                    window_open_ = true;
                    return reply(mcp::text_result("the dialog is before the user"));
                } else return reply(mcp::text_result("give new, game, path or dialog", true));
                if (!error.empty()) return reply(mcp::text_result(error, true));
                window_open_ = true;
                reply(mcp::text_result(state_json()));
            },
    });
    endpoint.add_tool({
        .name = "consist_edit",
        .title = "Edit the consist",
        .description = "One change of the open consist, one step of the editor's undo (Edit > Undo). One of: add {car, folder, engine "
                       "(true: an .eng), at (index it gets; left out: the end), flipped}; remove (index); move {from, to}; flip (index); "
                       "copy (index: the car once more behind it); name (the consist's new name); choose (index: the car the window "
                       "marks). Indices from 0, the head first. Answers the new state.",
        .input_schema = object_schema({{"add", typed_schema("object", "{car, folder, engine, at, flipped}")},
                                       {"remove", typed_schema("number", "The car's index.")},
                                       {"move", typed_schema("object", "{from, to}")},
                                       {"flip", typed_schema("number", "The car's index.")},
                                       {"copy", typed_schema("number", "The car's index.")},
                                       {"name", typed_schema("string", "The consist's new name.")},
                                       {"choose", typed_schema("number", "The car's index.")}}),
        .changes = true,
        .call =
            [this, text_of, index_of](const json5::Value& args, const mcp::Reply& reply) {
                if (!model_.open()) return reply(mcp::text_result("no consist is open (consist_open)", true));
                std::string error;
                if (const auto* add = args.find("add"); add && add->is_object()) {
                    StockItem item{.folder = text_of(*add, "folder"), .name = text_of(*add, "car")};
                    const auto* engine = add->find("engine");
                    item.engine = engine && engine->is_boolean() && engine->boolean;
                    const auto* flipped = add->find("flipped");
                    error = model_.add(index_of(add->find("at")).value_or(model_.cars().size()), item, flipped && flipped->is_boolean() && flipped->boolean);
                } else if (const auto remove = index_of(args.find("remove"))) {
                    error = model_.remove(*remove);
                } else if (const auto* move = args.find("move"); move && move->is_object()) {
                    const auto from = index_of(move->find("from")), to = index_of(move->find("to"));
                    error = from && to ? model_.move(*from, *to) : std::string("move: {from, to}");
                } else if (const auto flip = index_of(args.find("flip"))) {
                    error = model_.flip(*flip);
                } else if (const auto copy = index_of(args.find("copy"))) {
                    error = model_.duplicate(*copy);
                } else if (const auto name = text_of(args, "name"); !name.empty()) {
                    error = model_.rename(name);
                } else if (const auto choose = index_of(args.find("choose"))) {
                    model_.choose(*choose);
                } else {
                    return reply(mcp::text_result("give add, remove, move, flip, copy, name or choose", true));
                }
                if (!error.empty()) return reply(mcp::text_result(error, true));
                reply(mcp::text_result(state_json()));
            },
    });
    endpoint.add_tool({
        .name = "consist_cars",
        .title = "Cars to take",
        .description = "The cars of the game's files (TRAINS/TRAINSET/<folder>/<car>.eng or .wag) whose name or folder has every word of "
                       "search; engines / wagons false leaves those out; limit (50 by default, 500 at most). details: true reads each "
                       "one's length, mass and axles too. Also consists: true lists the game's consists matching search instead.",
        .input_schema = object_schema({{"search", typed_schema("string", "Words of the name or the folder.")},
                                       {"engines", typed_schema("boolean", "Locomotives too (true by default).")},
                                       {"wagons", typed_schema("boolean", "Wagons too (true by default).")},
                                       {"limit", typed_schema("number", "How many at most.")},
                                       {"details", typed_schema("boolean", "Length, mass, axles of each.")},
                                       {"consists", typed_schema("boolean", "List consists, not cars.")}}),
        .changes = false,
        .call =
            [this, text_of, listed](const json5::Value& args, const mcp::Reply& reply) {
                if (!frame_.vfs) return reply(mcp::text_result("the game's files are not read yet", true));
                listed();
                const auto flag = [&](const char* key, const bool fallback) {
                    const auto* value = args.find(key);
                    return value && value->is_boolean() ? value->boolean : fallback;
                };
                const auto* limit_value = args.find("limit");
                const auto limit = static_cast<std::size_t>(std::clamp(limit_value && limit_value->is_number() ? limit_value->number : 50.0, 1.0, 500.0));
                const auto search = text_of(args, "search");
                auto out = mcp::object_value();
                auto list = mcp::array_value();
                if (flag("consists", false)) {
                    const auto folded = core::fold_case(search);
                    std::size_t matching = 0;
                    for (const auto& path : consists_) {
                        if (!folded.empty() && core::fold_case(path).find(folded) == std::string::npos) continue;
                        if (++matching <= limit) list.items.push_back(mcp::string_value(path));
                    }
                    mcp::set_member(out, "total", mcp::number_value(static_cast<double>(consists_.size())));
                    mcp::set_member(out, "matching", mcp::number_value(static_cast<double>(matching)));
                    mcp::set_member(out, "consists", std::move(list));
                    return reply(mcp::text_result(json5::write(out, {.strict = true})));
                }
                const bool details = flag("details", false);
                for (const auto* item : find_stock(stock_, search, flag("engines", true), flag("wagons", true), limit)) {
                    auto car = mcp::object_value({{"car", mcp::string_value(item->name)}, {"folder", mcp::string_value(item->folder)}, {"engine", mcp::boolean_value(item->engine)}});
                    if (details) {
                        const auto& info = stock_info(*item);
                        mcp::set_member(car, "read", mcp::boolean_value(info.read()));
                        if (info.read()) {
                            mcp::set_member(car, "length", mcp::number_value(info.length));
                            mcp::set_member(car, "mass", mcp::number_value(info.mass));
                            mcp::set_member(car, "axles", mcp::number_value(info.axles));
                        }
                    }
                    list.items.push_back(std::move(car));
                }
                mcp::set_member(out, "total", mcp::number_value(static_cast<double>(stock_.size())));
                mcp::set_member(out, "cars", std::move(list));
                reply(mcp::text_result(json5::write(out, {.strict = true})));
            },
    });
    endpoint.add_tool({
        .name = "consist_save",
        .title = "Save the consist",
        .description = "Writes the open consist as a .con (RTS reads it too; what the editor does not understand in it is written back as "
                       "it was read). path: the file (a full path); left out: its own file, else <save_folder>/<name>.con. Refused inside "
                       "the game's folder: its files are only read.",
        .input_schema = object_schema({{"path", typed_schema("string", "The file to write.")}}),
        .changes = true,
        .call =
            [this, text_of](const json5::Value& args, const mcp::Reply& reply) {
                if (!model_.open()) return reply(mcp::text_result("no consist is open (consist_open)", true));
                auto path = text_of(args, "path");
                std::filesystem::path file = core::utf8_path(path);
                if (path.empty()) file = model_.own_file() ? model_.file() : default_folder() / file_name(model_.document().name());
                const auto error = save_to(file);
                reply(error.empty() ? mcp::text_result("saved " + core::path_text(model_.file())) : mcp::text_result(error, true));
            },
    });
    endpoint.add_tool({
        .name = "consist_show",
        .title = "Show the consist on the track",
        .description = "show true: the open consist is put on the track nearest the Edit camera as a standing train (the game's renderer; "
                       "no session starts), the Edit camera moved to its side; it follows every change. show false: taken off.",
        .input_schema = object_schema({{"show", typed_schema("boolean", "On the track or off it.")}}, {"show"}),
        .changes = true,
        .call =
            [this](const json5::Value& args, const mcp::Reply& reply) {
                const auto* show = args.find("show");
                const auto error = show_on_track(show && show->is_boolean() && show->boolean);
                if (error.empty()) say(on_track_ ? tr("The consist stands on the track beside the Edit camera.") : tr("The consist is taken off the track."));
                reply(error.empty() ? mcp::text_result(on_track_ ? "on the track" : "off the track") : mcp::text_result(error, true));
            },
    });
}

} // namespace openrts::editor
