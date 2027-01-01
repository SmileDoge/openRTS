// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// A train put before a hump, and the yard cleared (include/openrts/server/hump_train.hpp).

#include <openrts/server/hump_train.hpp>

#include <openrts/core/virtual_path.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/game_server.hpp>
#include <openrts/server/signalling_route_host.hpp>
#include <openrts/server/spawn_points.hpp>
#include <openrts/signalling/infrastructure.hpp>
#include <openrts/signalling/route_line.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <random>
#include <set>
#include <utility>

namespace openrts::server {

namespace sg = signalling;
using ui::tr;
using ui::trf;

namespace {

using Summary = ServerRoute::ConsistSummary;
using Vehicle = ServerRoute::Vehicle;

constexpr std::size_t cars_most = 30;
constexpr std::size_t cut_most = 5;
constexpr double track_end = 10.0;       // m left free behind the train
constexpr sg::Tick throws_in = 300;      // the switches behind the track are waited for
constexpr float lightest_car = 12.0f, heaviest_car = 110.0f; // t
constexpr float shortest_car = 8.0f, longest_car = 30.0f;    // m
constexpr float loaded_from = 40.0f;     // t: an empty car weighs 20 to 35
constexpr float smallest_engine = 50.0f; // t: less is a draisine
constexpr float weakest_engine = 400000.0f; // W: cars whose files are an engine's have less
constexpr float longest_engine = 25.0f;  // m: one section
constexpr float shunting_speed = 28.0f;  // m/s: a shunter's top speed is no higher (100 km/h)
constexpr double adhesion = 0.25;
constexpr double hold_back = 8.0;        // N/kN: the train's resistance with its foremost cars on the rise
constexpr float alike = 1.3f;            // times the weakest one's power: shunters as good as it

bool suits(const Vehicle& v) {
    return !v.engine && !v.passenger && v.mass >= lightest_car && v.mass <= heaviest_car && v.length >= shortest_car && v.length <= longest_car;
}

} // namespace

std::vector<formats::ConsistEntry> mixed_cars(const FreightStock& stock, const double room, const std::size_t cars, const std::uint32_t seed) {
    const auto& vehicles = *stock.vehicles;
    std::vector<const Summary*> rakes;
    for (const auto& c : *stock.consists)
        if (c.freight && !c.passenger && std::any_of(c.cars.begin(), c.cars.end(), [&](const std::uint32_t i) { return suits(vehicles[i]); })) rakes.push_back(&c);
    std::mt19937 random(seed);
    std::shuffle(rakes.begin(), rakes.end(), random);
    std::vector<formats::ConsistEntry> out;
    double left = room;
    bool loaded = (random() & 1u) != 0;
    // A cut from each rake in turn: a run of its cars of the weight wanted; one that has none of it waits for the other.
    std::size_t tries = (rakes.size() + cars) * 4, missed = 0;
    for (std::size_t next = 0; !rakes.empty() && tries-- > 0 && out.size() < cars; ++next) {
        const auto& rake = *rakes[next % rakes.size()];
        std::vector<std::size_t> fit;
        for (std::size_t i = 0; i < rake.cars.size(); ++i)
            if (const auto& v = vehicles[rake.cars[i]]; suits(v) && (v.mass >= loaded_from) == loaded) fit.push_back(i);
        if (fit.empty()) {
            if (++missed < rakes.size()) continue;
            loaded = !loaded; // none installed of that weight
            missed = 0;
            continue;
        }
        missed = 0;
        const auto file = stock.load(rake.path);
        if (!file.ok() || file.entries.size() != rake.cars.size()) continue;
        const auto many = std::min(1 + random() % cut_most, cars - out.size());
        const auto before = out.size();
        for (std::size_t at = random() % fit.size(), n = 0; n < many && at + n < fit.size(); ++n) {
            const auto& v = vehicles[rake.cars[fit[at + n]]];
            if (v.length > left) break;
            left -= v.length;
            out.push_back(file.entries[fit[at + n]]);
            out.back().handbrake.reset();
            out.back().place_drag = 0;
        }
        if (out.size() == before) break; // the track is full
        loaded = !loaded;
    }
    return out;
}

const Vehicle* shunter_for(const FreightStock& stock, const double mass, const std::uint32_t seed) {
    std::vector<const Vehicle*> shunters, others;
    for (const auto& v : *stock.vehicles) {
        if (!v.engine || v.passenger || v.kind != formats::EngineKind::diesel || v.mass < smallest_engine || v.power < weakest_engine || v.length > longest_engine) continue;
        (v.top_speed > 0.0f && v.top_speed <= shunting_speed ? shunters : others).push_back(&v);
    }
    const auto& all = shunters.empty() ? others : shunters;
    if (all.empty()) return nullptr;
    const auto pulls = [](const Vehicle& v) { // N
        const double holds = v.mass * 9810.0 * adhesion;
        return v.force > 0.0f ? std::min(static_cast<double>(v.force), holds) : holds;
    };
    std::vector<const Vehicle*> strong;
    for (const auto* v : all)
        if (pulls(*v) >= (mass + v->mass) * 9.81 * hold_back) strong.push_back(v);
    if (strong.empty()) return *std::max_element(all.begin(), all.end(), [&](const Vehicle* a, const Vehicle* b) { return pulls(*a) < pulls(*b); });
    const auto weakest = (*std::min_element(strong.begin(), strong.end(), [](const Vehicle* a, const Vehicle* b) { return a->power < b->power; }))->power;
    std::erase_if(strong, [&](const Vehicle* v) { return v->power > weakest * alike; });
    return strong[std::mt19937(seed)() % strong.size()];
}

std::optional<std::uint32_t> HumpTrains::put(const Order& order, std::string& text) {
    const auto& in = *host_.line().infra;
    const auto& approach = in.humps.at(order.hump).approaches.at(order.approach);
    auto stand = host_.hump_stand(order.hump, order.approach, text);
    if (!stand) return std::nullopt;
    const auto* consists = route_.consist_summaries();
    if (!consists) {
        text = tr("the consists are still being read");
        return std::nullopt;
    }
    const FreightStock stock{.consists = consists, .vehicles = &route_.consist_vehicles(), .load = [&](const std::string& path) { return formats::load_consist(route_.vfs(), path); }};
    double room = stand->room - track_end;
    const auto track = SpawnPoints::Route::of(route_);
    const auto number = free_freight_number(game_, track.signals ? track_parity(*track.network, track.signals->heads(), track.signal_names, {stand->node, stand->offset, stand->forward}) : 0);
    ConsistTrain made;
    if (order.consist.empty()) {
        const auto cars = mixed_cars(stock, room - longest_engine, cars_most, order.seed);
        if (cars.empty()) {
            text = tr("no freight cars are installed for a mixed consist, or the track is too short for them");
            return std::nullopt;
        }
        made = route_.cars(cars, 0.0f, number);
    } else {
        made = route_.consist(order.consist, number);
        // Its own locomotives stand anywhere in it: the shunter pushes.
        ConsistTrain cars;
        cars.error = made.error;
        for (std::size_t i = 0; i < made.cars.size(); ++i) {
            if (made.cars[i].definition->engine) continue;
            cars.cars.push_back(made.cars[i]);
            cars.records.push_back(std::move(made.records[i]));
            cars.cargo.push_back(i < made.cargo.size() ? std::move(made.cargo[i]) : net::Bytes());
        }
        if (cars.error.empty() && cars.cars.empty()) cars.error = trf("consist %s has no cars", order.consist.c_str());
        made = std::move(cars);
    }
    if (!made.ok()) {
        text = made.error;
        return std::nullopt;
    }
    double length = 0.0, mass = 0.0;
    for (const auto& car : made.cars) length += car.definition->length, mass += car.definition->mass / 1000.0;
    const auto* engine = shunter_for(stock, mass, order.seed);
    if (!engine) {
        text = tr("no diesel locomotive is installed to push the train");
        return std::nullopt;
    }
    if (const double whole = length + engine->length; whole > room) {
        // The rest of it stands on the tracks it has come from.
        stand = host_.hump_stand(order.hump, order.approach, text, whole + track_end);
        if (!stand) return std::nullopt;
        room = stand->room - track_end;
        if (whole > room) {
            text = trf("the train is %.0f m long, on track %s and the free tracks behind it there is room for %.0f m", whole, approach.track.c_str(), room);
            return std::nullopt;
        }
        if (!stand->lie.empty()) {
            const auto now = host_.world().state().tick;
            if (order.until != 0 && now >= order.until) {
                text = trf("the train is longer than track %s, and the switches behind it have not been thrown", approach.track.c_str());
                return std::nullopt;
            }
            text = trf("the train is longer than track %s and will stand on behind it: the switches there are being thrown", approach.track.c_str());
            host_.throw_switches(stand->lie, in.at(in.humps[order.hump].station).name);
            auto later = order;
            later.lie = stand->lie;
            if (later.until == 0) later.until = now + throws_in;
            waiting_.push_back(std::move(later));
            return std::nullopt;
        }
    }
    auto pusher = route_.cars({formats::ConsistEntry{.engine = true, .name = engine->name, .folder = engine->folder}}, 0.0f, number);
    if (!pusher.ok()) {
        text = pusher.error;
        return std::nullopt;
    }
    const auto cars = made.cars.size();
    std::move(pusher.cars.begin(), pusher.cars.end(), std::back_inserter(made.cars));
    std::move(pusher.records.begin(), pusher.records.end(), std::back_inserter(made.records));
    std::move(pusher.cargo.begin(), pusher.cargo.end(), std::back_inserter(made.cargo));
    for (std::size_t i = 0; i < made.records.size(); ++i) made.records[i].uid = number << 18 | static_cast<std::uint32_t>(i);
    made.top_speed = pusher.top_speed;
    auto train = made_train(std::move(made), number);
    train.node = stand->node;
    train.offset = stand->offset;
    train.forward = stand->forward;
    const auto id = game_.add_train(std::move(train), text);
    if (!id) return std::nullopt;
    if (!game_.set_kind(*id, 2, text) || !game_.traffic_go(*id, true, text)) {
        std::string ignored;
        (void)game_.remove_train(*id, ignored);
        return std::nullopt;
    }
    host_.await_hump(*id, order.hump, order.approach);
    text = trf("train %u (№%u) is on track %s: %u cars, %.0f t, %.0f m, %s behind them; it waits for signal %s", static_cast<unsigned>(*id), static_cast<unsigned>(number), approach.track.c_str(),
               static_cast<unsigned>(cars), mass, length, engine->name.c_str(), in.at(approach.signal).name.c_str());
    return id;
}

std::string HumpTrains::clear(const std::size_t hump) {
    std::erase_if(waiting_, [&](const Order& o) { return o.hump == hump; });
    std::size_t cars = 0, kept = 0;
    std::string wrong;
    const auto trains = game_.trains();
    for (const auto id : host_.hump_trains(hump)) {
        const auto it = std::find_if(trains.begin(), trains.end(), [&](const TrainSummary& t) { return t.id == id; });
        if (it == trains.end()) continue;
        if (it->kind == 1 || !it->owner.empty() || !it->owners.empty()) { // PLAYER
            ++kept;
            continue;
        }
        std::string error;
        if (game_.remove_train(id, error)) cars += it->cars;
        else wrong += (wrong.empty() ? "" : "; ") + error;
    }
    if (!wrong.empty()) return wrong;
    if (kept > 0) return trf("cars and locomotives removed from the hump: %u; the players' trains left there: %u", static_cast<unsigned>(cars), static_cast<unsigned>(kept));
    return cars == 0 ? std::string(tr("nothing stands on the hump and its tracks")) : trf("cars and locomotives removed from the hump: %u", static_cast<unsigned>(cars));
}

std::string HumpTrains::command(const std::vector<std::string>& words) {
    const auto& in = *host_.line().infra;
    const auto tracks = [&](const sg::Hump& h) {
        std::string list;
        for (const auto& a : h.approaches) list += (list.empty() ? "" : ", ") + a.track;
        return list;
    };
    const auto what = words.size() > 2 ? core::fold_case(words[2]) : std::string();
    if (what.empty()) {
        std::string list;
        for (const auto& h : in.humps) list += (list.empty() ? "" : "\n") + trf("station %s: a hump, the approach tracks: %s", in.at(h.station).name.c_str(), tracks(h).c_str());
        return list.empty() ? std::string(tr("no station of the route has a hump")) : list;
    }
    if (what == "consists" && words.size() == 3) {
        // Each after two spaces: a program tells the names from a word of why there are none.
        route_.start_consist_summaries();
        const auto* all = route_.consist_summaries();
        if (!all) return tr("the consists are still being read");
        std::set<std::string> names;
        for (const auto& c : *all)
            if (c.freight && !c.passenger && !c.locomotive) names.insert(c.name);
        std::string list;
        for (const auto& name : names) list += (list.empty() ? "  " : "\n  ") + name;
        return list.empty() ? std::string(tr("no consists")) : list;
    }
    if ((what != "train" || words.size() < 5 || words.size() > 6) && (what != "clear" || words.size() != 4)) return tr("signalling hump [train <station> <approach track> [\"<consist>\"] | clear <station> | consists]");
    const auto hump = host_.hump_of(words[3]);
    if (!hump) return trf("station %s has no hump", words[3].c_str());
    if (what == "clear") return clear(*hump);
    const auto& approaches = in.humps[*hump].approaches;
    const auto on = std::find_if(approaches.begin(), approaches.end(), [&](const sg::Hump::Approach& a) { return a.track == words[4]; });
    if (on == approaches.end()) return trf("the hump has no approach track «%s»; it has: %s", words[4].c_str(), tracks(in.humps[*hump]).c_str());
    Order order{.hump = *hump, .approach = static_cast<std::size_t>(on - approaches.begin()), .consist = words.size() > 5 ? words[5] : std::string(), .seed = std::random_device{}()};
    std::string text;
    route_.start_consist_summaries();
    if (!route_.consist_summaries()) {
        if (!host_.hump_stand(order.hump, order.approach, text)) return text;
        std::erase_if(waiting_, [&](const Order& o) { return o.hump == order.hump && o.approach == order.approach; });
        waiting_.push_back(std::move(order));
        const auto [read, total] = route_.consist_summaries_read();
        return trf("the consists are still being read (%u of %u): the train comes as soon as they are", static_cast<unsigned>(read), static_cast<unsigned>(total));
    }
    (void)put(order, text);
    return text;
}

void HumpTrains::step() {
    if (waiting_.empty() || !route_.consist_summaries()) return;
    for (auto& order : std::exchange(waiting_, {})) {
        // Not made anew each step while the switches are thrown.
        if (!order.lie.empty() && host_.world().state().tick < order.until && !host_.lie_so(order.lie)) {
            waiting_.push_back(std::move(order));
            continue;
        }
        std::string text;
        (void)put(order, text);
        host_.tell_hump(order.hump, text);
    }
}

} // namespace openrts::server
