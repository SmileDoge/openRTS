// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The lights of cars no DLL drives (simulation/train_lights, RTS 0x4F07D4 /
// 0x4FFDF8 / 0x4FF9B8): each Conditions value against the train, the car's
// place and the world; the fade and the States' cycle.
#include <cmath>
#include <iostream>
#include <string>

#include <openrts/simulation/train_lights.hpp>

namespace {

using namespace openrts;
using simulation::LightUnit;
using simulation::TrainKind;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

formats::LightDefinition light(std::uint8_t headlight, std::uint8_t control, std::uint8_t service, std::uint8_t unit,
                               std::uint8_t time_of_day, std::uint8_t weather) {
    formats::LightDefinition l;
    l.headlight = headlight;
    l.control = control;
    l.service = service;
    l.unit = unit;
    l.time_of_day = time_of_day;
    l.weather = weather;
    l.states.push_back({});
    return l;
}

void test_conditions() {
    const simulation::LightWorld day{.night = false, .world_lit = 0.9f, .weather = 0};
    const simulation::LightWorld dusk{.night = false, .world_lit = 0.3f, .weather = 0};
    const simulation::LightWorld night{.night = true, .world_lit = 0.1f, .weather = 0};
    const auto on = [](const formats::LightDefinition& l, LightUnit u, TrainKind k, bool cold, const simulation::LightWorld& w) {
        return simulation::light_condition(l, u, k, cold, w);
    };
    // Headlight: 2 dusk, 3 night, 4 dusk or night; a cold engine is "day".
    check(on(light(3, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, night), "Headlight 3 at night");
    check(!on(light(3, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, dusk), "Headlight 3 not at dusk");
    check(on(light(2, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, dusk), "Headlight 2 at dusk");
    check(on(light(4, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, dusk) &&
              on(light(4, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, night) &&
              !on(light(4, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, day), "Headlight 4: dusk or night");
    check(on(light(1, 0, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, true, night), "Headlight 1: a cold engine at night");
    // Control: 1 not the player's, 2 the player's.
    check(!on(light(0, 1, 0, 0, 0, 0), LightUnit::first, TrainKind::player, false, day), "Control 1 off on the player's train");
    check(on(light(0, 2, 0, 0, 0, 0), LightUnit::first, TrainKind::player, false, day), "Control 2 on the player's train");
    check(!on(light(0, 2, 0, 0, 0, 0), LightUnit::first, TrainKind::ai, false, day), "Control 2 off on an AI train");
    // Service: 1 out of service (a cold engine, STATIC / LOOSE), 2 working.
    check(on(light(0, 0, 1, 0, 0, 0), LightUnit::first, TrainKind::ai, true, day), "Service 1 on a cold engine");
    check(!on(light(0, 0, 1, 0, 0, 0), LightUnit::first, TrainKind::ai, false, day), "Service 1 off on a working train");
    check(!on(light(0, 0, 2, 0, 0, 0), LightUnit::first, TrainKind::ai, true, day), "Service 2 off on a cold engine");
    // Unit, TimeOfDay (the day light stays on until night AND dim), Weather.
    check(!on(light(0, 0, 0, 3, 0, 0), LightUnit::first, TrainKind::ai, false, day), "Unit 3 is the last car");
    check(on(light(0, 0, 0, 1, 0, 0), LightUnit::middle, TrainKind::ai, false, day), "Unit 1 in the middle");
    check(on(light(0, 0, 0, 0, 1, 0), LightUnit::first, TrainKind::ai, false, dusk), "TimeOfDay 1 at dusk (not yet night)");
    check(!on(light(0, 0, 0, 0, 1, 0), LightUnit::first, TrainKind::ai, false, night), "TimeOfDay 1 off at night");
    check(on(light(0, 0, 0, 0, 2, 0), LightUnit::first, TrainKind::ai, false, dusk), "TimeOfDay 2 at dusk");
    const simulation::LightWorld snow{.night = false, .world_lit = 0.9f, .weather = 1};
    check(on(light(0, 0, 0, 0, 0, 3), LightUnit::first, TrainKind::ai, false, snow) &&
              !on(light(0, 0, 0, 0, 0, 2), LightUnit::first, TrainKind::ai, false, snow), "Weather 3 is snow, 2 rain");
}

void test_train() {
    formats::WagonDefinition car;
    car.lights.push_back(light(0, 0, 0, 2, 0, 0)); // the head light
    car.lights.push_back(light(0, 0, 0, 3, 0, 0)); // the tail light
    car.lights.push_back(light(0, 0, 0, 4, 0, 0)); // head light when reversed
    const simulation::LightWorld day{};
    auto lit = simulation::car_lights(car, 0, 3, TrainKind::ai, false, false, day);
    check(lit[0] && !lit[1] && !lit[2], "the first car of three: Unit 2");
    lit = simulation::car_lights(car, 2, 3, TrainKind::ai, false, false, day);
    check(!lit[0] && lit[1], "the last car: Unit 3");
    lit = simulation::car_lights(car, 0, 1, TrainKind::ai, false, false, day);
    check(lit[0] && lit[1], "a single car is first and last");
    lit = simulation::car_lights(car, 0, 3, TrainKind::ai, true, false, day);
    check(!lit[0] && lit[2], "reversed: Unit 4");
    lit = simulation::car_lights(car, 0, 3, TrainKind::static_train, false, false, day);
    check(!lit[0] && !lit[1] && !lit[2], "a STATIC train shows none");
}

// A carriage's red lamps at the tail, whichever way it stands (testers
// 2026-12-28: a consist turned round, then an engine coupled to it).
void test_tail_lamps() {
    const simulation::LightWorld day{};
    formats::WagonDefinition carriage;
    carriage.lights.push_back(light(0, 0, 0, 3, 0, 0)); // the only lamps most carriages have, at the shape's rear
    const auto& tail = carriage.lights[0];
    constexpr float rear = -12.0f, front = 12.0f;
    using simulation::tail_lamp_turned;
    check(!tail_lamp_turned(carriage, tail, rear, 4, 5, false), "the last car as it stands: its lamps stay");
    check(tail_lamp_turned(carriage, tail, rear, 4, 5, true), "the last car turned: its lamps to the free end");
    check(!tail_lamp_turned(carriage, tail, front, 4, 5, true), "turned, a lamp at the shape's front is at the free end");
    check(tail_lamp_turned(carriage, tail, rear, 0, 5, false), "the first car as the tail: to its front");
    check(!tail_lamp_turned(carriage, tail, rear, 0, 5, true), "the first car turned, as the tail: its rear is free");
    check(!tail_lamp_turned(carriage, tail, rear, 2, 5, true), "in the middle: never");
    check(!tail_lamp_turned(carriage, tail, rear, 0, 1, true), "a single car: never");
    check(!tail_lamp_turned(carriage, light(0, 0, 0, 2, 0, 0), rear, 4, 5, true), "a head lamp: as the file has it");
    check(!tail_lamp_turned(carriage, tail, 0.2f, 4, 5, true), "a lamp over the middle: stays");
    // The tail of a train running reversed is its first car.
    check(simulation::car_lights(carriage, 0, 5, TrainKind::player, true, false, day)[0], "reversed, no Unit 4 lamp: the Unit 3 one");
    check(!simulation::car_lights(carriage, 0, 5, TrainKind::player, false, false, day)[0], "running forward: the first car has none");
    check(!simulation::car_lights(carriage, 2, 5, TrainKind::player, true, false, day)[0], "reversed: none in the middle");
    carriage.lights.push_back(light(0, 0, 0, 4, 0, 0));
    const auto both = simulation::car_lights(carriage, 0, 5, TrainKind::player, true, false, day);
    check(!both[0] && both[1], "reversed, with a Unit 4 lamp: only that one");
    formats::WagonDefinition engine;
    engine.engine.emplace();
    engine.lights.push_back(light(0, 0, 0, 3, 0, 0));
    check(!tail_lamp_turned(engine, engine.lights[0], rear, 4, 5, true), "an engine's lamps: as its file has them");
    check(!simulation::car_lights(engine, 0, 5, TrainKind::ai, true, false, day)[0], "an engine reversed: as RTS");
}

void test_runner() {
    auto l = light(0, 0, 0, 0, 0, 0);
    l.fade_in = 1.0f;
    l.fade_out = 0.5f;
    l.states.resize(2);
    l.states[0].duration = 0.5f;
    l.states[1].duration = 0.5f;
    simulation::LightRunner r;
    r.step(l, true, 0.5f);
    check(std::abs(r.level - 0.5f) < 1e-5f, "fading in over FadeIn");
    r.step(l, true, 0.5f);
    r.step(l, true, 0.3f);
    const auto first = r.state;
    r.step(l, true, 0.4f);
    check(r.level == 1.0f && first != r.state, "the States change by their Durations");
    r.step(l, false, 0.25f);
    check(std::abs(r.level - 0.5f) < 1e-5f, "fading out over FadeOut");
}

} // namespace

int main() {
    test_conditions();
    test_train();
    test_tail_lamps();
    test_runner();
    std::cout << (failures ? "FAILED" : "train lights tests passed") << '\n';
    return failures ? 1 : 0;
}
