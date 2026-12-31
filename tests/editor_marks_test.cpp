// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The map editor's layers of marks and lines (docs/editor.md 3.4) out of
// .gpx and .kml files: a known latitude and longitude on its terrain tile
// and metres, by a point of the project's own and by MSTS's map; the lines
// cut at the tiles' edges; the names over the picture; the layer in a
// project: its copy of the file, undo and redo, read again, changed,
// removed, not in the built route; the other kinds' files written as they
// were; the lines on the ground, at height zero where there is none; the
// window; MCP. The files are made up here.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include <glm/ext/matrix_transform.hpp>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/editor/map_marks.hpp>
#include <openrts/editor/overlays.hpp>
#include <openrts/editor/undo.hpp>
#include <openrts/formats/geo_marks.hpp>
#include <openrts/formats/route_geo.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/platform/http.hpp>
#include <openrts/project/build.hpp>
#include <openrts/project/project.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include "overlay_tools.hpp"

using namespace openrts;
using namespace openrts::editor;
namespace fs = std::filesystem;

namespace {

int failures = 0;

void check(const bool condition, const std::string& message) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << message << '\n';
    }
}

bool near(const double a, const double b, const double tolerance) { return std::abs(a - b) <= tolerance; }

void write(const fs::path& file, const std::string& bytes) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

std::string bytes_of(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// 48.5 N, 35 E is the start tile's middle in these projects.
constexpr formats::GeoAnchor anchor{.tile_x = 0, .tile_z = 0, .latitude = 48.5, .longitude = 35.0};

// A small station: a mark in the tile's middle, one 0.009 degrees north of
// it, one 0.01 east; a line west to east through three tiles; one of two
// runs with a gap between them.
const std::string station = R"(<?xml version="1.0" encoding="UTF-8"?>
<kml xmlns="http://www.opengis.net/kml/2.2"><Document><name>Station</name>
<Style id="s"><LineStyle><color>ff0000ff</color></LineStyle></Style>
<Folder><name>Posts</name>
<Placemark><name>Middle</name><description><![CDATA[<b>Km 12</b>]]></description><Point><coordinates>35.0,48.5,0</coordinates></Point></Placemark>
<Placemark><name>North</name><Point><coordinates>35.0,48.509</coordinates></Point></Placemark>
<Placemark><name>East</name><Point><coordinates>35.01,48.5</coordinates></Point></Placemark>
</Folder>
<Placemark><name>Across</name><styleUrl>#s</styleUrl><LineString><coordinates>34.96,48.5 35.04,48.5</coordinates></LineString></Placemark>
<Placemark><name>Broken</name><MultiGeometry><LineString><coordinates>35.0,48.501 35.002,48.501</coordinates></LineString>
<LineString><coordinates>35.004,48.501 35.006,48.501</coordinates></LineString></MultiGeometry></Placemark>
</Document></kml>)";

std::shared_ptr<const formats::GeoMarks> read(const std::string& text) {
    auto result = formats::read_geo_marks(text);
    check(result.ok(), "a made-up file is read: " + result.error());
    return result.marks ? std::make_shared<const formats::GeoMarks>(std::move(*result.marks)) : std::make_shared<const formats::GeoMarks>();
}

// Where a latitude and a longitude come out, against numbers worked out by
// hand: a degree of latitude is 111.2 km there, one of longitude 73.9.
void places() {
    const auto marks = read(station);
    {
        const PlacedMarks placed(marks, formats::RouteGeo(anchor));
        const auto middle = placed.mark(0), north = placed.mark(1), east = placed.mark(2);
        check(middle && near(middle->x, 0.0, 0.01) && near(middle->z, 0.0, 0.01), "the project's point is where it was tied");
        check(north && near(north->x, 0.0, 1.0) && near(north->z, 1001.0, 3.0), "0.009 degrees of latitude: a kilometre north");
        check(east && near(east->x, 739.0, 3.0) && near(east->z, 0.0, 1.0), "0.01 degrees of longitude: 739 m east");
        // The tile and the metres in it.
        const auto far = read(R"(<gpx version="1.1"><wpt lat="48.55" lon="35.1"><name>P</name></wpt></gpx>)");
        const PlacedMarks p(far, formats::RouteGeo(anchor));
        const auto at = p.mark(0);
        check(at.has_value(), "a mark some tiles away has a place");
        if (at) {
            const auto place = route_position(*at);
            // 7383 m east, 5564 m north: tiles 4 and 3, the rest in them.
            check(place.tile_x == 4 && place.tile_z == 3 && near(place.x, 7383.0 - 4 * 2048.0, 8.0) && near(place.z, 5564.0 - 3 * 2048.0, 8.0),
                  "its tile and metres: " + std::to_string(place.tile_x) + " " + std::to_string(place.tile_z) + " " + std::to_string(place.x) + " " + std::to_string(place.z));
            check(p.tiles().size() == 1 && p.tiles().begin()->first == TerrainKey{4, 3}, "it is on that tile's list");
        }
    }
    {
        // MSTS's map: the world's own place of a tile, both ways.
        const formats::RouteGeo msts;
        const auto geo = msts.geo_point(-5400, 14900, 300.0, -200.0);
        check(geo.has_value(), "a tile of MSTS's map has a latitude");
        if (geo) {
            char text[256];
            std::snprintf(text, sizeof text, R"(<gpx version="1.0"><wpt lat="%.9f" lon="%.9f"/></gpx>)", geo->latitude, geo->longitude);
            const PlacedMarks placed(read(text), msts);
            const auto at = placed.mark(0);
            check(at.has_value(), "a mark on MSTS's map has a place");
            if (at) {
                const auto place = route_position(*at);
                check(place.tile_x == -5400 && place.tile_z == 14900 && near(place.x, 300.0, 0.5) && near(place.z, -200.0, 0.5),
                      "on MSTS's map: " + std::to_string(place.tile_x) + " " + std::to_string(place.tile_z) + " " + std::to_string(place.x) + " " + std::to_string(place.z));
            }
        }
        const PlacedMarks tied(marks, msts);
        check(!(tied.geo() == formats::RouteGeo(anchor)), "the two ties differ");
    }
    {
        const PlacedMarks placed(marks, formats::RouteGeo(anchor));
        // The line through three tiles: a run in each, their ends met.
        std::vector<std::pair<TerrainKey, const PlacedMarks::Run*>> runs;
        for (const auto& [key, tile] : placed.tiles())
            for (const auto& run : tile.runs)
                if (run.line == 0) runs.emplace_back(key, &run);
        check(runs.size() == 3 && runs[0].first == TerrainKey{-1, 0} && runs[1].first == TerrainKey{0, 0} && runs[2].first == TerrainKey{1, 0},
              "a line has a run on each tile it crosses: " + std::to_string(runs.size()));
        for (std::size_t i = 0; i + 1 < runs.size(); ++i) {
            const auto a = runs[i].second->points.back(), b = runs[i + 1].second->points.front();
            check(near(a.x, b.x, 1e-6) && near(a.z, b.z, 1e-6) && near(std::abs(a.x), 1024.0, 1e-6), "a tile's run ends where the next begins, on the edge");
        }
        // The gap stays.
        double covered = 0.0;
        std::size_t parts = 0;
        for (const auto& [key, tile] : placed.tiles())
            for (const auto& run : tile.runs)
                if (run.line == 1) {
                    ++parts;
                    for (std::size_t i = 0; i + 1 < run.points.size(); ++i) covered += std::hypot(run.points[i + 1].x - run.points[i].x, run.points[i + 1].z - run.points[i].z);
                }
        check(parts == 2 && near(covered, 295.6, 2.0), "a line's gap is not filled: " + std::to_string(parts) + " runs, " + std::to_string(covered) + " m");
        const std::vector<TerrainKey> beside{{0, 0}}, far{{100, 0}}, none;
        check(placed.distance(beside) == 0.0, "near the route");
        const auto away = placed.distance(far);
        check(away && near(*away, 98.0 * 2048.0, 1.0), "how far it is");
        check(!placed.distance(none), "a route without tiles: not known");
        check(near(placed.middle().latitude, 48.5, 0.01) && near(placed.middle().longitude, 35.0, 0.05), "the file's middle");
    }
    const auto points = dense(std::vector<RoutePoint>{{0.0, 0.0}, {30.0, 40.0}, {30.0, 41.0}}, 8.0);
    check(points.size() == 9 && near(points[1].x, 30.0 / 7.0, 1e-9) && points.back().z == 41.0, "points between a line's own: " + std::to_string(points.size()));
}

void names() {
    // Three on one spot, one far to the right at the edge.
    const std::vector<NameAsk> asks{{.x = 100, .y = 100, .width = 60, .height = 16, .distance = 300},
                                    {.x = 102, .y = 101, .width = 60, .height = 16, .distance = 100},
                                    {.x = 101, .y = 99, .width = 60, .height = 16, .distance = 200},
                                    {.x = 390, .y = 200, .width = 60, .height = 16, .distance = 50}};
    const auto places = place_names(asks, {0.0f, 0.0f}, {400.0f, 300.0f}, 10.0f, 10);
    for (std::size_t i = 0; i < places.size(); ++i)
        for (std::size_t j = i + 1; j < places.size(); ++j) {
            const auto &a = places[i], &b = places[j];
            const bool apart = a.x + asks[a.index].width <= b.x || b.x + asks[b.index].width <= a.x || a.y + asks[a.index].height <= b.y || b.y + asks[b.index].height <= a.y;
            check(apart, "no name over another");
        }
    check(!places.empty() && places[0].index == 3 && places[0].x + 60.0f <= 400.0f, "the nearest first; at the right edge it goes left");
    check(std::any_of(places.begin(), places.end(), [](const NamePlace& p) { return p.index == 1; }), "the nearest of a heap has its name");
    check(place_names(asks, {0.0f, 0.0f}, {400.0f, 300.0f}, 10.0f, 1).size() == 1, "at most so many");
    check(plain_text("<b>Km&nbsp;12</b><br/>two   words") == "Km 12 two words", "KML's HTML as text: " + plain_text("<b>Km&nbsp;12</b><br/>two   words"));
    check(colour_text(0x0A0B0C) == "#0a0b0c" && colour_of("#0A0b0c") == 0x0A0B0Cu && !colour_of("0a0b0c") && !colour_of("#0a0b0"), "colours as text");
}

// The overlays' files: the older kinds' to the byte as v0.80.1 wrote them,
// the new one and back.
void files() {
    std::string error;
    Overlay tiles;
    tiles.name = "osm";
    tiles.kind = OverlayKind::tiles;
    tiles.attribution = "me";
    check(write_overlay(tiles) == "// openRTS map editor overlay (docs/editor.md 3.4): the editor's only, never built into a route.\n{\n  kind: \"tiles\",\n  shown: true,\n"
                                  "  opacity: 0.6,\n  order: 0,\n  url: \"https://tile.openstreetmap.org/{z}/{x}/{y}.png\",\n  max_zoom: 19,\n  attribution: \"me\",\n}\n",
          "a tiles overlay is written as before: " + write_overlay(tiles));
    Overlay image;
    image.name = "plan";
    image.image = "Overlays/plan.png";
    image.corners = GeoBox{48.6, 48.4, 34.9, 35.1};
    const auto text = write_overlay(image);
    check(text.find("marks") == std::string::npos && text.find("colour") == std::string::npos && text.find("file:") == std::string::npos, "an image's has nothing of the marks'");
    const auto again = read_overlay(text, "plan", error);
    check(again && write_overlay(*again) == text, "an image overlay read and written the same");
    Overlay marks;
    marks.name = "m";
    marks.kind = OverlayKind::marks;
    marks.file = "Overlays/m.gpx";
    marks.colour = 0x35C4E8;
    marks.own_colours = false;
    marks.order = 3;
    marks.opacity = 0.5;
    const auto back = read_overlay(write_overlay(marks), "m", error);
    check(back && back->kind == OverlayKind::marks && back->file == marks.file && back->colour == marks.colour && !back->own_colours && back->order == 3 && back->opacity == 0.5,
          "a layer of marks read back: " + error);
    check(!read_overlay(R"({kind: "marks"})", "m", error) && error.find("file") != std::string::npos, "marks without a file: " + error);
    check(!read_overlay(R"({kind: "marks", file: "a.gpx", colour: "red"})", "m", error), "a colour that is none");
    check(overlay_name_of("a file (2).v1") == "a file 2 v1" && overlay_name_of("..") == "marks", "a name out of a file's");
}

std::string call_tool(mcp::Endpoint& endpoint, const std::string& arguments, bool* error = nullptr) {
    mcp::HttpRequest request{.method = "POST", .target = "/mcp",
                             .body = R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"terrain_overlay","arguments":)" + arguments + "}}"};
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

// A project, a camera over its start tile, a ground 20 m high on that tile
// only and sloping there, the camera's moves kept.
struct Stage {
    fs::path work;
    std::optional<project::Project> project;
    FrameState frame;
    Bridge bridge;
    UndoStack undo;
    OverlayFrame overlay;
    double ground = 20.0;
    std::uint64_t ground_version = 0;
    std::vector<core::json5::Value> cameras;
    bool open = false; // the project has no place yet
    std::optional<formats::GeoPoint> tied;

    explicit Stage(const char* name) {
        work = fs::temp_directory_path() / name;
        std::error_code ec;
        fs::remove_all(work, ec);
        std::string error;
        project = project::create_project(work / "p", "Marks", "Marks_test", error);
        check(project.has_value(), "a project: " + error);
        frame.edit_camera.valid = true;
        frame.edit_camera.eye = {0.0f, 120.0f, 0.0f};
        frame.edit_camera.view = glm::lookAt(glm::vec3(0.0f, 420.0f, -500.0f), glm::vec3(0.0f, 0.0f, 100.0f), glm::vec3(0.0f, 1.0f, 0.0f));
        frame.edit_camera.fov = 1.0f;
        frame.edit_camera.aspect = 1.5f;
        frame.texture_height = 720.0f;
        bridge.ground_at = [this](const formats::RoutePosition& at) -> std::optional<SurfaceHit> {
            if (at.tile_x != 0 || at.tile_z != 0) return std::nullopt;
            SurfaceHit hit;
            hit.place = at;
            hit.place.y = ground + at.x * 0.01;
            return hit;
        };
        bridge.set_camera = [this](const core::json5::Value& place) {
            cameras.push_back(place);
            return std::string();
        };
        overlay = {.frame = &frame, .bridge = &bridge, .project = project ? &*project : nullptr, .shown = true, .geo = formats::RouteGeo(anchor), .undo = &undo};
        overlay.ground_version = [this](const TerrainKey&) { return ground_version; };
        overlay.route_tiles = [] { return std::vector<TerrainKey>{{0, 0}}; };
        overlay.place_open = [this] { return open; };
        overlay.tie = [this](const formats::GeoPoint& at, std::string&) {
            tied = at;
            return true;
        };
    }
    ~Stage() {
        std::error_code ec;
        fs::remove_all(work, ec);
    }
    [[nodiscard]] fs::path overlays() const { return project->root / "Overlays"; }
};

OverlayTools make_tools(const Stage& stage) {
    return OverlayTools(stage.work / "cache", [](const platform::HttpRequest&) { return platform::HttpResponse{.status = 404}; }, false);
}

void in_a_project() {
    Stage stage("openrts-editor-marks-test");
    if (!stage.project) return;
    const auto source = stage.work / core::utf8_path("из сети/станция (1).KML");
    write(source, station);
    auto tools = make_tools(stage);
    tools.update(stage.overlay);
    // Refused with the reason; nothing is left of it.
    write(stage.work / "bad.gpx", "<gpx>\n<wpt lat=\"1\" lon=\"2\">\n</gpx>");
    const auto refused = tools.add_marks(stage.work / "bad.gpx");
    check(refused.find("line 3") != std::string::npos && tools.overlays().empty() && stage.undo.size() == 0, "a broken file refused with its line: " + refused);
    check(!tools.add_marks(stage.work / "none.gpx").empty(), "no such file");

    std::string name;
    const auto added = tools.add_marks(source, tools.next_marks(), false, &name);
    check(added.empty(), "a file added: " + added);
    const auto copy = stage.overlays() / core::utf8_path(name + ".kml");
    check(name == "станция 1" && bytes_of(copy) == station && fs::exists(stage.overlays() / core::utf8_path(name + ".overlay.json5")), "its copy and description: " + name);
    check(tools.overlays().size() == 1 && tools.overlays()[0].kind == OverlayKind::marks && tools.overlays()[0].opacity == 1.0, "the layer is there");
    const auto* file = tools.marks().file(name);
    check(file && file->placed && file->marks->marks.size() == 3 && file->marks->lines.size() == 2, "read and placed");
    check(stage.undo.size() == 1 && stage.undo.bytes() >= station.size(), "one step, the file's bytes counted in it");
    check(stage.undo.undo() && tools.overlays().empty() && !fs::exists(copy) && !fs::exists(stage.overlays() / core::utf8_path(name + ".overlay.json5")), "undone: both files gone");
    check(stage.undo.redo() && tools.overlays().size() == 1 && bytes_of(copy) == station, "redone: both back");
    check(bytes_of(source) == station, "the file it came from is untouched");

    // The same file again: another name, another colour, over the first.
    std::string second;
    check(tools.add_marks(source, tools.next_marks(), false, &second).empty() && second == "станция 1 2", "a second layer of it: " + second);
    check(tools.overlays().size() == 2 && tools.overlays()[1].name == second && tools.overlays()[1].colour != tools.overlays()[0].colour && tools.overlays()[1].order > tools.overlays()[0].order,
          "its colour and order are its own");
    // Changed, undone; the picture overlays beside it as they were.
    Overlay osm;
    osm.name = "osm";
    osm.kind = OverlayKind::tiles;
    osm.shown = false;
    check(tools.put(osm).empty(), "map tiles beside them");
    const auto osm_file = stage.overlays() / "osm.overlay.json5";
    const auto osm_text = bytes_of(osm_file);
    auto changed = tools.overlays()[1];
    changed.shown = false;
    changed.colour = 0x112233;
    const auto name_changed = changed.name;
    check(tools.put(changed).empty(), "a layer changed");
    const auto found = [&](const std::string& n) { return *std::find_if(tools.overlays().begin(), tools.overlays().end(), [&](const Overlay& o) { return o.name == n; }); };
    check(!found(name_changed).shown && found(name_changed).colour == 0x112233, "as it was changed");
    check(stage.undo.undo() && found(name_changed).shown && found(name_changed).colour != 0x112233, "the change undone");
    check(stage.undo.redo() && !found(name_changed).shown, "and done again");
    check(bytes_of(osm_file) == osm_text, "another overlay's file is not touched");
    // The picture overlays are undone the same way.
    check(tools.remove("osm").empty() && !fs::exists(osm_file) && stage.undo.undo() && bytes_of(osm_file) == osm_text, "a removed picture overlay comes back");

    // The project read again, by another editor.
    {
        auto other = make_tools(stage);
        other.update(stage.overlay);
        check(other.overlays().size() == 3 && other.marks().file(name) && other.marks().file(name)->placed, "read again with the project");
        std::vector<std::string> errors;
        check(read_overlays(stage.overlays(), errors).size() == 3 && errors.empty(), "no errors in the folder");
    }

    // Removed with its copy; one step brings both back.
    check(tools.remove(name).empty() && !fs::exists(copy), "removed with its copy of the file");
    check(stage.undo.undo() && bytes_of(copy) == station && tools.marks().file(name) && tools.marks().file(name)->placed, "and back");
    if (!tools.marks().file(name) || !tools.marks().file(name)->placed) return;
    // A copy changed since by hand is not deleted by the undo.
    std::string third;
    check(tools.add_marks(source, {}, false, &third).empty(), "a third");
    const auto third_copy = stage.overlays() / core::utf8_path(third + ".kml");
    write(third_copy, station + "<!-- mine -->");
    check(stage.undo.undo() && fs::exists(third_copy), "a file changed by hand stays");
    std::error_code ec;
    fs::remove(third_copy, ec);

    // The project tied elsewhere: placed anew.
    const auto before = tools.marks().file(name)->placed->mark(0);
    stage.overlay.geo = formats::RouteGeo(formats::GeoAnchor{.tile_x = 0, .tile_z = 0, .latitude = 48.51, .longitude = 35.0});
    tools.update(stage.overlay);
    tools.update(stage.overlay);
    const auto after = tools.marks().file(name)->placed->mark(0);
    check(before && after && near(after->z - before->z, -1112.0, 4.0), "tied a hundredth of a degree north: the marks go south");
    stage.overlay.geo = formats::RouteGeo(anchor);
    tools.update(stage.overlay);

    // MCP.
    mcp::Endpoint endpoint({.name = "openrts-editor", .title = "test", .version = "0", .instructions = "test"}, "t", 1);
    tools.add_tools(endpoint);
    bool failed = true;
    auto answer = call_tool(endpoint, R"({"action":"marks","name":")" + name + R"(","query":"POSTS km"})", &failed);
    auto parsed = core::json5::parse(answer);
    const auto* items = parsed.ok() ? parsed.value->find("items") : nullptr;
    check(!failed && items && items->items.size() == 1 && items->items[0].find("name")->string == "Middle" && items->items[0].find("description")->string == "Km 12", "marks by words: " + answer);
    answer = call_tool(endpoint, R"({"action":"marks","name":")" + name + R"(","limit":2})", &failed);
    parsed = core::json5::parse(answer);
    check(!failed && parsed.ok() && parsed.value->find("items")->items.size() == 2 && parsed.value->find("found")->number == 5.0, "at most so many, all counted: " + answer);
    stage.cameras.clear();
    call_tool(endpoint, R"({"action":"show","name":")" + name + R"(","index":2})", &failed);
    check(!failed && stage.cameras.size() == 1, "the camera goes to a mark");
    if (stage.cameras.size() == 1) {
        const auto& at = stage.cameras[0];
        const double x = at.find("tile_x")->number * 2048.0 + at.find("x")->number, z = at.find("tile_z")->number * 2048.0 + at.find("z")->number;
        check(std::hypot(x - 739.0, z) < 125.0 && at.find("y")->number > 27.0 && at.find("y")->number < 150.0, "near it, over the ground: " + std::to_string(x) + " " + std::to_string(z));
    }
    call_tool(endpoint, R"({"action":"show","name":")" + name + R"(","index":9})", &failed);
    check(failed, "no such mark");
    write(stage.work / "far.gpx", R"(<gpx version="1.1"><wpt lat="49.5" lon="35"/></gpx>)");
    answer = call_tool(endpoint, R"({"action":"add","kind":"marks","name":"far","colour":"#010203","file":")" + core::path_text((stage.work / "far.gpx").generic_u8string()) + "\"}", &failed);
    check(!failed && found("far").colour == 0x010203, "added by MCP: " + answer);
    const auto far = tools.marks_far("far");
    check(far && near(*far, 109000.0, 3000.0) && !tools.marks_far(name), "a far layer says how far: " + std::to_string(far.value_or(0.0)));
    answer = call_tool(endpoint, R"({"action":"list"})", &failed);
    check(!failed && answer.find("metres_from_route") != std::string::npos && answer.find("\"marks\"") != std::string::npos, "listed: " + answer);

    // Built: nothing of the folder in the route.
    const auto out = stage.work / "out" / "Marks_test";
    const auto built = project::build_project(*stage.project, {.output = out, .jobs = 1, .version = "test"});
    check(built.ok(), "the project builds: " + built.error);
    std::size_t files_built = 0;
    for (const auto& entry : fs::recursive_directory_iterator(out, ec)) {
        const auto text = core::path_text(entry.path().filename());
        ++files_built;
        check(text.find(".overlay.json5") == std::string::npos && text.find(".kml") == std::string::npos && text.find(".gpx") == std::string::npos && text != "Overlays",
              "the built route has nothing of it: " + text);
    }
    check(files_built > 0, "something is built");
}

// The lines the game draws: on the ground, at height zero without it, laid
// again when the ground is another.
void on_the_ground() {
    Stage stage("openrts-editor-marks-ground-test");
    if (!stage.project) return;
    write(stage.overlays() / "s.kml", station);
    write(stage.overlays() / "s.overlay.json5", R"({kind: "marks", file: "Overlays/s.kml", opacity: 0.5, colour: "#00ff00"})");
    auto tools = make_tools(stage);
    tools.update(stage.overlay);
    const auto lines = tools.lines();
    check(lines && lines->tile_x == 0 && lines->tile_z == 0 && lines->points.size() > 100, "lines round the camera");
    if (!lines) return;
    std::size_t on = 0, red = 0, wrong = 0, pieces = 0, longest = 0, same = 0, ahead = 0;
    const auto& points = lines->points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& p = points[i];
        const bool here = std::abs(p.x) < 1023.9f && std::abs(p.z) < 1023.9f;
        const double height = here ? 20.0 + p.x * 0.01 : 0.0;
        // Not the points beside a run's ends: they are only its direction.
        const bool in_a_run = p.colour[3] || (i > 0 && points[i - 1].colour[3]);
        if (!in_a_run) {
            const auto& end = points[i + 1 < points.size() && points[i + 1].colour[3] ? i + 1 : i - 1];
            const bool cut = near(std::abs(end.x), 1024.0, 0.01);
            (cut ? ahead : same) += 1;
            if (cut) wrong += std::hypot(end.x - p.x, end.z - p.z) > 1.0 ? 0 : 1;
            else wrong += end.x == p.x && end.z == p.z ? 0 : 1;
            continue;
        }
        if (std::abs(p.x) < 1023.9f || std::abs(p.x) > 1024.1f) wrong += near(p.y, height + 0.35, 0.02) ? 0 : 1;
        if (!p.colour[3]) continue;
        ++on;
        red += p.colour[0] == 255 && p.colour[1] == 0;
        const double length = std::hypot(points[i + 1].x - p.x, points[i + 1].z - p.z);
        longest = (std::max)(longest, static_cast<std::size_t>(length));
        pieces += near(p.colour[3], 128, 1) ? 0 : 1;
    }
    check(wrong == 0, "every point just over the ground, or over zero without it: " + std::to_string(wrong) + " wrong");
    check(on > 0 && red > 0 && red < on, "the file's red line and the layer's green one");
    check(pieces == 0, "their alpha is the layer's opacity");
    check(longest <= 32, "no piece longer than the ground's steps: " + std::to_string(longest));
    check(points.front().colour[3] == 0 && points.back().colour[3] == 0, "a run starts and ends with a point beside it");
    // Across: 2 ends; Broken: 4; the first cut at two edges.
    check(same == 6 && ahead == 4, "a line's ends, and where it goes on in the next tile: " + std::to_string(same) + " " + std::to_string(ahead));
    // The ground edited there.
    stage.ground = 60.0;
    ++stage.ground_version;
    tools.update(stage.overlay);
    const auto again = tools.lines();
    check(again && again != lines && std::any_of(again->points.begin(), again->points.end(), [](const auto& p) { return p.y > 50.0f; }), "laid again on the edited ground");
    tools.update(stage.overlay);
    check(tools.lines() == again, "nothing changed: nothing is made anew");
    // Only its look changed: the colour of the whole layer.
    auto layer = tools.overlays()[0];
    layer.own_colours = false;
    check(tools.put(layer).empty(), "one colour for all");
    tools.update(stage.overlay);
    check(tools.lines() && std::all_of(tools.lines()->points.begin(), tools.lines()->points.end(), [](const auto& p) { return p.colour[1] == 255 && p.colour[0] == 0; }), "all of them green");
    stage.overlay.shown = false;
    tools.update(stage.overlay);
    check(!tools.lines(), "hidden with the overlays");
    stage.overlay.shown = true;
    layer.shown = false;
    check(tools.put(layer).empty(), "hidden itself");
    tools.update(stage.overlay);
    check(!tools.lines(), "a hidden layer has no lines");
}

// Tens of thousands of points and thousands of marks: how long a frame
// with nothing new takes, and that one names no more than it should.
void large() {
    Stage stage("openrts-editor-marks-large-test");
    if (!stage.project) return;
    std::string text = "<gpx version=\"1.1\">\n";
    char part[128];
    for (int i = 0; i < 5000; ++i) {
        std::snprintf(part, sizeof part, "<wpt lat=\"%.6f\" lon=\"%.6f\"><name>P%d</name></wpt>\n", 48.42 + (i % 71) * 0.0022, 34.88 + (i / 71) * 0.0034, i);
        text += part;
    }
    for (int k = 0; k < 60; ++k) {
        text += "<trk><trkseg>";
        for (int i = 0; i < 1000; ++i) {
            std::snprintf(part, sizeof part, "<trkpt lat=\"%.6f\" lon=\"%.6f\"/>", 48.42 + k * 0.0026 + 0.0004 * std::sin(i * 0.05), 34.88 + i * 0.00024);
            text += part;
        }
        text += "</trkseg></trk>\n";
    }
    write(stage.work / "large.gpx", text + "</gpx>");
    ui::set_ui_language(ui::UiLanguage::russian);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1200.0f, 800.0f};
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    {
        auto tools = make_tools(stage);
        tools.update(stage.overlay);
        check(tools.add_marks(stage.work / "large.gpx", tools.next_marks()).empty(), "a large file added");
        double update = 0.0, draw = 0.0, map = 0.0;
        constexpr int frames = 20;
        for (int i = 0; i < frames + 2; ++i) {
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            ImGui::SetNextWindowSize({1200.0f, 800.0f});
            ImGui::Begin("picture", nullptr, ImGuiWindowFlags_NoDecoration);
            const auto a = std::chrono::steady_clock::now();
            tools.update(stage.overlay);
            const auto b = std::chrono::steady_clock::now();
            tools.draw_in_picture({0.0f, 0.0f}, {1200.0f, 800.0f});
            const auto c = std::chrono::steady_clock::now();
            const auto middle = mercator_pixel(48.5, 35.0, 0);
            tools.draw_on_map(ImGui::GetWindowDrawList(), {.pos = {0.0f, 0.0f}, .size = {1200.0f, 800.0f}, .middle = {middle[0] / 256.0, middle[1] / 256.0}, .scale = 256.0 * 4096.0});
            const auto d = std::chrono::steady_clock::now();
            ImGui::End();
            ImGui::Render();
            if (i < 2) continue;
            const auto ms = [](const auto from, const auto to) { return std::chrono::duration<double, std::milli>(to - from).count() / frames; };
            update += ms(a, b);
            draw += ms(b, c);
            map += ms(c, d);
        }
        std::cout << "60 000 points, 5000 marks: a frame's update " << update << " ms, signs " << draw << " ms, the map " << map << " ms; "
                  << (tools.lines() ? tools.lines()->points.size() : 0) << " points drawn, " << tools.marks().signs_drawn() << " signs, " << tools.marks().names_drawn() << " names\n";
        check(tools.marks().signs_drawn() > 20 && tools.marks().signs_drawn() <= 400 && tools.marks().names_drawn() > 3 && tools.marks().names_drawn() <= 40, "signs and names, not too many");
        // A generous bound: a debug build on a loaded machine too.
        check(update < 20.0 && draw < 20.0 && map < 60.0, "a large file does not stall a frame");
    }
    ImGui::DestroyContext();
    ui::set_ui_language(ui::UiLanguage::english);
}

// The window in Russian, with a mouse: no two things of one id, the button
// opens the files, the list goes to a mark, the tie is offered.
void window() {
    Stage stage("openrts-editor-marks-window-test");
    if (!stage.project) return;
    write(stage.work / "s.kml", station);
    write(stage.work / "t.kml", station);
    int asked = 0;
    std::string pattern;
    stage.bridge.open_files = [&](const std::string&, const std::string& p) {
        ++asked;
        pattern = p;
        return std::vector<fs::path>{stage.work / "s.kml", stage.work / "t.kml"};
    };
    stage.open = true;
    ui::set_ui_language(ui::UiLanguage::russian);
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {800.0f, 1700.0f};
    unsigned char* pixels = nullptr;
    int width = 0, height = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    {
        auto tools = make_tools(stage);
        tools.open_window();
        const auto draw = [&] {
            io.DeltaTime = 1.0f / 60.0f;
            ImGui::NewFrame();
            tools.update(stage.overlay);
            // (The window gives itself a size for its first time: by its name.)
            ImGui::SetWindowPos("###editor_overlays", {0.0f, 0.0f});
            ImGui::SetWindowSize("###editor_overlays", {380.0f, 1680.0f});
            tools.draw_window();
            ImGui::Render();
        };
        const auto click = [&](const float y) {
            io.AddMousePosEvent(60.0f, y);
            draw();
            io.AddMouseButtonEvent(0, true);
            draw();
            io.AddMouseButtonEvent(0, false);
            draw();
        };
        // The height of the first thing with that id, the mouse going down
        // the window; `twice` counts the heights with two of one id.
        int twice = 0;
        const auto find = [&](const auto& is) {
            float at = -1.0f;
            for (float y = 24.0f; y < 1670.0f; y += 4.0f) {
                io.AddMousePosEvent(60.0f, y);
                draw();
                draw();
                const auto& g = *ImGui::GetCurrentContext();
                twice += g.HoveredIdPreviousFrameItemCount > 1 ? 1 : 0;
                if (at < 0.0f && g.HoveredId && is(g.HoveredId)) at = y + 2.0f;
            }
            return at;
        };
        draw();
        draw();
        auto* w = ImGui::FindWindowByName("###editor_overlays");
        check(w != nullptr, "the window is drawn");
        if (w) {
            w->StateStorage.SetInt(w->GetID(ui::tr("Add an overlay")), 1);
            const auto button = w->GetID("###add_marks");
            const float at = find([&](const ImGuiID id) { return id == button; });
            check(at > 0.0f, "the button is found");
            click(at);
            check(asked == 1 && pattern.find("*.kml") != std::string::npos && tools.overlays().size() == 2, "it asks for files and adds them: " + std::to_string(tools.overlays().size()));
            w->StateStorage.SetInt(w->GetID(ui::tr("Add an overlay")), 0);
            draw();
            const auto id_in = [&](const char* layer, const char* id) {
                const ImGuiID seed = ImHashStr(layer, 0, w->ID);
                return ImHashStr(id, 0, seed);
            };
            const auto tie = id_in("t", "###tie");
            const float tie_at = find([&](const ImGuiID id) { return id == tie; });
            check(tie_at > 0.0f, "a project without a place is offered the file's");
            click(tie_at);
            check(stage.tied && near(stage.tied->latitude, 48.5, 0.01) && near(stage.tied->longitude, 35.0, 0.05), "tied by the file's middle");
            stage.open = false;
            const auto show = id_in("t", "###show");
            const float show_at = find([&](const ImGuiID id) { return id == show; });
            stage.cameras.clear();
            click(show_at);
            check(show_at > 0.0f && stage.cameras.size() == 1, "\"Show\" takes the camera there");
            // The list, searched by a word, a click on what is left of it.
            const auto search = id_in("t", "##marks_search");
            const float search_at = find([&](const ImGuiID id) { return id == search; });
            check(search_at > 0.0f, "the list of a layer just added is open");
            click(search_at);
            io.AddInputCharactersUTF8("EAST");
            draw();
            draw();
            stage.cameras.clear();
            for (float y = search_at + 16.0f; y < search_at + 60.0f && stage.cameras.empty(); y += 6.0f) click(y);
            check(stage.cameras.size() == 1, "a click in the list moves the camera");
            if (stage.cameras.size() == 1) {
                const auto& to = stage.cameras[0];
                check(near(to.find("tile_x")->number * 2048.0 + to.find("x")->number, 739.0, 5.0), "to the mark found, not to the list's first");
            }
            check(twice == 0, "two things of one id under the mouse at " + std::to_string(twice) + " heights");
        }
    }
    ImGui::DestroyContext();
    ui::set_ui_language(ui::UiLanguage::english);
}

} // namespace

int main() {
    ui::set_ui_language(ui::UiLanguage::english);
    places();
    names();
    files();
    in_a_project();
    on_the_ground();
    large();
    window();
    if (failures) {
        std::cerr << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "editor marks: all checks passed\n";
    return 0;
}
