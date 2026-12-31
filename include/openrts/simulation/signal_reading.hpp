#pragma once

#include <algorithm>
#include <cstdint>
#include <span>

#include <openrts/formats/signal_config.hpp>
#include <openrts/simulation/signals.hpp>

// What a signal shows, read in one place
// (docs/native-signalling-implementation.md, "Reading a signal"). The lamps
// in the world, the cabs, the КЛУБ and the ЭК, the trains the game drives,
// the maps, the network, the mods and the scripts of the signals before it
// all take it from here and from what SignalSystem gives by it (ahead,
// positions, unit_aspect, unit_next); nobody else takes a head's fields by
// itself (tests/signal_reading_test.cpp looks through the sources for it).
//
// One table answers: every head's state, draw state and speed (SignalHead),
// written by whoever answers for the head (SignalAnswerer): the map's script,
// or openRTS's signalling. A reading is a look into that table: whoever
// answers is not called for it, so it costs the same whoever that is.
namespace openrts::simulation {

// ---- one head ---------------------------------------------------------------

struct SignalReading {
    // The aspect in RTS's numbers as its answerer left it: a script may leave
    // a fraction or a number past 9, and the scripts before it see that.
    float state{};
    // The number of the type's draw state shown, below 0: dark.
    float draw_state = -1.0f;
    float speed = -1.0f; // m/s, -1 none
    SignalAnswerer by = SignalAnswerer::map;

    // The aspect's whole number (whatever it is), and held to RTS's 0..9.
    [[nodiscard]] int number() const noexcept { return static_cast<int>(state); }
    [[nodiscard]] formats::SignalAspect aspect() const noexcept {
        return static_cast<formats::SignalAspect>(std::clamp(number(), 0, 9));
    }
};
[[nodiscard]] inline SignalReading reading_of(const SignalHead& head) noexcept {
    return {.state = head.state, .draw_state = head.draw_state, .speed = head.speed, .by = head.answerer};
}

// The draw state shown (its name, its lights): of several with one number the
// last (head_dark takes the first; no installed route has two). None: a dark
// head, or a number the type has not.
[[nodiscard]] const formats::SignalDrawState* head_picture(const SignalHead& head);
// Whether a light of that picture burns now: a flashing one while the head's
// flash timer is in its lit part.
[[nodiscard]] inline bool lamp_burns(const SignalHead& head, const bool flashing) noexcept {
    return !flashing || !head.type || head.flash_timer < head.type->flash_on;
}
// head_lights() and head_dark() (signals.hpp): the same picture as colours,
// and whether it lights anything.

// ---- a mast -----------------------------------------------------------------

// The head a mark on a map stands for, of those given one by one: the
// strongest aspect of its NORMAL heads; of equals the first that lights
// something (a mast's heads of the other ways show STOP and light nothing).
class StrongestHead {
public:
    void add(const SignalHead& head);
    // Null: no NORMAL head was given.
    [[nodiscard]] const SignalHead* head() const noexcept { return head_; }
    [[nodiscard]] int number() const noexcept { return number_; }

private:
    const SignalHead* head_ = nullptr;
    int number_ = -1;
};

// ---- the scripts of the signals before it -----------------------------------

// What a map's script asks of another signal, or of its own mast's other
// heads: of the heads it means (`takes`, by index) the highest state and the
// lowest. RTS's next_sig_lr, next_sig_mr, dist_multi_sig_mr, this_sig_lr and
// this_sig_mr know nothing more of a neighbour, and a neighbour of openRTS's
// signalling is asked the same way. `value` is what is asked from (the
// answer is not below it, or not above it); false: there is no such head,
// `value` stays.
template <typename Takes>
[[nodiscard]] inline bool highest_state(const std::span<const SignalHead> all, const std::span<const std::uint32_t> heads, const Takes& takes,
                                        float& value) {
    bool any = false;
    for (const auto h : heads) {
        if (!takes(h)) continue;
        any = true;
        value = (std::max)(value, all[h].state);
    }
    return any;
}
template <typename Takes>
[[nodiscard]] inline bool lowest_state(const std::span<const SignalHead> all, const std::span<const std::uint32_t> heads, const Takes& takes,
                                       float& value) {
    bool any = false;
    for (const auto h : heads) {
        if (!takes(h)) continue;
        any = true;
        value = (std::min)(value, all[h].state);
    }
    return any;
}

// ---- the cab ----------------------------------------------------------------

// The aspect number a cab without a КЛУБ gets of the signal it obeys
// (Cabin::Signal.Aspect[0]); 0 when there is none.
[[nodiscard]] inline std::uint32_t cab_aspect(const SignalAhead& ahead) noexcept {
    return ahead.valid ? static_cast<std::uint32_t>(ahead.aspect) : 0u;
}
// The cab signal's light by that number: К, КЖ, Б, Ж, З. None past 7 (no
// code, FAILED).
enum class CabLight : std::uint8_t { none, red, red_yellow, white, yellow, green };
[[nodiscard]] constexpr CabLight cab_light(const std::uint32_t aspect) noexcept {
    if (aspect == 0) return CabLight::red;
    if (aspect == 1) return CabLight::red_yellow;
    if (aspect == 2) return CabLight::white;
    if (aspect <= 5) return CabLight::yellow;
    if (aspect <= 7) return CabLight::green;
    return CabLight::none;
}

} // namespace openrts::simulation
