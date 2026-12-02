#include <openrts/server/game_server.hpp>

#include <openrts/net/datagram.hpp>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <random>
#include <cmath>
#include <cstdio>
#include <set>

#include <openrts/core/virtual_path.hpp>
#include <openrts/net/packages.hpp>
#include <openrts/net/play.hpp>
#include <openrts/net/world.hpp>
#include <openrts/simulation/track_traveller.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/electrification.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/simulation/train_route.hpp>
#include <openrts/simulation/dispatcher.hpp>
#include <openrts/simulation/speed_limits.hpp>
#include <openrts/simulation/train_run.hpp>
#include <openrts/simulation/train_lights.hpp>
#include <openrts/trainplugin/legacy_driver.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/cab_description.hpp>
#include <openrts/simulation/electronic_map.hpp>
#include <openrts/simulation/state_text.hpp>
#include <sstream>

#include <cstring>
#include <zlib.h>

namespace openrts::server {

namespace {

using net::Package;
constexpr std::uint16_t P(const Package p) { return net::id(p); }

constexpr std::uint16_t protocol_version = 101;
constexpr std::uint16_t kind_static = 0;
constexpr std::uint16_t kind_player = 1;
constexpr std::uint16_t kind_loose = 3;
// A train's sound, look and lights reach players within this of it
// (rts_server.exe audience 4, 0x442E10).
constexpr double look_range = 3000.0;
// Without a place for this long a train's extrapolation stops (rts1.exe: 5 s).
constexpr double place_timeout = 5.0;
// rts_server.exe lowers a standing train's state: "Включен" 480 s after it
// stopped, "Холодный" 1 200 s after (0x40DCDC, live capture 2026-11-05).
constexpr double warm_after = 480.0;
constexpr double cold_after = 1200.0;
// Flood limits per 5-s window (rts_server.exe's defaults: 1 000 packages a
// second, 500 sound packages a second).
constexpr double flood_window = 5.0;
constexpr std::uint32_t flood_all = 5000;
constexpr std::uint32_t flood_sound = 2500;
// A route by signals waits for its junctions this long at most (s).
constexpr double waiting_route_limit = 600.0;

net::Bytes framed(const std::uint16_t id, const net::ByteView body) {
    net::WireWriter w;
    w.frame(id, body);
    return w.take();
}

template <class Fill>
net::Bytes package(const std::uint16_t id, Fill fill) {
    net::WireWriter w;
    w.begin(id);
    fill(w);
    w.end();
    return w.take();
}

net::Bytes code_only(const std::uint16_t code) {
    net::WireWriter w;
    w.u16(code);
    return w.take();
}

std::string utf8(const std::u16string_view text) { return net::to_utf8(text); }

std::string base64_encode(const std::vector<std::uint8_t>& data) {
    static constexpr char table[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < data.size(); i += 3) {
        const std::uint32_t n = (std::uint32_t{data[i]} << 16) | (i + 1 < data.size() ? std::uint32_t{data[i + 1]} << 8 : 0u) |
                                (i + 2 < data.size() ? std::uint32_t{data[i + 2]} : 0u);
        out += table[(n >> 18) & 63];
        out += table[(n >> 12) & 63];
        out += i + 1 < data.size() ? table[(n >> 6) & 63] : '=';
        out += i + 2 < data.size() ? table[n & 63] : '=';
    }
    return out;
}

// Absolute metres of a route place (x east, z north).
struct Flat {
    double x{}, z{};
};
Flat flat(const std::int32_t tile_x, const std::int32_t tile_z, const double x, const double z) {
    return {tile_x * 2048.0 + x, tile_z * 2048.0 + z};
}

} // namespace

struct GameServer::User {
    std::uint32_t id{};
    std::u16string nick;
    std::string address;
    bool console = false;      // logged in as the dispatcher's console (0x4500)
    ConnectionId connection{}; // 0: not connected
    bool playing = false;      // has the snapshot
    bool played = false;       // had it once: may come back with no train (RTS +92 bit 1)
    std::optional<net::Bytes> position; // the last player_pos body (44 bytes)
    bool openrts = false;      // said openrts_hello: takes openRTS's own packages
    std::uint16_t features{};  // its hello's (net::openrts_feature_*)
    [[nodiscard]] bool views() const noexcept { return openrts && (features & net::openrts_feature_car_view) != 0; }
    // An owner of trains, not a helper (net::openrts_feature_owners).
    [[nodiscard]] bool owners() const noexcept { return openrts && (features & net::openrts_feature_owners) != 0; }
    // The train an owner was told stands with its openRTS away (owner_away), 0 none.
    std::uint32_t away_told{};
    // His rights for other players on his trains, by nick (HelperKind::
    // rights; his openRTS sends them again after each hello), and a guest's
    // aboard another's train (net::rights_*) with the car he came in by.
    std::map<std::u16string, std::uint8_t> grants;
    std::uint8_t guest_rights{};
    std::uint32_t guest_seat{};
    std::uint64_t udp_token{}; // the positions by UDP offered with it (0: not)
    // A helper (docs/server.md, "Helpers"): the train he asked to help on,
    // its engineer not yet answering, or the train he helps on and whose it
    // was then (the help ends when it is another's).
    std::uint32_t asking{}, helping{}, helping_owner{};
    // At the controls of a train the server runs: the car whose cab he is
    // in (helper_input watch), 0xFFFFFFFF none: a cut takes him with it.
    std::uint32_t watch_car = 0xFFFFFFFFu;
    double window_start{};
    std::uint32_t window_all{}, window_sound{};

    [[nodiscard]] std::optional<Flat> where() const {
        if (!position || position->size() < 28) return std::nullopt;
        net::WireReader r(*position);
        r.skip(12);
        const auto tile_x = r.i16();
        const auto tile_z = r.i16();
        const auto x = r.f32();
        r.f32();
        const auto z = r.f32();
        return flat(tile_x, tile_z, x, z);
    }
};

struct GameServer::Train {
    net::SnapshotTrain record;
    // The server's copy on its network (run.train; null when it could not be
    // made): its players' trains moved by their positions, a train the
    // server runs itself (by_server) stepped here.
    simulation::TrainRun run;
    // The server runs it (docs/car-architecture.md step 5 part 6): its
    // physics and its DLLs here, their hand from the console (and its
    // engineer, a helper of the server's, later).
    bool by_server = false;
    // The dispatcher's choice for it (run_by_server's `chosen`): kept over
    // the setting when it is given to a player (2026-11-30: chosen "its
    // player's openRTS", given again, the server took it).
    std::optional<bool> run_choice;
    std::unique_ptr<trainplugin::LegacyDriver> dlls;
    double next_pos = 0.0; // the server's clock: its next train_pos
    // Its cabs the server's helpers are in (helper_input watch, the
    // engineer of a train the server runs too): until when (the server's
    // clock); the cab's and the libraries' sound triggers since the cab was
    // last sent; the last sent, packed, and when.
    std::map<std::size_t, double> watched;
    std::map<std::size_t, std::vector<std::uint16_t>> cab_triggers;
    std::map<std::size_t, std::vector<std::vector<std::uint16_t>>> aux_triggers;
    struct CabSent {
        net::Bytes packed;
        double at = -1.0;
    };
    std::map<std::size_t, CabSent> cab_sent;
    // Its sounds and look as an owner's openRTS sends them (6c): its cars'
    // exterior triggers of the steps since the last sent; the values and
    // the views last sent; when the next are due.
    std::vector<std::vector<std::uint32_t>> ext_triggers;
    std::vector<std::array<float, 9>> values_sent;
    std::vector<std::vector<std::uint8_t>> lights_sent;
    std::vector<int> ends_sent;
    // Its passenger doors (0x45FC): each car's doors' GlobalIDs by .sd
    // index (its shape's description, read once), the groups last sent.
    std::vector<std::vector<std::uint32_t>> door_ids;
    std::vector<std::uint8_t> doors_sent;
    // Each car's pantographs and engine as last sent (car_state), and when
    // all are sent again (a player who came later sees them).
    std::vector<std::pair<std::uint8_t, bool>> looks_sent;
    double next_looks_whole = 0.0;
    double next_values = 0.0, next_view = 0.0, next_view_whole = 0.0, next_cars = 0.0;
    std::uint32_t owner{};                  // user id, 0 none
    std::uint32_t number{};
    double placed_at = -1.0;                // when record.pos last came (server clock)
    double stood_at = -1.0;                 // when it last came to a stand
    bool count_warned = false;              // a position with another car count noted
    std::u16string waiting_owner;           // given to this nick when he logs in (a placement put back)
    net::Bytes own_state;                   // its owner's openRTS's state of it (0x45FB), kept and given back
    std::int8_t last_sign = 0;              // the way it last moved (-1 rear first, +1 ahead, 0 never)
    std::uint8_t rear_cab = 0xFF;           // its openRTS driver's cab end (0x45EE), 0xFF unknown
    std::uint16_t cab_car = 0xFFFF;         // the car he drives from (0x45EE), 0xFFFF unknown
    // Its other owners (docs/train-owners.md; besides `owner`, whose openRTS
    // runs it, or the server for a train it runs): players whose trains it
    // took in (the handover, 2026-11-30), the ones the dispatcher added, the
    // players given a train the server runs. The car each sits in (its uid,
    // the last cab he was in), and his train's number and kind for the part
    // with it, should it be cut off (0: the train's). An owner with
    // openrts_feature_owners stays one while away and is seated again when
    // he and the train's openRTS are in the game; an older openRTS is a
    // helper and leaves the list with its help.
    struct Owner {
        std::uint32_t user{};
        std::uint32_t seat{};
        std::uint32_t number{};
        std::uint16_t subtype{};
    };
    std::vector<Owner> owners;
    [[nodiscard]] Owner* owner_entry(const std::uint32_t user) {
        const auto it = std::find_if(owners.begin(), owners.end(), [&](const Owner& o) { return o.user == user; });
        return it == owners.end() ? nullptr : &*it;
    }
    [[nodiscard]] const Owner* owner_entry(const std::uint32_t user) const { return const_cast<Train*>(this)->owner_entry(user); }
    // Its head and its way, two things (2026-11-29, testers). The head is
    // the end it is driven from: the dispatcher's (true: its last car's end;
    // RTS's ТЧД "Голова сзади"), else its driver's cab end; the server only
    // sees cars. The way, standing: the dispatcher's (true: backing, away
    // from its head), else head first. Both the dispatcher's go with a
    // coupling or a cut (another car list); his way once it moves.
    std::optional<bool> head_set;
    std::optional<bool> backing_set;
    [[nodiscard]] bool moving() const { return record.pos && std::abs(record.pos->speed) > 0.01f; }
    [[nodiscard]] std::optional<bool> head_at_rear() const {
        if (head_set) return head_set;
        if (rear_cab != 0xFF) return rear_cab != 0;
        return std::nullopt;
    }
    // The way it runs for its routes: moving, its speed's sign (along its
    // car list); standing, from its head (backing: from the other end),
    // else the way it last moved.
    [[nodiscard]] bool rear_first() const {
        if (moving()) return record.pos->speed < 0.0f;
        const auto head = head_at_rear();
        if (head) return *head != backing_set.value_or(false);
        if (backing_set) return *backing_set;
        return last_sign < 0;
    }
    // Moving: 1 head first, 2 backing, 3 its head unknown; 0 standing.
    [[nodiscard]] std::uint8_t motion() const {
        if (!moving()) return 0;
        const auto head = head_at_rear();
        if (!head) return 3;
        return (record.pos->speed < 0.0f) == *head ? 1 : 2;
    }
    // Its leading end, facing the way it runs (rear_first): where its routes
    // start from, what "coming this way" means. The consist's front is only
    // its first car's end; a train driven from its rear cab runs the other
    // way (2026-11-29: such a train on a stretch counted as going away, and
    // a route by signals was sought from its first car first).
    [[nodiscard]] std::optional<simulation::TrackLocation> leading_end() const { return end_facing(rear_first()); }
    [[nodiscard]] std::optional<simulation::TrackLocation> end_facing(const bool rear) const {
        if (!run.train || !run.train->placed()) return std::nullopt;
        if (rear) {
            if (const auto end = run.train->rear_end()) return simulation::TrackLocation{end->node(), end->offset(), !end->forward()};
        } else if (const auto end = run.train->front_end()) {
            return simulation::TrackLocation{end->node(), end->offset(), end->forward()};
        }
        return std::nullopt;
    }
};

struct GameServer::Impl {
    simulation::TrackNetwork& network;
    simulation::SignalSystem* signals;
    // The trains it runs itself (step 5 part 6): the content (set_content),
    // the world their step reads (made with the first), the step's clock.
    const core::Vfs* vfs = nullptr;
    core::VirtualPath route;
    std::unique_ptr<simulation::SpeedLimits> limits;
    std::unique_ptr<simulation::Dispatcher> dispatcher;
    // The line for them on a route without sections (as a client's openRTS
    // has it: Electrification::load), else the dispatcher's (electro).
    std::unique_ptr<simulation::Electrification> own_line;
    // The route database (the server's, set_content) for the DLLs' ALSN
    // (its signal units by TDB item) and openRTS's КЛУБ's electronic map,
    // made with the first train the server runs.
    const formats::RouteDatabase* route_database = nullptr;
    std::vector<std::int32_t> item_unit;
    std::unique_ptr<simulation::ElectronicMap> electronic_map;
    bool route_data_made = false;
    double run_clock = 0.0; // s of the game stepped
    double late_noted = -100.0;
    double run_due = 0.0;   // s not yet stepped
    // The line (set_electrification): what the dispatcher set, by substation
    // (off, V; <= 0 the file's) and electrosection id (its source), and the
    // trains' loads by substation << 32 | phase, by user: W, when told.
    simulation::Electrification* electro = nullptr;
    std::map<std::uint32_t, std::pair<bool, float>> substation_told;
    std::map<std::uint32_t, std::int16_t> section_told;
    struct LoadTold {
        float power{};
        double at{};
    };
    std::map<std::uint64_t, std::map<std::uint32_t, LoadTold>> loads;
    std::map<std::uint32_t, User> users;
    std::map<std::uint32_t, std::vector<net::Bytes>> state_parts; // a train's 0x45FB as it comes, by train
    // Cars being handed over (openrts_handover_ask), by the train they go
    // into: who from and to, why, the taken-in train's number and kind, the
    // packages as they came.
    struct Handover {
        std::uint32_t from{}, to{};
        std::uint8_t why{};
        std::uint32_t number{};
        std::uint16_t subtype{};
        double asked{};
        std::vector<net::Bytes> parts;
    };
    std::map<std::uint32_t, Handover> handovers;
    std::map<ConnectionId, std::uint32_t> by_connection; // logged in
    std::map<ConnectionId, std::string> fresh;           // connected, no login yet: address
    std::map<std::uint32_t, Train> trains;
    // The server's world's cars (car_registry.hpp): each car's CarId, made
    // when its train is added, retired when it is deleted.
    // Never shared with a client's world.
    simulation::CarRegistry cars;
    std::uint32_t next_user = 1;
    // Each junction's branch as last told to the players (any change by the
    // server's own trains goes out too).
    std::map<std::uint32_t, std::uint32_t> told_branch;
    double next_junction_check = 0.0;
    std::size_t junction_resync = 0; // the next junction told again (all of them over and over)
    std::set<std::uint32_t> locked; // junction nodes the dispatcher locked
    // Routes the dispatcher set, by train: the leg and its junctions with
    // their distances along it, held until the train's rear has passed.
    struct HeldRoute {
        simulation::RouteLeg leg;
        std::vector<std::pair<std::uint32_t, double>> junctions; // node, distance
        bool rear_first = false; // laid from the rear (0x4619's flag)
        bool ended = false;      // the head has run past its end
        float sent = -2.0f;      // the distance left last sent (0x4619)
        double send_at = 0.0;
        std::vector<std::uint32_t> opened; // the signal units it opened
        // A shunting order: its units held at RESTRICTING (the white), each
        // with its distance along the leg, closed once the head passes it.
        bool shunting = false;
        std::vector<std::pair<std::uint32_t, double>> shunt_units;
        std::uint64_t sim_train{}; // the train's signal mode set SHUNT for the order (0 none)
    };
    std::map<std::uint32_t, GameServer::RouteRequest> requests; // train -> the map's request of its route
    // A route opens its manual signals facing the train (0x40918C: not those
    // whose aspect the dispatcher picked), the signals being run as
    // rts_server.exe runs them.
    // Whether a unit has a placed head on the route's way facing it.
    bool unit_on(const std::uint32_t unit, const HeldRoute& route) const {
        if (!signals) return false;
        for (const auto& head : signals->heads()) {
            if (!head.placed || signals->unit_of_item(head.track_item) != unit) continue;
            std::size_t span = 0;
            const auto at = route.leg.locate(head.node, head.offset, 0, &span);
            if (at && span < route.leg.spans.size() && route.leg.spans[span].forward == head.forward) return true;
        }
        return false;
    }
    // How far along a route's way a unit's head facing the train is.
    std::optional<double> unit_along(const std::uint32_t unit, const HeldRoute& route) const {
        if (!signals) return std::nullopt;
        for (const auto& head : signals->heads()) {
            if (!head.placed || signals->unit_of_item(head.track_item) != unit) continue;
            std::size_t span = 0;
            const auto at = route.leg.locate(head.node, head.offset, 0, &span);
            if (at && span < route.leg.spans.size() && route.leg.spans[span].forward == head.forward) return at;
        }
        return std::nullopt;
    }
    // How far along its route's way a train's leading end is.
    std::optional<double> train_along(const std::uint32_t tid, const HeldRoute& route) const {
        const auto* t = train(tid);
        if (!t || !t->run.train || !t->run.train->placed()) return std::nullopt;
        const auto end = route.rear_first ? t->run.train->rear_end() : t->run.train->front_end();
        if (!end) return std::nullopt;
        return route.leg.locate(end->node(), end->offset(), 0.5);
    }
    // A unit given up (its route closes it, or the train ahead passed it):
    // another train's route runs through it, that train short of it, so it
    // is that route's now and stays (or is) open for it. rts_server.exe
    // closes only the open ones along what is left of a route; 2026-11-29:
    // trains one after another on one route (МЦД, 5-7 minutes apart), the
    // first's route ending or laid again closed the next one's signal, red
    // in front of it for a few seconds. Its script still shows what the
    // blocks give: STOP while the train ahead is in them.
    bool take_over(const std::uint32_t unit, const HeldRoute* from) {
        for (auto& [tid, other] : routes) {
            if (&other == from || other.shunting) continue;
            const auto at = unit_along(unit, other);
            if (!at) continue;
            const auto head = train_along(tid, other);
            if (!head || *at < *head + 2.0) continue;
            if (std::find(other.opened.begin(), other.opened.end(), unit) == other.opened.end()) other.opened.push_back(unit);
            note("signal unit " + std::to_string(unit) + " kept open for train " + std::to_string(tid) + "'s route");
            return true;
        }
        return false;
    }
    // A train's route laid anew (its next segment, another route): the units
    // the old one opened that the new one runs through stay open, taken over;
    // only the rest close (2026-11-28: closed and opened again, an exit still
    // ahead of the train went red for a moment, the КЛУБ braking on КЖ).
    void replace_route(HeldRoute& route, HeldRoute& old) {
        std::vector<std::uint32_t> kept;
        std::erase_if(old.opened, [&](const std::uint32_t unit) {
            if (signals && signals->unit_mode(unit) == simulation::UnitMode::open && unit_on(unit, route)) {
                kept.push_back(unit);
                return true;
            }
            return false;
        });
        close_signals(old);
        open_signals(route);
        route.opened.insert(route.opened.end(), kept.begin(), kept.end());
    }
    void open_signals(HeldRoute& route) {
        if (!signals || !signals->dispatched()) return;
        std::set<std::uint32_t> done;
        for (const auto& head : signals->heads()) {
            const auto unit = signals->unit_of_item(head.track_item);
            if (!head.placed || !unit || done.contains(*unit)) continue;
            std::size_t span = 0;
            const auto at = route.leg.locate(head.node, head.offset, 0, &span);
            if (!at || span >= route.leg.spans.size() || route.leg.spans[span].forward != head.forward) continue;
            done.insert(*unit);
            if (signals->unit_mode(*unit) != simulation::UnitMode::manual || signals->unit_pinned(*unit)) continue;
            if (route.shunting) {
                // The shunting white: RESTRICTING where its type has it.
                signals->hold_aspect(*unit, formats::SignalAspect::restricting, false);
                route.shunt_units.emplace_back(*unit, *at);
                continue;
            }
            signals->set_unit_mode(*unit, simulation::UnitMode::open);
            route.opened.push_back(*unit);
        }
    }
    // The dispatcher's segments (station routes, 0x450B) in their queue's
    // order (rts_server.exe's list at dword_54C630).
    struct Segment {
        std::uint32_t id{};
        std::uint32_t train{};
        std::size_t route{}; // StationRoutes::routes() index
        bool reverse = false, hold = false, reversed = false;
        std::uint32_t priority{};
        std::uint8_t state{};
        const StationRoutes::Path* path = nullptr; // the path it was set by (+36)
        std::uint16_t thrown{};
        float length{};
        bool left = false; // state 4 announced: dropped at the next step
        double laid_to = -1.0; // set part of the way: how far along its leg the train's route was laid
        std::string why;       // why the train's route could not be laid, noted once
    };
    std::vector<Segment> segments;
    const StationRoutes* station_routes = nullptr;
    [[nodiscard]] const StationRoutes::Route& route_of(const Segment& s) const { return station_routes->routes()[s.route]; }
    [[nodiscard]] static const simulation::RouteLeg* leg_of(const StationRoutes::Path* path, const bool reverse) {
        if (!path) return nullptr;
        const auto& leg = reverse ? path->backward : path->forward;
        return leg ? &*leg : nullptr;
    }
    // The route points it runs from and to.
    [[nodiscard]] std::optional<std::size_t> start_point(const Segment& s) const {
        return s.reverse ? route_of(s).end : route_of(s).start;
    }
    [[nodiscard]] std::optional<std::size_t> end_point(const Segment& s) const {
        return s.reverse ? route_of(s).start : route_of(s).end;
    }
    // The train's segment before `index` in the queue (0x46A06C).
    [[nodiscard]] std::optional<std::size_t> previous_segment(const std::size_t index) const {
        for (std::size_t i = index; i-- > 0;) {
            if (segments[i].train == segments[index].train) return i;
        }
        return std::nullopt;
    }
    // The vector nodes other trains than `train` stand on (a route goes
    // round them).
    [[nodiscard]] std::set<std::uint32_t> occupied_by_others(std::uint32_t train) const;
    // Where a train stands on the server's network: per vector node, the
    // stretch it covers.
    struct Covered {
        std::uint32_t node{};
        double low{}, high{};
    };
    [[nodiscard]] std::vector<Covered> extent(const simulation::Train& train) const {
        std::vector<Covered> out;
        const auto rear = train.rear_end();
        if (!rear) return out;
        auto node = rear->node();
        auto offset = rear->offset();
        bool forward = rear->forward();
        double remaining = train.length();
        for (int guard = 0; guard < 200 && remaining > 1e-6; ++guard) {
            const auto* info = network.node(node);
            if (!info) break;
            const double available = forward ? info->length - offset : offset;
            const double take = (std::min)(available, remaining);
            out.push_back(forward ? Covered{node, offset, offset + take} : Covered{node, offset - take, offset});
            remaining -= take;
            if (remaining <= 1e-6) break;
            simulation::MoveStop stop = simulation::MoveStop::completed;
            const auto step = simulation::next_vector_node(network, node, forward, stop);
            if (!step) break;
            node = step->node;
            forward = step->forward;
            const auto* next = network.node(node);
            offset = forward ? 0.0 : (next ? next->length : 0.0);
        }
        return out;
    }
    // Whether a train covers any of the leg between leg distances `from` and `to`.
    [[nodiscard]] bool covers(const std::vector<Covered>& covered, const simulation::RouteLeg& leg, const double from, const double to) const {
        for (const auto& span : leg.spans) {
            const double a = (std::max)(from, span.start);
            const double b = (std::min)(to, span.start + span.length());
            if (b < a) continue;
            const double o1 = span.forward ? span.from + (a - span.start) : span.from - (a - span.start);
            const double o2 = span.forward ? span.from + (b - span.start) : span.from - (b - span.start);
            const double low = (std::min)(o1, o2), high = (std::max)(o1, o2);
            for (const auto& c : covered) {
                if (c.node == span.node && c.high >= low && c.low <= high) return true;
            }
        }
        return false;
    }
    // Its end or cancellation closes those still open (0x4098F4).
    void close_signals(const HeldRoute& route) {
        if (!signals || !signals->dispatched()) return;
        for (const auto unit : route.opened) {
            if (signals->unit_mode(unit) != simulation::UnitMode::open || take_over(unit, &route)) continue;
            signals->set_unit_mode(unit, simulation::UnitMode::manual);
        }
        for (const auto& [unit, _] : route.shunt_units) close_shunt(unit);
        // The train's signal mode back to normal (SetSignalMode NORMAL).
        if (route.sim_train != 0) signals->set_train_settings(route.sim_train, simulation::TrainSignalSettings{.mode = simulation::SignalMode::normal});
    }
    // A unit a shunting order held white: back to its stop.
    void close_shunt(const std::uint32_t unit) {
        if (!signals || signals->unit_pinned(unit) || signals->unit_mode(unit) != simulation::UnitMode::manual) return;
        signals->hold_aspect(unit, formats::SignalAspect::stop, false);
    }
    std::map<std::uint32_t, HeldRoute> routes;
    // Routes by signals that waited for their junctions (another train's
    // route or a train on them, 2026-11-28: refused before, players asked
    // for them one after another as RTS's queue does): tried again each
    // second till set or cancelled.
    // Dropped when another route is laid or queued for the train, when it
    // changes hands, when it fails for another reason than busy junctions,
    // and after 10 minutes: a stale one set later over a newer route
    // (review of 2026-11-29).
    struct WaitingRoute {
        std::vector<std::vector<std::uint32_t>> stops;
        std::string why;
        double since{};
        std::uint32_t owner{};
        simulation::RouteLeg leg; // its way as planned, for the maps (renewed on each try)
    };
    void drop_waiting_route(const std::uint32_t train, const std::string& why) {
        if (waiting_routes.erase(train)) note("train " + std::to_string(train) + "'s waiting route dropped: " + why);
    }
    std::map<std::uint32_t, WaitingRoute> waiting_routes;
    std::function<std::string(std::uint32_t)> signal_namer; // a TDB signal item's name (the route database's)
    double next_route_retry = 0.0;
    bool retrying_route = false;
    std::optional<simulation::RouteLeg> retry_leg; // a retry's way, planned again
    [[nodiscard]] std::optional<std::uint32_t> holder(const std::uint32_t node) const {
        for (const auto& [train, route] : routes) {
            for (const auto& [junction, _] : route.junctions) {
                if (junction == node) return train;
            }
        }
        return std::nullopt;
    }
    // A route of another train than `train` through junction `node` that
    // passes it another way than `j` (another branch, or the same one the
    // other way: an opposing, hostile route); none when every other route
    // through it passes it the same way (trains following one another).
    [[nodiscard]] std::optional<std::uint32_t> holder_other_way(const std::uint32_t node, const std::uint32_t train,
                                                               const simulation::RouteJunction& j) const {
        for (const auto& [tid, route] : routes) {
            if (tid == train) continue;
            bool holds = false;
            for (const auto& [junction, _] : route.junctions) holds = holds || junction == node;
            if (!holds) continue;
            bool same = false;
            for (const auto& passed : route.leg.junctions) {
                if (passed.junction != node) continue;
                same = passed.branch == j.branch && passed.facing == j.facing;
                break;
            }
            if (!same) return tid;
        }
        return std::nullopt;
    }
    std::set<std::uint32_t> manual; // signal items the dispatcher holds
    struct Shown {
        float state{}, draw_state{}, speed{}, mode{};
        bool operator==(const Shown&) const = default;
    };
    std::vector<Shown> shown; // by head: what the players were last sent
    // By signal unit: what the consoles were last sent (0x4618).
    std::vector<net::SignalControl> units_sent;
    [[nodiscard]] net::SignalControl control_of(const std::uint32_t unit) const {
        return {.unit = unit,
                .aspect = static_cast<std::uint16_t>(signals->unit_aspect(unit)),
                .mode = static_cast<float>(static_cast<int>(signals->unit_mode(unit))),
                .pinned = static_cast<std::uint8_t>(signals->unit_pinned(unit) ? 1 : 0)};
    }
    double now{};
    double last_tick = -1.0;
    double next_time = 0.0;
    double signal_step = 0.0; // unspent seconds of the 0.05-s signal step
    double next_console = 0.0; // the consoles' next console_state
    std::optional<std::uint32_t> discord_players; // the players last told for Discord's party
    // Who asked a train's owner for its look (state_request), until when:
    // the answer reaches them wherever they are. A player's place is its
    // camera's (player_pos), not its train's: a client asks when it loads the
    // train, and its camera may then still be kilometres off (its first
    // place is where the camera started), so the 3-km rule dropped the answer.
    std::map<std::pair<std::uint32_t, std::uint32_t>, double> asked; // (train, user) -> until
    std::vector<std::string> log;

    Impl(simulation::TrackNetwork& n, simulation::SignalSystem* s) : network(n), signals(s) {}

    User* user_of(const ConnectionId connection) {
        const auto it = by_connection.find(connection);
        if (it == by_connection.end()) return nullptr;
        const auto user = users.find(it->second);
        return user == users.end() ? nullptr : &user->second;
    }
    User* user_named(const std::u16string_view nick) {
        for (auto& [_, user] : users) {
            if (user.nick == nick) return &user;
        }
        return nullptr;
    }
    Train* train(const std::uint32_t id) {
        const auto it = trains.find(id);
        return it == trains.end() ? nullptr : &it->second;
    }
    const Train* train(const std::uint32_t id) const {
        const auto it = trains.find(id);
        return it == trains.end() ? nullptr : &it->second;
    }
    [[nodiscard]] std::uint32_t free_train_id() const {
        std::uint32_t id = 1;
        while (trains.contains(id)) ++id;
        return id;
    }
    void note(std::string line) { log.push_back(std::move(line)); }

    // The train's server copy put where its record says.
    void place_sim(Train& t) {
        if (!t.run.train || !t.record.pos) return;
        std::string why;
        const auto front = net::train_front(network, t.record, &why);
        if (!front) {
            t.run.train->vacate();
            return;
        }
        if (!t.run.train->place(network, front->node, front->offset, front->forward, &why)) return;
        t.run.train->add_velocity(t.record.pos->speed - static_cast<float>(t.run.train->speed()));
    }

    // Whether `a` covers an end of `b` (their spans share track).
    [[nodiscard]] bool covers(const simulation::Train& a, const simulation::Train& b) {
        const auto rear = a.rear_end();
        const auto b_front = b.front_end();
        const auto b_rear = b.rear_end();
        if (!rear || !b_front || !b_rear) return false;
        const double length = a.length();
        const simulation::TrackLocation from{rear->node(), rear->offset(), rear->forward()}; // facing a's front
        for (const auto& end : {*b_front, *b_rear}) {
            for (const bool same : {true, false}) {
                const simulation::TrackLocation to{end.node(), end.offset(), same ? end.forward() : !end.forward()};
                if (const auto d = net::track_distance(network, from, to, length + 1.0); d && *d >= -0.5 && *d <= length + 0.5) return true;
            }
        }
        return false;
    }

    // Where a train is, for the players near it.
    [[nodiscard]] std::optional<Flat> where(const Train& t) const {
        if (!t.record.pos) return std::nullopt;
        const auto point = network.point(t.record.pos->node, t.record.pos->offset);
        if (!point) return std::nullopt;
        return flat(point->tile_x, point->tile_z, point->x, point->z);
    }

    [[nodiscard]] std::vector<net::JunctionState> junction_states() const {
        std::vector<net::JunctionState> out;
        for (std::uint32_t node = 1; node < network.node_count(); ++node) {
            const auto* n = network.node(node);
            const auto* state = network.junction(node);
            if (!n || n->kind != formats::TrackNodeKind::junction || !state) continue;
            out.push_back({.index = node - 1, .branch = state->selected, .lock = static_cast<std::uint8_t>(locked.contains(node) ? 1 : 0)});
        }
        return out;
    }

    [[nodiscard]] Shown shown_of(const simulation::SignalHead& head) const {
        // The field +96 is the head's `enabled`, which rts_server.exe sets to
        // its object's mode before each run: 0 manual, 1 open, 2 automatic
        // block (live capture 2026-11-05).
        const float mode = signals && signals->dispatched() ? head.enabled : manual.contains(head.track_item) ? 0.0f : 1.0f;
        return {.state = head.state, .draw_state = head.draw_state, .speed = head.speed, .mode = mode};
    }

    [[nodiscard]] std::vector<net::SignalHeadState> head_states() const {
        std::vector<net::SignalHeadState> out;
        if (!signals) return out;
        for (const auto& head : signals->heads()) {
            const auto s = shown_of(head);
            out.push_back({.item = head.track_item, .semaphore = 0, .state = s.state, .draw_state = s.draw_state, .value_92 = 0.0f,
                           .mode = s.mode, .speed = s.speed});
        }
        return out;
    }
};

GameServer::GameServer(Transport& transport, ServerOptions options, simulation::TrackNetwork& network, simulation::SignalSystem* signals)
    : impl_(std::make_unique<Impl>(network, signals)), transport_(transport), options_(std::move(options)), time_(options_.time_of_day) {
    // The weather it starts with (the start form's, --weather; openrts_weather).
    weather_.weather = options_.storm ? 3 : options_.weather;
    // The switches stay where the dispatcher, a route or a player set them:
    // not back to MainRoute behind each train (TrackNetwork::set_switches_stay).
    network.set_switches_stay(true);
    weather_.dynamic = options_.weather_dynamic ? 1 : 0;
    weather_.seed = options_.weather_seed ? options_.weather_seed : static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count()) | 1u;

    if (signals) {
        // The players' trains run the heads ahead of both ends (RTS train kinds 1 and 4).
        signals->set_player([this](const simulation::Train& train) {
            for (const auto& [_, t] : impl_->trains) {
                // A train the server runs too (2026-11-30: its DLLs got no
                // signal ahead, the КЛУБ white, the САУТ dead).
                if (t.run.train.get() == &train) return t.record.kind == kind_player || t.by_server;
            }
            return false;
        });
        signals->update({}, simulation::train_step);
        for (const auto& head : signals->heads()) impl_->shown.push_back(impl_->shown_of(head));
    }
}

GameServer::~GameServer() = default;

// ---- sending -----------------------------------------------------------------

namespace {

net::Bytes assign_package(const std::uint32_t train, const bool mine, const std::uint32_t number, const std::uint16_t subtype,
                          const std::uint16_t kind) {
    return package(P(Package::train_assign), [&](net::WireWriter& w) {
        w.u32(train);
        w.u8(mine ? 1 : 0);
        w.u32(number);
        w.u16(subtype);
        w.u16(kind);
    });
}

net::Bytes info_package(const net::SnapshotTrain& t, const std::uint32_t number) {
    return package(P(Package::train_info), [&](net::WireWriter& w) {
        w.u32(t.id);
        w.u16(t.kind);
        w.u16(t.subtype);
        w.u32(number);
        w.u8(t.state);
        w.u32(0); // no path
    });
}

net::Bytes junction_package(const net::JunctionState& j) {
    return package(P(Package::junction), [&](net::WireWriter& w) {
        w.u32(j.index);
        w.u32(j.branch);
        w.u8(j.lock);
    });
}

net::Bytes head_package(const net::SignalHeadState& h) {
    return package(P(Package::signal_head), [&](net::WireWriter& w) {
        w.u32(h.item);
        w.u16(h.semaphore);
        w.f32(h.state);
        w.f32(h.draw_state);
        w.f32(h.value_92);
        w.f32(h.mode);
        w.f32(h.speed);
    });
}

net::Bytes time_package(const double seconds) {
    return package(P(Package::time), [&](net::WireWriter& w) { w.f32(static_cast<float>(seconds)); });
}

// A train as it goes to players joining it in play: 0x4607, 0x4603, the
// names, 0x4606 (the snapshot's order).
net::Bytes train_packages(const net::SnapshotTrain& record) {
    net::Snapshot one;
    one.trains.push_back(record);
    one.trains.back().assign.reset();
    return net::write_snapshot(one);
}

net::Bytes pos_package(const net::SnapshotTrain& t) {
    return framed(P(Package::train_pos), net::encode_train_pos(t.id, *t.pos));
}

} // namespace

// ---- the transport's events ------------------------------------------------------

void GameServer::connected(const ConnectionId connection, std::string address) { impl_->fresh[connection] = std::move(address); }

void GameServer::closed(const ConnectionId connection) {
    auto& impl = *impl_;
    impl.fresh.erase(connection);
    auto* user = impl.user_of(connection);
    impl.by_connection.erase(connection);
    if (!user || user->connection != connection) return;
    impl.note("user " + utf8(user->nick) + " left");
    user->connection = 0;
    user->playing = false;
    user->position.reset();
    user->udp_token = 0;
    // A helper's help ends with him (an owner stays one, away); an
    // engineer's helpers stop with him, his train's other owners wait for
    // him (owner_away: it stands).
    end_helping(*user, net::HelperState::ended, user->owners());
    user->away_told = 0;
    for (auto& [_, other] : impl.users) {
        if (!other.helping && !other.asking) continue;
        auto t = impl.trains.find(other.helping ? other.helping : other.asking);
        if (t == impl.trains.end() || t->second.owner != user->id) continue;
        const bool owner = other.owners() && t->second.owner_entry(other.id) != nullptr;
        end_helping(other, owner ? net::HelperState::owner_away : net::HelperState::ended, owner);
        if (owner) other.away_told = t->first;
    }
    // Its trains stand where they are for the others (nobody drives them now).
    for (auto& [id, t] : impl.trains) {
        if (t.owner != user->id || t.record.stands || !t.record.pos) continue;
        t.record.stands = true;
        t.record.pos->speed = 0.0f;
        t.record.pos->acceleration = 0.0f;
        t.stood_at = impl.now;
        for (auto& [_, other] : impl.users) {
            if (!other.playing || !other.connection) continue;
            transport_.send(other.connection, framed(P(Package::train_stands), net::encode_train_id(id)));
        }
    }
}

void GameServer::received(const ConnectionId connection, const std::uint16_t id, const net::ByteView body) {
    auto& impl = *impl_;
    const auto send_to = [&](const User& user, net::Bytes bytes) {
        if (user.connection) transport_.send(user.connection, std::move(bytes));
    };
    const auto to_playing = [&](const net::Bytes& bytes, const std::uint32_t except) {
        for (auto& [uid, user] : impl.users) {
            if (uid != except && user.playing && user.connection) transport_.send(user.connection, bytes);
        }
    };

    // The login (rts_server.exe 0x4436C8): the first package fixes the kind.
    if (const auto fresh = impl.fresh.find(connection); fresh != impl.fresh.end()) {
        const auto address = fresh->second;
        impl.fresh.erase(fresh);
        const auto refuse = [&](const std::uint16_t code, const std::string& why) {
            transport_.send(connection, code_only(code));
            transport_.close(connection);
            impl.note(address + ": refused (" + why + ")");
        };
        const bool console = id == P(Package::console_login);
        if (!console && id != P(Package::login)) return refuse(P(Package::not_a_login), "not a login");
        net::WireReader r(body);
        const auto version = r.u16();
        const auto length = r.u16();
        std::u16string nick;
        for (std::uint16_t i = 0; i < length && r.ok(); ++i) nick.push_back(static_cast<char16_t>(r.u16()));
        if (!r.ok()) return refuse(P(Package::drop_bad), "a short login");
        // openRTS's console: its password after the nick's zero.
        std::u16string password;
        if (console && r.remaining() >= 2) {
            r.u16();
            if (r.remaining() >= 2) password = r.text_u16();
        }
        if (version != protocol_version) return refuse(P(Package::bad_version), "protocol " + std::to_string(version));
        if (nick.empty() || nick.size() > 15) {
            transport_.close(connection);
            impl.note(address + ": refused (a nickname of " + std::to_string(nick.size()) + " characters)");
            return;
        }
        // A console: openRTS's (rts_server_DSP.exe expects 0x4501.. replies
        // that are not read yet). From this computer any; from another with
        // the dispatcher password (and a nick allowed, when nicks are given).
        if (console && !options_.consoles) return refuse(P(Package::not_admitted), "a dispatcher console: not taken");
        if (console) {
            const bool local = address.rfind("127.", 0) == 0 || address.rfind("::1", 0) == 0 || address.rfind("::ffff:127.", 0) == 0;
            if (!local) {
                if (options_.dispatcher_password.empty()) {
                    return refuse(P(Package::not_admitted), "a dispatcher console from another computer: the server has no dispatcher password");
                }
                if (utf8(password) != options_.dispatcher_password) return refuse(P(Package::wrong_password), "a dispatcher console: a wrong password");
                bool allowed = options_.dispatchers.empty();
                for (const auto& name : options_.dispatchers) allowed = allowed || name == utf8(nick);
                if (!allowed) return refuse(P(Package::not_admitted), "a console that is not a dispatcher (--dispatcher)");
            }
        }
        auto* user = impl.user_named(nick);
        if (user && user->console != console && user->connection) return refuse(P(Package::nick_busy), "the nick is taken");
        if (!user && !options_.admit && !console) return refuse(P(Package::not_admitted), "no new players");
        if (!user && !console && options_.max_players > 0 && players_connected() >= options_.max_players) {
            return refuse(P(Package::not_admitted), "all " + std::to_string(options_.max_players) + " places taken");
        }
        if (!user) {
            const auto uid = impl.next_user++;
            user = &impl.users[uid];
            user->id = uid;
            user->nick = nick;
        } else if (user->connection) {
            // The same name again: the new connection takes the user over
            // (rts_server.exe "User N reconnected"), the old one is closed.
            impl.by_connection.erase(user->connection);
            transport_.close(user->connection);
        }
        user->connection = connection;
        user->address = address;
        user->playing = false;
        user->away_told = 0;
        user->console = console;
        // Another program may log in under the name: it says hello again.
        user->openrts = false;
        impl.by_connection[connection] = user->id;

        net::WireWriter reply;
        reply.u16(P(Package::login));
        reply.u16(protocol_version);
        reply.text_u16(options_.description);
        reply.u8(options_.season);
        reply.u8(options_.weather);
        reply.text_u16(net::from_utf8(options_.route_id));
        reply.u32(options_.counts.nodes);
        reply.u32(options_.counts.items);
        reply.u32(options_.counts.substations);
        reply.u32(options_.counts.sections);
        transport_.send(connection, reply.take());
        impl.note((console ? "dispatcher " : "user ") + utf8(nick) + " (" + std::to_string(user->id) + ") logged in from " + address);
        if (console) return; // it asks for the world at once

        // A placement's trains put back for this nick (the server started
        // again): his again, as before (2026-11-21).
        for (auto& [tid, t] : impl.trains) {
            if (t.waiting_owner.empty() || t.waiting_owner != nick || t.owner != 0) continue;
            t.waiting_owner.clear();
            t.owner = user->id;
            if (t.record.kind != kind_player) {
                t.record.kind = kind_player;
                const auto info = info_package(t.record, t.number);
                for (auto& [uid, other] : impl.users)
                    if (uid != user->id && other.playing && other.connection) transport_.send(other.connection, info);
            }
            impl.note("train " + std::to_string(tid) + " is " + utf8(nick) + "'s again (a placement)");
        }
        // The menu waits for the dispatcher's assignment; a player coming
        // back gets its trains again.
        for (const auto& [tid, t] : impl.trains) {
            if (t.owner == user->id) send_to(*user, assign_package(tid, true, t.number, t.record.subtype, t.record.kind));
        }
        return;
    }

    auto* user = impl.user_of(connection);
    if (!user) return;

    // Flood control (rts_server.exe): two counters in 5-s windows.
    if (impl.now - user->window_start >= flood_window) {
        user->window_start = impl.now;
        user->window_all = user->window_sound = 0;
    }
    ++user->window_all;
    if (id == P(Package::sound_trigger) || id == P(Package::sound_state) || id == P(Package::sound_values)) ++user->window_sound;
    if (user->window_all > flood_all || user->window_sound > flood_sound) {
        transport_.send(connection, code_only(P(Package::flooding)));
        transport_.close(connection);
        impl.note("user " + utf8(user->nick) + " flooded: dropped");
        return;
    }

    const auto relay = [&](const std::uint32_t except) { to_playing(framed(id, body), except); };

    // An openRTS player (right after its login, in the menu): the answer
    // tells it the server is openRTS's too.
    if (id == P(Package::openrts_hello)) {
        const auto features = net::decode_openrts_hello(body);
        if (!features || user->console) return;
        if (!user->openrts) impl.note("user " + utf8(user->nick) + " plays openRTS");
        user->openrts = true;
        user->features = *features;
        send_to(*user, hello_answer());
        offer_udp(*user);
        // Its trains' own states, for its openRTS to put back (0x45FB).
        for (const auto& [tid, t] : impl.trains) {
            if (t.owner != user->id || t.own_state.empty()) continue;
            for (const auto& part : net::encode_train_state(tid, t.own_state)) send_to(*user, framed(P(Package::openrts_train_state), part));
        }
        if (user->playing) {
            send_to(*user, framed(P(Package::openrts_weather), net::encode_openrts_weather(weather_)));
            send_to(*user, framed(P(Package::openrts_clock), net::encode_openrts_clock({.speed = speed_, .season = options_.season})));
        }
        return;
    }

    // A player's train passed a signal at danger (openRTS players): the
    // journal and every console.
    if (id == P(Package::openrts_signal_passed)) {
        net::WireReader r(body);
        const auto train = r.u32();
        const auto item = r.u32();
        const auto aspect = r.u8();
        const auto* t = r.ok() ? impl.train(train) : nullptr;
        if (!t || t->owner != user->id) return;
        std::string name = impl.signal_namer ? impl.signal_namer(item) : std::string{};
        if (name.empty()) name = "item " + std::to_string(item);
        const auto text = "!!! train " + std::to_string(train) + " (№" + std::to_string(t->number) + ", " + utf8(user->nick) +
                          ") passed signal " + name + " at " + (aspect == 0 ? "STOP" : "STOP_AND_PROCEED");
        impl.note(text);
        for (auto& [_, other] : impl.users)
            if (other.console && other.connection)
                transport_.send(other.connection, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8(text)); }));
        return;
    }

    // A train's motion 10 times a second (0x45EE, the fast positions): to
    // the other openRTS players, for a PLAYER train the server knows; off,
    // dropped (the players are told not to send it).
    if (id == P(Package::openrts_train_motion)) {
        if (!options_.fast_positions) return;
        const auto m = net::decode_openrts_motion(body);
        auto* t = m ? impl.train(m->train) : nullptr;
        if (!t || t->record.kind != kind_player) return;
        // Its driver's cab end and the way it moves (the console's routes).
        if (t->owner == user->id) {
            if (m->rear_cab != 0xFF && m->rear_cab != t->rear_cab) {
                t->rear_cab = m->rear_cab;
                impl.note("train " + std::to_string(m->train) + " driven from its " + (m->rear_cab ? "rear" : "front") + " cab");
            }
            if (m->cab_car != 0xFFFF) t->cab_car = m->cab_car;
            if (std::abs(m->speed) > 0.01f) {
                t->last_sign = m->speed < 0.0f ? -1 : 1;
                t->backing_set.reset(); // moving, its way is what it does
            }
        }
        const auto bytes = framed(id, body);
        for (auto& [uid, other] : impl.users) {
            if (uid == user->id || !other.playing || !other.connection || !other.openrts) continue;
            // By UDP while that player's hellos come (experimental), else TCP.
            if (options_.udp_positions && other.udp_token != 0 && transport_.send_datagram(other.connection, bytes)) continue;
            transport_.send(other.connection, bytes);
        }
        return;
    }
    // A car menu item done (0x45FE): to the other openRTS players.
    if (id == P(Package::openrts_car_action)) {
        const auto bytes = framed(id, body);
        for (auto& [uid, other] : impl.users)
            if (uid != user->id && other.playing && other.connection && other.openrts) transport_.send(other.connection, bytes);
        return;
    }
    // A cab's doors from the engineer or a helper (0x45FD): to the other
    // openRTS players (theirs take it for the train they are on).
    if (id == P(Package::openrts_cab_doors)) {
        const auto bytes = framed(id, body);
        for (auto& [uid, other] : impl.users)
            if (uid != user->id && other.playing && other.connection && other.openrts) transport_.send(other.connection, bytes);
        return;
    }
    // A train's passenger doors from its owner's openRTS (0x45FC): to the
    // other openRTS players and the consoles (not to rts1.exe).
    if (id == P(Package::openrts_doors)) {
        net::WireReader r(body);
        const auto* t = impl.train(r.u32());
        if (!r.ok() || !t || t->owner != user->id) return;
        const auto bytes = framed(id, body);
        for (auto& [uid, other] : impl.users)
            if (uid != user->id && other.playing && other.connection && (other.openrts || other.console)) transport_.send(other.connection, bytes);
        return;
    }
    // A train's own state from its owner's openRTS, in parts (0x45FB).
    if (id == P(Package::openrts_train_state)) {
        const auto part = net::decode_train_state(body);
        if (!part || part->parts > 64) return;
        auto* t = impl.train(part->train);
        if (!t || t->owner != user->id) return;
        auto& parts = impl.state_parts[part->train];
        if (part->part == 0) parts.assign(part->parts, {});
        if (parts.size() != part->parts) return;
        parts[part->part] = part->bytes;
        if (part->part + 1u != part->parts) return;
        net::Bytes whole;
        for (const auto& p : parts) whole.insert(whole.end(), p.begin(), p.end());
        impl.state_parts.erase(part->train);
        t->own_state = std::move(whole);
        return;
    }

    // The startup data: only for a player with a train, or one coming back;
    // an openRTS player walks in without one (to look round, to help another:
    // docs/server.md, "Helpers").
    if (id == P(Package::snapshot)) {
        bool owns = false;
        for (const auto& [_, t] : impl.trains) owns = owns || t.owner == user->id;
        if (user->playing || (!owns && !user->played && !user->console && !user->openrts)) {
            send_to(*user, code_only(P(Package::snapshot_again)));
            return;
        }
        net::Snapshot s;
        s.root = true;
        s.complete = true;
        s.time = static_cast<float>(time_);
        s.junctions = impl.junction_states();
        s.signals = impl.head_states();
        // The line as the dispatcher set it (the rest as the route's files).
        for (const auto& [sid, told] : impl.substation_told) {
            const auto* sub = impl.electro ? impl.electro->substation(sid) : nullptr;
            s.substations.push_back(
                {.id = sid, .flags = told.first ? 1u : 0u, .voltage = told.second > 0.0f ? told.second : sub ? sub->voltage : 0.0f});
        }
        for (const auto& [section, source] : impl.section_told) s.sections.push_back({.section = section, .source = source});
        for (const auto& [tid, t] : impl.trains) {
            auto record = t.record;
            record.assign.reset();
            if (t.owner == user->id) record.assign = net::TrainAssign{.mine = 1, .number = t.number, .subtype = record.subtype, .kind = record.kind};
            s.trains.push_back(std::move(record));
        }
        for (const auto& [uid, other] : impl.users) {
            if (uid == user->id || !other.playing || !other.position || other.position->size() < 44) continue;
            // The record: the user's id, its place from the train on, its name (32 bytes).
            net::WireWriter w;
            w.u32(uid);
            w.bytes(net::ByteView(*other.position).subspan(4, 40));
            const auto name = other.nick.substr(0, 15);
            for (std::size_t i = 0; i < 16; ++i) w.u16(i < name.size() ? static_cast<std::uint16_t>(name[i]) : 0);
            net::WireReader r(w.data());
            net::PlayerRecord p;
            p.user = r.u32();
            p.train = r.u32();
            p.value_8 = r.u32();
            p.value_12 = r.u32();
            for (auto& v : p.position) v = r.f32();
            p.value_28 = r.u32();
            for (auto& v : p.direction) v = r.f32();
            const auto bytes = r.bytes(p.name.size());
            std::copy(bytes.begin(), bytes.end(), p.name.begin());
            s.players.push_back(p);
        }
        if (paused_) s.pause = 1;
        send_to(*user, net::write_snapshot(s));
        if (user->openrts || user->console) {
            send_to(*user, framed(P(Package::openrts_weather), net::encode_openrts_weather(weather_)));
            send_to(*user, framed(P(Package::openrts_clock), net::encode_openrts_clock({.speed = speed_, .season = options_.season})));
        }
        // A console gets every signal unit's 0x4618 and every segment's
        // 0x450B (rts_server.exe 0x41733C).
        if (user->console && impl.signals && impl.signals->dispatched()) {
            for (std::uint32_t u = 0; u < impl.signals->unit_count(); ++u) {
                send_to(*user, framed(P(Package::signal_control), net::encode_signal_control(impl.control_of(u))));
            }
        }
        if (user->console) {
            for (std::size_t i = 0; i < impl.segments.size(); ++i) {
                send_to(*user, framed(P(Package::route_segment), net::encode_route_segment(segment_record(i))));
            }
        }
        user->playing = true;
        user->played = true;
        impl.note("user " + utf8(user->nick) + " got the world: " + std::to_string(s.trains.size()) + " trains");
        return;
    }
    if (!user->playing) return;

    if (id == P(Package::console_command)) {
        if (!user->console) return;
        net::WireReader r(body);
        const auto line = utf8(r.text_u32());
        if (!r.ok()) return;
        impl.note(utf8(user->nick) + "> " + line);
        auto answer = console_commands_ ? console_commands_(line) : std::string("this server takes no commands");
        send_to(*user, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8(answer)); }));
        impl.next_console = 0.0; // the state at once
        return;
    }

    // A console's train form: the train's name and notes (0x461A; RTS's
    // console sends them so, the server to everyone).
    if (user->console && id == P(Package::train_names)) {
        net::WireReader r(body);
        const auto train = r.u32();
        auto name = r.text_u32();
        auto notes = r.text_u32();
        if (!r.ok()) return;
        std::string result;
        if (!set_names(train, std::move(name), std::move(notes), result)) impl.note(utf8(user->nick) + ": " + result);
        return;
    }
    // A console's hand on the line (RTS's console's own packages).
    if (user->console && id == P(Package::substation)) {
        if (const auto s = net::decode_substation(body)) {
            std::string result;
            if (!set_substation(s->id, (s->flags & 1u) != 0, s->voltage, result)) impl.note(utf8(user->nick) + ": " + result);
        }
        return;
    }
    if (user->console && id == P(Package::section_source)) {
        if (const auto s = net::decode_section_source(body)) {
            std::string result;
            if (!set_section_source(s->section, s->source, result)) impl.note(utf8(user->nick) + ": " + result);
        }
        return;
    }
    // A console's RTS packages (Legacy): its hand route and its junctions.
    if (user->console && id == P(Package::route_left)) {
        net::WireReader r(body);
        const auto train = r.u32();
        const auto length = r.f32();
        const auto flag = r.u8();
        if (!r.ok()) return;
        std::string result;
        if (length < 0.0f) {
            if (!cancel_route(train, result)) impl.note(utf8(user->nick) + ": " + result);
        } else if (!lay_route(train, length, (flag & 1) != 0, result)) {
            impl.note(utf8(user->nick) + ": " + result);
            send_to(*user, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8("error: " + result)); }));
        }
        impl.next_console = 0.0;
        return;
    }
    // A console's signal control (0x4618, rts_server.exe 0x40FB90): the unit
    // takes the mode; manual holds the aspect given, the dispatcher's when
    // the flag is set. The change goes to everyone with the next step.
    if (user->console && id == P(Package::signal_control)) {
        const auto control = net::decode_signal_control(body);
        if (!control) return;
        std::string error;
        if (!control_signal_unit(*control, error)) {
            impl.note(utf8(user->nick) + ": " + error);
            send_to(*user, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8("error: " + error)); }));
        }
        return;
    }
    // A console's segment (0x450B, rts_server.exe 0x454194 / 0x469804): its
    // station route by ID, checked against the route database by its
    // station and its start point's tile; the answer is 0x450C.
    if (user->console && id == P(Package::route_segment)) {
        const auto segment = net::decode_route_segment(body);
        if (!segment) return;
        std::string error;
        std::optional<std::uint32_t> made;
        const auto* route = impl.station_routes ? impl.station_routes->route(segment->route) : nullptr;
        bool same = route != nullptr && net::from_utf8(route->data->station) == segment->station;
        if (same && route->start) {
            const auto& position = impl.station_routes->points()[*route->start].data->point1.position;
            same = static_cast<std::int16_t>(position.tile_x) == segment->tile_x && static_cast<std::int16_t>(position.tile_z) == segment->tile_z;
        }
        if (!same) {
            error = "station route " + std::to_string(segment->route) + " of " + utf8(segment->station) + " is not this route database's";
        } else {
            made = add_segment({.train = segment->train,
                                .route = segment->route,
                                .reverse = segment->reverse != 0,
                                .hold = segment->hold != 0,
                                .reversed = segment->reversed != 0,
                                .priority = segment->priority},
                               error);
        }
        if (!made) impl.note(utf8(user->nick) + ": " + error);
        send_to(*user, framed(P(Package::route_segment_reply),
                              net::encode_route_segment_reply({.request = segment->id,
                                                               .id = made.value_or(0),
                                                               .ok = static_cast<std::uint8_t>(made ? 1 : 0),
                                                               .text = made ? std::u16string{} : net::from_utf8(error)})));
        return;
    }
    // openRTS's console asks what a train can take next (the window's
    // "Станционные маршруты"): the answer is console_next_reply.
    if (user->console && id == P(Package::console_next)) {
        const auto ask = net::decode_console_next_ask(body);
        if (!ask) return;
        send_to(*user, framed(P(Package::console_next_reply), net::encode_console_next(next_routes(ask->train, ask->back))));
        return;
    }
    // openRTS's console sets a route on its map as the server's own map does
    // (preview, set, fetch the request to edit): console_route_reply.
    if (user->console && id == P(Package::console_route)) {
        const auto ask = net::decode_console_route_ask(body);
        if (!ask) return;
        const auto spot = [](const net::ConsoleRouteSpot& s) { return simulation::TrackLocation{.node = s.node, .offset = s.offset}; };
        RouteRequest request;
        request.rear_first = ask->rear_first;
        request.shunting = ask->shunting;
        if (ask->end) request.end = spot(*ask->end);
        for (const auto& v : ask->via) request.via.push_back(spot(v));
        for (const auto& [node, branch] : ask->branches) request.branches[node] = branch;
        net::ConsoleRouteAnswer answer{.kind = ask->kind, .train = ask->train};
        if (ask->kind == net::ConsoleRouteAsk::Kind::fetch) {
            if (const auto kept = route_request(ask->train)) {
                request = *kept;
                net::ConsoleRouteAsk echo{.kind = net::ConsoleRouteAsk::Kind::fetch, .train = ask->train,
                                          .rear_first = kept->rear_first, .shunting = kept->shunting};
                if (kept->end) echo.end = net::ConsoleRouteSpot{kept->end->node, kept->end->offset};
                for (const auto& v : kept->via) echo.via.push_back({v.node, v.offset});
                for (const auto& [node, branch] : kept->branches) echo.branches.emplace_back(node, branch);
                answer.request = std::move(echo);
            }
        }
        if (ask->kind == net::ConsoleRouteAsk::Kind::set) {
            std::string result;
            answer.ok = set_requested_route(ask->train, request, result);
            answer.message = net::from_utf8(result);
            impl.note(utf8(user->nick) + ": " + result);
        }
        if (ask->kind != net::ConsoleRouteAsk::Kind::set || answer.ok) {
            const auto preview = preview_route(ask->train, request);
            if (ask->kind != net::ConsoleRouteAsk::Kind::set) {
                answer.ok = preview.ok;
                answer.message = net::from_utf8(preview.error);
            }
            if (preview.ok) {
                for (const auto& s : preview.leg.spans) answer.spans.push_back({.node = s.node, .forward = s.forward, .from = s.from, .to = s.to});
                answer.junctions = static_cast<std::uint32_t>(preview.leg.junctions.size());
            }
        }
        send_to(*user, framed(P(Package::console_route_reply), net::encode_console_route_answer(answer)));
        return;
    }
    // Its cancel (0x450D, 0x469C68): the answer is 0x450C.
    if (user->console && id == P(Package::route_segment_cancel)) {
        net::WireReader r(body);
        const auto segment = r.u32();
        if (!r.ok()) return;
        std::string error;
        const bool ok = cancel_segment(segment, error);
        send_to(*user, framed(P(Package::route_segment_reply),
                              net::encode_route_segment_reply({.request = segment,
                                                               .id = 0,
                                                               .ok = static_cast<std::uint8_t>(ok ? 1 : 0),
                                                               .text = ok ? std::u16string{} : net::from_utf8(error)})));
        return;
    }
    if (user->console && id == P(Package::junction)) {
        net::WireReader r(body);
        const auto index = r.u32();
        const auto branch = r.u32();
        if (!r.ok()) return;
        std::string error;
        if (!set_junction(index + 1, branch, std::nullopt, error)) {
            send_to(*user, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8("error: " + error)); }));
        }
        return;
    }

    if (id == P(Package::console_place)) {
        if (!user->console) return;
        const auto place = net::decode_console_place(body);
        if (!place) return;
        impl.note(utf8(user->nick) + "> place " + utf8(place->consist) + " (" + std::to_string(place->cars.size()) + " cars)");
        auto answer = console_place_ ? console_place_(*place) : std::string("this server takes no consists");
        send_to(*user, package(P(Package::console_reply), [&](net::WireWriter& w) { w.text_u32(net::from_utf8(answer)); }));
        impl.next_console = 0.0;
        return;
    }

    switch (id) {
    // Relayed to everyone else, unread.
    case P(Package::joint_action):
    case P(Package::object_state):
    case P(Package::object_sound):
    case P(Package::car_action):
        relay(user->id);
        return;
    // Relayed and kept.
    case P(Package::car_cargo): {
        net::WireReader r(body);
        const auto tid = r.u32();
        const auto car = r.u32();
        if (auto* t = impl.train(tid); t && r.ok()) {
            std::erase_if(t->record.cargo, [&](const net::Bytes& b) {
                net::WireReader k(b);
                return k.u32() == tid && k.u32() == car;
            });
            t->record.cargo.emplace_back(body.begin(), body.end());
        }
        relay(user->id);
        return;
    }
    case P(Package::derail): {
        net::WireReader r(body);
        if (auto* t = impl.train(r.u32()); t && r.ok()) t->record.derail = net::Bytes(body.begin(), body.end());
        relay(user->id);
        return;
    }
    case P(Package::train_wake): {
        // A STATIC train set moving becomes LOOSE (0x4605 to everyone).
        net::WireReader r(body);
        if (auto* t = impl.train(r.u32()); t && r.ok() && t->record.kind == kind_static) {
            t->record.kind = kind_loose;
            to_playing(info_package(t->record, t->number), 0);
        }
        relay(user->id);
        return;
    }
    // The looks, lights and sounds: to the players within 3 km of the train.
    // A car's whole view (openrts_car_view) only to players who take it;
    // they have its lights from it alone, not light by light (car_light)
    // when its owner sends it (2026-11-29).
    case P(Package::car_light):
    case P(Package::sound_trigger):
    case P(Package::sound_state):
    case P(Package::car_state):
    case P(Package::sound_values):
    case P(Package::openrts_car_view): {
        net::WireReader r(body);
        const auto* t = impl.train(r.u32());
        if (!t || !r.ok()) return; // RTS sends nothing for a train it does not know
        const auto at = impl.where(*t);
        const auto bytes = framed(id, body);
        const bool view = id == P(Package::openrts_car_view);
        const bool light = id == P(Package::car_light);
        for (auto& [uid, other] : impl.users) {
            if (uid == user->id || !other.playing || !other.connection) continue;
            if (view && !other.views()) continue;
            if (light && user->views() && other.views()) continue;
            const auto there = other.where();
            const auto asked = impl.asked.find({t->record.id, uid});
            const bool answer = asked != impl.asked.end() && asked->second >= impl.now;
            if (!answer && at && there && std::hypot(at->x - there->x, at->z - there->z) > look_range) continue;
            transport_.send(other.connection, bytes);
        }
        return;
    }
    case P(Package::helper): {
        const auto note = net::decode_helper_note(body);
        if (!note || !user->openrts) return;
        using net::HelperKind;
        using net::HelperState;
        if (note->kind == HelperKind::ask) {
            // 0: he helps no more, an owner gives his share of it up.
            if (note->train == 0 && user->helping)
                if (auto* left = impl.train(user->helping)) std::erase_if(left->owners, [&](const Train::Owner& o) { return o.user == user->id; });
            // Coming aboard (a door): an owner stays one of the train he
            // was on (testers 2026-12-02: out on foot and back through a
            // door, the second engineer of a double heading was a guest,
            // and lost his engine at the cut).
            end_helping(*user, HelperState::ended, note->train != 0);
            if (note->train == 0) return;
            auto* t = impl.train(note->train);
            // One of its owners comes aboard as one, whatever its doors, in
            // the car he came in by.
            if (user->owners() && t)
                if (auto* entry = t->owner_entry(user->id)) {
                    if (note->seat != 0) entry->seat = note->seat;
                    start_helping(*user, note->train);
                    return;
                }
            // A server with owners (stage 2): anyone may come aboard, through
            // a door an owner's "doors" right opens, or a multiple unit's
            // passenger doors standing open; nobody asks the engineer.
            if (user->owners() && t && (t->owner || t->by_server) && t->owner != user->id) {
                const auto rights = rights_on(*t, *user);
                const bool open = (note->value & 1) != 0;
                if (!(rights & net::rights_doors) && !open) {
                    send_helper(*user, {.kind = HelperKind::helping, .train = note->train, .value = static_cast<std::uint8_t>(HelperState::refused)});
                    impl.note("user " + utf8(user->nick) + " may not come aboard train " + std::to_string(note->train) + ": its doors are shut");
                    return;
                }
                user->guest_rights = rights;
                user->guest_seat = note->seat;
                start_helping(*user, note->train);
                return;
            }
            // A train the server runs: at its controls at once (the
            // server's helper, as its engineer is).
            if (t && t->by_server) {
                start_helping(*user, note->train);
                return;
            }
            const auto engineer = t && t->owner ? impl.users.find(t->owner) : impl.users.end();
            if (!t || engineer == impl.users.end() || engineer->second.id == user->id || !engineer->second.playing
                || !engineer->second.connection || !engineer->second.openrts) {
                send_helper(*user, {.kind = HelperKind::helping, .train = note->train, .value = static_cast<std::uint8_t>(HelperState::cannot)});
                impl.note("user " + utf8(user->nick) + " cannot help on train " + std::to_string(note->train));
                return;
            }
            user->asking = note->train;
            send_helper(engineer->second, {.kind = HelperKind::asked, .train = note->train, .user = user->id, .nick = user->nick});
            send_helper(*user, {.kind = HelperKind::helping, .train = note->train, .user = engineer->second.id,
                                .value = static_cast<std::uint8_t>(HelperState::waiting), .nick = engineer->second.nick});
            impl.note("user " + utf8(user->nick) + " asks to help " + utf8(engineer->second.nick) + " on train " +
                      std::to_string(note->train));
            return;
        }
        if (note->kind == HelperKind::rights) {
            if (note->nick.empty() || note->nick == user->nick) return;
            const auto bits = static_cast<std::uint8_t>(note->value & (net::rights_doors | net::rights_controls));
            if (bits) user->grants[note->nick] = bits;
            else user->grants.erase(note->nick);
            // A guest aboard his trains: his rights as they are now.
            for (auto& [uid, other] : impl.users) {
                if (other.nick != note->nick || !other.helping) continue;
                const auto* on = impl.train(other.helping);
                if (!on || on->owner_entry(uid) || !(on->owner == user->id || on->owner_entry(user->id))) continue;
                other.guest_rights = rights_on(*on, other);
                start_helping(other, other.helping);
            }
            return;
        }
        if (note->kind == HelperKind::answer || note->kind == HelperKind::drop) {
            const auto helper = impl.users.find(note->user);
            if (helper == impl.users.end()) return;
            const auto on = helper->second.helping ? helper->second.helping : helper->second.asking;
            const auto* t = impl.train(on);
            if (!t || t->owner != user->id || on != note->train) return;
            if (note->kind == HelperKind::answer && note->value != 0 && helper->second.asking == on) {
                start_helping(helper->second, on);
            } else {
                end_helping(helper->second, note->kind == HelperKind::answer && helper->second.asking ? HelperState::refused : HelperState::ended);
            }
        }
        return;
    }
    case P(Package::openrts_helper_cars):
    case P(Package::helper_cab): {
        // The engineer's cab, and his train's cars (0x45E5), to his helpers
        // on that train.
        net::WireReader r(body);
        const auto train = r.u32();
        const auto* t = r.ok() ? impl.train(train) : nullptr;
        if (!t || t->owner != user->id) return;
        const auto bytes = framed(id, body);
        for (const auto& [_, other] : impl.users) {
            if (other.helping == train && other.playing && other.connection) transport_.send(other.connection, bytes);
        }
        return;
    }
    case P(Package::openrts_handover): {
        // Cars handed over (openrts_handover_ask), in parts: on to their new
        // owner once all came. Taken in, the sender goes on as his helper,
        // in the cab he drove from.
        const auto part = net::decode_handover(body);
        if (!part || part->parts > 64) return;
        const auto h = impl.handovers.find(part->into);
        if (h == impl.handovers.end() || h->second.from != user->id) return;
        auto& parts = h->second.parts;
        if (part->part == 0) parts.assign(part->parts, {});
        if (parts.size() != part->parts) return;
        parts[part->part] = framed(id, body);
        if (std::any_of(parts.begin(), parts.end(), [](const net::Bytes& p) { return p.empty(); })) return;
        auto handover = std::move(h->second);
        impl.handovers.erase(h);
        std::size_t bytes = 0;
        for (const auto& p : handover.parts) bytes += p.size();
        const auto to = impl.users.find(handover.to);
        if (to != impl.users.end() && to->second.connection)
            for (const auto& p : handover.parts) transport_.send(to->second.connection, p);
        impl.note("user " + utf8(user->nick) + " handed train " + std::to_string(part->into) + "'s cars over (" + std::to_string(bytes) +
                  " bytes)");
        if (handover.why == 1 && part->seat != 0) {
            auto* t = impl.train(part->into);
            if (t && t->owner == handover.to && to != impl.users.end() && to->second.openrts) {
                end_helping(*user, net::HelperState::ended);
                std::erase_if(t->owners, [&](const Train::Owner& c) { return c.user == user->id; });
                t->owners.push_back({.user = user->id, .seat = part->seat, .number = handover.number, .subtype = handover.subtype});
                start_helping(*user, part->into);
            }
        }
        return;
    }
    case P(Package::helper_input): {
        // A helper's hand to his engineer.
        const auto input = net::decode_helper_input(body);
        if (!input || !user->helping || input->train != user->helping) return;
        auto* t = impl.train(input->train);
        // A guest without the "controls" right: where he is, not his hand.
        if (t && user->owners() && !t->owner_entry(user->id) && !(user->guest_rights & net::rights_controls) &&
            input->kind != net::HelperInputKind::watch)
            return;
        // An owner's seat: the cab he is in now (a cut takes him with it).
        if (t && input->kind == net::HelperInputKind::watch && input->car < t->record.cars.size())
            if (auto* o = t->owner_entry(user->id)) o->seat = t->record.cars[input->car].uid;
        // A train the server runs: the hand on its DLLs here, as an
        // engineer's openRTS does a helper's.
        if (t && t->by_server) {
            if (!t->dlls || !t->run.train) return;
            const auto cars = t->run.train->cars().size();
            auto& consist = t->dlls->consist();
            if (input->car < cars) {
                if (input->kind == net::HelperInputKind::watch) {
                    t->watched[input->car] = impl.now + 3.0;
                    user->watch_car = input->car;
                } else if (input->kind == net::HelperInputKind::operate) {
                    (void)consist.operate(input->car, input->id, input->state);
                } else if (input->kind == net::HelperInputKind::drag) {
                    (void)consist.drag(input->car, input->id, input->delta, input->release);
                }
            }
            for (auto& line : t->dlls->take_log()) impl.note("train " + std::to_string(input->train) + " DLLs: " + line);
            return;
        }
        if (!t || !t->owner) return;
        if (const auto engineer = impl.users.find(t->owner); engineer != impl.users.end() && engineer->second.playing) {
            send_to(engineer->second, framed(id, body));
        }
        return;
    }
    case P(Package::player_pos): {
        if (body.size() < 44) return;
        user->position = net::Bytes(body.begin(), body.begin() + 44);
        // Relayed with the sender's id in front and its name after (84 bytes in play).
        net::WireWriter w;
        w.begin(P(Package::player_pos));
        w.u32(user->id);
        w.bytes(body.subspan(4, 40));
        for (std::size_t i = 0; i < 42; ++i) w.u16(i < user->nick.size() ? static_cast<std::uint16_t>(user->nick[i]) : 0);
        w.end();
        to_playing(w.take(), user->id);
        return;
    }
    case P(Package::state_request): {
        // Forwarded to the train's owner (rts_server.exe 0x40FB90 takes mode 2).
        net::WireReader r(body);
        r.u32();
        const auto* t = impl.train(r.u32());
        if (!t || !r.ok() || !t->owner) return;
        if (const auto owner = impl.users.find(t->owner); owner != impl.users.end() && owner->second.playing) {
            send_to(owner->second, framed(id, body));
            std::erase_if(impl.asked, [&](const auto& entry) { return entry.second < impl.now; });
            impl.asked[{t->record.id, user->id}] = impl.now + 15.0;
        }
        return;
    }
    case P(Package::train_pos): {
        const auto update = net::decode_train_pos(body);
        if (!update) return;
        auto* t = impl.train(update->train);
        // Taken for a PLAYER train from any sender, as rts_server.exe does.
        if (!t || t->record.kind != kind_player) return;
        // A position with another car count is dropped (rts_server.exe
        // 0x40FB90: the speed is kept, the place and the relay are not), and
        // the train stands still on every map: say so once.
        if (update->pos.cars.size() != t->record.cars.size()) {
            if (!t->count_warned) {
                t->count_warned = true;
                impl.note("train " + std::to_string(update->train) + ": a position with " + std::to_string(update->pos.cars.size()) +
                          " cars from " + utf8(user->nick) + ", the server has " + std::to_string(t->record.cars.size()) + ": dropped");
            }
            return;
        }
        t->count_warned = false;
        t->record.pos = update->pos;
        t->record.forced = false;
        if (std::abs(update->pos.speed) > 0.01f) {
            t->last_sign = update->pos.speed < 0.0f ? -1 : 1;
            t->backing_set.reset();
        }
        if (std::abs(update->pos.speed) > 0.01f) {
            t->record.stands = false;
            t->record.state = 2;
            t->stood_at = -1.0;
        }
        t->placed_at = impl.now;
        impl.place_sim(*t);
        relay(user->id);
        return;
    }
    case P(Package::train_stands): {
        const auto tid = net::decode_train_id(body);
        auto* t = tid ? impl.train(*tid) : nullptr;
        if (!t) return;
        t->record.stands = true;
        if (t->record.pos) {
            t->record.pos->speed = 0.0f;
            t->record.pos->acceleration = 0.0f;
        }
        t->stood_at = impl.now;
        if (t->run.train) t->run.train->add_velocity(-static_cast<float>(t->run.train->speed()));
        to_playing(framed(id, body), user->id);
        if (t->record.pos) to_playing(pos_package(t->record), user->id);
        return;
    }
    case P(Package::junction): {
        // A player's train ran through it, or left it behind (rts1.exe
        // 0x4CBFC4): taken as sent, as rts_server.exe does (0x40C52C), but
        // a junction the dispatcher locked; told to the others.
        net::WireReader r(body);
        const auto index = r.u32();
        const auto branch = r.u32();
        if (!r.ok()) return;
        const auto node = index + 1;
        const auto* n = impl.network.node(node);
        auto* state = impl.network.junction(node);
        if (!n || n->kind != formats::TrackNodeKind::junction || !state || branch >= n->branch_count()) return;
        // Not one the dispatcher locked, nor one a laid route holds (the
        // dispatcher's routes hold till the train's tail is past them), nor
        // one under another train or just in front of it (a switch set back
        // behind the sender's tail ran a train standing on it down the
        // wrong track; testers 2026-11-21).
        bool under_other = false;
        for (const auto& [_, t] : impl.trains) {
            if (!t.run.train || !t.run.train->placed() || t.owner == user->id) continue;
            const auto under = net::junctions_under(impl.network, *t.run.train);
            if (std::find(under.begin(), under.end(), node) != under.end()) {
                under_other = true;
                break;
            }
        }
        if (!impl.locked.contains(node) && !impl.holder(node) && !under_other) state->selected = branch;
        const auto now_state = net::JunctionState{.index = index, .branch = state->selected,
                                                  .lock = static_cast<std::uint8_t>(impl.locked.contains(node) ? 1 : 0)};
        impl.told_branch[node] = state->selected;
        // The sender is answered too: an openRTS client under a route asks
        // without throwing the switch itself (0.52.0), and takes the next
        // package for the junction as the answer (review of 2026-11-29).
        if (state->selected == branch) to_playing(junction_package(now_state), user->id);
        send_to(*user, junction_package(now_state));
        return;
    }
    case P(Package::junction_request): {
        net::WireReader r(body);
        const auto index = r.u32();
        const auto branch = r.u32();
        if (!r.ok()) return;
        const auto node = index + 1;
        const auto* n = impl.network.node(node);
        const auto* state = impl.network.junction(node);
        if (!n || n->kind != formats::TrackNodeKind::junction || !state || branch >= n->branch_count()) return;
        // A locked junction, or one a train stands on, stays: the sender
        // gets its state back.
        const bool held = impl.holder(node).has_value() && state->selected != branch;
        const bool done = !impl.locked.contains(node) && !held && (state->selected == branch || impl.network.throw_junction(node, branch));
        const auto now_state = net::JunctionState{.index = index, .branch = impl.network.junction(node)->selected,
                                                  .lock = static_cast<std::uint8_t>(impl.locked.contains(node) ? 1 : 0)};
        if (done) {
            to_playing(junction_package(now_state), 0);
        } else {
            send_to(*user, junction_package(now_state));
            impl.note("junction " + std::to_string(node) + " refused to " + utf8(user->nick) +
                      (impl.locked.contains(node) ? " (locked)" : held ? " (on train " + std::to_string(*impl.holder(node)) + "'s route)" : " (occupied)"));
        }
        return;
    }
    case P(Package::junctions): {
        // A list of changes, each a nested 0x460A.
        net::WireReader r(body);
        while (r.remaining() >= 6 && r.ok()) {
            const auto frame = r.frame();
            if (!r.ok()) break;
            if (frame.id == P(Package::junction)) received(connection, frame.id, frame.body);
        }
        return;
    }
    case P(Package::couple): {
        const auto c = net::decode_couple(body);
        if (!c) return;
        // The second of two clients' couplings names a train gone.
        couple_trains(c->a, c->b, c->end_a, c->end_b, user->id);
        return;
    }
    case P(Package::uncouple): {
        const auto u = net::decode_uncouple(body);
        if (!u) return;
        cut_train(u->train, u->car, u->side, u->part, user->id);
        return;
    }
    // What a player's trains drew from a substation phase over about 2 s
    // (0x4649, rts1.exe 0x5B6030): kept for the dispatcher's view, and to
    // the consoles as RTS's server gives them its dispatchers.
    case P(Package::substation_load): {
        const auto load = net::decode_substation_load(body);
        if (!load || load->window <= 0.0f) return;
        impl.loads[(std::uint64_t{load->substation} << 32) | load->phase][user->id] = {.power = load->energy / load->window, .at = impl.now};
        const auto bytes = framed(id, body);
        for (auto& [uid, other] : impl.users)
            if (other.console && other.connection) transport_.send(other.connection, bytes);
        return;
    }
    // A player's train changes the server keeps for its consoles alone
    // (rts_server.exe drops them from players).
    default:
        return;
    }
}

// ---- the line --------------------------------------------------------------------------

void GameServer::set_electrification(simulation::Electrification* electrification) noexcept { impl_->electro = electrification; }

const simulation::Electrification* GameServer::electrification() const noexcept { return impl_->electro; }

std::vector<GameServer::PowerSubstation> GameServer::power_substations() const {
    const auto& impl = *impl_;
    std::vector<PowerSubstation> out;
    if (!impl.electro) return out;
    const auto& data = impl.electro->data();
    for (const auto& sub : data.types.substations) {
        PowerSubstation p{.id = sub.id, .name = sub.name, .voltage = sub.voltage, .file_voltage = sub.voltage, .rating = sub.power, .phases = sub.phases};
        for (const auto& t : data.types.supply_types)
            if (t.id == sub.electro_type) {
                p.type = t.name;
                p.ac = t.frequency > 0.0f;
            }
        if (const auto told = impl.substation_told.find(sub.id); told != impl.substation_told.end()) {
            p.off = told->second.first;
            if (told->second.second > 0.0f) p.voltage = told->second.second;
        }
        for (const auto& [key, by_user] : impl.loads) {
            if (static_cast<std::uint32_t>(key >> 32) != sub.id) continue;
            float w = 0.0f;
            for (const auto& [_, told] : by_user)
                if (impl.now - told.at <= 5.0) w += told.power;
            p.load.emplace_back(static_cast<std::uint32_t>(key & 0xFFFFFFFFu), w);
        }
        out.push_back(std::move(p));
    }
    return out;
}

std::vector<GameServer::PowerSection> GameServer::power_sections() const {
    const auto& impl = *impl_;
    std::vector<PowerSection> out;
    if (!impl.electro) return out;
    const auto& data = impl.electro->data();
    const auto type_name = [&](const std::uint32_t substation) -> std::string {
        const auto* sub = impl.electro->substation(substation);
        if (!sub) return {};
        for (const auto& t : data.types.supply_types)
            if (t.id == sub->electro_type) return t.name;
        return {};
    };
    for (std::size_t i = 0; i < data.database.sections.size(); ++i) {
        const auto& section = data.database.sections[i];
        PowerSection p{.id = section.id, .name = section.name, .current = impl.electro->current_source(i)};
        if (const auto told = impl.section_told.find(section.id); told != impl.section_told.end()) p.told = told->second;
        if (const auto* type = impl.electro->supply_type(i); type && p.told != -2) p.type = type->name;
        for (const auto& source : section.sources) {
            const auto* sub = impl.electro->substation(source.substation);
            p.sources.push_back({.substation = source.substation, .phase = source.phase, .name = sub ? sub->name : "#" + std::to_string(source.substation),
                                 .type = type_name(source.substation)});
        }
        out.push_back(std::move(p));
    }
    return out;
}

bool GameServer::set_substation(const std::uint32_t id, const bool off, const float voltage, std::string& error) {
    auto& impl = *impl_;
    const auto* sub = impl.electro ? impl.electro->substation(id) : nullptr;
    if (!sub) {
        error = impl.electro ? "no substation " + std::to_string(id) : "the route has no electrosections";
        return false;
    }
    const float v = voltage > 0.0f ? voltage : -1.0f;
    impl.substation_told[id] = {off, v};
    impl.electro->set_substation(id, off, v);
    const auto bytes = framed(P(Package::substation), net::encode_substation({.id = id, .flags = off ? 1u : 0u, .voltage = v > 0.0f ? v : sub->voltage}));
    for (auto& [_, user] : impl.users)
        if ((user.playing || user.console) && user.connection) transport_.send(user.connection, bytes);
    impl.note("substation " + std::to_string(id) + " " + sub->name + (off ? ": off" : ": on") + ", " + std::to_string(static_cast<int>(v > 0.0f ? v : sub->voltage)) + " V");
    return true;
}

bool GameServer::set_section_source(const std::uint32_t section_id, const int source, std::string& error) {
    auto& impl = *impl_;
    if (!impl.electro) {
        error = "the route has no electrosections";
        return false;
    }
    const auto& sections = impl.electro->data().database.sections;
    const auto it = std::find_if(sections.begin(), sections.end(), [&](const auto& s) { return s.id == section_id; });
    if (it == sections.end()) {
        error = "no electrosection " + std::to_string(section_id);
        return false;
    }
    if (source < -2 || source >= static_cast<int>(it->sources.size())) {
        error = "electrosection " + std::to_string(section_id) + " has " + std::to_string(it->sources.size()) + " sources (0.." +
                std::to_string(static_cast<int>(it->sources.size()) - 1) + "), -1 its own, -2 off";
        return false;
    }
    impl.section_told[section_id] = static_cast<std::int16_t>(source);
    impl.electro->set_section_source(section_id, source);
    const auto bytes = framed(P(Package::section_source), net::encode_section_source({.section = section_id, .source = static_cast<std::int16_t>(source)}));
    for (auto& [_, user] : impl.users)
        if ((user.playing || user.console) && user.connection) transport_.send(user.connection, bytes);
    impl.note("electrosection " + std::to_string(section_id) + " " + it->name + ": " +
              (source >= 0 ? "source " + std::to_string(source) : source == -1 ? std::string("its own source") : std::string("off")));
    return true;
}

// ---- the world's step ------------------------------------------------------------------

void GameServer::tick(const double now) {
    auto& impl = *impl_;
    const double dt = impl.last_tick < 0.0 ? 0.0 : std::clamp(now - impl.last_tick, 0.0, 0.5);
    impl.last_tick = now;
    impl.now = now;
    // The trains the server runs itself, at the game's pace.
    if (!paused_) step_own_trains(dt * speed_);
    // The dynamic weather's clock runs with the game's (not while paused),
    // told again every 30 s so the players' cycles stay with it.
    if (weather_.dynamic && !paused_) weather_.clock += dt * speed_;
    if (weather_.dynamic && now - weather_sent_ >= 30.0) set_weather(weather_);
    // Discord's party: the openRTS players told again when their number
    // changes (their profiles show it).
    if (options_.discord_join) {
        const auto count = players_connected();
        if (impl.discord_players != count) {
            impl.discord_players = count;
            const auto bytes = hello_answer();
            for (const auto& [_, user] : impl.users) {
                if (user.openrts && user.connection && !user.console) transport_.send(user.connection, bytes);
            }
        }
    }
    // The consoles' view of the game, every second (even while paused).
    if (now >= impl.next_console) {
        impl.next_console = now + 1.0;
        net::ConsoleState state;
        state.time = static_cast<float>(time_);
        state.paused = paused_;
        state.admits = options_.admit;
        bool any = false;
        for (const auto& [uid, user] : impl.users) {
            any = any || (user.console && user.playing && user.connection);
            net::ConsoleUser u{.id = uid, .nick = user.nick, .connected = user.connection != 0, .playing = user.playing, .console = user.console};
            for (const auto& [tid, t] : impl.trains) {
                if (t.owner == uid) u.trains.push_back(tid);
            }
            if (const auto at = user.where()) {
                u.camera_x = static_cast<float>(at->x);
                u.camera_z = static_cast<float>(at->z);
                u.placed = true;
            }
            state.users.push_back(std::move(u));
        }
        if (any) {
            for (const auto& [tid, t] : impl.trains) {
                net::ConsoleTrain c{.id = tid, .number = t.number, .kind = t.record.kind, .subtype = t.record.subtype, .state = t.record.state,
                                    .owner = t.owner, .speed = t.record.pos ? t.record.pos->speed : 0.0f, .stands = t.record.stands,
                                    .rear_first = t.rear_first(),
                                    .cars = static_cast<std::uint32_t>(t.record.cars.size())};
                if (const auto route = impl.routes.find(tid); route != impl.routes.end()) c.route_junctions = static_cast<std::uint32_t>(route->second.junctions.size());
                if (!t.record.cars.empty()) c.first_car = t.record.cars.front().file;
                state.trains.push_back(std::move(c));
            }
            if (impl.station_routes) {
                for (const auto& g : segments()) {
                    state.segments.push_back({.id = g.id,
                                              .train = g.train,
                                              .route = g.route,
                                              .station = net::from_utf8(g.station),
                                              .name = net::from_utf8(g.name),
                                              .reverse = g.reverse,
                                              .hold = g.hold,
                                              .reversed = g.reversed,
                                              .priority = g.priority,
                                              .state = g.state,
                                              .thrown = g.thrown,
                                              .junctions = static_cast<std::uint32_t>(g.junctions)});
                }
            }
            const auto bytes = framed(P(Package::console_state), net::encode_console_state(state));
            // Each train's head and way, apart (consoles before 0.53 leave it).
            std::vector<net::ConsoleHead> heads;
            for (const auto& [tid, t] : impl.trains) {
                const auto head = t.head_at_rear();
                heads.push_back({.train = tid,
                                 .head = static_cast<std::uint8_t>(head ? (*head ? 2 : 1) : 0),
                                 .head_by_dispatcher = t.head_set.has_value(),
                                 .cab_car = t.cab_car,
                                 .way_set = static_cast<std::uint8_t>(t.backing_set ? (*t.backing_set ? 2 : 1) : 0),
                                 .motion = t.motion()});
            }
            const auto head_bytes = framed(P(Package::openrts_console_heads), net::encode_console_heads(heads));
            // The routes by signals that wait, with their way (an empty list
            // clears them).
            std::vector<net::ConsoleWaitingRoute> waiting;
            for (const auto& w : waiting_routes()) {
                net::ConsoleWaitingRoute out{.train = w.train, .why = net::from_utf8(w.why), .waited = static_cast<std::uint32_t>(w.waited)};
                for (const auto& span : w.leg.spans) out.spans.push_back({.node = span.node, .forward = span.forward, .from = span.from, .to = span.to});
                waiting.push_back(std::move(out));
            }
            const auto waiting_bytes = framed(P(Package::openrts_console_waiting), net::encode_console_waiting(waiting));
            for (const auto& [_, user] : impl.users) {
                if (!user.console || !user.playing || !user.connection) continue;
                transport_.send(user.connection, bytes);
                transport_.send(user.connection, head_bytes);
                transport_.send(user.connection, waiting_bytes);
            }
        }
    }
    check_helpers();
    if (paused_) return; // nothing at all goes out while paused (live capture)
    const auto to_playing = [&](const net::Bytes& bytes) {
        for (auto& [_, user] : impl.users) {
            if (user.playing && user.connection) transport_.send(user.connection, bytes);
        }
    };

    // The switches as the server has them, whoever set them: its own trains
    // set a switch back to MainRoute behind their tails and on a cancelled
    // reservation, and nobody heard of it (testers 2026-11-21: the
    // dispatcher's console showed it to the siding, the players and the
    // server straight; a console logging in again saw it straight).
    // The switches the server's own trains set as they run (no player's:
    // theirs come from their owners, 0x460A).
    for (const auto& w : impl.network.take_wanted_switches()) {
        bool own = false;
        std::uint32_t server_train = 0;
        for (const auto& [tid, t] : impl.trains) {
            if (t.run.train && t.run.train->id() == w.owner) {
                own = t.owner == 0;
                server_train = tid;
                break;
            }
        }
        // Not one the dispatcher locked, nor one another train's laid route
        // holds (2026-11-28: every other way respects the hold; the
        // server's own trains threw them, the route's way and its signals
        // changing under it).
        if (!own || impl.locked.contains(w.node)) continue;
        if (const auto holder = impl.holder(w.node); holder && *holder != server_train) continue;
        if (auto* state = impl.network.junction(w.node)) state->selected = w.branch;
    }
    if (now >= impl.next_junction_check) {
        impl.next_junction_check = now + 0.25;
        const bool first = impl.told_branch.empty();
        for (const auto& j : impl.junction_states()) {
            auto [it, added] = impl.told_branch.try_emplace(j.index + 1, j.branch);
            if (added || it->second == j.branch) continue;
            it->second = j.branch;
            if (!first) to_playing(junction_package(j));
        }
        // Every junction told again, a few at a time, round and round: a
        // client that missed one, or moved one itself, has it back within
        // seconds, not only when it logs in again (testers 2026-11-21: the
        // dispatcher's map ran a train down the wrong track till he logged
        // in again). 40 every 0.25 s: 3000 junctions in under 20 s.
        if (!first) {
            const auto all = impl.junction_states();
            for (std::size_t k = 0; k < 40 && !all.empty(); ++k) {
                if (impl.junction_resync >= all.size()) impl.junction_resync = 0;
                to_playing(junction_package(all[impl.junction_resync++]));
            }
        }
    }

    time_ = std::fmod(time_ + dt * speed_, 86400.0);
    if (now >= impl.next_time) {
        if (impl.next_time > 0.0) to_playing(time_package(time_));
        impl.next_time = now + options_.time_period;
    }

    // The trains between their places: on at the speed they last had, for
    // at most 5 s (rts1.exe's extrapolation).
    for (auto& [id, t] : impl.trains) {
        if (!t.run.train || !t.run.train->placed() || !t.record.pos || t.record.stands) continue;
        const double age = now - t.placed_at;
        if (t.placed_at < 0.0 || age > place_timeout) continue;
        const double speed = t.record.pos->speed + t.record.pos->acceleration * age;
        if (speed * t.record.pos->speed <= 0.0) continue;
        t.run.train->shift(speed * dt);
        t.run.train->add_velocity(static_cast<float>(speed) - static_cast<float>(t.run.train->speed()));
    }

    step_segments();

    // The routes that wait for their junctions: tried again once a second.
    if (!impl.waiting_routes.empty() && now >= impl.next_route_retry) {
        impl.next_route_retry = now + 1.0;
        std::vector<std::uint32_t> trains;
        for (const auto& [train, _] : impl.waiting_routes) trains.push_back(train);
        for (const auto train : trains) {
            const auto it = impl.waiting_routes.find(train);
            if (it == impl.waiting_routes.end()) continue;
            const auto* waiting_train = impl.train(train);
            if (!waiting_train) {
                impl.waiting_routes.erase(it);
                continue;
            }
            if (waiting_train->owner != it->second.owner) {
                impl.drop_waiting_route(train, "the train changed hands");
                continue;
            }
            if (now - it->second.since > waiting_route_limit) {
                impl.drop_waiting_route(train, "it waited 10 minutes (" + it->second.why + ")");
                continue;
            }
            const auto stops = it->second.stops;
            std::string result;
            impl.retrying_route = true;
            const bool set = set_route(train, stops, result);
            impl.retrying_route = false;
            if (set) {
                impl.waiting_routes.erase(train);
                impl.note("train " + std::to_string(train) + "'s waiting route set");
            } else if (result.find("'s route") == std::string::npos && result.find("occupied") == std::string::npos) {
                impl.drop_waiting_route(train, result);
            } else if (const auto again = impl.waiting_routes.find(train); again != impl.waiting_routes.end()) {
                again->second.why = result;
                if (impl.retry_leg) again->second.leg = std::move(*impl.retry_leg);
            }
            impl.retry_leg.reset();
        }
    }

    // A route's junctions are freed once the train's trailing end has
    // passed them (and their clearance, 30 m); the distance its head has
    // left goes to everyone (0x4619, every 0.5 s while it changes, as
    // rts_server.exe); it ends once the head is past its end and the
    // junctions are free (-1).
    for (auto it = impl.routes.begin(); it != impl.routes.end();) {
        const auto* t = impl.train(it->first);
        if (!t) {
            impl.close_signals(it->second);
            it = impl.routes.erase(it);
            continue;
        }
        auto& route = it->second;
        if (t->run.train && t->run.train->placed()) {
            const auto trailing = route.rear_first ? t->run.train->front_end() : t->run.train->rear_end();
            const auto leading = route.rear_first ? t->run.train->rear_end() : t->run.train->front_end();
            if (trailing) {
                if (const auto at = route.leg.locate(trailing->node(), trailing->offset())) {
                    std::erase_if(route.junctions, [&](const auto& j) { return j.second + 30.0 < *at; });
                }
            }
            float left = 0.0f;
            if (const auto at = leading ? route.leg.locate(leading->node(), leading->offset()) : std::nullopt) {
                left = static_cast<float>((std::max)(0.0, route.leg.length() - *at));
            } else {
                route.ended = true;
            }
            if (left <= 0.5f) route.ended = true;
            // A shunting order's signals close as the head passes each.
            if (route.shunting && leading) {
                if (const auto at = route.leg.locate(leading->node(), leading->offset())) {
                    std::erase_if(route.shunt_units, [&](const auto& u) {
                        if (u.second + 2.0 >= *at) return false;
                        impl.close_shunt(u.first);
                        return true;
                    });
                }
            }
            if (now >= route.send_at && std::abs(left - route.sent) >= 0.5f) {
                send_route_left(it->first, left, route.rear_first);
                route.sent = left;
                route.send_at = now + 0.5;
            }
        }
        if (route.ended && route.junctions.empty()) {
            send_route_left(it->first, -1.0f, route.rear_first);
            impl.close_signals(route);
            it = impl.routes.erase(it);
            continue;
        }
        ++it;
    }

    // Standing trains grow cold (rts_server.exe's timers).
    for (auto& [id, t] : impl.trains) {
        if (!t.record.stands || t.stood_at < 0.0) continue;
        const double stood = now - t.stood_at;
        const std::uint8_t state = stood >= cold_after ? 0 : stood >= warm_after ? 1 : t.record.state;
        if (state < t.record.state) {
            t.record.state = state;
            to_playing(info_package(t.record, t.number));
        }
    }

    // The signals on the server's 0.05-s step, with every train on it.
    if (impl.signals) {
        impl.signal_step += dt;
        if (impl.signal_step >= simulation::train_step) {
            std::vector<const simulation::Train*> placed;
            for (const auto& [_, t] : impl.trains) {
                if (t.run.train && t.run.train->placed()) placed.push_back(t.run.train.get());
            }
            int steps = 0;
            while (impl.signal_step >= simulation::train_step && steps++ < 4) {
                impl.signals->update(placed, simulation::train_step);
                impl.signal_step -= simulation::train_step;
            }
            impl.signal_step = std::min(impl.signal_step, simulation::train_step);
            // Units a train closed (its head past them) are no route's any
            // more: else its route's end closed them again later, open for
            // the train behind by then. One the route of a train behind
            // runs through opens again for it (Impl::take_over).
            for (const auto unit : impl.signals->take_closed()) {
                for (auto& [_, route] : impl.routes) std::erase(route.opened, unit);
                if (impl.signals->unit_mode(unit) == simulation::UnitMode::manual && !impl.signals->unit_pinned(unit) &&
                    impl.take_over(unit, nullptr))
                    impl.signals->set_unit_mode(unit, simulation::UnitMode::open);
            }
            // The consoles get each unit whose aspect, mode or flag changed
            // (0x4618, rts_server.exe 0x451F3C).
            if (impl.signals->dispatched()) {
                const auto units = impl.signals->unit_count();
                if (impl.units_sent.size() != units) {
                    impl.units_sent.clear();
                    for (std::uint32_t u = 0; u < units; ++u) impl.units_sent.push_back(impl.control_of(u));
                }
                for (std::uint32_t u = 0; u < units; ++u) {
                    const auto now_control = impl.control_of(u);
                    auto& sent = impl.units_sent[u];
                    if (now_control.aspect == sent.aspect && now_control.mode == sent.mode && now_control.pinned == sent.pinned) continue;
                    sent = now_control;
                    const auto bytes = framed(P(Package::signal_control), net::encode_signal_control(now_control));
                    for (const auto& [_, user] : impl.users) {
                        if (user.console && user.playing && user.connection) transport_.send(user.connection, bytes);
                    }
                }
            }
            const auto& heads = impl.signals->heads();
            impl.shown.resize(heads.size());
            for (std::size_t h = 0; h < heads.size(); ++h) {
                const auto s = impl.shown_of(heads[h]);
                if (s == impl.shown[h]) continue;
                impl.shown[h] = s;
                to_playing(head_package({.item = heads[h].track_item, .semaphore = 0, .state = s.state, .draw_state = s.draw_state,
                                         .value_92 = 0.0f, .mode = s.mode, .speed = s.speed}));
            }
        }
    }
}

// ---- the trains the server runs (docs/car-architecture.md step 5 part 6) ----------------

void GameServer::set_content(const core::Vfs* vfs, core::VirtualPath route, const formats::RouteDatabase* database) {
    impl_->vfs = vfs;
    impl_->route = std::move(route);
    impl_->route_database = database;
}

// The cars of a train the server runs into its DLL host: anew (`fresh`: its
// air as RTS's for a train just taken), or regrouped after a coupling or a
// cut (the cars it lost leave the host, new ones start there); then the
// DLLs' states by car key (`states`: the ones they had in another train's
// host) put back. Run as a player's openRTS runs it by default
// (TrainView::load_brake_choices): the realistic air, openRTS's valve over
// the DLL's, its cab brake devices and КЛУБ, no Brakes.dll for them.
bool GameServer::regroup_dlls(Train& t, const DllStates& states, const bool fresh) {
    auto& impl = *impl_;
    if (!impl.vfs || !t.run.train) return false;
    std::vector<trainplugin::LegacyCarRef> cars;
    bool any = false;
    const auto& now = t.run.train->cars();
    for (std::size_t i = 0; i < now.size(); ++i) {
        trainplugin::LegacyCarRef ref;
        ref.definition = now[i].definition;
        if (i < t.record.cars.size()) {
            const auto file = utf8(t.record.cars[i].file);
            const auto slash = file.find_first_of("\\/");
            ref.folder = slash == std::string::npos ? std::string() : file.substr(0, slash);
            ref.uid = t.record.cars[i].uid;
        }
        ref.key = now[i].id.value;
        any = any || (ref.definition && ref.definition->engine && !ref.definition->engine->library_module.empty());
        cars.push_back(std::move(ref));
    }
    const auto id = std::to_string(t.record.id);
    if (!any) {
        t.dlls.reset();
        return true;
    }
    if (t.dlls) {
        if (!t.dlls->reconsist(*impl.vfs, {cars}, {t.run.train.get()})) {
            for (auto& line : t.dlls->take_log()) impl.note("train " + id + " DLLs: " + line);
            impl.note("train " + id + ": its DLLs could not regroup");
            return false;
        }
    } else {
        t.run.train->set_brake_model(simulation::BrakeModel::realistic);
        trainplugin::LegacyConsist::set_without_brakes_dll(true);
        std::string status;
        t.dlls = trainplugin::LegacyDriver::attach(*impl.vfs, cars, *t.run.train, status, -1, &impl.route, fresh);
        if (!t.dlls) {
            impl.note("train " + id + ": its DLLs: " + status);
            return false;
        }
        auto& consist = t.dlls->consist();
        consist.set_air(trainplugin::DllAir::own_valve);
        consist.set_own_brakes(true, false);
        consist.set_own_klub(true);
    }
    if (!states.empty()) {
        if (t.dlls->consist().restore_state(states)) impl.note("train " + id + ": its DLLs' states put back");
    }
    for (auto& line : t.dlls->take_log()) impl.note("train " + id + " DLLs: " + line);
    return true;
}

// A train the server runs as a player's openRTS hands its own over
// (TrainView::own_state: its simulation's state lines, every DLL's saved
// state by car), its cars named by uid: what goes to the player whose train
// took it in (openrts_handover), his DLLs going on as these were.
std::string GameServer::own_state_text(Train& t) {
    std::string text = "cars=";
    for (const auto& car : t.record.cars) text += std::to_string(car.uid) + ' ';
    text += '\n';
    if (!t.run.train) return text;
    simulation::StateWriter state;
    t.run.train->save_state(state);
    std::istringstream lines(state.text());
    for (std::string line; std::getline(lines, line);) text += "state=" + line + '\n';
    if (t.dlls) {
        DllStates dlls;
        if (t.dlls->consist().save_state(dlls)) {
            const auto& cars = t.run.train->cars();
            for (const auto& [key, bytes] : dlls)
                for (std::size_t i = 0; i < cars.size(); ++i)
                    if (cars[i].id.value == key) text += "dll=" + std::to_string(i) + ' ' + base64_encode(bytes) + '\n';
        }
    }
    return text;
}

// The route database's signal units by TDB item (the DLLs' RTSSignalData)
// and openRTS's КЛУБ's electronic map from its station tracks and the
// train signals (as TrainView::electronic_map), once.
void GameServer::make_route_data() {
    auto& impl = *impl_;
    if (impl.route_data_made) return;
    impl.route_data_made = true;
    if (!impl.route_database) return;
    impl.item_unit = formats::rts_signal_units(impl.network.database(), *impl.route_database);
    if (!impl.signals) return;
    std::vector<simulation::MapSignal> signals;
    std::set<std::uint32_t> taken;
    for (const auto& head : impl.signals->heads()) {
        if (!head.placed || !head.type || head.type->function != formats::SignalFunction::normal) continue;
        // A shunting signal (М36) described as a train one: not the map's.
        if (head.track_item < impl.item_unit.size()) {
            const auto u = impl.item_unit[head.track_item];
            if (u >= 0 && static_cast<std::size_t>(u) < impl.route_database->signal_units.size()
                && simulation::shunting_signal_name(impl.route_database->signal_units[static_cast<std::size_t>(u)].name))
                continue;
        }
        if (!taken.insert(head.object).second) continue;
        signals.push_back({.object = head.object, .node = head.node, .offset = head.offset, .forward = head.forward});
    }
    impl.electronic_map = std::make_unique<simulation::ElectronicMap>(impl.network, *impl.route_database, std::move(signals));
    impl.note("КЛУБ electronic map for the trains the server runs: " + std::to_string(impl.electronic_map->tracks().size()) + " station tracks");
}

bool GameServer::run_by_server(const std::uint32_t id, const bool server, std::string& error, const bool chosen) {
    auto& impl = *impl_;
    auto* t = impl.train(id);
    if (!t) {
        error = "no train " + std::to_string(id);
        return false;
    }
    if (chosen) t->run_choice = server;
    if (!server) {
        if (!t->by_server) return true;
        // Its helpers (its engineer too) leave its controls.
        for (auto& [_, user] : impl.users)
            if (user.helping == id && user.helping_owner == 0) end_helping(user, net::HelperState::ended);
        t->by_server = false;
        t->dlls.reset();
        if (t->run.train)
            for (std::size_t i = 0; i < t->run.train->cars().size(); ++i) t->run.train->set_module(i, nullptr);
        t->run.role = simulation::TrainRole::standing;
        impl.note("train " + std::to_string(id) + ": run by its player's client again");
        return true;
    }
    if (t->by_server) return true;
    if (!t->run.train || !t->run.train->placed()) {
        error = "train " + std::to_string(id) + " is not placed";
        return false;
    }
    // A player's train goes on his computer (his engineer's hand to the
    // server comes later): a train nobody plays.
    if (t->owner != 0) {
        error = "train " + std::to_string(id) + " is a player's";
        return false;
    }
    if (!impl.vfs) {
        error = "the server has no content to run trains with";
        return false;
    }
    // Its DLLs into the host, its air as RTS's for a train just taken
    // (`fresh`): the server's copy only ever had places, no air (an empty
    // pipe: its brakes on).
    if (!regroup_dlls(*t, {}, true)) {
        error = "its DLLs could not be run here (the server's log says why)";
        return false;
    }
    // The route's own limit (its .trk SpeedLimit), as a player's openRTS
    // has it (TrainView): without it the limits ahead were 0, and the
    // DLLs' КЛУБ and САУТ stood at 43 and 0 (2026-11-30, Kuban).
    if (!impl.limits) {
        const auto definition = formats::load_route_definition(*impl.vfs, impl.route);
        impl.limits = std::make_unique<simulation::SpeedLimits>(impl.network, definition.ok() ? definition.speed_limit : 0.0f);
    }
    if (!impl.dispatcher) impl.dispatcher = std::make_unique<simulation::Dispatcher>(impl.network);
    if (!impl.electro && !impl.own_line) impl.own_line = simulation::Electrification::load(*impl.vfs, impl.route, impl.network);
    make_route_data();
    t->run.role = simulation::TrainRole::driven;
    t->run.train->set_kinematic(false);
    t->run.train->set_asleep(false);
    t->by_server = true;
    t->next_pos = impl.now;
    impl.note("train " + std::to_string(id) + ": run by the server" + (t->dlls ? ", its DLLs in the host here" : ", no DLLs"));
    return true;
}

bool GameServer::server_runs(const std::uint32_t train) const {
    const auto* t = impl_->train(train);
    return t && t->by_server;
}

bool GameServer::server_hand(const std::uint32_t id, const std::uint32_t control, const std::uint32_t state, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(id);
    if (!t || !t->by_server) {
        error = "train " + std::to_string(id) + " is not run by the server";
        return false;
    }
    if (!t->dlls) {
        error = "train " + std::to_string(id) + " has no DLLs";
        return false;
    }
    auto& consist = t->dlls->consist();
    const bool done = consist.operate(consist.player(), control, state);
    for (auto& line : t->dlls->take_log()) impl.note("train " + std::to_string(id) + " DLLs: " + line);
    if (!done) error = "the DLL refused switch " + std::to_string(control) + " to " + std::to_string(state);
    return done;
}

void GameServer::step_own_trains(const double dt) {
    auto& impl = *impl_;
    std::vector<Train*> own;
    for (auto& [_, t] : impl.trains)
        if (t.by_server && t.run.train && t.run.train->placed()) own.push_back(&t);
    // The trains nobody runs (no player's, not the server's: standing,
    // left) meet the server's in its step, passive (they do not move here);
    // a player's train meets them on his computer, which sends the coupling.
    std::vector<Train*> passive;
    for (auto& [_, t] : impl.trains) {
        t.run.remote = !t.by_server;
        if (!t.by_server && t.owner == 0 && t.run.train && t.run.train->placed()) passive.push_back(&t);
    }
    if (own.empty()) {
        impl.run_due = 0.0;
        return;
    }
    // A step that came late (the server busy): said, at most every 10 s.
    if (dt > 0.15 && impl.now - impl.late_noted > 10.0) {
        impl.late_noted = impl.now;
        impl.note("the trains the server runs stepped " + std::to_string(static_cast<int>(dt * 1000.0)) +
                  " ms after the last time: the server is busy (its window drawing?)");
    }
    impl.run_due = (std::min)(impl.run_due + dt, 0.5); // no catching up after a stall
    while (impl.run_due >= simulation::train_step) {
        impl.run_due -= simulation::train_step;
        impl.run_clock += simulation::train_step;
        if (impl.own_line) impl.own_line->advance_loads(simulation::train_step);
        // Their DLLs first (the route's data from the server's signals and
        // limits), then the world's step (step_world): the meetings among
        // its own, their physics; the players' trains are theirs.
        for (auto* t : own) {
            if (!t->dlls) continue;
            // The line at its pantographs (the DLLs' wish as they left it),
            // as a client's openRTS gives its own train (TrainView::feed_line).
            if (auto* line = impl.electro ? impl.electro : impl.own_line.get()) {
                const auto& states = t->run.train->cars();
                std::vector<std::uint8_t> raised(states.size(), 0);
                for (std::size_t i = 0; i < states.size(); ++i) {
                    const auto* engine = states[i].definition && states[i].definition->engine ? &*states[i].definition->engine : nullptr;
                    if (!engine || engine->kind != formats::EngineKind::electric) continue;
                    if (const auto* out = t->dlls->consist().output(i); out && out->has_engine) raised[i] = out->engine.panto;
                }
                (void)line->apply(*t->run.train, raised, simulation::train_step);
            }
            auto& world = t->dlls->world();
            world.day_time = time_;
            world.keyboard = false;
            const auto limit = impl.limits->evaluate(*t->run.train, t->run.speed_category());
            const bool units = impl.route_database && !impl.item_unit.empty();
            t->dlls->feed_route({.signals = impl.signals,
                                 .limits = impl.limits.get(),
                                 .route_database = units ? impl.route_database : nullptr,
                                 .item_unit = units ? &impl.item_unit : nullptr,
                                 .electronic_map = t->dlls->consist().own_klub() ? impl.electronic_map.get() : nullptr},
                                {.train = t->run.train.get(), .limit = limit, .category = t->run.speed_category(),
                                 .items_wanted = t->dlls->consist().items_wanted()});
            std::vector<trainplugin::LegacyDriver::Triggers> posted;
            if (!t->dlls->step({t->run.train.get()}, posted)) impl.note("train " + std::to_string(t->record.id) + ": its DLL host stopped");
            // The cab's and the libraries' triggers of the cabs its helpers
            // are in, for the next cab sent (TrainView::helper_output's).
            if (!posted.empty()) {
                const auto& p = posted.front();
                // The exterior's, every car's, for everyone (send_own_looks).
                if (t->ext_triggers.size() < p.exterior.size()) t->ext_triggers.resize(p.exterior.size());
                for (std::size_t car = 0; car < p.exterior.size(); ++car) {
                    auto& sent = t->ext_triggers[car];
                    sent.insert(sent.end(), p.exterior[car].begin(), p.exterior[car].end());
                    if (sent.size() > 256) sent.erase(sent.begin(), sent.end() - 256);
                }
                // The cabs watched now, and the one each player at its
                // controls was last in (he looks from outside, F3): its
                // triggers kept for his return, a loop's end with them
                // (2026-11-30: the ЭПТ's release sound, started in the cab,
                // played for ever when he came back from F3).
                std::set<std::size_t> kept;
                for (const auto& [car, until] : t->watched) kept.insert(car);
                for (const auto& [_, user] : impl.users)
                    if (user.helping == t->record.id && user.watch_car != 0xFFFFFFFFu) kept.insert(user.watch_car);
                for (const auto car : kept) {
                    if (car < p.cab.size()) {
                        auto& sent = t->cab_triggers[car];
                        for (const auto code : p.cab[car]) sent.push_back(static_cast<std::uint16_t>(code));
                        if (sent.size() > 256) sent.erase(sent.begin(), sent.end() - 256);
                    }
                    if (car < p.aux.size()) {
                        auto& sent = t->aux_triggers[car];
                        if (sent.size() < p.aux[car].size()) sent.resize(p.aux[car].size());
                        for (std::size_t k = 0; k < p.aux[car].size(); ++k) {
                            for (const auto code : p.aux[car][k]) sent[k].push_back(static_cast<std::uint16_t>(code));
                            if (sent[k].size() > 256) sent[k].erase(sent[k].begin(), sent[k].end() - 256);
                        }
                    }
                }
            }
            for (auto& line : t->dlls->take_log()) impl.note("train " + std::to_string(t->record.id) + " DLLs: " + line);
        }
        simulation::WorldHooks hooks;
        // Two trains the server runs met and coupled (their simulations
        // joined already): the records and the players as any coupling
        // (couple_trains), the absorbed one's DLLs given up and the cars
        // regrouped in the survivor's (its new cars' DLLs start anew: their
        // state stayed in the other's host).
        hooks.met = [&](const simulation::ContactResult& result) {
            if (result.outcome != simulation::ContactOutcome::coupled) return false;
            Train* a = nullptr;
            Train* b = nullptr;
            std::uint32_t a_id = 0, b_id = 0;
            for (auto& [tid, t] : impl.trains) {
                if (t.run.train.get() == result.survivor) {
                    a = &t;
                    a_id = tid;
                } else if (t.run.train.get() == result.absorbed) {
                    b = &t;
                    b_id = tid;
                }
            }
            if (!a || !b) return false;
            const std::uint8_t end_a = result.absorbed_ahead ? 1 : 0;
            const std::uint8_t end_b = result.absorbed_turned ? end_a : static_cast<std::uint8_t>(1 - end_a);
            std::erase(own, b);
            std::erase(passive, b);
            // Its DLLs' states by car key, for the survivor's host.
            DllStates states;
            if (b->dlls) (void)b->dlls->consist().save_state(states);
            b->dlls.reset();
            if (!couple_trains(a_id, b_id, end_a, end_b, 0, true)) return true;
            impl.note("trains " + std::to_string(a_id) + " and " + std::to_string(b_id) + " coupled (the server runs " + std::to_string(a_id) + "): " +
                      std::to_string(a->record.cars.size()) + " cars");
            (void)regroup_dlls(*a, states, false);
            return true;
        };
        hooks.event = [&](const std::size_t r, const simulation::TrainEvent& event) {
            if (event.kind == simulation::TrainEventKind::derailment && r < own.size())
                impl.note("train " + std::to_string(own[r]->record.id) + " derailed (car " + std::to_string(event.car + 1) + ")");
        };
        const auto runs = [&] {
            std::vector<simulation::TrainRun*> out;
            for (auto* t : own) out.push_back(&t->run);
            for (auto* t : passive) out.push_back(&t->run);
            return out;
        };
        simulation::step_world(runs, {.dispatcher = *impl.dispatcher, .signals = impl.signals, .limits = *impl.limits}, hooks);
    }
    // OPENRTS_SERVER_RUN_TRACE: once a second, how each runs (its speed, the
    // forces, the air, the line, its DLL's handles).
    if (static const bool trace = std::getenv("OPENRTS_SERVER_RUN_TRACE") != nullptr; trace) {
        static double next = 0.0;
        if (impl.run_clock >= next) {
            next = impl.run_clock + 1.0;
            for (auto* t : own) {
                const auto& cars = t->run.train->cars();
                float force = 0.0f, brake = 0.0f, cylinder = 0.0f;
                for (const auto& c : cars) {
                    force += c.force;
                    brake += c.brake_force;
                    cylinder = (std::max)(cylinder, c.cylinder);
                }
                std::string line = "server run: train " + std::to_string(t->record.id) + " v " + std::to_string(t->run.train->speed()) +
                                   " force " + std::to_string(force) + " brake " + std::to_string(brake) +
                                   " pipe " + std::to_string(cars.empty() ? 0.0f : cars.front().pipe) + " cylinder " + std::to_string(cylinder) +
                                   " line " + std::to_string(cars.empty() ? 0.0f : cars.front().line_voltage);
                if (t->dlls) {
                    const auto& consist = t->dlls->consist();
                    if (const auto* out = consist.output(consist.player()); out && out->has_engine)
                        line += " dll throttle " + std::to_string(out->engine.throttle) + " reverse " + std::to_string(out->engine.reverse) +
                                " panto " + std::to_string(out->engine.panto) + " main " + std::to_string(out->engine.main_switch);
                }
                impl.note(line);
            }
        }
    }
    // Their places to everyone, as an owner's openRTS sends them: the
    // motion 10 times a second while moving (and once standing), the RTS
    // position every 1.5 s.
    for (auto* t : own) {
        const auto pos = net::position_of(*t->run.train);
        if (!pos) continue;
        const bool moving = std::abs(t->run.train->speed()) > 0.01;
        const bool was_moving = t->moving();
        t->record.pos = *pos;
        t->placed_at = impl.now;
        if (moving) {
            t->record.stands = false;
            t->record.state = 2;
            t->last_sign = pos->speed < 0.0f ? -1 : 1;
        } else if (was_moving) {
            t->record.stands = true;
            t->stood_at = impl.now;
        }
        if ((moving || was_moving) && options_.fast_positions) {
            net::OpenrtsMotion m;
            m.train = t->record.id;
            // Rounded: the clock is a sum of 0.05 s steps, 0.35 is 0.34999..., cut
            // it was 349 ms, the speed drawn from the places 2 % off at each.
            m.sent_ms = static_cast<std::uint32_t>(static_cast<std::uint64_t>(std::llround(impl.run_clock * 1000.0)) & 0xFFFFFFFFull);
            m.node = pos->node;
            m.offset = pos->offset;
            m.direction = pos->direction;
            m.speed = moving ? pos->speed : 0.0f;
            m.acceleration = moving ? pos->acceleration : 0.0f;
            // Its head: the engine its DLLs are driven from, facing the
            // train's rear when that car is turned.
            if (t->dlls) {
                const auto player = t->dlls->consist().player();
                if (player < t->run.train->cars().size()) {
                    m.cab_car = static_cast<std::uint16_t>(player);
                    m.rear_cab = t->run.train->cars()[player].flipped ? 1 : 0;
                }
            }
            const auto bytes = framed(P(Package::openrts_train_motion), net::encode_openrts_motion(m));
            for (auto& [uid, other] : impl.users)
                if (other.playing && other.connection && other.openrts) transport_.send(other.connection, bytes);
        }
        if (impl.now >= t->next_pos || (was_moving && !moving)) {
            t->next_pos = impl.now + 1.5;
            const auto bytes = pos_package(t->record);
            for (auto& [uid, user] : impl.users)
                if (user.playing && user.connection) transport_.send(user.connection, bytes);
        }
    }
    send_own_cabs();
    send_own_looks();
}

// The cabs of the trains the server runs, to their helpers (its engineer
// one of them): what its DLLs show in each car a helper is in, as an
// engineer's openRTS sends it (NetSession: zlib over the host's CarOutput,
// the exterior's sounds, lights and doors left to the trains' own packages).
void GameServer::send_own_cabs() {
    auto& impl = *impl_;
    static std::vector<std::uint8_t> buffer(4u << 20);
    for (auto& [id, t] : impl.trains) {
        if (!t.by_server || !t.dlls) continue;
        std::erase_if(t.watched, [&](const auto& w) { return w.second < impl.now; });
        if (t.watched.empty()) continue;
        std::vector<const User*> helpers;
        for (const auto& [_, user] : impl.users)
            if (user.helping == id && user.playing && user.connection) helpers.push_back(&user);
        if (helpers.empty()) continue;
        for (const auto& [car, until] : t.watched) {
            const auto* out = t.dlls->consist().output(car);
            if (!out) continue;
            dllhost::CarOutput copy = *out;
            // openRTS's cab brake devices: its gauges and lamps show theirs
            // (TrainView::cab_state does so for a player's own train); its
            // helpers' openRTS shows these, not its copy of the air, which
            // comes twice a second without the УР (2026-11-30: "манометры
            // не синхронизируются").
            if (car < t.run.train->cars().size()) {
                const auto* definition = t.run.train->cars()[car].definition;
                const auto* asked = t.run.train->demands_of(car);
                if (definition && definition->engine && asked && asked->cab_brakes) {
                    const auto parameters = trainplugin::brakes_parameters(*definition->engine);
                    trainplugin::show_cab_brakes(parameters, trainplugin::working_cab(definition->engine->brakes_library, copy.switches),
                                                 *asked->cab_brakes, copy.displays);
                }
            }
            copy.sound_ext.clear();
            copy.messages.clear();
            copy.exhausts.clear();
            copy.doors.clear();
            copy.light_flags.clear();
            copy.sound_cab = std::exchange(t.cab_triggers[car], {});
            auto& aux = t.aux_triggers[car];
            bool aux_any = false;
            for (std::size_t k = 0; k < copy.aux_sound.size(); ++k) {
                copy.aux_sound[k].triggers = k < aux.size() ? std::exchange(aux[k], {}) : std::vector<std::uint16_t>{};
                aux_any = aux_any || !copy.aux_sound[k].triggers.empty();
            }
            // Not sent (too large, not packed): its triggers wait for the
            // next package, or a loop they would stop sounded on for good
            // (testers 2026-12-01: the ЭД4М's release now and then went on).
            const auto keep_triggers = [&] {
                auto& cab = t.cab_triggers[car];
                cab.insert(cab.begin(), copy.sound_cab.begin(), copy.sound_cab.end());
                if (aux.size() < copy.aux_sound.size()) aux.resize(copy.aux_sound.size());
                for (std::size_t k = 0; k < copy.aux_sound.size(); ++k)
                    aux[k].insert(aux[k].begin(), copy.aux_sound[k].triggers.begin(), copy.aux_sound[k].triggers.end());
            };
            dllhost::Writer w(buffer.data(), static_cast<std::uint32_t>(buffer.size()));
            dllhost::write(w, copy);
            if (w.overflow()) {
                keep_triggers();
                continue;
            }
            net::Bytes packed(4 + compressBound(w.size()));
            const std::uint32_t size = w.size();
            std::memcpy(packed.data(), &size, 4);
            uLongf length = static_cast<uLongf>(packed.size() - 4);
            if (compress2(packed.data() + 4, &length, buffer.data(), size, Z_BEST_SPEED) != Z_OK) {
                keep_triggers();
                continue;
            }
            packed.resize(4 + length);
            auto& sent = t.cab_sent[car];
            if (sent.packed == packed && impl.now - sent.at < 1.0 && copy.sound_cab.empty() && !aux_any) continue;
            // The server takes packages up to 0x3C00 bytes.
            if (packed.size() > 0x3B00) {
                keep_triggers();
                continue;
            }
            sent = {packed, impl.now};
            const auto bytes = framed(P(Package::helper_cab), net::encode_helper_cab({.train = id, .car = static_cast<std::uint32_t>(car), .packed = std::move(packed)}));
            for (const auto* user : helpers) transport_.send(user->connection, bytes);
        }
    }
}

// What the others see and hear of the trains the server runs, as an owner's
// openRTS sends it (NetSession's send_sound, send_view, the helpers' F5):
// every exterior trigger (sound_trigger, slot 3), the sounds' values every
// 0.2 s when they changed, each car's lights and pipe ends on a change (at
// most 4 times a second) and whole every 5 s, and to its helpers its cars'
// air and forces every 0.5 s (openrts_helper_cars).
void GameServer::send_own_looks() {
    auto& impl = *impl_;
    const auto to_playing = [&](const net::Bytes& bytes, const bool views_only) {
        for (const auto& [_, user] : impl.users)
            if (user.playing && user.connection && (!views_only || user.views())) transport_.send(user.connection, bytes);
    };
    // The lights' world: the night by the clock (RTS's is_night by its sun;
    // 6:00 to 20:00 the day here), the weather.
    const double hour = std::fmod(std::fmod(time_ / 3600.0, 24.0) + 24.0, 24.0);
    const simulation::LightWorld light_world{.night = hour < 6.0 || hour >= 20.0, .world_lit = 1.0f, .weather = weather_.weather};
    for (auto& [id, t] : impl.trains) {
        if (!t.by_server || !t.run.train || !t.run.train->placed()) continue;
        const auto& train = *t.run.train;
        const auto& states = train.cars();
        const auto n = states.size();
        const auto* consist = t.dlls ? &t.dlls->consist() : nullptr;
        // 1. The exterior's triggers.
        t.ext_triggers.resize(n);
        for (std::size_t car = 0; car < n; ++car) {
            for (const auto code : t.ext_triggers[car])
                to_playing(framed(P(Package::sound_trigger), net::encode_sound_trigger({.train = id, .car = static_cast<std::uint32_t>(car), .code = code})), false);
            t.ext_triggers[car].clear();
        }
        // 1b. Its passenger doors, as an owner's openRTS sends them (0x45FC,
        // NetSession): the groups its DLLs open in each car (GM_DOOR_OPEN,
        // a door's GlobalID by its .sd index), when they change
        // (2026-11-30: a train the server ran never opened them).
        if (consist && impl.vfs) {
            if (t.door_ids.size() != n) {
                t.door_ids.assign(n, {});
                for (std::size_t car = 0; car < n && car < t.record.cars.size(); ++car) {
                    const auto* definition = states[car].definition;
                    if (!definition || definition->shape.empty()) continue;
                    const auto file = utf8(t.record.cars[car].file);
                    const auto slash = file.find_first_of("\\/");
                    const auto folder = slash == std::string::npos ? std::string() : file.substr(0, slash);
                    const auto shape = core::VirtualPath::parse("TRAINS/TRAINSET/" + folder + "/" + definition->shape);
                    if (!shape) continue;
                    if (const auto bytes = impl.vfs->read(formats::shape_description(*impl.vfs, *shape))) {
                        for (const auto& door : formats::parse_exterior_details(*bytes).door_details) t.door_ids[car].push_back(door.global_id);
                    }
                }
                t.doors_sent.clear();
            }
            std::vector<std::uint8_t> groups(n, 0);
            for (std::size_t car = 0; car < n; ++car) {
                const auto* out = consist->output(car);
                if (!out) continue;
                const auto& ids = t.door_ids[car];
                for (std::size_t k = 0; k < ids.size() && k < out->doors.size(); ++k)
                    if (ids[k] >= 1 && ids[k] <= 8 && out->doors[k].set_state != 0) groups[car] |= static_cast<std::uint8_t>(1u << (ids[k] - 1));
            }
            if (groups != t.doors_sent) {
                std::string shown;
                for (std::size_t car = 0; car < n; ++car) {
                    const auto* out = consist->output(car);
                    shown += std::to_string(groups[car]) + " (" + std::to_string(t.door_ids[car].size()) + "/" +
                             std::to_string(out ? out->doors.size() : 0) + ") ";
                }
                impl.note("train " + std::to_string(id) + "'s passenger doors by car: " + shown);
                t.doors_sent = groups;
                to_playing(framed(P(Package::openrts_doors), net::encode_openrts_doors({.train = id, .groups = std::move(groups)})), false);
            }
        }
        // 1c. Each car's pantographs as its DLL raises them and a diesel's
        // engine running, as an owner's openRTS sends them (car_state, on a
        // change and whole every 5 s; 2026-11-30: they stood down).
        if (consist) {
            const bool whole = impl.now >= t.next_looks_whole;
            if (whole) t.next_looks_whole = impl.now + 5.0;
            t.looks_sent.resize(n, {0xFF, false});
            for (std::size_t car = 0; car < n; ++car) {
                const auto* out = consist->output(car);
                const auto* definition = states[car].definition;
                if (!out || !definition || !definition->engine) continue;
                const auto kind = definition->engine->kind == formats::EngineKind::electric ? 1 : definition->engine->kind == formats::EngineKind::diesel ? 2 : 0;
                const std::pair<std::uint8_t, bool> look{out->panto_raised, t.record.state != 0};
                if (!whole && t.looks_sent[car] == look) continue;
                t.looks_sent[car] = look;
                net::CarLook l;
                l.train = id;
                l.car = static_cast<std::uint32_t>(car);
                l.kind = static_cast<std::uint8_t>(kind);
                l.pantographs = look.first;
                l.running = look.second;
                to_playing(framed(P(Package::car_state), net::encode_car_state(l)), false);
            }
        }
        // 2. The sounds' values (Var1..Var8 its DLLs set, the distance run).
        if (impl.now >= t.next_values) {
            t.next_values = impl.now + 0.2;
            t.values_sent.resize(n);
            for (std::size_t car = 0; car < n; ++car) {
                const auto* out = consist ? consist->output(car) : nullptr;
                if (!out || !out->has_engine) continue;
                std::array<float, 9> values{};
                std::copy(out->sms_ext.begin(), out->sms_ext.end(), values.begin());
                values[8] = static_cast<float>(states[car].travelled);
                if (values == t.values_sent[car]) continue;
                t.values_sent[car] = values;
                net::SoundValues v{.train = id, .car = static_cast<std::uint32_t>(car), .vars = out->sms_ext, .travelled = values[8]};
                to_playing(framed(P(Package::sound_values), net::encode_sound_values(v)), false);
            }
        }
        // 3. Each car's lights (its DLL's flags, else its conditions as a
        // PLAYER train's) and its pipe ends.
        bool whole = false;
        if (impl.now >= t.next_view_whole) {
            whole = true;
            t.next_view_whole = impl.now + 5.0;
        }
        if (whole || impl.now >= t.next_view) {
            t.next_view = impl.now + 0.25;
            bool reversed = false;
            if (const auto lead = train.leading_end(), front = train.front_end(); lead && front)
                reversed = lead->node() != front->node() || std::abs(lead->offset() - front->offset()) > 1e-3;
            t.lights_sent.resize(n);
            t.ends_sent.resize(n, -1);
            for (std::size_t car = 0; car < n; ++car) {
                if (!states[car].definition) continue;
                const auto& definition = *states[car].definition;
                net::OpenrtsCarView view{.train = id, .car = static_cast<std::uint32_t>(car), .whole = whole};
                const auto* out = consist ? consist->output(car) : nullptr;
                const bool dll = out && out->has_engine;
                std::vector<bool> wanted;
                if (!dll) wanted = simulation::car_lights(definition, car, n, simulation::TrainKind::player, reversed, false, light_world);
                for (std::size_t k = 0; k < definition.lights.size(); ++k) {
                    const bool on = dll ? (k < out->light_flags.size() && (out->light_flags[k] & 9u) != 0) : (k < wanted.size() && wanted[k]);
                    view.lights.push_back(on ? 1 : 0);
                }
                view.pipe_ends = states[car].pipe_ends;
                const int ends = states[car].pipe_ends;
                if (!whole && t.lights_sent[car] == view.lights && t.ends_sent[car] == ends) continue;
                t.lights_sent[car] = view.lights;
                t.ends_sent[car] = ends;
                to_playing(framed(P(Package::openrts_car_view), net::encode_openrts_car_view(view)), true);
            }
        }
        // 4. Its cars for its helpers' F5.
        if (impl.now >= t.next_cars) {
            t.next_cars = impl.now + 0.5;
            std::vector<const User*> helpers;
            for (const auto& [_, user] : impl.users)
                if (user.helping == id && user.playing && user.connection) helpers.push_back(&user);
            if (!helpers.empty()) {
                const auto player = consist ? consist->player() : SIZE_MAX;
                net::OpenrtsHelperCars out{.train = id, .driven = player < n ? static_cast<std::uint32_t>(player) : 0xFFFFFFFFu};
                if (const auto* o = player < n && consist ? consist->output(player) : nullptr; o && o->has_engine && o->engine.equalising > 0.0f)
                    out.equalising = o->engine.equalising;
                const auto joints = train.joint_forces();
                out.cars.reserve(n);
                for (std::size_t i = 0; i < n; ++i) {
                    const auto& s = states[i];
                    out.cars.push_back({.pipe_ends = s.pipe_ends,
                                        .chocks = s.chocks,
                                        .valves = s.valves,
                                        .handbrake = static_cast<std::uint8_t>(std::lround(std::clamp(s.handbrake, 0.0f, 1.0f) * 100.0f)),
                                        .pipe = s.pipe,
                                        .auxiliary = s.auxiliary,
                                        .control = s.control,
                                        .cylinder = s.cylinder,
                                        .independent = s.independent,
                                        .main_reservoir = s.main_reservoir,
                                        .force = s.force,
                                        .brake_force = s.brake_force,
                                        .joint = i < joints.size() ? joints[i] : 0.0f});
                }
                const auto bytes = framed(P(Package::openrts_helper_cars), net::encode_openrts_helper_cars(out));
                for (const auto* user : helpers) transport_.send(user->connection, bytes);
            }
        }
    }
}

void GameServer::set_server_runs_trains(const bool on) {
    if (options_.server_runs_trains == on) return;
    options_.server_runs_trains = on;
    impl_->note(std::string("the server runs the trains it gives out: ") + (on ? "on" : "off"));
}

// ---- the dispatcher ---------------------------------------------------------------------

std::optional<std::uint32_t> GameServer::add_train(NewTrain made, std::string& error) {
    auto& impl = *impl_;
    if (made.cars.empty() || made.cars.size() != made.records.size()) {
        error = "no cars";
        return std::nullopt;
    }
    Train t;
    t.record.id = impl.free_train_id();
    t.record.kind = made.kind;
    t.record.subtype = made.subtype;
    t.record.top_speed = made.top_speed;
    t.record.state = made.state;
    t.record.cars = std::move(made.records);
    t.record.value_84 = 1.0f; // acceleration and deceleration (PROBABLE), as the console's default
    t.record.value_88 = 2.0f;
    if (!made.name.empty()) t.record.names = std::array<std::u16string, 2>{made.name, u""};
    t.number = made.number;
    // Each car's identity in the server's world: a new one (the server is
    // where the cars are made; a uid is not unique, numbers repeat).
    for (auto& car : made.cars) car.id = impl.cars.create();
    t.run.train = std::make_unique<simulation::Train>(std::move(made.cars));
    t.run.train->scatter_ep_fill(std::random_device{}()); // its ЭПТ's own pace (the server's for everyone)
    // The records' chocks (0x100 / 0x200, RTS's PlaceDrag) hold it here too.
    for (std::size_t i = 0; i < t.record.cars.size(); ++i) {
        if (const auto chocks = static_cast<std::uint8_t>((t.record.cars[i].flags >> 8) & 3u); chocks != 0) {
            t.run.train->set_car_flags(i, simulation::Train::CarFlags::chocks, chocks, true);
        }
    }
    // Not added: its cars never were.
    const auto unmade = [&] {
        for (const auto id : t.run.train->car_ids()) impl.cars.release(id);
        return std::nullopt;
    };
    if (!t.run.train->place(impl.network, made.node, made.offset, made.forward, &error)) return unmade();
    for (const auto& [other_id, other] : impl.trains) {
        if (!other.run.train || !other.run.train->placed()) continue;
        if (impl.covers(*t.run.train, *other.run.train) || impl.covers(*other.run.train, *t.run.train)) {
            t.run.train->vacate();
            error = "occupied by train " + std::to_string(other_id);
            return unmade();
        }
    }
    const auto pos = net::position_of(*t.run.train);
    if (!pos) {
        error = "the train could not be placed";
        return unmade();
    }
    t.record.pos = *pos;
    t.record.stands = true;
    t.stood_at = impl.now;
    t.placed_at = impl.now;
    const auto id = t.record.id;
    const auto bytes = train_packages(t.record);
    impl.trains.emplace(id, std::move(t));
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
    impl.note("train " + std::to_string(id) + " placed");
    return id;
}

bool GameServer::assign(const std::uint32_t train, const std::string_view nick, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    auto* user = impl.user_named(net::from_utf8(nick));
    if (!user) {
        error = "no player " + std::string(nick) + " (they get a train once they have logged in)";
        return false;
    }
    // The server runs the trains it gives out (ServerOptions::
    // server_runs_trains), or runs this one: an openRTS player is its
    // engineer as the server's helper (its physics and DLLs stay here).
    if (!t->by_server && options_.server_runs_trains && !t->run_choice && !t->owner && user->openrts) {
        std::string why;
        if (!run_by_server(train, true, why, false)) impl.note("train " + std::to_string(train) + ": run by the player's client (" + why + ")");
    }
    if (t->by_server) {
        if (!user->openrts) {
            error = "a train the server runs is driven from openRTS";
            return false;
        }
        give_shares_up(*user);
        end_helping(*user, net::HelperState::ended);
        // An owner of it (openrts_feature_owners), in its first engine's cab.
        if (user->owners() && !t->owner_entry(user->id)) t->owners.push_back({.user = user->id});
        start_helping(*user, train);
        impl.note("train " + std::to_string(train) + " (run by the server) given to " + std::string(nick));
        return true;
    }
    // He runs it now: no more one of its other owners, nor of another's.
    give_shares_up(*user);
    end_helping(*user, net::HelperState::ended);
    if (t->owner && t->owner != user->id) {
        if (const auto old = impl.users.find(t->owner); old != impl.users.end() && old->second.connection) {
            transport_.send(old->second.connection, assign_package(train, false, t->number, t->record.subtype, t->record.kind));
        }
    }
    t->owner = user->id;
    const bool kind_changed = t->record.kind != kind_player;
    t->record.kind = kind_player;
    if (user->connection) transport_.send(user->connection, assign_package(train, true, t->number, t->record.subtype, kind_player));
    if (user->connection && user->openrts && !t->own_state.empty()) {
        for (const auto& part : net::encode_train_state(train, t->own_state))
            transport_.send(user->connection, framed(P(Package::openrts_train_state), part));
    }
    if (kind_changed) {
        const auto info = info_package(t->record, t->number);
        for (auto& [uid, other] : impl.users) {
            if (uid != user->id && other.playing && other.connection) transport_.send(other.connection, info);
        }
    }
    impl.note("train " + std::to_string(train) + " assigned to " + std::string(nick));
    return true;
}

void GameServer::give_when_back(const std::uint32_t train, std::u16string nick) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t || nick.empty()) return;
    // Logged in now: his at once.
    if (const auto* user = impl.user_named(nick)) {
        std::string error;
        if (assign(train, utf8(nick), error)) return;
    }
    t->waiting_owner = std::move(nick);
}

void GameServer::set_train_state(const std::uint32_t train, net::Bytes state) {
    if (auto* t = impl_->train(train)) t->own_state = std::move(state);
}

bool GameServer::unassign(const std::uint32_t train, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    if (t->owner) {
        if (const auto old = impl.users.find(t->owner); old != impl.users.end() && old->second.connection) {
            transport_.send(old->second.connection, assign_package(train, false, t->number, t->record.subtype, t->record.kind));
        }
    }
    t->owner = 0;
    // Nobody drives it: it stands as a STATIC train.
    t->record.kind = kind_static;
    t->record.stands = true;
    if (t->stood_at < 0.0) t->stood_at = impl.now;
    const auto info = info_package(t->record, t->number);
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, info);
    }
    return true;
}

void GameServer::set_signal_namer(std::function<std::string(std::uint32_t)> namer) { impl_->signal_namer = std::move(namer); }

bool GameServer::set_head(const std::uint32_t train, const std::optional<bool> head_at_rear, std::string& error) {
    auto* t = impl_->train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    t->head_set = head_at_rear;
    impl_->note("train " + std::to_string(train) + "'s head: " +
                (head_at_rear ? (*head_at_rear ? "at its last car (the dispatcher's)" : "at its first car (the dispatcher's)")
                              : std::string("as its driver's cab says")));
    return true;
}

bool GameServer::set_way(const std::uint32_t train, const std::optional<bool> backing, std::string& error) {
    auto* t = impl_->train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    t->backing_set = backing;
    impl_->note("train " + std::to_string(train) + "'s way standing: " +
                (backing ? (*backing ? "backing, away from its head (the dispatcher's)" : "head first (the dispatcher's)") : std::string("head first")));
    return true;
}

std::vector<GameServer::WaitingSummary> GameServer::waiting_routes() const {
    std::vector<WaitingSummary> out;
    for (const auto& [train, w] : impl_->waiting_routes)
        out.push_back({.train = train, .why = w.why, .leg = w.leg, .waited = (std::max)(0.0, impl_->now - w.since)});
    return out;
}

std::optional<GameServer::HeadSummary> GameServer::head_of(const std::uint32_t train) const {
    const auto* t = impl_->train(train);
    if (!t) return std::nullopt;
    return HeadSummary{.train = train,
                       .head_at_rear = t->head_at_rear(),
                       .head_by_dispatcher = t->head_set.has_value(),
                       .cab_car = t->cab_car,
                       .backing_set = t->backing_set,
                       .motion = t->motion(),
                       .rear_first = t->rear_first()};
}

bool GameServer::set_kind(const std::uint32_t train, const std::uint16_t kind, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    if (kind != kind_static && kind != kind_player && kind != kind_loose) {
        error = "the kind is STATIC, PLAYER or LOOSE";
        return false;
    }
    if (kind == kind_static) return unassign(train, error);
    if (kind == kind_loose && t->owner && !unassign(train, error)) return false;
    t->record.kind = kind;
    if (kind == kind_loose) t->record.stands = false;
    if (t->owner) {
        if (const auto owner = impl.users.find(t->owner); owner != impl.users.end() && owner->second.connection)
            transport_.send(owner->second.connection, assign_package(train, true, t->number, t->record.subtype, t->record.kind));
    }
    const auto info = info_package(t->record, t->number);
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, info);
    }
    impl.note("train " + std::to_string(train) + " is " + (kind == kind_player ? "PLAYER" : "LOOSE") + " now");
    return true;
}

std::vector<simulation::CarId> GameServer::car_ids(const std::uint32_t train) const {
    const auto it = impl_->trains.find(train);
    if (it == impl_->trains.end() || !it->second.run.train) return {};
    return it->second.run.train->car_ids();
}

const simulation::CarRegistry& GameServer::car_registry() const noexcept {
    return impl_->cars;
}

bool GameServer::remove_train(const std::uint32_t train, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    // The owner is told first: rts1.exe crashed when its own train was taken
    // off the track under it (live capture 2026-11-05).
    if (t->owner) unassign(train, error);
    if (t->run.train) {
        t->run.train->vacate();
        // Deleted: its cars are gone for good.
        for (const auto id : t->run.train->car_ids()) impl.cars.release(id);
    }
    if (const auto route = impl.routes.find(train); route != impl.routes.end()) {
        impl.close_signals(route->second);
        impl.routes.erase(route);
    }
    for (std::size_t i = impl.segments.size(); i-- > 0;) {
        if (impl.segments[i].train != train) continue;
        send_segment(i, P(Package::route_segment_cancel));
        impl.segments.erase(impl.segments.begin() + static_cast<std::ptrdiff_t>(i));
    }
    impl.trains.erase(train);
    const auto bytes = package(P(Package::train_remove), [&](net::WireWriter& w) {
        w.u32(train);
        w.u8(1);
    });
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
    return true;
}

bool GameServer::couple_trains(const std::uint32_t a_id, const std::uint32_t b_id, const std::uint8_t end_a, const std::uint8_t end_b,
                               const std::uint32_t sender, const bool sims_coupled) {
    auto& impl = *impl_;
    auto* a = impl.train(a_id);
    auto* b = impl.train(b_id);
    if (!a || !b || a == b) return false;
    const auto to_playing = [&](const net::Bytes& bytes, const std::uint32_t except) {
        for (auto& [uid, user] : impl.users) {
            if (uid != except && user.playing && user.connection) transport_.send(user.connection, bytes);
        }
    };
    const auto b_owner = b->owner;
    // A train the server runs taken into a player's: its state goes to him
    // (as a player's openRTS hands its own over, openrts_handover), saved
    // before its cars leave it; its helpers go on at his train's controls.
    std::string server_handover;
    std::uint32_t server_seat = 0;
    if (b->by_server && a->owner) {
        server_handover = own_state_text(*b);
        if (!b->owners.empty()) server_seat = b->owners.front().seat;
    }
    // Its owners own A now, each in the cab he sat in (an older openRTS's
    // helpers of it help on A).
    std::vector<std::uint32_t> server_helpers;
    if (b->by_server) {
        for (const auto& o : b->owners)
            if (o.user != a->owner && !a->owner_entry(o.user)) a->owners.push_back(o);
        for (const auto& [uid, user] : impl.users)
            if (user.helping == b_id && user.helping_owner == 0 && !a->owner_entry(uid)) server_helpers.push_back(uid);
    }
    // Two openRTS players with the handover: B hands his cars over first,
    // while they are still his (his DLLs run till he hears he lost them), and
    // goes on as A's helper once they came (openrts_handover).
    const auto a_user = a->owner ? impl.users.find(a->owner) : impl.users.end();
    const auto b_user = b_owner ? impl.users.find(b_owner) : impl.users.end();
    const auto hands_over = [&](const auto& u) {
        return u != impl.users.end() && u->second.openrts && u->second.playing && u->second.connection &&
               (u->second.features & net::openrts_feature_handover) != 0;
    };
    if (b->record.kind == kind_player && b_owner && a->owner && b_owner != a->owner && hands_over(a_user) && hands_over(b_user)) {
        impl.handovers[a_id] = {.from = b_owner, .to = a->owner, .why = 1, .number = b->number, .subtype = b->record.subtype, .asked = impl.now};
        transport_.send(b_user->second.connection,
                        framed(P(Package::openrts_handover_ask), net::encode_handover_ask({.train = b_id, .into = a_id, .why = 1})));
        // Helpers seated in B (B had taken others in) go on in A.
        for (const auto& c : b->owners) a->owners.push_back(c);
    }
    // The taken-in player is told first that the train is no longer theirs.
    if (b->record.kind == kind_player && b_owner && b_owner != a->owner) {
        if (const auto it = impl.users.find(b_owner); it != impl.users.end() && it->second.connection) {
            transport_.send(it->second.connection, assign_package(b_id, false, b->number, b->record.subtype, b->record.kind));
        }
    }
    a->record.cars = net::coupled_cars(a->record.cars, b->record.cars, end_a, end_b);
    // Another car list: its head and way as set, and its driver's cab car,
    // are told again (Train::head_set).
    a->head_set.reset();
    a->backing_set.reset();
    a->cab_car = 0xFFFF;
    if (sims_coupled) {
        if (a->run.train)
            if (const auto pos = net::position_of(*a->run.train)) a->record.pos = *pos;
    } else if (a->run.train && b->run.train && a->run.train->placed() && b->run.train->placed()) {
        const bool at_front = end_a == 1;
        const bool other_front = end_b == 1;
        double gap = 0.0;
        const auto ea = at_front ? a->run.train->front_end() : a->run.train->rear_end();
        const auto eb = other_front ? b->run.train->front_end() : b->run.train->rear_end();
        if (ea && eb) {
            const simulation::TrackLocation from{ea->node(), ea->offset(), at_front ? ea->forward() : !ea->forward()};
            const simulation::TrackLocation to{eb->node(), eb->offset(), other_front ? !eb->forward() : eb->forward()};
            if (const auto d = net::track_distance(impl.network, from, to, 50.0)) gap = std::max(0.0, *d);
        }
        a->run.train->couple(*b->run.train, at_front, other_front, gap);
        if (const auto pos = net::position_of(*a->run.train)) a->record.pos = *pos;
    }
    // B's cars went into A with their ids; any left in B (not coupled on the
    // track) go with it.
    if (b->run.train)
        for (const auto id : b->run.train->car_ids()) impl.cars.release(id);
    a->count_warned = false;
    impl.trains.erase(b_id);
    b = nullptr;
    if (!server_handover.empty()) {
        const auto to = impl.users.find(a->owner);
        if (to != impl.users.end() && to->second.connection && to->second.openrts && (to->second.features & net::openrts_feature_handover) != 0) {
            net::Bytes packed(4 + compressBound(static_cast<uLong>(server_handover.size())));
            const auto size = static_cast<std::uint32_t>(server_handover.size());
            std::memcpy(packed.data(), &size, 4);
            uLongf length = static_cast<uLongf>(packed.size() - 4);
            if (compress2(packed.data() + 4, &length, reinterpret_cast<const Bytef*>(server_handover.data()), size, Z_BEST_SPEED) == Z_OK) {
                packed.resize(4 + length);
                for (const auto& part : net::encode_handover(a_id, server_seat, packed))
                    transport_.send(to->second.connection, framed(P(Package::openrts_handover), part));
                impl.note("train " + std::to_string(b_id) + " (run by the server) handed over into " + utf8(to->second.nick) + "'s train " +
                          std::to_string(a_id) + " (" + std::to_string(packed.size()) + " bytes)");
            }
        }
    }
    net::WireWriter merged;
    merged.u32(a_id);
    merged.u32(b_id);
    merged.u8(end_a);
    merged.u8(end_b);
    // To everyone but the player who coupled; the server's own coupling
    // (sender 0) to everyone, the owner of A too (rts_server.exe 0x4501E0).
    to_playing(framed(P(Package::couple), merged.data()), sender);
    if (b_owner && b_owner != a->owner) {
        if (const auto it = impl.users.find(b_owner); it != impl.users.end() && it->second.connection) {
            transport_.send(it->second.connection, package(P(Package::train_id), [&](net::WireWriter& w) {
                                w.u32(b_id);
                                w.u32(a_id);
                            }));
        }
    }
    if (a->record.pos && a->record.pos->cars.size() == a->record.cars.size()) to_playing(pos_package(a->record), sender);
    // Its helpers and owners at A's controls once they know A's cars (an
    // owner's seat is one of them; told before, his openRTS sat him in its
    // first cab).
    for (const auto uid : server_helpers) {
        if (const auto u = impl.users.find(uid); u != impl.users.end()) {
            end_helping(u->second, net::HelperState::ended);
            if ((a->owner && a->owner != uid) || a->by_server) start_helping(u->second, a_id);
        }
    }
    // Owners seated in B's cars (moved to A above) at A's controls now.
    for (const auto& c : a->owners)
        if (const auto u = impl.users.find(c.user); u != impl.users.end() && u->second.helping && u->second.helping != a_id)
            start_helping(u->second, a_id);
    const auto who = sender ? impl.users.find(sender) : impl.users.end();
    impl.note("train " + std::to_string(a_id) + " took in train " + std::to_string(b_id) + " (" +
              (who != impl.users.end() ? utf8(who->second.nick) : std::string("the server")) + ")");
    return true;
}

std::optional<std::uint32_t> GameServer::cut_train(const std::uint32_t train, const std::uint32_t car, const std::uint8_t side,
                                                   const std::uint32_t local_part, const std::uint32_t sender) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t || car == 0 || car >= t->record.cars.size()) return std::nullopt;
    const auto to_playing = [&](const net::Bytes& bytes, const std::uint32_t except) {
        for (auto& [uid, user] : impl.users) {
            if (uid != except && user.playing && user.connection) transport_.send(user.connection, bytes);
        }
    };
    auto [stay, part_cars] = net::cut_cars(t->record.cars, car, side);
    // The part keeps the kind, the owner, the number and the state of its
    // train (rts_server.exe 0x44FE34 -> 0x456958).
    Train part;
    part.record = t->record;
    part.record.id = impl.free_train_id();
    part.record.cars = std::move(part_cars);
    part.record.names.reset();
    part.record.cargo.clear();
    part.record.derail.reset();
    part.owner = t->owner;
    part.number = t->number;
    part.placed_at = impl.now;
    t->record.cars = std::move(stay);
    t->count_warned = false;
    t->head_set.reset();
    t->backing_set.reset();
    t->cab_car = 0xFFFF;
    // A train the server runs: its DLLs' states by car key, for its part.
    DllStates cut_states;
    const bool cut_by_server = t->by_server;
    if (cut_by_server && t->dlls) (void)t->dlls->consist().save_state(cut_states);
    if (t->run.train && t->run.train->placed()) {
        auto rear = t->run.train->uncouple(car, true, true);
        // Side 0: the part is the cars from `car` on, the rear ones.
        if (side == 0) {
            part.run.train = std::move(rear);
        } else {
            part.run.train = std::move(t->run.train);
            t->run.train = std::move(rear);
        }
        if (t->run.train) {
            if (const auto pos = net::position_of(*t->run.train)) t->record.pos = *pos;
        }
        if (part.run.train) {
            if (const auto pos = net::position_of(*part.run.train)) part.record.pos = *pos;
        }
    }
    const auto new_id = part.record.id;
    impl.trains.emplace(new_id, std::move(part));
    // A train the server runs: it keeps its DLLs for the cars it kept, the
    // part runs on here with its own (as RTS's part runs on, 0x4EEC50),
    // their states as they were; who is at the controls of a cab in the
    // part goes with it.
    if (cut_by_server) {
        t = impl.train(train);
        auto* p = impl.train(new_id);
        if (t && p) {
            (void)regroup_dlls(*t, {}, false);
            p->by_server = true;
            p->dlls.reset();
            p->run.role = simulation::TrainRole::standing;
            p->next_pos = impl.now;
            (void)regroup_dlls(*p, cut_states, false);
            // Its owners seated in the part own the part now.
            const auto in_part = [&](const std::uint32_t uid) {
                return std::any_of(p->record.cars.begin(), p->record.cars.end(), [&](const net::TrainCar& c) { return c.uid == uid; });
            };
            for (const auto& o : t->owners)
                if (in_part(o.seat)) p->owners.push_back(o);
            std::erase_if(t->owners, [&](const Train::Owner& o) { return in_part(o.seat); });
            for (auto& [uid, user] : impl.users) {
                if (user.helping != train || user.helping_owner != 0) continue;
                const bool owner = p->owner_entry(uid) != nullptr;
                // An older openRTS's helper: by the cab he watched.
                const bool helper_in_part = !t->owner_entry(uid) && user.watch_car != 0xFFFFFFFFu &&
                                            (side == 0 ? user.watch_car >= car : user.watch_car < car);
                if (!owner && !helper_in_part) continue;
                start_helping(user, new_id);
            }
        }
    }
    const auto who = sender ? impl.users.find(sender) : impl.users.end();
    if (who != impl.users.end() && who->second.connection) {
        transport_.send(who->second.connection, package(P(Package::train_id), [&](net::WireWriter& w) {
                            w.u32(local_part);
                            w.u32(new_id);
                        }));
    }
    to_playing(framed(P(Package::uncouple), net::encode_uncouple({.train = train, .car = car, .part = new_id, .side = side})), sender);
    if (const auto* p = impl.train(new_id); p && p->record.pos) to_playing(pos_package(p->record), sender);
    // A player taken in whose cab is in the part gets it back: its owner
    // hands its cars over first, then it is his and he drives it again.
    if (auto* p = impl.train(new_id); p && !t->owners.empty()) {
        const auto has = [&](const std::uint32_t uid) {
            return std::any_of(p->record.cars.begin(), p->record.cars.end(), [&](const net::TrainCar& c) { return c.uid == uid; });
        };
        const auto goes = std::find_if(t->owners.begin(), t->owners.end(), [&](const Train::Owner& c) { return has(c.seat); });
        if (goes != t->owners.end()) {
            const auto back = *goes;
            t->owners.erase(goes);
            // Others seated in the part own the part with him (an older
            // openRTS's helpers there help no more: their train left).
            std::vector<Train::Owner> along;
            for (const auto& c : t->owners)
                if (has(c.seat)) along.push_back(c);
            std::erase_if(t->owners, [&](const Train::Owner& c) { return has(c.seat); });
            std::vector<std::uint32_t> left;
            for (const auto& c : along) {
                const auto u = impl.users.find(c.user);
                if (u != impl.users.end() && u->second.owners()) p->owners.push_back(c);
                else left.push_back(c.user);
            }
            const auto owner = impl.users.find(p->owner);
            const auto taker = impl.users.find(back.user);
            if (taker != impl.users.end() && taker->second.playing && taker->second.connection) {
                if (owner != impl.users.end() && owner->second.connection) {
                    impl.handovers[new_id] = {.from = p->owner, .to = back.user, .why = 2, .asked = impl.now};
                    transport_.send(owner->second.connection, framed(P(Package::openrts_handover_ask),
                                                                     net::encode_handover_ask({.train = new_id, .into = new_id, .why = 2})));
                    transport_.send(owner->second.connection, assign_package(new_id, false, p->number, p->record.subtype, p->record.kind));
                }
                end_helping(taker->second, net::HelperState::ended);
                p->owner = back.user;
                p->record.kind = kind_player;
                if (back.number != 0) {
                    p->number = back.number;
                    p->record.subtype = back.subtype;
                }
                transport_.send(taker->second.connection, assign_package(new_id, true, p->number, p->record.subtype, p->record.kind));
                impl.note("train " + std::to_string(new_id) + " cut off with " + utf8(taker->second.nick) + "'s cab: his again");
            }
            // Its owners along: at the part's controls (its openRTS now his).
            for (const auto& c : p->owners)
                if (const auto u = impl.users.find(c.user); u != impl.users.end() && u->second.helping == train) start_helping(u->second, new_id);
            for (const auto user_id : left)
                if (const auto u = impl.users.find(user_id); u != impl.users.end()) end_helping(u->second, net::HelperState::ended);
        }
    }
    impl.note("train " + std::to_string(train) + " cut at car " + std::to_string(car) + ": part " + std::to_string(new_id) + " (" +
              (who != impl.users.end() ? utf8(who->second.nick) : std::string("the server")) + ")");
    return new_id;
}

bool GameServer::couple(const std::uint32_t a_id, const std::uint32_t b_id, std::string& error) {
    auto& impl = *impl_;
    auto* a = impl.train(a_id);
    auto* b = impl.train(b_id);
    if (!a || !b || a == b) {
        error = !a ? "no train " + std::to_string(a_id) : !b ? "no train " + std::to_string(b_id) : "a train with itself";
        return false;
    }
    if (!a->run.train || !b->run.train || !a->run.train->placed() || !b->run.train->placed()) {
        error = "both trains must be on the track";
        return false;
    }
    // The ends that face each other, the nearest within 50 m (as the
    // server's own coupling of a LOOSE train, rts_server.exe 0x40DCDC).
    std::optional<std::pair<double, std::pair<std::uint8_t, std::uint8_t>>> best;
    for (const bool at_front : {true, false}) {
        for (const bool other_front : {true, false}) {
            const auto ea = at_front ? a->run.train->front_end() : a->run.train->rear_end();
            const auto eb = other_front ? b->run.train->front_end() : b->run.train->rear_end();
            if (!ea || !eb) continue;
            const simulation::TrackLocation from{ea->node(), ea->offset(), at_front ? ea->forward() : !ea->forward()};
            const simulation::TrackLocation to{eb->node(), eb->offset(), other_front ? !eb->forward() : eb->forward()};
            const auto d = net::track_distance(impl.network, from, to, 50.0);
            if (d && *d >= -1.0 && (!best || std::abs(*d) < best->first))
                best = std::pair{std::abs(*d), std::pair{static_cast<std::uint8_t>(at_front ? 1 : 0), static_cast<std::uint8_t>(other_front ? 1 : 0)}};
        }
    }
    if (!best) {
        error = "the trains do not stand end to end within 50 m";
        return false;
    }
    return couple_trains(a_id, b_id, best->second.first, best->second.second, 0);
}

bool GameServer::cut(const std::uint32_t train, const std::uint32_t car, std::string& error) {
    const auto* t = impl_->train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    if (car == 0 || car >= t->record.cars.size()) {
        error = "train " + std::to_string(train) + " has no coupling before car " + std::to_string(car) + " (1.." +
                std::to_string(t->record.cars.size() - 1) + ")";
        return false;
    }
    return cut_train(train, car, 0, 0, 0).has_value();
}

bool GameServer::message(const std::string_view nick, const std::u16string_view text, std::string& error) {
    auto& impl = *impl_;
    const auto bytes = package(P(Package::message), [&](net::WireWriter& w) { w.text_u32(text); });
    bool sent = false;
    for (auto& [_, user] : impl.users) {
        if (!user.connection) continue;
        if (nick != "*" && utf8(user.nick) != nick) continue;
        transport_.send(user.connection, bytes);
        sent = true;
    }
    if (!sent) error = nick == "*" ? "nobody is connected" : "no player " + std::string(nick) + " connected";
    return sent;
}

void GameServer::set_paused(const bool paused) {
    if (paused == paused_) return;
    paused_ = paused;
    const auto bytes = package(P(Package::pause), [&](net::WireWriter& w) { w.u8(paused ? 1 : 0); });
    for (auto& [_, user] : impl_->users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
}

void GameServer::set_clock(const float speed, const std::uint8_t season) {
    auto& impl = *impl_;
    const float pace = std::clamp(speed, 1.0f, 3600.0f);
    const std::uint8_t chosen = (std::min)(season, std::uint8_t{3});
    if (pace == speed_ && chosen == options_.season) return;
    static constexpr const char* seasons[] = {"spring", "summer", "autumn", "winter"};
    if (pace != speed_) impl.note("clock: x" + std::to_string(static_cast<int>(pace)));
    if (chosen != options_.season) impl.note(std::string("season: ") + seasons[chosen]);
    speed_ = pace;
    options_.season = chosen;
    const auto clock = framed(P(Package::openrts_clock), net::encode_openrts_clock({.speed = speed_, .season = options_.season}));
    const auto time = time_package(time_);
    for (auto& [_, user] : impl.users) {
        if (!user.playing || !user.connection) continue;
        if (user.openrts || user.console) transport_.send(user.connection, clock);
        transport_.send(user.connection, time);
    }
}

void GameServer::set_time(const double seconds) {
    time_ = std::fmod(std::fmod(seconds, 86400.0) + 86400.0, 86400.0);
    const auto bytes = time_package(time_);
    for (auto& [_, user] : impl_->users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
}

bool GameServer::set_junction(const std::uint32_t node, const std::optional<std::uint32_t> branch, const std::optional<bool> lock,
                              std::string& error) {
    auto& impl = *impl_;
    const auto* n = impl.network.node(node);
    auto* state = impl.network.junction(node);
    if (!n || n->kind != formats::TrackNodeKind::junction || !state) {
        error = "node " + std::to_string(node) + " is no junction";
        return false;
    }
    if (branch) {
        if (*branch >= n->branch_count()) {
            error = "junction " + std::to_string(node) + " has " + std::to_string(n->branch_count()) + " branches";
            return false;
        }
        // Not out from under a train's route laid over it (the console's too;
        // testers 2026-11-21): cancel that route first.
        if (const auto held = impl.holder(node); held && state->selected != *branch) {
            for (const auto& [junction, wanted] : impl.routes.at(*held).junctions) {
                if (junction == node && wanted != *branch) {
                    error = "junction " + std::to_string(node) + " is on train " + std::to_string(*held) + "'s route: cancel it first";
                    return false;
                }
            }
        }
        if (state->selected != *branch && !impl.network.throw_junction(node, *branch)) {
            error = "junction " + std::to_string(node) + " is occupied or reserved";
            return false;
        }
    }
    if (lock) {
        if (*lock) impl.locked.insert(node);
        else impl.locked.erase(node);
    }
    const auto bytes = junction_package({.index = node - 1, .branch = impl.network.junction(node)->selected,
                                         .lock = static_cast<std::uint8_t>(impl.locked.contains(node) ? 1 : 0)});
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
    return true;
}

bool GameServer::set_signal(const std::uint32_t item, const std::optional<formats::SignalAspect> aspect, std::string& error) {
    auto& impl = *impl_;
    if (!impl.signals) {
        error = "the route's signals did not load";
        return false;
    }
    if (impl.signals->dispatched()) {
        const auto unit = impl.signals->unit_of_item(item);
        if (!unit) {
            error = "no signal on item " + std::to_string(item);
            return false;
        }
        if (aspect) {
            impl.signals->hold_aspect(*unit, *aspect, true);
        } else {
            impl.signals->set_unit_mode(*unit, simulation::UnitMode::automatic);
        }
        return true;
    }
    bool found = false;
    const auto& heads = impl.signals->heads();
    for (std::uint32_t h = 0; h < heads.size(); ++h) {
        if (heads[h].track_item != item) continue;
        found = true;
        if (aspect) {
            simulation::SignalOverride value;
            value.aspect = *aspect;
            value.draw_state = -2; // the type's draw state for the aspect
            impl.signals->set_override(h, value);
        } else {
            impl.signals->clear_override(h);
        }
    }
    if (!found) {
        error = "no signal head on item " + std::to_string(item);
        return false;
    }
    if (aspect) impl.manual.insert(item);
    else impl.manual.erase(item);
    return true;
}

namespace {

[[nodiscard]] const char* mode_name(const simulation::UnitMode mode) {
    switch (mode) {
    case simulation::UnitMode::open: return "open";
    case simulation::UnitMode::automatic: return "automatic block";
    default: return "manual";
    }
}

[[nodiscard]] std::string lower_text(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

} // namespace

bool GameServer::control_signal(const std::uint32_t item, const SignalAction action, std::string& error) {
    auto* signals = impl_->signals;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    const auto unit = signals->unit_of_item(item);
    if (!unit) {
        error = "no signal on item " + std::to_string(item);
        return false;
    }
    switch (action) {
    case SignalAction::open: signals->set_unit_mode(*unit, simulation::UnitMode::open); break;
    case SignalAction::automatic: signals->set_unit_mode(*unit, simulation::UnitMode::automatic); break;
    case SignalAction::close: signals->hold_aspect(*unit, formats::SignalAspect::stop_and_proceed, false); break;
    case SignalAction::defaults:
        if (!signals->defaults(*unit)) {
            error = "signal " + std::to_string(item) + " has no defaults (no SignalUnit in the route database)";
            return false;
        }
        signals->restore_defaults(*unit);
        break;
    }
    return true;
}

bool GameServer::set_signal_type_mode(const std::string_view type, const simulation::UnitMode mode, std::size_t& count, std::string& error) {
    auto* signals = impl_->signals;
    count = 0;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    const auto wanted = lower_text(type);
    std::set<std::uint32_t> units;
    for (const auto& head : signals->heads()) {
        if (!head.type || lower_text(head.type->name) != wanted) continue;
        if (const auto unit = signals->unit_of_item(head.track_item)) units.insert(*unit);
    }
    if (units.empty()) {
        error = "no signal of type " + std::string(type);
        return false;
    }
    for (const auto unit : units) signals->set_unit_mode(unit, mode);
    count = units.size();
    return true;
}

bool GameServer::set_signal_defaults(std::string& error) {
    auto* signals = impl_->signals;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    signals->set_defaults_from_state();
    return true;
}

bool GameServer::set_signal_type_shown(const std::string_view type, const bool on, std::size_t& count, std::string& error) {
    auto* signals = impl_->signals;
    count = 0;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    const auto wanted = lower_text(type);
    std::set<std::uint32_t> units;
    for (const auto& head : signals->heads()) {
        if (!head.type || lower_text(head.type->name) != wanted) continue;
        if (const auto unit = signals->unit_of_item(head.track_item)) units.insert(*unit);
    }
    if (units.empty()) {
        error = "no signal of type " + std::string(type);
        return false;
    }
    signals->set_shown_as_normal(type, on);
    count = units.size();
    return true;
}

bool GameServer::control_signal_unit(const net::SignalControl& control, std::string& error) {
    auto* signals = impl_->signals;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    if (control.unit >= signals->unit_count()) {
        error = "no signal unit " + std::to_string(control.unit);
        return false;
    }
    const auto mode = static_cast<int>(control.mode);
    if (mode == 1 || mode == 2) {
        signals->set_unit_mode(control.unit, mode == 1 ? simulation::UnitMode::open : simulation::UnitMode::automatic);
    } else if (control.aspect <= static_cast<std::uint16_t>(formats::SignalAspect::failed)) {
        signals->hold_aspect(control.unit, static_cast<formats::SignalAspect>(control.aspect), control.pinned != 0);
    } else {
        error = "no aspect " + std::to_string(control.aspect);
        return false;
    }
    return true;
}

bool GameServer::restore_signal_defaults(std::string& error) {
    auto* signals = impl_->signals;
    if (!signals || !signals->dispatched()) {
        error = signals ? "the signals are not run as rts_server.exe runs them" : "the route's signals did not load";
        return false;
    }
    for (std::uint32_t unit = 0; unit < signals->unit_count(); ++unit) signals->restore_defaults(unit);
    return true;
}

std::string GameServer::signal_report(const std::uint32_t item) const {
    const auto* signals = impl_->signals;
    if (!signals) return "the route's signals did not load";
    std::string text = "signal " + std::to_string(item) + ": ";
    if (!signals->dispatched()) {
        for (const auto& head : signals->heads()) {
            if (head.track_item != item) continue;
            text += formats::to_string(head.aspect());
            text += ' ';
        }
        return text;
    }
    const auto unit = signals->unit_of_item(item);
    if (!unit) return "no signal on item " + std::to_string(item);
    text += "unit " + std::to_string(*unit) + ", ";
    text += mode_name(signals->unit_mode(*unit));
    text += ", ";
    text += formats::to_string(signals->unit_aspect(*unit));
    if (signals->unit_pinned(*unit)) text += " (the dispatcher's)";
    if (const auto value = signals->defaults(*unit)) {
        text += "; default ";
        text += mode_name(value->mode);
        if (value->mode == simulation::UnitMode::manual) text += std::string(" at ") + formats::to_string(value->aspect);
    } else {
        text += "; no defaults";
    }
    std::string types;
    for (const auto h : signals->unit_heads(*unit)) {
        if (const auto* type = signals->heads()[h].type) types += (types.empty() ? "" : ", ") + type->name;
    }
    if (!types.empty()) text += "; " + types;
    return text;
}

bool GameServer::kick(const std::string_view nick, std::string& error) {
    auto* user = impl_->user_named(net::from_utf8(nick));
    if (!user || !user->connection) {
        error = "no player " + std::string(nick) + " connected";
        return false;
    }
    transport_.close(user->connection);
    return true;
}

bool GameServer::set_route(const std::uint32_t train, const std::vector<std::vector<std::uint32_t>>& stops, std::string& result) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t || !t->run.train || !t->run.train->placed()) {
        result = t ? "train " + std::to_string(train) + " is not on the server's track" : "no train " + std::to_string(train);
        return false;
    }
    if (!impl.signals) {
        result = "the route's signals did not load";
        return false;
    }
    if (stops.empty()) {
        result = "no signal to run to";
        return false;
    }
    // Where each candidate head stands (the direction it protects).
    const auto& heads = impl.signals->heads();
    const auto places = [&](const std::vector<std::uint32_t>& items) {
        std::vector<simulation::TrackLocation> out;
        for (const auto& head : heads) {
            if (!head.placed) continue;
            if (std::find(items.begin(), items.end(), head.track_item) != items.end()) out.push_back({head.node, head.offset, head.forward});
        }
        return out;
    };
    // From the end it runs from (its driver's cab end, standing), else the
    // other one.
    std::vector<std::pair<simulation::TrackLocation, bool>> starts; // where, from the rear
    for (const bool rear : {t->rear_first(), !t->rear_first()})
        if (const auto end = t->end_facing(rear)) starts.emplace_back(*end, rear);
    std::optional<simulation::TrainRoute> best;
    bool from_rear = false;
    for (std::size_t which = 0; which < starts.size(); ++which) {
        const auto& start = starts[which].first;
        simulation::PathPlan plan;
        plan.name = "route";
        plan.start = start;
        bool reached = true;
        for (std::size_t i = 0; i < stops.size() && reached; ++i) {
            // The nearest of the stop's heads from where the plan has got to.
            std::optional<simulation::TrackLocation> chosen;
            double shortest = 0.0;
            for (const auto& place : places(stops[i])) {
                auto trial = plan;
                trial.points.push_back({.kind = simulation::PlanPointKind::end, .node = place.node, .offset = place.offset,
                                        .avoid = impl.occupied_by_others(train)});
                const auto route = simulation::build_route(impl.network, trial);
                if (!route.ok() || route.legs.size() != 1) continue;
                const double length = route.legs[0].length();
                if (!chosen || length < shortest) {
                    chosen = place;
                    shortest = length;
                }
            }
            if (!chosen) {
                reached = false;
                break;
            }
            if (!plan.points.empty()) plan.points.back().kind = simulation::PlanPointKind::via;
            plan.points.push_back({.kind = simulation::PlanPointKind::end, .node = chosen->node, .offset = chosen->offset,
                                   .avoid = impl.occupied_by_others(train)});
        }
        if (!reached) continue;
        auto route = simulation::build_route(impl.network, plan);
        if (route.ok() && route.legs.size() == 1) {
            best = std::move(route);
            from_rear = starts[which].second;
            break;
        }
    }
    if (!best) {
        result = "no way from train " + std::to_string(train) + " to the signal";
        return false;
    }
    if (hold_leg(train, best->legs[0], from_rear, result)) {
        impl.waiting_routes.erase(train);
        return true;
    }
    // Its junctions on another train's route or under a train: it waits for
    // them (set when they are free), as RTS's queued routes do.
    const bool busy = result.find("'s route") != std::string::npos || result.find("occupied") != std::string::npos;
    if (!busy) return false;
    if (impl.retrying_route) impl.retry_leg = best->legs[0];
    if (!impl.retrying_route) {
        impl.waiting_routes[train] = {.stops = stops, .why = result, .since = impl.now, .owner = t->owner, .leg = best->legs[0]};
        result = "train " + std::to_string(train) + "'s route waits (" + result + "): it is set when the junctions are free";
        impl.note(result);
        return true;
    }
    return false;
}

bool GameServer::hold_leg(const std::uint32_t train, const simulation::RouteLeg& leg, const bool from_rear, std::string& result,
                          const bool shunting) {
    auto& impl = *impl_;
    impl.requests.erase(train); // set_requested_route keeps its own after
    // Every junction of its way, set as wanted or not (2026-11-29: one
    // already in place was not checked at all, and two opposing routes held
    // one crossover; RTS checks each one of a segment's path):
    // - not locked by the dispatcher;
    // - not on another train's route, unless already in place and that
    //   route passes it the same way: trains following one another share it
    //   (their signals still show what the blocks give);
    // - one to throw, not under a train.
    for (const auto& j : leg.junctions) {
        const auto* state = impl.network.junction(j.junction);
        if (!state) continue;
        const bool in_place = state->selected == j.branch;
        if (impl.locked.contains(j.junction)) {
            result = "junction " + std::to_string(j.junction) + " is locked";
            return false;
        }
        if (in_place) {
            if (const auto other = impl.holder_other_way(j.junction, train, j)) {
                result = "junction " + std::to_string(j.junction) + " is on train " + std::to_string(*other) + "'s route the other way";
                return false;
            }
            continue;
        }
        for (const auto& [tid, route] : impl.routes) {
            if (tid == train) continue;
            for (const auto& [junction, _] : route.junctions) {
                if (junction != j.junction) continue;
                result = "junction " + std::to_string(j.junction) + " is on train " + std::to_string(tid) + "'s route";
                return false;
            }
        }
        if (state->occupied) {
            result = "junction " + std::to_string(j.junction) + " is occupied";
            return false;
        }
    }
    std::size_t thrown = 0;
    Impl::HeldRoute held{.leg = leg, .rear_first = from_rear, .shunting = shunting};
    // A shunting order: the train's signal mode SHUNT (as an activity's
    // SetSignalMode), its shunting heads obeyed, till the route ends.
    if (shunting && impl.signals) {
        if (const auto* t = impl.train(train); t && t->run.train) {
            held.sim_train = t->run.train->id();
            impl.signals->set_train_settings(held.sim_train,
                                            simulation::TrainSignalSettings{.mode = simulation::SignalMode::shunt, .obey_shunting = true});
        }
    }
    for (const auto& j : leg.junctions) {
        const auto* state = impl.network.junction(j.junction);
        if (!state) continue;
        if (state->selected != j.branch) {
            if (!impl.network.throw_junction(j.junction, j.branch)) {
                result = "junction " + std::to_string(j.junction) + " could not be thrown";
                return false;
            }
            ++thrown;
            const auto bytes = junction_package({.index = j.junction - 1, .branch = j.branch,
                                                 .lock = static_cast<std::uint8_t>(impl.locked.contains(j.junction) ? 1 : 0)});
            for (auto& [_, user] : impl.users) {
                if (user.playing && user.connection) transport_.send(user.connection, bytes);
            }
        }
        held.junctions.emplace_back(j.junction, j.distance);
    }
    const auto count = held.junctions.size();
    held.sent = static_cast<float>(leg.length());
    if (const auto old = impl.routes.find(train); old != impl.routes.end()) impl.replace_route(held, old->second);
    else impl.open_signals(held);
    const auto opened = held.opened.size();
    impl.routes[train] = std::move(held);
    send_route_left(train, static_cast<float>(leg.length()), from_rear);
    char text[160];
    std::snprintf(text, sizeof text, "train %u's route: %.0f m, %zu junctions (%zu thrown), held until its rear has passed them, %zu signals opened",
                  train, leg.length(), count, thrown, opened);
    result = text;
    impl.note(result);
    return true;
}

std::vector<simulation::CarPlacement> GameServer::train_cars(const std::uint32_t train) const {
    const auto it = impl_->trains.find(train);
    if (it == impl_->trains.end() || !it->second.run.train || !it->second.run.train->placed()) return {};
    return it->second.run.train->car_ends();
}

std::optional<simulation::TrackLocation> GameServer::train_end(const std::uint32_t train, const bool rear) const {
    const auto it = impl_->trains.find(train);
    if (it == impl_->trains.end() || !it->second.run.train || !it->second.run.train->placed()) return std::nullopt;
    const auto end = rear ? it->second.run.train->rear_end() : it->second.run.train->front_end();
    if (!end) return std::nullopt;
    return simulation::TrackLocation{end->node(), end->offset(), rear ? !end->forward() : end->forward()};
}

std::optional<simulation::RouteLeg> GameServer::route_leg(const std::uint32_t train) const {
    const auto it = impl_->routes.find(train);
    if (it == impl_->routes.end()) return std::nullopt;
    return it->second.leg;
}

std::vector<std::uint32_t> GameServer::route_junctions(const std::uint32_t train) const {
    std::vector<std::uint32_t> out;
    if (const auto it = impl_->routes.find(train); it != impl_->routes.end()) {
        for (const auto& [node, _] : it->second.junctions) out.push_back(node);
    }
    return out;
}

GameServer::RoutePreview GameServer::preview_route(const std::uint32_t train, const RouteRequest& request) const {
    const auto& impl = *impl_;
    RoutePreview out;
    const auto it = impl.trains.find(train);
    if (it == impl.trains.end() || !it->second.run.train || !it->second.run.train->placed()) {
        out.error = "train " + std::to_string(train) + " is not on the server's track";
        return out;
    }
    if (!request.end) {
        out.error = "no end set";
        return out;
    }
    const auto& sim = *it->second.run.train;
    const auto end = request.rear_first ? sim.rear_end() : sim.front_end();
    if (!end) {
        out.error = "train " + std::to_string(train) + " has no end on the track";
        return out;
    }
    simulation::PathPlan plan;
    plan.name = "route";
    plan.start = {end->node(), end->offset(), request.rear_first ? !end->forward() : end->forward()};
    const auto avoid = impl.occupied_by_others(train);
    for (const auto& v : request.via)
        plan.points.push_back({.kind = simulation::PlanPointKind::via, .node = v.node, .offset = v.offset, .branches = request.branches, .avoid = avoid});
    plan.points.push_back(
        {.kind = simulation::PlanPointKind::end, .node = request.end->node, .offset = request.end->offset, .branches = request.branches, .avoid = avoid});
    const auto built = simulation::build_route(impl.network, plan);
    if (!built.ok() || built.legs.size() != 1 || built.legs[0].length() <= 0.5) {
        out.error = built.error.empty() ? "no free way through the points (behind the train, or other trains stand on it)" : built.error;
        return out;
    }
    out.ok = true;
    out.leg = built.legs[0];
    return out;
}

bool GameServer::set_requested_route(const std::uint32_t train, const RouteRequest& request, std::string& result) {
    auto preview = preview_route(train, request);
    if (!preview.ok) {
        result = preview.error;
        return false;
    }
    // The old route freed first (an edit), kept if the new one cannot be set.
    std::optional<Impl::HeldRoute> old;
    if (const auto it = impl_->routes.find(train); it != impl_->routes.end()) {
        old = std::move(it->second);
        impl_->close_signals(*old);
        old->opened.clear();
        old->shunt_units.clear();
        impl_->routes.erase(it);
    }
    if (!hold_leg(train, preview.leg, request.rear_first, result, request.shunting)) {
        if (old) {
            impl_->open_signals(*old);
            impl_->routes[train] = std::move(*old);
        }
        return false;
    }
    impl_->requests[train] = request;
    if (request.shunting) result += " (shunting order)";
    impl_->drop_waiting_route(train, "a route set on the map");
    return true;
}

std::optional<std::uint64_t> GameServer::train_sim_id(const std::uint32_t train) const {
    const auto it = impl_->trains.find(train);
    if (it == impl_->trains.end() || !it->second.run.train) return std::nullopt;
    return it->second.run.train->id();
}

std::optional<GameServer::RouteRequest> GameServer::route_request(const std::uint32_t train) const {
    if (!impl_->routes.contains(train)) return std::nullopt;
    const auto it = impl_->requests.find(train);
    if (it == impl_->requests.end()) return std::nullopt;
    return it->second;
}

bool GameServer::cancel_route(const std::uint32_t train, std::string& error) {
    if (impl_->waiting_routes.erase(train) && !impl_->routes.contains(train)) return true;
    const auto it = impl_->routes.find(train);
    if (it == impl_->routes.end()) {
        error = "train " + std::to_string(train) + " has no route";
        return false;
    }
    const bool rear_first = it->second.rear_first;
    impl_->close_signals(it->second);
    impl_->routes.erase(it);
    send_route_left(train, -1.0f, rear_first);
    return true;
}

void GameServer::send_route_left(const std::uint32_t train, const float left, const bool rear_first) {
    auto& impl = *impl_;
    if (auto* t = impl.train(train)) {
        if (left < 0.0f) t->record.route_left.reset();
        else t->record.route_left = std::pair<float, std::uint8_t>{left, static_cast<std::uint8_t>(rear_first ? 1 : 0)};
    }
    const auto bytes = package(P(Package::route_left), [&](net::WireWriter& w) {
        w.u32(train);
        w.f32(left);
        w.u8(rear_first ? 1 : 0);
    });
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
}

bool GameServer::lay_route(const std::uint32_t train, const double length, const bool rear_first, std::string& result) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t || !t->run.train || !t->run.train->placed()) {
        result = t ? "train " + std::to_string(train) + " is not on the server's track" : "no train " + std::to_string(train);
        return false;
    }
    if (length <= 0.0) {
        result = "a route of no length";
        return false;
    }
    // From the head (the rear, running rear first), along the junctions as
    // they stand.
    const auto end = rear_first ? t->run.train->rear_end() : t->run.train->front_end();
    if (!end) {
        result = "train " + std::to_string(train) + " has no end on the track";
        return false;
    }
    const simulation::TrackLocation start{end->node(), end->offset(), rear_first ? !end->forward() : end->forward()};
    simulation::TrackTraveller walk(impl.network, start.node, start.offset, start.forward);
    const auto moved = walk.move(length);
    if (moved.moved <= 0.0) {
        result = "no track ahead of train " + std::to_string(train);
        return false;
    }
    simulation::PathPlan plan;
    plan.name = "route";
    plan.start = start;
    simulation::PlanPoint point{.kind = simulation::PlanPointKind::end, .node = walk.node(), .offset = walk.offset()};
    for (const auto& pass : moved.junctions) point.through.push_back(pass.junction);
    plan.points.push_back(std::move(point));
    const auto built = simulation::build_route(impl.network, plan);
    if (!built.ok() || built.legs.size() != 1) {
        result = "the route could not be laid: " + built.error;
        return false;
    }
    Impl::HeldRoute held{.leg = built.legs[0], .rear_first = rear_first};
    for (const auto& j : held.leg.junctions) held.junctions.emplace_back(j.junction, j.distance);
    const auto count = held.junctions.size();
    held.sent = static_cast<float>(held.leg.length());
    held.send_at = impl.now + 0.5;
    if (const auto old = impl.routes.find(train); old != impl.routes.end()) impl.replace_route(held, old->second);
    else impl.open_signals(held);
    const auto opened = held.opened.size();
    impl.routes[train] = std::move(held);
    send_route_left(train, static_cast<float>(impl.routes[train].leg.length()), rear_first);
    char text[160];
    std::snprintf(text, sizeof text, "train %u's route: %.0f m along the junctions as they stand%s, %zu junctions held, %zu signals opened",
                  train, impl.routes[train].leg.length(), moved.ok() ? "" : " (to the end of the track)", count, opened);
    result = text;
    impl.note(result);
    if (!impl.retrying_route) impl.drop_waiting_route(train, "another route laid");
    return true;
}

void GameServer::set_weather(net::OpenrtsWeather weather) {
    auto& impl = *impl_;
    if (weather.weather > 3) weather.weather = 0;
    const bool changed = weather.dynamic != weather_.dynamic || weather.weather != weather_.weather || weather.seed != weather_.seed;
    weather_ = weather;
    weather_sent_ = impl.now;
    const auto bytes = framed(P(Package::openrts_weather), net::encode_openrts_weather(weather_));
    for (auto& [_, user] : impl.users) {
        if ((user.openrts || user.console) && user.playing && user.connection) transport_.send(user.connection, bytes);
    }
    if (changed) {
        static constexpr const char* names[] = {"clear", "snow", "rain", "thunderstorm"};
        impl.note(weather_.dynamic ? "weather: dynamic, seed " + std::to_string(weather_.seed) : std::string("weather: ") + names[weather_.weather]);
    }
}

std::vector<StandingTrain> GameServer::standing_trains() const {
    std::vector<StandingTrain> out;
    for (const auto& [id, t] : impl_->trains) {
        if (!t.run.train || !t.run.train->placed()) continue;
        const auto front = t.run.train->front_end();
        if (!front) continue;
        StandingTrain s{.id = id, .number = t.number, .kind = t.record.kind, .subtype = t.record.subtype, .state = t.record.state,
                        .top_speed = t.record.top_speed, .node = front->node(), .offset = front->offset(), .forward = front->forward(),
                        .cars = t.record.cars};
        if (t.record.names) {
            s.name = (*t.record.names)[0];
            s.notes = (*t.record.names)[1];
        }
        if (t.owner) {
            if (const auto u = impl_->users.find(t.owner); u != impl_->users.end()) s.owner = u->second.nick;
        } else {
            s.owner = t.waiting_owner;
        }
        s.own_state = t.own_state;
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<TrainSummary> GameServer::trains() const {
    std::vector<TrainSummary> out;
    for (const auto& [id, t] : impl_->trains) {
        TrainSummary s{.id = id, .number = t.number, .kind = t.record.kind, .cars = t.record.cars.size()};
        if (const auto route = impl_->routes.find(id); route != impl_->routes.end()) s.route_junctions = route->second.junctions.size();
        if (t.owner) {
            if (const auto it = impl_->users.find(t.owner); it != impl_->users.end()) s.owner = utf8(it->second.nick);
        }
        for (const auto& o : t.owners)
            if (const auto it = impl_->users.find(o.user); it != impl_->users.end()) s.owners.push_back(utf8(it->second.nick));
        s.by_server = t.by_server;
        s.placed = t.run.train && t.run.train->placed();
        s.stands = t.record.stands;
        s.rear_first = t.rear_first();
        if (t.record.pos) {
            s.speed = t.record.pos->speed;
            char text[64];
            std::snprintf(text, sizeof text, "node %u at %.1f m", t.record.pos->node, t.record.pos->offset);
            s.where = text;
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<UserSummary> GameServer::users() const {
    std::vector<UserSummary> out;
    for (const auto& [id, user] : impl_->users) {
        UserSummary s{.id = id, .nick = utf8(user.nick), .address = user.address, .connected = user.connection != 0, .playing = user.playing,
                      .console = user.console};
        s.openrts = user.openrts;
        s.helping = user.helping;
        s.asking = user.asking;
        for (const auto& [tid, t] : impl_->trains) {
            if (t.owner == id) s.trains.push_back(tid);
            if (std::any_of(t.owners.begin(), t.owners.end(), [&](const Train::Owner& o) { return o.user == id; })) s.owns.push_back(tid);
        }
        // The camera's place as the route has it: its tile and the place in
        // it (x east, y up, z north, from the tile's middle).
        if (user.position && user.position->size() >= 28) {
            net::WireReader r(*user.position);
            r.skip(12);
            const auto tile_x = r.i16();
            const auto tile_z = r.i16();
            const auto x = r.f32();
            const auto y = r.f32();
            const auto z = r.f32();
            char text[128];
            std::snprintf(text, sizeof text, "camera at tile %d, %d (x %.0f, y %.0f, z %.0f)", tile_x, tile_z, x, y, z);
            s.where = text;
            // How far it is from the user's trains.
            const auto at = user.where();
            for (const auto tid : s.trains) {
                const auto t = impl_->trains.find(tid);
                const auto there = t != impl_->trains.end() ? impl_->where(t->second) : std::nullopt;
                if (!at || !there) continue;
                std::snprintf(text, sizeof text, ", %.0f m from train %u", std::hypot(at->x - there->x, at->z - there->z), tid);
                s.where += text;
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

bool GameServer::set_number(const std::uint32_t train, const std::uint32_t number, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    if (number == 0) {
        error = "a train number is 1 or more";
        return false;
    }
    for (const auto& [id, other] : impl.trains) {
        if (id != train && other.number == number) {
            error = "train " + std::to_string(id) + " has number " + std::to_string(number);
            return false;
        }
    }
    t->number = number;
    const auto info = info_package(t->record, t->number);
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, info);
    }
    impl.note("train " + std::to_string(train) + " is №" + std::to_string(number));
    impl.next_console = 0.0;
    return true;
}

bool GameServer::set_names(const std::uint32_t train, std::u16string name, std::u16string notes, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    if (name.empty() && notes.empty()) t->record.names.reset();
    else t->record.names = std::array<std::u16string, 2>{name, notes};
    const auto bytes = package(P(Package::train_names), [&](net::WireWriter& w) {
        w.u32(train);
        w.text_u32(name);
        w.text_u32(notes);
    });
    for (auto& [_, user] : impl.users) {
        if (user.playing && user.connection) transport_.send(user.connection, bytes);
    }
    impl.note("train " + std::to_string(train) + ": name \"" + utf8(name) + "\", notes " + std::to_string(notes.size()) + " characters");
    return true;
}

std::pair<std::u16string, std::u16string> GameServer::names(const std::uint32_t train) const {
    const auto it = impl_->trains.find(train);
    if (it == impl_->trains.end() || !it->second.record.names) return {};
    return {(*it->second.record.names)[0], (*it->second.record.names)[1]};
}

std::uint32_t GameServer::free_number() const {
    std::set<std::uint32_t> used;
    for (const auto& [_, t] : impl_->trains) used.insert(t.number);
    std::uint32_t number = 101;
    while (used.contains(number)) ++number;
    return number;
}

std::vector<std::string> GameServer::take_log() { return std::exchange(impl_->log, {}); }

void GameServer::send_helper(const User& user, const net::HelperNote& note) {
    if (user.connection && user.openrts) transport_.send(user.connection, framed(P(Package::helper), net::encode_helper_note(note)));
}

void GameServer::end_helping(User& helper, const net::HelperState why, const bool keep_owner) {
    auto& impl = *impl_;
    const auto train = helper.helping ? helper.helping : helper.asking;
    if (!train) return;
    const bool was_helping = helper.helping != 0;
    const auto owner = was_helping ? helper.helping_owner : [&] {
        const auto* t = impl.train(train);
        return t ? t->owner : 0u;
    }();
    helper.helping = helper.asking = helper.helping_owner = 0;
    // A helper who helps no more has no seat in that train; an owner keeps
    // his (away, or his train's openRTS away).
    if (!keep_owner)
        if (auto* t = impl.train(train)) std::erase_if(t->owners, [&](const Train::Owner& c) { return c.user == helper.id; });
    const auto engineer = impl.users.find(owner);
    send_helper(helper, {.kind = net::HelperKind::helping, .train = train, .user = owner, .value = static_cast<std::uint8_t>(why),
                         .nick = engineer != impl.users.end() ? engineer->second.nick : std::u16string{}});
    if (engineer != impl.users.end()) {
        send_helper(engineer->second, {.kind = net::HelperKind::helper, .train = train, .user = helper.id, .value = 0, .nick = helper.nick});
    }
    impl.note("user " + utf8(helper.nick) + (was_helping ? " helps no more on train " : " does not help on train ") + std::to_string(train) +
              (why == net::HelperState::refused ? " (refused)" : ""));
}

void GameServer::start_helping(User& helper, const std::uint32_t train) {
    auto& impl = *impl_;
    const auto* t = impl.train(train);
    // A train the server runs: the server is its engineer (user 0); its
    // cab comes from here (send_own_cabs), the hand goes to its DLLs here.
    // An owner (openrts_feature_owners): told so, with the cab he sits in.
    const auto* entry = t && helper.owners() ? impl.train(train)->owner_entry(helper.id) : nullptr;
    const bool guest = !entry && helper.owners();
    const auto state = static_cast<std::uint8_t>(entry ? net::HelperState::owner
                                                 : guest ? ((helper.guest_rights & net::rights_controls) ? net::HelperState::guest_controls
                                                                                                         : net::HelperState::guest)
                                                         : net::HelperState::helping);
    const auto seat = entry ? entry->seat : guest ? helper.guest_seat : 0u;
    if (t && t->by_server) {
        helper.asking = 0;
        helper.helping = train;
        helper.helping_owner = 0;
        helper.away_told = 0;
        send_helper(helper, {.kind = net::HelperKind::helping, .train = train, .user = 0, .value = state, .nick = u"сервер", .seat = seat});
        impl.note("user " + utf8(helper.nick) + " at the controls of train " + std::to_string(train) + ", run by the server" +
                  (entry ? " (an owner)" : ""));
        return;
    }
    if (!t || !t->owner) return;
    helper.asking = 0;
    helper.helping = train;
    helper.helping_owner = t->owner;
    helper.away_told = 0;
    const auto engineer = impl.users.find(t->owner);
    if (engineer == impl.users.end()) return;
    send_helper(helper, {.kind = net::HelperKind::helping, .train = train, .user = t->owner, .value = state, .nick = engineer->second.nick,
                         .seat = seat});
    send_helper(engineer->second, {.kind = net::HelperKind::helper, .train = train, .user = helper.id,
                                   .value = static_cast<std::uint8_t>(entry ? 2 : 1), .nick = helper.nick});
    impl.note("user " + utf8(helper.nick) + (entry ? " at the controls of " : " helps ") + utf8(engineer->second.nick) +
              (entry ? "'s train " : " on train ") + std::to_string(train) + (entry ? " (an owner)" : ""));
}

std::uint8_t GameServer::rights_on(const Train& t, const User& user) const {
    const auto& impl = *impl_;
    if (t.owner == user.id) return net::rights_doors | net::rights_controls;
    for (const auto& o : t.owners)
        if (o.user == user.id) return net::rights_doors | net::rights_controls;
    std::uint8_t rights = 0;
    const auto of = [&](const std::uint32_t uid) {
        if (const auto u = impl.users.find(uid); u != impl.users.end())
            if (const auto g = u->second.grants.find(user.nick); g != u->second.grants.end()) rights |= g->second;
    };
    if (t.owner) of(t.owner);
    for (const auto& o : t.owners) of(o.user);
    return rights;
}

void GameServer::give_shares_up(User& user) {
    auto& impl = *impl_;
    user.away_told = 0;
    for (auto& [tid, t] : impl.trains) {
        if (!t.owner_entry(user.id)) continue;
        std::erase_if(t.owners, [&](const Train::Owner& o) { return o.user == user.id; });
        impl.note("user " + utf8(user.nick) + " owns train " + std::to_string(tid) + " no more");
    }
}

bool GameServer::add_owner(const std::uint32_t train, const std::string_view nick, const bool add, std::string& error) {
    auto& impl = *impl_;
    auto* t = impl.train(train);
    if (!t) {
        error = "no train " + std::to_string(train);
        return false;
    }
    auto* user = impl.user_named(net::from_utf8(nick));
    if (!user) {
        error = "no player " + std::string(nick);
        return false;
    }
    if (!add) {
        if (!t->owner_entry(user->id)) {
            error = std::string(nick) + " is not one of its owners";
            return false;
        }
        std::erase_if(t->owners, [&](const Train::Owner& o) { return o.user == user->id; });
        if (user->helping == train) end_helping(*user, net::HelperState::ended);
        if (user->away_told == train) user->away_told = 0;
        impl.note("user " + std::string(nick) + " owns train " + std::to_string(train) + " no more (the dispatcher)");
        return true;
    }
    if (!user->owners()) {
        error = std::string(nick) + ": an owner plays openRTS 0.53.8 or newer (else: helper)";
        return false;
    }
    if (!t->by_server && !t->owner) {
        error = "nobody runs train " + std::to_string(train) + ": give it to him (assign)";
        return false;
    }
    if (t->owner == user->id) {
        error = std::string(nick) + " runs it already";
        return false;
    }
    if (t->owner_entry(user->id)) return true;
    give_shares_up(*user);
    end_helping(*user, net::HelperState::ended);
    t->owners.push_back({.user = user->id});
    impl.note("user " + std::string(nick) + " is an owner of train " + std::to_string(train) + " (the dispatcher)");
    check_helpers();
    return true;
}

void GameServer::check_helpers() {
    auto& impl = *impl_;
    // A handover that did not come in a minute (the player left, an old
    // openRTS): the cars stay as they are.
    std::erase_if(impl.handovers, [&](const auto& h) { return impl.now - h.second.asked > 60.0; });
    for (auto& [uid, user] : impl.users) {
        if (!user.helping && !user.asking) continue;
        auto* t = impl.train(user.helping ? user.helping : user.asking);
        const bool owner = t && user.owners() && t->owner_entry(uid) != nullptr;
        if (!t || (!t->owner && !t->by_server)) {
            end_helping(user, owner ? net::HelperState::owner_away : net::HelperState::ended, owner);
            if (owner) user.away_told = t->record.id;
        } else if (user.helping && !t->by_server && t->owner != user.helping_owner) {
            // Another runs it now: an owner at its controls again.
            const auto train = t->record.id;
            end_helping(user, net::HelperState::ended, owner);
            if (owner) start_helping(user, train);
        }
    }
    // Owners (openrts_feature_owners) in the game with nothing of their own
    // to drive, their train's openRTS (or the server) running it: at its
    // controls, in their cab; else told it stands (owner_away) once.
    std::set<std::uint32_t> hosts;
    for (const auto& [_, t] : impl.trains)
        if (t.owner) hosts.insert(t.owner);
    for (auto& [tid, t] : impl.trains) {
        if (t.owners.empty()) continue;
        const auto host = t.owner ? impl.users.find(t.owner) : impl.users.end();
        const bool runs = t.by_server || (host != impl.users.end() && host->second.connection && host->second.playing && host->second.openrts);
        for (const auto& o : t.owners) {
            const auto u = impl.users.find(o.user);
            if (u == impl.users.end()) continue;
            auto& user = u->second;
            if (!user.connection || !user.owners() || user.helping || user.asking || hosts.contains(user.id)) continue;
            if (runs) {
                start_helping(user, tid);
            } else if (user.away_told != tid) {
                user.away_told = tid;
                send_helper(user, {.kind = net::HelperKind::helping, .train = tid, .user = t.owner,
                                   .value = static_cast<std::uint8_t>(net::HelperState::owner_away),
                                   .nick = host != impl.users.end() ? host->second.nick : std::u16string{}, .seat = o.seat});
            }
        }
    }
}

bool GameServer::set_helper(const std::string_view nick, const std::optional<std::uint32_t> train, std::string& error) {
    auto& impl = *impl_;
    auto* user = impl.user_named(net::from_utf8(nick));
    if (!user) {
        error = "no player " + std::string(nick);
        return false;
    }
    if (!train) {
        if (!user->helping && !user->asking) {
            error = std::string(nick) + " helps nobody";
            return false;
        }
        end_helping(*user, net::HelperState::ended);
        return true;
    }
    const auto* t = impl.train(*train);
    if (!t) {
        error = "no train " + std::to_string(*train);
        return false;
    }
    const auto engineer = t->owner ? impl.users.find(t->owner) : impl.users.end();
    if (engineer == impl.users.end()) {
        error = "nobody drives train " + std::to_string(*train);
        return false;
    }
    if (engineer->second.id == user->id) {
        error = std::string(nick) + " drives it";
        return false;
    }
    if (!user->openrts || !engineer->second.openrts) {
        error = "helpers are openRTS's: both play openRTS (rts1.exe's helper link is not relayed yet)";
        return false;
    }
    // A newer openRTS: an owner of it, not a helper.
    if (user->owners()) return add_owner(*train, nick, true, error);
    end_helping(*user, net::HelperState::ended);
    start_helping(*user, *train);
    return true;
}

// ---- the dispatcher's segments: station routes (rts_server.exe 0x450B) -------------

std::set<std::uint32_t> GameServer::Impl::occupied_by_others(const std::uint32_t train) const {
    std::set<std::uint32_t> out;
    for (const auto& [id, t] : trains) {
        if (id == train || !t.run.train || !t.run.train->placed()) continue;
        for (const auto& c : extent(*t.run.train)) out.insert(c.node);
    }
    return out;
}

void GameServer::set_station_routes(const StationRoutes* routes) noexcept {
    impl_->station_routes = routes;
}

namespace {

constexpr double stretch_reach = 50000.0; // m: as far as rts_server.exe looks (0x40D1D8, 0x436510)
constexpr std::uint16_t kind_traffic = 2;

} // namespace

std::optional<std::uint32_t> GameServer::add_segment(const SegmentRequest& request, std::string& error) {
    auto& impl = *impl_;
    if (!impl.station_routes || impl.station_routes->routes().empty()) {
        error = "the route database has no station routes";
        return std::nullopt;
    }
    const auto route = impl.station_routes->route_index(request.route);
    if (!route) {
        error = "no station route " + std::to_string(request.route);
        return std::nullopt;
    }
    // 0x469804: the train.
    const auto* t = impl.train(request.train);
    if (!t) {
        error = "no train " + std::to_string(request.train);
        return std::nullopt;
    }
    if (!t->run.train || !t->run.train->placed()) {
        error = "train " + std::to_string(request.train) + " is not on the server's track";
        return std::nullopt;
    }
    Impl::Segment s{.train = request.train,
                    .route = *route,
                    .reverse = request.reverse,
                    .hold = request.hold,
                    .reversed = request.reversed,
                    .priority = request.priority};
    const auto* path = impl.station_routes->path_of(impl.route_of(s), s.reverse);
    const auto* leg = Impl::leg_of(path, s.reverse);
    if (!leg) {
        error = "station route " + std::to_string(request.route) + " has no way laid " + (s.reverse ? "from its end" : "from its start");
        return std::nullopt;
    }
    s.length = static_cast<float>(leg->length());
    // A stretch beyond its end: no route for an oncoming train there.
    const auto end = impl.end_point(s);
    if (end && (impl.station_routes->points()[*end].data->flags & 2u)) {
        if (const auto at = leg->at(leg->length())) {
            if (const auto far = impl.station_routes->point_beyond(impl.network, *at, stretch_reach, end)) {
                for (const auto& other : impl.segments) {
                    if (other.train != s.train && impl.end_point(other) == far) {
                        error = "a route for an oncoming train is set on the stretch";
                        return std::nullopt;
                    }
                }
            }
        }
    }
    // A way from the train's previous segment's end to this one's start.
    std::optional<std::size_t> previous;
    for (std::size_t i = impl.segments.size(); i-- > 0;) {
        if (impl.segments[i].train == s.train) {
            previous = i;
            break;
        }
    }
    if (previous) {
        const auto& p = impl.segments[*previous];
        const auto* p_leg = Impl::leg_of(impl.station_routes->path_of(impl.route_of(p), p.reverse), p.reverse);
        const auto from = p_leg ? p_leg->at(p_leg->length()) : std::nullopt;
        const auto to = leg->at(0.0);
        // On from that end the way the train goes (0x435278 from the
        // previous route's end; PROBABLE that it looks only ahead).
        bool way = false;
        // A route the console's list offers from there (next_routes, the
        // way chosen with "Направление") is taken as it is: the list and
        // this check agree (testers 2026-11-21: "Ч4 => Ч Рогожская" after
        // "Ч => 4 путь" was offered and refused, the previous route ending
        // at the track's far point, past Ч4).
        for (const bool back : {false, true}) {
            if (way) break;
            const auto offered = next_routes(s.train, back);
            for (const auto& choice : offered.routes) {
                if (choice.route == request.route && choice.reverse == request.reverse) {
                    way = true;
                    break;
                }
            }
        }
        if (!way && from && to) {
            // The way the train goes on there (the list's "Направление"
            // turns it: the same as next_from offers).
            auto start = *from;
            if (s.reversed != p.reversed) start.forward = !start.forward;
            // The new route starts where the previous one ended (its own
            // signal, a few metres either side): it follows on (testers
            // 2026-11-21: a route the list offered was refused).
            const auto a_point = impl.network.point(start.node, start.offset);
            const auto b_point = impl.network.point(to->node, to->offset);
            if (a_point && b_point) {
                const double dx = (b_point->tile_x - a_point->tile_x) * 2048.0 + (b_point->x - a_point->x);
                const double dz = (b_point->tile_z - a_point->tile_z) * 2048.0 + (b_point->z - a_point->z);
                way = dx * dx + dz * dz < 60.0 * 60.0;
            }
            simulation::PathPlan plan;
            plan.name = "segments";
            plan.start = start;
            plan.points = {{.kind = simulation::PlanPointKind::end, .node = to->node, .offset = to->offset}};
            if (!way) {
                const auto built = simulation::build_route(impl.network, plan);
                way = built.ok() && built.legs.size() == 1 && built.legs[0].length() < stretch_reach;
            }
        }
        if (!way) {
            error = "no way from the previous segment's end to the new route";
            return std::nullopt;
        }
    }
    // Queued (0x41F520): a new id; after the last segment, moved before
    // other trains' segments of a larger priority number.
    std::uint32_t id = 1;
    for (const auto& other : impl.segments) id = (std::max)(id, other.id + 1);
    s.id = id;
    std::size_t at = impl.segments.size();
    while (at > 0 && impl.segments[at - 1].train != s.train && s.priority < impl.segments[at - 1].priority) --at;
    impl.segments.insert(impl.segments.begin() + static_cast<std::ptrdiff_t>(at), s);
    send_segment(at, P(Package::route_segment));
    impl.note("segment " + std::to_string(id) + ": train " + std::to_string(s.train) + ", station route " + std::to_string(request.route) +
              " (" + impl.route_of(s).data->name + ")" + (s.reverse ? " from its end" : ""));
    impl.drop_waiting_route(s.train, "a station route queued for it");
    return id;
}

std::optional<GameServer::NextFrom> GameServer::next_from(const std::uint32_t train, const bool back) const {
    const auto& impl = *impl_;
    std::optional<std::size_t> last;
    for (std::size_t i = 0; i < impl.segments.size(); ++i) {
        if (impl.segments[i].train == train) last = i;
    }
    if (last && impl.station_routes) {
        const auto& s = impl.segments[*last];
        const auto* leg = Impl::leg_of(impl.station_routes->path_of(impl.route_of(s), s.reverse), s.reverse);
        const auto at = leg ? leg->at(leg->length()) : std::nullopt;
        if (!at) return std::nullopt;
        NextFrom out{.at = *at, .rear_first = s.reversed, .after = s.id};
        if (back) {
            out.at.forward = !out.at.forward;
            out.rear_first = !out.rear_first;
        }
        return out;
    }
    const auto end = train_end(train, back);
    if (!end) return std::nullopt;
    // A train standing past its track's point (its head beyond the point by
    // the signal) still takes its routes.
    return NextFrom{.at = *end, .rear_first = back, .behind = 300.0};
}

bool GameServer::cancel_segment(const std::uint32_t id, std::string& error) {
    auto& impl = *impl_;
    std::optional<std::size_t> index;
    for (std::size_t i = 0; i < impl.segments.size(); ++i) {
        if (impl.segments[i].id == id) index = i;
    }
    if (!index) {
        error = "no segment " + std::to_string(id);
        return false;
    }
    const auto s = impl.segments[*index];
    // Set: the train's route goes; to the end of its previous segment when
    // that one is set (0x469C68).
    if (s.state >= 1) {
        if (const auto route = impl.routes.find(s.train); route != impl.routes.end()) {
            const bool rear_first = route->second.rear_first;
            impl.close_signals(route->second);
            impl.routes.erase(route);
            send_route_left(s.train, -1.0f, rear_first);
        }
        if (const auto previous = impl.previous_segment(*index)) {
            const auto& p = impl.segments[*previous];
            const auto* leg = Impl::leg_of(p.path, p.reverse);
            if (leg && (p.state == 1 || p.state == 3)) {
                if (const auto to = leg->at(leg->length())) {
                    std::string result;
                    lay_route_to(p.train, *to, p.reversed, result);
                }
            }
        }
    }
    send_segment(*index, P(Package::route_segment_cancel));
    impl.segments.erase(impl.segments.begin() + static_cast<std::ptrdiff_t>(*index));
    impl.note("segment " + std::to_string(id) + " cancelled");
    return true;
}

std::uint32_t GameServer::players_connected() const {
    std::uint32_t count = 0;
    for (const auto& [_, user] : impl_->users) count += user.connection && !user.console ? 1u : 0u;
    return count;
}

net::Bytes GameServer::hello_answer() const {
    std::optional<net::OpenrtsDiscord> discord;
    if (options_.discord_join) {
        discord = net::OpenrtsDiscord{.address = net::from_utf8(options_.public_address),
                                      .players = static_cast<std::uint16_t>((std::min)(players_connected(), 65535u)),
                                      .places = static_cast<std::uint16_t>((std::min)(options_.max_players, 65535u))};
    }
    const auto features = static_cast<std::uint16_t>(net::openrts_features | net::openrts_feature_car_view | net::openrts_feature_handover |
                                                     net::openrts_feature_owners |
                                                     (options_.fast_positions ? net::openrts_feature_fast_positions : 0));
    return framed(P(Package::openrts_hello), net::encode_openrts_hello(features, options_.storm, discord));
}

void GameServer::offer_udp(User& user) {
    if (!options_.udp_positions || !user.openrts || user.console || !user.connection) return;
    const auto port = transport_.datagram_port();
    if (port == 0) return;
    if (user.udp_token == 0) {
        static std::mt19937_64 random{std::random_device{}()};
        while (user.udp_token == 0) user.udp_token = random();
    }
    transport_.offer_datagrams(user.connection, user.udp_token);
    transport_.send(user.connection, framed(P(Package::openrts_udp_offer), net::encode_openrts_udp_offer({.token = user.udp_token, .port = port})));
}

void GameServer::set_udp_positions(const bool on) {
    if (options_.udp_positions == on) return;
    options_.udp_positions = on;
    impl_->note(on ? "UDP positions on (experimental): openRTS players' fast positions by UDP where it gets through"
                   : "UDP positions off: the fast positions by TCP");
    for (auto& [_, user] : impl_->users) {
        if (!user.connection) continue;
        if (on) {
            offer_udp(user);
        } else if (user.udp_token != 0) {
            transport_.offer_datagrams(user.connection, 0);
            user.udp_token = 0;
        }
    }
}

void GameServer::set_fast_positions(const bool on) {
    if (options_.fast_positions == on) return;
    options_.fast_positions = on;
    impl_->note(on ? "fast positions on: openRTS players send their trains' motion 10 times a second"
                   : "fast positions off: positions as RTS's, every 1.5 s");
    const auto answer = hello_answer();
    for (auto& [_, user] : impl_->users)
        if (user.openrts && user.connection && !user.console) transport_.send(user.connection, answer);
}

net::ConsoleNext GameServer::next_routes(const std::uint32_t train, const bool back) const {
    const auto& impl = *impl_;
    net::ConsoleNext out{.train = train, .back = back};
    if (!impl.station_routes) return out;
    const auto from = next_from(train, back);
    if (!from) return out;
    out.found = true;
    out.rear_first = from->rear_first;
    if (from->after) {
        out.after = *from->after;
        for (const auto& s : impl.segments) {
            if (s.id == *from->after) out.after_name = net::from_utf8(impl.route_of(s).data->name);
        }
    }
    const auto& routes = *impl.station_routes;
    auto choices = routes.available(impl.network, from->at, 60000.0, from->behind);
    const auto last_of = [&](const StationRoutes::Choice& c) {
        const auto& r = routes.routes()[c.route];
        return c.reverse ? r.start : r.end;
    };
    // Main tracks first, onto a wrong track last (rts_server.exe's list:
    // green, lilac), the nearest first between, as the window's.
    const auto rank = [&](const StationRoutes::Choice& c) {
        const auto last = last_of(c);
        if (last && (routes.points()[*last].data->flags & point_flag::wrong_way)) return 2;
        return (routes.routes()[c.route].data->flags & route_flag::main_track) ? 0 : 1;
    };
    std::stable_sort(choices.begin(), choices.end(), [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
    for (const auto& c : choices) {
        const auto& r = routes.routes()[c.route];
        net::ConsoleRouteChoice choice{.route = r.data->id,
                                       .reverse = c.reverse,
                                       .main_track = (r.data->flags & route_flag::main_track) != 0,
                                       .distance = static_cast<float>(c.distance),
                                       .station = net::from_utf8(r.data->station),
                                       .name = net::from_utf8(r.data->name)};
        if (const auto last = last_of(c)) {
            const auto& point = routes.points()[*last];
            choice.wrong_way = (point.data->flags & point_flag::wrong_way) != 0;
            choice.platform = (point.data->flags & point_flag::platform) != 0;
            choice.track_length = static_cast<float>(point.length);
        }
        out.routes.push_back(std::move(choice));
    }
    return out;
}

std::vector<GameServer::SegmentSummary> GameServer::segments() const {
    std::vector<SegmentSummary> out;
    const auto& impl = *impl_;
    for (const auto& s : impl.segments) {
        const auto& route = impl.route_of(s);
        const auto* path = s.path ? s.path : impl.station_routes->path_of(route, s.reverse);
        out.push_back({.id = s.id,
                       .train = s.train,
                       .route = route.data->id,
                       .name = route.data->name,
                       .station = route.data->station,
                       .reverse = s.reverse,
                       .hold = s.hold,
                       .reversed = s.reversed,
                       .priority = s.priority,
                       .state = s.state,
                       .thrown = s.thrown,
                       .junctions = path ? path->junctions.size() : 0,
                       .length = s.length});
    }
    return out;
}

bool GameServer::lay_route_to(const std::uint32_t train, const simulation::TrackLocation& to, const bool rear_first, std::string& result) {
    auto& impl = *impl_;
    const auto* t = impl.train(train);
    if (!t || !t->run.train || !t->run.train->placed()) {
        result = "train " + std::to_string(train) + " is not on the server's track";
        return false;
    }
    const auto end = rear_first ? t->run.train->rear_end() : t->run.train->front_end();
    if (!end) {
        result = "train " + std::to_string(train) + " has no end on the track";
        return false;
    }
    simulation::TrackLocation from{end->node(), end->offset(), rear_first ? !end->forward() : end->forward()};
    auto distance = net::track_distance(impl.network, from, to, stretch_reach);
    if (!distance || *distance <= 0.5) {
        // The other way along the node the head stands on.
        from.forward = !from.forward;
        const auto back = net::track_distance(impl.network, from, to, stretch_reach);
        if (!back || *back <= 0.5) {
            result = "the place is not ahead of train " + std::to_string(train);
            return false;
        }
        result = "the place is behind train " + std::to_string(train);
        return false;
    }
    return lay_route(train, *distance, rear_first, result);
}

bool GameServer::lay_free_route_to(const std::uint32_t train, const simulation::TrackLocation& to, const bool rear_first, std::string& result) {
    auto& impl = *impl_;
    const auto* t = impl.train(train);
    if (!t || !t->run.train || !t->run.train->placed()) {
        result = "train " + std::to_string(train) + " is not on the server's track";
        return false;
    }
    const auto end = rear_first ? t->run.train->rear_end() : t->run.train->front_end();
    if (!end) {
        result = "train " + std::to_string(train) + " has no end on the track";
        return false;
    }
    simulation::TrackLocation from{end->node(), end->offset(), rear_first ? !end->forward() : end->forward()};
    // The shortest free way (other trains' track gone round), its
    // junctions thrown as it needs (testers 2026-11-26: a route laid along
    // the junctions as they stood ran onto standing cars).
    simulation::PathPlan plan;
    plan.name = "route";
    plan.start = from;
    plan.points.push_back({.kind = simulation::PlanPointKind::end, .node = to.node, .offset = to.offset, .avoid = impl.occupied_by_others(train)});
    const auto built = simulation::build_route(impl.network, plan);
    if (built.ok() && built.legs.size() == 1 && built.legs[0].length() > 0.5) return hold_leg(train, built.legs[0], rear_first, result);
    result = "no free way from train " + std::to_string(train) + " to the place (other trains stand on it)";
    return false;
}

net::RouteSegment GameServer::segment_record(const std::size_t index) const {
    const auto& impl = *impl_;
    const auto& s = impl.segments[index];
    const auto& route = impl.route_of(s);
    net::RouteSegment record{.id = s.id,
                             .train = s.train,
                             .route = route.data->id,
                             .station = net::from_utf8(route.data->station),
                             .reverse = static_cast<std::uint8_t>(s.reverse ? 1 : 0),
                             .hold = static_cast<std::uint8_t>(s.hold ? 1 : 0),
                             .reversed = static_cast<std::uint8_t>(s.reversed ? 1 : 0),
                             .length = s.length,
                             .priority = s.priority,
                             .state = s.state,
                             .path = static_cast<std::uint16_t>(s.path ? s.path->index + 1 : 0),
                             .thrown = s.thrown};
    if (route.start) {
        const auto& position = impl.station_routes->points()[*route.start].data->point1.position;
        record.tile_x = static_cast<std::int16_t>(position.tile_x);
        record.tile_z = static_cast<std::int16_t>(position.tile_z);
    }
    return record;
}

void GameServer::send_segment(const std::size_t index, const std::uint16_t package_id) {
    auto& impl = *impl_;
    if (index >= impl.segments.size()) return;
    const auto record = segment_record(index);
    net::Bytes body;
    if (package_id == P(Package::route_segment)) {
        body = net::encode_route_segment(record);
    } else if (package_id == P(Package::route_segment_state)) {
        body = net::encode_route_segment_state(record);
    } else {
        net::WireWriter w;
        w.u32(record.id);
        body = w.take();
    }
    const auto bytes = framed(package_id, body);
    for (const auto& [_, user] : impl.users) {
        if (user.console && user.playing && user.connection) transport_.send(user.connection, bytes);
    }
}

// rts_server.exe 0x46A348, every step: each segment in the queue's order.
void GameServer::step_segments() {
    auto& impl = *impl_;
    if (impl.segments.empty() || !impl.station_routes) return;
    // Left ones go (announced with state 4 the step before).
    for (std::size_t i = impl.segments.size(); i-- > 0;) {
        if (!impl.segments[i].left) continue;
        send_segment(i, P(Package::route_segment_cancel));
        impl.segments.erase(impl.segments.begin() + static_cast<std::ptrdiff_t>(i));
    }
    // Where every train stands.
    std::map<std::uint32_t, std::vector<Impl::Covered>> covered;
    for (const auto& [id, t] : impl.trains) {
        if (t.run.train && t.run.train->placed()) covered[id] = impl.extent(*t.run.train);
    }
    const auto others_on = [&](const std::uint32_t train, const simulation::RouteLeg& leg, const double from, const double to, const bool movers) {
        for (const auto& [id, c] : covered) {
            if (id == train) continue;
            if (movers) {
                const auto* t = impl.train(id);
                if (!t || (t->record.kind != kind_player && t->record.kind != kind_traffic)) continue;
            }
            if (impl.covers(c, leg, from, to)) return true;
        }
        return false;
    };
    for (std::size_t i = 0; i < impl.segments.size(); ++i) {
        auto& s = impl.segments[i];
        const auto before = std::pair{s.state, s.thrown};
        const auto& route = impl.route_of(s);
        const auto* t = impl.train(s.train);
        if (!t || !t->run.train || !t->run.train->placed()) continue;
        if (s.state == 1 || s.state == 3) {
            const auto* leg = Impl::leg_of(s.path, s.reverse);
            // A junction its train's route holds thrown elsewhere: back to waiting.
            bool broken = false;
            if (s.path) {
                for (const auto& [node, branch] : s.path->junctions) {
                    const auto* state = impl.network.junction(node);
                    if (state && impl.holder(node) == s.train && state->selected != branch) broken = true;
                }
            }
            if (broken || !leg) {
                s.state = 0;
            } else {
                const bool on = impl.covers(covered[s.train], *leg, 0.0, leg->length());
                if (on && s.state != 3) {
                    s.state = 3;
                } else if (!on && s.state == 3) {
                    s.state = 4;
                    s.left = true;
                }
            }
        } else if (s.state == 0 || s.state == 2) {
            // Its turn: the train's previous segment set and not holding it.
            if (const auto previous = impl.previous_segment(i)) {
                const auto& p = impl.segments[*previous];
                if (!((p.state == 1 || p.state == 3) && !p.hold)) continue;
            }
            const auto* path = impl.station_routes->path_of(route, s.reverse);
            const auto* leg = Impl::leg_of(path, s.reverse);
            if (!leg) continue;
            const auto start = impl.start_point(s);
            const auto end = impl.end_point(s);
            const auto& points = impl.station_routes->points();
            bool go = true;
            // A stretch beyond its end: no oncoming route waiting for it, no
            // train on it coming this way.
            if (s.state == 0 && end && (points[*end].data->flags & 2u)) {
                if (const auto at = leg->at(leg->length())) {
                    const auto far = impl.station_routes->point_beyond(impl.network, *at, stretch_reach, end);
                    if (far) {
                        for (const auto& other : impl.segments) {
                            if (other.train != s.train && impl.end_point(other) == far) go = false;
                        }
                        const auto& place = points[*far].place1 ? points[*far].place1 : points[*far].place2;
                        if (go && place) {
                            simulation::PathPlan plan;
                            plan.name = "stretch";
                            plan.start = *at;
                            plan.points = {{.kind = simulation::PlanPointKind::end, .node = place->node, .offset = place->offset}};
                            const auto stretch = simulation::build_route(impl.network, plan);
                            if (stretch.ok() && stretch.legs.size() == 1) {
                                const auto& way = stretch.legs[0];
                                for (const auto& [id, c] : covered) {
                                    if (id == s.train || !impl.covers(c, way, 0.0, way.length())) continue;
                                    // Coming this way: its leading end (the way it
                                    // runs, not its first car's) facing against the
                                    // stretch.
                                    const auto* other = impl.train(id);
                                    const auto head = other ? other->leading_end() : std::nullopt;
                                    if (!head) continue;
                                    for (const auto& span : way.spans) {
                                        if (span.node == head->node && span.forward != head->forward) go = false;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            // A point to start from: no other driven train between the
            // train (or its previous segment's end) and it.
            if (go && s.state == 0 && start && points[*start].data->type == 1 && !(route.data->flags & 4u)) {
                std::optional<simulation::TrackLocation> from;
                if (const auto previous = impl.previous_segment(i)) {
                    const auto& p = impl.segments[*previous];
                    if (const auto* p_leg = Impl::leg_of(p.path, p.reverse)) from = p_leg->at(p_leg->length());
                } else if (const auto head = s.reversed ? t->run.train->rear_end() : t->run.train->front_end()) {
                    from = simulation::TrackLocation{head->node(), head->offset(), s.reversed ? !head->forward() : head->forward()};
                }
                const auto to = leg->at(0.0);
                if (from && to) {
                    simulation::PathPlan plan;
                    plan.name = "approach";
                    plan.start = *from;
                    plan.points = {{.kind = simulation::PlanPointKind::end, .node = to->node, .offset = to->offset}};
                    const auto approach = simulation::build_route(impl.network, plan);
                    if (approach.ok() && approach.legs.size() == 1 &&
                        others_on(s.train, approach.legs[0], 0.0, approach.legs[0].length(), true)) {
                        go = false;
                    }
                }
            }
            if (!go) continue;
            // Its junctions (0x46A10C): none locked or held for another
            // train's route; with the checks on, no other train on the track
            // between them.
            const bool check = !(end && (points[*end].data->flags & 4u)) && !(route.data->flags & 4u);
            const bool partial = (route.data->flags & 8u) != 0;
            std::vector<std::pair<std::uint32_t, std::uint32_t>> junctions = path->junctions;
            if (s.reverse) std::reverse(junctions.begin(), junctions.end());
            std::size_t free = 0;
            for (std::size_t k = 0; k < junctions.size(); ++k) {
                const auto node = junctions[k].first;
                const auto holder = impl.holder(node);
                if (impl.locked.contains(node) || (holder && *holder != s.train)) break;
                if (check && k + 1 < junctions.size()) {
                    double a = -1.0, b = -1.0;
                    for (const auto& j : leg->junctions) {
                        if (j.junction == node && a < 0.0) a = j.distance;
                        if (j.junction == junctions[k + 1].first && b < 0.0) b = j.distance;
                    }
                    if (a >= 0.0 && b > a && others_on(s.train, *leg, a + 1.0, b - 1.0, false)) break;
                }
                ++free;
            }
            const bool whole = free == junctions.size();
            if (!whole && !partial) continue;
            // Thrown to their branches (to everyone, 0x460A).
            std::size_t thrown = 0;
            for (std::size_t k = 0; k < free; ++k) {
                const auto [node, branch] = junctions[k];
                const auto* state = impl.network.junction(node);
                if (!state) break;
                if (state->selected != branch) {
                    if (!impl.network.throw_junction(node, branch)) break;
                    const auto bytes = junction_package({.index = node - 1, .branch = branch,
                                                         .lock = static_cast<std::uint8_t>(impl.locked.contains(node) ? 1 : 0)});
                    for (const auto& [_, user] : impl.users) {
                        if (user.playing && user.connection) transport_.send(user.connection, bytes);
                    }
                }
                ++thrown;
            }
            s.thrown = static_cast<std::uint16_t>(thrown);
            // The train's route to its end (0x40918C), or, set part of the
            // way, to the last route point before the first junction not set.
            std::optional<simulation::TrackLocation> to;
            double target = -1.0; // how far along its leg
            if (thrown == junctions.size()) {
                to = leg->at(leg->length());
                target = leg->length();
            } else {
                double limit = leg->length();
                for (const auto& j : leg->junctions) {
                    if (j.junction == junctions[thrown].first) {
                        limit = j.distance;
                        break;
                    }
                }
                double best = -1.0;
                for (const auto& point : points) {
                    for (const auto& place : {point.place1, point.place2}) {
                        if (!place) continue;
                        if (const auto d = leg->locate(place->node, place->offset); d && *d > best && *d < limit - 1.0) best = *d;
                    }
                }
                if (best > 1.0) {
                    to = leg->at(best);
                    target = best;
                }
            }
            // Set part of the way (state 2), the train's route is laid
            // again only when it gets further, or when the train has none
            // now: laid every step, it shrank when a junction was briefly
            // held, closing signals ahead of the train, and 0x4619 went to
            // everyone up to 72 times a second (review of 2026-11-29; RTS
            // goes further on later steps).
            const bool again = s.state != 2 || target > s.laid_to + 0.5 || !impl.routes.contains(s.train);
            std::string result;
            if (to && again) {
                if (lay_route_to(s.train, *to, s.reversed, result)) {
                    s.path = path;
                    s.state = thrown == junctions.size() ? 1 : 2;
                    s.laid_to = s.state == 2 ? target : -1.0;
                    s.why.clear();
                } else if (result != s.why) {
                    // Once per reason: it waits with its switches set and its
                    // signals shut, and nothing said why (2026-11-28, an
                    // entry signal red over a set route).
                    impl.note("segment " + std::to_string(s.id) + " (train " + std::to_string(s.train) +
                              "): the train's route cannot be laid: " + result);
                    s.why = result;
                }
            }
        }
        if (std::pair{s.state, s.thrown} != before) send_segment(i, P(Package::route_segment_state));
    }
}

} // namespace openrts::server
