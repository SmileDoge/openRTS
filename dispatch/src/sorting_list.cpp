// The sorting list («сортировочный лист», hump_desk.hpp): a train's cuts made from its cars, and its tab.

#include <openrts/dispatch/hump_desk.hpp>

#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>

#include <imgui.h>
#include <imgui_internal.h>

namespace openrts::dispatch {

namespace sg = signalling;
using sg::ix;
using ui::tr;
using ui::trf;

namespace {

constexpr std::int32_t conditional_mm = 14000; // a conditional car

std::string tonnes(const std::int32_t t) { return t > 0 ? std::to_string(t) : std::string("—"); }

std::string tenths(const std::int32_t n) {
    if (n <= 0) return "—";
    std::array<char, 24> text{};
    std::snprintf(text.data(), text.size(), "%d%c%d", n / 10, ui::ui_language() == ui::UiLanguage::russian ? ',' : '.', n % 10);
    return text.data();
}

float button_width(const char* text) { return ImGui::CalcTextSize(text, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f; }

// The next of a row of controls: beside the last one where it fits, else under it.
void beside(const float width) {
    const float right = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width;
    if (right <= ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) ImGui::SameLine();
}

bool next_button(const char* text) {
    beside(button_width(text));
    return ImGui::Button(text);
}

} // namespace

void SortingList::count() {
    if (cars_.empty()) return;
    std::size_t at = 0;
    for (auto& c : cuts_) {
        std::int64_t kg = 0;
        bool known = true; // one car whose weight is not known: the cut's is not either
        const std::size_t first = at;
        std::string cargo = first < cars_.size() ? cars_[first].cargo : std::string();
        for (std::int32_t i = 0; i < c.cars && at < cars_.size(); ++i, ++at) {
            const auto& car = cars_[at];
            kg += car.weight_kg;
            known = known && car.weight_kg > 0;
            c.last = car.number;
            if (car.cargo != cargo) cargo.clear();
        }
        c.weight_t = known ? static_cast<std::int32_t>((kg + 500) / 1000) : 0;
        c.note = first < cars_.size() ? cars_[first].to : std::string();
        if (!cargo.empty()) c.note += (c.note.empty() ? "" : " · ") + cargo;
        c.length = static_cast<std::int32_t>((static_cast<std::int64_t>(c.cars) * car_mm_ * 10 + conditional_mm / 2) / conditional_mm);
    }
}

void SortingList::take(std::vector<Car> cars, const std::int32_t car_mm) {
    cars_ = std::move(cars);
    car_mm_ = car_mm;
    cuts_.clear();
    for (std::size_t i = 0; i < cars_.size(); ++i) {
        if ((i == 0 || cars_[i].to != cars_[i - 1].to) && cuts_.size() < sg::hump_list_most) cuts_.push_back({});
        ++cuts_.back().cars;
    }
    count();
}

void SortingList::turn() {
    std::reverse(cuts_.begin(), cuts_.end());
    std::reverse(cars_.begin(), cars_.end());
    count();
}

void SortingList::adopt(const std::vector<sg::HumpCut>& cuts) {
    cuts_ = cuts;
    cars_.clear();
}

void SortingList::set_track(const std::size_t row, std::string track) {
    if (row < cuts_.size()) cuts_[row].track = std::move(track);
}

void SortingList::set_cars(const std::size_t row, std::int32_t cars) {
    if (row >= cuts_.size()) return;
    cars = std::clamp(cars, 1, 200);
    auto& cut = cuts_[row];
    if (cars_.empty()) {
        // Written by hand: its weight and length by its cars, as they were.
        if (cut.cars > 0) {
            cut.weight_t = cut.weight_t * cars / cut.cars;
            cut.length = cut.length * cars / cut.cars;
        }
        cut.cars = cars;
        return;
    }
    if (cars < cut.cars) {
        const auto off = cut.cars - cars;
        cut.cars = cars;
        // To the next cut while that one has no track yet, else a new one between them.
        if (row + 1 < cuts_.size() && cuts_[row + 1].track.empty()) cuts_[row + 1].cars += off;
        else {
            sg::HumpCut rest;
            rest.cars = off;
            cuts_.insert(cuts_.begin() + static_cast<std::ptrdiff_t>(row) + 1, std::move(rest));
        }
    } else {
        for (auto more = cars - cut.cars; more > 0 && row + 1 < cuts_.size();) {
            const auto n = std::min(more, cuts_[row + 1].cars);
            cuts_[row].cars += n;
            cuts_[row + 1].cars -= n;
            more -= n;
            if (cuts_[row + 1].cars == 0) cuts_.erase(cuts_.begin() + static_cast<std::ptrdiff_t>(row) + 1);
        }
    }
    count();
}

void SortingList::remove(const std::size_t row) {
    if (row >= cuts_.size()) return;
    if (!cars_.empty()) {
        if (cuts_.size() == 1) return clear();
        cuts_[row > 0 ? row - 1 : 1].cars += cuts_[row].cars;
    }
    cuts_.erase(cuts_.begin() + static_cast<std::ptrdiff_t>(row));
    count();
}

void SortingList::add() {
    if (cars_.empty() && cuts_.size() < sg::hump_list_most) {
        cuts_.push_back({});
        cuts_.back().cars = 1;
    }
}

void SortingList::clear() {
    cuts_.clear();
    cars_.clear();
}

void SortingList::sent(const double now) { sent_.emplace_back(now, cuts_); }

bool SortingList::heard(const std::vector<sg::HumpCut>& list, const double now) {
    while (!sent_.empty() && now - sent_.front().first > 20.0) sent_.pop_front(); // the server has not taken it
    if (list == heard_) return false;
    heard_ = list;
    const auto own = std::find_if(sent_.begin(), sent_.end(), [&](const auto& s) { return s.second == list; });
    if (own != sent_.end()) {
        sent_.erase(sent_.begin(), own + 1); // those before it have been passed over
        return false;
    }
    if (list == cuts_) return false;
    sent_.clear();
    // Only other tracks («Замена»): the cuts have their cars still.
    const auto same_cars = [](sg::HumpCut a, const sg::HumpCut& b) {
        a.track = b.track;
        return a == b;
    };
    if (std::equal(list.begin(), list.end(), cuts_.begin(), cuts_.end(), same_cars)) cuts_ = list;
    else adopt(list);
    return true;
}

void HumpDesk::send_list() {
    if (!live() || !ask) return;
    sg::HumpAsk a;
    a.what = sg::HumpAsk::What::list;
    a.cuts = list_.cuts();
    list_.sent(time_);
    ask(a);
}

// The chosen train's cars, asked for by its button: made into cuts when they have come.
void HumpDesk::take_train() {
    if (!take_wanted_ || list_train_ == 0) return;
    client_.want(list_train_, sg::TrainPapers::Part::cars, time_);
    const auto* papers = client_.papers(list_train_, sg::TrainPapers::Part::cars);
    if (!papers) return;
    take_wanted_ = false;
    std::vector<SortingList::Car> cars;
    // Its locomotive pushes from the far end: the cars at the hump are the ones farthest from it.
    const bool engine_first = !papers->cars.empty() && papers->cars.front().traction;
    for (const auto& c : papers->cars) {
        if (c.traction) continue;
        SortingList::Car car;
        car.number = c.number.empty() ? c.name : c.number;
        car.weight_kg = c.tare_kg > 0 ? c.tare_kg + std::max(0, c.load_kg) : 0;
        car.to = c.destination;
        car.cargo = c.load_kg == 0 ? std::string(tr("empty (a car in a sorting list)")) : c.cargo;
        cars.push_back(std::move(car));
    }
    if (engine_first) std::reverse(cars.begin(), cars.end());
    std::int32_t car_mm = conditional_mm;
    for (const auto& f : client_.facts)
        if (f.id == list_train_ && f.cars > 0 && f.length_m > 0) car_mm = f.length_m * 1000 / f.cars;
    list_.take(std::move(cars), car_mm);
    rolled_ = 0;
    list_row_ = -1;
    track_texts_.clear();
    send_list();
}

void HumpDesk::list_window(const Fonts& fonts) {
    if (!ImGui::Begin((std::string(tr("Sorting list")) + "###sorting").c_str())) {
        ImGui::End();
        return;
    }
    const auto& v = seen();
    const auto& in = client_.infra();
    const bool may = live();
    // The train: those on the approach tracks first.
    struct Choice {
        std::uint64_t id = 0;
        std::string text;
        bool here = false;
    };
    std::vector<Choice> trains;
    for (const auto& mark : client_.state().trains) {
        const auto* facts = client_.facts_of(mark.number);
        if (!facts || facts->id == 0 || !facts->present || facts->cars <= facts->engines) continue;
        Choice c{facts->id, mark.number, false};
        for (const auto& a : hump_.approaches)
            if (std::find(mark.sections.begin(), mark.sections.end(), a.section) != mark.sections.end()) {
                c.here = true;
                c.text = trf("%s on track %s", mark.number.c_str(), a.track.c_str());
                break;
            }
        const bool ours = std::any_of(mark.sections.begin(), mark.sections.end(), [&](const sg::SectionId s) { return in.at(s).station == hump_.station; });
        if (c.here || ours) trains.push_back(std::move(c));
    }
    std::stable_sort(trains.begin(), trains.end(), [](const Choice& a, const Choice& b) { return a.here > b.here; });
    if (std::none_of(trains.begin(), trains.end(), [&](const Choice& c) { return c.id == list_train_; })) list_train_ = trains.empty() ? 0 : trains.front().id;

    ImGui::BeginDisabled(!may);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(tr("Train (a sorting list)"));
    ImGui::SameLine();
    std::string chosen = tr("none is here (a sorting list's train)");
    for (const auto& c : trains)
        if (c.id == list_train_) chosen = c.text;
    ImGui::SetNextItemWidth(std::min(240.0f, ImGui::GetContentRegionAvail().x));
    ImGui::BeginDisabled(trains.empty());
    if (ImGui::BeginCombo("##train", chosen.c_str())) {
        for (const auto& c : trains) {
            ImGui::PushID(static_cast<int>(c.id));
            if (ImGui::Selectable(c.text.c_str(), c.id == list_train_)) list_train_ = c.id;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(list_train_ == 0 || !client_.ask_papers || take_wanted_);
    if (next_button(take_wanted_ ? tr("The cars are asked for...") : tr("Make it from the train's cars"))) take_wanted_ = true;
    ImGui::EndDisabled();
    ImGui::BeginDisabled(list_.cuts().empty());
    if (next_button(tr("Turn it end for end"))) {
        list_.turn();
        track_texts_.clear();
        send_list();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(list_.cars_known());
    if (next_button(tr("Add a cut"))) {
        list_.add();
        send_list();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(list_.cuts().empty());
    if (next_button(tr("Clear the list"))) {
        list_.clear();
        rolled_ = 0;
        list_row_ = -1;
        track_texts_.clear();
        send_list();
    }
    ImGui::EndDisabled();

    // From the cut chosen, else from the first that has not gone.
    const auto cuts = static_cast<int>(list_.cuts().size());
    if (list_row_ >= cuts) list_row_ = -1;
    const int from = list_row_ >= 0 ? list_row_ : std::min(static_cast<int>(rolled_), std::max(0, cuts - 1));
    const bool every_track = std::all_of(list_.cuts().begin() + std::min(from, cuts), list_.cuts().end(), [&](const sg::HumpCut& c) {
        return std::any_of(hump_.tracks.begin(), hump_.tracks.end(), [&](const auto& t) { return t.number == c.track; });
    });
    ImGui::BeginDisabled(cuts == 0 || !every_track);
    const std::string load = from > 0 ? trf("Into the program from cut %d", from + 1) : std::string(tr("Into the program"));
    ImGui::PushStyleColor(ImGuiCol_Button, diagram::mix(diagram::colour("ok"), ImGui::GetColorU32(ImGuiCol_WindowBg), 0.55f));
    if (next_button(load.c_str())) perform("hump.list:program");
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (cuts > 0 && !every_track) {
        ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::warn));
        ui::wrapped_text(tr("Every cut needs a track of the hump"));
        ImGui::PopStyleColor();
    }

    // The totals under the table: by track, then the train's.
    struct Total {
        std::string track;
        std::int32_t cars = 0, weight = 0, length = 0;
        bool part = false; // a cut's weight is not known: at least so much
    };
    std::vector<Total> totals;
    Total whole;
    for (const auto& c : list_.cuts()) {
        auto it = std::find_if(totals.begin(), totals.end(), [&](const Total& t) { return t.track == c.track; });
        if (it == totals.end()) it = totals.insert(totals.end(), Total{.track = c.track});
        for (auto* t : {&*it, &whole}) {
            t->cars += c.cars;
            t->weight += c.weight_t;
            t->part = t->part || c.weight_t == 0;
            t->length += c.length;
        }
    }
    std::stable_sort(totals.begin(), totals.end(), [](const Total& a, const Total& b) {
        return std::pair{std::atoi(a.track.c_str()), a.track} < std::pair{std::atoi(b.track.c_str()), b.track};
    });
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const float under = totals.empty() ? 0.0f : line * static_cast<float>(std::min<std::size_t>(totals.size(), 7) + 3) + ImGui::GetStyle().ItemSpacing.y;
    const ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX | ImGuiTableFlags_SizingFixedFit;
    const auto columns = [&](const bool totals_only) {
        ImGui::TableSetupColumn(totals_only ? "##total" : tr("No. (a cut)"), ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableSetupColumn(tr("Track (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 74.0f);
        ImGui::TableSetupColumn(tr("Cars (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 118.0f);
        ImGui::TableSetupColumn(tr("Weight, t (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 74.0f);
        ImGui::TableSetupColumn(tr("Cond. length (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 92.0f);
    };
    if (ImGui::BeginTable("##cuts", 9, flags, {0.0f, std::max(90.0f, ImGui::GetContentRegionAvail().y - under)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        columns(false);
        ImGui::TableSetupColumn(tr("Where to, cargo"), ImGuiTableColumnFlags_WidthFixed, 280.0f);
        ImGui::TableSetupColumn(tr("Last car"), ImGuiTableColumnFlags_WidthFixed, 200.0f);
        ImGui::TableSetupColumn(tr("On the hump (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 110.0f);
        ImGui::TableSetupColumn("##actions", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableHeadersRow();
        std::optional<std::pair<std::size_t, std::int32_t>> new_cars;
        std::optional<std::size_t> gone;
        for (std::size_t i = 0; i < list_.cuts().size(); ++i) {
            const auto& c = list_.cuts()[i];
            const auto n = static_cast<std::int32_t>(i);
            const auto on = std::find_if(v.cuts.begin(), v.cuts.end(), [&](const auto& cut) { return cut.row == n; });
            const auto queued = std::find_if(v.queue.begin(), v.queue.end(), [&](const auto& t) { return t.row == n; });
            const bool past = on == v.cuts.end() && queued == v.queue.end() && n < rolled_;
            ImGui::PushID(n);
            ImGui::TableNextRow();
            if (on != v.cuts.end()) ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, diagram::mix(diagram::colour("other"), IM_COL32(0, 0, 0, 0), 0.75f));
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (ImGui::Selectable(std::to_string(i + 1).c_str(), list_row_ == n, ImGuiSelectableFlags_AllowOverlap)) list_row_ = list_row_ == n ? -1 : n;
            ImGui::TableNextColumn();
            const bool good = std::any_of(hump_.tracks.begin(), hump_.tracks.end(), [&](const auto& t) { return t.number == c.track; });
            std::array<char, 12> text{};
            const auto typing = track_texts_.find(n);
            std::snprintf(text.data(), text.size(), "%s", typing != track_texts_.end() ? typing->second.c_str() : c.track.c_str());
            if (!good) ImGui::PushStyleColor(ImGuiCol_FrameBg, diagram::mix(diagram::colour("warn"), ImGui::GetColorU32(ImGuiCol_WindowBg), 0.7f));
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##track", text.data(), text.size(), ImGuiInputTextFlags_CharsNoBlank | ImGuiInputTextFlags_AutoSelectAll)) track_texts_[n] = text.data();
            if (!good) ImGui::PopStyleColor();
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                list_.set_track(i, text.data());
                track_texts_.erase(n);
                send_list();
            }
            ImGui::TableNextColumn();
            int cars = c.cars;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputInt("##cars", &cars, 1, 5) && cars != c.cars) new_cars = {i, cars};
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(tonnes(c.weight_t).c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(tenths(c.length).c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ui::wrapped_text(c.note.c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ui::wrapped_text(c.last.c_str());
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            if (on != v.cuts.end()) ImGui::TextUnformatted(on->standing ? tr("has stopped (a cut)") : tr("rolls (a cut)"));
            else if (queued == v.queue.begin() && queued != v.queue.end()) ImGui::TextUnformatted(tr("the next one (a cut)"));
            else if (queued != v.queue.end()) ImGui::TextUnformatted(tr("in the program (a cut)"));
            else if (past) ImGui::TextDisabled("%s", tr("gone (a cut)"));
            ImGui::TableNextColumn();
            if (ImGui::Button(list_.cars_known() ? tr("Merge up") : tr("Remove (a cut)"), {-FLT_MIN, 0.0f})) gone = i;
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (new_cars) {
            list_.set_cars(new_cars->first, new_cars->second);
            send_list();
        } else if (gone) {
            list_.remove(*gone);
            track_texts_.clear();
            send_list();
        }
    }
    ImGui::EndDisabled();
    if (!totals.empty()) {
        ImGui::PushFont(fonts.bold);
        ImGui::TextUnformatted(tr("By track"));
        ImGui::PopFont();
        const auto row = [&](const std::string& track, const Total& t) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(track.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(std::to_string(t.cars).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(((t.part && t.weight > 0 ? "≥ " : "") + tonnes(t.weight)).c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(tenths(t.length).c_str());
        };
        if (ImGui::BeginTable("##totals", 5, flags & ~ImGuiTableFlags_ScrollX, {0.0f, std::max(line * 2.0f, ImGui::GetContentRegionAvail().y)})) {
            columns(true);
            for (const auto& t : totals) row(t.track.empty() ? "?" : t.track, t);
            ImGui::PushFont(fonts.bold);
            row(tr("in all (a sorting list)"), whole);
            ImGui::PopFont();
            ImGui::EndTable();
        }
    }
    ImGui::End();
}

} // namespace openrts::dispatch
