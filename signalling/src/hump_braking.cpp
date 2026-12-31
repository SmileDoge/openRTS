// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// «Торможение: автоматически» (docs/native-signalling-implementation.md, "Automatic braking"): every cut on the hump on
// its way with its slopes (hump_run.hpp), what each retarder before it is to leave it with, and the retarders raised and
// let go for that. The retarders at the tracks' far ends work so whichever way the others are worked.
//
// From the last retarder on its way a cut goes as fast as it takes to come to the cars on its track at no more than
// Hump::join, or to rest on the retarder at the far end, or before the end of the track. The ones above it: at no more
// than their norm (Brake::exit), or what the next one can still take; an empty cut faster than its norm where it would
// stop short of its place, by as much as it takes; and slower, for a cut not to catch up with the one before it: it
// comes to the switch where their ways part and to each retarder both need Hump::interval after that one has left.

#include "hump_braking.hpp"

#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>

namespace openrts::signalling {

using ui::tr;
using ui::trf;

namespace {

constexpr double kmh = 1.0 / 3.6;
constexpr Tick plan_ticks = 5;
constexpr Tick close_ticks = 15;         // two cuts too close for so long are told of
constexpr double answer = 0.15;          // s: a retarder let go now has braked so long yet, ...
constexpr double answer_up = 0.3;        // ... one raised now brakes only after it
constexpr double under_norm = 0.4 * kmh; // aimed so much under what a cut may leave at
constexpr double under_join = 0.5 * kmh; // ... and may come to the others at,
constexpr double far_off = 0.02;         // and by so much of what it loses on the way: over a long one it is reckoned worse
constexpr double least_join = 1.2 * kmh;
constexpr double next_takes = 0.7;       // of what the next position would take from a cut at the best
constexpr double crawl = 6.0 * kmh;      // a cut is not slowed for another one's sake under it
constexpr double slowest_exit = 2.0 * kmh; // from the last position
constexpr double usual_exit = 12.0 * kmh;  // from the last position at the most, where the ones before it have no norm
constexpr double fastest_exit = 25.0 * kmh; // of an empty cut that would stop short, whatever its norm
constexpr double spare = 0.4 * kmh;      // so much more an empty one has than it takes: the last position takes the rest
constexpr double rest_speed = 4.0 * kmh; // a cut comes to the far retarder at
constexpr double rest_takes = 0.6;       // of what that one may take from it
constexpr double before_end = 25.0;      // m: a cut stops so far from the end of an empty track, ...
constexpr double before_end_share = 0.05; // ... and by so much of the way there from its last retarder
constexpr double clear_of_end = 10.0;    // m: ... and of one with a retarder there
constexpr double said_over = 0.5 * kmh;  // left faster than it may by so much, it is told of
constexpr double throws_in = 1.0;        // s between two cuts for the switch between them, at the least
constexpr double worth = 0.25 * kmh;      // over its goal by less than that a retarder is not raised again: each time takes air
constexpr double behind = 2.0, behind_share = 0.05; // s: it keeps behind one that still rolls on its track, and of the time till then
constexpr double touches = 0.3;          // m between a cut and the cars it has come to
constexpr double holds_under = 0.5;      // m/s: cars on the far retarder are held

template <class T> [[nodiscard]] bool has(const std::vector<T>& list, const T& value) { return std::find(list.begin(), list.end(), value) != list.end(); }

// 2.6 km/h as "2,6".
[[nodiscard]] std::string tenths(const double speed) {
    const auto n = static_cast<int>(std::lround(speed / kmh * 10.0));
    return trf("%d.%d (a speed)", n / 10, n % 10);
}

} // namespace

HumpControl::~HumpControl() = default;

void HumpControl::set_ground(std::shared_ptr<const HumpGround> ground) {
    braking_->cuts.clear();
    braking_->next.reset();
    braking_->ground = std::move(ground);
}

std::string HumpControl::name_of(const std::uint64_t lead) const {
    const auto it = std::find_if(named_.begin(), named_.end(), [&](const auto& n) { return n.first == lead; });
    return it != named_.end() ? it->second : std::string(tr("a cut (over a retarder)"));
}

std::string HumpControl::brake_name(const std::size_t i) const {
    const auto& h = hump();
    const auto& b = h.brakes[i];
    const auto position = trf("RP %d (a retarder position)", static_cast<int>(b.position));
    if (b.tracks.empty()) return position;
    return position + " (" + h.tracks[b.tracks.front()].number + (b.tracks.size() > 1 ? "–" + h.tracks[b.tracks.back()].number : "") + ")";
}

void HumpControl::look(const State& state, const HumpCars& cars) {
    auto& all = *braking_;
    const auto& h = hump();
    std::erase_if(named_, [&](const auto& n) {
        return std::none_of(cars.bodies.begin(), cars.bodies.end(), [&](const HumpCars::Body& b) { return b.lead == n.first; }) &&
               std::none_of(all.cuts.begin(), all.cuts.end(), [&](const Braking::Cut& c) { return c.lead == n.first; });
    });
    const auto named = [&](const std::uint64_t lead, const std::size_t cut, const std::string& goes) {
        const auto name = trf("cut %u to track %s", static_cast<unsigned>(cut), goes.empty() ? "?" : goes.c_str());
        if (const auto it = std::find_if(named_.begin(), named_.end(), [&](const auto& n) { return n.first == lead; }); it != named_.end()) it->second = name;
        else named_.emplace_back(lead, name);
    };
    for (const auto& c : cuts_) named(c.lead, c.number, c.track);
    for (std::size_t i = 0; i < std::min(coming_.size(), view_.queue.size()); ++i) named(coming_[i], view_.gone + 1 + i, view_.queue[i].track);
    if (!all.ground || all.ground->ways().empty()) return;
    const auto body_of = [&](const std::uint64_t lead) {
        const auto it = std::find_if(cars.bodies.begin(), cars.bodies.end(), [&](const HumpCars::Body& b) { return b.lead == lead; });
        return it != cars.bodies.end() ? &*it : nullptr;
    };
    const auto joined = [&](const Braking::Cut& c) {
        const double speed = c.speed - c.ahead_speed;
        if (!view_.automatic || speed < 0.1 * kmh) return;
        const bool over = speed > h.join.limit / 10.0 * kmh + 0.05 * kmh;
        const auto& number = h.tracks[c.way->track].number;
        if (over) say(true, trf("Track %s: %s has come to the cars there at %s km/h, it may at %s at the most", number.c_str(), name_of(c.lead).c_str(), tenths(speed).c_str(), tenths(h.join.limit / 10.0 * kmh).c_str()));
        else notes_.push_back({false, trf("Track %s: %s has come to the cars there at %s km/h", number.c_str(), name_of(c.lead).c_str(), tenths(speed).c_str())});
    };
    // Those that are behind another one's cars now have come to them.
    std::erase_if(all.cuts, [&](const Braking::Cut& c) {
        const auto* body = body_of(c.lead);
        if (body && !body->engine) return false;
        if (!body && c.met == 0 && c.ahead != 0 && c.front >= c.way->track_from && c.gap < 1.0 + c.speed * 0.3) joined(c);
        return true;
    });
    for (const auto& body : cars.bodies) {
        if (body.engine || body.cars == 0 || body.wagons.empty()) continue;
        const auto cut = std::find_if(all.cuts.begin(), all.cuts.end(), [&](const Braking::Cut& c) { return c.lead == body.lead; });
        // Its way: to its task's track; with none known, or gone another way already, as the switches before it lie.
        const HumpGround::Way* way = nullptr;
        bool whole = false;
        double front = 0.0;
        const auto find_way = [&](const Hump::Track* goes) {
            for (const auto& w : all.ground->ways()) {
                if (goes && &h.tracks[w.track] != goes) continue;
                const auto place = all.ground->place(w, body.front.edge, body.front.at);
                if (!place) continue;
                if (!goes) {
                    bool lies = true;
                    for (std::size_t k = 0; k < w.switches.size() && lies; ++k) {
                        const auto& set = h.tracks[w.track].way[k];
                        lies = w.switches[k].to <= *place || state.switches[ix(set.sw)].position == (set.minus ? Position::minus : Position::plus);
                    }
                    if (!lies) continue;
                }
                const bool on = all.ground->place(w, body.tail.edge, body.tail.at).has_value();
                if (way && (whole || !on)) continue;
                way = &w;
                whole = on;
                front = *place;
            }
        };
        const auto* task = goes_to(body);
        find_way(task);
        if (!way && task) find_way(nullptr);
        if (!way) {
            if (cut != all.cuts.end()) all.cuts.erase(cut);
            continue;
        }
        auto* c = cut != all.cuts.end() ? &*cut : nullptr;
        if (!c || c->way != way || c->cars != body.cars || front < c->front - 1.0) {
            Braking::Cut made{.lead = body.lead, .cars = body.cars, .way = way, .run = HumpRun(*way, body.wagons, front - 1.0)};
            if (c) {
                made.ahead = c->ahead;
                made.met = c->met;
                made.gap = c->gap;
                *c = std::move(made);
            } else {
                all.cuts.push_back(std::move(made));
                c = &all.cuts.back();
            }
            all.next_plan = 0;
        }
        // The nearest cars before it on its track.
        std::uint64_t ahead = 0;
        double gap = Braking::never, ahead_speed = 0.0;
        for (const auto& other : cars.bodies) {
            if (other.lead == body.lead) continue;
            const auto place = all.ground->place(*way, other.tail.edge, other.tail.at);
            if (!place || *place <= front - 0.5 || *place - front >= gap || *place < way->track_from) continue;
            ahead = other.lead;
            gap = *place - front;
            ahead_speed = std::max(0.0, other.speed);
        }
        if (ahead != 0 && ahead == c->ahead && c->met != ahead && c->gap > touches && gap <= touches) {
            joined(*c); // the couplers only pushed each other
            c->met = ahead;
        }
        c->front = front;
        c->speed = std::max(0.0, body.speed);
        c->standing = body.standing;
        c->ahead = ahead;
        c->gap = gap;
        c->ahead_speed = ahead_speed;
    }
}

void HumpControl::plan(const State& state, const HumpCars& cars) {
    auto& all = *braking_;
    if (!all.ground || all.ground->ways().empty() || state.tick < all.next_plan) return;
    all.next_plan = state.tick + plan_ticks;
    std::erase_if(all.close, [&](const Braking::Close& p) { return state.tick > p.seen + 3000; });
    const auto& h = hump();
    const double air = air_share();
    std::stable_sort(all.cuts.begin(), all.cuts.end(), [](const Braking::Cut& a, const Braking::Cut& b) { return a.front > b.front; });
    std::vector<const Braking::Cut*> done;
    // The hump's last position before the far one: a number the map's author gives it is his limit, no norm of a hump's.
    std::uint8_t deepest = 0;
    for (const auto& b : h.brakes)
        if (!b.rest) deepest = std::max(deepest, b.position);

    const auto shares_of = [&](const HumpGround::Way& way) {
        std::vector<double> shares;
        for (const auto& b : way.brakes) shares.push_back(h.brakes[b.brake].force / 100.0 * air);
        return shares;
    };
    // What a cut and one ahead of it both need: the switch where their ways part, each retarder on both.
    struct Meet {
        double comes = 0.0; // where the cut is when it comes to it
        double clear = 0.0; // s till the one ahead has left it
        const Braking::Cut* ahead = nullptr;
        SwitchId sw = SwitchId::none; // none: a retarder
        std::size_t brake = 0;
    };
    // `add`: where the one behind comes to it, where the one ahead has left it.
    const auto both_need = [&](const Braking::Cut& behind, const Braking::Cut& before, const auto& add) {
        const auto &way = *behind.way, &other = *before.way;
        const auto &mine = h.tracks[way.track].way, &its = h.tracks[other.track].way;
        for (std::size_t k = 0; k < std::min(mine.size(), its.size()); ++k) {
            if (mine[k] == its[k]) continue;
            if (mine[k].sw == its[k].sw) add(way.switches[k].from, other.switches[k].to + before.run.length(), mine[k].sw, std::size_t{0});
            break;
        }
        for (std::size_t k = 0; k < way.brakes.size(); ++k)
            for (std::size_t i = 0; i < other.brakes.size() && !h.brakes[way.brakes[k].brake].rest; ++i)
                if (other.brakes[i].brake == way.brakes[k].brake) add(behind.run.enter(k), before.run.leave(i), SwitchId::none, std::size_t{way.brakes[k].brake});
    };
    const auto meets = [&](const Braking::Cut& c) {
        std::vector<Meet> list;
        for (const auto* a : done)
            both_need(c, *a, [&](const double comes, const double left, const SwitchId sw, const std::size_t brake) {
                if (const double clear = a->trace.at(left); c.front < comes && clear > 0.0) list.push_back({comes, clear, a, sw, brake});
            });
        return list;
    };
    // What the ones behind a cut need after it: when they come to it, as they were last reckoned; where the cut has left it.
    struct Follows {
        double comes = 0.0, left = 0.0;
    };
    const auto follow_it = [&](const Braking::Cut& c) {
        std::vector<Follows> list;
        const auto one = [&](const Braking::Cut& f, const double after) {
            if (f.lead == c.lead || f.standing || f.front >= c.front || f.trace.time.empty()) return;
            both_need(f, c, [&](const double comes, const double left, const SwitchId, const std::size_t) {
                if (const double s = f.trace.at(comes); s > 0.0 && s != Braking::never && c.front < left) list.push_back({s + after, left});
            });
        };
        for (const auto& f : all.cuts) one(f, -static_cast<double>(plan_ticks) * 0.1);
        if (all.next && std::none_of(all.cuts.begin(), all.cuts.end(), [&](const Braking::Cut& f) { return f.lead == all.next->cut.lead; })) one(all.next->cut, all.next->after - static_cast<double>(state.tick - all.next->at) * 0.1);
        return list;
    };

    // What each retarder before cut `c` is to leave it with; `after`: s till it is on its own.
    const auto aim = [&](Braking::Cut& c, const double after) {
        const auto& way = *c.way;
        const auto shares = shares_of(way);
        c.goals.assign(way.brakes.size(), {});
        c.faster.assign(way.brakes.size(), false);
        std::vector<std::size_t> on; // the ones it is to leave yet
        std::optional<std::size_t> rest;
        for (std::size_t k = 0; k < way.brakes.size(); ++k) {
            if (c.front >= c.run.leave(k) || c.run.enter(k) >= c.wall) continue;
            if (h.brakes[way.brakes[k].brake].rest) rest = k;
            else on.push_back(k);
        }
        const auto rolled = [&] { return c.run.roll(c.front, c.speed, c.goals, shares, c.wall); };
        // Where it goes and how it is to come there.
        double to = c.wall, come = h.join.most / 10.0 * kmh - under_join;
        if (rest) {
            const double place = std::min(c.run.upon(*rest), way.end - clear_of_end);
            if (c.wall == Braking::never) {
                c.goals[*rest] = {.place = place, .speed = 0.0, .rest = true};
                to = c.run.enter(*rest);
                come = std::min(rest_speed, std::sqrt(2.0 * std::max(0.05, rest_takes * shares[*rest] * c.run.takes(*rest, to, place) - c.run.gives(to, place))));
            } else {
                c.goals[*rest] = {.place = std::min(c.wall, c.run.leave(*rest)), .speed = come, .rest = false};
            }
        } else if (c.wall == Braking::never) {
            to = way.end - before_end - (on.empty() ? 0.0 : before_end_share * std::max(0.0, way.end - c.run.leave(on.back())));
            come = 0.0;
        }
        if (!view_.automatic) {
            for (const auto k : on) c.goals[k] = {};
            c.trace = rolled();
            return;
        }
        if (!on.empty()) {
            const auto last = on.back();
            const auto norm_of = [&](const std::size_t k) { return h.brakes[way.brakes[k].brake].exit / 10.0 * kmh; };
            const double place = std::min(c.run.leave(last), to);
            double most = 0.0;
            const auto& brake = h.brakes[way.brakes[last].brake];
            if (const double own = norm_of(last); own > 0.0) {
                most = c.run.empty() && brake.position < deepest ? std::max(own, fastest_exit) : own - under_norm;
            } else {
                for (std::size_t k = 0; k < last; ++k)
                    if (const double before = norm_of(k); before > 0.0) most = before;
                if (most <= 0.0) most = usual_exit;
                if (c.run.empty()) most = std::max(most, fastest_exit);
            }
            double exit = place < to ? c.run.speed_for(place, to, come) : come;
            if (place < to && c.wall != Braking::never) {
                const double lost = (exit * exit - come * come) / 2.0 + c.run.gives(place, to);
                if (lost > 0.0) exit = c.run.speed_for(place, to, std::max(least_join, std::sqrt(std::max(0.0, come * come - 2.0 * far_off * lost))));
            }
            c.goals[last] = {.place = place, .speed = std::clamp(exit, std::min(slowest_exit, most), most), .rest = false};
            c.faster[last] = c.run.empty() && norm_of(last) > 0.0;
            for (std::size_t i = on.size() - 1; i-- > 0;) {
                const auto k = on[i], n = on[i + 1];
                const double leaves = c.run.leave(k), rest_of_way = std::max(0.0, c.goals[n].place - leaves);
                const double takes = next_takes * shares[n] * c.run.takes(n, leaves, c.goals[n].place);
                const double gives = c.run.gives(leaves, c.goals[n].place) - c.run.drag(c.goals[n].speed) * rest_of_way;
                double speed = std::max(crawl, std::sqrt(std::max(0.0, c.goals[n].speed * c.goals[n].speed + 2.0 * (takes - gives))));
                if (const double norm = norm_of(k); norm > 0.0) {
                    double own = norm - under_norm;
                    if (c.run.empty())
                        if (const double wanted = std::min(fastest_exit, c.run.speed_for(leaves, c.goals[n].place, c.goals[n].speed) + spare); wanted > norm) {
                            own = wanted;
                            c.faster[k] = speed > norm;
                        }
                    speed = std::min(speed, own);
                }
                c.goals[k] = {.place = leaves, .speed = speed, .rest = false};
            }
        }
        c.trace = rolled();
        // Behind the ones before it by the interval, the first position's work before the next one's. What it is too late
        // to change by a retarder that one is not asked for.
        const double interval = h.interval / 10.0;
        const auto both = meets(c);
        const auto gap = [&](const Meet& m) {
            const double comes = c.trace.at(m.comes);
            return comes == Braking::never ? comes : m.clear == Braking::never ? -m.clear : comes + after - m.clear;
        };
        const auto follows = both.empty() ? std::vector<Follows>{} : follow_it(c);
        for (std::size_t i = 0; i + 1 < on.size() && !both.empty(); ++i) {
            const auto k = on[i];
            const double fast = c.goals[k].speed;
            double slow = std::min(fast, std::max(crawl, c.run.speed_for(c.run.leave(k), c.run.enter(on[i + 1]), crawl)));
            const auto with = [&](const double speed) {
                c.goals[k].speed = speed;
                c.trace = rolled();
                std::vector<double> gaps;
                for (const auto& m : both) gaps.push_back(gap(m));
                return gaps;
            };
            const auto before = with(fast);
            if (std::none_of(before.begin(), before.end(), [&](const double g) { return g < interval; })) continue;
            const auto after_slow = with(slow);
            std::vector<std::size_t> moved;
            for (std::size_t m = 0; m < both.size(); ++m)
                if (before[m] < interval && after_slow[m] > before[m] + 0.3) moved.push_back(m);
            if (moved.empty()) {
                (void)with(fast);
                continue;
            }
            const auto kept = [&](const std::vector<double>& gaps) { return std::all_of(moved.begin(), moved.end(), [&](const std::size_t m) { return gaps[m] >= interval; }); };
            if (kept(after_slow)) {
                double high = fast;
                for (int step = 0; step < 7; ++step) {
                    const double middle = (slow + high) / 2.0;
                    if (kept(with(middle))) slow = middle;
                    else high = middle;
                }
            }
            // Not so slow that the one behind it runs into it: no nearer to that one than to the one ahead, as long as
            // the switch can be thrown before it at all.
            const auto fair = [&](const std::vector<double>& gaps) {
                double least = interval;
                for (const auto m : moved) least = std::min(least, gaps[m]);
                return least <= throws_in || std::all_of(follows.begin(), follows.end(), [&](const Follows& f) { return f.comes - after - c.trace.at(f.left) >= least; });
            };
            if (!fair(with(slow)) && fair(with(fast))) {
                double high = fast;
                for (int step = 0; step < 7; ++step) {
                    const double middle = (slow + high) / 2.0;
                    if (fair(with(middle))) high = middle;
                    else slow = middle;
                }
                slow = high;
            }
            (void)with(slow);
        }
        // Not run down while the one before it still rolls.
        if (!on.empty() && c.wall != Braking::never) {
            const auto last = on.back();
            const auto catches = [&] {
                for (const auto* a : done) {
                    if (a->standing || a->way->track != way.track || a->front <= c.front) continue;
                    for (double at = std::max(c.front, a->front - a->run.length()); at < a->trace.stop - a->run.length() - 1.0; at += 5.0)
                        if (c.trace.at(at) + after < a->trace.at(at + a->run.length()) * (1.0 + behind_share) + behind) return true;
                }
                return false;
            };
            if (catches()) {
                double high = c.goals[last].speed, slow = std::min(high, slowest_exit);
                for (int step = 0; step < 6; ++step) {
                    const double middle = (slow + high) / 2.0;
                    c.goals[last].speed = middle;
                    c.trace = rolled();
                    if (catches()) high = middle;
                    else slow = middle;
                }
                c.goals[last].speed = slow;
                c.trace = rolled();
            }
        }
        for (std::size_t k = 0; k < c.goals.size(); ++k) c.faster[k] = c.faster[k] && c.goals[k].speed > h.brakes[way.brakes[k].brake].exit / 10.0 * kmh;
        // It cannot be kept: told of while the hump signal may yet be closed.
        const Meet* least = nullptr;
        for (const auto& m : both)
            if (!m.ahead->standing && (!least || gap(m) < gap(*least))) least = &m;
        if (!least || gap(*least) >= interval / 2.0) return;
        auto pair = std::find_if(all.close.begin(), all.close.end(), [&](const Braking::Close& p) { return p.behind == c.lead && p.ahead == least->ahead->lead; });
        if (pair == all.close.end()) pair = all.close.insert(all.close.end(), Braking::Close{.behind = c.lead, .ahead = least->ahead->lead, .since = state.tick, .seen = state.tick});
        if (state.tick > pair->seen + 2 * plan_ticks) pair->since = state.tick;
        pair->seen = state.tick;
        if (pair->told || state.tick < pair->since + close_ticks) return;
        pair->told = true;
        const auto where = least->sw != SwitchId::none ? trf("switch %s (where they meet)", in_.at(least->sw).number.c_str()) : brake_name(least->brake);
        say(true, trf("%s is too close behind %s: %s", name_of(c.lead).c_str(), name_of(least->ahead->lead).c_str(), where.c_str()));
    };

    for (auto& c : all.cuts) {
        // The cars it comes to: those that stand on its track, or stop there before it.
        c.wall = Braking::never;
        for (const auto& other : cars.bodies) {
            if (other.lead == c.lead) continue;
            const auto cut = std::find_if(all.cuts.begin(), all.cuts.end(), [&](const Braking::Cut& o) { return o.lead == other.lead; });
            if (cut != all.cuts.end() && !cut->standing) {
                if (cut->way->track == c.way->track && cut->front > c.front) c.wall = std::min(c.wall, cut->trace.stop - cut->run.length());
                continue;
            }
            if (const auto place = all.ground->place(*c.way, other.tail.edge, other.tail.at); place && *place > c.front - 0.5 && *place >= c.way->track_from) c.wall = std::min(c.wall, *place);
        }
        if (c.standing) {
            c.goals.assign(c.way->brakes.size(), {});
            c.faster.assign(c.way->brakes.size(), false);
            c.trace = {.from = c.front, .time = {}, .stop = c.front, .stands = true, .speed = 0.0};
        } else {
            aim(c, 0.0);
            const bool free = std::none_of(c.goals.begin(), c.goals.end(), [](const HumpRun::Goal& g) { return g.speed >= 0.0 && !g.rest; });
            if (view_.automatic && free && !c.told_past && c.wall == Braking::never && c.front >= c.way->track_from && c.trace.stop > c.way->end) {
                c.told_past = true;
                say(true, trf("Track %s: %s will not stop on it", h.tracks[c.way->track].number.c_str(), name_of(c.lead).c_str()));
            }
        }
        done.push_back(&c);
    }
    all.next.reset();
    if (!view_.automatic) return;

    // The next cut, still pushed: whether it will keep its distance once it is let go.
    for (const auto& body : cars.bodies) {
        if (!body.engine || body.speed < 0.3 || body.wagons.empty()) continue;
        const auto gone = std::find_if(cuts_.begin(), cuts_.end(), [&](const Cut& c) { return c.lead == body.lead; });
        const Hump::Track* to = nullptr;
        std::int32_t row = -1;
        // The ones let go before it that have not come to the first switch yet have their tasks first.
        const auto waiting = coming_.size();
        std::uint32_t number = view_.gone + 1 + static_cast<std::uint32_t>(waiting);
        if (gone != cuts_.end()) {
            to = track(gone->track);
            row = gone->row;
            number = gone->number;
        } else if (waiting < view_.queue.size()) {
            to = track(view_.queue[waiting].track);
            row = view_.queue[waiting].row;
        }
        if (!to || row < 0 || static_cast<std::size_t>(row) >= view_.list.size()) continue;
        const auto count = static_cast<std::size_t>(std::max(0, view_.list[static_cast<std::size_t>(row)].cars));
        if (count == 0 || count > body.wagons.size()) continue;
        for (const auto& way : all.ground->ways()) {
            const auto front = all.ground->place(way, body.front.edge, body.front.at);
            if (&h.tracks[way.track] != to || !front || !all.ground->place(way, body.tail.edge, body.tail.at)) continue;
            Braking::Cut next{.lead = body.lead, .cars = static_cast<std::int32_t>(count), .way = &way, .run = HumpRun(way, {body.wagons.data(), count}, *front - 1.0)};
            // It is on its own when its last car has the crest behind it.
            const auto height = [&](const double at) {
                return way.height[static_cast<std::size_t>(std::clamp(at - way.begin, 0.0, static_cast<double>(way.height.size() - 1)))];
            };
            const double last = next.run.length() - body.wagons[count - 1].length / 2.0;
            double at = *front;
            while (at < way.end && height(at - last - 5.0) - height(at - last + 5.0) < 0.8) at += 1.0;
            next.front = at;
            next.speed = body.speed;
            const auto name = trf("cut %u to track %s", static_cast<unsigned>(number), to->number.c_str());
            if (const auto it = std::find_if(named_.begin(), named_.end(), [&](const auto& n) { return n.first == body.lead; }); it != named_.end()) it->second = name;
            else named_.emplace_back(body.lead, name);
            const double after = (at - *front) / body.speed;
            aim(next, after);
            all.next = Braking::Next{std::move(next), after, state.tick};
            break;
        }
    }

    // For the console: a position's for the cut that comes to it first, whole km/h but at the norm.
    view_.aims.assign(h.brakes.size(), 0);
    std::set<std::uint8_t> told;
    for (const auto& c : all.cuts)
        for (std::size_t k = 0; k < c.goals.size(); ++k) {
            const auto brake = c.way->brakes[k].brake;
            if (c.goals[k].speed <= 0.0 || h.brakes[brake].rest || !told.insert(h.brakes[brake].position).second) continue;
            const auto norm = h.brakes[brake].exit;
            const bool at_norm = norm > 0 && std::abs(c.goals[k].speed + under_norm - norm / 10.0 * kmh) < 0.01;
            view_.aims[brake] = at_norm ? norm : 10 * std::max<std::int32_t>(1, static_cast<std::int32_t>(std::lround(c.goals[k].speed / kmh)));
        }
}

// A retarder is raised under a cut that would leave it faster than it may, and let go as soon as the cut would not; a cut
// the slope drives on is braked again. With two over it the one ahead is not slowed under its own least for the sake of
// the other. What a locomotive pushes or draws is not braked.
void HumpControl::automation(const State& state, const HumpCars& cars) {
    look(state, cars);
    plan(state, cars);
    const auto& h = hump();
    auto& all = *braking_;
    std::vector<Over> over;
    struct Now {
        const Braking::Cut* cut;
        std::size_t at; // of Way::brakes
    };
    std::vector<Now> now; // by `over`
    for (const auto& c : all.cuts)
        for (std::size_t k = 0; k < c.goals.size(); ++k) {
            const auto brake = c.way->brakes[k].brake;
            if (c.front < c.run.enter(k) || c.front >= c.run.leave(k)) continue;
            const auto was = std::find_if(over_.begin(), over_.end(), [&](const Over& o) { return o.brake == brake && o.lead == c.lead; });
            if (was == over_.end() && c.speed <= 0.0) continue; // it has its place there, or goes up
            auto o = was != over_.end() ? *was : Over{.brake = brake, .lead = c.lead};
            o.left = c.run.leave(k) - c.front;
            o.speed = c.speed;
            const double norm = h.brakes[brake].exit / 10.0 * kmh, goal = c.goals[k].speed;
            bool last = true;
            for (std::size_t n = k + 1; n < c.goals.size(); ++n) last = last && (h.brakes[c.way->brakes[n].brake].rest || c.goals[n].speed < 0.0);
            o.norm = c.faster[k] ? norm : 0.0;
            const double limit = h.brakes[brake].rest || goal < 0.0 ? 0.0 : c.faster[k] ? goal : norm > 0.0 ? norm : last ? 0.0 : goal;
            o.limit = limit > 0.0 ? std::max(o.limit, limit) : 0.0; // reckoned lower at its end it is too late for this one
            over.push_back(o);
            now.push_back({&c, k});
        }
    // Those that have left one: how fast.
    if (view_.automatic)
        for (const auto& o : over_) {
            if (o.by_hand || o.limit <= 0.0 || std::any_of(over.begin(), over.end(), [&](const Over& n) { return n.brake == o.brake && n.lead == o.lead; })) continue;
            if (std::none_of(cars.bodies.begin(), cars.bodies.end(), [&](const HumpCars::Body& b) { return b.lead == o.lead; })) continue; // it has run up to others there
            const auto whole = [](const double speed) { return static_cast<int>(std::lround(speed / kmh)); };
            if (o.speed > o.limit + said_over) say(true, trf("%s: %s has left it at %d km/h, it may at %d at the most", brake_name(o.brake).c_str(), name_of(o.lead).c_str(), whole(o.speed), whole(o.limit)));
            else if (o.norm > 0.0 && o.speed > o.norm) notes_.push_back({false, trf("%s: %s is empty, let go at %s km/h, its norm is %s", brake_name(o.brake).c_str(), name_of(o.lead).c_str(), tenths(o.speed).c_str(), tenths(o.norm).c_str())});
        }
    for (std::size_t i = 0; i < brakes_.size(); ++i) {
        auto& b = brakes_[i];
        const bool rest = h.brakes[i].rest;
        if (!view_.automatic && !rest) continue;
        // By hand till the cut it was meant for has left.
        const auto here = [&](const std::uint64_t lead) { return std::any_of(over.begin(), over.end(), [&](const Over& o) { return o.brake == i && (lead == 0 || o.lead == lead); }); };
        if (b.lowered && b.lowered_for != 0 && !here(b.lowered_for)) b.lowered = false;
        const bool hand = b.latched || b.held || b.lowered;
        bool may = true;
        double grade = 0.0;
        const double share = h.brakes[i].force / 100.0 * air_share();
        for (std::size_t n = 0; n < over.size(); ++n) {
            auto& o = over[n];
            if (o.brake != i) continue;
            if (b.lowered && b.lowered_for == 0) b.lowered_for = o.lead;
            o.by_hand = o.by_hand || hand;
            o.braked = o.braked || b.works;
            const auto& c = *now[n].cut;
            const auto k = now[n].at;
            if (c.standing) { // it is let go; the one behind it may be braked yet
                if (o.braked && !o.stopped && !o.by_hand && !rest && !(c.ahead != 0 && c.gap < 1.0)) say(true, trf("%s: %s has stopped on it", brake_name(i).c_str(), name_of(o.lead).c_str()));
                o.stopped = true;
                continue;
            }
            const auto& goal = c.goals[k];
            if (goal.rest && c.front >= goal.place) grade = 1.0; // it rolls on past its place there
            if (goal.speed < 0.0 || c.front >= goal.place) continue;
            const double soon = c.speed - (b.works ? b.grade * share * c.run.braked(k, c.front) * answer : 0.0); // braked till the next word
            if (!goal.rest && soon <= std::max(goal.speed * 0.65, goal.speed - 4.0 * kmh)) may = false;
            const double from = b.works ? c.front : c.front + c.speed * answer_up;
            const double need = c.run.need(goal, c.front, std::max(0.0, soon));
            if (b.works || need > c.speed * worth) grade = std::max(grade, hump_grade(b.works ? b.grade : 0.0, need, c.run.takes(k, from, goal.place) * share));
        }
        if (rest) {
            // The cars that stand on it are held, till a locomotive has them.
            for (const auto& body : cars.bodies)
                for (const auto& r : body.reaches) {
                    if (r.brake != i || r.to > 0 || r.left <= 0) continue;
                    if (body.engine) may = false;
                    else if (body.cars > 0 && (body.standing || (b.works && std::abs(body.speed) < holds_under))) grade = 1.0;
                }
        }
        b.works = grade > 0.0 && may && !b.lowered;
        b.grade = b.works ? grade : 1.0;
    }
    over_ = std::move(over);
    std::stable_sort(over_.begin(), over_.end(), [](const Over& a, const Over& b) { return a.left < b.left; });
}

} // namespace openrts::signalling
