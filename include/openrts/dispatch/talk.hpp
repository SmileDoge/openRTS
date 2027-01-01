// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Where a console's one microphone goes (docs/native-signalling-implementation.md,
// "The selector's voice", "The radio with the drivers"). No window and no
// device here: the selector's and the radio's windows press the keys and hold
// the buttons (selector_desk.cpp, radio_desk.cpp), the sound takes the answer
// (ConsoleSound::voice).
//
// The selector's keys, as on the apparatus the dispatchers among the testers
// described (2027-01-01):
//   a station's key   calls it, answers it, and is the line's once it is up;
//   the ДНЦ's key     answers the ДНЦ and enters the channel;
//   the red key       ends: the talk, one's own call, a call that rings here,
//                     and with none of them the channel is left;
//   the blue key      the microphone, while it is held.
// The key pressed last is the chosen one: the microphone is its. In the ДНЦ's
// channel one speaks with the blue key held. On a neighbour's line the same,
// or, where the person chose so, the microphone is open from the line's coming
// up till its end and both speak as by a telephone; the blue key held speaks
// into the channel meanwhile, and the line hears nothing of it.
//
// An open microphone opens by the person's own key alone (the call, the
// answer, the line's key again) and never by itself: a line that is left when
// another one ends stays shut, and so does one after the window was closed.
//
// One microphone, one way at a time: of the talk buttons held together (the
// blue key, the two radios') the first has it, the others nothing until it is
// let go. An open line is silent while any of them is held.

#include <openrts/signalling/session.hpp>

#include <cstdint>
#include <vector>

namespace openrts::dispatch {

// What carries a talk: the selector, the train radio (КВ), the station radio (УКВ).
enum class Air : std::uint8_t { selector, train, station };

struct MicrophoneUse {
    enum class To : std::uint8_t { nowhere, channel, line, train, station };
    To to = To::nowhere;
    signalling::StationId station = signalling::StationId::none; // line: the other end
    bool open = false;                                           // line: with no button held, till the line's end
    [[nodiscard]] bool on() const noexcept { return to != To::nowhere; }
    [[nodiscard]] bool radio() const noexcept { return to == To::train || to == To::station; }
    [[nodiscard]] Air air() const noexcept { return to == To::train ? Air::train : to == To::station ? Air::station : Air::selector; }
    friend bool operator==(const MicrophoneUse&, const MicrophoneUse&) = default;
};

class TalkKeys {
public:
    using Actions = std::vector<signalling::VoiceAction>;

    // The selector's keys; what they say to the server.
    [[nodiscard]] Actions press_line(const signalling::VoiceState& voice, signalling::StationId station, bool dnc);
    [[nodiscard]] Actions press_channel(const signalling::VoiceState& voice);
    [[nodiscard]] Actions press_red(const signalling::VoiceState& voice, bool dnc);

    struct Now {
        const signalling::VoiceState* voice = nullptr; // null: no selector (no link, no seat)
        bool dnc = false;
        bool selector = false; // this console can speak on it (or only show that it does: a server with calls alone)
        bool train = false;    // ... on the train radio
        bool station = false;  // ... on the station radio
        bool open_line = false; // the person's choice: a neighbour's line with no button
        // The buttons held now.
        bool blue = false, train_held = false, station_held = false;
    };
    // Once a frame: what is said to the server of the talk buttons; use() is the microphone's from now.
    [[nodiscard]] Actions step(const Now& now);
    [[nodiscard]] const MicrophoneUse& use() const noexcept { return use_; }

    // An open microphone is shut; the line stays. Its key opens it again.
    void shut() noexcept { open_ = false; }

    // The key pressed last: nothing, the channel, a line.
    [[nodiscard]] MicrophoneUse::To chosen() const noexcept { return chosen_; }
    [[nodiscard]] signalling::StationId chosen_line() const noexcept { return line_; }

private:
    void choose(MicrophoneUse::To to, signalling::StationId line, bool open);

    MicrophoneUse::To chosen_ = MicrophoneUse::To::nowhere;
    signalling::StationId line_ = signalling::StationId::none;
    bool open_ = false;    // the chosen line's microphone may be open: a key of the person's made it so
    bool looked_ = false;  // the selector has been looked at once: what stood then was not raised here
    bool joined_ = false;  // ... and was in the channel
    std::vector<signalling::StationId> up_; // the lines that were up
    enum class Held : std::uint8_t { none, blue, train, station };
    Held held_ = Held::none; // the button that has the microphone
    MicrophoneUse use_;
};

} // namespace openrts::dispatch
