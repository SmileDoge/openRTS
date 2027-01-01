// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#include <openrts/server/car_cards.hpp>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/net/wagon_number.hpp>
#include <openrts/signalling/train_papers.hpp>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace openrts::server {

using core::json5::Value;

namespace {

[[nodiscard]] bool digit(const char c) { return c >= '0' && c <= '9'; }

// By the car's model (11-066, 12-119, 13-401, 15-1548...): its two first figures are the kind.
[[nodiscard]] std::string_view kind_of_model(const std::string_view file) {
    for (std::size_t at = 0; at + 6 <= file.size(); ++at) {
        if (file[at] != '1' || !digit(file[at + 1]) || file[at + 2] != '-' || (at > 0 && digit(file[at - 1])) || (at > 1 && file[at - 1] == '-' && digit(file[at - 2]))) continue;
        std::size_t end = at + 3;
        while (end < file.size() && digit(file[end])) ++end;
        if (end - at - 3 < 3 || end - at - 3 > 4) continue;
        switch (file[at + 1]) {
        case '1': return "boxcar";
        case '2': return "gondola";
        case '3': return "flatcar";
        case '5': return "tanker";
        case '6': return "isothermic";
        default: break;
        }
    }
    return {};
}

// By its number of eight figures: the first is the kind, the second of a private owner's car (5).
[[nodiscard]] std::string_view kind_of_number(const std::string_view number) {
    if (number.size() != 8) return {};
    switch (number[0] == '5' ? number[1] : number[0]) {
    case '2': return "boxcar";
    case '4': return "flatcar";
    case '6': return "gondola";
    case '7': return "tanker";
    case '8': return "isothermic";
    default: return {};
    }
}

[[nodiscard]] std::int32_t kilograms(const double kg) { return static_cast<std::int32_t>(std::lround(std::clamp(kg, 0.0, 2.0e9))); }

// "...-0035e", "..._1_E": by the name of an empty car's file (formats::loaded_pair_name), not by a word that ends so.
bool called_empty(const std::string_view file) {
    if (formats::loaded_pair_name(file).empty()) return false;
    const char before = file[file.size() - 2];
    return before == '-' || before == '_' || (before >= '0' && before <= '9');
}
// As the hump tells an empty one: to 7.5 t on an axle.
bool light(const formats::WagonDefinition& car) {
    const int axles = car.wheels >= 8 ? car.wheels / 2 : car.wheels > 0 ? car.wheels : 4;
    return car.mass <= 7500.0f * static_cast<float>(axles);
}

// The words of a card's line, each written only where there is something.
Value text_value(std::string text) {
    Value v;
    v.kind = core::json5::Kind::string;
    v.string = std::move(text);
    return v;
}
Value number_value(const double number) {
    Value v;
    v.kind = core::json5::Kind::number;
    v.number = number;
    return v;
}
void put(Value& to, const char* key, const std::string& text) {
    if (!text.empty()) to.members.emplace_back(key, text_value(text));
}
std::string text_of(const Value* v) { return v && v->is_string() ? v->string : std::string(); }
double number_of(const Value* v, const double otherwise) { return v && v->is_number() && std::isfinite(v->number) ? v->number : otherwise; }
std::int32_t kilograms_of(const Value* v) {
    const double tonnes = number_of(v, -1.0);
    return tonnes < 0.0 ? -1 : static_cast<std::int32_t>(std::lround((std::min)(tonnes, 2.0e6) * 1000.0));
}

Value card_value(const CarCards::Card& c) {
    Value v;
    v.kind = core::json5::Kind::object;
    put(v, "file", c.file);
    put(v, "kind", c.kind);
    put(v, "given", c.given);
    put(v, "seen", c.seen);
    put(v, "place", c.place);
    if (c.node != 0) {
        v.members.emplace_back("node", number_value(c.node));
        v.members.emplace_back("offset", number_value(std::round(c.offset * 10.0) / 10.0));
    }
    v.members.emplace_back("km", number_value(std::round(c.metres) / 1000.0));
    if (c.mass_kg >= 0) v.members.emplace_back("mass_t", number_value(c.mass_kg / 1000.0));
    if (c.load_kg >= 0) v.members.emplace_back("load_t", number_value(c.load_kg / 1000.0));
    // For the reader: what it says follows from what is written or from the load.
    if (const auto state = c.words.find("state"); state != c.words.end()) put(v, "state", state->second);
    else if (c.load_kg >= 0) put(v, "state", c.load_kg > 0 ? "loaded" : "empty");
    if (c.emptied) {
        Value yes;
        yes.kind = core::json5::Kind::boolean;
        yes.boolean = true;
        v.members.emplace_back("emptied", std::move(yes));
    }
    put(v, "cargo", c.cargo);
    put(v, "code", c.code);
    put(v, "destination", c.destination);
    if (!c.words.empty()) {
        Value words;
        words.kind = core::json5::Kind::object;
        for (const auto& [field, text] : c.words) words.members.emplace_back(field, text_value(text));
        v.members.emplace_back("written", std::move(words));
    }
    return v;
}

CarCards::Card card_of(const Value& v) {
    CarCards::Card c;
    c.file = text_of(v.find("file"));
    c.kind = text_of(v.find("kind"));
    c.given = text_of(v.find("given"));
    c.seen = text_of(v.find("seen"));
    c.place = text_of(v.find("place"));
    c.node = static_cast<std::uint32_t>(std::clamp(number_of(v.find("node"), 0.0), 0.0, 4.0e9));
    c.offset = number_of(v.find("offset"), 0.0);
    c.metres = (std::max)(0.0, number_of(v.find("km"), 0.0) * 1000.0);
    c.mass_kg = kilograms_of(v.find("mass_t"));
    c.load_kg = kilograms_of(v.find("load_t"));
    c.cargo = text_of(v.find("cargo"));
    c.code = text_of(v.find("code"));
    c.destination = text_of(v.find("destination"));
    if (const auto* emptied = v.find("emptied")) c.emptied = emptied->kind == core::json5::Kind::boolean && emptied->boolean;
    if (const auto* words = v.find("written"); words && words->is_object())
        for (const auto& [field, text] : words->members)
            if (text.is_string() && !text.string.empty()) c.words[field] = text.string;
    return c;
}

} // namespace

std::string car_kind(const formats::WagonDefinition* const definition, const std::string_view file) {
    if (!definition) return {};
    if (definition->engine) return definition->passenger_train ? "motor" : "locomotive";
    switch (definition->kind) {
    case formats::WagonKind::engine: return "locomotive";
    case formats::WagonKind::tender: return "tender";
    case formats::WagonKind::passenger: return "passenger";
    case formats::WagonKind::freight:
    case formats::WagonKind::unknown: break;
    }
    const auto name = core::fold_case(std::string(file));
    for (const char* word : {"isothermic", "hopper", "gondola", "boxcar", "tanker", "flatcar", "dumpcar", "mail"})
        if (name.find(word) != std::string::npos) return word;
    if (const auto kind = kind_of_model(file); !kind.empty()) return std::string(kind);
    return std::string(kind_of_number(car_number(file, {})));
}

std::string car_number(const std::string_view file, const std::string_view name) {
    for (const auto text : {file, name})
        for (std::size_t at = 0; at < text.size();) {
            if (!digit(text[at])) {
                ++at;
                continue;
            }
            std::size_t end = at;
            while (end < text.size() && digit(text[end])) ++end;
            if (end - at == 8) return std::string(text.substr(at, 8));
            at = end;
        }
    return {};
}

CarWeight car_weight(const formats::WagonDefinition& car, const std::string_view file, const double loaded, const bool own_told) {
    CarWeight out;
    if (!(car.mass > 0.0f)) return out;
    const bool freight = !car.engine && (car.kind == formats::WagonKind::freight || car.kind == formats::WagonKind::unknown);
    if (car.empty_pair_mass > 0.0f) {
        out.tare_kg = kilograms(car.empty_pair_mass);
        out.load_kg = kilograms((own_told ? 0.0 : static_cast<double>(car.mass) - car.empty_pair_mass) + loaded);
    } else if (loaded > 0.0) {
        out.tare_kg = kilograms(car.mass);
        out.load_kg = kilograms(loaded);
    } else if (car.pair_load > 0.0f || (freight && called_empty(file) && light(car))) {
        out.tare_kg = kilograms(car.mass);
        out.load_kg = 0;
    } else if (!freight) {
        out.tare_kg = kilograms(car.mass);
    } else {
        out.whole_kg = kilograms(car.mass);
    }
    return out;
}

bool car_has_card(const formats::WagonDefinition* const definition, const std::string_view kind) {
    if (!definition || definition->engine || kind == "locomotive" || kind == "motor" || kind == "tender") return false;
    return !definition->engine_beside || (!kind.empty() && kind != "passenger");
}

std::uint32_t kind_figure(const std::string_view kind) noexcept {
    if (kind == "boxcar") return 2;
    if (kind == "dumpcar") return 3;
    if (kind == "flatcar") return 4;
    if (kind == "gondola") return 6;
    if (kind == "tanker") return 7;
    if (kind == "isothermic") return 8;
    if (kind == "passenger" || kind == "mail") return 0;
    return 9;
}

// The first four figures of a freight car's number, by its kind, its axles and its length between the couplers' axes:
// the railways' own ranges (the reference book of the 1520 mm gauge's freight cars, 2005, the railways' own park).
// Where the files do not tell what a range is for (a tank car's liquid, a hopper's cargo) the length decides, or the
// commonest stands. Of a kind and axles: the rows of the greatest `from` the car is not shorter than.
struct Range {
    std::string_view kind;
    int axles;
    float from; // m
    std::uint32_t first, last;
};
constexpr Range ranges[] = {
    {"boxcar", 4, 0.0f, 2000, 2799},
    {"boxcar", 4, 16.0f, 2800, 2899},
    {"boxcar", 4, 20.0f, 9250, 9259}, // for light cargoes
    {"flatcar", 4, 0.0f, 4000, 4099},
    {"flatcar", 4, 14.3f, 4200, 4699},
    {"flatcar", 4, 17.0f, 9450, 9453}, // for containers, as the next four
    {"flatcar", 4, 17.0f, 9460, 9463},
    {"flatcar", 4, 17.0f, 9470, 9473},
    {"flatcar", 4, 17.0f, 9480, 9483},
    {"flatcar", 4, 17.0f, 9490, 9493},
    {"flatcar", 4, 21.5f, 9150, 9154}, // for timber
    {"flatcar", 4, 24.5f, 9418, 9418}, // for large containers
    {"flatcar", 4, 24.5f, 9494, 9496},
    {"gondola", 4, 0.0f, 6000, 6799},
    {"gondola", 6, 0.0f, 3660, 3669},
    {"gondola", 8, 0.0f, 6900, 6909},
    {"tanker", 4, 0.0f, 7100, 7499}, // for oil and its products
    {"tanker", 4, 15.0f, 7650, 7659}, // for chemicals
    {"tanker", 6, 0.0f, 3670, 3679},
    {"tanker", 8, 0.0f, 7900, 7919},
    {"tanker", 8, 20.0f, 7940, 7959},
    {"tanker", 8, 20.0f, 7970, 7979},
    {"isothermic", 4, 0.0f, 8100, 8109}, // cooled by ice
    {"isothermic", 4, 15.5f, 8140, 8149},
    {"isothermic", 4, 19.0f, 8310, 8319}, // with a machine of its own
    {"isothermic", 4, 19.0f, 8330, 8349},
    {"isothermic", 4, 21.5f, 8000, 8019}, // a thermos,
    {"isothermic", 4, 21.5f, 8720, 8769}, // one of a section
    {"isothermic", 8, 0.0f, 8900, 8909},
    {"hopper", 4, 0.0f, 9100, 9109}, // for pellets
    {"hopper", 4, 10.5f, 3050, 3079}, // for ballast
    {"hopper", 4, 10.5f, 3150, 3189},
    {"hopper", 4, 11.5f, 9300, 9369}, // for cement
    {"hopper", 4, 11.96f, 9120, 9149}, // for pellets
    {"hopper", 4, 12.7f, 9030, 9059}, // for fertilizers
    {"hopper", 4, 14.0f, 9500, 9599}, // for grain
    {"dumpcar", 4, 0.0f, 3200, 3209},
    {"dumpcar", 4, 11.6f, 3300, 3399},
    {"dumpcar", 4, 11.78f, 3400, 3599},
    {"dumpcar", 6, 0.0f, 3690, 3699},
};

std::string card_time() {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d %H:%M", &local);
    return text;
}

// As real ones are made up: the ranges above for the first four figures, a car they have no row for its kind's figure
// and no 9 after it (that is eight axles); the seventh figure is not 9 (a car with a platform for its guard). The rest
// at random, or a car's number would tell how many cars were made before it.
std::uint32_t CarCards::fresh(const formats::WagonDefinition& car, const std::string_view kind, const std::set<std::uint32_t>& held) {
    const auto figure = [&](const std::uint32_t last) { return std::uniform_int_distribution<std::uint32_t>(0, last)(random_); };
    // The files count wheels, some of them axles.
    const int axles = car.wheels >= 16 ? 8 : car.wheels == 12 || car.wheels == 6 ? 6 : 4;
    const auto its = [&](const Range& r) { return r.kind == kind && r.axles == axles && r.from <= car.length; };
    float from = 0.0f;
    std::uint32_t many = 0;
    for (const auto& r : ranges)
        if (its(r)) from = (std::max)(from, r.from);
    for (const auto& r : ranges)
        if (its(r) && r.from == from) many += r.last - r.first + 1;
    for (std::size_t tries = 0;; ++tries) {
        std::uint32_t seven = 0;
        if (many > 0 && tries < 10000) { // after that its ranges are as good as full
            auto which = figure(many - 1);
            for (const auto& r : ranges) {
                if (!its(r) || r.from != from) continue;
                if (which <= r.last - r.first) {
                    seven = r.first + which;
                    break;
                }
                which -= r.last - r.first + 1;
            }
        } else {
            seven = ((kind_figure(kind) * 10 + (axles == 8 ? 9u : figure(8))) * 10 + figure(9)) * 10 + figure(9);
        }
        seven = ((seven * 10 + figure(9)) * 10 + figure(9)) * 10 + figure(8);
        const std::uint32_t number = seven * 10 + net::wagon_check_figure(seven);
        if (number != 0 && !cards_.contains(number) && !held.contains(number)) return number;
        // A hundred thousand and more of each kind: none of them is free only if something is wrong.
        if (tries > 1000000) return 0;
    }
}

std::uint32_t CarCards::number(const std::uint32_t kept, const formats::WagonDefinition& car, const std::string_view kind, const std::string& file,
                               const std::set<std::uint32_t>& held) {
    auto number = kept;
    if (!net::wagon_number_ok(number) || held.contains(number)) number = 0;
    if (const auto known = number == 0 ? cards_.end() : cards_.find(number); known != cards_.end()) {
        if (core::fold_case(known->second.file) == core::fold_case(file)) return number;
        number = 0; // another car's by now
    }
    if (number == 0) number = fresh(car, kind, held);
    if (number == 0) return 0;
    const auto now = card_time();
    cards_.emplace(number, Card{.file = file, .kind = std::string(kind), .given = now, .seen = now});
    ++changes_;
    return number;
}

const CarCards::Card* CarCards::find(const std::uint32_t number) const {
    const auto it = cards_.find(number);
    return it == cards_.end() ? nullptr : &it->second;
}

void CarCards::change(const std::uint32_t number, const std::function<void(Card&)>& change) {
    const auto it = cards_.find(number);
    if (it == cards_.end()) return;
    auto card = it->second;
    change(card);
    if (card == it->second) return;
    it->second = std::move(card);
    lines_.erase(number);
    ++changes_;
}

void CarCards::ran(const std::uint32_t number, const double metres) {
    const auto it = cards_.find(number);
    if (it == cards_.end() || !(metres > 0.0)) return;
    it->second.metres += metres;
    lines_.erase(number);
    ++changes_;
}

void CarCards::write(const std::uint32_t number, const std::string_view field, std::string text) {
    change(number, [&](Card& card) {
        if (text.empty()) {
            if (const auto it = card.words.find(field); it != card.words.end()) card.words.erase(it);
        } else {
            card.words.insert_or_assign(std::string(field), std::move(text));
        }
    });
}

void CarCards::unloaded(const std::uint32_t number) {
    using signalling::CarField;
    write(number, signalling::car_field_word(CarField::cargo), {});
    write(number, cargo_code_word, {});
    write(number, signalling::car_field_word(CarField::state), {});
    change(number, [](Card& card) { card.emptied = true; });
}

void CarCards::loaded(const std::uint32_t number) {
    write(number, signalling::car_field_word(signalling::CarField::state), {});
    change(number, [](Card& card) { card.emptied = false; });
}

const std::string& CarCards::word(const std::uint32_t number, const std::string_view field) const {
    static const std::string none;
    const auto* card = find(number);
    if (!card) return none;
    const auto it = card->words.find(field);
    return it == card->words.end() ? none : it->second;
}

std::string CarCards::text(const std::string_view route) const {
    std::string out = "// openRTS: the cars of this route, each by its own number (docs/server.md, \"The cars' index\").\n"
                      "// The server writes it while it runs: change it only while the server is stopped.\n"
                      "{\n  version: 1,\n  route: " + core::json5::quote(route) + ",\n  cars: {\n";
    for (const auto& [number, card] : cards_) {
        auto& line = lines_[number];
        if (line.empty()) line = "    \"" + net::wagon_number_text(number) + "\": " + core::json5::write(card_value(card)) + ",\n";
        out += line;
    }
    return out + "  },\n}\n";
}

bool CarCards::read(const std::string_view text, std::string& error) {
    const auto parsed = core::json5::parse(text);
    if (!parsed.ok()) {
        error = parsed.error;
        // A car a line: those whose lines are whole.
        for (std::size_t at = 0; at < text.size();) {
            const auto end = (std::min)(text.find('\n', at), text.size());
            const auto line = core::json5::parse("{" + std::string(text.substr(at, end - at)) + "}");
            at = end + 1;
            if (!line.ok() || line.value->members.size() != 1) continue;
            const auto& [key, value] = line.value->members.front();
            if (const auto number = net::wagon_number_from(key); number != 0 && value.is_object()) cards_.insert_or_assign(number, card_of(value));
        }
        return false;
    }
    const auto* cars = parsed.value->find("cars");
    if (!cars || !cars->is_object()) {
        error = "no cars";
        return false;
    }
    bool whole = true;
    for (const auto& [key, value] : cars->members) {
        const auto number = net::wagon_number_from(key);
        if (number == 0 || !value.is_object()) {
            if (whole) error = value.where() + ": " + key;
            whole = false;
            continue;
        }
        cards_.insert_or_assign(number, card_of(value));
        lines_.erase(number);
    }
    return whole;
}

} // namespace openrts::server
