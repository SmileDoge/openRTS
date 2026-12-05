// Writes .act files for the scenario editor. The game reads them through
// parse_activity; the layout follows the files RTS writes.

#include "openrts/formats/activity.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <string_view>

namespace openrts::formats {
namespace {

[[nodiscard]] std::string quote(const std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    out += text;
    out.push_back('"');
    return out;
}

[[nodiscard]] std::string token(const std::string_view text) {
    if (text.find_first_of(" \t\r\n()\"") == std::string_view::npos) return std::string(text);
    return quote(text);
}

[[nodiscard]] std::string number(const double value, const int decimals) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    return buffer;
}

[[nodiscard]] std::string time_text(const std::int32_t seconds) {
    const auto value = (std::max)(seconds, 0);
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%d:%02d:%02d", value / 3600, (value / 60) % 60, value % 60);
    return buffer;
}

[[nodiscard]] std::string point_text(const ActivityPoint& point) {
    return std::to_string(point.tile_x) + " " + std::to_string(point.tile_z) + " " + number(point.x, 4) + " " + number(point.y, 4) + " " +
           number(point.z, 4);
}

[[nodiscard]] std::string utf16_file(const std::string_view text) {
    std::string out("\xFF\xFE", 2);
    out.reserve(text.size() * 2 + 2);
    const auto put = [&](const std::uint32_t unit) {
        out.push_back(static_cast<char>(unit & 0xFF));
        out.push_back(static_cast<char>((unit >> 8) & 0xFF));
    };
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        std::uint32_t code = c;
        std::size_t length = 1;
        if (c >= 0xF0) {
            code = c & 0x07u;
            length = 4;
        } else if (c >= 0xE0) {
            code = c & 0x0Fu;
            length = 3;
        } else if (c >= 0xC0) {
            code = c & 0x1Fu;
            length = 2;
        }
        if (i + length > text.size()) length = 1;
        for (std::size_t k = 1; k < length; ++k) code = (code << 6) | (static_cast<unsigned char>(text[i + k]) & 0x3Fu);
        i += length;
        if (code >= 0x10000) {
            code -= 0x10000;
            put(0xD800 + (code >> 10));
            put(0xDC00 + (code & 0x3FF));
        } else {
            put(code);
        }
    }
    return out;
}

void indent(std::string& out, const int depth) { out.append(static_cast<std::size_t>(depth), '\t'); }

void line(std::string& out, const int depth, const std::string& text) {
    indent(out, depth);
    out += text;
    out += "\r\n";
}

// "Name ( values... children... )", the event blocks as written.
void write_node(std::string& out, const ActivityNode& node, const int depth) {
    indent(out, depth);
    out += token(node.name);
    out += " (";
    if (node.values.empty() && node.children.empty()) {
        out += " )\r\n";
        return;
    }
    bool first = true;
    for (const auto& value : node.values) {
        out += first ? " " : " ";
        out += token(value);
        first = false;
    }
    if (node.children.empty()) {
        out += " )\r\n";
        return;
    }
    out += "\r\n";
    for (const auto& child : node.children) write_node(out, child, depth + 1);
    indent(out, depth);
    out += ")\r\n";
}

void write_events(std::string& out, const std::string_view block, const std::vector<ActivityEvent>& events, const int depth) {
    if (events.empty()) return;
    line(out, depth, std::string(block) + " (");
    for (const auto& event : events) {
        line(out, depth + 1, "ServiceEvent (");
        line(out, depth + 2, "ID ( " + std::to_string(event.id) + " )");
        line(out, depth + 2, "ActivationLevel ( " + std::to_string(event.activation_level) + " )");
        line(out, depth + 2, std::string("Enabled ( ") + (event.enabled ? "1" : "0") + " )");
        if (!event.conditions.empty()) {
            line(out, depth + 2, "Action (");
            for (const auto& condition : event.conditions) write_node(out, condition, depth + 3);
            line(out, depth + 2, ")");
        }
        if (!event.outcomes.empty()) {
            line(out, depth + 2, "Outcome (");
            for (const auto& outcome : event.outcomes) write_node(out, outcome, depth + 3);
            line(out, depth + 2, ")");
        }
        if (event.permanent) line(out, depth + 2, "Permanent ( 1 )");
        line(out, depth + 1, ")");
    }
    line(out, depth, ")");
}

void write_block_points(std::string& out, const std::string_view block, const std::vector<ActivityBlockPoint>& points, const int depth) {
    if (points.empty()) return;
    line(out, depth, std::string(block) + " (");
    for (const auto& point : points) {
        line(out, depth + 1, "BlockPoint (");
        line(out, depth + 2, "ID ( " + std::to_string(point.id) + " )");
        line(out, depth + 2, std::string("Enabled ( ") + (point.enabled ? "1" : "0") + " )");
        if (point.location) line(out, depth + 2, "Location ( " + point_text(*point.location) + " )");
        if (point.passed != 0) line(out, depth + 2, "NumPassed ( " + std::to_string(point.passed) + " )");
        if (!point.affects.empty()) {
            std::string affects = "PointAffects ( " + std::to_string(point.affects.size());
            for (const auto id : point.affects) affects += " " + std::to_string(id);
            affects += " )";
            line(out, depth + 2, affects);
        }
        if (point.release_time) line(out, depth + 2, "ReleaseOnTime ( " + time_text(*point.release_time) + " )");
        if (point.release_on_reach)
            line(out, depth + 2, "ReleaseOnReach ( " + std::to_string(point.release_on_reach->first) + " " +
                                     std::to_string(point.release_on_reach->second) + " )");
        if (point.release_on_approach)
            line(out, depth + 2, "ReleaseOnApproach ( " + std::to_string(point.release_on_approach->first) + " " +
                                     std::to_string(point.release_on_approach->second) + " )");
        if (point.release_manual) line(out, depth + 2, "ReleaseManual ( 1 )");
        if (point.suppress_errors) line(out, depth + 2, "SuppressErrors ( )");
        line(out, depth + 1, ")");
    }
    line(out, depth, ")");
}

void write_wagon_group(std::string& out, const ActivityWagonGroup& group, const int depth) {
    line(out, depth, "WagonGroup (");
    if (group.first != -1 || group.last != -1)
        line(out, depth + 1, "Range ( " + std::to_string(group.first) + " " + std::to_string(group.last) + " )");
    if (group.place_drag != 0) line(out, depth + 1, "PlaceDrag ( " + std::to_string(group.place_drag) + " )");
    const auto ends = [&](const std::string_view key, const std::uint8_t bits, const int shift) {
        const auto value = (bits >> shift) & 3;
        if (value == 0) return;
        line(out, depth + 1, std::string(key) + " ( " + std::to_string(value) + " )");
    };
    ends("DisconnectTrainPipe", group.ends_set, 0);
    ends("DisconnectChargingPipe", group.ends_set, 2);
    ends("DisconnectEPCable", group.ends_set, 4);
    ends("CloseEndValves", group.ends_set, 6);
    ends("ConnectTrainPipe", group.ends_clear, 0);
    ends("ConnectChargingPipe", group.ends_clear, 2);
    ends("ConnectEPCable", group.ends_clear, 4);
    ends("OpenEndValves", group.ends_clear, 6);
    if (group.handbrake) line(out, depth + 1, "HandbrakePercent ( " + number(*group.handbrake * 100.0f, 1) + " )");
    if (group.cold) line(out, depth + 1, std::string("Cold ( ") + (*group.cold ? "1" : "0") + " )");
    line(out, depth, ")");
}

void write_train(std::string& out, const ActivityTrain& train, const int depth) {
    line(out, depth, "Train (");
    line(out, depth + 1, "ID ( " + std::to_string(train.id) + " )");
    if (!train.consist.empty()) line(out, depth + 1, "Consist ( " + token(train.consist) + " 1 )");
    if (train.start || train.heading) {
        line(out, depth + 1, "TrainPlacement (");
        if (train.start) line(out, depth + 2, "PointStart ( " + point_text(*train.start) + " )");
        if (train.heading) line(out, depth + 2, "PointHeading ( " + point_text(*train.heading) + " )");
        line(out, depth + 1, ")");
    }
    if (train.start_time) line(out, depth + 1, "TrainStartTime ( " + time_text(*train.start_time) + " )");
    if (train.remove_time) line(out, depth + 1, "TrainRemoveTime ( " + time_text(*train.remove_time) + " )");
    if (train.max_speed) line(out, depth + 1, "TrainMaxSpeed ( " + number(*train.max_speed, 3) + " )");
    if (train.acceleration) {
        std::string rates = "TrainAcceleration ( " + number(*train.acceleration, 3);
        if (train.deceleration) rates += " " + number(*train.deceleration, 3);
        rates += " )";
        line(out, depth + 1, rates);
    }
    if (train.efficiency != 1.0f) line(out, depth + 1, "TrainEfficiency ( " + number(train.efficiency, 3) + " )");
    if (train.startup_speed != 0.0f) line(out, depth + 1, "StartupSpeed ( " + number(train.startup_speed, 3) + " )");
    if (train.finish_speed != 0.0f) line(out, depth + 1, "FinishSpeed ( " + number(train.finish_speed, 3) + " )");
    if (train.start_offset != 0.0f) line(out, depth + 1, "TrainStartOffset ( " + number(train.start_offset, 3) + " )");
    if (train.no_return) line(out, depth + 1, "TrainDistanceOfNoReturn ( " + number(*train.no_return, 3) + " )");
    if (!train.service_type.empty()) line(out, depth + 1, "TrainServiceType ( " + token(train.service_type) + " )");
    if (!train.flags.empty()) {
        std::string flags = "TrainFlags ( ";
        for (std::size_t i = 0; i < train.flags.size(); ++i) flags += (i == 0 ? "" : " ") + token(train.flags[i]);
        flags += " )";
        line(out, depth + 1, flags);
    }
    if (train.state) line(out, depth + 1, "TrainState ( " + std::to_string(*train.state) + " )");
    if (!train.wagon_groups.empty()) {
        line(out, depth + 1, "WagonParameters ( " + std::to_string(train.wagon_groups.size()));
        for (const auto& group : train.wagon_groups) write_wagon_group(out, group, depth + 2);
        line(out, depth + 1, ")");
    }
    if (!train.schedule.empty()) {
        line(out, depth + 1, "TrainSchedule ( " + std::to_string(train.schedule.size()));
        for (const auto& stop : train.schedule) {
            line(out, depth + 2, "Station (");
            line(out, depth + 3, "StationName ( " + quote(stop.station) + " )");
            if (stop.skipped != 0) line(out, depth + 3, "NumSkipped ( " + std::to_string(stop.skipped) + " )");
            if (stop.passengers != 0.0f) line(out, depth + 3, "NumPassengers ( " + number(stop.passengers, 0) + " )");
            line(out, depth + 3, "ArrivalTime ( " + time_text(stop.arrival) + " )");
            line(out, depth + 3, "DepartureTime ( " + time_text(stop.departure) + " )");
            if (!stop.align.empty()) line(out, depth + 3, "AlignWhenStops ( " + token(stop.align) + " )");
            if (stop.suppress_errors) line(out, depth + 3, "SuppressErrors ( )");
            line(out, depth + 2, ")");
        }
        line(out, depth + 1, ")");
    }
    if (train.timetable_tolerance) line(out, depth + 1, "TrainTimetableTollerance ( " + number(*train.timetable_tolerance, 3) + " )");
    if (train.check_doors) line(out, depth + 1, "TrainCheckOpenedDoorsAtStop ( 1 )");
    line(out, depth, ")");
}

void write_service(std::string& out, const ActivityService& service, const int depth) {
    line(out, depth, "Service (");
    line(out, depth + 1, "ID ( " + std::to_string(service.id) + " )");
    if (!service.name.empty()) line(out, depth + 1, "Name ( " + quote(service.name) + " )");
    std::string type = service.type_name;
    if (type.empty()) {
        switch (service.type) {
        case ActivityServiceType::player: type = "PLAYER"; break;
        case ActivityServiceType::standing: type = "STATIC"; break;
        case ActivityServiceType::traffic: type = "TRAFFIC"; break;
        default: break;
        }
    }
    if (!type.empty()) line(out, depth + 1, "Type ( " + token(type) + " )");
    if (!service.path.empty()) line(out, depth + 1, "Path ( " + token(service.path) + " 1 )");
    if (!service.starts.empty()) {
        line(out, depth + 1, "ServiceStartup (");
        line(out, depth + 2, "ServiceStarts ( " + token(service.starts) + " )");
        line(out, depth + 1, ")");
    }
    if (!service.flags.empty()) {
        std::string flags = "ServiceFlags ( ";
        for (std::size_t i = 0; i < service.flags.size(); ++i) flags += (i == 0 ? "" : " ") + token(service.flags[i]);
        flags += " )";
        line(out, depth + 1, flags);
    }
    if (!service.trains.empty()) {
        line(out, depth + 1, "ServiceTrains ( " + std::to_string(service.trains.size()));
        for (const auto& train : service.trains) write_train(out, train, depth + 2);
        line(out, depth + 1, ")");
    }
    write_block_points(out, "ServiceBlockPoints", service.block_points, depth + 1);
    write_events(out, "ServiceEvents", service.events, depth + 1);
    line(out, depth, ")");
}

} // namespace

std::string write_activity(const Activity& activity) {
    std::string out = "SIMISA@@@@@@@@@@JINX0a1t______\r\n\r\nTr_Activity_Header (\r\n";
    line(out, 1, "RouteID ( " + token(activity.route_id) + " )");
    line(out, 1, "Name ( " + quote(activity.name) + " )");
    line(out, 1, "Description ( " + quote(activity.description) + " )");
    line(out, 1, "ActivityType ( " + quote(activity.type) + " )");
    line(out, 1, "ActivityStartsIn ( " + token(activity.starts_in) + " )");
    line(out, 1, "ActivityEndsIn ( " + token(activity.ends_in) + " )");
    line(out, 1, "Duration ( " + time_text(activity.duration) + " )");
    line(out, 1, "Season ( " + std::to_string(activity.season) + " )");
    line(out, 1, "Weather ( " + std::to_string(activity.weather) + " )");
    line(out, 1, "ActivityStarts ( " + time_text(activity.start_time) + " )");
    line(out, 0, ")");

    if (activity.player_train) {
        std::string player = "PlayerStartsInTrain ( " + std::to_string(activity.player_train->service) + " " +
                             std::to_string(activity.player_train->train) + " " + std::to_string(activity.player_train->wagon);
        if (!activity.player_train->area.empty()) player += " " + token(activity.player_train->area);
        player += " )";
        line(out, 0, player);
    }
    if (activity.player_position) {
        line(out, 0, "PlayerStartsInTile ( " + std::to_string(activity.player_position->tile_x) + " " +
                         std::to_string(activity.player_position->tile_z) + " )");
        line(out, 0, "PlayerStartPosition ( " + number(activity.player_position->x, 4) + " " +
                         number(activity.player_position->y, 4) + " " + number(activity.player_position->z, 4) + " )");
    }
    const auto fail = [&](const std::string_view key, const std::optional<bool>& flag) {
        if (flag) line(out, 0, std::string(key) + " ( " + (*flag ? "1" : "0") + " )");
    };
    fail("FailActivityOnDerail", activity.fail_on_derail);
    fail("FailActivityOnCouplingBreak", activity.fail_on_coupling_break);
    fail("FailActivityOnForcingJunction", activity.fail_on_forcing_junction);
    fail("FailActivityOnPassingRedSignal", activity.fail_on_passing_red_signal);
    fail("FailActivityOnPassingStopSignal", activity.fail_on_passing_stop_signal);
    if (activity.no_return != 5000.0f)
        line(out, 0, "TrainsDistanceOfNoReturn ( " + number(activity.no_return, 3) + " )");
    if (activity.traffic_limits) {
        line(out, 0, "TrafficLimitsTable (");
        for (const auto& limit : *activity.traffic_limits)
            line(out, 1, "TrafficLimit ( " + number(limit.radius, 3) + " " + number(limit.speed, 3) + " )");
        line(out, 0, ")");
    }
    write_block_points(out, "GlobalBlockPoints", activity.global_block_points, 0);
    if (!activity.objects.empty()) {
        line(out, 0, "StaticObjects ( " + std::to_string(activity.objects.size()));
        for (const auto& object : activity.objects) {
            line(out, 1, "Object (");
            if (!object.type.empty()) line(out, 2, "Type ( " + token(object.type) + " )");
            if (!object.file.empty())
                line(out, 2, "Shape ( " + token(object.file) + " " + std::to_string(object.location) + " )");
            line(out, 2, std::string("Visible ( ") + (object.visible ? "1" : "0") + " )");
            if (!object.sound_type.empty()) line(out, 2, "SoundType ( " + token(object.sound_type) + " )");
            if (!object.wagon_id.empty()) line(out, 2, "SoundWagonID ( " + token(object.wagon_id) + " )");
            line(out, 1, ")");
        }
        line(out, 0, ")");
    }
    if (!activity.menus.empty()) {
        line(out, 0, "ActivityMenus (");
        for (const auto& menu : activity.menus) {
            line(out, 1, "ActivityMenu (");
            line(out, 2, "MenuID ( " + std::to_string(menu.id) + " )");
            if (!menu.name.empty()) line(out, 2, "Name ( " + quote(menu.name) + " )");
            if (menu.main) line(out, 2, "MainActivityMenu ( 1 )");
            if (!menu.items.empty()) {
                line(out, 2, "MenuItems (");
                for (const auto& item : menu.items) {
                    line(out, 3, "MenuItem (");
                    line(out, 4, "ItemLabel ( " + quote(item.label) + " )");
                    line(out, 4, "MenuItemID ( " + std::to_string(item.id) + " )");
                    line(out, 4, std::string("Enabled ( ") + (item.enabled ? "1" : "0") + " )");
                    line(out, 4, std::string("Visible ( ") + (item.visible ? "1" : "0") + " )");
                    line(out, 3, ")");
                }
                line(out, 2, ")");
            }
            line(out, 1, ")");
        }
        line(out, 0, ")");
    }
    write_events(out, "GlobalEvents", activity.global_events, 0);
    if (!activity.services.empty()) {
        line(out, 0, "Services (");
        for (const auto& service : activity.services) write_service(out, service, 1);
        line(out, 0, ")");
    }
    return out;
}

bool save_activity(const std::filesystem::path& file, const Activity& activity, std::string& error) {
    const auto bytes = utf16_file(write_activity(activity));
    const auto temp = std::filesystem::path(file).concat(".tmp");
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) {
            error = "cannot create " + temp.string();
            return false;
        }
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!out) {
            error = "cannot write " + temp.string();
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
            return false;
        }
    }
    std::error_code ec;
    if (std::filesystem::exists(file, ec)) {
        auto backup = std::filesystem::path(file);
        backup += ".bak";
        std::filesystem::copy_file(file, backup, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) {
            error = "cannot back up " + std::filesystem::path(file).string() + ": " + ec.message();
            std::filesystem::remove(temp, ec);
            return false;
        }
        std::filesystem::remove(file, ec);
        if (ec) {
            error = "cannot replace " + std::filesystem::path(file).string() + ": " + ec.message();
            std::filesystem::remove(temp, ec);
            return false;
        }
    }
    std::filesystem::rename(temp, file, ec);
    if (ec) {
        error = "cannot rename " + temp.string() + ": " + ec.message();
        return false;
    }
    return true;
}

} // namespace openrts::formats
