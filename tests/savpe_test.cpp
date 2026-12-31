// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// openRTS's САВПЭ, stage 1 (simulation/savpe.hpp): a line's voices read from
// a САВПЭ script's timetables, both ways the installed one makes them (of
// parts, of whole phrases), and the stops given the line that fits them;
// stage 2 its device, stage 3 its screen and keys, stage 4 its timetables.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/formats/sound.hpp>
#include <openrts/simulation/savpe.hpp>
#include <openrts/simulation/savpe_panel.hpp>
#include <openrts/simulation/savpe_timetable.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/trainplugin/legacy_consist.hpp>

namespace {

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

// Two lines: 20 of parts (as Moscow's), 33 of whole phrases (as Kuzbass's).
// (The parser folds the files' Latin letters, as RTS finds files.)
const char* const script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    NamedTriggersTable (
        "MDD_INFO_R20_6501_NUMBER" 6501
        "MDD_INFO_R20_6501_COUNT" 4
        "MDD_INFO_R20_6501_WEL_SOUND" 100
        "MDD_INFO_R20_6501_S1_SOUND" 101
        "MDD_INFO_R20_6501_S1_POS" 0
        "MDD_INFO_R20_6501_S2_SOUND" 102
        "MDD_INFO_R20_6501_S2_POS" 62
        "MDD_INFO_R20_6501_S3_SOUND" 103
        "MDD_INFO_R20_6501_S3_POS" 0
        "MDD_INFO_R20_6501_S4_SOUND" 104
        "MDD_INFO_R20_6501_S4_POS" 80
        "MDD_INFO_R33_6872_NUMBER" 6872
        "MDD_INFO_R33_6872_COUNT" 2
        "MDD_INFO_R33_6872_S1_SOUND" 201
        "MDD_INFO_R33_6872_S1_POS" 0
        "MDD_INFO_R33_6872_S2_SOUND" 202
        "MDD_INFO_R33_6872_S2_POS" 3443
    )
    ScalabiltyGroup( 5
        Streams ( 1
            Stream ( Triggers ( 7
                Discrete_Trigger ( 100 PlayOneShot ( 3 File ( "m/welk.wav" -1 ) File ( "m/aprel.wav" -1 ) File ( "m/vsemi.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 101 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/matveev.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 102 PlayOneShot ( 3 File ( "m/matveev.wav" -1 ) File ( "m/sled.wav" -1 ) File ( "m/ochakovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 103 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/ochakovo.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 104 PlayOneShot ( 2 File ( "m/ochakovo.wav" -1 ) File ( "m/konech.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 201 PlayOneShot ( 1 File ( "k/slZenkovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 202 PlayOneShot ( 1 File ( "k/Zenkovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
        )
    )
)
)";

// Stage 2: the device along a route of three stops (at 1000, 3000 and
// 6000 m, 200 m platforms), a line made of parts.
void device_checks() {
    using namespace openrts::simulation;
    using Kind = SavpeAnnouncement::Kind;
    SavpeVoiceLine line;
    line.next = "sled.wav";
    line.doors = "dver.wav";
    line.welcome = "welk.wav";
    line.all_stops = "vsemi.wav";
    line.terminus = "konech.wav";
    std::vector<SavpeStop> stops(3);
    const char* names[] = {"a.wav", "b.wav", "c.wav"};
    for (std::size_t i = 0; i < 3; ++i) {
        stops[i].voice = names[i];
        stops[i].length = 200.0;
        stops[i].km = 10.0f + static_cast<float>(i);
    }
    SavpeDevice device(stops, {1000.0, 3000.0, 6000.0}, &line);
    std::vector<SavpeAnnouncement> heard;
    const auto run = [&](double from, const double to, const float speed, const float seconds) {
        const float dt = 0.1f;
        for (float t = 0.0f; t < seconds; t += dt) {
            for (auto& a : device.update(from, speed, dt)) heard.push_back(std::move(a));
            if (speed > 0.0f) from = (std::min)(to, from + speed * dt);
        }
    };
    // Standing at the first stop's platform: the welcome, the next stop.
    run(990.0, 990.0, 0.0f, 20.0f);
    check(heard.size() == 2 && heard[0].kind == Kind::welcome && heard[1].kind == Kind::departure && heard[1].stop == 1,
          "at the start: the welcome, then the next stop some 15 s on");
    check(!heard.empty() && heard[0].files == std::vector<std::string>{"welk.wav", "c.wav", "vsemi.wav"},
          "the welcome: the last stop, all stops");
    check(heard.size() > 1 && heard[1].files == std::vector<std::string>{"sled.wav", "b.wav", "dver.wav"}, "leaving: next B, doors closing");
    // To the second: its arrival 100 m before the platform, then standing.
    heard.clear();
    run(990.0, 2990.0, 20.0f, 100.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].stop == 1
              && heard[0].files == std::vector<std::string>{"b.wav", "sled.wav", "c.wav"},
          "arriving at B: B, next C");
    heard.clear();
    run(2990.0, 2990.0, 0.0f, 16.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 2, "standing at B: next C, no welcome again");
    // C is the last: told of ahead, 200 m before its platform (its name
    // alone, there are no phrases for it), then after the stop.
    heard.clear();
    run(2990.0, 5990.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::terminus && heard[0].files == std::vector<std::string>{"c.wav"}, "the last stop, ahead: its name");
    run(5990.0, 5990.0, 0.0f, 20.0f);
    check(heard.size() == 2 && heard[1].kind == Kind::terminus_stop && heard[1].files == std::vector<std::string>{"c.wav", "konech.wav"},
          "stopped there: its name, the terminus");
    // The last stop as a tester has it (2026-12-28), with a "перед конечной"
    // and a "вещи" of one's own.
    {
        auto phrases = savpe_line_phrases(line);
        phrases.before_terminus = "pered.wav";
        phrases.belongings = "veschi.wav";
        using Files = std::vector<std::string>;
        // Runs from `from` to 5 m short of the last at 20 m/s and stands
        // there, twice: what is said of the last stop, and where.
        const auto ride = [&](const std::vector<double>& along, const double from, const SavpePhrases& with, const bool ahead = true) {
            SavpeDevice train(stops, along, with);
            train.set_terminus_ahead(ahead);
            std::vector<std::pair<double, SavpeAnnouncement>> said;
            const auto step = [&](const double at, const float speed) {
                for (auto& a : train.update(at, speed, 0.1f))
                    if (a.stop == 2) said.emplace_back(at, std::move(a));
            };
            const double end = along.back() - 5.0;
            for (double at = from; at < end; at += 2.0) step(at, 20.0f);
            for (int i = 0; i < 100; ++i) step(end, 0.0f);
            for (int i = 0; i < 20; ++i) step(end + 0.1 * i, 1.0f);
            for (int i = 0; i < 100; ++i) step(end + 2.0, 0.0f);
            return said;
        };
        const auto near_to = [](const double at, const double place) { return std::abs(at - place) < 3.0; };
        const auto count = [](const auto& said) { return " (" + std::to_string(said.size()) + ")"; };
        auto said = ride({1000.0, 3000.0, 6000.0}, 3300.0, phrases);
        check(said.size() == 2 && said[0].second.kind == Kind::terminus && near_to(said[0].first, 5600.0) &&
                  said[0].second.files == Files{"pered.wav", "c.wav", "veschi.wav"},
              "ahead: 200 m before the last's platform перед конечной, its name, вещи" + count(said));
        check(said.size() == 2 && said[1].second.kind == Kind::terminus_stop && near_to(said[1].first, 5995.0) &&
                  said[1].second.files == Files{"c.wav", "konech.wav"},
              "ahead: nothing at the platform's edge; after the stop its name, конечная, once");
        said = ride({1000.0, 3000.0, 6000.0}, 3300.0, phrases, false);
        check(said.size() == 2 && said[0].second.kind == Kind::arrival && near_to(said[0].first, 5800.0) && said[0].second.files == Files{"c.wav", "konech.wav"},
              "not ahead: at the platform's edge its name, конечная" + count(said));
        check(said.size() == 2 && said[1].second.kind == Kind::terminus_stop && near_to(said[1].first, 5995.0) &&
                  said[1].second.files == Files{"c.wav", "konech.wav", "veschi.wav"},
              "not ahead: after the stop its name, конечная, вещи, once");
        // The stop before right in front: "следующая" past it, then the last ahead.
        said = ride({1000.0, 5550.0, 6000.0}, 5521.0, phrases);
        check(said.size() == 3 && said[0].second.kind == Kind::departure && said[1].second.kind == Kind::terminus && near_to(said[1].first, 5750.0) &&
                  said[2].second.kind == Kind::terminus_stop,
              "the stop before nearer than 200 m to its platform: told of right past it" + count(said));
        check(!said.empty() && said[0].second.files == Files{"sled.wav", "c.wav", "konech.wav", "dver.wav"},
              "leaving for the last: следующая, its name, конечная, the doors");
        // Its reach ends on the last one's long platform: the same there, late.
        {
            const auto usual = stops;
            stops[2].length = 550.0;
            said = ride({1000.0, 5430.0, 6000.0}, 5441.0, phrases);
            check(said.size() == 3 && said[0].second.kind == Kind::departure && said[1].second.kind == Kind::terminus && near_to(said[1].first, 5480.0) &&
                      said[1].second.files == Files{"pered.wav", "c.wav", "veschi.wav"} && said[2].second.kind == Kind::terminus_stop,
                  "the stop before at its platform's beginning: told of past it" + count(said));
            stops = usual;
        }
        // A phrase that is not there is left out.
        auto without = phrases;
        without.before_terminus.clear();
        said = ride({1000.0, 3000.0, 6000.0}, 3300.0, without);
        check(said.size() == 2 && said[0].second.files == Files{"c.wav", "veschi.wav"} && said[1].second.files == Files{"c.wav", "konech.wav"},
              "no перед конечной: ahead without it");
        without = phrases;
        without.belongings.clear();
        said = ride({1000.0, 3000.0, 6000.0}, 3300.0, without);
        check(said.size() == 2 && said[0].second.files == Files{"pered.wav", "c.wav"}, "no вещи: ahead without it");
        said = ride({1000.0, 3000.0, 6000.0}, 3300.0, without, false);
        check(said.size() == 2 && said[1].second.files == Files{"c.wav", "konech.wav"}, "not ahead, no вещи: after the stop without it");
        // What a stop is: past the platform's edge and slower than 1 km/h.
        for (const bool ahead : {true, false}) {
            const std::string how = ahead ? "ahead: " : "not ahead: ";
            SavpeDevice train(stops, {1000.0, 3000.0, 6000.0}, phrases);
            train.set_terminus_ahead(ahead);
            std::vector<SavpeAnnouncement> of_last;
            const auto step = [&](const double at, const float speed, const int times = 1) {
                for (int i = 0; i < times; ++i)
                    for (auto& a : train.update(at, speed, 0.1f))
                        if (a.stop == 2) of_last.push_back(std::move(a));
            };
            for (double at = 3300.0; at < 5790.0; at += 2.0) step(at, 10.0f);
            of_last.clear();
            step(5790.0, 0.0f, 600);
            check(of_last.empty(), how + "held 10 m before the platform for a minute: no stop");
            for (double at = 5792.0; at < 5850.0; at += 2.0) step(at, 5.0f);
            check(of_last.size() == (ahead ? 0u : 1u), how + "going on: its edge");
            of_last.clear();
            step(5850.0, 1.5f, 20);
            step(5853.0, 0.28f, 20);
            check(of_last.empty(), how + "past the edge at 1 km/h and more: no stop yet");
            step(5854.0, 0.27f);
            check(of_last.size() == 1 && of_last[0].kind == Kind::terminus_stop, how + "slower than 1 km/h: stopped");
            step(5854.0, 0.0f, 300);
            for (double at = 5856.0; at < 5950.0; at += 2.0) step(at, 5.0f);
            step(5950.0, 0.0f, 300);
            check(of_last.size() == 1, how + "drawn up and stopped again: not said again");
            // Begun standing at its last stop, or stopped there without power: nothing of it.
            SavpeDevice begun(stops, {1000.0, 3000.0, 6000.0}, phrases), dark(stops, {1000.0, 3000.0, 6000.0}, phrases);
            begun.set_terminus_ahead(ahead);
            dark.set_terminus_ahead(ahead);
            std::size_t told = 0;
            for (int i = 0; i < 300; ++i) told += begun.update(5900.0, 0.0f, 0.1f).size();
            for (double at = 5902.0; at < 5950.0; at += 2.0) told += begun.update(at, 5.0f, 0.4f).size();
            for (int i = 0; i < 300; ++i) told += begun.update(5950.0, 0.0f, 0.1f).size();
            check(told == 0, how + "begun standing at the last stop: nothing said of it, drawn up either");
            dark.set_power(false);
            for (double at = 5500.0; at < 5900.0; at += 2.0) told += dark.update(at, 10.0f, 0.2f).size();
            told += dark.update(5900.0, 0.0f, 0.1f).size();
            dark.set_power(true);
            for (int i = 0; i < 300; ++i) told += dark.update(5900.0, 0.0f, 0.1f).size();
            check(told == 0, how + "the power on once it stands there: nothing");
        }
        // The path changed on the way, the last stop the same: not told of twice.
        SavpeDevice was(stops, {1000.0, 3000.0, 6000.0}, phrases), now(stops, {1000.0, 3000.0, 6000.0}, phrases), later(stops, {1000.0, 3000.0, 6000.0}, phrases);
        check(was.update(5650.0, 20.0f, 0.1f).size() == 1, "in the last 200 m: told of");
        now.carry_on(was);
        check(now.update(5660.0, 20.0f, 0.1f).empty(), "carried on: not again");
        check(now.update(5900.0, 0.0f, 0.1f).size() == 1, "stopped there: told of");
        later.carry_on(now);
        check(later.update(5905.0, 5.0f, 0.1f).empty() && later.update(5910.0, 0.0f, 0.1f).empty(), "carried on after it: not again");
        // A long platform (testers 2026-12-26: 310-584 m, a short train
        // standing at its beginning): said as the platform begins.
        const auto kept = stops;
        for (const double length : {60.0, 550.0}) {
            stops[1].length = stops[2].length = length;
            said = ride({1000.0, 3000.0, 6000.0}, 3300.0, phrases);
            const auto edge = 6000.0 - length;
            check(said.size() == 2 && said[0].second.kind == Kind::terminus && near_to(said[0].first, edge - 200.0) &&
                      said[1].second.kind == Kind::terminus_stop,
                  "the last stop's platform of " + std::to_string(length) + " m: ahead by its beginning" + count(said));
            said = ride({1000.0, 3000.0, 6000.0}, 3300.0, phrases, false);
            check(said.size() == 2 && said[0].second.kind == Kind::arrival && near_to(said[0].first, edge), "and not ahead, at its beginning");
            {
                SavpeDevice train(stops, {1000.0, 3000.0, 6000.0}, phrases);
                std::size_t stopped = 0;
                for (const double at : {edge - 300.0, edge - 10.0, edge + 10.0})
                    for (const auto& a : train.update(at, 0.0f, 0.1f))
                        if (a.kind == Kind::terminus_stop) stopped += at > edge ? 1u : 10u;
                check(stopped == 1, "stopped is past its beginning, not short of it");
            }
            SavpeDevice train(stops, {1000.0, 3000.0, 6000.0}, phrases);
            std::vector<double> at_b;
            for (double at = 1500.0; at < 3000.0 - length + 60.0; at += 2.0)
                for (const auto& a : train.update(at, 20.0f, 0.1f))
                    if (a.kind == Kind::arrival) at_b.push_back(at);
            check(length < 100.0 ? at_b.size() <= 1 : at_b.size() == 1 && std::abs(at_b[0] - 2450.0) < 3.0,
                  "a train stopping at the platform's beginning: heard");
        }
        // Held 15 m before the platform for a minute (testers
        // 2026-12-26): nothing said there, the arrival once it goes on.
        {
            SavpeDevice train(stops, {1000.0, 3000.0, 6000.0}, phrases);
            std::vector<std::pair<double, Kind>> said_of_b;
            const auto step = [&](const double at, const float speed, const float dt) {
                for (const auto& a : train.update(at, speed, dt)) said_of_b.emplace_back(at, a.kind);
            };
            for (double at = 1500.0; at <= 2434.0; at += 2.0) step(at, 5.0f, 0.4f);
            said_of_b.clear(); // leaving A
            for (int s = 0; s < 60; ++s) step(2435.0, 0.0f, 1.0f);
            check(said_of_b.empty(), "held before the platform: nothing said");
            for (double at = 2436.0; at <= 2600.0; at += 2.0) step(at, 5.0f, 0.4f);
            check(said_of_b.size() == 1 && said_of_b[0].second == Kind::arrival && std::abs(said_of_b[0].first - 2450.0) < 3.0, "going on: the arrival at its beginning");
            for (int s = 0; s < 20; ++s) step(2600.0, 0.0f, 1.0f);
            check(said_of_b.size() == 2 && said_of_b[1].second == Kind::departure, "standing at it: then the next stop");
        }
        // The stop before right in front of a long platform: not while still at it.
        stops[1].length = 200.0;
        stops[2].length = 550.0;
        {
            const SavpeDevice close(stops, {1000.0, 5300.0, 6000.0}, phrases);
            check(close.arrival_at(2) >= 5300.0 + close.beyond(1) && close.arrival_at(2) <= 5800.0, "the arrival once the stop before is behind");
        }
        // Its length not known: 200 m before its far end stands for its beginning.
        stops[2].length = 0.0;
        {
            const SavpeDevice bare(stops, {1000.0, 3000.0, 6000.0}, phrases);
            check(bare.platform_begin(2) == 5800.0 && bare.arrival_at(2) == 5800.0, "a platform of a length not known");
        }
        stops = kept;
        check(savpe_standing_text(30) == "0:30" && savpe_standing_text(750) == "12:30" && savpe_standing_text(3900) == "1:05:00", "a standing time in words");
    }
    // A stop gone by without standing: the next one announced past it.
    SavpeDevice passing(stops, {1000.0, 3000.0, 6000.0}, &line);
    heard.clear();
    for (double at = 500.0; at < 1190.0; at += 2.0)
        for (auto& a : passing.update(at, 20.0f, 0.1f)) heard.push_back(std::move(a));
    // Up to 200 m past its far end it is still at A (another track's platform
    // ends elsewhere; testers 2026-12-22).
    check(heard.size() == 1 && heard[0].kind == Kind::arrival, "190 m past A: still at A, only its arrival");
    for (double at = 1190.0; at < 1300.0; at += 2.0)
        for (auto& a : passing.update(at, 20.0f, 0.1f)) heard.push_back(std::move(a));
    check(heard.size() == 2 && heard[0].kind == Kind::arrival && heard[1].kind == Kind::departure && heard[1].stop == 1,
          "gone by A: A's arrival, then next B past it");
    // Stops close together: A's reach ends where B's begins (B's platform
    // 150 m, 20 m more): 1300 - 170 = 1130, 130 m past A.
    {
        auto close = stops;
        close[1].length = 150.0;
        SavpeDevice near_stops(close, {1000.0, 1300.0, 6000.0}, &line);
        check(std::abs(near_stops.beyond(0) - 130.0) < 1e-6 && near_stops.beyond(1) == SavpeDevice::passed_beyond,
              "close stops: A's reach to B's own, B's the whole 200 m");
        SavpeDevice nearest(close, {1000.0, 1100.0, 6000.0}, &line);
        check(nearest.beyond(0) == SavpeDevice::passed_least, "B's reach begins before A's end: A's the least, 50 m");
    }
    // A name without a voice: nothing said for it.
    stops[1].voice.clear();
    SavpeDevice mute(stops, {1000.0, 3000.0, 6000.0}, &line);
    check(mute.departure_files(1).empty() && mute.arrival_files(0) == std::vector<std::string>{"a.wav"},
          "no voice for B: its departure silent, A's arrival without the next");
    // Off the route: the coordinate between the stops' own.
    const auto along = device.along_by_km(10.5f);
    check(along && std::abs(*along - 2000.0) < 1.0, "off the route: 10.5 km is halfway between A and B");
    const auto beyond = device.along_by_km(13.0f);
    check(beyond && std::abs(*beyond - 9000.0) < 1.0, "beyond the last: on by the last pair");
}

// Stage 3: the screen and keys (simulation/savpe_panel.hpp), as the
// installed САВПЭ shows them: its pages, the entries, the run screen.
// Off its path's own track: counted on, a place beside taken when it agrees
// (2026-12-22, testers: a track 100–150 m from the timetable's).
void reckoning_checks() {
    using openrts::simulation::SavpeBeside;
    using openrts::simulation::SavpeReckoning;
    SavpeReckoning r;
    // Never on its path: only a place right beside it.
    check(!r.off_path(10.0, {{.along = 500.0, .off = 60.0}}), "no count: a place 60 m away not taken");
    check(r.off_path(10.0, {{.along = 500.0, .off = 15.0}, {.along = 480.0, .off = 5.0, .front = false}}) == 500.0,
          "no count: the farthest place right beside an end");
    r.reset();
    // On its path, going forward up the metres; then off it, counted on.
    r.on_path(1000.0, 0.0);
    r.on_path(1010.0, 10.0);
    check(r.front_leads(), "forward, the metres grow: its front leads");
    check(r.off_path(20.0, {}) == 1030.0, "off its path: counted on by the way gone");
    // A track 150 m aside: the place beside agrees with the count, taken.
    check(r.off_path(10.0, {{.along = 1045.0, .off = 150.0}}) == 1045.0, "beside it 150 m, agreeing: taken");
    // Another line near, other metres: left; its rear's place too.
    check(r.off_path(10.0, {{.along = 3000.0, .off = 40.0}, {.along = 1055.0, .off = 30.0, .front = false}}) == 1055.0,
          "another line's metres, the rear's place: the count kept");
    // Of two agreeing, the nearer to the count.
    check(r.off_path(0.0, {{.along = 1200.0, .off = 10.0}, {.along = 1060.0, .off = 120.0}}) == 1060.0, "of two places, the one by the count");
    // Backwards on its path: the metres fall, its rear leads.
    r.reset();
    r.on_path(2000.0, 0.0);
    r.on_path(1990.0, 10.0);
    check(!r.front_leads(), "forward, the metres fall: its rear leads");
    check(r.off_path(10.0, {}) == 1980.0, "counted down");
    // Far off its path with nothing agreeing: lost.
    r.reset();
    r.on_path(0.0, 0.0);
    r.on_path(1.0, 1.0);
    std::optional<double> at;
    for (int i = 0; i < 60; ++i) at = r.off_path(100.0, {});
    check(!at, "over 5 km off its path: not counted on");
}

void panel_checks() {
    using namespace openrts;
    using simulation::SavpeKey;
    using Page = simulation::SavpePanel::Page;
    const std::vector<formats::EngineParameter> parameters = {
        {"USAVP_SW", 14.0f, {}},  {"USAVP_LAMP", 64.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"USAVP_START", 21.0f, {}},
        {"USAVP_STB", 106.0f, {}},
        {"USAVP_F1B", 107.0f, {}}, {"USAVP_DOPB", 110.0f, {}}, {"USAVP_TESTB", 112.0f, {}}, {"USAVP_1B", 113.0f, {}},
        {"USAVP_9B", 121.0f, {}},  {"USAVP_0B", 124.0f, {}},   {"ITP_F1B", 154.0f, {}},     {"USAVP_TRAIN", 0.0f, "ЭД4М"}};
    const auto c = simulation::savpe_controls(parameters);
    check(c.power == 14 && c.lamp == 64 && c.screen == 499 && c.go == 106 && c.go_desk == 21 && c.f1 == 107 && c.extra == 110 && c.test == 112 &&
              c.digits[1] == 113 && c.digits[9] == 121 && c.digits[0] == 124 && c.train == "ЭД4М" && c.any(),
          "the controls from the .eng's USAVP parameters");
    simulation::SavpePanel panel(c.train);
    simulation::SavpePanelInputs in;
    in.clock = 12.0 * 3600.0;
    const auto t = [&](const std::size_t k) { return panel.texts()[k]; };
    panel.update(0.1f, in);
    check(!panel.powered() && t(11).empty() && t(0).empty(), "without power: nothing shown");
    panel.set_power(true);
    panel.update(0.25f, in);
    check(t(11) == u"савпэ мвпс" && t(12).empty() && t(14) == u"W", "power on: its name, a blinking block");
    panel.update(0.5f, in);
    check(t(14).empty(), "the block blinks (0.5 s)");
    panel.press(SavpeKey::f1); // not while it starts
    for (int i = 0; i < 20; ++i) panel.update(0.5f, in);
    check(panel.page() == Page::run && t(0) == u"12:00:00" && t(2) == u"0" && t(4) == u"0" && t(9) == u"     *" && t(1).empty(),
          "then the run screen: no train, the time and the speed");
    panel.press(SavpeKey::f1);
    panel.update(0.1f, in);
    check(t(11) == u"таб.номер- 0" && t(13) == u"ХХХхх", "F1: the driver's number");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11).starts_with(u"дата - ") && t(12).starts_with(u"базы - ") && t(13) == u"деньХХмесХХгодХХ", "ДОП: the date");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"время    отклон." && t(12) == u"12:00    от расп" && t(13) == u"ХХ:ХХ", "the time");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"маршрут-0" && t(13) == u"Хх", "the route");
    panel.press(SavpeKey::digit, 2);
    panel.update(0.1f, in);
    check(t(13) == u"2х", "a digit in the first empty place");
    panel.press(SavpeKey::digit, 0);
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(panel.route() == 20 && t(11) == u"поезд-мнвр  эд4м" && t(13) == u"ХХХХ", "the route taken; the train page with the series");
    for (const int d : {7, 1, 6, 1}) panel.press(SavpeKey::digit, d);
    panel.press(SavpeKey::digit, 5); // no empty place left
    panel.update(0.1f, in);
    check(t(13) == u"7161", "the train's number");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    const auto entered = panel.take_entered_train();
    check(entered && *entered == 7161u && !panel.take_entered_train() && panel.train() == 7161u, "the number given to the game once");
    check(t(11) == u"перегон-0" && t(13) == u"Ххх", "the stretch");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"1-настройка" && t(12) == u"2-режим", "the menu");
    panel.press(SavpeKey::extra);
    // The run screen with a train: three stops, a timetable.
    const double noon = 12.0 * 3600.0;
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.speed = 12.0f;
    in.limit = 90.0f / 3.6f;
    in.aspect = 7;
    in.signal_distance = 300.0f;
    in.place = 0.0;
    panel.update(0.1f, in);
    check(panel.page() == Page::run && t(1) == u"90" && t(2) == u"43" && t(3) == u"*" && t(4) == u"0" && t(5) == u"0.0" && t(6) == u"з" &&
              t(7) == u"300",
          "with a train: the limit, the speed, the star, the distance standing, the signal and its distance");
    check(t(9) == u"03:00*" && t(8).empty() && t(10) == u"30", "the time to the next stop's arrival, not late, the speed it takes");
    in.grade = 8.26f;
    panel.update(0.1f, in);
    const bool up = t(5) == u"8.3";
    in.grade = -12.04f;
    panel.update(0.1f, in);
    check(up && t(5) == u"-12.0", "the grade under the train: uphill without a sign, downhill with a minus");
    check(simulation::savpe_grade_text(-0.04f) == u"0.0" && simulation::savpe_grade_text(-0.06f) == u"-0.1" && simulation::savpe_grade_text({}) == u"0.0",
          "no \"-0.0\"; not known: 0.0");
    in.aspect = 1;
    panel.update(0.1f, in);
    check(t(6) == u"к", "КЖ: к");
    in.aspect = 4;
    panel.update(0.1f, in);
    check(t(6) == u"ж", "Ж: ж");
    panel.press(SavpeKey::test);
    panel.update(0.1f, in);
    check(t(3).empty(), "ТЕСТ: the star off");
    panel.press(SavpeKey::test);
    panel.press(SavpeKey::go);
    panel.update(0.1f, in);
    check(t(3) == u"*" && panel.counting() && t(4) == u"15", "ПУСК: the way to the next stop counted, in hundreds of metres");
    in.place = 1000.0;
    panel.update(0.1f, in);
    check(t(4) == u"5", "it counts down");
    in.place = 1560.0;
    panel.update(0.1f, in);
    check(panel.counting() && t(4) == u"0", "60 m past the stop: still its (200 m), 0");
    in.place = 1710.0;
    panel.update(0.1f, in);
    check(!panel.counting() && t(4) == u"0", "past the stop: 0 till the next ПУСК");
    in.place = 1490.0;
    in.speed = 0.0f;
    in.clock = noon + 190.0;
    panel.update(0.1f, in);
    check(t(9) == u"00:20*" && t(8).empty(), "standing at a stop: the time to its departure");
    in.clock = noon + 300.0;
    panel.update(0.1f, in);
    check(t(8) == u"*" && t(9) == u"00:00*" && t(10) == u"90", "late: the star, the target the limit");
    panel.set_power(false);
    panel.update(0.1f, in);
    check(!panel.powered() && t(0).empty() && t(11).empty(), "power off: nothing");

    // No train's number entered: no way shown, ПУСК or not (the real one
    // knows its stops by the train's number; testers 2026-12-18).
    simulation::SavpePanel bare(c.train);
    bare.set_power(true);
    simulation::SavpePanelInputs moving;
    moving.clock = noon;
    for (int i = 0; i < 20; ++i) bare.update(0.5f, moving);
    bare.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0});
    moving.speed = 0.0f;
    moving.place = 0.0;
    bare.press(SavpeKey::go);
    bare.update(0.1f, moving);
    check(bare.page() == Page::run && bare.train() == 0 && bare.texts()[4] == u"0", "no train entered: no way to a stop");
}

// Stage 4: the timetable maker (simulation/savpe_timetable.hpp).
void timetable_checks() {
    using namespace openrts::simulation;
    // 72 km/h all along, 0.5 m/s² both ways: 40 s up, 40 s down, 1200 m at 20 m/s.
    SavpeLimits flat;
    flat.posts = {{0.0, 20.0f}};
    const SavpeDriving plain{0.5f, 0.0f};
    const double run = savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, plain);
    check(std::abs(run - 140.0) < 1.5, "a run at one limit: up, along, down (" + std::to_string(run) + " s)");
    check(std::abs(savpe_running_time(flat, 0.0, 2000.0, 0.0, 10.0f, plain) - 220.0) < 1.5, "the train's own top speed");
    SavpeLimits slow = flat;
    slow.posts.push_back({1000.0, 10.0f});
    slow.posts.push_back({1200.0, 20.0f});
    const double short_train = savpe_running_time(slow, 0.0, 3000.0, 0.0, 0.0f, plain);
    const double long_train = savpe_running_time(slow, 0.0, 3000.0, 200.0, 0.0f, plain);
    check(short_train > savpe_running_time(flat, 0.0, 3000.0, 0.0, 0.0f, plain) + 5.0, "a lower limit on the way takes longer");
    check(long_train > short_train + 5.0, "a higher limit once the whole train has passed");
    SavpeLimits turn = flat;
    turn.turns = {{1000.0, 40.0f / 3.6f}};
    const double at_switch = savpe_running_time(turn, 0.0, 2000.0, 100.0, 0.0f, plain);
    check(at_switch > run + 5.0, "a switch off the straight slows it");
    // Its speed from the signal before it (two yellows): 300 m at 40 instead of 72 km/h.
    turn.turns[0].from = 700.0;
    const double from_signal = savpe_running_time(turn, 0.0, 2000.0, 100.0, 0.0f, plain);
    check(std::abs(from_signal - at_switch - (300.0 / (40.0 / 3.6) - 300.0 / 20.0)) < 1.5,
          "the switch's speed from its signal on (" + std::to_string(from_signal - at_switch) + " s more)");
    check(savpe_running_time(turn, 900.0, 2900.0, 100.0, 0.0f, plain) < from_signal, "a train starting past the signal: from its start");
    check(savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_strict) < savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_easy),
          "strict is quicker than easy");

    {
        // The margin is under the lower of the limit and the train's own top
        // speed (testers 2026-12-25): 140 allowed, a train built for 120.
        const auto posts = [](const float km_h) {
            SavpeLimits out;
            out.posts = {{0.0, km_h / 3.6f}};
            return out;
        };
        const auto run_of = [&](const float limit, const float top, const SavpeDriving driving) {
            return savpe_running_time(posts(limit), 0.0, 20000.0, 0.0, top / 3.6f, driving);
        };
        const SavpeDriving at_110{savpe_strict.acceleration, 0.0f};
        check(std::abs(run_of(140.0f, 120.0f, savpe_strict) - run_of(110.0f, 0.0f, at_110)) < 0.01, "strict: 110 of a train built for 120, not 120");
        check(std::abs(run_of(140.0f, 120.0f, savpe_easy) - run_of(120.0f, 0.0f, savpe_easy)) < 0.01, "easy: 100 of it");
        check(std::abs(run_of(80.0f, 120.0f, savpe_strict) - run_of(80.0f, 0.0f, savpe_strict)) < 0.01, "a lower limit: under that");
        check(std::abs(run_of(0.0f, 0.0f, savpe_strict) - run_of(120.0f, 0.0f, savpe_strict)) < 0.01, "no limit anywhere: a suburban train's");
        // The timetable: a multiple unit never over 120, a passenger train by its own.
        SavpeTimetable trip;
        trip.start = 3600.0;
        trip.stops = {SavpeTimetableStop{.name = "A"}, SavpeTimetableStop{.name = "B"}};
        const auto arrives = [&](const float limit, const float top) {
            savpe_make_times(trip, {0.0, 20000.0}, posts(limit), 0.0, top / 3.6f);
            return trip.stops[1].arrival;
        };
        const double suburban = arrives(120.0f, 120.0f);
        check(suburban > 0.0 && arrives(140.0f, 160.0f) == suburban && arrives(130.0f, 0.0f) == suburban, "a multiple unit: as at 120 where 130 and 140 are allowed");
        trip.kind = SavpeTrainKind::passenger;
        check(arrives(160.0f, 160.0f) < arrives(120.0f, 160.0f), "a passenger train: faster where it may");
    }
    std::vector<SavpeStop> stops(3);
    stops[0].name = "A";
    stops[0].station = true;
    stops[0].km = 10.0f;
    stops[1].name = "B";
    stops[1].km = 12.0f;
    stops[2].name = "C";
    stops[2].station = true;
    stops[2].km = 15.0f;
    auto timetable = savpe_new_timetable(stops);
    check(timetable.stops.size() == 3 && timetable.stops[0].standing == 60 && timetable.stops[1].standing == 30,
          "a new timetable: every stop, 60 s at a station, 30 at a halt");
    timetable.number = 7161;
    timetable.path = "A - C.pat";
    timetable.start = 12.0 * 3600.0;
    const std::vector<double> along = {0.0, 2000.0, 5000.0};
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    const auto& s = timetable.stops;
    const double first = savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_strict);
    // A minute more to the first stop (the brakes tried) and to the last (a red signal ahead).
    check(s[1].earliest == savpe_round_arrival(43200.0 + first) && s[2].arrival - s[2].earliest == savpe_red_ahead, "its earliest: without the minutes");
    check(s[0].arrival < 0.0 && s[0].departure == 43200.0 && s[1].arrival == savpe_round_arrival(43200.0 + first + savpe_brake_test) &&
              s[1].departure == s[1].arrival + 30.0 &&
              s[2].arrival > s[1].departure && s[2].departure < 0.0,
          "the times: the start, each run and standing, no departure from the last");
    timetable.stops[1].stops = false;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(s[1].arrival < 0.0 && s[1].departure < 0.0 &&
              s[2].arrival == savpe_round_arrival(43200.0 + savpe_running_time(flat, 0.0, 5000.0, 0.0, 0.0f, savpe_strict) + savpe_brake_test + savpe_red_ahead),
          "an unticked stop passed at speed; the only way: both minutes");
    {
        // When it goes through it (testers 2026-12-28): at the limit's pace,
        // the brakes tried before, the red signal after, the rounding spread.
        const double places[] = {2000.0};
        const auto times = savpe_running_times(flat, 0.0, 5000.0, 0.0, 0.0f, savpe_strict, nullptr, places);
        const double whole = savpe_running_time(flat, 0.0, 5000.0, 0.0, 0.0f, savpe_strict);
        check(times.size() == 2 && times[1] == whole && times[0] > 0.0 && times[0] < whole &&
                  times[0] < savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_strict),
              "a place on the way: sooner than a stop there");
        const double pace = (s[2].arrival - 43200.0 - savpe_brake_test - savpe_red_ahead) / whole;
        check(pace >= 1.0 - 5.0 / whole && s[1].passing == std::round(43200.0 + savpe_brake_test + times[0] * pace), "gone through: its time");
        check(s[0].passing < 0.0 && s[2].passing < 0.0, "a stop made has none");
        // A later arrival by hand: laterer all the way; one before the train can be there: still between the two.
        auto later = timetable;
        later.stops[2].set_arrival = s[2].arrival + 600.0;
        savpe_make_times(later, along, flat, 0.0, 0.0f);
        check(later.stops[1].passing > s[1].passing + 60.0 && later.stops[1].passing < later.stops[2].arrival, "an arrival by hand: with it");
        later.stops[2].set_arrival = 43200.0 + 60.0;
        savpe_make_times(later, along, flat, 0.0, 0.0f);
        check(later.stops[1].passing > 43200.0 && later.stops[1].passing < 43260.0, "too early an arrival by hand: between them all the same");
        double was_at = later.stops[1].passing;
        bool rising = true;
        for (int more = 5; more <= 900; more += 5) {
            later.stops[2].set_arrival = 43260.0 + more;
            savpe_make_times(later, along, flat, 0.0, 0.0f);
            rising = rising && later.stops[1].passing >= was_at && later.stops[1].passing - was_at <= 5.0;
            was_at = later.stops[1].passing;
        }
        check(rising, "and evenly later with it");
        // Not between two stops made: none.
        later.stops[0].stops = false;
        later.stops[1].stops = true;
        savpe_make_times(later, along, flat, 0.0, 0.0f);
        check(later.stops[0].passing < 0.0, "before the first stop made: none");
    }
    {
        // On 30 s: down when less than 5 s past, else up (testers 2026-12-21).
        const double at = 14.0 * 3600.0 + 5.0 * 60.0;
        check(savpe_round_arrival(at) == at && savpe_round_arrival(at + 3.0) == at && savpe_round_arrival(at + 4.9) == at &&
                  savpe_round_arrival(at + 5.0) == at + 30.0 && savpe_round_arrival(at + 12.0) == at + 30.0 &&
                  savpe_round_arrival(at + 29.6) == at + 30.0 && savpe_clock_text(savpe_round_arrival(at + 12.0)) == "14:05:30",
              "a worked-out arrival on 30 s");
        check(std::fmod(s[2].arrival, 30.0) == 0.0 && std::fmod(s[2].earliest, 30.0) == 0.0, "the times on 30 s");
    }

    check(savpe_direction(stops) == 1, "the kilometres rise");
    check(savpe_check_number(7161, 1) == SavpeNumberCheck::fits && savpe_check_number(7162, 1) == SavpeNumberCheck::odd_wanted &&
              savpe_check_number(6402, -1) == SavpeNumberCheck::fits && savpe_check_number(6401, -1) == SavpeNumberCheck::even_wanted &&
              savpe_check_number(5123, 0) == SavpeNumberCheck::not_suburban && savpe_check_number(716, 0) == SavpeNumberCheck::not_four_digits,
          "the number: four digits from 6 or 7, odd with the kilometres rising");
    {
        constexpr auto passenger = SavpeTrainKind::passenger;
        check(savpe_check_number(31, 0, passenger) == SavpeNumberCheck::fits && savpe_check_number(998, 0, passenger) == SavpeNumberCheck::fits &&
                  savpe_check_number(6402, 0, passenger) == SavpeNumberCheck::fits && savpe_check_number(0, 0, passenger) == SavpeNumberCheck::not_passenger &&
                  savpe_check_number(2101, 0, passenger) == SavpeNumberCheck::not_passenger && savpe_check_number(31, -1, passenger) == SavpeNumberCheck::even_wanted,
              "a passenger train's number: 1 to 998, or a suburban one");
    }

    timetable.stops[1].name = "Б\tэто";
    const auto text = savpe_write_timetables({timetable});
    const auto back = savpe_read_timetables(text);
    check(back.size() == 1 && back[0].number == 7161 && back[0].path == "A - C.pat" && back[0].strict && back[0].start == 43200.0 &&
              back[0].stops.size() == 3 && back[0].stops[1].name == "Б\tэто" && !back[0].stops[1].stops && back[0].stops[2].arrival == s[2].arrival &&
              back[0].stops[0].station && !back[0].stops[1].station && std::abs(back[0].stops[2].km - 15.0f) < 0.01f,
          "the file written and read back");
    check(s[1].passing > 0.0 && back[0].stops[1].passing == s[1].passing && back[0].stops[0].passing < 0.0 && back[0].stops[2].passing < 0.0 &&
              back[0].terminus_ahead && text.find("terminus\t") == std::string::npos,
          "the passing time in the file, the last stop ahead by default");
    {
        // How it is announced (testers 2026-12-27): lines of their own, only
        // when not the usual; a file without them is as before.
        check(text.find("voice\t") == std::string::npos && text.find("doors\t") == std::string::npos &&
                  text.find("arrival\t") == std::string::npos && back[0].voice.empty() && !back[0].doors_first && !back[0].arrival_alone,
              "the main voice and the usual order: no lines more in the file");
        auto other = timetable;
        other.number = 7163;
        other.voice = "Женский голос";
        other.doors_first = true;
        other.arrival_alone = true;
        other.terminus_ahead = false;
        const auto two_text = savpe_write_timetables({timetable, other});
        const auto two = savpe_read_timetables(two_text);
        check(two.size() == 2 && two[0].voice.empty() && !two[0].doors_first && two[1].voice == "Женский голос" && two[1].doors_first &&
                  two[0].terminus_ahead && !two[1].terminus_ahead && !two[0].arrival_alone && two[1].arrival_alone &&
                  two[1].stops.size() == 3 && two[1].start == other.start,
              "each train its own voice and order");
        // As an older openRTS reads it: a line it does not know, skipped.
        auto unknown = two_text;
        for (const std::string key : {"voice\t", "doors\t", "arrival\t"}) unknown.replace(unknown.find(key), key.size() - 1, "later");
        const auto older = savpe_read_timetables(unknown);
        check(older.size() == 2 && older[1].number == 7163 && older[1].voice.empty() && !older[1].doors_first && !older[1].arrival_alone && older[1].stops.size() == 3 &&
                  older[1].stops[2].arrival == other.stops[2].arrival,
              "lines not known: skipped, the timetable whole");
    }

    std::vector<SavpeStop> changed = stops;
    changed[1].name = "X";
    std::vector<std::string> missing;
    const auto matched = savpe_match_stops(back[0], changed, &missing);
    check(matched == std::vector<int>{0, -1, 2} && missing == std::vector<std::string>{"Б\tэто"},
          "a saved timetable on a changed path: the stops matched by name, the missing told");

    // One station stopped at twice, told by its platforms' names since
    // 2026-12-21: a timetable made before (both by the station's name)
    // still matches, in order, and takes the new names.
    {
        SavpeTimetable before;
        before.stops = {{.name = "Ильичёвск-I", .km = 3.12f}, {.name = "Ильичёвск-II", .km = 6.59f}, {.name = "Ильичёвск-II", .km = -1.0f}};
        std::vector<SavpeStop> path(3);
        path[0].name = path[0].station_name = "Ильичёвск-I";
        path[0].km = 3.12f;
        path[1].name = "Ильичёвск-II (парк Взлётная)";
        path[1].station_name = "Ильичёвск-II";
        path[1].km = 6.59f;
        path[2].name = "Ильичёвск-II (парк Аэропорт)";
        path[2].station_name = "Ильичёвск-II";
        check(savpe_match_stops(before, path) == std::vector<int>{0, 1, 2}, "an old timetable: a station's two stops matched by its name, in order");
        check(savpe_take_names(before, path) && before.stops[1].name == "Ильичёвск-II (парк Взлётная)" &&
                  before.stops[2].name == "Ильичёвск-II (парк Аэропорт)" && !savpe_take_names(before, path),
              "and it takes the platforms' names (once)");
    }
    // The stops' kilometres moved since it was made (counted by the switches
    // as they lay, a tester, 2026-12-31): the same stops by their names, in
    // order; of two of a name the nearest.
    {
        SavpeTimetable moved;
        moved.stops = {{.name = "Калуга-2", .km = 110.24f}, {.name = "Горенская", .km = 107.36f}, {.name = "Нара", .km = 58.23f}};
        std::vector<SavpeStop> path(3);
        for (std::size_t i = 0; i < 3; ++i) path[i].name = path[i].station_name = moved.stops[i].name;
        path[0].km = 107.76f;
        path[1].km = 107.36f;
        path[2].km = 63.77f;
        std::vector<std::string> gone;
        check(savpe_match_stops(moved, path, &gone) == std::vector<int>{0, 1, 2} && gone.empty(), "kilometres moved: every stop still found");
        std::swap(path[0], path[2]);
        check(savpe_match_stops(moved, path) == std::vector<int>{-1, 1, -1}, "in another order: not the same stops");
        SavpeTimetable twice;
        twice.stops = {{.name = "A", .km = 1.0f}, {.name = "B", .km = 5.0f}, {.name = "B", .km = 9.0f}, {.name = "C", .km = 12.0f}};
        std::vector<SavpeStop> once(3);
        const char* letters[] = {"A", "B", "C"};
        const float kms[] = {1.0f, 7.5f, 12.0f};
        for (std::size_t i = 0; i < 3; ++i) once[i].name = letters[i], once[i].km = kms[i];
        check(savpe_match_stops(twice, once) == std::vector<int>{0, 2, 3}, "of two of a name the nearest by km");
    }
    check(savpe_clock_text(12 * 3600.0 + 5 * 60.0 + 7) == "12:05:07" && savpe_parse_clock("12:05") == 43500.0 && savpe_parse_clock("25:00") < 0.0 &&
              savpe_parse_clock("12") < 0.0,
          "the clock written and read");
}

// 2026-12-20 (testers): driven by its ПУСК as the real one; its power;
// stations by the route's base; an arrival set by hand; the key beep's codes.
void pusk_checks() {
    using namespace openrts::simulation;
    using Kind = SavpeAnnouncement::Kind;
    SavpeVoiceLine line;
    line.next = "sled.wav";
    line.doors = "dver.wav";
    line.welcome = "welk.wav";
    line.all_stops = "vsemi.wav";
    line.terminus = "konech.wav";
    std::vector<SavpeStop> stops(3);
    const char* names[] = {"a.wav", "b.wav", "c.wav"};
    for (std::size_t i = 0; i < 3; ++i) {
        stops[i].voice = names[i];
        stops[i].length = 200.0;
        stops[i].km = 10.0f + static_cast<float>(i);
    }
    std::vector<SavpeAnnouncement> heard;
    double place = 990.0;
    const auto run = [&](SavpeDevice& device, const double to, const float speed, const float seconds) {
        const float dt = 0.1f;
        for (float t = 0.0f; t < seconds; t += dt) {
            for (auto& a : device.update(place, speed, dt)) heard.push_back(std::move(a));
            if (speed > 0.0f) place = (std::min)(to, place + speed * dt);
        }
    };
    const auto take = [&](std::vector<SavpeAnnouncement> said) {
        for (auto& a : said) heard.push_back(std::move(a));
    };
    // With its ПУСК key: nothing before the first ПУСК.
    SavpeDevice keyed(stops, {1000.0, 3000.0, 6000.0}, &line);
    keyed.set_keyed(true);
    run(keyed, 990.0, 0.0f, 30.0f);
    check(heard.empty() && !keyed.started(), "ПУСК: nothing said before the first ПУСК, standing 30 s");
    take(keyed.go());
    check(heard.size() == 1 && heard[0].kind == Kind::welcome && heard[0].files == std::vector<std::string>{"welk.wav", "c.wav", "vsemi.wav"} &&
              keyed.started(),
          "ПУСК: the first one the welcome");
    // "Следующая" by its timer (testers 2026-12-21, the old one's logic):
    // 15 s standing, under 15 s to the departure, no pause (ТЕСТ); any other
    // ПУСК only starts the screen's count anew.
    heard.clear();
    const double t0 = 12.0 * 3600.0;
    keyed.set_departures({t0 + 60.0, t0 + 240.0, -1.0});
    keyed.set_clock(t0);
    run(keyed, 990.0, 0.0f, 30.0f);
    check(heard.empty(), "timer: 30 s standing, a minute to the departure: nothing yet");
    take(keyed.go());
    check(heard.empty(), "ПУСК at a stop: nothing said (the screen counts)");
    keyed.set_clock(t0 + 44.0);
    run(keyed, 990.0, 0.0f, 0.5f);
    check(heard.empty(), "timer: 16 s to the departure, nothing yet");
    keyed.set_clock(t0 + 46.0);
    run(keyed, 990.0, 0.0f, 0.5f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 1 &&
              heard[0].files == std::vector<std::string>{"sled.wav", "b.wav", "dver.wav"},
          "timer: under 15 s to the departure: next B, doors closing");
    heard.clear();
    run(keyed, 990.0, 0.0f, 30.0f);
    take(keyed.go());
    check(heard.empty(), "timer: said once");
    run(keyed, 2990.0, 20.0f, 120.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].stop == 1, "arriving by the distance, as before");
    heard.clear();
    // Late: its departure gone by on arriving: 15 s after it stopped.
    keyed.set_clock(t0 + 600.0);
    run(keyed, 2990.0, 0.0f, 14.0f);
    check(heard.empty(), "late: 14 s standing, nothing yet");
    run(keyed, 2990.0, 0.0f, 2.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 2, "late: 15 s after it stopped: next C");
    heard.clear();
    run(keyed, 5990.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::terminus && heard[0].stop == 2, "then C, the last, ahead");
    run(keyed, 5990.0, 0.0f, 20.0f);
    check(heard.size() == 2 && heard[1].kind == Kind::terminus_stop && heard[1].stop == 2, "and after the stop there");

    // ТЕСТ's pause: nothing while it is on, said once it is off; left
    // before the time: nothing for the next on leaving, its arrival by the distance.
    heard.clear();
    place = 990.0;
    SavpeDevice held(stops, {1000.0, 3000.0, 6000.0}, &line);
    held.set_keyed(true);
    held.set_departures({t0 + 60.0, t0 + 240.0, -1.0});
    held.set_clock(t0 + 60.0);
    run(held, 990.0, 0.0f, 1.0f);
    take(held.go());
    heard.clear();
    held.set_paused(true);
    run(held, 990.0, 0.0f, 30.0f);
    check(heard.empty(), "paused (ТЕСТ): nothing past the departure time");
    held.set_paused(false);
    run(held, 990.0, 0.0f, 0.5f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 1, "the pause off: next B then");
    heard.clear();
    held.set_clock(t0 + 100.0);
    run(held, 2990.0, 20.0f, 120.0f);
    heard.clear();
    run(held, 2990.0, 0.0f, 20.0f);
    check(heard.empty(), "at B 20 s, 2 min to its departure: nothing");
    run(held, 5990.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::terminus && heard[0].stop == 2, "left B before its time: only C ahead");

    // Without a timetable (no departure): 15 s after it stopped.
    heard.clear();
    place = 990.0;
    SavpeDevice untimed(stops, {1000.0, 3000.0, 6000.0}, &line);
    untimed.set_keyed(true);
    run(untimed, 990.0, 0.0f, 1.0f);
    take(untimed.go());
    heard.clear();
    run(untimed, 990.0, 0.0f, 14.0f);
    check(heard.empty(), "no timetable: 14 s after the first ПУСК, nothing");
    run(untimed, 990.0, 0.0f, 2.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 1, "no timetable: 15 s on, next B");

    // Without the ПУСК key: the welcome after 3 s, the next stop by the same timer.
    heard.clear();
    place = 990.0;
    SavpeDevice unkeyed(stops, {1000.0, 3000.0, 6000.0}, &line);
    unkeyed.set_departures({t0 + 60.0, t0 + 240.0, -1.0});
    unkeyed.set_clock(t0);
    run(unkeyed, 990.0, 0.0f, 30.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::welcome, "no ПУСК key: the welcome, the next stop waits for its time");
    unkeyed.set_clock(t0 + 50.0);
    run(unkeyed, 990.0, 0.0f, 0.5f);
    check(heard.size() == 2 && heard[1].kind == Kind::departure && heard[1].stop == 1, "no ПУСК key: next B 15 s before the departure");

    // The informer's button as its ПУСК (a tester, 2026-12-28; till then it
    // said at once what the stop had not heard yet, else the last
    // announcement again): its train's number is the КЛУБ's (not `chosen`),
    // nothing said till the button, the welcome then, the rest by itself.
    {
        heard.clear();
        place = 990.0;
        SavpeDevice informer(stops, {1000.0, 3000.0, 6000.0}, &line);
        informer.set_keyed(savpe_keyed({}, 506));
        informer.set_departures({t0 + 600.0, t0 + 1200.0, -1.0});
        informer.set_clock(t0);
        run(informer, 990.0, 0.0f, 30.0f);
        check(heard.empty() && !informer.started(), "the informer before its button: nothing, standing 30 s");
        take(informer.go());
        check(heard.size() == 1 && heard[0].kind == Kind::welcome && informer.started(), "the button: the welcome at once");
        take(informer.go());
        run(informer, 990.0, 0.0f, 20.0f);
        check(heard.size() == 1, "pressed again: nothing more, the next stop waits for its time");
        informer.set_clock(t0 + 590.0);
        run(informer, 990.0, 0.0f, 0.5f);
        check(heard.size() == 2 && heard[1].kind == Kind::departure && heard[1].stop == 1, "next B by the timer, under 15 s to the departure");
        run(informer, 1500.0, 20.0f, 30.0f);
        take(informer.go());
        check(heard.size() == 2, "on the way: the last announcement not said again");
        run(informer, 2990.0, 20.0f, 80.0f);
        check(heard.size() == 3 && heard[2].kind == Kind::arrival && heard[2].stop == 1, "the arrival by itself");
    }
    // Which key drives a cab's device.
    {
        SavpeControls none, screen, keys, desk;
        screen.screen = 499;
        keys.screen = desk.screen = 499;
        keys.go = 21;
        desk.go_desk = 22;
        check(savpe_keyed(keys) && savpe_keyed(desk), "ПУСК on its keys or on the desk");
        check(!savpe_keyed(none) && savpe_keyed(none, 506), "an informer: by its button, without one by its timers");
        check(!savpe_keyed(screen) && !savpe_keyed(screen, 506), "a САВПЭ without ПУСК: the informer's button is not its");
    }
    {
        openrts::formats::CabDescription cab;
        openrts::formats::CabSwitch other, button;
        other.id = 21;
        other.hint = "ПУСК";
        button.id = 506;
        button.hint = "ИНФОРМАТОР ";
        cab.switches = {other};
        check(informer_button(cab) == -1, "a cab without the informer's button");
        cab.switches.push_back(button);
        check(informer_button(cab) == 506, "the button by its label");
    }

    // The train chosen on its keys at the first stop (testers 2026-12-21:
    // the old one welcomes then): the welcome without ПУСК; the first ПУСК
    // then is as any; chosen while moving, none, the first ПУСК gives it.
    heard.clear();
    place = 990.0;
    SavpeDevice picked(stops, {1000.0, 3000.0, 6000.0}, &line);
    picked.set_keyed(true);
    run(picked, 990.0, 0.0f, 5.0f);
    check(heard.empty(), "chosen: nothing before the choice");
    picked.chosen();
    run(picked, 990.0, 0.0f, 1.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::welcome && picked.started() && picked.welcomed(),
          "chosen at the first stop: the welcome, ПУСК not pressed, its timer on");
    heard.clear();
    picked.set_paused(true);
    run(picked, 990.0, 0.0f, 30.0f);
    take(picked.go());
    check(heard.empty(), "chosen, the star lit (power on): nothing; ПУСК then: no second welcome");
    picked.set_paused(false);
    run(picked, 990.0, 0.0f, 0.5f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 1, "ТЕСТ takes the pause off: next B");
    heard.clear();
    place = 1500.0;
    SavpeDevice rolling(stops, {1000.0, 3000.0, 6000.0}, &line);
    rolling.set_keyed(true);
    rolling.chosen();
    run(rolling, 2000.0, 10.0f, 2.0f);
    check(heard.empty() && !rolling.welcomed(), "chosen while moving between stops: no welcome");
    take(rolling.go());
    check(heard.size() == 1 && heard[0].kind == Kind::welcome, "then the first ПУСК: the welcome");

    // ПУСК between two stops: the first one the welcome, the next nothing.
    heard.clear();
    place = 1500.0;
    SavpeDevice midway(stops, {1000.0, 3000.0, 6000.0}, &line);
    midway.set_keyed(true);
    run(midway, 2000.0, 10.0f, 10.0f);
    check(heard.empty(), "ПУСК: moving before the first ПУСК, nothing");
    take(midway.go());
    take(midway.go());
    check(heard.size() == 1 && heard[0].kind == Kind::welcome, "ПУСК between A and B: the welcome, then nothing");

    // Its power: without it nothing said, nothing thrown away (the
    // testers' "it does not see when it is switched on").
    heard.clear();
    place = 990.0;
    SavpeDevice timed(stops, {1000.0, 3000.0, 6000.0}, &line);
    timed.set_power(false);
    run(timed, 990.0, 0.0f, 30.0f);
    check(heard.empty(), "power off: nothing said standing at the start");
    timed.set_power(true);
    run(timed, 990.0, 0.0f, 20.0f);
    check(heard.size() == 2 && heard[0].kind == Kind::welcome && heard[1].kind == Kind::departure,
          "power on: the welcome and the next stop then, not lost while it was off");
    heard.clear();
    keyed.set_power(false);
    check(!keyed.started() && keyed.go().empty(), "power off: ПУСК does nothing, back to before the first ПУСК");
    keyed.set_power(true);
    take(keyed.go());
    check(heard.empty(), "power on again at the last stop: no welcome there");

    // The starting station (testers 2026-12-21: a train at Краснодар-1's
    // platform, its head short of the stop's mark, was taken as not there):
    // up to 1 km before the first stop's platform it is at it; from a depot
    // further off, not.
    heard.clear();
    place = -6.0;
    SavpeDevice starting(stops, {1000.0, 3000.0, 6000.0}, &line);
    starting.set_keyed(true);
    run(starting, -6.0, 0.0f, 5.0f);
    take(starting.go());
    heard.clear();
    run(starting, -6.0, 0.0f, 16.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 1,
          "short of the first stop's platform at the start: next B by the timer");
    heard.clear();
    run(starting, 2990.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].stop == 1, "then off: no arrival at A on the way out, B's");
    heard.clear();
    place = -500.0;
    SavpeDevice depot(stops, {1000.0, 3000.0, 6000.0}, &line);
    depot.set_keyed(true);
    run(depot, -500.0, 0.0f, 5.0f);
    take(depot.go());
    heard.clear();
    run(depot, -500.0, 0.0f, 30.0f);
    check(heard.empty(), "over 1 km short of it (a depot): not at a stop, nothing");

    // The screen with a ПУСК key: no way nor times before the first ПУСК.
    openrts::simulation::SavpePanel panel("ЭД4М");
    panel.set_keyed(true);
    panel.set_power(true);
    SavpePanelInputs in;
    const double noon = 12.0 * 3600.0;
    in.clock = noon;
    for (int i = 0; i < 20; ++i) panel.update(0.5f, in);
    panel.set_train(7161);
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.place = 0.0;
    panel.update(0.1f, in);
    const auto t = [&](const std::size_t k) { return panel.texts()[k]; };
    check(!panel.started() && t(4) == u"0" && t(8).empty() && t(9) == u"01:00*", "the screen before ПУСК: way 0, the time to the departure");
    in.place = 700.0;
    in.speed = 10.0f;
    panel.update(0.1f, in);
    check(t(4) == u"0" && t(8) == u"*" && t(9) == u"00:00*", "gone without ПУСК: neither the way nor the time to the next stop");
    in.place = 0.0;
    in.speed = 0.0f;
    panel.update(0.1f, in);
    // One press does both (a tester, 2026-12-28; till then the first gave
    // the welcome alone, a second one was needed to count).
    check(panel.press(SavpeKey::go) && panel.started() && panel.counting(), "the first ПУСК: taken (the welcome's), the way counted at once");
    panel.update(0.1f, in);
    check(t(4) == u"15" && t(8).empty() && t(9) == u"01:00*",
          "after it, still at A: the way to B in hundreds of metres, the time to the departure from A goes on");
    in.place = 300.0;
    in.speed = 10.0f;
    in.clock = noon + 62.0;
    panel.update(0.1f, in);
    check(t(4) == u"12" && t(8).empty() && t(9) == u"01:58*", "gone from A: the time to the arrival at B");
    in.speed = 0.0f;
    in.place = 1490.0;
    in.clock = noon + 185.0;
    panel.update(0.1f, in);
    check(t(4) == u"0" && t(9) == u"00:25*", "at B: the time to its departure");
    in.place = 0.0;
    in.clock = noon;
    panel.update(0.1f, in);
    check(panel.paused() && t(3) == u"*", "ТЕСТ's star (the pause) as it was");
    check(panel.press(SavpeKey::go) && panel.counting(), "ПУСК again at the stop: still counted");
    panel.update(0.1f, in);
    check(t(4) == u"15", "the same way to B");
    check(!panel.press(SavpeKey::f2) && !panel.press(SavpeKey::limit), "other keys are not ПУСК");
    panel.set_power(false);
    check(!panel.press(SavpeKey::go) && !panel.started(), "no power: ПУСК does nothing");
    panel.set_power(true);
    check(!panel.started() && !panel.counting(), "power off and on: before the first ПУСК again, nothing counted");
    check(panel.paused(), "power on: ТЕСТ's star lit (the pause)");
    for (int i = 0; i < 20; ++i) panel.update(0.5f, in); // its boot
    check(t(4) == u"0" && t(9) != u"03:00*", "and the screen shows no way, nor the time to the next stop");
    check(panel.press(SavpeKey::go) && panel.counting(), "the first ПУСК after it: one press again");
    // The train chosen anew at the stop (its welcome said then): one press too.
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    check(!panel.started() && panel.press(SavpeKey::go) && panel.counting(), "another train chosen: counted from the first ПУСК");
    // Between B and C, and at the last stop.
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.place = 2000.0;
    panel.update(0.1f, in);
    check(panel.press(SavpeKey::go) && panel.counting(), "the first ПУСК on the way: counted");
    panel.update(0.1f, in);
    check(t(4) == u"20", "the way to C, the stop ahead");
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.place = 3990.0;
    panel.update(0.1f, in);
    check(panel.press(SavpeKey::go) && panel.started() && !panel.counting(), "the first ПУСК at the last stop: nothing to count to");
    panel.update(0.1f, in);
    check(t(4) == u"0", "no way there");
    // Its place not known: nothing counted, the next ПУСК does it once it is.
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0});
    in.place.reset();
    panel.update(0.1f, in);
    check(panel.press(SavpeKey::go) && !panel.counting(), "its place not known: nothing counted");
    in.place = 0.0;
    panel.update(0.1f, in);
    check(panel.press(SavpeKey::go) && panel.counting(), "known: counted by the next ПУСК");
    // At the start short of the first stop's platform: counted to B, not to A.
    panel.set_stops({400.0, 1500.0, 4000.0}, {100.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.place = -6.0;
    panel.update(0.1f, in);
    check(panel.press(SavpeKey::go) && panel.counting(), "short of the first stop: the way counted by one ПУСК");
    panel.update(0.1f, in);
    check(t(4) == u"15", "short of the first stop at the start: the way to B");
}

void station_base_checks() {
    using namespace openrts::simulation;
    std::vector<SavpeStop> stops(7);
    const char* names[] = {"Солнечная", "Матвеевская", "Очаково", "о.п. Новая", "Пл.140км.", "Суходрев", "Крёкшино"};
    for (std::size_t i = 0; i < stops.size(); ++i) stops[i].name = names[i];
    auto by_names = stops;
    savpe_mark_halts(by_names, {});
    check(by_names[0].station && by_names[1].station && !by_names[3].station && !by_names[4].station,
          "no station base: the names' marks alone (as before)");
    savpe_mark_halts(stops, {"Солнечная", "Очаково", "Новая", "Сухордрев", "Крекшино", "Киевская"});
    check(stops[0].station && !stops[1].station && stops[2].station, "a platform whose station is not in the base is a halt (о.п.)");
    check(!stops[3].station && !stops[4].station, "a name marked о.п. or пл. is a halt, in the base or not");
    check(stops[5].station && stops[6].station, "a name one letter off the base's, or ё for е, is the same station");
    auto timetable = savpe_new_timetable(stops);
    check(timetable.stops[0].standing == savpe_station_standing && timetable.stops[1].standing == savpe_halt_standing,
          "the standing follows: 60 s at a station, 30 at a halt");
    check(savpe_halt_name("о.п. 47 км") && savpe_halt_name("пл. Победа") && !savpe_halt_name("Апрелевка"), "the halts' marks");
}

void hand_arrival_checks() {
    using namespace openrts::simulation;
    SavpeLimits flat;
    flat.posts = {{0.0, 20.0f}};
    std::vector<SavpeStop> stops(3);
    stops[0].name = "A";
    stops[1].name = "B";
    stops[2].name = "C";
    auto timetable = savpe_new_timetable(stops);
    timetable.number = 7161;
    timetable.start = 12.0 * 3600.0;
    const std::vector<double> along = {0.0, 2000.0, 5000.0};
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    auto& s = timetable.stops;
    const double earliest = s[1].earliest;
    check(s[1].arrival == earliest + savpe_brake_test, "worked out: a minute after the earliest");
    const double run_bc = s[2].arrival - s[1].departure;
    s[1].set_arrival = earliest + 120.0;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(s[1].arrival == earliest + 120.0 && s[1].departure == s[1].arrival + s[1].standing && s[2].arrival == s[1].departure + run_bc &&
              !s[1].too_early() && s[1].earliest == earliest,
          "an arrival set by hand: kept, the departure by the standing, the times on from there");
    s[1].set_arrival = earliest - 60.0;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(s[1].arrival == earliest - 60.0 && s[1].too_early(), "one before the limits allow: kept, marked too early");
    // Past midnight: the arrival's day the one nearest its earliest.
    timetable.start = 23.0 * 3600.0 + 59.0 * 60.0;
    s[1].set_arrival = 5.0 * 60.0;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(s[1].arrival == 86400.0 + 300.0 && s[1].arrival > s[0].departure && savpe_clock_text(s[1].arrival) == "00:05:00",
          "an arrival after midnight: the next day");
    const auto text = savpe_write_timetables({timetable});
    const auto back = savpe_read_timetables(text);
    check(text.find("arrive\t00:05:00") != std::string::npos && back.size() == 1 && back[0].stops[1].set_arrival == 300.0 &&
              back[0].stops[0].set_arrival < 0.0 && back[0].stops[2].set_arrival < 0.0,
          "the hand-set arrival written as an `arrive` line and read back");
}

// A loco-hauled passenger train (2026-12-23, testers: it speeds up far
// slower than a multiple unit): its traction from its cars' definitions,
// a = (F(v) − W(v) − grade) / (m (1 + γ)) cell by cell, its own slowing
// down, the grades; the timetable's `kind`, `hauled` and `resistance`.
void hauled_checks() {
    using namespace openrts;
    using namespace openrts::simulation;
    // An ЭП2К as its .eng gives it (MaxForce 3880 kN, MaxPower 3200 kW)
    // with 16 cars of 58 t (a coach's Friction of the installed content).
    formats::WagonDefinition engine;
    engine.name = "mdd_EP2K-025";
    engine.display_name = "ЭП2К-025";
    engine.mass = 135000.0f;
    engine.friction = {2300.0f, 0.0f, 6.0f, 1.35f, 1.75f};
    engine.engine.emplace();
    engine.engine->max_force = 3880000.0f;
    engine.engine->max_power = 3200000.0f;
    formats::WagonDefinition coach;
    coach.mass = 58000.0f;
    coach.friction = {785.0f, -0.1f, 5.0f, 10.6f, 1.55f};
    std::vector<const formats::WagonDefinition*> cars{&engine};
    for (int i = 0; i < 16; ++i) cars.push_back(&coach);
    const auto hauled = savpe_hauled(cars);
    check(hauled && hauled->locomotive == "ЭП2К-025" && hauled->cars == 16 && hauled->mass == 1063000.0f && hauled->force == 3880000.0f &&
              hauled->power == 3200000.0f && hauled->resistance.size() == savpe_resistance_steps,
          "a loco-hauled train from its cars: the locomotive, the cars it hauls, the mass, the traction");
    const std::vector<const formats::WagonDefinition*> coaches{&coach, &coach};
    check(!savpe_hauled(coaches), "no engine that pulls: no traction");
    if (!hauled) return;
    const float at100 = 10.0f * savpe_resistance_step;
    check(std::abs(hauled->resistance[10] - (running_resistance(engine, at100) + 16.0f * running_resistance(coach, at100))) < 0.5f &&
              std::abs(hauled->resistance_at(at100) - hauled->resistance[10]) < 0.5f && hauled->resistance[10] > hauled->resistance[0],
          "its resistance: each car's Friction as the train's step takes it");
    check(hauled->traction_at(0.0f, 1.0f) == 3880000.0f && std::abs(hauled->traction_at(20.0f, 1.0f) - 160000.0f) < 1.0f &&
              std::abs(hauled->traction_at(20.0f, 0.8f) - 128000.0f) < 1.0f,
          "its traction: the force up to the power's hyperbola, a share of it");

    // 110 km/h all along, strict at 100: up to it 223 s and 3.50 km at 0.15
    // m/s² (its traction less above about 60 km/h), down at 0.4 m/s² 69.4 s
    // and 965 m, the rest at 100 km/h.
    SavpeLimits flat;
    flat.posts = {{0.0, 110.0f / 3.6f}};
    const double strict = savpe_running_time(flat, 0.0, 6000.0, 0.0, 0.0f, savpe_passenger_strict, &*hauled);
    check(std::abs(strict - 348.1) < 1.0, "a passenger train at 0.15 m/s², capped by its traction, on the flat (" + std::to_string(strict) + " s)");
    const double easy = savpe_running_time(flat, 0.0, 6000.0, 0.0, 0.0f, savpe_passenger_easy, &*hauled);
    check(std::abs(easy - 415.1) < 1.0, "easy: 0.1 m/s² up, 20 km/h under, 0.25 m/s² down (" + std::to_string(easy) + " s)");
    const double unit = savpe_running_time(flat, 0.0, 6000.0, 0.0, 0.0f, savpe_strict);
    check(std::abs(unit - 262.3) < 1.0 && strict > unit + 20.0, "slower than a multiple unit (" + std::to_string(unit) + " s)");
    // 10 ‰ up and down under a 400 m train.
    SavpeLimits up = flat, down = flat;
    up.heights = {{0.0, 0.0}, {6000.0, 60.0}};
    down.heights = {{0.0, 60.0}, {6000.0, 0.0}};
    const double rising = savpe_running_time(up, 0.0, 6000.0, 400.0, 0.0f, savpe_passenger_strict, &*hauled);
    const double falling = savpe_running_time(down, 0.0, 6000.0, 400.0, 0.0f, savpe_passenger_strict, &*hauled);
    check(std::abs(rising - 395.6) < 1.5 && std::abs(falling - 343.3) < 1.5,
          "up a grade slower, down it quicker (" + std::to_string(rising) + " / " + std::to_string(falling) + " s)");
    check(savpe_running_time(up, 0.0, 6000.0, 400.0, 0.0f, savpe_strict) == savpe_running_time(flat, 0.0, 6000.0, 400.0, 0.0f, savpe_strict),
          "a multiple unit as before: no grades");
    // Too weak for 30 ‰: it crawls, the time stays finite.
    auto weak = *hauled;
    weak.force = 50000.0f;
    SavpeLimits steep = flat;
    steep.heights = {{0.0, 0.0}, {6000.0, 180.0}};
    const double crawl = savpe_running_time(steep, 0.0, 6000.0, 400.0, 0.0f, savpe_passenger_strict, &weak);
    check(std::isfinite(crawl) && crawl > 4000.0 && crawl < 4600.0, "too weak for a grade: it crawls (" + std::to_string(crawl) + " s)");

    // The timetable: a passenger one by its traction, without it at its rates alone.
    std::vector<SavpeStop> stops(2);
    stops[0].name = "A";
    stops[1].name = "B";
    auto timetable = savpe_new_timetable(stops);
    timetable.number = 6001;
    timetable.path = "A - B.pat";
    timetable.start = 12.0 * 3600.0;
    const std::vector<double> along = {0.0, 6000.0};
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    const double as_unit = timetable.stops[1].arrival;
    timetable.kind = SavpeTrainKind::passenger;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    const double own_rates = savpe_running_time(flat, 0.0, 6000.0, 0.0, 0.0f, savpe_passenger_strict);
    check(std::abs(own_rates - 343.3) < 1.0 && timetable.stops[1].arrival == savpe_round_arrival(43200.0 + own_rates + savpe_brake_test + savpe_red_ahead) && timetable.stops[1].arrival > as_unit,
          "a passenger train without its traction: 0.15 m/s² up, 0.4 down (" + std::to_string(own_rates) + " s)");
    timetable.hauled = hauled;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(timetable.stops[1].arrival == savpe_round_arrival(43200.0 + strict + savpe_brake_test + savpe_red_ahead) && timetable.stops[1].arrival > as_unit,
          "a passenger train's times by its traction");

    // Its lines in the file; a force typed over kept.
    timetable.hauled->force = 120000.0f;
    const auto text = savpe_write_timetables({timetable});
    const auto back = savpe_read_timetables(text);
    check(text.find("kind\tpassenger\n") != std::string::npos && text.find("hauled\t16\t1063.000\t120.000\t3200.000\tЭП2К-025\n") != std::string::npos &&
              text.find("\nresistance\t") != std::string::npos,
          "the `kind`, `hauled` and `resistance` lines written");
    check(back.size() == 1 && back[0].kind == SavpeTrainKind::passenger && back[0].hauled && back[0].hauled->cars == 16 &&
              back[0].hauled->locomotive == "ЭП2К-025" && std::abs(back[0].hauled->mass - 1063000.0f) < 1.0f &&
              std::abs(back[0].hauled->force - 120000.0f) < 1.0f && std::abs(back[0].hauled->power - 3200000.0f) < 1.0f &&
              back[0].hauled->resistance.size() == savpe_resistance_steps &&
              std::abs(back[0].hauled->resistance[10] - hauled->resistance[10]) < 0.1f && back[0].stops[1].arrival == timetable.stops[1].arrival,
          "and read back");
    SavpeTimetable plain;
    plain.number = 6003;
    const auto plain_text = savpe_write_timetables({plain});
    const auto plain_back = savpe_read_timetables(plain_text);
    check(plain_text.find("kind\t") == std::string::npos && plain_back.size() == 1 && plain_back[0].kind == SavpeTrainKind::multiple_unit &&
              !plain_back[0].hauled,
          "a multiple unit's: none of them");
}

// "Со всеми остановками, кроме" the stops a timetable leaves out (testers 2026-12-20).
void except_checks() {
    using namespace openrts::simulation;
    const std::string d = "SOUND/OPENRTS/SAVPE/route/";
    for (const char* name : {"кроме.wav", "Except.ogg", "крім.wav"}) {
        SavpeOwnVoices own;
        savpe_add_own_voices(own, {d + name});
        check(own.phrases.except == d + name && own.files.empty() && !own.empty(), "«кроме» by its name");
    }
    SavpePhrases phrases;
    phrases.all_stops = "vsemi.wav";
    phrases.except = "krome.wav";
    std::vector<SavpeStop> path(7);
    const char* names[] = {"A", "B", "C", "D", "E", "F", "G"};
    for (std::size_t i = 0; i < path.size(); ++i) {
        path[i].name = names[i];
        path[i].voice = std::string(names[i]) + ".wav";
        path[i].km = static_cast<float>(i);
    }
    auto all = savpe_all_stops_files(phrases, {});
    check(all.files == std::vector<std::string>{"vsemi.wav"} && !all.said_alone(), "no stop left out: «со всеми остановками» alone");
    all = savpe_all_stops_files(phrases, {path[2]});
    check(all.files == std::vector<std::string>{"vsemi.wav", "krome.wav", "C.wav"} && !all.said_alone(), "one left out: «кроме C»");
    all = savpe_all_stops_files(phrases, {path[1], path[3], path[4]});
    check(all.files == std::vector<std::string>{"vsemi.wav", "krome.wav", "B.wav", "D.wav", "E.wav"}, "several left out: each named in order");
    auto no_except = phrases;
    no_except.except.clear();
    all = savpe_all_stops_files(no_except, {path[2]});
    check(all.files == std::vector<std::string>{"vsemi.wav"} && all.except_missing && all.silent.empty(),
          "no «кроме» file: «со всеми остановками» alone, the file told missing");
    auto silent = path[3];
    silent.voice.clear();
    all = savpe_all_stops_files(phrases, {path[2], silent});
    check(all.files == std::vector<std::string>{"vsemi.wav"} && !all.except_missing && all.silent == std::vector<std::string>{"D"},
          "a stop left out without a voice: alone, its name told");
    auto no_all = phrases;
    no_all.all_stops.clear();
    all = savpe_all_stops_files(no_all, {path[2]});
    check(all.files.empty() && !all.said_alone(), "no «со всеми остановками» file: nothing");
    // "Со всеми остановками, кроме" in one recording (Pavlovsk's welcomeExcept.wav).
    auto joined = no_except;
    joined.all_stops_except = "welcomeExcept.wav";
    all = savpe_all_stops_files(joined, {path[2], path[4]});
    check(all.files == std::vector<std::string>{"welcomeExcept.wav", "C.wav", "E.wav"} && !all.said_alone(),
          "«со всеми остановками, кроме» in one recording, then the stops");
    all = savpe_all_stops_files(joined, {});
    check(all.files == std::vector<std::string>{"vsemi.wav"}, "none left out: «со всеми остановками», not the joined one");
    auto own_except = joined;
    own_except.except = "krome.wav";
    all = savpe_all_stops_files(own_except, {path[2]});
    check(all.files == std::vector<std::string>{"vsemi.wav", "krome.wav", "C.wav"}, "an own «кроме» over the joined recording");

    // More passed than made (testers 2026-12-22): "без остановок, кроме"
    // the stops made; an express "с остановками" and them.
    for (const char* name : {"без остановок.wav", "No_Stops.ogg", "без зупинок.wav"}) {
        SavpeOwnVoices own;
        savpe_add_own_voices(own, {d + name});
        check(own.phrases.no_stops == d + name && own.files.empty() && !own.empty(), std::string("«без остановок» by its name: ") + name);
    }
    for (const char* name : {"с остановками.wav", "with_stops.mp3", "із зупинками.wav", "з зупинками.wav"}) {
        SavpeOwnVoices own;
        savpe_add_own_voices(own, {d + name});
        check(own.phrases.with_stops == d + name && own.files.empty() && !own.empty(), std::string("«с остановками» by its name: ") + name);
    }
    auto fast = phrases;
    fast.no_stops = "bez.wav";
    fast.with_stops = "s.wav";
    // From B to G: C, D, E passed, F made.
    auto form = savpe_stops_files(fast, {path[2], path[3], path[4]}, {path[5]}, false);
    check(form.form == SavpeStopsForm::no_stops && form.files == std::vector<std::string>{"bez.wav", "krome.wav", "F.wav"},
          "more passed than made: «без остановок, кроме F»");
    form = savpe_stops_files(fast, {path[2], path[3], path[4]}, {path[5]}, true);
    check(form.form == SavpeStopsForm::with_stops && form.files == std::vector<std::string>{"s.wav", "F.wav"}, "an express: «с остановками F»");
    form = savpe_stops_files(fast, {path[2], path[3]}, {}, true);
    check(form.form == SavpeStopsForm::no_stops && form.files == std::vector<std::string>{"bez.wav"}, "none made: «без остановок» alone");
    form = savpe_stops_files(fast, {path[2]}, {path[3]}, true);
    check(form.form == SavpeStopsForm::all_stops && form.files == std::vector<std::string>{"vsemi.wav", "krome.wav", "C.wav"},
          "as many made as passed: «со всеми остановками, кроме C», an express or not");
    auto no_with = fast;
    no_with.with_stops.clear();
    form = savpe_stops_files(no_with, {path[2], path[3], path[4]}, {path[5]}, true);
    check(form.form == SavpeStopsForm::no_stops && form.with_stops_missing && form.files.front() == "bez.wav",
          "an express without «с остановками»: «без остановок, кроме», the file told missing");
    form = savpe_stops_files(phrases, {path[2], path[3], path[4]}, {path[5]}, false);
    check(form.form == SavpeStopsForm::all_stops && form.no_stops_missing &&
              form.files == std::vector<std::string>{"vsemi.wav", "krome.wav", "C.wav", "D.wav", "E.wav"},
          "no «без остановок» file: «со всеми остановками, кроме» them, the file told missing");
    auto quiet = path[5];
    quiet.voice.clear();
    form = savpe_stops_files(fast, {path[2], path[3], path[4]}, {quiet}, true);
    check(form.form == SavpeStopsForm::all_stops && form.silent_made == std::vector<std::string>{"F"} && form.files.front() == "vsemi.wav",
          "a stop made without a voice: «со всеми остановками, кроме», its name told");

    // Left out: unticked between the first and the last ticked stop.
    SavpeTimetable timetable;
    timetable.number = 7161;
    for (const auto& s : path) timetable.stops.push_back({.name = s.name, .km = s.km});
    for (const std::size_t i : {0u, 2u, 3u, 6u}) timetable.stops[i].stops = false; // starts at B, ends at F
    const auto matched = savpe_match_stops(timetable, path);
    auto out = savpe_left_out(timetable, path, matched);
    check(out.size() == 2 && out[0].name == "C" && out[1].name == "D", "left out: C and D, not A before the start nor G after the end");
    timetable.stops[2].stops = timetable.stops[3].stops = true;
    check(savpe_left_out(timetable, path, savpe_match_stops(timetable, path)).empty(), "every stop between ticked: none left out");
    // An express only with more passed than made between the first and the last.
    {
        auto t = timetable;
        for (auto& s : t.stops) s.stops = true;
        t.stops[2].stops = t.stops[3].stops = t.stops[4].stops = false; // A to G: B and F made, C, D, E passed
        const auto counts = savpe_stop_counts(t);
        check(counts.made == 2 && counts.passed == 3 && savpe_express_allowed(t), "an express allowed: 3 passed, 2 made");
        t.stops[4].stops = true;
        check(!savpe_express_allowed(t), "an express not allowed: 2 passed, 3 made");
        t.express = true;
        const auto back = savpe_read_timetables(savpe_write_timetables({t}));
        check(back.size() == 1 && back[0].express, "the express written and read back");
        t.express = false;
        check(!savpe_read_timetables(savpe_write_timetables({t}))[0].express, "not an express read back");
    }

    // The welcome at the first ПУСК says them.
    SavpeVoiceLine line;
    line.next = "sled.wav";
    line.doors = "dver.wav";
    line.welcome = "welk.wav";
    line.all_stops = "vsemi.wav";
    auto device_phrases = savpe_line_phrases(line);
    device_phrases.except = "krome.wav";
    SavpeDevice device({path[1], path[4], path[5]}, {1000.0, 3000.0, 6000.0}, device_phrases);
    device.set_left_out({path[2], path[3]});
    device.set_keyed(true);
    device.update(990.0, 0.0f, 0.1f);
    const auto said = device.go();
    check(said.size() == 1 && said[0].kind == SavpeAnnouncement::Kind::welcome &&
              said[0].files == std::vector<std::string>{"welk.wav", "F.wav", "vsemi.wav", "krome.wav", "C.wav", "D.wav"},
          "the welcome: «со всеми остановками, кроме C, D»");
    {
        auto p = device_phrases;
        p.no_stops = "bez.wav";
        p.with_stops = "s.wav";
        SavpeDevice express({path[1], path[5], path[6]}, {1000.0, 6000.0, 7000.0}, p);
        express.set_left_out({path[2], path[3], path[4]});
        express.set_express(true);
        check(express.welcome_files() == std::vector<std::string>{"welk.wav", "G.wav", "s.wav", "F.wav"}, "an express's welcome: «с остановками F»");
        express.set_express(false);
        check(express.welcome_files() == std::vector<std::string>{"welk.wav", "G.wav", "bez.wav", "krome.wav", "F.wav"},
              "not an express: «без остановок, кроме F»");
    }
    SavpeDevice plain({path[1], path[4], path[5]}, {1000.0, 3000.0, 6000.0}, device_phrases);
    plain.set_keyed(true);
    plain.update(990.0, 0.0f, 0.1f);
    const auto plain_said = plain.go();
    check(plain_said.size() == 1 && plain_said[0].files == std::vector<std::string>{"welk.wav", "F.wav", "vsemi.wav"},
          "without stops left out: as before");
}

void key_beep_checks() {
    using namespace openrts;
    const auto parsed = formats::parse_sound_script(R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    ScalabiltyGroup( 5
        Streams ( 2
            Stream ( Volume ( 2.0 ) Triggers ( 2
                Discrete_Trigger ( 3499 PlayOneShot ( 1 File ( "SAVPE_PICK.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 3498 PlayOneShot ( 1 File ( "ITP_PICK.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
            Stream ( Triggers ( 1
                Discrete_Trigger ( 2001 PlayOneShot ( 1 File ( "m/1.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
        )
    )
)
)");
    check(simulation::savpe_key_beep_codes(parsed) == std::vector<std::uint32_t>{3499}, "the САВПЭ's key beep code (SAVPE_PICK), not the ИТП's");
}

} // namespace

// A consist whose САВПЭ Usavp.dll also runs other devices keeps the
// installed one (testers 2026-12-15: openRTS's in v0.74.0 left the ЭД4М's
// ИТП dark; 2026-12-24: the ЭР9П's roller route board did not turn).
void itp_checks() {
    using namespace openrts;
    using trainplugin::LegacyConsist;
    formats::AuxLibraryDefinition usavp;
    usavp.module = "..\\Libraries\\Usavp\\Usavp.dll";
    usavp.parameters = {{"USAVP_SW", 14.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"ITP_F1B", 154.0f, {}}};
    formats::EngineDefinition with_itp;
    with_itp.aux_libraries.push_back(usavp);
    check(LegacyConsist::savpe_runs_other_devices(with_itp), "ЭД4М: Usavp.dll with ITP_ keys runs an ИТП");
    usavp.parameters = {{"USAVP_SW", 14.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"USAVP_TRAIN", 0.0f, "эр9"}};
    formats::EngineDefinition without_itp;
    without_itp.aux_libraries.push_back(usavp);
    check(!LegacyConsist::savpe_runs_other_devices(without_itp), "ЭП2К: Usavp.dll with the САВПЭ's keys alone, openRTS's САВПЭ takes it");
    // The ЭР9П-106's: the САВПЭ and the roller route board (PMU_*), the
    // rollers turned by the DLL on «Рулон вверх» / «Рулон вниз».
    usavp.parameters = {{"USAVP_SW", 14.0f, {}},  {"USAVP_LAMP", 502.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"PMU_DISP1", 601.0f, {}},
                        {"PMU_DISP2", 602.0f, {}}, {"PMU_RU2", 141.0f, {}},    {"PMU_RD2", 142.0f, {}}};
    formats::EngineDefinition with_board;
    with_board.aux_libraries.push_back(usavp);
    check(LegacyConsist::has_savpe(with_board) && LegacyConsist::savpe_runs_other_devices(with_board),
          "ЭР9П-106: Usavp.dll with PMU_ keys runs the route board, kept");
    formats::AuxLibraryDefinition other = usavp;
    other.module = "..\\Libraries\\Usavpl\\Usavpl.dll";
    other.parameters = {{"USAVP_SW", 14.0f, {}}, {"itp_f1b", 154.0f, {}}};
    formats::EngineDefinition other_library;
    other_library.aux_libraries.push_back(other);
    check(!LegacyConsist::savpe_runs_other_devices(other_library), "ITP keys of another library are not the САВПЭ's");
    formats::AuxLibraryDefinition pmu = usavp;
    pmu.parameters = {{"PMU_DISP1", 601.0f, {}}, {"PMU_RU1", 144.0f, {}}};
    formats::EngineDefinition board_alone;
    board_alone.aux_libraries.push_back(pmu);
    check(!LegacyConsist::savpe_runs_other_devices(board_alone), "ЭР9-03: the route board alone, no САВПЭ to keep it for");
}

// A train has a САВПЭ where its Usavp.dll names the САВПЭ's «Сеть» or
// screen (testers 2026-12-24: on an ЭР9П without one the welcome came at
// the start, as if a train had been entered): the ЭР9П-106's (the САВПЭ
// and the ПМУ), not the ЭР9П-195's (the ПМУ alone) nor the ЭП2Д's.
void fitted_checks() {
    using namespace openrts;
    using trainplugin::LegacyConsist;
    formats::AuxLibraryDefinition usavp;
    usavp.module = "../mdd_Libraries/Usavp/Usavp.dll";
    usavp.sound = "../mdd_Libraries/Usavp/Usavp.sms";
    usavp.parameters = {{"USAVP_SW", 14.0f, {}},  {"USAVP_LAMP", 502.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"USAVP_START", 21.0f, {}},
                        {"USAVP_STB", 106.0f, {}}, {"PMU_DISP1", 601.0f, {}},  {"PMU_DISP2", 602.0f, {}}};
    check(LegacyConsist::is_savpe_library(usavp), "ЭР9П-106: Usavp.dll with its «Сеть» and screen is a САВПЭ");
    formats::EngineDefinition er9p_106;
    er9p_106.aux_libraries.push_back(usavp);
    check(LegacyConsist::has_savpe(er9p_106), "ЭР9П-106 has a САВПЭ");
    formats::AuxLibraryDefinition pmu = usavp;
    pmu.parameters = {{"PMU_DISP1", 601.0f, {}}, {"PMU_DISP2", 602.0f, {}}, {"PMU_RU1", 144.0f, {}}, {"PMU_RD1", 145.0f, {}}};
    formats::EngineDefinition er9p_195;
    er9p_195.aux_libraries.push_back(pmu);
    check(!LegacyConsist::is_savpe_library(pmu) && !LegacyConsist::has_savpe(er9p_195),
          "ЭР9П-195: Usavp.dll and its script for the ПМУ alone: no САВПЭ");
    formats::AuxLibraryDefinition mode = usavp;
    mode.parameters = {{"USAVP_MODE", 1.0f, {}}};
    check(!LegacyConsist::is_savpe_library(mode), "ЭП2Д: Usavp.dll with USAVP_MODE alone: no САВПЭ");
    formats::EngineDefinition ep2d;
    ep2d.aux_libraries.push_back(mode);
    check(LegacyConsist::is_informer_library(mode) && LegacyConsist::has_informer(ep2d) && !LegacyConsist::has_savpe(ep2d),
          "... but an informer without a screen of its own");
    check(!LegacyConsist::has_informer(er9p_106) && !LegacyConsist::has_informer(er9p_195), "neither ЭР9П has one: a САВПЭ, a ПМУ");
    formats::AuxLibraryDefinition both = usavp;
    both.parameters.push_back({"USAVP_MODE", 1.0f, {}});
    check(!LegacyConsist::is_informer_library(both), "a САВПЭ with its screen and USAVP_MODE is a САВПЭ");
    formats::AuxLibraryDefinition no_mode = mode;
    no_mode.parameters = {{"usavp_mode", 0.0f, {}}};
    check(!LegacyConsist::is_informer_library(no_mode), "USAVP_MODE 0: none");
    formats::AuxLibraryDefinition elsewhere = mode;
    elsewhere.module = "../mdd_Libraries/Brakes/Brakes.dll";
    check(!LegacyConsist::is_informer_library(elsewhere), "another library's USAVP_MODE: none");
    // Its train's number, from the КЛУБ.
    {
        simulation::InformerNumber n;
        check(!n.step(0, 0), "no number entered: nothing taken");
        check(n.step(6651, 0) == 6651u, "a number entered: taken");
        check(!n.step(6651, 0) && !n.step(6651, 6651), "... once, with a timetable or without");
        check(!n.step(0, 6651), "the other cab's КЛУБ, no number in it: the train goes on by its timetable");
        check(!n.step(6651, 6651), "... and the first cab's again: the same number, not a new one");
        check(n.step(6652, 6651) == 6652u, "another number: another timetable");
        n.reset();
        check(!n.step(6700, 6651) && !n.step(6700, 6651), "a saved game: its own timetable stays, the КЛУБ's number was there before");
        check(n.step(6701, 6651) == 6701u, "... till another is entered");
        n.reset();
        check(n.step(6651, 0) == 6651u, "a number in the КЛУБ from the start and no timetable: taken");
    }
    formats::AuxLibraryDefinition screen = usavp;
    screen.parameters = {{"usavp_disp", 499.0f, {}}};
    check(LegacyConsist::is_savpe_library(screen), "its screen alone (any case) is a САВПЭ");
    formats::AuxLibraryDefinition locomotive = usavp;
    locomotive.module = "../mdd_Libraries/Usavpl/Usavpl.dll";
    check(!LegacyConsist::is_savpe_library(locomotive), "the locomotives' Usavpl.dll is not this САВПЭ");
    formats::EngineDefinition none;
    check(!LegacyConsist::has_savpe(none), "no libraries: no САВПЭ");
}

// Matching a line's voices to the route's stops (testers 2026-12-17: on the
// Moscow line names a stop out, numbered phrases silent, other routes'
// lines by chance): line 20 of parts with two trains right and one a stop
// out, a train of numbered phrases; line 29 of numbered phrases both ways.
const char* const votes_script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    NamedTriggersTable (
        "MDD_INFO_R20_6001_NUMBER" 6001
        "MDD_INFO_R20_6001_COUNT" 4
        "MDD_INFO_R20_6001_S1_SOUND" 11
        "MDD_INFO_R20_6001_S1_POS" 0
        "MDD_INFO_R20_6001_S2_SOUND" 12
        "MDD_INFO_R20_6001_S2_POS" 100
        "MDD_INFO_R20_6001_S3_SOUND" 13
        "MDD_INFO_R20_6001_S3_POS" 0
        "MDD_INFO_R20_6001_S4_SOUND" 14
        "MDD_INFO_R20_6001_S4_POS" 120
        "MDD_INFO_R20_6003_NUMBER" 6003
        "MDD_INFO_R20_6003_COUNT" 4
        "MDD_INFO_R20_6003_S1_SOUND" 11
        "MDD_INFO_R20_6003_S1_POS" 0
        "MDD_INFO_R20_6003_S2_SOUND" 12
        "MDD_INFO_R20_6003_S2_POS" 100
        "MDD_INFO_R20_6003_S3_SOUND" 13
        "MDD_INFO_R20_6003_S3_POS" 0
        "MDD_INFO_R20_6003_S4_SOUND" 14
        "MDD_INFO_R20_6003_S4_POS" 120
        "MDD_INFO_R20_6005_NUMBER" 6005
        "MDD_INFO_R20_6005_COUNT" 2
        "MDD_INFO_R20_6005_S1_SOUND" 13
        "MDD_INFO_R20_6005_S1_POS" 0
        "MDD_INFO_R20_6005_S2_SOUND" 14
        "MDD_INFO_R20_6005_S2_POS" 100
        "MDD_INFO_R20_6007_NUMBER" 6007
        "MDD_INFO_R20_6007_COUNT" 4
        "MDD_INFO_R20_6007_S1_SOUND" 15
        "MDD_INFO_R20_6007_S1_POS" 0
        "MDD_INFO_R20_6007_S2_SOUND" 16
        "MDD_INFO_R20_6007_S2_POS" 100
        "MDD_INFO_R20_6007_S3_SOUND" 17
        "MDD_INFO_R20_6007_S3_POS" 0
        "MDD_INFO_R20_6007_S4_SOUND" 18
        "MDD_INFO_R20_6007_S4_POS" 130
        "MDD_INFO_R29_6703_NUMBER" 6703
        "MDD_INFO_R29_6703_COUNT" 3
        "MDD_INFO_R29_6703_S1_SOUND" 31
        "MDD_INFO_R29_6703_S1_POS" 500
        "MDD_INFO_R29_6703_S2_SOUND" 32
        "MDD_INFO_R29_6703_S2_POS" 520
        "MDD_INFO_R29_6703_S3_SOUND" 33
        "MDD_INFO_R29_6703_S3_POS" 540
        "MDD_INFO_R29_6704_NUMBER" 6704
        "MDD_INFO_R29_6704_COUNT" 3
        "MDD_INFO_R29_6704_S1_SOUND" 41
        "MDD_INFO_R29_6704_S1_POS" 540
        "MDD_INFO_R29_6704_S2_SOUND" 42
        "MDD_INFO_R29_6704_S2_POS" 520
        "MDD_INFO_R29_6704_S3_SOUND" 43
        "MDD_INFO_R29_6704_S3_POS" 500
    )
    ScalabiltyGroup( 5
        Streams ( 1
            Stream ( Triggers ( 14
                Discrete_Trigger ( 11 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/nara.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 12 PlayOneShot ( 3 File ( "m/nara.wav" -1 ) File ( "m/sled.wav" -1 ) File ( "m/latysh.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 13 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/latysh.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 14 PlayOneShot ( 3 File ( "m/latysh.wav" -1 ) File ( "m/sled.wav" -1 ) File ( "m/vorsino.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 15 PlayOneShot ( 1 File ( "m/86.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 16 PlayOneShot ( 1 File ( "m/87.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 17 PlayOneShot ( 1 File ( "m/88.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 18 PlayOneShot ( 1 File ( "m/89.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 31 PlayOneShot ( 1 File ( "up/1.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 32 PlayOneShot ( 1 File ( "up/2.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 33 PlayOneShot ( 1 File ( "up/3.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 41 PlayOneShot ( 1 File ( "dn/1.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 42 PlayOneShot ( 1 File ( "dn/2.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 43 PlayOneShot ( 1 File ( "dn/3.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
        )
    )
)
)";

void voice_checks() {
    using namespace openrts;
    check(simulation::savpe_name_key("о.п. Калачёво") == "kalachevo" && simulation::savpe_name_key("Калачево") == "kalachevo",
          "a name's key: the halt's mark off, ё as е, in Latin letters");
    check(simulation::savpe_name_key("о.п. 343 км") == "343km" && simulation::savpe_name_key("343км") == "343km",
          "a kilometre's halt");
    check(simulation::savpe_name_key("Пл.140км.") == "140km" && simulation::savpe_name_key("pl_140_km") == "140km",
          "a platform's mark either way");
    check(simulation::savpe_name_key("Москва-Сорт-Киевская") == "moskvasortkievskaja", "words joined");
    check(simulation::savpe_names_agree("matveev", "matveevskaja") && simulation::savpe_names_agree("bekasovo1", "bekasovo") &&
              !simulation::savpe_names_agree("140km", "167km") && !simulation::savpe_names_agree("nara", "latysh") &&
              !simulation::savpe_names_agree("kaluga1", "kaluga2") && !simulation::savpe_names_agree("", "nara"),
          "names agreeing: the script's short names, not other numbers");

    const auto parsed = formats::parse_sound_script(votes_script);
    check(parsed.ok(), "the votes' script parses");
    const auto lines = simulation::savpe_voice_lines(parsed);
    check(lines.size() == 2, "two lines");
    if (lines.size() != 2) return;
    // 2026-12-21: the odd trains' way by the line's own trains (6001, 6003,
    // 6007 with the km rising; 6703 rising and 6704 falling agree).
    check(lines[0].odd_direction == 1 && lines[1].odd_direction == 1, "the odd trains' way from the line's own timetables");
    // Нара at 10.0 km: 6001 and 6003 say "nara" there, 6005 (a stop out) "latysh".
    const auto& moscow = lines[0];
    const auto nara = std::find_if(moscow.points.begin(), moscow.points.end(),
                                   [](const auto& p) { return p.km == 10.0f && p.name == "m/nara.wav"; });
    check(nara != moscow.points.end() && nara->weight == 2, "the same phrase at the same km: its trains counted");
    std::vector<simulation::SavpeStop> stops(4);
    const char* names[] = {"Нара", "Латышская", "Пл. 13 км", "Ворсино"};
    const float kms[] = {10.0f, 12.05f, 13.0f, 14.6f};
    for (std::size_t i = 0; i < 4; ++i) {
        stops[i].name = names[i];
        stops[i].km = kms[i];
    }
    check(simulation::match_savpe_voices(stops, lines) == 0, "line 20 by its names");
    check(stops[0].voice == "m/nara.wav" && stops[1].voice == "m/latysh.wav",
          "each stop the name most trains give it, not the one a train a stop out does");
    check(stops[2].voice.empty() && stops[2].approach == std::vector<std::string>{"m/88.wav"} && stops[2].arrival.empty(),
          "a stop of a numbered train's alone: its leaving phrase; not its arrival one, the train ends there, the route goes on");
    check(!stops[3].voiced(), "no voice 0.6 km off by km, none by its name further");
    check(stops[0].arrival.size() == 3 && stops[1].arrival.empty(),
          "the arrival phrase of a train whose next stop is the route's (Латышская's trains end there)");
    simulation::SavpeDevice device(stops, {1000.0, 3000.0, 4000.0, 6000.0}, &moscow);
    check(device.departure_files(2) == std::vector<std::string>{"m/88.wav"}, "leaving for a stop of whole phrases: its phrase");
    check(device.departure_files(1) == std::vector<std::string>{"m/sled.wav", "m/latysh.wav", "m/dver.wav"}, "leaving for one of parts");
    // The route ending at the numbered train's last stop: its arrival phrase too.
    auto ending = stops;
    ending.pop_back();
    simulation::match_savpe_voices(ending, lines);
    check(ending[2].arrival == std::vector<std::string>{"m/89.wav"}, "the arrival phrase of a train ending where the route does");

    // Files not installed (testers 2026-12-17: the Moscow line's names are
    // not in every installation): a phrase missing one dropped, the parts
    // there kept, a point left with nothing dropped.
    auto there = lines;
    simulation::savpe_keep_existing(there, [](const std::string& f) { return f != "m/dver.wav" && f != "m/86.wav" && f != "m/87.wav"; });
    check(there[0].next == "m/sled.wav" && there[0].doors.empty() && !there[0].made_of_parts(), "a common phrase not installed dropped");
    check(there[0].points.size() + 1 == moscow.points.size() &&
              std::none_of(there[0].points.begin(), there[0].points.end(), [](const auto& p) { return p.approach.size() == 3; }),
          "the leaving phrases with \"двери закрываются\" dropped, the numbered point at 10 km gone");
    auto parts = stops;
    check(simulation::match_savpe_voices(parts, there) == 0 && parts[1].voice == "m/latysh.wav" && parts[1].approach.empty(),
          "the names there still fit");
    simulation::SavpeDevice installed(parts, {1000.0, 3000.0, 4000.0, 6000.0}, &there[0]);
    check(installed.departure_files(1) == std::vector<std::string>{"m/sled.wav", "m/latysh.wav"}, "leaving for Латышская: the parts installed");
    // One file named by the stop (line 33's) is its name alone: taken
    // whatever the train's next stop.
    simulation::SavpeVoiceLine names_alone;
    names_alone.route = 33;
    names_alone.points = {{.km = 10.0f, .arrival = {"k/zenkovo.wav"}, .then_km = 12.0f}, {.km = 12.0f, .arrival = {"k/kalachevo.wav"}}};
    std::vector<simulation::SavpeStop> kuzbass(3);
    const char* kuzbass_names[] = {"Зеньково", "о.п. Калачёво", "о.п. Шарап"};
    for (std::size_t i = 0; i < 3; ++i) {
        kuzbass[i].name = kuzbass_names[i];
        kuzbass[i].km = 10.0f + 2.0f * static_cast<float>(i);
    }
    check(simulation::match_savpe_voices(kuzbass, {names_alone}) == 0 && kuzbass[1].arrival == std::vector<std::string>{"k/kalachevo.wav"},
          "a stop's name alone: its arrival phrase though its train ends there");

    // Line 29 of numbered phrases: the trains of the route's way.
    std::vector<simulation::SavpeStop> up(3);
    for (std::size_t i = 0; i < 3; ++i) {
        up[i].name = std::string("X") + static_cast<char>('a' + i);
        up[i].km = 50.0f + 2.0f * static_cast<float>(i);
    }
    check(simulation::match_savpe_voices(up, lines) == 1, "numbered phrases: three stops near them fit");
    check(up[1].arrival == std::vector<std::string>{"up/2.wav"}, "the phrase of the trains going the route's way");
    // A train's next stop the route goes by: its arrival phrase not taken
    // (testers 2026-12-17: "Переделкино, следующая Лесной Городок").
    std::vector<simulation::SavpeStop> by = {up[0], up[2]};
    check(simulation::match_savpe_voices(by, lines) == 1 && by[0].arrival.empty() && by[1].arrival == std::vector<std::string>{"up/3.wav"},
          "the trains stop at Xb, the route does not: no arrival phrase at Xa; at the last, the trains' last");
    // A point by the platform's near end, where the train comes to it (its km
    // is the far end's), and the next stop of a train that calls at the stop
    // before, further off (2026-12-31: Воротынск, Калуга-2).
    {
        simulation::SavpeVoiceLine train;
        train.route = 20;
        const float kms[] = {50.0f, 52.0f, 54.0f, 56.5f, 59.0f};
        for (int i = 0; i < 5; ++i)
            train.points.push_back({.km = kms[i], .approach = {"t/" + std::to_string(i) + ".wav"}, .direction = 1, .then_km = i < 4 ? kms[i + 1] : -1.0f});
        std::vector<simulation::SavpeStop> way(5);
        const float ends[] = {50.0f, 52.1f, 54.1f, 56.95f, 59.7f};
        for (std::size_t i = 0; i < 5; ++i) {
            way[i].name = std::string("Z") + static_cast<char>('a' + i);
            way[i].km = ends[i];
            way[i].length = 350.0;
            way[i].km_from = ends[i] - 0.35f;
        }
        check(simulation::match_savpe_voices(way, {train}) == 0 && way[0].approach == std::vector<std::string>{"t/0.wav"}, "a numbered train's line");
        check(way[3].approach == std::vector<std::string>{"t/3.wav"}, "0.45 km from the far end, 0.1 km from the platform: its phrase");
        check(way[4].approach == std::vector<std::string>{"t/4.wav"}, "0.35 km from the platform, the train's next stop after the one before: its phrase");
        way.erase(way.begin() + 3);
        check(simulation::match_savpe_voices(way, {train}) == 0 && !way[3].voiced(), "the train has a stop between them the route has not: not taken");
    }
    // Two stops near numbered phrases among more: another line's km by chance.
    std::vector<simulation::SavpeStop> other(5);
    for (std::size_t i = 0; i < 5; ++i) {
        other[i].name = std::string("Y") + static_cast<char>('a' + i);
        other[i].km = 48.0f + 2.0f * static_cast<float>(i) + (i == 1 || i == 2 ? 0.0f : 0.9f);
    }
    check(simulation::match_savpe_voices(other, lines) == -1, "two stops of five near numbered phrases: not that line");
}

// Own voices: sound files named by the stops (docs/savpe.md, "Own voices").
void own_voice_checks() {
    using namespace openrts::simulation;
    const std::string d = "SOUND/OPENRTS/SAVPE/route/";
    SavpeOwnVoices own;
    savpe_add_own_voices(own, {d + "Нара.wav", d + "слНара.wav", d + "Следующая.wav", d + "двери закрываются.ogg", d + "конечная.wav",
                               d + "Добро пожаловать.wav", d + "readme.txt", d + "Слюдянка.wav", d + "Москва-Сорт.mp3"});
    check(own.phrases.next == d + "Следующая.wav" && own.phrases.doors == d + "двери закрываются.ogg" && own.phrases.terminus == d + "конечная.wav" &&
              own.phrases.welcome == d + "Добро пожаловать.wav" && own.phrases.all_stops.empty(),
          "the common phrases by their names");
    check(own.files.size() == 4, "the stops' files, a text file aside");
    SavpeOwnVoices later = own;
    savpe_add_own_voices(later, {"ROUTES/r/SOUND/SAVPE/нара.ogg"});
    check(later.files.size() == 4 && later.files[0].second == "ROUTES/r/SOUND/SAVPE/нара.ogg", "a later folder's file of the same name wins");
    std::vector<SavpeStop> stops(4);
    const char* names[] = {"Нара", "Слюдянка", "о.п. Новая", "Москва-Сорт-Киевская"};
    for (std::size_t i = 0; i < 4; ++i) {
        stops[i].name = names[i];
        stops[i].approach = {"m/sled.wav", "m/x.wav", "m/dver.wav"}; // the installed voice it had
    }
    check(savpe_apply_own_voices(stops, own) == 3, "three stops voiced by own files");
    check(stops[0].own && stops[0].voice == d + "Нара.wav" && stops[0].approach == std::vector<std::string>{d + "слНара.wav"},
          "a stop's name and its whole departure phrase");
    check(stops[1].voice == d + "Слюдянка.wav" && stops[1].approach.empty(), "a name beginning with \"сл\" is a name");
    check(!stops[2].own && stops[2].approach.size() == 3, "no own file: the installed voice kept");
    check(stops[3].voice == d + "Москва-Сорт.mp3", "a file named by the beginning of a stop's name");
    {
        // A name of three letters (testers 2026-12-24): its file whole, not a beginning of one.
        SavpeOwnVoices short_names;
        savpe_add_own_voices(short_names, {d + "зип.wav", d + "Мжк.wav"});
        std::vector<SavpeStop> halts(3);
        halts[0].name = "о.п. ЗИП";
        halts[1].name = "МЖК";
        halts[2].name = "ЗИП-2 Сады";
        check(savpe_apply_own_voices(halts, short_names) == 2 && halts[0].voice == d + "зип.wav" && halts[1].voice == d + "Мжк.wav" &&
                  halts[2].voice.empty(),
              "a stop of a three-letter name by its file; a longer name not by its three-letter beginning");
    }
    SavpePhrases phrases;
    phrases.next = own.phrases.next;
    phrases.doors = own.phrases.doors;
    phrases.terminus = own.phrases.terminus;
    phrases.welcome = own.phrases.welcome;
    stops.erase(stops.begin() + 2);
    SavpeDevice device(stops, {1000.0, 3000.0, 6000.0}, phrases);
    check(device.departure_files(0) == std::vector<std::string>{d + "слНара.wav"}, "leaving for Нара: its own whole phrase");
    check(device.departure_files(1) == std::vector<std::string>{d + "Следующая.wav", d + "Слюдянка.wav", d + "двери закрываются.ogg"},
          "leaving for Слюдянка: следующая, the name, двери закрываются");
    check(device.arrival_files(0) == std::vector<std::string>{d + "Нара.wav", d + "Следующая.wav", d + "Слюдянка.wav"},
          "arriving at Нара: its name, следующая, the next");
    check(device.arrival_files(2).empty() && device.terminus_files() == std::vector<std::string>{d + "Москва-Сорт.mp3"} &&
              device.terminus_stop_files() == std::vector<std::string>{d + "Москва-Сорт.mp3", d + "конечная.wav"},
          "the last: ahead its name, after the stop its name, конечная");
    {
        // Before the last one's name and after it all (testers 2026-12-21), "конечная" left out.
        SavpeOwnVoices ends;
        savpe_add_own_voices(ends, {d + "Перед конечной.wav", d + "вещи.ogg"});
        check(ends.phrases.before_terminus == d + "Перед конечной.wav" && ends.phrases.belongings == d + "вещи.ogg" && ends.files.empty() &&
                  !ends.empty(),
              "«перед конечной» and «вещи» by their names");
        for (const char* name : {"before_terminus.wav", "перед кінцевою.wav"}) {
            SavpeOwnVoices other;
            savpe_add_own_voices(other, {d + name});
            check(other.phrases.before_terminus == d + name, std::string("«перед конечной» as ") + name);
        }
        for (const char* name : {"Belongings.mp3", "речі.wav"}) {
            SavpeOwnVoices other;
            savpe_add_own_voices(other, {d + name});
            check(other.phrases.belongings == d + name, std::string("«вещи» as ") + name);
        }
        auto ending = phrases;
        ending.terminus.clear();
        ending.before_terminus = ends.phrases.before_terminus;
        ending.belongings = ends.phrases.belongings;
        const SavpeDevice last(stops, {1000.0, 3000.0, 6000.0}, ending);
        check(last.terminus_files() == std::vector<std::string>{d + "Перед конечной.wav", d + "Москва-Сорт.mp3", d + "вещи.ogg"},
              "the last ahead: перед конечной, its name, вещи");
        check(last.terminus_stop_files() == std::vector<std::string>{d + "Москва-Сорт.mp3"}, "after the stop, no конечная: its name");
        check(last.arrival_files(0) == device.arrival_files(0), "the others as they were");
        ending.terminus = phrases.terminus;
        SavpeDevice all(stops, {1000.0, 3000.0, 6000.0}, ending);
        check(all.terminus_files() == last.terminus_files() && all.arrival_files(2).empty() &&
                  all.terminus_stop_files() == std::vector<std::string>{d + "Москва-Сорт.mp3", d + "конечная.wav"},
              "with all four, ahead: конечная after the stop");
        all.set_terminus_ahead(false);
        check(all.terminus_files().empty() && all.arrival_files(2) == std::vector<std::string>{d + "Москва-Сорт.mp3", d + "конечная.wav"} &&
                  all.terminus_stop_files() == std::vector<std::string>{d + "Москва-Сорт.mp3", d + "конечная.wav", d + "вещи.ogg"},
              "not ahead: its name, конечная on arriving; these and вещи after the stop");
    }
    check(device.welcome_files() == std::vector<std::string>{d + "Добро пожаловать.wav", d + "Москва-Сорт.mp3"}, "the welcome");
    check(savpe_voice_file_name("о.п. Новая") == "Новая.wav" && savpe_voice_file_name("Пл.140км.") == "140км.wav" &&
              savpe_voice_file_name("Москва-Сорт.") == "Москва-Сорт.wav",
          "the file a stop's voice is looked for under");
    check(savpe_own_voice_folders("Kievskij_hod_RTS") ==
              std::vector<std::string>{"SOUND/OPENRTS/SAVPE", "ROUTES/Kievskij_hod_RTS/SOUND/SAVPE", "SOUND/OPENRTS/SAVPE/Kievskij_hod_RTS"},
          "the own voices' folders");
}

// "Двери закрываются" before the next stop (testers 2026-12-27): the
// departures of parts, the last stop's too (2026-12-29); the welcome and the
// arrivals as they are.
void doors_first_checks() {
    using namespace openrts::simulation;
    using Files = std::vector<std::string>;
    std::vector<SavpeStop> stops(6);
    const char* names[] = {"a", "b", "c", "d", "e", "z"};
    for (std::size_t i = 0; i < stops.size(); ++i) {
        stops[i].name = names[i];
        stops[i].voice = std::string(names[i]) + ".wav";
    }
    stops[2].approach = {"slc.wav"};        // a whole recording beside its name
    stops[3].voice.clear();
    stops[3].approach = {"sld.wav"};        // a whole recording alone
    stops[4].next = "her_next.wav";         // its own voice's phrases
    stops[4].doors = "her_doors.wav";
    SavpePhrases phrases;
    phrases.next = "next.wav";
    phrases.doors = "doors.wav";
    phrases.terminus = "terminus.wav";
    phrases.welcome = "welcome.wav";
    const std::vector<double> along = {0.0, 1000.0, 2000.0, 3000.0, 4000.0, 5000.0};
    const SavpeDevice usual(stops, along, phrases);
    SavpeDevice turned(stops, along, phrases);
    turned.set_doors_first(true);
    check(usual.departure_files(1) == Files{"next.wav", "b.wav", "doors.wav"} && usual.departure_files(2) == Files{"slc.wav"}, "not ticked: as it was");
    check(turned.departure_files(1) == Files{"doors.wav", "next.wav", "b.wav"}, "ticked: двери закрываются, следующая, the name");
    check(turned.departure_files(2) == Files{"doors.wav", "next.wav", "c.wav"}, "of parts where there are the parts, not the whole recording");
    check(turned.departure_files(3) == Files{"sld.wav"} && !turned.doors_can_lead(3) && turned.doors_can_lead(2), "a whole recording alone stays as it is");
    check(turned.departure_files(4) == Files{"her_doors.wav", "her_next.wav", "e.wav"}, "in the voice that says the name");
    check(usual.departure_files(5) == Files{"next.wav", "z.wav", "terminus.wav", "doors.wav"}, "not ticked, leaving for the last stop: the doors last");
    check(turned.departure_files(5) == Files{"doors.wav", "next.wav", "z.wav", "terminus.wav"} && turned.doors_can_lead(5),
          "leaving for the last stop: the doors first, and none after конечная");
    check(turned.welcome_files() == usual.welcome_files() && turned.arrival_files(1) == usual.arrival_files(1) &&
              turned.arrival_files(5) == usual.arrival_files(5) && turned.terminus_files() == usual.terminus_files() &&
              turned.terminus_stop_files() == usual.terminus_stop_files(),
          "the welcome, the arrivals and the last stop's others: the same");
    // The last stop's own recording of leaving for it: whole it gives way with a "конечная" beside it only, of parts always.
    {
        auto last = stops;
        last[5].approach = {"slz.wav"};
        auto without = phrases;
        without.terminus.clear();
        SavpeDevice whole(last, along, phrases), alone(last, along, without);
        last[5].approach = {"m_next.wav", "z.wav", "m_doors.wav"};
        SavpeDevice parts(last, along, without);
        for (auto* d : {&whole, &alone, &parts}) d->set_doors_first(true);
        check(whole.departure_files(5) == Files{"doors.wav", "next.wav", "z.wav", "terminus.wav"}, "the last stop's whole recording gives way to all four parts");
        check(alone.departure_files(5) == Files{"slz.wav"} && !alone.doors_can_lead(5), "no «конечная» beside it: the recording as it is");
        check(parts.departure_files(5) == Files{"doors.wav", "next.wav", "z.wav"}, "the installed line's, of parts: turned with no «конечная»");
    }
    // Phrases that are not there: no doors, nothing to turn; no "следующая",
    // the doors and the name (but never instead of a whole recording).
    auto some = phrases;
    some.doors.clear();
    SavpeDevice no_doors(stops, along, some);
    no_doors.set_doors_first(true);
    check(no_doors.departure_files(1) == Files{"next.wav", "b.wav"} && no_doors.departure_files(2) == Files{"slc.wav"}, "no «двери закрываются»: as it was");
    some = phrases;
    some.next.clear();
    SavpeDevice no_next(stops, along, some);
    no_next.set_doors_first(true);
    check(no_next.departure_files(1) == Files{"doors.wav", "b.wav"} && no_next.departure_files(2) == Files{"slc.wav"}, "no «следующая»: the doors and the name");
    check(turned.departure_files(6).empty() && !turned.doors_can_lead(6), "no such stop: nothing");
}

// Arriving, the stop's name alone (testers 2026-12-28): the arrivals of parts
// but the last stop's; leaving and all else as they are.
void arrival_alone_checks() {
    using namespace openrts::simulation;
    using Files = std::vector<std::string>;
    using Kind = SavpeAnnouncement::Kind;
    std::vector<SavpeStop> stops(4);
    const char* names[] = {"a", "b", "c", "z"};
    for (std::size_t i = 0; i < stops.size(); ++i) {
        stops[i].name = names[i];
        stops[i].voice = std::string(names[i]) + ".wav";
        stops[i].length = 100.0f;
    }
    stops[2].voice.clear();
    stops[2].arrival = {"c_z.wav"}; // one recording: its name and the next one's
    SavpePhrases phrases;
    phrases.next = "next.wav";
    phrases.doors = "doors.wav";
    phrases.terminus = "terminus.wav";
    phrases.welcome = "welcome.wav";
    phrases.before_terminus = "ahead.wav";
    phrases.belongings = "things.wav";
    const std::vector<double> along = {100.0, 1100.0, 2100.0, 3100.0};
    const SavpeDevice usual(stops, along, phrases);
    SavpeDevice alone(stops, along, phrases);
    alone.set_arrival_alone(true);
    check(usual.arrival_files(0) == Files{"a.wav", "next.wav", "b.wav"}, "not ticked: its name, следующая, the next");
    check(alone.arrival_files(0) == Files{"a.wav"} && alone.arrival_files(1) == Files{"b.wav"}, "ticked: its name alone");
    check(alone.arrival_files(2) == Files{"c_z.wav"} && !alone.arrival_of_parts(2) && alone.arrival_of_parts(1) && !alone.arrival_of_parts(4), "one recording: whole");
    bool leaving = alone.welcome_files() == usual.welcome_files() && alone.terminus_files() == usual.terminus_files() &&
                   alone.terminus_stop_files() == usual.terminus_stop_files();
    for (std::size_t i = 0; i < stops.size(); ++i) leaving = leaving && alone.departure_files(i) == usual.departure_files(i);
    check(leaving && alone.departure_files(1) == Files{"next.wav", "b.wav", "doors.wav"}, "leaving, the welcome and the last stop's: the same");
    alone.set_terminus_ahead(false);
    check(alone.arrival_files(3) == Files{"z.wav", "terminus.wav"}, "the last stop at its platform: its name, конечная");
    // On the way: what is heard at b.
    alone.set_terminus_ahead(true);
    Files heard;
    for (double at = 100.0; at < 1100.0; at += 5.0)
        for (const auto& a : alone.update(at, 10.0f, 0.5f))
            if (a.kind == Kind::arrival) heard.insert(heard.end(), a.files.begin(), a.files.end());
    check(heard == Files{"b.wav"}, "driven to b: its name and nothing after it");
}

// The route's other voices (testers 2026-12-27): the folders beside its main
// one's files, and one of them over the main one, file by file.
void other_voice_checks() {
    using namespace openrts;
    using namespace openrts::simulation;
    namespace fs = std::filesystem;
    using Files = std::vector<std::string>;
    const auto root = fs::temp_directory_path() / "openrts_savpe_voices_test";
    std::error_code error;
    fs::remove_all(root, error);
    const auto put = [&](const std::string& base, const std::string& file) {
        const auto path = root / fs::path(std::u8string(base.begin(), base.end())) / fs::path(std::u8string(file.begin(), file.end()));
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << "x";
    };
    const std::string players = "game/SOUND/OPENRTS/SAVPE/Kuban_RTS/", routes = "game/ROUTES/kuban_rts/SOUND/SAVPE/", mods = "mod/SOUND/OPENRTS/SAVPE/kuban_rts/";
    for (const char* file : {"МЖК.wav", "Сады.wav", "слСады.wav", "Ведмидовка-2 Пост.wav", "63 км.wav", "следующая.wav", "двери закрываются.wav",
                             "добро пожаловать.wav", "Voice1/мжк.ogg", "Voice1/Сады.wav", "Voice1/Ведмидовка-2.wav", "Voice1/двери закрываются.wav",
                             "Женский голос/слМЖК.wav", "исходники/заметки.txt", "исходники/глубже/МЖК.wav", "6101/1.wav", "6101/2.wav", "пустая/x.txt"})
        put(players, file);
    put(routes, "VOICE1/63 км.wav");
    put(mods, "анна/МЖК.wav");
    put(mods, "voice1/МЖК.wav"); // the mod's file over the installation's of that voice
    put("game/SOUND/OPENRTS/SAVPE/other/", "МЖК.wav"); // a route without the phrases
    put("game/SOUND/OPENRTS/SAVPE/other/", "слСады.wav");
    put("game/SOUND/OPENRTS/SAVPE/", "Диктор/МЖК.wav"); // beside the routes' folders: a route's of that name, no voice
    core::Vfs vfs;
    vfs.mount_directory(root / "game");
    vfs.mount_directory(root / "mod");
    vfs.build_index();

    auto voices = savpe_other_voices(vfs, "KUBAN_rts");
    for (auto& v : voices) v = core::fold_case(v);
    check(voices == Files{"voice1", "анна", "женский голос"},
          "the voices by name: a mod's and the route's own places too, one name one voice; no recordings by number, no folder without sounds");
    check(savpe_other_voices(vfs, "other").empty() && savpe_other_voices(vfs, "").empty(), "another route: none");

    const auto own = savpe_read_own_voices(vfs, "Kuban_RTS");
    check(own.files.size() == 5 && !own.phrases.welcome.empty(), "the main voice: its folder's own files, not the voices' in it");
    const auto one = savpe_read_own_voices(vfs, "Kuban_RTS", "vOICE1");
    check(one.files.size() == 4 && one.phrases.next.empty() && !one.phrases.doors.empty(), "a voice by its name in any case, of all its places");
    check(savpe_read_own_voices(vfs, "Kuban_RTS", "нет такого").files.empty() && savpe_read_own_voices(vfs, "Kuban_RTS", "..").files.empty() &&
              savpe_read_own_voices(vfs, "Kuban_RTS", "../Диктор").files.empty() && savpe_read_own_voices(vfs, "Kuban_RTS", ".").files.empty(),
          "no such voice, and no way out of the route's folder: nothing");

    const auto path = [] {
        std::vector<SavpeStop> stops(6);
        const char* names[] = {"Краснодар-1", "о.п. МЖК", "о.п. Сады", "Ведмидовка-2 Пост", "о.п. 63 км", "Тимашевская-1"};
        for (std::size_t i = 0; i < stops.size(); ++i) stops[i].name = names[i];
        return stops;
    };
    const auto in = [](const std::string& file, const std::string_view folder) { return core::fold_case(file).find(core::fold_case(folder)) != std::string::npos; };
    auto stops = path();
    const auto usual = savpe_voice_stops(stops, {}, std::nullopt, vfs, "Kuban_RTS");
    check(usual.own == 4 && usual.voice_stops == 0 && !usual.voice_found && !in(stops[1].voice, "voice1") && !stops[1].chosen, "no voice asked for: the main one");
    check(stops[2].approach.size() == 1, "the main voice's whole recording of leaving for Сады");

    stops = path();
    const auto voicing = savpe_voice_stops(stops, {}, std::nullopt, vfs, "Kuban_RTS", "voice1");
    check(voicing.voice_found && voicing.voice_stops == 3 && voicing.own == 4 && voicing.own_files == usual.own_files + 5, "its stops, the main one's for the rest");
    check(in(stops[1].voice, "voice1/") && stops[1].chosen && in(stops[4].voice, "voice1/63 км.wav") && in(stops[4].voice, "routes/"), "its files, the route's place too");
    check(in(stops[3].voice, "пост.wav") && !stops[3].chosen, "the main one's fuller name before its shorter one");
    check(in(voicing.phrases.doors, "voice1/") && !in(voicing.phrases.next, "voice1/") && !in(voicing.phrases.welcome, "voice1/") && !voicing.phrases.welcome.empty(),
          "a phrase it has is its, the others the main one's");
    check(in(stops[2].voice, "voice1/сады.wav") && stops[2].approach.empty(), "a stop it names: of parts, not the main one's whole recording");
    SavpeDevice device(stops, {0.0, 1.0, 2.0, 3.0, 4.0, 5.0}, voicing.phrases);
    const auto leaving = device.departure_files(1);
    check(leaving.size() == 3 && in(leaving[0], "rts/следующая.wav") && in(leaving[1], "voice1/") && in(leaving[2], "voice1/двери"), "leaving for МЖК: of both voices' files");
    const auto kept = device.departure_files(3);
    check(kept.size() == 3 && in(kept[2], "voice1/двери"), "its phrases with the main one's name too");

    stops = path();
    const auto woman = savpe_voice_stops(stops, {}, std::nullopt, vfs, "Kuban_RTS", "женский ГОЛОС");
    check(woman.voice_stops == 1 && stops[1].approach.size() == 1 && in(stops[1].approach[0], "женский голос/слмжк.wav") && in(stops[1].voice, "rts/мжк.wav"),
          "its whole recording of a leaving alone: the name the main one's");

    stops = path();
    const auto missing = savpe_voice_stops(stops, {}, std::nullopt, vfs, "Kuban_RTS", "нет такого");
    auto main_stops = path();
    savpe_voice_stops(main_stops, {}, std::nullopt, vfs, "Kuban_RTS");
    check(!missing.voice_found && missing.voice_stops == 0 && missing.own == usual.own && missing.phrases.doors == usual.phrases.doors && stops[1].voice == main_stops[1].voice &&
              stops[2].approach == main_stops[2].approach,
          "a voice that is not there: the main one");

    const auto choices = savpe_voice_choices(path(), {}, std::nullopt, vfs, "Kuban_RTS");
    check(choices.size() == 4 && choices[0].name.empty() && core::fold_case(choices[1].name) == "voice1", "the choices: the main one first");
    if (choices.size() == 4) {
        using Marks = std::vector<std::uint8_t>;
        check(choices[0].says == Marks{0, 1, 1, 1, 1, 0} && choices[1].says == Marks{0, 1, 1, 0, 1, 0} && choices[3].says == Marks{0, 1, 0, 0, 0, 0},
              "the stops each says");
        check(choices[0].fixed == Marks{0, 0, 0, 0, 0, 0} && choices[1].fixed == Marks{0, 0, 0, 0, 0, 0}, "every leaving can be of parts");
    }
    const auto alone = savpe_voice_choices(path(), {}, std::nullopt, vfs, "other");
    check(alone.size() == 1 && alone[0].says == std::vector<std::uint8_t>{0, 1, 1, 0, 0, 0} && alone[0].fixed == alone[0].says,
          "no separate phrases, a whole recording: the order of these stays");

    // An installed line's voice, one stop named by the voice chosen.
    std::vector<SavpeStop> installed(3);
    installed[1].name = "Сады";
    installed[1].voice = "m/sady.wav";
    installed[1].arrival = {"m/arrive.wav"};
    installed[1].next = "m/sled.wav";
    installed[1].doors = "m/dver.wav";
    SavpeOwnVoices nothing, hers;
    savpe_add_own_voices(hers, {"v/Сады.wav"});
    SavpePhrases line;
    line.next = "m/sled.wav";
    line.doors = "m/dver.wav";
    check(savpe_apply_voice(installed, hers, nothing, line) == 1 && installed[1].voice == "v/Сады.wav" && installed[1].arrival.empty() && installed[1].next.empty() &&
              installed[1].own && installed[1].chosen && !installed[0].chosen,
          "over the installed САВПЭ's");
    fs::remove_all(root, error);
}

// A train's own recordings (testers 2026-12-21: most lines have whole
// recordings by train number alone, "6452_Nara_Aprelevka\1.wav … 17.wav"):
// read by its timetable in the script, fitted to a timetable's stops,
// said by the device as they are.
const char* const recorded_script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    NamedTriggersTable (
        "MDD_INFO_R20_6452_NUMBER" 6452
        "MDD_INFO_R20_6452_COUNT" 7
        "MDD_INFO_R20_6452_S1_SOUND" 301
        "MDD_INFO_R20_6452_S1_POS" 0
        "MDD_INFO_R20_6452_S2_SOUND" 302
        "MDD_INFO_R20_6452_S2_POS" 0
        "MDD_INFO_R20_6452_S3_SOUND" 303
        "MDD_INFO_R20_6452_S3_POS" 557
        "MDD_INFO_R20_6452_S4_SOUND" 304
        "MDD_INFO_R20_6452_S4_POS" 0
        "MDD_INFO_R20_6452_S5_SOUND" 305
        "MDD_INFO_R20_6452_S5_POS" 520
        "MDD_INFO_R20_6452_S6_SOUND" 306
        "MDD_INFO_R20_6452_S6_POS" 500
        "MDD_INFO_R20_6452_S7_SOUND" 307
        "MDD_INFO_R20_6452_S7_POS" 0
        "MDD_INFO_R37_6753_NUMBER" 6753
        "MDD_INFO_R37_6753_COUNT" 2
        "MDD_INFO_R37_6753_WEL_SOUND" 400
        "MDD_INFO_R37_6753_S1_SOUND" 401
        "MDD_INFO_R37_6753_S1_POS" 0
        "MDD_INFO_R37_6753_S2_SOUND" 402
        "MDD_INFO_R37_6753_S2_POS" 14301
        "MDD_INFO_R20_6001_NUMBER" 6001
        "MDD_INFO_R20_6001_COUNT" 2
        "MDD_INFO_R20_6001_S1_SOUND" 501
        "MDD_INFO_R20_6001_S1_POS" 0
        "MDD_INFO_R20_6001_S2_SOUND" 502
        "MDD_INFO_R20_6001_S2_POS" 557
    )
    ScalabiltyGroup( 5
        Streams ( 1
            Stream ( Triggers ( 12
                Discrete_Trigger ( 301 PlayOneShot ( 1 File ( "t/6452_n_a/1.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 302 PlayOneShot ( 1 File ( "t/6452_n_a/2.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 303 PlayOneShot ( 1 File ( "t/6452_n_a/3.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 304 PlayOneShot ( 1 File ( "t/6452_n_a/4.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 305 PlayOneShot ( 1 File ( "t/6452_n_a/5.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 306 PlayOneShot ( 1 File ( "t/6452_n_a/6.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 307 PlayOneShot ( 1 File ( "t/6452_n_a/7.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 400 PlayOneShot ( 1 File ( "u\b_n\1.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 401 PlayOneShot ( 1 File ( "u\b_n\2.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 402 PlayOneShot ( 1 File ( "u\b_n\3.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 501 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/zosim.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 502 PlayOneShot ( 1 File ( "m/zosim.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
        )
    )
)
)";

void recording_checks() {
    using namespace openrts;
    using namespace openrts::simulation;
    using Kind = SavpeAnnouncement::Kind;
    using Files = std::vector<std::string>;
    const auto parsed = formats::parse_sound_script(recorded_script);
    check(parsed.ok(), "the recordings' script parses");
    const auto recordings = savpe_train_recordings(parsed);
    check(recordings.size() == 3, "three trains with a stop each at least");
    if (recordings.size() != 3) return;
    const auto& parts = recordings[0];
    const auto& own = recordings[1];
    const auto& express = recordings[2];
    check(parts.number == 6001 && !parts.whole, "a train made of parts is not one of recordings");
    check(own.number == 6452 && own.route == 20 && own.whole, "6452: whole recordings");
    check(own.welcome == Files{"t/6452_n_a/1.wav"}, "no _WEL_SOUND: the first of the leaving entries before its first stop is the welcome");
    check(own.stops.size() == 2 && std::abs(own.stops[0].km - 55.7f) < 0.01f && own.stops[0].approach == Files{"t/6452_n_a/2.wav"} &&
              own.stops[0].arrival == Files{"t/6452_n_a/3.wav"},
          "its first stop: leaving the start, arriving at 55.7 km");
    check(own.stops.size() == 2 && std::abs(own.stops[1].km - 50.0f) < 0.01f && own.stops[1].approach == Files{"t/6452_n_a/4.wav"} &&
              own.stops[1].arrival == Files{"t/6452_n_a/5.wav", "t/6452_n_a/6.wav"},
          "two arrivals in a row: the one on the way said with the stop's, first; the stop at the last one's km; a leaving after the last stop dropped");
    check(own.folder() == "t/6452_n_a", "its folder");
    check(express.number == 6753 && express.route == 37 && express.whole && express.welcome == Files{"u\\b_n\\1.wav"} &&
              express.stops.size() == 1 && std::abs(express.stops[0].km - 1430.1f) < 0.01f && express.folder() == "u\\b_n",
          "_WEL_SOUND the welcome; backslashes kept");

    // The path: A (the start, 58.2 km), B, D (a halt 6452 passes), C, E (after its end); km falling.
    std::vector<SavpeStop> path(5);
    const char* names[] = {"A", "B", "D", "C", "E"};
    const float kms[] = {58.2f, 55.43f, 53.0f, 49.76f, 47.6f};
    const std::vector<double> along = {1000.0, 3800.0, 6200.0, 9500.0, 11600.0};
    for (std::size_t i = 0; i < path.size(); ++i) {
        path[i].name = names[i];
        path[i].km = kms[i];
        path[i].length = 200.0;
        path[i].voice = std::string(names[i]) + ".wav";
    }
    const std::vector<std::uint8_t> timetable = {1, 1, 0, 1, 0};
    auto fit = savpe_fit_recording(own, path, along, timetable);
    check(fit.fits() && fit.at == std::vector<int>{-1, 0, -1, 1, -1} && fit.no_platform == 0,
          "6452's timetable A, B, C (D passed, E after its end): its recordings fit");
    fit = savpe_fit_recording(own, path, along, {1, 1, 1, 1, 0});
    check(!fit.fits() && fit.way && fit.unrecorded == Files{"D"}, "the timetable stops at D, the recordings do not: no fit, told");
    fit = savpe_fit_recording(own, path, along, {1, 1, 1, 1, 1});
    check(!fit.fits() && !fit.way, "the path's stops without a timetable, on to E: they end before it, another way");
    fit = savpe_fit_recording(own, path, along, {0, 1, 0, 1, 0});
    check(!fit.fits() && !fit.way, "a timetable from B: the recordings start before it");
    auto unknown = path;
    unknown[3].km = -1.0f;
    fit = savpe_fit_recording(own, unknown, along, timetable);
    check(fit.fits() && fit.at[3] == 1, "a stop without a km: from its neighbours' by the metres along");
    auto backwards = path;
    std::reverse(backwards.begin(), backwards.end());
    std::vector<double> back_along;
    for (const auto a : along) back_along.insert(back_along.begin(), 12600.0 - a);
    fit = savpe_fit_recording(own, backwards, back_along, {0, 1, 0, 1, 1});
    check(!fit.fits() && !fit.way, "the other way: no fit");
    auto halfway = own;
    halfway.stops.insert(halfway.stops.begin() + 1, SavpeRecordedStop{.km = 51.5f, .approach = {"x.wav"}, .arrival = {"y.wav"}});
    fit = savpe_fit_recording(halfway, path, along, timetable);
    check(fit.fits() && fit.no_platform == 1, "a recorded stop with no platform on the path: let be, counted");
    {
        // A line's km count changing on the way (Новокузнецк's: 386.5 km of
        // one line, then 11.4 km of the next): their way by most of their steps.
        std::vector<SavpeStop> two_lines(5);
        const char* line_names[] = {"N", "V", "L", "K", "M"};
        const float line_kms[] = {0.5f, 386.5f, 11.4f, 13.3f, 16.0f};
        for (std::size_t i = 0; i < two_lines.size(); ++i) {
            two_lines[i].name = line_names[i];
            two_lines[i].km = line_kms[i];
        }
        SavpeTrainRecording across;
        across.whole = true;
        for (const float k : {386.5f, 11.4f, 13.3f, 16.0f}) across.stops.push_back(SavpeRecordedStop{.km = k, .approach = {"a.wav"}, .arrival = {"b.wav"}});
        const auto line_fit = savpe_fit_recording(across, two_lines, {0.0, 2000.0, 4000.0, 6000.0, 9000.0}, {1, 1, 1, 1, 1});
        check(line_fit.fits() && line_fit.at == std::vector<int>{-1, 0, 1, 2, 3}, "the km count changing on the way: placed all the same");
    }

    // Said as recorded: the welcome alone, leaving and arriving whole.
    fit = savpe_fit_recording(own, path, along, timetable);
    savpe_apply_recording(path, own, fit);
    check(path[1].voice.empty() && path[1].approach == Files{"t/6452_n_a/2.wav"} && path[3].arrival == Files{"t/6452_n_a/5.wav", "t/6452_n_a/6.wav"} &&
              path[2].voice == "D.wav",
          "the stops placed take the recordings, the others keep theirs");
    std::vector<SavpeStop> kept = {path[0], path[1], path[3]};
    SavpePhrases phrases;
    phrases.welcome = "welk.wav";
    phrases.all_stops = "vsemi.wav";
    phrases.welcome_whole = own.welcome;
    SavpeDevice device(kept, {1000.0, 3800.0, 9500.0}, phrases);
    device.set_keyed(true);
    std::vector<SavpeAnnouncement> heard;
    double place = 990.0;
    const auto run = [&](const double to, const float speed, const float seconds) {
        for (float t = 0.0f; t < seconds; t += 0.1f) {
            for (auto& a : device.update(place, speed, 0.1f)) heard.push_back(std::move(a));
            if (speed > 0.0f) place = (std::min)(to, place + speed * 0.1);
        }
    };
    run(990.0, 0.0f, 5.0f);
    for (auto& a : device.go()) heard.push_back(std::move(a));
    check(heard.size() == 1 && heard[0].kind == Kind::welcome && heard[0].files == Files{"t/6452_n_a/1.wav"},
          "the first ПУСК: the train's own welcome alone");
    heard.clear();
    run(990.0, 0.0f, 16.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].files == Files{"t/6452_n_a/2.wav"}, "at A by the timer: its recording leaving A");
    heard.clear();
    run(3790.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].files == Files{"t/6452_n_a/3.wav"}, "arriving at B: its recording");
    heard.clear();
    run(3790.0, 0.0f, 16.0f);
    run(9490.0, 20.0f, 400.0f);
    check(heard.size() == 2 && heard[0].files == Files{"t/6452_n_a/4.wav"} && heard[1].kind == Kind::arrival &&
              heard[1].files == Files{"t/6452_n_a/5.wav", "t/6452_n_a/6.wav"},
          "leaving B for C, D passed: B's leaving recording; at C the one on the way, then C's");
    run(9490.0, 0.0f, 20.0f);
    check(heard.size() == 2, "stopped at the last: its recording whole was said on arriving, nothing more");
}

// The path edited on the way (testers 2026-12-25): the new stops, the ride
// going on: ПУСК not asked for again, the welcome not said twice.
void carry_on_checks() {
    using namespace openrts::simulation;
    using Kind = SavpeAnnouncement::Kind;
    const auto stop = [](const std::string& name, const std::uint32_t item) {
        SavpeStop s;
        s.name = name;
        s.item = item;
        s.length = 200.0;
        s.voice = name + ".wav";
        return s;
    };
    const auto a = stop("A", 1), b = stop("B", 3), c = stop("C", 5), side = stop("S", 7), d = stop("D", 9);
    SavpePhrases phrases;
    phrases.welcome = "welcome.wav";
    phrases.next = "next.wav";
    const auto run = [](SavpeDevice& device, const double place, const float speed, const float seconds) {
        std::vector<SavpeAnnouncement> heard;
        for (float t = 0.0f; t < seconds; t += 0.1f)
            for (auto& said : device.update(place, speed, 0.1f)) heard.push_back(std::move(said));
        return heard;
    };
    SavpeDevice first({a, b, c}, {200.0, 2000.0, 5000.0}, phrases);
    first.set_keyed(true);
    run(first, 190.0, 0.0f, 1.0f);
    check(first.go().size() == 1, "ПУСК: the welcome");
    check(run(first, 190.0, 0.0f, 16.0f).size() == 1, "at A: the next stop B said");
    check(run(first, 1000.0, 20.0f, 1.0f).empty(), "on the way to B");

    // S put in between B and C, C's metres others, D after it.
    SavpeDevice edited({a, b, side, c, d}, {200.0, 2000.0, 3500.0, 5400.0, 8000.0}, phrases);
    check(edited.carry_on(first) == std::vector<int>{0, 1, -1, 2, -1}, "which stop is which");
    check(edited.started() && edited.welcomed() && edited.keyed() && edited.powered(), "ПУСК pressed, the welcome said");
    check(run(edited, 1000.0, 20.0f, 1.0f).empty(), "nothing said twice as it goes on");
    auto heard = run(edited, 1850.0, 20.0f, 0.5f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].stop == 1, "arriving at B");
    run(edited, 1990.0, 0.0f, 10.0f);

    // Edited again standing at B: S gone. The time stood goes on.
    SavpeDevice again({a, b, c, d}, {200.0, 2000.0, 5400.0, 8000.0}, phrases);
    check(again.carry_on(edited) == std::vector<int>{0, 1, 3, 4}, "S no more");
    heard = run(again, 1990.0, 0.0f, 6.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 2, "15 s at B in all: the next stop C, no welcome");
    // ... and once more after "следующая": said once for C, for a new next stop again.
    SavpeDevice same({a, b, c, d}, {200.0, 2000.0, 5400.0, 8000.0}, phrases);
    same.carry_on(again);
    check(run(same, 1990.0, 0.0f, 20.0f).empty(), "C said already");
    SavpeDevice other({a, b, side, c, d}, {200.0, 2000.0, 3500.0, 5400.0, 8000.0}, phrases);
    other.carry_on(again);
    heard = run(other, 1990.0, 0.0f, 20.0f);
    check(heard.size() == 1 && heard[0].stop == 2, "S is next now: said");
    // Shortened to where it was, or nothing left of it: no trouble.
    SavpeDevice none({}, {}, phrases);
    check(none.carry_on(again).empty() && run(none, 1990.0, 0.0f, 20.0f).empty(), "no stops left");
    SavpeDevice back({d}, {8000.0}, phrases);
    check(back.carry_on(none) == std::vector<int>{-1} && back.started(), "stops again: ПУСК still pressed");

    // The screen: the way counted goes on to the next stop there is now.
    SavpePanel panel("эд4м");
    panel.set_power(true);
    SavpePanelInputs in;
    for (int i = 0; i < 200; ++i) panel.update(0.1f, in);
    panel.set_keyed(true);
    panel.set_train(7161);
    panel.set_stops({200.0, 2000.0, 5000.0}, {200.0, 200.0, 200.0});
    in.place = 190.0;
    panel.update(0.1f, in);
    panel.press(SavpeKey::go);
    panel.update(0.1f, in);
    check(panel.started() && panel.counting(), "ПУСК: the way to B counted");
    panel.change_stops({200.0, 1500.0, 2000.0}, {200.0, 200.0, 200.0}, {}, {}, {0, -1, 1});
    panel.update(0.1f, in);
    check(panel.started() && panel.counting() && panel.texts()[4] == u"13", "a stop put in before B: counted to it, ПУСК not asked for again");
    panel.set_stops({200.0, 1500.0, 2000.0}, {200.0, 200.0, 200.0});
    check(!panel.started() && !panel.counting(), "another train's stops: from the start");
}

int main() {
    using namespace openrts;
    const auto parsed = formats::parse_sound_script(script);
    check(parsed.ok(), "the script parses");
    const auto lines = simulation::savpe_voice_lines(parsed);
    check(lines.size() == 2, "two lines");
    if (lines.size() == 2) {
        const auto& moscow = lines[0];
        check(moscow.route == 20 && moscow.made_of_parts(), "line 20 is made of parts");
        check(moscow.next == "m/sled.wav" && moscow.doors == "m/dver.wav" && moscow.welcome == "m/welk.wav" && moscow.all_stops == "m/vsemi.wav"
                  && moscow.terminus == "m/konech.wav",
              "its common phrases");
        check(moscow.points.size() == 2 && moscow.points[0].km == 6.2f && moscow.points[0].name == "m/matveev.wav"
                  && moscow.points[1].name == "m/ochakovo.wav" && moscow.points[1].approach.size() == 3,
              "its stops: the name, what is said leaving the stop before and arriving");
        const auto& kuzbass = lines[1];
        check(kuzbass.route == 33 && !kuzbass.made_of_parts(), "line 33 is of whole phrases");
        check(kuzbass.points.size() == 1 && kuzbass.points[0].approach == std::vector<std::string>{"k/slzenkovo.wav"}
                  && kuzbass.points[0].arrival == std::vector<std::string>{"k/zenkovo.wav"} && kuzbass.points[0].name.empty(),
              "its stop: the phrases as they are");
    }
    // The stops: the line with most of them agreeing by name near its points.
    std::vector<simulation::SavpeStop> stops(3);
    stops[0].name = "Матвеевская";
    stops[0].km = 6.3f;
    stops[1].name = "Очаково";
    stops[1].km = 7.95f;
    stops[2].name = "Солнечная";
    stops[2].km = 12.0f; // none near
    const int line = simulation::match_savpe_voices(stops, lines);
    check(line == 0, "line 20 fits the stops");
    check(stops[0].voice == "m/matveev.wav" && stops[1].voice == "m/ochakovo.wav" && !stops[2].voiced(),
          "each stop its voice by its name, none for one without");
    check(stops[1].next == "m/sled.wav" && stops[1].doors == "m/dver.wav", "a stop's \"следующая\" and doors in the voice of its name");
    std::vector<simulation::SavpeStop> one(1);
    one[0].name = "Зеньково";
    one[0].km = 344.3f;
    check(simulation::match_savpe_voices(one, lines) == -1, "a single stop fits no line (two at least)");
    check(simulation::savpe_announcement_codes(parsed) == std::vector<std::uint32_t>{100, 101, 102, 103, 104, 201, 202},
          "the codes of the stops' announcements");
    device_checks();
    reckoning_checks();
    panel_checks();
    itp_checks();
    fitted_checks();
    timetable_checks();
    pusk_checks();
    station_base_checks();
    hand_arrival_checks();
    hauled_checks();
    key_beep_checks();
    except_checks();
    voice_checks();
    own_voice_checks();
    doors_first_checks();
    arrival_alone_checks();
    other_voice_checks();
    recording_checks();
    carry_on_checks();
    if (failures == 0) std::cout << "savpe: ok" << std::endl;
    return failures == 0 ? 0 : 1;
}
