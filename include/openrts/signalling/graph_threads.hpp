// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// Which trains have a thread on the train graph (ГИД), and from where to
// where (docs/native-signalling-implementation.md, "Which trains have a
// thread"). One rule for a server's line and for the trainer's, whatever the
// train is called and of whatever kind it is (dispatchers among the testers,
// 2027-01-01):
//   - a train that has been on a stretch at least once, one that came from it
//     or went out to it. Its thread begins with the departure it went out
//     with, not with the stand before, and goes on to its end;
//   - a train a dispatcher has written «Формирование» of
//     (GraphEvent::formed), from that moment. Until it sets out onto a
//     stretch its thread is the station's own affair: it is seen where the
//     station is opened into its tracks.
// «Расформирование» (broken_up) ends the thread: the consist is a shunting
// one again until it goes onto a stretch or is formed anew. The rest, a
// shunting unit at its work and a consist that waits, have none.
// Here too: the train's index, as the operations have written it.

#include <openrts/signalling/session.hpp>

#include <cstdint>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace openrts::signalling {

// An operation no automaton sees: «Формирование», «Расформирование», «Смена индекса».
[[nodiscard]] constexpr bool by_hand_only(const GraphEvent::Kind kind) noexcept { return kind > GraphEvent::Kind::left; }
// An arrival, a departure or a passing.
[[nodiscard]] constexpr bool of_a_stop(const GraphEvent::Kind kind) noexcept {
    return kind == GraphEvent::Kind::arrived || kind == GraphEvent::Kind::departed || kind == GraphEvent::Kind::passed;
}
// Does this event say that its train was on a stretch? (The servers of 0.82.1
// and older say it only of a block signal passed.)
[[nodiscard]] inline bool seen_on_stretch(const GraphEvent& e) noexcept {
    return e.on_stretch || (e.kind == GraphEvent::Kind::passed && e.station == StationId::none);
}

enum class ThreadPart : std::uint8_t {
    none,    // no thread
    formed,  // formed, not gone from its station yet
    running, // from its departure on
};
struct GraphThreads {
    std::vector<ThreadPart> events;    // by the event
    std::map<TrainId, ThreadPart> now; // each train's after its last event; where it is now counts too
};
// `events`: what the trains did with the marks by hand among it (graph_marks.hpp, with_hand_marks).
[[nodiscard]] GraphThreads graph_threads(const Infrastructure& infra, const State& state, const std::vector<GraphEvent>& events);

// A train's index at that moment by its operations: the last one written at
// its forming or changed since. It stays with a train broken up until that
// consist does something again. `except`: a mark not counted (0: none).
[[nodiscard]] TrainIndex train_index(const std::vector<GraphEvent>& events, const std::vector<GraphMark>& marks, TrainId train,
                                     Tick until = (std::numeric_limits<Tick>::max)(), std::uint64_t except = 0);

// The index in one line: "18200-045-19000", or "Берёзово - 045 - Липовая"
// where a station has no code; what is missing is a dash, an empty one is no
// text at all.
[[nodiscard]] std::string index_text(const TrainIndex& index);
// A consist's number as it may be written: up to three figures.
[[nodiscard]] bool index_number(const std::string& text) noexcept;

} // namespace openrts::signalling
