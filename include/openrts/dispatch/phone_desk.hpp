// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The consoles' apparatuses for talking: the selector (the ДНЦ's channel, the
// lines of the neighbouring stations) and the radio with the drivers (the
// train radio, КВ; the station radio, УКВ), a window each
// (docs/native-signalling-implementation.md, "The selector's voice", "The
// radio with the drivers"; sheets 52 and 53). The windows press the keys and
// hold the buttons of the one TalkBoard; where the microphone goes is
// talk.hpp's to say, the workplace carries it.

#include <openrts/dispatch/client.hpp>
#include <openrts/dispatch/console.hpp>
#include <openrts/dispatch/sounds.hpp>
#include <openrts/dispatch/talk.hpp>

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openrts::dispatch {

// --- The radio, as a console's connection has it (ServerConnection)

struct RadioMeans {
    bool there = false;    // a server's radio at all: calls go and come
    bool station = false;  // ... with the station radio beside the train radio
    bool recorded = false; // the server has said it records the voice
};
struct RadioCall {
    Air air = Air::train;
    std::string nick;
    bool dispatcher = false;
    std::string train;  // its number, or its name; empty: none
    bool echo = false;  // one's own call back: `heard` by so many
    unsigned heard = 0;
};
// Where the drivers hear this console and are heard: circles round the seat's station.
struct RadioZone {
    std::int32_t tile_x = 0, tile_z = 0;
    float x = 0.0f, z = 0.0f;
    float train_m = 0.0f, station_m = 0.0f; // the radii
    friend bool operator==(const RadioZone&, const RadioZone&) = default;
};
// A station's: the train radio to its farthest neighbour (10 to 30 km), the
// station radio over the station and its approaches (4 km at the least).
[[nodiscard]] RadioZone radio_zone_of(const signalling::StationPlace& place);

// --- What the windows share with the sound

struct TalkBoard {
    enum class Button : std::uint8_t { none, selector, train, station };
    TalkKeys keys;
    // Held in a window this frame; the workplace takes them and clears them.
    bool blue = false, train = false, station = false;
    // What this console's sound can do; none: it has no sound of its own.
    std::optional<VoiceSound> sound;
    SoundSettings* settings = nullptr;
    bool settings_changed = false; // to be written
    // A talk button's key being chosen: the next one pressed is it.
    Button assigning = Button::none;
    std::string refused; // why the one pressed was not taken

    [[nodiscard]] std::string* key_of(Button button) const;
    // Its key is down now, the consoles have the keyboard and nobody types.
    [[nodiscard]] bool key_down(Button button) const;
    // Once a frame, before the consoles' own keys: takes the key being chosen. True: this frame's keys are its.
    bool choose_key();
};

// --- The windows

class SelectorDesk {
public:
    SelectorDesk(Client& client, TalkBoard& board) : client_(client), board_(board) {}
    void draw(const Fonts& fonts, double time, bool* open);
    // In words for the status line: «Селектор: вызывает Липовая»; empty: quiet.
    [[nodiscard]] std::string ringing() const;

private:
    void say(const TalkKeys::Actions& actions);
    void station_keys(const Fonts& fonts, double time, float width);
    Client& client_;
    TalkBoard& board_;
};

class RadioDesk {
public:
    RadioDesk(Client& client, TalkBoard& board) : client_(client), board_(board) {}
    // `means`: the connection's; `voice`: the server carries the voice.
    void draw(const Fonts& fonts, double time, bool* open, const RadioMeans& means, bool voice);
    // What came by the radio: a frame of a talk; a call.
    void hear(const VoicePacket& packet, double time);
    void take(const RadioCall& call, double time);
    // A call has come since the last look at it: the bell rings once.
    [[nodiscard]] bool rang() { return std::exchange(rang_, false); }
    // In words for the status line; empty: nobody has called for a while.
    [[nodiscard]] std::string ringing(double time) const;
    // Who speaks there now; empty: nobody.
    [[nodiscard]] std::string speaking(Air air, double time) const;

    struct Ask {
        Air air = Air::train;
        std::string to; // one driver's name; empty: everybody within reach
    };
    std::vector<Ask> asked; // the calls this console makes; the workplace sends them
    void call(Air air, std::string to, double time);

private:
    struct Talk {
        Air air = Air::train;
        std::string who;
        double since = 0.0, heard = 0.0;
    };
    struct Note {
        signalling::Tick tick = 0;
        Air air = Air::train;
        std::string who, text;
    };
    // One radio's apparatus, and the field of its direct keys: a driver each.
    void apparatus(Air air, const Fonts& fonts, double time, const RadioMeans& means, bool voice, float width);
    void direct_keys(Air air, const Fonts& fonts, double time, bool there);
    void note(Air air, std::string who, std::string text);
    void settle(double time);
    [[nodiscard]] std::string who(const std::string& nick, bool dispatcher) const;

    Client& client_;
    TalkBoard& board_;
    std::map<std::string, Talk> talks_; // by the speaker's name
    std::deque<Note> notes_;            // the newest first
    std::string caller_[2];             // the last who called, by the radio: as shown
    std::string caller_nick_[2];        // ... and their name
    double called_at_[2] = {-1.0e9, -1.0e9};
    double asked_at_ = -1.0e9; // the server takes one call in some seconds
    bool rang_ = false;
};

// Over every window while the microphone is open with no button held: what it
// is, whom it goes to, and the key that shuts it. True: the key is pressed.
[[nodiscard]] bool open_microphone_sign(const Fonts& fonts, const std::string& to);

} // namespace openrts::dispatch
