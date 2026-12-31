// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The САВПЭ timetable maker's window (docs/savpe.md, stage 4) in an ImGui of
// the test's own, with no window and no graphics: the doors' order and the
// route's voice chosen by the mouse, kept for the next trains till the
// program ends, saved with the train's timetable (testers 2026-12-27);
// nothing past the window's edge, narrow too.
//
// `--pictures <folder>`: instead of the test, PNGs of the window in Russian,
// wide and narrow: how it looks, nothing of the desktop touched.

#include "imgui_picture.hpp"
#include "savpe_maker.hpp"

#include <openrts/simulation/savpe.hpp>
#include <openrts/simulation/savpe_timetable.hpp>
#include <openrts/ui/fonts.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace simulation = openrts::simulation;
using openrts::viewer::SavpeMaker;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

constexpr const char* doors_label = "«Двери закрываются» before the next stop##savpe_doors";
constexpr const char* arrival_label = "Arriving, the next stop is not announced##savpe_arrival";
constexpr const char* terminus_label = "«Перед конечной» 200 m ahead##savpe_terminus";
constexpr const char* voice_label = "Voice##savpe_voice";

struct Ui {
    SavpeMaker maker;
    std::optional<simulation::SavpeTimetable> made;
    ImVec2 size{760.0f, 780.0f};

    void step(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            auto& io = ImGui::GetIO();
            io.DisplaySize = size;
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            if (auto timetable = maker.draw()) made = std::move(timetable);
            ImGui::SetWindowPos("###savpe_maker", {0.0f, 0.0f});
            ImGui::SetWindowSize("###savpe_maker", size);
            ImGui::Render();
        }
    }
    void move(const ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        step();
    }
    void click(const ImVec2 at) {
        move(at);
        for (const bool down : {true, false}) {
            ImGui::GetIO().AddMouseButtonEvent(0, down);
            step();
        }
        step(2);
    }
    [[nodiscard]] static ImGuiWindow* window() { return ImGui::FindWindowByName("###savpe_maker"); }
    [[nodiscard]] static ImGuiWindow* popup() {
        for (auto* w : ImGui::GetCurrentContext()->Windows)
            if (w->WasActive && (w->Flags & ImGuiWindowFlags_Popup)) return w;
        return nullptr;
    }
    // Where the item lies: the mouse moved down at `x` until ImGui says it is over it.
    [[nodiscard]] std::optional<ImVec2> find(const ImGuiWindow* in, const ImGuiID id, const float x = 20.0f) {
        if (!in) return std::nullopt;
        const auto rect = in->InnerRect;
        for (float y = rect.Min.y + 2.0f; y < rect.Max.y; y += 4.0f) {
            move({rect.Min.x + x, y});
            const auto* context = ImGui::GetCurrentContext();
            if (context->HoveredId == id || context->HoveredIdPreviousFrame == id) return ImVec2{rect.Min.x + x, y + 2.0f};
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<ImVec2> doors() { return find(window(), ImHashStr("##box", 0, ImHashStr(doors_label, 0, window()->ID)), 16.0f); }
    [[nodiscard]] std::optional<ImVec2> arrival() { return find(window(), ImHashStr("##box", 0, ImHashStr(arrival_label, 0, window()->ID)), 16.0f); }
    [[nodiscard]] std::optional<ImVec2> terminus() { return find(window(), ImHashStr("##box", 0, ImHashStr(terminus_label, 0, window()->ID)), 16.0f); }
    [[nodiscard]] std::optional<ImVec2> voice() { return find(window(), ImHashStr(voice_label, 0, window()->ID)); }
    // The voice's list opened, its row `index` clicked.
    bool choose(const int index, const char* shown) {
        const auto combo = voice();
        if (!combo) return false;
        click(*combo);
        const auto* list = popup();
        const auto row = find(list, list ? ImHashStr(shown, 0, ImHashData(&index, sizeof index, list->ID)) : 0);
        if (row) click(*row);
        return row.has_value();
    }
};

simulation::SavpeVoiceChoice voice(std::string name, std::vector<std::uint8_t> says, std::vector<std::uint8_t> fixed) {
    return {.name = std::move(name), .says = std::move(says), .fixed = std::move(fixed)};
}

SavpeMaker::Source source(const fs::path& file, const std::string& path = "Краснодар-1 - Тимашевская-1.pat") {
    SavpeMaker::Source out;
    out.path = path;
    const std::pair<const char*, bool> stops[] = {{"Краснодар-1", true}, {"о.п. МЖК", false}, {"о.п. Сады", false}, {"Витаминкомбинат", true}, {"Тимашевская-1", true}};
    for (std::size_t i = 0; i < std::size(stops); ++i) {
        simulation::SavpeStop s;
        s.name = stops[i].first;
        s.station = stops[i].second;
        s.km = 1515.0f - 5.0f * static_cast<float>(i);
        out.stops.push_back(std::move(s));
        out.along.push_back(500.0 + 5000.0 * static_cast<double>(i));
    }
    out.limits.posts = {{0.0, 20.0f}};
    out.train_length = 220.0;
    out.clock = 12.0 * 3600.0 - 30.0;
    out.voices = "Голоса: остановок 5 из 5 (линия 29 установленной САВПЭ: 0, свои: 5).";
    out.voice_choices = {voice("", {1, 1, 1, 1, 1}, {0, 0, 1, 0, 0}), voice("voice1", {0, 1, 0, 1, 0}, {0, 0, 1, 0, 0}),
                         voice("Женский голос", {1, 1, 1, 1, 1}, {0, 0, 0, 0, 0})};
    out.file = file;
    return out;
}

// The window's content within its edges, whatever is wrapped in it.
bool within(const char* what) {
    const auto* w = Ui::window();
    const float right = w->ContentSize.x + w->WindowPadding.x * 2.0f;
    if (right <= w->Size.x + 0.5f) return true;
    std::cerr << what << ": " << right << " of " << w->Size.x << " px\n";
    return false;
}

void make_context(const bool with_fonts) {
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    if (with_fonts) openrts::ui::load_fonts();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
}

int pictures(const fs::path& folder) {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
    make_context(true);
    fs::create_directories(folder);
    for (const auto size : {ImVec2{700.0f, 680.0f}, ImVec2{360.0f, 820.0f}}) {
        const auto name = "savpe_maker_" + std::to_string(static_cast<int>(size.x)) + "_";
        const auto picture = [&](Ui& ui, const char* what) {
            ui.step(2);
            if (!openrts::tests::write_imgui_picture(folder / (name + what + ".png"))) std::cerr << "not written: " << what << '\n';
        };
        auto from = source(folder / "none.txt");
        Ui ui;
        ui.size = size;
        ui.maker.open(from, nullptr);
        picture(ui, "usual");
        auto now = simulation::savpe_new_timetable(from.stops);
        now.path = from.path;
        now.number = 6101;
        now.voice = "voice1";
        now.doors_first = true;
        ui.maker.open(from, &now);
        picture(ui, "chosen");
        const auto* window = Ui::window();
        if (const auto combo = ui.find(window, ImHashStr(openrts::ui::tr(voice_label), 0, window->ID))) ui.click(*combo);
        picture(ui, "list");
        ui.click({size.x - 10.0f, size.y - 40.0f}); // the list closed
    }
    ImGui::DestroyContext();
    return 0;
}

} // namespace

int main(const int argc, char** argv) {
    if (argc >= 3 && std::string_view(argv[1]) == "--pictures") return pictures(argv[2]);
    const auto root = fs::temp_directory_path() / "openrts_savpe_maker_test";
    std::error_code error;
    fs::remove_all(root, error);
    const auto file = root / "savpe" / "Kuban_RTS.txt";
    make_context(false);
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::english);
    {
        Ui ui;
        ui.maker.open(source(file), nullptr);
        ui.step(3);
        check(ui.maker.draft().voice.empty() && !ui.maker.draft().doors_first, "opened first: the main voice, the usual order");
        const auto doors = ui.doors();
        check(doors.has_value() && ui.voice().has_value(), "the tick and the voices' list in the window");
        if (doors) ui.click(*doors);
        check(ui.maker.draft().doors_first && ui.maker.draft().voice.empty(), "ticked: the doors first");
        check(ui.choose(1, "voice1") && ui.maker.draft().voice == "voice1" && ui.maker.draft().doors_first, "a voice from the list: " + ui.maker.draft().voice);

        // The next trains: as chosen, whatever the timetable the train goes by.
        ui.maker.open(source(file, "Тимашевская-1 - Краснодар-1.pat"), nullptr);
        ui.step(2);
        check(ui.maker.draft().voice == "voice1" && ui.maker.draft().doors_first, "another path: as chosen");
        auto saved = simulation::savpe_new_timetable(source(file).stops);
        saved.path = source(file).path;
        saved.number = 6102;
        ui.maker.open(source(file), &saved);
        ui.step(2);
        check(ui.maker.draft().number == 6102 && ui.maker.draft().voice == "voice1" && ui.maker.draft().doors_first, "over a timetable saved before the choice");
        // A route without this voice: its main one, with no list; the choice kept.
        auto other = source(file);
        other.voice_choices.resize(1);
        ui.maker.open(other, nullptr);
        ui.step(2);
        check(ui.maker.draft().voice.empty() && ui.maker.draft().doors_first && !ui.voice() && ui.doors(), "a route with one voice: no list, its main voice");
        auto same = source(file);
        same.voice_choices[1].name = "VOICE1";
        ui.maker.open(same, nullptr);
        ui.step(2);
        check(ui.maker.draft().voice == "VOICE1", "a route that has it, in any case: chosen again, its folder's own name");
        // Coaches with no САВПЭ: nothing is announced, nothing to choose.
        auto coaches = source(file);
        coaches.passenger = true;
        coaches.voices.clear();
        ui.maker.open(coaches, nullptr);
        ui.step(2);
        check(!ui.doors() && !ui.voice() && ui.maker.draft().voice.empty() && !ui.maker.draft().doors_first, "a passenger train without a САВПЭ: neither");

        // Saved with the train; the other trains of the file as they are.
        ui.maker.open(source(file), &saved);
        ui.step(2);
        const auto make = ui.find(Ui::window(), ImHashStr("Make the timetable##savpe", 0, Ui::window()->ID));
        check(make.has_value(), "the button");
        if (make) ui.click(*make);
        check(ui.made && ui.made->number == 6102 && ui.made->voice == "voice1" && ui.made->doors_first, "given to the game with them");
        // Changed back: the usual ones are a choice too.
        saved.number = 6104;
        ui.maker.open(source(file), &saved);
        ui.step(2);
        check(ui.choose(0, "Main##savpe_voice"), "the main voice from the list");
        if (const auto again = ui.doors()) ui.click(*again);
        check(ui.maker.draft().voice.empty() && !ui.maker.draft().doors_first, "the usual ones chosen back");
        if (const auto button = ui.find(Ui::window(), ImHashStr("Make the timetable##savpe", 0, Ui::window()->ID))) ui.click(*button);
        const auto written = openrts::viewer::load_savpe_timetables(file);
        const auto of = [&](const std::uint32_t number) {
            return std::find_if(written.begin(), written.end(), [&](const auto& t) { return t.number == number; });
        };
        check(written.size() == 2 && of(6102) != written.end() && of(6102)->voice == "voice1" && of(6102)->doors_first && of(6104) != written.end() &&
                  of(6104)->voice.empty() && !of(6104)->doors_first,
              "each train of the file its own voice and order");
        if (of(6102) != written.end()) {
            ui.maker.open(source(file), &*of(6102));
            check(ui.maker.draft().voice.empty() && !ui.maker.draft().doors_first, "the last choice before the saved one's");
        }

        // The game started anew: the usual ones; a train going by a saved
        // timetable, that one's, so that made again it is announced as before.
        SavpeMaker fresh;
        fresh.open(source(file), nullptr);
        check(fresh.draft().voice.empty() && !fresh.draft().doors_first, "started anew: the main voice, the usual order");
        if (of(6102) != written.end()) {
            fresh.open(source(file), &*of(6102));
            check(fresh.draft().voice == "voice1" && fresh.draft().doors_first, "started anew by a saved timetable: its own");
            fresh.open(source(file, "другой.pat"), &*of(6102));
            check(fresh.draft().voice.empty() && !fresh.draft().doors_first, "but not for another path: that was no choice");
        }
        // Unless the choice was kept in the settings (testers 2026-12-28).
        check(ui.maker.settings_changed() && !ui.maker.settings_changed(), "a choice made: to be kept, told once");
        const auto kept = ui.maker.settings();
        check(kept.voice == std::string() && kept.doors_first == false && !kept.terminus_ahead && !kept.strict && !kept.express, "what was chosen, no more");
    }
    {
        Ui ui;
        ui.maker.open(source(file), nullptr);
        ui.step(3);
        check(ui.maker.draft().terminus_ahead && ui.maker.draft().strict && !ui.maker.settings_changed(), "opened first: the last stop ahead, strict");
        const auto terminus = ui.terminus();
        check(terminus.has_value(), "the last stop's tick");
        if (terminus) ui.click(*terminus);
        check(!ui.maker.draft().terminus_ahead && ui.maker.settings_changed() && ui.maker.settings().terminus_ahead == false, "unticked: not ahead, kept");
        // Arriving without the next stop (testers 2026-12-28): off until ticked, kept, in the timetable made.
        check(!ui.maker.draft().arrival_alone && !ui.maker.settings().arrival_alone, "arriving: the next stop announced");
        const auto arrival = ui.arrival();
        check(arrival.has_value(), "its tick");
        if (arrival) ui.click(*arrival);
        check(ui.maker.draft().arrival_alone && ui.maker.settings_changed() && ui.maker.settings().arrival_alone == true, "ticked: not announced, kept");
        ui.maker.open(source(file, "другой.pat"), nullptr);
        ui.step(2);
        check(ui.maker.draft().arrival_alone, "another path: as chosen");
        // The next start of the game with these settings.
        SavpeMaker next;
        next.set_settings({.voice = "Женский голос", .doors_first = true, .arrival_alone = true, .terminus_ahead = false, .strict = false, .express = true});
        next.open(source(file), nullptr);
        const auto& draft = next.draft();
        check(draft.voice == "Женский голос" && draft.doors_first && draft.arrival_alone && !draft.terminus_ahead && !draft.strict && draft.express && !next.settings_changed(),
              "started anew: all as it was left");
        // A timetable the train goes by: its own driving, announced as chosen last.
        auto now = simulation::savpe_new_timetable(source(file).stops);
        now.path = source(file).path;
        now.number = 6102;
        next.open(source(file), &now);
        check(next.draft().strict && !next.draft().express && !next.draft().terminus_ahead && next.draft().doors_first, "over a saved timetable");
        auto coaches = source(file);
        coaches.passenger = true;
        coaches.voices.clear();
        next.open(coaches, nullptr);
        check(next.draft().terminus_ahead && !next.draft().doors_first && !next.draft().arrival_alone && !next.draft().express && !next.draft().strict, "without a САВПЭ: its driving alone");
    }
    {
        // The window on the way: a platform with no stop has its time, is no
        // next stop, and the train's lateness is not by it.
        using openrts::viewer::SavpeTimetableWindow;
        SavpeTimetableWindow window;
        SavpeTimetableWindow::Now now;
        now.number = 6102;
        now.clock = 100.0;
        now.speed = 20.0f;
        now.version = 1;
        now.stops = {{.name = "A", .along = 500.0, .length = 200.0, .departure = 60.0},
                     {.name = "B", .along = 2000.0, .length = 200.0, .departure = 170.0, .through = true},
                     {.name = "C", .along = 4000.0, .length = 200.0, .arrival = 300.0, .departure = 330.0}};
        for (double at = 700.0; at <= 3900.0; at += 10.0) {
            now.place = at;
            window.follow(now, 0.5f);
            now.clock += 0.5;
        }
        check(window.passed(1) && std::abs(*window.passed(1) - 165.0) < 0.6 && !window.delay(), "gone through: when, and no lateness by it");
        now.speed = 0.0f;
        for (int i = 0; i < 6; ++i) window.follow(now, 0.5f);
        check(window.delay() && std::abs(*window.delay() - (now.clock - 300.0)) < 0.1, "the lateness by the stop");
        // Standing at a platform with no stop is no stop there.
        now.version = 2;
        now.place = 1950.0;
        for (int i = 0; i < 6; ++i) window.follow(now, 0.5f);
        now.place = 2100.0;
        now.speed = 10.0f;
        window.follow(now, 0.5f);
        check(window.passed(1) && !window.delay(), "stood there and left: gone through");
    }
    {
        // Nothing past the window's edge, in Russian, down to a narrow one.
        openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
        auto from = source(file);
        from.voice_choices.push_back(voice("Очень длинное имя папки голоса, каких не бывает", {1, 0, 0, 0, 0}, {0, 0, 1, 0, 0}));
        auto now = simulation::savpe_new_timetable(from.stops);
        now.path = from.path;
        now.doors_first = true;
        for (const float width : {1000.0f, 700.0f, 500.0f, 360.0f}) {
            for (const auto& choice : from.voice_choices) {
                Ui ui;
                ui.size = {width, 900.0f};
                now.voice = choice.name;
                ui.maker.open(from, &now);
                ui.step(4);
                check(within(choice.name.c_str()), "all of it within " + std::to_string(static_cast<int>(width)) + " px");
            }
        }
    }
    ImGui::DestroyContext();
    fs::remove_all(root, error);
    if (failures == 0) std::cout << "savpe maker: ok\n";
    return failures == 0 ? 0 : 1;
}
