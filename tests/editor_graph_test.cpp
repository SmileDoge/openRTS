// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's graph window (docs/graph-editor.md) without a graphics
// card: its canvas worked with a mouse and keys fed to the test's own ImGui,
// each act a step back and forth; files opened, saved, changed outside, put
// back by the autosave; a graph of another kind, with pins, that the window
// was never told of; an animation's own part: a model beside the graph, its
// clips, what plays now; the MCP tools; the editor round it.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include <openrts/anim/schema.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/graph/document.hpp>
#include <openrts/graph/editing.hpp>
#include <openrts/graph/schema.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include "editor_host.hpp"
#include "graph_kind.hpp"
#include "graph_window.hpp"
#include "test_temp.hpp"

using namespace openrts;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}
std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// The test's own: the system's clipboard is the person's.
std::string clipboard;
void own_clipboard() {
    auto& platform = ImGui::GetPlatformIO();
    platform.Platform_GetClipboardTextFn = [](ImGuiContext*) { return clipboard.c_str(); };
    platform.Platform_SetClipboardTextFn = [](ImGuiContext*, const char* text) { clipboard = text; };
}

std::string call_tool(mcp::Endpoint& endpoint, const std::string& name, const std::string& arguments, bool& error) {
    mcp::HttpRequest request{.method = "POST", .target = "/mcp",
                             .body = R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")" + name + R"(","arguments":)" + arguments + "}}"};
    request.headers.emplace_back("Content-Type", "application/json");
    request.headers.emplace_back("Authorization", "Bearer t");
    const auto response = endpoint.handle(request);
    const auto parsed = core::json5::parse(response.body);
    const auto* result = parsed.ok() ? parsed.value->find("result") : nullptr;
    error = !result || (result->find("isError") && result->find("isError")->boolean);
    const auto* content = result ? result->find("content") : nullptr;
    const auto* text = content && content->is_array() && !content->items.empty() ? content->items[0].find("text") : nullptr;
    return text && text->is_string() ? text->string : response.body;
}

constexpr const char* walk_text = R"({
  version: 1,
  kind: "animation",
  label: "Somebody",
  parameters: [
    { name: "speed", type: "float", default: 0, min: 0, max: 2, unit: "m/s" },
    { name: "seated", type: "bool" },
    { name: "wave", type: "trigger" },
  ],
  nodes: [
    {
      id: "body", kind: "machine", at: [0, 0], start: "stand",
      nodes: [
        { id: "stand", kind: "clip", at: [0, 0], clip: "stand" },
        { id: "walk", kind: "clip", at: [300, 0], clip: "walk", ground_speed: "speed" },
        { id: "sit", kind: "clip", at: [300, 200], clip: "sit", loop: false },
      ],
      links: [
        { from: "stand", to: "walk", when: ["speed > 0.2"], time: 0.3 },
        { from: "walk", to: "stand", when: ["speed < 0.1"] },
        { from: "*", to: "sit", when: ["seated"] },
      ],
    },
  ],
  future: { of: "a later version" },
}
)";

struct Screen {
    editor::GraphWindow window;
    editor::Bridge bridge;
    std::optional<project::Project> project;
    std::shared_ptr<core::Vfs> vfs = std::make_shared<core::Vfs>();
    fs::path settings;
    int saved = 0;
    ImVec2 size{1280.0f, 720.0f};

    void frame() {
        auto& io = ImGui::GetIO();
        io.DisplaySize = size;
        io.DeltaTime = 1.0f / 60.0f;
        ImGui::NewFrame();
        window.update({.bridge = &bridge, .vfs = vfs, .project = project ? &*project : nullptr, .settings = settings, .seconds = io.DeltaTime, .saved = [this] { ++saved; }});
        ImGui::SetNextWindowPos({0.0f, 0.0f});
        ImGui::SetWindowSize(editor::GraphWindow::window, size);
        window.draw_window();
        ImGui::Render();
    }
    void frames(const int count) {
        for (int i = 0; i < count; ++i) frame();
    }
    // Till `done`, while workers read.
    bool wait(const std::function<bool()>& done) {
        for (int i = 0; i < 1500; ++i) {
            frame();
            if (done()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return false;
    }
    editor::GraphFile& file() { return *window.shown(); }
    graph::Editing& editing() { return *file().editing; }

    void to(const ImVec2 at) {
        ImGui::GetIO().AddMousePosEvent(at.x, at.y);
        frames(2);
    }
    void button(const int which, const bool down) {
        ImGui::GetIO().AddMouseButtonEvent(which, down);
        frames(2);
    }
    void click(const ImVec2 at, const int which = 0) {
        to(at);
        button(which, true);
        button(which, false);
        frames(30); // (not a double one with the next)
    }
    void twice(const ImVec2 at) {
        to(at);
        for (int i = 0; i < 2; ++i) button(0, true), button(0, false);
        frames(30);
    }
    void drag(const ImVec2 from, const ImVec2 at, const int which = 0) {
        to(from);
        button(which, true);
        to({(from.x + at.x) * 0.5f, (from.y + at.y) * 0.5f});
        to(at);
        button(which, false);
        frames(2);
    }
    void key(const ImGuiKeyChord chord) {
        auto& io = ImGui::GetIO();
        const auto key = static_cast<ImGuiKey>(chord & ~ImGuiMod_Mask_);
        for (const auto mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt})
            if (chord & mod) io.AddKeyEvent(static_cast<ImGuiKey>(mod), true);
        io.AddKeyEvent(key, true);
        frames(2);
        io.AddKeyEvent(key, false);
        for (const auto mod : {ImGuiMod_Ctrl, ImGuiMod_Shift, ImGuiMod_Alt})
            if (chord & mod) io.AddKeyEvent(static_cast<ImGuiKey>(mod), false);
        frames(2);
    }
    void type(const char* text) {
        ImGui::GetIO().AddInputCharactersUTF8(text);
        frames(2);
    }

    const graph::NodeBox* box(const std::string& id) {
        const auto& laid = file().canvas.laid();
        const int i = laid.box_of(id);
        return i < 0 ? nullptr : &laid.boxes[static_cast<std::size_t>(i)];
    }
    // The middle of a node's title.
    ImVec2 node(const std::string& id) {
        const auto* b = box(id);
        check(b != nullptr, "on the canvas: " + id);
        return b ? file().canvas.on_screen({b->rect.centre().x, b->rect.min.y + 14.0f}) : ImVec2{};
    }
    ImVec2 handle(const std::string& id) {
        const auto* b = box(id);
        check(b && b->handle, "a handle: " + id);
        return b && b->handle ? file().canvas.on_screen(*b->handle) : ImVec2{};
    }
    ImVec2 pin(const std::string& id, const std::string& name) {
        const auto* b = box(id);
        for (const auto& p : b ? b->pins : std::vector<graph::NodeBox::Pin>{})
            if (p.pin->name == name) return file().canvas.on_screen(p.at);
        check(false, "a pin: " + id + "." + name);
        return {};
    }
    ImVec2 link(const std::size_t i) {
        for (const auto& w : file().canvas.laid().wires)
            if (w.link == i) return file().canvas.on_screen(w.point(0.35f));
        check(false, "a link: " + std::to_string(i));
        return {};
    }
    // A free place of the canvas, below everything.
    ImVec2 empty() {
        const auto& canvas = file().canvas;
        const auto low = canvas.on_screen({canvas.laid().bounds.min.x, canvas.laid().bounds.max.y});
        return {(std::max)(low.x, canvas.origin().x) + 30.0f, (std::min)(low.y + 70.0f, canvas.origin().y + canvas.room().y - 60.0f)};
    }
    // The step last done taken back and done again: the same twice.
    void back_and_forth(const std::string& what) {
        const auto after = file().text;
        check(file().undo.can_undo(), what + ": a step");
        key(ImGuiMod_Ctrl | ImGuiKey_Z);
        const auto before = file().text;
        check(before != after, what + ": undone");
        key(ImGuiMod_Ctrl | ImGuiKey_Y);
        check(file().text == after, what + ": done again");
        key(ImGuiMod_Ctrl | ImGuiKey_Z);
        check(file().text == before, what + ": undone again");
        key(ImGuiMod_Ctrl | ImGuiKey_Y);
    }
};

// --- the canvas by hand -------------------------------------------------------------

void canvas_checks(const fs::path& work) {
    Screen screen;
    screen.settings = work / "settings";
    screen.window.open_window();
    screen.frames(3);
    check(screen.window.shown() == nullptr && screen.window.window_open(), "empty: it says what to do");

    const auto place = work / "disk" / "somebody.animgraph.json5";
    write(place, walk_text);
    check(screen.window.open_file(place).empty(), "a graph of the disk opens");
    check(screen.window.open_file(place).empty() && screen.window.files().size() == 1, "once more: its tab");
    screen.frames(5);
    auto& file = screen.file();
    auto& editing = screen.editing();
    check(!file.unsaved() && !file.undo.can_undo(), "opened: nothing changed");
    check(screen.box("body") != nullptr, "the top's node is there");
    check(file.messages.size() == 1 && file.errors() == 0, "nothing wrong with it but a field of a later version");
    // Shown whole, it stays whole in a window of another size; moved by hand
    // it stays where it is.
    {
        const auto middle = [&] {
            const auto at = file.canvas.on_screen(screen.box("body")->rect.centre());
            return ImVec2{at.x - file.canvas.origin().x - file.canvas.room().x * 0.5f, at.y - file.canvas.origin().y - file.canvas.room().y * 0.5f};
        };
        const auto centred = [&] { return std::abs(middle().x) < 2.0f && std::abs(middle().y) < 2.0f; };
        check(centred(), "one node: in the middle");
        const auto size = screen.size;
        screen.size = {1700.0f, 950.0f};
        screen.frames(4);
        check(centred(), "in a larger window too");
        const auto free = screen.empty();
        screen.drag(free, {free.x + 60.0f, free.y - 40.0f}, 1);
        check(std::abs(middle().x - 60.0f) < 2.0f && std::abs(middle().y + 40.0f) < 2.0f, "dragged by the right button");
        screen.size = size;
        screen.frames(4);
        check(!centred(), "and left where it was put");
        screen.window.shown()->canvas.show_all();
        screen.frames(2);
        check(centred(), "all of it again");
    }

    // A double click goes into it; the "any" source is there.
    screen.twice(screen.node("body"));
    check(editing.inside() == "body" && screen.box("walk") && screen.box("*"), "inside the machine");
    screen.key(ImGuiKey_Backspace);
    check(editing.inside().empty() && editing.choice().has("body"), "and out: the node it was in is chosen");
    screen.key(ImGuiKey_Enter);
    check(editing.inside() == "body", "Enter opens it too");
    screen.frames(3);

    // Chosen by a click, one more by Ctrl, all by a frame.
    screen.click(screen.node("walk"));
    check(editing.choice().nodes == std::vector<std::string>{"walk"}, "a click chooses");
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    screen.click(screen.node("stand"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    screen.frames(2);
    check(editing.choice().nodes.size() == 2, "Ctrl adds");
    screen.click(screen.empty());
    check(editing.choice().empty(), "a click beside: nothing");
    {
        const auto& canvas = file.canvas;
        const auto low = canvas.on_screen({canvas.laid().bounds.min.x - 30.0f, canvas.laid().bounds.min.y - 30.0f});
        const auto high = canvas.on_screen({canvas.laid().bounds.max.x + 30.0f, canvas.laid().bounds.max.y + 30.0f});
        screen.drag(low, high);
        check(editing.choice().nodes.size() == 3 && editing.choice().links.size() == 3 && editing.choice().any, "a frame takes all in it");
    }
    screen.click(screen.link(0));
    check(editing.choice().links == std::vector<std::size_t>{0} && editing.choice().nodes.empty(), "a link is chosen by its line");
    screen.key(ImGuiKey_Escape);
    check(editing.choice().empty(), "Esc: nothing chosen");
    check(!file.undo.can_undo(), "choosing is no step");

    // Dragged: on the grid, one step; back by Esc.
    const auto before = *editing.node("walk")->at;
    {
        const auto from = screen.node("walk");
        const float unit = file.canvas.zoom();
        screen.drag(from, {from.x + 83.0f * unit, from.y + 38.0f * unit});
        const auto now = *editing.node("walk")->at;
        check(now.x == before.x + 80.0f && now.y == before.y + 40.0f, "a node is dragged to the grid: " + std::to_string(now.x) + ", " + std::to_string(now.y));
        check(file.undo.size() == 1, "a drag is one step: " + std::to_string(file.undo.size()));
        screen.back_and_forth("a drag");
        screen.to(screen.node("walk"));
        screen.button(0, true);
        screen.to({screen.node("walk").x + 100.0f, screen.node("walk").y});
        screen.key(ImGuiKey_Escape);
        screen.button(0, false);
        check(*editing.node("walk")->at == now && file.undo.size() == 1, "Esc gives a drag up");
    }

    // A link pulled from a node to a node, its end put elsewhere, let go in the empty.
    const auto links = editing.links().size();
    screen.drag(screen.handle("sit"), screen.node("stand"));
    check(editing.links().size() == links + 1 && editing.links().back().from == "sit" && editing.links().back().to == "stand", "a link is pulled");
    screen.back_and_forth("a link");
    screen.drag(screen.handle("walk"), screen.empty());
    check(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "let go in the empty: what to add?");
    screen.type("клип");
    screen.key(ImGuiKey_Enter);
    check(editing.nodes().size() == 4 && editing.links().back().from == "walk" && editing.links().back().to == editing.nodes().back().id, "added and linked");
    check(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "the list is gone");
    screen.back_and_forth("a node with its link");
    check(file.errors() == 1, "a clip without its name is an error: " + std::to_string(file.errors()));

    // The list by a double click and by Space; its search in English too.
    screen.twice(screen.empty());
    check(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a double click in the empty: the list");
    screen.type("blend by two");
    screen.key(ImGuiKey_Enter);
    check(editing.nodes().back().kind == "blend2d" && editing.choice().nodes.size() == 1, "found in English, added, chosen");
    screen.back_and_forth("a node");
    screen.key(ImGuiKey_Delete);
    check(editing.nodes().size() == 4, "Delete");
    screen.back_and_forth("a deletion");

    // Copied into another graph of another file.
    screen.click(screen.node("walk"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, true);
    screen.click(screen.node("stand"));
    ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, false);
    screen.frames(2);
    screen.key(ImGuiMod_Ctrl | ImGuiKey_C);
    check(clipboard.find("walk") != std::string::npos, "copied as text");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_V);
    check(editing.nodes().size() == 6 && editing.node("walk2") && editing.node("stand2"), "pasted under other names");
    check(std::count_if(editing.links().begin(), editing.links().end(), [](const graph::Link& l) { return l.from.ends_with("2") && l.to.ends_with("2"); }) == 2, "with the links between them");
    screen.back_and_forth("a paste");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    check(editing.nodes().size() == 4, "the paste taken back");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_D);
    check(editing.nodes().size() == 6, "Ctrl+D doubles");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_Z);

    const auto other = work / "disk" / "other.animgraph.json5";
    write(other, "{ version: 1, kind: \"animation\", nodes: [{ id: \"m\", kind: \"machine\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\" }] }] }\n");
    check(screen.window.open_file(other).empty() && screen.window.files().size() == 2, "another one opens in a tab");
    screen.frames(4);
    check(screen.file().title() == "other", "it is the one shown");
    check(screen.editing().enter("m"), "into its machine");
    screen.frames(4);
    screen.click(screen.empty());
    screen.key(ImGuiMod_Ctrl | ImGuiKey_V);
    check(screen.editing().nodes().size() == 3 && screen.editing().document().parameter("speed"), "pasted there, with the parameter they need");
    check(screen.window.unsaved() == 2, "two not saved");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_S);
    check(screen.window.unsaved() == 1 && read(other).find("walk") != std::string::npos, "Ctrl+S saves the one shown");

    // The menu, the zoom, the order; none of it but the order is a step.
    check(screen.window.open_file(place).empty(), "back to the first");
    screen.frames(4);
    const auto steps = file.undo.size();
    const float zoom = file.canvas.zoom();
    screen.to(screen.node("stand"));
    const auto under = screen.node("stand");
    ImGui::GetIO().AddMouseWheelEvent(0.0f, 1.0f);
    screen.frames(3);
    const auto now_at = screen.node("stand");
    check(file.canvas.zoom() > zoom && std::abs(now_at.x - under.x) < 3.0f && std::abs(now_at.y - under.y) < 6.0f, "the wheel goes to the pointer");
    const auto corner = screen.node("stand");
    screen.drag(screen.empty(), {screen.empty().x + 60.0f, screen.empty().y - 40.0f}, 2);
    check(std::abs(screen.node("stand").x - corner.x - 60.0f) < 2.0f, "the middle button drags the canvas");
    screen.key(ImGuiKey_Home);
    for (const auto& box : file.canvas.laid().boxes) {
        const auto low = file.canvas.on_screen(box.rect.min), high = file.canvas.on_screen(box.rect.max);
        check(low.x >= file.canvas.origin().x && low.y >= file.canvas.origin().y && high.x <= file.canvas.origin().x + file.canvas.room().x && high.y <= file.canvas.origin().y + file.canvas.room().y,
              "Home shows all: " + box.id);
    }
    screen.key(ImGuiKey_Escape);
    screen.click(screen.node("stand"), 1);
    check(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) && editing.choice().nodes == std::vector<std::string>{"stand"}, "the right button: the menu of what is under it");
    screen.key(ImGuiKey_Escape);
    check(file.undo.size() == steps, "no steps");

    // Written = read back, what the schema does not know kept.
    std::string error;
    check(screen.window.save_all(error) && !file.unsaved(), "saved: " + error);
    std::vector<graph::Message> messages;
    const auto again = graph::read(read(place), messages);
    check(again && graph::write(*again) == file.text, "read back as it was written");
    check(read(place).find("a later version") != std::string::npos, "a later version's fields stay");
}

// --- the file --------------------------------------------------------------------------

void file_checks(const fs::path& work) {
    Screen screen;
    screen.settings = work / "settings";
    std::string error;
    screen.project = project::create_project(work / "project", "Graphs", "graphs_test", error);
    if (!screen.project) return check(false, "the project: " + error);
    const auto content = screen.project->content();
    write(content / "Models" / "somebody.animgraph.json5", std::string("// what this is\n") + walk_text);
    screen.frames(1);
    check(screen.window.open_source("Models/somebody.animgraph.json5").empty(), "a project's graph opens");
    screen.frames(3);
    auto& file = screen.file();
    check(file.place.source == "Models/somebody.animgraph.json5" && file.comments, "it knows its source and that the file has comments");

    // Changed outside with nothing of one's own: taken at once, a step.
    const auto place = file.place.file;
    auto text = read(place);
    const auto rewrite = [&](const std::string& from, const std::string& to) {
        const auto at = text.find(from);
        check(at != std::string::npos, "the text has " + from);
        if (at != std::string::npos) text.replace(at, from.size(), to);
        write(place, text);
        std::error_code ec;
        fs::last_write_time(place, fs::last_write_time(place) + std::chrono::seconds(3), ec);
        screen.frames(70); // a second and more
    };
    rewrite("\"Somebody\"", "\"Somebody else\"");
    check(screen.editing().document().label == "Somebody else" && !file.unsaved(), "read again by itself");
    check(file.undo.undo() && screen.editing().document().label == "Somebody", "which is a step");
    screen.frames(2);
    check(file.unsaved(), "and then it is not as the file");
    // With something of one's own: asked.
    rewrite("Somebody else", "A third one");
    check(file.outside.has_value() && screen.editing().document().label == "Somebody", "with changes not saved: a question");
    file.outside.reset();
    // An error in it: what is here stays.
    check(file.undo.redo(), "again");
    file.saved = file.text = graph::write(screen.editing().document());
    screen.frames(2);
    rewrite("kind: \"animation\"", "kind: 7");
    check(screen.editing().document().kind == "animation" && !file.outside, "a broken file is not taken");
    rewrite("kind: 7", "kind: \"animation\"");

    // The autosave: what is not saved, as files; put back.
    screen.editing().set_label("Kept");
    screen.frames(2);
    std::vector<editor::UnsavedPart> parts;
    screen.window.unsaved_parts(parts);
    check(parts.size() == 1 && parts[0].unit.kind == "graph" && parts[0].unit.name == "Models/somebody.animgraph.json5", "a part of the autosave");
    if (parts.size() == 1) {
        const auto make = screen.window.unsaved_files(parts[0]);
        const auto files = make ? make() : std::vector<project::AutosaveFile>{};
        check(files.size() == 1 && files[0].path == "Content/Models/somebody.animgraph.json5" && files[0].bytes.find("Kept") != std::string::npos, "its file: " + (files.empty() ? std::string() : files[0].path));
        if (files.size() == 1) {
            Screen later;
            later.project = screen.project;
            later.settings = screen.settings;
            later.frames(1);
            const auto why = later.window.restore({.unit = parts[0].unit, .note = parts[0].note, .files = files});
            check(why.empty() && later.window.unsaved() == 1 && later.editing().document().label == "Kept", "put back, not saved: " + why);
            later.frames(3);
            check(later.file().undo.can_undo(), "and may be undone");
        }
    }
    check(screen.window.unsaved_names() == std::vector<std::string>{"somebody"}, "what is not saved, by its name");
    check(screen.window.save_all(error) && screen.saved == 1 && read(place).find("//") == std::string::npos, "saved: the project is told");

    // A new one: beside the model of its name.
    screen.window.ask_new(editor::graph_kinds().front(), "Models", "crane");
    screen.frames(4);
    check(ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId), "a name is asked for");
    screen.key(ImGuiKey_Enter);
    check(fs::exists(content / "Models" / "crane.animgraph.json5") && screen.file().title() == "crane", "made and open");
    check(!screen.file().unsaved() && screen.editing().nodes().size() == 1, "with something to begin with");
    screen.window.ask_new(editor::graph_kinds().front(), "Models", "crane");
    screen.frames(4);
    screen.key(ImGuiKey_Enter);
    check(fs::exists(content / "Models" / "crane2.animgraph.json5"), "a name nobody has");

    // The game's own files, of an archive or a folder: only looked at.
    write(work / "game" / "GLOBAL" / "OPENRTS" / "PEOPLE" / "person.animgraph.json5", walk_text);
    write(work / "mod" / "models" / "thing.animgraph.json5", walk_text);
    screen.vfs->mount_directory(work / "game", {.layer = core::VfsLayer::folder});
    screen.vfs->mount_directory(work / "mod", {.layer = core::VfsLayer::mod});
    screen.vfs->build_index();
    screen.frames(1);
    check(screen.window.open_game("GLOBAL/OPENRTS/PEOPLE/person.animgraph.json5").empty() && screen.file().read_only, "the game's: read only");
    screen.frames(4);
    const auto steps = screen.file().undo.size();
    screen.click(screen.node("body"));
    screen.key(ImGuiKey_Delete);
    screen.key(ImGuiMod_Ctrl | ImGuiKey_D);
    check(screen.editing().nodes().size() == 1 && screen.file().undo.size() == steps, "nothing changes it");
    screen.key(ImGuiKey_Enter);
    check(screen.editing().inside() == "body", "but it is looked into");
    check(screen.window.open_game("models/thing.animgraph.json5").empty() && !screen.file().read_only && screen.file().place.file == work / "mod" / "models" / "thing.animgraph.json5", "a mod's folder: worked on");
    check(!screen.window.open_game("models/none.animgraph.json5").empty(), "a file that is not there: said");
    write(work / "disk" / "bad.animgraph.json5", "{ version: 1, kind: \"animation\", nodes: [{ kind: \"clip\" }] }");
    check(!screen.window.open_file(work / "disk" / "bad.animgraph.json5").empty(), "one that would lose something: refused");
    // The project closed: its graphs stay open, of the disk now.
    const auto open = screen.window.files().size();
    screen.project.reset();
    screen.frames(2);
    check(screen.window.files().size() == open && std::all_of(screen.window.files().begin(), screen.window.files().end(), [](const auto& f) { return f->place.source.empty(); }), "the project closed: its graphs stay");
}

// --- another kind, with pins --------------------------------------------------------------

graph::Schema pins_schema() {
    graph::Schema s;
    s.kind = "pins_test";
    s.label = "Test";
    s.parameters = {graph::ParameterType::real};
    s.nodes.push_back({.name = "number", .label = "A number of the test", .group = "Values", .properties = {{.name = "value", .kind = graph::PropertyKind::real, .label = "Value", .otherwise = graph::number(0.0)}},
                       .pins = {{.name = "out", .type = "number", .input = false}}});
    s.nodes.push_back({.name = "text", .label = "A text of the test", .group = "Values", .pins = {{.name = "out", .type = "text", .input = false}}});
    s.nodes.push_back({.name = "add", .label = "A sum of the test", .group = "Work",
                       .pins = {{.name = "a", .type = "number"}, {.name = "b", .type = "number"}, {.name = "sum", .type = "number", .input = false}}});
    s.top = {.name = "script", .label = "Script", .contains = {"number", "text", "add"}, .links = graph::LinkKind{.name = "wire", .label = "Wire", .pins = true}};
    return s;
}

void pins_checks(const fs::path& work) {
    static const auto schema = pins_schema();
    editor::add_graph_kind({.schema = &schema, .extension = ".pinstest.json5", .what = "Graph editor", .file = "test"});
    const auto place = work / "disk" / "a.pinstest.json5";
    write(place, R"({ version: 1, kind: "pins_test", nodes: [
        { id: "one", kind: "number", at: [0, 0] }, { id: "word", kind: "text", at: [0, 160] }, { id: "sum", kind: "add", at: [400, 0] } ], links: [] })");
    Screen screen;
    check(screen.window.open_file(place).empty(), "a graph of another kind opens in the same window");
    screen.frames(5);
    auto& editing = screen.editing();
    check(screen.file().messages.empty(), "its schema has nothing against it");
    screen.drag(screen.pin("one", "out"), screen.pin("sum", "a"));
    check(editing.links().size() == 1 && editing.links()[0].from_pin == "out" && editing.links()[0].to_pin == "a", "pin to pin");
    screen.back_and_forth("a wire");
    // The wrong type: not joined, and why is said.
    const auto why = editing.why_not_link("word", "out", "sum", "b");
    check(why.find("text") != std::string::npos && why.find("number") != std::string::npos, "why not: " + why);
    screen.drag(screen.pin("word", "out"), screen.pin("sum", "b"));
    check(editing.links().size() == 1, "pins of different types are not joined");
    // From an input back to an output.
    screen.drag(screen.pin("sum", "b"), screen.pin("one", "out"));
    check(editing.links().size() == 2 && editing.links()[1].from == "one" && editing.links()[1].to_pin == "b", "pulled backwards");
    // Taken off its pin and let go in the empty: gone.
    screen.drag(screen.pin("sum", "b"), screen.empty());
    check(editing.links().size() == 1, "pulled off");
    screen.key(ImGuiKey_Escape);
    // Only the kinds that fit the pin are offered.
    check(editing.may_link_new("add", "one", "out", true) && !editing.may_link_new("text", "one", "out", true), "what may be linked with a pin");
    check(editor::graph_pin_colour(schema, "number").x != editor::graph_pin_colour(schema, "text").x, "the types' colours differ");
}

// --- the animation's own ----------------------------------------------------------------------

void animation_checks(const fs::path& work) {
    const fs::path models = fs::path(OPENRTS_SOURCE_DIR) / "sdk" / "mods" / "examples" / "water_crane" / "models";
    fs::create_directories(work / "crane");
    for (const char* name : {"crane.animgraph.json5", "crane.glb"}) fs::copy_file(models / name, work / "crane" / name, fs::copy_options::overwrite_existing);
    Screen screen;
    screen.settings = work / "settings";
    mcp::Endpoint endpoint({.name = "openrts-editor", .title = "test", .version = "0", .instructions = "test"}, "t", 1);
    screen.window.add_tools(endpoint);
    bool failed = false;
    call_tool(endpoint, "graph_read", "{}", failed);
    check(failed, "no graph: said");
    check(screen.window.open_file(work / "crane" / "crane.animgraph.json5").empty(), "the crane's graph opens");
    check(screen.wait([&] { return screen.file().companion->live() != nullptr; }), "the model beside it is read and plays it");
    auto& file = screen.file();
    auto& companion = *file.companion;
    const auto clips = companion.names("clip");
    check(clips.size() == 3 && !clips.front().note.empty(), "its clips are the names: " + std::to_string(clips.size()));
    check(!companion.names("bone").empty() && companion.names("bogey").empty(), "its bones too");
    check(file.messages.empty(), "nothing wrong with it");
    screen.frames(5);
    const auto* live = companion.live();
    check(live && live->nodes.contains("arm/aside") && live->nodes.at("arm/aside").weight == 1.0f && live->nodes.at("arm/aside").current, "what plays is told");
    // A parameter: the transition goes, seen on its link.
    auto said = call_tool(endpoint, "graph_preview", R"({"parameters":{"out":true},"step":0.5})", failed);
    check(!failed, "the parameters: " + said);
    live = companion.live();
    const auto along = live ? live->links.find("arm") : std::map<std::string, std::map<std::size_t, editor::GraphLive::Link>>::const_iterator{};
    check(live && along != live->links.end() && along->second.contains(0) && along->second.at(0).share > 0.0f && along->second.at(0).share < 1.0f, "it goes along the first link");
    // The state made the current one from the canvas.
    check(companion.may_enter(screen.editing().document(), "arm/aside") && !companion.may_enter(screen.editing().document(), "arm"), "a state may be made the current one");
    call_tool(endpoint, "graph_preview", R"({"parameters":{"out":false}})", failed);
    companion.enter("arm/aside");
    screen.frames(2);
    check(companion.live()->nodes.at("arm/aside").current && companion.live()->links.find("arm") == companion.live()->links.end(), "at once");
    // An edit goes to it at once; an error: it plays as before, the error said.
    said = call_tool(endpoint, "graph_edit", R"({"commands":[{"op":"enter","path":"arm"},{"op":"set","node":"out","name":"clip","value":"nothing"}]})", failed);
    check(!failed && said.find("nothing") != std::string::npos, "an edit by the tools, its error said: " + said.substr(0, 300));
    screen.frames(3);
    check(file.errors() == 1 && companion.live(), "an error of the model's: it goes on as it was");
    screen.key(ImGuiMod_Ctrl | ImGuiKey_Z);
    check(file.errors() == 0, "undone");
    // All or nothing.
    const auto text = file.text;
    call_tool(endpoint, "graph_edit", R"({"commands":[{"op":"enter","path":"arm"},{"op":"add","kind":"clip","id":"more"},{"op":"link","from":"more","to":"nowhere"}]})", failed);
    screen.frames(2);
    check(failed && file.text == text, "a wrong command: none is done");
    said = call_tool(endpoint, "graph_edit",
                     R"({"commands":[{"op":"enter","path":"arm"},{"op":"add","kind":"clip","id":"more","at":[600,0],"properties":{"clip":"jolt"}},{"op":"link","from":"out","to":"more","properties":{"after":2}},)"
                     R"({"op":"parameter","name":"tempo","type":"float","default":1,"min":0,"max":3},{"op":"set","node":"more","name":"speed","value":"tempo"},{"op":"rename","node":"more","to":"last"},{"op":"arrange"}]})",
                     failed);
    screen.frames(2);
    check(!failed && screen.editing().node("last") && screen.editing().links().back().to == "last" && screen.editing().document().parameter("tempo"), "several commands: " + said.substr(0, 300));
    const auto steps = file.undo.size();
    call_tool(endpoint, "graph_history", R"({"action":"undo"})", failed);
    screen.frames(2);
    check(!failed && file.undo.size() == steps - 1 && file.text == text, "are one step");
    call_tool(endpoint, "graph_history", R"({"action":"redo"})", failed);
    said = call_tool(endpoint, "graph_read", R"({"inside":"arm","schema":true})", failed);
    check(!failed && said.find("\"last\"") != std::string::npos && said.find("nodes_in_it_have") != std::string::npos, "read with the schema");
    said = call_tool(endpoint, "graph_view", R"({"inside":"arm","choose":["last"],"show":"chosen"})", failed);
    check(!failed && said.find("\"handle\"") != std::string::npos, "the places on the screen: " + said.substr(0, 400));
    // The model is remembered beside the project, not in the graph.
    said = call_tool(endpoint, "graph_preview", R"({"model":"crane.glb"})", failed);
    check(!failed && fs::exists(work / "settings" / "graph_models.json5") && file.text.find("glb") == std::string::npos, "the model chosen is kept apart: " + said.substr(0, 200));
    call_tool(endpoint, "graph_history", R"({"action":"close"})", failed);
    check(failed, "not saved: not closed");
    call_tool(endpoint, "graph_history", R"({"action":"close","discard":true})", failed);
    check(!failed && !screen.window.shown(), "closed");
    call_tool(endpoint, "graph_open", R"({"file":")" + (work / "crane" / "made.animgraph.json5").generic_string() + R"(","new":true})", failed);
    check(!failed && fs::exists(work / "crane" / "made.animgraph.json5") && screen.window.shown(), "a new one by the tools");
    // Every size of the window draws, the panels beside each other or as tabs.
    check(screen.window.open_file(work / "crane" / "crane.animgraph.json5").empty(), "the crane again");
    for (const ImVec2 size : {ImVec2{2560.0f, 1440.0f}, ImVec2{1280.0f, 720.0f}, ImVec2{800.0f, 600.0f}, ImVec2{420.0f, 600.0f}, ImVec2{300.0f, 200.0f}}) {
        screen.size = size;
        screen.frames(4);
        screen.editing().choose_all();
        screen.frames(3);
        screen.editing().choose_none();
        screen.frames(2);
    }
}

// --- a big one ----------------------------------------------------------------------------------

void big_checks(const fs::path& work) {
    graph::Document big{.kind = "animation"};
    graph::Node machine{.id = "m", .kind = "machine"};
    for (int i = 0; i < 500; ++i) {
        graph::Node n{.id = "state" + std::to_string(i), .kind = "clip", .at = graph::Point{static_cast<float>(i % 25) * 260.0f, static_cast<float>(i / 25) * 160.0f}};
        n.properties.set("clip", graph::text("walk"));
        machine.nodes.push_back(std::move(n));
        if (i > 0) machine.links.push_back({.from = "state" + std::to_string(i - 1), .to = "state" + std::to_string(i)});
        if (i > 0) machine.links.push_back({.from = "state" + std::to_string(i), .to = "state" + std::to_string(i / 2)});
    }
    big.nodes.push_back(std::move(machine));
    const auto place = work / "disk" / "big.animgraph.json5";
    write(place, graph::write(big));
    Screen screen;
    screen.size = {1920.0f, 1080.0f};
    check(screen.window.open_file(place).empty(), "500 nodes open");
    screen.frames(3);
    check(screen.editing().enter("m"), "into them");
    screen.frames(5);
    const auto time = [&](const char* what) {
        float most = 0.0f, sum = 0.0f;
        for (int i = 0; i < 60; ++i) {
            screen.frame();
            sum += screen.file().canvas.draw_ms();
            most = (std::max)(most, screen.file().canvas.draw_ms());
        }
        std::cout << "a canvas of 500 nodes and 998 links, " << what << ": " << sum / 60.0f << " ms, at most " << most << " ms\n";
        return sum / 60.0f;
    };
    const float all = time("all of it in sight");
    screen.file().canvas.set_zoom(1.0f);
    screen.frames(2);
    const float near = time("at 100 %");
    // (A generous limit: other programs run on the machine too.)
    check(all < 16.0f && near < 16.0f, "a frame of a big graph");
}

// --- the editor round it ----------------------------------------------------------------------------

void editor_checks(const fs::path& work) {
    std::string error;
    const auto made = project::create_project(work / "whole", "Whole", "whole_test", error);
    if (!made) return check(false, "the project: " + error);
    write(made->content() / "Models" / "somebody.animgraph.json5", walk_text);
    tests::Editor e;
    e.check = [](const bool ok, const std::string& what) { check(ok, what); };
    e.port = tests::free_port();
    e.host = std::make_unique<editor::Host>(editor::Options{.layout_file = work / "editor" / "layout.ini", .settings_file = work / "editor" / "editor.json5", .version = "test", .mcp_port = e.port, .mcp_token = tests::Editor::token, .installation = work / "game", .project = made->root});
    e.host->set_bridge(e.bridge);
    e.step(5);
    e.settle(false);
    e.made("graph_open", R"({"file":"Models/somebody.animgraph.json5"})");
    e.step(6);
    const auto* window = ImGui::FindWindowByName(editor::GraphWindow::window);
    check(window && window->WasActive && window->DockId != 0, "the graph's window is docked in the editor");
    const auto* edit = ImGui::FindWindowByName("###editor_edit");
    check(window && edit && window->DockId == edit->DockId, "beside Edit");
    e.made("graph_edit", R"({"commands":[{"op":"rename","node":"body","to":"whole"}]})");
    e.step(6); // (the window comes to the front)
    // The Edit menu undoes in it, though the menu has the keys meanwhile.
    e.menu("Edit", ui::trf("Undo: %s", ui::tr("Changes through MCP")).c_str());
    e.step(3);
    check(e.call("graph_read", "{}").find("whole") == std::string::npos, "undone from the menu");
    e.made("graph_history", R"({"action":"redo"})");
    e.step(6);
    // Over the whole window and back; another window asked for: back by itself.
    const auto docked = window ? window->Size : ImVec2{};
    e.made("graph_view", R"({"full":true})");
    e.step(4);
    const auto* full = tests::Editor::dialog(editor::GraphWindow::full_window);
    check(full && full->Size.y > docked.y + 100.0f && full->Size.x >= e.display.x - 1.0f && !window->WasActive, "over the whole window");
    e.made("show_window", R"({"window":"assets"})");
    e.step(5);
    check(!tests::Editor::dialog(editor::GraphWindow::full_window) && window->WasActive && window->DockId != 0, "and back in its place");
    // A small screen: over the whole window by itself, once.
    e.made("graph_history", R"({"action":"save"})");
    e.made("graph_history", R"({"action":"close"})");
    e.display = {1100.0f, 600.0f};
    e.step(5);
    e.made("graph_open", R"({"file":"Models/somebody.animgraph.json5"})");
    e.step(12);
    check(tests::Editor::dialog(editor::GraphWindow::full_window) != nullptr, "a small screen: over the whole window by itself");
    e.made("graph_edit", R"({"commands":[{"op":"rename","node":"whole","to":"again"}]})");
    e.step(6);
    // Quit with it not saved: asked.
    e.file_menu(ui::tr("Quit"));
    e.step(3);
    if (!e.asks()) {
        // (The viewer asks the host whether it may close.)
        check(!e.host->may_close(), "closing waits");
        e.step(3);
    }
    check(e.asks(), "not saved: a question");
    if (e.asks()) e.button("###close_editor", "Save and close");
    e.step(3);
    check(read(made->content() / "Models" / "somebody.animgraph.json5").find("again") != std::string::npos, "saved with the rest");
    e.host.reset();
}

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::russian);
    const auto work = tests::test_temp_folder("openrts_editor_graph_test");
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);
    const auto run = [&](const auto& checks) {
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        own_clipboard();
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.AddFocusEvent(true);
        checks(work);
        ImGui::DestroyContext();
    };
    run(canvas_checks);
    run(file_checks);
    run(pins_checks);
    run(animation_checks);
    run(big_checks);
    run(editor_checks);
    fs::remove_all(work, ec);
    if (failures == 0) std::cout << "the graph window: all good\n";
    return failures == 0 ? 0 : 1;
}
