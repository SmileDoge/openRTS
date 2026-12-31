#include "signalling_tools.hpp"

#include "track_issues.hpp"
#include "track_object_common.hpp"
#include "track_object_tools.hpp"

#include <openrts/core/json5.hpp>
#include <openrts/scene/scene.hpp>
#include <openrts/signalling/case_file.hpp>
#include <openrts/track/items.hpp>
#include <openrts/ui/game_view.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <span>
#include <utility>

namespace openrts::editor {

namespace sg = signalling;
namespace look = ui::look;
using namespace objects_common;
using look::Icon;
using sg::ix;
using ui::tr;
using ui::trf;

namespace {

constexpr auto settled = std::chrono::milliseconds(400); // the track left alone before it is counted again
constexpr sg::SignalKind kinds[] = {sg::SignalKind::entry, sg::SignalKind::exit, sg::SignalKind::route, sg::SignalKind::shunt, sg::SignalKind::block};
constexpr const char* kind_words[] = {"entry", "exit", "route", "shunting", "block"};
constexpr sg::BlockType blocks[] = {sg::BlockType::ab3, sg::BlockType::ab4, sg::BlockType::also, sg::BlockType::pab};
constexpr const char* block_words[] = {"ab3", "ab4", "also", "pab"};

// "24 routes": the word by the number, Russian's three forms (the key's "##few" its second).
std::string counted(const std::size_t n, const char* one, const char* few, const char* many) {
    const char* key = n == 1 ? one : many;
    if (ui::ui_language() == ui::UiLanguage::russian) {
        const auto ten = n % 10, hundred = n % 100;
        key = ten == 1 && hundred != 11 ? one : ten >= 2 && ten <= 4 && (hundred < 12 || hundred > 14) ? few : many;
    }
    auto text = trf(key, n);
    if (const auto at = text.find("##"); at != std::string::npos) text.resize(at);
    return text;
}
std::string routes_text(const std::size_t n) { return counted(n, "%zu route", "%zu routes##few", "%zu routes"); }
std::string questions_text(const std::size_t n) { return n == 0 ? std::string(tr("no questions")) : counted(n, "%zu question", "%zu questions##few", "%zu questions"); }
std::string stations_text(const std::size_t n) { return counted(n, "%zu station", "%zu stations##few", "%zu stations"); }

const char* function_word(const std::optional<sg::SignalKind> function) {
    for (std::size_t i = 0; i < std::size(kinds); ++i)
        if (function == kinds[i]) return kind_words[i];
    return "none";
}

} // namespace

// --- The work ---------------------------------------------------------------

SignallingTools::Seen SignallingTools::now() const { return {frame_.world ? frame_.world->track_revision() : 0, data_.revision(), check_.station()}; }

bool SignallingTools::fresh() const { return build_.result() && !build_.running() && asked_ == now(); }

void SignallingTools::update(const TrackFrame& frame) {
    frame_ = frame;
    auto* world = frame.world;
    const bool live = frame.project && world && world->active();
    data_.update(frame.project, world);
    if (const auto what = std::exchange(later_, nullptr); what && live && !world->stepping()) what();
    const auto root = live ? frame.project->root : std::filesystem::path();
    if (root != root_) {
        root_ = root;
        build_.reset();
        check_.stop();
        on_ = false;
        error_.clear();
        last_.clear();
        chosen_.clear();
        answered_.clear();
        for (const auto& reply : std::exchange(replies_, {})) (void)reply();
    }
    if (build_.take()) {
        answered_.clear();
        if (const auto* result = build_.result()) error_ = result->error;
    }
    if (live && on_ && !world->stepping()) {
        const auto at = std::chrono::steady_clock::now();
        const auto seen = now();
        if (seen == asked_) waiting_ = seen;
        else if (seen != waiting_) {
            // (A station to be checked, an answer given: at once; the track: once it is left alone.)
            since_ = std::get<0>(seen) == std::get<0>(asked_) ? at - settled : at;
            waiting_ = seen;
        }
        if (seen != asked_ && at - since_ >= settled) {
            if (build_.running()) build_.cancel();
            else (void)build();
        }
    }
    check_.update(frame, build_.shared());
    std::erase_if(replies_, [](const auto& reply) { return reply(); });
    for (const auto& next : std::exchange(replies_after_, {})) next();
}

std::string SignallingTools::build() {
    if (!frame_.world || !frame_.world->active() || !frame_.project) return error_ = tr("Open the project whose built route the game shows.");
    if (frame_.world->stepping()) return tr("A gesture is under way: finish it first.");
    asked_ = now();
    on_ = true;
    began_ = std::chrono::steady_clock::now();
    error_ = build_.start(frame_, track_.built(), data_, objects_.signal_config(), check_.station());
    if (!error_.empty()) on_ = false;
    return error_;
}

void SignallingTools::cancel() {
    build_.cancel();
    on_ = false;
}

std::string SignallingTools::key_of(const sg::StationId station) const {
    const auto* result = build_.result();
    if (!result || !result->line || station == sg::StationId::none) return {};
    const auto& ids = result->line->binding.stations;
    for (std::size_t i = 0; i < ids.size(); ++i)
        if (ids[i] == station) return result->line->stations.stations[i].key;
    return {};
}

std::string SignallingTools::check_station(const std::string& name) {
    if (name.empty()) {
        check_.stop();
        return {};
    }
    const auto* result = build_.result();
    if (!result || !result->line) return tr("Build the signalling first.");
    for (const auto& s : result->stations)
        if (s.name == name)
            if (const auto key = key_of(s.id); !key.empty()) {
                check_.choose(key);
                on_ = true;
                return {};
            }
    return trf("No such station: %s", name.c_str());
}

bool SignallingTools::escape() {
    if (!check_.on()) return false;
    if (const auto* trial = check_.trial(); trial && trial->start() != sg::SignalId::none) check_.look(sg::SignalId::none);
    else check_.stop();
    return true;
}

std::optional<glm::dvec3> SignallingTools::place_of(const std::uint32_t node, const double offset) const {
    const auto* result = build_.result();
    const auto p = node != 0 && result && result->network ? result->network->point(node, offset) : std::nullopt;
    if (!p) return std::nullopt;
    return glm::dvec3{p->tile_x * tile_size + p->x, p->y, p->tile_z * tile_size + p->z};
}

std::string SignallingTools::show(const sg::Question& q) {
    const auto* result = build_.result();
    if (result && q.signal >= 0 && static_cast<std::size_t>(q.signal) < result->objects.size() && frame_.world)
        if (const ObjectKey key{SceneKey::track_scene(), result->objects[static_cast<std::size_t>(q.signal)]}; key.id && frame_.world->find(key)) frame_.world->choose(std::span(&key, 1));
    const auto place = place_of(q.node, q.offset);
    if (!place) return q.node == 0 ? std::string() : std::string(tr("The place is not on the track any more."));
    return camera_to(frame_.bridge, frame_.frame, *place, q.node && q.length > 0.0 ? 90.0 : 45.0);
}

std::string SignallingTools::answer(const sg::Question& q, const sg::Answer& a) {
    const auto held = build_.shared();
    if (!held) return tr("Build the signalling first.");
    const auto done = [&](std::string why) {
        if (why.empty()) answered_.insert(q.key);
        return why;
    };
    if (a.kind == sg::Answer::Kind::letter) {
        const auto at = static_cast<std::size_t>(q.signal);
        if (q.signal < 0 || at >= held->objects.size() || held->objects[at] == 0) return tr("This signal is not in the track scene: it cannot be changed here.");
        return done(objects_.set_signal_name({SceneKey::track_scene(), held->objects[at]}, held->back[at], a.text));
    }
    if (a.kind == sg::Answer::Kind::number) {
        // A label RTS knows: a siding along the track, «<station> п.<number>».
        const double length = std::max(20.0, q.length - 10.0);
        const auto from = place_of(q.node, std::max(0.0, q.offset - length / 2.0)), to = place_of(q.node, q.offset + length / 2.0);
        auto placing = from && to ? objects_.placing_at(*from, 5.0) : std::nullopt;
        if (!placing) return tr("The place is not on the track any more.");
        const auto heading = placing->at.pose.heading;
        placing->reversed = std::sin(heading) * (to->x - from->x) + std::cos(heading) * (to->z - from->z) < 0.0;
        std::string error;
        (void)objects_.place_span(*placing, {.siding = true, .name = q.place + " \xD0\xBF." + a.text, .length = length}, {}, error);
        return done(error);
    }
    auto edits = data_.edits();
    if (a.kind == sg::Answer::Kind::leave) edits.hidden_doubts.push_back(q.key);
    else if (!held->line || !sg::take_answer(edits, q, a, *held->line)) return tr("This signal is not in the track scene: it cannot be changed here.");
    return done(data_.set(edits, a.kind == sg::Answer::Kind::leave ? tr("Hide a question of the signalling") : tr("Answer a question of the signalling")));
}

std::string SignallingTools::ask_again() {
    auto edits = data_.edits();
    edits.hidden_doubts.clear();
    return data_.set(edits, tr("Ask the hidden questions again"));
}

std::string SignallingTools::set_function(const ObjectKey& signal, const std::optional<std::vector<sg::SignalKind>>& functions) {
    const auto key = data_.key_of(signal.id);
    const auto held = build_.shared();
    if (!key) return tr("The game does not have this signal yet.");
    const auto nature = held && held->line ? sg::signal_nature(*held->line, *key) : std::nullopt;
    auto edits = data_.edits();
    sg::set_function(edits, *key, nature ? nature->derived : std::nullopt, functions);
    return data_.set(edits, functions ? tr("Set a signal's purpose") : tr("Take a signal's found purpose"));
}

std::string SignallingTools::set_block(const sg::StretchId stretch, const std::optional<sg::BlockType> block) {
    const auto held = build_.shared();
    if (!held || !held->line || stretch == sg::StretchId::none || ix(stretch) >= held->line->infra->stretches.size()) return tr("Build the signalling first.");
    auto edits = data_.edits();
    sg::set_block(edits, *held->line, stretch, block);
    return data_.set(edits, block ? tr("Set a stretch's block") : tr("Take a stretch's found block"));
}

std::string SignallingTools::set_one_way(const sg::StretchId stretch, const std::optional<bool> one_way) {
    const auto held = build_.shared();
    if (!held || !held->line || stretch == sg::StretchId::none || ix(stretch) >= held->line->infra->stretches.size()) return tr("Build the signalling first.");
    auto edits = data_.edits();
    sg::set_one_way(edits, *held->line, stretch, one_way);
    return data_.set(edits, one_way ? tr("Set the way of a stretch's trains") : tr("Take the found way of a stretch's trains"));
}

// --- The window -------------------------------------------------------------

void SignallingTools::draw_window() {
    if (!open_) {
        check_.stop();
        return;
    }
    ui::dockable_next_window();
    ImGui::SetNextWindowSize({look::px(760.0f), look::px(380.0f)}, ImGuiCond_FirstUseEver);
    const std::string title = std::string(tr("Signalling")) + window;
    if (ImGui::Begin(title.c_str(), &open_)) {
        const bool live = frame_.project && frame_.world && frame_.world->active();
        if (!live) {
            look::empty_state(Icon::signal, tr("Signalling"), tr("Open the project whose built route the game shows."));
        } else if (check_.on() && build_.result() && build_.result()->line) {
            // The station tried out, in place of the list.
            const auto* result = build_.result();
            std::string name;
            for (const auto& s : result->stations)
                if (key_of(s.id) == check_.station()) name = s.name;
            if (look::button(Icon::close, tr("Back to the questions"), {.key = "Esc"})) check_.stop();
            else {
                ImGui::SameLine();
                ImGui::AlignTextToFramePadding();
                {
                    const look::FontScope bold(look::Font::bold);
                    ImGui::TextUnformatted(name.c_str());
                }
                if (!data_.problem().empty()) look::note(Icon::error, data_.problem().c_str(), look::Tone::bad);
                check_.draw();
            }
        } else {
            header();
            if (const auto* result = build_.result(); result && result->line) list();
        }
    }
    ImGui::End();
}

void SignallingTools::header() {
    const auto* result = build_.result();
    const bool there = result && result->line;
    const auto running_for = std::chrono::steady_clock::now() - began_;
    if (!there && !build_.running()) {
        // Never built: the one thing to do here.
        if (!data_.problem().empty()) look::note(Icon::error, data_.problem().c_str(), look::Tone::bad);
        if (result && !error_.empty()) return nothing_built(*result);
        if (!error_.empty()) look::note(Icon::error, error_.c_str(), look::Tone::bad);
        const float line = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y;
        const auto room = ImGui::GetContentRegionAvail();
        const auto* text = tr("Finds the stations, the routes and the blocks by the track.");
        const float words = std::min(room.x, ImGui::CalcTextSize(text).x);
        const ImGuiStyle& style = ImGui::GetStyle();
        const float wide = look::button_width(Icon::signal, tr("Build the signalling"), {.primary = true});
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, (room.y - line - ImGui::GetTextLineHeightWithSpacing()) * 0.4f));
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (room.x - wide) * 0.5f));
        if (look::button(Icon::signal, tr("Build the signalling"), {.primary = true})) (void)build();
        ImGui::SetCursorPosX(std::max(style.WindowPadding.x, style.WindowPadding.x + (room.x - words) * 0.5f));
        look::hint(text);
        return;
    }
    if (build_.running() && (!there || running_for > std::chrono::milliseconds(700))) {
        static constexpr const char* steps[] = {"The track is being laid out...", "Stations and routes are being found...", "The station's diagram is being drawn..."};
        ImGui::AlignTextToFramePadding();
        look::hint(tr(steps[std::clamp(build_.step(), 0, 2)]));
        ImGui::SameLine();
        if (look::button(Icon::none, tr("Cancel"))) cancel();
        if (!there) return;
        ImGui::SameLine();
    }
    if (!there) return;
    ImGui::AlignTextToFramePadding();
    {
        const look::FontScope bold(look::Font::bold);
        ImGui::TextUnformatted((stations_text(result->stations.size()) + ", " + routes_text(result->routes()) + ", " + questions_text(result->questions.size())).c_str());
    }
    if (!on_ || !error_.empty()) {
        // Left behind by a cancel or a mistake.
        ui::same_line_for(tr("Build the signalling"));
        if (look::button(Icon::refresh, tr("Build the signalling"), {.primary = true})) (void)build();
    }
    if (!error_.empty()) look::note(Icon::error, error_.c_str(), look::Tone::bad);
    if (!data_.problem().empty()) look::note(Icon::error, data_.problem().c_str(), look::Tone::bad);
    if (!last_.empty()) look::note(Icon::warning, last_.c_str());
}

// Built, and no station came of it: what to do about it.
void SignallingTools::nothing_built(const SignallingResult& result) {
    if (!last_.empty()) look::note(Icon::warning, last_.c_str());
    std::vector<const sg::Question*> open;
    for (const auto& q : result.questions)
        if (!answered_.contains(q.key)) open.push_back(&q);
    if (!open.empty()) return question_rows(open, true);
    look::note(Icon::warning, error_.c_str());
    look::hint(tr("Name a station's track along it, as RTS does: a siding «Beryozovo п.1»."));
    if (choose_tool && look::button(Icon::track, tr("Name a track"), {.primary = true})) {
        objects_.placing = TrackPlacing::siding;
        objects_.open_window();
        choose_tool(Tool::track_objects);
    }
    ui::same_line_for(tr("Build the signalling"));
    if (!on_ && look::button(Icon::signal, tr("Build the signalling"))) (void)build();
}

void SignallingTools::list() {
    const auto held = build_.shared();
    const auto& result = *held;
    // The places in the line's order, those that are no station (a stretch, a signal gone) by their questions.
    struct Row {
        std::string name;
        const sg::StationSummary* station = nullptr;
        std::size_t questions = 0;
    };
    std::vector<Row> rows;
    for (const auto& s : result.stations) rows.push_back({s.name, &s, 0});
    std::vector<const sg::Question*> open;
    for (const auto& q : result.questions) {
        if (answered_.contains(q.key)) continue;
        open.push_back(&q);
        auto it = std::find_if(rows.begin(), rows.end(), [&](const Row& r) { return r.station ? r.station->id == q.station : q.station == sg::StationId::none && r.name == q.place; });
        if (it == rows.end()) it = rows.insert(rows.end(), {q.place, nullptr, 0});
        ++it->questions;
    }
    const Row* chosen = nullptr;
    for (const auto& r : rows)
        if (!chosen_.empty() && r.name == chosen_ && !chosen) chosen = &r;
    if (!chosen) chosen_.clear();
    const auto note_of = [](const Row& r) {
        std::string note = r.station ? routes_text(r.station->routes()) : std::string();
        if (r.questions > 0) note += (note.empty() ? "" : ", ") + questions_text(r.questions);
        return note;
    };
    const auto place_row = [&](const Row* r) {
        const auto name = r ? r->name : std::string(tr("All questions"));
        const auto note = r ? note_of(*r) : std::string();
        ImGui::PushID(r ? static_cast<int>(r - rows.data()) + 1 : 0);
        const bool pressed = ImGui::Selectable("##place", r == chosen, ImGuiSelectableFlags_None);
        look::row_text(name.c_str());
        if (!note.empty()) look::row_note(note.c_str(), r->questions > 0 ? look::Tone::warn : look::Tone::neutral);
        ImGui::PopID();
        if (pressed) chosen_ = r ? r->name : std::string(), last_.clear();
        return pressed;
    };
    const auto room = ImGui::GetContentRegionAvail();
    const bool two = room.x >= look::px(620.0f);
    if (two) {
        // The places on the left, the questions of the chosen one on the right.
        if (ImGui::BeginChild("##places", {std::clamp(room.x * 0.32f, look::px(230.0f), look::px(380.0f)), 0.0f}, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar)) {
            (void)place_row(nullptr);
            for (const auto& r : rows) (void)place_row(&r);
        }
        ImGui::EndChild();
        ImGui::SameLine();
    } else {
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##place_list", chosen ? (chosen->name + "  " + note_of(*chosen)).c_str() : tr("All questions"), ImGuiComboFlags_HeightLarge)) {
            (void)place_row(nullptr);
            for (const auto& r : rows) (void)place_row(&r);
            ImGui::EndCombo();
        }
    }
    if (ImGui::BeginChild("##questions", {0.0f, 0.0f})) {
        if (chosen && chosen->station) {
            // «Station Beryozovo: 24 routes, 3 questions», and its lights.
            const auto text = trf("Station %s: %s", chosen->name.c_str(), note_of(*chosen).c_str());
            if (look::button(Icon::light, tr("Check the lights"))) last_ = check_station(chosen->name);
            ui::same_line_if_fits(ImGui::CalcTextSize(text.c_str()).x + look::px(12.0f));
            ImGui::AlignTextToFramePadding();
            const look::FontScope bold(look::Font::bold);
            ui::wrapped_text(text.c_str());
        }
        std::vector<const sg::Question*> theirs;
        for (const auto* q : open)
            if (!chosen || (chosen->station ? q->station == chosen->station->id : q->station == sg::StationId::none && q->place == chosen->name)) theirs.push_back(q);
        if (theirs.empty()) look::note(Icon::check, chosen ? tr("No questions here.") : tr("No questions: everything is clear."), look::Tone::good);
        else question_rows(theirs, !chosen);
        if (!chosen && result.hidden > 0) {
            ImGui::Spacing();
            ImGui::AlignTextToFramePadding();
            look::hint(trf("Set aside: %zu", result.hidden).c_str());
            ui::same_line_for(tr("Ask again"));
            if (look::button(Icon::none, tr("Ask again"), {.quiet = true})) last_ = ask_again();
        }
    }
    ImGui::EndChild();
}

void SignallingTools::question_rows(const std::vector<const sg::Question*>& questions, const bool with_place) {
    const auto held = build_.shared();
    const auto& style = ImGui::GetStyle();
    const auto* const leave = tr("Does not matter");
    std::function<void()> act; // after the rows: an answer changes the list
    // The buttons in their columns, so the eye runs down them; the words have the rest.
    const auto buttons_of = [&](const sg::Question& q) {
        struct Buttons {
            const sg::Answer *first = nullptr, *leave = nullptr;
            std::vector<const sg::Answer*> more;
        } b;
        for (const auto& a : q.answers) {
            if (a.kind == sg::Answer::Kind::leave) b.leave = &a;
            else if (!b.first) b.first = &a;
            else b.more.push_back(&a);
        }
        return b;
    };
    float first_wide = 0.0f, more_wide = 0.0f;
    for (const auto* q : questions) {
        const auto b = buttons_of(*q);
        if (b.first) first_wide = std::max(first_wide, look::button_width(Icon::none, sg::answer_text(*b.first).c_str()));
        if (!b.more.empty()) more_wide = look::button_width(Icon::none, tr("More"), {.menu = true}) + style.ItemSpacing.x;
    }
    const float leave_wide = look::button_width(Icon::none, leave, {.quiet = true}) + style.ItemSpacing.x;
    const float buttons = first_wide + more_wide + leave_wide;
    const float room = ImGui::GetContentRegionAvail().x;
    const bool in_line = room - buttons >= look::px(190.0f);
    // (Not across a wide panel: an answer stays by its question.)
    if (!ImGui::BeginTable("##questions", in_line ? 2 : 1, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_PadOuterX, {std::min(room, look::px(760.0f) + buttons), 0.0f})) return;
    ImGui::TableSetupColumn("##what", ImGuiTableColumnFlags_WidthStretch);
    if (in_line) ImGui::TableSetupColumn("##answers", ImGuiTableColumnFlags_WidthFixed, buttons);
    for (const auto* q : questions) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::PushID(q->key.c_str());
        // What and where: a click takes the camera there.
        const auto text = (with_place ? q->place + ": " : std::string()) + sg::question_text(*q, held->line.get());
        const auto at = ImGui::GetCursorScreenPos();
        const float wide = ImGui::GetContentRegionAvail().x;
        const float icon = ImGui::GetTextLineHeight() + style.ItemInnerSpacing.x;
        const auto size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wide - icon);
        const float high = std::max(size.y + 2.0f * style.FramePadding.y, in_line ? ImGui::GetFrameHeight() : 0.0f);
        if (ImGui::Selectable("##go", false, ImGuiSelectableFlags_None, {0.0f, high})) act = [this, held, q] { last_ = show(*q); };
        const bool hovered = ImGui::IsItemHovered();
        const float top = at.y + (high - size.y) / 2.0f;
        ImGui::GetWindowDrawList()->AddText({at.x, top}, look::u32(q->conflict() ? look::colour::warn : hovered ? look::colour::accent_text : look::colour::text_dim), look::glyph(q->conflict() ? Icon::warning : Icon::pin));
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), ImGui::GetFontSize(), {at.x + icon, top}, ImGui::GetColorU32(ImGuiCol_Text), text.c_str(), nullptr, wide - icon);
        if (in_line) ImGui::TableNextColumn();
        const auto b = buttons_of(*q);
        const auto left = ImGui::GetCursorScreenPos();
        const auto column = [&](const float x) {
            ImGui::SameLine();
            ImGui::SetCursorScreenPos({left.x + x, left.y});
        };
        if (b.first && look::button(Icon::none, sg::answer_text(*b.first).c_str(), {.width = in_line ? first_wide : 0.0f})) act = [this, held, q, a = b.first] { last_ = answer(*q, *a); };
        if (!b.more.empty()) {
            if (in_line) column(first_wide + style.ItemSpacing.x);
            else ui::same_line_if_fits(more_wide);
            if (look::button(Icon::none, tr("More"), {.menu = true})) ImGui::OpenPopup("##more");
            if (ImGui::BeginPopup("##more")) {
                for (const auto* a : b.more)
                    if (ImGui::MenuItem(sg::answer_text(*a).c_str())) act = [this, held, q, a] { last_ = answer(*q, *a); };
                ImGui::EndPopup();
            }
        }
        if (b.leave) {
            if (in_line) column(first_wide + more_wide + style.ItemSpacing.x);
            else if (b.first) ui::same_line_if_fits(leave_wide);
            if (look::button(Icon::none, leave, {.quiet = true})) act = [this, held, q, a = b.leave] { last_ = answer(*q, *a); };
        }
        ImGui::PopID();
    }
    ImGui::EndTable();
    if (act) act();
}

// --- The Inspector ----------------------------------------------------------

void SignallingTools::signal_ui(const ObjectKey& signal) {
    look::section(tr("In the signalling"), Icon::signal);
    const auto held = build_.shared();
    const auto key = data_.key_of(signal.id);
    if (!held || !held->line || !key) {
        look::hint(!key ? tr("Known once the project is built.") : tr("Its purpose is found once the signalling is built."));
        if (key && look::button(Icon::signal, tr("Build the signalling"), {.enabled = !build_.running()})) (void)build();
        return;
    }
    const auto nature = sg::signal_nature(*held->line, *key);
    if (!nature) {
        look::hint(tr("This signal is on no track of the signalling."));
        return;
    }
    // As the author has it now: the line is a moment behind an edit.
    const auto edits = data_.edits();
    const auto edit = edits.signals.find(*key);
    const bool by_hand = edit != edits.signals.end();
    const auto function = by_hand ? sg::main_function(edit->second.set) : nature->derived;
    const auto found = nature->derived ? sg::function_text(nature->derived) : std::string(tr("not found"));
    // (An undo step and the track's own edit are not made in the middle of the Inspector's rows.)
    look::begin_form("##signalling", 0.36f);
    look::form_row(tr("Purpose"), by_hand);
    if (ImGui::BeginCombo("##purpose", !by_hand && !function ? tr("not found") : sg::function_text(function).c_str())) {
        for (const auto kind : kinds)
            if (ImGui::Selectable(sg::function_text(kind).c_str(), function == kind) && function != kind) later_ = [this, signal, kind] { last_ = set_function(signal, std::vector{kind}); };
        if (ImGui::Selectable(sg::function_text(std::nullopt).c_str(), by_hand && !function) && !(by_hand && !function)) later_ = [this, signal] { last_ = set_function(signal, std::vector<sg::SignalKind>{}); };
        ImGui::EndCombo();
    }
    // Where the value comes from, and the way back.
    const auto origin = [&](const char* id, const bool hand, const bool known, const std::string& value, const std::function<void()>& back) {
        look::form_row("");
        if (!hand) return look::hint(known ? tr("found by the map") : tr("by default"));
        look::hint(tr("set by hand"));
        ImGui::PushID(id);
        if (ui::wrapped_button(trf("Take the found one: %s", value.c_str()).c_str())) later_ = back;
        ImGui::PopID();
    };
    if (by_hand || function) origin("purpose", by_hand, true, found, [this, signal] { last_ = set_function(signal, std::nullopt); });
    if (nature->stretch != sg::StretchId::none && ix(nature->stretch) < held->line->report.stretch_natures.size()) {
        const auto& n = held->line->report.stretch_natures[ix(nature->stretch)];
        const auto& name = held->line->infra->at(nature->stretch).name;
        const auto it = std::find_if(edits.stretches.begin(), edits.stretches.end(), [&](const auto& s) { return s.first == name || (!n.author_name.empty() && s.first == n.author_name); });
        const bool hand = it != edits.stretches.end() && it->second.block.has_value();
        const auto block = hand ? it->second.block->set : n.block;
        look::form_row(tr("The stretch"));
        ui::wrapped_text(name.c_str());
        look::form_row(tr("Its block"), hand);
        if (ImGui::BeginCombo("##block", sg::block_text(block).c_str())) {
            for (const auto b : blocks)
                if (ImGui::Selectable(sg::block_text(b).c_str(), block == b) && block != b) later_ = [this, stretch = nature->stretch, b] { last_ = set_block(stretch, b); };
            ImGui::EndCombo();
        }
        origin("block", hand, n.block_known, sg::block_text(n.block), [this, stretch = nature->stretch] { last_ = set_block(stretch, std::nullopt); });
        // Which way its tracks run: where there is more than one.
        const bool way_by_hand = it != edits.stretches.end() && it->second.one_way.has_value();
        if (way_by_hand || held->line->infra->at(nature->stretch).tracks.size() > 1) {
            const bool one_way = way_by_hand && it->second.one_way->set;
            look::form_row(tr("Trains on a track"), way_by_hand);
            if (ImGui::BeginCombo("##one_way", one_way ? tr("One way") : tr("Both ways"))) {
                for (const bool way : {false, true})
                    if (ImGui::Selectable(way ? tr("One way") : tr("Both ways"), one_way == way) && one_way != way) later_ = [this, stretch = nature->stretch, way] { last_ = set_one_way(stretch, way); };
                ImGui::EndCombo();
            }
            origin("one_way", way_by_hand, false, tr("Both ways"), [this, stretch = nature->stretch] { last_ = set_one_way(stretch, std::nullopt); });
        }
    }
    look::end_form();
    if (nature->conflict) look::note(Icon::warning, trf("The map has changed: it now says «%s»", found.c_str()).c_str());
    if (!last_.empty()) look::note(Icon::warning, last_.c_str());
}

void SignallingTools::inspector_ui(const ObjectKey& signal) {
    const auto* object = frame_.world ? frame_.world->find(signal) : nullptr;
    const auto* component = object ? object->get<track::TrackSignal>() : nullptr;
    if (!component) return;
    look::begin_form("##letters", 0.36f);
    for (const bool back : {false, true}) {
        if (std::none_of(component->heads.begin(), component->heads.end(), [&](const track::SignalHead& h) { return h.backward == back; })) continue;
        look::form_row(back ? tr("Letter, the other way") : tr("Letter"));
        const auto now = objects_.signal_unit(signal, back).name.value_or(std::string());
        const bool mine = letter_ && letter_->signal == signal && letter_->back == back;
        char text[96];
        std::snprintf(text, sizeof text, "%s", mine ? letter_->text.c_str() : now.c_str());
        ImGui::PushID(back);
        const bool entered = ImGui::InputTextWithHint("##letter", tr("none"), text, sizeof text, ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        const bool active = ImGui::IsItemActive();
        ImGui::PopID();
        if (entered || (mine && !active)) {
            letter_.reset();
            if (now != text) later_ = [this, signal, back, given = std::string(text)] { last_ = objects_.set_signal_name(signal, back, given); };
        } else if (active) {
            letter_ = Letter{signal, back, text};
        }
    }
    look::end_form();
    signal_ui(signal);
}

// --- MCP --------------------------------------------------------------------

json5::Value SignallingTools::json_of(const sg::Question& q, const SignallingResult& result) const {
    std::vector<std::pair<std::string, json5::Value>> members{{"key", mcp::string_value(q.key)},
                                                              {"kind", mcp::string_value(sg::question_word(q.kind))},
                                                              {"place", mcp::string_value(q.place)},
                                                              {"text", mcp::string_value(sg::question_text(q, result.line.get()))}};
    if (!q.name.empty()) members.emplace_back("name", mcp::string_value(q.name));
    if (q.signal >= 0 && static_cast<std::size_t>(q.signal) < result.objects.size() && result.objects[static_cast<std::size_t>(q.signal)])
        members.emplace_back("id", mcp::number_value(static_cast<double>(result.objects[static_cast<std::size_t>(q.signal)])));
    if (const auto at = place_of(q.node, q.offset)) members.emplace_back("at", mcp::object_value({{"x", mcp::number_value(at->x)}, {"y", mcp::number_value(at->y)}, {"z", mcp::number_value(at->z)}}));
    std::vector<json5::Value> answers;
    for (const auto& a : q.answers) answers.push_back(mcp::string_value(sg::answer_text(a)));
    members.emplace_back("answers", mcp::array_value(std::move(answers)));
    return mcp::object_value(std::move(members));
}

void SignallingTools::add_tools(mcp::Endpoint& endpoint) {
    using mcp::enum_schema;
    using mcp::object_schema;
    using mcp::typed_schema;
    const auto text_of = [](const json5::Value* v) { return v && v->is_string() ? v->string : std::string(); };
    const auto written = [](json5::Value value) { return mcp::text_result(json5::write(value, {.strict = true})); };
    // `then` once the signalling is of the track as it is now (built first where it was not).
    const auto when_built = [this](const mcp::Reply& reply, std::function<void(const SignallingResult&)> then, const bool without_line = false) {
        if (!fresh() || !error_.empty())
            if (!build_.running() || asked_ != now())
                if (const auto why = build(); !why.empty()) return reply(mcp::text_result(why, true));
        replies_.push_back([this, reply, then = std::move(then), without_line, root = root_] {
            if (root != root_) return reply(mcp::text_result("the project was closed", true)), true;
            if (build_.running()) return false;
            if (!on_) return reply(mcp::text_result(error_.empty() ? "cancelled" : error_, true)), true;
            if (!fresh()) return false; // it changed meanwhile: built again by itself
            const auto held = build_.shared();
            if (!held->line && (!without_line || held->questions.empty())) return reply(mcp::text_result(held->error, true)), true;
            then(*held);
            return true;
        });
    };
    const auto ready = [this](const mcp::Reply& reply) {
        const auto* world = frame_.world;
        if (!world || !world->active()) reply(mcp::text_result("the live world is off: open the project whose built route the game shows", true));
        else if (world->stepping()) reply(mcp::text_result("a gesture is under way in the editor: try again", true));
        else return true;
        return false;
    };
    const auto did = [this](const std::function<std::string()>& what) {
        frame_.world->set_step_prefix("MCP: ");
        auto why = what();
        frame_.world->set_step_prefix({});
        return why;
    };
    endpoint.add_tool({
        .name = "signalling_build",
        .title = "Build the signalling",
        .description = "The interlocking of the map (docs/editor.md, \"Signalling\") made of the track as it is now, as the server makes it: the "
                       "stations with their routes counted (trains in, trains out, shunting; left_out: ways found and not kept) and the "
                       "number of questions openRTS has (signalling_questions). Answers once it is built; after that it follows the "
                       "track by itself. Nothing of the map changes.",
        .input_schema = object_schema({}),
        .call =
            [=, this](const json5::Value&, const mcp::Reply& reply) {
                if (!ready(reply)) return;
                when_built(reply, [=, this](const SignallingResult& r) {
                    std::vector<json5::Value> stations;
                    for (const auto& s : r.stations)
                        stations.push_back(mcp::object_value({{"name", mcp::string_value(s.name)},
                                                              {"routes", mcp::number_value(static_cast<double>(s.routes()))},
                                                              {"trains_in", mcp::number_value(static_cast<double>(s.receptions))},
                                                              {"trains_out", mcp::number_value(static_cast<double>(s.departures))},
                                                              {"shunting", mcp::number_value(static_cast<double>(s.shunting))},
                                                              {"left_out", mcp::number_value(static_cast<double>(s.left_out))},
                                                              {"questions", mcp::number_value(static_cast<double>(s.questions))}}));
                    std::vector<json5::Value> stretches;
                    for (std::size_t i = 0; i < r.line->infra->stretches.size() && i < r.line->report.stretch_natures.size(); ++i)
                        stretches.push_back(mcp::object_value({{"name", mcp::string_value(r.line->infra->stretches[i].name)},
                                                               {"tracks", mcp::number_value(static_cast<double>(r.line->infra->stretches[i].tracks.size()))},
                                                               {"block", mcp::string_value(block_words[static_cast<std::size_t>(r.line->report.stretch_natures[i].block_now())])}}));
                    reply(written(mcp::object_value({{"stations", mcp::array_value(std::move(stations))},
                                                     {"stretches", mcp::array_value(std::move(stretches))},
                                                     {"routes", mcp::number_value(static_cast<double>(r.routes()))},
                                                     {"questions", mcp::number_value(static_cast<double>(r.questions.size()))},
                                                     {"set_aside", mcp::number_value(static_cast<double>(r.hidden))},
                                                     {"seconds", mcp::number_value(r.seconds)}})));
                });
            },
    });
    endpoint.add_tool({
        .name = "signalling_questions",
        .title = "The signalling's questions",
        .description = "What openRTS cannot tell by the track and the signals alone, a line each: key, kind, the place (a station, a stretch), the "
                       "words, the signal's id in the track scene, the point, the answers (the first is the one proposed; signalling_answer "
                       "takes one). place: of this one alone; offset, limit (up to 500, default 100); go_to: a key, the camera taken there "
                       "and its signal chosen. The signalling is built first where it was not.",
        .input_schema = object_schema({{"place", typed_schema("string", "A station's or a stretch's name.")},
                                       {"offset", typed_schema("integer", "The first (0 default).")},
                                       {"limit", typed_schema("integer", "How many (1..500, default 100).")},
                                       {"go_to", typed_schema("string", "A question's key.")}}),
        .call =
            [=, this](const json5::Value& args, const mcp::Reply& reply) {
                if (!ready(reply)) return;
                const auto place = text_of(args.find("place")), go_to = text_of(args.find("go_to"));
                const auto offset = static_cast<std::size_t>(std::max(0.0, number_of(args.find("offset"), 0.0)));
                const auto limit = static_cast<std::size_t>(std::clamp(number_of(args.find("limit"), 100.0), 1.0, 500.0));
                when_built(reply, [=, this](const SignallingResult& r) {
                    if (!go_to.empty()) {
                        const auto it = std::find_if(r.questions.begin(), r.questions.end(), [&](const auto& q) { return q.key == go_to; });
                        if (it == r.questions.end()) return reply(mcp::text_result("no such question: " + go_to, true));
                        if (const auto why = show(*it); !why.empty()) return reply(mcp::text_result(why, true));
                    }
                    std::vector<json5::Value> list;
                    std::size_t count = 0;
                    for (const auto& q : r.questions) {
                        if (!place.empty() && q.place != place) continue;
                        if (count++ >= offset && list.size() < limit) list.push_back(json_of(q, r));
                    }
                    reply(written(mcp::object_value({{"count", mcp::number_value(static_cast<double>(count))},
                                                     {"set_aside", mcp::number_value(static_cast<double>(r.hidden))},
                                                     {"questions", mcp::array_value(std::move(list))}})));
                }, true);
            },
    });
    endpoint.add_tool({
        .name = "signalling_answer",
        .title = "Answer a question of the signalling",
        .description = "A question's answer by its number (0, the default: the proposed one; the last of most is \"does not matter\": not asked "
                       "again), one step of the undo: a letter and a track's number go onto the map, the rest into the project's "
                       "signalling.json5 with the next save. ask_again: true: the questions set aside are asked again.",
        .input_schema = object_schema({{"key", typed_schema("string", "The question's key (signalling_questions).")},
                                       {"answer", typed_schema("integer", "The answer's number (0 default).")},
                                       {"ask_again", typed_schema("boolean", "Ask those set aside again.")}}),
        .changes = true,
        .call =
            [=, this](const json5::Value& args, const mcp::Reply& reply) {
                if (!ready(reply)) return;
                if (bool_of(args.find("ask_again"), false)) {
                    const auto why = did([&] { return ask_again(); });
                    return reply(mcp::text_result(why.empty() ? "asked again" : why, !why.empty()));
                }
                const auto key = text_of(args.find("key"));
                const double number = number_of(args.find("answer"), 0.0);
                when_built(reply, [=, this](const SignallingResult& r) {
                    const auto it = std::find_if(r.questions.begin(), r.questions.end(), [&](const auto& q) { return q.key == key; });
                    if (it == r.questions.end()) return reply(mcp::text_result("no such question: " + key, true));
                    if (number < 0.0 || number >= static_cast<double>(it->answers.size())) return reply(mcp::text_result("answer: 0.." + std::to_string(it->answers.size() - 1), true));
                    const auto& a = it->answers[static_cast<std::size_t>(number)];
                    const auto why = did([&] { return answer(*it, a); });
                    reply(mcp::text_result(why.empty() ? sg::answer_text(a) : why, !why.empty()));
                }, true);
            },
    });
    std::vector<std::string> functions(std::begin(kind_words), std::end(kind_words)), block_types(std::begin(block_words), std::end(block_words));
    functions.insert(functions.end(), {"none", "found"});
    block_types.emplace_back("found");
    endpoint.add_tool({
        .name = "signalling_edit",
        .title = "A signal's letter and purpose, a stretch's block",
        .description = "Of a signal of the track scene (id): what it is for as openRTS found it and as the author set it; purpose sets it "
                       "(none: it is not in the signalling; found: back to what openRTS finds), letter its letter on the map. Of a stretch (its "
                       "name, or a signal's of it): block, how its trains are kept apart (ab3, ab4: automatic block of three or four aspects; "
                       "also: by the cab signal alone; pab: semi-automatic; found); one_way: each of its tracks is for one way (yes, no, "
                       "found). A step of the undo each, written into the project's signalling.json5 with the next save (a letter: into "
                       "the track scene). Answers what it is after that.",
        .input_schema = object_schema({{"id", typed_schema("integer", "The signal's id in the track scene.")},
                                       {"stretch", typed_schema("string", "A stretch's name (signalling_build).")},
                                       {"purpose", enum_schema(functions, "What the signal is for.")},
                                       {"letter", typed_schema("string", "The signal's letter (empty: none).")},
                                       {"block", enum_schema(block_types, "The stretch's block.")},
                                       {"one_way", enum_schema({"yes", "no", "found"}, "Each track of the stretch for one way.")}}),
        .changes = true,
        .call =
            [=, this](const json5::Value& args, const mcp::Reply& reply) {
                if (!ready(reply)) return;
                const auto id = static_cast<scene::ObjectId>(std::max(0.0, number_of(args.find("id"), 0.0)));
                const auto stretch = text_of(args.find("stretch")), purpose = text_of(args.find("purpose")), block = text_of(args.find("block")), one_way = text_of(args.find("one_way"));
                const auto letter = args.find("letter") ? std::optional(text_of(args.find("letter"))) : std::nullopt;
                // Set over the signalling as it is, answered by the one built after it.
                const auto say = [=, this](const SignallingResult& r) {
                    std::vector<std::pair<std::string, json5::Value>> members;
                    const auto key = id ? data_.key_of(id) : std::nullopt;
                    const auto nature = key ? sg::signal_nature(*r.line, *key) : std::nullopt;
                    auto of = nature ? nature->stretch : sg::StretchId::none;
                    if (nature) {
                        members.emplace_back("letter", mcp::string_value(nature->letter));
                        members.emplace_back("purpose", mcp::string_value(function_word(nature->function)));
                        members.emplace_back("found", mcp::string_value(function_word(nature->derived)));
                        members.emplace_back("by_hand", mcp::boolean_value(nature->by_hand));
                        members.emplace_back("conflict", mcp::boolean_value(nature->conflict));
                    }
                    for (std::size_t i = 0; i < r.line->infra->stretches.size(); ++i)
                        if (!stretch.empty() && r.line->infra->stretches[i].name == stretch) of = static_cast<sg::StretchId>(i);
                    if (of != sg::StretchId::none && ix(of) < r.line->report.stretch_natures.size()) {
                        const auto& n = r.line->report.stretch_natures[ix(of)];
                        members.emplace_back("stretch", mcp::string_value(r.line->infra->at(of).name));
                        members.emplace_back("block", mcp::string_value(block_words[static_cast<std::size_t>(n.block_now())]));
                        members.emplace_back("block_found", mcp::string_value(block_words[static_cast<std::size_t>(n.block)]));
                        members.emplace_back("block_origin", mcp::string_value(n.block_edit && !n.block_conflict ? "by hand" : n.block_known ? "found" : "default"));
                        members.emplace_back("one_way", mcp::boolean_value(n.one_way_now()));
                    }
                    reply(written(mcp::object_value(std::move(members))));
                };
                when_built(reply, [=, this](const SignallingResult& r) {
                    const auto key = id ? data_.key_of(id) : std::nullopt;
                    const auto nature = key ? sg::signal_nature(*r.line, *key) : std::nullopt;
                    if (id && !nature) return reply(mcp::text_result("no signal of the signalling has the id " + std::to_string(id), true));
                    auto of = nature ? nature->stretch : sg::StretchId::none;
                    for (std::size_t i = 0; i < r.line->infra->stretches.size(); ++i)
                        if (!stretch.empty() && r.line->infra->stretches[i].name == stretch) of = static_cast<sg::StretchId>(i);
                    if (!stretch.empty() && (of == sg::StretchId::none || r.line->infra->at(of).name != stretch)) return reply(mcp::text_result("no such stretch: " + stretch, true));
                    if (!id && stretch.empty()) return reply(mcp::text_result("id: a signal's, or stretch: a name", true));
                    const auto why = did([&]() -> std::string {
                        if (!purpose.empty()) {
                            if (!id) return "purpose: of a signal (id)";
                            std::optional<std::vector<sg::SignalKind>> functions;
                            if (purpose != "found") functions.emplace();
                            for (std::size_t i = 0; i < std::size(kinds); ++i)
                                if (purpose == kind_words[i]) functions = std::vector{kinds[i]};
                            if (auto error = set_function({SceneKey::track_scene(), id}, functions); !error.empty()) return error;
                        }
                        if (letter) {
                            if (!id) return "letter: of a signal (id)";
                            if (auto error = objects_.set_signal_name({SceneKey::track_scene(), id}, false, *letter); !error.empty()) return error;
                        }
                        if (!one_way.empty())
                            if (auto error = set_one_way(of, one_way == "found" ? std::nullopt : std::optional(one_way == "yes")); !error.empty()) return error;
                        if (!block.empty()) {
                            std::optional<sg::BlockType> type;
                            for (std::size_t i = 0; i < std::size(blocks); ++i)
                                if (block == block_words[i]) type = blocks[i];
                            return set_block(of, type);
                        }
                        return {};
                    });
                    if (!why.empty()) return reply(mcp::text_result(why, true));
                    if (fresh()) return say(r);
                    replies_after_.push_back([=, this] { when_built(reply, say); });
                });
            },
    });
    endpoint.add_tool({
        .name = "signalling_check",
        .title = "Check a station's lights",
        .description = "A station tried out as the game's interlocking has it, alone: signal, its letter; to, the track or the station its train "
                       "goes to (one of `ends`, or none: the signal as it stands); ahead 0..3, how many blocks are free past it. The masts of "
                       "the map burn as in the game till stop: true. Answers what the signal shows (aspect), the lamps on its mast, why, "
                       "and where a route leads from it (ends). Without a signal: the station's signals.",
        .input_schema = object_schema({{"station", typed_schema("string", "The station's name.")},
                                       {"signal", typed_schema("string", "The signal's letter.")},
                                       {"to", typed_schema("string", "Where its train goes: one of ends.")},
                                       {"ahead", typed_schema("integer", "Free blocks past it, 0..3 (1 default).")},
                                       {"stop", typed_schema("boolean", "The check ends, the game's own lights come back.")}}),
        .call =
            [=, this](const json5::Value& args, const mcp::Reply& reply) {
                if (!ready(reply)) return;
                if (bool_of(args.find("stop"), false)) {
                    check_.stop();
                    return reply(mcp::text_result("stopped"));
                }
                const auto station = text_of(args.find("station")), letter = text_of(args.find("signal")), to = text_of(args.find("to"));
                const int ahead = static_cast<int>(number_of(args.find("ahead"), 1.0));
                when_built(reply, [=, this](const SignallingResult& r) {
                    // (No station said: the one checked.)
                    if (!station.empty())
                        if (const auto why = check_station(station); !why.empty()) return reply(mcp::text_result(why, true));
                    if (!check_.on()) return reply(mcp::text_result("station: one of signalling_build's", true));
                    open_ = true;
                    const auto say = [=, this](const SignallingResult&) {
                        if (!check_.ready()) check_.update(frame_, build_.shared());
                        const auto* trial = check_.trial();
                        if (!trial) return reply(mcp::text_result("the station cannot be tried out", true));
                        const auto& in = *trial->line().infra;
                        std::vector<std::pair<std::string, json5::Value>> members;
                        if (letter.empty()) {
                            std::vector<json5::Value> list;
                            for (std::size_t i = 0; i < in.signals.size(); ++i)
                                if (in.signals[i].station != sg::StationId::none && key_of(in.signals[i].station) == check_.station()) list.push_back(mcp::string_value(in.signals[i].name));
                            members.emplace_back("signals", mcp::array_value(std::move(list)));
                            if (!check_.note().empty()) members.emplace_back("note", mcp::string_value(check_.note()));
                            return reply(written(mcp::object_value(std::move(members))));
                        }
                        const auto start = check_.signal(letter);
                        if (start == sg::SignalId::none) return reply(mcp::text_result("no such signal: " + letter, true));
                        check_.look(start);
                        check_.set_ahead(ahead);
                        const auto ends = trial->ends(start);
                        if (!to.empty()) {
                            const auto it = std::find_if(ends.begin(), ends.end(), [&](const auto& e) { return e.name == to; });
                            if (it == ends.end()) return reply(mcp::text_result("no route from " + letter + " to " + to, true));
                            if (const auto why = check_.set(it->route); !why.empty()) return reply(mcp::text_result(why, true));
                        }
                        const auto shown = trial->world() ? trial->world()->state().signals[ix(start)].shown : sg::Aspect::red;
                        members.emplace_back("signal", mcp::string_value(in.at(start).name));
                        members.emplace_back("aspect", mcp::string_value(sg::aspect_text(shown)));
                        members.emplace_back("lamps", mcp::string_value(check_.lamps(start)));
                        members.emplace_back("why", mcp::string_value(trial->why(start)));
                        members.emplace_back("most_ahead", mcp::number_value(trial->most_ahead()));
                        std::vector<json5::Value> list;
                        for (const auto& e : ends) list.push_back(mcp::object_value({{"to", mcp::string_value(e.name)}, {"shunting", mcp::boolean_value(e.kind == sg::RouteKind::shunting)}}));
                        members.emplace_back("ends", mcp::array_value(std::move(list)));
                        if (!check_.note().empty()) members.emplace_back("note", mcp::string_value(check_.note()));
                        reply(written(mcp::object_value(std::move(members))));
                    };
                    if (fresh()) return say(r);
                    replies_after_.push_back([=, this] { when_built(reply, say); });
                });
            },
    });
}

} // namespace openrts::editor
