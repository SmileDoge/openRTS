#include <openrts/formats/consist_document.hpp>

#include <openrts/formats/rolling_stock.hpp>

#include <algorithm>
#include <cctype>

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

} // namespace

void ConsistDocument::scan() {
    spans_.clear();
    cars_.clear();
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
        // Its values as the game reads them.
        const auto read = parse_consist("TrainCfg ( x " + text_.substr(extent.begin, extent.end - extent.begin) + " )");
        if (!read.entries.empty()) {
            const auto& entry = read.entries.front();
            car.name = entry.name;
            car.folder = entry.folder;
            car.flipped = entry.flipped;
            car.uid = entry.uid;
        }
        car.flipped = rts_find(t, "flip", block).has_value();
        cars_.push_back(std::move(car));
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
        const auto close = text_.find('"', at + 1);
        if (close == std::string::npos) return;
        text_.replace(at, close + 1 - at, title);
    } else if (this->name().empty()) {
        text_.insert(at, title + (at < config_end_ ? " " : ""));
    } else {
        auto end = at;
        while (end < text_.size() && !rts_space(text_[end]) && text_[end] != '(' && text_[end] != ')') ++end;
        text_.replace(at, end - at, title);
    }
    scan();
}

std::string_view ConsistDocument::car_text(const std::size_t index) const {
    if (index >= spans_.size()) return {};
    return std::string_view(text_).substr(spans_[index].begin, spans_[index].end - spans_[index].begin);
}

// An 8-bit file given text outside ASCII: UTF-16LE from now on (its own
// high bytes read as cp1251, RTS content's code page).
void ConsistDocument::need_unicode(const std::string_view added) {
    if (utf16_ || ascii(added)) return;
    if (!ascii(text_)) text_ = detail::cp1251_to_utf8(text_);
    utf16_ = true;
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
    std::string piece(car_text(index));
    {
        const auto lower = searched(piece);
        const auto number = std::to_string(uid);
        if (const auto found = rts_find(lower, "uid"); found && !found->empty()) {
            piece.replace(found->begin, found->end - found->begin, number);
        } else if (piece.ends_with(')')) {
            piece.insert(piece.size() - 1, " UiD ( " + number + " ) ");
        }
    }
    bool lines = true;
    const auto indent = indent_at(text_, spans_[index].begin, lines);
    const std::string newline = text_.find('\n') != std::string::npos && text_.find("\r\n") == std::string::npos ? "\n" : "\r\n";
    text_.insert(spans_[index].end, (lines ? newline + indent : std::string(" ")) + piece);
    scan();
    raise_next_uid(uid);
    return index + 1;
}

void ConsistDocument::remove(const std::size_t index) {
    if (!ok() || index >= spans_.size()) return;
    auto begin = spans_[index].begin;
    auto end = spans_[index].end;
    // With it goes the blank text that parted it from the car before it (the
    // first car: from the car after it; the only one: what stands before it).
    if (index > 0) {
        const auto before = spans_[index - 1].end;
        if (blank(std::string_view(text_).substr(before, begin - before))) begin = before;
    } else if (spans_.size() > 1) {
        const auto after = spans_[1].begin;
        if (blank(std::string_view(text_).substr(end, after - end))) end = after;
    } else {
        while (begin > 0 && rts_space(text_[begin - 1])) --begin;
    }
    text_.erase(begin, end - begin);
    scan();
}

void ConsistDocument::move(const std::size_t from, const std::size_t to) {
    if (!ok() || from >= spans_.size() || to >= spans_.size() || from == to) return;
    // The cars' blocks change places; what stands between them stays.
    std::vector<std::string> pieces;
    pieces.reserve(spans_.size());
    for (std::size_t i = 0; i < spans_.size(); ++i) pieces.emplace_back(car_text(i));
    auto moved = std::move(pieces[from]);
    pieces.erase(pieces.begin() + static_cast<std::ptrdiff_t>(from));
    pieces.insert(pieces.begin() + static_cast<std::ptrdiff_t>(to), std::move(moved));
    std::string out = text_.substr(0, spans_.front().begin);
    for (std::size_t i = 0; i < spans_.size(); ++i) {
        out += pieces[i];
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

} // namespace openrts::formats
