// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The property every explanation of a signal keeps (openrts/signalling/explain.hpp): all its conditions are met if
// and only if the interlocking keeps the signal open; and what a console says by the state alone is what the World
// says, or that it does not see it. Asked of every signal of a world after any of its ticks.

#include <openrts/signalling/aspect_table.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/world.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace openrts::tests {

struct WhyWatch {
    std::size_t asked = 0, open = 0, closed = 0, unseen = 0;
    std::map<std::string, std::size_t> reasons; // of the closed ones: the first condition not met
    std::vector<std::string> wrong;             // what does not hold, the first ones
    double seconds = 0.0;                       // of World::explain without words

    void fault(std::string text) {
        if (wrong.size() < 20) wrong.push_back(std::move(text));
    }
};

[[nodiscard]] inline std::string matter_key(const signalling::Condition& c) {
    if (c.matter != signalling::Matter::reason) return "matter " + std::to_string(static_cast<int>(c.matter));
    return "code " + std::to_string(static_cast<int>(c.reason.code));
}

inline void why_holds(const signalling::World& world, WhyWatch& watch, const std::string& when = {}) {
    namespace sg = openrts::signalling;
    const auto& in = world.infrastructure();
    const auto& st = world.state();
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto id = static_cast<sg::SignalId>(i);
        const auto& s = in.signals[i];
        const auto named = [&] { return when + " tick " + std::to_string(st.tick) + " " + s.key; };
        const auto began = std::chrono::steady_clock::now();
        const auto e = world.explain(id, false);
        watch.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        ++watch.asked;
        // What the model keeps open, by the model's own words and not by the lights.
        bool open = false;
        if (s.kind == sg::SignalKind::block) open = sg::train_aspect(st.signals[i].shown);
        else {
            const auto* inst = st.from_signal(in, id);
            open = (inst && inst->signal_open) || (s.inward && sg::situation(world.aspects(), in, st, id)[sg::Fact::move] != 0);
        }
        ++(open ? watch.open : watch.closed);
        const auto* first = e.first_unmet();
        // The interlocking's own answer for a block signal is the same walk; beside it stand a signal no block begins
        // at and the red moved back from the next one alone.
        if (s.kind == sg::SignalKind::block && sg::open_for_train(in, st, id) != open && !(first && (first->matter == sg::Matter::no_block || first->matter == sg::Matter::red_moved)))
            watch.fault(named() + ": the lights and the interlocking differ");
        if (e.open != open) watch.fault(named() + ": the explanation takes it for " + (e.open ? "open" : "closed"));
        if (e.all_met() != open) watch.fault(named() + (open ? ": open, not met: " + (first ? matter_key(*first) : std::string("?")) : std::string(": closed, and everything is met")));
        if (!open && !first) watch.fault(named() + ": closed with no condition not met");
        for (const auto& c : e.conditions) {
            if (c.verdict == sg::Verdict::unseen) watch.fault(named() + ": the World does not see " + matter_key(c));
            if (c.matter == sg::Matter::table) watch.fault(named() + ": closed by the table alone");
        }
        if (!open && first) ++watch.reasons[matter_key(*first)];
        // A console: the same, or not seen; and it finds why a signal is closed, too.
        const auto c = sg::explain(in, st, id, {.table = &world.aspects(), .words = false});
        if (c.conditions.size() != e.conditions.size()) {
            watch.fault(named() + ": a console has " + std::to_string(c.conditions.size()) + " conditions of " + std::to_string(e.conditions.size()));
            continue;
        }
        bool hidden = false;
        for (std::size_t k = 0; k < c.conditions.size(); ++k) {
            if (c.conditions[k].verdict == sg::Verdict::unseen) {
                hidden = true;
                continue;
            }
            if (!(c.conditions[k] == e.conditions[k])) watch.fault(named() + ": a console says otherwise of " + matter_key(e.conditions[k]));
        }
        watch.unseen += hidden ? 1 : 0;
        if (open && !c.all_met()) watch.fault(named() + ": open, and a console does not see it so");
        if (!open && !c.first_unmet()) watch.fault(named() + ": closed, and a console does not say why: " + (first ? matter_key(*first) : std::string("?")));
        if (!(c.queue == e.queue)) {
            for (std::size_t k = 0; k < (std::min)(c.queue.size(), e.queue.size()); ++k)
                if (!(c.queue[k] == e.queue[k]) && c.queue[k].verdict != sg::Verdict::unseen) watch.fault(named() + ": a console says otherwise of what its queue waits for");
        }
    }
}

} // namespace openrts::tests
