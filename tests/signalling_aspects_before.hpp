// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// What a signal showed before the aspect table (signalling/data/cis/aspects.json5): the interlocking's own code
// of master f56a29fa, kept word for word while the two are compared (signalling_aspects_test.cpp). Not to be
// changed with the table: it says what the table's first version must give.

#include <openrts/signalling/infrastructure.hpp>
#include <openrts/signalling/state.hpp>

#include <algorithm>
#include <string>
#include <string_view>

namespace before {

using namespace openrts::signalling;

struct Signals {
    const Infrastructure& in;
    const State& st;

    [[nodiscard]] bool occupied(SectionId id) const { return st.sections[ix(id)].occupancy != Occupancy::free; }

    // The aspect with the lunar white beside it: a departure onto the wrong track (a red stays red).
    [[nodiscard]] static constexpr Aspect with_white(const Aspect a) noexcept {
        switch (a) {
        case Aspect::yellow:
        case Aspect::yellow_flashing: return Aspect::yellow_white;
        case Aspect::green: return Aspect::green_white;
        case Aspect::two_yellow: return Aspect::two_yellow_white;
        case Aspect::two_yellow_flashing: return Aspect::two_yellow_flashing_white;
        default: return a;
        }
    }

    [[nodiscard]] bool by_cab_signal(const Route& r) const { return leaves_by_cab_signal(in, r); }

    // The block past a block signal, up to the next one a block ends at.
    bool block_free(const Signal& s) const {
        return !s.block.empty() && std::none_of(s.block.begin(), s.block.end(), [&](const SectionId sec) { return occupied(sec); });
    }

    bool permits(SignalId id) const {
        if (id == SignalId::none) return true;
        const auto& s = in.at(id);
        const auto& ss = st.signals[ix(id)];
        if (ss.fault == LampFault::permissive && !s.als_only) return false;
        if (s.kind == SignalKind::block) {
            if (s.stretch == StretchId::none) return false;
            const auto& t = st.stretches[ix(s.stretch)][s.stretch_track];
            // (Rules 27, after the table: a semi-automatic block's distant signals burn both ways.)
            if (!in.at(s.stretch).tracks[s.stretch_track].semi_automatic && (t.dir != s.dir || t.changing_until != 0)) return false;
            return block_free(s);
        }
        const auto* inst = st.from_signal(in, id);
        return inst && inst->signal_open && in.at(inst->route).kind == RouteKind::train;
    }

    // May a train go on past the route's end? Not from a reception onto a track with no signal for trains at its
    // far end (RouteSearch::open_ends): it stops at a shunting signal or a buffer there.
    bool goes_on(const Route& r) const {
        return r.block_signal == SignalId::none ? r.cls != RouteClass::reception : permits(r.block_signal);
    }

    // A station track that is not a main one: its number is not a Roman numeral ("3", "4А"; main: "I", "IIА").
    static bool side_track(const Section& sec) {
        return !sec.track.empty() && sec.track.find_first_of("IVX") != 0;
    }

    // The signal is open for a train with two yellows: it is passed at a reduced speed, and the signal
    // before it says so with its yellow flashing (РУ-56-2018, p. 13).
    bool reduced(SignalId id) const {
        if (id == SignalId::none) return false;
        const auto& s = in.at(id);
        if (s.kind == SignalKind::block || s.kind == SignalKind::shunt) return false;
        const auto* inst = st.from_signal(in, id);
        if (!inst || !inst->signal_open || inst->lit) return false;
        // An exit signal of a side track has no second yellow (two_yellows).
        const auto& r = in.at(inst->route);
        return two_yellows(in, r) || (r.three_yellows && !goes_on(r));
    }

    static std::size_t lens_count(const Signal& s, const std::string_view lens) {
        std::size_t n = 0;
        for (auto at = s.lenses.find(lens); at != std::string::npos; at = s.lenses.find(lens, at + lens.size())) ++n;
        return n;
    }

    // A departure onto the wrong track: of a stretch with two tracks or more (a single track has none).
    static bool leaves_wrong_way(const Infrastructure& in, const Route& r) {
        return r.cls == RouteClass::departure && r.wrong_track && r.stretch != StretchId::none && in.at(r.stretch).tracks.size() >= 2;
    }

    // ... where no block signal stands for that way: the train runs there by its cab signal, and the
    // exit signal says so with the lunar white (РУ-56-2018, 3.2.4, p. 7). With masts both ways (a
    // two-way automatic block, p. 24) the exit signal shows its ordinary aspects.
    static bool leaves_by_cab_signal(const Infrastructure& in, const Route& r) {
        if (!leaves_wrong_way(in, r) || r.stretch_track >= in.at(r.stretch).tracks.size()) return false;
        for (const auto id : in.at(r.stretch).tracks[r.stretch_track].signals) {
            const auto& g = in.at(id);
            if (g.kind == SignalKind::block && g.dir == r.end_dir() && !g.als_only && !g.through) return false;
        }
        return true;
    }

    static bool two_yellows(const Infrastructure& in, const Route& r) {
        if (r.kind != RouteKind::train || r.start == SignalId::none) return false;
        const auto& s = in.at(r.start);
        // A mast with lenses for trains and no yellow one never does; one with two yellows and no green has
        // nothing else to open with (rules 19), but for the yellow and the white onto the wrong track.
        const auto yellows = lens_count(s, "Ж"), greens = lens_count(s, "З");
        if (yellows == 0 && greens > 0) return false;
        if (yellows >= 2 && greens == 0 && !leaves_by_cab_signal(in, r)) return true;
        if (!r.diverging) return false;
        return !(r.cls == RouteClass::departure && s.behind != SectionId::none && side_track(in.at(s.behind)));
    }

    // The aspect as the signal's own mast can light it (rules 19). The document's aspects are those of a mast
    // with every lens it speaks of; the routes' authors stand masts with fewer: one of a green alone, one of a
    // yellow with the blue that divides a track, one of a yellow and the white for the wrong track. Such a
    // mast opens with what it has, as the game's own signal does, and never with a light it has not. The white
    // beside the yellow is a departure's alone: a route signal's on such a mast (Немцово's НМ2А onto its track
    // II) is one yellow, and its white is its invitation and the shunting.
    static Aspect on_mast(const Signal& s, const Route& r, const Aspect a, const bool next_open) {
        const auto yellows = lens_count(s, "Ж"), greens = lens_count(s, "З");
        if (yellows > 0 && greens > 0) return a;
        const bool plain = a == Aspect::green || a == Aspect::yellow || a == Aspect::yellow_flashing;
        const bool white = a == Aspect::green_white || a == Aspect::yellow_white;
        if (!plain && !white) return a;
        if (greens > 0) return white ? Aspect::green_white : Aspect::green;
        if (yellows == 0) return a; // its lenses are not known
        if (white) return Aspect::yellow_white;
        if (r.cls == RouteClass::departure && lens_count(s, "С") == 0 && lens_count(s, "Б") > 0) return Aspect::yellow_white;
        return next_open ? Aspect::yellow_flashing : Aspect::yellow;
    }

    static std::string lenses_shown(const Infrastructure& in, const SignalId signal) {
        const auto& s = in.at(signal);
        std::string lenses = s.lenses;
        const std::string yellow = "Ж", red = "К";
        std::size_t has = 0;
        for (auto at = lenses.find(yellow); at != std::string::npos; at = lenses.find(yellow, at + yellow.size())) ++has;
        if (lenses.empty() || has >= 3) return lenses;
        std::size_t needed = 1;
        for (const auto id : in.routes_from(signal)) {
            const auto& r = in.at(id);
            if (r.three_yellows) needed = 3;
            else if (needed < 2 && two_yellows(in, r)) needed = 2;
        }
        const auto at = lenses.find(red);
        for (auto n = std::max<std::size_t>(has, 1); n < needed; ++n) lenses.insert(at == std::string::npos ? lenses.size() : at + red.size(), yellow);
        return lenses;
    }

    Aspect aspect(SignalId id) const {
        const auto& s = in.at(id);
        const auto& ss = st.signals[ix(id)];
        Aspect a = Aspect::red;
        if (s.kind == SignalKind::block) {
            if (s.stretch == StretchId::none || s.through) return Aspect::off;
            const auto& t = st.stretches[ix(s.stretch)][s.stretch_track];
            // Against the stretch's direction its signals are dark.
            if (!in.at(s.stretch).tracks[s.stretch_track].semi_automatic && (t.dir != s.dir || t.changing_until != 0)) return Aspect::off;
            if (!block_free(s) || ss.fault == LampFault::permissive) {
                a = Aspect::red;
            } else if (s.block_next != SignalId::none && !permits(s.block_next)) {
                a = Aspect::yellow;
                // The next one's red lamp has burnt out: the red moves back to this one.
                const auto& next = in.at(s.block_next);
                if (next.kind == SignalKind::block && !next.als_only && st.signals[ix(s.block_next)].fault == LampFault::red) a = Aspect::red;
            } else {
                // Before an entry signal open onto a side track: the yellow flashing (РУ-56-2018, p. 13).
                a = reduced(s.block_next) ? Aspect::yellow_flashing : Aspect::green;
            }
        } else {
            const auto* inst = st.from_signal(in, id);
            if (inst && inst->lit) return Aspect::invitation;
            // Onto a depot's track: green for the route that leads there, its own or one that comes past it, till the
            // move is on the track (rules 21).
            if (s.inward) {
                const bool open = (inst && inst->signal_open) || std::any_of(st.routes.begin(), st.routes.end(), [&](const RouteInstance& i) {
                    const auto& r = in.at(i.route);
                    return r.kind == RouteKind::shunting && !r.beyond_entry && r.next_signal == id && i.opened && !i.invitation &&
                           (i.phase == Phase::open ? i.signal_open : i.phase == Phase::closed_by_train);
                });
                a = open ? Aspect::green : Aspect::red;
                return a == Aspect::red && ss.fault == LampFault::red ? Aspect::off : a;
            }
            if (!inst || !inst->signal_open) {
                a = s.kind == SignalKind::shunt ? Aspect::blue : Aspect::red;
            } else {
                const auto& r = in.at(inst->route);
                if (r.kind == RouteKind::shunting) {
                    a = Aspect::white;
                } else {
                    // РУ-56-2018 (the pages are the document's). Over a switch's minus: two yellows, the
                    // upper one flashing when the next signal is open (p. 13); but an exit signal of a side
                    // track has one yellow and the green for that too (pp. 13, 21). Straight: the yellow,
                    // the green, and the yellow flashing when the next signal is open with two yellows
                    // (p. 13). A departure onto the wrong track, run there by the cab signal: the same
                    // with the lunar white (3.2.4, p. 7; pp. 14, 21, 66). Onto a part of a track up to the
                    // closed signal that divides it: three yellows (docs/native-signalling.md). A mast
                    // without a green or a yellow lens: what it has (on_mast).
                    const bool next_open = goes_on(r);
                    if (r.three_yellows && !next_open) a = Aspect::three_yellow;
                    else if (two_yellows(in, r)) a = next_open ? Aspect::two_yellow_flashing : Aspect::two_yellow;
                    else if (!next_open) a = Aspect::yellow;
                    else a = reduced(r.block_signal) ? Aspect::yellow_flashing : Aspect::green;
                    if (by_cab_signal(r)) a = with_white(a);
                    a = on_mast(s, r, a, next_open);
                }
            }
        }
        if (a == Aspect::red && ss.fault == LampFault::red) return Aspect::off;
        return a;
    }
};

} // namespace before
