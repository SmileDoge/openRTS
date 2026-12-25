#pragma once

// The consist editor's catalogue as the Consist window shows it
// (docs/consist-editor.md, "The catalogue"): the search, the sections, and
// the cars as cards with their pictures from the side (the viewer makes
// them, Bridge::consist_car_picture; with none a card shows a plain car).
// Only the cards in view are laid out and ask for their pictures: a few
// thousand cars scroll as a few dozen. consist_catalog.hpp sorts and finds.

#include <openrts/core/vfs.hpp>
#include <openrts/editor/consist_catalog.hpp>
#include <openrts/editor/host.hpp>
#include <openrts/mcp/endpoint.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace openrts::editor {

class ConsistCatalogView {
public:
    struct Frame {
        const core::Vfs* vfs = nullptr;
        std::shared_ptr<const core::Vfs> held; // kept while the files are read in the background
        const std::vector<StockItem>* stock = nullptr; // list_stock's
        std::uint64_t listed = 0;                      // changes when `stock` is listed again
        const Bridge* bridge = nullptr;
        std::filesystem::path user_data; // the catalogue's and the taken cars' files go under it
    };
    struct Done {
        std::optional<StockItem> chosen; // the card chosen (stays chosen)
        std::optional<StockItem> add;    // double clicked: to the train's end
    };
    // The search, the sections and the cards, over the room there is less
    // `below`. Called after the section's title: the cars' count stands at
    // the right end of its row.
    Done pane(const Frame& frame, float below);
    // The width of a table's column that holds the pane with this many cards in a row.
    [[nodiscard]] static float width_for(int columns);
    // A car was taken into the consist: it goes among the latest.
    void took(const StockItem& item);
    // A card's car by its index among the catalogue's cards.
    [[nodiscard]] std::optional<StockItem> card(std::size_t index) const;

    void add_tools(mcp::Endpoint& endpoint);
    [[nodiscard]] std::string state_json() const;

private:
    void refresh(const Frame& frame);
    void find();

    StockCatalog catalog_;
    StockRecent recent_;
    const core::Vfs* listed_vfs_ = nullptr;
    std::uint64_t listed_ = ~std::uint64_t{0};
    bool recent_loaded_ = false;
    char search_[128]{};
    // -1: all; 0..5: a StockSection; 6: the cars taken lately.
    int section_ = -1;
    std::vector<std::size_t> found_;
    std::string found_key_;
    std::optional<std::size_t> chosen_; // a card's index
    bool show_chosen_ = false;          // scrolled to once
    std::optional<StockItem> take_next_; // taken through MCP: the next pane() gives it as a double click's
    int pictures_ready_ = 0, pictures_waiting_ = 0, pictures_failed_ = 0; // of the cards shown last frame
    int columns_ = 1;
};

} // namespace openrts::editor
