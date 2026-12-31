// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The graph editor without its window (docs/graph-editor.md): the canvas's
// view, boxes, arcs and pins, what is under the mouse, putting in order; every
// command with its undo and its redo; copying with new names; a kind of graph
// with pins of its own types made here, as a script's will be; the people's
// own graphs. `openrts_graph_canvas_test --bench`: a graph of 500 nodes.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <openrts/anim/schema.hpp>
#include <openrts/graph/canvas.hpp>
#include <openrts/graph/editing.hpp>
#include <openrts/ui/text.hpp>

using namespace openrts;
using namespace openrts::graph;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}

[[nodiscard]] bool near(const Point a, const Point b, const float within = 0.01f) { return std::fabs(a.x - b.x) <= within && std::fabs(a.y - b.y) <= within; }

[[nodiscard]] Document parsed(const std::string& text) {
    std::vector<Message> messages;
    auto document = read(text, messages);
    for (const auto& m : messages) check(m.severity != Message::Severity::error, "the test's graph is read: " + m.shown());
    check(document.has_value(), "the test's graph is read");
    return document ? *document : Document{};
}

constexpr const char* man = R"({
  version: 1, kind: "animation", label: "A man",
  parameters: [
    { name: "speed", type: "float", min: 0, max: 5, unit: "m/s" },
    { name: "seated", type: "bool" },
    { name: "wave", type: "trigger" },
  ],
  masks: [{ name: "upper", bones: ["chest"] }],
  nodes: [
    { id: "body", kind: "machine", at: [0, 0], start: "stand",
      nodes: [
        { id: "stand", kind: "clip", at: [0, 0], clip: "stand" },
        { id: "walk", kind: "clip", at: [400, 0], clip: "walk" },
        { id: "sit", kind: "clip", at: [200, 300], clip: "sit" },
      ],
      links: [
        { from: "stand", to: "walk", time: 0.25, when: ["speed > 0.2"] },
        { from: "walk", to: "stand", time: 0.25, when: ["speed < 0.1"] },
        { from: "*", to: "sit", time: 0.4, when: ["seated"] },
      ] },
    { id: "arm", kind: "clip", at: [0, 200], clip: "wave", mask: "upper", weight: 0.5 },
  ],
  links: [],
})";

// A kind of graph with pins, as a script's: numbers, yes and no, texts, and
// the order things are done in.
[[nodiscard]] const Schema& script() {
    static const Schema schema = [] {
        Schema s{.kind = "test-script", .label = "Script (test)"};
        s.parameters = {ParameterType::real, ParameterType::boolean};
        s.nodes = {
            {.name = "begin", .label = "When it begins", .group = "Events", .pins = {{.name = "then", .label = "", .type = "order", .input = false}}},
            {.name = "number", .label = "Number", .group = "Values", .properties = {{.name = "value", .kind = PropertyKind::real, .label = "Value", .otherwise = number(0)}},
             .pins = {{.name = "out", .label = "", .type = "number", .input = false}}},
            {.name = "sum", .label = "Sum", .group = "Values",
             .pins = {{.name = "a", .label = "a", .type = "number"}, {.name = "b", .label = "b", .type = "number"}, {.name = "out", .label = "sum", .type = "number", .input = false}}},
            {.name = "more", .label = "Greater", .group = "Values",
             .pins = {{.name = "a", .label = "a", .type = "number"}, {.name = "b", .label = "b", .type = "number"}, {.name = "out", .label = "", .type = "bool", .input = false}}},
            {.name = "if", .label = "If", .group = "Order",
             .pins = {{.name = "in", .label = "", .type = "order", .many = true}, {.name = "is", .label = "is", .type = "bool"}, {.name = "yes", .label = "yes", .type = "order", .input = false}, {.name = "no", .label = "no", .type = "order", .input = false}}},
            {.name = "say", .label = "Write to the log", .group = "Order",
             .pins = {{.name = "in", .label = "", .type = "order", .many = true}, {.name = "what", .label = "what", .type = ""}, {.name = "then", .label = "", .type = "order", .input = false}}},
        };
        s.top = {.name = "top", .label = "Script", .links = LinkKind{.name = "wire", .label = "Wire", .pins = true}};
        for (const auto& k : s.nodes) s.top.contains.push_back(k.name);
        return s;
    }();
    return schema;
}

[[nodiscard]] std::string check_text(const Document& document, const Schema& schema) {
    std::string out;
    for (const auto& m : graph::check(document, schema)) out += m.shown() + "; ";
    return out;
}

[[nodiscard]] Canvas laid(const Editing& e) {
    CanvasWords words;
    words.link = [](const Link& l) {
        const auto* when = l.properties.find("when");
        return when && !when->items.empty() ? when->items.front().string : std::string();
    };
    words.any = "Any";
    return lay_out(e.canvas(), words);
}

// The steps an editor's undo has.
struct Undo {
    std::vector<std::pair<Editing::State, Editing::State>> steps;
    std::vector<std::string> names;
    void listen(Editing& e) {
        e.on_step([this](const std::string& name, const Editing::State& before, const Editing::State& after) {
            steps.emplace_back(before, after);
            names.push_back(name);
        });
    }
};

// --- the view ----------------------------------------------------------------------

void view_test() {
    CanvasView v{.at = {100, 50}, .zoom = 0.5f};
    const Point mouse{300, 200};
    const auto held = v.to_canvas(mouse);
    v.zoom_at(mouse, 1.7f);
    check(near(v.to_canvas(mouse), held), "what is under the mouse stays there as the wheel turns");
    for (int i = 0; i < 100; ++i) v.zoom_at(mouse, 1.2f);
    check(v.zoom == CanvasView::most && near(v.to_canvas(mouse), held, 0.1f), "the wheel has an end, the point stays");
    for (int i = 0; i < 100; ++i) v.zoom_at(mouse, 0.8f);
    check(v.zoom == CanvasView::least, "and the other end");
    const Rect all{{-500, -200}, {1500, 900}};
    const Point size{800, 600};
    v.show(all, size, 40, 1.0f);
    const auto shown = v.shown(size);
    check(shown.min.x <= all.min.x && shown.max.x >= all.max.x && shown.min.y <= all.min.y && shown.max.y >= all.max.y, "\"show all\" shows all");
    check(near(shown.centre(), all.centre(), 0.5f), "in the middle");
    v.show({{0, 0}, {100, 30}}, size, 40, 1.0f);
    check(v.zoom == 1.0f, "a small thing is not blown up");
    v = {.at = {0, 0}, .zoom = 1.0f};
    v.bring({{900, 100}, {1000, 150}}, size, 20);
    check(near(v.at, {220, 0}), "brought in by the shortest way");
    v.bring({{300, 100}, {400, 150}}, size, 20);
    check(near(v.at, {220, 0}), "and what is in sight moves nothing");
    v.drag({-30, 10});
    check(near(v.at, {250, -10}), "the canvas goes with the hand");
    check(snapped({31, -29}) == Point{40, -20}, "the grid");
}

// --- the boxes, the links, the mouse --------------------------------------------------

void canvas_test() {
    Editing e(anim::graph_schema(), parsed(man));
    auto top = laid(e);
    check(top.boxes.size() == 2 && top.wires.empty() && !top.boxes[0].handle, "the layers: boxes, no links, no \"any\"");
    check(e.enter("body"), "a node with a graph inside is entered");
    check(!e.enter("arm") && e.inside() == "body", "one without is not");
    const auto c = laid(e);
    check(c.boxes.size() == 4 && c.wires.size() == 3, "three states and the \"any\" source, three links");
    const int any = c.box_of("*"), stand = c.box_of("stand"), walk = c.box_of("walk"), sit = c.box_of("sit");
    check(any == 3 && c.boxes[3].is_any(), "the \"any\" source is the last");
    check(c.boxes[3].rect.max.x < c.boxes[static_cast<std::size_t>(sit)].rect.min.x && c.boxes[3].handle, "it stands left of the others with a handle");
    // Two that lead there and back stand apart.
    const auto there = c.wires[0].point(0.5f), back = c.wires[1].point(0.5f);
    check(std::fabs(there.y - back.y) > 30.0f, "a link there and one back do not merge: " + std::to_string(there.y - back.y));
    check(!c.wires[0].label.meets(c.wires[1].label), "nor do their words");
    for (const auto& w : c.wires) {
        const auto& to = c.boxes[static_cast<std::size_t>(w.to)].rect;
        const auto end = w.curve[3];
        const bool edge = std::fabs(end.x - to.min.x) < 0.1f || std::fabs(end.x - to.max.x) < 0.1f || std::fabs(end.y - to.min.y) < 0.1f || std::fabs(end.y - to.max.y) < 0.1f;
        check(edge && to.grown(0.1f).has(end), "a link ends at its node's edge");
        check(hit(c, w.point(0.25f), 4.0f).what != Hit::What::nothing, "a link is under the mouse on its line");
    }
    const auto on = [&](const Point p) { return hit(c, p, 4.0f); };
    check(on(c.boxes[static_cast<std::size_t>(stand)].rect.centre()) == Hit{.what = Hit::What::node, .box = stand}, "a node under the mouse");
    check(on(*c.boxes[static_cast<std::size_t>(walk)].handle) == Hit{.what = Hit::What::handle, .box = walk}, "its handle");
    check(on(there) == Hit{.what = Hit::What::link, .wire = 0} && on(back) == Hit{.what = Hit::What::link, .wire = 1}, "each of the two links");
    check(on(c.wires[0].label.centre()).what == Hit::What::link, "a link by its words");
    check(!on({-3000, -3000}), "nothing where there is nothing");
    const auto t = taken(c, {{-10, -10}, {700, 120}});
    check(t.boxes == std::vector<int>{stand, walk}, "a rectangle takes what it touches");
    check(!t.wires.empty() && std::find(t.wires.begin(), t.wires.end(), 2) == t.wires.end(), "and the links it has whole");
    // The same way twice: apart too.
    check(e.link("stand", "", "walk", "").empty(), "a second link the same way");
    const auto two = laid(e);
    check(std::fabs(two.wires[0].point(0.5f).y - two.wires[3].point(0.5f).y) > 20.0f, "two links one way stand apart");
}

void order_test() {
    Editing e(anim::graph_schema(), parsed(man));
    (void)e.enter("body");
    const auto apart = [](const std::vector<Rect>& rects) {
        for (std::size_t i = 0; i < rects.size(); ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (rects[i].meets(rects[j])) return false;
        return true;
    };
    const auto moved = [](const Canvas& c, const std::vector<Point>& places) {
        std::vector<Rect> out;
        for (std::size_t i = 0; i < places.size(); ++i) out.push_back({places[i], places[i] + Point{c.boxes[i].rect.width(), c.boxes[i].rect.height()}});
        return out;
    };
    const auto c = laid(e);
    const auto places = arrange(c, e.canvas(), 0);
    check(places.size() == 4 && apart(moved(c, places)), "put in order, nothing lies on anything");
    check(places[1].x > places[0].x, "what the first state leads to is to its right");
    for (const auto& p : places) check(p == snapped(p), "on the grid");
    // A blend's clips by their values.
    Document blend{.kind = "animation"};
    blend.nodes.push_back({.id = "go", .kind = "blend1d"});
    blend.parameters.push_back({.name = "speed"});
    Editing b(anim::graph_schema(), blend);
    (void)b.enter("go");
    std::string id;
    for (const double v : {2.0, 0.0, 1.0}) {
        Properties p;
        p.set("value", number(v));
        check(b.add("clip", {0, 0}, id, {}, p).empty(), "a clip in a blend");
    }
    const auto row = arrange(laid(b), b.canvas(), -1);
    check(row[1].x < row[2].x && row[2].x < row[0].x && row[0].y == row[1].y, "a blend's clips stand by their values");
    // Pins: a node after all it takes from.
    Editing s(script(), Document{.kind = "test-script"});
    std::string n1, sum, say;
    (void)s.add("say", {0, 0}, say);
    (void)s.add("sum", {0, 0}, sum);
    (void)s.add("number", {0, 0}, n1);
    check(s.link(n1, "out", sum, "a").empty() && s.link(sum, "out", say, "what").empty(), "pins linked");
    const auto steps = arrange(laid(s), s.canvas(), -1);
    check(steps[2].x < steps[1].x && steps[1].x < steps[0].x, "from left to right as the values go");
    // Align.
    const std::vector<Rect> three{{{0, 0}, {100, 40}}, {{300, 20}, {360, 60}}, {{120, 200}, {200, 260}}};
    for (const auto& p : align(three, Align::left)) check(p.x == 0, "along the left");
    const auto right = align(three, Align::right);
    check(right[0].x == 260 && right[1].x == 300 && right[2].x == 280, "along the right");
    const auto across = align(three, Align::across);
    check(across[0].x == 0 && std::fabs((across[2].x - 100) - (across[1].x - across[2].x - 80)) < 0.01f && across[1].x == 300, "even gaps");
}

// --- the commands: each one step, its undo and its redo ---------------------------------------

void commands_test() {
    const auto original = parsed(man);
    Editing e(anim::graph_schema(), original);
    Undo undo;
    undo.listen(e);
    (void)e.enter("body");
    check(undo.steps.empty(), "opening a graph is no step");
    // Whatever is done: one step, the undo gives back the very same file, the redo the other.
    const auto one = [&](const std::string& what, const auto& act) {
        const auto before = write(e.document());
        const auto steps = undo.steps.size();
        const auto error = act();
        check(error.empty(), what + ": " + error);
        const auto after = write(e.document());
        check(undo.steps.size() == steps + 1, what + " is one step, not " + std::to_string(undo.steps.size() - steps));
        check(before != after, what + " changes the graph");
        if (undo.steps.size() == steps) return;
        const auto step = undo.steps.back();
        e.put(step.first);
        check(write(e.document()) == before, what + ": the undo gives back what was");
        e.put(step.second);
        check(write(e.document()) == after, what + ": the redo does it again");
        std::vector<Message> messages;
        const auto again = read(after, messages);
        check(again && write(*again) == after, what + ": what is written is read back the same");
    };
    std::string id;
    one("add", [&] { return e.add("clip", {603, 311}, id); });
    check(id == "clip" && e.node("clip")->at == Point{600, 320} && e.choice().has("clip"), "the new one is on the grid and chosen");
    one("link", [&] { return e.link("walk", "", "clip", ""); });
    check(e.links().back().from == "walk" && e.choice().links == std::vector<std::size_t>{3}, "a new link is the last one and chosen");
    one("a link from any", [&] { return e.link("*", "", "stand", ""); });
    one("add linked", [&] { return e.add_linked("clip", {800, 0}, "walk", "", true, id); });
    check(e.links().back().from == "walk" && e.links().back().to == id && e.choice().has(id), "a new node with its link");
    one("the link's end", [&] { return e.relink(0, true, "sit", ""); });
    check(e.links()[0].to == "sit" && e.links()[0].properties.find("when"), "the link leads elsewhere with its condition");
    const auto set = [&](const Owner& owner, const char* name, const Value& v) {
        e.set(std::span(&owner, 1), name, v);
        return std::string();
    };
    one("a property", [&] { return set({.what = Owner::What::node, .node = "walk"}, "loop", boolean(false)); });
    one("a link's property", [&] { return set({.what = Owner::What::link, .link = 1}, "time", number(0.5)); });
    one("the document's property", [&] { return set({}, "transition", number(0.3)); });
    one("a property taken back", [&] {
        const Owner owner{.what = Owner::What::node, .node = "walk"};
        e.unset(std::span(&owner, 1), "loop");
        return std::string();
    });
    one("a note", [&] {
        e.set_note({.what = Owner::What::node, .node = "walk"}, "At a walk");
        return std::string();
    });
    one("the name of the graph", [&] {
        e.set_label("Another man");
        return std::string();
    });
    // A drag: many frames, one step; the grid from where it began.
    one("a drag", [&] {
        e.choose({.nodes = {"stand", "walk"}, .links = {}});
        e.begin("Move");
        for (int i = 1; i <= 57; ++i) e.move_chosen({static_cast<float>(i), 3.0f}, true);
        e.end();
        return std::string();
    });
    check(e.node("stand")->at == Point{60, 0} && e.node("walk")->at == Point{460, 0}, "both by the same, on the grid");
    one("the \"any\" source moved", [&] {
        e.choose({.nodes = {}, .links = {}, .any = true});
        e.begin("Move");
        for (int i = 1; i <= 10; ++i) e.move_chosen({static_cast<float>(-10 * i), 0}, true, Point{-300, 40});
        e.end();
        return std::string();
    });
    check(e.canvas().any_at == Point{-400, 40}, "its place is kept in the file");
    // A drag thrown away.
    const auto was = write(e.document());
    const auto count = undo.steps.size();
    e.choose({.nodes = {"stand"}, .links = {}});
    e.begin("Move");
    e.move_chosen({500, 500}, true);
    e.cancel();
    check(write(e.document()) == was && undo.steps.size() == count, "a drag thrown away leaves nothing");
    e.begin("Nothing");
    e.end();
    e.choose({.nodes = {"sit"}, .links = {}});
    check(undo.steps.size() == count, "what changes nothing is no step");
    one("rename", [&] { return e.rename("stand", "idle"); });
    check(e.outer_node()->properties.text_or("start", "") == "idle" && e.links()[1].to == "idle", "the start and the links follow the new name");
    check(!e.rename("idle", "walk").empty() && !e.rename("idle", "a b").empty(), "a name that is taken or bad is refused");
    one("rename a parameter", [&] { return e.rename_parameter("speed", "pace"); });
    check(e.links()[1].properties.find("when")->items[0].string == "pace < 0.1", "the conditions follow: " + e.links()[1].properties.find("when")->items[0].string);
    check(uses_of_parameter(e.document(), e.schema(), "pace") == 2 && uses_of_parameter(e.document(), e.schema(), "speed") == 0, "uses are counted");
    one("add a parameter", [&] { return e.add_parameter(ParameterType::integer, "state", id); });
    one("a parameter's limits", [&] {
        auto p = *e.document().parameter("state");
        p.min = 0, p.max = 4, p.label = "State";
        return e.set_parameter("state", p);
    });
    one("the parameters' order", [&] {
        e.shift_parameter("state", false);
        return std::string();
    });
    one("delete a parameter", [&] { return e.erase_parameter("state"); });
    one("add a mask", [&] { return e.add_record("masks", "head", id); });
    one("a mask's bones", [&] { return e.set_record("masks", "head", "bones", list({text("head")})); });
    one("rename a mask", [&] { return e.rename_record("masks", "upper", "top"); });
    check(find(e.document(), "arm")->properties.text_or("mask", "") == "top", "the layer names it by its new name");
    check(!e.rename_record("masks", "top", "head").empty(), "a mask's name that is taken is refused");
    one("delete a mask", [&] { return e.erase_record("masks", "head"); });
    one("delete", [&] {
        e.choose({.nodes = {"walk"}, .links = {}});
        return e.erase_chosen();
    });
    check(!e.node("walk") && std::none_of(e.links().begin(), e.links().end(), [](const Link& l) { return l.from == "walk" || l.to == "walk"; }), "its links go with it");
    // Out to the layers: their order.
    e.leave();
    check(e.inside().empty() && e.choice().has("body"), "out again, the node chosen");
    one("a layer later", [&] {
        e.shift_chosen(true);
        return std::string();
    });
    check(e.nodes()[1].id == "body" && e.nodes()[1].at == Point{0, 200}, "the layers changed places, on the canvas too");
    // All of it undone, step after step.
    for (auto i = undo.steps.size(); i-- > 0;) e.put(undo.steps[i].first);
    check(write(e.document()) == write(original), "all undone: the file it was");
    for (const auto& s : undo.steps) e.put(s.second);
    e.put(undo.steps.front().first);
    check(write(e.document()) == write(original), "and there and back");
    for (const auto& name : undo.names) check(!name.empty(), "each step has a name");
}

// --- copying ---------------------------------------------------------------------------------

void copy_test() {
    Editing e(anim::graph_schema(), parsed(man));
    Undo undo;
    undo.listen(e);
    (void)e.enter("body");
    e.choose({.nodes = {"stand", "walk"}, .links = {}});
    const auto copied = e.copy();
    check(!copied.empty() && undo.steps.empty(), "copying is no step");
    check(e.paste(copied, Point{0, 503}).empty(), "pasted beside");
    check(undo.steps.size() == 1 && e.nodes().size() == 5 && e.links().size() == 5, "two nodes and the two links between them");
    check(e.choice().nodes == std::vector<std::string>{"stand2", "walk2"}, "with new names, chosen: " + e.choice().nodes[0]);
    check(e.node("stand2")->at == Point{0, 500} && e.node("walk2")->at == Point{400, 500}, "their places beside each other kept");
    check(e.links()[3].from == "stand2" && e.links()[3].to == "walk2" && e.links()[4].from == "walk2", "the links between the new ones");
    check(e.duplicate().empty() && undo.steps.size() == 2 && e.node("stand3")->at == Point{40, 540}, "duplicated a step aside, one step");
    e.choose_all();
    check(e.choice().nodes.size() == 7, "all chosen");
    // Into another document: the parameters and the masks they name come along.
    Document other{.kind = "animation", .label = "Another"};
    Editing o(anim::graph_schema(), other);
    check(o.paste(copied, Point{0, 0}).empty() && o.document().parameter("speed") && !o.document().parameter("seated"), "into another graph, with the parameter it names");
    e.leave();
    e.choose({.nodes = {"arm"}, .links = {}});
    const auto arm = e.copy();
    check(o.paste(arm, Point{0, 400}).empty() && o.document().properties.find("masks") && !o.document().properties.find("copied_inside"), "with the mask it names");
    check(o.document().nodes.back().properties.number_or("weight", 0) == 0.5, "with its weight");
    // From a layer into a machine: the layer's weight and mask do nothing there.
    (void)e.enter("body");
    check(e.paste(arm, Point{900, 0}).empty() && !e.node("arm")->properties.find("weight") && !e.node("arm")->properties.find("mask"), "what only a layer has stays behind");
    // Into a blend: it needs a value there.
    Document blend{.kind = "animation"};
    blend.nodes.push_back({.id = "go", .kind = "blend1d"});
    Editing b(anim::graph_schema(), blend);
    (void)b.enter("go");
    check(b.paste(arm, Point{0, 0}).empty() && b.node("arm")->properties.find("value"), "in a blend it has a value");
    e.leave();
    e.choose({.nodes = {"body"}, .links = {}});
    const auto body = e.copy();
    const auto count = e.node("body")->nodes.size();
    // Where such a node may not be: said, nothing changed.
    auto narrow = anim::graph_schema();
    narrow.top.contains = {"clip"};
    Editing n(narrow, other);
    const auto before = write(n.document());
    check(!n.paste(body, Point{0, 0}).empty() && write(n.document()) == before, "a machine may not lie among clips only, and it is said");
    check(!e.paste("no graph at all", Point{}).empty() && !e.paste("{version:1,kind:\"other\",nodes:[{id:\"a\",kind:\"b\"}]}", Point{}).empty(), "another text is refused");
    std::string text;
    check(e.cut(text).empty() && text == body && !e.node("body"), "cut: taken out");
    check(e.paste(text, std::nullopt).empty() && e.node("body") && e.node("body")->nodes.size() == count, "and put back with all that is in it");
}

// --- a kind of its own, with pins ---------------------------------------------------------------

void pins_test() {
    Editing e(script(), Document{.kind = "test-script"});
    Undo undo;
    undo.listen(e);
    std::string n, sum, more, branch, say, begin;
    check(e.add("begin", {0, 0}, begin).empty() && e.add("number", {0, 100}, n).empty() && e.add("sum", {200, 100}, sum).empty() && e.add("more", {400, 100}, more).empty()
              && e.add("if", {600, 0}, branch).empty() && e.add("say", {800, 0}, say).empty(),
          "a script's nodes are added by the schema alone");
    check(e.link(begin, "then", branch, "in").empty() && e.link(n, "out", sum, "a").empty() && e.link(sum, "out", more, "a").empty() && e.link(more, "out", branch, "is").empty(), "pins of one type are joined");
    const auto c = laid(e);
    const auto& box = c.boxes[static_cast<std::size_t>(c.box_of(sum))];
    check(box.pins.size() == 3 && !box.handle && box.pins[0].at.x == box.rect.min.x && box.pins[2].at.x == box.rect.max.x && box.pins[0].at.y == box.pins[2].at.y && box.pins[1].at.y > box.pins[0].at.y,
          "inputs on the left, outputs on the right, in rows");
    check(c.wires.size() == 4 && near(c.wires[1].curve[3], box.pins[0].at) && c.wires[1].curve[2].x < c.wires[1].curve[3].x, "a wire comes to its pin from the left");
    check(hit(c, box.pins[1].at, 3.0f) == Hit{.what = Hit::What::pin, .box = c.box_of(sum), .pin = 1}, "a pin under the mouse");
    const auto why = e.why_not_link(n, "out", branch, "is");
    check(why.find("number") != std::string::npos && why.find("bool") != std::string::npos, "pins of different types are not joined, and why is said: " + why);
    check(!e.link(n, "out", branch, "is").empty() && e.links().size() == 4, "nor by force");
    check(!e.why_not_link(sum, "a", more, "a").empty() && !e.why_not_link(n, "out", more, "out").empty() && !e.why_not_link(n, "none", more, "a").empty() && !e.why_not_link("*", "", more, "a").empty(),
          "nor two inputs, two outputs, a pin that is not there");
    check(e.why_not_link(n, "out", say, "what").empty() && e.why_not_link(more, "out", say, "what").empty(), "a pin of no type takes any");
    // A pin that takes one link: the new one in the old one's place.
    std::string n2;
    (void)e.add("number", {0, 200}, n2);
    const auto steps = undo.steps.size();
    check(e.link(n2, "out", sum, "a").empty() && e.links().size() == 4 && undo.steps.size() == steps + 1, "a second link to a pin that takes one replaces it");
    check(e.link(branch, "yes", say, "in").empty() && e.link(branch, "no", say, "in").empty() && e.links().size() == 6, "a pin that takes many takes many");
    // Let go in the empty: only what fits is offered.
    check(e.may_link_new("sum", n, "out", true) && e.may_link_new("say", n, "out", true) && !e.may_link_new("if", n, "out", true) && !e.may_link_new("begin", n, "out", true), "only the nodes with a pin that fits");
    check(e.may_link_new("number", sum, "b", false) && !e.may_link_new("if", sum, "b", false), "from an input backwards too");
    std::string id;
    check(e.add_linked("number", {0, 300}, sum, "b", false, id).empty() && e.links().back().from == id && e.links().back().to_pin == "b", "added and joined by the pin that fits");
    check(check_text(e.document(), script()) == "", "the schema has nothing against it: " + check_text(e.document(), script()));
    std::vector<Message> messages;
    const auto text = write(e.document());
    const auto again = read(text, messages);
    check(again && messages.empty() && write(*again) == text, "it is written and read as any graph");
    // Copied with its pins.
    e.choose({.nodes = {sum, more}, .links = {}});
    check(e.duplicate().empty() && e.links().back().from == "sum2" && e.links().back().from_pin == "out" && e.links().back().to_pin == "a", "copied with the wire between them");
}

// --- the search, the messages' places --------------------------------------------------------------

void search_test() {
    const auto document = parsed(man);
    const auto& schema = anim::graph_schema();
    auto found = search(document, schema, "walk");
    check(!found.empty() && found[0].name == "body/walk" && found[0].place.inside == "body", "a node by its id");
    found = search(document, schema, "speed");
    check(!found.empty() && found[0].place.parameter == "speed", "a parameter");
    found = search(document, schema, "upper");
    check(found.size() == 1 && found[0].name == "arm", "a node by what it says");
    check(search(document, schema, "").empty() && search(document, schema, "nothing of the sort").empty(), "nothing found");
    ui::set_ui_language(ui::UiLanguage::russian);
    check(!search(document, schema, "\xD0\xBA\xD0\xBB\xD0\xB8\xD0\xBF").empty() && !search(document, schema, "clip").empty(), "by the kind in either language");
    ui::set_ui_language(ui::UiLanguage::english);
    // Each message leads to its place.
    auto broken = document;
    find(broken, "body/walk")->properties.set("rate", text("no such"));
    find(broken, "body")->links[0].properties.set("time", number(-3));
    find(broken, "body")->links.push_back({.from = "stand", .to = "nowhere"});
    const auto messages = graph::check(broken, schema);
    bool walk = false, link = false, nowhere = false;
    for (const auto& m : messages) {
        const auto place = place_of(broken, m.where);
        walk = walk || (place.inside == "body" && place.node == "walk");
        link = link || (place.inside == "body" && place.link == 0u);
        nowhere = nowhere || (place.inside == "body" && place.link == 3u);
    }
    check(walk && link && nowhere, "a message leads to its node and its link");
    check(place_of(document, "speed").parameter == "speed" && place_of(document, "").node.empty(), "and to a parameter");
    Editing e(schema, document);
    e.go(place_of(document, "body: walk -> stand"));
    check(e.inside() == "body" && e.choice().links == std::vector<std::size_t>{1}, "gone to a link");
}

void text_test() {
    check(has_comments("{ a: 1, // one\n }") && has_comments("{ /* two */ }"), "comments are seen");
    check(!has_comments("{ a: \"http://x\", b: '/* no */', c: \"\\\"//\" }"), "in a text they are none");
    check(has_comments(man) == false, "a graph without");
    // The place of "any", at the top too.
    const std::string with = R"({version:1,kind:"animation",nodes:[{id:"m",kind:"machine",at:[0,0],start:"a",any_at:[-200,40],nodes:[{id:"a",kind:"clip",clip:"a",at:[0,0]}]}],links:[]})";
    std::vector<Message> messages;
    const auto d = read(with, messages);
    check(d && messages.empty() && d->nodes[0].any_at == Point{-200, 40} && !d->nodes[0].properties.find("any_at"), "any_at is the graph's own field");
    check(d && graph::check(*d, anim::graph_schema()).empty(), "the check has nothing against it");
    std::vector<Message> more;
    const auto again = d ? read(write(*d), more) : std::nullopt;
    check(again && again->nodes[0].any_at == Point{-200, 40}, "and is written back");
}

// --- the graphs there are ------------------------------------------------------------------------

void files_test() {
    for (const char* name : {"packs/people/person", "packs/people/driver", "packs/people/driver_sit", "packs/people/person_phone", "sdk/mods/examples/water_crane/models/crane"}) {
        const auto path = std::filesystem::path(OPENRTS_SOURCE_DIR) / (std::string(name) + ".animgraph.json5");
        std::ifstream in(path, std::ios::binary);
        const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        check(!text.empty(), path.string() + " is there");
        if (text.empty()) continue;
        Editing e(anim::graph_schema(), parsed(text));
        const auto walk = [&](const auto& self, const std::string& inside) -> void {
            check(e.enter(inside), std::string(name) + ": " + inside);
            const auto c = laid(e);
            check(c.boxes.size() >= e.nodes().size() && c.wires.size() == e.links().size(), std::string(name) + "/" + inside + ": every node and every link is on the canvas");
            const auto places = arrange(c, e.canvas(), 0);
            bool over = false;
            for (std::size_t i = 0; i < places.size(); ++i)
                for (std::size_t j = 0; j < i; ++j) {
                    const auto &a = c.boxes[i].rect, &b = c.boxes[j].rect;
                    over = over || Rect{places[i], places[i] + Point{a.width(), a.height()}}.meets({places[j], places[j] + Point{b.width(), b.height()}});
                }
            check(!over, std::string(name) + "/" + inside + ": put in order, nothing lies on anything");
            for (const auto& n : std::vector<Node>(e.nodes()))
                if (!n.nodes.empty()) self(self, inside.empty() ? n.id : inside + "/" + n.id);
        };
        walk(walk, "");
        std::vector<Message> messages;
        const auto again = read(write(e.document()), messages);
        check(again && write(*again) == write(e.document()), std::string(name) + ": looked at and unchanged");
    }
}

// --- a big one ------------------------------------------------------------------------------------

[[nodiscard]] Document big(const int count) {
    Document d{.kind = "animation"};
    d.parameters.push_back({.name = "speed"});
    Node m{.id = "body", .kind = "machine"};
    m.properties.set("start", text("s0"));
    for (int i = 0; i < count; ++i) {
        Node n{.id = "s" + std::to_string(i), .kind = "clip", .at = Point{static_cast<float>(i % 25) * 280.0f, static_cast<float>(i / 25) * 160.0f}};
        n.properties.set("clip", text("clip" + std::to_string(i)));
        m.nodes.push_back(std::move(n));
        for (const int to : {i + 1, (i * 7 + 3) % count}) {
            if (to >= count || to == i) continue;
            Link l{.from = "s" + std::to_string(i), .to = "s" + std::to_string(to)};
            l.properties.set("when", list({text("speed > " + std::to_string(i))}));
            m.links.push_back(std::move(l));
        }
    }
    d.nodes.push_back(std::move(m));
    return d;
}

void big_test(const bool bench) {
    using clock = std::chrono::steady_clock;
    const auto ms = [](const clock::time_point from) { return std::chrono::duration<double, std::milli>(clock::now() - from).count(); };
    Editing e(anim::graph_schema(), big(500));
    (void)e.enter("body");
    auto from = clock::now();
    Canvas c;
    const int times = bench ? 50 : 1;
    for (int i = 0; i < times; ++i) c = laid(e);
    const auto lay = ms(from) / times;
    from = clock::now();
    int found = 0;
    for (int i = 0; i < 1000; ++i) found += hit(c, {static_cast<float>(i) * 7.0f, static_cast<float>(i) * 3.2f}, 5.0f) ? 1 : 0;
    const auto hits = ms(from) / 1000;
    from = clock::now();
    const auto places = arrange(c, e.canvas(), 0);
    const auto put = ms(from);
    from = clock::now();
    e.choose({.nodes = {"s250"}, .links = {}});
    e.begin("Move");
    for (int i = 0; i < 100; ++i) e.move_chosen({static_cast<float>(i), 0}, true);
    e.end();
    const auto move = ms(from) / 100;
    from = clock::now();
    const auto messages = graph::check(e.document(), e.schema()).size();
    const auto checked = ms(from);
    check(c.boxes.size() == 501 && c.wires.size() == e.links().size() && c.wires.size() > 900, "a big graph is laid out: " + std::to_string(c.wires.size()));
    check(places.size() == 501 && found > 0, "and found in");
    if (bench)
        std::cout << "500 nodes, " << c.wires.size() << " links: laid out " << lay << " ms, a hit " << hits << " ms, put in order " << put << " ms, a drag's frame " << move << " ms, checked " << checked << " ms ("
                  << messages << " messages)\n";
}

} // namespace

int main(const int argc, char** argv) {
    ui::set_ui_language(ui::UiLanguage::english);
    view_test();
    canvas_test();
    order_test();
    commands_test();
    copy_test();
    pins_test();
    search_test();
    text_test();
    files_test();
    big_test(argc > 1 && std::string(argv[1]) == "--bench");
    if (failures == 0) std::cout << "graph canvas: all good\n";
    return failures == 0 ? 0 : 1;
}
