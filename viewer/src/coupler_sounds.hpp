// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// openRTS's couplers' jerk (testers 2026-12-13): with openRTS's couplers
// (CouplerModel::openrts, the draft gears at every joint) a joint pulled out
// to the end of its slack jerks (Train's coupler_jerk event, its amount how
// fast the joint opened, m/s), heard at the joint; pushed in to its end it
// bumps (coupler_bump; testers 2026-12-11). RTS has no such sound.
//
// SOUND/OPENRTS/COUPLER/coupler.sms when the content has it, else openRTS's
// own script (default_coupler_script): coupler_jerk.wav once, its discrete
// trigger 1, coupler_bump.wav, trigger 2, its speed the joint's (louder the
// faster). openRTS ships no clips; a mod lays them down
// (MODS_OPENRTS/<mod>/SOUND/OPENRTS/COUPLER). Without them a bump has the
// jerk's, and both the x_couple_auto1.wav of the content's SOUND, which its
// cars play as they start; the cars do not play theirs then
// (audio::SoundInputs::couplings_heard). Off with the sound settings'
// "Couplers jerking" (SoundExtras::coupler_jerks).

#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/vec3.hpp>

#include <openrts/audio/sound_bank.hpp>
#include <openrts/audio/sound_instance.hpp>
#include <openrts/core/vfs.hpp>

namespace openrts::viewer {

// openRTS's own coupler script (without SOUND/OPENRTS/COUPLER/coupler.sms).
[[nodiscard]] const char* default_coupler_script() noexcept;
// Its discrete triggers: a joint jerked, bumped.
inline constexpr std::uint32_t coupler_jerk_trigger = 1;
inline constexpr std::uint32_t coupler_bump_trigger = 2;
// The clip of the script's `name` in the content, or the one in its place.
[[nodiscard]] std::optional<core::VirtualPath> coupler_clip(const core::Vfs& vfs, const core::VirtualPath& script, std::string_view name);
// Whether the content has anything to hear them by.
[[nodiscard]] bool couplers_have_sound(const core::Vfs& vfs);

// A jerk or a bump to be heard: where (the scene's place) and how fast the joint went.
struct CouplerJerkSound {
    glm::vec3 at{};
    float speed{}; // m/s
    bool bump = false;
};

class CouplerSounds {
public:
    explicit CouplerSounds(std::shared_ptr<const core::Vfs> vfs);
    ~CouplerSounds();
    CouplerSounds(const CouplerSounds&) = delete;
    CouplerSounds& operator=(const CouplerSounds&) = delete;

    // Each frame, with the jerks since the last one. `gain` the share of
    // outside sound that gets into the listener's room.
    void update(float elapsed, const std::vector<CouplerJerkSound>& jerks, const glm::vec3& listener, audio::VoiceSink* sink, float gain);
    void stop(audio::VoiceSink& sink);
    // Jerks sounding now.
    [[nodiscard]] std::size_t heard() const noexcept { return voices_.size(); }

private:
    struct Voice {
        std::unique_ptr<audio::SoundInstance> sound;
        glm::vec3 at{};
        float speed{};
        bool bump = false;
        float age{};
        bool started = false;
    };
    void load();

    std::shared_ptr<const core::Vfs> vfs_;
    audio::SoundBank bank_;
    bool loaded_ = false;
    std::shared_ptr<const formats::SoundScript> script_; // none: silent
    core::VirtualPath path_;                             // its clips are looked for from here
    std::vector<Voice> voices_;
    std::uint32_t seed_ = 1;
};

} // namespace openrts::viewer
