// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// What the consoles' forms are laid out of: controls in rows as wide as the
// window, and a station typed or chosen.

#include <openrts/signalling/infrastructure.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <string>

#include <imgui.h>

namespace openrts::dispatch {

// The next of a row of controls: beside the last one where it fits, else under it.
inline void beside(const float width) {
    const float right = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width;
    if (right <= ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - ImGui::GetStyle().WindowPadding.x) ImGui::SameLine();
}

inline float button_width(const char* text) { return ImGui::CalcTextSize(text, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f; }

// A label, paler than what it names, and the whole beside the last one where it fits.
inline void named(const char* label, const float width, const bool first = false) {
    if (!first) beside(ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemSpacing.x + width);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", label);
    ImGui::SameLine();
}

template <std::size_t N> void put(std::array<char, N>& to, const std::string& text) {
    const auto n = std::min(text.size(), N - 1);
    std::copy_n(text.begin(), n, to.begin());
    to[n] = '\0';
}

// Words of the dispatcher's own, or the name of a station of the line from the list beside, its code before it
// (`codes`, by the names); a code typed is that station's name. True: changed.
template <std::size_t N>
bool station_input(const char* id, std::array<char, N>& text, const float width, const signalling::Infrastructure& in, const std::map<std::string, std::string>& codes, bool& entered) {
    ImGui::PushID(id);
    // A long name is seen whole.
    ImGui::SetNextItemWidth(std::clamp(ImGui::CalcTextSize(text.data()).x + ImGui::GetStyle().FramePadding.x * 2.0f + 2.0f, width, width * 2.0f));
    const std::string was = text.data();
    if (ImGui::InputText("##text", text.data(), text.size(), ImGuiInputTextFlags_EnterReturnsTrue)) entered = true;
    if (!ImGui::IsItemActive())
        for (const auto& [name, code] : codes)
            if (code == text.data()) {
                put(text, name);
                break;
            }
    ImGui::SameLine(0.0f, 0.0f);
    if (ImGui::BeginCombo("##stations", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_HeightLarge)) {
        for (std::size_t i = 0; i < in.stations.size(); ++i) {
            const auto& name = in.stations[i].name;
            const auto code = codes.find(name);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::Selectable((code == codes.end() ? name : code->second + "  " + name).c_str(), name == text.data())) put(text, name);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return was != text.data();
}

} // namespace openrts::dispatch
