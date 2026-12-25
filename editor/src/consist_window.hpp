#pragma once

// The consist editor's window and MCP tools (docs/consist-editor.md, stage
// 1): the cars one can take with a search, the consist from the side (its
// cars to scale), its table, the totals and the problems; opening, a new
// one, saving; "Show on the track" (the game puts the consist down beside
// the Edit camera: Bridge::show_consist). consist.hpp holds what is worked
// out; the host (host.cpp) runs it.

#include <openrts/editor/consist.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/mcp/endpoint.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace openrts::project {
struct Project;
}

namespace openrts::editor {

struct ConsistFrame {
    const core::Vfs* vfs = nullptr; // the game's files (null before a route)
    std::shared_ptr<const core::Vfs> held; // kept while a tool reads them between frames
    const Bridge* bridge = nullptr;
    const project::Project* project = nullptr;
    std::filesystem::path installation; // never written into
    std::filesystem::path user_data;    // the preview's file goes under it
    UndoStack* undo = nullptr;
};

class ConsistWindow {
public:
    void update(const ConsistFrame& frame);
    void draw_window();
    void open_window() noexcept { window_open_ = true; }
    [[nodiscard]] bool window_open() const noexcept { return window_open_; }
    void add_tools(mcp::Endpoint& endpoint);

    [[nodiscard]] ConsistModel& model() noexcept { return model_; }
    // Where "Save as" offers to write: the project's Trains/CONSISTS, else
    // the user's Documents/openRTS/Consists.
    [[nodiscard]] std::filesystem::path default_folder() const;
    // The consist as it is now put on the track (or taken off); "" done.
    std::string show_on_track(bool show);
    [[nodiscard]] bool on_track() const noexcept { return on_track_; }
    // The state for MCP, a JSON object.
    [[nodiscard]] std::string state_json();

private:
    enum class Ask : std::uint8_t { none, make_new, open_game, open_file };
    void toolbar();
    void stock_pane(float height);
    void side_view(float height);
    void cars_table(float height);
    void totals_and_issues();
    void dialogs();
    void shortcuts();
    void ask(Ask what, std::string argument = {});
    void run_asked();
    void say(std::string text, bool error = false);
    std::string save_to(const std::filesystem::path& file);
    [[nodiscard]] const ConsistCarInfo& stock_info(const StockItem& item);

    ConsistFrame frame_;
    ConsistModel model_;
    bool window_open_ = false;
    // The cars and the consists there are (listed once per generation of
    // the game's files).
    std::vector<StockItem> stock_;
    std::vector<std::string> consists_;
    const core::Vfs* listed_vfs_ = nullptr;
    std::uint64_t listed_generation_ = ~std::uint64_t{0};
    std::map<std::string, ConsistCarInfo> stock_infos_;
    char search_[128]{};
    bool show_engines_ = true, show_wagons_ = true;
    std::vector<const StockItem*> found_;
    std::string found_key_;
    int stock_choice_ = -1;
    // Dialogs.
    Ask asked_ = Ask::none;
    std::string asked_argument_;
    bool confirm_open_ = false, open_open_ = false, save_open_ = false, new_open_ = false;
    char open_search_[128]{}, open_path_[512]{}, save_path_[512]{}, new_name_[128]{}, name_[128]{};
    std::uint64_t name_revision_ = ~std::uint64_t{0};
    int consist_choice_ = -1;
    std::size_t table_choice_ = ~std::size_t{0}; // the row the table last scrolled to
    std::string message_;
    bool message_error_ = false;
    // On the track.
    bool on_track_ = false;
    std::uint64_t shown_revision_ = ~std::uint64_t{0};
};

} // namespace openrts::editor
