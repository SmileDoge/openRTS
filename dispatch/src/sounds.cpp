// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A console's bells: when they ring and what they sound like (sounds.hpp).

#include <openrts/dispatch/sounds.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <utility>

namespace openrts::dispatch {

namespace sg = signalling;

std::optional<ApproachBell> approach_bell(const sg::Infrastructure& in, const sg::State& st, const sg::StationId station) {
    if (station == sg::StationId::none) return std::nullopt;
    for (const auto id : in.at(station).signals) {
        const auto& g = in.at(id);
        if (g.kind != sg::SignalKind::entry) continue;
        for (const auto sec : g.approach)
            if (const auto* t = st.train_in(sec); t && t->dir == g.dir) return ApproachBell{id, t};
    }
    return std::nullopt;
}

ApproachWatch::Rings ApproachWatch::step(const sg::Infrastructure& in, const sg::State* st, const sg::StationId seat, const double now) {
    constexpr double forget_s = 5.0;
    if (seat != seat_) {
        seat_ = seat;
        coming_.clear();
        primed_ = false;
    }
    Rings rings;
    if (!st || seat == sg::StationId::none) return rings;
    for (const auto id : in.at(seat).signals) {
        const auto& g = in.at(id);
        if (g.kind != sg::SignalKind::entry) continue;
        for (const auto& t : st->trains) {
            if (t.dir != g.dir) continue;
            const bool on = std::any_of(t.sections.begin(), t.sections.end(),
                                        [&](const sg::SectionId sec) { return std::find(g.approach.begin(), g.approach.end(), sec) != g.approach.end(); });
            if (!on) continue;
            const bool home = std::find(t.sections.begin(), t.sections.end(), g.approach.front()) != t.sections.end();
            const auto known = std::find_if(coming_.begin(), coming_.end(), [&](const Coming& c) { return c.signal == id && c.train == t.id; });
            if (known != coming_.end()) {
                known->seen = now;
                if (home && !std::exchange(known->home, true)) rings.home = true;
            } else {
                coming_.push_back({id, t.id, now, home});
                if (primed_) (home ? rings.home : rings.approach) = true;
            }
        }
    }
    std::erase_if(coming_, [&](const Coming& c) { return now - c.seen > forget_s; });
    primed_ = true;
    return rings;
}

Bells calls_now(const sg::VoiceState& voice) {
    Bells b;
    b.dnc = voice.channel.incoming && !voice.channel.circular;
    b.circular = voice.channel.incoming && voice.channel.circular;
    for (const auto& n : voice.neighbours)
        if (n.incoming && n.call == sg::CallState::ringing) b.neighbour = true;
    return b;
}

HumpWatch::Rings HumpWatch::step(const sg::HumpView* const view) {
    Rings rings;
    if (!view) {
        primed_ = false;
        fast_.clear();
        back_.clear();
        return rings;
    }
    std::vector<sg::HumpView::Speed> fast;
    std::copy_if(view->speeds.begin(), view->speeds.end(), std::back_inserter(fast), [](const auto& s) { return s.fast; });
    const auto had = [](const auto& list, const auto& one) { return std::find(list.begin(), list.end(), one) != list.end(); };
    if (primed_) {
        rings.fast = std::any_of(fast.begin(), fast.end(), [&](const auto& s) { return !had(fast_, s); });
        rings.back = std::any_of(view->back.begin(), view->back.end(), [&](const auto t) { return !had(back_, t); });
    }
    fast_ = std::move(fast);
    back_ = view->back;
    primed_ = true;
    return rings;
}

const char* bell_file(const Bell bell) noexcept {
    switch (bell) {
    case Bell::approach: return "approach_bell";
    case Bell::home: return "approach_bell_home";
    case Bell::neighbour: return "neighbour_call";
    case Bell::dnc: return "dnc_call";
    case Bell::circular: return "circular";
    case Bell::radio: return "radio_call";
    case Bell::hump_fast: return "hump_fast";
    case Bell::hump_back: return "hump_back";
    }
    return "";
}

namespace {

constexpr double pi = 3.14159265358979323846;

// A struck gong: partials of a small steel bell, each dying at its own rate.
struct Partial {
    double ratio, level, decay; // of the fundamental; 0..1; 1/s
};
constexpr Partial gong[] = {{1.0, 1.0, 9.0}, {2.0, 0.55, 12.0}, {2.76, 0.42, 16.0}, {5.4, 0.22, 26.0}, {8.93, 0.10, 40.0}};

void strike(std::vector<float>& out, const std::uint32_t rate, const double at_s, const double hz, const double level) {
    const auto first = static_cast<std::size_t>(at_s * rate);
    const auto count = static_cast<std::size_t>(0.6 * rate);
    for (std::size_t i = 0; i < count && first + i < out.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        double v = 0.0;
        for (const auto& p : gong) v += p.level * std::exp(-p.decay * t) * std::sin(2.0 * pi * hz * p.ratio * t);
        // The hammer's knock: a few milliseconds of it.
        v += 0.5 * std::exp(-900.0 * t) * std::sin(2.0 * pi * 180.0 * t);
        out[first + i] += static_cast<float>(level * v);
    }
}

void tone(std::vector<float>& out, const std::uint32_t rate, const double at_s, const double length_s, const double hz, const double level) {
    const auto first = static_cast<std::size_t>(at_s * rate);
    const auto count = static_cast<std::size_t>(length_s * rate);
    const double edge = 0.012; // s: no click at its ends
    for (std::size_t i = 0; i < count && first + i < out.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        const double fade = std::min({1.0, t / edge, (length_s - t) / edge});
        out[first + i] += static_cast<float>(level * fade * (std::sin(2.0 * pi * hz * t) + 0.18 * std::sin(2.0 * pi * hz * 2.0 * t)));
    }
}

} // namespace

std::vector<float> bell_samples(const Bell bell, const std::uint32_t rate) {
    const double period = 4.0; // s: the ringing, then a pause
    std::vector<float> out(static_cast<std::size_t>(period * rate), 0.0f);
    switch (bell) {
    case Bell::approach:
        // An electric bell: its hammer beats one gong 14 times a second, for a second and a half. Played once for a train.
        for (int k = 0; k < 21; ++k) strike(out, rate, 0.02 + k / 14.0, 1180.0, 0.20);
        break;
    case Bell::home:
        // The same hammer on a larger, lower gong, in three short rings: the train is at the entry signal next.
        for (int ring = 0; ring < 3; ++ring)
            for (int k = 0; k < 5; ++k) strike(out, rate, 0.02 + ring * 0.6 + k / 14.0, 790.0, 0.22);
        break;
    case Bell::neighbour:
        // A telephone: the hammer swings between two gongs 25 times a second, a second of it.
        for (int k = 0; k < 25; ++k) strike(out, rate, 0.02 + k / 25.0, k % 2 == 0 ? 1480.0 : 1760.0, 0.16);
        break;
    case Bell::dnc:
        // The selector's tone call: two tones one after the other, twice.
        for (int k = 0; k < 2; ++k) {
            tone(out, rate, 0.05 + k * 0.9, 0.4, 428.0, 0.30);
            tone(out, rate, 0.05 + k * 0.9 + 0.42, 0.4, 632.0, 0.30);
        }
        break;
    case Bell::circular:
        // The circular: three tones going up, each longer than a call's, once.
        tone(out, rate, 0.05, 0.7, 428.0, 0.30);
        tone(out, rate, 0.80, 0.7, 532.0, 0.30);
        tone(out, rate, 1.55, 0.9, 632.0, 0.30);
        break;
    case Bell::radio:
        // The radio's call: the high tone, then the lower one.
        tone(out, rate, 0.05, 0.5, 1400.0, 0.28);
        tone(out, rate, 0.57, 0.4, 900.0, 0.28);
        break;
    case Bell::hump_fast:
        // Short: two quick high beeps.
        for (int k = 0; k < 2; ++k) tone(out, rate, 0.02 + k * 0.17, 0.11, 1180.0, 0.28);
        break;
    case Bell::hump_back:
        // Nothing else here sounds so: a tone that swings between two, six times.
        for (int k = 0; k < 6; ++k) {
            tone(out, rate, 0.02 + k * 0.42, 0.22, 920.0, 0.34);
            tone(out, rate, 0.02 + k * 0.42 + 0.21, 0.22, 640.0, 0.34);
        }
        break;
    }
    // The gongs die out before the period's end; what is left is taken to silence, and the peak kept under 1.
    const std::size_t tail = static_cast<std::size_t>(0.05 * rate);
    float peak = 0.0f;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (out.size() - i <= tail) out[i] *= static_cast<float>(out.size() - i - 1) / static_cast<float>(tail);
        peak = std::max(peak, std::abs(out[i]));
    }
    if (peak > 0.9f)
        for (auto& v : out) v *= 0.9f / peak;
    return out;
}

std::string sound_settings_text(const SoundSettings& s) {
    std::string text;
    const auto number = [&](const char* key, const int value) { text += std::string(key) + "=" + std::to_string(value) + "\n"; };
    const auto percent = [&](const char* key, const float value, const float most) {
        number(key, static_cast<int>(std::lround(std::clamp(value, 0.0f, most) * 100.0f)));
    };
    number("sound", s.on ? 1 : 0);
    percent("volume", s.volume, 1.0f);
    percent("voice_volume", s.voice_volume, 2.0f);
    percent("microphone_gain", s.microphone_gain, 3.0f);
    number("open_line", s.open_line ? 1 : 0);
    number("radio_train", s.radio_train ? 1 : 0);
    number("radio_station", s.radio_station ? 1 : 0);
    percent("radio_train_volume", s.radio_train_volume, 2.0f);
    percent("radio_station_volume", s.radio_station_volume, 2.0f);
    number("radio_dispatchers", s.radio_dispatchers ? 1 : 0);
    for (const auto& [key, value] : {std::pair{"key_selector", &s.key_selector}, std::pair{"key_train", &s.key_train}, std::pair{"key_station", &s.key_station}})
        text += std::string(key) + "=" + *value + "\n";
    // The microphone's name last: one line, as the system gives it.
    std::string name = s.microphone;
    std::replace(name.begin(), name.end(), '\n', ' ');
    std::replace(name.begin(), name.end(), '\r', ' ');
    return text + "microphone=" + name + "\n";
}

SoundSettings sound_settings_from(const std::string_view text) {
    SoundSettings s;
    std::size_t at = 0;
    while (at < text.size()) {
        const auto end = std::min(text.find('\n', at), text.size());
        auto line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto eq = line.find('=');
        if (eq == std::string_view::npos) continue;
        const auto key = line.substr(0, eq);
        const std::string word(line.substr(eq + 1));
        const int value = std::atoi(word.c_str());
        if (key == "sound") s.on = value != 0;
        else if (key == "volume") s.volume = static_cast<float>(std::clamp(value, 0, 100)) / 100.0f;
        else if (key == "voice_volume") s.voice_volume = static_cast<float>(std::clamp(value, 0, 200)) / 100.0f;
        else if (key == "microphone_gain") s.microphone_gain = static_cast<float>(std::clamp(value, 0, 300)) / 100.0f;
        else if (key == "microphone") s.microphone = word;
        else if (key == "open_line") s.open_line = value != 0;
        else if (key == "radio_train") s.radio_train = value != 0;
        else if (key == "radio_station") s.radio_station = value != 0;
        else if (key == "radio_train_volume") s.radio_train_volume = static_cast<float>(std::clamp(value, 0, 200)) / 100.0f;
        else if (key == "radio_station_volume") s.radio_station_volume = static_cast<float>(std::clamp(value, 0, 200)) / 100.0f;
        else if (key == "radio_dispatchers") s.radio_dispatchers = value != 0;
        else if (key == "key_selector") s.key_selector = word;
        else if (key == "key_train") s.key_train = word;
        else if (key == "key_station") s.key_station = word;
    }
    return s;
}

} // namespace openrts::dispatch
