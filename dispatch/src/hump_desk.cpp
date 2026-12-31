// The workplace of a hump yard's duty officer (hump_desk.hpp): what lies over the diagram, the «Роспуск» window, the
// keys. The sorting list is in sorting_list.cpp.

#include <openrts/dispatch/hump_desk.hpp>

#include <openrts/ui/layout.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <numbers>

#include <imgui.h>
#include <imgui_internal.h>

namespace openrts::dispatch {

namespace sg = signalling;
using sg::ix;
using ui::tr;
using ui::trf;

namespace {

using What = sg::HumpAsk::What;

constexpr double beat_every = 0.3; // seconds: a retarder held is said to be so again (HumpControl lets it go after a second)
constexpr std::array<ImGuiKey, 4> brake_keys{ImGuiKey_F9, ImGuiKey_F10, ImGuiKey_F11, ImGuiKey_F12};

ImU32 window_colour() { return ImGui::GetColorU32(ImGuiCol_WindowBg); }

// A text of that size round a point; its box.
ImRect text_at(ImDrawList* list, ImFont* font, const float size, const ImVec2 centre, const ImU32 colour, const std::string& text) {
    const ImVec2 s = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
    const ImVec2 p{std::floor(centre.x - s.x / 2), std::floor(centre.y - s.y / 2)};
    list->AddText(font, size, p, colour, text.c_str());
    return {p, {p.x + s.x, p.y + s.y}};
}

// A button that is lit in its colour while it stands pressed.
bool lit_button(const char* label, const bool lit, const ImU32 colour, const ImVec2 size) {
    const ImU32 ground = window_colour();
    if (lit) {
        ImGui::PushStyleColor(ImGuiCol_Button, diagram::mix(colour, ground, 0.35f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, diagram::mix(colour, ground, 0.25f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, diagram::mix(colour, ground, 0.15f));
    }
    const bool pressed = ImGui::Button(label, size);
    if (lit) ImGui::PopStyleColor(3);
    return pressed;
}

ImU32 aspect_colour(const sg::Aspect a) {
    switch (sg::hump_light(a)) {
    case sg::Hump::slow: return diagram::colour("lamp_yellow");
    case sg::Hump::normal: return diagram::colour("lamp_yellow");
    case sg::Hump::fast: return diagram::colour("lamp_green");
    case sg::Hump::back: return diagram::colour("lamp_white");
    default: return diagram::colour("lamp_red");
    }
}

const char* button_text(const sg::Aspect a) {
    switch (sg::hump_light(a)) {
    case sg::Hump::slow: return tr("Slow (a hump signal's button)");
    case sg::Hump::normal: return tr("Normal (a hump signal's button)");
    case sg::Hump::fast: return tr("Fast (a hump signal's button)");
    case sg::Hump::back: return tr("Back (a hump signal's button)");
    default: return tr("Stop (a hump signal's button)");
    }
}

// The part of a line from share `from` of its length to share `to`.
std::vector<diagram::Point> piece_of(const std::vector<diagram::Point>& line, const double from, const double to) {
    double whole = 0.0;
    for (std::size_t i = 1; i < line.size(); ++i) whole += std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y);
    const double a = std::clamp(from, 0.0, 1.0) * whole, b = std::clamp(to, 0.0, 1.0) * whole;
    std::vector<diagram::Point> out;
    double done = 0.0;
    for (std::size_t i = 1; i < line.size() && b > a; ++i) {
        const double step = std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y);
        const auto at = [&](const double along) {
            const double share = step > 0.0 ? (along - done) / step : 0.0;
            return diagram::Point{line[i - 1].x + (line[i].x - line[i - 1].x) * share, line[i - 1].y + (line[i].y - line[i - 1].y) * share};
        };
        if (a < done + step && b > done) {
            if (out.empty()) out.push_back(at(std::max(a, done)));
            out.push_back(at(std::min(b, done + step)));
        }
        done += step;
    }
    return out;
}

std::string decimal(const std::int32_t hundredths) {
    std::array<char, 24> text{};
    const auto tenths = (hundredths + 5) / 10;
    std::snprintf(text.data(), text.size(), "%d%c%d", tenths / 10, ui::ui_language() == ui::UiLanguage::russian ? ',' : '.', tenths % 10);
    return text.data();
}

// A round gauge: its scale from 0 to 1 over three quarters of the circle, the part to `red` marked.
void gauge(ImDrawList* list, const ImVec2 centre, const float radius, const float value, const float red, const int marks) {
    constexpr float pi = std::numbers::pi_v<float>;
    const float from = pi * 0.75f, sweep = pi * 1.5f;
    const auto on = [&](const float share, const float r) { return ImVec2{centre.x + std::cos(from + sweep * share) * r, centre.y + std::sin(from + sweep * share) * r}; };
    const ImU32 ground = window_colour(), ink = ImGui::GetColorU32(ImGuiCol_Text);
    list->AddCircleFilled(centre, radius, diagram::mix(ink, ground, 0.93f), 48);
    list->PathArcTo(centre, radius - 3.0f, from, from + sweep, 48);
    list->PathStroke(diagram::mix(ink, ground, 0.55f), 0, 2.0f);
    if (red > 0.0f) {
        list->PathArcTo(centre, radius - 3.0f, from, from + sweep * red, 32);
        list->PathStroke(diagram::colour("error"), 0, 4.0f);
    }
    for (int i = 0; i <= marks; ++i) {
        const float share = static_cast<float>(i) / static_cast<float>(marks);
        list->AddLine(on(share, radius - 4.0f), on(share, radius - (i % 5 == 0 ? 12.0f : 8.0f)), diagram::mix(ink, ground, 0.3f), 1.5f);
    }
    const float at = std::clamp(value, 0.0f, 1.0f);
    list->AddLine(on(at, -radius * 0.18f), on(at, radius - 9.0f), diagram::colour("other"), 2.5f);
    list->AddCircleFilled(centre, 4.0f, diagram::colour("other"), 16);
}

} // namespace

HumpDesk::HumpDesk(Client& client, const sg::Hump& hump, const diagram::Layout& station)
    : desk(client, hump.station, hump_diagram(client.infra(), hump, station).layout), client_(client), hump_(hump), diagram_(hump_diagram(client.infra(), hump, station)) {
    desk.for_hump(hump_);
    desk.shapes = &diagram_.shapes;
    desk.console.over = [this](const diagram::Geometry& g, const ImRect& rect, const bool hovered) { return over(g, rect, hovered); };
    held_.assign(hump.brakes.size(), false);
    wanted_ = scripted_ = held_;
    beat_.assign(hump.brakes.size(), -1.0e9);
}

const sg::HumpView& HumpDesk::seen() const {
    static const sg::HumpView nothing;
    return view ? *view : nothing;
}

bool HumpDesk::live() const { return client_.link && ask && view && desk.commands(); }

bool HumpDesk::raised(const std::size_t brake) const { return brake < seen().brakes.size() && (seen().brakes[brake] & 1) != 0; }
bool HumpDesk::latched(const std::size_t brake) const { return brake < seen().brakes.size() && (seen().brakes[brake] & 2) != 0; }

// «II 28–33»: the position and the tracks past it; one before them all: the position alone.
std::string HumpDesk::brake_name(const std::size_t brake) const {
    constexpr std::array<const char*, 5> roman{"I", "II", "III", "IV", "V"};
    const auto& b = hump_.brakes[brake];
    std::string name = b.position >= 1 && b.position <= roman.size() ? roman[b.position - 1u] : std::to_string(b.position);
    if (b.tracks.empty() || b.tracks.size() == hump_.tracks.size()) return name;
    name += " " + hump_.tracks[b.tracks.front()].number;
    if (b.tracks.size() > 1) name += "–" + hump_.tracks[b.tracks.back()].number;
    return name;
}

int HumpDesk::throwing() const {
    const auto& st = client_.state();
    return static_cast<int>(std::count_if(hump_.tree.begin(), hump_.tree.end(), [&](const sg::SwitchId s) { return st.switches[ix(s)].position == sg::Position::moving; }));
}

void HumpDesk::send(const What what, std::string track, const bool on, const std::int32_t brake) {
    if (!live()) return;
    sg::HumpAsk a;
    a.what = what;
    a.track = std::move(track);
    a.on = on;
    a.brake = brake;
    ask(a);
}

// --- «Маршрут»

void HumpDesk::type(const char digit) {
    typed_ += digit;
    wrong_.clear();
    bool begins = false, longer = false, whole = false;
    for (const auto& t : hump_.tracks) {
        if (!t.number.starts_with(typed_)) continue;
        begins = true;
        if (t.number.size() == typed_.size()) whole = true;
        else longer = true;
    }
    if (!begins) {
        wrong_ = trf("There is no track %s on this hump", typed_.c_str());
        wrong_until_ = time_ + 4.0;
        typed_.clear();
    } else if (whole && !longer && !replacing_) {
        enter();
    }
}

void HumpDesk::enter() {
    if (typed_.empty() || replacing_) return;
    send(What::add, std::exchange(typed_, {}));
    joined_until_ = time_ + 1.5;
}

void HumpDesk::replace(const bool down) {
    if (down == replacing_) return;
    replacing_ = down;
    if (down) {
        typed_.clear();
        send(What::replace_down);
    } else {
        send(What::replace_up, std::exchange(typed_, {}));
    }
}

void HumpDesk::latch(const std::size_t brake) { send(What::latch, {}, !latched(brake), static_cast<std::int32_t>(brake)); }

void HumpDesk::light(const sg::Hump::Approach& approach, const sg::Aspect aspect) { desk.give(sg::LightHump{approach.signal, aspect}, true); }

// The retarders held by the mouse, a key or a script: said to the server while they are, and once when they are let go.
void HumpDesk::hold_brakes() {
    for (std::size_t b = 0; b < held_.size(); ++b) {
        const bool now = wanted_[b] || scripted_[b];
        if (now && (!held_[b] || time_ - beat_[b] >= beat_every)) {
            send(What::brake, {}, true, static_cast<std::int32_t>(b));
            beat_[b] = time_;
        } else if (!now && held_[b]) {
            send(What::brake, {}, false, static_cast<std::int32_t>(b));
        }
        held_[b] = now;
    }
}

void HumpDesk::perform(const std::string& action) {
    std::vector<std::string> part{std::string()};
    for (const char c : action) {
        if (c == ':') part.emplace_back();
        else part.back() += c;
    }
    const auto& verb = part.front();
    const auto word = [&](const std::size_t i) { return i < part.size() ? part[i] : std::string(); };
    const auto number = [&](const std::size_t i) { return static_cast<std::size_t>(std::max(0, std::atoi(word(i).c_str()))); };
    const auto approach = [&]() -> const sg::Hump::Approach* {
        for (const auto& a : hump_.approaches)
            if (a.track == word(1) || client_.infra().at(a.signal).name == word(1)) return &a;
        return nullptr;
    };
    if (verb == "hump.key") {
        for (const char c : word(1)) type(c);
    } else if (verb == "hump.enter") {
        enter();
    } else if (verb == "hump.erase") {
        typed_.clear();
    } else if (verb == "hump.replace") {
        replace_script_ = word(1) == "1";
    } else if (verb == "hump.mode") {
        send(What::mode, {}, word(1) == "1");
    } else if (verb == "hump.clear") {
        send(What::clear);
    } else if (verb == "hump.uncouple") {
        send(What::uncouple, {}, word(1) == "1");
    } else if (verb == "hump.light") {
        const auto what = word(2);
        if (const auto* a = approach())
            light(*a, what == "slow" ? sg::Aspect::yellow : what == "normal" ? sg::Aspect::yellow_green : what == "fast" ? sg::Aspect::green : what == "back" ? sg::Aspect::white : sg::Aspect::red);
    } else if (verb == "hump.consent" || verb == "hump.pull") {
        if (const auto* a = approach()) desk.give(sg::HumpButton{a->signal, verb == "hump.pull", word(2) == "1"}, true);
    } else if (verb == "hump.brake") {
        if (const auto b = number(1); b >= 1 && b <= scripted_.size()) scripted_[b - 1] = word(2) == "1";
    } else if (verb == "hump.latch") {
        if (const auto b = number(1); b >= 1 && b <= hump_.brakes.size()) send(What::latch, {}, word(2) == "1", static_cast<std::int32_t>(b - 1));
    } else if (verb == "hump.list") {
        const auto what = word(1);
        if (what == "take") {
            take_wanted_ = true;
        } else if (what == "by") {
            by_cars_ = word(2) == "cars";
        } else if (what == "program") {
            const auto cuts = list_.cuts().size();
            if (cuts == 0) return;
            const auto row = list_row_ >= 0 ? static_cast<std::size_t>(list_row_) : std::min(static_cast<std::size_t>(rolled_), cuts - 1);
            rolled_ = static_cast<std::int32_t>(row);
            sg::HumpAsk a;
            a.what = What::program;
            a.row = static_cast<std::int32_t>(row);
            if (live()) ask(a);
        } else {
            if (what == "turn") list_.turn();
            else if (what == "add") list_.add();
            else if (what == "clear") list_.clear();
            else if (what == "track" && number(2) >= 1) list_.set_track(number(2) - 1, word(3));
            else if (what == "cars" && number(2) >= 1) list_.set_cars(number(2) - 1, std::atoi(word(3).c_str()));
            else if (what == "mark" && number(2) >= 1) list_.set_mark(number(2) - 1, word(3));
            else if ((what == "roll" || what == "marks" || what == "note") && number(2) >= 1)
                list_.set_car(number(2) - 1, what == "roll" ? SortingList::Field::roll : what == "marks" ? SortingList::Field::marks : SortingList::Field::note, word(3));
            else return;
            track_texts_.clear();
            send_list();
        }
    } else if (verb == "hump.sheet") {
        if (word(1) == "cuts" || word(1) == "cars") sheet_.open(word(1) == "cars" ? HumpSheet::cars : HumpSheet::cuts);
        else if (word(1) == "pdf") sheet_.save(sheet_data());
        else sheet_.close();
    } else {
        desk.perform(action);
    }
}

void HumpDesk::update() {
    desk.update();
    if (!view) return;
    // The list as the server keeps it: another console's of before this one, or this one's own come back.
    if (list_.heard(view->list, view->paper, time_)) {
        track_texts_.clear();
        list_row_ = -1;
    }
    for (const auto& c : view->cuts) rolled_ = std::max(rolled_, c.row + 1);
}

// --- Over the diagram

bool HumpDesk::over(const diagram::Geometry& g, const ImRect& rect, const bool hovered) {
    if (!fonts_) return false;
    auto* list = ImGui::GetWindowDrawList();
    list->PushClipRect(rect.Min, rect.Max, true);
    const auto& v = seen();
    const float unit = g.unit;
    ImFont* const sans = fonts_->diagram.sans ? fonts_->diagram.sans : ImGui::GetFont();
    ImFont* const bold = fonts_->diagram.sans_bold ? fonts_->diagram.sans_bold : sans;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    bool taken = pressed_.has_value();

    // The borders with the station's console.
    const ImU32 border = diagram::mix(diagram::colour("release"), window_colour(), 0.35f);
    const auto dashes = [&](const double x, double high, double low) {
        const ImVec2 a = g.to_screen({x, high + 0.7}), b = g.to_screen({x, low - 0.7});
        for (float y = a.y; y < b.y; y += 14.0f) list->AddLine({a.x, y}, {a.x, std::min(y + 8.0f, b.y)}, border, 2.0f);
    };
    dashes(diagram_.left, diagram_.top, diagram_.bottom);
    dashes(diagram_.right, diagram_.top, diagram_.bottom);

    // The cars on each track, right of its number.
    const float small = std::clamp(unit * 0.44f, 11.0f, 17.0f);
    for (std::size_t t = 0; t < diagram_.tracks.size() && t < v.on_track.size(); ++t) {
        const auto cars = v.on_track[t];
        const ImVec2 p = g.to_screen(diagram_.tracks[t]);
        const std::string text = cars == 0                ? std::string(tr("empty (a track of the hump)"))
                                 : t < v.metres.size() ? trf("%d cars, %d m (on a track of the hump)", cars, v.metres[t])
                                                       : trf("%d cars (on a track of the hump)", cars);
        list->AddText(sans, small, {std::floor(p.x + unit * 0.75f), std::floor(p.y - g.line / 2 - 3.0f - small)}, cars == 0 ? diagram::colour("section_label") : diagram::colour("label"), text.c_str());
    }

    // ... and where they are on it: pale while they stand, the colour of a cut's tag while they roll.
    const auto& in = client_.infra();
    for (const auto& l : v.lying) {
        if (l.track >= hump_.tracks.size() || hump_.tracks[l.track].section == sg::SectionId::none) continue;
        const auto& edges = in.at(hump_.tracks[l.track].section).edges;
        const auto shape = l.edge < edges.size() ? diagram_.shapes.find(edges[l.edge]) : diagram_.shapes.end();
        if (shape == diagram_.shapes.end()) continue;
        const auto piece = piece_of(shape->second, l.from * 1000.0 / std::max(1, in.edges[edges[l.edge]].length_mm), l.to * 1000.0 / std::max(1, in.edges[edges[l.edge]].length_mm));
        if (piece.size() < 2) continue;
        std::vector<ImVec2> line;
        for (const auto& p : piece) line.push_back(g.to_screen(p));
        const ImU32 ink = l.rolling ? diagram::colour("other") : diagram::mix(diagram::colour("occupied"), IM_COL32_WHITE, 0.55f);
        list->AddPolyline(line.data(), static_cast<int>(line.size()), ink, 0, g.line + 3.0f);
    }

    // The retarders: a box on the track, filled while it is raised; its state in a word under it.
    const float bw = std::clamp(unit * 1.55f, 26.0f, 64.0f), bh = std::clamp(unit * 0.5f, 10.0f, 20.0f);
    const bool may = live();
    for (std::size_t b = 0; b < diagram_.brakes.size(); ++b) {
        const ImVec2 c = g.to_screen(diagram_.brakes[b]);
        const ImRect box{{c.x - bw / 2, c.y - bh / 2}, {c.x + bw / 2, c.y + bh / 2}};
        ImRect reach = box;
        reach.Expand(3.0f);
        const bool here = hovered && may && reach.Contains(mouse);
        if (here) {
            taken = true;
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) pressed_ = b;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) latch(b);
        }
        const bool up = raised(b), stays = latched(b);
        const ImU32 ink = up ? diagram::colour("blocked") : diagram::colour("track");
        list->AddRectFilled(box.Min, box.Max, up ? diagram::mix(ink, window_colour(), 0.25f) : diagram::mix(ink, window_colour(), 0.8f), 2.0f);
        list->AddRect(box.Min, box.Max, here || pressed_ == b ? diagram::colour("selected") : ink, 2.0f, 0, 2.0f);
        for (const float k : {-0.22f, 0.22f}) list->AddLine({box.Min.x + 3, c.y + bh * k}, {box.Max.x - 3, c.y + bh * k}, up ? IM_COL32(20, 14, 8, 255) : ink, 1.5f);
        if (stays) diagram::draw_icon(list, "lock", {box.Max.x + 9.0f, c.y}, 12.0f, diagram::colour("blocked"), window_colour());
        if (unit >= 17.0f)
            text_at(list, sans, std::clamp(unit * 0.36f, 10.0f, 14.0f), {c.x, box.Max.y + unit * 0.24f}, up ? diagram::colour("blocked") : diagram::colour("section_label"),
                    up ? tr("raised (a retarder)") : tr("released (a retarder)"));
    }
    if (pressed_) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) wanted_[*pressed_] = true;
        else pressed_.reset();
    }

    // The cuts on their way: the track each goes to and its cars.
    std::map<std::pair<int, int>, int> stacked;
    for (const auto& cut : v.cuts) {
        std::optional<std::size_t> track;
        for (std::size_t t = 0; t < hump_.tracks.size(); ++t)
            if (hump_.tracks[t].number == cut.track) track = t;
        const auto at = diagram_.place(cut.at, track);
        if (!at) continue;
        ImVec2 p = g.to_screen(*at);
        p.y -= bh / 2 + small * 0.5f + 7.0f; // over the track: a retarder may lie there
        p.y -= static_cast<float>(stacked[{static_cast<int>(at->x * 10), static_cast<int>(at->y * 10)}]++) * (small + 12.0f);
        const bool alarm = cut.standing || !cut.meant.empty() || cut.track.empty();
        const std::string text = (cut.track.empty() ? std::string("?") : cut.track) + " · " + std::to_string(cut.cars);
        const ImVec2 s = bold->CalcTextSizeA(small + 2.0f, FLT_MAX, 0.0f, text.c_str());
        // On a track of the yard: past its number and its cars, not over them.
        for (std::size_t t = 0; t < hump_.tracks.size() && t < diagram_.tracks.size(); ++t)
            if (hump_.tracks[t].section == cut.at)
                p.x = std::max(p.x, g.to_screen(diagram_.tracks[t]).x + unit * 0.75f + sans->CalcTextSizeA(small, FLT_MAX, 0.0f, trf("%d cars (on a track of the hump)", 99).c_str()).x + 14.0f + s.x / 2);
        const ImRect box{{p.x - s.x / 2 - 6, p.y - s.y / 2 - 3}, {p.x + s.x / 2 + 6, p.y + s.y / 2 + 3}};
        const ImU32 ink = alarm ? diagram::colour("error") : diagram::colour("other");
        list->AddRectFilled(box.Min, box.Max, IM_COL32(12, 13, 16, 255), 4.0f);
        list->AddRect(box.Min, box.Max, ink, 4.0f, 0, 2.0f);
        text_at(list, bold, small + 2.0f, p, ink, text);
    }
    list->PopClipRect();
    return taken;
}

// --- «Роспуск»

void HumpDesk::approach_part(const sg::Hump::Approach& a, const std::size_t index, const float width, const Fonts& fonts) {
    const auto& in = client_.infra();
    const auto& st = client_.state();
    const auto& s = st.signals[ix(a.signal)];
    const auto h = static_cast<std::size_t>(&hump_ - in.humps.data());
    ImGui::PushID(static_cast<int>(index));
    ImGui::BeginGroup();
    ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset = 0.0f; // not the last button's of the part beside it
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = ImGui::GetTextLineHeight() * 0.36f;
        const bool lit = sg::hump_light(s.shown) != 0;
        auto* list = ImGui::GetWindowDrawList();
        list->AddCircleFilled({p.x + r, p.y + ImGui::GetTextLineHeight() / 2}, r, lit ? aspect_colour(s.shown) : diagram::colour("lamp_red"), 16);
        ImGui::SetCursorScreenPos({p.x + 2 * r + 6.0f, p.y});
        ImGui::PushFont(fonts.bold);
        ImGui::TextUnformatted((in.at(a.signal).name + ": " + (s.hump != sg::Aspect::red && !lit ? std::string(tr("waits for the switches (the hump signal)")) : std::string(sg::hump_aspect_text(lit ? s.shown : sg::Aspect::red)))).c_str());
        ImGui::PopFont();
        ImGui::TextUnformatted(trf("Track %s (an approach track)", a.track.c_str()).c_str());
    }
    struct Light {
        std::uint8_t bit;
        sg::Aspect aspect;
    };
    const auto button = [&](const sg::Aspect aspect, const float w) {
        if (lit_button(button_text(aspect), s.hump == aspect && aspect != sg::Aspect::red, aspect_colour(aspect), {w, 0.0f}) && s.hump != aspect) light(a, aspect);
    };
    std::vector<sg::Aspect> on;
    for (const auto& l : {Light{sg::Hump::slow, sg::Aspect::yellow}, Light{sg::Hump::normal, sg::Aspect::yellow_green}, Light{sg::Hump::fast, sg::Aspect::green}, Light{sg::Hump::back, sg::Aspect::white}})
        if ((a.lights & l.bit) != 0) on.push_back(l.aspect);
    const float half = std::floor((width - gap) / 2);
    for (std::size_t i = 0; i < on.size(); ++i) {
        if (i % 2 == 1) ImGui::SameLine();
        button(on[i], half);
    }
    const ImU32 red = diagram::colour("error");
    ImGui::PushStyleColor(ImGuiCol_Button, diagram::mix(red, window_colour(), s.hump == sg::Aspect::red ? 0.75f : 0.4f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, diagram::mix(red, window_colour(), 0.3f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, diagram::mix(red, window_colour(), 0.15f));
    if (ImGui::Button(button_text(sg::Aspect::red), {width, ImGui::GetFrameHeight() * 1.25f})) light(a, sg::Aspect::red);
    ImGui::PopStyleColor(3);
    if (h < st.humps.size()) {
        const bool consent = (st.humps[h].consent >> index & 1u) != 0;
        if (lit_button(consent ? tr("Consent to push: given") : tr("Consent to push: none"), consent, diagram::colour("ok"), {width, 0.0f})) desk.give(sg::HumpButton{a.signal, false, !consent}, true);
        if (a.pull_up != sg::SignalId::none) {
            const bool pull = (st.humps[h].held >> index & 1u) == 0;
            const auto text = pull ? trf("Pulling up to %s: yes", in.at(a.pull_up).name.c_str()) : trf("Pulling up to %s: no", in.at(a.pull_up).name.c_str());
            if (lit_button(text.c_str(), pull, diagram::colour("ok"), {width, 0.0f})) desk.give(sg::HumpButton{a.signal, true, !pull}, true);
        }
    }
    ImGui::EndGroup();
    ImGui::PopID();
}

void HumpDesk::route_part(const Fonts& fonts) {
    const auto& v = seen();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    auto* list = ImGui::GetWindowDrawList();
    // The three displays: the one being typed, the next, the one after it.
    const float dw = std::floor((width - 2 * gap) / 3), dh = 40.0f;
    const auto display = [&](const char* label, const std::string& text, const ImU32 colour) {
        ImGui::BeginGroup();
        ImGui::TextUnformatted(label);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        list->AddRectFilled(p, {p.x + dw, p.y + dh}, IM_COL32(8, 9, 11, 255), 3.0f);
        list->AddRect(p, {p.x + dw, p.y + dh}, diagram::colour("lamp_off"), 3.0f, 0, 1.5f);
        ImFont* const font = fonts.title ? fonts.title : ImGui::GetFont();
        text_at(list, font, 30.0f, {p.x + dw / 2, p.y + dh / 2}, colour, text);
        ImGui::Dummy({dw, dh});
        ImGui::EndGroup();
    };
    display(tr("Being typed"), typed_.empty() ? "—" : typed_, typed_.empty() ? diagram::colour("lamp_off") : diagram::colour("lamp_yellow"));
    ImGui::SameLine();
    display(tr("Next (a cut's track)"), v.zero ? "00" : v.queue.empty() ? "—" : v.queue[0].track, v.zero || v.queue.empty() ? diagram::colour("lamp_off") : diagram::colour("lamp_green"));
    ImGui::SameLine();
    display(tr("After it (a cut's track)"), v.queue.size() < 2 ? "—" : v.queue[1].track, v.queue.size() < 2 ? diagram::colour("lamp_off") : diagram::colour("lamp_green"));

    // The lamps: «ГАЦ» blinks as a track joins the queue, «Накопитель» says how many stand there.
    {
        const bool joined = time_ < joined_until_;
        const bool on = joined && std::fmod(time_, 0.4) < 0.25;
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float r = ImGui::GetTextLineHeight() * 0.36f, y = p.y + ImGui::GetTextLineHeight() / 2;
        const auto lamp = [&](const float x, const bool lit, const ImU32 colour) { list->AddCircleFilled({x + r, y}, r, lit ? colour : diagram::colour("lamp_off"), 16); };
        lamp(p.x, on, diagram::colour("lamp_red"));
        ImGui::SetCursorScreenPos({p.x + 2 * r + 5.0f, p.y});
        ImGui::TextUnformatted(tr("GAC (a lamp)"));
        ImGui::SameLine(0.0f, 18.0f);
        const ImVec2 q = ImGui::GetCursorScreenPos();
        lamp(q.x, !v.queue.empty(), diagram::colour("lamp_green"));
        ImGui::SetCursorScreenPos({q.x + 2 * r + 5.0f, q.y});
        ImGui::TextUnformatted(trf("Queue of the cuts: %d of %d", static_cast<int>(v.queue.size()), v.program ? static_cast<int>(sg::hump_program_most) : 1).c_str());
    }
    std::string rest;
    for (std::size_t i = 2; i < v.queue.size(); ++i) rest += (rest.empty() ? "" : "  ") + v.queue[i].track;
    if (!rest.empty()) ui::wrapped_hint(trf("Then: %s", rest.c_str()).c_str());
    if (!wrong_.empty() && time_ < wrong_until_) {
        ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::error));
        ui::wrapped_text(wrong_.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::BeginDisabled(!live());
    const float kw = std::floor((width * 0.44f - 2 * gap) / 3), kh = 28.0f;
    ImGui::BeginGroup();
    for (const char* row : {"789", "456", "123"}) {
        for (int i = 0; i < 3; ++i) {
            if (i > 0) ImGui::SameLine();
            const std::string label(1, row[i]);
            if (ImGui::Button(label.c_str(), {kw, kh})) type(row[i]);
        }
    }
    if (ImGui::Button("0", {kw, kh})) type('0');
    ImGui::SameLine();
    if (ImGui::Button(tr("Erase (a typed track)"), {kw * 2 + gap, kh})) typed_.clear();
    ImGui::EndGroup();
    ImGui::SameLine(0.0f, gap * 2);
    ImGui::BeginGroup();
    const float side = ImGui::GetContentRegionAvail().x;
    // «М»: one cut at a time; «П»: the program.
    if (lit_button(tr("M: one cut"), !v.program, diagram::colour("info"), {side, kh})) send(What::mode, {}, false);
    if (lit_button(tr("P: a program"), v.program, diagram::colour("info"), {side, kh})) send(What::mode, {}, true);
    (void)lit_button(tr("Replace: hold (Num *)"), replacing_, diagram::colour("release"), {side, kh});
    const bool held = ImGui::IsItemActive();
    if (ImGui::Button(tr("Empty the program"), {side, kh})) send(What::clear);
    ImGui::EndGroup();
    ImGui::EndDisabled();
    const auto& io = ImGui::GetIO();
    const bool key = keys_enabled() && !io.WantTextInput && ImGui::IsKeyDown(ImGuiKey_KeypadMultiply);
    replace(live() && (held || key || replace_script_));
}

void HumpDesk::brake_part() {
    ImGui::BeginDisabled(!live());
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    std::size_t key = 0;
    int position = 0, column = 0;
    for (std::size_t b = 0; b < hump_.brakes.size(); ++b) {
        const auto& brake = hump_.brakes[b];
        // The positions before the tracks by their names and keys, wide; the tracks' own six in a row.
        const bool wide = brake.tracks.size() > 1;
        const int per_row = wide ? 2 : 6;
        if (brake.position != position || column == per_row) column = 0;
        else ImGui::SameLine();
        position = brake.position;
        std::string label = wide ? brake_name(b) : brake.tracks.empty() ? brake_name(b) : hump_.tracks[brake.tracks.front()].number;
        ImGuiKey hot = ImGuiKey_None;
        if (wide && key < brake_keys.size()) {
            label += std::string(" ") + ImGui::GetKeyName(brake_keys[key]);
            hot = brake_keys[key++];
        }
        if (wide) label += std::string(": ") + (latched(b) ? tr("left raised (a retarder)") : raised(b) ? tr("raised (a retarder)") : tr("released (a retarder)"));
        else if (latched(b)) label += " •";
        ImGui::PushID(static_cast<int>(b));
        const bool alone = wide && (b + 1 >= hump_.brakes.size() || hump_.brakes[b + 1].position != brake.position) && column == 0;
        const float w = alone ? width : std::floor((width - gap * static_cast<float>(per_row - 1)) / static_cast<float>(per_row));
        (void)lit_button(label.c_str(), raised(b), diagram::colour("blocked"), {w, 0.0f});
        if (ImGui::IsItemActive()) wanted_[b] = true;
        if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) latch(b);
        ImGui::PopID();
        if (hot != ImGuiKey_None && keys_enabled() && !ImGui::GetIO().WantTextInput && live() && ImGui::IsKeyDown(hot)) wanted_[b] = true;
        ++column;
    }
    ImGui::EndDisabled();
}

void HumpDesk::cut_part() {
    const auto& v = seen();
    if (v.cuts.empty()) {
        ImGui::TextDisabled("%s", trf("none now, gone since the start: %u", static_cast<unsigned>(v.gone)).c_str());
        return;
    }
    if (!ImGui::BeginTable("##on_hump", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) return;
    ImGui::TableSetupColumn(tr("No. (a cut)"), ImGuiTableColumnFlags_WidthFixed, 34.0f);
    ImGui::TableSetupColumn(tr("Onto track"), ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn(tr("Cars (a sorting list)"), ImGuiTableColumnFlags_WidthFixed, 64.0f);
    ImGui::TableSetupColumn(tr("km/h (a cut's speed)"), ImGuiTableColumnFlags_WidthFixed, 70.0f);
    ImGui::TableHeadersRow();
    for (const auto& c : v.cuts) {
        const bool alarm = c.standing || !c.meant.empty() || c.track.empty();
        ImGui::TableNextRow();
        if (alarm) ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::error));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(std::to_string(c.number).c_str());
        ImGui::TableNextColumn();
        std::string where = c.track.empty() ? std::string(tr("as the switches lie")) : c.track;
        if (!c.meant.empty()) where += " " + trf("(was to go to %s)", c.meant.c_str());
        ui::wrapped_text(where.c_str());
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(std::to_string(c.cars).c_str());
        ImGui::TableNextColumn();
        if (c.standing) ImGui::TextUnformatted(tr("stands (a cut)"));
        else ImGui::TextUnformatted(std::to_string(c.speed_kmh).c_str());
        if (alarm) ImGui::PopStyleColor();
    }
    ImGui::EndTable();
}

void HumpDesk::air_part(const Fonts& fonts) {
    const auto& v = seen();
    const float width = ImGui::GetContentRegionAvail().x;
    const float r = std::clamp(width * 0.12f, 34.0f, 52.0f);
    const float half = width / 2;
    auto* list = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImFont* const bold = fonts.bold ? fonts.bold : ImGui::GetFont();
    const float line = ImGui::GetTextLineHeight();
    // The manometer, 0 to 10 kg/cm², red up to the pressure the signal closes at.
    const bool low = view && v.air * 10 < hump_.air.closes;
    gauge(list, {p.x + r + 2, p.y + r + 2}, r, static_cast<float>(v.air) / 1000.0f, static_cast<float>(hump_.air.closes) / 10000.0f, 10);
    const auto words = [&](const float x, const std::vector<std::pair<std::string, ImU32>>& lines) {
        float y = p.y + 4.0f;
        for (const auto& [text, colour] : lines) {
            const float wrap = p.x + (x < half ? half : width) - (p.x + x) - 4.0f;
            list->AddText(&lines.front().first == &text ? bold : ImGui::GetFont(), ImGui::GetFontSize(), {p.x + x, y}, colour, text.c_str(), nullptr, wrap);
            y += ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, wrap, text.c_str()).y + 2.0f;
        }
        return y;
    };
    const ImU32 ink = ImGui::GetColorU32(ImGuiCol_Text), dim = ImGui::GetColorU32(ImGuiCol_TextDisabled);
    const float a = words(2 * r + 12.0f, {{trf("%s kg/cm2", decimal(v.air).c_str()), low ? tone_colour(Tone::error) : ink},
                                          {trf("closes at %s", decimal(hump_.air.closes / 10).c_str()), dim},
                                          {v.compressor ? tr("compressor: runs") : tr("compressor: off"), v.compressor ? tone_colour(Tone::ok) : dim}});
    const int moving = throwing();
    gauge(list, {p.x + half + r + 2, p.y + r + 2}, r, static_cast<float>(moving) / 4.0f, 0.0f, 8);
    const float b = words(half + 2 * r + 12.0f, {{tr("The switches' current"), ink}, {moving > 0 ? trf("being thrown: %d", moving) : std::string(tr("none is being thrown")), moving > 0 ? tone_colour(Tone::moving) : dim}});
    ImGui::Dummy({width, std::max({2 * r + 6.0f, a - p.y, b - p.y, line})});
}

void HumpDesk::work_window(const Fonts& fonts) {
    if (ImGui::Begin((std::string(tr("Humping")) + "###hump").c_str())) {
        const auto& v = seen();
        if (!view && client_.link) ImGui::TextDisabled("%s", tr("the server is asked for the hump..."));
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        ImGui::BeginDisabled(!desk.commands() || !client_.link);
        const auto count = hump_.approaches.size();
        const std::size_t per_row = count < 2 || ImGui::GetContentRegionAvail().x < 300.0f ? 1 : 2;
        const float w = std::floor((ImGui::GetContentRegionAvail().x - gap * static_cast<float>(per_row - 1)) / static_cast<float>(per_row));
        for (std::size_t i = 0; i < count; ++i) {
            if (i % per_row != 0) ImGui::SameLine();
            approach_part(hump_.approaches[i], i, w, fonts);
        }
        ImGui::EndDisabled();
        ImGui::SeparatorText(tr("The route of the cuts"));
        route_part(fonts);
        if (!v.note.empty()) {
            ImGui::PushStyleColor(ImGuiCol_Text, tone_colour(Tone::warn));
            ui::wrapped_text(v.note.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::SeparatorText(tr("Cuts on the hump"));
        cut_part();
        ImGui::SeparatorText(tr("Retarders: LMB holds, RMB leaves raised"));
        brake_part();
        ImGui::SeparatorText(tr("Uncoupling (at the hump)"));
        ImGui::BeginDisabled(!live());
        const float half = std::floor((ImGui::GetContentRegionAvail().x - gap) / 2);
        if (lit_button(tr("the shunter (uncouples)"), !v.uncouple, diagram::colour("info"), {half, 0.0f})) send(What::uncouple, {}, false);
        ImGui::SameLine();
        if (lit_button(tr("the server, by the list"), v.uncouple, diagram::colour("info"), {half, 0.0f})) send(What::uncouple, {}, true);
        ImGui::EndDisabled();
        ImGui::SeparatorText(tr("Air and current"));
        air_part(fonts);
    }
    ImGui::End();
}

void HumpDesk::draw(const Fonts& fonts, const double time) {
    time_ = time;
    fonts_ = &fonts;
    std::fill(wanted_.begin(), wanted_.end(), false);
    if (!live()) std::fill(scripted_.begin(), scripted_.end(), false);
    take_train();
    desk.draw(fonts, time);
    work_window(fonts);
    list_window(fonts);
    if (sheet_.shown()) sheet_.draw(sheet_data(), fonts);
    // The track typed on the number keys, whatever window is in front.
    if (live() && keys_enabled() && !ImGui::GetIO().WantTextInput) {
        for (int d = 0; d <= 9; ++d)
            if (key_pressed(static_cast<ImGuiKey>(ImGuiKey_0 + d)) || key_pressed(static_cast<ImGuiKey>(ImGuiKey_Keypad0 + d))) type(static_cast<char>('0' + d));
        if (key_pressed(ImGuiKey_Enter) || key_pressed(ImGuiKey_KeypadEnter)) enter();
        if (key_pressed(ImGuiKey_Backspace) || key_pressed(ImGuiKey_Escape)) typed_.clear();
    }
    hold_brakes();
}

} // namespace openrts::dispatch
