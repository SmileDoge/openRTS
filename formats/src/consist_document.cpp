#include <openrts/formats/consist_document.hpp>

#include <openrts/formats/rolling_stock.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <iterator>
#include <system_error>

#include "cp1251.hpp"
#include "rts_text.hpp"

namespace openrts::formats {
namespace {

using detail::rts_find;
using detail::rts_space;
using detail::TextRange;

// The text as RTS searches it: lower case, comments blanked (the same
// length, so a place in it is the place in the text).
std::string searched(const std::string& text) {
    std::string lower = text;
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    detail::rts_blank_comments(lower);
    return lower;
}

// A block found by its content (rts_find): where its keyword starts and
// where it ends (past its closing bracket; its content's end when it has
// none before `limit`).
struct Extent {
    std::size_t begin{}, end{};
};
Extent extent_of(const std::string_view t, const TextRange content, const std::size_t keyword_length, const std::size_t limit) {
    std::size_t open = content.begin;
    while (open > 0 && t[open - 1] != '(') --open;
    std::size_t k = open > 0 ? open - 1 : 0;
    while (k > 0 && rts_space(t[k - 1])) --k;
    Extent extent;
    extent.begin = k >= keyword_length ? k - keyword_length : 0;
    std::size_t close = content.end;
    while (close < limit && close < t.size() && rts_space(t[close])) ++close;
    extent.end = close < limit && close < t.size() && t[close] == ')' ? close + 1 : content.end;
    return extent;
}

bool ascii(const std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](const char c) { return static_cast<unsigned char>(c) < 0x80; });
}

// A file's or a folder's name as a .con writes it: quoted when it has a
// space or a bracket.
std::string word(const std::string_view name) {
    std::string clean;
    for (const char c : name)
        if (c != '"' && c != '\r' && c != '\n') clean.push_back(c);
    const bool plain = !clean.empty() && std::none_of(clean.begin(), clean.end(), [](const char c) { return rts_space(c) || c == '(' || c == ')'; });
    return plain ? clean : '"' + clean + '"';
}

void put_unit(std::string& out, const std::uint32_t unit) {
    out.push_back(static_cast<char>(unit & 0xFF));
    out.push_back(static_cast<char>((unit >> 8) & 0xFF));
}

// UTF-8 as UTF-16LE with its byte order mark (a surrogate written as three
// bytes by decode_text goes back as the unit it was; a byte that is no
// UTF-8 as itself).
std::string utf16_bytes(const std::string_view text) {
    std::string out;
    out.reserve(text.size() * 2 + 2);
    out.push_back('\xFF');
    out.push_back('\xFE');
    for (std::size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i]);
        const auto tail = [&](const std::size_t k) {
            return i + k < text.size() && (static_cast<unsigned char>(text[i + k]) & 0xC0) == 0x80 ? static_cast<unsigned char>(text[i + k]) & 0x3Fu : 0x100u;
        };
        std::uint32_t code = c;
        std::size_t length = 1;
        if (c >= 0xF0 && tail(1) < 0x100 && tail(2) < 0x100 && tail(3) < 0x100) {
            code = ((c & 0x07u) << 18) | (tail(1) << 12) | (tail(2) << 6) | tail(3);
            length = 4;
        } else if (c >= 0xE0 && c < 0xF0 && tail(1) < 0x100 && tail(2) < 0x100) {
            code = ((c & 0x0Fu) << 12) | (tail(1) << 6) | tail(2);
            length = 3;
        } else if (c >= 0xC0 && c < 0xE0 && tail(1) < 0x100) {
            code = ((c & 0x1Fu) << 6) | tail(1);
            length = 2;
        }
        i += length;
        if (code >= 0x10000) {
            code -= 0x10000;
            put_unit(out, 0xD800 + (code >> 10));
            put_unit(out, 0xDC00 + (code & 0x3FF));
        } else {
            put_unit(out, code);
        }
    }
    return out;
}

// The spaces and tabs a line starts with when `at` is its first word;
// nothing (and `own_line` false) when something stands before it.
std::string indent_at(const std::string& text, const std::size_t at, bool& own_line) {
    std::size_t begin = at;
    while (begin > 0 && (text[begin - 1] == ' ' || text[begin - 1] == '\t')) --begin;
    own_line = begin == 0 || text[begin - 1] == '\n' || text[begin - 1] == '\r';
    return own_line ? text.substr(begin, at - begin) : std::string();
}

bool blank(const std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](const char c) { return rts_space(c); });
}

std::string newline_of(const std::string& text) {
    return text.find('\n') != std::string::npos && text.find("\r\n") == std::string::npos ? "\n" : "\r\n";
}

std::string in_quotes(const std::string_view name) {
    auto out = word(name);
    return out.starts_with('"') ? out : '"' + out + '"';
}

std::string low(const std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The end of the quoted word that begins at `at`: past its closing quote;
// where that is forgotten (RTS reads on to the next quote, however far: some
// files' Name), the bracket closing its block or the end of its line.
std::size_t quoted_end(const std::string& text, const std::size_t at, const std::size_t limit) {
    const auto line = (std::min)(text.find_first_of("\r\n", at), limit);
    if (const auto close = text.find('"', at + 1); close < line) return close + 1;
    auto end = at + 1;
    for (int depth = 0; end < line && (text[end] != ')' || depth > 0); ++end) depth += text[end] == '(' ? 1 : text[end] == ')' ? -1 : 0;
    while (end > at + 1 && rts_space(text[end - 1])) --end;
    return end;
}

// What of a Name's block is the name.
TextRange title_in(const std::string& text, const TextRange block) {
    const bool quoted = block.begin < block.end && text[block.begin] == '"';
    return {block.begin, quoted ? quoted_end(text, block.begin, block.end) : block.end};
}

// A number as short as it reads back the same: 45, 0.43, -0.005.
std::string number(const float value) {
    if (!std::isfinite(value)) return "0";
    char buffer[64];
    const auto done = std::to_chars(buffer, buffer + sizeof buffer, value, std::chars_format::fixed);
    return done.ec == std::errc() ? std::string(buffer, done.ptr) : std::string("0");
}

// A mass in kg as a .con writes one: in tonnes when that reads back the same.
std::string mass_text(const float kilograms) {
    const auto tonnes = number(kilograms / 1000.0f) + "t";
    if (std::abs(kilograms) >= 1000.0f && static_cast<float>(detail::rts_quantity(tonnes)) == kilograms) return tonnes;
    return number(kilograms);
}

// What parts a new block from the last thing in a block's `content`: a line
// of its own with their indent, or a space where they stand on one line.
std::string gap_in(const std::string& text, const TextRange content) {
    bool own_line = false;
    auto indent = indent_at(text, content.begin, own_line);
    if (!own_line) {
        const auto last = content.empty() ? std::string::npos : text.rfind('\n', content.end - 1);
        if (last == std::string::npos || last < content.begin) return " ";
        auto end = last + 1;
        while (end < text.size() && (text[end] == ' ' || text[end] == '\t')) ++end;
        indent = text.substr(last + 1, end - last - 1);
    }
    return newline_of(text) + indent;
}

// `block` as the last thing of a block's `content`.
void add_block(std::string& text, const TextRange content, const std::string& block) {
    if (content.empty()) {
        const bool parted = content.begin > 0 && rts_space(text[content.begin - 1]);
        text.insert(content.begin, (parted ? "" : " ") + block + " ");
    } else {
        text.insert(content.end, gap_in(text, content) + block);
    }
}

// A block of `content` taken out with the blank text that parted it from
// what stands before it (the first one: from what follows).
void erase_block(std::string& text, const TextRange content, const Extent block) {
    auto begin = block.begin;
    auto end = block.end;
    while (begin > content.begin && rts_space(text[begin - 1])) --begin;
    if (begin <= content.begin) {
        begin = block.begin;
        const bool alone = block.end >= content.end;
        while (end < text.size() && (alone || end < content.end) && rts_space(text[end])) ++end;
    }
    text.erase(begin, end - begin);
}

// The first values of a block's content put in place of what it has there,
// the rest kept; those it has not after them.
void write_values(std::string& text, const std::string_view lower, const TextRange block, const std::vector<std::string>& values) {
    std::vector<TextRange> places;
    std::size_t at = block.begin;
    while (places.size() < values.size() && at < block.end) {
        auto end = at;
        if (lower[end] == '"') {
            ++end;
            while (end < block.end && lower[end] != '"') ++end;
            if (end < block.end) ++end;
        } else {
            while (end < block.end && !rts_space(lower[end]) && lower[end] != '(' && lower[end] != ')') ++end;
        }
        if (end == at) break; // a block of its own: no more values
        places.push_back({at, end});
        at = detail::rts_next(lower, at, block.end);
    }
    std::string rest;
    for (auto i = places.size(); i < values.size(); ++i) rest += (rest.empty() ? "" : " ") + values[i];
    if (!rest.empty()) {
        if (places.empty()) {
            const bool parted = block.begin > 0 && rts_space(text[block.begin - 1]);
            text.insert(block.begin, (parted ? "" : " ") + rest + " ");
        } else {
            text.insert(places.back().end, " " + rest);
        }
    }
    for (auto i = places.size(); i-- > 0;) text.replace(places[i].begin, places[i].end - places[i].begin, values[i]);
}

// A car's block being edited, or one FreightAnim of it: its content is found
// anew for each write, as the game finds it.
struct CarBlock {
    std::string& text;
    bool engine = false;
    std::optional<std::size_t> freight;

    [[nodiscard]] std::optional<TextRange> car(const std::string_view lower) const {
        return rts_find(lower, engine ? "engine" : "wagon", {0, lower.size()});
    }
    // As parse_consist walks a car's FreightAnim blocks.
    [[nodiscard]] static std::optional<TextRange> freight_at(const std::string_view lower, const TextRange car, const std::size_t index) {
        std::size_t from = car.begin, k = 0;
        while (const auto block = rts_find(lower, "freightanim", {from, car.end})) {
            if (k++ == index) return block;
            from = block->end + 1;
            if (from >= car.end) break;
        }
        return std::nullopt;
    }
    [[nodiscard]] std::optional<TextRange> content(const std::string_view lower) const {
        const auto whole = car(lower);
        return whole && freight ? freight_at(lower, *whole, *freight) : whole;
    }

    void put(const std::string_view name, const std::vector<std::string>& values) const {
        const auto lower = searched(text);
        const auto within = content(lower);
        if (!within) return;
        if (const auto block = rts_find(lower, low(name), *within)) {
            write_values(text, lower, *block, values);
            return;
        }
        std::string block = std::string(name) + " (";
        for (const auto& value : values) block += " " + value;
        add_block(text, *within, block + " )");
    }
    // Every one there: the next would be read once the first is gone.
    void take(const std::string_view name) const {
        const auto keyword = low(name);
        for (int guard = 0; guard < 100; ++guard) {
            const auto lower = searched(text);
            const auto within = content(lower);
            const auto block = within ? rts_find(lower, keyword, *within) : std::nullopt;
            if (!block) return;
            erase_block(text, *within, extent_of(lower, *block, keyword.size(), within->end));
        }
    }
    void put_or_take(const std::string_view name, const bool there, const std::vector<std::string>& values) const {
        if (there) put(name, values);
        else take(name);
    }
};

std::vector<std::string> shape_values(const ConsistFreight& f) {
    return {in_quotes(f.shape), std::to_string(f.shape_location)};
}
std::vector<std::string> position_values(const ConsistFreight& f) {
    return {number(f.position[0]), number(f.position[1]), number(f.position[2])};
}

// A whole FreightAnim block, its lines parted as `gap` parts the car's.
std::string freight_block(const ConsistFreight& f, const std::string& gap) {
    std::vector<std::string> lines;
    const auto line = [&](const char* name, const std::vector<std::string>& values) {
        std::string text = std::string(name) + " (";
        for (const auto& value : values) text += " " + value;
        lines.push_back(text + " )");
    };
    if (f.remove) line("FreightAnimRemove", {});
    if (!f.shape.empty()) line("FreightAnimShape", shape_values(f));
    if (f.placed) line("FreightAnimPosition", position_values(f));
    if (!f.cargo_type.empty()) line("FreightAnimCargoType", {word(f.cargo_type)});
    if (!f.cargo_object.empty()) line("CargoObjectID", {word(f.cargo_object)});
    if (!f.service_object.empty()) line("ServiceObjectID", {word(f.service_object)});
    if (f.mass != 0.0f) line("FreightAnimMass", {mass_text(f.mass)});
    if (f.volume != 0.0f) line("FreightAnimVolume", {number(f.volume)});
    if (f.area != 0) line("FreightAnimContainerID", {std::to_string(f.area)});
    if (f.cargo_id != 0) line("FreightAnimCargoID", {std::to_string(f.cargo_id)});
    std::string block = "FreightAnim (";
    for (const auto& text : lines) block += (gap == " " ? gap : gap + "\t") + text;
    return block + gap + ")";
}

// A car's block with another UiD.
std::string with_uid(std::string block, const std::uint32_t uid) {
    const auto lower = searched(block);
    const auto id = std::to_string(uid);
    if (const auto found = rts_find(lower, "uid"); found && !found->empty()) {
        block.replace(found->begin, found->end - found->begin, id);
    } else if (block.ends_with(')')) {
        block.insert(block.size() - 1, " UiD ( " + id + " ) ");
    }
    return block;
}

} // namespace

void ConsistDocument::scan() {
    spans_.clear();
    cars_.clear();
    entries_.clear();
    const auto lower = searched(text_);
    const std::string_view t = lower;
    const auto config = rts_find(t, "traincfg");
    if (!config) {
        error_ = "no TrainCfg block";
        return;
    }
    error_.clear();
    config_begin_ = config->begin;
    config_end_ = config->end;
    // As parse_consist walks them.
    std::size_t at = config->begin;
    while (at < config->end) {
        const auto engine = rts_find(t, "engine", {at, config->end});
        const auto wagon = rts_find(t, "wagon", {at, config->end});
        if (!engine && !wagon) break;
        const bool is_engine = engine && (!wagon || engine->begin < wagon->begin);
        const auto block = is_engine ? *engine : *wagon;
        const auto extent = extent_of(t, block, is_engine ? 6 : 5, config->end);
        spans_.push_back({extent.begin, extent.end});
        ConsistCar car{.engine = is_engine};
        ConsistEntry entry{.engine = is_engine};
        // Its values as the game reads them.
        auto read = parse_consist("TrainCfg ( x " + text_.substr(extent.begin, extent.end - extent.begin) + " )");
        if (!read.entries.empty()) {
            entry = std::move(read.entries.front());
            car.name = entry.name;
            car.folder = entry.folder;
            car.uid = entry.uid;
        }
        car.flipped = rts_find(t, "flip", block).has_value();
        cars_.push_back(std::move(car));
        entries_.push_back(std::move(entry));
        at = block.end + 1;
    }
}

ConsistDocument ConsistDocument::parse(const std::string_view bytes) {
    ConsistDocument document;
    document.utf16_ = bytes.size() >= 2 && static_cast<unsigned char>(bytes[0]) == 0xFF && static_cast<unsigned char>(bytes[1]) == 0xFE;
    std::string error;
    auto text = detail::decode_text(bytes, error);
    if (!text) {
        document.error_ = error;
        return document;
    }
    document.text_ = std::move(*text);
    document.scan();
    return document;
}

ConsistDocument ConsistDocument::make(const std::string_view name) {
    ConsistDocument document;
    document.utf16_ = true;
    auto title = word(name);
    if (!title.starts_with('"')) title = '"' + title + '"';
    document.text_ = "SIMISA@@@@@@@@@@JINX0D0t______\r\n\r\nTrain (\r\n\tTrainCfg ( " + title +
                     "\r\n\t\tSerial ( 1 )\r\n\t\tMaxVelocity ( 0.00000 0.00100 )\r\n\t\tNextWagonUID ( 0 )\r\n\t\tDurability ( 1.00000 )\r\n\t)\r\n)";
    document.scan();
    return document;
}

std::string ConsistDocument::bytes() const {
    return utf16_ ? utf16_bytes(text_) : text_;
}

std::string ConsistDocument::name() const {
    if (!ok() || config_begin_ >= config_end_) return {};
    // A block first (no name written): none.
    if (text_[config_begin_] != '"') {
        auto after = config_begin_;
        while (after < config_end_ && !rts_space(text_[after]) && text_[after] != '(' && text_[after] != ')') ++after;
        while (after < config_end_ && rts_space(text_[after])) ++after;
        if (after < config_end_ && text_[after] == '(') return {};
    }
    return detail::rts_token(text_, config_begin_, config_end_);
}

void ConsistDocument::set_name(const std::string_view name) {
    if (!ok()) return;
    need_unicode(name);
    auto title = word(name);
    if (!title.starts_with('"')) title = '"' + title + '"';
    const auto at = config_begin_;
    if (at < text_.size() && text_[at] == '"') {
        text_.replace(at, quoted_end(text_, at, config_end_) - at, title);
    } else if (this->name().empty()) {
        text_.insert(at, title + (at < config_end_ ? " " : ""));
    } else {
        auto end = at;
        while (end < text_.size() && !rts_space(text_[end]) && text_[end] != '(' && text_[end] != ')') ++end;
        text_.replace(at, end - at, title);
    }
    scan();
}

// The consist's own block, not a car's: straight inside TrainCfg, or
// (`anywhere`) the first in the text, as the game reads MaxVelocity and
// Durability.
ConsistDocument::Own ConsistDocument::own_block(const std::string_view keyword, const bool anywhere) const {
    if (!ok()) return {};
    const auto lower = searched(text_);
    if (anywhere) {
        const auto block = rts_find(lower, keyword);
        return block ? Own{block->begin, block->end, true} : Own{};
    }
    std::size_t from = config_begin_, counted = config_begin_;
    int depth = 0;
    bool in_quotes = false;
    while (const auto block = rts_find(lower, keyword, {from, config_end_})) {
        // The brackets open before it, its own among them.
        for (; counted < block->begin; ++counted) {
            const char c = lower[counted];
            if (c == '"') in_quotes = !in_quotes;
            if (in_quotes) continue;
            if (c == '(') ++depth;
            else if (c == ')') --depth;
        }
        if (depth == 1) return {block->begin, block->end, true};
        from = (std::max)(block->begin, from + 1);
        if (from >= config_end_) break;
    }
    return {};
}

// A block of the consist's own before its cars (the last thing in TrainCfg
// with no cars).
void ConsistDocument::add_own_block(const std::string& block) {
    if (spans_.empty()) {
        add_block(text_, {config_begin_, config_end_}, block);
    } else {
        bool lines = true;
        const auto indent = indent_at(text_, spans_.front().begin, lines);
        text_.insert(spans_.front().begin, block + (lines ? newline_of(text_) + indent : std::string(" ")));
    }
}

std::string ConsistDocument::title() const {
    const auto block = own_block("name", false);
    if (!block.found || block.begin >= block.end) return {};
    const auto name = title_in(text_, {block.begin, block.end});
    if (text_[name.begin] != '"') return text_.substr(name.begin, name.end - name.begin);
    const bool closed = name.end > name.begin + 1 && text_[name.end - 1] == '"';
    return text_.substr(name.begin + 1, name.end - name.begin - (closed ? 2 : 1));
}

void ConsistDocument::set_title(const std::string_view title) {
    if (!ok() || this->title() == title) return;
    need_unicode(title);
    auto block = own_block("name", false);
    if (block.found) block.end = title_in(text_, {block.begin, block.end}).end;
    if (title.empty()) {
        if (!block.found) return;
        const auto lower = searched(text_);
        erase_block(text_, {config_begin_, config_end_}, extent_of(lower, {block.begin, block.end}, 4, config_end_));
    } else if (block.found) {
        const bool empty = block.begin >= block.end;
        const bool parted = block.begin > 0 && rts_space(text_[block.begin - 1]);
        text_.replace(block.begin, block.end - block.begin, (empty && !parted ? " " : "") + in_quotes(title) + (empty ? " " : ""));
    } else {
        add_own_block("Name ( " + in_quotes(title) + " )");
    }
    scan();
}

std::optional<float> ConsistDocument::max_velocity() const {
    const auto block = own_block("maxvelocity", true);
    if (!block.found) return std::nullopt;
    return static_cast<float>(detail::rts_atof(std::string_view(text_).substr(block.begin, block.end - block.begin)));
}

std::optional<float> ConsistDocument::durability() const {
    const auto block = own_block("durability", true);
    if (!block.found) return std::nullopt;
    return static_cast<float>(detail::rts_atof(std::string_view(text_).substr(block.begin, block.end - block.begin)));
}

void ConsistDocument::set_max_velocity(const std::optional<float> value) {
    if (ok() && max_velocity() != value) set_number("MaxVelocity", value);
}

void ConsistDocument::set_durability(const std::optional<float> value) {
    if (ok() && durability() != value) set_number("Durability", value);
}

void ConsistDocument::set_number(const std::string_view name, const std::optional<float> value) {
    const auto keyword = low(name);
    if (!value) {
        for (int guard = 0; guard < 100; ++guard) {
            const auto block = own_block(keyword, true);
            if (!block.found) break;
            const auto lower = searched(text_);
            const bool inside = block.begin >= config_begin_ && block.end <= config_end_;
            const TextRange within = inside ? TextRange{config_begin_, config_end_} : TextRange{0, text_.size()};
            erase_block(text_, within, extent_of(lower, {block.begin, block.end}, keyword.size(), within.end));
            scan();
        }
        return;
    }
    // The one there already stays as it is written.
    if ((keyword == "maxvelocity" ? max_velocity() : durability()) == value) return;
    // As RTS's tools write them, five places; more where those read back as
    // another number.
    const float wanted = std::isfinite(*value) ? *value : 0.0f;
    char five[64];
    std::snprintf(five, sizeof five, "%.5f", static_cast<double>(wanted));
    const std::string text = static_cast<float>(detail::rts_atof(five)) == wanted ? std::string(five) : number(wanted);
    if (const auto block = own_block(keyword, true); block.found) {
        const auto lower = searched(text_);
        write_values(text_, lower, {block.begin, block.end}, {text});
    } else {
        add_own_block(std::string(name) + " ( " + text + (keyword == "maxvelocity" ? " 1.00000 )" : " )"));
    }
    scan();
}

std::string_view ConsistDocument::car_text(const std::size_t index) const {
    if (index >= spans_.size()) return {};
    return std::string_view(text_).substr(spans_[index].begin, spans_[index].end - spans_[index].begin);
}

const ConsistEntry& ConsistDocument::settings(const std::size_t index) const {
    static const ConsistEntry none;
    return index < entries_.size() ? entries_[index] : none;
}

void ConsistDocument::put_car_text(const std::size_t index, const std::string& block) {
    if (index >= spans_.size() || block == car_text(index)) return;
    text_.replace(spans_[index].begin, spans_[index].end - spans_[index].begin, block);
    scan();
}

// An 8-bit file given text outside ASCII: UTF-16LE from now on (its own
// high bytes read as cp1251, RTS content's code page).
void ConsistDocument::need_unicode(const std::string_view added) {
    if (utf16_ || ascii(added)) return;
    const bool letters = !ascii(text_);
    if (letters) text_ = detail::cp1251_to_utf8(text_);
    utf16_ = true;
    if (letters) scan(); // the places moved
}

std::uint32_t ConsistDocument::free_uid() const {
    std::uint32_t next = 0;
    for (const auto& car : cars_) next = (std::max)(next, car.uid + 1);
    return next;
}

void ConsistDocument::raise_next_uid(const std::uint32_t uid) {
    const auto lower = searched(text_);
    const auto next = rts_find(lower, "nextwagonuid", {config_begin_, config_end_});
    if (!next || next->empty()) return;
    // Not one inside a car's block.
    for (const auto& span : spans_)
        if (next->begin >= span.begin && next->begin < span.end) return;
    const auto value = detail::rts_atoi(std::string_view(lower).substr(next->begin, next->end - next->begin));
    if (value > static_cast<int>(uid)) return;
    text_.replace(next->begin, next->end - next->begin, std::to_string(uid + 1));
    scan();
}

std::size_t ConsistDocument::insert(std::size_t at, const bool engine, const std::string_view name, const std::string_view folder,
                                    const bool flipped) {
    if (!ok()) return 0;
    need_unicode(name);
    need_unicode(folder);
    const auto uid = free_uid();
    at = (std::min)(at, spans_.size());
    const std::string newline = text_.find('\n') != std::string::npos && text_.find("\r\n") == std::string::npos ? "\n" : "\r\n";
    // Written as the car beside it is: on lines of its own with its indent,
    // or all on one line.
    bool lines = true;
    std::string indent = "\t\t";
    if (!spans_.empty()) indent = indent_at(text_, spans_[(std::min)(at, spans_.size() - 1)].begin, lines);
    const std::string data = std::string(engine ? "EngineData ( " : "WagonData ( ") + word(name) + " " + word(folder) + " )";
    const std::string id = "UiD ( " + std::to_string(uid) + " )";
    std::string piece = engine ? "Engine (" : "Wagon (";
    const std::string inner = lines ? newline + indent + "\t" : " ";
    if (flipped) piece += inner + "Flip ( )";
    piece += inner + (engine ? id : data) + inner + (engine ? data : id);
    piece += lines ? newline + indent + ")" : " )";
    const std::string gap = lines ? newline + indent : " ";
    if (spans_.empty()) {
        text_.insert(config_end_, gap + piece);
    } else if (at < spans_.size()) {
        text_.insert(spans_[at].begin, piece + gap);
    } else {
        text_.insert(spans_.back().end, gap + piece);
    }
    scan();
    raise_next_uid(uid);
    return at;
}

std::size_t ConsistDocument::duplicate(const std::size_t index) {
    if (!ok() || index >= spans_.size()) return index;
    const auto uid = free_uid();
    const auto piece = with_uid(std::string(car_text(index)), uid);
    bool lines = true;
    const auto indent = indent_at(text_, spans_[index].begin, lines);
    text_.insert(spans_[index].end, (lines ? newline_of(text_) + indent : std::string(" ")) + piece);
    scan();
    raise_next_uid(uid);
    return index + 1;
}

std::vector<std::string> ConsistDocument::blocks(const std::span<const std::size_t> indices) const {
    std::vector<std::string> out;
    for (const auto index : indices) {
        const auto text = car_text(index);
        if (text.empty()) continue;
        out.push_back(utf16_ || ascii(text) ? std::string(text) : detail::cp1251_to_utf8(text));
    }
    return out;
}

std::size_t ConsistDocument::insert_blocks(std::size_t at, const std::span<const std::string> blocks) {
    at = (std::min)(at, spans_.size());
    if (!ok() || blocks.empty()) return at;
    for (const auto& block : blocks) need_unicode(block);
    // On lines of their own with the indent of the car beside them, or on its line.
    bool lines = true;
    std::string indent = "\t\t";
    if (!spans_.empty()) indent = indent_at(text_, spans_[(std::min)(at, spans_.size() - 1)].begin, lines);
    const std::string gap = lines ? newline_of(text_) + indent : " ";
    auto uid = free_uid();
    std::string all;
    for (const auto& block : blocks) all += (all.empty() ? "" : gap) + with_uid(block, uid++);
    if (spans_.empty()) {
        text_.insert(config_end_, gap + all);
    } else if (at < spans_.size()) {
        text_.insert(spans_[at].begin, all + gap);
    } else {
        text_.insert(spans_.back().end, gap + all);
    }
    scan();
    raise_next_uid(uid - 1);
    return at;
}

void ConsistDocument::remove(const std::size_t index) {
    remove(std::span(&index, 1));
}

void ConsistDocument::remove(const std::span<const std::size_t> indices) {
    std::vector<bool> goes(spans_.size(), false);
    bool any = false;
    for (const auto index : indices)
        if (index < goes.size()) goes[index] = any = true;
    if (!ok() || !any) return;
    // With a car goes the blank text that parted it from the car before it
    // (the first ones: from the car after them; every car: what stands before
    // them). What else stands between the cars stays.
    std::string out = text_.substr(0, spans_.front().begin);
    bool at_front = true; // no car yet, nor anything else after the head
    for (std::size_t i = 0; i < spans_.size(); ++i) {
        const auto between = i == 0 ? std::string() : text_.substr(spans_[i - 1].end, spans_[i].begin - spans_[i - 1].end);
        if (goes[i]) {
            if (!blank(between)) {
                out += between;
                at_front = false;
            }
            continue;
        }
        if (!at_front || !blank(between)) out += between;
        out += car_text(i);
        at_front = false;
    }
    if (at_front)
        while (!out.empty() && rts_space(out.back())) out.pop_back();
    text_ = out + text_.substr(spans_.back().end);
    scan();
}

void ConsistDocument::move(const std::size_t from, const std::size_t to) {
    if (!ok() || from >= spans_.size() || to >= spans_.size() || from == to) return;
    std::vector<std::size_t> order(spans_.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    order.erase(order.begin() + static_cast<std::ptrdiff_t>(from));
    order.insert(order.begin() + static_cast<std::ptrdiff_t>(to), from);
    reorder(order);
}

void ConsistDocument::reorder(const std::span<const std::size_t> order) {
    if (!ok() || order.size() != spans_.size() || spans_.empty()) return;
    std::vector<bool> seen(order.size(), false);
    for (const auto index : order) {
        if (index >= seen.size() || seen[index]) return;
        seen[index] = true;
    }
    // The cars' blocks change places; what stands between them stays.
    std::string out = text_.substr(0, spans_.front().begin);
    for (std::size_t i = 0; i < spans_.size(); ++i) {
        out += car_text(order[i]);
        const auto next = i + 1 < spans_.size() ? spans_[i + 1].begin : text_.size();
        out += text_.substr(spans_[i].end, next - spans_[i].end);
    }
    text_ = std::move(out);
    scan();
}

void ConsistDocument::set_flipped(const std::size_t index, const bool flipped) {
    if (!ok() || index >= spans_.size() || cars_[index].flipped == flipped) return;
    const auto lower = searched(text_);
    const std::string_view t = lower;
    const auto span = spans_[index];
    // The car's content, as scan() found it.
    const auto car = rts_find(t, cars_[index].engine ? "engine" : "wagon", {span.begin, span.end});
    if (!car) return;
    if (flipped) {
        std::size_t open = car->begin;
        while (open > span.begin && t[open - 1] != '(') --open;
        // Parted from what follows as the block's first thing is from its
        // bracket (RTS finds a word only after a blank).
        const bool tight = open == car->begin;
        const auto space = tight ? std::string(" ") : text_.substr(open, car->begin - open);
        text_.insert(car->begin, (tight ? " " : "") + std::string("Flip ( )") + space);
    } else {
        const auto flip = rts_find(t, "flip", *car);
        if (!flip) return;
        const auto extent = extent_of(t, *flip, 4, span.end);
        auto begin = extent.begin;
        while (begin > car->begin && rts_space(text_[begin - 1])) --begin;
        // The first thing in the block: the blank text after it goes instead.
        auto end = extent.end;
        if (begin == car->begin)
            while (end < car->end && rts_space(text_[end])) ++end;
        text_.erase(begin, end - begin);
    }
    scan();
}

void ConsistDocument::set_cold(const std::size_t index, const bool cold) {
    if (!ok() || index >= spans_.size() || !cars_[index].engine || settings(index).cold == cold) return;
    std::string block(car_text(index));
    CarBlock{block, true, {}}.put_or_take("Cold", cold, {});
    put_car_text(index, block);
}

void ConsistDocument::set_handbrake(const std::size_t index, const std::optional<float> percent) {
    if (!ok() || index >= spans_.size() || settings(index).handbrake == percent) return;
    std::string block(car_text(index));
    CarBlock{block, cars_[index].engine, {}}.put_or_take("HandbrakePercent", percent.has_value(), {number(percent.value_or(0.0f))});
    put_car_text(index, block);
}

void ConsistDocument::set_place_drag(const std::size_t index, const std::uint8_t chocks) {
    const auto value = static_cast<std::uint8_t>(chocks & 3u);
    if (!ok() || index >= spans_.size() || settings(index).place_drag == value) return;
    std::string block(car_text(index));
    CarBlock{block, cars_[index].engine, {}}.put_or_take("PlaceDrag", value != 0, {std::to_string(value)});
    put_car_text(index, block);
}

void ConsistDocument::set_shoes(const std::size_t index, std::array<BrakeShoe, 2> shoes) {
    if (shoes[1] == BrakeShoe::unknown) shoes[1] = shoes[0];
    if (!ok() || index >= spans_.size() || settings(index).shoes == shoes) return;
    std::string block(car_text(index));
    // A front one unknown: a word the game reads as no shoe, the car's own.
    std::vector<std::string> values{shoes[0] == BrakeShoe::unknown ? "own" : brake_shoe_name(shoes[0])};
    const CarBlock car{block, cars_[index].engine, {}};
    if (shoes[1] != shoes[0]) values.emplace_back(brake_shoe_name(shoes[1]));
    // The block whole: a second word left from before would be the rear's.
    const bool there = shoes[1] != BrakeShoe::unknown;
    if (const auto lower = searched(block); there && values.size() == 1)
        if (const auto within = car.content(lower); within && rts_find(lower, "ortsbrakeshoes", *within)) values.push_back(values.front());
    car.put_or_take("ORTSBrakeShoes", there, values);
    put_car_text(index, block);
}

std::size_t ConsistDocument::add_freight(const std::size_t index, const ConsistFreight& freight) {
    if (!ok() || index >= spans_.size()) return 0;
    for (const auto* text : {&freight.shape, &freight.cargo_type, &freight.cargo_object, &freight.service_object}) need_unicode(*text);
    std::string block(car_text(index));
    const auto lower = searched(block);
    if (const auto car = CarBlock{block, cars_[index].engine, {}}.car(lower)) add_block(block, *car, freight_block(freight, gap_in(block, *car)));
    const auto at = settings(index).freight.size();
    put_car_text(index, block);
    return at;
}

void ConsistDocument::set_freight(const std::size_t index, const std::size_t freight, const ConsistFreight& value) {
    if (!ok() || index >= spans_.size() || freight >= settings(index).freight.size()) return;
    for (const auto* text : {&value.shape, &value.cargo_type, &value.cargo_object, &value.service_object}) need_unicode(*text);
    const auto was = settings(index).freight[freight];
    std::string block(car_text(index));
    const CarBlock anim{block, cars_[index].engine, freight};
    const auto same = [](const std::string& a, const std::string& b) { return low(a) == low(b); };
    if (value.remove != was.remove) anim.put_or_take("FreightAnimRemove", value.remove, {});
    if (!same(value.shape, was.shape) || (value.shape_location != was.shape_location && !value.shape.empty()))
        anim.put_or_take("FreightAnimShape", !value.shape.empty(), shape_values(value));
    if (value.placed != was.placed || (value.placed && value.position != was.position))
        anim.put_or_take("FreightAnimPosition", value.placed, position_values(value));
    if (!same(value.cargo_type, was.cargo_type)) anim.put_or_take("FreightAnimCargoType", !value.cargo_type.empty(), {word(value.cargo_type)});
    if (!same(value.cargo_object, was.cargo_object)) anim.put_or_take("CargoObjectID", !value.cargo_object.empty(), {word(value.cargo_object)});
    if (!same(value.service_object, was.service_object))
        anim.put_or_take("ServiceObjectID", !value.service_object.empty(), {word(value.service_object)});
    if (value.mass != was.mass) anim.put_or_take("FreightAnimMass", value.mass != 0.0f, {mass_text(value.mass)});
    if (value.volume != was.volume) anim.put_or_take("FreightAnimVolume", value.volume != 0.0f, {number(value.volume)});
    if (value.area != was.area) anim.put_or_take("FreightAnimContainerID", value.area != 0, {std::to_string(value.area)});
    if (value.cargo_id != was.cargo_id) anim.put_or_take("FreightAnimCargoID", value.cargo_id != 0, {std::to_string(value.cargo_id)});
    put_car_text(index, block);
}

void ConsistDocument::remove_freight(const std::size_t index, const std::size_t freight) {
    if (!ok() || index >= spans_.size() || freight >= settings(index).freight.size()) return;
    std::string block(car_text(index));
    const auto lower = searched(block);
    const auto car = CarBlock{block, cars_[index].engine, {}}.car(lower);
    const auto anim = car ? CarBlock::freight_at(lower, *car, freight) : std::nullopt;
    if (!anim) return;
    erase_block(block, *car, extent_of(lower, *anim, 11, car->end));
    put_car_text(index, block);
}

} // namespace openrts::formats
