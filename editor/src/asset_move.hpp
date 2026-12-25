#pragma once

// Moving and renaming the project's files in the editor (docs/editor.md,
// "Moving assets"): the change worked out on a thread of its own
// (project/move.hpp), shown whole before anything is written, done with
// the scenes and the ground the editor holds, one step of the undo. The
// Assets window's menu opens its dialog, MCP's asset_move does the same.

#include "asset_links.hpp"

#include <openrts/project/move.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace openrts::editor {

class TerrainTools;
class TrackTools;

class AssetMoves {
public:
    struct Frame {
        ProjectWork* work = nullptr;
        World* world = nullptr;
        TerrainTools* terrain = nullptr;
        TrackTools* track = nullptr;
        AssetLinks* links = nullptr;
        std::shared_ptr<const core::Vfs> vfs;
    };
    struct Request {
        std::vector<project::FileMove> moves; // files, or a whole folder
        bool files_there = false;             // moved by hand: the references alone
        bool operator==(const Request&) const = default;
    };
    // The change with what the editor holds and has not saved.
    struct Preview {
        project::MovePlan plan;
        std::vector<std::pair<std::string, std::size_t>> unsaved; // file: references rewritten in memory
    };

    ~AssetMoves();

    // Once a frame, after the links'.
    void update(const Frame& frame);
    // The dialog, for a file or a folder of Content.
    void ask(const std::string& path, bool folder);
    void draw();

    // The change worked out: `then` some frames later.
    void plan(Request request, std::function<void(Preview)> then);
    // Done, when it is still what `shown` says: false with `error`; the
    // files changed since then: `error` says so, `now` the change as it is.
    bool apply(const Request& request, const project::MovePlan& shown, std::string& error, std::optional<project::MovePlan>* now = nullptr);

    // A file moved outside the editor (in Explorer): references still name
    // it, and files with its bytes are elsewhere. An offer: nothing changes
    // till it is agreed to.
    struct Offer {
        std::string from;
        std::vector<std::string> to; // several: the person says which
        std::size_t references = 0, left = 0;
        int chosen = -1; // in `to`; -1: left as it is
    };
    [[nodiscard]] const std::vector<Offer>& offers() const noexcept { return offers_; }
    // Their dialog.
    void show_offers() { offers_open_ = offers_begin_ = !offers_.empty(); }

    // Grows when files moved (the window lists them again).
    [[nodiscard]] std::uint64_t version() const noexcept { return version_; }
    // The file to show after that ("" none), once.
    [[nodiscard]] std::string take_shown() { return std::exchange(shown_, {}); }

    // The change for MCP's answers.
    [[nodiscard]] static core::json5::Value json_of(const Preview& preview);
    // asset_move, assets_moved_outside.
    void add_tools(mcp::Endpoint& endpoint);

private:
    // The names as they were written in memory: a step taken back returns
    // them to the letter. By the file, the object, where it is looked for,
    // the name now.
    using Written = std::map<std::tuple<std::string, std::uint64_t, int, std::string>, std::string>;
    struct Step {
        std::filesystem::path root; // the project's
        project::MovePlan done;
        Written written;
    };
    struct Job {
        Request request;
        std::function<void(Preview)> then;
    };
    struct Dialog {
        std::string path;
        bool folder = false;
        bool open = false, begin = false;
        std::string text;   // the new name typed
        std::string asked;  // what was asked to be worked out
        double typed_at = 0.0;
        std::optional<Preview> preview;
        Request request;    // the preview's
        std::string error;  // of doing it
    };

    [[nodiscard]] project::MoveOptions options() const;
    [[nodiscard]] std::string why_busy() const;
    [[nodiscard]] Preview with_unsaved(project::MovePlan plan) const;
    // What the editor holds in memory given its new names.
    [[nodiscard]] Written carry(const project::MovePlan& plan, const Written& before);
    void after(const project::MovePlan& plan);
    bool take_back(Step& step);
    void preview_ui(const Preview& preview);
    void look_for_offers();
    void draw_offers();

    Frame frame_;
    std::deque<Job> jobs_;
    bool job_waits_ = false; // for the links
    std::jthread thread_;
    std::atomic<bool> done_{false};
    project::MovePlan finished_;
    std::optional<Job> running_;
    Dialog dialog_;
    std::vector<Offer> offers_;
    std::uint64_t offers_of_ = 0; // the build they are of
    bool offers_open_ = false, offers_begin_ = false;
    Request offers_request_;      // what their preview is of
    std::optional<Preview> offers_preview_;
    std::string offers_error_;
    std::uint64_t version_ = 0;
    std::string shown_;
    // The game keeps its placements till these are built.
    std::vector<core::VirtualPath> awaited_;
    double held_since_ = 0.0;
};

} // namespace openrts::editor
