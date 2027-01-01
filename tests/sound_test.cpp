// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Sound scripts: parsing (.sms, .ws), the script runner against a recording
// voice sink, and WAV decoding with loop regions.
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <numbers>
#include <optional>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <openrts/audio/announcer.hpp>
#include <openrts/audio/audio_engine.hpp>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <filesystem>
#include <span>
#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/audio/interior_acoustics.hpp>
#include <openrts/audio/sound_bank.hpp>
#include <openrts/audio/sound_instance.hpp>
#include <openrts/audio/voice.hpp>
#include <openrts/formats/cab_description.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/formats/sound.hpp>

#include "test_temp.hpp"

namespace {

using namespace openrts;
using formats::SoundVariable;

int failures = 0;

void check(const bool condition, const char* what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

bool near(const double a, const double b, const double tolerance = 1e-4) { return std::abs(a - b) < tolerance; }

// Records what the runner asks for.
class RecordingSink final : public audio::VoiceSink {
public:
    struct Voice {
        std::shared_ptr<const audio::AudioClip> clip;
        audio::VoicePlayback playback{};
        audio::VoiceSpace space = audio::VoiceSpace::flat;
        bool released = false;
        bool stopped = false;
        float volume{};
        float pitch{};
        audio::SoundCategory category = audio::SoundCategory::surroundings;
    };

    audio::VoiceId play(std::shared_ptr<const audio::AudioClip> clip, audio::VoicePlayback playback,
                        audio::VoiceSpace space) override {
        voices[next] = {std::move(clip), playback, space};
        return next++;
    }
    void release(audio::VoiceId voice) override { voices[voice].released = true; }
    void stop(audio::VoiceId voice) override { voices[voice].stopped = true; }
    void set_category(audio::VoiceId voice, audio::SoundCategory category) override { voices[voice].category = category; }
    void set(audio::VoiceId voice, float volume, float pitch, const glm::vec3&) override {
        voices[voice].volume = volume;
        voices[voice].pitch = pitch;
    }
    bool playing(audio::VoiceId voice) const override {
        const auto it = voices.find(voice);
        return it != voices.end() && !it->second.stopped && !finished.contains(voice);
    }
    void seek(audio::VoiceId voice, std::uint64_t frame) override { seeks[voice] = frame; }
    std::optional<std::uint64_t> cursor(audio::VoiceId voice) const override {
        const auto it = cursors.find(voice);
        return it != cursors.end() ? std::optional(it->second) : std::nullopt;
    }
    std::map<audio::VoiceId, std::uint64_t> seeks;
    std::map<audio::VoiceId, std::uint64_t> cursors; // set by a test: where a voice is

    // Time passes: the one-shots and released loops finish (the test clips
    // are a few milliseconds long); loops go on.
    void advance() {
        for (const auto& [id, voice] : voices)
            if (voice.playback == audio::VoicePlayback::once || voice.released) finished[id] = true;
    }

    [[nodiscard]] std::size_t live() const {
        std::size_t count = 0;
        for (const auto& [id, voice] : voices) count += playing(id) ? 1 : 0;
        return count;
    }

    std::map<audio::VoiceId, Voice> voices;
    std::map<audio::VoiceId, bool> finished;
    audio::VoiceId next = 1;
};

std::shared_ptr<const audio::AudioClip> test_clip(const std::uint32_t rate = 22050) {
    auto clip = std::make_shared<audio::AudioClip>();
    clip->channels = 1;
    clip->sample_rate = rate;
    clip->frames = 100;
    clip->samples.assign(100, 0.0f);
    return clip;
}

const char* const station_script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    Skip ( a station: loop while near )
    ScalabiltyGroup ( 3
        Activation ( ExternalCam ( ) Distance ( 550 ) )
        Deactivation ( CabCam ( ) Distance ( 550 ) )
        Volume ( 0.5 )
        Streams ( 1
            Stream (
                Priority ( 2 )
                Triggers ( 2
                    Variable_Trigger ( Distance_Dec_Past 500
                        StartLoop ( 1 File ( "loop.wav" -1 ) SelectionMethod ( RandomSelection ) Fade ( 1.0 ) ) )
                    Variable_Trigger ( Distance_Inc_Past 510 ReleaseLoopRelease ( Fade ( 1.0 ) ) )
                )
                VolumeCurve ( DistanceControlled CurvePoints ( 3 0 1.0 300 1.0 500 0.0 ) Granularity ( 0.01 ) )
                FrequencyCurve ( DistanceControlled CurvePoints ( 2 0 11025 1000 22050 ) Granularity ( 100 ) )
            )
        )
    )
    ScalabiltyGroup ( 7 Streams ( 0 ) )
)
)";

const char* const ambient_script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    ScalabiltyGroup( 3
        Activation ( ExternalCam() CabCam() PassengerCam() )
        Deactivation ( )
        DiscreteTriggerPairs ( Pair ( On ( 1 45 ) Off ( 1 46 ) ) )
        Streams ( 2
            Stream ( Triggers ( 4
                Skip( 01 ) Initial_Trigger ( DisableTrigger ( 1 ) )
                Skip( 02 ) Random_Trigger ( Delay_Min_Max ( 1 1 ) Volume_Min_Max ( 0.5 0.5 )
                    PlayOneShot ( 2 File ( "a.wav" -1 ) File ( "b.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Variable_Trigger ( Variable1_Inc_Past 10 EnableTrigger ( 1 ) )
                VARIABLE_TRIGGER ( Variable1_Dec_Past 5 TriggerActions ( 2 DisableTrigger ( 1 ) SetStreamVolume ( 0.25 ) ) )
            ) )
            Stream ( Triggers ( 2
                Discrete_Trigger ( 45 PlayOneShot ( 1 File ( "on.wav" -1 ) SelectionMethod ( RandomSelection ) ) )
                Discrete_Trigger ( 46 ReleaseLoopReleasep ( ) )
            ) )
        )
    )
)
)";

void test_parsing() {
    const auto script = formats::parse_sound_script(station_script);
    check(script.ok(), "station script parses");
    check(script.groups.size() == 2, "two groups");
    const auto* group = script.select_group(formats::SoundOwner::world);
    check(group && group->level == 3, "world sounds use the first group");
    const auto* player = script.select_group(formats::SoundOwner::player_train);
    check(player && player->level == 7, "the player's train prefers group 7");
    check(!script.select_group(formats::SoundOwner::train), "other trains need group 5 or 0");
    check(!script.select_group(formats::SoundOwner::car), "a car's own script needs group 0 (RTS kind 0)");
    const auto two = formats::parse_sound_script("Tr_SMS ( ScalabiltyGroup ( 5 ) ScalabiltyGroup ( 0 ) )");
    const auto* own = two.select_group(formats::SoundOwner::car);
    check(own && own->level == 0, "kind 0 skips group 5 for group 0");
    // Heard only from outside: plazkart.sms's groups (5 for the passenger
    // view, 3 and 0 outside).
    const auto plazkart = formats::parse_sound_script(
        "Tr_SMS ( ScalabiltyGroup ( 5 Activation ( PassengerCam ( ) ) ) ScalabiltyGroup ( 3 Activation ( ExternalCam ( ) ) ) "
        "ScalabiltyGroup ( 0 Activation ( ExternalCam ( ) CabCam ( ) PassengerCam ( ) ) ) )");
    const auto* inside = plazkart.select_group(formats::SoundOwner::train);
    const auto* outside = plazkart.select_group(formats::SoundOwner::train, true);
    check(inside && inside->level == 5 && outside && outside->level == 0, "another train's car: group 0, heard outside, for 5");
    const auto* driven = plazkart.select_group(formats::SoundOwner::player_train, true);
    check(driven && driven->level == 3, "kind 5 from outside: the first group heard there");
    const auto inside_only = formats::parse_sound_script("Tr_SMS ( ScalabiltyGroup ( 3 Activation ( PassengerCam ( ) ) ) )");
    const auto* kept = inside_only.select_group(formats::SoundOwner::player_train, true);
    check(kept && kept->level == 3, "none heard outside: the plain choice");
    if (!group) return;
    check(group->activation.external_camera && !group->activation.cab_camera, "activation cameras");
    check(group->activation.distance && near(*group->activation.distance, 550), "activation distance");
    check(near(group->volume, 0.5), "group volume");
    const auto& stream = group->streams.at(0);
    check(stream.triggers.size() == 2, "Skip blocks are not triggers");
    const auto& start = stream.triggers[0];
    check(start.kind == formats::SoundTriggerKind::variable && start.variable == SoundVariable::distance
              && !start.increase && near(start.threshold, 500),
          "Distance_Dec_Past 500");
    check(start.actions.size() == 1 && start.actions[0].kind == formats::SoundActionKind::start_loop
              && start.actions[0].files.at(0).name == "loop.wav" && near(start.actions[0].fade, 1.0),
          "StartLoop with file and fade");
    check(stream.volume_curve && stream.volume_curve->control == SoundVariable::distance
              && stream.volume_curve->points.size() == 3,
          "volume curve");

    const auto ambient = formats::parse_sound_script(ambient_script);
    const auto& streams = ambient.groups.at(0).streams;
    check(ambient.groups.at(0).trigger_pairs.size() == 1 && ambient.groups.at(0).trigger_pairs[0].on.at(0) == 45,
          "trigger pairs");
    check(streams.at(0).triggers.at(3).actions.size() == 2, "TriggerActions holds two actions");
    check(streams.at(0).triggers.at(1).actions.at(0).selection == formats::SoundSelection::sequential,
          "sequential selection");
    check(streams.at(1).triggers.at(1).actions.size() == 1
              && streams.at(1).triggers.at(1).actions[0].kind == formats::SoundActionKind::none,
          "misspelt ReleaseLoopReleasep is no action (rts1.exe needs '(' right after the keyword)");
    check(std::find(ambient.unknown.begin(), ambient.unknown.end(), "action:releaseloopreleasep") != ambient.unknown.end(),
          "misspelt keyword is reported");

    // Counts limit the lists; an unknown trigger keeps its slot; fields are
    // found anywhere in the group's text (the stream's Volume here).
    const auto quirks = formats::parse_sound_script(R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS ( ScalabiltyGroup ( 0
    Streams ( 1
        Stream ( Volume ( 0.3 ) Triggers ( 3
            Dist_Travelled_Trigger ( Dist_Min_Max ( 1 2 ) PlayOneShot ( 1 File ( "a.wav" -1 ) ) )
            Initial_Trigger ( EnableTrigger ( 3 ) )
            Discrete_Trigger ( 5 PlayOneShot ( 2 File ( "a.wav" -1 ) File ( "b.wav" -1 ) File ( "c.wav" -1 ) ) )
            Discrete_Trigger ( 6 PlayOneShot ( 1 File ( "d.wav" -1 ) ) )
        ) )
        Stream ( Triggers ( 0 ) )
    ) ) )
)");
    const auto& quirk_group = quirks.groups.at(0);
    check(quirk_group.streams.size() == 1, "Streams ( 1 ) reads one stream");
    const auto& quirk_triggers = quirk_group.streams.at(0).triggers;
    check(quirk_triggers.size() == 3, "Triggers ( 3 ) reads three of four");
    check(quirk_triggers.at(0).kind == formats::SoundTriggerKind::unknown && quirk_triggers.at(2).code == 5,
          "Dist_Travelled_Trigger (unknown to RTS) keeps index 1");
    check(quirk_triggers.at(2).actions.at(0).files.size() == 2, "PlayOneShot ( 2 ...) reads two files");
    check(quirk_triggers.at(2).actions.at(0).selection == formats::SoundSelection::sequential,
          "no SelectionMethod: sequential");
    check(near(quirk_group.volume, 0.3), "group Volume is the first Volume in the group's text");
    check(formats::parse_sound_script("SIMISA@@@@@@@@@@JINX0x1t______\nTr_SMS ( )").ok(), "empty script is silent");
    // A player inside the player, as MaDaDev writes the 2ЭС4К's typhon: its
    // file plays.
    const auto nested = formats::parse_sound_script(R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS ( ScalabiltyGroup ( 0
    Streams ( 1
        Stream ( Triggers ( 2
            Discrete_Trigger ( 8
                TriggerActions ( 2
                    HaltPlayback (  )
                    StartLoopRelease ( 1 StartLoopRelease ( 1 File ( "tifon.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                )
            )
            Discrete_Trigger ( 9 ReleaseLoopReleaseWithJump () )
        ) )
    ) ) )
)");
    const auto& nested_actions = nested.groups.at(0).streams.at(0).triggers.at(0).actions;
    check(nested_actions.size() == 2 && nested_actions.at(1).kind == formats::SoundActionKind::start_loop_release &&
              nested_actions.at(1).files.size() == 1 && nested_actions.at(1).files.at(0).name == "tifon.wav",
          "a StartLoopRelease inside a StartLoopRelease plays the inner one's file");

    // EnableTrigger / DisableTrigger count the stream's triggers from 0
    // (RTS 0x4A8C00): DisableTrigger ( 0 ) is the first (the ЧС4т's radio),
    // ( 5 ) of six the sixth (the VL10's radio, its Random_Trigger), ( 2 ) of
    // two none (kept as 3: past the last, it does nothing).
    const auto counted = formats::parse_sound_script(R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS ( ScalabiltyGroup ( 0
    Streams ( 3
        Stream ( Triggers ( 3
            Random_Trigger ( Delay_Min_Max ( 75 275 ) PlayOneShot ( 1 File ( "r.wav" -1 ) ) )
            Initial_Trigger ( DisableTrigger ( 0 ) )
            Discrete_Trigger ( 136 EnableTrigger ( 0 ) )
        ) )
        Stream ( Triggers ( 6
            Initial_Trigger ( DisableTrigger ( 5 ) )
            Discrete_Trigger ( 261 EnableTrigger ( 5 ) )
            Discrete_Trigger ( 261 SetStreamVolume ( 1.0 ) )
            Discrete_Trigger ( 262 DisableTrigger ( 5 ) )
            Discrete_Trigger ( 262 SetStreamVolume ( 0.0 ) )
            Random_Trigger ( Delay_Min_Max ( 30 90 ) PlayOneShot ( 1 File ( "r.wav" -1 ) ) )
        ) )
        Stream ( Triggers ( 2
            Random_Trigger ( Delay_Min_Max ( 1 2 ) PlayOneShot ( 1 File ( "r.wav" -1 ) ) )
            Initial_Trigger ( DisableTrigger ( 2 ) )
        ) )
    ) ) )
)");
    const auto& first = counted.groups.at(0).streams.at(0).triggers;
    const auto& radio = counted.groups.at(0).streams.at(1).triggers;
    const auto& past = counted.groups.at(0).streams.at(2).triggers;
    check(first.at(1).actions.at(0).index == 1 && first.at(2).actions.at(0).index == 1,
          "DisableTrigger ( 0 ) / EnableTrigger ( 0 ): the stream's first trigger");
    check(radio.at(0).actions.at(0).index == 6 && radio.at(1).actions.at(0).index == 6 && radio.at(3).actions.at(0).index == 6,
          "DisableTrigger ( 5 ) of six: the sixth, the Random_Trigger (the VL10's radio)");
    check(past.at(1).actions.at(0).index == 3, "DisableTrigger ( 2 ) of two: past the last");

    const auto world = formats::parse_world_sounds(
        "SIMISA@@@@@@@@@@JINX0W0t______\nTr_Worldsoundfile ( Soundsource ( Position ( 1199.5 1 485.5 ) "
        "FileName ( sta.sms ) UiD ( 100000 ) ) )",
        "w-004733+015131.ws");
    check(world.ok() && world.tile_x == -4733 && world.tile_z == 15131, "world sound tile");
    check(world.sources.size() == 1 && world.sources[0].file == "sta.sms" && near(world.sources[0].position.x, 1199.5)
              && world.sources[0].uid == 100000,
          "world sound source");
}

void test_station_runner() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(station_script));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, *script->select_group(formats::SoundOwner::world), formats::SoundOwner::world,
                               [&](const std::string&) { return clip; }, 1);
    RecordingSink sink;
    audio::SoundInputs inputs;
    const auto at = [&](const float distance) {
        inputs[SoundVariable::distance] = distance;
        sound.update(0.1f, inputs, sink);
    };

    at(800);
    check(!sound.active() && sink.voices.empty(), "inactive beyond the activation distance");
    at(540);
    check(sound.active() && sink.voices.empty(), "active inside 550, loop waits for 500");
    at(400);
    check(sink.voices.size() == 1 && sink.voices[1].playback == audio::VoicePlayback::loop, "loop starts below 500");
    // Volume: 0.5 group x curve(400) = 0.5 x 0.5, faded in for 0.1 of 1 s.
    check(near(sink.voices[1].volume, 0.5 * 0.5 * 0.1, 1e-3), "group volume, distance curve and fade-in");
    check(near(sink.voices[1].pitch, (11025.0 + 11025.0 * 0.4) / 22050.0, 1e-3), "frequency curve gives the pitch");
    for (int i = 0; i < 20; ++i) at(200);
    check(near(sink.voices[1].volume, 0.5, 1e-3), "full volume after the fade-in, curve 1 at 200 m");
    at(520);
    check(!sink.voices[1].released && !sink.voices[1].stopped, "release with fade keeps the voice meanwhile");
    for (int i = 0; i < 11; ++i) at(520);
    check(sink.voices[1].stopped, "faded-out voice is stopped");
    at(600);
    check(!sound.active(), "deactivates beyond 550");

    // Spawning inside the loop range starts the loop at once.
    audio::SoundInstance near_sound(script, *script->select_group(formats::SoundOwner::world),
                                    formats::SoundOwner::world, [&](const std::string&) { return clip; }, 2);
    RecordingSink near_sink;
    inputs[SoundVariable::distance] = 100;
    near_sound.update(0.1f, inputs, near_sink);
    check(near_sink.voices.size() == 1, "first update evaluates thresholds as crossed");
    inputs.camera = audio::SoundCamera::cab;
    near_sound.update(0.1f, inputs, near_sink);
    check(!near_sound.active() && near_sink.voices[1].stopped, "cab camera deactivates and stops");
}

// rts1.exe defaults: activation within 500 m, deactivation beyond 550 m when
// the script gives no distances.
void test_default_distances() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 5 Activation ( ExternalCam ( ) ) Streams ( 1 Stream ( Triggers ( 1
    Initial_Trigger ( StartLoop ( 1 File ( "a.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::world,
                               [&](const std::string&) { return clip; }, 4);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs[SoundVariable::distance] = 520;
    sound.update(0.1f, inputs, sink);
    check(!sound.active(), "not active beyond the default 500 m");
    inputs[SoundVariable::distance] = 490;
    sound.update(0.1f, inputs, sink);
    check(sound.active() && sink.voices.size() == 1, "active within 500 m");
    inputs[SoundVariable::distance] = 540;
    sound.update(0.1f, inputs, sink);
    check(sound.active(), "still active up to 550 m");
    inputs[SoundVariable::distance] = 560;
    sound.update(0.1f, inputs, sink);
    check(!sound.active(), "deactivates beyond 550 m");
}

// A deactivation distance below the activation distance (mdd_ed4m-engMotor:
// Activation 1000 m, Deactivation 300 m): between the two the group must
// not start and stop on alternate updates; deactivation wins.
void test_crossed_distances() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 5 Activation ( ExternalCam ( ) Distance ( 1000 ) ) Deactivation ( Distance ( 300 ) )
    Streams ( 1 Stream ( Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "a.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::train, [&](const std::string&) { return clip; }, 4);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 500;
    for (int i = 0; i < 10; ++i) sound.update(0.1f, inputs, sink);
    check(!sound.active() && sink.voices.empty(), "between 300 and 1000 m: silent, no restarts");
    inputs[SoundVariable::distance] = 250;
    for (int i = 0; i < 10; ++i) sound.update(0.1f, inputs, sink);
    check(sound.active() && sink.voices.size() == 1, "within 300 m: one loop, started once");
    inputs[SoundVariable::distance] = 350;
    sound.update(0.1f, inputs, sink);
    check(!sound.active(), "beyond 300 m it stops");
}

// Random loop phase: whole-clip loops start at a random frame, other voices
// at 0; preload fetches every clip before anything plays.
void test_loop_phase() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) Distance ( 500 ) ) Streams ( 3
    Stream ( Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "a.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Initial_Trigger ( StartLoopRelease ( 1 File ( "b.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Discrete_Trigger ( 5 PlayOneShot ( 1 File ( "c.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    std::vector<std::string> looked_up;
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) {
                                   looked_up.push_back(name);
                                   return clip;
                               }, 9);
    sound.preload();
    check(looked_up.size() == 3, "preload fetches all three clips");
    sound.set_random_loop_phase(true);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 10;
    sound.update(0.1f, inputs, sink);
    check(sink.voices.size() == 2, "two loops started");
    check(sink.seeks.size() == 1 && sink.seeks.begin()->second < clip->frames, "only the StartLoop voice is moved, inside the clip");
    const std::uint32_t five = 5;
    inputs.discrete = std::span(&five, 1);
    sound.update(0.1f, inputs, sink);
    check(sink.voices.size() == 3 && sink.seeks.size() == 1, "one-shots start at 0");
}

// A StartLoopRelease attack (2026-11-30): from its start when alone (a
// horn: the ЭД4М's outside x_horn.wav, heard in the cab with the cab's
// horn.wav, began up to a quarter of a second in: twice, and late); up to
// a quarter of a second in only when another car started the same clip in
// the same tenth of a second (two sections' engines: not in step).
void test_attack_offsets() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) CabCam ( ) Distance ( 500 ) ) Streams ( 1
    Stream ( Triggers ( 1 Discrete_Trigger ( 8 StartLoopRelease ( 1 File ( "x_horn.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto clip_with_region = [] {
        auto clip = std::make_shared<audio::AudioClip>();
        clip->channels = 1;
        clip->sample_rate = 22050;
        clip->frames = 20000;
        clip->samples.assign(20000, 0.0f);
        clip->loop_start = 8000;
        clip->loop_end = 16000;
        return std::shared_ptr<const audio::AudioClip>(clip);
    };
    // Each case its own clip (the starts are noted by clip).
    const auto run = [&](const std::shared_ptr<const audio::AudioClip>& clip, const std::uint64_t first, const std::uint64_t second) {
        std::size_t moved = 0;
        RecordingSink sink;
        std::vector<std::unique_ptr<audio::SoundInstance>> sounds;
        for (const auto car : {first, second}) {
            if (car == 0) continue;
            sounds.push_back(std::make_unique<audio::SoundInstance>(script, script->groups.at(0), formats::SoundOwner::player_train,
                                                                    [&](const std::string&) { return clip; }, 11));
            sounds.back()->set_random_loop_phase(true, car);
        }
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::cab;
        inputs[SoundVariable::distance] = 5;
        for (auto& sound : sounds) {
            // On, then past its first second (a loop found going on then
            // starts anywhere in its region).
            for (int k = 0; k < 4; ++k) sound->update(0.5f, inputs, sink);
        }
        const std::uint32_t horn = 8;
        inputs.discrete = std::span(&horn, 1);
        for (auto& sound : sounds) sound->update(0.02f, inputs, sink);
        for (const auto& [id, frame] : sink.seeks) moved += frame > 0 ? 1 : 0;
        return moved;
    };
    check(run(clip_with_region(), 1, 0) == 0, "a horn alone starts from its start");
    check(run(clip_with_region(), 1, 1) == 0, "two of one car's sounds in step");
    check(run(clip_with_region(), 1, 2) == 1, "the same clip started by another car in that instant: from a point in its attack");
}

// Another client's state set right (openrts_car_view, 2026-11-29): a horn
// whose release was missed stops when the owner's stream is silent; a
// stream left as it is stays; a silent one starts on the owner's trigger.
void test_sync() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) Distance ( 500 ) ) Streams ( 2
    Stream ( Triggers ( 2 Discrete_Trigger ( 8 StartLoopRelease ( 1 File ( "horn.wav" -1 ) ) )
                          Discrete_Trigger ( 9 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "idle.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train, [&](const std::string&) { return clip; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 10;
    sound.update(0.1f, inputs, sink);
    const std::uint32_t horn = 8;
    inputs.discrete = std::span(&horn, 1);
    sound.update(0.1f, inputs, sink);
    inputs.discrete = {};
    check(sound.stream_states().at(0).current == 1 && sound.stream_states().at(1).current == 1, "the horn and the idle loop play");
    const auto voices = sink.voices.size();
    // The owner's horn released long ago, its idle as here: the horn stops,
    // the idle is not touched.
    sound.sync({0, audio::SoundInstance::leave});
    sound.update(0.1f, inputs, sink);
    check(sound.stream_states().at(0).current == 0, "sync stops a horn the owner has silent");
    check(sound.stream_states().at(1).current == 1 && sink.voices.size() == voices, "a stream left as it is keeps its loop, nothing new");
    // In sync already: nothing restarts.
    sound.sync({0, 1});
    sound.update(0.1f, inputs, sink);
    check(sink.voices.size() == voices, "a stream already as the owner's is not restarted");
    // The owner blows the horn and the trigger was missed here.
    sound.sync({1, audio::SoundInstance::leave});
    sound.update(0.1f, inputs, sink);
    check(sound.stream_states().at(0).current == 1 && sink.voices.size() == voices + 1, "sync starts the owner's horn");
}

// Fade on a start: a loop comes in over it, a one-shot starts at its
// volume (rts1.exe 0x4A8C00 sets the fade timer for StartLoop and
// StartLoopRelease only). The ЭД9М's doors (PlayOneShot ... Fade ( 2.0 ))
// swelled for two seconds (testers 2026-11-18).
void test_one_shot_fade() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) Distance ( 500 ) ) Streams ( 2
    Stream ( Triggers ( 1 Discrete_Trigger ( 105 PlayOneShot ( 1 File ( "door.wav" -1 ) SelectionMethod ( SequentialSelection ) Fade ( 2.0 ) ) ) ) )
    Stream ( Triggers ( 1 Discrete_Trigger ( 7 StartLoop ( 1 File ( "loop.wav" -1 ) Fade ( 2.0 ) ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string&) { return clip; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 10;
    sound.update(0.1f, inputs, sink);
    const std::uint32_t codes[] = {105, 7};
    inputs.discrete = std::span(codes, 2);
    sound.update(0.1f, inputs, sink);
    inputs.discrete = {};
    check(sink.voices.size() == 2, "the door and the loop started");
    const auto* door = sink.voices.count(1) ? &sink.voices.at(1) : nullptr;
    const auto* loop = sink.voices.count(2) ? &sink.voices.at(2) : nullptr;
    if (door && door->playback != audio::VoicePlayback::once) std::swap(door, loop);
    check(door && door->playback == audio::VoicePlayback::once && door->volume > 0.9f,
          ("a one-shot with Fade starts at its volume (" + std::to_string(door ? door->volume : -1.0f) + ")").c_str());
    check(loop && loop->volume < 0.2f, ("a loop with Fade comes in over it (" + std::to_string(loop ? loop->volume : -1.0f) + ")").c_str());
}

// ORTSDay_Trigger / ORTSNight_Trigger (openRTS): the one of the time fires
// as the sound comes on, the other when the time changes; nothing without
// the time told; a change while the sound is off waits for it to come back.
void test_day_night() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS ( ScalabiltyGroup ( 0 Activation ( ExternalCam ( ) Distance ( 300 ) ) Deactivation ( ExternalCam ( ) Distance ( 350 ) ) Streams ( 2
    Stream ( Triggers ( 2
        ORTSDay_Trigger ( StartLoop ( 1 File ( "birds.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
        ORTSNight_Trigger ( ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 2
        ORTSNight_Trigger ( StartLoop ( 1 File ( "crickets.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
        ORTSDay_Trigger ( ReleaseLoopRelease ( ) ) ) ) ) ) ))"));
    check(script->ok() && script->unknown.empty(), "day and night triggers parse");
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{{"birds.wav", test_clip()}, {"crickets.wav", test_clip()}};
    const auto playing = [&](RecordingSink& sink, const std::string& name) {
        for (const auto& [id, voice] : sink.voices)
            if (voice.clip == clips.at(name) && sink.playing(id) && !voice.released) return true;
        return false;
    };
    {
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::world,
                                   [&](const std::string& name) { return clips.at(name); }, 3);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::external;
        inputs[SoundVariable::distance] = 10;
        sound.update(0.1f, inputs, sink);
        check(sink.voices.empty(), "day and night: nothing while the time is not told");
        inputs.night = false;
        sound.update(0.1f, inputs, sink);
        check(playing(sink, "birds.wav") && !playing(sink, "crickets.wav"), "by day: the birds");
        inputs.night = true;
        sound.update(0.1f, inputs, sink);
        sink.advance();
        sound.update(0.1f, inputs, sink);
        check(!playing(sink, "birds.wav") && playing(sink, "crickets.wav"), "night comes: the crickets, the birds let go");
        // Walked away (off), day came, back: the birds, not the crickets.
        inputs[SoundVariable::distance] = 1000;
        sound.update(0.1f, inputs, sink);
        inputs.night = false;
        sound.update(0.1f, inputs, sink);
        inputs[SoundVariable::distance] = 10;
        sound.update(0.1f, inputs, sink);
        sink.advance();
        sound.update(0.1f, inputs, sink);
        check(playing(sink, "birds.wav") && !playing(sink, "crickets.wav"), "back by day after night: the birds again");
    }
    {
        // Coming on at night: the crickets at once.
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::world,
                                   [&](const std::string& name) { return clips.at(name); }, 3);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::external;
        inputs[SoundVariable::distance] = 10;
        inputs.night = true;
        sound.update(0.1f, inputs, sink);
        check(playing(sink, "crickets.wav") && !playing(sink, "birds.wav"), "on at night: the crickets");
    }
}

// Going into the cab and out again (RTS 0x4A9CF4 / 0x4A9BA8): the loop a
// discrete trigger started outside comes back where it was, the initial
// trigger does not fire again, and a code that came while in the cab runs
// when the group is back.
void test_cab_round_trip() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( CabCam ( ) ) Streams ( 2
    Stream ( Triggers ( 3
        Initial_Trigger ( StartLoop ( 1 File ( "idle.wav" -1 ) ) )
        Discrete_Trigger ( 4 ReleaseLoopRelease ( ) )
        Discrete_Trigger ( 5 StartLoop ( 1 File ( "hum.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Discrete_Trigger ( 7 StartLoop ( 1 File ( "fan.wav" -1 ) ) ) ) ) ) ) ))"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"idle.wav", "hum.wav", "fan.wav"}) clips[name] = test_clip(1000);
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 0;
    sound.update(0.01f, inputs, sink);
    check(sink.voices.size() == 1 && sink.voices.begin()->second.clip == clips["idle.wav"], "outside: the initial loop");
    const std::uint32_t four = 4, five = 5, seven = 7;
    // RTS 0x4A8C00: a StartLoop is ignored while the stream's loop loops.
    inputs.discrete = std::span(&five, 1);
    sound.update(0.01f, inputs, sink);
    check(sink.voices.size() == 1, "the hum waits: the idle loop still loops");
    inputs.discrete = std::span(&four, 1);
    sound.update(0.01f, inputs, sink);
    sink.advance(); // the released idle pass ends
    inputs.discrete = std::span(&five, 1);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    sound.update(0.03f, inputs, sink); // the hum has played 0.04 s = 40 frames
    inputs.camera = audio::SoundCamera::cab;
    sound.update(0.01f, inputs, sink);
    check(!sound.active() && sink.live() == 0, "in the cab: the exterior group is off");
    inputs.discrete = std::span(&seven, 1);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    const auto before = sink.voices.size();
    inputs.camera = audio::SoundCamera::external;
    sound.update(0.01f, inputs, sink);
    std::vector<std::shared_ptr<const audio::AudioClip>> started;
    for (auto it = sink.voices.begin(); it != sink.voices.end(); ++it) {
        if (it->first > before) started.push_back(it->second.clip);
    }
    check(started.size() == 2 && started[0] == clips["hum.wav"] && started[1] == clips["fan.wav"],
          "outside again: the hum goes on, the fan the code in the cab asked for starts, no initial loop");
    const auto hum = static_cast<audio::VoiceId>(before + 1);
    check(sink.seeks.contains(hum) && sink.seeks[hum] >= 30 && sink.seeks[hum] <= 50, "the hum resumes where it was");
}

// The variables while the exterior group is off (RTS 0x4A8284 / 0x4A8C00:
// their triggers' states, after the codes): the ЧМЭ2 started from the cab,
// its start loop let go and its idle loop started at Variable4 past 190
// while there, idles outside, its start sound not on for ever (testers
// 2026-12-07); the same with the diesel stopped and started again in the
// cab (the order of codes and crossings).
void test_variables_followed_in_cab() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( CabCam ( ) ) Streams ( 2
    Stream ( Triggers ( 3
        Variable_Trigger ( Variable4_Inc_Past 190 StartLoop ( 1 File ( "idle.wav" -1 ) ) )
        Variable_Trigger ( Variable4_Dec_Past 150 ReleaseLoopRelease ( ) )
        Discrete_Trigger ( 104 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 3
        Discrete_Trigger ( 193 StartLoopRelease ( 1 File ( "start.wav" -1 ) ) )
        Variable_Trigger ( Variable4_Inc_Past 190 ReleaseLoopReleaseWithJump ( ) )
        Discrete_Trigger ( 104 ReleaseLoopReleaseWithJump ( ) ) ) ) ) ) ))"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"idle.wav", "start.wav"}) clips[name] = test_clip(1000);
    // 0: in the cab from the start; 1: outside first, the diesel cold; 2:
    // outside with the diesel running, stopped and started in the cab.
    for (const int mode : {0, 1, 2}) {
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                                   [&](const std::string& name) { return clips.at(name); }, 3);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs[SoundVariable::distance] = 0;
        inputs[SoundVariable::variable4] = 0;
        const std::uint32_t start = 193, stop = 104;
        const auto step = [&](const float variable4, const std::uint32_t* code) {
            inputs[SoundVariable::variable4] = variable4;
            inputs.discrete = code ? std::span(code, 1) : std::span<const std::uint32_t>{};
            sound.update(0.01f, inputs, sink);
            inputs.discrete = {};
        };
        inputs.camera = mode == 0 ? audio::SoundCamera::cab : audio::SoundCamera::external;
        step(0, nullptr);
        if (mode == 2) {
            step(350, nullptr);
            check(sink.live() == 1 && sink.voices.rbegin()->second.clip == clips["idle.wav"], "outside: the diesel idles");
        }
        inputs.camera = audio::SoundCamera::cab;
        step(mode == 2 ? 350.0f : 0.0f, nullptr);
        check(!sound.active(), "in the cab: the exterior group is off");
        if (mode == 2) step(0, &stop);
        step(38, &start);
        check(sound.passed().size() == 1 && sound.passed()[0] == start, "the group off: its code passed on as it comes (the network)");
        step(180, nullptr);
        step(350, nullptr);
        const auto before = sink.next;
        inputs.camera = audio::SoundCamera::external;
        step(350, nullptr);
        std::vector<std::shared_ptr<const audio::AudioClip>> playing;
        for (const auto& [id, voice] : sink.voices)
            if (id >= before && sink.playing(id)) playing.push_back(voice.clip);
        check(std::find(sound.passed().begin(), sound.passed().end(), start) == sound.passed().end(), "not passed again at the activation");
        check(playing.size() == 1 && playing[0] == clips["idle.wav"],
              mode == 0   ? "started from the cab: outside it idles, no start loop"
              : mode == 1 ? "started from the cab after a look outside: it idles, no start loop"
                          : "stopped and started again in the cab: it idles, no start loop");
    }
}

// A DLL posting its pairs' codes every step while the exterior group is
// off (the engineer in the cab): the fan turned off and on there sounds
// outside when he steps out (testers 2026-11-25, the ВЛ60ПК: the repeats
// filled the 96-code queue and pushed the fan's On out of it).
void test_pairs_queued_in_cab() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( CabCam ( ) )
    DiscreteTriggerPairs ( 2 Pair ( On ( 1 200 ) Off ( 1 201 ) ) Pair ( On ( 1 214 ) Off ( 1 215 ) ) )
    Streams ( 2
    Stream ( Triggers ( 2 Discrete_Trigger ( 200 StartLoop ( 1 File ( "fan.wav" -1 ) ) ) Discrete_Trigger ( 201 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 2 Discrete_Trigger ( 214 StartLoop ( 1 File ( "phase.wav" -1 ) ) ) Discrete_Trigger ( 215 ReleaseLoopRelease ( ) ) ) ) ) ) )"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"fan.wav", "phase.wav"}) clips[name] = test_clip(1000);
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 0;
    std::vector<std::uint32_t> step{200, 214};
    inputs.discrete = std::span(step);
    sound.update(0.01f, inputs, sink);
    inputs.camera = audio::SoundCamera::cab;
    sound.update(0.01f, inputs, sink);
    check(!sound.active(), "in the cab: the exterior group is off");
    // The fan off for a while, then on; the phase splitter's On every step.
    step = {201, 214};
    inputs.discrete = std::span(step);
    for (int i = 0; i < 100; ++i) sound.update(0.01f, inputs, sink);
    step = {200, 214};
    inputs.discrete = std::span(step);
    for (int i = 0; i < 100; ++i) sound.update(0.01f, inputs, sink);
    inputs.camera = audio::SoundCamera::external;
    step = {};
    inputs.discrete = {};
    sound.update(0.01f, inputs, sink);
    bool fan = false;
    for (const auto& [id, voice] : sink.voices)
        if (voice.clip == clips["fan.wav"] && sink.playing(id)) fan = true;
    check(fan, "outside again: the fan turned on in the cab sounds");
}

// A SingleWagon library's sound held by the viewer (SoundInstance::hold:
// the camera out of the car, or the F3 view's copy back in the cab): the
// ЭПК whistle released meanwhile is silent when it comes on again, one
// started meanwhile sounds (testers 2026-12-05, the ЭП20's БЛОК whistled
// outside for ever: the codes were dropped while it was off, and its loop
// came back with it).
void test_held_whistle() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( CabCam ( ) Distance ( 100 ) ) Deactivation ( ExternalCam ( ) PassengerCam ( ) Distance ( 100 ) )
    Streams ( 1
    Stream ( Triggers ( 2
        Discrete_Trigger ( 3956 StartLoopRelease ( 1 File ( "block_epk.wav" -1 ) ) )
        Discrete_Trigger ( 3957 ReleaseLoopReleaseWithJump ( ) ) ) ) ) ) )"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    clips["block_epk.wav"] = test_clip(1000);
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs[SoundVariable::distance] = 0;
    const std::uint32_t on = 3956, off = 3957;
    const auto whistling = [&] {
        for (const auto& [id, voice] : sink.voices)
            if (sink.playing(id) && !voice.released) return true;
        return false;
    };
    inputs.discrete = std::span(&on, 1);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    sound.update(0.01f, inputs, sink);
    check(whistling(), "held whistle: it whistles in the cab");
    sound.hold({}, sink);
    check(!sound.active() && !whistling(), "held whistle: silent while held");
    sound.hold(std::span(&off, 1), sink);
    sound.update(0.01f, inputs, sink);
    sink.advance();
    check(sound.active() && !whistling(), "held whistle: released while held, silent when back");
    sound.hold(std::span(&on, 1), sink);
    sound.update(0.01f, inputs, sink);
    check(whistling(), "held whistle: started while held, it whistles when back");
    // The library's other codes every step while held (Brakes.dll's): the
    // Off before them is not pushed out of the 96 places.
    sound.hold(std::span(&off, 1), sink);
    const std::vector<std::uint32_t> others{120, 121, 3700};
    for (int i = 0; i < 200; ++i) sound.hold(others, sink);
    sound.update(0.01f, inputs, sink);
    sink.advance();
    check(sound.active() && !whistling(), "held whistle: its Off kept under the library's other codes");
}

// A StartLoopRelease's loop (its file's start, then its loop region round
// and round) taken off with the group and back: it goes on inside its
// region, the start not played again (testers 2026-11-23: the ChS7's fans
// started anew on coming back into the cab from the outside view, when they
// had played past the file's length).
void test_region_round_trip() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( CabCam ( ) ) Deactivation ( ExternalCam ( ) ) Streams ( 1
    Stream ( Triggers ( 1 Discrete_Trigger ( 100 StartLoopRelease ( 1 File ( "vent.wav" -1 ) ) ) ) ) ) ) ))"));
    auto vent = std::make_shared<audio::AudioClip>();
    vent->channels = 1;
    vent->sample_rate = 1000;
    vent->frames = 100;
    vent->samples.assign(100, 0.0f);
    vent->loop_start = 40; // 0 .. 40 its start (the fans spinning up)
    vent->loop_end = 80;
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string&) { return std::shared_ptr<const audio::AudioClip>(vent); }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs[SoundVariable::distance] = 0;
    const std::uint32_t start = 100;
    inputs.discrete = std::span(&start, 1);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    sound.update(0.11f, inputs, sink); // 0.12 s: 120 frames, past the file's 100
    inputs.camera = audio::SoundCamera::external;
    sound.update(0.01f, inputs, sink);
    check(!sound.active(), "outside: the cab group is off");
    const auto before = sink.voices.size();
    inputs.camera = audio::SoundCamera::cab;
    sound.update(0.01f, inputs, sink);
    const auto again = static_cast<audio::VoiceId>(before + 1);
    check(sink.voices.size() == before + 1 && sink.seeks.contains(again), "back in the cab: the fans' loop goes on");
    check(sink.seeks.contains(again) && sink.seeks[again] >= 40 && sink.seeks[again] < 80,
          "inside its loop region, its start not again");
}

// A group coming on with the train already running (the engineer into the
// cab on the move): its Speed_Inc_Past loops start as if the speed had risen
// from standing, its one-shots do not (testers 2026-11-23: the ChS7's
// 3СЛ-2М silent on the move).
void test_speed_on_the_move() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( CabCam ( ) ) Deactivation ( ExternalCam ( ) ) Streams ( 2
    Stream ( Triggers ( 2
        Variable_Trigger ( Speed_Inc_Past 1.38 StartLoop ( 1 File ( "sl.wav" -1 ) ) )
        Variable_Trigger ( Speed_Dec_Past 1.38 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 1 Variable_Trigger ( Speed_Inc_Past 2 PlayOneShot ( 1 File ( "click.wav" -1 ) ) ) ) ) ) ) ))"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{{"sl.wav", test_clip()}, {"click.wav", test_clip()}};
    const auto playing = [&](RecordingSink& sink, const std::string& name) {
        for (const auto& [id, voice] : sink.voices)
            if (voice.clip == clips.at(name) && sink.playing(id) && !voice.released) return true;
        return false;
    };
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs[SoundVariable::distance] = 0;
    inputs[SoundVariable::speed] = 10.0f;
    sound.update(0.01f, inputs, sink);
    check(playing(sink, "sl.wav"), "on the move into the cab: the speed's loop starts");
    check(!playing(sink, "click.wav"), "its one-shot does not");
    std::size_t clicks = 0;
    for (const auto& [id, voice] : sink.voices) clicks += voice.clip == clips.at("click.wav") ? 1 : 0;
    check(clicks == 0, "no one-shot started at all");
}

// A car whose couplings are heard one by one (openRTS's couplers): its
// script's stand-in for them, a coupling's clip at the start, is not played
// over them; its other sounds are.
void test_couplings_heard() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( Distance ( 300 ) ) Streams ( 3
    Stream ( Triggers ( 1 Variable_Trigger ( Speed_Inc_Past 0.1 PlayOneShot ( 1 File ( "x_Couple_auto1.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Variable_Trigger ( Speed_Inc_Past 0.1 PlayOneShot ( 1 File ( "brakes_off.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Variable_Trigger ( Speed_Inc_Past 5 PlayOneShot ( 1 File ( "x_Couple_auto1.wav" -1 ) ) ) ) ) ) ) ))"));
    const auto played = [&](const bool heard, const float speed) {
        const auto couple = test_clip(), brakes = test_clip();
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                                   [&](const std::string& name) { return name == "brakes_off.wav" ? brakes : couple; }, 3);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::external;
        inputs.couplings_heard = heard;
        sound.update(0.01f, inputs, sink);
        inputs[SoundVariable::speed] = speed;
        sound.update(0.01f, inputs, sink);
        std::pair<int, int> out{};
        for (const auto& [id, voice] : sink.voices) ++(voice.clip == brakes ? out.second : out.first);
        return out;
    };
    check(played(false, 1.0f) == std::pair{1, 1}, "the car's own jerk at the start, as RTS");
    check(played(true, 1.0f) == std::pair{0, 1}, "its couplings heard by themselves: not it, its other sounds as before");
    check(played(true, 6.0f) == std::pair{1, 1}, "a clip at a speed is no start's");
}

// RTS (0x4A8284, 0x4A78A0): a stream's Volume is where its volume starts;
// SetStreamVolume replaces it, not multiplies it. The ED4M / ED9M motor
// cars' gear streams (Volume 0.1, SetStreamVolume 0.3 by the speed) were
// 0.03 for it, all but silent.
void test_set_stream_volume_replaces() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( Distance ( 300 ) ) Volume ( 1 ) Streams ( 1
    Stream ( Volume ( 0.1 ) Triggers ( 2
        Initial_Trigger ( StartLoop ( 1 File ( "gear.wav" -1 ) ) )
        Variable_Trigger ( Speed_Inc_Past 1 SetStreamVolume ( 0.3 ) ) ) ) ) ) ))"));
    const auto clip = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train, [&](const std::string&) { return clip; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 0;
    sound.update(0.01f, inputs, sink);
    check(!sink.voices.empty() && std::abs(sink.voices.begin()->second.volume - 0.1f) < 1e-4f, "standing: the stream's Volume");
    inputs[SoundVariable::speed] = 2.0f;
    sound.update(0.01f, inputs, sink);
    check(std::abs(sink.voices.begin()->second.volume - 0.3f) < 1e-4f, "SetStreamVolume replaces the Volume (0.3, not 0.03)");
}

// Codes that came while the group was off are taken as states only: a horn
// blown in the cab does not sound outside when the engineer steps out; a
// loop started there is on, one started and released is not.
// RTS object flag 0x20 (crossings, .ws sources): streams fade with distance
// by their Attenuation, the default rule without one (0x4A7764), unless the
// volume curve is distance controlled.
void test_world_fade() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 3 Activation ( ExternalCam ( ) Distance ( 350 ) ) Deactivation ( Distance ( 350 ) ) Streams ( 3
    Stream ( Triggers ( 1 Discrete_Trigger ( 3 StartLoop ( 1 File ( "bell.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 1 Discrete_Trigger ( 3 StartLoop ( 1 File ( "gate.wav" -1 ) ) ) )
             VolumeCurve ( DistanceControlled CurvePoints ( 2 0 1 1000 1 ) Granularity ( 0.1 ) ) )
    Stream ( Triggers ( 1 Discrete_Trigger ( 3 StartLoop ( 1 File ( "horn.wav" -1 ) ) ) )
             Attenuation ( 1 200 2 ) ) ) ) ))"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"bell.wav", "gate.wav", "horn.wav"}) clips[name] = test_clip(1000);
    const auto volumes = [&](const float distance, const bool fades) {
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::world,
                                   [&](const std::string& name) { return clips.at(name); }, 5);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs[SoundVariable::distance] = distance;
        inputs.fades_with_distance = fades;
        const std::uint32_t close[] = {3};
        inputs.discrete = std::span(close);
        sound.update(0.05f, inputs, sink);
        inputs.discrete = {};
        sound.update(0.05f, inputs, sink);
        std::map<std::shared_ptr<const audio::AudioClip>, float> by_clip;
        for (const auto& [id, voice] : sink.voices) by_clip[voice.clip] = voice.volume;
        return std::array<float, 3>{by_clip[clips["bell.wav"]], by_clip[clips["gate.wav"]], by_clip[clips["horn.wav"]]};
    };
    const auto near = volumes(0.0f, true), far = volumes(100.0f, true), flat = volumes(100.0f, false);
    check(std::fabs(near[0] - 1.0f) < 1e-4f && std::fabs(far[0] - 0.25f) < 1e-4f, "world fade: the default rule halves at 50 m, 0.25 at 100 m");
    check(std::fabs(far[1] - 1.0f) < 1e-4f, "world fade: a distance-controlled volume curve is not faded again");
    check(std::fabs(far[2] - 0.5f) < 1e-4f, "world fade: the stream's own Attenuation (type 2: 1 - 100 / 200)");
    check(std::fabs(flat[0] - 1.0f) < 1e-4f, "world fade: off for objects without flag 0x20 (rolling stock)");
}

void test_past_codes() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( CabCam ( ) ) Streams ( 3
    Stream ( Triggers ( 1 Discrete_Trigger ( 10 PlayOneShot ( 1 File ( "horn.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 2
        Discrete_Trigger ( 20 StartLoop ( 1 File ( "comp.wav" -1 ) ) )
        Discrete_Trigger ( 21 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 2
        Discrete_Trigger ( 30 StartLoopRelease ( 1 File ( "whistle.wav" -1 ) ) )
        Discrete_Trigger ( 31 ReleaseLoopRelease ( ) ) ) ) ) ) ))"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"horn.wav", "comp.wav", "whistle.wav"}) clips[name] = test_clip(1000);
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 5);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs[SoundVariable::distance] = 0;
    const std::uint32_t in_cab[] = {10, 20, 30, 31};
    // Started in the cab: the group has never been on.
    inputs.camera = audio::SoundCamera::cab;
    inputs.discrete = std::span(in_cab);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    sound.update(0.01f, inputs, sink);
    inputs.camera = audio::SoundCamera::external;
    sound.update(0.01f, inputs, sink);
    const auto playing = [&] {
        std::vector<std::shared_ptr<const audio::AudioClip>> clips_on;
        for (const auto& [id, voice] : sink.voices)
            if (sink.playing(id)) clips_on.push_back(voice.clip);
        return clips_on;
    };
    auto on = playing();
    check(on.size() == 1 && on[0] == clips["comp.wav"], "first time outside: the compressor runs, no horn, no whistle");
    // Into the cab again: the horn, then the compressor off.
    inputs.camera = audio::SoundCamera::cab;
    sound.update(0.01f, inputs, sink);
    const std::uint32_t later[] = {10, 21};
    inputs.discrete = std::span(later);
    sound.update(0.01f, inputs, sink);
    inputs.discrete = {};
    const auto before = sink.voices.size();
    inputs.camera = audio::SoundCamera::external;
    sound.update(0.01f, inputs, sink);
    check(sink.voices.size() == before && playing().empty(), "outside again: the compressor stays off, the horn is not blown");
    // A horn blown outside still sounds.
    const std::uint32_t horn = 10;
    inputs.discrete = std::span(&horn, 1);
    sound.update(0.01f, inputs, sink);
    on = playing();
    check(on.size() == 1 && on[0] == clips["horn.wav"], "outside: the horn sounds at once");
}

// Trigger pairs as RTS keeps them (0x4A87C8) and the named triggers table
// (0x4DD0EC), which a DLL reads through RTSIsSMSTriggerOn / RTSGetNamedInteger.
void test_trigger_pairs() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( NamedTriggersTable ( "Aux On" 1 "aux off" 2 "100" 7 )
ScalabiltyGroup ( 7 DiscreteTriggerPairs ( 2 Pair ( On ( 1 45 ) Off ( 1 46 ) Halt ( 1 47 ) ) Pair ( On ( 1 50 ) Off ( 1 51 ) ) )
Streams ( 1 Stream ( Triggers ( 2
    Discrete_Trigger ( 45 PlayOneShot ( 1 File ( "on.wav" -1 ) ) )
    Discrete_Trigger ( 46 PlayOneShot ( 1 File ( "off.wav" -1 ) ) ) ) ) ) ) ))"));
    check(script->named_triggers.size() == 3 && script->named_triggers[0].first == "aux on"
              && script->named_triggers[0].second == 1 && script->named_triggers[2].first == "100"
              && script->named_triggers[2].second == 7,
          "NamedTriggersTable: name and code in pairs, names lower-cased");
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{{"on.wav", test_clip()}, {"off.wav", test_clip()}};
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 9);
    RecordingSink sink;
    audio::SoundInputs inputs;
    const auto send = [&](const std::uint32_t code) {
        sink.advance();
        inputs.discrete = std::span(&code, 1);
        const auto before = sink.voices.size();
        sound.update(0.01f, inputs, sink);
        inputs.discrete = {};
        return sink.voices.size() > before;
    };
    sound.update(0.01f, inputs, sink);
    check(!sound.trigger_pairs(), "no pair state before a pair code");
    check(send(46), "an Off code passes before its pair is known");
    check(!send(46), "a second Off is dropped");
    check(send(45), "On passes");
    check(!send(45), "a second On is dropped");
    const auto state = sound.trigger_pairs();
    check(state && state->known[0] == 1u && state->on[0] == 1u, "pair 0 known and on, pair 1 not known");
    send(47);
    const auto halted = sound.trigger_pairs();
    check(halted && halted->known[0] == 1u && halted->on[0] == 0u, "Halt sets the pair off");
    check(send(45), "On passes again after Halt");
    // What a network game sends: the codes through the pairs, once per
    // change (a DLL posting On every step while on: rts1.exe sends it once).
    const std::vector<std::uint32_t> steps{50, 50, 50, 9, 51, 51};
    std::vector<std::uint32_t> sent;
    for (const auto code : steps) {
        inputs.discrete = std::span(&code, 1);
        sound.update(0.01f, inputs, sink);
        inputs.discrete = {};
        sent.insert(sent.end(), sound.passed().begin(), sound.passed().end());
    }
    check(sent == std::vector<std::uint32_t>{50, 9, 51}, "passed(): a pair's repeated On and Off once, other codes each time");
    sound.update(0.01f, inputs, sink);
    check(sound.passed().empty(), "passed(): nothing on an update without codes");
}

// A stream plays one sound at a time (RTS 0x4A8C00): one-shots wait for a
// free stream, a StartLoop leaves a looping loop alone and restarts anything
// else, ReleaseLoopReleaseWithJump jumps.
void test_stream_rules() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Streams ( 3
    Stream ( Triggers ( 1 Discrete_Trigger ( 1 PlayOneShot ( 1 File ( "click.wav" -1 ) ) ) ) )
    Stream ( Triggers ( 3
        Discrete_Trigger ( 2 StartLoopRelease ( 1 File ( "comp.wav" -1 ) ) )
        Discrete_Trigger ( 3 ReleaseLoopReleaseWithJump ( ) )
        Discrete_Trigger ( 4 ReleaseLoopRelease ( ) ) ) )
    Stream ( Triggers ( 2
        Discrete_Trigger ( 5 StartLoopRelease ( 1 File ( "region.wav" -1 ) ) )
        Discrete_Trigger ( 6 ReleaseLoopReleaseWithJump ( ) ) ) ) ) ) ))"));
    auto region = std::make_shared<audio::AudioClip>(*test_clip());
    region->loop_start = 20;
    region->loop_end = 60;
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{
        {"click.wav", test_clip()}, {"comp.wav", test_clip()}, {"region.wav", region}};
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 5);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs.at_listener = true; // the cab's own script: not placed
    const auto send = [&](std::initializer_list<std::uint32_t> codes) {
        const std::vector<std::uint32_t> list(codes);
        inputs.discrete = std::span(list.data(), list.size());
        sound.update(0.05f, inputs, sink);
        inputs.discrete = {};
    };
    const auto count = [&](const char* name) {
        std::size_t n = 0;
        for (const auto& [id, voice] : sink.voices) n += voice.clip == clips.at(name) ? 1 : 0;
        return n;
    };
    const auto live = [&](const char* name) {
        std::size_t n = 0;
        for (const auto& [id, voice] : sink.voices) n += voice.clip == clips.at(name) && sink.playing(id) ? 1 : 0;
        return n;
    };
    sound.update(0.05f, inputs, sink);

    send({1, 1});
    check(count("click.wav") == 1, "two clicks in one update: the second waits for nothing, it is dropped");
    check(sink.voices.rbegin()->second.space == audio::VoiceSpace::flat, "a sound heard at the listener is not placed");
    send({1});
    check(count("click.wav") == 1, "a click while the stream plays the last one is dropped");
    sink.advance();
    send({1});
    check(count("click.wav") == 2, "a click on a free stream plays");

    send({2});
    send({2});
    check(count("comp.wav") == 1 && live("comp.wav") == 1, "StartLoopRelease while the loop loops: nothing new");
    send({4});
    send({2});
    check(count("comp.wav") == 2 && live("comp.wav") == 1, "StartLoopRelease while a released pass plays out: that stops, the loop starts anew");
    // The ChS4t's auxiliary compressor above 7 atm: start and release with a jump every step.
    send({3});
    sink.advance();
    const auto before = count("comp.wav");
    for (int i = 0; i < 20; ++i) {
        send({2, 3});
        check(live("comp.wav") == 0, "start and jump in one update: nothing left playing");
    }
    check(count("comp.wav") == before + 20, "each step's start is gone at once (no voices pile up)");
    // A jump after the loop played 30 frames of 100: from frame 70, once.
    send({2});
    const auto loop = sink.next - 1;
    sink.cursors[loop] = 30;
    send({3});
    check(sink.seeks.contains(loop) && sink.seeks[loop] == 70 && sink.voices[loop].released, "WithJump: from (length - played)");
    // With a loop region [20, 60), started from the file's start (RTS: the
    // buffer from the start to the loop's end): the same jump, not before
    // the region's start. Released in its attack (5 frames in): the last 5
    // frames (a horn tapped: a moment, testers 2026-12-01); in its region
    // (40): from 60, not 20.
    send({5});
    const auto in_attack = sink.next - 1;
    sink.cursors[in_attack] = 5;
    send({6});
    check(sink.seeks.contains(in_attack) && sink.seeks[in_attack] == 95 && sink.voices[in_attack].released,
          "WithJump in its attack: as much of the end as was played");
    sink.advance();
    send({5});
    const auto in_region = sink.next - 1;
    sink.cursors[in_region] = 40;
    send({6});
    check(sink.seeks.contains(in_region) && sink.seeks[in_region] == 60 && sink.voices[in_region].released,
          "WithJump in its region: from (length - played), the region's end here");
    sink.advance();
    send({5});
    const auto late = sink.next - 1;
    sink.cursors[late] = 90;
    send({6});
    check(sink.seeks.contains(late) && sink.seeks[late] == 20, "WithJump: not before the region's start");
}

// ReleaseLoopReleaseWithJump on a region with a long part after it, as the
// 2ЭС4К's typhon (xES4k-cab.sms; Tifon.wav's region 0.12-0.48 s of 1.94 s,
// then 1.46 s of horn and its decay; here [5, 25) of 100 frames): let go in
// the region, (length - played) is past the region's end, so it goes on
// from the region's end and the part after the loop plays whole (testers
// 2026-12-20: the horn cut off at the release). Let go in its attack: the
// last frames, as many as were played (RTS: a tap is short). A jump with a
// Fade plays the rest once while it fades (RTS 0x4A8C00 case 6).
void test_jump_long_release() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Streams ( 2
    Stream ( Triggers ( 2
        Discrete_Trigger ( 8 TriggerActions ( 2 HaltPlayback ( ) StartLoopRelease ( 1 StartLoopRelease ( 1 File ( "tifon.wav" -1 ) ) ) ) )
        Discrete_Trigger ( 9 ReleaseLoopReleaseWithJump ( ) ) ) )
    Stream ( Triggers ( 2
        Discrete_Trigger ( 52 StartLoopRelease ( 1 File ( "finalstop.wav" -1 ) Fade ( 1.0 ) ) )
        Discrete_Trigger ( 53 ReleaseLoopReleaseWithJump ( Fade ( 0.5 ) ) ) ) ) ) ) ) )"));
    auto horn = std::make_shared<audio::AudioClip>(*test_clip());
    horn->loop_start = 5;
    horn->loop_end = 25;
    const std::shared_ptr<const audio::AudioClip> clip = horn;
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string&) { return clip; }, 5);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs.at_listener = true;
    const auto send = [&](const std::uint32_t code) {
        inputs.discrete = std::span(&code, 1);
        sound.update(0.05f, inputs, sink);
        inputs.discrete = {};
    };
    // The horn held and let go at `cursor`: where it goes on from (none: no seek).
    const auto blow = [&](const std::uint32_t on, const std::uint32_t off, const std::uint64_t cursor) {
        sink.advance();
        send(on);
        const auto id = sink.next - 1;
        check(sink.voices[id].playback == audio::VoicePlayback::loop_region, "the horn loops its region while held");
        sink.cursors[id] = cursor;
        send(off);
        check(sink.voices[id].released && !sink.voices[id].stopped, "let go, the horn plays out");
        const auto it = sink.seeks.find(id);
        return it != sink.seeks.end() ? std::optional(it->second) : std::nullopt;
    };
    sound.update(0.05f, inputs, sink);
    check(blow(8, 9, 15) == 25u, "WithJump in its region, (length - played) past its end: on from the region's end");
    check(blow(8, 9, 5) == 25u, "WithJump at the region's start: on from the region's end");
    check(blow(8, 9, 24) == 25u, "WithJump at the region's last frame: on from the region's end");
    check(blow(8, 9, 3) == 97u, "WithJump in its attack: as much of the end as was played (a tap)");
    check(blow(52, 53, 15) == 25u, "WithJump with a Fade: on from the region's end, played once (released)");
}

// The same jump from the attack, as the ЭП2Д's horn heard from outside
// (mdd_ep2d-engHead.sms; x_tifon.wav: the attack 0.28 s, the loop to 0.65 s,
// then 0.63 s of the horn and its decay): tapped, it goes on from a place of
// the part after the loop as loud as it was, not from RTS's (length -
// played), far quieter (testers 2026-12-28: cut off, from outside only).
void test_jump_tapped() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Streams ( 1
    Stream ( Triggers ( 2
        Discrete_Trigger ( 8 StartLoopRelease ( 1 File ( "x_tifon.wav" -1 ) ) )
        Discrete_Trigger ( 9 ReleaseLoopReleaseWithJump ( ) ) ) ) ) ) ))"));
    // 1000 frames a second, two channels: the level rises over 100 frames,
    // the region's [300, 600), then level till 800 and a decay of 20 dB in
    // 100 frames to the end at 1200.
    const auto make = [](const std::uint64_t held_after) {
        auto clip = std::make_shared<audio::AudioClip>();
        clip->channels = 2;
        clip->sample_rate = 1000;
        clip->loop_start = 300;
        clip->loop_end = 600;
        clip->frames = 600 + held_after + 400;
        for (std::uint64_t i = 0; i < clip->frames; ++i) {
            float level = i < 100 ? static_cast<float>(i) / 100.0f : 1.0f;
            if (i >= 600 + held_after) level = std::pow(10.0f, -static_cast<float>(i - 600 - held_after) / 100.0f);
            const float s = (i % 2 == 0 ? 0.5f : -0.5f) * level;
            clip->samples.push_back(s);
            clip->samples.push_back(s);
        }
        return clip;
    };
    const auto tap = [&](const std::shared_ptr<const audio::AudioClip>& clip, const std::uint64_t cursor) {
        audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                                   [&](const std::string&) { return clip; }, 5);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::cab;
        inputs.at_listener = true;
        const auto send = [&](const std::uint32_t code) {
            inputs.discrete = std::span(&code, 1);
            sound.update(0.05f, inputs, sink);
            inputs.discrete = {};
        };
        sound.update(0.05f, inputs, sink);
        send(8);
        const auto id = sink.next - 1;
        sink.cursors[id] = cursor;
        send(9);
        const auto it = sink.seeks.find(id);
        return it != sink.seeks.end() ? static_cast<long long>(it->second) : -1ll;
    };
    const auto horn = make(200);
    const auto between = [](const long long v, const long long from, const long long to) { return v >= from && v <= to; };
    check(between(tap(horn, 200), 790, 815), "a horn tapped, let go at its full level: from the end of the level part, its whole decay heard");
    const auto quiet = tap(horn, 40); // the attack at 0.3 of the level, -10 dB
    check(between(quiet, 830, 880), "let go early in its attack: from as quiet a place of the decay");
    check(tap(horn, 5) > quiet, "let go at once: shorter still (a tap stays short)");
    check(tap(horn, 400) == 600, "let go in the region: on from the region's end, as before");
    check(tap(make(4000), 200) == 4800, "a long part after the loop (a machine running down): RTS's place, as much of the end as was played");
    auto silent = std::make_shared<audio::AudioClip>(*horn);
    std::fill(silent->samples.begin(), silent->samples.end(), 0.0f);
    check(tap(silent, 200) == 1000, "nothing heard yet: RTS's place");
    // The part after the loop shorter than what was played (the ЭР9П's
    // tifon.wav at 0.45 s): RTS's place in the region stays.
    auto shorter = std::make_shared<audio::AudioClip>(*horn);
    shorter->loop_end = 1100;
    check(tap(shorter, 200) == 1000, "RTS's place before the region's end stays");
}

// Rooms and sound proofing (RTS 0x51434C, 0x5143DC): a ChS4t-like cab, two
// cabins and the machine room between them.
void test_rooms() {
    const auto cab = formats::parse_cab_description(R"(SIMISA@@@@@@@@@@JINX0t1t______
Shape ( cab.s ESD_Interior ( InteriorGeometryInfo (
    InteriorAreas ( 3
        InteriorArea ( "CABIN1" -1.5 9.5 1.5 7.66 ChildNodes ( 0 ) )
        InteriorArea ( "MACHINE" -1.5 7.66 1.5 -7.40 ChildNodes ( 0 ) )
        InteriorArea ( "CABIN2" -1.5 -7.40 1.5 -9.5 ChildNodes ( 0 ) ) )
    InteriorDoors ( 3
        InteriorDoor ( Name ( DOOR_A ) Connects ( MACHINE EXTERIOR ) SoundProof ( 0.5 0.9 ) )
        InteriorDoor ( Name ( DOOR_C2 ) Connects ( MACHINE CABIN1 ) SoundProof ( 0.6 0.9 ) Opened ( ) )
        InteriorDoor ( Name ( DOOR_C4 ) Connects ( Machine Cabin2 ) SoundProof ( 0.6 0.9 ) ) )
    InteriorWindows ( 2
        InteriorWindow ( Name ( okno_1 ) Position ( 0.8 2.5 8.5 ) SoundProof ( 0.5 0.8 ) )
        InteriorWindow ( Name ( okno_3 ) Position ( 0.8 2.5 -8.5 ) ) ) ) ) ))");
    check(cab.ok() && cab.doors.size() == 3 && cab.windows.size() == 2, "rooms: the cab parses");
    if (cab.doors.size() != 3 || cab.windows.size() != 2) return;
    check(near(cab.doors[0].sound_closed, 0.5) && near(cab.doors[0].sound_open, 0.9) && !cab.doors[0].opened,
          "door SoundProof");
    check(cab.doors[1].opened, "Opened ( ) opens a door from the start");
    check(cab.windows[0].has_position && near(cab.windows[0].position[2], 8.5), "window Position");
    check(near(cab.windows[1].sound_closed, 0.0) && near(cab.windows[1].sound_open, 0.0),
          "a window without SoundProof passes nothing");

    const audio::InteriorAcoustics rooms(cab);
    constexpr int out = audio::InteriorAcoustics::outside;
    check(rooms.room_at(0, 8.5f) == 0 && rooms.room_at(0, 0) == 1 && rooms.room_at(0, -8.5f) == 2,
          "the room of a point");
    check(rooms.room_at(0, 12) == out && rooms.room_at(2, 8) == out && rooms.room_at(0, 9.5f) == out,
          "outside every rectangle (edges excluded)");
    const std::vector<float> shut(3, 0.0f), windows_shut(2, 0.0f);
    // CABIN1 to the open air: its window 0.5 beats the way through the
    // machine room (0.6 x 0.5).
    check(near(rooms.transmission(0, out, shut, windows_shut), 0.5), "cabin to the outside, all shut");
    check(near(rooms.transmission(0, out, shut, std::vector<float>{1.0f, 0.0f}), 0.8), "the cabin's window open");
    check(near(rooms.transmission(0, out, std::vector<float>{1.0f, 1.0f, 0.0f}, windows_shut), 0.81),
          "both doors open: 0.9 x 0.9");
    check(near(rooms.transmission(0, out, std::vector<float>{0.5f, 0.0f, 0.0f}, windows_shut), 0.5),
          "a half-open door passes between its two values");
    check(near(rooms.transmission(1, 0, shut, windows_shut), 0.6), "machine room to the cabin: the cabin door");
    check(near(rooms.transmission(out, 0, shut, windows_shut), 0.3),
          "the outside into the cabin: doors only (windows count towards the outside)");
    check(near(rooms.transmission(2, 2, shut, windows_shut), 1.0) && near(rooms.transmission(out, out, shut, windows_shut), 1.0),
          "the same room passes everything");
    check(near(rooms.transmission(2, out, shut, windows_shut), 0.3), "the other cabin: its window passes nothing");
}

// SoundSources, Attenuation, the head out of a window and the room's share
// (RTS 0x44B6B4, 0x4A7764, 0x4A78A0).
void test_sources_and_window() {
    using formats::SoundAttenuation;
    check(near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 1}, 5), 0.75)
              && near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 1}, 20), 0.25),
          "Attenuation type 1");
    check(near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 2}, 5), 0.5)
              && near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 2}, 20), 0.0),
          "Attenuation type 2");
    check(near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 3}, 10, 100), 0.75)
              && near(audio::attenuation_gain(SoundAttenuation{.scale = 1, .distance = 10, .type = 3}, 40, 100), 0.25),
          "Attenuation of another type: halves at a fifth of the deactivation distance");

    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( CabCam ( ) ) SoundSources ( 2 0 2 8 0.5  0 2 0 1.0 ) Streams ( 3
    Stream ( Sources ( 1 1 ) Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "a.wav" -1 ) ) ) ) )
    Stream ( AllowStreamOnWindowCamera ( ) Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "b.wav" -1 ) ) ) ) )
    Stream ( Sources ( 2 0 1 ) Attenuation ( 1 10 1 ) Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "c.wav" -1 ) ) ) ) ) ) ) ))"));
    check(script->ok() && script->groups.at(0).sources.size() == 2, "SoundSources parse");
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    for (const char* name : {"a.wav", "b.wav", "c.wav"}) clips[name] = test_clip(1000);
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train,
                               [&](const std::string& name) { return clips.at(name); }, 5);
    RecordingSink sink;
    const std::vector<audio::SoundSourceLevel> levels{{0.5f, 0.0f}, {0.6f, 5.0f}};
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs.sources = levels;
    inputs.gain = 0.7f;
    sound.update(0.01f, inputs, sink);
    const auto volume = [&](const char* name) {
        for (const auto& [_, voice] : sink.voices)
            if (voice.clip == clips[name] && !voice.stopped) return voice.volume;
        return -1.0f;
    };
    check(near(volume("a.wav"), 0.6 * 0.7, 1e-4), "a stream with Sources plays at its point's level");
    check(near(volume("b.wav"), 0.7, 1e-4), "a stream without Sources plays at its own volume, times the room's share");
    check(near(volume("c.wav"), 0.5 * 0.7, 1e-4), "the loudest point through the stream's Attenuation");
    inputs.window = true;
    sound.update(0.01f, inputs, sink);
    check(near(volume("a.wav"), 0.0) && near(volume("c.wav"), 0.0) && near(volume("b.wav"), 0.7, 1e-4),
          "the head out of a window: only AllowStreamOnWindowCamera streams");
}

void test_ambient_runner() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(ambient_script));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{
        {"a.wav", test_clip()}, {"b.wav", test_clip()}, {"on.wav", test_clip()}};
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::environment,
                               [&](const std::string& name) { return clips[name]; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    const auto tick = [&] {
        sound.update(0.1f, inputs, sink);
        sink.advance();
    };
    for (int i = 0; i < 30; ++i) tick();
    check(sound.active() && sink.voices.empty(), "random trigger disabled by the initial trigger");

    inputs[SoundVariable::variable1] = 12;
    for (int i = 0; i < 25; ++i) tick();
    // Fires every second; a one-shot of files in order plays them one after
    // another (RTS 0x4A7C64), each fire from the first: a, b, a, b.
    check(sink.voices.size() == 4, "enabled random trigger fires every second");
    check(sink.voices[1].clip == clips["a.wav"] && sink.voices[2].clip == clips["b.wav"] && sink.voices[3].clip == clips["a.wav"]
              && sink.voices[4].clip == clips["b.wav"],
          "sequential selection: the files one after another");
    check(sink.voices[1].space == audio::VoiceSpace::flat && sink.voices[1].playback == audio::VoicePlayback::once,
          "environment one-shot is not positioned");
    check(near(sink.voices[2].volume, 0.5), "Volume_Min_Max");

    inputs[SoundVariable::variable1] = 4;
    for (int i = 0; i < 30; ++i) tick();
    check(sink.voices.size() == 4, "TriggerActions disabled the random trigger");

    const std::uint32_t on[] = {45, 45};
    inputs.discrete = on;
    tick();
    check(sink.voices.size() == 5, "trigger pair passes only the first 'on'");
    tick();
    check(sink.voices.size() == 5, "repeated 'on' without 'off' is dropped");
    const std::uint32_t off_on[] = {46, 45};
    inputs.discrete = off_on;
    tick();
    check(sink.voices.size() == 6, "'off' re-arms the pair");
}

// The VL10's radio (its cab .sms): the Random_Trigger, the sixth of six, is
// disabled at the start by DisableTrigger ( 5 ) (counted from 0, RTS
// 0x4A8C00), enabled by the DLL's 261 (the radio switched on) and disabled
// again by 262. It talked with the battery off before 2026-12-03 (testers).
void test_radio_switch() {
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS ( ScalabiltyGroup ( 0
    Streams ( 1
        Stream ( Triggers ( 6
            Initial_Trigger ( DisableTrigger ( 5 ) )
            Discrete_Trigger ( 261 EnableTrigger ( 5 ) )
            Discrete_Trigger ( 261 SetStreamVolume ( 1.0 ) )
            Discrete_Trigger ( 262 DisableTrigger ( 5 ) )
            Discrete_Trigger ( 262 SetStreamVolume ( 0.0 ) )
            Random_Trigger ( Delay_Min_Max ( 1 1 ) Volume_Min_Max ( 1 1 ) PlayOneShot ( 1 File ( "radio.wav" -1 ) ) )
        ) )
    ) ) )
)"));
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips{{"radio.wav", test_clip()}};
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::environment,
                               [&](const std::string& name) { return clips[name]; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    const auto tick = [&] {
        sound.update(0.1f, inputs, sink);
        sink.advance();
        inputs.discrete = {};
    };
    for (int i = 0; i < 30; ++i) tick();
    check(sink.voices.empty(), "the radio is silent until it is switched on");
    const std::uint32_t on[] = {261};
    inputs.discrete = on;
    for (int i = 0; i < 25; ++i) tick();
    check(!sink.voices.empty(), "switched on (261): the radio talks");
    const auto talked = sink.voices.size();
    const std::uint32_t off[] = {262};
    inputs.discrete = off;
    for (int i = 0; i < 30; ++i) tick();
    check(sink.voices.size() == talked, "switched off (262): silent again");
}

// Minimal PCM16 WAV with an optional smpl loop or cue points.
std::string wav(const std::uint32_t frames, const int loop_start, const int loop_end, const bool use_cue) {
    std::string data(frames * 2, '\0');
    for (std::uint32_t i = 0; i < frames; ++i) {
        const auto sample = static_cast<std::int16_t>(i * 100);
        std::memcpy(data.data() + i * 2, &sample, 2);
    }
    const auto u32 = [](std::uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); };
    const auto u16 = [](std::uint16_t v) { return std::string(reinterpret_cast<const char*>(&v), 2); };
    std::string chunks = "fmt " + u32(16) + u16(1) + u16(1) + u32(22050) + u32(44100) + u16(2) + u16(16);
    chunks += "data" + u32(static_cast<std::uint32_t>(data.size())) + data;
    if (loop_end > loop_start) {
        if (use_cue) {
            std::string cue = u32(2);
            for (const int position : {loop_end, loop_start}) {
                cue += u32(1) + u32(static_cast<std::uint32_t>(position)) + "data" + u32(0) + u32(0)
                    + u32(static_cast<std::uint32_t>(position));
            }
            chunks += "cue " + u32(static_cast<std::uint32_t>(cue.size())) + cue;
        } else {
            std::string smpl(28, '\0');
            smpl += u32(1) + u32(0);
            smpl += u32(0) + u32(0) + u32(static_cast<std::uint32_t>(loop_start))
                + u32(static_cast<std::uint32_t>(loop_end)) + u32(0) + u32(0);
            chunks += "smpl" + u32(static_cast<std::uint32_t>(smpl.size())) + smpl;
        }
    }
    return "RIFF" + u32(static_cast<std::uint32_t>(chunks.size() + 4)) + "WAVE" + chunks;
}

void test_decoding() {
    std::string error;
    const auto plain = audio::decode_clip(wav(1000, 0, 0, false), &error);
    check(plain && plain->frames == 1000 && plain->channels == 1 && plain->sample_rate == 22050, "PCM16 WAV decodes");
    check(plain && !plain->has_loop(), "no loop region without smpl or cue");
    check(plain && near(plain->samples[10], 1000.0 / 32768.0, 1e-4), "samples are converted to float");
    const auto smpl = audio::decode_clip(wav(1000, 200, 799, false));
    check(smpl && smpl->loop_start == 200 && smpl->loop_end == 800, "smpl loop (end inclusive)");
    const auto cue = audio::decode_clip(wav(1000, 300, 700, true));
    check(cue && cue->loop_start == 300 && cue->loop_end == 700, "cue points, sorted");
    check(!audio::decode_clip("not a sound file", &error) && !error.empty(), "garbage is rejected");
}

// Every kind of WAV a voice pack may bring (2026-12-20, testers: the САВПЭ's
// announcements were not heard): PCM 8/16/24/32 bits, float 32/64, A-law,
// µ-law, IMA and MS ADPCM, an MP3 inside a WAV, the chunks in odd orders, a
// data size never filled in; what is not read says why.
std::string le16(const std::uint16_t v) { return std::string(reinterpret_cast<const char*>(&v), 2); }
std::string le32(const std::uint32_t v) { return std::string(reinterpret_cast<const char*>(&v), 4); }

// A RIFF WAVE of these chunks in this order (odd ones padded); `data_size`:
// what the data chunk's size says instead of its real one.
std::string riff_wave(const std::vector<std::pair<std::string, std::string>>& chunks, const std::optional<std::uint32_t> data_size = {}) {
    std::string body = "WAVE";
    for (const auto& [id, bytes] : chunks) {
        body += id + le32(id == "data" && data_size ? *data_size : static_cast<std::uint32_t>(bytes.size())) + bytes;
        if (bytes.size() & 1) body += '\0';
    }
    return "RIFF" + le32(static_cast<std::uint32_t>(body.size())) + body;
}

std::string wav_format(const std::uint16_t tag, const std::uint16_t channels, const std::uint32_t rate, const std::uint16_t bits,
                       const std::uint16_t block_align, const std::uint32_t byte_rate, const std::string& extra = {}, const bool with_size = false) {
    std::string out = le16(tag) + le16(channels) + le32(rate) + le32(byte_rate) + le16(block_align) + le16(bits);
    if (with_size || !extra.empty()) out += le16(static_cast<std::uint16_t>(extra.size())) + extra;
    return out;
}

// G.711 (as the reference coder): a 16-bit sample in A-law and µ-law.
std::uint8_t to_alaw(int pcm) {
    static const int ends[8] = {0x1F, 0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF};
    pcm >>= 3;
    int mask = 0xD5;
    if (pcm < 0) {
        mask = 0x55;
        pcm = -pcm - 1;
    }
    int seg = 0;
    while (seg < 8 && pcm > ends[seg]) ++seg;
    if (seg >= 8) return static_cast<std::uint8_t>(0x7F ^ mask);
    int value = seg << 4;
    value |= seg < 2 ? (pcm >> 1) & 0xF : (pcm >> seg) & 0xF;
    return static_cast<std::uint8_t>(value ^ mask);
}
std::uint8_t to_ulaw(int pcm) {
    static const int ends[8] = {0x3F, 0x7F, 0xFF, 0x1FF, 0x3FF, 0x7FF, 0xFFF, 0x1FFF};
    pcm >>= 2;
    int mask = 0xFF;
    if (pcm < 0) {
        pcm = -pcm;
        mask = 0x7F;
    }
    pcm = (std::min)(pcm, 8159) + (0x84 >> 2);
    int seg = 0;
    while (seg < 8 && pcm > ends[seg]) ++seg;
    if (seg >= 8) return static_cast<std::uint8_t>(0x7F ^ mask);
    return static_cast<std::uint8_t>(((seg << 4) | ((pcm >> (seg + 1)) & 0xF)) ^ mask);
}

void test_wav_kinds() {
    constexpr std::uint32_t rate = 22050, frames = 2205;
    std::vector<double> tone(frames);
    for (std::uint32_t i = 0; i < frames; ++i) tone[i] = 0.5 * std::sin(2.0 * std::numbers::pi * 440.0 * i / rate);
    const auto peak_of = [](const std::shared_ptr<const audio::AudioClip>& clip) {
        float peak = 0.0f;
        if (clip)
            for (const float s : clip->samples) peak = (std::max)(peak, std::abs(s));
        return peak;
    };
    struct Kind {
        const char* name;
        std::uint16_t tag, bits, bytes;
    };
    for (const Kind kind : {Kind{"PCM 8 bits", 1, 8, 1}, Kind{"PCM 16 bits", 1, 16, 2}, Kind{"PCM 24 bits", 1, 24, 3}, Kind{"PCM 32 bits", 1, 32, 4},
                            Kind{"float 32 bits", 3, 32, 4}, Kind{"float 64 bits", 3, 64, 8}, Kind{"A-law", 6, 8, 1}, Kind{"µ-law", 7, 8, 1}}) {
        std::string data;
        for (const double s : tone) {
            const auto i16 = static_cast<int>(std::lround(s * 32767.0));
            if (kind.tag == 6) data += static_cast<char>(to_alaw(i16));
            else if (kind.tag == 7) data += static_cast<char>(to_ulaw(i16));
            else if (kind.tag == 3 && kind.bits == 32) {
                const auto f = static_cast<float>(s);
                data.append(reinterpret_cast<const char*>(&f), 4);
            } else if (kind.tag == 3) {
                data.append(reinterpret_cast<const char*>(&s), 8);
            } else if (kind.bits == 8) {
                data += static_cast<char>(static_cast<std::uint8_t>(128 + std::lround(s * 127.0)));
            } else {
                const auto v = static_cast<std::int32_t>(std::llround(s * ((1ll << (kind.bits - 1)) - 1)));
                data.append(reinterpret_cast<const char*>(&v), kind.bytes);
            }
        }
        const auto format = wav_format(kind.tag, 1, rate, kind.bits, kind.bytes, rate * kind.bytes, {}, kind.tag != 1);
        std::string error;
        const auto clip = audio::decode_clip(riff_wave({{"fmt ", format}, {"data", data}}), &error);
        const bool ok = clip && clip->frames == frames && clip->sample_rate == rate && std::abs(peak_of(clip) - 0.5f) < 0.03f;
        if (!ok) std::cerr << "  " << kind.name << ": " << (clip ? std::to_string(clip->frames) + " frames, peak " + std::to_string(peak_of(clip)) : error) << '\n';
        check(ok, "a WAV of every PCM, float and G.711 kind decodes, its tone as written");
    }
    // The PCM 16 tone as other writers lay it out.
    std::string pcm16;
    for (const double s : tone) {
        const auto v = static_cast<std::int16_t>(std::lround(s * 32767.0));
        pcm16.append(reinterpret_cast<const char*>(&v), 2);
    }
    const auto format16 = wav_format(1, 1, rate, 16, 2, rate * 2);
    std::string info = "INFOISFT" + le32(5) + std::string("Audio", 5);
    const auto list_first = audio::decode_clip(riff_wave({{"LIST", info}, {"fmt ", format16}, {"data", pcm16}}));
    check(list_first && list_first->frames == frames, "a LIST (odd size, padded) before the format");
    const auto data_first = audio::decode_clip(riff_wave({{"data", pcm16}, {"fmt ", format16}}));
    check(data_first && data_first->frames == frames, "the data before the format");
    const auto unfilled = audio::decode_clip(riff_wave({{"fmt ", format16}, {"data", pcm16}}, 0u));
    check(unfilled && unfilled->frames == frames, "a data size left 0: the rest of the file");
    const auto oversize = audio::decode_clip(riff_wave({{"fmt ", format16}, {"data", pcm16}}, 0xFFFFFFFFu));
    check(oversize && oversize->frames == frames, "a data size past the end: the rest of the file");
    // WAVE_FORMAT_EXTENSIBLE, PCM inside.
    const std::string guid_pcm("\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xAA\x00\x38\x9B\x71", 16);
    const auto extensible = audio::decode_clip(riff_wave({{"fmt ", wav_format(0xFFFE, 1, rate, 16, 2, rate * 2, le16(16) + le32(4) + guid_pcm)}, {"data", pcm16}}));
    check(extensible && extensible->frames == frames && std::abs(peak_of(extensible) - 0.5f) < 0.01f, "WAVE_FORMAT_EXTENSIBLE with PCM");
    // IMA ADPCM: blocks of 256 bytes, 505 samples, each block starting at
    // 8000, its nibbles 0 (a level of 8000 / 32768 all along).
    {
        std::string blocks;
        for (int b = 0; b < 4; ++b) blocks += le16(8000) + std::string("\0\0", 2) + std::string(252, '\0');
        const auto clip = audio::decode_clip(riff_wave({{"fmt ", wav_format(0x11, 1, 8000, 4, 256, 4055, le16(505))}, {"fact", le32(4 * 505)}, {"data", blocks}}));
        check(clip && clip->frames == 4 * 505 && std::abs(peak_of(clip) - 8000.0f / 32768.0f) < 0.01f, "IMA ADPCM decodes");
    }
    // MS ADPCM: the same level, its seven coefficients.
    {
        std::string extra = le16(500) + le16(7);
        const std::pair<int, int> coefficients[] = {{256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}};
        for (const auto& [a, b] : coefficients) extra += le16(static_cast<std::uint16_t>(a)) + le16(static_cast<std::uint16_t>(b));
        std::string blocks;
        for (int b = 0; b < 4; ++b) blocks += std::string("\0", 1) + le16(16) + le16(8000) + le16(8000) + std::string(249, '\0');
        const auto clip = audio::decode_clip(riff_wave({{"fmt ", wav_format(2, 1, 8000, 4, 256, 4096, extra)}, {"fact", le32(4 * 500)}, {"data", blocks}}));
        check(clip && clip->frames == 4 * 500 && std::abs(peak_of(clip) - 8000.0f / 32768.0f) < 0.01f, "MS ADPCM decodes");
    }
    // An MP3 inside a WAV (format 0x0055): MPEG-1 layer III frames, 128
    // kbit/s, 44.1 kHz, mono, silent (417 bytes each).
    {
        std::string mp3;
        for (int f = 0; f < 12; ++f) mp3 += std::string("\xFF\xFB\x90\xC4", 4) + std::string(413, '\0');
        const std::string extra = le16(1) + le32(2) + le16(417) + le16(1) + le16(1393);
        std::string error;
        const auto clip = audio::decode_clip(riff_wave({{"fmt ", wav_format(0x55, 1, 44100, 0, 1, 16000, extra)}, {"fact", le32(12 * 1152)}, {"data", mp3}}), &error);
        if (!clip) std::cerr << "  MP3 in a WAV: " << error << '\n';
        check(clip && clip->sample_rate == 44100 && clip->channels == 1 && clip->frames >= 10 * 1152, "an MP3 inside a WAV decodes by its MP3 data");
    }
    // What is not read says why.
    std::string error;
    check(!audio::decode_clip(riff_wave({{"fmt ", wav_format(0x31, 1, 8000, 0, 65, 1625, le16(320))}, {"data", std::string(650, '\x55')}}), &error) &&
              error.find("0x0031") != std::string::npos,
          "a WAV of a format not read (GSM 6.10) names its format");
    error.clear();
    check(!audio::decode_clip(riff_wave({{"LIST", info}, {"data", pcm16}}), &error) && !error.empty(), "a WAV without its format says so");
    error.clear();
    check(!audio::decode_clip(riff_wave({{"fmt ", format16}}), &error) && !error.empty(), "a WAV without data says so");
    error.clear();
    check(!audio::decode_clip(riff_wave({{"fmt ", wav_format(1, 1, rate, 12, 2, rate * 2)}, {"data", pcm16}}), &error) && !error.empty(),
          "a PCM WAV of 12 bits says so");
    error.clear();
    check(!audio::decode_clip("", &error) && !error.empty(), "an empty file says so");
}

// The announcer (the САВПЭ's voice): a voice played without its volume
// set is silent (the cause of the testers' silence, 2026-12-20); the
// announcer's files reach the mixer at full volume and are heard in its
// output; what it cannot say it tells once a file.
void test_announcer() {
    const auto folder = openrts::tests::test_temp_folder("openrts-announcer-test");
    std::error_code fs_error;
    std::filesystem::remove_all(folder, fs_error);
    std::filesystem::create_directories(folder / "SAVPE", fs_error);
    const auto write = [&](const char* name, const std::string& bytes) {
        std::ofstream out(folder / "SAVPE" / name, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    constexpr std::uint32_t rate = 22050;
    std::string tone, silence;
    for (std::uint32_t i = 0; i < rate / 2; ++i) {
        const auto v = static_cast<std::int16_t>(std::lround(16383.0 * std::sin(2.0 * std::numbers::pi * 440.0 * i / rate)));
        tone.append(reinterpret_cast<const char*>(&v), 2);
        silence.append(2, '\0');
    }
    const auto format16 = wav_format(1, 1, rate, 16, 2, rate * 2);
    write("tone.wav", riff_wave({{"fmt ", format16}, {"data", tone}}));
    write("silent.wav", riff_wave({{"fmt ", format16}, {"data", silence}}));
    write("broken.wav", riff_wave({{"data", tone}}));
    auto vfs = std::make_shared<core::Vfs>();
    vfs->mount_directory(folder);
    vfs->build_index();
    audio::SoundBank bank(vfs);
    const auto path = [](const char* name) { return *core::VirtualPath::parse(std::string("SAVPE/") + name); };

    audio::AudioEngine engine({.device = false, .channels = 2, .sample_rate = 22050});
    // An engine without a device has no output to tell of, and mixes nothing by itself.
    check(!engine.output(), "no output without a device");
    check(engine.take_load().mixed == 0.0, "no load without a device");
    check(engine.ok(), "announcer: an offline engine");
    // The silence's cause: a voice not given its volume plays at 0.
    const auto clip = bank.get(path("tone.wav"));
    const auto bare = engine.play(clip, audio::VoicePlayback::once, audio::VoiceSpace::flat);
    engine.advance(0.1);
    check(bare && engine.voice_volume(bare) == 0.0f && engine.output_level().peak < 1e-6f, "a voice not given its volume is silent");
    engine.stop(bare);
    engine.release(bare);

    audio::Announcer announcer;
    announcer.say({path("tone.wav"), path("broken.wav"), path("silent.wav"), path("missing.wav")});
    announcer.update(engine, bank);
    check(announcer.started() == 1 && announcer.busy() && std::abs(announcer.last_started().mixed - 1.0f) < 1e-4f && announcer.last_started().peak > 0.45f,
          "the first file started at full volume in the mixer");
    engine.advance(0.1);
    check(engine.output_level().rms > 0.1f && engine.output_level().peak > 0.3f, "it is heard in the mixer's output");
    // Its end: the next ones, the broken told, the silent played and told.
    for (int i = 0; i < 6; ++i) {
        engine.advance(0.1);
        announcer.update(engine, bank);
    }
    auto problems = announcer.take_problems();
    check(announcer.started() == 2 && announcer.last_started().file.str().find("silent") != std::string::npos, "on to the silent file");
    for (int i = 0; i < 8; ++i) {
        engine.advance(0.1);
        announcer.update(engine, bank);
    }
    for (auto& p : announcer.take_problems()) problems.push_back(std::move(p));
    const auto told = [&](const char* name) {
        return std::count_if(problems.begin(), problems.end(), [&](const std::string& p) { return p.find(name) != std::string::npos; });
    };
    check(problems.size() == 3 && told("broken.wav") == 1 && told("silent.wav") == 1 && told("missing.wav") == 1 && announcer.failed() == 2 &&
              !announcer.busy(),
          "the broken, the silent and the missing file told, one line each");
    announcer.say({path("broken.wav")});
    announcer.update(engine, bank);
    check(announcer.take_problems().empty() && announcer.failed() == 3, "a file told once");
    std::filesystem::remove_all(folder, fs_error);
}

// The real mixer, offline: a looping clip is audible, and a source to the
// camera's right (MSTS +X when looking along +Z) is louder on the right.
void test_engine() {
    audio::AudioEngine engine({.device = false, .channels = 2, .sample_rate = 22050});
    check(engine.ok(), "offline engine starts");
    auto clip = std::make_shared<audio::AudioClip>();
    clip->channels = 1;
    clip->sample_rate = 22050;
    clip->frames = 2205;
    for (std::uint64_t i = 0; i < clip->frames; ++i) {
        clip->samples.push_back(0.5f * static_cast<float>(std::sin(2.0 * 3.14159265 * 440.0 * static_cast<double>(i) / 22050.0)));
    }
    engine.set_listener({0, 0, 0}, {0, 0, 1});
    const auto voice = engine.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    check(voice != 0, "voice starts");
    engine.set(voice, 1.0f, 1.0f, {10, 0, 0});
    std::vector<float> mix(2 * 22050);
    engine.render(mix.data(), 22050);
    double left = 0;
    double right = 0;
    for (std::size_t i = 0; i < mix.size(); i += 2) {
        left += mix[i] * mix[i];
        right += mix[i + 1] * mix[i + 1];
    }
    check(left + right > 100.0, "looping voice is audible for a whole second");
    check(right > left * 4.0, "a source on the right (+X) is louder in the right channel");
    check(engine.playing(voice), "loop keeps playing");
    engine.release(voice);
    engine.render(mix.data(), 22050);
    engine.update();
    check(!engine.playing(voice) && engine.active_voices() == 0, "released loop ends and is freed");

    // A source straight ahead as loud on each side as one heard at the
    // listener (RTS places no sound at all), and RTS's volume law: v^1.5,
    // 1 from v = 1 up (0x4A78A0).
    {
        const auto level = [&](const audio::VoiceSpace space, const float volume, const glm::vec3& at) {
            audio::AudioEngine e({.device = false, .channels = 2, .sample_rate = 22050});
            e.set_listener({0, 0, 0}, {0, 0, 1});
            const auto v = e.play(clip, audio::VoicePlayback::loop, space);
            e.set(v, volume, 1.0f, at);
            std::vector<float> out(2 * 22050);
            e.render(out.data(), 22050);
            double l = 0.0, r = 0.0;
            for (std::size_t i = 0; i < out.size(); i += 2) {
                l += out[i] * out[i];
                r += out[i + 1] * out[i + 1];
            }
            return std::pair{std::sqrt(l), std::sqrt(r)};
        };
        const auto flat = level(audio::VoiceSpace::flat, 1.0f, {0, 0, 0});
        const auto ahead = level(audio::VoiceSpace::panned, 1.0f, {0, 0, 10});
        const auto behind = level(audio::VoiceSpace::positional, 1.0f, {0, 0, -10});
        check(flat.first > 1.0 && std::abs(ahead.first / flat.first - 1.0) < 0.05 && std::abs(ahead.second / flat.second - 1.0) < 0.05,
              "a source ahead as loud on each side as one at the listener");
        check(std::abs(behind.first / flat.first - 1.0) < 0.05, "one behind within the reference distance too");
        const auto side = level(audio::VoiceSpace::panned, 1.0f, {10, 0, 0});
        check(std::abs(side.second / flat.second - 1.0) < 0.05 && std::abs(side.first / flat.first - (1.0 - audio::pan_depth)) < 0.05,
              "fully to the right: the right side full, the left at 1 - pan_depth");
        const auto quarter = level(audio::VoiceSpace::flat, 0.25f, {0, 0, 0});
        check(std::abs(quarter.first / flat.first - 0.125) < 0.01, "volume 0.25 plays at 0.125 (v^1.5)");
        const auto loud = level(audio::VoiceSpace::flat, 2.0f, {0, 0, 0});
        check(std::abs(loud.first / flat.first - 1.0) < 0.01, "volume above 1 plays at 1 (0 dB)");
    }

    // A device with more than two channels (5.1, 7.1): the voices are mixed
    // in stereo, as on a stereo device, and the mix is spread over the
    // channels: the left side into the left ones, the right into the right
    // ones, half of each into the centre and the subwoofer (SpreadNode,
    // audio_engine.cpp). miniaudio's own way had a mono file in all
    // eight channels at full level and a stereo one in four (the front and
    // the side pairs), nothing panned: the cab's and the libraries' stereo
    // files (the КЛУБ's, the 395's) came 1.5 to 2 times quieter there than
    // everything else.
    {
        auto stereo = std::make_shared<audio::AudioClip>();
        stereo->channels = 2;
        stereo->sample_rate = clip->sample_rate;
        stereo->frames = clip->frames;
        for (const float s : clip->samples) stereo->samples.insert(stereo->samples.end(), {s, s});
        const auto channels = [&](const std::uint32_t count, const std::shared_ptr<const audio::AudioClip>& file,
                                  const audio::VoiceSpace space, const glm::vec3& at) {
            audio::AudioEngine e({.device = false, .channels = count, .sample_rate = 22050});
            e.set_listener({0, 0, 0}, {0, 0, 1});
            const auto v = e.play(file, audio::VoicePlayback::loop, space);
            e.set(v, 1.0f, 1.0f, at);
            std::vector<float> out(static_cast<std::size_t>(count) * 22050);
            e.render(out.data(), 22050);
            std::array<double, 8> rms{};
            for (std::size_t i = 0; i < out.size(); ++i) rms[i % count] += static_cast<double>(out[i]) * out[i];
            for (auto& r : rms) r = std::sqrt(r / 22050.0);
            return rms;
        };
        // Eight channels (left, right, centre, subwoofer, back left and
        // right, side left and right; six: without the back pair) against
        // two: each left one as the left, each right one as the right, the
        // centre and the subwoofer half of each (the test's sides are the
        // same sound).
        const auto as_two = [&](const std::uint32_t count, const char* what, const std::shared_ptr<const audio::AudioClip>& file,
                                const audio::VoiceSpace space, const glm::vec3& at) {
            const auto two = channels(2, file, space, at);
            const auto more = channels(count, file, space, at);
            std::cout << "  " << count << " channels, " << what << ":";
            for (std::uint32_t c = 0; c < count; ++c) std::cout << ' ' << more[c];
            std::cout << " (two: " << two[0] << ' ' << two[1] << ")\n";
            const double half = 0.5 * (two[0] + two[1]);
            const std::array<double, 8> expected{two[0], two[1], half, half, two[0], two[1], two[0], two[1]};
            bool same = two[0] > 0.05;
            for (std::uint32_t c = 0; c < count; ++c) same = same && near(more[c], expected[c], 1e-6);
            return same;
        };
        const bool mono = as_two(8, "a mono file at the listener", clip, audio::VoiceSpace::flat, {0, 0, 0});
        const bool pair = as_two(8, "a stereo file at the listener", stereo, audio::VoiceSpace::flat, {0, 0, 0});
        check(mono && pair, "eight channels: a file heard at the listener in every channel as loud as with two");
        const auto one = channels(8, clip, audio::VoiceSpace::flat, {0, 0, 0});
        const auto both = channels(8, stereo, audio::VoiceSpace::flat, {0, 0, 0});
        bool alike = true;
        for (std::size_t c = 0; c < 8; ++c) alike = alike && near(one[c], both[c], 1e-6);
        check(alike, "eight channels: a stereo file as loud as a mono one in each");
        const bool ahead = as_two(8, "a stereo file placed ahead", stereo, audio::VoiceSpace::positional, {0, 0, 10});
        const bool aside = as_two(8, "a mono file to the right", clip, audio::VoiceSpace::panned, {10, 0, 0});
        check(ahead && aside, "eight channels: a placed voice as with two, panned too");
        const bool six = as_two(6, "a stereo file at the listener", stereo, audio::VoiceSpace::flat, {0, 0, 0})
                         && as_two(6, "a mono file to the right", clip, audio::VoiceSpace::panned, {10, 0, 0});
        check(six, "six channels: the same");
    }

    // A silent loop is held where it is (not mixed) and goes on from there.
    const auto quiet = engine.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    engine.set(quiet, 1.0f, 1.0f, {0, 0, 10});
    engine.render(mix.data(), 1000);
    engine.set(quiet, 0.0f, 1.0f, {0, 0, 10});
    const auto held_at = engine.cursor(quiet);
    engine.render(mix.data(), 5000);
    check(engine.audible_voices() == 0 && engine.active_voices() == 1 && engine.playing(quiet), "silent loop held, its voice kept");
    check(held_at && engine.cursor(quiet) == held_at, "held loop does not advance");
    engine.set(quiet, 1.0f, 1.0f, {0, 0, 10});
    engine.render(mix.data(), 1000);
    check(engine.audible_voices() == 1 && engine.cursor(quiet) != held_at, "heard again, the loop goes on");
    engine.set(quiet, 0.0f, 1.0f, {0, 0, 10});
    engine.release(quiet);
    check(engine.active_voices() == 0, "a held loop released ends at once");

    // The places are the heard voices': held ones take none; one heard
    // again waits for a free place.
    audio::AudioEngine two({.max_voices = 2, .device = false, .channels = 2, .sample_rate = 22050});
    const auto a = two.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    const auto b = two.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    check(two.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned) == 0, "no place past max_voices heard");
    two.set(a, 0.0f, 1.0f, {0, 0, 10});
    two.set(b, 0.0f, 1.0f, {0, 0, 10});
    const auto c = two.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    const auto d = two.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::panned);
    check(c != 0 && d != 0 && two.active_voices() == 4 && two.audible_voices() == 2, "held voices take no place");
    two.set(a, 1.0f, 1.0f, {0, 0, 10});
    check(two.audible_voices() == 2 && two.playing(a), "heard again with no place free: it waits");
    two.stop(c);
    two.set(a, 1.0f, 1.0f, {0, 0, 10});
    check(two.audible_voices() == 2 && two.active_voices() == 3, "a place freed: it goes on");
}

// The mixer (openRTS): a category's volume over its voices' and streams'
// own, set before or after they start; the others' as they are. A sound
// instance's voices take its owner's category, and a new one when it is
// given (a train becoming or no longer the player's).
void test_mixer() {
    auto clip = std::make_shared<audio::AudioClip>();
    clip->channels = 1;
    clip->sample_rate = 22050;
    clip->frames = 2205;
    for (std::uint64_t i = 0; i < clip->frames; ++i)
        clip->samples.push_back(0.5f * static_cast<float>(std::sin(2.0 * 3.14159265 * 440.0 * static_cast<double>(i) / 22050.0)));
    const auto loudness = [&](const std::optional<audio::SoundCategory> category, const float own_train, const float weather,
                              const bool after) {
        audio::AudioEngine e({.device = false, .channels = 2, .sample_rate = 22050});
        e.set_listener({0, 0, 0}, {0, 0, 1});
        if (!after) {
            e.set_category_volume(audio::SoundCategory::own_train, own_train);
            e.set_category_volume(audio::SoundCategory::weather, weather);
        }
        const auto v = e.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::flat);
        if (category) e.set_category(v, *category);
        e.set(v, 1.0f, 1.0f, {0, 0, 0});
        if (after) {
            e.set_category_volume(audio::SoundCategory::own_train, own_train);
            e.set_category_volume(audio::SoundCategory::weather, weather);
        }
        std::vector<float> out(2 * 22050);
        e.render(out.data(), 22050);
        double sum = 0.0;
        for (const float x : out) sum += static_cast<double>(x) * x;
        return std::sqrt(sum);
    };
    const double full = loudness(audio::SoundCategory::own_train, 1.0f, 1.0f, false);
    check(full > 1.0, "mixer: a voice at its category's 100 % heard");
    check(std::abs(loudness(audio::SoundCategory::own_train, 0.5f, 1.0f, false) / full - 0.5) < 0.01, "mixer: its category at 50 % halves it");
    check(std::abs(loudness(audio::SoundCategory::own_train, 0.5f, 1.0f, true) / full - 0.5) < 0.01, "mixer: set while it plays too");
    check(std::abs(loudness(audio::SoundCategory::weather, 0.5f, 1.0f, true) / full - 1.0) < 0.01, "mixer: another category's left as it is");
    check(loudness(audio::SoundCategory::weather, 1.0f, 0.0f, true) < 1e-3, "mixer: its category at 0 silences it");
    check(std::abs(loudness(std::nullopt, 1.0f, 1.0f, true) / full - 1.0) < 0.01, "mixer: a voice given none is the surroundings'");
    {
        audio::AudioEngine e({.device = false, .channels = 2, .sample_rate = 22050});
        check(e.category_volume(audio::SoundCategory::voice_dispatcher) == 1.0f, "mixer: 100 % at the start");
        e.set_category_volume(audio::SoundCategory::voice_dispatcher, 2.0f);
        check(e.category_volume(audio::SoundCategory::voice_dispatcher) == 2.0f, "mixer: a voice category above 100 %");
        e.set_category_volume(audio::SoundCategory::voice_dispatcher, -1.0f);
        check(e.category_volume(audio::SoundCategory::voice_dispatcher) == 0.0f, "mixer: not below 0");
    }
    // Ducking (2026-12-12): while a voice is heard the others than the voice
    // chat's are lowered, the voices not.
    {
        const auto ducked = [&](const audio::SoundCategory category, const float factor) {
            audio::AudioEngine e({.device = false, .channels = 2, .sample_rate = 22050});
            e.set_listener({0, 0, 0}, {0, 0, 1});
            const auto v = e.play(clip, audio::VoicePlayback::loop, audio::VoiceSpace::flat);
            e.set_category(v, category);
            e.set(v, 1.0f, 1.0f, {0, 0, 0});
            e.set_ducking(factor);
            std::vector<float> out(2 * 22050);
            e.render(out.data(), 22050);
            double sum = 0.0;
            for (const float x : out) sum += static_cast<double>(x) * x;
            return std::sqrt(sum);
        };
        check(std::abs(ducked(audio::SoundCategory::own_train, 0.4f) / full - 0.4) < 0.01, "ducking: the train at 40 %");
        check(std::abs(ducked(audio::SoundCategory::surroundings, 0.4f) / full - 0.4) < 0.01, "ducking: the world at 40 %");
        check(std::abs(ducked(audio::SoundCategory::voice_dispatcher, 0.4f) / full - 1.0) < 0.01, "ducking: the dispatcher's voice as it is");
        check(std::abs(ducked(audio::SoundCategory::voice_general, 0.4f) / full - 1.0) < 0.01, "ducking: the radio's voices as they are");
        check(std::abs(ducked(audio::SoundCategory::own_train, 1.0f) / full - 1.0) < 0.01, "ducking: 1 leaves them as they are");
    }
    // The voice's loudness evened where it is heard (audio::VoiceLeveler).
    {
        const auto levelled = [](const float amplitude) {
            audio::VoiceLeveler leveler;
            std::vector<float> frame(audio::voice_frame);
            double rms = 0.0;
            for (int f = 0; f < 100; ++f) {
                for (std::size_t i = 0; i < frame.size(); ++i)
                    frame[i] = amplitude * static_cast<float>(std::sin(2.0 * 3.14159265 * 300.0 * static_cast<double>(f * frame.size() + i) / 48000.0));
                leveler.process(frame.data(), frame.size());
                double sum = 0.0;
                for (const float x : frame) sum += static_cast<double>(x) * x;
                rms = std::sqrt(sum / static_cast<double>(frame.size()));
            }
            return rms;
        };
        const double quiet = levelled(0.03f), normal = levelled(0.17f), loud = levelled(0.9f);
        check(quiet > 0.03 / std::sqrt(2.0) * 4.0, "voice leveler: a quiet voice raised");
        check(std::abs(normal - 0.12) < 0.02, "voice leveler: speech brought to about 0.12 RMS");
        check(loud < 0.9 / std::sqrt(2.0) * 0.6, "voice leveler: a loud voice lowered");
        check(levelled(0.002f) < 0.0021, "voice leveler: a pause's hiss not raised");
    }

    check(audio::sound_category_of(formats::SoundOwner::player_train) == audio::SoundCategory::own_train &&
              audio::sound_category_of(formats::SoundOwner::train) == audio::SoundCategory::other_trains &&
              audio::sound_category_of(formats::SoundOwner::car) == audio::SoundCategory::other_trains &&
              audio::sound_category_of(formats::SoundOwner::environment) == audio::SoundCategory::weather &&
              audio::sound_category_of(formats::SoundOwner::world) == audio::SoundCategory::surroundings,
          "mixer: the owners' categories");
    auto script = std::make_shared<formats::SoundScript>(formats::parse_sound_script(R"(
Tr_SMS ( ScalabiltyGroup ( 7 Activation ( ExternalCam ( ) ) Deactivation ( Distance ( 300 ) ) Volume ( 1 ) Streams ( 1
    Stream ( Triggers ( 1 Initial_Trigger ( StartLoop ( 1 File ( "gear.wav" -1 ) ) ) ) ) ) ))"));
    const auto tiny = test_clip();
    audio::SoundInstance sound(script, script->groups.at(0), formats::SoundOwner::player_train, [&](const std::string&) { return tiny; }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::external;
    inputs[SoundVariable::distance] = 0;
    sound.update(0.01f, inputs, sink);
    check(!sink.voices.empty() && sink.voices.begin()->second.category == audio::SoundCategory::own_train,
          "mixer: a player's train's loop is his own train's");
    sound.set_category(audio::SoundCategory::other_trains);
    sound.update(0.01f, inputs, sink);
    check(!sink.voices.empty() && sink.voices.begin()->second.category == audio::SoundCategory::other_trains,
          "mixer: re-tagged when the category changes");
}

// The ED9M's cab script (MaDaDev): the DLL posts 16 for a controller step,
// 15 for the reverser; in the cab they must start one-shots.
void test_content_ed9m_cab(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto path = core::VirtualPath::parse("TRAINS/TRAINSET/mdd_ED4m-Alias/Sound/mdd_ed4m-cabHead.sms");
    if (!path || !vfs.exists(*path)) {
        std::cout << "ed9m cab: not installed, skipped\n";
        return;
    }
    // The USAVP library's script: its NamedTriggersTable, the stops of the
    // routes' trains the DLL reads through RTSGetNamedInteger (0x4DD0EC).
    if (const auto usavp = core::VirtualPath::parse("TRAINS/TRAINSET/mdd_Libraries/Usavp/Usavp.sms"); usavp && vfs.exists(*usavp)) {
        const auto script = formats::load_sound_script(vfs, *usavp);
        // Its entries counted in the text ("NAME" code pairs in the
        // NamedTriggersTable): 7955 in the 2025 build, 9828 in 2026-11's.
        std::size_t written = 0;
        if (const auto bytes = vfs.read(*usavp)) {
            std::string text;
            const bool wide = bytes->size() >= 2 && static_cast<unsigned char>((*bytes)[0]) == 0xFF;
            for (std::size_t i = wide ? 2 : 0; i < bytes->size(); i += wide ? 2 : 1) text.push_back((*bytes)[i]);
            auto at = text.find("NamedTriggersTable");
            int depth = 0;
            bool quoted = false;
            for (at = at == std::string::npos ? text.size() : text.find('(', at); at < text.size(); ++at) {
                const char c = text[at];
                if (c == '"') {
                    if (!quoted && depth == 1) ++written;
                    quoted = !quoted;
                } else if (!quoted && c == '(') {
                    ++depth;
                } else if (!quoted && c == ')' && --depth == 0) {
                    break;
                }
            }
        }
        std::cout << "  Usavp.sms: " << script.named_triggers.size() << " named triggers read, " << written << " written\n";
        check(script.ok() && written > 1000 && script.named_triggers.size() == written, "Usavp.sms: every named trigger of its table");
        check(!script.named_triggers.empty() && script.named_triggers.front().first == "mdd_info_r20_7161_number"
                  && script.named_triggers.front().second == 7161,
              "Usavp.sms: the first entry, lower-cased, with its code");
    }
    // RTS 0x44247C: no RTSCabinSound, so the Engine block's Sound is the cab script.
    const auto g = formats::load_wagon(vfs, "mdd_ED9M-0062", "mdd_ED9M-0062_G", true);
    auto lower = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    };
    check(g.ok() && lower(g.cab_sound).ends_with("mdd_ed4m-cabhead.sms"), "ed9m: the cab script from Engine ( Sound )");
    check(g.ok() && lower(g.sound).ends_with("mdd_ed9m-enghead.sms"), "ed9m: the exterior script from Wagon ( Sound )");
    if (g.ok() && g.engine && g.engine->aux_libraries.size() >= 2) {
        const auto& brakes = g.engine->aux_libraries[0];
        const auto& usavp = g.engine->aux_libraries[1];
        check(lower(brakes.sound).ends_with("brakes.sms") && brakes.sound_single_wagon && !brakes.sound_external &&
                  std::abs(brakes.sound_position[2] - 9.254f) < 1e-3f && brakes.sound_type == formats::AuxSoundType::wagon,
              "ed9m: Brakes.sms, single wagon, at the cab");
        check(lower(usavp.sound).ends_with("usavp.sms") && usavp.sound_external && !usavp.sound_single_wagon,
              "ed9m: Usavp.sms, external");
    } else {
        check(false, "ed9m: two aux libraries");
    }
    auto script = std::make_shared<formats::SoundScript>(formats::load_sound_script(vfs, *path));
    check(script->ok(), "ed9m cab: the script parses");
    const auto* group = script->select_group(formats::SoundOwner::player_train);
    check(group != nullptr, "ed9m cab: group 7");
    if (!group) return;
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    audio::SoundInstance sound(script, *group, formats::SoundOwner::player_train,
                               [&](const std::string& name) {
                                   auto& clip = clips[name];
                                   if (!clip) clip = test_clip(1000);
                                   return clip;
                               }, 3);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs[SoundVariable::distance] = 0;
    sound.update(0.01f, inputs, sink);
    check(sound.active(), "ed9m cab: active in the cab");
    for (const std::uint32_t code : {16u, 15u}) {
        sink.advance();
        const auto before = sink.voices.size();
        inputs.discrete = std::span(&code, 1);
        sound.update(0.01f, inputs, sink);
        inputs.discrete = {};
        bool started = false;
        for (const auto& [id, voice] : sink.voices)
            if (id > before && voice.playback == audio::VoicePlayback::once) started = true;
        check(started, code == 16 ? "ed9m cab: code 16 plays the controller" : "ed9m cab: code 15 plays the reverser");
    }
}

// The ChS4t's cab script with chs4t.dll's codes (docs/sound.md, "How a stream
// runs its actions"): 67 starts kompr_pant2.wav, 68 releases it with a jump.
void test_content_chs4t_compressor(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto path = core::VirtualPath::parse("TRAINS/TRAINSET/ev_CHS4t-Alias/Sound/ev_CHS4t-cab.sms");
    if (!path || !vfs.exists(*path)) {
        std::cout << "chs4t cab: not installed, skipped\n";
        return;
    }
    auto script = std::make_shared<formats::SoundScript>(formats::load_sound_script(vfs, *path));
    const auto* group = script->select_group(formats::SoundOwner::player_train);
    check(script->ok() && group != nullptr, "chs4t cab: the script parses, group 7");
    if (!group) return;
    std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
    audio::SoundInstance sound(script, *group, formats::SoundOwner::player_train,
                               [&](const std::string& name) {
                                   auto& clip = clips[name];
                                   if (!clip) clip = test_clip(1000);
                                   return clip;
                               }, 7);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs[SoundVariable::distance] = 0;
    sound.update(0.05f, inputs, sink);
    const auto compressor = [&](const bool playing_only) {
        std::size_t n = 0;
        for (const auto& [id, voice] : sink.voices) {
            const auto it = std::find_if(clips.begin(), clips.end(), [&](const auto& c) { return c.second == voice.clip; });
            if (it == clips.end() || it->first.find("kompr_pant2") == std::string::npos) continue;
            if (!playing_only || sink.playing(id)) ++n;
        }
        return n;
    };
    const auto step = [&](std::initializer_list<std::uint32_t> codes) {
        const std::vector<std::uint32_t> list(codes);
        inputs.discrete = std::span(list.data(), list.size());
        sound.update(0.05f, inputs, sink);
        inputs.discrete = {};
    };
    // Below 7 atm: 67 every step, the compressor loops on.
    for (int i = 0; i < 20; ++i) step({67});
    check(compressor(false) == 1 && compressor(true) == 1, "chs4t: below 7 atm one compressor loop, not restarted");
    // Above 7 atm: 67 and 68 every step, silence as in RTS.
    for (int i = 0; i < 20; ++i) {
        step({67, 68});
        check(compressor(true) == 0, "chs4t: 67 + 68 in one step leave nothing playing");
    }
}

// The 2ЭС4К's typhon in the cab (mdd_2ES4k-Alias xES4k-cab.sms: 8 HaltPlayback
// and StartLoopRelease of Tifon.wav, 9 ReleaseLoopReleaseWithJump; 8 and 9
// come as the horn, on Space, goes on and off). Tifon.wav's
// smpl loop is frames 5904-23183 of 93292, then 1.46 s of horn and its
// decay. Held past its attack and let go, it goes on from the loop's end
// (testers 2026-12-20: it cut off, the jump landing in the file's last half
// second, 13-20 dB under the horn).
void test_content_2es4k_horn(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto path = core::VirtualPath::parse("TRAINS/TRAINSET/mdd_2ES4k-Alias/Sound/xES4k-cab.sms");
    if (!path || !vfs.exists(*path)) {
        std::cout << "2es4k cab: not installed, skipped\n";
        return;
    }
    auto script = std::make_shared<formats::SoundScript>(formats::load_sound_script(vfs, *path));
    const auto* group = script->select_group(formats::SoundOwner::player_train);
    check(script->ok() && group != nullptr, "2es4k cab: the script parses");
    if (!group) return;
    std::shared_ptr<const audio::AudioClip> horn;
    audio::SoundInstance sound(script, *group, formats::SoundOwner::player_train,
                               [&](const std::string& name) -> std::shared_ptr<const audio::AudioClip> {
                                   if (core::fold_case(name) != "tifon.wav") return test_clip(1000);
                                   if (!horn) {
                                       const auto file = audio::find_sound_file(vfs, *path, name);
                                       horn = file ? audio::load_clip(vfs, *file) : nullptr;
                                   }
                                   return horn;
                               }, 7);
    RecordingSink sink;
    audio::SoundInputs inputs;
    inputs.camera = audio::SoundCamera::cab;
    inputs.at_listener = true;
    inputs[SoundVariable::distance] = 0;
    const auto send = [&](const std::uint32_t code) {
        inputs.discrete = std::span(&code, 1);
        sound.update(0.05f, inputs, sink);
        inputs.discrete = {};
    };
    sound.update(0.05f, inputs, sink);
    send(8);
    check(horn && horn->frames == 93292 && horn->loop_start == 5904 && horn->loop_end == 23184,
          "2es4k: Tifon.wav, its smpl loop 5904-23183 of 93292 frames");
    if (!horn) return;
    std::optional<audio::VoiceId> id;
    for (const auto& [v, voice] : sink.voices)
        if (voice.clip == horn && sink.playing(v)) id = v;
    check(id && sink.voices[*id].playback == audio::VoicePlayback::loop_region, "2es4k: the horn loops its region while held");
    if (!id) return;
    sink.cursors[*id] = 15000; // in the loop
    send(9);
    check(sink.seeks.contains(*id) && sink.seeks[*id] == horn->loop_end && sink.voices[*id].released,
          "2es4k: let go, the horn goes on from its loop's end to the end of the file");
}

// The VL80s cab's 3СЛ2М (mdd_VL80-Alias vl80s-cabr.sms, "Р А Б О Т А
// 3 С Л 2 М"): sl2m.wav loops from Speed_Inc_Past 1.38, its stream at
// Sources ( 2 10 11 ) the group lacks (it plays at its own volume). RTS
// gives the speed without its sign (0x44AB7C: fabs of the wagon's), so a
// turned section or running back hears it too; openRTS's view passes the
// same since 2026-11-15. A speed below 0 starts nothing.
void test_content_3sl2m(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    const auto path = core::VirtualPath::parse("TRAINS/TRAINSET/mdd_VL80-Alias/Sound/vl80s-cabr.sms");
    if (!path || !vfs.exists(*path)) {
        std::cout << "vl80s cab: not installed, skipped\n";
        return;
    }
    auto script = std::make_shared<formats::SoundScript>(formats::load_sound_script(vfs, *path));
    const auto* group = script->select_group(formats::SoundOwner::player_train);
    check(script->ok() && group != nullptr, "vl80s cab: the script parses");
    if (!group) return;
    for (const auto& stream : group->streams) {
        if (stream.sources.size() != 2 || stream.sources[0] != 10 || !stream.volume_curve) continue;
        std::printf("  a stream at sources 10 11: volume %.2f, curve", stream.volume);
        for (const auto& [x, y] : stream.volume_curve->points) std::printf(" (%.2f %.2f)", x, y);
        std::printf("\n");
    }
    const auto run = [&](const float speed) {
        std::map<std::string, std::shared_ptr<const audio::AudioClip>> clips;
        audio::SoundInstance sound(script, *group, formats::SoundOwner::player_train,
                                   [&](const std::string& name) {
                                       auto& clip = clips[name];
                                       if (!clip) clip = test_clip(1000);
                                       return clip;
                                   }, 7);
        RecordingSink sink;
        audio::SoundInputs inputs;
        inputs.camera = audio::SoundCamera::cab;
        inputs.at_listener = true;
        inputs[SoundVariable::distance] = 0;
        inputs[SoundVariable::speed] = 0;
        sound.update(0.05f, inputs, sink);
        for (int i = 0; i < 40; ++i) {
            inputs[SoundVariable::speed] = speed * static_cast<float>(i + 1) / 40.0f;
            sound.update(0.05f, inputs, sink);
        }
        float loudest = -1.0f;
        for (const auto& [id, voice] : sink.voices) {
            const auto it = std::find_if(clips.begin(), clips.end(), [&](const auto& c) { return c.second == voice.clip; });
            if (it == clips.end() || core::fold_case(it->first).find("sl2m.wav") == std::string::npos || !sink.playing(id)) continue;
            loudest = (std::max)(loudest, voice.volume);
        }
        return loudest;
    };
    const float ahead = run(5.0f);
    std::printf("  3СЛ2М at 5 m/s: volume %.2f; at -5 m/s: %.2f\n", ahead, run(-5.0f));
    check(ahead > 0.1f, "vl80s cab: the 3СЛ2М loops at 5 m/s, heard");
    check(run(-5.0f) < 0.0f, "vl80s cab: a speed below 0 starts it not (why the view gives it without its sign)");
}

} // namespace

// openRTS's own sounds: the Doppler factor, and the echo that the voices
// placed in space get (the cab's own, heard at the listener, none).
void test_doppler_and_echo() {
    check(near(audio::doppler_pitch(0.0f), 1.0f), "no Doppler shift standing");
    check(audio::doppler_pitch(-30.0f) > 1.08f && audio::doppler_pitch(30.0f) < 0.93f, "coming higher, going lower");
    check(near(audio::doppler_pitch(-1000.0f), audio::doppler_pitch(-90.0f)), "the speed is held within 90 m/s");

    // The dead zone: nothing below 1 m/s, as it is from 3 m/s, and smooth
    // between (no step at its edges: the pitch would jump there).
    check(audio::doppler_dead_zone(0.0f) == 0.0f && audio::doppler_dead_zone(0.9f) == 0.0f && audio::doppler_dead_zone(-0.9f) == 0.0f,
          "below 1 m/s no shift");
    check(near(audio::doppler_dead_zone(3.0f), 3.0f) && near(audio::doppler_dead_zone(-12.0f), -12.0f), "from 3 m/s the speed as it is");
    {
        float last = 0.0f;
        bool smooth = true;
        for (int k = 0; k <= 4000; ++k) {
            const float v = static_cast<float>(k) * 0.001f;
            const float out = audio::doppler_dead_zone(v);
            if (out < last - 1e-6f || out - last > 0.003f || std::abs(audio::doppler_dead_zone(-v) + out) > 1e-6f) smooth = false;
            last = out;
        }
        check(smooth, "the dead zone grows smoothly with the speed, both ways alike");
    }

    // The shift from the simulation's velocities (testers 2026-12-19: a
    // camera riding with the train heard its sounds waver, and a frame's
    // noise was heard as a Doppler shift).
    {
        constexpr std::uint32_t r = 22050;
        auto hum = std::make_shared<audio::AudioClip>();
        hum->channels = 1;
        hum->sample_rate = r;
        hum->frames = r;
        hum->samples.assign(r, 0.25f);
        audio::AudioEngine engine({.device = false, .channels = 2, .sample_rate = r});
        engine.set_doppler(true);
        std::vector<float> mix(2 * r);
        // A frame: the output's clock on by `frames` samples, then the voice set.
        const auto factor_after = [&](audio::VoiceId voice, const glm::vec3& at, const std::uint32_t frames = 22050 / 30) {
            engine.render(mix.data(), frames);
            engine.set(voice, 1.0f, 1.0f, at);
            return engine.doppler_of(voice);
        };
        const glm::vec3 train{0.0f, 0.0f, 25.0f}; // 25 m/s along +z (90 km/h)
        // A man standing at the track's side, a car coming at him: at once
        // its own shift (no glide up from none), higher.
        engine.set_listener({10, 0, 0}, {0, 0, 1});
        const auto coming = engine.play(hum, audio::VoicePlayback::loop, audio::VoiceSpace::positional);
        engine.set_velocity(coming, train);
        const float before = factor_after(coming, {0, 0, -200});
        check(near(before, audio::doppler_pitch(-25.0f * 200.0f / std::sqrt(200.0f * 200.0f + 100.0f)), 1e-3f),
              "a train coming: its shift at once, from its velocity");
        // Past him: lower; abreast: none (its velocity across the line).
        float past = 1.0f;
        for (int k = 0; k < 20; ++k) past = factor_after(coming, {0, 0, 200});
        check(past < 0.94f && before > 1.06f, "coming higher, going lower");
        float abreast = 0.0f;
        for (int k = 0; k < 20; ++k) abreast = factor_after(coming, {0, 0, 0});
        check(near(abreast, 1.0f, 1e-4f), "abreast: no shift");
        // The camera riding with the train (the view following it, F3): the
        // train's sounds have none, however the camera sways about it.
        engine.set_listener({3, 2, -20}, {0, 0, 1}, train);
        float riding_min = 2.0f, riding_max = 0.0f;
        for (int k = 0; k < 60; ++k) {
            const float sway = 0.4f * std::sin(static_cast<float>(k) * 1.7f);
            engine.set_listener({3.0f + sway, 2.0f, -20.0f + 0.833f * k}, {0, 0, 1}, train);
            const float f = factor_after(coming, {0.0f, 0.0f, 0.833f * k});
            riding_min = (std::min)(riding_min, f);
            riding_max = (std::max)(riding_max, f);
        }
        check(near(riding_min, 1.0f, 1e-5f) && near(riding_max, 1.0f, 1e-5f), "a camera riding with the train: its sounds steady");
        // In a curve the cars' headings differ by a few degrees: the
        // velocities' difference along the line is within the dead zone.
        {
            const float turn = glm::radians(4.0f);
            const glm::vec3 next{25.0f * std::sin(turn), 0.0f, 25.0f * std::cos(turn)};
            engine.set_velocity(coming, next);
            float curve = 0.0f;
            for (int k = 0; k < 20; ++k) curve = factor_after(coming, {-1.0f, 0.0f, 15.0f});
            check(near(curve, 1.0f, 1e-4f), "a curve's angle between the cars: no shift");
            engine.set_velocity(coming, train);
        }
        // An oncoming train heard from a cab at 25 m/s: both speeds count.
        engine.set_listener({0, 0, 0}, {0, 0, 1}, train);
        const auto oncoming = engine.play(hum, audio::VoicePlayback::loop, audio::VoiceSpace::positional);
        engine.set_velocity(oncoming, -train);
        const float meeting = factor_after(oncoming, {4, 0, 300});
        check(meeting > audio::doppler_pitch(-40.0f) && meeting < audio::doppler_pitch(-50.0f) * 1.001f, "an oncoming train: both speeds");
        // The same velocities, however often and how irregularly set: the
        // same shift (a frame's time does not count).
        engine.set_listener({10, 0, 0}, {0, 0, 1});
        const auto a = engine.play(hum, audio::VoicePlayback::loop, audio::VoiceSpace::positional);
        engine.set_velocity(a, train);
        float steady = 0.0f;
        for (int k = 0; k < 40; ++k) steady = factor_after(a, {0, 0, -100}, k % 3 == 0 ? r / 240 : k % 3 == 1 ? r / 15 : 0);
        check(near(steady, audio::doppler_pitch(-25.0f * 100.0f / std::sqrt(100.0f * 100.0f + 100.0f)), 1e-5f),
              "the frames' times change nothing");
        // A camera switched (off the train to a man standing): the shift
        // goes to its new value at once, without a glide.
        engine.set_listener({10, 0, -100}, {0, 0, 1}, train);
        factor_after(a, {0, 0, -60});
        engine.set_listener({10, 0, -100}, {0, 0, 1});
        const float switched = factor_after(a, {0, 0, -60});
        check(near(switched, audio::doppler_pitch(25.0f * 40.0f / std::sqrt(40.0f * 40.0f + 100.0f)), 1e-3f),
              "a camera switched: the shift at once");
        // Off: none.
        engine.set_doppler(false);
        check(factor_after(a, {0, 0, -60}) == 1.0f, "the Doppler effect off: none");
        engine.render(mix.data(), r / 10);
    }

    constexpr std::uint32_t rate = 22050;
    auto burst = std::make_shared<audio::AudioClip>();
    burst->channels = 1;
    burst->sample_rate = rate;
    burst->frames = rate / 20; // 50 ms
    for (std::uint64_t i = 0; i < burst->frames; ++i)
        burst->samples.push_back(0.5f * static_cast<float>(std::sin(2.0 * 3.14159265 * 300.0 * static_cast<double>(i) / rate)));
    // The energy in the half second after the burst.
    const auto tail = [&](const float echo, const audio::VoiceSpace space) {
        audio::AudioEngine engine({.device = false, .channels = 2, .sample_rate = rate});
        engine.set_listener({0, 0, 0}, {0, 0, 1});
        engine.set_echo(echo);
        std::vector<float> mix(2 * rate);
        engine.render(mix.data(), rate); // the echo eased in
        const auto voice = engine.play(burst, audio::VoicePlayback::once, space);
        engine.set(voice, 1.0f, 1.0f, {0, 0, 5});
        engine.render(mix.data(), rate / 10);
        engine.render(mix.data(), rate / 2);
        double sum = 0.0;
        for (const float v : std::span(mix.data(), rate)) sum += static_cast<double>(v) * v;
        return sum;
    };
    const double dry = tail(0.0f, audio::VoiceSpace::panned);
    const double tunnel = tail(1.0f, audio::VoiceSpace::panned);
    const double cab = tail(1.0f, audio::VoiceSpace::flat);
    check(dry < 1e-6, "no echo: silence after the burst");
    check(tunnel > 0.5, "in a tunnel the burst rings on");
    check(cab < 1e-6, "the cab's own sounds get no echo");
    // A device with more than two channels: the stereo mix spread over them
    // (test_engine), the echo with it: each pair as loud as the two
    // channels of a stereo device.
    {
        audio::AudioEngine engine({.device = false, .channels = 8, .sample_rate = rate});
        engine.set_listener({0, 0, 0}, {0, 0, 1});
        engine.set_echo(1.0f);
        std::vector<float> mix(8 * rate);
        engine.render(mix.data(), rate);
        const auto voice = engine.play(burst, audio::VoicePlayback::once, audio::VoiceSpace::panned);
        engine.set(voice, 1.0f, 1.0f, {0, 0, 5});
        engine.render(mix.data(), rate / 10);
        engine.render(mix.data(), rate / 2);
        double front = 0.0, back = 0.0, side = 0.0;
        for (std::size_t i = 0; i < std::size_t{8} * (rate / 2); ++i) {
            const double square = static_cast<double>(mix[i]) * mix[i];
            if (i % 8 < 2) front += square;
            else if (i % 8 == 4 || i % 8 == 5) back += square;
            else if (i % 8 > 5) side += square;
        }
        std::cout << "  echo, eight channels: the front pair " << front << ", the back " << back << ", the side " << side << " (stereo "
                  << tunnel << ")\n";
        check(std::abs(front / tunnel - 1.0) < 0.02 && near(back, front, 1e-9) && near(side, front, 1e-9),
              "eight channels: the echo in each pair as on a stereo device");
    }
}

// The voice chat's sound (audio/voice.hpp, 2026-12-06): Opus both ways, the
// radio, and a talk's stream in the offline mixer.
void test_voice() {
    using audio::voice_frame;
    audio::VoiceEncoder encoder;
    audio::VoiceDecoder decoder;
    check(encoder.ok() && decoder.ok(), "Opus encoder and decoder");
    std::vector<float> in(voice_frame), out(voice_frame);
    double in_energy = 0.0, out_energy = 0.0;
    std::size_t largest = 0;
    for (int frame = 0; frame < 25; ++frame) {
        for (std::size_t i = 0; i < voice_frame; ++i) {
            const double t = static_cast<double>(frame * voice_frame + i) / audio::voice_rate;
            in[i] = static_cast<float>(0.3 * std::sin(2.0 * 3.14159265 * 440.0 * t));
        }
        const auto opus = encoder.encode(in.data());
        largest = std::max(largest, opus.size());
        check(!opus.empty(), "a frame encodes");
        check(decoder.decode(opus, out.data()), "a frame decodes");
        if (frame < 5) continue; // the codec's start
        for (std::size_t i = 0; i < voice_frame; ++i) {
            in_energy += in[i] * in[i];
            out_energy += out[i] * out[i];
        }
    }
    check(largest > 0 && largest < 200, "about 24 kbit/s: a frame well below 200 bytes");
    check(out_energy > in_energy * 0.5 && out_energy < in_energy * 1.5, "the tone comes back about as loud");
    decoder.conceal(nullptr, out.data());
    check(std::all_of(out.begin(), out.end(), [](const float v) { return std::isfinite(v) && std::abs(v) <= 1.5f; }), "a lost frame made up");
    check(!decoder.decode({}, out.data()), "nothing: no frame");

    // The radio: hiss grows as the signal weakens; off, the voice as it is.
    const auto hiss = [](const float signal) {
        audio::RadioVoice radio(5);
        std::vector<float> quiet(voice_frame * 10, 0.0f);
        for (std::size_t at = 0; at < quiet.size(); at += voice_frame) radio.process(quiet.data() + at, voice_frame, signal, true);
        double e = 0.0;
        for (const float v : quiet) e += v * v;
        return std::sqrt(e / static_cast<double>(quiet.size()));
    };
    check(hiss(1.0f) < 0.01 && hiss(0.0f) > hiss(1.0f) * 4.0, "the hiss grows towards the reach");
    {
        // The 8 kHz step: a 6 kHz tone folds back to 2 kHz (8 - 6), as a
        // line of 8 kHz gives it; its own 6 kHz all but gone.
        audio::RadioVoice radio(5);
        std::vector<float> tone(voice_frame * 25);
        for (std::size_t i = 0; i < tone.size(); ++i)
            tone[i] = 0.3f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 6000.0 * static_cast<double>(i) / audio::voice_rate));
        for (std::size_t at = 0; at < tone.size(); at += voice_frame) radio.process(tone.data() + at, voice_frame, 1.0f, true);
        // The amplitude at a frequency over the last 400 ms (Goertzel).
        const auto at_frequency = [&](const double hz) {
            const std::size_t from = voice_frame * 5, n = tone.size() - from;
            const double k = 2.0 * std::cos(2.0 * std::numbers::pi * hz / audio::voice_rate);
            double s1 = 0.0, s2 = 0.0;
            for (std::size_t i = from; i < tone.size(); ++i) {
                const double s0 = tone[i] + k * s1 - s2;
                s2 = s1;
                s1 = s0;
            }
            return 2.0 * std::sqrt(std::max(0.0, s1 * s1 + s2 * s2 - k * s1 * s2)) / static_cast<double>(n);
        };
        const double folded = at_frequency(2000.0), left = at_frequency(6000.0);
        std::cout << "radio's 8 kHz step: 6 kHz in 0.3, out at 2 kHz " << folded << ", at 6 kHz " << left << '\n';
        check(folded > 0.02 && folded > left * 10.0, "the radio's 8 kHz step: 6 kHz folds back to 2 kHz");
    }
    audio::RadioVoice plain(5);
    std::vector<float> same = in;
    plain.process(same.data(), same.size(), 0.0f, false);
    check(same == in, "radio off: the voice as it is");
    {
        // A voice not through the radio as loud as the radio's near: a soft
        // 1 kHz tone through both, the last 400 ms.
        std::vector<float> tone(voice_frame * 25);
        for (std::size_t i = 0; i < tone.size(); ++i)
            tone[i] = 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(i) / audio::voice_rate));
        auto radioed = tone, plained = tone;
        audio::RadioVoice near_radio(5);
        for (std::size_t at = 0; at < tone.size(); at += voice_frame) {
            near_radio.process(radioed.data() + at, voice_frame, 1.0f, true);
            audio::plain_voice(plained.data() + at, voice_frame);
        }
        const auto rms = [&](const std::vector<float>& v) {
            double e = 0.0;
            for (std::size_t i = voice_frame * 5; i < v.size(); ++i) e += v[i] * v[i];
            return std::sqrt(e / static_cast<double>(v.size() - voice_frame * 5));
        };
        std::cout << "a soft 1 kHz tone: in " << rms(tone) << ", the radio near " << rms(radioed) << ", plain " << rms(plained) << '\n';
        check(rms(plained) > rms(radioed) * 0.7 && rms(plained) < rms(radioed) * 1.4, "a voice heard directly as loud as the radio's near");
        check(rms(plained) > rms(tone) * 1.5, "a voice heard directly louder than the microphone's own");
    }
    const auto tail = plain.squelch_tail(0.5f);
    check(tail.size() == audio::voice_rate * 13 / 100 && audio::voice_peak(tail.data(), tail.size()) > 0.01f, "the squelch's burst");

    // A stream: silent till primed, then the samples, then dry again.
    audio::AudioEngine engine({.device = false, .channels = 1, .sample_rate = 48000});
    const auto stream = engine.open_stream(audio::voice_rate, voice_frame * 3);
    check(stream != 0, "a stream opens");
    std::vector<float> ones(voice_frame, 0.5f), mixed(voice_frame);
    check(engine.push_stream(stream, ones.data(), ones.size()), "samples pushed");
    engine.render(mixed.data(), mixed.size());
    check(audio::voice_peak(mixed.data(), mixed.size()) == 0.0f, "not primed: silence");
    for (int i = 0; i < 3; ++i) engine.push_stream(stream, ones.data(), ones.size());
    engine.render(mixed.data(), mixed.size());
    check(audio::voice_peak(mixed.data(), mixed.size()) > 0.4f, "primed: it plays");
    check(engine.stream_queued(stream) == voice_frame * 3, "a frame taken from the stream");
    engine.set_stream_volume(stream, 0.5f);
    engine.render(mixed.data(), mixed.size());
    check(std::abs(audio::voice_peak(mixed.data(), mixed.size()) - 0.25f) < 0.03f, "its volume");
    engine.end_stream(stream, true);
    for (int i = 0; i < 3; ++i) engine.render(mixed.data(), mixed.size());
    check(engine.stream_queued(stream) == 0, "played out");
    // (the mixer's own chunks may hold the last samples one render more)
    engine.render(mixed.data(), mixed.size());
    check(audio::voice_peak(mixed.data(), mixed.size()) == 0.0f, "then silence");
    engine.close_stream(stream);
    check(engine.stream_queued(stream) == 0 && !engine.push_stream(stream, ones.data(), ones.size()), "closed");
    (void)audio::Microphone::devices(); // lists, whatever the computer has
}

int main(int argc, char** argv) {
    if (argc > 1) {
        test_content_ed9m_cab(argv[1]);
        test_content_chs4t_compressor(argv[1]);
        test_content_2es4k_horn(argv[1]);
        test_content_3sl2m(argv[1]);
        if (failures == 0) std::cout << "sound content: all checks passed\n";
        return failures == 0 ? 0 : 1;
    }
    test_parsing();
    test_station_runner();
    test_ambient_runner();
    test_radio_switch();
    test_default_distances();
    test_crossed_distances();
    test_loop_phase();
    test_attack_offsets();
    test_sync();
    test_one_shot_fade();
    test_day_night();
    test_cab_round_trip();
    test_pairs_queued_in_cab();
    test_variables_followed_in_cab();
    test_held_whistle();
    test_region_round_trip();
    test_speed_on_the_move();
    test_couplings_heard();
    test_set_stream_volume_replaces();
    test_past_codes();
    test_world_fade();
    test_trigger_pairs();
    test_stream_rules();
    test_jump_long_release();
    test_jump_tapped();
    test_rooms();
    test_sources_and_window();
    test_decoding();
    test_wav_kinds();
    test_announcer();
    test_engine();
    test_mixer();
    test_doppler_and_echo();
    test_voice();
    if (failures == 0) std::cout << "sound: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
