// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Track as parts in the editor's world (docs/editor.md, "Parts of a curve",
// "Moving and turning track"): a curve between straights with its cant,
// laid in parts at once; for a line of several tracks and with the second
// track; a curve taken apart and joined again with what stands on it; a
// part's length, radius and cant changed; track moved and turned by the
// gizmo's work: the joints that part and are made, the magnet, what stands
// on it; a line of tracks split with its signals. Each one step of the undo.
// And the chosen track's outline: along its own ballast's edges.

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>
#include <imgui.h>

#include <openrts/assets/route_content.hpp>
#include <openrts/assets/terrain_tile.hpp>
#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/editor/world.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/track/attach.hpp>
#include <openrts/track/bundle.hpp>
#include <openrts/track/items.hpp>
#include <openrts/track/model.hpp>
#include <openrts/track/network.hpp>
#include <openrts/track/parts.hpp>
#include <openrts/track/placements.hpp>
#include <openrts/ui/text.hpp>

#include "terrain_tools.hpp"
#include "track_aids.hpp"
#include "track_move.hpp"
#include "track_outline.hpp"
#include "track_parts.hpp"
#include "track_tools.hpp"

using namespace openrts;
using namespace openrts::editor;
namespace fs = std::filesystem;

namespace {

constexpr double pi = 3.14159265358979323846;
constexpr double tile_size = 2048.0;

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

std::string call_tool(mcp::Endpoint& endpoint, const std::string& name, const std::string& arguments, bool* error = nullptr) {
    mcp::HttpRequest request{.method = "POST", .target = "/mcp",
                             .body = R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":")" + name + R"(","arguments":)" + arguments + "}}"};
    request.headers.emplace_back("Content-Type", "application/json");
    request.headers.emplace_back("Authorization", "Bearer t");
    const auto response = endpoint.handle(request);
    const auto parsed = core::json5::parse(response.body);
    if (!parsed.ok()) return {};
    const auto* result = parsed.value->find("result");
    if (error) *error = result && result->find("isError") && result->find("isError")->boolean;
    const auto* content = result ? result->find("content") : nullptr;
    if (!content || !content->is_array() || content->items.empty()) return {};
    const auto* text = content->items[0].find("text");
    return text && text->is_string() ? text->string : std::string();
}

double number_in(const std::string& answer, const char* key) {
    const auto parsed = core::json5::parse(answer);
    const auto* value = parsed.ok() ? parsed.value->find(key) : nullptr;
    return value && value->is_number() ? value->number : -1e9;
}

std::string place(const double x, const double y, const double z) {
    const auto tx = static_cast<int>(std::floor((x + tile_size * 0.5) / tile_size)), tz = static_cast<int>(std::floor((z + tile_size * 0.5) / tile_size));
    char text[200];
    std::snprintf(text, sizeof text, R"({"tile_x":%d,"tile_z":%d,"x":%.4f,"y":%.4f,"z":%.4f})", tx, tz, x - tx * tile_size, y, z - tz * tile_size);
    return text;
}

double plan_distance(const glm::dvec3& a, const glm::dvec3& b) { return std::hypot(a.x - b.x, a.z - b.z); }

struct Fixture {
    fs::path work;
    std::optional<project::Project> project;
    std::shared_ptr<core::Vfs> vfs;
    std::shared_ptr<assets::RouteContent> content;

    Fixture() {
        work = fs::temp_directory_path() / "openrts-editor-track-parts-test";
        std::error_code ec;
        fs::remove_all(work, ec);
        std::string error;
        project = project::create_project(work / "p", "Parts", "Parts_test", error);
        check(project.has_value(), "a project is made: " + error);
        if (!project) return;
        write(project->content() / "Parts_test.trk", "SIMISA@@@@@@@@@@JINX0r1t______\nTr_RouteFile ( RouteID ( Parts_test ) )\n");
        auto sources = assets::terrain_tile_sources(assets::flat_terrain_tile(0, 0, 100.0));
        write(project->terrain() / "0_0.terrain.json5", sources.description);
        for (const auto& [file, bytes] : sources.files) write(project->terrain() / file, bytes);
        const auto out = work / "out" / "Parts_test";
        const auto built = project::build_project(*project, {.output = out, .jobs = 2, .version = "test"});
        check(built.ok(), "the project builds: " + built.error);
        vfs = std::make_shared<core::Vfs>();
        vfs->mount_directory(out, {.mount_point = *core::VirtualPath::parse("ROUTES/Parts_test")});
        vfs->build_index();
        content = assets::RouteContent::open(*vfs, *core::VirtualPath::parse("ROUTES/Parts_test"));
    }
};

void in_world() {
    Fixture f;
    if (!f.project || !f.content) return;
    std::string error;
    ImGui::CreateContext();
    {
        World world;
        check(world.attach(*f.project, f.content, error) && world.active(), "the world attaches: " + error);
        FrameState frame;
        frame.route_content = f.content;
        const Bridge bridge;
        TerrainTools terrain;
        terrain.update({.frame = &frame, .bridge = &bridge, .project = &*f.project, .world = &world, .tab = Tab::edit, .tool = Tool::track});
        TrackTools rails;
        rails.update({.frame = &frame, .bridge = &bridge, .project = &*f.project, .world = &world, .tab = Tab::edit, .tool = Tool::track});
        TrackAids aids(rails);
        aids.update({.frame = &frame, .bridge = &bridge, .world = &world, .tab = Tab::edit, .tool = Tool::track, .terrain = &terrain});
        TrackParts parts;
        parts.update({.frame = &frame, .world = &world, .tab = Tab::edit, .tool = Tool::track});
        TrackMove move;
        move.set_magnet(&rails.magnet);
        mcp::Endpoint endpoint({.name = "openrts-editor", .title = "test", .version = "0", .instructions = "test"}, "t", 1);
        aids.add_tools(endpoint);
        parts.add_tools(endpoint);
        move.add_tools(endpoint, world);
        const auto track_key = SceneKey::track_scene();
        rails.drawing.radius = 0.0;
        const auto draw = [&](const std::vector<glm::dvec3>& points, const char* name) {
            const auto laid = rails.draw_alignment(std::nullopt, points, std::nullopt, name);
            check(laid.object.has_value(), std::string(name) + " drawn: " + laid.error);
            return laid.object ? laid.object->id : scene::ObjectId{0};
        };
        const auto object_of = [&](const scene::ObjectId id) { return world.find({track_key, id}); };
        const auto connector_of = [&](const scene::ObjectId id, const std::uint32_t index) {
            const auto* object = object_of(id);
            const auto all = object ? track::object_connectors(*object, world.track_pieces()) : std::vector<track::NetworkConnector>{};
            return index < all.size() ? all[index] : track::NetworkConnector{};
        };
        const auto key = [&](const scene::ObjectId id) { return ObjectKey{track_key, id}; };
        const auto count = [&] { return world.scene(track_key)->ordered().size(); };
        // Every joint of the scene holds, its curvature and cant going on (`jumps`: but these).
        const auto joints_hold = [&](const char* what, const bool smooth) {
            const auto all = track::track_connectors(*world.scene(track_key), world.track_pieces());
            for (const auto& c : all) {
                if (!c.joint.joined()) continue;
                const auto other = std::find_if(all.begin(), all.end(), [&](const auto& o) { return o.object == c.joint.object.id && o.index == c.joint.connector; });
                check(other != all.end() && other->joint.object.id == c.object && other->joint.connector == c.index, std::string(what) + ": a joint told by both");
                if (other == all.end()) continue;
                const auto fit = track::joint_fit(c.connector, other->connector);
                check(track::fits(fit) && std::abs(fit.grade) < 1e-5 && (!smooth || (fit.curvature < 1e-7 && fit.cant < 0.05)),
                      std::string(what) + ": a joint holds (gap " + std::to_string(fit.gap) + ", kink " + std::to_string(fit.kink) + ", curvature "
                          + std::to_string(fit.curvature) + ", cant " + std::to_string(fit.cant) + ")");
            }
        };

        // ---- A curve with its cant ----
        const auto s1 = draw({{-500.0, 100.0, -900.0}, {-500.0, 100.0, -300.0}}, "S1");
        const auto s2 = draw({{-100.0, 102.0, 100.0}, {700.0, 102.0, 100.0}}, "S2");
        CurveSettings settings{.radius = 300.0, .transition = 60.0};
        settings.cant = 90.0;
        const glm::dvec3 on_first{-500.0, 100.0, -600.0}, on_second{400.0, 102.0, 100.0};
        {
            const auto plan = aids.curve(on_first, on_second, settings);
            check(plan.ok() && std::abs(plan.run_out - 1.5) < 1e-9, "a curve with 90 mm runs out at 1.5 mm a metre: " + plan.error);
            const auto steps = world.undo().size();
            const auto laid = aids.lay_curve(plan, "Curve");
            check(laid.object && laid.joints == 2 && world.undo().size() == steps + 1, "laid whole, one step");
            if (laid.object) {
                const auto line = track::laid_line(*object_of(laid.object->id)->get<track::TrackAlignment>(), object_of(laid.object->id)->transform());
                double most = 0.0;
                bool runs = line.has_value();
                if (line)
                    for (const auto& piece : line->pieces) {
                        most = (std::max)({most, piece.cant_start, piece.cant_end});
                        if (piece.element.kind == track::ElementKind::clothoid) runs = runs && std::abs(std::abs(piece.cant_end - piece.cant_start) - 90.0) < 1e-6;
                    }
                check(runs && std::abs(most - 90.0) < 1e-6, "its outer rail rises along the transitions to 90 mm");
            }
            world.undo().undo();
            CurveSettings none = settings;
            none.cant = 0.0;
            const auto flat = aids.curve(on_first, on_second, none);
            check(flat.ok() && flat.run_out == 0.0 && flat.made.points[1].cant == 0.0f, "no cant asked for: as before");
        }

        // ---- Laid in parts, joined, taken apart ----
        std::vector<scene::ObjectId> laid_parts;
        {
            auto in_parts = settings;
            in_parts.in_parts = true;
            const auto before = count();
            const auto steps = world.undo().size();
            const auto laid = aids.lay_curve(aids.curve(on_first, on_second, in_parts), "Curve");
            check(laid.object && laid.error.empty() && world.undo().size() == steps + 1, "laid in parts, one step: " + laid.error);
            // Its own straights either side, two transitions, the arc.
            check(count() == before + 5 && world.choice().size() == 5, "five tracks, all chosen (" + std::to_string(count() - before) + ")");
            joints_hold("a curve in parts", true);
            if (laid.object) laid_parts.push_back(laid.object->id);
            for (const auto& more : laid.more) laid_parts.push_back(more.id);
            const auto curve = curve_parts(world, key(laid_parts.back()));
            check(curve.has_value(), "it is told as one curve");
            world.undo().undo();
            check(count() == before && !connector_of(s1, 1).joint.joined(), "undone: all of it gone");
            world.undo().redo();
            check(count() == before + 5, "done again");
        }
        scene::ObjectId whole = 0;
        {
            // Joined into one, and apart again, with a signal and a post on it.
            std::vector<ObjectKey> keys;
            for (const auto id : laid_parts) keys.push_back(key(id));
            const auto before = count();
            PartsMade made;
            const auto why = parts.join(keys, "Join", &made);
            check(why.empty() && count() == before - 4 && made.objects.size() == 1, "joined into one track: " + why);
            joints_hold("joined", true);
            if (!made.objects.empty()) whole = made.objects.front().id;
        }
        std::optional<ObjectKey> signal;
        glm::dvec3 signal_at{0.0};
        double whole_length = 0.0;
        if (whole) {
            const auto line = track::track_path(*object_of(whole), 0, world.track_pieces());
            check(line.has_value(), "its line");
            whole_length = line ? line->length : 0.0;
            signal = world.make_object(track_key, "Signal");
            auto* object = world.find(*signal);
            auto& a = object->add<track::TrackAttachment>();
            a.track.id = whole;
            a.distance = whole_length * 0.5;
            a.sideways = 2.8;
            object->add<track::TrackSignal>();
            track::follow_track(*object, world.track_pieces());
            world.changed(track_key);
            world.commit("Signal");
            signal_at = world.find(*signal)->transform().position;
            const auto before = count();
            const auto steps = world.undo().size();
            PartsMade made;
            const auto why = parts.split(key(whole), "Apart", &made);
            check(why.empty() && made.objects.size() == 5 && count() == before + 4 && world.undo().size() == steps + 1, "taken apart, one step: " + why);
            check(!made.objects.empty() && made.objects.front().id == whole, "the first keeps the track's own number");
            joints_hold("taken apart", true);
            const auto* now = world.find(*signal)->get<track::TrackAttachment>();
            check(now->track.id != whole && object_of(now->track.id), "the signal goes to its part");
            check(glm::length(world.find(*signal)->transform().position - signal_at) < 1e-4,
                  "and stays where it was: " + std::to_string(glm::length(world.find(*signal)->transform().position - signal_at)));
            // The arc's radius and cant: its neighbours give way, the straights keep their lines.
            const auto curve = curve_parts(world, key(now->track.id));
            check(curve && curve->parts.size() >= 3, "the curve of its parts");
            if (curve) {
                std::size_t arc = 0;
                for (std::size_t i = 0; i < curve->parts.size(); ++i)
                    if (curve->parts[i].kind == track::CurvePartKind::arc) arc = i;
                const auto start = connector_of(s1, 1).connector.position;
                const auto objects = count();
                const auto wrong = parts.edit(key(now->track.id), arc, {.radius = 280.0, .cant = 110.0}, "Radius");
                check(wrong.empty() && count() == objects, "the arc's radius and cant: " + wrong);
                joints_hold("a part changed", true);
                check(plan_distance(connector_of(s1, 1).connector.position, start) < 1e-9, "the straight before it did not move");
                const auto again = curve_parts(world, key(now->track.id));
                check(again && std::abs(again->parts[arc].radius - 280.0) < 1e-3 && std::abs(again->parts[arc].cant - 110.0) < 0.05, "it is so");
                world.undo().undo();
                joints_hold("undone", true);
            }
            world.undo().undo();
            check(count() == before && world.find(*signal)->get<track::TrackAttachment>()->track.id == whole
                      && glm::length(world.find(*signal)->transform().position - signal_at) < 1e-9,
                  "undone: whole again, the signal on it");
            bool refused = false;
            auto answer = call_tool(endpoint, "track_take_apart", "{\"id\":" + std::to_string(whole) + "}", &refused);
            check(!refused && count() == before + 4 && world.undo().undo_name().starts_with("MCP: "), "MCP track_take_apart: " + answer);
            const auto arc = std::to_string(world.find(*signal)->get<track::TrackAttachment>()->track.id);
            answer = call_tool(endpoint, "track_parts", "{\"id\":" + arc + "}", &refused);
            check(!refused && answer.find("transition") != std::string::npos, "MCP track_parts: " + answer);
            answer = call_tool(endpoint, "track_put_together", "{\"id\":" + std::to_string(world.find(*signal)->get<track::TrackAttachment>()->track.id) + "}", &refused);
            check(!refused, "MCP track_put_together: " + answer);
            joints_hold("put together", true);
            check(glm::length(world.find(*signal)->transform().position - signal_at) < 1e-3, "the signal where it was");
        }

        // ---- Two tracks ----
        {
            // Straights with a second track 4.1 m to the right of the way.
            draw({{0.0, 100.0, -900.0}, {0.0, 100.0, -600.0}}, "T1");
            draw({{4.1, 100.0, -900.0}, {4.1, 100.0, -600.0}}, "T2");
            draw({{300.0, 100.0, -200.0}, {900.0, 100.0, -200.0}}, "T3");
            draw({{300.0, 100.0, -204.1}, {900.0, 100.0, -204.1}}, "T4");
            CurveSettings two{.radius = 250.0, .transition = 50.0};
            const glm::dvec3 from{0.0, 100.0, -700.0}, to{600.0, 100.0, -200.0};
            const auto alone = aids.curve(from, to, two);
            check(alone.ok() && alone.beside_right && std::abs(*alone.beside_right - 4.1) < 1e-6 && !alone.beside_left && alone.beside.empty(),
                  "the track beside both straights is found: " + alone.error);
            two.second = SecondTrack::right;
            two.second_gap = 4.5;
            const auto plan = aids.curve(from, to, two);
            check(plan.ok() && plan.beside.size() == 1, "both curves at once: " + plan.error);
            const auto before = count();
            const auto steps = world.undo().size();
            const auto laid = aids.lay_curve(plan, "Two");
            check(laid.object && laid.more.size() == 1 && count() == before + 2 && world.undo().size() == steps + 1, "two tracks, one step: " + laid.error);
            joints_hold("both curves", true);
            if (laid.object && laid.more.size() == 1) {
                const auto one = track::track_path(*object_of(laid.object->id), 0, world.track_pieces());
                const auto other = track::track_path(*object_of(laid.more[0].id), 0, world.track_pieces());
                const auto beside = track::nearest_on_path(*other, one->pose(one->length * 0.5).position);
                check(beside && std::abs(beside->aside - 4.5) < 1e-3, "4.5 m apart in the curve: " + std::to_string(beside ? beside->aside : -1.0));
            }
            world.undo().undo();
            check(count() == before, "undone: both");
            two.second = SecondTrack::left;
            check(!aids.curve(from, to, two).ok(), "no track on the left: told");
        }
        {
            // Two lines of two tracks.
            const auto l1 = draw({{-900.0, 100.0, 300.0}, {-900.0, 100.0, 600.0}}, "L1");
            const auto l2 = draw({{-600.0, 100.0, 950.0}, {-100.0, 100.0, 950.0}}, "L2");
            track::BundleFields fields;
            fields.tracks.resize(2);
            check(rails.set_bundle(key(l1), fields, "Line").empty() && rails.set_bundle(key(l2), fields, "Line").empty(), "two lines of two tracks");
            const auto plan = aids.curve({-900.0, 100.0, 450.0}, {-300.0, 100.0, 950.0}, {.radius = 250.0, .transition = 40.0});
            check(plan.ok() && plan.made.tracks && plan.made.tracks->tracks.size() == 2, "one line between them: " + plan.error);
            const auto before = count();
            const auto laid = aids.lay_curve(plan, "Line curve");
            check(laid.object && laid.joints == 4 && count() == before + 1, "laid as one line of two, four joints (" + std::to_string(laid.joints) + "): " + laid.error);
            joints_hold("a line of two tracks", false);
            // A signal on its second track; the line split: it goes along.
            if (laid.object) {
                const auto post = world.make_object(track_key, "Post");
                auto& a = world.find(*post)->add<track::TrackAttachment>();
                a.track.id = laid.object->id;
                a.path = 1;
                a.distance = 100.0;
                track::follow_track(*world.find(*post), world.track_pieces());
                world.changed(track_key);
                world.commit("Post");
                const auto at = world.find(*post)->transform().position;
                check(rails.split_bundle(*laid.object, "Split").empty(), "the line split");
                const auto* now = world.find(*post)->get<track::TrackAttachment>();
                check(object_of(now->track.id) && glm::length(world.find(*post)->transform().position - at) < 1e-3, "what stood on its track stands on the new one");
                joints_hold("the line split", false);
                world.undo().undo();
                check(world.find(*post)->get<track::TrackAttachment>()->track.id == laid.object->id, "undone");
            }
        }

        // ---- Moved and turned ----
        {
            const auto m1 = draw({{800.0, 100.0, 300.0}, {800.0, 100.0, 500.0}}, "M1");
            std::optional<track::MagnetTarget> end;
            for (const auto& target : rails.free_targets())
                if (glm::length(target.connector.position - glm::dvec3(800.0, 100.0, 500.0)) < 0.01) end = target;
            const auto on = rails.draw_alignment(end, std::vector<glm::dvec3>{{800.0, 100.0, 650.0}}, std::nullopt, "M2");
            check(on.object && on.joints == 1, "M2 goes on from it");
            const auto m2 = on.object ? on.object->id : scene::ObjectId{0};
            const auto m3 = draw({{900.0, 100.0, 502.0}, {900.0, 100.0, 700.0}}, "M3");
            const auto post = world.make_object(track_key, "Post");
            {
                auto& a = world.find(*post)->add<track::TrackAttachment>();
                a.track.id = m2;
                a.distance = 40.0;
                a.sideways = 3.0;
                track::follow_track(*world.find(*post), world.track_pieces());
                world.changed(track_key);
                world.commit("Post");
            }
            const auto post_at = world.find(*post)->transform().position;
            // M2 and the post on it chosen: the post goes with its track.
            const std::vector<ObjectKey> chosen{key(m2), *post};
            const auto moved = TrackMove::moved_of(world, chosen);
            check(moved.size() == 1 && moved[0] == key(m2), "what stands on a track moved goes with it");
            const auto steps = world.undo().size();
            check(move.begin(world, moved), "taken");
            // A little: the magnet holds it where it was joined.
            auto done = move.put(world, {{800.0, 100.0, 500.0}, {0.1, 0.0, 0.0}, 0.0}, 0.05);
            check(glm::length(done.by) < 1e-9, "a hand's width: the magnet holds the joint");
            done = move.put(world, {{800.0, 100.0, 500.0}, {30.0, 0.0, 0.0}, 0.0}, 0.05);
            check(std::abs(done.by.x - 30.0) < 1e-12, "farther: as dragged");
            // Near M3's start, a little turned: lands on it.
            done = move.put(world, {{800.0, 100.0, 500.0}, {100.4, 0.0, 200.6}, 5.0 * pi / 180.0}, 0.05);
            auto ends = move.finish(world);
            world.commit("Move");
            check(ends.parted == 1 && world.undo().size() == steps + 1, "its joint with M1 parted, one step");
            check(!connector_of(m1, 1).joint.joined(), "M1's end is free");
            const auto start = connector_of(m2, 0), m3_end = connector_of(m3, 1);
            check(ends.joined == 1 && start.joint.object.id == m3 && plan_distance(start.connector.position, m3_end.connector.position) < 1e-6,
                  "its start landed on M3's end, joined");
            check(glm::length(world.find(*post)->transform().position - post_at - glm::dvec3(100.0, 0.0, 200.0)) < 1e-3, "the post went along");
            joints_hold("landed", true);
            world.undo().undo();
            check(connector_of(m1, 1).joint.object.id == m2 && !connector_of(m3, 1).joint.joined()
                      && glm::length(world.find(*post)->transform().position - post_at) < 1e-9,
                  "undone: joined as it was, the post back");
            // Both joined ones turned together: their joint holds.
            bool refused = false;
            auto answer = call_tool(endpoint, "track_move",
                                    "{\"objects\":[" + std::to_string(m1) + "," + std::to_string(m2) + "],\"turn\":90,\"about\":[800,300]}", &refused);
            check(!refused && number_in(answer, "joints_parted") == 0.0, "MCP track_move, two joined turned: " + answer);
            check(plan_distance(connector_of(m2, 1).connector.position, {1150.0, 100.0, 300.0}) < 1e-3 && connector_of(m1, 1).joint.object.id == m2,
                  "90 degrees clockwise about M1's start: M2 ends to the east, still joined");
            joints_hold("turned together", true);
            world.undo().undo();
            answer = call_tool(endpoint, "track_move", "{\"objects\":[" + std::to_string(m2) + "],\"east\":10}", &refused);
            check(!refused && number_in(answer, "joints_parted") == 1.0 && number_in(answer, "joints_made") == 0.0, "one alone: its joint parts: " + answer);
            answer = call_tool(endpoint, "track_move", "{\"objects\":[" + std::to_string(m2) + "],\"east\":-10}", &refused);
            check(!refused && number_in(answer, "joints_made") == 1.0, "moved back: joined again: " + answer);
            // The post alone: along the track by its place, turned with its turn.
            check(move.begin(world, std::span(&*post, 1)), "the post alone");
            move.put(world, {post_at, {0.5, 0.0, 12.0}, 0.0}, std::nullopt);
            (void)move.finish(world);
            world.commit("Move");
            const auto* a = world.find(*post)->get<track::TrackAttachment>();
            check(a->track.id == m2 && std::abs(a->distance - 52.0) < 1e-3 && std::abs(a->sideways - 3.5) < 1e-3, "moved by hand it stands on its track there");
            world.undo().undo();
        }
        const auto written = world.scene(track_key)->ordered().size();
        check(written > 10, "the scene is whole");

        // The outline of each: its edges 2.5 m from the axis, the chords on
        // the curve, none inside the ballast of the line's other track.
        std::size_t alone = 0, doubled = 0;
        for (const auto* object : world.scene(track_key)->ordered()) {
            if (!track::is_track_object(*object)) continue;
            const auto edges = track_edges(*object, world.track_pieces());
            const auto what = "the outline of " + std::to_string(object->id());
            check(edges.paths.size() == track::track_path_count(*object, world.track_pieces()) && !edges.paths.empty(), what + ": a path each");
            (edges.paths.size() == 1 ? alone : doubled) += 1;
            for (std::size_t k = 0; k < edges.paths.size(); ++k) {
                const auto& path = edges.paths[k];
                const auto line = track::track_path(*object, static_cast<std::uint32_t>(k), world.track_pieces());
                bool wide = path.axis.size() > 1 && path.left.size() == path.axis.size() && path.right.size() == path.axis.size();
                double off = 0.0, s = 0.0; // a track alone: a line's distance is its axis's
                for (std::size_t i = 0; wide && i < path.axis.size(); ++i) {
                    wide = std::abs(plan_distance(path.left[i], path.axis[i]) - 2.5) < 1e-6 && std::abs(plan_distance(path.right[i], path.axis[i]) - 2.5) < 1e-6;
                    if (i + 1 == path.axis.size() || edges.paths.size() > 1) continue;
                    const double step = plan_distance(path.axis[i], path.axis[i + 1]);
                    off = (std::max)(off, plan_distance(line->pose((std::min)(s + step * 0.5, line->length)).position, (path.axis[i] + path.axis[i + 1]) * 0.5));
                    s += step;
                }
                check(wide, what + ": 2.5 m either side");
                check(off < 0.2 && plan_distance(path.axis.back(), line->pose(line->length).position) < 1e-6,
                      what + ": on the track to its end, off by " + std::to_string(off));
                const auto shown = [](const std::vector<std::uint8_t>& of) { return std::count(of.begin(), of.end(), 1); };
                if (edges.paths.size() == 1) check(shown(path.left_shown) + shown(path.right_shown) == 2 * static_cast<std::ptrdiff_t>(path.axis.size() - 1), what + ": both edges whole");
                else check(shown(path.left_shown) + shown(path.right_shown) < 2 * static_cast<std::ptrdiff_t>(path.axis.size() - 1), what + ": no edge between the tracks");
            }
        }
        check(alone > 0 && doubled > 0, "tracks alone and lines of two: " + std::to_string(alone) + ", " + std::to_string(doubled));
    }
    ImGui::DestroyContext();
    std::error_code ec;
    fs::remove_all(f.work, ec);
}

} // namespace

int main() {
    in_world();
    if (failures == 0) std::cout << "editor track parts: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
