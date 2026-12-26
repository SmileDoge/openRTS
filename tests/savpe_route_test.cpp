// openRTS's САВПЭ and a path edited while it works (docs/savpe.md): its
// stops are the path's as it is now, whatever address its route lies at
// (testers 2026-12-25: a path extended point by point kept the stops of
// its first version).
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include <openrts/core/vfs.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/simulation/dispatcher.hpp>
#include <openrts/simulation/electronic_map.hpp>
#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/train_route.hpp>

#include "savpe_voice.hpp"

namespace {

using namespace openrts;
using viewer::SavpeVoice;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (condition) return;
    ++failures;
    std::cerr << "FAIL: " << what << '\n';
}

std::string platform(const int id, const double offset, const int other, const std::string& station) {
    return "PlatformItem ( TrItemId ( " + std::to_string(id) + " ) TrItemRData ( 0 0 " + std::to_string(offset) + " 0 0 ) TrItemSData ( "
        + std::to_string(offset) + " 00000006 ) PlatformName ( \"" + station + "\" ) Station ( \"" + station + "\" ) PlatformTrItemData ( 00000000 "
        + std::to_string(other) + " ) )\n";
}

// end 10 - [1: 3000 m] - end 11, platforms at 300-500, 1000-1200, 1700-1900 and 2500-2700 m.
std::unique_ptr<simulation::TrackNetwork> line() {
    std::string sections, refs, items;
    for (int i = 0; i < 30; ++i) sections += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(100.0 * i) + " 0 0 0 ";
    const double starts[] = {300.0, 1000.0, 1700.0, 2500.0};
    const char* names[] = {"Alpha", "Bravo", "Charlie", "Delta"};
    for (int p = 0; p < 4; ++p) {
        items += platform(2 * p, starts[p], 2 * p + 1, names[p]) + platform(2 * p + 1, starts[p] + 200.0, 2 * p, names[p]);
        refs += "TrItemRef ( " + std::to_string(2 * p) + " ) TrItemRef ( " + std::to_string(2 * p + 1) + " ) ";
    }
    const std::string tdb = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 11\n"
                            "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 30 " + sections + ") TrItemRefs ( 8 " + refs + ") ) TrPins ( 1 1 "
                            "TrPin ( 10 1 ) TrPin ( 11 1 ) ) )\n"
                            "TrackNode ( 10 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
                            "TrackNode ( 11 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
                            ") TrItemTable ( 8\n" + items + ") )\n";
    auto lengths = formats::parse_track_sections("SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1 TrackSection ( 1 SectionSize ( 1.5 100 ) ) )\n");
    auto database = formats::parse_track_database(tdb);
    check(lengths.ok() && database.ok(), "the line parses: " + database.error);
    return std::make_unique<simulation::TrackNetwork>(std::move(database), std::move(lengths));
}

simulation::PathPlan to(const double end) {
    return {.name = "path", .start = {1, 50.0, true}, .points = {{.kind = simulation::PlanPointKind::end, .node = 1, .offset = end}}};
}

} // namespace

int main() {
    const auto network = line();
    const core::Vfs vfs;
    const auto stops = [&](SavpeVoice& voice, const SavpeVoice::Setup& setup) {
        if (!voice.fits(setup)) {
            std::string log;
            voice.make(setup, *network, vfs, log);
        }
        return voice.all_stops().size();
    };
    const auto setup_of = [](const simulation::TrainRoute* route) {
        return SavpeVoice::Setup{.train = 7, .route = route, .script = *core::VirtualPath::parse("TRAINS/TRAINSET/none/none.sms"), .route_folder = "none"};
    };

    // The new route where the old one lay.
    {
        SavpeVoice voice;
        auto route = simulation::build_route(*network, to(800.0));
        check(route.ok() && stops(voice, setup_of(&route)) == 1, "the first version: one stop");
        const auto same = route;
        check(same.made == route.made && voice.fits(setup_of(&route)), "the same route, looked at again: nothing made anew");
        route = simulation::build_route(*network, to(2900.0));
        check(stops(voice, setup_of(&route)) == 4, "extended: four stops, not the first version's");
        route = simulation::build_route(*network, to(1500.0));
        check(stops(voice, setup_of(&route)) == 2, "shortened: two");
    }
    // As Track control edits it: the dispatcher's, point after point.
    {
        simulation::Dispatcher dispatcher(*network);
        SavpeVoice voice;
        int at_the_same = 0;
        const simulation::TrainRoute* before = nullptr;
        for (int i = 0; i < 40; ++i) {
            const double ends[] = {800.0, 1500.0, 2100.0, 2900.0};
            const auto plan = to(ends[i % 4]);
            dispatcher.assign(7, plan, simulation::build_route(*network, plan));
            const auto* route = dispatcher.route(7);
            at_the_same += route == before;
            before = route;
            const auto found = stops(voice, setup_of(route));
            check(found == static_cast<std::size_t>(i % 4 + 1), "version " + std::to_string(i) + " of the path: " + std::to_string(found) + " stops");
        }
        std::cout << "a new route at the old one's address " << at_the_same << " times of 39\n";
    }
    // A passenger train without a САВПЭ in its cab: the stops and a timetable's
    // times, nothing said and nothing told of voices.
    {
        const auto route = simulation::build_route(*network, to(2900.0));
        SavpeVoice voice;
        std::string log;
        SavpeVoice::Setup setup{.train = 7, .route = &route, .route_folder = "none"};
        voice.make(setup, *network, vfs, log);
        check(voice.silent() && voice.all_stops().size() == 4 && voice.voices_text().empty() && voice.train_voices().empty(), "the stops alone: " + log);
        auto timetable = simulation::savpe_new_timetable(voice.all_stops());
        timetable.number = 31;
        timetable.path = "path";
        timetable.kind = simulation::SavpeTrainKind::passenger;
        timetable.start = 43200.0;
        timetable.stops[1].stops = false;
        simulation::savpe_make_times(timetable, voice.all_along(), {}, 300.0, 0.0f);
        setup.timetable = &timetable;
        setup.timetable_version = 1;
        check(!voice.fits(setup), "a timetable made: taken anew");
        voice.make(setup, *network, vfs, log);
        check(voice.device().stops().size() == 3 && voice.arrival().size() == 3 && voice.arrival()[2] > voice.arrival()[1] && voice.train_voices().empty(),
              "its three stops with their times: " + log);
        // Along the whole line: nothing said.
        for (int i = 0; i < 280; ++i) voice.update(50.0 + 10.0 * i, -1.0f, 10.0f, 1.0f, nullptr, nullptr, vfs);
        check(voice.said().empty() && voice.place() && *voice.place() > 2800.0, "it follows the train and says nothing");
    }
    // The leading end by the train's two ends, 200 m long, on a leg from node
    // 1's 50 m on (testers 2026-12-26: a train taken on another track of the
    // last station went back by its length on the screen).
    {
        const auto route = simulation::build_route(*network, to(2900.0));
        const auto& leg = route.legs[0];
        using Place = simulation::TrackLocation;
        const auto lead = [&](const std::optional<Place>& front, const std::optional<Place>& rear) {
            return simulation::savpe_leading_end(leg, front, rear, 200.0).value_or(-1.0);
        };
        const auto is = [](const double at, const double wanted) { return std::abs(at - wanted) < 0.01; };
        check(is(lead(Place{1, 1250.0, true}, Place{1, 1050.0, true}), 1200.0), "both ends on it: the front");
        check(is(lead(Place{7, 40.0, true}, Place{1, 1100.0, true}), 1250.0), "its front gone off it: the train's length past its rear");
        check(is(lead(Place{1, 1100.0, false}, Place{7, 40.0, false}), 1250.0), "the rear leads and has gone off it");
        check(is(lead(Place{1, 60.0, true}, Place{7, 300.0, true}), 10.0), "its rear not on it yet: the front");
        check(is(lead(Place{7, 300.0, false}, Place{1, 60.0, false}), 10.0), "the rear leads, the front not on it yet");
        check(lead(Place{7, 40.0, true}, Place{7, 10.0, true}) < 0.0 && lead({}, {}) < 0.0, "neither on it: not known");
        // Metre by metre off the leg at 1500 m: never back.
        simulation::SavpeReckoning reckoning;
        double was = 1000.0, back = 0.0;
        for (double at = 1000.0; at < 2200.0; at += 1.0) {
            const auto end = [&](const double p) { return p <= 1500.0 ? Place{1, p + 50.0, true} : Place{7, p - 1500.0, true}; };
            auto place = simulation::savpe_leading_end(leg, end(at), end(at - 200.0), 200.0);
            if (place) reckoning.on_path(*place, 1.0);
            else place = reckoning.off_path(1.0, {});
            back = (std::max)(back, was - *place);
            was = *place;
        }
        check(back <= 0.0 && is(was, 2199.0), "taken off its path at a switch: counted on, never back (" + std::to_string(back) + ", " + std::to_string(was) + ")");
    }
    // Switches off the straight on a route: each one's speed from the train
    // signal before it that faces the train.
    {
        auto route = simulation::build_route(*network, to(2900.0));
        for (const double at : {300.0, 900.0, 1000.0, 2800.0}) route.legs[0].junctions.push_back({.junction = 999, .distance = at});
        const simulation::SpeedLimits limits(*network, 0.0f);
        // Node 1's offsets: 50 m more than the route's metres.
        const std::vector<simulation::MapSignal> signals = {
            {.object = 1, .node = 1, .offset = 750.0, .forward = true, .name = "Н"},   // 700 m
            {.object = 2, .node = 1, .offset = 900.0, .forward = false, .name = "Ч2"}, // facing the other way
            {.object = 3, .node = 1, .offset = 1000.0, .forward = true, .name = "М5"}, // a shunting one
            {.object = 4, .node = 2, .offset = 900.0, .forward = true, .name = "Н9"},  // on another track
        };
        const auto bare = simulation::savpe_route_limits(*network, limits, route, simulation::TrainCategory::passenger);
        const auto known = simulation::savpe_route_limits(*network, limits, route, simulation::TrainCategory::passenger, signals);
        check(bare.turns.size() == 4 && bare.turns[1].from < 0.0 && std::abs(bare.turns[1].speed * 3.6f - 40.0f) < 0.1f, "no signals: at the switches");
        check(known.turns.size() == 4 && known.turns[0].from < 0.0 && std::abs(known.turns[1].from - 700.0) < 0.1 && std::abs(known.turns[2].from - 700.0) < 0.1 &&
                  known.turns[1].at == 900.0 && known.turns[3].from < 0.0,
              "both switches past the signal from it; one before it and one 2 km on by themselves");
    }
    if (failures == 0) std::cout << "savpe route: ok\n";
    return failures == 0 ? 0 : 1;
}
