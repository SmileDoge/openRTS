// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <openrts/server/train_sheets.hpp>

#include <openrts/core/core.hpp>
#include <openrts/etsng/etsng.hpp>
#include <openrts/net/wagon_number.hpp>
#include <openrts/ui/text.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace openrts::server {

namespace sg = signalling;
using ui::tr;

namespace {

constexpr std::size_t most_trips = 200; // of a locomotive, the latest
constexpr double least_trip_m = 100.0;  // under it a locomotive has not gone anywhere

// What a car weighs by the game.
[[nodiscard]] CarWeight weight_of(const TrainSheets::Car& car) {
    double loaded = 0.0;
    bool own_told = false; // what is left of the loaded file's own cargo is among the loads
    for (const auto& load : car.loads) {
        loaded += load.mass_kg;
        own_told = own_told || load.own;
    }
    return car.definition ? car_weight(*car.definition, car.file, loaded, own_told) : CarWeight{};
}

[[nodiscard]] std::int32_t kilograms(const double kg) { return static_cast<std::int32_t>(std::lround(std::clamp(kg, 0.0, 2.0e9))); }

} // namespace

bool dangerous_cargo(const std::string_view cargo) {
    // openRTS's own kinds are written as their file has them: KEROSENE.
    const auto same = [&](const std::string_view one) {
        return cargo.size() == one.size() && std::equal(cargo.begin(), cargo.end(), one.begin(), [](const char a, const char b) {
                   return (a >= 'A' && a <= 'Z' ? static_cast<char>(a + 32) : a) == b;
               });
    };
    for (const std::string_view one : {"diesel", "gasoline", "alcohol", "gas", "oil", "mazut", "kerosene", "methanol", "ammonia"})
        if (same(one)) return true;
    return false;
}

void TrainSheets::look(const std::uint64_t train, const std::string& number, const std::vector<std::uint64_t>& locos, const double at_s) {
    auto& t = trains_[train];
    t.locos = locos;
    t.seen_s = at_s;
    for (const auto id : locos) {
        auto& e = engines_[id];
        e.seen_s = at_s;
        if (e.train == train && e.number == number && !e.trips.empty()) continue;
        // In another train, or under another number: a trip of its own, from where it is.
        if (!e.trips.empty() && e.trip_metres < least_trip_m) e.trips.pop_back();
        if (e.trips.size() >= most_trips) e.trips.erase(e.trips.begin());
        e.train = train;
        e.number = number;
        e.trip_metres = 0.0;
        const auto now = std::llround(at_s);
        e.trips.push_back({.number = number, .from = e.station, .start_s = now, .end_s = now});
    }
}

void TrainSheets::ran(const std::uint64_t train, const double metres) {
    const auto it = trains_.find(train);
    if (it == trains_.end() || !(metres > 0.0)) return;
    for (const auto id : it->second.locos) {
        auto& e = engines_[id];
        e.metres += metres;
        if (e.trips.empty()) continue;
        e.trip_metres += metres;
        e.trips.back().metres = kilograms(e.trip_metres);
    }
}

void TrainSheets::event(const sg::GraphEvent& event, const std::string& station) {
    const auto it = trains_.find(static_cast<std::uint64_t>(event.train));
    if (it == trains_.end() || station.empty()) return;
    const auto at = static_cast<std::int64_t>(event.tick / sg::ticks_per_second);
    for (const auto id : it->second.locos) {
        auto& e = engines_[id];
        e.station = station;
        if (e.trips.empty()) continue;
        auto& trip = e.trips.back();
        // It is from here, unless it has come from somewhere the line does not have.
        if (trip.from.empty() && trip.to.empty() && e.trip_metres < least_trip_m) {
            trip.from = station;
            trip.start_s = at;
        }
        if (trip.from == station && (trip.to.empty() || trip.to == station)) {
            const bool sets_out = event.kind == sg::GraphEvent::Kind::departed;
            if (sets_out) trip.start_s = at;
            // Under way, or not yet gone anywhere: it has come to no station.
            if (sets_out || e.trip_metres < least_trip_m) {
                trip.to.clear();
                continue;
            }
        } else if (trip.from.empty() && !trip.to.empty() && trip.to != station) {
            trip.from = trip.to; // the first station it was seen at
            trip.start_s = trip.end_s;
        }
        if (event.kind == sg::GraphEvent::Kind::departed && trip.to == station) continue; // when it came stays
        trip.to = station;
        trip.end_s = at;
    }
}

void TrainSheets::index(const std::uint64_t train, const sg::TrainIndex& now) {
    const auto it = trains_.find(train);
    if (it == trains_.end() || it->second.operations == now) return;
    auto& t = it->second;
    const auto was = std::exchange(t.operations, now);
    if (!now.empty()) {
        t.from = now.from;
        t.to = now.to;
    } else {
        // Its mark is taken off, or the consist does something after it was broken up: what was written by hand stays.
        if (t.from == was.from) t.from.clear();
        if (t.to == was.to) t.to.clear();
    }
    t.number = now.number;
}

void TrainSheets::forget(const double at_s, const double seconds) {
    const auto old = [&](const auto& entry) { return at_s - entry.second.seen_s > seconds; };
    std::erase_if(written_, old);
    std::erase_if(engines_, old);
    std::erase_if(trains_, old);
}

std::string TrainSheets::write(const sg::PapersAsk& ask, const std::vector<Car>& cars, const double at_s) {
    using What = sg::PapersAsk::What;
    const auto known = trains_.find(ask.train);
    if (known == trains_.end()) return tr("there is no such train on the line now");
    if (ask.what == What::write_ends) {
        known->second.from = ask.from;
        known->second.to = ask.to;
        return {};
    }
    bool done = false;
    for (const auto id : ask.ids) {
        if (ask.what == What::write_depot) {
            if (std::find(known->second.locos.begin(), known->second.locos.end(), id) == known->second.locos.end()) continue;
            engines_[id].depot = ask.text;
            done = true;
        } else if (const auto car = std::find_if(cars.begin(), cars.end(), [&](const Car& c) { return c.id == id; }); car != cars.end()) {
            const auto code = ask.text.empty() ? std::string() : ask.code;
            if (cards_ && cards_->find(car->wagon)) {
                cards_->write(car->wagon, sg::car_field_word(ask.field), ask.text);
                if (ask.field == sg::CarField::cargo) cards_->write(car->wagon, cargo_code_word, code);
            } else {
                auto& w = written_[id];
                w.texts[static_cast<std::size_t>(ask.field)] = ask.text;
                if (ask.field == sg::CarField::cargo) w.code = code;
                w.seen_s = at_s;
            }
            done = true;
        }
    }
    return done ? std::string() : std::string(tr("the train has no such cars any more"));
}

const std::string& TrainSheets::word(const Car& car, const sg::CarField field) const {
    static const std::string none;
    if (cards_ && cards_->find(car.wagon)) return cards_->word(car.wagon, sg::car_field_word(field));
    const auto it = written_.find(car.id);
    return it == written_.end() ? none : it->second.texts[static_cast<std::size_t>(field)];
}

const std::string& TrainSheets::cargo_word_code(const Car& car) const {
    static const std::string none;
    if (cards_ && cards_->find(car.wagon)) return cards_->word(car.wagon, cargo_code_word);
    const auto it = written_.find(car.id);
    return it == written_.end() ? none : it->second.code;
}

sg::TrainPapers TrainSheets::cars(const std::uint64_t train, const std::vector<Car>& cars) const {
    sg::TrainPapers out{.train = train, .part = sg::TrainPapers::Part::cars, .cards = cards_ != nullptr};
    if (const auto it = trains_.find(train); it != trains_.end()) {
        out.from = it->second.from;
        out.to = it->second.to;
        out.number = it->second.number;
    }
    for (const auto& car : cars) {
        const auto* d = car.definition;
        sg::PaperCar row{.id = car.id, .kind = car_kind(d, car.file), .destination = car.destination, .tracks = car.tracks, .action = car.action};
        const std::string display = d ? (d->display_name.empty() ? d->name : d->display_name) : std::string();
        // Its own, for good; of one that has none the number drawn on it.
        row.number = car.wagon != 0 ? net::wagon_number_text(car.wagon) : car_number(car.file, display);
        row.name = display.empty() ? car.file : display;
        row.traction = d && d->engine;
        bool coded = false;
        for (const auto& load : car.loads) {
            if (load.mass_kg <= 0.0) continue;
            row.dangerous = row.dangerous || dangerous_cargo(load.cargo);
            if (load.name.empty() || row.cargo.find(load.name) != std::string::npos) continue;
            const auto code = etsng::is_code(load.code) ? std::string_view(load.code) : etsng::code_of_kind(load.cargo);
            coded = coded || !code.empty();
            row.code += (row.cargo.empty() ? "" : ", ") + (code.empty() ? std::string("\xE2\x80\x94") : std::string(code));
            row.cargo += (row.cargo.empty() ? "" : ", ") + load.name;
        }
        if (!coded) row.code.clear();
        const auto weight = weight_of(car);
        row.tare_kg = weight.tare_kg;
        row.load_kg = weight.load_kg;
        row.whole_kg = weight.whole_kg;
        if (const auto& w = word(car, sg::CarField::destination); !w.empty()) {
            row.destination = w;
            row.tracks.clear();
            row.action = 0;
        }
        if (const auto& w = word(car, sg::CarField::cargo); !w.empty()) {
            row.cargo = w;
            row.code = cargo_word_code(car);
        }
        row.consignee = word(car, sg::CarField::consignee);
        row.oversize = word(car, sg::CarField::oversize);
        row.danger = word(car, sg::CarField::dangerous);
        row.note = word(car, sg::CarField::note);
        const auto* card = cards_ ? cards_->find(car.wagon) : nullptr;
        // Loaded or empty by a dispatcher's word, over what the game knows; else, where its weight does not tell, as
        // the game left it. An empty one weighs its tare, of a loaded one the game has as empty nobody knows how much.
        if (!row.traction) {
            row.state = word(car, sg::CarField::state);
            if (row.state.empty() && row.load_kg < 0 && card && card->emptied) row.state = sg::car_empty;
            if (row.state == sg::car_empty) {
                if (row.whole_kg >= 0) row.tare_kg = std::exchange(row.whole_kg, -1);
                row.load_kg = 0;
                if (word(car, sg::CarField::cargo).empty()) { // the game's is not in an empty car
                    row.cargo.clear();
                    row.code.clear();
                }
            } else if (row.state == sg::car_loaded && row.load_kg == 0) {
                row.load_kg = -1;
            }
        }
        if (card) row.km = static_cast<std::int32_t>(std::min(card->metres / 1000.0, 2.0e9));
        out.cars.push_back(std::move(row));
    }
    return out;
}

sg::TrainPapers TrainSheets::locos(const std::uint64_t train, const std::vector<Loco>& locos) const {
    sg::TrainPapers out{.train = train, .part = sg::TrainPapers::Part::locos};
    if (const auto it = trains_.find(train); it != trains_.end()) {
        out.from = it->second.from;
        out.to = it->second.to;
        out.number = it->second.number;
    }
    for (const auto& loco : locos) {
        sg::PaperLoco row{.id = loco.id, .name = loco.name};
        if (const auto it = engines_.find(loco.id); it != engines_.end()) {
            row.depot = it->second.depot;
            // Tens of metres change with every look: a hundred is enough of a run.
            row.metres = std::llround(it->second.metres / 100.0) * 100;
            for (auto trip : it->second.trips) {
                if (trip.metres < static_cast<std::int32_t>(least_trip_m)) continue;
                trip.metres = (trip.metres + 50) / 100 * 100;
                row.trips.push_back(std::move(trip));
            }
        }
        out.locos.push_back(std::move(row));
    }
    return out;
}

void name_by_code(sg::PapersAsk& ask) {
    if (ask.what != sg::PapersAsk::What::write_cars || ask.field != sg::CarField::cargo) {
        ask.code.clear();
        return;
    }
    const auto& all = etsng::classifier();
    if (const auto* cargo = ask.code.empty() ? all.typed(ask.text) : all.find(ask.code)) {
        ask.code = cargo->code;
        ask.text = sg::car_text(cargo->name);
    } else if (!etsng::is_code(ask.code)) {
        ask.code.clear();
    } else if (ask.text.empty()) {
        ask.text = ask.code;
    }
}

std::uint64_t papers_revision(const sg::TrainPapers& consist) {
    auto plain = consist;
    plain.revision = 0;
    plain.same = false;
    plain.error.clear();
    // A whole number a console's text holds exactly (2^53).
    return (static_cast<std::uint64_t>(std::hash<std::string>{}(sg::papers_text(plain))) & 0xFFFFFFFFFFFFull) + 1;
}

} // namespace openrts::server
