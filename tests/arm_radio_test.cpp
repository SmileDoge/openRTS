// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The АРМ's radio with the drivers (arm/src/server_link.cpp) against a
// server over the loopback: the same messages and rights as the server map
// console's. A driver in the seat's zone is heard on the radio they speak on
// and hears the console on it, one outside it is not and does not; a radio
// switched off brings nothing; a call goes to one driver or to everybody in
// the zone and comes back with how many heard it, a driver's comes here; the
// server's word that it records the voice. A selector's frame goes to no driver.
// No microphone and no sound device: the frames are bytes made here.

#include "server_link.hpp"

#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/net/connection.hpp>
#include <openrts/net/packages.hpp>
#include <openrts/net/play.hpp>
#include <openrts/net/snapshot.hpp>
#include <openrts/net/v2/messages.hpp>
#include <openrts/net/voice.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/game_server.hpp>
#include <openrts/server/transport.hpp>
#include <openrts/simulation/track_network.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace openrts;
using dispatch::Air;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

std::unique_ptr<simulation::TrackNetwork> straight_track() {
    auto sections = formats::parse_track_sections("SIMISA@@@@@@@@@@JINX0T0t______\n_INFO ( header )\nTrackSections ( 1\n"
                                                  "TrackSection ( 1 SectionSize ( 1.5 100 ) )\n)\nTrackShapes ( 0 )\n");
    auto db = formats::parse_track_database(
        "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
        "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 1 1 0 0 0 0 1 1 00 0 0 0 0 0 0 0 0 ) ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
        "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
        "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n) TrItemTable ( 0\n) )\n");
    return std::make_unique<simulation::TrackNetwork>(std::move(db), std::move(sections));
}

// A driver's game: logged in, at a place, hearing both radios.
struct Driver {
    net::RtsConnection connection;
    std::vector<net::VoiceFrame> heard;
    std::vector<net::v2::RadioCall> calls;

    bool enter(const std::string& address, const std::u16string& nick, const std::int16_t tile_x) {
        if (!connection.connect(address, nick, 5000).ok()) return false;
        connection.send(net::id(net::Package::openrts_hello), net::encode_openrts_hello(net::openrts_player_features));
        connection.send(net::id(net::Package::snapshot), {});
        net::PlayerPosition place;
        place.tile_x = tile_x;
        place.x = 10.0f;
        place.z = 50.0f;
        connection.send(net::id(net::Package::player_pos), net::encode_player_pos(place));
        connection.send_message(net::v2::MessageType::radio_channels, net::v2::encode(net::v2::RadioChannels{.heard = net::radio_channel_all}), 1);
        return true;
    }
    void pump() {
        for (const auto& package : connection.receive())
            if (package.id == net::id(net::Package::openrts_voice))
                if (auto frame = net::decode_voice(package.body)) heard.push_back(std::move(*frame));
        for (const auto& message : connection.messages())
            if (message.type == static_cast<std::uint32_t>(net::v2::MessageType::radio_call))
                if (auto call = net::v2::decode_radio_call(message.body)) calls.push_back(std::move(*call));
    }
    void say(const net::RadioChannel channel, const std::uint8_t word) {
        for (std::uint16_t i = 0; i < 3; ++i) {
            net::VoiceFrame frame;
            frame.sequence = i;
            frame.channel = channel;
            frame.opus = {0xF8, word, static_cast<std::uint8_t>(i)};
            connection.send_voice(frame);
        }
        net::VoiceFrame end;
        end.sequence = 3;
        end.channel = channel;
        end.last = true;
        connection.send_voice(end);
    }
};

} // namespace

int main() {
    const auto records = std::filesystem::temp_directory_path() / ("openrts-arm-radio-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(records);
    {
        auto network = straight_track();
        server::ServerOptions options;
        options.route_id = "testroute";
        options.description = server::game_description("TestRoute", 1);
        options.counts = {3, 0, 1, 2};
        options.protocol = 2;
        options.consoles = true;
        options.voice = true;
        options.voice_records = records;
        server::TcpServer tcp;
        tcp.set_protocol(2);
        std::string error;
        check(tcp.listen(0, error, true), "the server listens: " + error);
        server::GameServer game(tcp, options, *network, nullptr);
        std::atomic<bool> done = false;
        std::thread pump([&] {
            const auto start = std::chrono::steady_clock::now();
            while (!done) {
                for (auto& e : tcp.take_events()) {
                    if (e.kind == server::NetEvent::Kind::connected) game.connected(e.connection, e.address);
                    if (e.kind == server::NetEvent::Kind::package) game.received(e.connection, e.id, e.body);
                    if (e.kind == server::NetEvent::Kind::message) game.received_message(e.connection, e.type, e.body);
                    if (e.kind == server::NetEvent::Kind::closed) game.closed(e.connection);
                }
                game.tick(std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        });
        const auto address = "127.0.0.1:" + std::to_string(tcp.port());
        {
            arm::ServerLink link({address, "ДСП", {}});
            Driver near_one, far_one;
            check(near_one.enter(address, u"Near", 1) && far_one.enter(address, u"Far", 20), "two drivers are in the game");
            std::unique_ptr<signalling::sim::Wire> wire;
            std::vector<dispatch::VoicePacket> heard;
            std::vector<dispatch::RadioCall> calls;
            const auto run = [&](const double seconds, const std::function<bool()>& enough) {
                const auto until = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
                while (std::chrono::steady_clock::now() < until && !enough()) {
                    if (!wire && link.state() == dispatch::ServerConnection::State::up) wire = link.wire();
                    if (wire) {
                        std::uint32_t type{};
                        std::string text;
                        while (wire->receive(type, text)) {}
                        for (auto& p : link.take_voice()) heard.push_back(std::move(p));
                        for (auto& c : link.take_radio_calls()) calls.push_back(std::move(c));
                    }
                    near_one.pump();
                    far_one.pump();
                    std::this_thread::sleep_for(std::chrono::milliseconds(3));
                }
                return enough();
            };
            const auto never = [] { return false; };
            check(run(5.0, [&] { return wire != nullptr; }), "the console is taken: " + link.error());
            check(run(2.0, [&] { return link.radio().recorded; }), "the server's word that it records the voice is taken");
            check(link.radio().there && link.radio().station, "the server has both radios for it");

            // The seat's zone: Near 2 km off is in both circles, Far 40 km off in none.
            link.set_radio_zone(dispatch::RadioZone{0, 0, 10.0f, 50.0f, 12000.0f, 4000.0f});
            link.hear_radio(true, true);
            (void)run(0.3, never);
            near_one.say(net::RadioChannel::train, 1);
            check(run(2.0, [&] { return !heard.empty() && heard.back().last; }), "a driver in the zone is heard on the train radio");
            check(!heard.empty() && heard[0].air == Air::train && heard[0].nick == "Near" && !heard[0].dispatcher && heard[0].begins, "... with their name, as the train radio's");
            heard.clear();
            near_one.say(net::RadioChannel::station, 2);
            check(run(2.0, [&] { return !heard.empty() && heard.back().last; }) && heard[0].air == Air::station, "... and on the station radio, as its");
            heard.clear();
            far_one.say(net::RadioChannel::train, 3);
            (void)run(0.5, never);
            check(heard.empty(), "a driver outside the zone is not heard");

            // This console's words: by the radio it speaks on, to the driver in the zone alone.
            const auto speak = [&](const Air air) {
                for (std::uint16_t i = 0; i < 3; ++i) link.send_voice({.sequence = i, .opus = {0xF8, 9, static_cast<std::uint8_t>(i)}, .air = air});
                link.send_voice({.sequence = 3, .last = true, .air = air});
            };
            near_one.heard.clear();
            speak(Air::train);
            check(run(2.0, [&] { return !near_one.heard.empty() && near_one.heard.back().last; }), "the console's words on the train radio reach the driver");
            check(!near_one.heard.empty() && near_one.heard[0].dispatcher && near_one.heard[0].channel == net::RadioChannel::train && !near_one.heard[0].selector, "... as a dispatcher's on it");
            near_one.heard.clear();
            speak(Air::station);
            check(run(2.0, [&] { return !near_one.heard.empty() && near_one.heard.back().last; }) && near_one.heard[0].channel == net::RadioChannel::station, "... and on the station radio, on that one alone");
            near_one.heard.clear();
            speak(Air::selector);
            (void)run(0.4, never);
            check(near_one.heard.empty(), "a selector's words reach no driver");
            check(far_one.heard.empty(), "the driver outside the zone has heard nothing of it all");

            // A radio switched off.
            link.hear_radio(true, false);
            (void)run(0.3, never);
            heard.clear();
            near_one.say(net::RadioChannel::station, 4);
            (void)run(0.4, never);
            check(heard.empty(), "the station radio switched off brings nothing");
            link.hear_radio(true, true);

            // Calls: to one driver, to everybody in the zone, and a driver's.
            near_one.calls.clear();
            link.call_radio(Air::train, "Near");
            check(run(2.0, [&] { return !near_one.calls.empty() && !calls.empty(); }), "a direct call reaches the driver and comes back");
            check(!near_one.calls.empty() && near_one.calls[0].dispatcher && near_one.calls[0].to == "Near", "... as the dispatcher's, to them");
            check(!calls.empty() && calls[0].echo && calls[0].heard == 1, "... with how many heard it");
            check(far_one.calls.empty(), "nobody else is called");
            (void)run(net::v2::radio_call_interval + 0.3, never);
            calls.clear();
            near_one.calls.clear();
            link.call_radio(Air::station, {});
            check(run(2.0, [&] { return !near_one.calls.empty() && !calls.empty(); }) && near_one.calls[0].channel == net::RadioChannel::station && calls[0].air == Air::station && calls[0].heard == 1,
                  "a call of everybody on the station radio: those in the zone");
            check(far_one.calls.empty(), "... and not the one outside it");
            calls.clear();
            near_one.connection.send_message(net::v2::MessageType::radio_call, net::v2::encode(net::v2::RadioCall{}));
            check(run(2.0, [&] { return !calls.empty(); }) && !calls[0].echo && calls[0].nick == "Near" && calls[0].air == Air::train, "a driver's call comes to the console");

            // No seat: nothing of the radio, and no zone is the whole route.
            link.hear_radio(false, false);
            (void)run(0.3, never);
            heard.clear();
            near_one.say(net::RadioChannel::train, 5);
            (void)run(0.4, never);
            check(heard.empty(), "no seat taken: the radio is silent");
            link.hear_radio(true, true);
            link.set_radio_zone(std::nullopt);
            (void)run(0.3, never);
            far_one.say(net::RadioChannel::train, 6);
            check(run(2.0, [&] { return !heard.empty(); }) && heard[0].nick == "Far", "with no zone the whole route is heard");
        }
        done = true;
        pump.join();
    }
    std::error_code ignored;
    std::filesystem::remove_all(records, ignored);
    if (failures != 0) {
        std::fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    std::printf("arm radio: ok\n");
    return 0;
}
