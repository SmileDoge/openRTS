// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The RTS wire format, package names, the startup snapshot, the packages of
// a game in play and a connection to a fake RTS server on the loopback
// (docs/net.md). With a game folder: RTS/multdata, the snapshot the client
// saved at its last login, reads without a problem and writes back byte for
// byte.
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <atomic>
#include <thread>

#include <openrts/net/connection.hpp>
#include <openrts/net/datagram.hpp>
#include <openrts/net/packages.hpp>
#include <openrts/net/play.hpp>
#include <openrts/net/snapshot.hpp>
#include <openrts/net/voice.hpp>
#include <openrts/net/wire.hpp>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using TestSocket = SOCKET;
#define close_test_socket closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using TestSocket = int;
#define close_test_socket ::close
#endif

namespace {

using namespace openrts::net;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void wire_fields() {
    WireWriter w;
    w.u8(0xAB);
    w.u16(0x1234);
    w.i16(-2);
    w.u32(0xDEADBEEF);
    w.f32(41.26f);
    w.f64(166.9);
    w.text_u32(u"mdd_ed9m-0062\\mdd_ed9m-0062_g.eng");
    w.text_u32(u"");
    w.text_u16(u"Краснодар-2");
    const auto bytes = w.take();
    // An empty string is its length alone: no zero unit (0x461A's notes).
    check(bytes.size() == 1 + 2 + 2 + 4 + 4 + 8 + (4 + 33 * 2 + 2) + 4 + (2 + 11 * 2 + 2), "field sizes");
    WireReader r(bytes);
    check(r.u8() == 0xAB, "u8");
    check(r.u16() == 0x1234, "u16");
    check(r.i16() == -2, "i16");
    check(r.u32() == 0xDEADBEEF, "u32");
    check(r.f32() == 41.26f, "f32");
    check(r.f64() == 166.9, "f64");
    check(r.text_u32() == u"mdd_ed9m-0062\\mdd_ed9m-0062_g.eng", "text_u32");
    check(r.text_u32().empty(), "empty text_u32");
    check(r.text_u16() == u"Краснодар-2", "text_u16");
    check(r.ok() && r.at_end(), "read to the end");
    r.u32();
    check(!r.ok(), "reading past the end fails");
    check(to_utf8(u"Краснодар") == "Краснодар" && from_utf8("Голова сзади") == u"Голова сзади", "UTF-8 both ways");
}

void frames() {
    WireWriter w;
    w.begin(id(Package::junctions));
    for (std::uint32_t i = 0; i < 2; ++i) {
        w.begin(id(Package::junction));
        w.u32(3 + i);
        w.u32(1);
        w.u8(0);
        w.end();
    }
    w.end();
    w.begin(id(Package::snapshot));
    w.end();
    const auto bytes = w.take();
    // As RTS/multdata starts its junctions: 09 46 len, then 0a 46 0f 00 00 00 03 00 00 00 01 00 00 00 00.
    check(bytes.size() == 6 + 2 * 15 + 6, "two junctions and the end");
    check(bytes[6] == 0x0A && bytes[7] == 0x46 && bytes[8] == 15 && bytes[12] == 3, "a junction entry as RTS writes it");
    const auto list = split_frames(bytes);
    check(list.error.empty() && list.frames.size() == 2, "split into two packages");
    check(list.frames[0].id == 0x4609 && list.frames[0].body.size() == 30, "the junction list");
    WireReader inner(list.frames[0].body);
    const auto first = inner.frame();
    check(first.id == 0x460A && first.body.size() == 9, "a nested junction");

    auto broken = bytes;
    broken[2] = 3; // a length under the header
    check(!split_frames(broken).error.empty(), "a bad length stops the split");
    broken = bytes;
    broken.resize(bytes.size() - 2);
    check(!split_frames(broken).error.empty(), "a cut header stops the split");
}

void names() {
    check(package_name(0x4603) == "train_pos" && package_name(0x462F) == "train_pos_forced", "position names");
    check(package_name(0x460E) == "uncouple" && package_name(0x460F) == "couple", "top-level coupling names");
    check(package_name(0x460E, 0x4607) == "train_cars" && package_name(0x460F, 0x460E) == "train_car",
          "the car list inside a train");
    check(package_name(0x4645) == "piece_supply", "piece supply");
    check(package_name(0x1234).empty(), "an unknown id has no name");
    check(package_name(0x45D8) == "openrts_weather_effects" && id(Package::openrts_weather_effects) == 0x45D8, "the weather's effects");
}

// openrts_weather_effects (0x45D8): the rain's and snow's strength and the
// wind, 14 bytes; the numbers kept to their ranges, a later build's fields
// after them left, a broken one none.
void weather_effects() {
    const OpenrtsWeatherEffects sent{.strength = 4, .amount = 2.25f, .wind = 1, .wind_speed = 7.5f, .wind_from = 315.0f};
    const auto bytes = encode_openrts_weather_effects(sent);
    check(bytes.size() == 14 && bytes[0] == 4 && bytes[5] == 1, "weather effects: 14 bytes, the strength first, the wind's kind at 5");
    const auto back = decode_openrts_weather_effects(bytes);
    check(back && *back == sent, "weather effects: read back as sent");
    check(decode_openrts_weather_effects(encode_openrts_weather_effects({})) == OpenrtsWeatherEffects{},
          "weather effects: the defaults (the weather's strength, the environment's wind)");
    auto longer = bytes;
    longer.insert(longer.end(), {9, 9, 9, 9});
    const auto later = decode_openrts_weather_effects(longer);
    check(later && *later == sent, "weather effects: a later build's fields after them left unread");
    check(!decode_openrts_weather_effects(Bytes(bytes.begin(), bytes.end() - 1)), "weather effects: short: none");
    auto unknown = bytes;
    unknown[0] = 6;
    check(!decode_openrts_weather_effects(unknown), "weather effects: a strength not known: none");
    unknown = bytes;
    unknown[5] = 2;
    check(!decode_openrts_weather_effects(unknown), "weather effects: a wind kind not known: none");
    const auto wide = decode_openrts_weather_effects(
        encode_openrts_weather_effects({.strength = 4, .amount = 9.0f, .wind = 1, .wind_speed = 99.0f, .wind_from = -90.0f}));
    check(wide && wide->amount == 3.0f && wide->wind_speed == 40.0f && wide->wind_from == 270.0f,
          "weather effects: the amount at most 3, the wind at most 40 m/s, the bearing within 0..360");
    const auto nan = decode_openrts_weather_effects(
        encode_openrts_weather_effects({.wind = 1, .wind_speed = std::numeric_limits<float>::quiet_NaN()}));
    check(!nan, "weather effects: a number not finite: none");
}

Snapshot sample() {
    Snapshot s;
    s.root = true;
    s.complete = true;
    s.time = 57041.73f;
    s.junctions = {{3, 1, 0}, {5, 0, 1}};
    s.signals = {{656, 0, 7.0f, 0.0f, 0.0f, 0.0f, -1.0f}, {658, 3, 2.0f, 4.0f, 0.0f, 1.0f, 11.9f}};
    s.substations = {{1, 0, 27500.0f, 0}, {3, 4, 10500.0f, 0}};
    s.phases = {{1, {}}, {3, {27500.0f, 27500.0f}}};
    s.sections = {{3, -2}};
    s.pieces = {{1592, 0, -1, 1}};
    SnapshotTrain t;
    t.id = 4;
    t.kind = 1;
    t.subtype = 1;
    t.top_speed = 29.06f;
    t.state = 2;
    TrainCar a;
    a.kind = 1;
    a.file = u"tsrloco_vl80k-125\\vl80k-125a.eng";
    a.uid = (266u << 18) | 0;
    a.mass = 92000.0f;
    a.width = 3.2f;
    a.length = 16.0f;
    a.height = 5.25f;
    a.handbrake = 0.0f;
    a.max_handbrake = 50000.0f;
    TrainCar b = a;
    b.file = u"tsrloco_vl80k-125\\vl80k-125b.eng";
    b.uid = (266u << 18) | 1;
    b.flags = 1;
    b.handbrake.reset();
    b.max_handbrake.reset();
    t.cars = {a, b};
    t.value_88 = 2.0f;
    TrainPos pos;
    pos.node = 1482;
    pos.offset = 41.26f;
    pos.direction = 1;
    pos.cars = {{24.35, 0.0f, 0.0f}, {8.15, 0.0f, 0.0f}};
    t.pos = pos;
    t.stands = true;
    t.assign = TrainAssign{1, 266, 1, 1};
    t.names = std::array<std::u16string, 2>{u"ВЛ80к", u""};
    t.brakes = std::array<float, 4>{5.0f, 9.0f, 5.0f, 0.0f};
    t.route_left = std::pair{128.11f, std::uint8_t{0}};
    t.cargo.push_back(Bytes{4, 0, 0, 0, 1, 0, 0, 0});
    s.trains.push_back(t);
    PlayerRecord p;
    p.user = 3;
    p.position = {-917.9f, 1.2f, 569.6f};
    const char16_t name[] = u"Player";
    for (std::size_t i = 0; i < 6; ++i) {
        p.name[2 * i] = static_cast<std::uint8_t>(name[i] & 0xFF);
        p.name[2 * i + 1] = static_cast<std::uint8_t>(name[i] >> 8);
    }
    s.players.push_back(p);
    s.other.push_back({0x464C, Bytes{7, 0, 0, 0, 1}});
    return s;
}

void snapshot_round_trip() {
    const auto original = sample();
    const auto bytes = write_snapshot(original);
    const auto read = read_snapshot(bytes);
    for (const auto& problem : read.problems) std::cerr << "  " << problem << '\n';
    check(read.ok(), "the written snapshot reads without problems");
    const auto& s = read.snapshot;
    check(s.root && s.complete, "begins with the root and ends with 0x4608");
    check(s.time && *s.time == 57041.73f, "time");
    check(s.junctions.size() == 2 && s.junctions[1].node() == 6 && s.junctions[1].lock == 1, "junctions");
    check(s.signals.size() == 2 && s.signals[1].item == 658 && s.signals[1].semaphore == 3 && s.signals[1].speed == 11.9f,
          "signal heads");
    check(s.substations.size() == 2 && s.substations[1].voltage == 10500.0f, "substations");
    check(s.phases.size() == 2 && s.phases[0].voltages.empty() && s.phases[1].voltages.size() == 2, "phase voltages");
    check(s.sections.size() == 1 && s.sections[0].source == -2, "section sources");
    check(s.pieces.size() == 1 && s.pieces[0].node == 1592 && s.pieces[0].source == -1, "piece supplies");
    check(s.trains.size() == 1, "one train");
    if (!s.trains.empty()) {
        const auto& t = s.trains.front();
        check(t.cars.size() == 2 && t.cars[0].file == u"tsrloco_vl80k-125\\vl80k-125a.eng", "car file names");
        check(t.cars[0].handbrake && t.cars[0].max_handbrake && !t.cars[1].handbrake, "optional handbrake fields");
        check(t.cars[1].flipped() && !t.cars[0].flipped(), "flipped flag");
        check(t.pos && t.pos->node == 1482 && !t.pos->forward() && t.pos->cars.size() == 2, "position");
        check(t.stands && t.mine() && t.assign->number == 266, "standing, assigned");
        check(t.names && (*t.names)[0] == u"ВЛ80к" && (*t.names)[1].empty(), "names");
        check(t.brakes && (*t.brakes)[1] == 9.0f, "brakes");
        check(t.route_left && t.route_left->first == 128.11f, "route left");
        check(t.cargo.size() == 1, "cargo kept");
        // The rear end of the snapshot to the front of car 0: 24.35 + 16 / 2.
        check(std::abs(front_distance(t) - 32.35) < 1e-4, "front distance from the rear end");
    }
    check(s.players.size() == 1 && s.players[0].name_utf8() == "Player", "player record");
    check(s.other.size() == 1 && s.other[0].id == 0x464C, "unknown packages kept");
    check(write_snapshot(s) == bytes, "writes back byte for byte");
}

void broken_snapshot() {
    const auto bytes = write_snapshot(sample());
    // A position for a train the snapshot has not got.
    WireWriter w;
    w.bytes(bytes);
    w.begin(id(Package::train_pos));
    w.u32(99);
    w.f32(0.0f);
    w.f32(0.0f);
    w.u32(1);
    w.f32(0.0f);
    w.u8(0);
    w.u32(0);
    w.end();
    const auto read = read_snapshot(w.data());
    check(read.problems.size() == 1 && read.snapshot.other.size() == 2, "a stray position is a problem and kept");
}

void play_packages() {
    WireWriter w;
    w.u32(4);
    w.f32(1.5f);
    w.f32(-0.2f);
    w.u32(1482);
    w.f32(41.26f);
    w.u8(1);
    w.u32(1);
    w.begin(id(Package::car_pos));
    w.f64(8.15);
    w.f32(1.5f);
    w.f32(-0.2f);
    w.end();
    const auto pos = decode_train_pos(w.data());
    check(pos && pos->train == 4 && pos->pos.node == 1482 && !pos->pos.forward() && pos->pos.cars.size() == 1,
          "a train position in play");
    // 0x4605 as the live capture had it: train 4, PLAYER, passenger, 266, "Включен".
    const Bytes info_bytes{4, 0, 0, 0, 1, 0, 1, 0, 0x0a, 1, 0, 0, 1, 0, 0, 0, 0};
    const auto info = decode_train_info(info_bytes);
    check(info && info->train == 4 && info->kind == 1 && info->subtype == 1 && info->number == 266 && info->state == 1,
          "train info");
    const Bytes remove_bytes{4, 0, 0, 0, 0};
    const auto remove = decode_train_remove(remove_bytes);
    check(remove && remove->train == 4 && remove->remove == 0, "taken off the track");
    WireWriter m;
    m.u32(6);
    for (const auto unit : std::u16string(u"Привет")) m.u16(static_cast<std::uint16_t>(unit));
    m.u16(0);
    const auto message = decode_message(m.data());
    check(message && *message == u"Привет", "a dispatcher's message");
    const Bytes pause_bytes{1};
    check(decode_pause(pause_bytes) == true, "pause");
    check(!decode_time(Bytes{1, 2, 3}), "a short time does not parse");

    // A light and a car's look as an rts1.exe sent them (live capture).
    const Bytes light_bytes{0x02, 0, 0, 0, 0, 0, 0, 0, 0x01, 0, 0, 0, 0x01, 0, 0, 0xc8, 0x42, 0xff, 0xff, 0xff, 0x50, 0, 0, 0,
                            0x80, 0xcd, 0xcc, 0x8c, 0x40, 0xcd, 0xcc, 0xbe, 0x41};
    const auto light = decode_car_light(light_bytes);
    check(light && light->train == 2 && light->car == 0 && light->light == 1 && light->lit, "a car light");
    const Bytes look_bytes{0x02, 0, 0, 0, 0, 0, 0, 0, 0x01, 0x0e, 0xff, 0x03, 0, 0, 0, 0, 0, 0, 0x01, 0};
    const auto look = decode_car_state(look_bytes);
    check(look && look->train == 2 && look->kind == 1 && look->flags == 0x0003ff0e && look->pantographs == 1 &&
              !look->running,
          "a car's look: pantograph 1 up");
    const auto request = encode_state_request(2, 3);
    check(request == Bytes({2, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}), "the look request as rts1.exe sends it");
    PlayerPosition at;
    at.tile_x = -4549;
    at.tile_z = 14591;
    at.x = -765.08f;
    const auto place = encode_player_pos(at);
    check(place.size() == 44 && place[12] == 0x3b && place[13] == 0xee && place[14] == 0xff && place[15] == 0x38,
          "a player's place: 44 bytes, the tile at 12");
    // In a train: its id second, the first field 0 (rts1.exe driving: 0, 2, 0).
    at.train = 2;
    const auto inside = encode_player_pos(at);
    check(inside[0] == 0 && inside[4] == 2, "a player's place: the train he is in is the second field");

    // Our own train out and back in.
    TrainPos own;
    own.speed = 12.5f;
    own.node = 1585;
    own.offset = 750.44f;
    own.direction = 0;
    own.cars = {{9.85, 12.5f, 0.2f}};
    const auto own_bytes = encode_train_pos(2, own);
    const auto own_back = decode_train_pos(own_bytes);
    check(own_back && own_back->train == 2 && own_back->pos.node == 1585 && own_back->pos.cars.size() == 1 &&
              own_back->pos.cars[0].offset == 9.85,
          "our train's position reads back");
    CarLightState lamp;
    lamp.train = 2;
    lamp.light = 7;
    lamp.lit = true;
    lamp.radius = 0.95f;
    lamp.colour = 0xa0ffffffu;
    const auto lamp_bytes = encode_car_light(lamp);
    const auto lamp_back = decode_car_light(lamp_bytes);
    check(lamp_bytes.size() == 33 && lamp_back && lamp_back->light == 7 && lamp_back->lit, "our light: 33 bytes as RTS's");
    CarLook ours;
    ours.train = 2;
    ours.kind = 1;
    ours.pantographs = 2;
    const auto ours_bytes = encode_car_state(ours);
    const auto ours_back = decode_car_state(ours_bytes);
    check(ours_bytes.size() == 20 && ours_back && ours_back->pantographs == 2 && ours_back->kind == 1,
          "our car's look: 20 bytes as RTS's");
    check(encode_train_id(2) == Bytes({2, 0, 0, 0}), "train_stands");
    {
        // 0x4636 as the live capture's VL80 (train 4, two sections, the first
        // off): 87 bytes, one 0x4638 of 77 (2026-11-05).
        Derail d;
        d.train = 4;
        d.derailed = {1, 0};
        DerailedCar c;
        c.car = 0;
        c.heading = {-0.420f, 0.0f, -0.908f};
        c.position = {-917.887f, 1.225f, 569.601f};
        c.tip_rest = 1.313f;
        c.tip_third = 0.919f;
        c.weight = 802665.3f;
        d.cars.push_back(c);
        const auto body = encode_derail(d);
        check(body.size() == 87, "derail: the capture's length");
        WireReader r(body);
        const auto train = r.u32();
        const auto cars = r.u32();
        const auto first = r.u8();
        const auto second = r.u8();
        check(train == 4 && cars == 2 && first == 1 && second == 0, "derail: train, cars, flags");
        const auto block = r.frame();
        check(r.ok() && block.id == id(Package::derailed_car) && block.body.size() == 71, "derail: one 0x4638 of 77 bytes");
        WireReader b(block.body);
        const auto car = b.u32();
        const float hx = b.f32(), hy = b.f32(), hz = b.f32();
        const float zero = b.f32(), x = b.f32(), y = b.f32(), z = b.f32();
        const float tip = b.f32(), rest = b.f32(), third = b.f32();
        b.f32();
        b.f32();
        const float weight = b.f32();
        check(car == 0 && hx == -0.420f && hy == 0.0f && hz == -0.908f && zero == 0.0f && x == -917.887f && y == 1.225f && z == 569.601f,
              "derail: car, heading, place");
        check(tip == 0.0f && rest == 1.313f && third == 0.919f && weight == 802665.3f, "derail: rolls and weight");
    }
    // A sound trigger as rts1.exe sent it (the ED9M, car 1, code 45).
    const Bytes trigger_bytes{3, 0, 0, 0, 1, 0, 0, 0, 3, 0, 1, 0, 45, 0, 0, 0, 0, 0, 0, 0};
    const auto trigger = decode_sound_trigger(trigger_bytes);
    check(trigger && trigger->train == 3 && trigger->car == 1 && trigger->slot == 3 && trigger->code == 45,
          "sound_trigger: train, car, slot 3, code");
    check(trigger && encode_sound_trigger(*trigger) == trigger_bytes, "sound_trigger: written back the same");
    SoundValues values;
    values.train = 2;
    values.car = 0;
    values.vars[2] = 0.03f;
    values.travelled = 12.5f;
    values.volume = 0.7f;
    const auto values_bytes = encode_sound_values(values);
    const auto values_back = decode_sound_values(values_bytes);
    // A substation's load as rts1.exe sent it (substation 3, phase 1).
    SubstationLoadReport load;
    load.substation = 3;
    load.phase = 1;
    std::memcpy(&load.energy, "\x7e\x34\x27\x42", 4);
    std::memcpy(&load.window, "\x25\x06\x01\x40", 4);
    check(encode_substation_load(load) == Bytes({3, 0, 0, 0, 1, 0, 0x7e, 0x34, 0x27, 0x42, 0x25, 0x06, 0x01, 0x40}),
          "substation_load: 14 bytes as rts1.exe sends them");
    // A car sound's whole state as the capture has it: a looping stream
    // (its first trigger, + 1) and a quiet one.
    SoundState sound;
    sound.values.train = 2;
    sound.values.volume = 0.7f;
    SoundStreamState looping;
    looping.current = 1;
    looping.triggers = {1, 0};
    SoundStreamState quiet;
    quiet.volume = 0.7f;
    quiet.triggers = {0, 0, 0};
    sound.streams = {looping, quiet};
    const auto sound_bytes = encode_sound_state(sound);
    const auto sound_back = decode_sound_state(sound_bytes);
    check(sound_bytes.size() == 54 + 46 + 50 && sound_bytes[50] == 2 && sound_bytes[54] == 0x3B && sound_bytes[55] == 0x46,
          "sound_state: the values, the stream count at 50, a 0x463B per stream from 54 (as rts1.exe)");
    check(sound_back && sound_back->streams.size() == 2 && sound_back->streams[0].current == 1 &&
              sound_back->streams[1].triggers.size() == 3 && sound_back->values.volume == 0.7f,
          "sound_state: read back");

    // Couplings and cuts as the live capture has them.
    check(encode_couple({2, 4, 0, 1}) == Bytes({2, 0, 0, 0, 4, 0, 0, 0, 0, 1}), "couple: A, B, the two ends");
    const auto cut_back = decode_uncouple(Bytes({2, 0, 0, 0, 1, 0, 0, 0, 0x94, 0x87, 0x01, 0x00, 0}));
    check(cut_back && cut_back->train == 2 && cut_back->car == 1 && cut_back->part == 100244 && cut_back->side == 0,
          "uncouple: train, car, the local id of the part, side");
    const auto renamed = decode_train_id_change(Bytes({0x94, 0x87, 0x01, 0x00, 1, 0, 0, 0}));
    check(renamed && renamed->first == 100244 && renamed->second == 1, "train_id: the local id becomes the server's");
    const auto car = [](const std::uint32_t uid, const std::uint32_t flags = 0) {
        TrainCar c;
        c.uid = uid;
        c.flags = flags;
        return c;
    };
    const std::vector<TrainCar> engine{car(1)}, wagons{car(10), car(11), car(12)};
    const auto uids = [](const std::vector<TrainCar>& cars) {
        std::vector<std::uint32_t> out;
        for (const auto& c : cars) out.push_back(c.uid);
        return out;
    };
    check(uids(coupled_cars(engine, wagons, 0, 1)) == std::vector<std::uint32_t>{1, 10, 11, 12},
          "A's rear to B's front: A, then B in order (the capture's 9 and 19 cars)");
    const auto turned = coupled_cars(engine, wagons, 0, 0);
    check(uids(turned) == std::vector<std::uint32_t>{1, 12, 11, 10} && turned[1].flipped() && !turned[0].flipped(),
          "rear to rear: B turned, its cars flipped");
    check(uids(coupled_cars(engine, wagons, 1, 0)) == std::vector<std::uint32_t>{10, 11, 12, 1}, "A's front to B's rear: B ahead");
    const auto [stay, part] = cut_cars(coupled_cars(engine, wagons, 0, 1), 1, 0);
    check(uids(stay) == std::vector<std::uint32_t>{1} && uids(part) == std::vector<std::uint32_t>{10, 11, 12},
          "cut before car 1, side 0: the part is the cars from it on (the capture's 18-car part)");
    check(values_bytes.size() == 50 && values_back && values_back->slot == 3 && values_back->vars[2] == 0.03f &&
              values_back->travelled == 12.5f && values_back->volume == 0.7f,
          "sound_values: 50 bytes as RTS's");
}

// A fake RTS server on the loopback: the login and its reply, an
// assignment, the snapshot on request, then it hangs up.
void connection_loopback() {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    struct Cleanup {
        ~Cleanup() { WSACleanup(); }
    } cleanup;
#endif
    TestSocket listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in where{};
    where.sin_family = AF_INET;
    where.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    where.sin_port = 0;
    if (::bind(listener, reinterpret_cast<sockaddr*>(&where), sizeof where) != 0 || ::listen(listener, 1) != 0) {
        check(false, "a loopback listener");
        close_test_socket(listener);
        return;
    }
    socklen_t size = sizeof where;
    ::getsockname(listener, reinterpret_cast<sockaddr*>(&where), &size);
    const auto port = ntohs(where.sin_port);

    bool login_ok = false;
    bool asked = false;
    std::thread server([&] {
        const auto peer = ::accept(listener, nullptr, nullptr);
        const auto read = [&](std::uint8_t* out, int n) {
            while (n > 0) {
                const auto got = ::recv(peer, reinterpret_cast<char*>(out), n, 0);
                if (got <= 0) return false;
                out += got;
                n -= got;
            }
            return true;
        };
        const auto write = [&](const Bytes& bytes) {
            ::send(peer, reinterpret_cast<const char*>(bytes.data()), static_cast<int>(bytes.size()), 0);
        };
        std::uint8_t head[6];
        if (read(head, 6)) {
            const auto length = head[2] | (head[3] << 8);
            Bytes body(static_cast<std::size_t>(length - 6));
            read(body.data(), static_cast<int>(body.size()));
            WireReader r(body);
            login_ok = head[0] == 0x00 && head[1] == 0x46 && length == 12 + 2 * 4 && r.u16() == 101 && r.text_u16() == u"Test";
        }
        // The reply has no length field.
        WireWriter reply;
        reply.u16(0x4600);
        reply.u16(101);
        reply.text_u16(u"Маршрут: Test");
        reply.u8(1);
        reply.u8(0);
        reply.text_u16(u"testroute");
        for (std::uint32_t i = 0; i < 4; ++i) reply.u32(i + 1);
        write(reply.data());
        WireWriter assign;
        assign.begin(id(Package::train_assign));
        assign.u32(3);
        assign.u8(1);
        assign.u32(101);
        assign.u16(0);
        assign.u16(1);
        assign.end();
        write(assign.data());
        if (read(head, 6)) asked = head[0] == 0x08 && head[1] == 0x46;
        Snapshot s;
        s.root = true;
        s.complete = true;
        s.time = 3600.0f;
        s.junctions = {{3, 1, 0}};
        write(write_snapshot(s));
        close_test_socket(peer);
    });

    RtsConnection connection;
    // RTS's protocol alone: this stand-in server speaks only it.
    const auto login = connection.connect("127.0.0.1:" + std::to_string(port), u"Test", 5000, false, {}, Protocol::rts);
    check(login.ok() && login.reply->route == u"testroute" && login.reply->description == u"Маршрут: Test" &&
              login.reply->season == 1 && login.reply->counts[3] == 4,
          "the login reply without a length field");
    std::vector<ReceivedPackage> got;
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    bool sent = false;
    while (std::chrono::steady_clock::now() < until) {
        for (auto& p : connection.receive()) {
            if (p.id == id(Package::train_assign) && !sent) sent = connection.send(id(Package::snapshot), {});
            got.push_back(std::move(p));
        }
        if (!got.empty() && got.back().id == id(Package::server_down)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    server.join();
    close_test_socket(listener);
    check(login_ok, "the login as RTS sends it: version 101, the nick");
    check(asked, "the snapshot asked for after the assignment");
    // assign, root, time, junctions, end, then the hang-up.
    check(got.size() == 6 && got[0].id == 0x4601 && got[1].id == 0x4600 && got[2].id == 0x460D && got[4].id == 0x4608 &&
              got[5].id == id(Package::server_down),
          "packages in order, then server_down when the server hangs up");
    check(!connection.connected(), "not connected after the hang-up");
    const auto bad = RtsConnection().connect("127.0.0.1:1", u"Test", 1000);
    check(!bad.ok() && !bad.error.empty(), "no server: an error");
    check(parse_address("host") && parse_address("host")->port == 800 && parse_address("1.2.3.4:7800")->port == 7800 &&
              !parse_address("host:x"),
          "addresses");
}

// The login's fallback (2026-12-20): RTS's login only on a server's own
// "RTS's protocol alone" (0x4704); a server that says nothing to the
// opening is tried once more and said as such, never taken for RTS's
// (the event: a v2 server then refused that login as "another version");
// RTS's login on a v2 server said as that.
void protocol_fallback() {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    struct Cleanup {
        ~Cleanup() { WSACleanup(); }
    } cleanup;
#endif
    // `mode`: 0 silent to everything; 1 an RTS-only server (0x4704 to the
    // opening, 0x4705 to the login); 2 a v2 server (its opening back, 0x4705
    // to RTS's login).
    const auto run = [&](const int mode, const Protocol protocol, int& accepted, bool& rts_login) {
        TestSocket listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in where{};
        where.sin_family = AF_INET;
        where.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (::bind(listener, reinterpret_cast<sockaddr*>(&where), sizeof where) != 0 || ::listen(listener, 4) != 0) {
            close_test_socket(listener);
            return LoginResult{};
        }
        socklen_t size = sizeof where;
        ::getsockname(listener, reinterpret_cast<sockaddr*>(&where), &size);
        const auto port = ntohs(where.sin_port);
        std::atomic<bool> stop = false;
        std::thread server([&] {
            std::vector<TestSocket> open;
            while (!stop) {
                fd_set set;
                FD_ZERO(&set);
                FD_SET(listener, &set);
                timeval wait{0, 50000};
                if (::select(static_cast<int>(listener + 1), &set, nullptr, nullptr, &wait) <= 0) continue;
                const auto peer = ::accept(listener, nullptr, nullptr);
                ++accepted;
                std::uint8_t head[6]{};
                int got = 0;
                while (got < 6) {
                    const auto n = ::recv(peer, reinterpret_cast<char*>(head) + got, 6 - got, 0);
                    if (n <= 0) break;
                    got += n;
                }
                const bool opening = got == 6 && head[0] == 0x6F && head[1] == 0x52;
                const bool login = got == 6 && head[0] == 0x00 && head[1] == 0x46;
                rts_login = rts_login || login;
                if (mode == 0) {
                    open.push_back(peer); // says nothing, keeps it open
                    continue;
                }
                if (opening) {
                    std::uint8_t rest[8];
                    ::recv(peer, reinterpret_cast<char*>(rest), 8, 0);
                    if (mode == 1) {
                        const std::uint8_t refusal[2] = {0x04, 0x47};
                        ::send(peer, reinterpret_cast<const char*>(refusal), 2, 0);
                    } else {
                        const std::uint8_t back[14] = {0x6F, 0x52, 0x0E, 0x00, 0x00, 0x00, 'o', 'p', 'e', 'n', 'R', 'T', 'S', 0x02};
                        ::send(peer, reinterpret_cast<const char*>(back), 14, 0);
                    }
                } else if (login) {
                    const std::uint8_t version[2] = {0x05, 0x47};
                    ::send(peer, reinterpret_cast<const char*>(version), 2, 0);
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                close_test_socket(peer);
            }
            for (const auto s : open) close_test_socket(s);
        });
        // The silent one is waited out; the others answer, late on a busy machine.
        const auto result = RtsConnection().connect("127.0.0.1:" + std::to_string(port), u"Test", mode == 0 ? 400 : 5000, false, {}, protocol);
        stop = true;
        server.join();
        close_test_socket(listener);
        return result;
    };
    int accepted = 0;
    bool rts_login = false;
    const auto silent = run(0, Protocol::automatic, accepted, rts_login);
    check(!silent.ok() && silent.no_answer && silent.refused == 0 && !rts_login && accepted == 2,
          "fallback: no answer to the opening: tried twice, said as no answer, no RTS login (" + std::to_string(accepted) + ")");
    accepted = 0;
    rts_login = false;
    const auto old = run(1, Protocol::automatic, accepted, rts_login);
    check(!old.ok() && !old.no_answer && rts_login && old.refused == 0x4705 && !old.rts_on_v2,
          "fallback: an RTS-only server's 0x4704: RTS's login (refused here as another version)");
    accepted = 0;
    rts_login = false;
    const auto v2_server = run(2, Protocol::rts, accepted, rts_login);
    check(!v2_server.ok() && rts_login && v2_server.refused == 0x4705 && v2_server.rts_on_v2,
          "fallback: RTS's login refused by a v2 server: said as that");
}

// openRTS's own packages: players and helpers (docs/net.md).
void helper_packages() {
    check(decode_openrts_hello(encode_openrts_hello()) == openrts_features, "openrts_hello round trip");
    // The route's build hash (docs/editor.md, 2.4), with and without the
    // Discord part before it; an older answer has none.
    {
        const RouteHash hash{0x0123456789abcdefull, 0xfedcba9876543210ull};
        const OpenrtsDiscord discord{.address = u"host:1", .players = 3, .places = 8};
        const auto both = encode_openrts_hello(openrts_features, true, discord, hash);
        const auto alone = encode_openrts_hello(openrts_features, false, std::nullopt, hash);
        check(openrts_hello_route_hash(both) == hash && openrts_hello_discord(both) == discord && openrts_hello_storm(both),
              "openrts_hello: the route hash after the Discord part");
        check(openrts_hello_route_hash(alone) == hash && !openrts_hello_discord(alone), "openrts_hello: the route hash alone");
        check(!openrts_hello_route_hash(encode_openrts_hello(openrts_features, false, discord)) && !openrts_hello_route_hash(encode_openrts_hello()),
              "openrts_hello: no route hash");
    }
    const HelperNote note{.kind = HelperKind::helping, .train = 7, .user = 3, .value = static_cast<std::uint8_t>(HelperState::helping),
                          .nick = u"Машинист"};
    const auto back = decode_helper_note(encode_helper_note(note));
    check(back && back->kind == HelperKind::helping && back->train == 7 && back->user == 3 && back->value == 2 && back->nick == u"Машинист",
          "helper note round trip");
    check(encode_helper_note(note).size() == 1 + 4 + 4 + 1 + 4 + 2 * 9 && back->seat == 0, "no seat: as before (older readers)");
    auto owner = note;
    owner.value = static_cast<std::uint8_t>(HelperState::owner);
    owner.seat = (102u << 18) | 1u;
    const auto owner_back = decode_helper_note(encode_helper_note(owner));
    check(owner_back && owner_back->value == 5 && owner_back->seat == owner.seat && owner_back->nick == u"Машинист",
          "an owner's note with his seat round trip");
    auto bad = encode_helper_note(note);
    bad[0] = 9;
    check(!decode_helper_note(bad), "a helper note of no kind is refused");
    const HelperCab cab{.train = 7, .car = 1, .packed = {1, 2, 3, 4, 5}};
    const auto cab_back = decode_helper_cab(encode_helper_cab(cab));
    check(cab_back && cab_back->train == 7 && cab_back->car == 1 && cab_back->packed == cab.packed, "helper cab round trip");
    const HelperInput input{.kind = HelperInputKind::drag, .train = 7, .car = 0, .id = 12, .state = 0, .delta = -0.5f, .release = true};
    const auto input_back = decode_helper_input(encode_helper_input(input));
    check(input_back && input_back->kind == HelperInputKind::drag && input_back->id == 12 && input_back->delta == -0.5f && input_back->release,
          "helper input round trip");
    // player_pos as a server relays it: id, the 40 bytes after the first
    // field, the name (padded).
    WireWriter w;
    w.u32(5);
    w.u32(7);
    w.u32(0);
    w.i16(-4831);
    w.i16(15012);
    w.f32(10.0f);
    w.f32(20.0f);
    w.f32(-30.0f);
    for (int i = 0; i < 4; ++i) w.f32(0.0f);
    for (const char16_t c : std::u16string(u"смиле")) w.u16(c);
    for (int i = 0; i < 37; ++i) w.u16(0);
    const auto other = decode_other_player(w.data());
    check(other && other->user == 5 && other->train == 7 && other->tile_x == -4831 && other->tile_z == 15012 && other->z == -30.0f &&
              other->nick == u"смиле",
          "a relayed player_pos: id, train, place, name");
}

void content(const std::filesystem::path& root) {
    const auto file = root / "RTS" / "multdata";
    if (!std::filesystem::exists(file)) {
        std::cout << "no " << file.string() << ": skipped\n";
        return;
    }
    std::ifstream in(file, std::ios::binary);
    const Bytes bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const auto read = read_snapshot(bytes);
    for (const auto& problem : read.problems) std::cerr << "  " << problem << '\n';
    check(read.ok(), "multdata reads without problems");
    check(read.snapshot.complete && read.snapshot.time.has_value(), "multdata is a whole snapshot");
    check(!read.snapshot.junctions.empty() && !read.snapshot.signals.empty(), "multdata has junctions and signals");
    check(write_snapshot(read.snapshot) == bytes, "multdata writes back byte for byte");
    std::cout << "multdata: " << read.snapshot.junctions.size() << " junctions, " << read.snapshot.signals.size()
              << " signal heads, " << read.snapshot.trains.size() << " trains\n";
}

} // namespace

void car_cargo_round_trip() {
    OpenrtsCarCargo cargo{.train = 7, .car = 3};
    cargo.loads.push_back({.cargo = 10, .area = 1, .volume = 30.5f, .mass = 45750.0f});
    cargo.loads.push_back({.cargo = 304, .object = "Container1_1", .area = 0, .volume = 88.0f, .mass = 5000.0f, .count = 2,
                           .position = {0.0f, 1.3f, 6.2f}, .extent = {2.6f, 2.8f, 12.1f}});
    const auto body = encode_openrts_car_cargo(cargo);
    WireReader head(body);
    check(head.u32() == 7 && head.u32() == 3, "car_cargo: the server's train and car first");
    const auto back = decode_openrts_car_cargo(body);
    check(back && back->loads.size() == 2 && back->loads[1].object == "Container1_1" && back->loads[1].count == 2
              && std::abs(back->loads[1].position[2] - 6.2f) < 1e-4f && std::abs(back->loads[0].volume - 30.5f) < 1e-4f,
          "car_cargo: openRTS's loads back");
    WireWriter rts;
    rts.u32(7);
    rts.u32(3);
    rts.u16(4);
    check(!decode_openrts_car_cargo(rts.take()), "car_cargo: RTS's own body is not openRTS's");
    // The pickup it was worked at, with the file's own cargo before it or without.
    for (const bool own : {false, true}) {
        OpenrtsCarCargo worked{.train = 7, .car = 3};
        if (own) worked.own = OpenrtsCarCargo::Own{.cargo = 10, .volume = 1.0f, .mass = 1000.0f, .whole = 60000.0f};
        check(!decode_openrts_car_cargo(encode_openrts_car_cargo(worked))->pickup, "car_cargo: no pickup said");
        worked.pickup = OpenrtsCarCargo::Pickup{.tile_x = -6151, .tile_z = 14890, .uid = 1368};
        const auto read = decode_openrts_car_cargo(encode_openrts_car_cargo(worked));
        check(read && read->pickup && read->pickup->tile_x == -6151 && read->pickup->tile_z == 14890 && read->pickup->uid == 1368 && read->own.has_value() == own
                  && (!own || read->own->whole == 60000.0f),
              "car_cargo: the pickup it was worked at");
    }

    // Kept with records through cuts and couplings (2026-12-12).
    const auto at = [](const std::vector<Bytes>& bodies, const std::uint32_t car) -> std::optional<OpenrtsCarCargo> {
        for (const auto& b : bodies)
            if (const auto c = decode_openrts_car_cargo(b); c && c->car == car) return c;
        return std::nullopt;
    };
    const auto loaded = [&](const std::uint32_t train, const std::uint32_t car, const float mass) {
        OpenrtsCarCargo c{.train = train, .car = car};
        c.loads.push_back({.cargo = 10, .area = 1, .volume = 1.0f, .mass = mass});
        return encode_openrts_car_cargo(c);
    };
    // Train 7 of 4 cars, cars 1 and 3 loaded; cut before car 2.
    const std::vector<Bytes> four{loaded(7, 1, 100.0f), loaded(7, 3, 300.0f)};
    {
        const auto [stay, part] = cut_cargo(four, 7, 2, 0, 9);
        const auto s1 = at(stay, 1);
        const auto p1 = at(part, 1);
        check(stay.size() == 1 && part.size() == 1 && s1 && s1->train == 7 && p1 && p1->train == 9 && std::abs(p1->loads[0].mass - 300.0f) < 1e-3f,
              "cut_cargo side 0: car 3 is the part's car 1");
    }
    {
        const auto [stay, part] = cut_cargo(four, 7, 2, 1, 9);
        const auto s1 = at(stay, 1);
        const auto p1 = at(part, 1);
        check(s1 && s1->train == 7 && std::abs(s1->loads[0].mass - 300.0f) < 1e-3f && p1 && p1->train == 9 && std::abs(p1->loads[0].mass - 100.0f) < 1e-3f,
              "cut_cargo side 1: the part the cars before the cut, the rest from 0");
    }
    // B (3 cars, car 0 loaded) ahead of A (2 cars, car 1 loaded), B turned
    // (front to front): B's car 0 is the train's car 2, A's car 1 its car 4.
    {
        const auto joined = coupled_cargo({loaded(4, 1, 11.0f)}, 4, 2, {loaded(5, 0, 22.0f)}, 3, 1, 1);
        const auto c2 = at(joined, 2);
        const auto c4 = at(joined, 4);
        check(joined.size() == 2 && c2 && c2->train == 4 && std::abs(c2->loads[0].mass - 22.0f) < 1e-3f && c4 &&
                  std::abs(c4->loads[0].mass - 11.0f) < 1e-3f,
              "coupled_cargo: B turned ahead of A");
        const auto behind = coupled_cargo({loaded(4, 1, 11.0f)}, 4, 2, {loaded(5, 0, 22.0f)}, 3, 0, 1);
        const auto b2 = at(behind, 2);
        check(b2 && std::abs(b2->loads[0].mass - 22.0f) < 1e-3f && at(behind, 1), "coupled_cargo: B behind A's rear");
    }
    const auto renamed = renamed_cargo(four, 12);
    check(at(renamed, 3) && at(renamed, 3)->train == 12, "renamed_cargo: keyed to the new id");
}

// The chat and the voice (net/voice.hpp, 2026-12-06).
void chat_and_voice() {
    const ChatMessage m{.kind = ChatKind::personal, .dispatcher = true, .from = u"ДСП", .to = u"Машинист", .text = u"Приём, 2104"};
    check(decode_chat(encode_chat(m)) == m, "chat round trip");
    ChatMessage longer{.text = std::u16string(1000, u'я')};
    const auto cut = decode_chat(encode_chat(longer));
    check(cut && cut->text.size() == chat_longest, "a chat line cut to its longest");
    auto broken = encode_chat(m);
    broken[0] = 9;
    check(!decode_chat(broken) && !decode_chat(Bytes{1}), "a broken chat line: none");
    const VoiceFrame f{.speaker = 7, .sequence = 65535, .last = true, .dispatcher = true, .nick = u"Bob", .gain = 1.0f, .signal = 0.0f,
                       .distance = 5680, .opus = Bytes{1, 2, 3, 250}};
    check(decode_voice(encode_voice(f)) == f, "voice round trip (the distance too)");
    check(decode_voice(encode_voice({}))->distance == voice_no_distance, "voice: no distance told");
    check(!decode_voice(encode_voice(f))->selector && decode_voice(encode_voice({.selector = true}))->selector, "voice: the selector's mark (bit 4)");
    const auto half = decode_voice(encode_voice({.gain = 0.5f, .signal = 0.25f}));
    check(half && std::abs(half->gain - 0.5f) < 0.003f && std::abs(half->signal - 0.25f) < 0.003f && half->opus.empty(),
          "voice levels in a byte");
    auto short_voice = encode_voice(f);
    short_voice.pop_back();
    check(!decode_voice(short_voice), "a voice frame cut short: none");
    // Revision 6 (2026-12-27): the talk's number, the frames before it again.
    auto repeated = f;
    repeated.talk = std::uint8_t{200};
    repeated.repeats = {{2, Bytes{9, 9}}, {1, Bytes{8}}};
    const auto longer_voice = encode_voice(repeated);
    check(decode_voice(longer_voice) == repeated, "voice with its talk's number and two repeats: round trip");
    check(longer_voice.size() > encode_voice(f).size() && std::equal(longer_voice.begin(), longer_voice.begin() + static_cast<std::ptrdiff_t>(encode_voice(f).size()), encode_voice(f).begin()),
          "the older form first, the rest after it (an older openRTS reads no further)");
    bool cut_refused = true;
    for (std::size_t n = encode_voice(f).size() + 1; n < longer_voice.size(); ++n) cut_refused = cut_refused && !decode_voice(ByteView(longer_voice.data(), n));
    check(cut_refused, "the repeats cut short: none");
    const auto nearer = decode_voice(encode_voice(repeated, longer_voice.size() - 1));
    check(nearer && nearer->repeats.size() == 1 && nearer->repeats[0].back == 1, "too long: the older repeat left out");
    // The hello's word on the way back (net/datagram.hpp).
    DatagramPath path;
    const auto hello = [&](const Bytes& bytes, const double now) { path.came(*read_datagram(bytes), now); };
    check(!path.open(0.0), "UDP: nothing came, not open");
    hello(make_datagram(DatagramKind::hello, 5), 1.0);
    check(path.open(3.9) && !path.open(4.1), "an older openRTS's hello: open for 3 s, as before");
    hello(make_hello(5, false), 5.0);
    check(!path.open(5.0), "a hello that hears nothing: not open");
    hello(make_datagram(DatagramKind::package, 5), 5.1);
    check(!path.open(5.1), "... nor by a package after it");
    hello(make_hello(5, true), 5.2);
    check(path.open(5.2), "a hello that hears: open");
    // A dispatcher's radio zone (2026-12-12): circles round trip, their
    // radius kept within its bounds; a place in one, across a tile's edge.
    const RadioZone zone{.circles = {{.tile_x = -3, .tile_z = 7, .x = 2000.0f, .z = 100.0f, .radius = 3000.0f},
                                     {.tile_x = 1, .tile_z = 1, .x = 5.0f, .z = 5.0f, .radius = 1.0f}}};
    const auto zone_back = decode_radio_zone(encode_radio_zone(zone));
    check(zone_back && zone_back->circles.size() == 2 && zone_back->circles[0] == zone.circles[0] &&
              zone_back->circles[1].radius == radio_zone_smallest,
          "radio zone round trip, the radius at least 100 m");
    const std::vector<DispatcherZone> zones{{.nick = u"ДСП Лозовая", .zone = zone}, {.nick = u"ДНЦ"}};
    const auto zones_back = decode_radio_zones(encode_radio_zones(zones));
    check(zones_back && zones_back->size() == 2 && (*zones_back)[0].nick == u"ДСП Лозовая" && (*zones_back)[1].zone.circles.empty(),
          "the dispatchers' radio zones round trip");
    check(in_radio_zone(zone, -2, 7, 500.0, 100.0) && !in_radio_zone(zone, 0, 7, 100.0, 100.0) && in_radio_zone({}, 99, 99, 0.0, 0.0),
          "radio zone: a place 548 m off within 3 km, 4244 m off not, no circles everywhere");
    check(!decode_radio_zone(Bytes{17}) && !decode_radio_zone(Bytes{1, 0}), "a broken radio zone: none");
    // Rectangles (2026-12-21): turned, beside the circles; a place in one by
    // its length and width along its angle, across a tile's edge too.
    const RadioRectangle along_x{.tile_x = 0, .tile_z = 0, .x = 1000.0f, .z = 0.0f, .length = 4000.0f, .width = 400.0f, .angle = 0.0f};
    check(in_radio_rectangle(along_x, 1, 0, 900.0, 150.0) && !in_radio_rectangle(along_x, 1, 0, 900.0, 250.0) &&
              !in_radio_rectangle(along_x, 1, 0, 1100.0, 0.0) && in_radio_rectangle(along_x, -1, 0, 1100.0, -199.0),
          "a level rectangle: 1900 m along and 150 m across in, 250 m across or 2100 m along out");
    // Turned 30 degrees: a point 1500 m along its length and 100 m to its left.
    const RadioRectangle turned{.tile_x = 2, .tile_z = -1, .x = 0.0f, .z = 0.0f, .length = 3200.0f, .width = 300.0f, .angle = 30.0f};
    const double c30 = std::cos(30.0 * 3.14159265358979323846 / 180.0), s30 = std::sin(30.0 * 3.14159265358979323846 / 180.0);
    const auto place_in = [&](const double along, const double across) {
        const double x = along * c30 - across * s30, z = along * s30 + across * c30;
        return in_radio_rectangle(turned, 2, -1, x, z);
    };
    check(place_in(1500.0, 100.0) && place_in(-1590.0, -140.0) && !place_in(1610.0, 0.0) && !place_in(0.0, 160.0) && !place_in(-1500.0, -200.0),
          "a turned rectangle: by its own length and width");
    check(in_radio_zone({.rectangles = {turned}}, 2, -1, 0.0, 0.0) && !in_radio_zone({.rectangles = {turned}}, 0, 0, 0.0, 0.0),
          "a zone of a rectangle alone filters (no circles is not the whole route then)");
    check(radio_angle(-30.0f) == 330.0f && radio_angle(720.0f) == 0.0f && radio_angle(45.0f) == 45.0f, "angles within 0..360");
    {
        const RadioZone both{.circles = {{.tile_x = 1, .tile_z = 2, .x = 10.0f, .z = 20.0f, .radius = 2500.0f}},
                             .rectangles = {turned, {.tile_x = 0, .tile_z = 0, .x = 5.0f, .z = 5.0f, .length = 20000.0f, .width = 50.0f, .angle = -90.0f}}};
        const auto bytes = encode_radio_zone(both);
        const auto back = decode_radio_zone(bytes);
        auto expected = both;
        expected.rectangles[1].width = radio_zone_smallest;
        expected.rectangles[1].angle = 270.0f;
        check(back && *back == expected, "a zone of circles and rectangles round trip, sizes and angle kept in bounds");
        // An older server reads the circles alone (16 bytes each; it leaves
        // the trailing bytes): its own circle and the ones that stand for the
        // rectangles, at most 16, covering every corner and inside point.
        const std::size_t old_count = bytes[0];
        const auto older = decode_radio_zone(ByteView(bytes.data(), 1 + old_count * 16));
        check(older && older->rectangles.empty() && older->circles.size() == old_count && old_count <= radio_zone_circles && old_count > 3 &&
                  older->circles[0] == both.circles[0],
              "an older server's view: the own circle, then circles for the rectangles, 16 at most");
        bool covered = true;
        for (const auto& b : expected.rectangles) {
            const double c = std::cos(b.angle * 3.14159265358979323846 / 180.0), s = std::sin(b.angle * 3.14159265358979323846 / 180.0);
            for (int i = 0; i <= 20; ++i) {
                for (int k = 0; k <= 4; ++k) {
                    const double along = (i / 20.0 - 0.5) * b.length, across = (k / 4.0 - 0.5) * b.width;
                    const double x = b.x + along * c - across * s, z = b.z + along * s + across * c;
                    covered = covered && in_radio_zone(RadioZone{.circles = older->circles}, b.tile_x, b.tile_z, x, z);
                }
            }
        }
        check(covered, "an older server's circles cover the rectangles (corners too)");
        // A zone of 16 circles has no room left: no rectangle goes.
        RadioZone full;
        for (int i = 0; i < 20; ++i) full.circles.push_back({.tile_x = 0, .tile_z = 0, .x = i * 10.0f, .z = 0.0f, .radius = 500.0f});
        full.rectangles.push_back(turned);
        trim_radio_zone(full);
        check(full.circles.size() == 16 && full.rectangles.empty(), "at most 16 shapes, the circles first");
        // A long thin rectangle alone takes all 16 circles, each a piece's.
        const RadioZone strip{.rectangles = {{.length = 32000.0f, .width = 1000.0f}}};
        const auto pieces = radio_rectangle_circles(strip);
        check(pieces.size() == 16 && std::abs(pieces[0].radius - static_cast<float>(std::hypot(1000.0, 500.0) + 1.0)) < 0.5f,
              "a 32 x 1 km strip: 16 circles of 1.12 km");
        // A later version of the extension: its circles taken as they are.
        auto later = bytes;
        later[1 + old_count * 16] = 2;
        const auto as_later = decode_radio_zone(later);
        check(as_later && as_later->circles.size() == old_count && as_later->rectangles.empty(), "an unknown extension: its circles alone");
        auto bad_extension = bytes;
        bad_extension[1 + old_count * 16 + 1] = static_cast<std::uint8_t>(old_count + 1); // more own circles than there are
        check(!decode_radio_zone(bad_extension), "a broken extension: none");
        // The dispatchers' list: the rectangles after it; an older console
        // reads the circles that stand for them; told whether they came.
        bool rectangles = false;
        const std::vector<DispatcherZone> list{{.nick = u"ДСП", .zone = both}, {.nick = u"ДНЦ", .zone = zone}, {.nick = u"Пусто"}};
        const auto list_bytes = encode_radio_zones(list);
        const auto list_back = decode_radio_zones(list_bytes, &rectangles);
        check(list_back && rectangles && list_back->size() == 3 && (*list_back)[0].zone == expected && (*list_back)[1].zone == *zone_back &&
                  (*list_back)[2].zone.empty(),
              "the dispatchers' zones with rectangles round trip, the server told to take them");
        std::size_t old_end = 2;
        for (const auto& d : list) old_end += 2 + d.nick.size() * 2 + 2 * (d.nick.empty() ? 0 : 1) + 1 + radio_rectangle_circles(d.zone).size() * 16;
        const auto list_older = decode_radio_zones(ByteView(list_bytes.data(), old_end), &rectangles);
        check(list_older && !rectangles && (*list_older)[0].zone.circles.size() == old_count && (*list_older)[0].zone.rectangles.empty(),
              "an older console reads the circles that stand for the rectangles; an older server's list: no rectangles");
    }
    // The station radio's channel (2026-12-31): a talk's bit 5, nothing else
    // of its bytes; one aloud or on the selector has no channel.
    {
        const VoiceFrame train{.sequence = 5, .opus = Bytes{1, 2, 3}};
        auto shunting = train;
        shunting.channel = RadioChannel::station;
        const auto a = encode_voice(train), b = encode_voice(shunting);
        // The train radio's as v0.81.0 wrote it, byte for byte.
        const Bytes as_before{0, 0, 0, 0, 5, 0, 0, 0, 0, 255, 255, 0xFF, 0xFF, 0xFF, 0xFF, 3, 0, 1, 2, 3};
        check(a == as_before, "voice: a talk on the train radio's channel is the bytes it was");
        auto marked = a;
        marked[6] |= 32;
        check(b == marked, "voice: the station radio's channel is bit 5 of the flags alone");
        const auto a_back = decode_voice(a), b_back = decode_voice(b);
        check(a_back && a_back->channel == RadioChannel::train && b_back && b_back->channel == RadioChannel::station && b_back->opus == train.opus,
              "voice: the channel there and back");
        auto aloud = shunting, selector = shunting;
        aloud.aloud = true;
        selector.selector = true;
        check(encode_voice(aloud)[6] == 4 && encode_voice(selector)[6] == 16, "voice: aloud and on the selector no channel");
        auto forged = encode_voice(aloud);
        forged[6] |= 32;
        const auto forged_back = decode_voice(forged);
        check(forged_back && forged_back->aloud && forged_back->channel == RadioChannel::train, "voice: a channel's bit of a talk aloud left");
        const auto beside = voice_level(0.0, voice_station_reach), edge = voice_level(4000.0, voice_station_reach);
        check(radio_reach(RadioChannel::train) == voice_reach && radio_reach(RadioChannel::station) == 4000.0 && beside && beside->gain == 1.0f && edge &&
                  std::abs(edge->gain - voice_far_gain) < 1e-5f && !voice_level(4000.5, voice_station_reach),
              "voice: the station radio's reach is 4 km, a fifth at its edge");
    }
    // The station radio's zone: a second set of shapes after what v0.81.0
    // reads, whose bytes stay as they were; none drawn, no such part.
    {
        const RadioRectangle yard{.tile_x = 1, .tile_z = -1, .x = 100.0f, .z = -50.0f, .length = 3000.0f, .width = 600.0f, .angle = 15.0f};
        const RadioZone line{.circles = {{.tile_x = 0, .tile_z = 0, .x = 0.0f, .z = 0.0f, .radius = 9000.0f}}, .rectangles = {turned}};
        const RadioZone station{.circles = {{.tile_x = 1, .tile_z = 0, .x = 1.0f, .z = 2.0f, .radius = 1500.0f}}, .rectangles = {yard}};
        const auto alone = encode_radio_zone(line), both = encode_radio_zone(line, station);
        RadioZone got;
        const auto back = decode_radio_zone(both, &got);
        check(back && *back == line && got == station, "a train and a station radio zone round trip");
        check(both.size() > alone.size() && std::equal(alone.begin(), alone.end(), both.begin()), "the station radio's zone goes after all that an older server reads");
        got = station;
        const auto older = decode_radio_zone(alone, &got);
        check(older && *older == line && got.empty(), "a zone without the station radio's part: none");
        RadioZone only;
        const auto nothing = decode_radio_zone(encode_radio_zone({}, station), &only);
        check(nothing && nothing->empty() && only == station, "a station radio zone with the train radio's whole route");
        auto later = both;
        later[alone.size()] = 2;
        const auto as_later = decode_radio_zone(later, &got);
        check(as_later && *as_later == line && got.empty(), "a later version of the station radio's part: left");
        check(!decode_radio_zone(ByteView(both.data(), both.size() - 1), &got), "a broken station radio's part: none");
        const std::vector<DispatcherZone> list{{.nick = u"ДСП", .zone = line, .station = station}, {.nick = u"ДНЦ", .zone = line}, {.nick = u"Пусто"}};
        auto plain = list;
        plain[0].station = {};
        const auto list_plain = encode_radio_zones(plain), list_bytes = encode_radio_zones(list);
        bool rectangles = false;
        const auto list_back = decode_radio_zones(list_bytes, &rectangles);
        check(list_back && rectangles && list_back->size() == 3 && (*list_back)[0].station == station && (*list_back)[0].zone == line &&
                  (*list_back)[1].station.empty() && (*list_back)[1].zone == line && (*list_back)[2].station.empty(),
              "the dispatchers' station radio zones round trip");
        check(std::equal(list_plain.begin(), list_plain.end(), list_bytes.begin()) && list_bytes.size() > list_plain.size(),
              "the list: what an older console reads is as it was, the station radio's after it");
        const auto list_older = decode_radio_zones(list_plain);
        check(list_older && list_older->size() == 3 && (*list_older)[0].station.empty(), "an older server's list: no station radio zones");
        check(radio_zone_from_text(radio_zone_text(station)) == station, "a station radio zone kept as text and read back");
    }
    // Two zones with a place in common: two dispatchers on the station
    // radio's channel hear each other.
    {
        const auto circle = [](const float x, const float radius) { return RadioZone{.circles = {{.x = x, .radius = radius}}}; };
        const auto box = [](const float x, const float z, const float length, const float width, const float angle) {
            return RadioZone{.rectangles = {{.x = x, .z = z, .length = length, .width = width, .angle = angle}}};
        };
        check(radio_zones_touch({}, circle(0.0f, 100.0f)) && radio_zones_touch({}, {}), "zones: the whole route meets every one");
        check(radio_zones_touch(circle(0.0f, 1000.0f), circle(1500.0f, 500.0f)) && !radio_zones_touch(circle(0.0f, 1000.0f), circle(1600.0f, 500.0f)),
              "zones: two circles");
        const RadioZone far_tile{.circles = {{.tile_x = 1, .x = -1000.0f, .radius = 500.0f}}};
        check(radio_zones_touch(circle(0.0f, 600.0f), far_tile) && !radio_zones_touch(circle(0.0f, 500.0f), far_tile), "zones: across a tile's edge");
        check(radio_zones_touch(box(0.0f, 0.0f, 2000.0f, 200.0f, 0.0f), circle(1200.0f, 250.0f)) &&
                  !radio_zones_touch(box(0.0f, 0.0f, 2000.0f, 200.0f, 90.0f), circle(1200.0f, 250.0f)) &&
                  !radio_zones_touch(circle(1200.0f, 250.0f), box(0.0f, 0.0f, 2000.0f, 200.0f, 90.0f)),
              "zones: a circle and a turned rectangle");
        // Crosswise with no corner of either in the other; side by side, turned, apart.
        check(radio_zones_touch(box(0.0f, 0.0f, 2000.0f, 200.0f, 0.0f), box(0.0f, 0.0f, 2000.0f, 200.0f, 90.0f)) &&
                  !radio_zones_touch(box(0.0f, 0.0f, 2000.0f, 200.0f, 45.0f), box(0.0f, 400.0f, 2000.0f, 200.0f, 45.0f)) &&
                  radio_zones_touch(box(0.0f, 0.0f, 2000.0f, 200.0f, 45.0f), box(0.0f, 250.0f, 2000.0f, 200.0f, 45.0f)),
              "zones: two rectangles");
    }
    // Kept by the console for a route: circles and rectangles as text; an
    // older game's text loads as before; an older game skips the
    // rectangles of a new one ("R" is not a number) and keeps its circles.
    {
        const RadioZone kept{.circles = {{.tile_x = -3, .tile_z = 7, .x = 2000.5f, .z = 100.25f, .radius = 3000.0f}},
                             .rectangles = {{.tile_x = 4, .tile_z = -2, .x = -512.5f, .z = 64.0f, .length = 12000.0f, .width = 1500.0f, .angle = 33.0f}}};
        const auto text = radio_zone_text(kept);
        check(radio_zone_from_text(text) == kept, "a zone kept as text and read back: " + text);
        const auto old_text = radio_zone_from_text("0 0 10 50 5000;1 2 3 4 60");
        check(old_text.circles.size() == 2 && old_text.rectangles.empty() && old_text.circles[1].radius == radio_zone_smallest,
              "an older game's kept zone loads as before");
        // An older game's reader (viewer_scene.cpp before 2026-12-21).
        std::vector<int> old_circles;
        std::istringstream shapes(text);
        std::string one;
        while (std::getline(shapes, one, ';')) {
            std::istringstream in(one);
            int tile_x = 0, tile_z = 0;
            float x = 0.0f, z = 0.0f, radius = 0.0f;
            if (!(in >> tile_x >> tile_z >> x >> z >> radius)) continue;
            old_circles.push_back(tile_x);
        }
        check(old_circles == std::vector<int>{-3}, "an older game reads the new text's circle and skips its rectangle");
    }
    // The reach: full at the place, a fifth at 10 km, nothing beyond or unknown.
    const auto at = [](const double d) { return voice_level(d); };
    check(at(0.0) && std::abs(at(0.0)->gain - 1.0f) < 1e-6f && std::abs(at(0.0)->signal - 1.0f) < 1e-6f, "voice: full near");
    check(at(5000.0) && std::abs(at(5000.0)->gain - 0.6f) < 1e-5f && std::abs(at(5000.0)->signal - 0.5f) < 1e-5f, "voice: 60% at 5 km");
    check(at(10000.0) && std::abs(at(10000.0)->gain - voice_far_gain) < 1e-5f, "voice: a fifth at 10 km");
    check(!at(10000.5) && !at(-1.0), "voice: none beyond 10 km or unknown");
    check(std::abs(dispatcher_voice_level().gain - 0.7f) < 1e-6f, "the dispatcher at 70%");
    // Heard directly: full within 15 m, 30% at 50 m.
    check(direct_voice_gain(0) == 1.0f && direct_voice_gain(15) == 1.0f && direct_voice_gain(voice_no_distance) == 1.0f,
          "a voice heard directly: full within 15 m");
    check(std::abs(direct_voice_gain(50) - voice_direct_far_gain) < 1e-6f && direct_voice_gain(30) < 1.0f
              && direct_voice_gain(30) > voice_direct_far_gain && direct_voice_gain(500) == voice_direct_far_gain,
          "a voice heard directly: down to 30% at 50 m");
    check(package_name(id(Package::openrts_chat), 0) == "openrts_chat" && package_name(id(Package::openrts_voice), 0) == "openrts_voice",
          "chat and voice package names");
    check((openrts_player_features & openrts_feature_chat) != 0 && (openrts_player_features & openrts_feature_voice) != 0,
          "a player says it has the chat and the voice");
}

int main(const int argc, char** argv) {
    car_cargo_round_trip();
    if (argc > 1) {
        content(std::filesystem::path(argv[1]));
    } else {
        wire_fields();
        frames();
        names();
        weather_effects();
        snapshot_round_trip();
        broken_snapshot();
        play_packages();
        helper_packages();
        chat_and_voice();
        connection_loopback();
        protocol_fallback();
    }
    if (failures == 0) std::cout << "net tests passed\n";
    return failures == 0 ? 0 : 1;
}
