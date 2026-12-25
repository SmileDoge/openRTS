#pragma once

// A consist (.con) kept whole for the consist editor (docs/consist-editor.md):
// the file's text as it was read, its cars found in it as RTS finds them
// (parse_consist: the words `engine` and `wagon` before a bracket inside
// TrainCfg, comments left out). An edit changes only the text of the car it
// is about: a car added, removed, moved or turned leaves every other
// character where it was, so blocks the editor does not understand
// (Serial, comments, another tool's blocks, anything inside a car's block)
// are written back as they were read. Unchanged, bytes() is the file byte
// for byte.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace openrts::formats {

// One car as the editor shows it (the rest of its block stays text).
struct ConsistCar {
    bool engine = false;
    std::string name;   // file stem; empty: the block names no file
    std::string folder; // TRAINSET subfolder
    bool flipped = false;
    std::uint32_t uid{};
    bool operator==(const ConsistCar&) const = default;
};

class ConsistDocument {
public:
    // An empty document: not ok() until parsed or made.
    ConsistDocument() = default;
    // A file's bytes (UTF-16LE with a byte order mark, or 8-bit text). Not
    // ok(): why (error()); such a document refuses every edit.
    [[nodiscard]] static ConsistDocument parse(std::string_view bytes);
    // A new consist with no cars, as RTS's tools write one (UTF-16LE).
    [[nodiscard]] static ConsistDocument make(std::string_view name);

    [[nodiscard]] bool ok() const noexcept { return error_.empty(); }
    [[nodiscard]] const std::string& error() const noexcept { return error_; }

    // The file: the text in the encoding it was read in.
    [[nodiscard]] std::string bytes() const;
    // The text as UTF-8 (an 8-bit file's bytes as they are).
    [[nodiscard]] const std::string& text() const noexcept { return text_; }

    // TrainCfg's first word.
    [[nodiscard]] std::string name() const;
    void set_name(std::string_view name);

    // Front to back.
    [[nodiscard]] const std::vector<ConsistCar>& cars() const noexcept { return cars_; }
    // A car's block as it is written (its keyword to its closing bracket).
    [[nodiscard]] std::string_view car_text(std::size_t index) const;

    // A new car before car `at` (at the end when `at` is past the last);
    // its UiD the largest there plus one, NextWagonUID raised over it when
    // the file has one. Returns its index.
    std::size_t insert(std::size_t at, bool engine, std::string_view name, std::string_view folder, bool flipped = false);
    // Car `index` once more right behind it, everything in its block kept,
    // with a UiD of its own. Returns the copy's index.
    std::size_t duplicate(std::size_t index);
    void remove(std::size_t index);
    // Car `from` taken out and put so that it is car `to`.
    void move(std::size_t from, std::size_t to);
    void set_flipped(std::size_t index, bool flipped);

    // The same text in the same encoding.
    bool operator==(const ConsistDocument& other) const noexcept {
        return text_ == other.text_ && utf16_ == other.utf16_ && error_ == other.error_;
    }

private:
    struct Span {
        std::size_t begin{}, end{}; // the car's block in text_
    };
    void scan();
    void raise_next_uid(std::uint32_t uid);
    void need_unicode(std::string_view added);
    [[nodiscard]] std::uint32_t free_uid() const;

    std::string text_;
    bool utf16_ = true;
    std::string error_ = "no consist";
    std::vector<Span> spans_;
    std::vector<ConsistCar> cars_;
    // TrainCfg's content in text_.
    std::size_t config_begin_{}, config_end_{};
};

} // namespace openrts::formats
