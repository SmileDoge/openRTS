// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// What both looks of the hump's console show of its work as it goes (hump_desk.hpp): the speeds over a position, who
// works each retarder, the switches thrown by hand and lost, «ГАБ», the cars that go back.

#include <openrts/dispatch/hump_desk.hpp>

#include "hump_look.hpp"

#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <limits>

#include <imgui.h>
#include <imgui_internal.h>

namespace openrts::dispatch {

namespace sg = signalling;
using sg::ix;
using ui::tr;
using ui::trf;
using hump_look::lit_button;

namespace {

using What = sg::HumpAsk::What;

constexpr ImU32 glass = IM_COL32(12, 13, 16, 235); // under a text on either look

ImFont* bold_of(const Fonts& fonts) { return fonts.diagram.sans_bold ? fonts.diagram.sans_bold : ImGui::GetFont(); }

// 17.9 km/h from 179.
std::string one_decimal(const std::int32_t tenths) {
    std::array<char, 24> text{};
    std::snprintf(text.data(), text.size(), "%d%c%d", tenths / 10, ui::ui_language() == ui::UiLanguage::russian ? ',' : '.', tenths % 10);
    return text.data();
}

// A red text on a plate with its middle there, inside `rect`; over a train's tag if that is in its place.
void plate(ImDrawList* list, ImFont* font, const float size, ImVec2 centre, const diagram::Geometry& g, const ImRect& rect, const char* text) {
    const ImVec2 s = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    const ImVec2 half{s.x / 2 + 5.0f, s.y / 2 + 2.0f};
    centre.x = std::max(rect.Min.x + half.x, std::min(centre.x, rect.Max.x - half.x));
    for (const auto& [name, tag] : g.train_boxes)
        if (ImRect{{centre.x - half.x, centre.y - half.y}, {centre.x + half.x, centre.y + half.y}}.Overlaps(tag)) centre.y = tag.Min.y - 2.0f - half.y;
    centre.y = std::max(rect.Min.y + half.y, std::min(centre.y, rect.Max.y - half.y));
    const ImRect box{{std::floor(centre.x - half.x), std::floor(centre.y - half.y)}, {std::ceil(centre.x + half.x), std::ceil(centre.y + half.y)}};
    list->AddRectFilled(box.Min, box.Max, glass, 3.0f);
    list->AddText(font, size, {std::floor(centre.x - s.x / 2), std::floor(centre.y - s.y / 2)}, diagram::colour("error"), text);
}

} // namespace

bool HumpDesk::manual(const std::size_t brake) const { return brake < seen().brakes.size() && (seen().brakes[brake] & sg::HumpView::manual) != 0; }
bool HumpDesk::off(const std::size_t brake) const { return brake < seen().brakes.size() && (seen().brakes[brake] & sg::HumpView::off) != 0; }

// «31»: by the track it is before, if it is the only one there; else as its position is called.
std::string HumpDesk::retarder_name(const std::size_t brake) const {
    const auto& b = hump_.brakes[brake];
    return b.tracks.size() == 1 && !b.rest ? hump_.tracks[b.tracks.front()].number : brake_name(brake);
}

// A released retarder: white while the automation works it, green while somebody does; none: nothing is known of it, or
// it is one of the far ones.
std::optional<ImU32> HumpDesk::worked_by(const std::size_t brake) const {
    if (!view || brake >= seen().brakes.size() || hump_.brakes[brake].rest) return std::nullopt;
    const bool hand = !seen().automatic || manual(brake) || lowered(brake) || latched(brake);
    return diagram::colour(hand ? "ok" : "lamp_white");
}

// Over each position a cut is on: what it is to leave it with and how fast it is, «17,9 16,0»; on red where it has left
// too fast. `foot`: of the line over a retarder. Returns where they are, for the cuts' own tags to keep off them.
std::vector<ImRect> HumpDesk::speed_lines(ImDrawList* list, const diagram::Geometry& g, const ImRect& rect, const float size, const std::function<ImVec2(std::size_t)>& foot) const {
    std::vector<ImRect> lines;
    if (!fonts_) return lines;
    ImFont* const font = bold_of(*fonts_);
    const auto width = [&](const std::string& text) { return text.empty() ? 0.0f : font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str()).x; };
    std::map<std::size_t, int> row;
    for (const auto& s : seen().speeds) {
        if (s.brake >= hump_.brakes.size()) continue;
        const std::string aim = s.aim > 0 ? one_decimal(s.aim) : std::string(), now = one_decimal(s.now);
        const float gap = aim.empty() ? 0.0f : size * 0.5f, all = width(aim) + gap + width(now), high = std::ceil(size * 1.15f);
        ImVec2 p = foot(s.brake);
        p.y -= static_cast<float>(row[s.brake]++) * (high + 2.0f);
        float x = std::floor(std::clamp(p.x - all / 2, rect.Min.x + 5.0f, std::max(rect.Min.x + 5.0f, rect.Max.x - all - 5.0f)));
        ImRect box{{x - 5.0f, std::floor(p.y - high)}, {x + all + 5.0f, std::floor(p.y)}};
        // A signal beside the retarder keeps its lamps in sight: a little aside of it, else above it.
        for (const auto& [name, signal] : g.signal_boxes) {
            if (!box.Overlaps(signal)) continue;
            const float left = signal.Min.x - 1.0f - box.Max.x, right = signal.Max.x + 1.0f - box.Min.x, aside = -left < right ? left : right;
            if (std::abs(aside) < box.GetWidth() * 0.4f && box.Min.x + aside >= rect.Min.x && box.Max.x + aside <= rect.Max.x) {
                box.TranslateX(std::floor(aside));
                x += std::floor(aside);
            } else if (signal.Min.y - 1.0f - high > rect.Min.y) {
                box.TranslateY(signal.Min.y - 1.0f - box.Max.y);
            }
        }
        const float y = std::floor(box.GetCenter().y - font->CalcTextSizeA(size, FLT_MAX, 0.0f, now.c_str()).y / 2), from = x + width(aim) + gap;
        list->AddRectFilled(box.Min, box.Max, glass, 3.0f);
        if (s.fast) list->AddRectFilled({from - 4.0f, box.Min.y}, box.Max, IM_COL32(214, 30, 22, 255), 3.0f);
        if (!aim.empty()) list->AddText(font, size, {x, y}, diagram::colour("by_program"), aim.c_str());
        list->AddText(font, size, {from, y}, IM_COL32_WHITE, now.c_str());
        lines.push_back(box);
    }
    return lines;
}

void HumpDesk::keep_off(ImRect& tag, const std::vector<ImRect>& lines) {
    for (std::size_t tries = 0; tries <= lines.size(); ++tries)
        for (const auto& l : lines)
            if (tag.Overlaps(l)) tag.TranslateY(l.Min.y - 2.0f - tag.Max.y);
}

// Over a retarder, its button or its lever: one the ДСПГ is to work by hand is framed red, one switched off crossed out.
void HumpDesk::retarder_marks(ImDrawList* list, const std::size_t brake, const ImRect& box) const {
    if (manual(brake)) list->AddRect({box.Min.x - 1.0f, box.Min.y - 1.0f}, {box.Max.x + 1.0f, box.Max.y + 1.0f}, diagram::colour("error"), 2.0f, 0, 3.0f);
    if (!off(brake)) return;
    const ImU32 lilac = hump_look::on_plates() || by_blocks_ ? IM_COL32(150, 60, 200, 255) : IM_COL32(200, 130, 255, 255);
    list->AddLine(box.Min, box.Max, lilac, 3.0f);
    list->AddLine({box.Min.x, box.Max.y}, {box.Max.x, box.Min.y}, lilac, 3.0f);
}

// At the switches: a red ring on one whose position nobody knows (the block look's cell has its own); «ГАБ» within the fork behind which
// cars stand foul of its other way.
void HumpDesk::switch_marks(ImDrawList* list, const diagram::Geometry& g, const ImRect& rect, const float size) const {
    if (!fonts_ || !view) return;
    const auto& in = client_.infra();
    const auto& st = client_.state();
    ImFont* const font = bold_of(*fonts_);
    for (const auto id : by_blocks_ ? std::vector<sg::SwitchId>{} : hump_.tree) {
        const auto& s = st.switches[ix(id)];
        const auto* glyph = drawn().layout.find_switch(in.at(id).number);
        if (!glyph || (s.position != sg::Position::lost && !s.run_through)) continue;
        const ImVec2 at = g.to_screen(glyph->at);
        const float r = std::clamp(g.unit_y * 0.36f, 8.0f, 20.0f);
        list->AddCircle(at, r + 1.5f, glass, 28, 5.0f);
        list->AddCircle(at, r, diagram::colour("error"), 28, 3.0f);
    }
    for (const auto& f : seen().fouls) {
        const auto* glyph = drawn().layout.find_switch(in.at(f.sw).number);
        if (!glyph) continue;
        const ImVec2 at = g.to_screen(glyph->at), plus = g.to_screen(glyph->plus), minus = g.to_screen(glyph->minus);
        const auto along = [&](const ImVec2 to) {
            const float whole = std::max(1.0f, std::hypot(to.x - at.x, to.y - at.y));
            return ImVec2{(to.x - at.x) / whole, (to.y - at.y) / whole};
        };
        const ImVec2 a = along(plus), b = along(minus);
        const float reach = std::max(size * 1.9f, g.unit * 0.8f);
        plate(list, font, size + 2.0f, {at.x + (a.x + b.x) / 2 * reach, at.y + (a.y + b.y) / 2 * reach}, g, rect, tr("FOUL (cars past a switch)"));
    }
}

// Large, where they cover the least of the tracks: the tracks cars go back from. Smaller: which cut the cars standing foul
// of a switch would touch.
void HumpDesk::back_plates(const diagram::Geometry& g, const ImRect& rect, const ImRect& warning) const {
    if (!fonts_ || !view || (seen().back.empty() && std::none_of(seen().fouls.begin(), seen().fouls.end(), [](const auto& f) { return f.cut != 0; }))) return;
    ImFont* const font = bold_of(*fonts_);
    auto* list = ImGui::GetWindowDrawList();
    // What they keep off: the tracks, the switches and the signals with their names (a train's tag moves, they do not).
    std::vector<ImVec2> busy;
    for (const auto& piece : drawn().layout.pieces) {
        const ImVec2 a = g.to_screen(piece.a), b = g.to_screen(piece.b);
        const int parts = std::clamp(static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) / 12.0f), 1, 400);
        for (int i = 0; i <= parts; ++i) busy.push_back(ImLerp(a, b, static_cast<float>(i) / static_cast<float>(parts)));
    }
    std::vector<ImRect> taken = g.names;
    if (warning.GetWidth() > 0.0f) taken.push_back(warning);
    for (const auto* boxes : {&g.switch_boxes, &g.signal_boxes})
        for (const auto& [name, box] : *boxes) taken.push_back(box);
    const auto covers = [&](const ImRect& box, const std::size_t most) {
        std::size_t n = 0;
        for (const auto& t : taken)
            if (box.Overlaps(t) && (n += 20) >= most) return most;
        for (const auto& p : busy)
            if (box.Contains(p) && ++n >= most) return most;
        return n;
    };
    const auto put = [&](const std::string& text, const float large, const bool flashes) {
        const ImVec2 pad{18.0f, 7.0f};
        const float room = rect.GetWidth() - 2 * pad.x - 20.0f;
        if (room < 120.0f) return;
        const float whole = font->CalcTextSizeA(large, FLT_MAX, 0.0f, text.c_str()).x;
        std::size_t least = std::numeric_limits<std::size_t>::max();
        ImRect best;
        float best_wrap = room;
        // In one line first, then in two.
        for (const float wrap : {std::min(room, whole + 1.0f), std::min(room, whole * 0.62f)}) {
            const ImVec2 s = font->CalcTextSizeA(large, FLT_MAX, wrap, text.c_str()), size{std::ceil(s.x + 2 * pad.x), std::ceil(s.y + 2 * pad.y)};
            const float across = std::max(0.0f, rect.GetWidth() - 20.0f - size.x), down = std::max(0.0f, rect.GetHeight() - 20.0f - size.y);
            for (float y = 0.0f; y <= down && least > 0; y += 10.0f)
                for (int k = 0; k <= 24 && least > 0; ++k) {
                    const ImVec2 at{std::floor(rect.Min.x + 10.0f + across * static_cast<float>(k) / 24.0f), std::floor(rect.Min.y + 10.0f + y)};
                    const ImRect box{at, {at.x + size.x, at.y + size.y}};
                    ImRect with = box;
                    with.Expand({6.0f, 18.0f}); // a retarder and its word are about its track
                    if (const auto n = covers(with, least); n < least) {
                        least = n;
                        best = box;
                        best_wrap = wrap;
                    }
                }
        }
        const ImU32 red = IM_COL32(255, 52, 40, 255), frame = !flashes || std::fmod(time_, 0.8) < 0.5 ? red : IM_COL32(120, 24, 18, 255);
        list->AddRectFilled(best.Min, best.Max, glass, 5.0f);
        list->AddRect(best.Min, best.Max, frame, 5.0f, 0, 3.0f);
        list->AddText(font, large, {best.Min.x + pad.x, best.Min.y + pad.y}, red, text.c_str(), nullptr, best_wrap);
        taken.push_back(best);
    };
    for (const auto t : seen().back)
        if (t < hump_.tracks.size()) put(trf("Attention! Moving back from track %s", hump_.tracks[t].number.c_str()), 34.0f, true);
    for (const auto& f : seen().fouls)
        if (f.cut != 0) put(trf("Cars stand foul of switch %s: cut %u to track %s will touch them", client_.infra().at(f.sw).number.c_str(), static_cast<unsigned>(f.cut), f.track.c_str()), 20.0f, false);
}

// «Управлять вручную», «Выключен» of one retarder: the one chosen or last worked; and what there is to do by hand.
void HumpDesk::retarder_card() {
    const auto last = std::min(hump_.brakes.size(), seen().brakes.size());
    std::size_t first = last;
    std::string hand, out;
    for (std::size_t b = last; b-- > 0;) {
        if (hump_.brakes[b].rest) continue;
        first = b;
        if (manual(b)) hand = retarder_name(b) + (hand.empty() ? "" : ", ") + hand;
        if (off(b)) out = retarder_name(b) + (out.empty() ? "" : ", ") + out;
    }
    if (first == last) return;
    if (card_ >= last || hump_.brakes[card_].rest) card_ = first;
    const auto warn = [](const std::string& text) {
        ImGui::PushStyleColor(ImGuiCol_Text, hump_look::tone_ink(Tone::error));
        ui::wrapped_text(text.c_str());
        ImGui::PopStyleColor();
    };
    if (!hand.empty() && seen().automatic) warn(trf("Work retarder %s by hand", hand.c_str()));
    if (!out.empty()) ui::wrapped_text(trf("Retarder %s is switched off", out.c_str()).c_str());
    ImGui::BeginDisabled(!live());
    const float gap = ImGui::GetStyle().ItemSpacing.x, width = ImGui::GetContentRegionAvail().x - 2 * gap;
    const float choice = std::floor(width * 0.37f), hands = std::floor(width * 0.38f), outs = std::floor(width * 0.25f);
    ImGui::SetNextItemWidth(choice);
    auto chosen = trf("Retarder %s (its card)", retarder_name(card_).c_str());
    if (ImGui::CalcTextSize(chosen.c_str()).x > choice - ImGui::GetFrameHeight() - 2 * ImGui::GetStyle().FramePadding.x) chosen = retarder_name(card_);
    if (ImGui::BeginCombo("##retarder", chosen.c_str())) {
        for (std::size_t b = 0; b < last; ++b) {
            if (hump_.brakes[b].rest) continue;
            ImGui::PushID(static_cast<int>(b));
            if (ImGui::Selectable(retarder_name(b).c_str(), b == card_)) card_ = b;
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (lit_button(tr("Work by hand (a retarder)"), manual(card_), diagram::colour("error"), {hands, 0.0f})) send(What::manual, {}, !manual(card_), static_cast<std::int32_t>(card_));
    ImGui::SameLine();
    if (lit_button(tr("Switched off (a retarder)"), off(card_), diagram::colour("callout"), {outs, 0.0f})) send(What::off, {}, !off(card_), static_cast<std::int32_t>(card_));
    ImGui::EndDisabled();
}

// The switches thrown by hand that wait for their cut, and the key that gives them back.
void HumpDesk::hand_switches() {
    const auto& v = seen();
    if (v.by_hand.empty()) return;
    std::string numbers;
    for (const auto sw : v.by_hand) numbers += (numbers.empty() ? "" : ", ") + client_.infra().at(sw).number;
    ImGui::BeginDisabled(!live());
    if (lit_button(tr("Give back (the switches)"), false, 0, {0.0f, 0.0f})) send(What::give_back);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ui::wrapped_text(trf("By hand till a cut has passed: %s", numbers.c_str()).c_str());
}

} // namespace openrts::dispatch
