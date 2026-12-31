// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Route electrification (docs/electrification.md): the .electrotype /
// .electrodb parsers, the line under a car as RTS finds it (0x5B53A8), the
// train's supply (0x503CE4), WorksOnLineVoltages and the keyboard driver
// without a line it works on. With an RTS installation as the argument, also
// the installed routes (Pavlovsk: a docking station; Kuban: AC; Chernyshevsk: DC).
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/electrification.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/simulation/electrification.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/simulation/train_route.hpp>

namespace {

using namespace openrts;
using simulation::Electrification;
using simulation::LineState;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

bool near(const double a, const double b, const double tolerance) { return std::abs(a - b) <= tolerance; }

// Substation 1: 3300 V DC, 20 V/km; substation 2: 27500 V 50 Hz, no drop.
const char* types_text = R"(SIMRTS@@@@@@@@@@JINX0D0e______
ElectricSupplyTypes (
    ElectricSupplyType ( ID ( 1 ) Name ( "DC" ) Colour ( ffffaa00 ) Voltage ( 3300 ) Frequency ( 0 ) VoltageDrop ( 20 ) )
    ElectricSupplyType ( ID ( 2 ) Name ( "AC" ) Colour ( ff1e90ff ) Voltage ( 27500 ) Frequency ( 50 ) VoltageDrop ( 0 ) )
)
CatenaryTypes ( CatenaryType ( ID ( 1 ) Name ( "wire" ) Colour ( ff4169e1 ) Position ( 0 5.7 ) Type ( 1 ) NumWires ( 2 ) BurnQ ( 1 ) ) )
ElectricSubstations (
    ElectricSubstation ( ID ( 1 ) Name ( "DC sub" ) ElectroType ( 1 ) Position ( 0 0 0 0 0 ) PhaseNum ( 1 ) Power ( 40 ) Voltage ( 3300 ) PowerDecline ( 0.9 0.2 ) )
    ElectricSubstation ( ID ( 2 ) Name ( "AC sub" ) ElectroType ( 2 ) Position ( 0 0 0 0 3000 ) PhaseNum ( 3 ) Power ( 40 ) Voltage ( 27500 ) PowerDecline ( 0.9 0.2 ) )
)
)";

// Node 1 (2000 m along +z): section 1 (DC, feeder at the start) to 800 m,
// dead to 1000 m, then the docking section 2 (AC chosen, DC also there).
// Node 1 of a second database: a wire only from 64 m "to -1", which RTS
// does not take as a wire.
const char* database_text = R"(SIMRTS@@@@@@@@@@JINX0D1e______
ElectroSections ( 2
    ElectroSection ( ID ( 1 ) Name ( "line" ) BasicCatenaryType ( 1 )
        PowerSources ( 1 PowerSource ( Substation ( 1 ) Phase ( 1 ) Active ( 3 ) FeederPos ( 0 0 0 0 0 ) FeederQ ( 100 ) ) ) )
    ElectroSection ( ID ( 2 ) Name ( "station" ) CurrentSource ( 0 ) BasicCatenaryType ( 1 )
        PowerSources ( 2
            PowerSource ( Substation ( 2 ) Phase ( 1 ) UseSubstationPos ( 1 ) FeederQ ( 100 ) )
            PowerSource ( Substation ( 1 ) Phase ( 1 ) UseSubstationPos ( 1 ) FeederQ ( 100 ) ) ) )
)
SectionElectrification ( 1
    Section ( 1
        Electricity ( 3 1 0 00000000 0 800 00000001 2 1000 00000001 )
        Catenary ( 1 1 0 -1 -1 00000000 )
    )
)
)";

const char* engine_common = R"(
    Size ( 3m 4m 20m )
    WheelRadius ( 0.6m )
    NumWheels ( 4 )
    Coupling ( Type ( Automatic ) Spring ( Stiffness ( 1e6 1e6 ) Damping ( 1e6 1e6 ) Break ( 1e7 1e7 ) r0 ( 0.1m 0.1m ) ) )
    Friction ( 1000 1 0 0 1 )
    Adheasion ( 0.2 0.3 2 0 )
    BrakeEquipmentType ( "Triple_valve, Auxilary_reservoir" )
    BrakeSystemType ( "Air_single_pipe" )
    MaxBrakeForce ( 100kN )
)";

std::string engine_text(const std::string& voltages) {
    return std::string("Wagon ( loco\n Type ( Engine )\n Mass ( 100t )\n") + engine_common + R"()
Engine ( loco
    Type ( Electric )
    MaxPower ( 3000kW )
    MaxForce ( 300kN )
    MaxVelocity ( 100km/h )
    AirBrakesMainResVolume ( 30 )
    EngineControllers ( Throttle ( 0 1 0.1 0 NumNotches ( 10 ) ) )
)
EngExtended ( )" + voltages + R"( MaxLineCurrent ( 700 ) )
)";
}

formats::RouteElectrification route(const bool database, const bool types, const bool electrified) {
    formats::RouteElectrification r;
    r.electrified = electrified;
    if (types) {
        r.types = formats::parse_electric_types(types_text);
        r.has_types = r.types.ok();
    }
    if (database) {
        r.database = formats::parse_electro_database(database_text);
        r.has_database = r.database.ok();
    }
    return r;
}

simulation::TrackPoint point_at(const simulation::TrackNetwork& network, const double offset) {
    return network.point(1, offset).value_or(simulation::TrackPoint{});
}

void test_parse() {
    const auto types = formats::parse_electric_types(types_text);
    check(types.ok() && types.supply_types.size() == 2 && types.substations.size() == 2 && types.catenary_types.size() == 1,
          "electrotype: two supplies, two substations, a catenary type");
    check(types.supply_types.size() == 2 && types.supply_types[1].frequency == 50.0f && types.supply_types[0].voltage_drop == 20.0f,
          "supply frequency and drop");
    check(types.supply_types.size() == 2 && types.supply_types[0].colour == 0xffffaa00u, "colour as AARRGGBB");
    const auto db = formats::parse_electro_database(database_text);
    check(db.ok() && db.sections.size() == 2 && db.nodes.size() == 1, "electrodb: two sections, one node");
    if (db.sections.size() == 2) {
        const auto& station = db.sections[1];
        check(station.current_source == 0 && station.sources.size() == 2, "CurrentSource");
        check(station.sources.size() == 2 && station.sources[0].active == 3u && station.sources[1].active == 2u,
              "CurrentSource switches the chosen source in and enables all (0x491DC8)");
        check(db.sections[0].sources[0].feeder.has_value() && db.sections[0].sources[0].feeder_q == 100.0f, "feeder");
    }
    if (db.nodes.size() == 1) {
        const auto& n = db.nodes[0];
        check(n.node == 1 && n.electricity.size() == 3 && n.catenary.size() == 1, "node pieces");
        check(n.electricity.size() == 3 && n.electricity[1].section == 0 && n.electricity[1].start == 800.0f &&
                  n.electricity[1].flags == 1u, "a dead piece");
        check(n.catenary.size() == 1 && n.catenary[0].length == -1.0f, "catenary to the node end");
    }
    // Written (the map editor's contact lines): read again, the same.
    auto written_types = types;
    written_types.supply_types[0].voltage = 3300.7f;
    const auto types_bytes = formats::write_electric_types(written_types), base_bytes = formats::write_electro_database(db);
    const auto types_again = formats::parse_electric_types(types_bytes);
    const auto base_again = formats::parse_electro_database(base_bytes);
    check(types_bytes.starts_with("\xFF\xFE") && base_bytes.starts_with("\xFF\xFE"), "written in UTF-16, as RTS has them");
    check(types_again.ok() && types_again.supply_types.size() == 2 && types_again.supply_types[0].voltage == 3300.7f && types_again.supply_types[1].name == "AC"
              && types_again.supply_types[0].colour == 0xffffaa00u && types_again.catenary_types.size() == 1 && types_again.substations.size() == 2
              && types_again.substations[0].power == types.substations[0].power && formats::write_electric_types(types_again) == types_bytes,
          "electrotype written and read: " + types_again.error);
    check(base_again.ok() && base_again.sections.size() == 2 && base_again.sections[1].current_source == 0 && base_again.sections[0].sources[0].feeder.has_value()
              && base_again.nodes.size() == 1 && base_again.nodes[0].electricity.size() == 3 && base_again.nodes[0].electricity[1].start == 800.0f
              && base_again.nodes[0].electricity[1].flags == 1u && base_again.nodes[0].catenary[0].length == -1.0f
              && formats::write_electro_database(base_again) == base_bytes,
          "electrodb written and read: " + base_again.error);
    const auto engine = formats::parse_wagon(engine_text(
        "WorksOnLineVoltages ( 2 LineVoltage ( 19000 30000 50 50 ) LineVoltage ( 2400 4000 0 0 ) )"));
    check(engine.engine && engine.engine->line_voltages.size() == 2 && engine.engine->line_voltages[1].max_voltage == 4000.0f &&
              engine.engine->max_line_current == 700.0f, "WorksOnLineVoltages and MaxLineCurrent");
}

void test_line() {
    const auto network = simulation::straight_test_track(2000.0);
    check(network != nullptr, "test track");
    if (!network) return;
    const auto dc = formats::parse_wagon(engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) )"));
    const auto dual = formats::parse_wagon(engine_text(
        "WorksOnLineVoltages ( 2 LineVoltage ( 19000 30000 50 50 ) LineVoltage ( 2400 4000 0 0 ) )"));
    const auto bare = formats::parse_wagon(engine_text(""));

    Electrification line(route(true, true, true), *network);
    check(line.mode() == Electrification::Mode::sections, "sections mode with an .electrodb");
    const auto a = line.at(1, 100.0, point_at(*network, 100.0), &*dc.engine);
    check(a.state == LineState::live && a.supply.frequency == 0.0f && near(a.supply.voltage, 3300.0 - 20.0 * 0.1, 0.5),
          "section 1: DC less 20 V/km from the feeder");
    const auto d = line.at(1, 900.0, point_at(*network, 900.0), &*dc.engine);
    check(d.state == LineState::dead && d.supply.voltage == 0.0f, "a dead stretch");
    const auto s = line.at(1, 1500.0, point_at(*network, 1500.0), &*dc.engine);
    check(s.state == LineState::live && s.supply.voltage == 27500.0f && s.supply.frequency == 50.0f, "the docking section on AC");
    line.set_current_source(1, 1);
    const auto s2 = line.at(1, 1500.0, point_at(*network, 1500.0), &*dc.engine);
    check(s2.state == LineState::live && s2.supply.frequency == 0.0f && near(s2.supply.voltage, 3300.0 - 20.0 * 1.5, 0.5),
          "switched to the DC source, the drop from its substation");
    line.set_current_source(1, 0);
    line.automatic_sources = true;
    const auto s3 = line.at(1, 1500.0, point_at(*network, 1500.0), &*dc.engine);
    check(s3.supply.frequency == 0.0f && s3.source == 1, "automatic: a DC engine gets the DC source");
    const auto s4 = line.at(1, 1500.0, point_at(*network, 1500.0), &*dual.engine);
    check(s4.supply.frequency == 50.0f && s4.source == 0, "automatic: a dual-system engine its first range, AC");
    line.automatic_sources = false;
    line.own_voltage = true;
    const auto own = line.at(1, 1500.0, point_at(*network, 1500.0), &*dc.engine);
    check(own.supply.voltage == 3250.0f && own.supply.frequency == 0.0f, "own voltage: a DC engine on the AC section gets DC");
    line.own_voltage = false;

    const auto stretches = line.stretches(1);
    check(stretches.size() == 3 && stretches[1].state == LineState::dead && near(stretches[1].from, 800.0, 0.01) &&
              near(stretches[1].to, 1000.0, 0.01), "map stretches: live, dead, live");

    // The fallbacks of 0x503CE4.
    Electrification types_only(route(false, true, true), *network);
    const auto t = types_only.at(1, 100.0, point_at(*network, 100.0), &*dc.engine);
    check(types_only.mode() == Electrification::Mode::single_type && t.supply.voltage == 3300.0f,
          "only an .electrotype: its first supply type everywhere");
    Electrification by_engine(route(false, false, true), *network);
    check(by_engine.at(1, 0.0, {}, &*dc.engine).supply.voltage == 3250.0f, "only Electrified: the middle of the first range");
    check(by_engine.at(1, 0.0, {}, &*dual.engine).supply.frequency == 50.0f, "a dual-system engine: its first range (AC)");
    check(by_engine.at(1, 0.0, {}, &*bare.engine).supply.voltage == 3000.0f, "no WorksOnLineVoltages: 3 kV DC (openRTS)");
    Electrification none(route(false, false, false), *network);
    check(none.at(1, 0.0, {}, &*dc.engine).supply.voltage == 0.0f, "not electrified: nothing");

    check(Electrification::works_on(*dual.engine, {27500.0f, 50.0f}) && Electrification::works_on(*dual.engine, {3300.0f, 0.0f}),
          "a dual-system engine works on both");
    check(!Electrification::works_on(*dc.engine, {27500.0f, 50.0f}), "a DC engine does not work on AC");
    check(Electrification::works_on(*dc.engine, {3800.0f, 0.0f}), "a DC engine works on DC above its range (the DLL judges the level)");
    check(Electrification::works_on(*bare.engine, {27500.0f, 50.0f}) && !Electrification::works_on(*bare.engine, {0.0f, 0.0f}),
          "no ranges: any voltage, but some");

    // A train: the line goes to its engines, and the keyboard driver has no
    // traction on a line its engine does not work on.
    const auto run = [&](const formats::WagonDefinition& stock, const double front, const bool raised) {
        simulation::Train train({{.definition = &stock}});
        std::string error;
        check(train.place(*network, 1, front, true, &error), "placed: " + error);
        const auto driver = simulation::attach_keyboard_driver(train);
        driver->reverser = 1;
        driver->throttle = 5;
        const auto supply = line.apply(train, {raised});
        train.step();
        return std::pair{supply, train.cars().front().force};
    };
    const auto [on_ac, force_ac] = run(dc, 1500.0, true);
    check(on_ac.voltage == 27500.0f && force_ac == 0.0f, "a DC engine on the AC section: no traction");
    const auto [on_dc, force_dc] = run(dc, 300.0, true);
    check(on_dc.frequency == 0.0f && on_dc.voltage > 3000.0f && force_dc > 0.0f, "on DC it pulls");
    const auto [down, force_down] = run(dc, 300.0, false);
    check(down.voltage == 0.0f && force_down == 0.0f, "pantographs down: no voltage, no traction");
    const auto [dual_ac, force_dual] = run(dual, 1500.0, true);
    check(dual_ac.frequency == 50.0f && force_dual > 0.0f, "the dual-system engine pulls on AC");

    // A wire written as "from 64 m, length -1" on a node with it alone: RTS
    // (0x5B53A8) matches it neither as the whole node nor as a stretch.
    std::string odd = database_text;
    odd.replace(odd.find("Catenary ( 1 1 0 -1 -1"), std::string("Catenary ( 1 1 0 -1 -1").size(), "Catenary ( 1 1 64 -1 -1");
    formats::RouteElectrification r = route(false, true, true);
    r.database = formats::parse_electro_database(odd);
    r.has_database = r.database.ok();
    Electrification gap(std::move(r), *network);
    check(gap.at(1, 100.0, point_at(*network, 100.0), &*dc.engine).state == LineState::no_wire, "start > 0 with length -1: no wire");
}

// «Ток по маршруту» (testers 2026-12-18): a route laid over the docking
// section gives its pieces the source the train's engines work on, kept
// till a train on the other kind of current is routed over them.
// The neutral inserts along the way (testers 2026-12-25): wire in no section
// between two of alternating current, wherever the train stands and faces;
// not between direct and alternating, nor a dead end's.
void test_neutral_inserts() {
    const auto network = simulation::straight_test_track(2000.0);
    if (!network) return;
    const auto along = [&](const Electrification& line, const double offset, const bool forward, const double ahead, const double behind) {
        return line.neutral_inserts(simulation::TrackTraveller(*network, 1, offset, forward), ahead, behind);
    };
    const auto with = [&](const std::string& pieces) {
        auto data = route(false, true, true);
        std::string text = database_text;
        const std::string old = "Electricity ( 3 1 0 00000000 0 800 00000001 2 1000 00000001 )";
        text.replace(text.find(old), old.size(), "Electricity ( " + pieces + " )");
        data.database = formats::parse_electro_database(text);
        data.has_database = data.database.ok();
        check(data.has_database, "the insert's database");
        return data;
    };
    const Electrification line(with("3 2 0 00000000 0 800 00000001 2 1000 00000001"), *network);
    auto found = along(line, 300.0, true, 1500.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 500.0, 0.1) && near(found[0].to, 700.0, 0.1) && found[0].from_seen && found[0].to_seen,
          "an insert ahead: its start, then its end");
    found = along(line, 1500.0, false, 1400.0, 100.0);
    check(found.size() == 1 && near(found[0].from, 500.0, 0.1) && near(found[0].to, 700.0, 0.1), "the other way: from its other end");
    found = along(line, 1500.0, true, 400.0, 1400.0);
    check(found.size() == 1 && near(found[0].from, -700.0, 0.1) && near(found[0].to, -500.0, 0.1), "behind the train");
    found = along(line, 900.0, true, 500.0, 500.0);
    check(found.size() == 1 && near(found[0].from, -100.0, 0.1) && near(found[0].to, 100.0, 0.1), "under the train: one, not two halves");
    found = along(line, 300.0, true, 600.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 500.0, 0.1) && found[0].from_seen && !found[0].to_seen, "its end past the way looked at");
    check(along(line, 300.0, true, 400.0, 200.0).empty(), "none near");
    check(along(Electrification(route(true, true, true), *network), 300.0, true, 1500.0, 200.0).empty(), "direct current before it: not one of these");
    const auto dead_end = along(Electrification(with("2 2 0 00000000 0 800 00000001"), *network), 300.0, true, 2500.0, 200.0);
    check(dead_end.empty(), "wire without voltage to the end of the track is no insert");
    check(along(Electrification(route(false, true, true), *network), 300.0, true, 1500.0, 200.0).empty(), "no sections: none");

    // The map's marks, a pair of sidings «%1 ...» (Pavlovsk's Загорье - Новая, testers 2026-12-31): an insert where the
    // wire has no break, nothing more where it has one.
    const auto marked = [&](const float from, const float to, const char* name) {
        auto database = network->database();
        const auto first = static_cast<std::uint32_t>(database.items.size());
        for (int i = 0; i < 2; ++i) {
            formats::TrackItem item;
            item.id = first + static_cast<std::uint32_t>(i);
            item.kind = formats::TrackItemKind::siding;
            item.distance = i == 0 ? from : to;
            item.name = name;
            item.linked = first + static_cast<std::uint32_t>(1 - i);
            database.nodes[1].items.push_back(item.id);
            database.items.push_back(item);
        }
        return std::make_unique<simulation::TrackNetwork>(std::move(database), network->sections());
    };
    const auto on = [&](simulation::TrackNetwork& track, const std::string& pieces, const double offset, const bool forward, const double ahead, const double behind) {
        return Electrification(with(pieces), track).neutral_inserts(simulation::TrackTraveller(track, 1, offset, forward), ahead, behind);
    };
    const auto track = marked(900.0f, 1400.0f, "%1 Нейтральная вставка");
    const std::string whole = "1 2 0 00000001";
    found = on(*track, whole, 300.0, true, 1500.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 600.0, 0.1) && near(found[0].to, 1100.0, 0.1) && found[0].from_seen && found[0].to_seen, "by the marks alone");
    found = on(*track, whole, 1600.0, false, 1500.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 200.0, 0.1) && near(found[0].to, 700.0, 0.1), "the marks the other way");
    found = on(*track, whole, 1000.0, true, 800.0, 500.0);
    check(found.size() == 1 && near(found[0].from, -100.0, 0.1) && near(found[0].to, 400.0, 0.1), "the marks either side of the train");
    found = on(*track, whole, 300.0, true, 800.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 600.0, 0.1) && found[0].from_seen && !found[0].to_seen, "the second mark past the way looked at");
    found = on(*track, whole, 1000.0, true, 800.0, 50.0);
    check(found.size() == 1 && !found[0].from_seen && near(found[0].to, 400.0, 0.1), "the first mark behind the way looked at");
    found = on(*track, "3 2 0 00000000 0 800 00000001 2 1000 00000001", 300.0, true, 1500.0, 200.0);
    check(found.size() == 1 && near(found[0].from, 500.0, 0.1) && near(found[0].to, 700.0, 0.1), "the wire's own break and the marks by it: one");
    check(on(*marked(900.0f, 1400.0f, "%3 Мост"), whole, 300.0, true, 1500.0, 200.0).empty(), "a bridge's marks are none");
}

void test_route_supply() {
    const auto network = simulation::straight_test_track(2000.0);
    if (!network) return;
    const auto dc = formats::parse_wagon(engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) )"));
    const auto ac = formats::parse_wagon(engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 19000 30000 50 50 ) )"));
    const auto dual = formats::parse_wagon(engine_text(
        "WorksOnLineVoltages ( 2 LineVoltage ( 19000 30000 50 50 ) LineVoltage ( 2400 4000 0 0 ) )"));
    auto diesel_text = engine_text("");
    diesel_text.replace(diesel_text.find("Type ( Electric )"), std::string("Type ( Electric )").size(), "Type ( Diesel )");
    const auto diesel = formats::parse_wagon(diesel_text);
    const auto train_of = [&](const formats::WagonDefinition& stock) {
        return std::make_unique<simulation::Train>(std::vector<simulation::CarSetup>{{.definition = &stock}});
    };
    const auto dc_train = train_of(dc), ac_train = train_of(ac), dual_train = train_of(dual), diesel_train = train_of(diesel);

    Electrification line(route(true, true, true), *network);
    // The route from 500 m to 1800 m on node 1 (the docking section's piece 2 from 1000 m).
    simulation::RouteLeg leg;
    leg.spans.push_back({.node = 1, .forward = true, .from = 500.0, .to = 1800.0, .start = 0.0});
    const auto at = [&](const formats::WagonDefinition& stock) { return line.at(1, 1500.0, point_at(*network, 1500.0), &*stock.engine); };
    check(at(dc).supply.frequency == 50.0f, "before any route: the docking section on its chosen AC");

    auto changed = line.supply_route(leg, 0.0, 1300.0, *dc_train);
    check(changed.size() == 1 && changed[0].node == 1 && changed[0].piece == 2 && changed[0].source == 1,
          "a DC train's route: the docking piece onto the DC source (one change)");
    check(at(dc).supply.frequency == 0.0f && at(ac).supply.frequency == 0.0f, "the piece now gives DC to whoever is on it");
    check(line.piece_supply(1, 2) == 1 && line.piece_supply(1, 0) == -1, "the line's own section is left alone");
    check(line.supply_route(leg, 0.0, 1300.0, *dc_train).empty(), "a second DC route changes nothing");
    check(line.supply_route(leg, 0.0, 1300.0, *dual_train).empty(), "a dual-system train's route keeps what the pieces have");
    check(line.supply_route(leg, 0.0, 1300.0, *diesel_train).empty(), "a diesel's route keeps it too");
    check(line.supply_route(leg, 0.0, 400.0, *ac_train).empty(), "a route short of the docking section changes nothing there");

    changed = line.supply_route(leg, 0.0, 1300.0, *ac_train);
    check(changed.size() == 1 && changed[0].source == 0 && at(dc).supply.frequency == 50.0f,
          "an AC train's route turns the piece to AC");

    // Backwards over the section: from 1800 m down to 1200 m.
    simulation::RouteLeg back;
    back.spans.push_back({.node = 1, .forward = false, .from = 1800.0, .to = 1200.0, .start = 0.0});
    changed = line.supply_route(back, 0.0, 600.0, *dc_train);
    check(changed.size() == 1 && changed[0].piece == 2 && changed[0].source == 1, "a route the other way sets it as well");

    // The map shows the current a piece carries, a route's too (2026-12-21:
    // the maps kept the section's colour over it).
    auto map = line.stretches(1);
    check(map.size() == 3 && map[2].own && map[2].type && map[2].type->frequency == 0.0f && !map[0].own,
          "the map: the docking piece on the route's DC, the line's own section as it is");
    // A section switched by hand wins over the routes' (testers 2026-12-21:
    // a junction station switched by the dispatcher stayed on the current a
    // station route had given its track).
    const auto docking = static_cast<std::size_t>(map[2].section);
    line.set_piece_supply(1, 0, 0); // another section's piece, its own source
    line.set_current_source(docking, 0);
    changed = line.pieces_to_section(docking);
    check(changed.size() == 1 && changed[0].node == 1 && changed[0].piece == 2 && changed[0].source == -1,
          "the section switched: its piece back to the section's choice (told as -1)");
    check(line.piece_supply(1, 2) == -1 && at(dc).supply.frequency == 50.0f, "the dispatcher's AC reaches the train on it");
    check(line.piece_supply(1, 0) == 0 && line.pieces_to_section(docking).empty(), "other sections' pieces left alone; nothing more to give back");
    map = line.stretches(1);
    check(map.size() == 3 && !map[2].own && map[2].type && map[2].type->frequency == 50.0f, "the map: the section's AC again");
    line.set_piece_supply(1, 0, -1);
    changed = line.supply_route(leg, 0.0, 1300.0, *dc_train);
    check(changed.size() == 1 && changed[0].source == 1, "the next DC route switches it again");

    // The server's 0x4645 and the route agree: -1 hands the piece back to its section.
    line.set_piece_supply(1, 2, -1);
    check(line.piece_supply(1, 2) == -1 && at(dc).supply.frequency == 50.0f, "-1: the section's own choice again");
}

// The line current, the wire burning and the substations' load
// (0x503CE4, 0x5B6030), and the high-voltage bus groups.
void test_load() {
    const auto network = simulation::straight_test_track(2000.0);
    if (!network) return;
    // 700 A per pantograph for 10 s (heat limit 7000), cooling 0 + 10 x speed.
    const auto gradual = formats::parse_wagon(engine_text(
        "WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) ) MaxLineCurrentCatenaryBurnTime ( 10 ) MaxLineCurrentVelocityIncrease ( 0 10 )"));
    const auto instant = formats::parse_wagon(engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) )"));
    check(gradual.engine && gradual.engine->line_current_cooling[1] == 10.0f && gradual.engine->max_line_current_burn_time == 10.0f,
          "MaxLineCurrentVelocityIncrease and the burn time");
    Electrification line(route(true, true, true), *network);

    // A standing engine drawing 3.3 MW at ~3.3 kV: ~1000 A, past 700 A.
    {
        simulation::Train train({{.definition = &instant}});
        std::string error;
        check(train.place(*network, 1, 300.0, true, &error), "placed: " + error);
        // CarState::power comes from the step; set it through a controller.
        struct Draw final : simulation::CarModule {
            [[nodiscard]] std::string_view name() const override { return "test"; }
            void step(double, const simulation::EngineInputs&, simulation::EngineDemands& d) override { d.power = 3.3e6f; }
        };
        train.set_module(0, std::make_unique<Draw>());
        train.step();
        line.apply(train, {1}, simulation::train_step);
        const auto burns = line.take_burns();
        check(burns.size() == 1 && train.cars()[0].line_burnt, "no burn time: the wire burns at once past MaxLineCurrent");
        line.apply(train, {1}, simulation::train_step);
        check(train.cars()[0].line_voltage == 0.0f, "a burnt pantograph gives no line");
        // 60 s cooling, then (still drawing the same) it burns again.
        bool cooled = false;
        for (int i = 0; i < 1300 && !cooled; ++i) {
            line.apply(train, {1}, simulation::train_step);
            cooled = !train.cars()[0].line_burnt;
            if (cooled) check(i > 1150 && i < 1250, "it cools in 60 s: " + std::to_string(i) + " steps");
        }
        check(cooled, "it cools");
        (void)line.take_burns();
    }
    {
        simulation::Train train({{.definition = &gradual}});
        std::string error;
        check(train.place(*network, 1, 300.0, true, &error), "placed: " + error);
        struct Draw final : simulation::CarModule {
            [[nodiscard]] std::string_view name() const override { return "test"; }
            void step(double, const simulation::EngineInputs&, simulation::EngineDemands& d) override { d.power = 2.5e6f; }
        };
        train.set_module(0, std::make_unique<Draw>());
        train.step();
        float seconds = 0.0f;
        bool burnt = false;
        while (seconds < 60.0f && !burnt) {
            line.advance_loads(simulation::train_step);
            line.apply(train, {1}, simulation::train_step);
            burnt = !line.take_burns().empty();
            seconds += static_cast<float>(simulation::train_step);
        }
        // ~760 A against 700 A x 10 s: about 9 s standing.
        check(burnt && seconds > 7.0f && seconds < 12.0f, "with a burn time it burns after the heat builds up: " + std::to_string(seconds) + " s");
        const auto loads = line.substation_loads();
        check(loads.size() == 1 && loads[0].substation == 1 && near(loads[0].power, 2.5e6, 1e3), "the DC substation carries 2.5 MW");
        const auto closed = line.take_closed_loads();
        check(!closed.empty() && closed.front().substation == 1 && near(closed.front().energy / closed.front().window, 2.5e6, 1e3) &&
                  closed.front().window >= 2.0f,
              "each closed 2 s window is kept for the network (0x4649)");
    }
    // The line as a network server keeps it (docs/net.md).
    {
        Electrification served(route(true, true, true), *network);
        const auto where = point_at(*network, 100.0);
        const auto dc = formats::parse_wagon(engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) )"));
        served.set_substation(1, true, 3300.0f);
        check(served.at(1, 100.0, where, &*dc.engine).state == LineState::dead, "server: a substation switched off gives no line");
        served.set_substation(1, false, 3000.0f);
        check(near(served.at(1, 100.0, where, &*dc.engine).supply.voltage, 3000.0 - 20.0 * 0.1, 0.5),
              "server: the substation's voltage as the server sets it");
        served.set_section_source(1, -2);
        check(served.at(1, 100.0, where, &*dc.engine).state == LineState::dead, "server: a section \"отключено\" is dead");
        served.set_section_source(1, -1);
        check(served.at(1, 100.0, where, &*dc.engine).state == LineState::live, "server: back to its own source");
    }
    // Two sections: the HV bus shares the line, without it each its own.
    {
        auto text = engine_text("WorksOnLineVoltages ( 1 LineVoltage ( 2500 4000 0 0 ) ) HVBus ( 1 1 )");
        const auto bus = formats::parse_wagon(text);
        simulation::Train train({{.definition = &bus}, {.definition = &bus}});
        std::string error;
        check(train.place(*network, 1, 300.0, true, &error), "placed: " + error);
        check((train.cars()[0].cables & simulation::cable_hv_rear) && (train.cars()[1].cables & simulation::cable_hv_front),
              "the HV bus starts connected between two engines that have it");
        line.apply(train, {1, 0});
        check(train.cars()[1].line_voltage > 3000.0f, "the HV bus gives the second section the first one's line");
        train.set_car_flags(0, simulation::Train::CarFlags::cables, simulation::cable_hv_rear, false);
        line.apply(train, {1, 0});
        check(train.cars()[1].line_voltage == 0.0f && train.cars()[0].line_voltage > 3000.0f, "without it each section has its own");
        auto cut = train.uncouple(1, true, false);
        check(cut && cut->cars().front().cables == 0 && (train.cars().back().cables & simulation::cable_sme_rear) == 0,
              "uncoupling parts the cables");
    }
}

// The installed routes.
void test_content(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto vl82 = formats::load_wagon(vfs, "ev_VL82m-032", "vl82m-032a", true);
    check(vl82.engine && vl82.engine->line_voltages.size() == 2, "VL82m: two supplies");
    const auto vl10 = formats::load_wagon(vfs, "tsrLoco_VL10k-1461", "vl10k-1461a", true);
    check(vl10.engine && vl10.engine->line_voltages.size() == 1 && vl10.engine->line_voltages[0].max_frequency == 0.0f,
          "VL10k: DC only");

    // The kinds of current each route's .electrotype declares are live
    // somewhere on it (the content's own word, not one build's: the
    // 2026-11 build gave Chernyshevsk a 25 kV AC part beside its DC).
    for (const char* route : {"Pavlovsk_RTS", "Kuban_RTS", "Chernyshevsk_RTS"}) {
        struct {
            const char* route;
            bool ac = false, dc = false;
        } expect{route};
        const auto path = core::VirtualPath::parse(std::string("ROUTES/") + expect.route);
        if (!path) continue;
        std::string error;
        auto network = simulation::TrackNetwork::load(vfs, *path, &error);
        check(network != nullptr, std::string(expect.route) + ": network " + error);
        if (!network) continue;
        auto files = formats::load_route_electrification(vfs, *path);
        for (const auto& supply : files.types.supply_types) (supply.frequency > 0.0f ? expect.ac : expect.dc) = true;
        Electrification line(std::move(files), *network);
        const auto& data = line.data();
        check(line.mode() == Electrification::Mode::sections, std::string(expect.route) + ": sections");
        std::size_t not_vector = 0, live_ac = 0, live_dc = 0, dead = 0;
        float low[2]{1e9f, 1e9f}, high[2]{0.0f, 0.0f}; // AC, DC
        for (const auto& n : data.database.nodes) {
            const auto* node = network->node(n.node);
            if (!node || node->kind != formats::TrackNodeKind::vector) {
                ++not_vector;
                continue;
            }
            for (const double share : {0.25, 0.5, 0.75}) {
                const double offset = node->length * share;
                const auto p = line.at(n.node, offset, network->point(n.node, offset).value_or(simulation::TrackPoint{}),
                                       vl82.engine ? &*vl82.engine : nullptr);
                if (p.state == LineState::live) {
                    const int kind = p.supply.frequency > 0.0f ? 0 : 1;
                    (kind == 0 ? live_ac : live_dc) += 1;
                    low[kind] = (std::min)(low[kind], p.supply.voltage);
                    high[kind] = (std::max)(high[kind], p.supply.voltage);
                }
                if (p.state == LineState::dead) ++dead;
            }
        }
        std::cout << "  " << expect.route << ": " << data.database.sections.size() << " sections, " << data.database.nodes.size()
                  << " nodes (" << not_vector << " not vector); samples AC " << live_ac << ", DC " << live_dc << ", dead " << dead
                  << '\n';
        if (live_ac) std::cout << "    AC " << low[0] << ".." << high[0] << " V\n";
        if (live_dc) std::cout << "    DC " << low[1] << ".." << high[1] << " V\n";
        // A .electrodb left from before the track was redrawn names nodes
        // that are no vector nodes now (the 2026-11 build's Kuban: 5 of its
        // 644, its .electrodb the 2025 one): passed over, a handful only.
        if (not_vector > 0) std::cout << "    " << not_vector << " electrified nodes are not vector nodes of the TDB (a stale .electrodb)\n";
        check(not_vector * 100 <= data.database.nodes.size(), std::string(expect.route) + ": the electrified nodes are the TDB's vector nodes (1 % stale at most)");
        check((live_ac > 0) == expect.ac && (live_dc > 0) == expect.dc, std::string(expect.route) + ": the kinds of current");
    }
}

} // namespace

int main(const int argc, char** argv) {
    test_parse();
    test_line();
    test_neutral_inserts();
    test_route_supply();
    test_load();
    if (argc > 1) test_content(argv[1]);
    std::cout << (failures ? "FAILED" : "passed") << '\n';
    return failures ? 1 : 0;
}
