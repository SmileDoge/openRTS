// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Where a console's one microphone goes (include/openrts/dispatch/talk.hpp).

#include <openrts/dispatch/talk.hpp>

#include <algorithm>

namespace openrts::dispatch {

namespace sg = signalling;
using To = MicrophoneUse::To;
using K = sg::VoiceAction::Kind;

namespace {

const sg::VoiceNeighbour* line_of(const sg::VoiceState& voice, const sg::StationId station) {
    for (const auto& n : voice.neighbours)
        if (n.station == station) return &n;
    return nullptr;
}

bool talking(const sg::VoiceState& voice, const sg::StationId station) {
    const auto* n = line_of(voice, station);
    return n && n->call == sg::CallState::talking;
}

} // namespace

void TalkKeys::choose(const To to, const sg::StationId line, const bool open) {
    chosen_ = to;
    line_ = to == To::line ? line : sg::StationId::none;
    open_ = to == To::line && open;
}

TalkKeys::Actions TalkKeys::press_line(const sg::VoiceState& voice, const sg::StationId station, const bool dnc) {
    const auto* n = line_of(voice, station);
    if (!n) return {};
    if (dnc) {
        // The ДНЦ's: «Вызвать» of a station, and the same key drops it.
        const auto& ringing = voice.channel.ringing;
        return {{std::find(ringing.begin(), ringing.end(), station) != ringing.end() ? K::cancel : K::call, station}};
    }
    switch (n->call) {
    case sg::CallState::none: return {{K::call, station}};
    case sg::CallState::ringing: return {{n->incoming ? K::answer : K::cancel, station}};
    case sg::CallState::talking: choose(To::line, station, true); break;
    }
    return {};
}

TalkKeys::Actions TalkKeys::press_channel(const sg::VoiceState& voice) {
    Actions out;
    if (voice.channel.incoming) out.push_back({K::answer});
    if (!voice.channel.joined) out.push_back({K::join_channel});
    else choose(To::channel, sg::StationId::none, false);
    return out;
}

TalkKeys::Actions TalkKeys::press_red(const sg::VoiceState& voice, const bool dnc) {
    if (dnc) return voice.channel.ringing.empty() ? Actions{} : Actions{{K::cancel}};
    if (chosen_ == To::line && talking(voice, line_)) {
        // At once here; the server's word of the line's end comes after.
        open_ = false;
        return {{K::hang_up, line_}};
    }
    Actions out;
    for (const auto& n : voice.neighbours)
        if (n.call == sg::CallState::ringing && !n.incoming) out.push_back({K::cancel, n.station});
    if (!out.empty()) return out;
    for (const auto& n : voice.neighbours)
        if (n.call == sg::CallState::ringing) return {{K::decline, n.station}};
    if (voice.channel.incoming) return {{K::decline}};
    if (voice.channel.joined) return {{K::leave_channel}};
    for (const auto& n : voice.neighbours)
        if (n.call == sg::CallState::talking) return {{K::hang_up, n.station}};
    return {};
}

TalkKeys::Actions TalkKeys::step(const Now& now) {
    const auto* v = now.voice;
    if (!v) {
        // No selector: nothing of it is chosen, and what comes back is not raised by a key of here.
        choose(To::nowhere, sg::StationId::none, false);
        looked_ = joined_ = false;
        up_.clear();
    } else {
        std::vector<sg::StationId> up;
        for (const auto& n : v->neighbours)
            if (n.call == sg::CallState::talking) up.push_back(n.station);
        const bool joined = v->channel.joined;
        // A line has come up, by this person's call or answer: it is the chosen one. The channel entered, the same.
        if (looked_) {
            if (joined && !joined_) choose(To::channel, sg::StationId::none, false);
            for (const auto station : up)
                if (std::find(up_.begin(), up_.end(), station) == up_.end()) choose(To::line, station, true);
        }
        looked_ = true;
        joined_ = joined;
        up_ = std::move(up);
        // What was chosen is over: another that stands, shut.
        if (chosen_ == To::line ? !talking(*v, line_) : chosen_ == To::nowhere || !joined) {
            if (joined) choose(To::channel, sg::StationId::none, false);
            else if (!up_.empty()) choose(To::line, up_.front(), false);
            else choose(To::nowhere, sg::StationId::none, false);
        }
    }

    // The button that has the microphone: the first one held, till it is let go.
    const auto down = [&](const Held h) { return h == Held::blue ? now.blue : h == Held::train ? now.train_held : h == Held::station && now.station_held; };
    if (held_ == Held::none || !down(held_)) {
        held_ = Held::none;
        for (const auto h : {Held::blue, Held::train, Held::station})
            if (down(h)) {
                held_ = h;
                break;
            }
    }

    MicrophoneUse use;
    const bool open_line = v && now.selector && now.open_line && open_ && chosen_ == To::line;
    switch (held_) {
    case Held::train:
        if (now.train) use.to = To::train;
        break;
    case Held::station:
        if (now.station) use.to = To::station;
        break;
    case Held::blue:
        if (!v || !now.selector) break;
        if (chosen_ == To::channel || (open_line && v->channel.joined)) use.to = To::channel;
        else if (chosen_ == To::line) use = {To::line, line_, open_line};
        break;
    case Held::none:
        if (open_line) use = {To::line, line_, true};
        break;
    }

    // The server is told of the selector's buttons: the one before first.
    Actions out;
    const auto same = [](const MicrophoneUse& a, const MicrophoneUse& b) { return a.to == b.to && a.station == b.station; };
    if (!same(use, use_)) {
        const auto say = [&](const MicrophoneUse& u, const bool on) {
            if (u.to == To::channel || u.to == To::line) out.push_back({K::talk, u.station, on});
        };
        if (v) {
            say(use_, false);
            say(use, true);
        }
    }
    use_ = use;
    return out;
}

} // namespace openrts::dispatch
