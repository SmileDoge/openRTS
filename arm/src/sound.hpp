// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The АРМ's sound on the computer's devices (openrts_audio: miniaudio and
// Opus, no WebGPU).
//
// The bells: the synthesized sounds of dispatch/sounds.hpp. The approach
// bell is played once for each train that comes; a selector's call is
// looped from when it begins to ring until it ends. The user's own clip in
// place of one: a sound file named after it in the folder given (the user's
// arm/sounds: hump_back.wav, or .ogg, .mp3, .flac; dispatch::bell_file).
//
// The voice of the selector and of the radio, by the game's own voice path
// (audio/voice.hpp: the microphone, Opus at 48 kHz in 20 ms frames, a
// leveller at the listener, the radio's sound on the radio's talks): the
// microphone opens at the first talk; the others' talks play as streams of
// the same mixer. Under a talk button it is read while the button is held,
// and the others are not heard (the selector's loudspeaker is off under the
// pedal: no howl from one's own speakers). On an open line (talk.hpp) it is
// read till the line's end and the others are heard all the while, as by a
// telephone: for headphones, or the speakers come back into it. At the end
// of such a line not a frame more goes out and the device is closed, so that
// the system's own mark of a microphone in use goes out with ours.
//
// Without a device, or with --no-sound, nothing is opened and the console
// works silently; without a microphone it hears and cannot speak. With the
// variable OPENRTS_VOICE_TONE set a tone stands in for the microphone and no
// capture device is opened or looked for (a test run's).

#include <openrts/dispatch/sounds.hpp>

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace openrts::audio {
class AudioEngine;
struct AudioClip;
} // namespace openrts::audio

namespace openrts::arm {

class DeviceSound final : public dispatch::ConsoleSound {
public:
    // wanted: false with --no-sound.
    // device: false for a capture and a test: no device is opened (no microphone either), the mix goes nowhere (or to render()).
    // own: the folder of the user's own clips, empty: none.
    explicit DeviceSound(bool wanted, bool device = true, const std::filesystem::path& own = {});
    ~DeviceSound() override;
    void play(const dispatch::Bells& bells, const dispatch::SoundSettings& settings) override;
    [[nodiscard]] bool device() const override;
    [[nodiscard]] std::string note() const override;
    std::vector<dispatch::VoicePacket> voice(const dispatch::MicrophoneUse& use, const std::vector<dispatch::VoicePacket>& in, const dispatch::SoundSettings& settings,
                                             double now) override;
    [[nodiscard]] dispatch::VoiceSound voice_sound() const override;
    void find_microphones() override;
    void test_tone(bool on) override;

    // Without a device: the next `frames` stereo frames of the mix.
    void render(float* out, std::uint64_t frames);
    // A test's microphone: samples as if it had caught them (48 kHz, mono).
    void feed_microphone(const float* samples, std::size_t count);
    // The talks heard now (a frame of each in the last half a second).
    [[nodiscard]] std::size_t talks() const;
    // The microphone is taken: its device is open, or a test's would be.
    [[nodiscard]] bool microphone_taken() const;

private:
    struct Voice;
    void hear(const std::vector<dispatch::VoicePacket>& in, const dispatch::SoundSettings& settings, bool deaf);
    void take_microphone(const std::string& name);
    void free_microphone();
    bool wanted_ = true;
    bool real_ = true;
    std::unique_ptr<audio::AudioEngine> engine_;
    std::array<std::shared_ptr<const audio::AudioClip>, dispatch::bell_count> clips_;
    std::array<std::uint32_t, dispatch::bell_count> voices_{};
    std::unique_ptr<Voice> voice_;
};

} // namespace openrts::arm
