// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Paths, the dispatcher's junction reservations, speed limits and the test
// driver (docs/paths.md) on a synthetic station with a passing loop.
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <openrts/formats/rolling_stock.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/formats/train_path.hpp>
#include <openrts/simulation/auto_driver.hpp>
#include <openrts/simulation/diamonds.hpp>
#include <openrts/simulation/dispatcher.hpp>
#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/traffic.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/simulation/train_run.hpp>
#include <openrts/simulation/train_route.hpp>

namespace {

using namespace openrts;
using simulation::PathPlan;
using simulation::PlanPoint;
using simulation::PlanPointKind;
using simulation::TrackNetwork;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << what << '\n';
    }
}

bool near(const double a, const double b, const double tolerance = 1e-3) { return std::abs(a - b) <= tolerance; }

const char* sections_text = R"(SIMISA@@@@@@@@@@JINX0T0t______
TrackSections ( 1
    TrackSection ( 1 SectionSize ( 1.5 100 ) )
)
TrackShapes ( 1
    TrackShape ( 7
        FileName ( Switch.s )
        NumPaths ( 2 )
        MainRoute ( 0 )
        ClearanceDist ( 25 )
        SectionIdx ( 1 0 0 0 0 1 )
        SectionIdx ( 1 1.5 0 0.1 5 1 )
    )
)
)";

// `count` straight 100 m sections along +z from (x, z).
std::string straight(const int count, const double x, const double z) {
    std::string text;
    for (int i = 0; i < count; ++i) {
        text += "1 0 0 0 0 1 1 00 0 0 " + std::to_string(x) + " 0 " + std::to_string(z + 100.0 * i) + " 0 0 0 ";
    }
    return text;
}

std::string vector_node(const int index, const int count, const double x, const double z, const std::string& pins,
                        const std::string& items = {}) {
    return "TrackNode ( " + std::to_string(index) + " TrVectorNode ( TrVectorSections ( " + std::to_string(count) + " "
        + straight(count, x, z) + ") " + items + ") TrPins ( 1 1 " + pins + ") )\n";
}

std::string junction_node(const int index, const std::string& pins, const int uid, const double z) {
    return "TrackNode ( " + std::to_string(index) + " TrJunctionNode ( 0 7 0 ) UiD ( 0 0 " + std::to_string(uid)
        + " 0 0 0 0 0 " + std::to_string(z) + " 0 0 0 ) TrPins ( 1 2 " + pins + ") )\n";
}

std::string end_node(const int index, const std::string& pin) {
    return "TrackNode ( " + std::to_string(index) + " TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 "
        + pin + ") )\n";
}

std::string pin(const int node, const int direction) {
    return "TrPin ( " + std::to_string(node) + " " + std::to_string(direction) + " ) ";
}

// end 10 - [1: 1000 m] - junction 20 (z 1000) - main [2] / loop [3] (400 m)
// - junction 21 (z 1400) - [4: 1000 m, a 40 km/h post at 200 m for
// eastbound trains] - end 11.
// `resume`: a second post on node 4, the 40's end at 600 m (for the
// КЛУБ's limit at the front, SpeedLimit::at_head).
// `extra`: more nodes (TrackNodes then `count` of them).
std::unique_ptr<TrackNetwork> station(const bool resume = false, const std::string& extra = {}, const int count = 21) {
    const std::string nodes =
        vector_node(1, 10, 0, 0, pin(10, 1) + pin(20, 1)) + junction_node(20, pin(1, 0) + pin(2, 1) + pin(3, 1), 55, 1000)
        + vector_node(2, 4, 0, 1000, pin(20, 0) + pin(21, 0)) + vector_node(3, 4, 5, 1000, pin(20, 0) + pin(21, 0))
        + junction_node(21, pin(4, 1) + pin(2, 0) + pin(3, 0), 56, 1400)
        + vector_node(4, 10, 0, 1400, pin(21, 1) + pin(11, 1),
                      resume ? "TrItemRefs ( 2 TrItemRef ( 0 ) TrItemRef ( 1 ) ) " : "TrItemRefs ( 1 TrItemRef ( 0 ) ) ")
        + end_node(10, pin(1, 1)) + end_node(11, pin(4, 0));
    std::string items = "SpeedPostItem ( TrItemId ( 0 ) TrItemSData ( 200 00000006 ) "
                        "SpeedpostTrItemData ( 642 40 1.5708 ) )\n";
    if (resume) items += "SpeedPostItem ( TrItemId ( 1 ) TrItemSData ( 600 00000006 ) SpeedpostTrItemData ( 643 1.5708 ) )\n";
    const std::string tdb = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( " + std::to_string(count) + "\n" + nodes + extra
        + ") TrItemTable ( " + (resume ? "2" : "1") + "\n" + items + ") )\n";
    auto sections = formats::parse_track_sections(sections_text);
    auto db = formats::parse_track_database(tdb);
    check(sections.ok() && db.ok(), "synthetic station parses: " + db.error);
    return std::make_unique<TrackNetwork>(std::move(db), std::move(sections));
}

PlanPoint point(const PlanPointKind kind, const std::uint32_t node, const double offset,
                std::map<std::uint32_t, std::uint32_t> branches = {}) {
    PlanPoint p;
    p.kind = kind;
    p.node = node;
    p.offset = offset;
    p.branches = std::move(branches);
    return p;
}

void test_routes(const TrackNetwork& net) {
    PathPlan plan{.name = "east", .start = {1, 100.0, true}, .points = {point(PlanPointKind::end, 4, 500.0)}};
    auto route = simulation::build_route(net, plan);
    check(route.ok(), "route east builds: " + route.error);
    if (!route.ok()) return;
    const auto& leg = route.legs.front();
    check(near(leg.length(), 900.0 + 400.0 + 500.0), "route east is 1800 m");
    check(leg.junctions.size() == 2 && leg.junctions[0].junction == 20 && leg.junctions[0].facing
              && leg.junctions[1].junction == 21 && !leg.junctions[1].facing
              && leg.junctions[0].branch == leg.junctions[1].branch,
          "facing 20, trailing 21 from the same track");
    check(leg.locate(2, 100.0) && near(*leg.locate(2, 100.0), 1000.0) == (leg.junctions[0].branch == 0),
          "a place on the way is found at its distance");

    plan.points.front().branches = {{20, 1}};
    route = simulation::build_route(net, plan);
    check(route.ok() && route.legs.front().junctions[0].branch == 1 && route.legs.front().junctions[1].branch == 1,
          "a chosen branch takes the loop");

    // Into the main track, back out to the start line.
    PathPlan shunt{.name = "shunt",
                   .start = {1, 100.0, true},
                   .points = {point(PlanPointKind::reverse, 2, 200.0, {{20, 0}}), point(PlanPointKind::end, 1, 300.0)}};
    route = simulation::build_route(net, shunt);
    check(route.ok() && route.legs.size() == 2, "a reverse point splits the route: " + route.error);
    if (route.ok() && route.legs.size() == 2) {
        check(near(route.legs[0].length(), 1100.0) && near(route.legs[1].length(), 900.0), "leg lengths");
        check(route.legs[1].junctions.size() == 1 && !route.legs[1].junctions[0].facing, "back out trailing through 20");
    }

    // Through a .pat and back: the loop (branch 1) reads back as RTS reads
    // it (the last branch that reaches the next junction); the main track
    // (branch 0) needs a point on it, which the writer adds.
    for (const std::uint32_t branch : {1u, 0u}) {
        plan.points.front().branches = {{20, branch}};
        route = simulation::build_route(net, plan);
        const auto pat = simulation::path_from_route(net, plan, route);
        const auto parsed = formats::parse_train_path(formats::write_train_path(pat));
        check(parsed.ok() && parsed.points.size() == (branch == 1 ? 4u : 5u),
              "the written .pat reads back, branch " + std::to_string(branch));
        std::string error;
        const auto again = simulation::plan_from_path(net, parsed, &error);
        check(again.has_value(), "the .pat resolves on the network: " + error);
        if (!again) continue;
        const auto rebuilt = simulation::build_route(net, *again);
        check(rebuilt.ok() && rebuilt.legs.front().junctions.size() == 2 && rebuilt.legs.front().junctions[0].branch == branch
                  && again->start.forward && near(rebuilt.legs.front().length(), route.legs.front().length(), 0.5),
              "the .pat gives the same way, branch " + std::to_string(branch));
    }
}

// Points to pass marked on a map in any order (testers 2026-12-27, Киевский
// ход: a point past Нара marked first, then a side track of Нара: no way, or
// 390 km through the loop at the route's far end and back). The station of
// station() with a loop to turn round on at its far end:
// end 10 - [1: 1000 m] - 20 - main [2] / side [3] (400 m) - 21 - [4: 1000 m] - 22 - loop [5: 2000 m] back to 22.
void test_marked_points() {
    const std::string nodes =
        vector_node(1, 10, 0, 0, pin(10, 1) + pin(20, 1)) + junction_node(20, pin(1, 0) + pin(2, 1) + pin(3, 1), 55, 1000)
        + vector_node(2, 4, 0, 1000, pin(20, 0) + pin(21, 0)) + vector_node(3, 4, 5, 1000, pin(20, 0) + pin(21, 0))
        + junction_node(21, pin(4, 1) + pin(2, 0) + pin(3, 0), 56, 1400) + vector_node(4, 10, 0, 1400, pin(21, 1) + pin(22, 1))
        + junction_node(22, pin(4, 0) + pin(5, 1) + pin(5, 0), 57, 2400) + vector_node(5, 20, 0, 2400, pin(22, 0) + pin(22, 0))
        + end_node(10, pin(1, 1));
    const std::string tdb = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 22\n" + nodes + ") TrItemTable ( 0\n) )\n";
    auto sections = formats::parse_track_sections(sections_text);
    auto db = formats::parse_track_database(tdb);
    check(sections.ok() && db.ok(), "the station with a loop parses: " + db.error);
    const TrackNetwork net(std::move(db), std::move(sections));
    const auto via = PlanPointKind::via, end = PlanPointKind::end;
    const auto length = [](const simulation::TrainRoute& route) { return route.ok() && route.legs.size() == 1 ? route.legs.front().length() : -1.0; };

    // Past the station, then on its side track, then the end: marked backwards.
    PathPlan plan{.name = "marked", .start = {1, 100.0, true}, .points = {point(via, 4, 500.0), point(via, 3, 200.0), point(end, 4, 900.0)}};
    check(!simulation::build_route(net, plan).ok(), "in the order marked no way leads there");
    const auto ordered = simulation::order_points(net, plan);
    const auto route = simulation::build_route(net, ordered);
    check(near(length(route), 900.0 + 400.0 + 900.0), "in the way's own order: 2200 m through the side track: " + route.error);
    check(ordered.points.size() == 3 && ordered.points[0].node == 3 && ordered.points[1].node == 4 && ordered.points[2].kind == end,
          "the side track first, then the point past the station");
    if (route.ok())
        check(simulation::passing_numbers(route.legs.front(), {{4, 500.0}, {3, 200.0}, {2, 100.0}}) == std::vector<std::size_t>{2, 1, 3},
              "the marks numbered as the way passes them, one off it last");
    check(simulation::passing_numbers({}, {{4, 500.0}, {3, 200.0}}) == std::vector<std::size_t>{1, 2}, "with no way: as marked");

    // The end on the loop, a point before it: the nearest way to the point
    // comes round the loop's other end, past the place the end is at.
    PathPlan loop{.name = "loop", .start = {4, 100.0, true}, .points = {point(via, 5, 1500.0), point(end, 5, 1900.0)}};
    check(length(simulation::build_route(net, loop)) < 0.0, "the nearest way to the point leads on no farther");
    check(near(length(simulation::build_route(net, simulation::order_points(net, loop))), 900.0 + 1900.0), "passed the other way: 2800 m");

    // Back through the loop: the points on the way there and on the way back
    // stay as marked, the same place twice too.
    PathPlan back{.name = "back", .start = {4, 100.0, true}, .points = {point(via, 5, 1000.0), point(via, 3, 200.0), point(end, 1, 500.0)}};
    const auto returned = simulation::order_points(net, back);
    check(returned.points.size() == 3 && returned.points[0].node == 5 && returned.points[1].node == 3, "round the loop, then the side track on the way back");
    check(near(length(simulation::build_route(net, returned)), 900.0 + 2000.0 + 1000.0 + 400.0 + 500.0), "4800 m round the loop and back");

    // Chosen branches and tracks to avoid hold; nothing found: the plan as it was.
    auto main_only = plan;
    for (auto& p : main_only.points) p.branches = {{20, 0}};
    check(simulation::order_points(net, main_only).points[0].node == 4, "a branch chosen away from the point: no order, the plan as it was");
    auto shut = plan;
    for (auto& p : shut.points) p.avoid = {1, 2, 3};
    check(length(simulation::build_route(net, simulation::order_points(net, shut))) > 0.0, "a point on a track to avoid is still passed");
    shut.points[1].node = 2;
    check(simulation::order_points(net, shut).points[0].node == 2, "and the other track with it");

    // A plan with a wait keeps its order: it is a train's path, not marks.
    auto wait = plan;
    wait.points[0].kind = PlanPointKind::wait;
    check(simulation::order_points(net, wait).points[0].node == 4, "a path with a wait is left alone");
    // As many points as are put in order, marked from the far end, and one more.
    PathPlan many{.name = "many", .start = {1, 100.0, true}};
    for (std::size_t i = 0; i < simulation::most_ordered_points; ++i) many.points.push_back(point(via, 4, 900.0 - 50.0 * static_cast<double>(i)));
    many.points.push_back(point(end, 4, 950.0));
    check(near(length(simulation::build_route(net, simulation::order_points(net, many))), 900.0 + 400.0 + 950.0), "ten points marked backwards");
    many.points.insert(many.points.begin(), point(via, 4, 925.0));
    check(near(simulation::order_points(net, many).points.front().offset, 925.0), "eleven: the plan as it was");
}

const std::string car_common = R"(
    Size ( 3m 4m 20m )
    WheelRadius ( 0.6m )
    Coupling ( Type ( Automatic ) Spring ( Stiffness ( 1e6 1e6 ) Damping ( 1e6 1e6 ) Break ( 1e7 1e7 ) r0 ( 0.1m 0.1m ) ) )
    Friction ( 1000 1 0 0 1 )
    Adheasion ( 0.2 0.3 2 0 )
    BrakeEquipmentType ( "Triple_valve, Auxilary_reservoir" )
    BrakeSystemType ( "Air_single_pipe" )
    MaxBrakeForce ( 100kN )
    TripleValveRatio ( 2.5 )
    MaxReleaseRate ( 20 )
    MaxApplicationRate ( 30 )
    MaxAuxilaryChargingRate ( 2 )
    BrakeCylinderPressureForMaxBrakeBrakeForce ( 55 )
    DerailBufferForce ( 732kN )
)";

struct Stock {
    formats::WagonDefinition engine = formats::parse_wagon("Wagon ( loco\n Type ( Engine )\n Mass ( 100t )\n" + car_common
                                                           + R"()
Engine ( loco
    Type ( Electric )
    MaxPower ( 3000kW )
    MaxForce ( 300kN )
    MaxVelocity ( 100km/h )
    AirBrakesMainResVolume ( 30 )
    EngineControllers ( Throttle ( 0 1 0.1 0 NumNotches ( 10 ) ) )
))");
    formats::WagonDefinition wagon = formats::parse_wagon("Wagon ( car\n Type ( Freight )\n Mass ( 60t )\n" + car_common + ")");
    [[nodiscard]] std::vector<simulation::CarSetup> cars() const {
        return {{.definition = &engine}, {.definition = &wagon}, {.definition = &wagon}};
    }
};

void test_reservations() {
    auto net = station();
    Stock stock;
    simulation::Train a(stock.cars());
    simulation::Train b(stock.cars());
    std::string error;
    check(a.place(*net, 1, 300.0, true, &error), "train A placed: " + error);
    check(b.place(*net, 4, 300.0, false, &error), "train B placed: " + error);
    simulation::Dispatcher dispatcher(*net);
    // A: east through the loop; B: west through the main track.
    PathPlan east{.name = "A", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
    PathPlan west{.name = "B", .start = {4, 400.0, false}, .points = {point(PlanPointKind::end, 1, 500.0, {{21, 0}})}};
    auto east_route = simulation::build_route(*net, east);
    auto west_route = simulation::build_route(*net, west);
    check(east_route.ok() && west_route.ok(), "both routes build");
    dispatcher.assign(a.id(), east, east_route);
    const std::vector<const simulation::Train*> trains{&a, &b};
    dispatcher.update(trains);
    const auto* j20 = net->junction(20);
    const auto* j21 = net->junction(21);
    check(j20->reservations.size() == 1 && j20->reservations.front().first == a.id() && j20->selected == 1,
          "A reserves junction 20 and sets it for the loop");
    check(j21->reservations.size() == 1 && j21->selected == 1, "A reserves junction 21 trailing from the loop");
    const auto* pa = dispatcher.progress(a.id());
    check(pa && pa->on_route && near(pa->head, 100.0, 0.5) && near(pa->tail, 40.0, 1.0), "A is found on its path");
    // Node 4 runs on to a buffer stop: a path ending on it holds the stub
    // to the buffer (500 m beyond its end point).
    check(dispatcher.authority_ahead(a.id()) && near(*dispatcher.authority_ahead(a.id()), 2100.0, 1.0),
          "A's way is reserved to its end and on along the stub to the buffer stop");
    {
        // Ending between two junctions (the main track): no more than the path.
        auto other = station();
        simulation::Train c(stock.cars());
        check(c.place(*other, 1, 300.0, true, &error), "train C placed: " + error);
        simulation::Dispatcher alone(*other);
        PathPlan main{.name = "M", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 2, 200.0, {{20, 0}})}};
        alone.assign(c.id(), main, simulation::build_route(*other, main));
        const std::vector<const simulation::Train*> only{&c};
        alone.update(only);
        check(alone.authority_ahead(c.id()) && near(*alone.authority_ahead(c.id()), 900.0, 1.0),
              "a path ending between junctions is reserved to its end only: " + std::to_string(alone.authority_ahead(c.id()).value_or(-1.0)));
    }
    check(!net->throw_junction(20, 0, b.id()), "a reserved junction cannot be thrown by hand");

    dispatcher.assign(b.id(), west, west_route);
    dispatcher.update(trains);
    dispatcher.update(trains);
    const auto* pb = dispatcher.progress(b.id());
    // A waits for B to leave the line beyond 21, and lets B have 21; B
    // waits at 20 for A to leave the line it needs.
    check(j21->reservations.front().first == b.id() && j21->selected == 0, "B takes junction 21 for the main track");
    check(j20->reservations.front().first == a.id() && j20->selected == 1, "A keeps junction 20");
    check(pa->blocked_at == 21u && pb && pb->blocked_at == 20u, "each waits at the far junction of the loop");

    // Drive both with the test driver: they cross in the loop and arrive.
    simulation::AutoDriver driver_a(simulation::attach_keyboard_driver(a));
    simulation::AutoDriver driver_b(simulation::attach_keyboard_driver(b));
    const auto orders = [&](const simulation::Train& train) {
        simulation::DriveOrders o;
        const auto* p = dispatcher.progress(train.id());
        const auto* route = dispatcher.route(train.id());
        if (!p || !route || !p->on_route) {
            o.hold = true;
            return o;
        }
        const auto& leg = route->legs[p->leg];
        o.direction = p->front_leads ? 1 : -1;
        o.stop_distance = (std::min)(p->authority, leg.length()) - p->head;
        if (p->finished) o.hold = true;
        return o;
    };
    std::vector<simulation::Train*> moving{&a, &b};
    std::size_t contacts = 0;
    double closest = 1e9;
    for (int i = 0; i < static_cast<int>(900.0 / simulation::train_step); ++i) {
        driver_a.step(simulation::train_step, a, orders(a));
        driver_b.step(simulation::train_step, b, orders(b));
        contacts += simulation::resolve_contacts(moving).size();
        a.step();
        b.step();
        dispatcher.update(trains);
        if (const auto fa = a.front_end(); fa && b.front_end()) {
            const auto pa_point = fa->pose();
            const auto pb_point = b.front_end()->pose();
            closest = (std::min)(closest, simulation::distance(pa_point, pb_point));
        }
        if (pa->finished && pb->finished) break;
    }
    std::cerr << "  crossing: A head " << pa->head << " finished " << pa->finished << ", B head " << pb->head
              << " finished " << pb->finished << ", closest fronts " << closest << " m\n";
    check(contacts == 0, "the trains never touch");
    check(pa->finished && pb->finished, "both trains reach their ends");
    check(!a.derailed() && !b.derailed(), "nobody derails");
}

// A path begun a metre or two ahead of the train (Track control's "Place
// start point here", testers 2026-12-18): the train is on it, short of its
// start, and its junctions are set from the first.
// The station with a second line across node 1 with no junction: a diamond
// (docs/native-signalling-implementation.md, "Diamonds"). Node 22, three
// 100 m sections at 0.2 rad (11.5 degrees) to node 1, `height` m up,
// crosses node 1's centre line at its 500 m and its own 200 m; junction 23
// at its end leads to nodes 24 and 25. Both lines are joined to the rest of
// the track, so neither is an island.
std::unique_ptr<TrackNetwork> crossing_station(const double height) {
    const double h = 0.2;
    const double sx = std::sin(h), sz = std::cos(h);
    const double x0 = -200.0 * sx, z0 = 500.0 - 200.0 * sz;
    const double x3 = x0 + 300.0 * sx, z3 = z0 + 300.0 * sz;
    const auto run = [&](const int count, const double x, const double z, const double heading) {
        std::string text;
        for (int i = 0; i < count; ++i)
            text += "1 0 0 0 0 1 1 00 0 0 " + std::to_string(x + 100.0 * i * std::sin(heading)) + " " + std::to_string(height) + " "
                + std::to_string(z + 100.0 * i * std::cos(heading)) + " 0 " + std::to_string(heading) + " 0 ";
        return text;
    };
    const auto vector = [&](const int index, const int count, const double x, const double z, const double heading, const std::string& pins) {
        return "TrackNode ( " + std::to_string(index) + " TrVectorNode ( TrVectorSections ( " + std::to_string(count) + " "
            + run(count, x, z, heading) + ") ) TrPins ( 1 1 " + pins + ") )\n";
    };
    const std::string extra = vector(22, 3, x0, z0, h, pin(26, 1) + pin(23, 1))
        + "TrackNode ( 23 TrJunctionNode ( 0 7 0 ) UiD ( 0 0 57 0 0 0 " + std::to_string(x3) + " " + std::to_string(height) + " "
        + std::to_string(z3) + " 0 0 0 ) TrPins ( 1 2 " + pin(22, 0) + pin(24, 1) + pin(25, 1) + ") )\n"
        + vector(24, 1, x3, z3, h, pin(23, 1) + pin(27, 1)) + vector(25, 1, x3, z3, h + 0.15, pin(23, 1) + pin(28, 1))
        + end_node(26, pin(22, 1)) + end_node(27, pin(24, 0)) + end_node(28, pin(25, 0));
    return station(false, extra, 28);
}

void test_diamonds() {
    // Found by the geometry, its spans as the fouling rule gives them: 4.1 / sin 0.2 = 20.7 m either way.
    {
        const auto net = crossing_station(0.0);
        const auto found = simulation::find_diamonds(*net);
        check(found.diamonds.size() == 1 && found.flyovers.empty(), "two tracks crossing at grade are one diamond");
        if (found.diamonds.size() == 1) {
            const auto& d = found.diamonds.front();
            check(d.side[0].node == 1 && d.side[1].node == 22 && d.crossing && !d.items, "the diamond is of nodes 1 and 22, by the geometry");
            check(near(d.side[0].at, 500.0, 0.5) && near(d.side[1].at, 200.0, 0.5), "it lies at node 1's 500 m and node 22's 200 m");
            check(near(d.angle_deg, 11.46, 0.1) && near(d.height_m, 0.0, 0.01), "at 11.5 degrees, one level");
            const double half = 4.1 / std::sin(0.2);
            check(near(d.side[0].from, 500.0 - half, 0.5) && near(d.side[0].to, 500.0 + half, 0.5), "node 1's span: 4.1 / sin θ either way");
            check(near(d.side[1].from, 200.0 - half, 0.5) && near(d.side[1].to, 200.0 + half, 0.5), "node 22's span the same");
            check(&net->diamonds() != nullptr && net->diamonds().size() == 1, "the network keeps what it found");
            check(simulation::diamonds_on(net->diamonds(), 1, 400.0, 482.0).size() == 1 &&
                      simulation::diamonds_on(net->diamonds(), 1, 300.0, 470.0).empty(),
                  "a way onto the span meets it, one short of it does not");
        }
    }
    // The same line 6 m up: a flyover, not a diamond.
    {
        const auto net = crossing_station(6.0);
        const auto found = simulation::find_diamonds(*net);
        check(found.diamonds.empty() && found.flyovers.size() == 1, "a track 6 m above another is a flyover, not a diamond");
        check(net->diamonds().empty(), "the network has no diamond under a flyover");
    }
    // The dispatcher: a path over one track waits short of the span while the other is held or under a train.
    {
        auto net = crossing_station(0.0);
        Stock stock;
        simulation::Train a(stock.cars());
        simulation::Train b(stock.cars());
        simulation::Train c(stock.cars());
        std::string error;
        check(a.place(*net, 1, 300.0, true, &error), "train A placed by the diamond: " + error);
        check(b.place(*net, 22, 100.0, true, &error), "train B placed on the crossing line: " + error);
        simulation::Dispatcher dispatcher(*net);
        PathPlan along{.name = "A", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 1, 900.0)}};
        PathPlan across{.name = "B", .start = {22, 90.0, true}, .points = {point(PlanPointKind::end, 22, 290.0)}};
        auto along_route = simulation::build_route(*net, along);
        auto across_route = simulation::build_route(*net, across);
        check(along_route.ok() && across_route.ok(), "both paths build");
        dispatcher.assign(a.id(), along, along_route);
        std::vector<const simulation::Train*> trains{&a, &b};
        dispatcher.update(trains);
        dispatcher.assign(b.id(), across, across_route);
        dispatcher.update(trains);
        dispatcher.update(trains);
        const double half = 4.1 / std::sin(0.2);
        const auto* pa = dispatcher.progress(a.id());
        const auto* pb = dispatcher.progress(b.id());
        check(pa && near(pa->authority, 700.0, 1.0), "A, first, keeps its way over the diamond");
        check(pb && near(pb->authority, 200.0 - half - 90.0, 0.6) && pb->blocked_by == a.id(),
              "B's way stops short of the diamond's span: A's way holds the other track");
        // A past the crossing: B goes on.
        check(a.place(*net, 1, 600.0, true, &error), "train A moved past the diamond: " + error);
        dispatcher.update(trains);
        check(pb && near(pb->authority, 200.0, 1.0) && pb->blocked_by == 0, "with A past it, B's way runs over the diamond");
        // A train with no path standing on the other track holds it too.
        dispatcher.clear(a.id());
        check(c.place(*net, 1, 515.0, true, &error), "train C placed on the diamond: " + error);
        trains = {&b, &c};
        dispatcher.update(trains);
        check(pb && near(pb->authority, 200.0 - half - 90.0, 0.6) && pb->blocked_by == c.id(), "a train standing on the other track stops B short of it");
        trains = {&b};
        dispatcher.update(trains);
        check(pb && near(pb->authority, 200.0, 1.0), "with it gone B goes on");
    }
}

void test_start_ahead() {
    auto net = station();
    Stock stock;
    simulation::Train a(stock.cars());
    std::string error;
    check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
    simulation::Dispatcher dispatcher(*net);
    PathPlan east{.name = "A", .start = {1, 302.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
    auto route = simulation::build_route(*net, east);
    check(route.ok(), "the route builds");
    dispatcher.assign(a.id(), east, route);
    const std::vector<const simulation::Train*> trains{&a};
    dispatcher.update(trains);
    const auto* p = dispatcher.progress(a.id());
    check(p && p->on_route && p->front_leads && near(p->head, -2.0, 0.5), "2 m short of the path's start: on it, head -2 m");
    check(net->junction(20)->selected == 1 && net->junction(20)->reservations.size() == 1, "the first junction is set for the path");
    // Too far short of it: not its path yet.
    simulation::Dispatcher later_dispatcher(*net);
    PathPlan later{.name = "B", .start = {1, 500.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 0}})}};
    auto later_route = simulation::build_route(*net, later);
    later_dispatcher.assign(a.id(), later, later_route);
    later_dispatcher.update(trains);
    check(later_dispatcher.progress(a.id()) && !later_dispatcher.progress(a.id())->on_route, "200 m short of the start: not on the path");
}

// A place just past a switch belongs to the branch it lies on, where the two
// branches are centimetres apart. Compared by samples every 2 m, the branch
// whose sample fell nearer took it, and a path from there "does not connect"
// (2026-12-25, looking for why a scenario's traffic train had that error).
void test_places_past_a_switch() {
    // The loop leaves the junction 0.2 m beside the main track, its samples
    // 1 m out of step with the main track's.
    const std::string nodes = vector_node(1, 10, 0, 0, pin(10, 1) + pin(20, 1)) + junction_node(20, pin(1, 0) + pin(2, 1) + pin(3, 1), 55, 1000)
        + vector_node(2, 4, 0, 1000, pin(20, 0) + pin(11, 1)) + vector_node(3, 4, 0.2, 999, pin(20, 0) + pin(12, 1))
        + end_node(10, pin(1, 1)) + end_node(11, pin(2, 0)) + end_node(12, pin(3, 0));
    const std::string tdb = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 20\n" + nodes + ") )\n";
    TrackNetwork net(formats::parse_track_database(tdb), formats::parse_track_sections(sections_text));
    int wrong = 0;
    for (const std::uint32_t node : {2u, 3u}) {
        for (double offset = 2.0; offset < 40.0; offset += 0.7) {
            const auto place = net.point(node, offset);
            const auto found = place ? net.locate(*place, 10.0) : std::nullopt;
            if (!found || found->node != node || !near(found->offset, offset, 0.01)) ++wrong;
        }
    }
    check(wrong == 0, "places past a switch are found on their own branch: " + std::to_string(wrong) + " are not");
    // A path from such a place, as a .pat gives it.
    std::string error;
    for (const std::uint32_t node : {2u, 3u}) {
        const PathPlan plan{.name = "out", .start = {node, 7.0, false}, .points = {point(PlanPointKind::end, 1, 300.0)}};
        const auto route = simulation::build_route(net, plan);
        const auto pat = formats::parse_train_path(formats::write_train_path(simulation::path_from_route(net, plan, route)));
        const auto again = simulation::plan_from_path(net, pat, &error);
        check(again && again->start.node == node, "a path from 7 m past the switch, branch track " + std::to_string(node) + ": " + error);
    }
}

// A .pat made for another version of the route: junctions put in, moved or
// taken out since (testers 2026-12-25: "no junction at path point 21", and
// the player and a third of the scenario's traffic had no way). It is laid
// over the places of its points.
void test_older_paths(const TrackNetwork& net) {
    PathPlan plan{.name = "old", .start = {1, 100.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
    const auto pat = simulation::path_from_route(net, plan, simulation::build_route(net, plan));
    check(pat.nodes.size() == 4 && pat.points[1].junction() && pat.points[2].junction(), "the path lists both junctions");
    if (pat.nodes.size() != 4) return;
    std::string error;
    const auto laid = [&](const formats::TrainPath& path, const std::string& what) {
        error.clear();
        const auto read = simulation::plan_from_path(net, path, &error);
        check(read.has_value(), what + ": it resolves, " + error);
        auto route = read ? simulation::build_route(net, *read) : simulation::TrainRoute{};
        check(!read || (route.ok() && read->start.forward && route.legs.size() == 1 && route.legs.front().junctions.size() == 2
                        && near(route.legs.front().length(), 1800.0, 0.5)),
              what + ": over both junctions to the end, " + route.error);
        return route;
    };
    check(laid(pat, "as written").places == 0, "a path that fits is taken as written");

    auto older = pat;
    older.nodes[1].next = 3; // past junction 21, put in since
    auto route = laid(older, "a junction it does not list");
    check(route.places == 1 && route.missed == 0, "a junction it does not list: its one place passed");

    auto moved = pat;
    moved.points[1].position.z -= 40.0F; // junction 20 was 40 m nearer
    route = laid(moved, "a junction moved");
    check(route.places == 2 && route.missed == 0, "a junction moved: both places passed");

    // A point on the loop between the two: the loop, though the main track
    // is the junction's main route.
    auto loop = moved;
    loop.points.push_back({loop.points[1].position, 1, 0});
    loop.points.back().position.x = 5.0F;
    loop.points.back().position.z += 240.0F;
    loop.nodes.push_back({.next = 2, .next_siding = formats::PathNode::invalid, .point = 4});
    loop.nodes[1].next = 4;
    route = laid(loop, "a point on the loop");
    check(route.places == 3 && route.missed == 0 && route.legs.size() == 1 && route.legs.front().junctions.front().branch == 1,
          "a point on the loop: the way takes the loop");

    auto elsewhere = pat;
    for (const int i : {1, 2}) elsewhere.points[i].position.x += 100.0F;
    error.clear();
    check(!simulation::plan_from_path(net, elsewhere, &error) && error.find("no junction at path point 1") != std::string::npos
              && error.find("2 of its 2 places") != std::string::npos,
          "a path whose places lie on no track is refused: " + error);
}

// Where a leg ends at a reverse point (testers 2026-12-25: after coupling in
// a scenario the exit signal never opened): the cars an engine is sent for may
// stand short of the point, over it or past it.
void test_reverse_points() {
    Stock stock;
    std::string error;
    const auto stand = [](simulation::Dispatcher& dispatcher, const simulation::Train& train, const double seconds) {
        const std::vector<const simulation::Train*> trains{&train};
        for (int i = 0; i * simulation::train_step < seconds; ++i) dispatcher.update(trains);
    };
    const auto text = [](const simulation::RouteProgress* p) {
        return p ? std::string(p->on_route ? "on" : "off") + " its path, leg " + std::to_string(p->leg) + ", head " + std::to_string(p->head)
                       + (p->front_leads ? ", front leads" : ", rear leads")
                 : std::string("no path");
    };
    // The train at 240..300 m of node 1, the path from `start` to the
    // reverse point and back to 50 m.
    const auto back = [](const double start, const double reverse) {
        return PathPlan{.name = "R", .start = {1, start, true}, .points = {point(PlanPointKind::reverse, 1, reverse), point(PlanPointKind::end, 1, 50.0)}};
    };
    {
        auto net = station();
        simulation::Train a(stock.cars());
        check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
        simulation::Dispatcher dispatcher(*net);
        const auto plan = back(200.0, 280.0);
        dispatcher.assign(a.id(), plan, simulation::build_route(*net, plan));
        const auto* p = dispatcher.progress(a.id());
        stand(dispatcher, a, 0.1);
        check(p->on_route && p->leg == 0 && p->front_leads && near(p->head, 100.0, 1.0) && near(p->tail, 40.0, 1.0),
              "the reverse point under the train: its front leads still, 20 m past the point: " + text(p));
        check(dispatcher.authority_ahead(a.id()) && *dispatcher.authority_ahead(a.id()) < 0.01, "nothing is reserved ahead of it past the point");
        stand(dispatcher, a, 1.5);
        check(p->on_route && p->leg == 1 && !p->front_leads && near(p->head, 40.0, 1.0), "standing over the reverse point it goes on to the way back: " + text(p));
    }
    {
        // A path's end under the train: arrived, not a train turned round.
        auto net = station();
        simulation::Train a(stock.cars());
        check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
        simulation::Dispatcher dispatcher(*net);
        const PathPlan plan{.name = "E", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 1, 280.0)}};
        dispatcher.assign(a.id(), plan, simulation::build_route(*net, plan));
        stand(dispatcher, a, 1.5);
        const auto* p = dispatcher.progress(a.id());
        check(p->on_route && p->front_leads && p->finished, "the path's end under the train: it has arrived: " + text(p));
    }
    for (const bool player : {true, false}) {
        // The reverse point 600 m ahead on the track the whole train is on:
        // taken by a player's service (activity.pdf, "Пути сервисов"),
        // traffic runs up to it.
        auto net = station();
        simulation::Train a(stock.cars());
        check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
        simulation::Dispatcher dispatcher(*net);
        const auto plan = back(200.0, 900.0);
        dispatcher.assign(a.id(), plan, simulation::build_route(*net, plan));
        dispatcher.set_player_service(a.id(), player);
        stand(dispatcher, a, 1.5);
        const auto* p = dispatcher.progress(a.id());
        if (player)
            check(p->on_route && p->leg == 1 && !p->front_leads && near(p->head, 660.0, 1.0), "a player's train takes the reverse point of its track: " + text(p));
        else
            check(p->on_route && p->leg == 0 && p->front_leads && near(p->head, 100.0, 1.0), "a traffic train runs up to the reverse point: " + text(p));
    }
    {
        // The whole train beyond the reverse point, 100 m from it.
        auto net = station();
        simulation::Train a(stock.cars());
        check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
        simulation::Dispatcher dispatcher(*net);
        const auto plan = back(100.0, 140.0);
        dispatcher.assign(a.id(), plan, simulation::build_route(*net, plan));
        dispatcher.set_player_service(a.id(), true);
        stand(dispatcher, a, 1.5);
        const auto* p = dispatcher.progress(a.id());
        check(p->on_route && p->leg == 1 && !p->front_leads && near(p->head, -100.0, 1.0), "wholly beyond the reverse point: on its way back: " + text(p));
    }
    {
        // Through the reverse point's track without a stop there, standing
        // beyond the next junction: the point is taken, the way back begins
        // once the train is on that track again.
        auto net = station();
        simulation::Train a(stock.cars());
        check(a.place(*net, 1, 300.0, true, &error), "train placed: " + error);
        simulation::Dispatcher dispatcher(*net);
        const auto plan = back(200.0, 900.0);
        dispatcher.assign(a.id(), plan, simulation::build_route(*net, plan));
        dispatcher.set_player_service(a.id(), true);
        stand(dispatcher, a, 0.1);
        const auto* p = dispatcher.progress(a.id());
        check(p->leg == 0, "not taken before the train stands: " + text(p));
        check(a.place(*net, 2, 300.0, true, &error), "train placed beyond the junction: " + error);
        stand(dispatcher, a, 1.5);
        check(!p->on_route && p->leg == 1, "standing beyond the junction: the reverse point passed is taken: " + text(p));
        check(a.place(*net, 1, 990.0, true, &error), "train placed back: " + error);
        stand(dispatcher, a, 0.1);
        check(p->on_route && p->leg == 1 && !p->front_leads && near(p->head, -30.0, 1.0), "back on the track: on its way back: " + text(p));
    }
}

// Traffic after RTS (docs/traffic.md): one body on its path, RTS's
// controller choosing the acceleration.
void test_traffic() {
    using simulation::TrafficDriver;
    using simulation::TrafficSettings;
    const auto& table = simulation::rts_traffic_limits();
    check(simulation::traffic_curve_speed(table, 7000.0) < 0.0f && simulation::traffic_curve_speed(table, 5500.0) == 75.0f
              && simulation::traffic_curve_speed(table, 250.0) == 11.0f && simulation::traffic_curve_speed(table, 150.0) == 7.0f,
          "RTS's curve table: the tightest radius it is under wins");
    check(!TrafficSettings{}.problem().empty() && TrafficSettings{.max_speed = 10.0f, .acceleration = 0.3f}.problem().empty(),
          "traffic needs a positive top speed and acceleration (RTS message 0x88)");

    // One train east through the loop to its end: up at its acceleration, at
    // its top speed, down to the 40 km/h post, standing at its end point.
    {
        auto net = station();
        Stock stock;
        simulation::Train a(stock.cars());
        std::string error;
        check(a.place(*net, 1, 300.0, true, &error), "traffic train placed: " + error);
        a.set_kinematic(true);
        simulation::Dispatcher dispatcher(*net);
        PathPlan east{.name = "A", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
        auto route = simulation::build_route(*net, east);
        check(route.ok(), "the traffic route builds");
        const double end = route.legs.front().length();
        dispatcher.assign(a.id(), east, route);
        const simulation::SpeedLimits limits(*net, 0.0f);
        TrafficDriver driver(TrafficSettings{.max_speed = 20.0f, .acceleration = 0.5f, .deceleration = 0.5f});
        const std::vector<const simulation::Train*> trains{&a};
        dispatcher.update(trains);
        float wait = -1.0f;
        double top = 0.0, after_post = 0.0, first_second = 0.0;
        const double post = 1000.0 + 400.0 + 200.0 - 200.0; // the 40 km/h post on node 4, as a leg distance from the start
        for (int i = 0; i < static_cast<int>(600.0 / simulation::train_step); ++i) {
            const auto orders = simulation::traffic_orders(a, dispatcher, nullptr, limits, simulation::TrainCategory::freight,
                                                           driver.settings(), wait);
            driver.step(simulation::train_step, a, orders);
            a.step();
            dispatcher.update(trains);
            const auto* p = dispatcher.progress(a.id());
            top = (std::max)(top, a.speed());
            if (i == static_cast<int>(1.0 / simulation::train_step)) first_second = a.speed();
            if (p && p->head > post + 5.0 && p->head < end - 50.0) after_post = (std::max)(after_post, a.speed());
            if (p && p->finished) break;
        }
        const auto* p = dispatcher.progress(a.id());
        std::cerr << "  traffic run: top " << top << " m/s, after the post " << after_post << ", head " << (p ? p->head : -1.0) << " of "
                  << end << ", first second " << first_second << '\n';
        check(std::abs(first_second - 0.5) < 0.06, "it starts at its acceleration (0.5 m/s^2)");
        // The 40 km/h post 1.4 km on: RTS starts braking for it at four
        // braking distances, so it does not get to 20 m/s here.
        check(top > 15.0 && top <= 20.0 + 1e-3, "it runs up towards its top speed, no faster");
        check(after_post > 3.0 && after_post <= 40.0 / 3.6 + 0.05, "past the 40 km/h post it keeps to it");
        check(p && p->finished && a.speed() == 0.0 && p->head <= end + 0.01 && p->head > end - 2.0,
              "it stands at its end point (within 1 m short of it)");
        for (const auto& car : a.cars()) check(car.velocity == 0.0f, "its cars stand as one");

        // Pushed up a hump it changes its speed gently; told to stand there, as hard as it can.
        const auto after_a_second = [&](const simulation::TrafficOrders& orders) {
            for (int i = 0; i < static_cast<int>(1.0 / simulation::train_step); ++i) {
                driver.step(simulation::train_step, a, orders);
                a.step();
            }
            return a.speed();
        };
        const double up = after_a_second({.limit = 2.0f, .gently = true});
        check(std::abs(up - 0.2) < 0.03, "up a hump it speeds up at 0.2 m/s^2: " + std::to_string(up));
        const double more = after_a_second({.limit = 2.0f});
        check(std::abs(more - up - 0.5) < 0.06, "elsewhere at its own: " + std::to_string(more));
        const double down = after_a_second({.limit = 0.0f, .gently = true});
        check(std::abs(more - down - 0.3) < 0.04, "and slows down at 0.3: " + std::to_string(down));

        // The same run as the simulation's step (train_run.hpp, the viewer's
        // and the server's): step_traffic then step_physics, the same speeds
        // and end (docs/car-architecture.md step 5).
        auto net_b = station();
        simulation::TrainRun run;
        run.train = std::make_unique<simulation::Train>(stock.cars());
        run.role = simulation::TrainRole::ai;
        run.freight = true;
        check(run.train->place(*net_b, 1, 300.0, true, &error), "the run's train placed: " + error);
        run.train->set_kinematic(true);
        simulation::Dispatcher dispatcher_b(*net_b);
        dispatcher_b.assign(run.train->id(), east, simulation::build_route(*net_b, east));
        const simulation::SpeedLimits limits_b(*net_b, 0.0f);
        run.traffic = std::make_unique<TrafficDriver>(TrafficSettings{.max_speed = 20.0f, .acceleration = 0.5f, .deceleration = 0.5f});
        const std::vector<const simulation::Train*> trains_b{run.train.get()};
        dispatcher_b.update(trains_b);
        std::vector<simulation::TrainRun*> runs{&run};
        double top_b = 0.0;
        for (int i = 0; i < static_cast<int>(600.0 / simulation::train_step); ++i) {
            simulation::step_sleep(runs);
            check(simulation::step_traffic(runs, {.dispatcher = dispatcher_b, .signals = nullptr, .limits = limits_b}).empty(), "no coupling");
            (void)simulation::step_physics(runs);
            dispatcher_b.update(trains_b);
            top_b = (std::max)(top_b, run.train->speed());
            if (const auto* q = dispatcher_b.progress(run.train->id()); q && q->finished) break;
        }
        const auto* q = dispatcher_b.progress(run.train->id());
        check(q && p && q->finished && std::abs(q->head - p->head) < 0.01 && std::abs(top_b - top) < 1e-6,
              "the run's step: the same top speed and end as the controller stepped by hand");
    }

    // A block point holds it short of the point; released, it goes on.
    {
        auto net = station();
        Stock stock;
        simulation::Train a(stock.cars());
        std::string error;
        check(a.place(*net, 1, 300.0, true, &error), "blocked train placed: " + error);
        a.set_kinematic(true);
        simulation::Dispatcher dispatcher(*net);
        PathPlan east{.name = "A", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
        dispatcher.assign(a.id(), east, simulation::build_route(*net, east));
        dispatcher.set_blocks(a.id(), {{.key = 7, .leg = 0, .distance = 600.0}});
        const simulation::SpeedLimits limits(*net, 0.0f);
        TrafficDriver driver(TrafficSettings{.max_speed = 20.0f, .acceleration = 0.5f, .deceleration = 0.5f});
        const std::vector<const simulation::Train*> trains{&a};
        dispatcher.update(trains);
        const auto* p = dispatcher.progress(a.id());
        check(p && p->blocked_point == 7u && std::abs(p->authority - 600.0) < 1e-6, "the way ends at the block point");
        check(dispatcher.reserved_to_block(a.id(), 7) && !dispatcher.reached_block(a.id(), 7), "its way is reserved up to it, it is not there yet");
        check(net->junction(20)->reservations.empty(), "no junction past the block point is reserved");
        float wait = -1.0f;
        const auto run = [&](const double seconds) {
            for (int i = 0; i < static_cast<int>(seconds / simulation::train_step); ++i) {
                driver.step(simulation::train_step, a,
                            simulation::traffic_orders(a, dispatcher, nullptr, limits, simulation::TrainCategory::freight, driver.settings(), wait));
                a.step();
                dispatcher.update(trains);
                if (p->finished) break;
            }
        };
        run(180.0);
        std::cerr << "  held at " << p->head << " (the point at 600)\n";
        check(a.speed() == 0.0 && p->head < 600.0 - simulation::traffic_stop_margin + 0.5 && p->head > 600.0 - simulation::traffic_stop_margin - 5.0,
              "it stands 10 m short of the block point");
        check(dispatcher.reached_block(a.id(), 7), "there it has reached it");
        dispatcher.enable_block(7, false);
        run(300.0);
        check(p->finished, "released, it runs to its end");

        // A point of other trains on its way, which it releases when it
        // comes to it (ReleaseOnReach, ReleaseOnApproach): it does not hold
        // the train, and it is reached while the train is over it.
        {
            auto net3 = station();
            simulation::Dispatcher watching(*net3);
            simulation::Train w(stock.cars());
            check(w.place(*net3, 1, 300.0, true, &error), "watching train placed: " + error);
            watching.assign(w.id(), east, simulation::build_route(*net3, east));
            watching.set_blocks(w.id(), {{.key = 11, .leg = 0, .distance = 600.0, .holds = false}});
            const std::vector<const simulation::Train*> only_w{&w};
            watching.update(only_w);
            const auto* way = watching.progress(w.id());
            check(way && way->authority > 600.0 && !way->blocked_point && watching.block_enabled(11), "another train's point does not hold it");
            check(!watching.reached_block(w.id(), 11) && watching.reserved_to_block(w.id(), 11), "300 m away: reserved up to it, not reached");
            check(w.place(*net3, 1, 810.0, true, &error), "watching train at the point: " + error);
            watching.update(only_w);
            check(watching.reached_block(w.id(), 11), "over it: reached");
            check(w.place(*net3, 1, 950.0, true, &error), "watching train past the point: " + error);
            watching.update(only_w);
            check(!watching.reached_block(w.id(), 11), "past it: no longer");
        }

        // Enabled again while the way runs past it: a train within its
        // distance of no return goes on, one farther is held.
        simulation::Dispatcher d2(*net);
        simulation::Train b(stock.cars());
        check(b.place(*net, 1, 300.0, true, &error), "train B placed: " + error);
        const std::vector<const simulation::Train*> only_b{&b};
        d2.assign(b.id(), east, simulation::build_route(*net, east));
        d2.set_blocks(b.id(), {{.key = 9, .leg = 0, .distance = 600.0}});
        d2.enable_block(9, false);
        d2.update(only_b);
        check(d2.progress(b.id())->authority > 1000.0, "its way runs past the released point");
        d2.enable_block(9, true, 1000.0);
        d2.update(only_b);
        check(d2.progress(b.id())->authority > 1000.0, "enabled within its distance of no return: it goes on");
        d2.enable_block(9, false);
        d2.update(only_b);
        simulation::Dispatcher d3(*net);
        simulation::Train c(stock.cars());
        b.vacate();
        check(c.place(*net, 1, 300.0, true, &error), "train C placed: " + error);
        const std::vector<const simulation::Train*> only_c{&c};
        d3.assign(c.id(), east, simulation::build_route(*net, east));
        d3.set_blocks(c.id(), {{.key = 9, .leg = 0, .distance = 600.0}});
        d3.enable_block(9, false);
        d3.update(only_c);
        d3.enable_block(9, true, 100.0);
        d3.update(only_c);
        check(std::abs(d3.progress(c.id())->authority - 600.0) < 1e-6, "enabled farther than its distance of no return: held");
    }

    // Two traffic trains cross in the loop and arrive.
    {
        auto net = station();
        Stock stock;
        simulation::Train a(stock.cars());
        simulation::Train b(stock.cars());
        std::string error;
        check(a.place(*net, 1, 300.0, true, &error) && b.place(*net, 4, 300.0, false, &error), "crossing trains placed: " + error);
        a.set_kinematic(true);
        b.set_kinematic(true);
        simulation::Dispatcher dispatcher(*net);
        PathPlan east{.name = "A", .start = {1, 200.0, true}, .points = {point(PlanPointKind::end, 4, 500.0, {{20, 1}})}};
        PathPlan west{.name = "B", .start = {4, 400.0, false}, .points = {point(PlanPointKind::end, 1, 500.0, {{21, 0}})}};
        dispatcher.assign(a.id(), east, simulation::build_route(*net, east));
        dispatcher.assign(b.id(), west, simulation::build_route(*net, west));
        const simulation::SpeedLimits limits(*net, 0.0f);
        TrafficDriver da(TrafficSettings{.max_speed = 20.0f, .acceleration = 0.5f, .deceleration = 0.6f});
        TrafficDriver db(TrafficSettings{.max_speed = 15.0f, .acceleration = 0.4f, .deceleration = 0.5f});
        const std::vector<const simulation::Train*> trains{&a, &b};
        std::vector<simulation::Train*> moving{&a, &b};
        dispatcher.update(trains);
        float wa = -1.0f, wb = -1.0f;
        std::size_t contacts = 0;
        const auto* pa = dispatcher.progress(a.id());
        const auto* pb = dispatcher.progress(b.id());
        for (int i = 0; i < static_cast<int>(900.0 / simulation::train_step); ++i) {
            da.step(simulation::train_step, a,
                    simulation::traffic_orders(a, dispatcher, nullptr, limits, simulation::TrainCategory::freight, da.settings(), wa, moving));
            db.step(simulation::train_step, b,
                    simulation::traffic_orders(b, dispatcher, nullptr, limits, simulation::TrainCategory::freight, db.settings(), wb, moving));
            contacts += simulation::resolve_contacts(moving).size();
            a.step();
            b.step();
            dispatcher.update(trains);
            if (pa->finished && pb->finished) break;
        }
        std::cerr << "  traffic crossing: A " << pa->head << " finished " << pa->finished << ", B " << pb->head << " finished " << pb->finished << '\n';
        check(contacts == 0, "the traffic trains never touch");
        check(pa->finished && pb->finished, "both traffic trains reach their ends");
    }
}

// A STATIC consist (RTS train type 0) is not simulated: given a push it
// stays where it is; a train running into it moves it (the owner then wakes
// it: RTS turns it LOOSE).
void test_static() {
    auto net = station();
    Stock stock;
    simulation::Train standing(stock.cars());
    simulation::Train moving(stock.cars());
    std::string error;
    check(standing.place(*net, 4, 600.0, true, &error), "standing placed");
    check(moving.place(*net, 4, 520.0, true, &error), "moving placed behind it");
    standing.set_asleep(true);
    const auto before = standing.front_end()->offset();
    standing.add_velocity(5.0f);
    standing.set_asleep(true);
    for (int i = 0; i < 100; ++i) standing.step();
    check(std::abs(standing.front_end()->offset() - before) < 1e-6, "a STATIC train does not move by itself");
    moving.add_velocity(3.0f);
    std::vector<simulation::Train*> both{&moving, &standing};
    std::optional<simulation::ContactOutcome> outcome;
    for (int i = 0; i < 1200 && !outcome; ++i) {
        for (const auto& result : simulation::resolve_contacts(both)) outcome = result.outcome;
        moving.step();
        standing.step();
    }
    // Couplers meeting gently couple (the moving train takes the cars);
    // otherwise the push moves the static one.
    check(outcome && (*outcome == simulation::ContactOutcome::coupled ? standing.cars().empty() : std::abs(standing.speed()) > 0.01),
          "a train running into it couples it or moves it (to wake it by)");
}

// Track control's preview lays the cars back from the front of car 0 by the
// train's own car offsets (TrainView::consist_layout); a train put there
// must stand exactly on the preview.
void test_layout_preview() {
    auto net = station();
    Stock stock;
    auto short_car = stock.wagon;
    short_car.length = 12.0f;
    std::vector<simulation::CarSetup> setups{{.definition = &stock.engine}, {.definition = &short_car}, {.definition = &stock.wagon}};
    simulation::Train train(setups);
    std::string error;
    check(train.place(*net, 4, 500.0, true, &error), "train placed for the preview check: " + error);
    const auto& cars = train.cars();
    const double head = cars.front().offset + cars.front().definition->length * 0.5;
    const auto placed = train.placements();
    const auto ends = train.car_ends();
    check(ends.size() == cars.size(), "each car's ends");
    const auto apart = [](const simulation::TrackPoint& a, const simulation::TrackPoint& b) {
        return std::hypot((a.tile_x - b.tile_x) * 2048.0 + a.x - b.x, (a.tile_z - b.tile_z) * 2048.0 + a.z - b.z);
    };
    double last_rear = 0.0;
    for (std::size_t i = 0; i < cars.size(); ++i) {
        const double length = cars[i].definition->length;
        const double front = head - (cars[i].offset + length * 0.5);
        simulation::TrackTraveller centre(*net, 4, 500.0, true);
        check(centre.move(-(front + length * 0.5)).ok(), "preview car centre on the track");
        const auto at = centre.pose();
        const auto& car = placed[i];
        const double x = (car.front.tile_x * 2048.0 + car.front.x + car.rear.tile_x * 2048.0 + car.rear.x) * 0.5;
        const double z = (car.front.tile_z * 2048.0 + car.front.z + car.rear.tile_z * 2048.0 + car.rear.z) * 0.5;
        check(std::hypot(at.tile_x * 2048.0 + at.x - x, at.tile_z * 2048.0 + at.z - z) < 0.05,
              "preview car " + std::to_string(i) + " is where the train puts it");
        // Coupler to coupler: the front end `front` m back from the head.
        simulation::TrackTraveller nose(*net, 4, 500.0, true), tail(*net, 4, 500.0, true);
        check(nose.move(-front).ok() && tail.move(-(front + length)).ok(), "car ends on the track");
        check(i < ends.size() && apart(ends[i].front, nose.pose()) < 0.05 && apart(ends[i].rear, tail.pose()) < 0.05,
              "car " + std::to_string(i) + "'s ends are its couplers (car_ends), its bogies within them");
        check(i < ends.size() && apart(ends[i].front, ends[i].rear) > apart(car.front, car.rear) + 1.0, "car " + std::to_string(i) + " longer than its bogies");
        last_rear = front + length;
    }
    check(std::abs(last_rear - train.length()) < 1e-6, "the preview is as long as the train");
}

void test_speed_limits() {
    auto net = station();
    simulation::SpeedLimits limits(*net, 25.0f);
    check(limits.posts().size() == 1, "the limit post is on node 4");
    check(near(limits.limit_at(4, 300.0, true, simulation::TrainCategory::passenger), 40.0 / 3.6, 1e-3), "eastbound beyond the post: 40 km/h");
    check(near(limits.limit_at(4, 100.0, true, simulation::TrainCategory::passenger), 25.0, 1e-3), "before the post: the route's limit");
    check(near(limits.limit_at(4, 300.0, false, simulation::TrainCategory::passenger), 25.0, 1e-3), "the post is not for westbound trains");
    check(near(limits.limit_at(1, 500.0, true, simulation::TrainCategory::passenger), 25.0, 1e-3), "elsewhere: the route's limit");
    const auto post = formats::speed_post(net->database().items[0]);
    check(post && post->limit && !post->resume && near(post->speed, 40.0 / 3.6, 1e-4), "speed post data as RTS reads it");

    // Without the routes' +3 km/h (testers 2026-11-18): 5n + 3 less 3, the rest as it is.
    const auto order = [](const double kmh) { return simulation::without_tolerance(static_cast<float>(kmh / 3.6)) * 3.6; };
    check(near(order(103.0), 100.0, 1e-3) && near(order(83.0), 80.0, 1e-3) && near(order(28.0), 25.0, 1e-3) && near(order(8.0), 5.0, 1e-3),
          "without the tolerance: 103, 83, 28, 8 are 100, 80, 25, 5");
    check(near(order(100.0), 100.0, 1e-3) && near(order(120.0), 120.0, 1e-3) && near(order(125.0), 125.0, 1e-3) && near(order(3.0), 3.0, 1e-3)
              && near(order(101.5), 101.5, 1e-3),
          "without the tolerance: round limits stay");
    check(near(limits.limit_at(4, 300.0, true, simulation::TrainCategory::passenger), 40.0 / 3.6, 1e-3), "a 40 post stays 40 either way");
    limits.set_without_tolerance(true);
    check(near(limits.limit_at(4, 300.0, true, simulation::TrainCategory::passenger), 40.0 / 3.6, 1e-3)
              && near(limits.limit_at(4, 100.0, true, simulation::TrainCategory::passenger), 25.0, 1e-3),
          "without the tolerance: a round post and the route's limit as they are");
    limits.set_without_tolerance(false);

    // Which posts a train obeys by its category (rts1.exe 0x47F7B4).
    using C = simulation::TrainCategory;
    const auto obeys = [](const std::uint32_t flags, const C category) {
        simulation::SpeedPostOnTrack p;
        p.post.flags = flags;
        return simulation::SpeedLimits::applies(p, true, category);
    };
    check(obeys(0x20, C::other) && obeys(0x40, C::other) && obeys(0x60, C::other), "\"Прочий\" obeys every post");
    check(obeys(0x20, C::passenger) && !obeys(0x40, C::passenger) && obeys(0x80, C::passenger) && obeys(0, C::passenger),
          "a passenger train: passenger posts and those for all");
    check(!obeys(0x20, C::freight) && obeys(0x40, C::freight) && obeys(0x80, C::freight), "a freight train: freight posts and those for all");
    check(!obeys(0x60, C::passenger) && !obeys(0x60, C::freight), "a post marked both passenger and freight: only \"Прочий\" (as RTS)");

    // The limit at the front (testers 2026-12-20, a 2ЭС6 of 1000 m): past
    // the 40's end with the rear still in it, the train's limit (`current`)
    // waits for the rear; the КЛУБ's (`at_head`) is the route's at once, the
    // КЛУБ holding it for the entered length itself.
    auto line = station(true);
    const simulation::SpeedLimits posts(*line, 25.0f);
    check(posts.posts().size() == 2, "the 40 and its end on node 4");
    Stock stock;
    const auto at = [&](const double front) {
        simulation::Train t(stock.cars());
        std::string error;
        check(t.place(*line, 4, front, true, &error), "a train placed on node 4: " + error);
        return posts.evaluate(t, C::passenger);
    };
    const auto kmh = [](const float v) { return v * 3.6f; };
    simulation::Train probe(stock.cars());
    const double half = probe.length() / 2.0;
    check(probe.length() > 10.0 && probe.length() < 380.0, "the test train is shorter than the 40");
    const auto inside = at(400.0);
    const auto leaving = at(600.0 + half);
    const auto out = at(600.0 + probe.length() + 50.0);
    check(near(kmh(inside.current), 40.0, 1e-2) && near(kmh(inside.at_head), 40.0, 1e-2), "inside the 40: 40 for the train and the КЛУБ");
    check(near(kmh(leaving.current), 40.0, 1e-2) && near(leaving.at_head, 25.0, 1e-3),
          "the front past the 40's end, the rear in it: 40 for the train, the route's at the front (" + std::to_string(kmh(leaving.current)) + " / "
              + std::to_string(kmh(leaving.at_head)) + ")");
    check(near(out.current, 25.0, 1e-3) && near(out.at_head, 25.0, 1e-3), "the whole train past it: the route's for both");

    // The one to be braked to first (SpeedLimit::strictest): not the next
    // post when a lower one stands just past it, not a low one far away.
    const auto two = [&](const int first, const int first_at, const int second, const int second_at) {
        const auto item = [](const int id, const int speed, const int offset) {
            return "SpeedPostItem ( TrItemId ( " + std::to_string(id) + " ) TrItemSData ( " + std::to_string(offset)
                + " 00000006 ) SpeedpostTrItemData ( 642 " + std::to_string(speed) + " 1.5708 ) )\n";
        };
        auto sections = formats::parse_track_sections(sections_text);
        auto db = formats::parse_track_database(
            "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
            + vector_node(1, 20, 0, 0, pin(2, 1) + pin(3, 1), "TrItemRefs ( 2 TrItemRef ( 0 ) TrItemRef ( 1 ) ) ") + end_node(2, pin(1, 1))
            + end_node(3, pin(1, 0)) + ") TrItemTable ( 2\n" + item(0, first, first_at) + item(1, second, second_at) + ") )\n");
        check(sections.ok() && db.ok(), "a line of two posts parses: " + db.error);
        TrackNetwork straight_line(std::move(db), std::move(sections));
        const simulation::SpeedLimits limits(straight_line, 40.0f);
        simulation::Train t(stock.cars());
        std::string error;
        check(t.place(straight_line, 1, 500.0, true, &error), "a train placed before the posts: " + error);
        return limits.evaluate(t, C::passenger);
    };
    const auto close = two(80, 800, 40, 850);
    check(near(kmh(close.ahead), 80.0, 1e-2) && near(kmh(close.strictest), 40.0, 1e-2) && near(close.strictest_distance, 350.0, 1.0),
          "80 and 40 fifty metres on: the next is the 80, the 40 is braked to first");
    const auto distant = two(60, 700, 40, 1900);
    check(near(kmh(distant.ahead), 60.0, 1e-2) && near(kmh(distant.strictest), 60.0, 1e-2) && near(distant.strictest_distance, 200.0, 1.0),
          "60 near and 40 at 1400 m: the 60 first");
    const auto none = two(160, 700, 170, 900);
    check(near(kmh(none.ahead), 160.0, 1e-2) && none.strictest < 0.0f, "none lower than the limit in force");
}

} // namespace

int main() {
    auto net = station();
    test_routes(*net);
    test_older_paths(*net);
    test_marked_points();
    test_reservations();
    test_start_ahead();
    test_places_past_a_switch();
    test_reverse_points();
    test_traffic();
    test_speed_limits();
    test_static();
    test_layout_preview();
    test_diamonds();
    if (failures == 0) std::cout << "path tests passed\n";
    return failures == 0 ? 0 : 1;
}
