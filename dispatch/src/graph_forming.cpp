// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// «Формирование поезда» (line_desk.hpp, GraphDesk): a window of its own,
// opened from «Операции», laid out as a dispatcher among the testers asked
// (2027-01-01). Above, the train's number, its index (the station's code and the
// consist's number by themselves, the destination's code typed) and its
// locomotive, of those that stand at the station; under them the натурный лист of
// what is coupled to it, unless the locomotive goes alone. Its button gives the
// train the number and, once the train bears it, writes its forming
// (signalling/graph_marks.hpp): the thread on the graph and the train's card.

#include <openrts/dispatch/line_desk.hpp>

#include "form_row.hpp"

#include <openrts/signalling/graph_marks.hpp>
#include <openrts/signalling/graph_threads.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>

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
constexpr std::size_t code_least = 4; // a station's code has four to six figures

bool figures(const std::string& text) { return !text.empty() && text.find_first_not_of("0123456789") == std::string::npos; }

// A field that takes figures alone (ImGuiInputTextFlags_CharsDecimal takes signs and points too). True: Enter.
template <std::size_t N> bool figures_input(const char* id, std::array<char, N>& text, const float width) {
    ImGui::SetNextItemWidth(width);
    return ImGui::InputText(id, text.data(), text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackCharFilter,
                            [](ImGuiInputTextCallbackData* typed) { return typed->EventChar >= '0' && typed->EventChar <= '9' ? 0 : 1; });
}

// What is filled in by itself: as a field, not to be typed in.
void filled_in(const char* id, const std::string& text, const float width) {
    std::array<char, 241> shown{};
    put(shown, text);
    ImGui::BeginDisabled();
    ImGui::SetNextItemWidth(width);
    ImGui::InputText(id, shown.data(), shown.size(), ImGuiInputTextFlags_ReadOnly);
    ImGui::EndDisabled();
}

} // namespace

// ------------------------------------------------------------ what is filled in

// The trains at the station, those with a locomotive first, each by its track.
std::vector<GraphDesk::Rake> GraphDesk::rakes_at(const sg::StationId station) const {
    std::vector<Rake> rakes;
    if (!client_.mirror.valid || station == sg::StationId::none) return rakes;
    const auto& in = client_.infra();
    for (const auto& mark : client_.state().trains) {
        if (mark.id == sg::TrainId::none || mark.sections.empty() || ix(mark.sections.front()) >= in.sections.size()) continue;
        const auto& section = in.at(mark.sections.front());
        if (section.station != station) continue;
        Rake rake{.id = mark.id, .number = mark.number, .track = section.track, .section = section.name};
        const auto its = [&](const TrainFacts& f) { return f.present && (f.id != 0 ? f.id == static_cast<std::uint64_t>(ix(mark.id)) : !f.number.empty() && f.number == mark.number); };
        for (const auto* told : {&client_.facts, &client_.nameless})
            if (const auto f = std::find_if(told->begin(), told->end(), its); f != told->end()) rake.facts = &*f;
        rakes.push_back(std::move(rake));
    }
    std::stable_sort(rakes.begin(), rakes.end(), [](const Rake& a, const Rake& b) {
        return a.locomotive() != b.locomotive() ? a.locomotive() : a.track != b.track ? train_number_before(a.track, b.track) : train_number_before(a.number, b.number);
    });
    return rakes;
}

// «ЧМЭ3-2652 · путь 5 · 31 ваг. · № 3001».
std::string GraphDesk::rake_name(const Rake& rake) {
    std::string text = !rake.locomotive() ? std::string(tr("no locomotive (a train being formed)")) : rake.facts && !rake.facts->loco.empty() ? rake.facts->loco : std::string(tr("Train (a form)"));
    const auto add = [&](const std::string& part) { text += " \xC2\xB7 " + part; };
    if (!rake.track.empty()) add(trf("track %s", rake.track.c_str()));
    else if (!rake.section.empty()) add(rake.section);
    if (rake.cars() > 0) add(trf("%d cars (of a train being formed)", rake.cars()));
    add(rake.number.empty() ? std::string(tr("no number")) : trf("No. %s (a train's)", rake.number.c_str()));
    return text;
}

void GraphDesk::open_forming(const sg::StationId station) {
    auto& f = forming_;
    if (!client_.hello().knows(15)) return; // that server knows no forming
    f.raise = true;
    if (f.open) return; // as it was left
    f = {};
    f.open = f.raise = true;
    f.station = station;
    const auto& in = client_.infra();
    const auto places = places_for(sg::GraphMark::Kind::hand);
    const auto offered = [&](const sg::StationId id) { return std::any_of(places.begin(), places.end(), [&](const Place& p) { return p.station == id; }); };
    // The train chosen on the graph or in «Операции», where it stands.
    const auto chosen = [&](const sg::TrainId train) {
        if (train == sg::TrainId::none || !client_.mirror.valid) return false;
        for (const auto& mark : client_.state().trains) {
            if (mark.id != train || mark.sections.empty() || ix(mark.sections.front()) >= in.sections.size()) continue;
            const auto at = in.at(mark.sections.front()).station;
            if (!offered(at) || (station != sg::StationId::none && at != station)) return false;
            f.station = at;
            f.train = train;
            return true;
        }
        return false;
    };
    if (!chosen(train_of(selected_train))) (void)chosen(operations_.train);
    if (!offered(f.station)) {
        // Else the first with a locomotive.
        const auto place = std::find_if(places.begin(), places.end(), [&](const Place& p) { return std::ranges::any_of(rakes_at(p.station), &Rake::locomotive); });
        f.station = place != places.end() ? place->station : places.empty() ? sg::StationId::none : places.front().station;
    }
    const auto rakes = rakes_at(f.station);
    if (f.train == sg::TrainId::none && rakes.size() == 1) f.train = rakes.front().id;
    for (const auto& rake : rakes)
        if (rake.id == f.train) form_of(rake);
}

void GraphDesk::form_of(const Rake& rake) {
    auto& f = forming_;
    f.train = rake.id;
    f.refused.clear();
    if (!f.number_typed) put(f.number, figures(rake.number) && rake.number.size() < f.number.size() ? rake.number : std::string());
    if (f.to_typed) return;
    const auto to = client_.index_of(rake.id).to;
    const auto code = client_.station_codes.find(to);
    put(f.to, code != client_.station_codes.end() ? code->second : figures(to) ? to : std::string());
    put(f.to_name, to);
}

void GraphDesk::fill_forming(const sg::StationId station, const sg::TrainId train, const std::string& number, const std::string& to) {
    auto& f = forming_;
    f.open = false;
    open_forming(station);
    for (const auto& rake : rakes_at(f.station))
        if (rake.id == train) form_of(rake);
    if (!number.empty()) {
        put(f.number, number);
        f.number_typed = true;
    }
    if (to.empty()) return;
    const auto code = client_.station_codes.find(to);
    put(f.to, code == client_.station_codes.end() ? to : code->second);
    put(f.to_name, to);
    f.to_typed = true;
}

std::string GraphDesk::forming_number() const {
    std::string number = forming_.number.data();
    number.erase(0, std::min(number.find_first_not_of('0'), number.size()));
    return number;
}

std::string GraphDesk::forming_destination() const {
    if (client_.station_codes.empty()) return forming_.to_name.data();
    const std::string code = forming_.to.data();
    for (const auto& [name, its] : client_.station_codes)
        if (its == code) return name;
    return code;
}

std::optional<sg::GraphMark> GraphDesk::forming_mark(const Rake* rake, std::string& problem, std::string& consist) const {
    problem.clear();
    consist.clear();
    const auto& in = client_.infra();
    if (!rake) {
        problem = tr("choose the locomotive");
        return std::nullopt;
    }
    const auto to = forming_destination();
    const bool whole = client_.station_codes.empty() || !figures(to) || to.size() >= code_least; // a code not typed to its end is none yet
    sg::GraphMark mark;
    mark.kind = sg::GraphMark::Kind::hand;
    mark.event = Event::formed;
    mark.station = forming_.station;
    mark.train = rake->id;
    mark.tick = std::min(client_.clock.tick, client_.state().tick);
    mark.index = {.from = in.at(forming_.station).name, .to = whole ? to : std::string()};
    if (const auto& tracks = in.at(forming_.station).tracks; std::any_of(tracks.begin(), tracks.end(), [&](const sg::Track& t) { return t.number == rake->track; })) mark.track = rake->track;
    const auto answer = answer_to(mark);
    if (answer.refused.empty() && !answer.written.empty()) consist = answer.written.front().index.number;
    mark.number = client_.give_number ? forming_number() : rake->number;
    const auto& trains = client_.state().trains;
    if (!answer.refused.empty()) problem = answer.refused;
    else if (client_.give_number && mark.number.empty()) problem = tr("type the train's number");
    else if (std::any_of(trains.begin(), trains.end(), [&](const sg::TrainMark& t) { return t.id != rake->id && !t.number.empty() && t.number == mark.number; }))
        problem = trf("No. %s is another train's", mark.number.c_str());
    else if (to.empty() && rake->cars() > 0) problem = tr("type the destination station's code");
    else if (!whole) problem = tr("a station's code is four to six figures");
    if (!problem.empty()) return std::nullopt;
    return mark;
}

// ------------------------------------------------------------ the number, then the forming

void GraphDesk::follow_forming(const double time) {
    constexpr double patience_s = 6.0;
    auto& f = forming_;
    if (!f.mark) return;
    const auto stop = [&](std::string why) {
        f.refused = std::move(why);
        f.mark.reset();
        f.written = false;
    };
    const auto id = static_cast<std::uint64_t>(ix(f.mark->train));
    if (!f.written) {
        if (client_.number_refusal.first == id && !client_.number_refusal.second.empty()) return stop(client_.number_refusal.second);
        const auto& trains = client_.state().trains;
        const auto train = std::find_if(trains.begin(), trains.end(), [&](const sg::TrainMark& t) { return t.id == f.mark->train; });
        if (train == trains.end()) return stop(tr("a mark by hand: no such train on the line"));
        if (train->number == f.mark->number) {
            f.mark->tick = std::min(client_.clock.tick, client_.state().tick);
            client_.session.mark(*f.mark);
            f.written = true;
            f.since = time;
            return;
        }
    } else {
        for (const auto& m : client_.marks) {
            if (m.kind != sg::GraphMark::Kind::hand || m.event != Event::formed || m.train != f.mark->train || m.station != f.mark->station || m.tick < f.mark->tick) continue;
            // Done: its card, and its thread at the station's tracks.
            selected_train = sheet_ = m.number;
            card_ = 0;
            shown_ = {client_.infra().at(m.station).name, m.track, 3};
            for (auto& station : view_.stations)
                if (station.name == shown_.station) station.opened = true;
            operations_.train = m.train;
            f = {};
            ImGui::SetWindowFocus(graph_window_name().c_str());
            return;
        }
        if (!client_.journal.empty() && client_.journal.back().kind == sg::JournalKind::refusal && client_.journal.back().tick >= f.mark->tick) return stop(client_.journal.back().text);
    }
    if (time - f.since > patience_s) stop(tr("the server has not answered"));
}

void GraphDesk::scroll_to_shown() {
    if (shown_.frames == 0 || --shown_.frames > 0) return;
    const auto& rows = view_.rows;
    if (rows.first.size() != view_.stations.size() || rows.last.size() != view_.stations.size() || rows.content <= rows.shown) return;
    for (std::size_t i = 0; i < view_.stations.size(); ++i) {
        const auto& station = view_.stations[i];
        if (station.name != shown_.station) continue;
        const auto track = std::find(station.tracks.begin(), station.tracks.end(), shown_.track);
        const float part = track == station.tracks.end() || station.tracks.size() < 2
                               ? 0.0f
                               : static_cast<float>(track - station.tracks.begin()) / static_cast<float>(station.tracks.size() - 1);
        const float at = rows.first[i] + (rows.last[i] - rows.first[i]) * part;
        if (at >= rows.top && at <= rows.bottom) return; // in sight as it is
        view_.scroll = std::clamp(static_cast<double>((at - rows.top + rows.offset - rows.shown / 2.0f) / (rows.content - rows.shown)), 0.0, 1.0);
        return;
    }
}

// ------------------------------------------------------------ the window

void GraphDesk::draw_forming() {
    const double time = ImGui::GetTime();
    follow_forming(time);
    auto& f = forming_;
    if (!f.open) return;
    const float em = ImGui::GetFontSize();
    const auto room = work_size();
    ImGui::SetNextWindowPos(work_centre(), ImGuiCond_FirstUseEver, {0.5f, 0.5f});
    ImGui::SetNextWindowSize({std::min(em * 68.0f, room.x * 0.94f), std::min(em * 42.0f, room.y * 0.92f)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({std::min(em * 24.0f, room.x), std::min(em * 16.0f, room.y)}, room);
    ImGui::SetNextWindowBgAlpha(1.0f);
    if (f.raise) ImGui::SetNextWindowFocus();
    f.raise = false;
    if (begin_floating((std::string(tr("Forming of a train (a window)")) + "###graph_forming").c_str(), &f.open, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse)) {
        const auto places = places_for(sg::GraphMark::Kind::hand);
        if (places.empty()) {
            ui::wrapped_text(tr("The station's DSP or the DNC writes them."));
        } else {
            if (std::none_of(places.begin(), places.end(), [&](const Place& p) { return p.station == f.station; })) {
                f.station = places.front().station;
                f.train = sg::TrainId::none;
            }
            const auto rakes = rakes_at(f.station);
            if (ImGui::BeginChild("##top", {0.0f, 0.0f}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY)) draw_forming_top(places, rakes, time);
            ImGui::EndChild();
            // Its cars, as the sheet of a train on the graph has them.
            const auto rake = std::find_if(rakes.begin(), rakes.end(), [&](const Rake& r) { return r.id == f.train; });
            if (rake == rakes.end()) {
                ImGui::TextDisabled("%s", rakes.empty() ? tr("no trains at the station") : tr("the cars coupled to the locomotive will be here"));
            } else if (rake->facts && rake->facts->cars > 0 && rake->cars() <= 0) {
                ImGui::TextDisabled("%s", tr("a locomotive without cars: its consist list is not filled in"));
            } else {
                TrainSheet sheet;
                sheet.number = rake->number;
                sheet.here = true;
                if (rake->facts) sheet.facts = *rake->facts;
                sheet.told = rake->facts != nullptr;
                ImGui::PushID("forming");
                draw_consist(sheet, forming_papers_, false);
                ImGui::PopID();
            }
        }
    }
    ImGui::End();
}

void GraphDesk::draw_forming_top(const std::vector<Place>& places, const std::vector<Rake>& rakes, const double time) {
    auto& f = forming_;
    const auto& in = client_.infra();
    const float em = ImGui::GetFontSize();
    const auto code_of = [&](const std::string& station) {
        const auto it = client_.station_codes.find(station);
        return it == client_.station_codes.end() ? std::string() : it->second;
    };
    ImGui::BeginDisabled(f.mark.has_value());

    auto rake = std::find_if(rakes.begin(), rakes.end(), [&](const Rake& r) { return r.id == f.train; });
    const float wide = places.size() == 1 ? ImGui::CalcTextSize(places.front().name.c_str()).x : em * 13.0f;
    named(tr("Station (a form)"), wide, true);
    if (choose_station(places, f.station, wide)) {
        f.train = sg::TrainId::none;
        f.refused.clear();
        rake = rakes.end();
    }

    bool entered = false;
    const float digits = ImGui::CalcTextSize("0").x, frame = ImGui::GetStyle().FramePadding.x * 2.0f + 2.0f;
    named(tr("Number (a train card's column)"), em * 4.5f, true);
    if (client_.give_number) {
        entered = figures_input("##number", f.number, em * 4.5f);
        if (ImGui::IsItemEdited()) {
            f.number_typed = true;
            f.refused.clear();
        }
    } else {
        filled_in("##number", rake == rakes.end() ? dash : rake->number.empty() ? std::string(tr("no number")) : rake->number, em * 6.0f);
    }

    // xxxx - yyy - zzzz: the first two fill themselves in.
    std::string problem, consist;
    const auto mark = forming_mark(rake == rakes.end() ? nullptr : &*rake, problem, consist);
    const auto& from = in.at(f.station).name;
    const auto from_code = code_of(from);
    const bool codes = !client_.station_codes.empty();
    while (consist.size() == 1 || consist.size() == 2) consist.insert(consist.begin(), '0');
    const auto to = forming_destination();
    named(tr("Index (a train card's column)"), digits * 16.0f + frame * 3.0f, true);
    if (!from_code.empty()) filled_in("##from", from_code, digits * static_cast<float>(std::max<std::size_t>(from_code.size(), 4)) + frame);
    else ImGui::TextUnformatted(from.c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted("-");
    ImGui::SameLine();
    filled_in("##consist", consist.empty() ? dash : consist, digits * 4.0f + frame);
    ImGui::SameLine();
    ImGui::TextUnformatted("-");
    ImGui::SameLine();
    if (codes) {
        entered = figures_input("##to", f.to, digits * 7.0f + frame) || entered;
        if (ImGui::IsItemEdited()) {
            f.to_typed = true;
            f.refused.clear();
        }
        ImGui::SameLine(0.0f, 0.0f);
        if (ImGui::BeginCombo("##stations", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
            for (std::size_t i = 0; i < in.stations.size(); ++i) {
                const auto code = code_of(in.stations[i].name);
                if (code.empty() || in.stations[i].name == from) continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable((code + "  " + in.stations[i].name).c_str(), code == f.to.data())) {
                    put(f.to, code);
                    f.to_typed = true;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        const std::string way = from + " \xE2\x80\x94 " + (to.empty() ? "..." : to != f.to.data() ? to : to.size() < code_least ? "..." : std::string(tr("a station of another line")));
        beside(ImGui::CalcTextSize(way.c_str()).x);
        ImGui::AlignTextToFramePadding();
        ui::wrapped_text(way.c_str());
    } else {
        if (station_input("##to", f.to_name, em * 11.0f, in, client_.station_codes, entered)) f.to_typed = true;
    }

    const float across = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(tr("Locomotive (a train card's tab)")).x - ImGui::GetStyle().ItemSpacing.x;
    named(tr("Locomotive (a train card's tab)"), std::min(em * 30.0f, across), true);
    ImGui::SetNextItemWidth(std::min(em * 30.0f, across));
    if (ImGui::BeginCombo("##locomotive", rake == rakes.end() ? dash.c_str() : rake_name(*rake).c_str(), ImGuiComboFlags_HeightLarge)) {
        for (const auto& choice : rakes) {
            ImGui::PushID(static_cast<int>(ix(choice.id)));
            if (ImGui::Selectable(rake_name(choice).c_str(), choice.id == f.train)) form_of(choice);
            ImGui::PopID();
        }
        if (rakes.empty()) ImGui::TextDisabled("%s", tr("no trains at the station"));
        ImGui::EndCombo();
    }

    const bool pressed = f.press;
    f.press = false;
    ImGui::BeginDisabled(!mark || !client_.link);
    if ((ImGui::Button(tr("Form the train")) || entered || pressed) && mark && client_.link) {
        f.refused.clear();
        f.mark = *mark;
        f.written = false;
        f.since = time;
        client_.number_refusal = {}; // of a number asked for before
        if (rake->number != mark->number) client_.give_number(static_cast<std::uint64_t>(ix(mark->train)), mark->number);
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    const std::string& said = !f.refused.empty() ? f.refused : problem;
    if (!said.empty() && !f.mark) {
        beside(ImGui::CalcTextSize(said.c_str()).x);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::warn));
        ui::wrapped_text(said.c_str());
        ImGui::PopStyleColor();
    }
}

} // namespace openrts::dispatch
