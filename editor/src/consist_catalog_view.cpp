#include "consist_catalog_view.hpp"

#include "consist_window.hpp"

#include <openrts/core/json5.hpp>
#include <openrts/ui/layout.hpp>
#include <openrts/ui/look.hpp>
#include <openrts/ui/text.hpp>

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

namespace openrts::editor {

using ui::tr;
using ui::trf;
namespace json5 = core::json5;
namespace look = ui::look;

namespace {

constexpr int recent_section = static_cast<int>(stock_section_count);
// A card's picture: the viewer's sides (consist_pictures.hpp).
constexpr float picture_sides = 108.0f / 320.0f;
// A card's least width and the room between cards, font heights.
constexpr float card_least_em = 10.5f, card_gap_em = 0.5f;

[[nodiscard]] ImVec4 mix(const ImVec4& a, const ImVec4& b, const float t) {
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t};
}

struct Chip {
    const char* label;
    const char* name; // for MCP
    int section;
};
constexpr Chip chips[] = {{"All##stock", "all", -1},          {"Electric##stock", "electric", 0}, {"Diesel##stock", "diesel", 1},
                          {"Steam##stock", "steam", 2},       {"Passenger##stock", "passenger", 3}, {"Freight##stock", "freight", 4},
                          {"Other##stock", "other", 5},       {"Recent##stock", "recent", recent_section}};
// A card's kind in a word (by StockSection), where its file has no name for people.
constexpr const char* kinds[stock_section_count] = {"electric", "diesel", "steam", "passenger", "freight", "other"};

// A text cut to a width, its end marked: the longest start of it that fits.
std::string fitted(const std::string& text, const float width) {
    if (ImGui::CalcTextSize(text.c_str()).x <= width) return text;
    const char* dots = "\xE2\x80\xA6"; // ...
    const float room = width - ImGui::CalcTextSize(dots).x;
    std::size_t low = 0, high = text.size();
    while (low < high) {
        std::size_t middle = (low + high + 1) / 2;
        // Not inside a UTF-8 sequence.
        while (middle > low && middle < text.size() && (static_cast<unsigned char>(text[middle]) & 0xC0) == 0x80) --middle;
        if (middle == low) break;
        if (ImGui::CalcTextSize(text.c_str(), text.c_str() + middle).x <= room) low = middle;
        else high = middle - 1;
    }
    while (low > 0 && low < text.size() && (static_cast<unsigned char>(text[low]) & 0xC0) == 0x80) --low;
    return text.substr(0, low) + dots;
}

// A car with no picture (yet): its even shape on two bogies.
void plain_car(ImDrawList* draw, const ImVec2 a, const ImVec2 b, const ImU32 colour) {
    const float w = b.x - a.x, h = b.y - a.y;
    const float left = a.x + w * 0.09f, right = b.x - w * 0.09f;
    const float top = a.y + h * 0.26f, floor = a.y + h * 0.70f, rail = a.y + h * 0.84f;
    draw->AddRectFilled({left, top}, {right, floor}, colour, h * 0.07f);
    const float bogie = w * 0.13f;
    for (const float at : {left + w * 0.06f, right - w * 0.06f - bogie}) draw->AddRectFilled({at, floor + look::px(1.0f)}, {at + bogie, rail}, colour, h * 0.04f);
}

} // namespace

void ConsistCatalogView::refresh(const Frame& frame) {
    if (!recent_loaded_ && !frame.user_data.empty()) {
        recent_.load(frame.user_data / "consist_recent.txt");
        recent_loaded_ = true;
    }
    if (!frame.vfs || !frame.stock) return;
    if (listed_vfs_ == frame.vfs && listed_ == frame.listed) {
        catalog_.poll();
        return;
    }
    listed_vfs_ = frame.vfs;
    listed_ = frame.listed;
    // The chosen card stays chosen while its car is there.
    const auto chosen = chosen_ && *chosen_ < catalog_.cards().size() ? std::optional{catalog_.cards()[*chosen_].item} : std::nullopt;
    const auto cache = frame.user_data.empty() ? std::filesystem::path{} : frame.user_data / "consist_catalogue.txt";
    if (frame.held) {
        catalog_.set(frame.held, *frame.stock, cache);
    } else {
        // No one keeps the files between frames: read now.
        catalog_.set(std::shared_ptr<const core::Vfs>(std::shared_ptr<void>{}, frame.vfs), *frame.stock, cache);
        catalog_.wait();
    }
    chosen_ = chosen ? catalog_.index_of(*chosen) : std::nullopt;
}

void ConsistCatalogView::find() {
    const auto key = std::string(search_) + "|" + std::to_string(section_) + "|" + std::to_string(catalog_.revision()) + "|" + std::to_string(recent_.revision());
    if (key == found_key_) return;
    found_key_ = key;
    constexpr std::size_t all = ~std::size_t{0};
    if (section_ != recent_section) {
        found_ = catalog_.find({.search = search_, .section = section_ >= 0 ? std::optional{static_cast<StockSection>(section_)} : std::nullopt}, all);
        return;
    }
    // The cars taken lately, the latest first; of them, those the words leave.
    const auto left = catalog_.find({.search = search_}, all);
    found_.clear();
    for (const auto& item : recent_.items()) {
        const auto index = catalog_.index_of(item);
        if (index && std::binary_search(left.begin(), left.end(), *index)) found_.push_back(*index);
    }
}

void ConsistCatalogView::took(const StockItem& item) {
    recent_.add(item);
}

std::optional<StockItem> ConsistCatalogView::card(const std::size_t index) const {
    return index < catalog_.cards().size() ? std::optional{catalog_.cards()[index].item} : std::nullopt;
}

float ConsistCatalogView::width_for(const int columns) {
    const float em = ImGui::GetFontSize();
    const auto& style = ImGui::GetStyle();
    // The cards and the room between them; round them the cards' child
    // (its padding, its scroll bar) and the column's own padding.
    const float cards = static_cast<float>(columns) * em * card_least_em + static_cast<float>(columns - 1) * std::floor(em * card_gap_em);
    return std::ceil(cards + 2.0f * style.WindowPadding.x + style.ScrollbarSize + 2.0f * style.CellPadding.x + look::px(2.0f));
}

ConsistCatalogView::Done ConsistCatalogView::pane(const Frame& frame, const float below) {
    Done done;
    refresh(frame);
    const float em = ImGui::GetFontSize();
    const auto& cards = catalog_.cards();
    // The row of the section's title before the pane: how many cars are
    // shown stands at its right end (once they are found, below).
    const ImVec2 title_min = ImGui::GetItemRectMin(), title_max = ImGui::GetItemRectMax();
    const float title_right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

    // What is searched is said in the field.
    ImGui::SetNextItemWidth(-FLT_MIN);
    look::search_field("##stock_search", tr("Search (a name, a folder, a title)"), search_, sizeof search_);

    // The sections: one is on. Lower than a button and round at its ends:
    // what filters, not what does.
    const auto counts = catalog_.counts();
    {
        const float lift = look::px(2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {look::px(9.0f), lift});
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, (em + lift * 2.0f) * 0.5f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {look::px(5.0f), look::px(5.0f)});
        bool first = true;
        for (const auto& chip : chips) {
            const char* label = tr(chip.label);
            const bool on = section_ == chip.section;
            // A section with no cars (once all are read) cannot be chosen.
            const bool none = !catalog_.reading() && ((chip.section >= 0 && chip.section < recent_section && counts[static_cast<std::size_t>(chip.section)] == 0) ||
                                                     (chip.section == recent_section && recent_.items().empty()));
            const look::ButtonLook how{.selected = on, .enabled = on || !none};
            if (!first) ui::same_line_if_fits(look::button_width(look::Icon::none, label, how));
            first = false;
            if (look::button(look::Icon::none, label, how)) section_ = chip.section;
        }
        ImGui::PopStyleVar(4);
    }

    find();
    // How many are shown: at the right end of the title's row where it has
    // the room, else a line of its own.
    {
        const look::FontScope small(look::Font::caption);
        std::string line;
        if (!frame.vfs) line = tr("The game's files are not read yet.");
        else if (catalog_.reading()) line = trf("Reading the cars' files: %zu of %zu", catalog_.known(), cards.size());
        else line = trf("%zu of %zu", found_.size(), cards.size());
        const float width = ImGui::CalcTextSize(line.c_str()).x;
        if (title_max.x > title_min.x && title_right - title_max.x >= width + em * 1.25f) {
            auto* draw = ImGui::GetWindowDrawList();
            // The title's rule ends before it.
            draw->AddRectFilled({title_right - width - look::px(8.0f), title_min.y}, {title_right, title_max.y}, ImGui::GetColorU32(ImGuiCol_WindowBg));
            draw->AddText({title_right - width, title_max.y - ImGui::GetFontSize() - look::px(1.0f)}, look::u32(look::colour::text_dim), line.c_str());
        } else {
            look::hint(line.c_str());
        }
    }

    const float grid_height = (std::max)(ImGui::GetContentRegionAvail().y - below, em * 7.0f);
    pictures_ready_ = pictures_waiting_ = pictures_failed_ = 0;
    // The cards lie in a well deeper than the window. Its scroll bar always:
    // the cards do not go from two in a row to one when it comes.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, look::colour::base);
    ImGui::PushStyleColor(ImGuiCol_Border, look::colour::border_soft);
    const bool well = ImGui::BeginChild("##stock_cards", {0.0f, grid_height}, ImGuiChildFlags_Borders, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    ImGui::PopStyleColor(2);
    if (well) {
        const float room = ImGui::GetContentRegionAvail().x;
        const float gap = std::floor(em * card_gap_em);
        const float least = em * card_least_em;
        const int columns = (std::max)(1, static_cast<int>((room + gap) / (least + gap)));
        columns_ = columns;
        const float card_w = std::floor((room - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns));
        // A card: its picture on a stage across its top, under it the car's
        // name and a dim line (picture_card's make, a car's sides).
        ImFont* bold = look::font(look::Font::bold);
        ImFont* caption = look::font(look::Font::caption);
        const float pad = look::px(8.0f), stage_pad = look::px(5.0f);
        const float picture_w = card_w - 2.0f * stage_pad, picture_h = std::floor(picture_w * picture_sides);
        const float stage_h = picture_h + 2.0f * stage_pad;
        const float card_h = stage_h + look::px(6.0f) + bold->FontSize + look::px(2.0f) + caption->FontSize + look::px(7.0f);
        const float pitch = card_h + gap;
        const int rows = static_cast<int>((found_.size() + static_cast<std::size_t>(columns) - 1) / static_cast<std::size_t>(columns));
        if (found_.empty() && frame.vfs && !catalog_.reading()) {
            if (section_ == recent_section && recent_.items().empty()) look::empty_state(look::Icon::clock, tr("Nothing taken yet."), nullptr);
            else look::empty_state(look::Icon::search, tr("Nothing found."), nullptr);
        }
        if (std::exchange(show_chosen_, false) && chosen_) {
            if (const auto it = std::find(found_.begin(), found_.end(), *chosen_); it != found_.end()) {
                const auto row = static_cast<float>((it - found_.begin()) / columns);
                ImGui::SetScrollY((std::max)(0.0f, row * pitch - grid_height * 0.3f));
            }
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        auto* draw = ImGui::GetWindowDrawList();
        const float rounding = look::px(6.0f);
        const ImU32 dim = look::u32(look::colour::text_dim);
        const ImU32 plain = look::u32(look::colour::text_faint, 0.45f);
        const ImU32 text_colour = look::u32(look::colour::text);
        const ImU32 engine_colour = look::u32(look::colour::accent_text); // a locomotive's name, as in the table
        const ImU32 ground = look::u32(look::colour::raised), ground_hovered = look::u32(mix(look::colour::raised, look::colour::field, 0.8f));
        const ImU32 ground_chosen = look::u32(mix(look::colour::raised, look::colour::accent_soft, 0.75f));
        const ImU32 stage = look::u32(mix(look::colour::base, look::colour::panel, 0.5f));
        const ImU32 rim = look::u32(look::colour::border), rim_hovered = look::u32(look::colour::rim), rim_chosen = look::u32(look::colour::accent);
        ImGuiListClipper clipper;
        clipper.Begin(rows, pitch);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                for (int column = 0; column < columns; ++column) {
                    const auto slot = static_cast<std::size_t>(row) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(column);
                    if (slot >= found_.size()) break;
                    const std::size_t index = found_[slot];
                    const auto& card = cards[index];
                    const ImVec2 a{origin.x + static_cast<float>(column) * (card_w + gap), origin.y + static_cast<float>(row) * pitch};
                    const ImVec2 b{a.x + card_w, a.y + card_h};
                    ImGui::SetCursorScreenPos(a);
                    ImGui::PushID(static_cast<int>(index));
                    ImGui::InvisibleButton("##card", {card_w, card_h});
                    const bool hovered = ImGui::IsItemHovered();
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) chosen_ = index;
                    if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) done.add = card.item;
                    // Dragged: onto the train's picture, into its table, onto the train on the track.
                    if (ImGui::IsItemActive()) stock_drag_source(stock_card_path(card.item));
                    const bool selected = chosen_ == index;
                    draw->AddRectFilled(a, b, selected ? ground_chosen : hovered ? ground_hovered : ground, rounding);
                    draw->AddRectFilled(a, {b.x, a.y + stage_h}, stage, rounding, ImDrawFlags_RoundCornersTop);
                    draw->AddRect(a, b, selected ? rim_chosen : hovered ? rim_hovered : rim, rounding, 0, selected ? look::px(1.5f) : 1.0f);
                    // Its picture; till there is one, a plain car.
                    const ImVec2 p0{a.x + stage_pad, a.y + stage_pad}, p1{p0.x + picture_w, p0.y + picture_h};
                    CarPicture picture;
                    if (frame.bridge && frame.bridge->consist_car_picture) picture = frame.bridge->consist_car_picture(card.item.folder, card.item.name, card.item.engine);
                    else picture.state = CarPicture::State::failed;
                    if (picture.state == CarPicture::State::ready && picture.texture) {
                        draw->AddImage(picture.texture, p0, p1);
                        ++pictures_ready_;
                    } else {
                        plain_car(draw, p0, p1, plain);
                        if (picture.state == CarPicture::State::failed) {
                            ++pictures_failed_;
                            if (frame.bridge && frame.bridge->consist_car_picture) {
                                const char* none = tr("no model");
                                const auto size = ImGui::CalcTextSize(none);
                                if (size.x < picture_w) draw->AddText({std::floor((p0.x + p1.x - size.x) * 0.5f), std::floor((p0.y + p1.y - size.y) * 0.5f)}, dim, none);
                            }
                        } else {
                            ++pictures_waiting_;
                        }
                    }
                    // Its file's name; under it its name for people (else its kind) and its length.
                    const float text_x = a.x + pad, text_w = card_w - 2.0f * pad;
                    float y = a.y + stage_h + look::px(6.0f);
                    ImGui::PushFont(bold);
                    draw->AddText({text_x, y}, card.item.engine ? engine_colour : text_colour, fitted(card.item.name, text_w).c_str());
                    ImGui::PopFont();
                    y += bold->FontSize + look::px(2.0f);
                    ImGui::PushFont(caption);
                    float second_w = text_w;
                    if (card.read && card.length > 0.5f) {
                        const auto length = trf("%.1f m", static_cast<double>(card.length));
                        const float w = ImGui::CalcTextSize(length.c_str()).x;
                        if (w + em * 3.0f < text_w) {
                            draw->AddText({text_x + text_w - w, y}, dim, length.c_str());
                            second_w -= w + em * 0.5f;
                        }
                    }
                    const bool titled = !card.title.empty() && card.title != card.item.name;
                    const std::string second = titled ? card.title : card.read ? std::string(tr(kinds[static_cast<std::size_t>(card.section)])) : card.item.folder;
                    draw->AddText({text_x, y}, dim, fitted(second, second_w).c_str());
                    ImGui::PopFont();
                    ImGui::PopID();
                }
            }
        }
    }
    ImGui::EndChild();
    if (chosen_ && *chosen_ < cards.size()) done.chosen = cards[*chosen_].item;
    if (take_next_) done.add = std::exchange(take_next_, std::nullopt);
    return done;
}

std::string ConsistCatalogView::state_json() const {
    auto state = mcp::object_value();
    const auto& cards = catalog_.cards();
    mcp::set_member(state, "cars", mcp::number_value(static_cast<double>(cards.size())));
    mcp::set_member(state, "known", mcp::number_value(static_cast<double>(catalog_.known())));
    mcp::set_member(state, "reading", mcp::boolean_value(catalog_.reading()));
    mcp::set_member(state, "from_cache", mcp::number_value(static_cast<double>(catalog_.from_cache())));
    auto sections = mcp::object_value();
    const auto counts = catalog_.counts();
    for (std::size_t i = 0; i < stock_section_count; ++i)
        mcp::set_member(sections, stock_section_name(static_cast<StockSection>(i)), mcp::number_value(static_cast<double>(counts[i])));
    mcp::set_member(state, "sections", std::move(sections));
    for (const auto& chip : chips)
        if (chip.section == section_) mcp::set_member(state, "section", mcp::string_value(chip.name));
    mcp::set_member(state, "search", mcp::string_value(search_));
    mcp::set_member(state, "found", mcp::number_value(static_cast<double>(found_.size())));
    auto first = mcp::array_value();
    for (std::size_t i = 0; i < found_.size() && i < 12; ++i) {
        const auto& card = cards[found_[i]];
        first.items.push_back(mcp::object_value({{"car", mcp::string_value(card.item.name)},
                                                 {"folder", mcp::string_value(card.item.folder)},
                                                 {"engine", mcp::boolean_value(card.item.engine)},
                                                 {"section", mcp::string_value(stock_section_name(card.section))},
                                                 {"title", mcp::string_value(card.title)},
                                                 {"length", mcp::number_value(card.length)}}));
    }
    mcp::set_member(state, "first", std::move(first));
    if (chosen_ && *chosen_ < cards.size())
        mcp::set_member(state, "chosen", mcp::object_value({{"car", mcp::string_value(cards[*chosen_].item.name)}, {"folder", mcp::string_value(cards[*chosen_].item.folder)}}));
    auto recent = mcp::array_value();
    for (const auto& item : recent_.items()) recent.items.push_back(mcp::string_value(item.folder + "/" + item.name));
    mcp::set_member(state, "recent", std::move(recent));
    mcp::set_member(state, "columns", mcp::number_value(columns_));
    mcp::set_member(state, "pictures", mcp::object_value({{"ready", mcp::number_value(pictures_ready_)},
                                                          {"waiting", mcp::number_value(pictures_waiting_)},
                                                          {"failed", mcp::number_value(pictures_failed_)}}));
    return json5::write(state, {.strict = true});
}

void ConsistCatalogView::add_tools(mcp::Endpoint& endpoint) {
    using mcp::object_schema;
    using mcp::typed_schema;
    endpoint.add_tool({
        .name = "consist_catalog",
        .title = "The consist editor's catalogue of cars",
        .description = "The catalogue of cars in the consist editor's window (docs/consist-editor.md, \"The catalogue\"): how many cars there are and how "
                       "many of their files are read (reading: still at it; from_cache: taken from the file kept since the last start), the sections' "
                       "counts (electric, diesel, steam: engines by their type; passenger, freight: wagons by theirs; other), the section shown, the "
                       "search's words, how many cards they leave and the first of them, the card chosen, the cars taken lately, and the pictures of "
                       "the cards in view (ready, waiting, failed). Sets what is given: section (all, electric, diesel, steam, passenger, freight, "
                       "other, recent), search (words: each in a car's file name, folder or title), choose (a card among those found, from 0: "
                       "chosen and scrolled to). consist_cars lists the cars as before; consist_edit adds one.",
        .input_schema = object_schema({{"section", typed_schema("string", "all, electric, diesel, steam, passenger, freight, other or recent.")},
                                       {"search", typed_schema("string", "Words to find cars by.")},
                                       {"choose", typed_schema("integer", "A card among those found, from 0.")}}),
        .changes = false,
        .call =
            [this](const json5::Value& args, const mcp::Reply& reply) {
                if (const auto* section = args.find("section"); section && section->is_string()) {
                    bool known = false;
                    for (const auto& chip : chips) {
                        if (section->string != chip.name) continue;
                        section_ = chip.section;
                        known = true;
                    }
                    if (!known) return reply(mcp::text_result("no such section: all, electric, diesel, steam, passenger, freight, other or recent", true));
                }
                if (const auto* search = args.find("search"); search && search->is_string()) std::snprintf(search_, sizeof search_, "%s", search->string.c_str());
                catalog_.poll();
                find();
                if (const auto* choose = args.find("choose"); choose && choose->is_number()) {
                    if (choose->number < 0.0 || static_cast<std::size_t>(choose->number) >= found_.size()) return reply(mcp::text_result("no such card among those found", true));
                    chosen_ = found_[static_cast<std::size_t>(choose->number)];
                    show_chosen_ = true;
                }
                reply(mcp::text_result(state_json()));
            },
    });
    endpoint.add_tool({
        .name = "consist_catalog_take",
        .title = "Take a car of the catalogue into the consist",
        .description = "Takes a card of the consist editor's catalogue into the end of the open consist, as a double click on the card does: the "
                       "window's next frame adds the car (one step of the undo) and it joins the cars taken lately. card: a card among those "
                       "found (consist_catalog), from 0. The Consist window must be shown.",
        .input_schema = object_schema({{"card", typed_schema("integer", "A card among those found, from 0.")}}),
        .changes = true,
        .call =
            [this](const json5::Value& args, const mcp::Reply& reply) {
                catalog_.poll();
                find();
                const auto* card = args.find("card");
                if (!card || !card->is_number() || card->number < 0.0 || static_cast<std::size_t>(card->number) >= found_.size())
                    return reply(mcp::text_result("no such card among those found", true));
                chosen_ = found_[static_cast<std::size_t>(card->number)];
                show_chosen_ = true;
                take_next_ = catalog_.cards()[*chosen_].item;
                reply(mcp::text_result(state_json()));
            },
    });
}

} // namespace openrts::editor
