#pragma once

// What the Track objects tool's sources share (track_object_tools.cpp,
// track_speed_posts.cpp): the route's metres, MCP values, the picture's
// colours and labels.

#include <openrts/core/json5.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/mcp/endpoint.hpp>
#include <openrts/ui/layout.hpp>

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>

#include <glm/vec3.hpp>

namespace openrts::editor::objects_common {

namespace json5 = core::json5;

inline constexpr double tile_size = formats::route_tile_size;
inline constexpr double pi = std::numbers::pi;
inline constexpr double degrees = pi / 180.0;
// A click this near an object on the track (pixels) takes it.
inline constexpr float pick_pixels = 12.0f;
// Objects on the track drawn this near the camera (m).
inline constexpr double drawn_within = 600.0;

inline constexpr ImU32 colour_marker = IM_COL32(255, 255, 255, 170);
inline constexpr ImU32 colour_chosen = IM_COL32(120, 200, 255, 240);
inline constexpr ImU32 colour_new = IM_COL32(255, 230, 120, 230);
inline constexpr ImU32 colour_way = IM_COL32(90, 230, 110, 240);
inline constexpr ImU32 colour_not_way = IM_COL32(240, 90, 80, 240);

// A placing tool's `track`: the track object the thing goes on (0: the nearest).
[[nodiscard]] inline std::uint64_t only_track(const json5::Value& args) {
    const auto* v = args.find("track");
    return v && v->is_number() && v->number > 0.0 ? static_cast<std::uint64_t>(v->number) : std::uint64_t{0};
}

[[nodiscard]] inline double number_of(const json5::Value* value, const double otherwise) {
    return value && value->is_number() ? value->number : otherwise;
}
[[nodiscard]] inline bool bool_of(const json5::Value* value, const bool otherwise) {
    return value && value->is_boolean() ? value->boolean : otherwise;
}
[[nodiscard]] inline std::string string_of(const json5::Value* value, std::string otherwise = {}) {
    return value && value->is_string() ? value->string : std::move(otherwise);
}

[[nodiscard]] inline glm::dvec3 route_metres(const formats::RoutePosition& place) {
    return {place.tile_x * tile_size + place.x, place.y, place.tile_z * tile_size + place.z};
}

[[nodiscard]] inline json5::Value place_value(const glm::dvec3& p) {
    const auto tx = static_cast<std::int32_t>(std::floor((p.x + tile_size * 0.5) / tile_size));
    const auto tz = static_cast<std::int32_t>(std::floor((p.z + tile_size * 0.5) / tile_size));
    return mcp::object_value({{"tile_x", mcp::number_value(tx)},
                              {"tile_z", mcp::number_value(tz)},
                              {"x", mcp::number_value(p.x - tx * tile_size)},
                              {"y", mcp::number_value(p.y)},
                              {"z", mcp::number_value(p.z - tz * tile_size)}});
}

[[nodiscard]] inline std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// A model's file name (its path's last part).
[[nodiscard]] inline std::string file_name(const std::string& path) { return path.substr(path.find_last_of("/\\") + 1); }

[[nodiscard]] inline glm::dvec3 forward_of(const double heading) { return {std::sin(heading), 0.0, std::cos(heading)}; }
[[nodiscard]] inline glm::dvec3 right_of(const double heading) { return {std::cos(heading), 0.0, -std::sin(heading)}; }

// A heading as TrSignalType's angle: radians from 0 to 2 pi.
[[nodiscard]] inline float signal_angle(double heading) {
    heading = std::fmod(heading, 2.0 * pi);
    if (heading < 0.0) heading += 2.0 * pi;
    return static_cast<float>(heading);
}

inline void label_at(ImDrawList* list, const ImVec2 at, const std::string& text) {
    if (text.empty()) return;
    const ImVec2 size = ImGui::CalcTextSize(text.c_str());
    ImVec2 a{at.x + 16.0f, at.y + 16.0f};
    // Whole at the picture's edge: moved in beside it.
    const ImVec2 least = list->GetClipRectMin(), most = list->GetClipRectMax();
    a.x = (std::max)((std::min)(a.x, most.x - size.x - 8.0f), least.x + 8.0f);
    a.y = (std::max)((std::min)(a.y, most.y - size.y - 6.0f), least.y + 6.0f);
    list->AddRectFilled({a.x - 4.0f, a.y - 2.0f}, {a.x + size.x + 4.0f, a.y + size.y + 2.0f}, IM_COL32(0, 0, 0, 170), 3.0f);
    list->AddText(a, IM_COL32(255, 255, 255, 255), text.c_str());
}

// A label on its own row, then its field the whole width.
inline bool double_row(const char* label, const char* id, double& value, const double step, const double fast, const char* format) {
    ui::wrapped_text(label);
    ImGui::SetNextItemWidth(-FLT_MIN);
    return ImGui::InputDouble(id, &value, step, fast, format);
}

} // namespace openrts::editor::objects_common
