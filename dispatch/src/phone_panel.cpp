// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The parts of the selector's and the radio's windows (phone_panel.hpp).

#include "phone_panel.hpp"

#include <openrts/diagram/draw.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>

#include <imgui_internal.h>

namespace openrts::dispatch {

using ui::tr;
using ui::trf;

namespace {

constexpr ImU32 housing = IM_COL32(34, 37, 42, 255);
constexpr ImU32 housing_edge = IM_COL32(70, 76, 86, 255);
constexpr ImU32 glass = IM_COL32(150, 171, 148, 255);
constexpr ImU32 glass_ink = IM_COL32(24, 34, 26, 255);
constexpr ImU32 plate = IM_COL32(222, 221, 212, 255);
constexpr ImU32 plate_ink = IM_COL32(26, 28, 32, 255);

ImVec2 measure(ImFont* font, const std::string& text, const float wrap) {
    return text.empty() ? ImVec2{} : font->CalcTextSizeA(font->FontSize, FLT_MAX, wrap, text.c_str(), text.c_str() + text.size());
}

void write(ImDrawList* list, ImFont* font, const ImVec2 at, const ImU32 ink, const std::string& text, const float wrap) {
    if (!text.empty()) list->AddText(font, font->FontSize, {std::floor(at.x), std::floor(at.y)}, ink, text.c_str(), text.c_str() + text.size(), wrap);
}

// The same, each of its lines in the middle of `room`.
void write_centred(ImDrawList* list, ImFont* font, ImVec2 at, const float room, const ImU32 ink, const std::string& text) {
    const char* from = text.c_str();
    const char* const end = from + text.size();
    while (from < end) {
        const char* stop = font->CalcWordWrapPositionA(1.0f, from, end, room);
        if (stop == from) ++stop;
        const float w = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, from, stop).x;
        list->AddText(font, font->FontSize, {std::floor(at.x + (room - w) / 2.0f), std::floor(at.y)}, ink, from, stop);
        at.y += font->FontSize;
        from = stop;
        while (from < end && *from == ' ') ++from;
    }
}

void lamp_at(ImDrawList* list, const ImVec2 centre, const float radius, const Lamp lamp, const double time) {
    if (lamp == Lamp::none) return;
    const bool lit = lamp != Lamp::blinking || std::fmod(time, 1.0) < 0.6;
    const ImU32 colour = lamp == Lamp::off || !lit ? IM_COL32(66, 70, 66, 255) : lamp == Lamp::green ? IM_COL32(60, 200, 90, 255) : IM_COL32(240, 160, 30, 255);
    list->AddCircleFilled(centre, radius, colour, 20);
    list->AddCircle(centre, radius, IM_COL32(20, 20, 20, 255), 20, 1.0f);
}

} // namespace

void begin_housing(const char* id, const float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, housing);
    ImGui::PushStyleColor(ImGuiCol_Border, housing_edge);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {12.0f, 12.0f});
    ImGui::BeginChild(id, {width, 0.0f}, ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize);
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void end_housing() { ImGui::EndChild(); }

void phone_display(const Fonts& fonts, const std::vector<DisplayLine>& lines, const int least) {
    constexpr float pad = 10.0f;
    const float width = std::max(80.0f, ImGui::GetContentRegionAvail().x);
    const float wrap = width - 2.0f * pad;
    float text_height = 0.0f;
    for (const auto& line : lines) text_height += measure(line.strong ? fonts.bold : fonts.ui, line.text.empty() ? " " : line.text, wrap).y + 2.0f;
    const float height = std::max(text_height, static_cast<float>(least) * (fonts.ui->FontSize + 2.0f)) + 2.0f * pad;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    auto* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, {at.x + width, at.y + height}, glass, 4.0f);
    list->AddRect(at, {at.x + width, at.y + height}, IM_COL32(12, 14, 16, 255), 4.0f, 0, 3.0f);
    float y = at.y + pad;
    for (const auto& line : lines) {
        auto* font = line.strong ? fonts.bold : fonts.ui;
        write(list, font, {at.x + pad, y}, glass_ink, line.text, wrap);
        y += measure(font, line.text.empty() ? " " : line.text, wrap).y + 2.0f;
    }
    ImGui::Dummy({width, height});
}

KeyState phone_key(const char* id, const PhoneKey& key, const Fonts& fonts, float width, const float least_height, const double time) {
    if (width <= 0.0f) width = ImGui::GetContentRegionAvail().x;
    width = std::max(60.0f, width);
    const bool line = key.cap == Cap::plain;
    constexpr float pad = 8.0f;
    const float cap_width = line ? 42.0f : 0.0f;
    const float room = std::max(30.0f, width - cap_width - 2.0f * pad);
    const ImVec2 label = measure(fonts.bold, key.label, room), sub = measure(fonts.ui, key.sub, room);
    const float text_height = label.y + (key.sub.empty() ? 0.0f : sub.y + 2.0f);
    const float height = std::max(least_height, text_height + 2.0f * pad);
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + width, at.y + height};
    ImGui::BeginDisabled(!key.enabled);
    KeyState out;
    out.pressed = ImGui::InvisibleButton(id, {width, height});
    out.held = key.enabled && ImGui::IsItemActive();
    const bool hovered = key.enabled && ImGui::IsItemHovered();
    ImGui::EndDisabled();
    const bool down = out.held || key.down;
    auto* list = ImGui::GetWindowDrawList();
    ImU32 body = key.cap == Cap::blue ? IM_COL32(36, 104, 196, 255) : key.cap == Cap::red ? IM_COL32(190, 44, 40, 255) : plate;
    ImU32 ink = line ? plate_ink : IM_COL32_WHITE;
    if (!key.enabled) {
        body = diagram::mix(body, housing, line ? 0.55f : 0.7f);
        ink = diagram::mix(ink, body, line ? 0.35f : 0.45f);
    } else if (down && !line) {
        body = diagram::mix(body, IM_COL32_WHITE, 0.28f);
    } else if (hovered) {
        body = diagram::mix(body, IM_COL32_WHITE, line ? 0.5f : 0.12f);
    }
    list->AddRectFilled(at, end, body, 5.0f);
    if (line) {
        // The cap, pressed in while the key is down, and its lamp.
        const float inset = down ? 7.0f : 5.0f;
        list->AddRectFilled({at.x + inset, at.y + inset}, {at.x + cap_width - inset + 3.0f, end.y - inset}, IM_COL32(94, 98, 104, key.enabled ? 255 : 120), 4.0f);
        lamp_at(list, {at.x + (cap_width + 3.0f) / 2.0f, (at.y + end.y) / 2.0f}, 6.0f, key.lamp, time);
    }
    list->AddRect(at, end, down ? IM_COL32(255, 255, 255, 220) : IM_COL32(12, 14, 16, 255), 5.0f, 0, down ? 2.0f : 1.0f);
    const float x = at.x + cap_width + pad;
    const float y = at.y + (height - text_height) / 2.0f;
    if (line) {
        write(list, fonts.bold, {x, y}, ink, key.label, room);
        write(list, fonts.ui, {x, y + label.y + 2.0f}, diagram::mix(ink, body, 0.25f), key.sub, room);
    } else {
        write_centred(list, fonts.bold, {x, y}, room, ink, key.label);
        write_centred(list, fonts.ui, {x, y + label.y + 2.0f}, room, diagram::mix(ink, body, 0.15f), key.sub);
    }
    return out;
}

void microphone_plate(const Fonts& fonts, const std::string& to, const float level, float width) {
    constexpr float pad = 10.0f;
    if (width <= 0.0f) width = ImGui::GetContentRegionAvail().x;
    const float room = width - 2.0f * pad;
    const std::string title = tr("The microphone is on");
    const ImVec2 head = measure(fonts.heading, title, room), sub = measure(fonts.ui, to, room);
    const float height = head.y + sub.y + 10.0f + 3.0f * 6.0f + pad;
    const ImVec2 at = ImGui::GetCursorScreenPos(), end{at.x + width, at.y + height};
    auto* list = ImGui::GetWindowDrawList();
    list->AddRectFilled(at, end, IM_COL32(200, 28, 28, 255), 6.0f);
    list->AddRect(at, end, IM_COL32_WHITE, 6.0f, 0, 2.0f);
    float y = at.y + 8.0f;
    write_centred(list, fonts.heading, {at.x + pad, y}, room, IM_COL32_WHITE, title);
    y += head.y + 3.0f;
    write_centred(list, fonts.ui, {at.x + pad, y}, room, IM_COL32_WHITE, to);
    y += sub.y + 5.0f;
    list->AddRectFilled({at.x + pad, y}, {end.x - pad, y + 7.0f}, IM_COL32(90, 10, 10, 255), 3.0f);
    list->AddRectFilled({at.x + pad, y}, {at.x + pad + room * std::clamp(level, 0.0f, 1.0f), y + 7.0f}, IM_COL32_WHITE, 3.0f);
    ImGui::Dummy({width, height});
}

// --- The talk buttons' keys

namespace {

bool taken_by_consoles(const ImGuiKey key) {
    if (key >= ImGuiKey_F1 && key <= ImGuiKey_F12) return true;
    switch (key) {
    case ImGuiKey_Escape: case ImGuiKey_Enter: case ImGuiKey_KeypadEnter: case ImGuiKey_Tab: case ImGuiKey_Space: case ImGuiKey_Backspace:
    case ImGuiKey_Delete: case ImGuiKey_LeftArrow: case ImGuiKey_RightArrow: case ImGuiKey_UpArrow: case ImGuiKey_DownArrow: return true;
    default: return false;
    }
}

// A key of the keyboard or a side button of the mouse.
bool can_be_chosen(const ImGuiKey key) {
    if (key == ImGuiKey_MouseX1 || key == ImGuiKey_MouseX2) return true;
    return key >= ImGuiKey_NamedKey_BEGIN && key < ImGuiKey_GamepadStart;
}

ImGuiKey key_named(const std::string& name) {
    if (name.empty()) return ImGuiKey_None;
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k)
        if (const auto key = static_cast<ImGuiKey>(k); can_be_chosen(key) && !taken_by_consoles(key) && name == ImGui::GetKeyName(key)) return key;
    return ImGuiKey_None;
}

} // namespace

std::string* TalkBoard::key_of(const Button button) const {
    if (!settings) return nullptr;
    switch (button) {
    case Button::selector: return &settings->key_selector;
    case Button::train: return &settings->key_train;
    case Button::station: return &settings->key_station;
    case Button::none: break;
    }
    return nullptr;
}

bool TalkBoard::key_down(const Button button) const {
    const auto* name = key_of(button);
    if (!name || name->empty() || assigning != Button::none || ImGui::GetIO().WantTextInput) return false;
    const auto key = key_named(*name);
    return key != ImGuiKey_None && ImGui::IsKeyDown(key);
}

bool TalkBoard::choose_key() {
    if (assigning == Button::none) return false;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        assigning = Button::none;
        refused.clear();
        return true;
    }
    for (int k = ImGuiKey_NamedKey_BEGIN; k < ImGuiKey_NamedKey_END; ++k) {
        const auto key = static_cast<ImGuiKey>(k);
        if (!can_be_chosen(key) || !ImGui::IsKeyPressed(key, false)) continue;
        if (taken_by_consoles(key)) {
            refused = trf("%s is a key of the console", ImGui::GetKeyName(key));
            return true;
        }
        // One key, one button: the other one loses it.
        for (const auto other : {Button::selector, Button::train, Button::station})
            if (auto* name = key_of(other); name && *name == ImGui::GetKeyName(key)) name->clear();
        if (auto* name = key_of(assigning)) *name = ImGui::GetKeyName(key);
        settings_changed = true;
        assigning = Button::none;
        refused.clear();
        return true;
    }
    return true;
}

void talk_key_row(TalkBoard& board, const TalkBoard::Button button) {
    auto* name = board.key_of(button);
    if (!name) return;
    ImGui::PushID(static_cast<int>(button));
    if (board.assigning == button) {
        ui::wrapped_text(tr("Press a key or a side button of the mouse; Esc: cancel"));
        if (!board.refused.empty()) ui::wrapped_text(board.refused.c_str());
    } else {
        ImGui::AlignTextToFramePadding();
        ui::wrapped_text(name->empty() ? tr("Key: none") : trf("Key: %s", name->c_str()).c_str());
        ui::same_line_for(tr("Choose a key"));
        if (ImGui::Button(tr("Choose a key"))) {
            board.assigning = button;
            board.refused.clear();
        }
        if (!name->empty()) {
            ui::same_line_for(tr("Take the key off"));
            if (ImGui::Button(tr("Take the key off"))) {
                name->clear();
                board.settings_changed = true;
            }
        }
    }
    ImGui::PopID();
}

bool open_microphone_sign(const Fonts& fonts, const std::string& to) {
    // A red frame round everything and a strip in the menu's row, where nothing is pressed: the consoles' commands
    // stay in reach, a talk is mostly about them.
    const auto* viewport = ImGui::GetMainViewport();
    constexpr ImU32 red = IM_COL32(214, 30, 30, 255);
    ImGui::GetForegroundDrawList()->AddRect(viewport->Pos, {viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y}, red, 0.0f, 0, 6.0f);
    const std::string text = std::string(tr("The microphone is on")) + ": " + to;
    const char* end_label = tr("End the call");
    const auto& style = ImGui::GetStyle();
    const float pad = 10.0f, button = ImGui::CalcTextSize(end_label).x + 2.0f * style.FramePadding.x;
    const float wanted = measure(fonts.bold, text, 0.0f).x + button + 3.0f * pad;
    const float width = std::min(wanted, viewport->Size.x - 12.0f);
    ImGui::SetNextWindowPos({viewport->Pos.x + viewport->Size.x / 2.0f, viewport->Pos.y}, ImGuiCond_Always, {0.5f, 0.0f});
    ImGui::SetNextWindowSize({width, 0.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {pad, 2.0f});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, {32.0f, 16.0f});
    ImGui::PushStyleColor(ImGuiCol_WindowBg, red);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32_WHITE);
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(96, 8, 8, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(130, 16, 16, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(60, 4, 4, 255));
    ImGui::Begin("##microphone_sign", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                     ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    ImGui::PushFont(fonts.bold);
    ImGui::AlignTextToFramePadding();
    ImGui::PushTextWrapPos(width - button - 2.0f * pad);
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopTextWrapPos();
    ImGui::SameLine(width - button - pad);
    const bool pressed = ImGui::Button(end_label);
    ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(3);
    return pressed;
}

} // namespace openrts::dispatch
