#pragma once

// The consist editor's model (docs/consist-editor.md, stage 1): a consist
// open as a document (formats::ConsistDocument: the .con kept whole), what
// its cars' files say (their length, mass, axles, couplers, model), the
// totals, the checks, and its edits as steps of the editor's undo
// (UndoStack, the map editor's one stack). The cars one can take and the
// consists there are, listed from the game's files. No ImGui here: the
// window, MCP and the tests reach all of it.

#include <openrts/core/vfs.hpp>
#include <openrts/editor/undo.hpp>
#include <openrts/formats/consist_document.hpp>
#include <openrts/formats/rolling_stock.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace openrts::editor {

// A car of the game's files: TRAINS/TRAINSET/<folder>/<name>.eng or .wag.
struct StockItem {
    std::string folder;
    std::string name;
    bool engine = false;
    auto operator<=>(const StockItem&) const = default;
};
// Every car there is, by folder, then name.
[[nodiscard]] std::vector<StockItem> list_stock(const core::Vfs& vfs);
// Every consist there is (TRAINS/CONSISTS_RTS, TRAINS/CONSISTS and the
// folders in them): virtual paths.
[[nodiscard]] std::vector<std::string> list_consists(const core::Vfs& vfs);
// The items whose name or folder has every word of `search` (no case),
// locomotives and/or wagons; at most `limit`.
[[nodiscard]] std::vector<const StockItem*> find_stock(const std::vector<StockItem>& stock, std::string_view search, bool engines, bool wagons,
                                                       std::size_t limit);

// What a car's files say.
struct ConsistCarInfo {
    bool file_there = false;
    std::string error;      // its file not read: why
    std::string title;      // the file's Name, for people ("" none)
    formats::WagonKind kind = formats::WagonKind::unknown;
    bool has_engine = false;
    float length{}, mass{}; // m, kg
    int axles{};
    std::string shape;      // as its file names it ("" none)
    bool shape_there = false;
    // The couplers' types (formats::Coupling::type) at the car's own front
    // and rear ends.
    std::uint8_t coupler_front{}, coupler_rear{};
    [[nodiscard]] bool read() const noexcept { return file_there && error.empty(); }
};
[[nodiscard]] ConsistCarInfo car_info(const core::Vfs& vfs, std::string_view folder, std::string_view name, bool engine);

struct ConsistTotals {
    std::size_t cars = 0;
    std::size_t engines = 0;
    std::size_t unread = 0; // cars whose files are not read: not in the sums
    double length = 0.0;    // m
    double mass = 0.0;      // kg
    int axles = 0;
};

enum class ConsistIssueKind : std::uint8_t {
    empty,         // no cars
    no_engine,     // a warning
    unnamed,       // a car's block names no file
    no_file,       // the car's .wag / .eng is not there
    unreadable,    // it is there and cannot be read
    no_model,      // it names no shape
    model_missing, // the shape's file is not there
    couplers,      // different couplers at a joint (`car` and the next)
};
struct ConsistIssue {
    static constexpr std::size_t whole = ~std::size_t{0};
    ConsistIssueKind kind{};
    bool warning = false;
    std::size_t car = whole; // from 0; `whole`: the consist's
    std::string name;        // the car's "folder/file"
    std::string detail;      // the path missing, the reader's reason, the two couplers
};
// A problem in plain words, translated (ui::tr): one line.
[[nodiscard]] std::string consist_issue_text(const ConsistIssue& issue);
// A coupler type's name, translated.
[[nodiscard]] std::string coupler_name(std::uint8_t type);
// The problems of `cars` with what their files say (`infos`, by index).
[[nodiscard]] std::vector<ConsistIssue> check_consist(const std::vector<formats::ConsistCar>& cars, const std::vector<ConsistCarInfo>& infos);
[[nodiscard]] ConsistTotals consist_totals(const std::vector<formats::ConsistCar>& cars, const std::vector<ConsistCarInfo>& infos);

// A path inside `root` (or `root` itself); false for an empty root.
[[nodiscard]] bool path_inside(const std::filesystem::path& file, const std::filesystem::path& root);

class ConsistModel {
public:
    ConsistModel();
    ~ConsistModel();
    ConsistModel(const ConsistModel&) = delete;
    ConsistModel& operator=(const ConsistModel&) = delete;

    // The stack its steps go on (null: none kept), the game's files its
    // cars are read from (null: nothing is read), the installation it
    // never writes into.
    void set_undo(UndoStack* undo) noexcept { undo_ = undo; }
    void set_vfs(const core::Vfs* vfs);
    void set_installation(std::filesystem::path root) { installation_ = std::move(root); }

    // A consist open ("" done, else why not). The steps of the one open
    // before do nothing from now on.
    std::string make_new(std::string_view name);
    std::string open_file(const std::filesystem::path& file);
    // By RTS's lookup (a name) or a virtual path, from the game's files.
    std::string open_game(std::string_view name);
    std::string open_bytes(std::string_view bytes, std::string from);
    void close();
    [[nodiscard]] bool open() const noexcept { return document_.ok(); }

    // Written to `file` (its folders made). Refused inside the
    // installation. "" done.
    std::string save(const std::filesystem::path& file);
    // Where it was last saved or opened from on the disk (empty: new, or
    // from the game's files: `from` says which).
    [[nodiscard]] const std::filesystem::path& file() const noexcept { return file_; }
    [[nodiscard]] const std::string& from() const noexcept { return from_; }
    [[nodiscard]] bool unsaved() const { return open() && !(document_ == saved_); }
    // Its file may be written by "Save" as it is (it is no content's file).
    [[nodiscard]] bool own_file() const;

    [[nodiscard]] const formats::ConsistDocument& document() const noexcept { return document_; }
    [[nodiscard]] const std::vector<formats::ConsistCar>& cars() const noexcept { return document_.cars(); }

    // Edits, each one step of the undo; "" done, else why not.
    std::string add(std::size_t at, const StockItem& car, bool flipped = false);
    std::string remove(std::size_t index);
    std::string move(std::size_t from, std::size_t to);
    std::string flip(std::size_t index);
    std::string duplicate(std::size_t index);
    std::string rename(std::string_view name);

    // What the cars' files say, the totals, the problems: as of now.
    [[nodiscard]] const std::vector<ConsistCarInfo>& infos();
    [[nodiscard]] ConsistTotals totals();
    [[nodiscard]] const std::vector<ConsistIssue>& issues();
    // Grows whenever the consist shown changes (an edit, an undo, another
    // one opened).
    [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
    // The car the window has chosen (kept in range).
    [[nodiscard]] std::size_t chosen() const noexcept { return chosen_; }
    void choose(std::size_t index) noexcept;

private:
    template <typename Edit> std::string step(const char* name, std::size_t chosen_after, Edit&& edit);
    void set_document(formats::ConsistDocument document, std::size_t chosen);
    void refresh();
    void opened(formats::ConsistDocument document, std::filesystem::path file, std::string from);

    UndoStack* undo_ = nullptr;
    const core::Vfs* vfs_ = nullptr;
    std::filesystem::path installation_;
    formats::ConsistDocument document_, saved_;
    std::filesystem::path file_;
    std::string from_;
    std::size_t chosen_ = 0;
    std::uint64_t revision_ = 0;
    // The steps on the stack reach the model through this; a new consist
    // gets a new one, so the old one's steps find theirs gone.
    struct Session;
    std::shared_ptr<Session> session_;
    // What the files say, by "folder/name.ext" (read once per generation
    // of the game's files).
    std::map<std::string, ConsistCarInfo> cache_;
    std::uint64_t cache_generation_ = ~std::uint64_t{0};
    std::vector<ConsistCarInfo> infos_;
    std::vector<ConsistIssue> issues_;
    std::uint64_t refreshed_ = ~std::uint64_t{0};
};

} // namespace openrts::editor
