// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// «Операции» (line_desk.hpp, GraphDesk): a tab beside the train graph (a
// dispatcher among the testers, 2027-01-01). Its form writes an operation with
// a train by hand: an arrival, a departure, a passing, its breaking up, another
// index (its forming has a window of its own: graph_forming.cpp); its list has
// them all with who wrote each, the interlocking's own arrivals and departures of
// the trains on the graph too.
// What may be written and by whom is the server's to say
// (signalling/graph_marks.hpp): what it would refuse is said and not put.

#include <openrts/dispatch/line_desk.hpp>

#include "form_row.hpp"

#include <openrts/signalling/graph_marks.hpp>
#include <openrts/signalling/graph_threads.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <set>

#include <imgui.h>
#include <imgui_internal.h>

namespace openrts::dispatch {

namespace sg = signalling;
using sg::ix;
using ui::tr;
using ui::trf;
using Event = sg::GraphEvent::Kind;

namespace {

const std::string dash = "\xE2\x80\x94";

struct Word {
    Event event;
    const char* word; // a script's
};
constexpr std::array<Word, 6> words{{{Event::departed, "departed"}, {Event::arrived, "arrived"}, {Event::formed, "formed"}, {Event::broken_up, "broken_up"},
                                     {Event::reindexed, "reindexed"}, {Event::passed, "passed"}}};

bool with_index(const Event event) { return event == Event::formed || event == Event::reindexed; }

// As the list names it: a train's forming by its window's name.
const char* name_of(const Event event) { return event == Event::formed ? tr("forming of a train (an operation)") : sg::event_name(event); }

} // namespace

// An operation's index in words: the one written, with the former one of a change; of a train broken up the one it had.
std::string GraphDesk::operation_index(const sg::GraphMark& mark) {
    auto text = sg::index_text(mark.event == Event::broken_up ? mark.was : mark.index);
    if (const auto was = sg::index_text(mark.was); mark.event == Event::reindexed && !was.empty()) text += " " + trf("(it was %s)", was.c_str());
    return text;
}

bool GraphDesk::may_operate() const {
    return client_.hello().knows(5) && !places_for(sg::GraphMark::Kind::hand).empty();
}

// The train of a number: the one on the line, else the last the graph has seen with it. "#12": the one with that id.
sg::TrainId GraphDesk::train_of(const std::string& number) const {
    if (number.starts_with('#')) return static_cast<sg::TrainId>(std::strtoull(number.c_str() + 1, nullptr, 10));
    if (number.empty()) return sg::TrainId::none;
    if (client_.mirror.valid)
        for (const auto& train : client_.state().trains)
            if (train.number == number) return train.id;
    for (auto e = client_.graph.rbegin(); e != client_.graph.rend(); ++e)
        if (e->number == number) return e->train;
    return sg::TrainId::none;
}

// ------------------------------------------------------------ the form filled in

void GraphDesk::open_operations(const GraphPick* at) {
    auto& o = operations_;
    auto& shown = panels().operations;
    if (!shown) ImGui::MarkIniSettingsDirty();
    shown = true;
    o.raise = o.keys = true;
    if (!at && o.changing == 0 && o.train != sg::TrainId::none) return; // as it was left
    const auto event = o.event;
    const auto filter = o.filter;
    o = {};
    o.raise = o.keys = true;
    o.filter = filter;
    o.event = event;
    operate_on(train_of(at && !at->number.empty() ? at->number : selected_train));
    if (!at) return;
    const double now = view_.now ? *view_.now : session_start();
    o.now = false;
    put(o.time, graph_time_text(std::min(at->at.time, now)));
    if (at->at.station.empty()) return;
    for (const auto& place : places_for(sg::GraphMark::Kind::hand))
        if (place.name == at->at.station) {
            o.station = place.station;
            o.track = std::find(place.tracks.begin(), place.tracks.end(), at->at.track) != place.tracks.end() ? at->at.track : std::string();
        }
}

void GraphDesk::change_operation(const sg::GraphMark& mark) {
    open_operations(nullptr);
    auto& o = operations_;
    o.event = mark.event;
    o.train = mark.train;
    o.station = mark.station;
    o.track = mark.track;
    o.now = false;
    put(o.time, graph_time_text(session_start() + static_cast<double>(mark.tick) / (60.0 * sg::ticks_per_second)));
    put(o.from, mark.index.from);
    put(o.number, mark.index.number);
    put(o.to, mark.index.to);
    o.changing = mark.id;
}

void GraphDesk::offer_index() {
    auto& o = operations_;
    if (!with_index(o.event) || o.changing != 0) return;
    const auto index = client_.index_of(o.train);
    put(o.from, index.from);
    put(o.to, index.to);
    put(o.number, o.event == Event::reindexed ? index.number : std::string());
}

void GraphDesk::operate_on(const sg::TrainId train) {
    auto& o = operations_;
    o.train = train;
    offer_index();
    const auto& in = client_.infra();
    const auto places = places_for(sg::GraphMark::Kind::hand);
    const auto place = [&](const sg::StationId station) { return std::find_if(places.begin(), places.end(), [&](const Place& p) { return p.station == station; }); };
    if (client_.mirror.valid)
        for (const auto& mark : client_.state().trains) {
            if (mark.id != train || mark.sections.empty() || ix(mark.sections.front()) >= in.sections.size()) continue;
            const auto& section = in.at(mark.sections.front());
            const auto here = place(section.station);
            if (section.station == sg::StationId::none || here == places.end()) continue;
            o.station = section.station;
            o.track = std::find(here->tracks.begin(), here->tracks.end(), section.track) != here->tracks.end() ? section.track : std::string();
        }
    if (o.station == sg::StationId::none && !places.empty()) o.station = places.front().station;
}

sg::MarkAnswer GraphDesk::answer_to(const sg::GraphMark& mark) const {
    const auto& hello = client_.hello();
    return sg::ask_mark({client_.infra(), client_.state(), client_.marks, client_.graph, hello.start_s}, mark, hello.you, hello.your_name, hello.station);
}

bool GraphDesk::choose_station(const std::vector<Place>& places, sg::StationId& station, const float width) {
    const auto here = std::find_if(places.begin(), places.end(), [&](const Place& p) { return p.station == station; });
    const std::string& name = here == places.end() ? dash : here->name;
    if (places.size() == 1) {
        ImGui::TextUnformatted(name.c_str());
        return false;
    }
    bool other = false;
    ImGui::SetNextItemWidth(width);
    if (ImGui::BeginCombo("##place", name.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (const auto& place : places) {
            const bool same = place.station == station;
            ImGui::PushID(static_cast<int>(ix(place.station)));
            if (ImGui::Selectable(place.name.c_str(), same) && !same) {
                station = place.station;
                other = true;
            }
            if (same && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    return other;
}

std::optional<sg::GraphMark> GraphDesk::operation_mark(std::string& problem) const {
    problem.clear();
    const auto& o = operations_;
    sg::GraphMark mark;
    mark.kind = sg::GraphMark::Kind::hand;
    mark.id = o.changing;
    mark.station = o.station;
    mark.track = o.track;
    mark.event = o.event;
    mark.train = o.train;
    if (mark.train == sg::TrainId::none) {
        problem = tr("choose the train");
        return std::nullopt;
    }
    if (with_index(o.event)) mark.index = {.from = o.from.data(), .number = o.number.data(), .to = o.to.data()};
    const auto last = std::min(client_.clock.tick, client_.state().tick);
    if (o.now) {
        mark.tick = last;
    } else {
        const auto at = typed_clock(o.time.data());
        if (!at) {
            problem = tr("a time is hours and minutes: 12:40");
            return std::nullopt;
        }
        const double now = view_.now ? *view_.now : session_start();
        // The last such moment, not one to come.
        double when = clock_near(*at, now);
        if (when > now + 1.0 && when - 24.0 * 60.0 >= session_start()) when -= 24.0 * 60.0;
        mark.tick = tick_of(when);
        // The minute that runs, typed: what has been of it.
        if (mark.tick > last && when <= now + 1.0) mark.tick = last;
    }
    const auto answer = answer_to(mark);
    if (!answer.refused.empty()) {
        problem = answer.refused;
        return std::nullopt;
    }
    if (!answer.written.empty()) mark.number = answer.written.front().number;
    return mark;
}

// ------------------------------------------------------------ the tab

void GraphDesk::draw_operations() {
    auto& shown = panels().operations;
    auto& o = operations_;
    o.seen = false;
    if (!shown) return;
    // A tab of the graph's own place the first time, wherever the dispatcher has put it after that.
    if (const auto* graph = ImGui::FindWindowByID(ImHashStr("###graph")); graph && graph->DockId != 0) ImGui::SetNextWindowDockID(graph->DockId, ImGuiCond_FirstUseEver);
    else ImGui::SetNextWindowPos(work_centre(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(ImGui::GetFontSize() * 70.0f, work_size().x * 0.94f), std::min(ImGui::GetFontSize() * 34.0f, work_size().y * 0.9f)}, ImGuiCond_FirstUseEver);
    if (o.raise) ImGui::SetNextWindowFocus();
    o.raise = false;
    if (begin_panel((std::string(tr("Operations (a window)")) + "###graph_operations").c_str(), shown)) {
        o.seen = true;
        if (!client_.hello().knows(5)) {
            ui::wrapped_text(tr("The server is of an older version: it takes no operations by hand."));
        } else if (may_operate()) {
            draw_operation_form();
        } else {
            ui::wrapped_text(tr("The station's DSP or the DNC writes them."));
        }
        ImGui::Separator();
        draw_operation_list();
    }
    ImGui::End();
}

void GraphDesk::draw_operation_form() {
    auto& o = operations_;
    const auto& in = client_.infra();
    const float em = ImGui::GetFontSize();
    const auto places = places_for(sg::GraphMark::Kind::hand);
    if (o.station == sg::StationId::none) o.station = places.front().station;
    const auto here = std::find_if(places.begin(), places.end(), [&](const Place& p) { return p.station == o.station; });
    const bool all = client_.hello().knows(15); // an older server has no forming, no breaking up, no index
    // Written in its own window: here one that is there already is changed.
    if ((!all && sg::by_hand_only(o.event)) || (o.event == Event::formed && o.changing == 0)) o.event = Event::arrived;

    bool first = true;
    for (const auto& word : words) {
        if ((!all && sg::by_hand_only(word.event)) || (word.event == Event::formed && o.event != Event::formed)) continue;
        const char* name = name_of(word.event);
        if (!first) beside(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(name).x);
        first = false;
        if (ImGui::RadioButton(name, o.event == word.event) && o.event != word.event) {
            o.event = word.event;
            offer_index();
        }
    }
    if (all) {
        const auto text = std::string(tr("Forming of a train (a window)")) + "...";
        beside(button_width(text.c_str()));
        if (ImGui::Button(text.c_str())) open_forming(sg::StationId::none);
    }

    // Which train: those on the line with where each is, then those that have left it, the latest first.
    struct Choice {
        sg::TrainId id;
        std::string name, where;
    };
    const auto called = [](const std::string& number) { return number.empty() ? std::string(tr("no number")) : number; };
    std::string chosen;
    for (const auto& train : client_.state().trains)
        if (train.id == o.train) chosen = called(train.number);
    for (auto e = client_.graph.rbegin(); chosen.empty() && o.train != sg::TrainId::none && e != client_.graph.rend(); ++e)
        if (e->train == o.train) chosen = called(e->number);
    named(tr("Train (a form)"), em * 8.0f, true);
    ImGui::SetNextItemWidth(em * 8.0f);
    ImGui::BeginDisabled(o.changing != 0);
    if (ImGui::BeginCombo("##train", chosen.empty() ? dash.c_str() : chosen.c_str(), ImGuiComboFlags_HeightLarge)) {
        std::vector<Choice> choices;
        std::set<sg::TrainId> offered;
        if (client_.mirror.valid) {
            for (const auto& train : client_.state().trains) {
                if (train.sections.empty() || ix(train.sections.front()) >= in.sections.size()) continue;
                const auto& section = in.at(train.sections.front());
                std::string where = section.station != sg::StationId::none ? in.at(section.station).name : section.stretch != sg::StretchId::none ? in.at(section.stretch).name : std::string();
                if (section.station != sg::StationId::none && !section.track.empty()) where = trf("%s, track %s (of a station)", where.c_str(), section.track.c_str());
                choices.push_back({train.id, train.number, std::move(where)});
                offered.insert(train.id);
            }
            std::stable_sort(choices.begin(), choices.end(), [](const Choice& a, const Choice& b) { return train_number_before(a.name, b.name); });
        }
        for (auto e = client_.graph.rbegin(); e != client_.graph.rend() && choices.size() < 200; ++e)
            if (!e->number.empty() && offered.insert(e->train).second) choices.push_back({e->train, e->number, tr("no more on the line")});
        for (const auto& choice : choices) {
            ImGui::PushID(static_cast<int>(choice.id));
            if (ImGui::Selectable((called(choice.name) + (choice.where.empty() ? "" : "  \xC2\xB7  " + choice.where)).c_str(), choice.id == o.train)) operate_on(choice.id);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    // Its cars, where what each carries and where it goes is written.
    if (client_.ask_papers) {
        const auto on_line = std::find_if(client_.state().trains.begin(), client_.state().trains.end(), [&](const auto& t) { return t.id == o.train; });
        const auto text = std::string(tr("Consist list (a train card's tab)")) + "...";
        beside(button_width(text.c_str()));
        ImGui::BeginDisabled(on_line == client_.state().trains.end() || on_line->number.empty());
        if (ImGui::Button(text.c_str())) open_page(SheetPage::consist, on_line->number);
        ImGui::EndDisabled();
    }

    const std::string station = here == places.end() ? dash : here->name;
    const float wide = places.size() == 1 ? ImGui::CalcTextSize(station.c_str()).x : em * 11.0f;
    named(tr("Station (a form)"), wide);
    if (choose_station(places, o.station, wide)) o.track.clear();
    const float track = std::max(em * 6.0f, button_width(tr("not said")) + ImGui::GetFrameHeight());
    named(tr("Track (a form)"), track);
    ImGui::SetNextItemWidth(track);
    if (ImGui::BeginCombo("##track", o.track.empty() ? tr("not said") : o.track.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable(tr("not said"), o.track.empty())) o.track.clear();
        if (here != places.end())
            for (std::size_t i = 0; i < here->tracks.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(here->tracks[i].c_str(), here->tracks[i] == o.track)) o.track = here->tracks[i];
                ImGui::PopID();
            }
        ImGui::EndCombo();
    }

    // The time runs with the clock until one is typed.
    bool entered = false;
    named(tr("Time (a form)"), em * 4.5f + ImGui::GetStyle().ItemSpacing.x + button_width(tr("Now")));
    if (const auto now = graph_time_text(view_.now ? *view_.now : session_start()); o.now && now != o.time.data()) {
        put(o.time, now);
        // With the cursor in it the field has a copy of its own: without this the old minute comes back as if typed.
        if (auto* typing = ImGui::GetInputTextState(ImGui::GetID("##time"))) typing->ReloadUserBufAndSelectAll();
    }
    ImGui::SetNextItemWidth(em * 4.5f);
    if (o.keys) ImGui::SetKeyboardFocusHere();
    o.keys = false;
    if (ImGui::InputText("##time", o.time.data(), o.time.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll)) entered = true;
    if (ImGui::IsItemEdited()) o.now = false;
    ImGui::SameLine();
    ImGui::BeginDisabled(o.now);
    if (ImGui::Button(tr("Now"))) o.now = true;
    ImGui::EndDisabled();

    if (with_index(o.event)) {
        named(tr("Formed at (a train card's column)"), o.event == Event::formed ? ImGui::CalcTextSize(station.c_str()).x : em * 11.0f + ImGui::GetFrameHeight(), true);
        if (o.event == Event::formed) ImGui::TextUnformatted(station.c_str()); // it is formed where it is formed
        else station_input("##from", o.from, em * 11.0f, in, client_.station_codes, entered);
        named(tr("Consist No. (of a train's index)"), em * 3.0f);
        ImGui::SetNextItemWidth(em * 3.0f);
        if (ImGui::InputText("##number", o.number.data(), o.number.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsDecimal)) entered = true;
        named(tr("Bound for (a train card's column)"), em * 11.0f + ImGui::GetFrameHeight());
        station_input("##to", o.to, em * 11.0f, in, client_.station_codes, entered);
    }

    std::string problem;
    const auto mark = operation_mark(problem);
    ImGui::BeginDisabled(!mark);
    if ((ImGui::Button(o.changing != 0 ? tr("Change (an operation)") : tr("Write it down")) || entered) && mark) {
        client_.session.mark(*mark);
        o.changing = 0;
        o.now = true;
    }
    ImGui::EndDisabled();
    if (o.changing != 0) {
        beside(button_width(tr("Do not change")));
        if (ImGui::Button(tr("Do not change"))) {
            o.changing = 0;
            o.now = true;
        }
    }
    if (!mark) {
        beside(ImGui::CalcTextSize(problem.c_str()).x);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::warn));
        ui::wrapped_text(problem.c_str());
        ImGui::PopStyleColor();
    }
}

void GraphDesk::draw_operation_list() {
    auto& o = operations_;
    const auto& in = client_.infra();
    struct Row {
        const sg::GraphEvent* event;
        const sg::GraphMark* mark; // none: the interlocking's own
    };
    std::map<std::uint64_t, const sg::GraphMark*> marks;
    for (const auto& mark : client_.marks)
        if (mark.kind == sg::GraphMark::Kind::hand) marks.emplace(mark.id, &mark);
    std::vector<Row> rows;
    std::vector<std::string> numbers;
    const auto of = train_of(o.filter);
    const auto& events = client_.events();
    for (std::size_t i = events.size(); i-- > 0;) {
        const auto& e = events[i];
        if (e.station == sg::StationId::none || ix(e.station) >= in.stations.size()) continue;
        Row row{&e, nullptr};
        if (e.hand != 0) {
            const auto mark = marks.find(e.hand);
            if (mark == marks.end()) continue;
            row.mark = mark->second;
        } else if (!sg::of_a_stop(e.kind) || i >= threads_.events.size() || threads_.events[i] != sg::ThreadPart::running) {
            continue; // shunting
        }
        if (!e.number.empty() && std::find(numbers.begin(), numbers.end(), e.number) == numbers.end()) numbers.push_back(e.number);
        if (o.filter.empty() || e.number == o.filter || (of != sg::TrainId::none && e.train == of)) rows.push_back(row);
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.event->tick > b.event->tick; });
    std::sort(numbers.begin(), numbers.end(), train_number_before);

    const float em = ImGui::GetFontSize();
    named(tr("Train (a form)"), em * 8.0f, true);
    ImGui::SetNextItemWidth(em * 8.0f);
    if (ImGui::BeginCombo("##filter", o.filter.empty() ? tr("all (trains in a list)") : o.filter.c_str(), ImGuiComboFlags_HeightLarge)) {
        if (ImGui::Selectable(tr("all (trains in a list)"), o.filter.empty())) o.filter.clear();
        for (const auto& number : numbers)
            if (ImGui::Selectable(number.c_str(), number == o.filter)) o.filter = number;
        ImGui::EndCombo();
    }
    if (rows.empty()) {
        ImGui::TextDisabled("%s", tr("no operations yet"));
        return;
    }
    const bool index = client_.hello().knows(15);
    std::uint64_t taken = 0;
    const sg::GraphMark* changed = nullptr;
    if (ImGui::BeginTable("##operations", index ? 8 : 7,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("Time (a train card's column)"));
        ImGui::TableSetupColumn(tr("Operation (a train card's column)"));
        ImGui::TableSetupColumn(tr("Train (a form)"));
        ImGui::TableSetupColumn(tr("Station (a train card's column)"));
        ImGui::TableSetupColumn(tr("Track (a train card's column)"));
        ImGui::TableSetupColumn(tr("Who (a column)"));
        ImGui::TableSetupColumn("##acts");
        if (index) ImGui::TableSetupColumn(tr("Index (a train card's column)")); // the longest, in words where there are no codes
        ImGui::TableHeadersRow();
        const double start = session_start();
        const auto clock = [&](const sg::Tick tick) { return graph_time_text(start + static_cast<double>(tick) / (60.0 * sg::ticks_per_second)); };
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()), ImGui::GetFrameHeight());
        while (clipper.Step())
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& [event, mark] = rows[static_cast<std::size_t>(i)];
                ImGui::PushID(i);
                ImGui::TableNextRow(ImGuiTableRowFlags_None, ImGui::GetFrameHeight());
                const auto cell = [](const std::string& text) {
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(text.empty() ? dash.c_str() : text.c_str());
                };
                cell(clock(event->tick));
                cell(name_of(event->kind));
                cell(event->number.empty() ? std::string(tr("no number")) : event->number);
                cell(in.at(event->station).name);
                cell(event->track);
                cell(mark ? mark_who(*mark) + ", " + clock(mark->written) : std::string(tr("the interlocking (who wrote an operation)")));
                ImGui::TableNextColumn();
                if (mark && may_take(*mark)) {
                    if (ImGui::SmallButton(tr("Change..."))) changed = mark;
                    ImGui::SameLine();
                    if (ImGui::SmallButton(tr("Take off"))) taken = mark->id;
                }
                if (index) cell(mark ? operation_index(*mark) : std::string());
                ImGui::PopID();
            }
        ImGui::EndTable();
    }
    if (changed) change_operation(*changed);
    if (taken != 0) take_mark(taken);
}

// ------------------------------------------------------------ by name

bool GraphDesk::perform_operations(const std::string& action) {
    if (action == "graph.operations" || action.starts_with("graph.operations:")) {
        open_operations(nullptr);
        if (action.size() > 17) operations_.filter = action.substr(17);
        return true;
    }
    if (action == "graph.operations.cars") { // the button beside its train
        for (const auto& train : client_.state().trains)
            if (train.id == operations_.train && !train.number.empty()) open_page(SheetPage::consist, train.number);
        return true;
    }
    if (action == "graph.forming") {
        open_forming(sg::StationId::none);
        return true;
    }
    if (action == "graph.forming.form") {
        forming_.press = forming_.open;
        return true;
    }
    if (!action.starts_with("graph.hand.") && !action.starts_with("graph.forming.fill:")) return false;
    const bool put_now = action.starts_with("graph.hand.put:"), forming = action.starts_with("graph.forming.fill:");
    if (!put_now && !forming && !action.starts_with("graph.hand.ask:")) return true;
    std::vector<std::string> parts(1);
    for (const char c : action.substr(action.find(':') + 1)) {
        if (c == '|') parts.emplace_back();
        else parts.back() += c;
    }
    if (forming) {
        parts.resize(4);
        fill_forming(client_.infra().station(parts[0]), train_of(parts[1]), parts[2], parts[3]);
        return true;
    }
    if (parts.size() < 5) return true;
    parts.resize(8);
    const auto word = std::find_if(words.begin(), words.end(), [&](const Word& w) { return parts[4] == w.word; });
    if (word == words.end()) return true;
    const double now = view_.now ? *view_.now : session_start();
    sg::GraphMark mark;
    mark.kind = sg::GraphMark::Kind::hand;
    mark.event = word->event;
    mark.station = client_.infra().station(parts[1]);
    mark.track = parts[2];
    mark.train = train_of(parts[3]);
    mark.tick = parts[0] == "now" ? std::min(client_.clock.tick, client_.state().tick) : tick_of(graph_time(parts[0]));
    mark.index = {.from = parts[7], .number = parts[5], .to = parts[6]};
    if (put_now) {
        // Whatever this seat may do: the server's answer is what a script wants to see too.
        if (client_.hello().knows(15) || !sg::by_hand_only(mark.event)) client_.session.mark(std::move(mark));
        return true;
    }
    if (mark.event == Event::formed && client_.hello().knows(15)) { // that operation's window
        fill_forming(mark.station, mark.train, {}, parts[6]);
        return true;
    }
    GraphPick pick;
    pick.at.time = parts[0] == "now" ? now : graph_time(parts[0]);
    pick.at.station = parts[1];
    pick.at.track = parts[2];
    pick.number = parts[3];
    operations_.event = mark.event;
    open_operations(&pick);
    operations_.now = parts[0] == "now";
    if (!parts[5].empty()) put(operations_.number, parts[5]);
    if (!parts[6].empty()) put(operations_.to, parts[6]);
    if (!parts[7].empty()) put(operations_.from, parts[7]);
    return true;
}

} // namespace openrts::dispatch
