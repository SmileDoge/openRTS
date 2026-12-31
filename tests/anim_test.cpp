// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Skeletal animation (docs/animation.md): graph documents read, written,
// checked and edited; clips from keys and back; poses mixed; the players of
// a graph: states, transitions, blends, layers, events, another graph in
// the middle of it; a glTF with bones made here against its own numbers.
// `openrts_anim_test --bench`: what a hundred people cost.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <openrts/anim/animator.hpp>
#include <openrts/anim/crowd.hpp>
#include <openrts/anim/program.hpp>
#include <openrts/anim/schema.hpp>
#include <openrts/assets/container.hpp>
#include <openrts/assets/gltf_import.hpp>
#include <openrts/graph/condition.hpp>
#include <openrts/graph/schema.hpp>
#include <openrts/ui/text.hpp>

using namespace openrts;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << message << "\n";
}

[[nodiscard]] bool near(const float a, const float b, const float within = 1e-3f) { return std::fabs(a - b) <= within; }
[[nodiscard]] bool near(const glm::vec3& a, const glm::vec3& b, const float within = 1e-3f) { return glm::length(a - b) <= within; }
[[nodiscard]] float apart(const glm::quat& a, const glm::quat& b) {
    const auto d = glm::conjugate(glm::normalize(a)) * glm::normalize(b);
    return 2.0f * std::asin((std::min)(1.0f, std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z)));
}

// --- the graph as a document --------------------------------------------------

constexpr const char* man = R"({
  version: 1,
  kind: "animation",
  label: "A man", // his graph
  parameters: [
    { name: "speed", type: "float", default: 0, min: 0, max: 5, unit: "m/s" },
    { name: "seated", type: "bool" },
    { name: "wave", type: "trigger" },
    { name: "side", type: "float", min: -1, max: 1 },
    { name: "up", type: "float", min: -1, max: 1 },
    { name: "talks", type: "bool" },
  ],
  masks: [{ name: "upper", bones: ["chest"], without: ["arm_r"], soft: 0 }],
  future: { kept: [1, 2] },
  nodes: [
    { id: "body", kind: "machine", at: [0, 0], start: "stand",
      nodes: [
        { id: "stand", kind: "clip", at: [0, 0], clip: "stand", enter: "stopped" },
        { id: "go", kind: "blend1d", at: [240, 0], x: "speed", ground_speed: "speed",
          nodes: [
            { id: "slow", kind: "clip", clip: "slow", value: 0.5 },
            { id: "fast", kind: "clip", clip: "fast", value: 1.5 },
          ] },
        { id: "sit", kind: "clip", at: [120, 160], clip: "sit" },
        { id: "wave", kind: "clip", clip: "wave", loop: false },
      ],
      links: [
        { from: "stand", to: "go", when: ["speed > 0.2"], time: 0.4 },
        { from: "go", to: "stand", when: ["speed <= 0.2"], time: 0.4 },
        { from: "*", to: "sit", when: ["seated"], time: 0.5, interrupt: "never" },
        { from: "sit", to: "stand", when: ["!seated"], time: 0.5 },
        { from: "stand", to: "wave", when: ["wave"], time: 0.1 },
        { from: "wave", to: "stand", after: 1, time: 0.1 },
      ] },
    { id: "talk", kind: "clip", clip: "talk", mask: "upper", weight: "talks", fade: 0.5 },
    { id: "breath", kind: "clip", clip: "breath", layer: "add" },
  ],
})";

void documents() {
    std::vector<graph::Message> messages;
    auto read = graph::read(man, messages);
    check(read && messages.empty(), "the graph is read: " + (messages.empty() ? std::string() : messages.front().shown()));
    if (!read) return;
    auto& document = *read;
    const auto wrong = graph::check(document, anim::graph_schema());
    // What the schema does not know is said, and kept.
    check(wrong.size() == 1 && wrong[0].severity == graph::Message::Severity::warning && wrong[0].line == 14, "one warning, of the unknown member: " + (wrong.empty() ? "none" : wrong[0].shown()));
    check(document.nodes.size() == 3 && document.nodes[0].nodes.size() == 4 && document.nodes[0].links.size() == 6, "its nodes and links");
    check(document.nodes[0].at && document.nodes[0].nodes[1].at->x == 240.0f && !document.nodes[1].at, "their places on the canvas");
    const auto* go = graph::find(document, "body/go/slow");
    check(go && go->properties.number_or("value", 0) == 0.5, "a node by its path");

    const auto text = graph::write(document);
    messages.clear();
    const auto again = graph::read(text, messages);
    check(again && messages.empty() && graph::write(*again) == text, "written and read back the same");
    check(again && again->properties.find("future") != nullptr, "an unknown member is written back");
    check(again && again->parameters.size() == 6 && again->parameters[0].max == 5.0 && again->parameters[0].unit == "m/s", "the parameters written back");

    // An editor's steps.
    check(graph::rename_node(document, anim::graph_schema(), "body/stand", "idle"), "a node renamed");
    check(document.nodes[0].properties.text_or("start", "") == "idle" && document.nodes[0].links[0].from == "idle" && document.nodes[0].links[1].to == "idle", "with its links and the start");
    check(!graph::rename_node(document, anim::graph_schema(), "body/idle", "go"), "not to a name that is taken");
    check(graph::rename_parameter(document, anim::graph_schema(), "speed", "pace"), "a parameter renamed");
    check(!graph::has_errors(graph::check(document, anim::graph_schema())), "in the properties and the conditions too");
    check(graph::free_id(document.nodes[0].nodes, "go") == "go2", "a free id");
    check(graph::erase(document, "body/sit") && document.nodes[0].links.size() == 4, "a node taken out with its links");
    check(!graph::has_errors(graph::check(document, anim::graph_schema())), "the graph still whole");
    auto fresh = graph::make_node(anim::graph_schema(), "clip", "new", {1, 2});
    check(fresh.kind == "clip" && fresh.at->y == 2.0f, "a new node");

    // What is wrong is said with its place; nothing falls.
    const auto said = [](const char* text) {
        std::vector<graph::Message> list;
        if (const auto d = graph::read(text, list)) {
            auto more = graph::check(*d, anim::graph_schema());
            list.insert(list.end(), more.begin(), more.end());
        }
        return list;
    };
    const auto one = [&](const char* text, const int line, const std::string& part) {
        const auto list = said(text);
        const bool found = std::any_of(list.begin(), list.end(), [&](const graph::Message& m) { return m.line == line && m.text.find(part) != std::string::npos; });
        check(found, "said at line " + std::to_string(line) + ": " + part + "; got " + (list.empty() ? "nothing" : list.front().shown()));
    };
    ui::set_ui_language(ui::UiLanguage::english);
    one("{ version: 1, kind: \"animation\", nodes: [\n{ id: \"a\", kind: \"clop\" }] }", 2, "clop");
    one("{ version: 1, kind: \"animation\", nodes: [\n{ id: \"a\", kind: \"clip\" }] }", 2, "\"Clip (clip)\" is missing");
    one("{ version: 1, kind: \"animation\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\",\n speed: 99 }] }", 2, "from -10 to 10");
    one("{ version: 1, kind: \"animation\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\",\n speed: \"fast\" }] }", 2, "no parameter \"fast\"");
    one("{ version: 1, kind: \"animation\", nodes: [{ id: \"m\", kind: \"machine\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\" }], links: [\n{ from: \"a\", to: \"b\" }] }] }", 2,
        "no node \"b\"");
    one("{ version: 1, kind: \"animation\", parameters: [{ name: \"v\", type: \"float\" }], nodes: [{ id: \"m\", kind: \"machine\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\" }], links: "
        "[{ from: \"*\", to: \"a\",\n when: [\"v\"] }] }] }",
        2, "with a number");
    one("{ version: 1, kind: \"animation\", nodes: [{ id: \"a\", kind: \"clip\", clip: \"x\" },\n { id: \"a\", kind: \"clip\", clip: \"y\" }] }", 2, "two nodes");
    one("{ version: 9, kind: \"animation\", nodes: [] }", 1, "version 9");
    check(!said("{ nodes: [").empty() && !said("7").empty() && !said("").empty(), "a broken file is only said to be broken");

    std::string error;
    const auto c = graph::read_condition(" speed>=0.25 ", error);
    check(c && c->parameter == "speed" && c->is == graph::Comparison::greater_or_equal && c->value == 0.25 && graph::write_condition(*c) == "speed >= 0.25", "a condition's line");
    check(!graph::read_condition("speed >", error) && !graph::read_condition("> 2", error) && !graph::read_condition("speed ~ 2", error) && !error.empty(), "broken conditions");
}

// --- a man of six bones ----------------------------------------------------------

[[nodiscard]] glm::quat about_x(const float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(1, 0, 0)); }
[[nodiscard]] glm::quat about_z(const float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(0, 0, 1)); }

[[nodiscard]] std::shared_ptr<anim::Rig> small_man() {
    auto rig = std::make_shared<anim::Rig>();
    const auto joint = [&](const char* name, const int parent, const glm::vec3 at) {
        rig->joints.push_back({.name = name, .parent = parent, .rest = {.move = at}});
    };
    joint("pelvis", -1, {0, 1, 0});
    joint("chest", 0, {0, 0.4f, 0});
    joint("head", 1, {0, 0.3f, 0});
    joint("arm_l", 1, {-0.2f, 0.2f, 0});
    joint("arm_r", 1, {0.2f, 0.2f, 0});
    joint("leg", 0, {0, -0.1f, 0});
    std::vector<anim::Matrix34> places(rig->joints.size());
    anim::Pose rest;
    anim::rest_pose(*rig, rest);
    anim::place_joints(*rig, rest, places);
    for (std::uint16_t i = 0; i < rig->joints.size(); ++i) rig->bones.push_back({i, anim::inverse(places[i])});
    const auto clip = [&](const char* name, const float seconds, const std::vector<std::pair<std::uint16_t, std::vector<glm::quat>>>& turns, const float stride = 0.0f,
                          std::vector<anim::ClipEvent> events = {}, const bool loop = true) {
        anim::RawClip raw{.name = name, .duration = seconds, .loop = loop, .stride = stride, .events = std::move(events)};
        for (const auto& [index, keys] : turns) {
            anim::RawTrack track{.joint = index};
            for (std::size_t k = 0; k < keys.size(); ++k) {
                track.turn_times.push_back(keys.size() > 1 ? seconds * static_cast<float>(k) / static_cast<float>(keys.size() - 1) : 0.0f);
                track.turns.push_back(keys[k]);
            }
            raw.tracks.push_back(std::move(track));
        }
        rig->clips.push_back(std::make_shared<const anim::Clip>(anim::make_clip(std::move(raw), rig->joints)));
    };
    clip("stand", 4.0f, {{1, {about_x(2)}}});
    clip("slow", 1.0f, {{5, {about_x(-10), about_x(10), about_x(-10)}}}, 0.8f, {{"step", 0.25f}, {"step", 0.75f}});
    clip("fast", 0.8f, {{5, {about_x(-30), about_x(30), about_x(-30)}}}, 1.6f, {{"step", 0.2f}, {"step", 0.6f}});
    clip("sit", 2.0f, {{5, {about_x(90)}}, {1, {about_x(5)}}});
    clip("wave", 1.0f, {{4, {about_z(0), about_z(150), about_z(0)}}}, 0.0f, {{"up", 0.5f}, {"done", 1.0f}}, false);
    clip("talk", 1.0f, {{1, {about_x(10)}}, {3, {about_z(-60)}}, {4, {about_z(77)}}, {5, {about_x(44)}}});
    clip("breath", 2.0f, {{1, {about_x(3), about_x(7), about_x(3)}}});
    return rig;
}

void clips() {
    std::vector<anim::Joint> joints{{.name = "a", .parent = -1, .rest = {}}, {.name = "b", .parent = 0, .rest = {.move = {0, 1, 0}}}};
    anim::RawClip raw{.name = "swing"};
    anim::RawTrack a{.joint = 0}, b{.joint = 1};
    for (int i = 0; i <= 120; ++i) {
        const float t = static_cast<float>(i) / 60.0f;
        a.turn_times.push_back(t);
        a.turns.push_back(about_x(40.0f * std::sin(t * 3.1415927f)) * about_z(10.0f * std::cos(t * 3.1415927f)));
        a.move_times.push_back(t);
        a.moves.push_back({0.1f * t, 0.05f * std::sin(t * 6.2831853f), 0.0f});
        b.move_times.push_back(t);
        b.moves.push_back({0, 1, 0}); // as at rest
        b.scale_times.push_back(t);
        b.scales.push_back(glm::vec3(i < 60 ? 1.0f : 2.0f));
    }
    b.scale_step = true;
    const auto keys = a.turns;
    const auto moves = a.moves;
    raw.tracks = {b, a};
    const auto clip = anim::make_clip(raw, joints);
    check(near(clip.duration, 2.0f), "a clip lasts to its last key");
    float turned = 0.0f, moved = 0.0f;
    std::vector<anim::Transform> pose(2);
    for (int i = 0; i <= 120; ++i) {
        for (std::size_t j = 0; j < 2; ++j) pose[j] = joints[j].rest;
        clip.sample(static_cast<float>(i) / 60.0f, pose);
        turned = (std::max)(turned, apart(pose[0].turn, keys[static_cast<std::size_t>(i)]));
        moved = (std::max)(moved, glm::length(pose[0].move - moves[static_cast<std::size_t>(i)]));
        check(near(pose[1].move, {0, 1, 0}) && near(pose[1].scale.x, i < 60 ? 1.0f : 2.0f), "a held scale and a joint at rest");
    }
    check(turned < 0.0015f && moved < 0.0006f, "its keys within the tolerance: " + std::to_string(turned) + " rad, " + std::to_string(moved) + " m");
    const std::size_t plain = 121 * (16 + 12 + 12 + 12);
    check(clip.bytes() * 3 < plain, "it takes less room: " + std::to_string(clip.bytes()) + " of " + std::to_string(plain) + " bytes");
    check(clip.tracks.size() == 2 && clip.tracks[1].move.count == 0, "a track that says nothing is left out");

    // A walk with the way in it: on the spot, with its stride.
    anim::Rig rig;
    rig.joints = {{.name = "root", .parent = -1, .rest = {}}};
    anim::RawClip walk{.name = "walk"};
    anim::RawTrack way{.joint = 0};
    for (int i = 0; i <= 10; ++i) {
        way.move_times.push_back(static_cast<float>(i) * 0.1f);
        way.moves.push_back({0, 1.0f + 0.03f * std::sin(static_cast<float>(i) * 0.6283185f), static_cast<float>(i) * 0.14f});
    }
    walk.tracks = {way};
    const auto still = anim::without_travel(anim::make_clip(walk, rig.joints), rig, 0);
    pose.resize(1);
    still.sample(0.55f, pose);
    check(near(still.stride, 1.4f) && near(pose[0].move.z, 0.0f, 2e-3f) && pose[0].move.y < 1.0f, "a walk on the spot");
}

[[nodiscard]] std::shared_ptr<const anim::Program> program_of(const std::string& text, const std::shared_ptr<const anim::Rig>& rig, const bool silent = false) {
    std::vector<graph::Message> messages;
    const auto document = graph::read(text, messages);
    const auto program = document ? anim::make_program(*document, rig, messages) : nullptr;
    if (!silent)
        for (const auto& m : messages)
            if (m.severity == graph::Message::Severity::error) std::cerr << m.shown() << "\n";
    return program;
}

// The largest jump of a joint's turn from one frame to the next.
struct Smoothness {
    anim::Pose before;
    float worst = 0.0f;
    void look(anim::Animator& a) {
        anim::Pose now(a.program().rest.size());
        a.pose(now);
        for (std::size_t i = 0; i < before.size(); ++i) worst = (std::max)(worst, apart(before[i].turn, now[i].turn));
        before = std::move(now);
    }
};

void playing() {
    const std::shared_ptr<const anim::Rig> rig = small_man();
    const auto program = program_of(man, rig);
    check(program != nullptr, "the graph is made ready");
    if (!program) return;
    anim::Animator a(program, 7);
    a.set("up", 5.0f);
    check(a.value("up") == 1.0f && !a.set("nothing", 1) && !a.set("wave", 1) && !a.fire("speed"), "parameters within their limits and by their kinds");
    Smoothness smooth;
    const auto run = [&](const float seconds, const float frame = 1.0f / 60.0f) {
        for (float t = 0.0f; t < seconds - 1e-4f; t += frame) {
            a.update(frame);
            smooth.look(a);
        }
    };
    run(0.1f);
    check(a.state() == "stand" && a.share() == 1.0f, "it stands at first");
    auto events = a.take_events();
    check(events.size() == 1 && events[0].name == "stopped", "and says so once");
    check(near(apart(smooth.before[1].turn, about_x(2)), 0.0f, 0.01f), "the added breath begins from nothing");

    // Standing to walking: led over, not thrown.
    a.set("speed", 1.0f);
    run(0.2f);
    check(a.state() == "go" && a.share() > 0.3f && a.share() < 0.7f, "on its way to walking");
    run(0.4f);
    check(a.share() == 1.0f, "it walks");
    // Between the slow and the fast at 1 m/s: a stride of 1.2 m.
    const float from = a.phase("body/go");
    a.update(0.3f);
    check(near(std::fmod(a.phase("body/go") - from + 1.0f, 1.0f), 0.25f, 0.01f), "the clip goes by the way: 0.3 m of 1.2");
    check(near(a.phase("body/go/slow"), a.phase("body/go/fast"), 1e-4f), "both walks in step");
    (void)a.take_events();
    a.update(0.5f);
    a.update(0.5f);
    a.update(0.2f);
    events = a.take_events();
    check(events.size() == 2 && events[0].name == "step", "two steps in a stride, said once each: " + std::to_string(events.size()));
    a.set("speed", 0.0f);
    smooth.before.clear();
    run(0.2f);
    a.set("speed", 1.0f); // again, in the middle of stopping
    run(0.1f);
    a.set("seated", 1.0f); // and from there to sit
    run(0.25f);
    a.set("speed", 0.0f);
    check(a.state() == "sit" && a.share() < 1.0f, "from any state to sit");
    a.set("seated", 0.0f);
    run(0.1f);
    check(a.state() == "sit", "a transition that is never broken off");
    run(1.0f);
    check(a.state() == "stand", "and up again when it is done");
    check(smooth.worst < glm::radians(12.0f), "no jumps, wherever it was broken off: " + std::to_string(glm::degrees(smooth.worst)) + " degrees at most in a frame");

    // A trigger, a clip played once, its last event.
    run(0.5f);
    (void)a.take_events();
    check(a.fire("wave"), "a trigger pulled");
    run(0.5f);
    check(a.state() == "wave" && a.value("wave") == 0.0f, "taken by its transition");
    run(1.0f);
    check(a.state() == "stand", "back when it has been played");
    events = a.take_events();
    std::string order;
    for (const auto& e : events) order += e.name + " ";
    check(order == "up done stopped ", "its events in their order: " + order);

    // The masked layer: the left arm speaks on the phone, the right and the leg do not.
    a.set("talks", 1.0f);
    run(0.25f);
    check(near(apart(smooth.before[3].turn, {1, 0, 0, 0}), glm::radians(30.0f), 0.03f), "the layer comes in by its fade");
    run(0.5f);
    check(near(apart(smooth.before[3].turn, about_z(-60)), 0.0f, 0.01f), "the layer is over the body");
    check(near(apart(smooth.before[4].turn, {1, 0, 0, 0}), 0.0f, 0.01f) && near(apart(smooth.before[5].turn, {1, 0, 0, 0}), 0.0f, 0.01f), "but not where its mask is not");

    // Another graph in the middle: the state and the parameters stay.
    a.set("talks", 0.0f);
    a.set("speed", 1.5f);
    run(1.0f);
    const float phase = a.phase("body/go");
    std::string changed = man;
    changed.replace(changed.find("time: 0.4"), 9, "time: 0.9");
    a.change(program_of(changed, rig));
    check(a.state() == "go" && a.value("speed") == 1.5f && near(a.phase("body/go"), phase), "a changed graph goes on from the same place");
    changed.replace(changed.find("id: \"go\""), 8, "id: \"og\"");
    for (std::size_t at; (at = changed.find("\"go\"")) != std::string::npos;) changed.replace(at, 4, "\"og\"");
    a.change(program_of(changed, rig));
    a.update(0.01f);
    a.update(0.01f);
    check(a.state() == "og", "a state that is gone: from the start, and on by the parameters: " + std::string(a.state()));

    // Files that are wrong.
    std::vector<graph::Message> messages;
    const auto no_clip = graph::read("{ version: 1, kind: \"animation\", nodes: [\n{ id: \"a\", kind: \"clip\", clip: \"fly\" }] }", messages);
    check(!anim::make_program(*no_clip, rig, messages) && messages.back().line == 2 && messages.back().text.find("stand, slow") != std::string::npos, "a clip that is not there: those that are");
}

void blends() {
    const std::shared_ptr<const anim::Rig> rig = small_man();
    // Four ways to look, and ahead.
    auto lookers = std::make_shared<anim::Rig>(*rig);
    const auto clip = [&](const char* name, const glm::quat& q) {
        anim::RawClip raw{.name = name, .duration = 1.0f};
        raw.tracks = {{.joint = 2, .turn_times = {0.0f}, .turns = {q}}};
        lookers->clips.push_back(std::make_shared<const anim::Clip>(anim::make_clip(std::move(raw), lookers->joints)));
    };
    const auto turn = [](const float degrees) { return glm::angleAxis(glm::radians(degrees), glm::vec3(0, 1, 0)); };
    clip("ahead", {1, 0, 0, 0});
    clip("left", turn(-60));
    clip("right", turn(60));
    clip("up", about_x(-30));
    clip("down", about_x(30));
    const auto program = program_of(R"({ version: 1, kind: "animation",
      parameters: [{ name: "side", type: "float" }, { name: "up", type: "float" }],
      nodes: [
        { id: "base", kind: "clip", clip: "stand" },
        { id: "look", kind: "blend2d", x: "side", y: "up", layer: "add", base: "rest", nodes: [
          { id: "a", kind: "clip", clip: "ahead", value: [0, 0] },
          { id: "l", kind: "clip", clip: "left", value: [-1, 0] },
          { id: "r", kind: "clip", clip: "right", value: [1, 0] },
          { id: "u", kind: "clip", clip: "up", value: [0, 1] },
          { id: "d", kind: "clip", clip: "down", value: [0, -1] },
        ] },
      ] })",
                                    lookers);
    check(program != nullptr, "a blend by two numbers");
    if (!program) return;
    anim::Animator a(program);
    anim::Pose pose(program->rest.size());
    const auto look = [&](const float side, const float up) {
        a.set("side", side);
        a.set("up", up);
        a.update(0.01f);
        a.pose(pose);
        return pose[2].turn * glm::vec3(0, 0, 1);
    };
    check(near(look(0, 0), {0, 0, 1}), "ahead");
    check(near(look(1, 0), turn(60) * glm::vec3(0, 0, 1)), "to the right");
    check(near(look(0.5f, 0), turn(30) * glm::vec3(0, 0, 1), 0.01f), "half way to it");
    check(look(-0.5f, 0.5f).x < -0.3f && look(-0.5f, 0.5f).y > 0.1f, "to the left and up");
    check(near(look(5, 0), turn(60) * glm::vec3(0, 0, 1)), "past the last one: the last one");
    check(near(apart(pose[1].turn, about_x(2)), 0.0f, 0.01f), "the other bones as they were");

    // One after another by chance: all of them come, never one twice in a row,
    // the same for the same seed.
    const auto idle = program_of(R"({ version: 1, kind: "animation", nodes: [{ id: "idle", kind: "random", time: 0.2, nodes: [
          { id: "a", kind: "clip", clip: "slow", chance: 3 }, { id: "b", kind: "clip", clip: "fast" }, { id: "c", kind: "clip", clip: "talk", turns: 2 }] }] })",
                                 rig);
    const auto story = [&](const std::uint32_t seed) {
        anim::Animator one(idle, seed);
        std::string out;
        for (int i = 0; i < 3000; ++i) {
            one.update(1.0f / 30.0f);
            if (const auto s = one.state(); out.empty() || out.back() != s[0]) out += s;
        }
        return out;
    };
    const auto first = story(1);
    check(first == story(1) && first != story(2), "by its seed");
    check(first.find('a') != std::string::npos && first.find('b') != std::string::npos && first.find('c') != std::string::npos && first.size() > 40 && first.size() < 110, "each has its turn: " + first);

    // Many at once, near and far.
    std::vector<std::unique_ptr<anim::Figure>> crowd;
    std::vector<anim::Figure*> all;
    for (std::uint32_t i = 0; i < 40; ++i) {
        crowd.push_back(std::make_unique<anim::Figure>(idle, i));
        crowd.back()->distance = i < 20 ? 5.0f : i < 30 ? 80.0f : -1.0f;
        all.push_back(crowd.back().get());
    }
    int near_moved = 0, far_moved = 0, unseen_moved = 0;
    for (int frame = 0; frame < 240; ++frame) {
        anim::update(all, 1.0f / 240.0f);
        near_moved += crowd[0]->moved();
        far_moved += crowd[25]->moved();
        unseen_moved += crowd[35]->moved();
    }
    check(near_moved > 200 && far_moved > 20 && far_moved < 40 && unseen_moved == 0, "those further away more seldom: " + std::to_string(near_moved) + ", " + std::to_string(far_moved));
    crowd[35]->distance = 5.0f;
    anim::update(all, 1.0f / 240.0f);
    check(!crowd[35]->moved(), "one that comes into sight has no motion yet");
}

// --- a glTF with bones ---------------------------------------------------------------

std::string base64(const std::string& bytes) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (std::size_t i = 0; i < bytes.size(); i += 3) {
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (i + k < bytes.size() ? static_cast<unsigned char>(bytes[i + k]) : 0u);
        for (std::size_t k = 0; k < 4; ++k) out += i + k > bytes.size() ? '=' : table[v >> (18 - 6 * k) & 63];
    }
    return out;
}

// A buffer put together with its views and accessors.
struct Buffer {
    std::string bytes, views, accessors;
    int count = 0;
    template <class T> int add(const std::vector<T>& values, const int each, const char* type, const int component) {
        const auto at = bytes.size();
        bytes.append(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(T));
        const auto length = bytes.size() - at;
        while (bytes.size() % 4) bytes.push_back('\0');
        views += (count ? "," : "") + std::string("{\"buffer\":0,\"byteOffset\":") + std::to_string(at) + ",\"byteLength\":" + std::to_string(length) + "}";
        accessors += (count ? "," : "") + std::string("{\"bufferView\":") + std::to_string(count) + ",\"componentType\":" + std::to_string(component) + ",\"count\":"
                     + std::to_string(values.size() / static_cast<std::size_t>(each)) + ",\"type\":\"" + type + "\"}";
        return count++;
    }
};

// A tube of three bones going up, two metres and a bit: bent at the second
// one where the file stands, straight where the bones took hold of it.
void tube() {
    Buffer b;
    std::vector<float> positions, weights;
    std::vector<std::uint8_t> joints;
    std::vector<std::uint16_t> indices;
    for (int ring = 0; ring <= 12; ++ring) {
        const float y = static_cast<float>(ring) * 0.25f;
        for (int k = 0; k < 4; ++k) {
            const float angle = static_cast<float>(k) * 1.5707963f;
            positions.insert(positions.end(), {0.2f * std::cos(angle), y, 0.2f * std::sin(angle)});
            const float up = std::clamp(y - 0.5f, 0.0f, 1.0f), upper = std::clamp(y - 1.5f, 0.0f, 1.0f);
            joints.insert(joints.end(), {0, 1, 2, 0});
            weights.insert(weights.end(), {1.0f - up, up - upper, upper, 0.0f});
            if (ring < 12) {
                const auto a = static_cast<std::uint16_t>(ring * 4 + k), c = static_cast<std::uint16_t>(ring * 4 + (k + 1) % 4);
                indices.insert(indices.end(), {a, static_cast<std::uint16_t>(a + 4), c, c, static_cast<std::uint16_t>(a + 4), static_cast<std::uint16_t>(c + 4)});
            }
        }
    }
    std::vector<float> binds;
    for (int j = 0; j < 3; ++j) binds.insert(binds.end(), {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, static_cast<float>(-j), 0, 1});
    const float half = 0.70710678f;
    const auto p = b.add(positions, 3, "VEC3", 5126), j = b.add(joints, 4, "VEC4", 5121), w = b.add(weights, 4, "VEC4", 5126), i = b.add(indices, 1, "SCALAR", 5123),
               ib = b.add(binds, 16, "MAT4", 5126), t = b.add(std::vector<float>{0.5f, 1.0f, 1.5f}, 1, "SCALAR", 5126),
               q = b.add(std::vector<float>{0, 0, 0, 1, half, 0, 0, half, 0, 0, 0, 1}, 4, "VEC4", 5126), m = b.add(std::vector<float>{0, 0, 0, 0, 0.5f, 0, 0, 0, 0}, 3, "VEC3", 5126);
    const auto n = [](const int x) { return std::to_string(x); };
    const std::string json = R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,4]}],"nodes":[
      {"name":"Armature","translation":[0,0,3],"children":[1]},
      {"name":"low","children":[2]},{"name":"middle","translation":[0,1,0],"rotation":[0,0,)" + std::to_string(half) + "," + std::to_string(half) + R"(],"children":[3]},
      {"name":"high","translation":[0,1,0],"children":[5]},
      {"name":"Tube","mesh":0,"skin":0},{"name":"Hat","mesh":1,"translation":[0,1,0]}],
      "skins":[{"joints":[1,2,3],"inverseBindMatrices":)" + n(ib) + R"(}],
      "meshes":[{"primitives":[{"attributes":{"POSITION":)" + n(p) + ",\"JOINTS_0\":" + n(j) + ",\"WEIGHTS_0\":" + n(w) + "},\"indices\":" + n(i) + R"(}]},
        {"primitives":[{"attributes":{"POSITION":)" + n(p) + "},\"indices\":" + n(i) + R"(}]}],
      "animations":[{"name":"nod","extras":{"stride":1.25,"events":[{"name":"low","time":0.5}],"curves":{"glow":[[0,0],[1,2]]}},
        "channels":[{"sampler":0,"target":{"node":3,"path":"rotation"}}],"samplers":[{"input":)" + n(t) + ",\"output\":" + n(q) + R"(}]},
        {"name":"hop","channels":[{"sampler":0,"target":{"node":1,"path":"translation"}}],"samplers":[{"input":)" + n(t) + ",\"output\":" + n(m) + R"(,"interpolation":"STEP"}]}],
      "accessors":[)" + b.accessors + "],\"bufferViews\":[" + b.views + "],\"buffers\":[{\"byteLength\":" + std::to_string(b.bytes.size()) + ",\"uri\":\"data:application/octet-stream;base64,"
                             + base64(b.bytes) + "\"}]}";
    const auto read = assets::import_gltf(json, "TUBE.GLTF", {}, {});
    const auto& model = read.model;
    check(model.ok() && model.rig, "a glTF with bones: " + model.error);
    if (!model.rig) return;
    check(std::none_of(read.warnings.begin(), read.warnings.end(), [](const auto& x) { return x.text == assets::ImportText::skeleton_left_out; }), "nothing said to be left out");
    const auto& rig = *model.rig;
    check(rig.joints.size() == 5 && rig.joints[0].name == "Armature" && rig.joints[2].parent == 1 && rig.joints[4].name == "Hat", "its joints with what is above and on them");
    check(rig.bones.size() == 4 && model.influences.size() == model.vertices.size() && model.animations.empty(), "its bones");
    check(rig.clips.size() == 2 && rig.clips[0]->name == "nod" && near(rig.clips[0]->duration, 1.0f) && rig.clips[0]->stride == 1.25f && rig.clips[0]->loop, "two clips, from their first keys");
    check(rig.clips[0]->events.size() == 1 && rig.clips[0]->curve("glow") && near(rig.clips[0]->curve("glow")->at(0.5f), 1.0f), "an event and a curve in the extras");
    check(model.draws.size() == 2 && model.draws[0].node == -1 && assets::held_by_bones(model, model.draws[0]) && assets::held_by_bones(model, model.draws[1]), "the draws are held by bones");

    // Against glTF's own rule: the sum of world(joint) · inverse bind · vertex, z turned over.
    const auto against = [&](const char* clip, const float time, const glm::mat4& low, const glm::mat4& high, const char* what) {
        anim::Pose pose;
        anim::rest_pose(rig, pose);
        if (clip) rig.clip(clip)->sample(time, pose);
        std::vector<anim::Matrix34> places(rig.joints.size()), bones(rig.bones.size());
        anim::place_joints(rig, pose, places);
        anim::skin_matrices(rig, places, bones);
        const auto to = [](const glm::vec3& at) { return glm::translate(glm::mat4(1.0f), at); };
        std::vector<glm::mat4> world{to({0, 0, 3}) * low};
        world.push_back(world[0] * to({0, 1, 0}) * glm::mat4_cast(glm::angleAxis(1.5707963f, glm::vec3(0, 0, 1))));
        world.push_back(world[1] * to({0, 1, 0}) * high);
        float worst = 0.0f;
        for (std::size_t v = 0; v < positions.size() / 3; ++v) {
            const glm::vec4 at(positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2], 1.0f);
            glm::vec4 sum(0.0f);
            for (std::size_t k = 0; k < 3; ++k) sum += world[k] * to({0, -static_cast<float>(k), 0}) * at * weights[v * 4 + k];
            glm::vec3 ours(0.0f);
            // The hat's come first: its node does.
            const auto& vertex = model.vertices[v + positions.size() / 3];
            const auto& by = model.influences[v + positions.size() / 3];
            for (std::size_t k = 0; k < 4; ++k) ours += bones[by.bones[k]].point({vertex.position[0], vertex.position[1], vertex.position[2]}) * (static_cast<float>(by.shares[k]) / 255.0f);
            worst = (std::max)(worst, glm::length(ours - glm::vec3(sum.x, sum.y, -sum.z)));
        }
        check(worst < 0.01f, std::string(what) + ": " + std::to_string(worst) + " m from glTF's own");
        // The hat on the last bone.
        const auto hat = world[2] * to({0, 1, 0}) * glm::vec4(0.2f, 0, 0, 1);
        const auto& first = model.vertices[0];
        const auto ours = bones[model.influences[0].bones[0]].point({first.position[0], first.position[1], first.position[2]});
        check(near(ours, {hat.x, hat.y, -hat.z}, 2e-3f), std::string(what) + ": what hangs on a bone goes with it");
    };
    const glm::mat4 none(1.0f);
    against(nullptr, 0, none, none, "at rest");
    against("nod", 0.5f, none, glm::mat4_cast(glm::angleAxis(1.5707963f, glm::vec3(1, 0, 0))), "nodding");
    against("nod", 0.25f, none, glm::mat4_cast(glm::angleAxis(0.7853982f, glm::vec3(1, 0, 0))), "half way");
    against("hop", 0.75f, glm::translate(none, glm::vec3(0, 0.5f, 0)), none, "a step held");

    // As it stands: what those who know no bones see.
    const auto plain = assets::without_bones(model);
    check(!plain.rig && plain.influences.empty(), "without its bones");
    float highest = 0.0f, sideways = 0.0f;
    for (const auto& v : plain.vertices) highest = (std::max)(highest, v.position[1]), sideways = (std::min)(sideways, v.position[0]);
    check(near(highest, model.bounds_high[1], 1e-3f) && near(sideways, model.bounds_low[0], 1e-3f) && sideways < -1.0f, "bent, as the file stands");
    const auto reach = assets::reach_of(model);
    check(reach.high[1] >= model.bounds_high[1] + 0.45f && reach.low[2] < model.bounds_low[2], "its reach is that of its clips");

    // Through a container.
    std::string error;
    const auto kept = assets::read_container(assets::write_container(assets::model_container(model)), error);
    const auto back = kept ? assets::model_from_container(*kept, error) : std::nullopt;
    check(back && back->rig && back->rig->clips.size() == 2 && back->influences.size() == model.influences.size(), "kept in a container: " + error);
    if (back && back->rig) {
        std::vector<anim::Transform> one(rig.joints.size()), two(rig.joints.size());
        rig.clips[0]->sample(0.3f, one);
        back->rig->clips[0]->sample(0.3f, two);
        check(one[3].turn == two[3].turn && back->rig->bones[1].inverse_bind == rig.bones[1].inverse_bind && back->rig->joints[2].rest.turn == rig.joints[2].rest.turn, "the same bones and clips");
    }
    // On the ground, in its middle.
    const auto grounded = assets::import_gltf(json, "TUBE.GLTF", {}, assets::GltfImportOptions{.on_ground = true});
    const auto standing = assets::without_bones(grounded.model);
    float lowest = 1e9f;
    for (const auto& v : standing.vertices) lowest = (std::min)(lowest, v.position[1]);
    check(near(lowest, 0.0f) && near(grounded.model.bounds_low[1], 0.0f), "stood on the ground with its bones");
}

// --- what it costs -------------------------------------------------------------------

void bench() {
    // Sixty bones in chains, clips of a second with keys of a real gait's number.
    auto rig = std::make_shared<anim::Rig>();
    for (std::uint16_t i = 0; i < 60; ++i) {
        rig->joints.push_back({.name = "b" + std::to_string(i), .parent = i == 0 ? -1 : i % 6 == 1 ? 0 : i - 1, .rest = {.move = {0, 0.1f, 0}}});
        rig->bones.push_back({i, {}});
    }
    for (const auto* name : {"stand", "slow", "fast", "sit", "wave", "talk", "breath"}) {
        anim::RawClip raw{.name = name, .stride = 1.0f};
        for (std::uint16_t i = 0; i < 60; ++i) {
            anim::RawTrack track{.joint = i};
            for (int k = 0; k <= 30; ++k) {
                track.turn_times.push_back(static_cast<float>(k) / 30.0f);
                track.turns.push_back(about_x(20.0f * std::sin(static_cast<float>(k) * 0.20944f + static_cast<float>(i))) * about_z(10.0f * std::cos(static_cast<float>(k) * 0.20944f)));
            }
            raw.tracks.push_back(std::move(track));
        }
        rig->clips.push_back(std::make_shared<const anim::Clip>(anim::make_clip(std::move(raw), rig->joints)));
    }
    std::string text = man;
    text.replace(text.find("\"chest\""), 7, "\"b1\"");
    text.replace(text.find("\"arm_r\""), 7, "\"b3\"");
    const auto program = program_of(text, rig);
    if (!program) return;
    std::vector<std::unique_ptr<anim::Figure>> crowd;
    std::vector<anim::Figure*> all;
    for (std::uint32_t i = 0; i < 100; ++i) {
        crowd.push_back(std::make_unique<anim::Figure>(program, i));
        crowd.back()->animator.set("speed", 0.6f + 0.01f * static_cast<float>(i));
        crowd.back()->animator.set("talks", static_cast<float>(i % 2));
        crowd.back()->distance = 5.0f;
        all.push_back(crowd.back().get());
    }
    for (int i = 0; i < 100; ++i) anim::update(all, 1.0f / 60.0f);
    const auto start = std::chrono::steady_clock::now();
    constexpr int frames = 1000;
    for (int i = 0; i < frames; ++i) anim::update(all, 1.0f / 120.0f);
    const auto spent = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / frames;
    std::cout << "100 people of 60 bones, each blending two walks, a masked layer and an added one: " << spent << " ms a frame on one thread, "
              << rig->clips[1]->bytes() << " bytes a clip\n";
    // Its parts.
    const auto time_of = [](const char* what, const auto& work) {
        const auto from = std::chrono::steady_clock::now();
        for (int i = 0; i < 20000; ++i) work(i);
        std::cout << "  " << what << ": " << std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - from).count() / 20000 << " us\n";
    };
    anim::Pose pose = program->rest, other = program->rest;
    std::vector<anim::Matrix34> places(60), bones(60);
    time_of("a clip read", [&](const int i) { rig->clips[1]->sample(static_cast<float>(i % 1000) * 0.001f, pose); });
    time_of("two poses mixed", [&](const int) { anim::blend(pose, other, 0.3f); });
    time_of("the joints placed", [&](const int) { anim::place_joints(*rig, pose, places); });
    time_of("the bones' matrices", [&](const int) { anim::skin_matrices(*rig, places, bones); });
    time_of("time going on", [&](const int) { crowd[0]->animator.update(1.0f / 120.0f); });
    time_of("a pose", [&](const int) { crowd[0]->animator.pose(pose); });
}

// The mods' example: its model and its graph do together.
void example() {
    const std::filesystem::path folder = std::filesystem::path(OPENRTS_SOURCE_DIR) / "sdk" / "mods" / "examples" / "water_crane" / "models";
    const auto read = [&](const char* name) {
        std::ifstream in(folder / name, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const auto model = assets::import_gltf(read("crane.glb"), "CRANE.GLB", {}, {});
    const auto& rig = model.model.rig;
    check(model.model.ok() && rig && rig->bones.size() == 5 && rig->clips.size() == 3, "the crane's model has its bones and clips");
    if (!rig) return;
    std::vector<graph::Message> messages;
    const auto document = graph::read(read("crane.animgraph.json5"), messages);
    const auto program = document ? anim::make_program(*document, rig, messages) : nullptr;
    check(program && messages.empty(), "its graph does" + (messages.empty() ? std::string() : ": " + messages.front().shown()));
    if (!program) return;
    anim::Figure crane(program, 1);
    anim::Figure* const all[] = {&crane};
    std::string events;
    const auto play = [&](const float seconds) {
        for (int k = 0; k < static_cast<int>(seconds * 60.0f); ++k) {
            anim::update(all, 1.0f / 60.0f);
            for (const auto& e : crane.animator.take_events()) events += e.name + " ";
        }
        return crane.joint("sleeve1").point({0.0f, 0.0f, 0.0f});
    };
    const auto aside = play(1.0f);
    crane.animator.set("out", 1.0f);
    const auto half = play(1.75f);
    const auto out = play(2.5f);
    const float side = aside.z > 0.0f ? 1.0f : -1.0f;
    check(near(aside, {0.0f, 3.2f, side * 2.6f}, 0.02f), "the arm along the track");
    check(std::abs(std::abs(half.x) - 1.84f) < 0.1f && std::abs(half.y - 3.2f) < 0.02f, "half way in half the time: " + std::to_string(half.x));
    check(near(glm::vec3{std::abs(out.x), out.y, out.z}, {2.6f, 3.2f, 0.0f}, 0.02f) && crane.animator.state("arm") == "out", "over the track");
    check(events.find("goes_out ") != std::string::npos && events.find("clank") == std::string::npos, "its state told: " + events);
    const auto tip = [&] { return crane.joint("sleeve3").point({0.0f, -0.5f, 0.0f}); };
    const auto still = tip();
    events.clear();
    crane.animator.fire("jolt");
    float swung = 0.0f;
    for (int k = 0; k < 60; ++k) {
        play(1.0f / 60.0f);
        swung = (std::max)(swung, glm::distance(tip(), still));
    }
    check(events == "clank " && swung > 0.2f && swung < 1.2f, "the sleeve swings: " + events + std::to_string(swung));
    play(4.0f);
    check(crane.animator.state("hit") == "still" && glm::distance(tip(), still) < 0.2f, "and hangs again");
}

// What plays, for an editor that shows it, and a state gone to by hand.
void what_plays() {
    const std::shared_ptr<const anim::Rig> rig = small_man();
    const auto program = program_of(man, rig);
    if (!program) return check(false, "the graph is made ready");
    anim::Animator a(program, 7);
    const auto run = [&](const float seconds) {
        for (float t = 0.0f; t < seconds - 1e-4f; t += 1.0f / 60.0f) a.update(1.0f / 60.0f);
    };
    const auto at = [&](const char* path) { return a.playing()[program->node(path)]; };
    run(0.1f);
    check(a.playing().size() == program->nodes.size() && at("body/stand").current && at("body/stand").weight == 1.0f && at("body/stand").phase >= 0.0f, "it stands, whole");
    check(at("body/go").weight == 0.0f && !at("body/go").current && at("body").link == anim::Program::none && at("talk").weight == 0.0f, "and nothing else plays");
    a.set("speed", 1.0f);
    run(0.2f);
    const auto stand = at("body/stand"), go = at("body/go"), body = at("body");
    check(body.link == 0 && body.share > 0.3f && body.share < 0.7f && go.current && !stand.current, "on its way along the first link");
    check(near(stand.weight + go.weight, 1.0f, 0.01f) && go.weight > 0.2f && stand.weight > 0.2f, "the two of them make the whole: " + std::to_string(stand.weight) + " + " + std::to_string(go.weight));
    check(near(at("body/go/slow").weight + at("body/go/fast").weight, go.weight, 0.01f) && near(at("body/go/slow").weight, at("body/go/fast").weight, 0.02f), "half of it slow, half fast");
    run(0.5f);
    check(at("body").link == anim::Program::none && at("body/go").weight == 1.0f && at("body/stand").weight == 0.0f, "there");
    a.set("talks", 1.0f);
    run(1.0f);
    check(near(at("talk").weight, 1.0f, 0.01f), "a layer over it");
    // By hand: at once, along no link; the transitions go on from there.
    check(a.go("body/wave") && a.state() == "wave" && a.share() == 1.0f, "gone to a state at once");
    a.update(1.0f / 60.0f);
    check(at("body/wave").current && at("body/wave").weight == 1.0f && at("body").link == anim::Program::none, "it plays");
    run(2.0f);
    check(a.state() != "wave", "and goes on by its links");
    check(!a.go("body/nowhere") && !a.go("talk"), "what no machine has: no");
}

} // namespace

int main(const int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--bench") {
        bench();
        return 0;
    }
    ui::set_ui_language(ui::UiLanguage::english);
    documents();
    clips();
    playing();
    what_plays();
    blends();
    tube();
    example();
    if (failures == 0) std::cout << "anim: ok\n";
    return failures == 0 ? 0 : 1;
}
