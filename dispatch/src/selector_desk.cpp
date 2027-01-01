// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The selector's window (phone_desk.hpp; sheets 52 and 53): a display, the
// blue and the red key, a column of the lines' keys, the journal of the shift.

#include <openrts/dispatch/phone_desk.hpp>

#include "phone_panel.hpp"
#include <openrts/dispatch/blocks.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cfloat>
#include <cstdio>

#include <imgui.h>

namespace openrts::dispatch {

namespace sg = signalling;
using sg::ix;
using ui::tr;
using ui::trf;
using K = sg::VoiceAction::Kind;
using To = MicrophoneUse::To;

std::string SelectorDesk::ringing() const {
    const auto& v = client_.voice;
    const auto& in = client_.infra();
    if (v.channel.incoming) return tr("Selector: the DNC is calling");
    for (const auto& n : v.neighbours)
        if (n.incoming && n.call == sg::CallState::ringing) return trf("Selector: %s is calling", in.at(n.station).name.c_str());
    return {};
}

void SelectorDesk::say(const TalkKeys::Actions& actions) {
    for (const auto& action : actions) client_.session.voice(action);
}

// The keys of the lines: a ДСП's are the ДНЦ's and the neighbours', the ДНЦ's are every station of the section.
void SelectorDesk::station_keys(const Fonts& fonts, const double time, const float width) {
    const auto& v = client_.voice;
    const auto& in = client_.infra();
    const bool dnc = client_.hello().you.role == sg::Role::dnc;
    auto& keys = board_.keys;
    if (!dnc) {
        PhoneKey key;
        key.label = tr("The DNC");
        key.enabled = v.channel.exists;
        const std::string who = v.channel.dnc.user != 0 ? v.channel.dnc.name : std::string(tr("no DNC on the line"));
        const bool joined = v.channel.joined;
        key.sub = who + " · " + (v.channel.incoming ? tr("is calling you") : joined ? tr("you are in the channel") : tr("you are not in the channel"));
        key.lamp = v.channel.incoming ? Lamp::blinking : joined ? Lamp::green : Lamp::off;
        key.down = keys.chosen() == To::channel;
        if (phone_key("##dnc", key, fonts, width, 46.0f, time).pressed) say(keys.press_channel(v));
    }
    // The ДНЦ's in as many columns as there is room for.
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const int columns = dnc ? std::max(1, static_cast<int>((width + gap) / (230.0f + gap))) : 1;
    const float each = (width - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    int column = 0;
    const float left = ImGui::GetCursorPosX();
    float row = ImGui::GetCursorPosY(), below = row;
    for (const auto& n : v.neighbours) {
        const auto& ringing = v.channel.ringing;
        const bool out = dnc ? std::find(ringing.begin(), ringing.end(), n.station) != ringing.end() : n.call == sg::CallState::ringing && !n.incoming;
        const bool coming = !dnc && n.call == sg::CallState::ringing && n.incoming;
        const bool talk = !dnc && n.call == sg::CallState::talking;
        const bool member = dnc && std::any_of(v.channel.members.begin(), v.channel.members.end(), [&](const sg::VoiceParty& p) { return p.station == n.station; });
        PhoneKey key;
        key.label = in.at(n.station).name;
        key.enabled = n.who.user != 0 || n.call != sg::CallState::none;
        std::string who = n.who.name;
        if (n.who.user == 0) {
            const auto& s = client_.state().stations[ix(n.station)];
            who = client_.mirror.valid && s.control == sg::Control::dc ? (dnc ? tr("central control: you") : tr("central control: the DNC")) : tr("nobody: the automation");
        }
        key.sub = who;
        const bool chosen = !dnc && keys.chosen() == To::line && keys.chosen_line() == n.station;
        if (out) key.sub += std::string(" · ") + tr("a call: it rings");
        else if (coming) key.sub += std::string(" · ") + tr("is calling you");
        else if (talk) key.sub += std::string(" · ") + (n.speaking ? tr("speaks") : tr("a talk"));
        else if (dnc && n.who.user != 0) key.sub += std::string(" · ") + (member ? tr("in the channel") : tr("not in the channel"));
        key.lamp = coming || out ? Lamp::blinking : talk || member ? Lamp::green : Lamp::off;
        key.down = chosen;
        ImGui::SetCursorPos({left + static_cast<float>(column) * (each + gap), row});
        ImGui::PushID(static_cast<int>(ix(n.station)));
        if (phone_key("##line", key, fonts, each, 46.0f, time).pressed) say(keys.press_line(v, n.station, dnc));
        ImGui::PopID();
        below = std::max(below, ImGui::GetCursorPosY());
        if (++column == columns) {
            column = 0;
            row = below;
        }
    }
    ImGui::SetCursorPos({left, below});
    ImGui::Dummy({0.0f, 0.0f});
}

void SelectorDesk::draw(const Fonts& fonts, const double time, bool* open) {
    const auto& v = client_.voice;
    const auto& in = client_.infra();
    const auto& hello = client_.hello();
    const bool dnc = hello.you.role == sg::Role::dnc;
    const auto& sound = board_.sound;
    const std::string who = dnc ? std::string(tr("DNC")) : hello.station == sg::StationId::none ? std::string(tr("DSP")) : trf("DSP %s", in.at(hello.station).name.c_str());
    const float wide = dnc ? 820.0f : 660.0f;
    ImGui::SetNextWindowSize({wide, 640.0f}, ImGuiCond_FirstUseEver);
    // On the left half, beside the radio's (radio_desk.cpp) where there is room for both; never past the left edge.
    const auto centre = work_centre();
    ImGui::SetNextWindowPos({std::max(centre.x - work_size().x * 0.5f + 8.0f, centre.x - wide - 4.0f), centre.y}, ImGuiCond_FirstUseEver, {0.0f, 0.5f});
    ImGui::SetNextWindowSizeConstraints({340.0f, 220.0f}, {FLT_MAX, FLT_MAX});
    ImGui::SetNextWindowBgAlpha(1.0f); // over the diagram: its lines must not show through
    if (!begin_floating((trf("Selector · %s", who.c_str()) + "###selector").c_str(), open)) {
        ImGui::End();
        return;
    }
    // The server carries the selector's voice between people's consoles; this console speaks with a microphone.
    const bool carried = hello.people && hello.voice;
    const bool can_speak = !carried || (sound && sound->speaks);
    const char* voice_title = tr("voice: on");
    if (!v.available || !client_.link) voice_title = tr("voice: none");
    else if (carried && !sound) voice_title = tr("voice: none at this console");
    else if (carried && sound->hears && !sound->speaks) voice_title = tr("voice: you hear, you cannot speak");
    else if (carried && !sound->hears && sound->speaks) voice_title = tr("voice: you speak, you do not hear");
    else if (carried && !sound->hears) voice_title = tr("voice: none at this console");
    else if (carried) voice_title = tr("voice: on");
    else if (hello.people) voice_title = tr("voice: none (calls only)");
    else if (hello.simulator) voice_title = tr("voice: none (the simulator)");
    title_right(voice_title);
    if (!v.available || !client_.link) {
        ui::wrapped_hint(client_.link ? tr("The server does not relay voice: the selector does not work here.") : tr("No link to the server: the selector does not work."));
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
    if (carried && !sound)
        banner(Tone::info, tr("No voice at this console:"),
               tr("the console in the game's window has no sound of its own. The calls ring and are answered, the button shows who speaks; the words are heard and said in the program openrts-arm."));
    else if (carried && (!sound->note.empty() || !sound->hears))
        banner(Tone::warn, tr("Voice:"), !sound->note.empty() ? sound->note : std::string(tr("no sound device or the sound is off: you do not hear the selector")));
    else if (!carried && hello.people)
        banner(Tone::info, tr("No voice:"),
               tr("the voice is switched off on the server. A call rings at the other person's console, he answers or drops it, the button shows who speaks. The words themselves go by your usual voice chat. A bot answers by itself."));
    else if (!carried && hello.simulator)
        banner(Tone::info, tr("Simulator:"), tr("the other side is a bot. The calls ring and are answered, no voice is carried."));

    auto& keys = board_.keys;
    const auto& use = keys.use();
    const auto line_name = [&](const sg::StationId station) { return in.at(station).name; };
    const auto names = [&](const std::vector<sg::VoiceParty>& parties) {
        std::string text;
        for (const auto& p : parties) {
            if (!text.empty()) text += ", ";
            text += p.station == sg::StationId::none ? p.name : trf("%s (%s)", line_name(p.station).c_str(), p.name.c_str());
        }
        return text;
    };

    begin_housing("##set");
    // The display: what is on, who calls, who speaks, where the microphone is.
    std::vector<DisplayLine> lines;
    const auto* chosen = [&]() -> const sg::VoiceNeighbour* {
        for (const auto& n : v.neighbours)
            if (keys.chosen() == To::line && n.station == keys.chosen_line()) return &n;
        return nullptr;
    }();
    if (dnc) {
        int holders = 0;
        for (const auto& n : v.neighbours) holders += n.who.user != 0 ? 1 : 0;
        lines.push_back({std::string(tr("The DNC's channel")) + " · " + trf("in the channel: %d of %d DSP", static_cast<int>(v.channel.members.size()), holders), true});
    } else if (chosen) {
        lines.push_back({trf("A talk: %s", chosen->who.name.empty() ? line_name(chosen->station).c_str() : trf("%s (%s)", line_name(chosen->station).c_str(), chosen->who.name.c_str()).c_str()), true});
    } else {
        lines.push_back({v.channel.joined ? tr("The DNC's channel") : tr("No talk"), true});
    }
    std::string calling;
    const auto add = [](std::string& list, const std::string& one) { list += (list.empty() ? "" : ", ") + one; };
    if (v.channel.incoming) add(calling, tr("The DNC"));
    for (const auto& n : v.neighbours)
        if (!dnc && n.call == sg::CallState::ringing && n.incoming) add(calling, line_name(n.station));
    if (!calling.empty()) lines.push_back({trf("Calls you: %s", calling.c_str()), true});
    std::string called;
    for (const auto station : v.channel.ringing) add(called, line_name(station));
    for (const auto& n : v.neighbours)
        if (!dnc && n.call == sg::CallState::ringing && !n.incoming) add(called, line_name(n.station));
    if (!called.empty()) lines.push_back({trf("You call: %s", called.c_str())});
    std::string speaking = names(v.channel.speaking);
    for (const auto& n : v.neighbours)
        if (n.speaking) add(speaking, line_name(n.station));
    if (!speaking.empty()) lines.push_back({trf("speaking: %s", speaking.c_str())});
    if (v.channel.joined || dnc) {
        std::string members = names(v.channel.members);
        if (v.channel.dnc.user != 0 && !dnc) members = members.empty() ? v.channel.dnc.name : v.channel.dnc.name + ", " + members;
        if (!members.empty()) lines.push_back({std::string(tr("In the channel")) + ": " + members});
    }
    if (carried && sound && sound->speaks)
        lines.push_back({use.to == To::channel  ? std::string(tr("Microphone: into the DNC's channel"))
                         : use.to == To::line   ? trf("Microphone: to %s", line_name(use.station).c_str())
                         : use.on()             ? std::string(tr("Microphone: into the radio"))
                                                : std::string(tr("Microphone: off"))});
    phone_display(fonts, lines, 4);
    ImGui::Spacing();
    if (carried && use.to == To::line && use.open) {
        microphone_plate(fonts, trf("%s hears you", line_name(use.station).c_str()), sound ? sound->level : 0.0f, 0.0f);
        ImGui::Spacing();
    }

    // The red and the blue key at the left, the lines' at the right; under one another in a narrow window.
    const float room = ImGui::GetContentRegionAvail().x, gap = ImGui::GetStyle().ItemSpacing.x * 1.5f;
    const bool beside = room >= 470.0f;
    const float left = beside ? std::clamp(room * 0.38f, 200.0f, 290.0f) : room;
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + left);
    const ImVec2 top = ImGui::GetCursorPos();
    bool anything = dnc ? !v.channel.ringing.empty() : v.channel.joined || v.channel.incoming;
    for (const auto& n : v.neighbours) anything = anything || (!dnc && n.call != sg::CallState::none);
    PhoneKey red{.label = tr("End the call"), .cap = Cap::red, .enabled = anything};
    if (phone_key("##red", red, fonts, left, 44.0f, time).pressed) say(keys.press_red(v, dnc));
    PhoneKey blue{.label = tr("Microphone"), .cap = Cap::blue};
    const bool somewhere = dnc || v.channel.joined || chosen;
    blue.enabled = can_speak && somewhere;
    blue.sub = !can_speak ? tr("no microphone") : !somewhere ? std::string() : chosen && !(use.open && v.channel.joined) ? trf("hold: to %s", line_name(chosen->station).c_str()) : std::string(tr("hold: into the DNC's channel"));
    blue.down = use.on() && !use.radio() && (!use.open || board_.key_down(TalkBoard::Button::selector));
    if (phone_key("##blue", blue, fonts, left, 64.0f, time).held) board_.blue = true;
    if (carried && sound && sound->speaks && use.on() && !use.open && !use.radio()) ImGui::ProgressBar(std::clamp(sound->level, 0.0f, 1.0f), {left, 8.0f}, "");
    if (dnc && phone_key("##circular", {.label = tr("Circular: call every DSP")}, fonts, left, 40.0f, time).pressed) client_.session.voice(sg::VoiceAction{K::call_all});
    if (carried && sound && board_.settings) {
        talk_key_row(board_, TalkBoard::Button::selector);
        if (!dnc) {
            // The choice is the person's: an open microphone hears the room, and from loudspeakers itself.
            ImGui::Spacing();
            ui::wrapped_text(tr("On a neighbour's line:"));
            bool& line_open = board_.settings->open_line;
            if (ImGui::RadioButton(tr("speak with the key held"), !line_open) && line_open) {
                line_open = false;
                board_.settings_changed = true;
            }
            if (ImGui::RadioButton(tr("the microphone is open"), line_open) && !line_open) {
                line_open = true;
                board_.settings_changed = true;
            }
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    if (beside) {
        const float after = ImGui::GetCursorPosY();
        ImGui::SetCursorPos({top.x + left + gap, top.y});
        ImGui::BeginGroup();
        station_keys(fonts, time, room - left - gap);
        ImGui::EndGroup();
        ImGui::SetCursorPos({top.x, std::max(after, ImGui::GetCursorPosY())});
        ImGui::Dummy({0.0f, 0.0f});
    } else {
        ImGui::Spacing();
        station_keys(fonts, time, room);
    }
    end_housing();

    // The selector's journal.
    ImGui::Spacing();
    ImGui::SeparatorText(tr("The selector's journal of the shift"));
    if (ImGui::BeginTable("##notes", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          {0.0f, std::max(110.0f, ImGui::GetContentRegionAvail().y)})) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn(tr("Time"), ImGuiTableColumnFlags_WidthFixed, 72.0f);
        ImGui::TableSetupColumn(tr("Who (the selector's journal)"), ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn(tr("What (the selector's journal)"), ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn(tr("Lasted"), ImGuiTableColumnFlags_WidthFixed, 72.0f);
        ImGui::TableHeadersRow();
        for (auto it = client_.voice_notes.rbegin(); it != client_.voice_notes.rend(); ++it) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(client_.time_text(it->tick).c_str());
            ImGui::TableNextColumn();
            ui::wrapped_text(it->who.c_str());
            ImGui::TableNextColumn();
            ui::wrapped_text(it->text.c_str());
            ImGui::TableNextColumn();
            if (it->lasted == 0) {
                ImGui::TextDisabled("—");
            } else {
                const auto seconds = (it->lasted + sg::ticks_per_second - 1) / sg::ticks_per_second;
                char text[32];
                std::snprintf(text, sizeof text, "%d:%02d", static_cast<int>(seconds / 60), static_cast<int>(seconds % 60));
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(text).x));
                ImGui::TextUnformatted(text);
            }
        }
        ImGui::EndTable();
    }
    ImGui::End();
}

} // namespace openrts::dispatch
