// The car editor's mode (docs/car-editor.md) in an ImGui of the test's own,
// with no window and no graphics: a car opened, its tree in the Hierarchy,
// the picture asked for in the Studio; a click on a part in the picture
// chooses it in the tree and the other way round; the eye, the cab, the
// see-through body; a part's data in the Inspector; the car read again when
// the project changes it, the choice kept. The game's files stay as they
// were.

#include "car_panel.hpp"
#include "car_test_files.hpp"
#include "car_view.hpp"
#include "test_temp.hpp"

#include <openrts/core/core.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/car_eye.hpp>
#include <openrts/editor/undo.hpp>
#include <openrts/ui/look.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

namespace editor = openrts::editor;
namespace json5 = openrts::core::json5;
namespace look = openrts::ui::look;
namespace fs = std::filesystem;
using Shown = editor::CarViewAsk::Shown;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

std::map<std::string, std::string> tree_of(const fs::path& root) {
    std::map<std::string, std::string> out;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) continue;
        std::ifstream input(entry.path(), std::ios::binary);
        out[openrts::core::path_text(entry.path())] = std::string(std::istreambuf_iterator<char>(input), {});
    }
    return out;
}

struct Ui {
    editor::CarDataModel data;
    editor::CarPanel panel;
    editor::CarView view;
    editor::UndoStack undo;
    editor::Bridge bridge;
    std::shared_ptr<openrts::core::Vfs> vfs;
    // The picture last asked for, where it stood in the window.
    editor::CarViewAsk ask;
    std::vector<std::int32_t> outlined, gear;
    ImVec2 at{}, size{};
    float yaw = 0.0f, pitch = 0.0f, distance = 0.0f;
    int asked = 0, closed = 0;

    Ui() {
        bridge.consist_view = [this](const editor::ConsistViewAsk& wanted) {
            check(wanted.kind == editor::ConsistViewAsk::Kind::car && wanted.car && wanted.scene && wanted.scene->cars.size() == 1, "one car is asked for");
            ask = *wanted.car;
            outlined.assign(ask.outlined.begin(), ask.outlined.end());
            gear.assign(ask.gear.begin(), ask.gear.end());
            at = ImGui::GetItemRectMin();
            size = ImGui::GetItemRectSize();
            yaw = wanted.yaw, pitch = wanted.pitch, distance = wanted.distance;
            ++asked;
            return editor::ConsistViewShown{};
        };
        bridge.car_view_close = [this] { ++closed; };
    }

    void step(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            auto& io = ImGui::GetIO();
            io.DisplaySize = {1500.0f, 800.0f};
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            {
                const look::Scope scope;
                data.set_vfs(vfs.get());
                panel.update({.vfs = vfs.get(), .data = &data});
                view.update({.vfs = vfs.get(), .held = vfs, .bridge = &bridge, .data = &data, .panel = &panel});
                const auto place = [](const char* id, const float x, const float width) {
                    ImGui::SetWindowPos(id, {x, 0.0f});
                    ImGui::SetWindowSize(id, {width, 800.0f});
                };
                place("###inspector_tree", 0.0f, 350.0f);
                place("###editor_consist_studio", 350.0f, 800.0f);
                view.draw_tree();
                view.draw_studio();
                if (view.item()) {
                    ImGui::SetNextWindowPos({1150.0f, 0.0f});
                    ImGui::SetNextWindowSize({350.0f, 800.0f});
                    if (ImGui::Begin("Inspector")) {
                        view.draw_part();
                        panel.draw(std::span(&*view.item(), 1));
                    }
                    ImGui::End();
                }
                panel.end_frame();
                view.end_frame();
            }
            ImGui::Render();
        }
    }
    bool read() {
        for (int i = 0; i < 600; ++i) {
            step();
            if (view.tree()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return false;
    }
    void move(const ImVec2 to) {
        ImGui::GetIO().AddMousePosEvent(to.x, to.y);
        step();
    }
    void click(const ImVec2 to) {
        step(30);
        move(to);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        step();
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        step(2);
    }
    // Where a point of the car is in the picture.
    [[nodiscard]] ImVec2 seen(const glm::vec3& point) const {
        const auto pixel = editor::car_eye(ask.target, yaw, pitch, distance).pixel(point, size.x, size.y);
        return pixel ? ImVec2{at.x + pixel->x, at.y + pixel->y} : ImVec2{-1.0f, -1.0f};
    }
    [[nodiscard]] std::string node(const std::int32_t model, const std::int32_t index) const {
        return view.tree()->models[static_cast<std::size_t>(model)].nodes[static_cast<std::size_t>(index)].name;
    }
};

void eye() {
    // What a pixel's ray meets is seen at that pixel again; the car's right
    // is on the left from before its front.
    for (const float distance : {0.0f, 12.0f})
        for (const float yaw : {-2.5f, 0.0f, 0.7f, 3.0f}) {
            const auto at = editor::car_eye({0.3f, 2.0f, -4.0f}, yaw, 0.2f, distance);
            const auto way = at.ray(700.0f, 90.0f, 1000.0f, 600.0f);
            const auto back = at.pixel(at.from + 7.0f * way, 1000.0f, 600.0f);
            check(back && std::abs(back->x - 700.0f) < 0.05f && std::abs(back->y - 90.0f) < 0.05f, "a pixel's ray and back");
        }
    const auto front = editor::car_eye({0.0f, 2.0f, 0.0f}, 0.0f, 0.0f, 20.0f);
    check(front.from.z > 19.0f && front.pixel({1.0f, 2.0f, 0.0f}, 1000.0f, 600.0f)->x < 500.0f, "from before the car its right side is on the left");
    check(!front.pixel({0.0f, 2.0f, 30.0f}, 1000.0f, 600.0f), "what is behind the eye is not seen");
}

} // namespace

int main() {
    eye();
    const auto root = openrts::tests::test_temp_folder("openrts_car_view_test");
    std::error_code error;
    fs::remove_all(root, error);
    openrts::tests::write_loco(root / "game" / "TRAINS" / "TRAINSET" / "Loco");
    openrts::tests::write(root / "game" / "TRAINS" / "TRAINSET" / "Loco" / "bad.wag", "Wagon ( ");
    fs::create_directories(root / "project");
    const auto before = tree_of(root / "game");

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    look::install(1.0f);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    {
        Ui ui;
        ui.vfs = std::make_shared<openrts::core::Vfs>();
        ui.vfs->mount_directory(root / "game");
        ui.vfs->build_index();
        ui.data.set_undo(&ui.undo);
        ui.data.set_installation(root / "game");
        ui.data.set_project(root / "project");
        const editor::StockItem loco{.folder = "Loco", .name = "loco", .engine = true};
        ui.view.open(loco);
        check(ui.read(), "the car is read aside");
        if (!ui.view.tree()) return 1;
        const auto& tree = *ui.view.tree();
        ui.step(2);
        check(ui.asked > 0 && ui.ask.shown == Shown::outside && ui.outlined.empty() && ui.view.chosen().empty(), "the whole car, from outside, nothing outlined");
        check(!ui.gear.empty() && ui.node(0, ui.gear.front()) == "BOGIE1", "the running gear for the see-through body");

        // The tree's choice outlined in the picture, the eye brought to it.
        check(ui.view.choose("door:0"), "a door chosen");
        ui.view.look_at_chosen();
        ui.step(2);
        check(ui.outlined.size() == 1 && ui.node(0, ui.outlined.front()) == "DOOR_L" && !ui.ask.in_cab, "the door is outlined");
        const glm::vec3 door{-1.4f, 1.8f, 6.5f};
        const auto place = ui.seen(door);
        check(std::abs(place.x - ui.at.x - 0.5f * ui.size.x) < 0.05f * ui.size.x && std::abs(place.y - ui.at.y - 0.5f * ui.size.y) < 0.05f * ui.size.y, "it is in the picture's middle");
        // Another thing chosen, then the door by a click on it; past the car: the whole car.
        (void)ui.view.choose("axle:wheels22");
        ui.step(2);
        ui.click(place);
        check(ui.view.chosen() == "door:0", "a click in the picture chooses the door: " + ui.view.chosen());
        ui.click({ui.at.x + ui.size.x - 6.0f, ui.at.y + 6.0f});
        check(ui.view.chosen().empty() && ui.outlined.empty(), "a click past the car: the whole car");
        // A drag looks round and chooses nothing.
        (void)ui.view.choose("body");
        ui.step(2);
        const float yaw = ui.yaw;
        ui.move(place);
        ImGui::GetIO().AddMouseButtonEvent(0, true);
        ui.step();
        ui.move({place.x + 60.0f, place.y});
        ImGui::GetIO().AddMouseButtonEvent(0, false);
        ui.step(2);
        check(std::abs(ui.yaw - yaw - 0.48f) < 0.01f && ui.view.chosen() == "body", "a drag turns the eye round the car");
        const float distance = ui.distance;
        ImGui::GetIO().AddMouseWheelEvent(0.0f, 2.0f);
        ui.step(2);
        check(ui.distance < distance * 0.9f, "the wheel brings it closer");

        // The cab: from the driver's place; a control there by a click.
        ui.view.show(Shown::cab);
        ui.step(2);
        check(ui.ask.shown == Shown::cab && ui.distance == 0.0f && std::abs(ui.ask.target.y - 2.41f) < 1e-3f, "the cab from where the driver sits");
        check(ui.view.choose("control:3"), "a control of the cab");
        ui.view.look_at_chosen();
        ui.step(2);
        check(ui.ask.in_cab && ui.outlined.size() == 1 && ui.node(tree.cab(), ui.outlined.front()) == "KM395", "the control is outlined in the cab's model");
        const auto& control = tree.parts[static_cast<std::size_t>(tree.find("control:3"))];
        const auto handle = ui.seen({0.5f * (control.low[0] + control.high[0]), 0.5f * (control.low[1] + control.high[1]), 0.5f * (control.low[2] + control.high[2])});
        (void)ui.view.choose("");
        ui.step(2);
        ui.click(handle);
        check(ui.view.chosen() == "control:3", "a click chooses the control: " + ui.view.chosen());
        ui.view.show(Shown::section);
        ui.step(2);
        check(ui.ask.shown == Shown::section && ui.distance > 1.0f && ui.ask.body > 0.0f, "the body seen through, from outside");

        // A coupler's own data: the other end's stay.
        check(ui.view.choose("coupler:1"), "the front coupler");
        ui.step(2);
        const std::vector<editor::StockItem> cars{loco};
        json5::Value force;
        force.kind = json5::Kind::number;
        force.number = 150000.0;
        check(ui.data.set(cars, "mass", force).empty(), "its mass changed in the project");
        ui.step(2);
        for (int i = 0; i < 400 && ui.view.state_json().find("\"reading\": true") != std::string::npos; ++i) {
            ui.step();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        check(ui.view.chosen() == "coupler:1" && ui.view.tree() && ui.view.tree()->find("coupler:1") >= 0, "read again with it, the choice kept");

        // Another car: one that is not read says so and shows nothing else.
        ui.view.open({.folder = "Loco", .name = "bad", .engine = false});
        check(ui.read() && !ui.view.tree()->ok() && !ui.view.has_cab(), "a broken car has its error");
        ui.step(3);
        ui.view.close();
        const int closed = ui.closed;
        ui.step(3);
        check(!ui.view.item() && ui.closed == closed + 1, "closed: the picture's models are let go at once");
    }
    ImGui::DestroyContext();
    check(tree_of(root / "game") == before, "the game's files are as they were");
    if (failures == 0) std::cout << "the car editor's mode: as it should be\n";
    return failures == 0 ? 0 : 1;
}
