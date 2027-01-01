// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A console's bells (dispatch/sounds.hpp), on the trainer's line:
//   - the approach bell rings once for each train, when it comes onto the
//     approach to an entry signal of the ДСП's own station, for that seat
//     only; the lamp stays lit while the train is there; past the signal
//     in front of the entry signal a second bell, of another sound;
//   - a neighbour's call rings while it rings and is not answered; the
//     ДНЦ's call the same; one's own call out rings nothing here;
//   - the bells' samples: a loop that begins and ends in silence, rings and
//     has a pause, never over the full scale;
//   - the setting's text there and back;
//   - the selector's voice (arm/src/sound.cpp) without a device: what one
//     console's microphone caught is heard at another, not while that one
//     holds its own button, and a talk ends with its last frame or by
//     itself when the frames stop.

#include <openrts/dispatch/phone_desk.hpp>
#include <openrts/dispatch/sounds.hpp>
#include <openrts/signalling/sim/simulator.hpp>

#include "console_bell.hpp"
#include "sound.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace openrts::signalling;
namespace sim = openrts::signalling::sim;
namespace dispatch = openrts::dispatch;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

constexpr int tps = ticks_per_second;

void test_approach(const std::shared_ptr<const sim::Line>& line) {
    // One even freight train towards Берёзово, whose ДСП is the player: nothing opens Ч by itself.
    sim::Scenario scenario = line->scenario;
    sim::TrainPlan plan;
    plan.number = "2402";
    plan.kind = 1;
    plan.dir = -1;
    plan.at_s = 5;
    plan.speed_kmh = 70;
    scenario.trains = {plan};
    scenario.controls.clear();
    scenario.controls.push_back({"Берёзово", Control::dsp, sim::player_user});
    sim::Simulator simulator(line, scenario);
    const auto& in = simulator.infra();
    const auto berezovo = in.station("Берёзово");
    const auto sosnovka = in.station("Сосновка");
    const auto entry = in.signal("Берёзово:Ч");
    check(berezovo != StationId::none && sosnovka != StationId::none && entry != SignalId::none, "the line has Берёзово, Сосновка and the entry signal Ч");
    // Three consoles look at the line every tick: the ДСП of Берёзово, the ДСП of Сосновка, a ДНЦ.
    dispatch::ApproachWatch here, there, dnc;
    int bells = 0, homes = 0, others = 0;
    const auto seconds = [&] { return static_cast<double>(simulator.tick()) / tps; };
    const auto lamp = [&] { return dispatch::approach_bell(in, simulator.world().state(), berezovo); };
    const auto step = [&] {
        simulator.step();
        const auto* st = &simulator.world().state();
        const auto rings = here.step(in, st, berezovo, seconds());
        if (rings.approach) ++bells;
        if (rings.home) {
            ++homes;
            check(st->train_in(in.at(entry).approach.front()) != nullptr, "the second bell: the train is on the section right before Ч");
        }
        if (there.step(in, st, sosnovka, seconds()).any()) ++others;
        if (dnc.step(in, st, StationId::none, seconds()).any()) ++others;
    };
    check(in.at(entry).approach.size() >= 2, "Ч has an approach of two sections or more");
    check(!here.step(in, nullptr, berezovo, 0.0).any(), "a console with no state yet: no bell");
    check(!here.step(in, &simulator.world().state(), berezovo, 0.0).any() && !lamp(), "an empty line: no bell, no lamp");

    // Until the bell.
    for (int i = 0; i < 1500 * tps && bells == 0; ++i) step();
    check(bells == 1 && homes == 0, "a train comes onto the approach to Ч: the bell rings, the one before Ч not yet");
    if (bells == 0) return;
    const auto bell = lamp();
    check(bell && bell->signal == entry && bell->train && bell->train->number == "2402", "the lamp is that of Ч, for train 2402");
    check(others == 0, "a ДНЦ's console and the ДСП of another station have no bell of it");

    // It stands before the closed signal: the lamp is lit, the bell does not ring again.
    for (int i = 0; i < 600 * tps; ++i) step();
    check(bells == 1, "ten minutes before the closed Ч: the bell rang once, for the train's coming");
    check(homes == 1, "... and once more, another bell, as it passed the signal in front of Ч");
    check(lamp().has_value(), "... and the lamp is lit as long as the train is there");

    // A console that sits now: the train that is already there is not its bell's.
    dispatch::ApproachWatch late;
    bool late_rang = false;
    for (int i = 0; i < 20 * tps; ++i) {
        step();
        late_rang = late_rang || late.step(in, &simulator.world().state(), berezovo, seconds()).any();
    }
    check(!late_rang, "a console that sits while the train is there does not ring for it");

    // Another train on the same section is another bell (a second mark put into the state by hand).
    {
        auto st = simulator.world().state();
        check(bell->train != nullptr && !st.trains.empty(), "the state has the train's mark");
        auto second = st.trains.front();
        second.id = static_cast<TrainId>(9000);
        second.number = "2404";
        st.trains.push_back(second);
        check(late.step(in, &st, berezovo, seconds()).any(), "a second train on the same approach section: its own bell");
        check(!late.step(in, &st, berezovo, seconds() + 0.1).any(), "... once");
        // One found on the far section as the console sits, then going on: the second bell alone.
        dispatch::ApproachWatch sat;
        st.trains.resize(1);
        st.trains.front().sections = {in.at(entry).approach[1]};
        check(!sat.step(in, &st, berezovo, 0.0).any(), "a train found on the far section: no bell");
        st.trains.front().sections = {in.at(entry).approach[0], in.at(entry).approach[1]};
        const auto then = sat.step(in, &st, berezovo, 1.0);
        check(then.home && !then.approach, "... it passes the signal in front of Ч: the second bell");
        // One that appears right before the signal (an approach of one section): that bell alone.
        auto third = st.trains.front();
        third.id = static_cast<TrainId>(9001);
        third.sections = {in.at(entry).approach[0]};
        st.trains.push_back(third);
        const auto near = sat.step(in, &st, berezovo, 2.0);
        check(near.home && !near.approach, "a train that comes right before Ч: the second bell alone");
    }

    // The route: the train goes in; the lamp goes out; no bell for that.
    SetRoute route;
    route.start = entry;
    route.end.section = in.section("Берёзово:IIП");
    (void)simulator.submit(Actor{sim::player_user, 1, Role::dsp, {}}, route);
    bool out = false;
    for (int i = 0; i < 600 * tps && !out; ++i) {
        step();
        out = !lamp();
    }
    check(out, "the train is past Ч: the lamp is out");
    for (int i = 0; i < 60 * tps; ++i) step();
    check(bells == 1 && homes == 1 && others == 0, "one train, each bell once, at its station alone");
    // A change of seat is a first look again: nothing rings for what is found there.
    check(!here.step(in, &simulator.world().state(), sosnovka, seconds()).any(), "another seat: its first look rings nothing");
}

void test_calls(const std::shared_ptr<const sim::Line>& line) {
    const auto& in = *line->infra;
    const auto berezovo = in.station("Берёзово");
    const auto lipovaya = in.station("Липовая");
    (void)in;
    (void)berezovo;
    const auto now = [&](const VoiceState& v) { return dispatch::calls_now(v); };
    VoiceState v;
    v.available = true;
    v.neighbours.push_back({lipovaya, {}, CallState::none, false, false});
    check(!now(v).any(), "a quiet selector: no bell");
    v.neighbours[0].call = CallState::ringing;
    v.neighbours[0].incoming = true;
    check(now(v) == dispatch::Bells{false, true, false}, "a neighbour calls: its bell rings");
    v.neighbours[0].call = CallState::talking;
    check(!now(v).any(), "answered: the bell stops");
    v.neighbours[0].call = CallState::ringing;
    v.neighbours[0].incoming = false;
    check(!now(v).any(), "one's own call to the neighbour rings there, not here");
    v.neighbours[0].call = CallState::none;
    v.channel.exists = true;
    v.channel.incoming = true;
    check(now(v) == dispatch::Bells{false, false, true}, "the ДНЦ calls: the selector's tone call");
    v.channel.circular = true;
    check(now(v) == dispatch::Bells{false, false, false, true}, "the ДНЦ's circular: its own tones, not the call's");
    v.channel.incoming = false;
    check(!now(v).any(), "answered or dropped: silence");
}

void test_samples() {
    constexpr std::uint32_t rate = 48000;
    for (const auto bell : {dispatch::Bell::approach, dispatch::Bell::home, dispatch::Bell::neighbour, dispatch::Bell::dnc, dispatch::Bell::circular, dispatch::Bell::radio, dispatch::Bell::hump_fast, dispatch::Bell::hump_back}) {
        const auto s = dispatch::bell_samples(bell, rate);
        const std::string name = bell == dispatch::Bell::approach    ? "the approach bell"
                                 : bell == dispatch::Bell::home      ? "the bell right before the entry signal"
                                 : bell == dispatch::Bell::neighbour ? "a neighbour's call"
                                 : bell == dispatch::Bell::dnc       ? "the ДНЦ's call"
                                 : bell == dispatch::Bell::circular  ? "the ДНЦ's circular"
                                 : bell == dispatch::Bell::radio     ? "a call by the radio"
                                 : bell == dispatch::Bell::hump_fast ? "a cut too fast"
                                                                     : "cars that go back";
        check(s.size() >= 2 * rate && s.size() <= 8 * rate, name + ": a loop of some seconds");
        if (s.empty()) continue;
        float peak = 0.0f;
        bool finite = true;
        for (const float v : s) {
            finite = finite && std::isfinite(v);
            peak = std::max(peak, std::abs(v));
        }
        check(finite && peak > 0.2f && peak <= 0.95f, name + ": heard, and under the full scale");
        check(std::abs(s.front()) < 0.02f && std::abs(s.back()) < 0.02f, name + ": the loop's ends meet in silence");
        // It rings in its first second and a half and is silent in its last second.
        const auto rms = [&](const std::size_t from, const std::size_t to) {
            double sum = 0.0;
            for (std::size_t i = from; i < to; ++i) sum += static_cast<double>(s[i]) * s[i];
            return std::sqrt(sum / static_cast<double>(to - from));
        };
        check(rms(rate / 10, rate) > 0.03, name + ": it rings at its beginning");
        check(rms(s.size() - rate, s.size()) < 0.003, name + ": and has a pause before it rings again");
        check(dispatch::bell_samples(bell, rate) == s, name + ": the same every time");
    }
    check(dispatch::bell_samples(dispatch::Bell::approach, 48000) != dispatch::bell_samples(dispatch::Bell::neighbour, 48000), "the bells differ");
    // The approach's two are told apart by ear: one long ring, three short ones with silence between.
    {
        const auto pause = [&](const dispatch::Bell bell) {
            const auto s = dispatch::bell_samples(bell, 48000);
            double quietest = 1.0;
            for (std::size_t at = 48000 / 10; at + 4800 <= 48000 * 14 / 10; at += 2400) {
                double sum = 0.0;
                for (std::size_t i = at; i < at + 4800; ++i) sum += static_cast<double>(s[i]) * s[i];
                quietest = std::min(quietest, std::sqrt(sum / 4800.0));
            }
            return quietest;
        };
        check(pause(dispatch::Bell::home) < pause(dispatch::Bell::approach) * 0.5, "the bell before the entry signal is broken into rings, the approach's is not");
    }
    // The console's in the game: the same two.
    {
        const auto far_bell = openrts::viewer::make_approach_bell(), home_bell = openrts::viewer::make_home_bell();
        for (const auto& clip : {far_bell, home_bell}) {
            float peak = 0.0f;
            for (const float v : clip->samples) peak = std::max(peak, std::abs(v));
            check(clip->frames == clip->samples.size() && peak > 0.7f && peak <= 0.81f && std::abs(clip->samples.back()) < 0.01f, "the game's console: a bell heard, its end silent");
        }
        check(far_bell->frames < home_bell->frames && home_bell->frames < 2 * home_bell->sample_rate, "the one before the home signal is longer, under two seconds");
        check(openrts::viewer::make_approach_bell()->samples == far_bell->samples, "the same every time");
    }
    check(dispatch::bell_samples(dispatch::Bell::dnc, 48000) != dispatch::bell_samples(dispatch::Bell::circular, 48000), "the circular is not the call of one station");
}

// The hump's two: each once as it begins, what is there at the first look never.
void test_hump() {
    dispatch::HumpWatch watch;
    HumpView view;
    const auto rings = [&] {
        const auto r = watch.step(&view);
        return std::string(r.fast ? "fast" : "") + (r.back ? "back" : "");
    };
    view.back = {3};
    check(rings().empty(), "what is there when the console first sees the hump does not ring");
    view.speeds = {{.brake = 2, .cut = 4, .aim = 120, .now = 118, .fast = false}};
    check(rings().empty(), "a cut over a retarder does not ring");
    view.speeds.front().now = 140;
    view.speeds.front().fast = true;
    check(rings() == "fast" && rings().empty(), "left too fast: once");
    view.speeds.push_back({.brake = 5, .cut = 4, .aim = 120, .now = 151, .fast = true});
    check(rings() == "fast", "... and the next time by another retarder");
    view.back = {3, 7};
    check(rings() == "back" && rings().empty(), "cars go back from another track: once");
    view.back.clear();
    check(rings().empty(), "over: silence");
    view.back = {7};
    check(rings() == "back", "the next case");
    (void)watch.step(nullptr);
    check(rings().empty(), "another seat and back: nothing anew");
}

// A clip of the user's own in place of a bell, by its name.
void test_own_clip() {
    const auto folder = std::filesystem::temp_directory_path() / "openrts-own-bells";
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    const auto level = [&](const dispatch::Bells& ring) {
        openrts::arm::DeviceSound player(true, false, folder);
        player.play(ring, {});
        std::vector<float> out(48000 * 2, 0.0f);
        player.render(out.data(), out.size() / 2);
        double sum = 0.0;
        for (const float v : out) sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(out.size()));
    };
    dispatch::Bells back, fast;
    back.hump_back = fast.hump_fast = true;
    const double made = level(back);
    {
        // A second of silence, 8 kHz, 8 bits.
        std::string wav = "RIFF";
        const auto le = [&](const std::uint32_t v, const int bytes) {
            for (int i = 0; i < bytes; ++i) wav += static_cast<char>(v >> (8 * i) & 0xFF);
        };
        le(36 + 8000, 4), wav += "WAVEfmt ", le(16, 4), le(1, 2), le(1, 2), le(8000, 4), le(8000, 4), le(1, 2), le(8, 2), wav += "data", le(8000, 4), wav.append(8000, static_cast<char>(0x80));
        std::ofstream(folder / (std::string(dispatch::bell_file(dispatch::Bell::hump_back)) + ".wav"), std::ios::binary) << wav;
    }
    check(made > 0.02 && level(back) < 0.005, "the user's own clip sounds in its place: " + std::to_string(made) + ", " + std::to_string(level(back)));
    check(level(fast) > 0.01, "... and the others stay as made");
    std::filesystem::remove_all(folder, ec);
}

// The АРМ's player, mixed without a device: a bell is heard while it rings and the sound is on.
void test_player() {
    openrts::arm::DeviceSound silent(false);
    check(!silent.device() && !silent.note().empty(), "--no-sound: no device, and the menu says why");
    openrts::arm::DeviceSound bells(true, false);
    check(bells.device() && bells.note().empty(), "the player has its mixer");
    const auto level = [&] {
        std::vector<float> out(48000 * 2 * 2, 0.0f); // two seconds, stereo
        bells.render(out.data(), out.size() / 2);
        double sum = 0.0;
        for (const float v : out) sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(out.size()));
    };
    dispatch::SoundSettings on;
    bells.play({}, on);
    check(level() < 1e-5, "nothing rings: silence");
    // The approach bell: its moment is one frame's, its burst plays to the end and is not repeated.
    bells.play({true, false, false}, on);
    bells.play({}, on);
    const double loud = level();
    check(loud > 0.01, "a train has come: the approach bell is heard, a whole burst");
    bells.play({}, on);
    (void)level();
    bells.play({}, on);
    check(level() < 1e-5, "one burst for a train, then silence: it does not ring on");
    dispatch::Bells near;
    near.home = true;
    bells.play(near, on);
    bells.play({}, on);
    check(level() > 0.01, "a train right before the entry signal: its bell is heard");
    bells.play({}, on);
    (void)level();
    bells.play({}, on);
    check(level() < 1e-5, "... one burst too");
    dispatch::SoundSettings quiet = on;
    quiet.volume = 0.2f;
    bells.play({true, false, false}, quiet);
    bells.play({}, quiet);
    const double soft = level();
    check(soft > 1e-4 && soft < loud * 0.6, "a lower loudness is a quieter bell");
    bells.play({}, on);
    (void)level();
    dispatch::SoundSettings off = on;
    off.on = false;
    bells.play({true, true, true, true}, off);
    check(level() < 1e-5, "«Звук: выключен»: the bells ring silently");
    bells.play({true, false, false}, on);
    bells.play({}, off);
    check(level() < 1e-5, "... and a bell that rings stops when the sound is switched off");
    // A selector's call rings as long as it is there.
    bells.play({false, true, false}, on);
    const double first = level(); // the ringing, 0 to 2 s of the call's four
    bells.play({false, true, false}, on);
    (void)level(); // its pause
    bells.play({false, true, false}, on);
    check(first > 0.01 && level() > 0.01, "a neighbour's call rings again and again while it is not answered");
    bells.play({}, on);
    check(level() < 1e-5, "answered: silence at once");
    bells.play({false, true, true}, on);
    check(level() > 0.01, "a neighbour's and the ДНЦ's calls are heard together");
}

// The selector's voice between two consoles' sounds, mixed without a device.
void test_voice() {
    constexpr double pi = 3.14159265358979323846;
    openrts::arm::DeviceSound speaker(true, false), listener(true, false);
    check(!listener.voice_sound().speaks && !listener.voice_sound().note.empty(), "no microphone: it cannot speak, and says why");
    check(listener.voice_sound().hears, "... but it hears");
    const dispatch::SoundSettings on;
    const dispatch::MicrophoneUse off_air, button{dispatch::MicrophoneUse::To::channel};
    double time = 0.0;
    std::uint64_t phase = 0;
    // 20 ms of a voice-like tone into a console's microphone.
    const auto say = [&](openrts::arm::DeviceSound& who) {
        float samples[960];
        for (auto& v : samples) {
            const double t = static_cast<double>(phase++) / 48000.0;
            v = static_cast<float>(0.25 * std::sin(2.0 * pi * 300.0 * t) + 0.1 * std::sin(2.0 * pi * 900.0 * t));
        }
        who.feed_microphone(samples, 960);
    };
    const auto level = [&](openrts::arm::DeviceSound& who, const double seconds) {
        std::vector<float> out(static_cast<std::size_t>(48000 * seconds) * 2, 0.0f);
        who.render(out.data(), out.size() / 2);
        double sum = 0.0;
        for (const float v : out) sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(out.size()));
    };
    // The speaker's frames as the server relays them: his user number put on.
    const auto relayed = [](std::vector<dispatch::VoicePacket> packets, const std::uint32_t user) {
        for (auto& p : packets) p.speaker = user;
        return packets;
    };

    // The button is up: the microphone gives nothing.
    say(speaker);
    check(speaker.voice(off_air, {}, on, time).empty(), "the button is not held: nothing goes out");
    check(speaker.voice_sound().speaks, "a microphone: it can speak");

    // A second of talk, frame by frame.
    std::size_t sent = 0;
    bool numbered = true, ended = false;
    double heard = 0.0;
    for (int i = 0; i < 50; ++i) {
        time += 0.02;
        say(speaker);
        const auto out = speaker.voice(button, {}, on, time);
        for (const auto& p : out) {
            numbered = numbered && p.sequence == sent && !p.opus.empty() && !p.last;
            ++sent;
        }
        (void)listener.voice(off_air, relayed(out, 7), on, time);
        heard = std::max(heard, level(listener, 0.02));
    }
    check(sent >= 50 && numbered, "a talk: a frame every 20 ms, numbered from 0");
    check(speaker.voice_sound().level > 0.05f, "the microphone's level is shown while he speaks");
    check(listener.talks() == 1 && heard > 0.01, "the other console hears him");
    // The button let go: the talk ends with a frame that says so.
    for (int i = 0; i < 20 && !ended; ++i) {
        time += 0.02;
        const auto out = speaker.voice(off_air, {}, on, time);
        for (const auto& p : out) ended = ended || (p.last && p.opus.empty());
        (void)listener.voice(off_air, relayed(out, 7), on, time);
    }
    check(ended, "the button let go: the talk's last frame");
    (void)level(listener, 1.0);
    check(listener.talks() == 0 && level(listener, 0.2) < 1e-4, "... and silence at the listener");

    // Under one's own button the others are not heard.
    say(listener);
    heard = 0.0;
    for (int i = 0; i < 25; ++i) {
        time += 0.02;
        say(speaker);
        say(listener);
        const auto out = speaker.voice(button, {}, on, time);
        (void)listener.voice(button, relayed(out, 7), on, time);
        heard = std::max(heard, level(listener, 0.02));
    }
    check(heard < 1e-4, "holding one's own button: the others are not heard");
    // He lets go, the other speaks on: heard again, the same talk.
    heard = 0.0;
    for (int i = 0; i < 40; ++i) {
        time += 0.02;
        say(speaker);
        const auto out = speaker.voice(button, {}, on, time);
        (void)listener.voice(off_air, relayed(out, 7), on, time);
        heard = std::max(heard, level(listener, 0.02));
    }
    check(heard > 0.01, "the button let go: he is heard again");
    // The frames stop without an end (he left the talk, the server sends no more): the talk plays out.
    for (int i = 0; i < 50; ++i) {
        time += 0.02;
        (void)listener.voice(off_air, {}, on, time);
        (void)level(listener, 0.02);
    }
    check(listener.talks() == 0, "no frames for half a second: the talk is over");

    // «Звук: выключен» and the voices' loudness.
    dispatch::SoundSettings off = on;
    off.on = false;
    openrts::arm::DeviceSound third(true, false);
    heard = 0.0;
    for (int i = 0; i < 25; ++i) {
        time += 0.02;
        say(speaker);
        const auto out = speaker.voice(button, {}, on, time);
        (void)third.voice(off_air, relayed(out, 7), off, time);
        heard = std::max(heard, level(third, 0.02));
    }
    check(heard < 1e-5, "«Звук: выключен»: no voices either");
    openrts::arm::DeviceSound silent(false);
    check(silent.voice(button, {}, on, time).empty() && !silent.voice_sound().speaks && !silent.voice_sound().hears, "--no-sound: no voice at all");
}

// A neighbour's line with the microphone open (talk.hpp): the others are heard all the while, the end is at once.
void test_open_microphone() {
    using To = dispatch::MicrophoneUse::To;
    constexpr double pi = 3.14159265358979323846;
    openrts::arm::DeviceSound one(true, false), other(true, false);
    const dispatch::SoundSettings on;
    const dispatch::MicrophoneUse off_air, button{To::channel}, line{To::line, StationId{1}, true}, radio{To::train}, short_radio{To::station};
    double time = 0.0;
    std::uint64_t phase = 0;
    const auto say = [&](openrts::arm::DeviceSound& who) {
        float samples[960];
        for (auto& v : samples) v = static_cast<float>(0.3 * std::sin(2.0 * pi * 300.0 * static_cast<double>(phase++) / 48000.0));
        who.feed_microphone(samples, 960);
    };
    const auto level = [&](openrts::arm::DeviceSound& who, const double seconds) {
        std::vector<float> out(static_cast<std::size_t>(48000 * seconds) * 2, 0.0f);
        who.render(out.data(), out.size() / 2);
        double sum = 0.0;
        for (const float v : out) sum += static_cast<double>(v) * v;
        return std::sqrt(sum / static_cast<double>(out.size()));
    };
    const auto from = [](std::vector<dispatch::VoicePacket> packets, const std::uint32_t user) {
        for (auto& p : packets) p.speaker = user;
        if (!packets.empty()) packets.front().begins = packets.front().sequence == 0;
        return packets;
    };
    // Before the line: what the room says is not taken, and is not in the talk's beginning.
    for (int i = 0; i < 10; ++i) say(one);
    check(one.voice(off_air, {}, on, time).empty() && !one.microphone_taken(), "no line: the microphone is not taken");
    time += 0.02;
    const auto first = one.voice(line, {}, on, time);
    check(one.microphone_taken(), "the line is up: the microphone is open with no button");
    check(first.empty(), "what was said before the line came up is not said into it");
    // Both speak at once and hear each other.
    double heard_one = 0.0, heard_other = 0.0;
    std::vector<dispatch::VoicePacket> to_one, to_other = from(first, 7);
    std::size_t frames = 0;
    for (int i = 0; i < 60; ++i) {
        time += 0.02;
        say(one);
        say(other);
        const auto a = one.voice(line, to_one, on, time), b = other.voice(line, to_other, on, time);
        frames += a.size();
        to_other = from(a, 7);
        to_one = from(b, 8);
        heard_one = std::max(heard_one, level(one, 0.02));
        heard_other = std::max(heard_other, level(other, 0.02));
    }
    check(frames >= 58, "a frame every 20 ms while the line is up");
    check(heard_one > 0.01 && heard_other > 0.01, "an open line: both speak and both are heard at once");
    // The line is over: no frame of speech more, the talk's end at once, the device given back.
    say(one);
    time += 0.02;
    auto last = one.voice(off_air, {}, on, time);
    check(last.size() == 1 && last[0].last && last[0].opus.empty(), "the line's end: not a word more, only the talk's last mark");
    check(!one.microphone_taken(), "... and the microphone is given back at once");
    say(one);
    time += 0.02;
    check(one.voice(off_air, {}, on, time).empty() && !one.microphone_taken(), "... and stays so");
    // A button over the open line: the line's talk ends, the button's goes where it says; then the line again.
    time += 0.02;
    (void)one.voice(line, {}, on, time);
    say(one);
    time += 0.02;
    check(!one.voice(line, {}, on, time).empty(), "the line is up again");
    say(one);
    time += 0.02;
    last = one.voice(radio, {}, on, time);
    check(!last.empty() && last[0].last && last[0].air == dispatch::Air::selector, "the radio's button over an open line: the line's talk ends first");
    for (std::size_t i = 1; i < last.size(); ++i) check(last[i].air == dispatch::Air::train, "... and nothing of the line goes after it");
    say(one);
    time += 0.02;
    last = one.voice(radio, {}, on, time);
    check(last.size() == 1 && last[0].air == dispatch::Air::train && !last[0].last, "while the button is held the words go by the radio alone");
    // From one radio to the other with no pause: two talks.
    say(one);
    time += 0.02;
    last = one.voice(short_radio, {}, on, time);
    check(!last.empty() && last[0].last && last[0].air == dispatch::Air::train, "the other radio's button: the first one's talk ends");
    bool mixed = false;
    for (std::size_t i = 1; i < last.size(); ++i) mixed = mixed || last[i].air != dispatch::Air::station;
    check(!mixed, "... and nothing goes to both");
    time += 0.02;
    (void)one.voice(off_air, {}, on, time);
    for (int i = 0; i < 30; ++i) (void)one.voice(off_air, {}, on, time += 0.02);
    check(!one.microphone_taken(), "the line was open before the buttons: its end gives the microphone back after them too");
    // Under a button: as before the tail of a talk is said, and the device stays taken for the next one.
    say(one);
    time += 0.02;
    (void)one.voice(button, {}, on, time);
    say(one);
    time += 0.02;
    last = one.voice(off_air, {}, on, time);
    check(!last.empty() && !last[0].last, "a button let go: the end of the word is still said");
    for (int i = 0; i < 30; ++i) (void)one.voice(off_air, {}, on, time += 0.02);
    check(one.microphone_taken(), "... and the microphone's device stays for the next talk");
    // The radio's talks have a loudness of their own.
    dispatch::SoundSettings quiet = on;
    quiet.radio_train_volume = 0.0f;
    openrts::arm::DeviceSound third(true, false), fourth(true, false);
    double loud = 0.0, silent = 0.0;
    for (int i = 0; i < 40; ++i) {
        time += 0.02;
        say(one);
        auto packets = from(one.voice(radio, {}, on, time), 9);
        for (auto& p : packets) p.nick = "Иванов";
        (void)third.voice(off_air, packets, on, time);
        (void)fourth.voice(off_air, packets, quiet, time);
        loud = std::max(loud, level(third, 0.02));
        silent = std::max(silent, level(fourth, 0.02));
    }
    check(loud > 0.01 && silent < 1e-4, "the train radio's talk is heard by its own loudness");
}

// The keys and the buttons (talk.hpp): what the server is told, where the microphone is.
void test_talk_keys() {
    using To = dispatch::MicrophoneUse::To;
    using K = VoiceAction::Kind;
    const StationId north{1}, south{2};
    VoiceState v;
    v.available = true;
    v.channel.exists = true;
    v.channel.dnc.user = 9;
    v.neighbours = {{north, {north, 11, "Иванов"}}, {south, {south, 12, "Петрова"}}};
    dispatch::TalkKeys keys;
    dispatch::TalkKeys::Now now;
    now.voice = &v;
    now.selector = now.train = now.station = true;
    now.open_line = true;
    const auto step = [&] { return keys.step(now); };
    const auto is = [](const std::vector<VoiceAction>& actions, std::initializer_list<VoiceAction> wanted) {
        return std::equal(actions.begin(), actions.end(), wanted.begin(), wanted.end(), [](const VoiceAction& a, const VoiceAction& b) { return a.kind == b.kind && a.station == b.station && a.on == b.on; });
    };
    check(step().empty() && !keys.use().on(), "nothing is on: the microphone goes nowhere");
    now.blue = true;
    check(step().empty() && !keys.use().on(), "the blue key with nothing chosen: nowhere");
    now.blue = false;
    check(is(keys.press_line(v, north, false), {{K::call, north}}), "a line's key calls the neighbour");
    v.neighbours[0].call = CallState::ringing;
    check(step().empty() && !keys.use().on(), "a call that only rings opens no microphone");
    check(is(keys.press_line(v, north, false), {{K::cancel, north}}), "... the same key takes the call back");
    check(is(keys.press_red(v, false), {{K::cancel, north}}), "... and so does the red one");
    v.neighbours[0].call = CallState::talking;
    check(is(step(), {{K::talk, north, true}}), "the line is up: the microphone is open");
    check(keys.use().to == To::line && keys.use().station == north && keys.use().open, "... on that line, with no button");
    check(step().empty(), "said to the server once");
    // A button of the radio over it: the line is silent, and only the radio has it.
    now.train_held = true;
    check(is(step(), {{K::talk, north, false}}) && keys.use().to == To::train && !keys.use().open, "the radio's button: the line hears nothing meanwhile");
    now.station_held = true;
    check(step().empty() && keys.use().to == To::train, "two buttons at once: the first has the microphone, the other nothing");
    now.train_held = false;
    check(step().empty() && keys.use().to == To::station, "the first let go: the second has it");
    now.station_held = now.blue = true;
    check(keys.use().to == To::station && step().empty() && keys.use().to == To::station, "the blue key under a radio's button: nothing");
    now.station_held = now.blue = false;
    check(is(step(), {{K::talk, north, true}}), "both let go: the open line goes on");
    // The red key.
    check(is(keys.press_red(v, false), {{K::hang_up, north}}), "the red key ends the talk");
    check(is(step(), {{K::talk, north, false}}) && !keys.use().on(), "... and the microphone is off at once, before the server's answer");
    v.neighbours[0].call = CallState::none;
    check(step().empty() && !keys.use().on(), "the line is down");
    // The other side ends it.
    v.neighbours[0].call = CallState::talking;
    (void)step();
    check(keys.use().on(), "the line is up again");
    v.neighbours[0].call = CallState::none;
    check(is(step(), {{K::talk, north, false}}) && !keys.use().on(), "the other side has hung up: the microphone is off");
    // Two lines: the microphone is the last one's; the one left does not open by itself.
    v.neighbours[0].call = CallState::talking;
    (void)step();
    v.neighbours[1].call = CallState::talking;
    check(is(step(), {{K::talk, north, false}, {K::talk, south, true}}), "a second line: the microphone goes to it alone");
    v.neighbours[1].call = CallState::none;
    check(is(step(), {{K::talk, south, false}}) && !keys.use().on() && keys.chosen_line() == north, "the second is over: the first stays and is shut");
    check(keys.press_line(v, north, false).empty() && is(step(), {{K::talk, north, true}}), "its key opens it again");
    // The window is closed; the link is lost; the seat is left.
    keys.shut();
    check(is(step(), {{K::talk, north, false}}) && !keys.use().on(), "the window closed: the microphone is off, the line stands");
    check(keys.press_line(v, north, false).empty() && is(step(), {{K::talk, north, true}}), "the line's key again");
    now.voice = nullptr;
    check(step().empty() && !keys.use().on(), "the link is lost: the microphone is off");
    now.voice = &v;
    check(step().empty() && !keys.use().on(), "the link is back with the line on it: nothing opens by itself");
    now.blue = true;
    check(is(step(), {{K::talk, north, true}}) && !keys.use().open, "the blue key held speaks there all the same");
    now.blue = false;
    (void)step();
    // «Говорить по кнопке»: a line opens nothing.
    now.open_line = false;
    v.neighbours[0].call = CallState::none;
    (void)step();
    v.neighbours[0].call = CallState::talking;
    check(step().empty() && !keys.use().on(), "by the button: a line that is up opens no microphone");
    now.blue = true;
    check(is(step(), {{K::talk, north, true}}), "the blue key held: into the line");
    v.neighbours[0].call = CallState::none;
    check(is(step(), {{K::talk, north, false}}) && !keys.use().on(), "hung up with the key held: nowhere");
    now.blue = false;
    (void)step();
    // The ДНЦ's channel: by the button only, the open line silent meanwhile.
    now.open_line = true;
    v.channel.incoming = true;
    check(is(keys.press_channel(v), {{K::answer}, {K::join_channel}}), "the ДНЦ's key answers and enters the channel");
    v.channel.incoming = false;
    v.channel.joined = true;
    check(step().empty() && keys.chosen() == To::channel && !keys.use().on(), "the channel opens no microphone");
    now.blue = true;
    check(is(step(), {{K::talk, StationId::none, true}}) && keys.use().to == To::channel, "the blue key held: into the channel");
    now.blue = false;
    check(is(step(), {{K::talk, StationId::none, false}}), "let go");
    v.neighbours[1].call = CallState::talking;
    check(is(step(), {{K::talk, south, true}}), "a neighbour's line beside the channel is open");
    now.blue = true;
    check(is(step(), {{K::talk, south, false}, {K::talk, StationId::none, true}}), "the blue key then speaks to the ДНЦ, and the line does not hear it");
    now.blue = false;
    (void)step();
    check(is(keys.press_red(v, false), {{K::hang_up, south}}), "the red key ends the line first");
    v.neighbours[1].call = CallState::none;
    (void)step();
    check(is(keys.press_red(v, false), {{K::leave_channel}}), "... then leaves the channel");
    // No rights, no microphone: the buttons do nothing.
    now.selector = now.train = now.station = false;
    now.blue = now.train_held = now.station_held = true;
    check(step().empty() && !keys.use().on(), "a console that cannot speak: the buttons open nothing");
    // The ДНЦ's own console: always in the channel, the blue key speaks there.
    dispatch::TalkKeys chief;
    VoiceState section = v;
    section.channel.joined = true;
    dispatch::TalkKeys::Now his;
    his.voice = &section;
    his.dnc = his.selector = true;
    (void)chief.step(his);
    his.blue = true;
    check(is(chief.step(his), {{K::talk, StationId::none, true}}), "the ДНЦ's blue key speaks into his channel");
    check(is(chief.press_line(section, north, true), {{K::call, north}}), "a station's key calls its ДСП");
    section.channel.ringing = {north};
    check(is(chief.press_line(section, north, true), {{K::cancel, north}}), "... and takes the call back");
    check(is(chief.press_red(section, true), {{K::cancel}}), "the red key takes back every call");
}

// A seat's radio zone by its station's place.
void test_radio_zone() {
    const auto zone = dispatch::radio_zone_of({-6100, 14931, -512, 900, 1400, 12300});
    check(zone.tile_x == -6100 && zone.tile_z == 14931 && zone.x == -512.0f && zone.z == 900.0f, "the zone is round the station");
    check(zone.station_m == 4000.0f && zone.train_m == 12300.0f, "the station radio over the station, the train radio to the neighbour");
    const auto big = dispatch::radio_zone_of({0, 0, 0, 0, 9000, 2000});
    check(big.station_m == 11000.0f && big.train_m == 11000.0f, "a big station is in both whole");
    check(dispatch::radio_zone_of({0, 0, 0, 0, 500, 90000}).train_m == 30000.0f && dispatch::radio_zone_of({0, 0, 0, 0, 500, 0}).train_m == 10000.0f, "the train radio's bounds");
}

void test_settings() {
    dispatch::SoundSettings s;
    check(s.on && s.volume > 0.0f, "the sound is on unless switched off");
    s.on = false;
    s.volume = 0.35f;
    const auto back = dispatch::sound_settings_from(dispatch::sound_settings_text(s));
    check(!back.on && std::abs(back.volume - 0.35f) < 0.006f, "the setting comes there and back");
    s.voice_volume = 1.5f;
    s.microphone_gain = 2.25f;
    s.microphone = "Микрофон (USB Audio = 2)";
    check(dispatch::sound_settings_from(dispatch::sound_settings_text(s)) == s, "the voices' loudness and the microphone come there and back");
    check(!dispatch::SoundSettings{}.open_line && !dispatch::sound_settings_from("sound=1\nvoice_volume=100\n").open_line,
          "a neighbour's line is spoken into by the button until the person says otherwise");
    s.open_line = true;
    s.radio_train = false;
    s.radio_station_volume = 0.4f;
    s.radio_dispatchers = true;
    s.key_train = "MouseX1";
    s.key_selector = "LeftCtrl";
    check(dispatch::sound_settings_from(dispatch::sound_settings_text(s)) == s, "the open line, the radio and the talk keys come there and back");
    check(dispatch::sound_settings_from("sound=0\nvolume=35\n").voice_volume == 1.0f, "an older file: the voice's settings are the usual ones");
    check(dispatch::sound_settings_from("") == dispatch::SoundSettings{}, "no file: the usual setting");
    check(dispatch::sound_settings_from("volume=900\nrubbish\nsound=1\n").volume == 1.0f, "a wild loudness is held within 0..100 %");
}

} // namespace

int main(int argc, char** argv) {
    // By hand: whether this computer's sound device opens (nothing is played).
    if (argc > 1 && std::string(argv[1]) == "--device") {
        openrts::arm::DeviceSound bells(true);
        bells.play({}, {});
        std::printf("signalling sound: the device %s\n", bells.device() ? "opens" : "does not open");
        return 0;
    }
    const std::filesystem::path file = std::filesystem::path(OPENRTS_SOURCE_DIR) / "arm" / "demo" / "sim-line.json5";
    auto loaded = sim::load_line(file);
    if (!loaded.ok()) {
        std::fprintf(stderr, "FAIL: the line does not read: %s\n", loaded.error.c_str());
        return 1;
    }
    test_approach(loaded.line);
    test_calls(loaded.line);
    test_samples();
    test_player();
    test_hump();
    test_own_clip();
    test_voice();
    test_open_microphone();
    test_talk_keys();
    test_radio_zone();
    test_settings();
    if (failures != 0) {
        std::fprintf(stderr, "%d failed\n", failures);
        return 1;
    }
    std::printf("signalling sound: ok\n");
    return 0;
}
