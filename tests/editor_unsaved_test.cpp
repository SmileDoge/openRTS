// What is not saved is asked about before the map editor lets it go
// (editor/src/host.cpp, let_go): the project closed, another one opened from
// the recent ones or made, the editor started again on the project's route.
// The editor's windows are drawn without a screen and clicked; the edits come
// through its MCP server, as an AI's do, and stand in the files or do not.

#include <openrts/assets/route_content.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/mcp/http_server.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

using namespace openrts;
namespace fs = std::filesystem;

namespace {

int failures = 0;
void check(const bool condition, const std::string& text) {
    if (condition) return;
    ++failures;
    std::cerr << "failed: " << text << '\n';
}

[[nodiscard]] std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

constexpr const char* token = "unsaved-test";

struct Editor {
    core::Vfs vfs;
    std::shared_ptr<assets::RouteContent> content;
    editor::Bridge bridge;
    std::unique_ptr<editor::Host> host;
    std::uint16_t port = 0;
    editor::Commands asked; // the last ones with something in them

    void step(const int frames = 1) {
        for (int i = 0; i < frames; ++i) {
            auto& io = ImGui::GetIO();
            io.DisplaySize = {1600.0f, 900.0f};
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            editor::FrameState state;
            state.route_content = content;
            state.route = "a route";
            host->begin_frame(state);
            host->poll();
            host->end_frame(&vfs);
            ImGui::Render();
            auto commands = host->take_commands();
            if (commands.quit || !commands.restart_route.empty()) asked = std::move(commands);
        }
    }
    // A tool's answer; the frames go on meanwhile.
    [[nodiscard]] std::string call(const std::string& tool, const std::string& arguments) {
        mcp::HttpRequest request{.method = "POST", .target = "/mcp", .headers = {{"Authorization", std::string("Bearer ") + token},
                                                                                 {"Content-Type", "application/json"},
                                                                                 {"Accept", "application/json, text/event-stream"}}};
        request.body = R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")" + tool + R"(","arguments":)" + arguments + "}}";
        auto answer = std::async(std::launch::async, [this, request] {
            mcp::HttpResponse response;
            std::string error;
            return mcp::http_exchange(port, request, response, error) ? response.body : "no answer: " + error;
        });
        while (answer.wait_for(std::chrono::milliseconds(1)) != std::future_status::ready) step();
        return answer.get();
    }
    void made(const std::string& tool, const std::string& arguments) {
        const auto said = call(tool, arguments);
        check(said.find("\"isError\": false") != std::string::npos,
              tool + ": " + said.substr(0, 400));
    }
    void key(const ImGuiKey key) {
        ImGui::GetIO().AddKeyEvent(key, true);
        step(2);
        ImGui::GetIO().AddKeyEvent(key, false);
        step(2);
    }
    // The id's item pressed, as from the keyboard.
    void press(const ImGuiID id) {
        ImGui::ActivateItemByID(id);
        step(3);
    }
    // File > a menu's entry, and what is in it.
    void file_menu(const char* entry, const std::string& in = {}) {
        const auto* bar = ImGui::FindWindowByName("##MainMenuBar");
        check(bar != nullptr, "the menu bar");
        if (!bar) return;
        press(ImHashStr(ui::tr("File"), 0, ImHashStr("##MenuBar", 0, bar->ID)));
        const auto* menu = ImGui::FindWindowByName("###Menu_00");
        check(menu && menu->WasActive, "File opens");
        if (!menu) return;
        press(ImHashStr(entry, 0, menu->ID));
        if (in.empty()) return;
        const auto* inner = ImGui::FindWindowByName("###Menu_01");
        check(inner && inner->WasActive, std::string(entry) + " opens");
        if (inner) press(ImHashStr(in.c_str(), 0, inner->ID));
    }
    [[nodiscard]] static ImGuiWindow* dialog(const char* name) {
        auto* window = ImGui::FindWindowByName(name);
        return window && window->WasActive ? window : nullptr;
    }
    // A dialog's button by its English name.
    void button(const char* name, const char* english) {
        const auto* window = dialog(name);
        check(window != nullptr, std::string(name) + " is up for " + english);
        if (window) press(ImHashStr(ui::tr(english), 0, window->ID));
    }
    [[nodiscard]] bool asks() const { return dialog("###close_editor") != nullptr; }
    // editor_state with no spaces and no quotes: id:Unsaved_a,...
    [[nodiscard]] std::string state() {
        std::string text;
        for (const char c : call("editor_state", "{}"))
            if (c != ' ' && c != '"' && c != '\\') text += c;
        return text;
    }
    [[nodiscard]] std::string open_id() {
        const auto now = state();
        for (const char* id : {"Unsaved_a", "Unsaved_b", "Unsaved_c"})
            if (now.find(std::string("project:{id:") + id) != std::string::npos) return id;
        return "";
    }
    // Till the build the opening (or a save) began has ended and the live
    // world is on.
    void settle(const bool world = true) {
        for (int i = 0; i < 1000; ++i) {
            step();
            const auto now = i % 20 == 19 ? state() : std::string();
            if (now.find("building:false") != std::string::npos && (!world || now.find("objects:{active:true") != std::string::npos)) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(false, "the editor settles: " + state().substr(0, 1500));
    }
};

} // namespace

int main() {
    std::error_code ec;
    const fs::path scratch = fs::temp_directory_path(ec) / "openrts_editor_unsaved_test";
    fs::remove_all(scratch, ec);
    const fs::path game = scratch / "game", projects = scratch / "projects";
    fs::create_directories(game / "ROUTES_OPENRTS", ec);

    std::string error;
    const auto new_project = [&](const std::string& id) {
        auto made = project::create_project(projects / id, id, id, error);
        check(made.has_value(), "a project " + id + ": " + error);
        std::ofstream(made->content() / (id + ".trk"), std::ios::binary)
            << "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( " << id << " ) )\n";
        const auto built = project::build_project(*made, {.output = game / "ROUTES_OPENRTS" / id, .jobs = 2, .version = "test"});
        check(built.ok(), id + " builds: " + built.error);
        return made->root;
    };
    const auto a = new_project("Unsaved_a"), b = new_project("Unsaved_b");
    const auto path = [](const fs::path& p) {
        const auto text = p.generic_u8string();
        return std::string(text.begin(), text.end());
    };

    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    ui::look::install(1.0f);
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    {
        Editor e;
        e.vfs.mount_directory(game / "ROUTES_OPENRTS" / "Unsaved_a", {.mount_point = *core::VirtualPath::parse("ROUTES/Unsaved_a")});
        e.vfs.build_index();
        e.content = assets::RouteContent::open(e.vfs, *core::VirtualPath::parse("ROUTES/Unsaved_a"));
        check(e.content != nullptr, "the built route opens");
        e.port = static_cast<std::uint16_t>(48300 + std::chrono::steady_clock::now().time_since_epoch().count() / 1000 % 900);
        std::string material, saved_material;
        e.bridge.unsaved_model = [&] { return material; };
        e.bridge.save_model = [&] {
            saved_material = std::exchange(material, {});
            return std::string();
        };
        e.host = std::make_unique<editor::Host>(editor::Options{
            .layout_file = scratch / "layout.ini",
            .settings_file = scratch / "editor.json5",
            .version = "test",
            .mcp_port = e.port,
            .mcp_token = token,
            .installation = game,
            .project = b,
        });
        e.host->set_bridge(e.bridge);
        e.settle(false);
        check(e.open_id() == "Unsaved_b", "b is open");

        // Nothing changed: a opened by its folder at once.
        const auto recent = [&](const fs::path& root) { e.file_menu(ui::tr("Recent projects"), path(root)); };
        const auto place = [&](const char* name) {
            e.made("object_create", std::string(R"({"name":")") + name + R"(","tile_x":0,"tile_z":0,"x":10,"y":0,"z":10})");
        };
        const auto scenes = [&](const fs::path& root) {
            std::string all;
            for (const char* folder : {"Scenes", "Terrain"})
                for (const auto& entry : fs::recursive_directory_iterator(root / folder, ec))
                    if (entry.is_regular_file()) all += read(entry.path());
            return all;
        };
        e.file_menu(ui::tr("Open project..."));
        check(Editor::dialog("###open_project") != nullptr, "Open's dialog");
        io.AddInputCharactersUTF8(path(a).c_str());
        e.step(3);
        e.button("###open_project", "Open");
        e.settle();
        check(e.open_id() == "Unsaved_a" && !e.asks(), "nothing changed: a opens with no question");

        // Closed with an object not saved: asked; Esc goes back, all stays.
        place("Kept_one");
        e.file_menu(ui::tr("Close the project"));
        check(e.asks() && e.open_id() == "Unsaved_a", "the project's closing asks");
        e.key(ImGuiKey_Escape);
        check(!e.asks() && e.open_id() == "Unsaved_a" && e.host->unsaved_objects(), "Esc: still open, not saved");
        check(scenes(a).find("Kept_one") == std::string::npos, "and not in the files");

        // Another project from the recent ones: Enter saves, then opens it.
        recent(b);
        check(e.asks() && e.open_id() == "Unsaved_a", "another project asks");
        e.key(ImGuiKey_Enter);
        e.settle(false);
        check(!e.asks() && e.open_id() == "Unsaved_b", "Save: b is open");
        check(scenes(a).find("Kept_one") != std::string::npos, "and a's object is in its files");

        // Not saved on purpose: gone, the files as they were.
        recent(a);
        e.settle();
        check(e.open_id() == "Unsaved_a", "a is open again");
        const auto was = scenes(a);
        place("Let_go");
        e.made("terrain_add_tiles", R"({"tiles":[{"tile_x":0,"tile_z":0}]})");
        // The open project opened once more: nothing is lost, nothing asked.
        recent(a);
        e.settle();
        check(!e.asks() && e.open_id() == "Unsaved_a" && e.host->unsaved_objects(), "the same project again keeps what is not saved");
        e.file_menu(ui::tr("Close the project"));
        check(e.asks(), "asked about the object and the ground");
        e.button("###close_editor", "Do not save");
        check(!e.asks() && e.open_id().empty(), "Do not save: closed");
        check(scenes(a) == was, "the files as they were");

        // The ground alone.
        recent(a);
        e.settle();
        e.made("terrain_add_tiles", R"({"tiles":[{"tile_x":0,"tile_z":0}]})");
        check(e.host->unsaved_objects(), "the ground is not saved");
        e.file_menu(ui::tr("Close the project"));
        check(e.asks(), "the ground alone asks");
        e.button("###close_editor", "Save");
        check(e.open_id().empty() && !fs::is_empty(a / "Terrain", ec), "Save: the ground is in its files, closed");

        // A new project: Make asks, the answer goes on to make it. The
        // consist, which is no project's, is not asked about and stays.
        recent(a);
        e.settle();
        place("Before_new");
        e.made("consist_open", R"({"new":"Mine"})");
        e.made("consist_edit", R"({"name":"Mine too"})");
        e.step(10); // its window comes up, and takes the keys
        e.file_menu(ui::tr("New project..."));
        check(Editor::dialog("###new_project") != nullptr, "New's dialog");
        if (Editor::dialog("###new_project")) {
            // Its name (the field with the keys), the id and the folder.
            io.AddInputCharactersUTF8("C");
            e.step(2);
            const auto field = [&](const char* text) {
                e.key(ImGuiKey_Tab);
                io.AddKeyEvent(ImGuiMod_Ctrl, true);
                e.key(ImGuiKey_A);
                io.AddKeyEvent(ImGuiMod_Ctrl, false);
                io.AddInputCharactersUTF8(text);
                e.step(3);
            };
            field("Unsaved_c");
            field(path(projects).c_str());
        }
        e.button("###new_project", "Make");
        e.step(3);
        check(e.asks() && !fs::exists(projects / "Unsaved_c") && e.open_id() == "Unsaved_a", "Make asks first");
        e.button("###close_editor", "Save");
        e.settle(false);
        check(e.open_id() == "Unsaved_c" && fs::exists(projects / "Unsaved_c" / "project.json5"), "then the new one is made and open");
        check(scenes(a).find("Before_new") != std::string::npos, "and a's is saved");

        // Nothing of the project: no question, the consist stays unsaved.
        recent(b);
        e.settle(false);
        check(!e.asks() && e.open_id() == "Unsaved_b", "the consist alone: b opens with no question");
        check(e.call("consist_state", "{}").find("Mine too") != std::string::npos, "the consist is still open");

        // The editor started again would lose the consist and the material:
        // asked, and gone on only by the answer.
        e.call("build_route", "{}");
        e.settle(false);
        material = "SHAPES/house.s";
        const auto said = e.call("open_project_route", "{}");
        check(said.find("not saved") != std::string::npos && e.asked.restart_route.empty(), "the start again waits: " + said.substr(0, 300));
        e.step(2);
        check(e.asks(), "and asks");
        e.button("###close_editor", "Do not save");
        check(e.asked.restart_route == "Unsaved_b" && saved_material.empty(), "Do not save: it goes on");

        // The window closed: the same question with its own words.
        e.asked = {};
        check(!e.host->may_close(), "the window waits");
        e.step(2);
        check(e.asks() && !e.asked.quit, "and asks");
        e.button("###close_editor", "Close without saving");
        check(e.asked.quit && e.host->may_close(), "Close without saving: it closes");
    }

    ImGui::DestroyContext();
    fs::remove_all(scratch, ec);
    if (failures == 0) std::cout << "editor_unsaved_test: ok\n";
    return failures == 0 ? 0 : 1;
}
