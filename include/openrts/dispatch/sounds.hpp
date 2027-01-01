// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// A console's sound: its bells (which of them ring now, what each sounds
// like), the voice of the selector and of the radio as the console sees it,
// and the user's setting. No device here: the АРМ plays and records through openrts_audio
// (arm/src/sound.cpp); a workplace in the game's window and the tests have
// no player and stay silent.
//
// The bells:
//   approach   a train of the signal's direction has come onto the approach
//              to an entry signal of the ДСП's own station: one burst for
//              each train, at the moment it comes (testers, 2026-12-18: not
//              all the time it is there). The «Звонок приближения» of the
//              console is lit as long as the train is on the approach.
//   home       ... and that train has passed the signal in front of the entry
//              signal (it is on the section right before the entry signal):
//              another burst, of another sound (testers, 2026-12-09). An
//              approach of one section has this one alone.
//   neighbour  a neighbouring station's call rings on the selector and is
//              not answered yet.
//   dnc        the ДНЦ's call of this one station rings here.
//   circular   the ДНЦ's «Циркуляр» rings here: his call of every ДСП at once.
//   radio      somebody calls by the radio (a driver; another dispatcher):
//              one burst for each call.
//   hump_fast  the hump's console: a cut has left a retarder faster than
//              it was reckoned for it. Once for each.
//   hump_back  ... cars on a track of the yard go back up the hump
//              («Движение назад»). Once for each case.
//
// The sounds are synthesized (no recordings): an electric bell with a hammer
// (one burst) for the approach, a telephone's two gongs for a neighbour, the
// selector's tone calls for the ДНЦ (two tones for one station, three
// rising tones, each longer, for the circular), a high tone and a lower one
// for the radio.
//
// The voice: where a console's microphone goes is talk.hpp's to say (a talk
// button held, or an open line with a neighbour); its 20 ms Opus frames go
// to the server, which relays them to the people in the same talk (the
// ДНЦ's channel: everybody in it; a line of two neighbours: the other one;
// the radio: who hears this console by it, net/voice.hpp).

#include <openrts/dispatch/talk.hpp>
#include <openrts/signalling/hump.hpp>
#include <openrts/signalling/session.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace openrts::dispatch {

// The approach bell of a station: the entry signal and the train coming to
// it (the first such signal in the station's order); none: nothing comes.
struct ApproachBell {
    signalling::SignalId signal = signalling::SignalId::none;
    const signalling::TrainMark* train = nullptr;
};
[[nodiscard]] std::optional<ApproachBell> approach_bell(const signalling::Infrastructure& infra, const signalling::State& state, signalling::StationId station);

struct Bells {
    bool approach = false; // a train has just come onto the approach: one burst begins, and plays to its end
    // The selector's calls: each rings while it is true.
    bool neighbour = false;
    bool dnc = false;
    bool circular = false;
    bool home = false; // a train has just taken the section right before the entry signal: one burst, of its own sound
    bool radio = false; // a call by the radio has just come: one burst
    bool hump_fast = false, hump_back = false; // on the hump just now (HumpWatch): once each
    [[nodiscard]] bool any() const noexcept { return approach || neighbour || dnc || circular || home || radio || hump_fast || hump_back; }
    friend bool operator==(const Bells&, const Bells&) = default;
};
// The selector's calls that ring at a console now.
[[nodiscard]] Bells calls_now(const signalling::VoiceState& voice);

// The approach bell's moment: once for each train, when it comes onto the
// approach to an entry signal of the console's station (a train of the
// signal's direction; two trains on one section are two bells). What is
// already there when the console sits does not ring. The section right
// before the entry signal (its approach's first) has a bell of its own.
class ApproachWatch {
public:
    struct Rings {
        bool approach = false; // a train came onto the approach, farther than its last section
        bool home = false;     // a train took the last section, right before the entry signal
        [[nodiscard]] bool any() const noexcept { return approach || home; }
    };
    // Once a frame. `seat`: the station whose ДСП this console is; none (a
    // ДНЦ, a looker-on): no bell. `state`: null while the console has none
    // yet. `now`: seconds. What has come since the last call.
    Rings step(const signalling::Infrastructure& infra, const signalling::State* state, signalling::StationId seat, double now);

private:
    struct Coming {
        signalling::SignalId signal = signalling::SignalId::none;
        signalling::TrainId train = signalling::TrainId::none;
        double seen = 0.0;
        bool home = false; // it has been on the section right before the signal
    };
    signalling::StationId seat_ = signalling::StationId::none;
    bool primed_ = false;         // the first look is done: what it found has had its bell
    std::vector<Coming> coming_; // the trains on the approach (kept a few seconds after: a train lost for a moment is the same train)
};

// What the ДСПГ is to hear of the hump, each once, as it begins; what is there when their console first sees it is silent.
class HumpWatch {
public:
    struct Rings {
        bool fast = false, back = false;
    };
    // Once a frame; null: this seat has no hump, or nothing is known of it yet.
    Rings step(const signalling::HumpView* view);

private:
    bool primed_ = false;
    std::vector<signalling::HumpView::Speed> fast_;
    std::vector<std::uint16_t> back_;
};

enum class Bell : std::uint8_t { approach, neighbour, dnc, circular, home, radio, hump_fast, hump_back };
inline constexpr std::size_t bell_count = 8;
// The name of the user's own file for it, without its ending: «hump_back» (arm/src/sound.hpp).
[[nodiscard]] const char* bell_file(Bell bell) noexcept;
// One period of a bell, to be looped: mono samples at `rate`, within ±1;
// it begins and ends in silence.
[[nodiscard]] std::vector<float> bell_samples(Bell bell, std::uint32_t rate);

struct SoundSettings {
    bool on = true;
    float volume = 0.7f; // the bells', 0..1
    // The selector's voice.
    float voice_volume = 1.0f;    // the others' voices, 0..2
    std::string microphone;       // its device's name; empty: the system's own
    float microphone_gain = 1.0f; // 0..3
    // A neighbour's line with no button to hold (talk.hpp): the person's own choice, never the program's.
    bool open_line = false;
    // The radio with the drivers: which one is heard, how loud (0..2); the other dispatchers on it.
    bool radio_train = true, radio_station = true;
    float radio_train_volume = 1.0f, radio_station_volume = 1.0f;
    bool radio_dispatchers = false;
    // The talk buttons' keys by their names (ImGui::GetKeyName); empty: none.
    std::string key_selector, key_train, key_station;
    friend bool operator==(const SoundSettings&, const SoundSettings&) = default;
};
[[nodiscard]] std::string sound_settings_text(const SoundSettings& settings);
[[nodiscard]] SoundSettings sound_settings_from(std::string_view text);

// One 20 ms Opus frame of a talk, as a console sends and gets it
// (net::VoiceFrame).
struct VoicePacket {
    std::uint32_t speaker = 0; // the server's user; 0 on the way out
    std::uint16_t sequence = 0; // by talk, from 0
    bool last = false;          // the talk ends with it (no Opus then)
    std::vector<std::uint8_t> opus;
    // As it came (net::VoiceCollector: each frame once): the first of a
    // talk; brought back by a datagram after it.
    bool begins = false;
    bool restored = false;
    // What carries it; of the radio's, as it came: who speaks, how this console hears them (the server's).
    Air air = Air::selector;
    std::string nick;
    bool dispatcher = false;
    float gain = 1.0f, signal = 1.0f;
};

// What the console's sound can do, for the menu and the windows of the selector and the radio.
struct VoiceSound {
    bool hears = false;                   // a sound device plays the others' voices
    bool speaks = false;                  // a microphone is there (and opened, once tried)
    std::string note;                     // why it cannot speak, as a line for the user; empty: it can
    std::vector<std::string> microphones; // the microphones' names
    float level = 0.0f;                   // the microphone's level while it is on, 0..1
};

// What plays the bells and carries the voice.
class ConsoleSound {
public:
    virtual ~ConsoleSound() = default;
    // Once a frame: the bells that ring now, at the user's setting.
    virtual void play(const Bells& bells, const SoundSettings& settings) = 0;
    // False: no sound device (or the sound is off by the command line): the console works silently.
    [[nodiscard]] virtual bool device() const = 0;
    // Why there is no sound, for the menu; empty with a device.
    [[nodiscard]] virtual std::string note() const = 0;
    // The voice, once a frame. `use`: where the microphone goes (nowhere on
    // a server that carries none): its frames are returned, to be sent, each
    // with what carries it. `in`: the frames that came, played. `now`: s.
    // Under a button the others are not heard (no howl from one's own
    // speakers); on an open line they are. Such a line's end is the
    // microphone's at once: nothing more of it goes out, its device is closed.
    virtual std::vector<VoicePacket> voice(const MicrophoneUse& use, const std::vector<VoicePacket>& in, const SoundSettings& settings, double now) = 0;
    [[nodiscard]] virtual VoiceSound voice_sound() const = 0;
    // The microphones looked for again (one was plugged in).
    virtual void find_microphones() = 0;
    // An automatic run's script: a steady tone in place of the microphone
    // (no device is opened for it), to see a talk go through the server.
    virtual void test_tone(bool on) = 0;
};

} // namespace openrts::dispatch
