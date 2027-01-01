// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The window of the radio with the drivers (phone_desk.hpp): an apparatus for
// the train radio and one for the station radio, side by side, each with its
// display, its talk key and a field of direct keys, one for each driver on
// the line; a journal under them.
//
// It is the radio of the server's map console on the same server (net/voice.hpp,
// net/v2/messages.hpp RadioCall): the same messages and rights. Its zone is
// the seat's station's.

#include <openrts/dispatch/phone_desk.hpp>

#include "phone_panel.hpp"
#include <openrts/dispatch/blocks.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <utility>

#include <imgui.h>

namespace openrts::dispatch {

namespace sg = signalling;
using ui::tr;
using ui::trf;

namespace {

constexpr double talk_over_after = 0.6;  // s without a frame: nobody speaks there
constexpr double talk_forgotten = 2.0;   // ... and the talk is over, its end lost
constexpr double call_shown = 30.0;      // s a call stands on the display
constexpr double call_again = 4.0;       // the server takes no call sooner after one (net::v2::radio_call_interval)
constexpr std::size_t notes_most = 200;

std::size_t index(const Air air) { return air == Air::station ? 1u : 0u; }
const char* short_name(const Air air) { return air == Air::station ? tr("station radio") : tr("train radio"); }

} // namespace

RadioZone radio_zone_of(const sg::StationPlace& place) {
    RadioZone zone;
    zone.tile_x = place.tile_x;
    zone.tile_z = place.tile_z;
    zone.x = static_cast<float>(place.x);
    zone.z = static_cast<float>(place.z);
    const float reach = static_cast<float>(place.reach_m) + 2000.0f;
    zone.station_m = std::clamp(reach, 4000.0f, 100000.0f);
    // No less than a driver's own radio reaches (net::voice_reach).
    zone.train_m = std::max(zone.station_m, std::clamp(static_cast<float>(place.next_m), 10000.0f, 30000.0f));
    return zone;
}

std::string RadioDesk::who(const std::string& nick, const bool dispatcher) const {
    if (dispatcher) return trf("dispatcher %s", nick.c_str());
    for (const auto& f : client_.facts)
        if (f.present && f.driver == nick && !f.number.empty()) return trf("train %s, %s", f.number.c_str(), nick.c_str());
    return nick;
}

void RadioDesk::note(const Air air, std::string who, std::string text) {
    notes_.push_front({client_.clock.tick, air, std::move(who), std::move(text)});
    if (notes_.size() > notes_most) notes_.pop_back();
}

void RadioDesk::hear(const VoicePacket& packet, const double time) {
    if (packet.air == Air::selector) return;
    const auto it = talks_.find(packet.nick);
    if (packet.last) {
        if (it == talks_.end()) return;
        note(it->second.air, it->second.who, trf("talked %d s", static_cast<int>(std::ceil(time - it->second.since))));
        talks_.erase(it);
        return;
    }
    if (it != talks_.end()) {
        it->second.heard = time;
        return;
    }
    talks_[packet.nick] = {packet.air, who(packet.nick, packet.dispatcher), time, time};
}

void RadioDesk::settle(const double time) {
    // Its end was lost, or it went out of reach.
    for (auto it = talks_.begin(); it != talks_.end();) {
        if (time - it->second.heard < talk_forgotten) {
            ++it;
            continue;
        }
        note(it->second.air, it->second.who, trf("talked %d s", static_cast<int>(std::ceil(it->second.heard - it->second.since))));
        it = talks_.erase(it);
    }
}

void RadioDesk::take(const RadioCall& call, const double time) {
    if (call.echo) {
        note(call.air, tr("you"), call.heard == 0 ? std::string(tr("a call, nobody heard it")) : trf("a call, heard by %u", call.heard));
        return;
    }
    std::string from = who(call.nick, call.dispatcher);
    if (from == call.nick && !call.train.empty()) from = trf("train %s, %s", call.train.c_str(), call.nick.c_str());
    caller_[index(call.air)] = from;
    caller_nick_[index(call.air)] = call.nick;
    called_at_[index(call.air)] = time;
    note(call.air, from, tr("a call"));
    rang_ = true;
}

std::string RadioDesk::ringing(const double time) const {
    for (const auto air : {Air::train, Air::station})
        if (time - called_at_[index(air)] < call_shown) return trf("Radio: %s is calling", caller_[index(air)].c_str());
    return {};
}

std::string RadioDesk::speaking(const Air air, const double time) const {
    std::string text;
    for (const auto& [nick, talk] : talks_)
        if (talk.air == air && time - talk.heard < talk_over_after) text += (text.empty() ? "" : ", ") + talk.who;
    return text;
}

void RadioDesk::call(const Air air, std::string to, const double time) {
    if (time - asked_at_ < call_again) return;
    asked_at_ = time;
    asked.push_back({air, std::move(to)});
}

void RadioDesk::direct_keys(const Air air, const Fonts& fonts, const double time, const bool there) {
    struct Row {
        const TrainFacts* facts;
        double km; // from the station, along the line; below zero: not known
    };
    std::vector<Row> rows;
    const auto& in = client_.infra();
    const auto& hello = client_.hello();
    const auto here = hello.station;
    // Out of the zone a call reaches nobody: no key there. The line is longer than the straight way by no more than this.
    constexpr double winding = 1.5;
    const auto zone = hello.place ? std::optional(radio_zone_of(*hello.place)) : std::nullopt;
    const double reach_km = zone ? winding * static_cast<double>(air == Air::station ? zone->station_m : zone->train_m) / 1000.0 : 1.0e9;
    for (const auto& f : client_.facts) {
        if (!f.present || f.who != TrainFacts::Who::player || f.driver.empty()) continue;
        double km = -1.0;
        if (here != sg::StationId::none)
            if (const auto at = client_.train_places.find(static_cast<sg::TrainId>(f.id)); at != client_.train_places.end())
                km = std::abs(static_cast<double>(at->second - in.at(here).at_mm)) / 1.0e6;
        if (km <= reach_km) rows.push_back({&f, km});
    }
    // The nearest first.
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return (a.km < 0.0 ? 1.0e9 : a.km) < (b.km < 0.0 ? 1.0e9 : b.km); });
    const bool again = time - asked_at_ >= call_again;
    const bool called = time - called_at_[index(air)] < call_shown;
    PhoneKey all{.label = tr("Call everybody"), .sub = tr("in the zone"), .lamp = again ? Lamp::off : Lamp::amber, .enabled = there && again};
    if (phone_key("##all", all, fonts, 0.0f, 40.0f, time).pressed) call(air, {}, time);
    if (rows.empty()) {
        ui::wrapped_hint(tr("nobody drives a train in the zone"));
        return;
    }
    // A few keys as they are; more of them scroll.
    constexpr float one = 40.0f;
    const bool many = rows.size() > 4;
    if (many) ImGui::BeginChild("##field", {0.0f, (one + 10.0f) * 4.5f});
    for (const auto& r : rows) {
        const bool calls = called && caller_nick_[index(air)] == r.facts->driver;
        PhoneKey key{.label = r.facts->number, .sub = r.facts->driver, .lamp = calls ? Lamp::blinking : Lamp::off, .enabled = there && again};
        if (r.km >= 0.0) key.sub += " · " + trf("%.1f km", r.km);
        ImGui::PushID(r.facts);
        if (phone_key("##driver", key, fonts, 0.0f, one, time).pressed) call(air, r.facts->driver, time);
        ImGui::PopID();
    }
    if (many) ImGui::EndChild();
}

void RadioDesk::apparatus(const Air air, const Fonts& fonts, const double time, const RadioMeans& means, const bool voice, const float width) {
    const bool train = air == Air::train;
    const auto button = train ? TalkBoard::Button::train : TalkBoard::Button::station;
    const bool there = means.there && (train || means.station);
    const auto& use = board_.keys.use();
    const bool on_air = use.on() && use.air() == air;
    auto* settings = board_.settings;
    bool* heard = !settings ? nullptr : train ? &settings->radio_train : &settings->radio_station;
    ImGui::PushID(train ? "train" : "station");
    begin_housing("##radio", width);
    const auto speaks = speaking(air, time);
    std::vector<DisplayLine> lines;
    lines.push_back({client_.time_text(client_.clock.tick) + "  " + (train ? tr("Train radio, КВ") : tr("Station radio, УКВ")), true});
    lines.push_back({!there     ? std::string(means.there ? tr("This server has no station radio") : tr("No radio"))
                     : on_air   ? std::string(tr("You speak"))
                     : !speaks.empty() ? trf("speaking: %s", speaks.c_str())
                     : heard && !*heard ? std::string(tr("Switched off"))
                                        : std::string(tr("Silence")),
                     there && (on_air || !speaks.empty())});
    if (time - called_at_[index(air)] < call_shown) lines.push_back({trf("Calls you: %s", caller_[index(air)].c_str()), true});
    phone_display(fonts, lines, 3);
    const bool can = there && voice && board_.sound && board_.sound->speaks;
    PhoneKey talk{.label = tr("Speak"), .cap = Cap::blue, .enabled = can};
    talk.sub = can ? tr("hold") : !there ? tr("no radio here") : !voice ? tr("no voice on the server") : tr("no microphone");
    talk.down = on_air;
    if (phone_key("##talk", talk, fonts, 0.0f, 64.0f, time).held) (train ? board_.train : board_.station) = true;
    if (on_air && board_.sound) ImGui::ProgressBar(std::clamp(board_.sound->level, 0.0f, 1.0f), {-FLT_MIN, 8.0f}, "");
    talk_key_row(board_, button);
    if (settings) {
        ImGui::BeginDisabled(!there);
        if (ui::wrapped_checkbox(tr("Listen"), heard)) board_.settings_changed = true;
        ImGui::BeginDisabled(!*heard);
        float& volume = train ? settings->radio_train_volume : settings->radio_station_volume;
        int percent = static_cast<int>(std::lround(volume * 100.0f));
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::SliderInt("##volume", &percent, 0, 200, tr("Loudness: %d %%"))) volume = static_cast<float>(percent) / 100.0f;
        if (ImGui::IsItemDeactivatedAfterEdit()) board_.settings_changed = true;
        ImGui::EndDisabled();
        ImGui::EndDisabled();
    }
    ImGui::Spacing();
    ui::wrapped_text(tr("Direct call"));
    direct_keys(air, fonts, time, there);
    end_housing();
    ImGui::PopID();
}

void RadioDesk::draw(const Fonts& fonts, const double time, bool* open, const RadioMeans& means, const bool voice) {
    settle(time);
    const auto& hello = client_.hello();
    ImGui::SetNextWindowSize({660.0f, 720.0f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(work_centre(), ImGuiCond_FirstUseEver, {work_size().x >= 1360.0f ? -0.005f : 0.4f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({340.0f, 220.0f}, {FLT_MAX, FLT_MAX});
    ImGui::SetNextWindowBgAlpha(1.0f);
    if (!begin_floating((std::string(tr("Radio with the drivers")) + "###radio").c_str(), open)) {
        ImGui::End();
        return;
    }
    if (!hello.people) {
        // The trainer's trains have nobody to talk to.
        ui::wrapped_hint(tr("On a server's line only"));
        ImGui::End();
        return;
    }
    Context context;
    context.fonts = &fonts;
    const auto banner = [&](const Tone tone, std::string lead, std::string text) {
        std::vector<Block> blocks(1);
        blocks[0].kind = "banner";
        blocks[0].tone = tone;
        blocks[0].lead = std::move(lead);
        blocks[0].text = std::move(text);
        draw_blocks(blocks, context);
    };
    if (!client_.link || !means.there) banner(Tone::error, tr("No radio:"), client_.link ? tr("this server has no radio for the console") : tr("no link to the server"));
    else if (!voice) banner(Tone::warn, tr("No voice:"), tr("it is switched off on the server; the calls work"));
    else if (board_.sound && (!board_.sound->note.empty() || !board_.sound->hears))
        banner(Tone::warn, tr("Voice:"), !board_.sound->note.empty() ? board_.sound->note : std::string(tr("no sound device or the sound is off: you hear nobody")));
    if (means.recorded) ui::wrapped_text(tr("This server records the voice of the game."));
    if (hello.place) {
        const auto zone = radio_zone_of(*hello.place);
        ui::wrapped_text(trf("Zone: %s, train radio %.0f km, station radio %.0f km", client_.infra().at(hello.station).name.c_str(), static_cast<double>(zone.train_m) / 1000.0,
                             static_cast<double>(zone.station_m) / 1000.0)
                             .c_str());
    } else {
        ui::wrapped_text(tr("Zone: the whole line"));
    }
    const float room = ImGui::GetContentRegionAvail().x, gap = ImGui::GetStyle().ItemSpacing.x;
    const bool beside = room >= 480.0f;
    const float each = beside ? std::floor((room - gap) / 2.0f) : room;
    apparatus(Air::train, fonts, time, means, voice, each);
    if (beside) ImGui::SameLine();
    apparatus(Air::station, fonts, time, means, voice, each);
    if (board_.settings && ui::wrapped_checkbox(tr("Hear the other dispatchers"), &board_.settings->radio_dispatchers)) board_.settings_changed = true;
    ImGui::SeparatorText(tr("The radio's journal"));
    if (ImGui::BeginTable("##radio_notes", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          {0.0f, std::max(110.0f, ImGui::GetContentRegionAvail().y)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("Time"), ImGuiTableColumnFlags_WidthFixed, 72.0f);
        ImGui::TableSetupColumn(tr("Radio"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn(tr("Who (the selector's journal)"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn(tr("What (the selector's journal)"), ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableHeadersRow();
        for (const auto& n : notes_) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(client_.time_text(n.tick).c_str());
            ImGui::TableNextColumn();
            ui::wrapped_text(short_name(n.air));
            ImGui::TableNextColumn();
            ui::wrapped_text(n.who.c_str());
            ImGui::TableNextColumn();
            ui::wrapped_text(n.text.c_str());
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace openrts::dispatch
