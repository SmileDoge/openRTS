// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include "coupler_sounds.hpp"

#include <algorithm>
#include <iostream>

#include <glm/geometric.hpp>

#include <openrts/assets/model_loader.hpp>
#include <openrts/formats/sound.hpp>

#include "ui_text.hpp"
#include "viewer_state.hpp"

namespace openrts::viewer {
namespace {

// Heard within this (m).
constexpr float hearing_range = 400.0f;
// At most this many jerks sound at once (a train pulled out jerks joint
// after joint); a new one farther than all of them is left out.
constexpr std::size_t most_voices = 8;
// A jerk's clip is let go after this (s).
constexpr float voice_life = 4.0f;

const core::VirtualPath& script_path() {
    static const auto path = *core::VirtualPath::parse("SOUND/OPENRTS/COUPLER/coupler.sms");
    return path;
}

} // namespace

const char* default_coupler_script() noexcept {
    // The jerk once, louder the faster the joint opened (0.05 m/s the
    // least heard, as the simulation's coupler_jerk_least).
    return R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    ScalabiltyGroup ( 0
        Activation ( ExternalCam ( ) CabCam ( ) PassengerCam ( ) Distance ( 400 ) )
        Deactivation ( Distance ( 420 ) )
        Volume ( 1.0 )
        Streams ( 1
            Stream (
                Priority ( 5 )
                Triggers ( 2
                    Discrete_Trigger ( 1 PlayOneShot ( 1 File ( "coupler_jerk.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                    Discrete_Trigger ( 2 PlayOneShot ( 1 File ( "coupler_bump.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                )
                VolumeCurve ( SpeedControlled CurvePoints ( 4 0 0 0.05 0.25 0.3 0.7 1.0 1.0 ) Granularity ( 0.01 ) )
            )
        )
    )
)
)";
}

std::optional<core::VirtualPath> coupler_clip(const core::Vfs& vfs, const core::VirtualPath& script, const std::string_view name) {
    if (const auto file = audio::find_sound_file(vfs, script, name)) return file;
    if (name == "coupler_bump.wav") return coupler_clip(vfs, script, "coupler_jerk.wav");
    if (name == "coupler_jerk.wav") return audio::find_sound_file(vfs, script, "x_couple_auto1.wav");
    return std::nullopt;
}

bool couplers_have_sound(const core::Vfs& vfs) {
    return assets::exists(vfs, script_path()) || coupler_clip(vfs, script_path(), "coupler_jerk.wav").has_value();
}

CouplerSounds::CouplerSounds(std::shared_ptr<const core::Vfs> vfs) : vfs_(std::move(vfs)), bank_(vfs_) {}

CouplerSounds::~CouplerSounds() = default;

void CouplerSounds::load() {
    loaded_ = true;
    path_ = script_path();
    if (assets::exists(*vfs_, path_)) {
        auto script = std::make_shared<formats::SoundScript>(formats::load_sound_script(*vfs_, path_));
        if (script->ok()) script_ = std::move(script);
        else std::cout << trf("couplers' jerk sound %s: %s", path_.str().c_str(), script->error.c_str()) << std::endl;
    }
    if (!script_) script_ = std::make_shared<formats::SoundScript>(formats::parse_sound_script(default_coupler_script()));
    const bool clips = audio::find_sound_file(*vfs_, path_, "coupler_jerk.wav").has_value();
    const auto* said = clips ? tr("couplers' jerks: openRTS's sound (SOUND/OPENRTS/COUPLER)")
        : couplers_have_sound(*vfs_) ? tr("couplers' jerks: the content's x_couple_auto1.wav (no SOUND/OPENRTS/COUPLER/coupler_jerk.wav of a mod's)")
                                     : tr("couplers' jerks: no SOUND/OPENRTS/COUPLER/coupler_jerk.wav in the content (a mod's), silent");
    std::cout << said << std::endl;
}

void CouplerSounds::update(const float elapsed, const std::vector<CouplerJerkSound>& jerks, const glm::vec3& listener, audio::VoiceSink* sink,
                           const float gain) {
    if (!sink || !sound_extras().coupler_jerks) {
        if (sink) stop(*sink);
        voices_.clear();
        return;
    }
    if (!loaded_ && !jerks.empty()) load();
    for (const auto& jerk : jerks) {
        const float distance = glm::distance(listener, jerk.at);
        if (distance > hearing_range || !script_) continue;
        if (voices_.size() >= most_voices) {
            // The farthest goes for a nearer one.
            auto farthest = std::max_element(voices_.begin(), voices_.end(), [&](const Voice& a, const Voice& b) {
                return glm::distance(listener, a.at) < glm::distance(listener, b.at);
            });
            if (glm::distance(listener, farthest->at) <= distance) continue;
            if (farthest->sound) farthest->sound->stop(*sink);
            voices_.erase(farthest);
        }
        const auto* group = script_->select_group(formats::SoundOwner::world);
        if (!group) continue;
        auto lookup = [this](const std::string& name) -> std::shared_ptr<const audio::AudioClip> {
            const auto file = coupler_clip(*vfs_, path_, name);
            return file ? bank_.get(*file) : nullptr;
        };
        Voice voice;
        voice.sound = std::make_unique<audio::SoundInstance>(script_, *group, formats::SoundOwner::world, std::move(lookup), seed_++ * 2654435761u);
        voice.at = jerk.at;
        voice.speed = jerk.speed;
        voice.bump = jerk.bump;
        voices_.push_back(std::move(voice));
    }
    for (auto it = voices_.begin(); it != voices_.end();) {
        it->age += elapsed;
        if (it->age > voice_life) {
            it->sound->stop(*sink);
            it = voices_.erase(it);
            continue;
        }
        audio::SoundInputs inputs{.camera = audio::SoundCamera::external, .position = it->at};
        inputs.gain = gain;
        inputs[formats::SoundVariable::distance] = glm::distance(listener, it->at);
        inputs[formats::SoundVariable::speed] = it->speed;
        inputs.fades_with_distance = true;
        static constexpr std::uint32_t jerked[] = {coupler_jerk_trigger}, bumped[] = {coupler_bump_trigger};
        if (!it->started) inputs.discrete = it->bump ? bumped : jerked;
        it->started = true;
        it->sound->update(elapsed, inputs, *sink);
        ++it;
    }
}

void CouplerSounds::stop(audio::VoiceSink& sink) {
    for (auto& voice : voices_)
        if (voice.sound) voice.sound->stop(sink);
    voices_.clear();
}

} // namespace openrts::viewer
