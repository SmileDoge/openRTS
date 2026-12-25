// Compound train routes (include/openrts/signalling/chain.hpp).

#include <openrts/signalling/chain.hpp>

#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cstdint>
#include <map>
#include <queue>
#include <tuple>
#include <utility>

namespace openrts::signalling {

using ui::trf;

namespace {

// How many ways the search opens before it gives up: a big station's throats have a few hundred.
constexpr std::size_t search_limit = 20000;

struct Way {
    std::uint32_t minus = 0;
    std::int64_t mm = 0;
    RouteChain routes;
    bool whole = false; // it has come to the end asked
    // The best first; the routes' own order between equal ones, so every machine finds the same.
    friend bool operator<(const Way& a, const Way& b) { return std::tie(a.minus, a.mm, a.routes) > std::tie(b.minus, b.mm, b.routes); }
};

std::uint32_t minus_of(const Route& r) {
    return static_cast<std::uint32_t>(std::count_if(r.switches.begin(), r.switches.end(), [](const SwitchSetting& w) { return w.minus && !w.flank; }));
}

std::int64_t length_of(const Infrastructure& in, const Route& r) {
    std::int64_t mm = 0;
    for (const auto e : r.path) mm += in.edges[e].length_mm;
    return mm;
}

Way onward(const Infrastructure& in, const Way& way, const RouteId id) {
    Way next = way;
    next.minus += minus_of(in.at(id));
    next.mm += length_of(in, in.at(id));
    next.routes.push_back(id);
    return next;
}

// The signal a compound route may go on from after this one: the station's own, for trains.
SignalId goes_on(const Infrastructure& in, const Route& r) {
    if (r.kind != RouteKind::train || !r.track_end || r.next_signal == SignalId::none) return SignalId::none;
    const auto& s = in.at(r.next_signal);
    return s.station == r.station && (s.kind == SignalKind::exit || s.kind == SignalKind::route) ? r.next_signal : SignalId::none;
}

// May `id` stand together with the routes before it: no section of theirs, no switch the other way, no
// other side of a diamond crossing?
bool fits(const Infrastructure& in, const std::span<const RouteId> before, const RouteId id) {
    const auto& r = in.at(id);
    for (const auto other : before) {
        const auto& o = in.at(other);
        for (const auto sec : r.sections)
            if (std::find(o.sections.begin(), o.sections.end(), sec) != o.sections.end()) return false;
        for (const auto& w : r.switches)
            for (const auto& v : o.switches)
                if (v.sw == w.sw && v.minus != w.minus) return false;
        for (const auto& p : in.crossings_of(id))
            for (const auto& q : in.crossings_of(other))
                if (p.crossing == q.crossing && p.side != q.side) return false;
    }
    return true;
}

} // namespace

std::vector<RouteChain> find_chains(const Infrastructure& in, const SignalId start, const SignalId end_signal, const SectionId end_section,
                                    const std::size_t most, const std::function<bool(RouteId)>& usable) {
    std::vector<RouteChain> found;
    if (start == SignalId::none || ix(start) >= in.signals.size() || in.at(start).station == StationId::none) return found;
    // By signal: the fewest routes from it to the end. The search goes nowhere else.
    std::map<SignalId, std::size_t> left;
    const auto& table = in.at(in.at(start).station).routes;
    for (std::size_t n = 1; n <= chain_limit; ++n) {
        std::vector<SignalId> reached;
        for (const auto id : table) {
            const auto& r = in.at(id);
            if (r.kind != RouteKind::train || left.contains(r.start)) continue;
            const auto at = n == 1 ? left.end() : left.find(goes_on(in, r));
            if (n == 1 ? r.ends_at(end_signal, end_section) : at != left.end() && at->second == n - 1) reached.push_back(r.start);
        }
        if (reached.empty()) break;
        for (const auto s : reached) left.emplace(s, n);
    }
    std::priority_queue<Way> queue;
    queue.push({});
    for (std::size_t opened = 0; !queue.empty() && found.size() < most && opened < search_limit; ++opened) {
        const Way way = queue.top();
        queue.pop();
        if (way.whole) {
            found.push_back(way.routes);
            continue;
        }
        for (const auto id : in.routes_from(way.routes.empty() ? start : in.at(way.routes.back()).next_signal)) {
            const auto& r = in.at(id);
            if (r.kind != RouteKind::train) continue;
            const bool there = r.ends_at(end_signal, end_section);
            // A single route to the end is no compound one.
            if (there && way.routes.empty()) continue;
            if (!there) {
                const auto at = left.find(goes_on(in, r));
                if (at == left.end() || way.routes.size() + 1 + at->second > chain_limit) continue;
            }
            if (!fits(in, way.routes, id) || (usable && !usable(id))) continue;
            auto next = onward(in, way, id);
            next.whole = there;
            queue.push(std::move(next));
        }
    }
    return found;
}

bool is_chain(const Infrastructure& in, const std::span<const RouteId> chain, const SignalId start, const SignalId end_signal,
              const SectionId end_section) {
    if (chain.size() < 2 || chain.size() > chain_limit) return false;
    auto from = start;
    for (std::size_t i = 0; i < chain.size(); ++i) {
        if (chain[i] == RouteId::none || ix(chain[i]) >= in.table_routes()) return false;
        const auto& r = in.at(chain[i]);
        if (r.kind != RouteKind::train || from == SignalId::none || r.start != from || !fits(in, chain.first(i), chain[i])) return false;
        from = goes_on(in, r);
    }
    return in.at(chain.back()).ends_at(end_signal, end_section);
}

std::vector<RouteId> far_routes(const Infrastructure& in, const SignalId start) {
    std::vector<RouteId> far;
    if (start == SignalId::none || ix(start) >= in.signals.size()) return far;
    // The best way to every signal on, and the routes from there.
    std::map<SignalId, RouteChain> best;
    std::vector<RouteId> doubtful; // not after the best way: after another one, maybe
    std::priority_queue<Way> queue;
    queue.push({});
    while (!queue.empty()) {
        const Way way = queue.top();
        queue.pop();
        const auto from = way.routes.empty() ? start : in.at(way.routes.back()).next_signal;
        if (!best.emplace(from, way.routes).second) continue;
        for (const auto id : in.routes_from(from)) {
            const auto& r = in.at(id);
            if (r.kind != RouteKind::train || way.routes.size() >= chain_limit) continue;
            const bool together = fits(in, way.routes, id);
            if (!way.routes.empty()) (together ? far : doubtful).push_back(id);
            if (together && goes_on(in, r) != SignalId::none) queue.push(onward(in, way, id));
        }
    }
    for (const auto id : doubtful) {
        const auto& r = in.at(id);
        for (const auto& chain : find_chains(in, start, r.next_signal, r.next_signal == SignalId::none ? r.beyond : SectionId::none))
            if (chain.back() == id) {
                far.push_back(id);
                break;
            }
    }
    std::sort(far.begin(), far.end());
    return far;
}

std::string chain_name(const Infrastructure& in, const std::span<const RouteId> chain) {
    if (chain.empty()) return {};
    const auto& last = in.at(chain.back());
    if (chain.size() == 1) return last.name;
    // The last route's name without its signal: where it leads, as the table says it.
    const std::string arrow = " → ";
    const auto at = last.name.find(arrow);
    const auto to = at == std::string::npos ? last.name : last.name.substr(at + arrow.size());
    std::string by;
    for (const auto id : chain.subspan(1)) by += (by.empty() ? "" : ", ") + in.at(in.at(id).start).name;
    return trf("%s via %s", (in.at(in.at(chain.front()).start).name + arrow + to).c_str(), by.c_str());
}

} // namespace openrts::signalling
