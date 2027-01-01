// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The threads of the train graph and a train's index
// (include/openrts/signalling/graph_threads.hpp).

#include <openrts/signalling/graph_threads.hpp>

#include <algorithm>

namespace openrts::signalling {

using Event = GraphEvent::Kind;

GraphThreads graph_threads(const Infrastructure& in, const State& state, const std::vector<GraphEvent>& events) {
    GraphThreads out;
    out.events.assign(events.size(), ThreadPart::none);
    struct Train {
        ThreadPart part = ThreadPart::none;
        bool formed = false;
        StationId station = StationId::none; // of its last event at a station
        std::vector<std::size_t> since;      // that event and those after it
    };
    std::map<TrainId, Train> trains;
    const auto run = [&](Train& t) {
        t.part = ThreadPart::running;
        for (const auto i : t.since) out.events[i] = ThreadPart::running;
    };
    for (std::size_t i = 0; i < events.size(); ++i) {
        const auto& e = events[i];
        Train& t = trains[e.train];
        const bool at_station = e.station != StationId::none;
        // It was on a stretch since its last event at a station, or has come to another one: its
        // thread runs from that event, the departure.
        if (t.part != ThreadPart::running && (seen_on_stretch(e) || (at_station && t.station != StationId::none && t.station != e.station))) run(t);
        if (at_station) {
            t.station = e.station;
            t.since.clear();
        }
        if (t.part != ThreadPart::running) t.since.push_back(i);
        // A dispatcher marks what the automaton has missed of a train on its way, not a shunting move.
        if (e.hand != 0 && of_a_stop(e.kind) && t.part != ThreadPart::running) run(t);
        if (e.kind == Event::formed) t.formed = true;
        if (t.formed && t.part == ThreadPart::none) t.part = ThreadPart::formed;
        out.events[i] = t.part;
        if (e.kind == Event::left || e.kind == Event::broken_up) {
            // Gone from the line's track and back, it is formed still: only a dispatcher breaks it up.
            const bool formed = t.formed && e.kind == Event::left;
            t = {};
            t.formed = formed;
        }
    }
    for (const auto& mark : state.trains) {
        const auto it = trains.find(mark.id);
        if (it == trains.end() || it->second.part == ThreadPart::running || mark.sections.empty() || ix(mark.sections.front()) >= in.sections.size()) continue;
        if (in.at(mark.sections.front()).stretch != StretchId::none) run(it->second);
    }
    for (const auto& [id, t] : trains) out.now.emplace(id, t.part);
    return out;
}

TrainIndex train_index(const std::vector<GraphEvent>& events, const std::vector<GraphMark>& marks, const TrainId train, const Tick until, const std::uint64_t except) {
    TrainIndex index;
    bool over = false; // broken up, and nothing done since
    for (const auto& e : events) {
        if (e.train != train || e.tick > until || (e.hand != 0 && e.hand == except)) continue;
        if (over && e.kind != Event::left) index = {};
        if (e.kind != Event::left) over = e.kind == Event::broken_up;
        if (e.kind != Event::formed && e.kind != Event::reindexed) continue;
        for (const auto& m : marks)
            if (m.id == e.hand) index = m.index;
    }
    return index;
}

bool index_number(const std::string& text) noexcept {
    return !text.empty() && text.size() <= 3 && text.find_first_not_of("0123456789") == std::string::npos;
}

std::string index_text(const TrainIndex& index) {
    if (index.empty()) return {};
    const auto station = [](const std::string& name, const std::string& code) -> const std::string& { return code.empty() ? name : code; };
    const auto dash = [](const std::string& text) { return text.empty() ? std::string("\xE2\x80\x94") : text; };
    const auto figures = [](const std::string& text) { return !text.empty() && text.find_first_not_of("0123456789") == std::string::npos; };
    const auto &from = station(index.from, index.from_code), &to = station(index.to, index.to_code);
    std::string number = index.number;
    if (figures(number) && number.size() < 3) number.insert(0, 3 - number.size(), '0');
    const char* between = figures(from) && figures(number) && figures(to) ? "-" : " - ";
    return dash(from) + between + dash(number) + between + dash(to);
}

} // namespace openrts::signalling
