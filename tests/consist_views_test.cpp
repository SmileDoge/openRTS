// The consist editor's train picture and catalogue in its window
// (docs/consist-editor.md, "The 3D view", "The catalogue") in an ImGui of
// the test's own, with no window and no graphics: the mouse is given to it
// as events, and the side picture draws its cars as boxes, to the same
// scale. A click on a car in the picture chooses it, with Ctrl and Shift
// as the table's rows do; a car dragged goes to the joint it is let go at,
// the chosen cars together, each one step of the undo; the wheel zooms
// about the car under the mouse; the right button opens the cars' menu; a
// card of the catalogue double clicked goes to the train's end, dragged to
// the joint under the mouse.

#include "consist_window.hpp"

#include <openrts/core/core.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/undo.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

namespace editor = openrts::editor;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void write(const std::filesystem::path& file, const std::string& text) {
    std::filesystem::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

[[nodiscard]] std::string wagon(const char* type) {
    return std::string("Wagon ( car Type ( ") + type + " ) WagonShape ( box.s ) Size ( 3 4 14 ) Mass ( 22t ) NumWheels ( 4 ) TripleValveRatio ( 2.5 ) Coupling ( Type ( Automatic ) ) )";
}

struct Ui {
    editor::ConsistWindow window;
    editor::ConsistFrame frame;
    editor::Bridge bridge; // empty: no viewer draws the pictures
    editor::UndoStack undo;
    ImVec2 display{1600.0f, 900.0f};

    void step(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            auto& io = ImGui::GetIO();
            io.DisplaySize = display;
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            window.update(frame);
            window.draw_window();
            if (ImGui::FindWindowByName("###editor_consist")) {
                ImGui::SetWindowPos("###editor_consist", {0.0f, 0.0f});
                ImGui::SetWindowSize("###editor_consist", display);
            }
            ImGui::Render();
        }
    }
    void move(const ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        step();
    }
    void button(const int which, const bool down) {
        ImGui::GetIO().AddMouseButtonEvent(which, down);
        step();
    }
    void click(const ImVec2 at, const int which = 0) {
        move(at);
        button(which, true);
        button(which, false);
        step();
    }
    void hold(const ImGuiKey mod, const bool down) {
        ImGui::GetIO().AddKeyEvent(mod, down);
        step();
    }
    void wheel(const float by) {
        ImGui::GetIO().AddMouseWheelEvent(0.0f, by);
        step(2);
    }
    void drag(const ImVec2 from, const ImVec2 to) {
        step(30); // long past the last click: no double one
        move(from);
        button(0, true);
        for (int i = 1; i <= 8; ++i) move({from.x + (to.x - from.x) * static_cast<float>(i) / 8.0f, from.y + (to.y - from.y) * static_cast<float>(i) / 8.0f});
        step(2);
        button(0, false);
        step(2);
    }
};

// A window by a part of its name (a child of the consist window).
[[nodiscard]] ImGuiWindow* window_named(const char* part) {
    for (auto* window : ImGui::GetCurrentContext()->Windows)
        if (window->WasActive && std::strstr(window->Name, part)) return window;
    return nullptr;
}

// The middle column, "##consist": not what is in it, nor "##consist_settings".
[[nodiscard]] ImGuiWindow* consist_pane() {
    constexpr std::string_view name = "/##consist_";
    for (auto* window : ImGui::GetCurrentContext()->Windows) {
        const std::string_view full = window->Name;
        const auto at = full.rfind('/');
        if (window->WasActive && at != std::string_view::npos && full.substr(at).starts_with(name) && full.size() == at + name.size() + 8) return window;
    }
    return nullptr;
}

// The item the mouse is over as the last frame saw it (not the frame
// before: the mouse may have come from elsewhere).
[[nodiscard]] bool over(const ImGuiID id) {
    return ImGui::GetCurrentContext()->HoveredId == id;
}

// The rows of the item of `id` at `x`: its first and last, the mouse moved
// down the window until ImGui says it is over the item, and on until not.
[[nodiscard]] std::optional<std::pair<float, float>> rows_of(Ui& ui, const ImGuiWindow* window, const ImGuiID id, const float x) {
    if (!window) return std::nullopt;
    const auto rect = window->InnerRect;
    std::optional<std::pair<float, float>> rows;
    for (float y = rect.Min.y + 2.0f; y < rect.Max.y; y += 3.0f) {
        ui.move({x, y});
        ui.step();
        if (over(id)) rows = std::pair{rows ? rows->first : y, y};
        else if (rows) break;
    }
    return rows;
}

[[nodiscard]] std::string names(const editor::ConsistModel& model) {
    std::string out;
    for (const auto& car : model.cars()) out += (out.empty() ? "" : " ") + car.name;
    return out;
}

[[nodiscard]] std::string chosen(const editor::ConsistModel& model) {
    std::string out;
    for (const auto i : model.selection()) out += (out.empty() ? "" : " ") + std::to_string(i);
    return out;
}

// A car's place across the picture: the first and the last of the columns
// tried that chose it.
struct Across {
    float first = 0.0f, last = 0.0f;
    bool found = false;
    [[nodiscard]] float at(const float part) const { return first + (last - first) * part; }
};

// The car a click at `at` chooses, none when it lies beside the train: seen
// from the car chosen before it (the first, then the last one).
[[nodiscard]] std::optional<std::size_t> car_clicked(Ui& ui, const ImVec2 at) {
    auto& model = ui.window.model();
    const std::size_t last = model.cars().size() - 1;
    model.choose_cars({0}, 0);
    ui.click(at);
    if (model.chosen() != 0) return model.chosen();
    model.choose_cars({last}, last);
    ui.step(24); // not a double click
    ui.click(at);
    ui.step(24);
    return model.chosen() == 0 ? std::optional<std::size_t>{0} : std::nullopt;
}

[[nodiscard]] std::vector<Across> cars_across(Ui& ui, const float left, const float right, const float y) {
    std::vector<Across> cars(ui.window.model().cars().size());
    for (float x = left + 3.0f; x < right - 3.0f; x += 9.0f) {
        const auto car = car_clicked(ui, {x, y});
        if (!car || *car >= cars.size()) continue;
        auto& one = cars[*car];
        if (!one.found) one.first = x;
        one.last = x;
        one.found = true;
    }
    return cars;
}

} // namespace

int main() {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::english);
    const auto root = std::filesystem::temp_directory_path() / "openrts_consist_views_test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const auto set = root / "game" / "TRAINS" / "TRAINSET";
    write(set / "Loco" / "vl.eng", wagon("Engine") + " Engine ( vl Type ( Electric ) )");
    for (const char* name : {"a", "b", "c", "d"}) write(set / "Wag" / (std::string(name) + ".wag"), wagon("Freight"));
    write(set / "Wag" / "box.s", "shape");
    write(set / "Loco" / "box.s", "shape");
    auto vfs = std::make_shared<openrts::core::Vfs>();
    vfs->mount_directory(root / "game");
    vfs->build_index();

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    {
        Ui ui;
        ui.frame = {.vfs = vfs.get(), .held = vfs, .bridge = &ui.bridge, .installation = root / "game", .user_data = root / "user", .undo = &ui.undo};
        auto& model = ui.window.model();
        ui.window.open_window();
        ui.step();
        const std::string text = "Train ( TrainCfg ( \"w\" Engine ( UiD ( 0 ) EngineData ( vl Loco ) ) Wagon ( UiD ( 1 ) WagonData ( a Wag ) ) "
                                 "Wagon ( UiD ( 2 ) WagonData ( d Wag ) ) Wagon ( UiD ( 3 ) WagonData ( c Wag ) ) ) )";
        check(model.open_bytes(text, "memory").empty() && names(model) == "vl a d c", "four cars: " + names(model));
        ui.step(4);

        // The picture: the item under the mouse down the consist's pane.
        auto* pane = consist_pane();
        check(pane != nullptr, "the consist's pane");
        if (!pane) return 1;
        const auto train = ImHashStr("##train", 0, pane->ID);
        const float middle = 0.5f * (pane->InnerRect.Min.x + pane->InnerRect.Max.x);
        const auto rows = rows_of(ui, pane, train, middle);
        check(rows.has_value(), "the train's picture");
        if (!rows) return 1;
        const float left = pane->InnerRect.Min.x, right = pane->InnerRect.Max.x;
        // The cars' bodies: over the rails and the numbers under them.
        const float y = rows->second - 2.5f * ImGui::GetFontSize();
        check(y > rows->first, "the picture is taller than its ground");
        const auto at = [&](const Across& car, const float part) { return ImVec2{car.at(part), y}; };

        // A click chooses the car there; all four stand in the picture, the
        // head on the left.
        auto cars = cars_across(ui, left, right, y);
        bool all = true, in_order = true;
        for (std::size_t i = 0; i < cars.size(); ++i) {
            all = all && cars[i].found;
            in_order = in_order && (i == 0 || cars[i - 1].last < cars[i].first);
        }
        check(all && in_order, "a click chooses each of the four cars, the head on the left");
        if (!all) return 1;
        const float tall = rows->second - rows->first, wide = cars[1].last - cars[1].first;
        const auto tall_now = [&] {
            const auto now = rows_of(ui, pane, train, middle);
            return now ? now->second - now->first : 0.0f;
        };

        // With Ctrl another too, with Shift all up to it: as the table's rows.
        ui.step(24);
        ui.click(at(cars[2], 0.5f));
        check(chosen(model) == "2", "a click: that car: " + chosen(model));
        ui.hold(ImGuiMod_Ctrl, true);
        ui.click(at(cars[0], 0.5f));
        ui.hold(ImGuiMod_Ctrl, false);
        check(chosen(model) == "0 2" && model.chosen() == 0, "Ctrl: that car too: " + chosen(model));
        ui.hold(ImGuiMod_Shift, true);
        ui.click(at(cars[3], 0.5f));
        ui.hold(ImGuiMod_Shift, false);
        check(chosen(model) == "0 1 2 3" && model.chosen() == 3, "Shift: all up to it: " + chosen(model));
        check(ui.undo.size() == 0, "choosing is no step of the undo");

        // A car dragged: to the joint it is let go at, one step.
        ui.click(at(cars[1], 0.5f));
        ui.drag(at(cars[1], 0.5f), at(cars[2], 0.75f));
        check(names(model) == "vl d a c" && ui.undo.size() == 1, "dragged onto the next car's rear half: behind it: " + names(model));
        ui.drag(at(cars[3], 0.5f), at(cars[0], 0.25f));
        check(names(model) == "c vl d a" && ui.undo.size() == 2, "dragged onto the head's front half: before it: " + names(model));
        ui.drag(at(cars[1], 0.4f), at(cars[1], 0.7f));
        check(names(model) == "c vl d a" && ui.undo.size() == 2, "let go on itself: nothing: " + names(model));
        check(tall_now() == tall, "the picture is as tall as it was: " + std::to_string(tall_now()) + " px, was " + std::to_string(tall));

        // The chosen cars dragged together.
        ui.step(24);
        ui.click(at(cars[1], 0.5f));
        ui.hold(ImGuiMod_Shift, true);
        ui.click(at(cars[2], 0.5f));
        ui.hold(ImGuiMod_Shift, false);
        check(chosen(model) == "1 2", "two chosen: " + chosen(model));
        ui.drag(at(cars[2], 0.5f), at(cars[3], 0.75f));
        check(names(model) == "c a vl d" && ui.undo.size() == 3 && model.selection().size() == 2, "the two dragged behind the last: " + names(model) + ", chosen " + chosen(model));

        // The right button: the cars' menu for that car.
        ui.step(24);
        ui.click(at(cars[0], 0.5f), 1);
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 1 && chosen(model) == "0", "the right button: the menu for that car: " + chosen(model));
        // A press beside the train closes it and does nothing else.
        ui.click({left + 20.0f, y});
        check(ImGui::GetCurrentContext()->OpenPopupStack.Size == 0 && names(model) == "c a vl d", "a click beside the train closes the menu");

        // A card of the catalogue: double clicked, to the train's end;
        // dragged, to the joint under the mouse. The catalogue reads the
        // cars' files in the background: its cards come within a moment.
        const int third = 2; // vl, a, b
        std::optional<ImVec2> card;
        for (int i = 0; i < 400 && !card; ++i) {
            if (auto* stock = window_named("##stock_cards")) {
                const float x = stock->InnerRect.Min.x + 40.0f;
                if (const auto found = rows_of(ui, stock, ImHashStr("##card", 0, ImHashData(&third, sizeof third, stock->ID)), x)) card = ImVec2{x, 0.5f * (found->first + found->second)};
            }
            if (!card) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(card.has_value(), "a car's card");
        if (card) {
            ui.step(24);
            ui.click(*card);
            ui.click(*card);
            check(names(model) == "c a vl d b" && ui.undo.size() == 4, "a card double clicked: to the train's end: " + names(model));
            cars = cars_across(ui, left, right, y);
            if (cars[0].found) {
                ui.drag(*card, at(cars[0], 0.75f));
                check(names(model) == "c b a vl d b" && ui.undo.size() == 5, "a card dragged onto the head's rear half: behind it: " + names(model));
            } else {
                check(false, "the head in the picture after the card");
            }
        }
        check(tall_now() == tall, "the picture is as tall with more cars: " + std::to_string(tall_now()) + " px, was " + std::to_string(tall));

        // The wheel zooms about the mouse: the car under it stays there and
        // grows over what lay beside it. The picture's own button takes the
        // zoom back to what it is by itself.
        cars = cars_across(ui, left, right, y);
        all = true;
        for (const auto& car : cars) all = all && car.found;
        check(all, "all the cars in the picture before the zoom");
        if (all) {
            const std::size_t steps = ui.undo.size();
            const ImVec2 on_second = at(cars[1], 0.5f), was_third = {cars[2].first + 4.0f, y};
            check(car_clicked(ui, was_third) == std::optional<std::size_t>{2}, "beside the second car lies the third");
            ui.move(on_second);
            ui.wheel(3.0f);
            ui.step(24);
            ui.click(on_second);
            check(chosen(model) == "1", "zoomed in: the car under the mouse stays under it: " + chosen(model));
            ui.step(24);
            ui.click(was_third);
            check(chosen(model) == "1", "zoomed in: it grew over where the next one lay: " + chosen(model));
            check(tall_now() > tall, "zoomed in: the picture is taller: " + std::to_string(tall_now()) + " px, was " + std::to_string(tall));
            const auto whole = ImHashStr("Whole train##side_zoom", 0, pane->ID);
            std::optional<ImVec2> button;
            // The picture's buttons stand in the row of the title over it.
            const float row = rows->first - ImGui::GetStyle().ItemSpacing.y - 0.5f * ImGui::GetFontSize();
            for (float x = right - 4.0f; x > left && !button; x -= 6.0f) {
                ui.move({x, row});
                ui.step();
                if (over(whole)) button = ImVec2{x, row};
            }
            check(button.has_value(), "the picture's button: the whole train");
            if (button) {
                ui.step(24);
                ui.click(*button);
                ui.step(2);
                cars = cars_across(ui, left, right, y);
                all = true;
                for (const auto& car : cars) all = all && car.found;
                const float now = cars[1].last - cars[1].first;
                check(all && now >= wide - 9.5f && now <= wide + 9.5f && tall_now() == tall,
                      "the button: the whole train as large as by itself: a car " + std::to_string(now) + " px, was " + std::to_string(wide));
            }
            check(ui.undo.size() == steps, "the zoom is no step of the undo");
        }

        while (ui.undo.can_undo()) check(ui.undo.undo(), "undo");
        check(model.document().bytes() == text, "all undone: byte for byte");
        ui.step(2);
    }
    ImGui::DestroyContext();
    std::filesystem::remove_all(root, error);
    if (failures == 0) std::cout << "consist_views_test: ok\n";
    return failures == 0 ? 0 : 1;
}
