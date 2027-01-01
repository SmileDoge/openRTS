// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Cargo on cars and pickups (simulation/cargo.hpp, docs/reverse/cargo.md).

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

#include <sstream>

#include <openrts/formats/cargo.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/simulation/cargo.hpp>
#include <openrts/simulation/state_text.hpp>
#include <openrts/simulation/train.hpp>

namespace {

int failures = 0;

void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

bool near(float a, float b, float tolerance = 1e-3f) {
    return std::abs(a - b) < tolerance;
}

using namespace openrts;

formats::WagonCargoDescription gondola() {
    formats::WagonCargoDescription d;
    d.name = "Gondola";
    d.loading = formats::cargo_pile | formats::cargo_container;
    formats::CargoLoadingArea area;
    area.box.low = {-1.5f, 1.3f, -6.0f};
    area.box.high = {1.5f, 3.3f, 6.0f};
    d.areas.push_back(area); // 3 x 2 x 12 = 72 m³
    d.maximum_weight = 300.0f;
    d.dump_speed = 2.0f;
    d.dump_max_velocity = 0.0f;
    return d;
}

// A cargo a car is full of (formats::CargoObject::carload): it weighs what that car carries.
void carloads() {
    formats::WagonCargoDescription boxcar;
    boxcar.name = "Boxcar";
    boxcar.loading = formats::cargo_container | formats::cargo_stack | formats::cargo_box;
    formats::CargoLoadingArea area;
    area.box = {.low = {-1.5f, 1.2f, -9.0f}, .high = {1.5f, 5.9f, 9.0f}};
    boxcar.areas.push_back(area);
    formats::CargoObject feed;
    feed.id = "oRTS_feed";
    feed.loading = formats::cargo_box;
    feed.size = formats::CargoBox{.low = {-0.1f, -0.1f, -0.1f}, .high = {0.1f, 0.1f, 0.1f}};
    feed.mass = 60000.0f;
    feed.carload = true;
    formats::CargoObject flour = feed;
    flour.id = "muka";
    flour.mass = 50500.0f;
    flour.carload = false;
    using simulation::CargoPlacement;
    const std::array<float, 3> size{3.2f, 4.7f, 16.0f};

    simulation::CarCargo car(&boxcar, size, 68500.0f);
    check(near(car.object_mass(feed), 68500.0f) && near(car.object_mass(flour), 50500.0f), "a car of 68.5 t: that much; flour as its file says");
    std::string why;
    check(car.place_objects(feed, 0, car.object_mass(feed), 3, 1, CargoPlacement::center, true, &why) == 1 && near(car.load_mass(), 68500.0f), "one fills it, three asked");
    check(why == "Wagon maximum weight limit reached" && car.object_mass(feed) == 0.0f && near(car.carload(feed), 68500.0f), "full: no more of it");
    check(car.place_objects(feed, 0, 68500.0f, 1, 1, CargoPlacement::center, true, &why) == 0 && near(car.load_mass(), 68500.0f), "nor by asking again");
    car.unload_all();
    check(car.empty() && near(car.object_mass(feed), 68500.0f), "emptied: as much again");

    simulation::CarCargo part(&boxcar, size, 68500.0f);
    check(part.place_objects(flour, 0, flour.mass, 1, 1, CargoPlacement::center, true) == 1 && near(part.object_mass(feed), 18000.0f), "beside 50.5 t of flour: what is left");
    check(part.place_objects(feed, 0, part.object_mass(feed), 1, 1, CargoPlacement::center, true) == 1 && near(part.load_mass(), 68500.0f), "and that fills it");

    simulation::CarCargo alone(&boxcar, size);
    check(near(alone.object_mass(feed), 60000.0f) && alone.place_objects(feed, 0, alone.object_mass(feed), 2, 1, CargoPlacement::center, true) == 1
              && near(alone.load_mass(), 60000.0f),
          "a car of no pair: what the object's file says, once");

    boxcar.maximum_weight = 50000.0f / (3.2f * 4.7f * 16.0f);
    simulation::CarCargo limited(&boxcar, size, 68500.0f);
    check(near(limited.object_mass(feed), 50000.0f, 1.0f) && limited.place_objects(feed, 0, limited.object_mass(feed), 1, 1, CargoPlacement::center, true) == 1, "no more than its WagonType bears");

    // The loaded one of a pair, emptied: as much as it came with.
    boxcar.maximum_weight = 0.0f;
    simulation::CarCargo loaded(&boxcar, size, 0.0f, 53000.0f);
    check(loaded.place_objects(feed, 0, 53000.0f, 1, 1, CargoPlacement::center, true, &why) == 0 && why == "The car is loaded: unload it first", "its own cargo first out");
    loaded.unload_all();
    check(near(loaded.object_mass(feed), 53000.0f), "emptied: 53 t of it");
}

void bulk_loading() {
    formats::CargoKinds kinds;
    const auto description = gondola();
    simulation::CarCargo car(&description, {3.2f, 4.0f, 14.0f}); // box 179.2 m³: limit 53 760 kg
    check(near(car.room(), 72.0f) && near(car.room(1), 72.0f), "the room is the area's box");
    check(car.area_at(5.9f, 0.2f) == 1 && !car.area_at(6.5f, 0.2f) && car.area_at(6.1f, 0.2f) == 1, "the area under a point");

    formats::PickupDescription coal_loader;
    coal_loader.type = 2;
    coal_loader.speed = 2.0f; // m³/s
    simulation::Pickup pickup(coal_loader, kinds);
    check(pickup.cargo() && pickup.cargo()->id == "coal", "type 2 loads coal");
    check(pickup.stock() < 0.0f, "no CargoTable: no limit");

    std::vector<simulation::PickupCar> cars{{.cargo = &car, .speed = 0.0f, .area = 1, .in_reach = true}};
    auto step = pickup.step(1.0f, cars);
    check(step.car == -1 && car.empty(), "off: nothing");
    check(std::string(pickup.toggle(false)) == "Pickup ready", "Num3: ready");
    step = pickup.step(1.0f, cars);
    check(pickup.state() == simulation::PickupState::active, "ready becomes active over a car with areas");
    check(step.pouring && near(step.volume, 2.0f) && near(car.bulk_volume(), 2.0f) && near(car.load_mass(), 3000.0f),
          "2 m³ of coal, 3 t");
    for (int i = 0; i < 100; ++i) pickup.step(1.0f, cars);
    // 53 760 kg / 1500 = 35.84 m³: the mass limit before the room.
    check(near(car.load_mass(), 53760.0f, 1.0f) && near(car.fill_percent(), 100.0f, 0.01f), "full by mass: 53.76 t");
    check(pickup.state() == simulation::PickupState::done, "a full car: done");

    cars[0].speed = 1.0f;
    simulation::CarCargo second(&description, {3.2f, 4.0f, 14.0f});
    cars[0].cargo = &second;
    step = pickup.step(1.0f, cars);
    check(step.too_fast && second.empty(), "SpeedRange 0: a moving car is not loaded");
    cars[0].speed = 0.0f;
    pickup.step(1.0f, cars);
    check(pickup.state() == simulation::PickupState::active && near(second.bulk_volume(), 2.0f), "the next car loads");

    formats::PickupDescription trestle;
    trestle.type = 13;
    simulation::Pickup unloading(trestle, kinds);
    unloading.toggle(false);
    cars[0].cargo = &car;
    step = unloading.step(1.0f, cars);
    check(near(step.volume, -2.0f) && near(car.bulk_volume(), 35.84f - 2.0f, 0.01f), "the trestle takes the car's DumpSpeed");
    check(near(car.load_mass(), 53760.0f - 3000.0f, 1.0f), "and its mass");
    for (int i = 0; i < 40; ++i) unloading.step(1.0f, cars);
    check(car.empty(), "emptied");

    // A trestle for given cargoes (a tester, 2026-12-29): CargoType, or
    // CargoTable's bulk items.
    {
        const auto code = [&](const char* id) { return kinds.find(id)->code; };
        const auto run = [&](simulation::Pickup& pickup, simulation::CarCargo& on, const int seconds) {
            std::vector<simulation::PickupCar> at(1);
            at[0].cargo = &on;
            at[0].in_reach = true;
            at[0].area = 0;
            bool other = false;
            for (int i = 0; i < seconds; ++i) other = pickup.step(1.0f, at).other_cargo || other;
            return other;
        };
        formats::PickupDescription of_sand = trestle;
        of_sand.cargo = "sand";
        simulation::Pickup sand(of_sand, kinds);
        check(sand.takes() == std::vector<std::uint16_t>{code("sand")} && !sand.cargo() && sand.stock() < 0.0f, "CargoType ( SAND ): sand only, nothing it loads");
        check(simulation::Pickup(trestle, kinds).takes().empty(), "no cargo named: any");
        sand.toggle(false);
        simulation::CarCargo gravel(&description, {3.2f, 4.0f, 14.0f});
        gravel.move_bulk(*kinds.find("gravel"), 6.0f, 1);
        check(run(sand, gravel, 5) && near(gravel.bulk_volume(), 6.0f) && sand.state() == simulation::PickupState::ready, "gravel stays in the car, and it is said; not done");
        simulation::CarCargo of_it(&description, {3.2f, 4.0f, 14.0f});
        of_it.move_bulk(*kinds.find("sand"), 6.0f, 1);
        check(!run(sand, of_it, 10) && of_it.empty() && sand.state() == simulation::PickupState::done, "a car of sand is emptied");
        // Both in one car: the sand goes, the gravel stays.
        simulation::CarCargo both(&description, {3.2f, 4.0f, 14.0f});
        both.move_bulk(*kinds.find("sand"), 3.0f, 1);
        both.move_bulk(*kinds.find("gravel"), 5.0f, 2);
        check(near(both.bulk_volume_of(sand.takes()), 3.0f), "the sand of it");
        check(run(sand, both, 10) && near(both.bulk_volume(), 5.0f) && both.loads().size() == 1 && both.loads()[0].cargo == code("gravel"), "of two cargoes only the sand");

        // A works' trestle: its cargoes alone, of those its file says.
        simulation::Pickup works(trestle, kinds);
        works.toggle(false);
        works.set_only(std::vector<std::uint16_t>{code("coal")});
        simulation::CarCargo mixed(&description, {3.2f, 4.0f, 14.0f});
        mixed.move_bulk(*kinds.find("coal"), 3.0f, 1);
        mixed.move_bulk(*kinds.find("gravel"), 5.0f, 2);
        check(run(works, mixed, 10) && near(mixed.bulk_volume(), 5.0f) && mixed.loads().size() == 1, "a works for coal: the gravel stays, and it is said");
        sand.set_only(std::vector<std::uint16_t>{code("coal")});
        simulation::CarCargo sandy(&description, {3.2f, 4.0f, 14.0f});
        sandy.move_bulk(*kinds.find("sand"), 3.0f, 1);
        check(run(sand, sandy, 10) && near(sandy.bulk_volume(), 3.0f), "the file's sand is none of the works': nothing is taken");
        sand.set_only(std::nullopt);
        works.set_only(std::nullopt);
        check(sand.takes() == std::vector<std::uint16_t>{code("sand")} && works.takes().empty(), "no works any more: as the file says");
        check(!run(works, mixed, 10) && mixed.empty(), "the gravel goes too");
        formats::PickupDescription of_gravel;
        of_gravel.type = 6;
        of_gravel.cargo = "gravel";
        of_gravel.capacity = 2.0f;
        simulation::Pickup hopper(of_gravel, kinds);
        hopper.toggle(false);
        hopper.set_only(std::vector<std::uint16_t>{code("coal")});
        simulation::CarCargo empty(&description, {3.2f, 4.0f, 14.0f});
        check(run(hopper, empty, 5) && empty.empty(), "a hopper whose gravel is none of its works': nothing is poured");
        hopper.set_only(std::vector<std::uint16_t>{code("coal"), code("gravel")});
        check(!run(hopper, empty, 5) && !empty.empty(), "one whose gravel is: poured");

        formats::PickupDescription of_two = trestle;
        of_two.table = {{.loading = formats::cargo_pile, .cargo = "sand"}, {.loading = formats::cargo_pile, .cargo = "gravel"},
                        {.loading = formats::cargo_pile, .cargo = "pesok"}, {.loading = formats::cargo_liquid, .cargo = "oil"},
                        {.loading = formats::cargo_stack, .cargo = "metal", .object = "RAILS"}};
        simulation::Pickup two(of_two, kinds);
        check(two.takes() == std::vector<std::uint16_t>{code("sand"), code("gravel")}, "CargoTable: its poured kinds, as written");
        check(two.takes_unknown() == std::vector<std::string>{"pesok", "oil"}, "what is no poured cargo is told");
        two.toggle(false);
        check(!run(two, gravel, 10) && gravel.empty(), "gravel too");

        // The loaded file's own cargo: nobody named it, taken; named, by its name.
        simulation::CarCargo own(&description, {3.2f, 4.0f, 14.0f}, 0.0f, 30000.0f);
        const float whole = own.bulk_volume();
        check(own.own_left() && !run(sand, own, 1) && own.bulk_volume() < whole, "a cargo nobody has named is unloaded");
        check(own.name_own_load(kinds.find("coal")), "named coal");
        const float left = own.bulk_volume();
        check(run(sand, own, 5) && near(own.bulk_volume(), left), "coal is not");
    }

    formats::PickupDescription limited = coal_loader;
    limited.table.push_back({.loading = formats::cargo_pile, .cargo = "coal", .count = -1, .mass = 4500.0f});
    simulation::Pickup small(limited, kinds);
    check(near(small.stock(), 4500.0f), "a CargoTable's mass is the stock");
    small.toggle(false);
    for (int i = 0; i < 5; ++i) small.step(1.0f, cars);
    check(near(car.load_mass(), 4500.0f, 1.0f) && small.state() == simulation::PickupState::empty, "the stock runs out");

    // openRTS's own kind by its ID as openRTSCargo.dat writes it (ASH): the
    // pickup's CargoType and CargoTable name it so, the stock read.
    {
        formats::CargoKinds own;
        check(own.add_own("CargoTypes ( Cargo ( ID ( ASH ) Name ( \"Ash\" ) Density ( 1000 ) Pile ( 0.3 ) LoadingType ( PILE ) ) )") == 1,
              "an own kind read");
        formats::PickupDescription ash_loader = coal_loader;
        ash_loader.cargo = "ash";
        ash_loader.table = {{.loading = formats::cargo_pile, .cargo = "ash", .count = -1, .mass = 7000.0f}};
        simulation::Pickup ash(ash_loader, own);
        check(ash.cargo() && ash.cargo()->id == "ASH", "CargoType ( ASH ) finds the own kind, any case");
        check(near(ash.stock(), 7000.0f), "its CargoTable's mass is the stock");
    }

    formats::WagonCargoDescription tank;
    tank.loading = formats::cargo_liquid;
    tank.capacity = 0.5f;
    simulation::CarCargo tanker(&tank, {3.0f, 4.0f, 10.0f}); // 60 m³
    formats::PickupDescription rack;
    rack.type = 16;
    rack.cargo = "oil";
    rack.speed = 100.0f;
    simulation::Pickup oil(rack, kinds);
    oil.toggle(false);
    oil.toggle(false);
    std::vector<simulation::PickupCar> tankers{{.cargo = &tanker, .area = 0, .in_reach = true}};
    oil.step(1.0f, tankers);
    check(near(tanker.bulk_volume(), 1.0f) && near(tanker.load_mass(), 850.0f), "a rack fills at a hundredth of its speed");
    oil.toggle(true);
    oil.step(1.0f, tankers);
    check(tanker.empty(), "Ctrl+Num3 drains it");

    // A rack whose file names no cargo pours its type's (rts1.exe 0x4E4208),
    // and any rack drains any tank: a gas tank at an oil rack.
    {
        const auto poured = [&](const std::uint16_t type) {
            formats::PickupDescription plain;
            plain.type = type;
            plain.speed = 100.0f;
            const simulation::Pickup unnamed(plain, kinds);
            return unnamed.cargo() ? unnamed.cargo()->id : std::string{};
        };
        check(poured(5) == "water" && poured(7) == "diesel" && poured(16) == "oil", "racks 5, 7, 16 without a CargoType: water, diesel, oil");
        formats::WagonCargoDescription gas_tank = tank;
        gas_tank.loading = formats::cargo_tank_gas;
        simulation::CarCargo gas(&gas_tank, {3.0f, 4.0f, 10.0f});
        gas.move_bulk(*kinds.find("gas"), 5.0f, 0);
        std::vector<simulation::PickupCar> at_rack{{.cargo = &gas, .area = 0, .in_reach = true}};
        formats::PickupDescription plain;
        plain.type = 16;
        plain.speed = 100.0f;
        simulation::Pickup rack16(plain, kinds);
        rack16.toggle(false);
        rack16.toggle(false);
        check(rack16.step(1.0f, at_rack).unsuitable && near(gas.bulk_volume(), 5.0f), "no oil into a gas tank");
        rack16.toggle(true);
        check(!rack16.step(1.0f, at_rack).unsuitable && near(gas.bulk_volume(), 4.0f), "but its gas is drained there");
    }
    std::vector<simulation::PickupCar> hoppers{{.cargo = &car, .area = 1, .in_reach = true}};
    simulation::Pickup grain_on_tank(coal_loader, kinds);
    grain_on_tank.toggle(false);
    std::vector<simulation::PickupCar> wrong{{.cargo = &tanker, .area = 0, .in_reach = true}};
    check(grain_on_tank.step(1.0f, wrong).unsuitable && tanker.empty(), "a tank takes no coal");
}

void objects() {
    formats::WagonCargoDescription flat;
    flat.loading = formats::cargo_container;
    formats::CargoLoadingArea area;
    area.box.low = {-1.5f, 1.3f, -12.26f};
    area.box.high = {1.5f, 6.0f, 12.26f}; // RTS's 13-7024 flat car
    flat.areas.push_back(area);
    simulation::CarCargo car(&flat, {3.0f, 4.0f, 25.0f});
    formats::CargoObject container;
    container.id = "Container1_1";
    container.loading = formats::cargo_container;
    container.size = formats::CargoBox{{-1.3f, 0.0f, -6.05f}, {1.3f, 2.8f, 6.05f}};
    container.mass = 5000.0f;
    std::string why;
    check(car.place_objects(container, 304, 5000.0f, 1, 0, simulation::CargoPlacement::front, true, &why) == 1, "one container");
    check(car.loads().size() == 1 && near(car.loads()[0].position[2], 12.26f - 6.05f) && near(car.loads()[0].position[1], 1.3f),
          "Front: at the front end, on the floor");
    check(car.place_objects(container, 304, 5000.0f, 1, 0, simulation::CargoPlacement::front, true, &why) == 1, "a second container");
    check(car.loads().size() == 2 && near(car.loads()[1].position[2], 12.26f - 6.05f - 12.1f), "the second behind the first");
    check(car.place_objects(container, 304, 5000.0f, 1, 0, simulation::CargoPlacement::center, true, &why) == 0
              && why == "Failed to place cargo in the selected area",
          "no room for a third");
    car.unload_all();
    check(car.empty(), "unload all");

    formats::CargoObject rails;
    rails.id = "zaprail";
    rails.loading = formats::cargo_stack;
    rails.size = formats::CargoBox{{-1.0f, 0.0f, -6.25f}, {1.0f, 0.5f, 6.25f}};
    rails.stackable = 9;
    check(car.place_objects(rails, 57, 50.0f, 3, 0, simulation::CargoPlacement::center, true, &why) == 3, "three rails");
    check(car.loads().size() == 1 && car.loads()[0].count == 3 && near(car.load_mass(), 150.0f), "stacked, Stackable 9");
    check(car.place_objects(rails, 57, 50.0f, 2, 0, simulation::CargoPlacement::manual, true, &why) == 1, "manual: one item");

    formats::WagonCargoDescription light = flat;
    light.maximum_weight = 50.0f; // 3 x 4 x 25 = 300 m³: 15 t
    simulation::CarCargo weak(&light, {3.0f, 4.0f, 25.0f});
    check(weak.place_objects(container, 304, 20000.0f, 1, 0, simulation::CargoPlacement::center, true, &why) == 0
              && why == "Wagon maximum weight limit reached",
          "too heavy");
}

// A state's line `<key> <value>` set to another value (the tank emptied).
std::string with_value(const std::string& text, const std::string& key_tail, const std::string& value) {
    std::istringstream in(text);
    std::string out;
    for (std::string line; std::getline(in, line);) {
        const auto space = line.find(' ');
        const auto key = line.substr(0, space);
        if (key.size() >= key_tail.size() && key.compare(key.size() - key_tail.size(), key_tail.size(), key_tail) == 0) line = key + " " + value;
        out += line + "\n";
    }
    return out;
}

void engines() {
    formats::CargoKinds kinds;
    formats::WagonDefinition diesel;
    diesel.name = "test diesel";
    diesel.mass = 100000.0f;
    diesel.length = 18.0f;
    diesel.engine.emplace();
    diesel.engine->kind = formats::EngineKind::diesel;
    diesel.engine->max_diesel_level = 6000.0f;
    diesel.engine->max_sanding_time = 120.0f;
    simulation::Train train({{.definition = &diesel}});
    check(near(train.cars()[0].fuel_left, 6000.0f) && near(train.cars()[0].sand_left, 120.0f), "a new diesel: full of fuel and sand");
    check(train.add_fuel(0, 10.0f) == 0.0f, "a full tank takes none");

    formats::PickupDescription rack;
    rack.type = 7;
    rack.speed = 50.0f; // l/s
    simulation::Pickup fuel(rack, kinds);
    fuel.toggle(false);
    fuel.toggle(false);
    std::vector<simulation::PickupCar> at{{.speed = 0.0f, .area = 0, .in_reach = true, .train = &train, .index = 0, .engine = true, .diesel = true}};
    auto step = fuel.step(1.0f, at);
    check(step.engine && step.volume == 0.0f && fuel.state() == simulation::PickupState::done, "full: the rack is done");

    simulation::StateWriter out;
    train.save_state(out);
    train.restore_state(simulation::StateReader(with_value(out.text(), "fuel", "1000")));
    check(near(train.cars()[0].fuel_left, 1000.0f), "the fuel kept in a saved state");
    fuel.toggle(false);
    fuel.toggle(false);
    fuel.toggle(false);
    step = fuel.step(2.0f, at);
    check(step.engine && near(step.volume, 100.0f) && near(train.cars()[0].fuel_left, 1100.0f), "the rack fills the tank at its speed");

    formats::PickupDescription box;
    box.type = 10;
    box.speed = 5.0f;
    simulation::Pickup sand(box, kinds);
    sand.toggle(false);
    sand.toggle(false);
    train.restore_state(simulation::StateReader(with_value(out.text(), "sand", "100 -1")));
    step = sand.step(2.0f, at);
    check(step.engine && near(step.volume, 10.0f) && near(train.cars()[0].sand_left, 110.0f), "the sand box fills the sand");
    for (int i = 0; i < 5; ++i) sand.step(2.0f, at);
    check(near(train.cars()[0].sand_left, 120.0f) && sand.state() == simulation::PickupState::done, "up to MaxSandingTime");

    // A diesel rack with no diesel at it fills a tank car instead.
    at[0].engine = at[0].diesel = false;
    formats::WagonCargoDescription tank;
    tank.loading = formats::cargo_liquid;
    tank.capacity = 0.5f;
    simulation::CarCargo tanker(&tank, {3.0f, 4.0f, 10.0f});
    at[0].cargo = &tanker;
    at[0].train = nullptr;
    simulation::Pickup oil(rack, kinds);
    oil.toggle(false);
    oil.toggle(false);
    oil.step(1.0f, at);
    check(!tanker.empty() && tanker.loads()[0].cargo == kinds.find("diesel")->code, "no diesel there: the tank car takes diesel");
}

} // namespace

int main() {
    carloads();
    bulk_loading();
    objects();
    engines();
    if (failures) std::cerr << failures << " failure(s)\n";
    return failures == 0 ? 0 : 1;
}
