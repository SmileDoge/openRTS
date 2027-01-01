// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

#pragma once

// The workplace of a hump yard's duty officer («дежурный по горке», ДСПГ; docs/native-signalling-implementation.md,
// "The hump"): the hump's diagram (hump_layout.hpp) as a station's desk (desk.hpp) with the retarders and the cuts
// over it, and beside it
//   «Роспуск»: each approach track's lights and buttons, «Маршрут» (the track typed, the first two of the program,
//   «М»/«П», «Замена»), the retarders, the cuts on the hump, the air and the current;
//   «Сортировочный лист»: the train's cuts, made from its cars and corrected, given to the program by a button and
//   printed (hump_sheets.hpp).
// What it asks goes to the server two ways: the signal's lights and the approach tracks' buttons are the
// interlocking's commands; the program and the retarders are signalling::HumpAsk.
//
// A retarder is raised while its button is held, on the diagram, in the window or by its key; the right button
// leaves it raised. A track's number is typed on the number keys whatever window is in front.
//
// Two looks of the same console, chosen on the diagram's toolbar («Вид»): the diagram, and a block console's field
// of equal cells (hump_blocks.hpp) with «Роспуск» as the shelf under it (hump_block_desk.cpp).

#include <openrts/dispatch/client.hpp>
#include <openrts/dispatch/desk.hpp>
#include <openrts/dispatch/hump_blocks.hpp>
#include <openrts/dispatch/hump_layout.hpp>
#include <openrts/dispatch/hump_sheets.hpp>
#include <openrts/signalling/hump.hpp>

#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace openrts::dispatch {

// The sorting list as it is worked on: the cuts and, where the train's cars are known, which of them each has.
class SortingList {
public:
    using Car = signalling::HumpCar;
    SortingList();
    // From a train's cars, the ones at the hump first: together those that go to one place. `train.car_mm`: a car's length.
    void take(std::vector<Car> cars, signalling::HumpTrain train);
    void turn();                                    // the train's other end goes first
    // As the server has it. Its cars are known where they are as many as the cuts have.
    void adopt(const std::vector<signalling::HumpCut>& cuts, const signalling::HumpPaper& paper);
    void set_track(std::size_t row, std::string track);
    // The marks written by hand. What the car's or the cut's own marks say already is not kept as written.
    void set_mark(std::size_t row, const std::string& mark);
    enum class Field : std::uint8_t { roll, marks, note };
    void set_car(std::size_t car, Field field, const std::string& text);
    // So many cars in the cut. With the cars known the others stay in the train: what is taken off goes to the
    // cut after it, what is added comes from there.
    void set_cars(std::size_t row, std::int32_t cars);
    void remove(std::size_t row); // its cars join the cut before it
    void add();
    void clear();
    // The list goes to the server as a whole and comes back from it, and more changes are made meanwhile: till the server
    // has answered the last of them this console's own list stands. Then the server's does, with what it has changed in it,
    // what another console has, the tracks typed. heard: whether it has been adopted.
    [[nodiscard]] signalling::HumpAsk sent(double now);
    bool heard(const signalling::HumpView& view, double now);

    [[nodiscard]] const std::vector<signalling::HumpCut>& cuts() const noexcept { return cuts_; }
    [[nodiscard]] const signalling::HumpPaper& paper() const noexcept { return paper_; }
    [[nodiscard]] bool cars_known() const noexcept { return !paper_.cars.empty(); }
    [[nodiscard]] std::string mark(std::size_t row) const; // of a cut: as written, else its cars' marks

private:
    struct Whole {
        std::vector<signalling::HumpCut> cuts;
        signalling::HumpPaper paper;
        friend bool operator==(const Whole&, const Whole&) = default;
    };
    struct Sent { // not answered yet
        double at = 0.0;
        std::uint32_t number = 0;
        Whole read; // as the server reads it: the long texts cut
    };
    void count(); // the cuts' weights, lengths and last cars by their cars
    void join_marks(std::size_t into, std::size_t from); // what is written of a cut goes with it into another

    std::vector<signalling::HumpCut> cuts_;
    signalling::HumpPaper paper_; // the cars cut after cut, or none
    Whole heard_;                 // the server's last
    std::deque<Sent> sent_;
    std::uint32_t number_;        // of the last one sent: other numbers than the console's before this one had
    std::uint32_t written_ = 0;   // HumpView::written of the server's list this one is
};

// A printed sheet before it is printed: its pages as they will be, and what to do with them.
class SheetWindow {
public:
    void open(HumpSheet kind) { kind_ = kind, open_ = true, front_ = true; }
    void close() { open_ = false; }
    [[nodiscard]] bool shown() const noexcept { return open_; }
    void draw(const HumpSheetData& data, const Fonts& fonts); // the sheet is made anew when the data is other
    void save(const HumpSheetData& data);                     // as a PDF, into the user's folder

private:
    void make(const HumpSheetData& data);

    HumpSheet kind_ = HumpSheet::cuts;
    bool open_ = false, front_ = false;
    std::optional<std::pair<HumpSheet, HumpSheetData>> made_of_;
    SheetDocument document_;
    SheetPrinter printer_;
    std::string said_; // of the PDF
    bool said_error_ = false;
};

// The console's keys, one table for both looks: what a key does, in HumpDesk::perform()'s words, and so what its button
// is called by. A key of another action is one line more in hump_hotkeys(). `held`: the action is on while the key is
// down («:1», «:0»).
struct HumpHotkey {
    ImGuiKey key = ImGuiKey_None;
    std::string action;
    bool held = false;
};
[[nodiscard]] std::vector<HumpHotkey> hump_hotkeys(const signalling::Hump& hump);
[[nodiscard]] std::string hotkey_name(ImGuiKey key); // as a button has it: "F9", "Num *", "←"
// A click on a retarder: none: it is held raised while the mouse is. Under the automation one that it has raised is
// lowered till the cut over it has left (true, HumpAsk::What::lower), one lowered so is given back (false).
[[nodiscard]] std::optional<bool> hump_pressed(const signalling::HumpView& view, std::size_t brake);
// The speed the train is pushed at after one press of «+» (`by` 1) or «−» (-1) from `speed`, a km/h a press, tenths of
// km/h; none: it is not changed under that light, or no farther.
[[nodiscard]] std::optional<std::int32_t> hump_push_step(const signalling::HumpView& view, signalling::Aspect lit, std::int32_t speed, int by);
// This frame's keys of the table are the console's alone: ImGui moves no list and no choice by them. Once a frame.
void own_hotkeys(const std::vector<HumpHotkey>& keys);

class HumpDesk {
public:
    HumpDesk(Client& client, const signalling::Hump& hump, const diagram::Layout& station);

    void update(); // once a frame after Client::pump()
    void draw(const Fonts& fonts, double time);
    // Desk::perform's, and the hump's own: "hump.key:<digit>", "hump.enter", "hump.erase", "hump.replace:1|0",
    // "hump.mode:1|0", "hump.clear", "hump.light:<signal>:slow|normal|fast|back|stop", "hump.consent:<track>:1|0",
    // "hump.pull:<track>:1|0", "hump.stop" (every hump signal that is open), "hump.faster", "hump.slower" (the train
    // the server pushes, by a km/h), "hump.brake:<number from 1>:1|0",
    // "hump.position:<position>:1|0" (the retarder there a cut is over or comes to), "hump.latch:<number>:1|0",
    // "hump.manual:<number>:1|0", "hump.off:<number>:1|0" (a retarder's card), "hump.give_back[:<switch>]",
    // "hump.automatic:1|0" (who works the retarders), "hump.press:<number>" (the mouse on one), "hump.uncouple:1|0",
    // "hump.list:take|turn|add|clear|program", "hump.list:track:<row>:<track>", "hump.list:cars:<row>:<cars>",
    // "hump.list:mark:<row>:<text>", "hump.list:roll|marks|note:<car from 1>:<text>", "hump.list:by:cuts|cars",
    // "hump.sheet:cuts|cars|pdf|close", "hump.view:blocks|diagram", "hump.trainer:put[:<track>[:<consist>]]",
    // "hump.trainer:clear".
    void perform(const std::string& action);

    // The block console's look; the workplace keeps the choice and lays the windows out for it.
    [[nodiscard]] bool by_blocks() const noexcept { return by_blocks_; }
    void set_blocks(bool blocks);

    Desk desk;
    std::function<void(const signalling::HumpAsk&)> ask; // to the server
    std::optional<signalling::HumpView> view;            // from it, by the workplace once a frame
    // The trainer's part, on the server this program runs itself: a train put on an approach track, the yard cleared.
    struct Trainer {
        std::function<void(const std::string& track, const std::string& consist)> put; // no consist: a mixed one
        std::function<void()> clear;
        std::vector<std::string> consists; // the installed ones with freight cars; empty: not read yet
        std::string said;                  // what came of the last one
        bool waits = false;                // ... it has not come yet
    };
    std::optional<Trainer> trainer;

private:
    [[nodiscard]] const signalling::HumpView& seen() const;
    [[nodiscard]] bool live() const; // the console works: it is this seat's hump and the server answers
    [[nodiscard]] std::string brake_name(std::size_t brake) const;
    [[nodiscard]] bool raised(std::size_t brake) const;
    [[nodiscard]] bool latched(std::size_t brake) const;
    [[nodiscard]] bool lowered(std::size_t brake) const; // by hand, against the automation
    // Of both looks (hump_marks.cpp).
    [[nodiscard]] bool manual(std::size_t brake) const;
    [[nodiscard]] bool off(std::size_t brake) const;
    [[nodiscard]] std::string retarder_name(std::size_t brake) const;
    [[nodiscard]] std::optional<ImU32> worked_by(std::size_t brake) const;
    std::vector<ImRect> speed_lines(ImDrawList* list, const diagram::Geometry& geometry, const ImRect& rect, float size, const std::function<ImVec2(std::size_t)>& foot) const;
    static void keep_off(ImRect& tag, const std::vector<ImRect>& lines);
    void retarder_marks(ImDrawList* list, std::size_t brake, const ImRect& box) const;
    void switch_marks(ImDrawList* list, const diagram::Geometry& geometry, const ImRect& rect, float size) const;
    void back_plates(const diagram::Geometry& geometry, const ImRect& rect, const ImRect& warning) const;
    void retarder_card();
    void hand_switches();
    [[nodiscard]] int throwing() const; // the hump's switches on their way now
    void find_aims();
    void stop(); // the hump signals that are open
    [[nodiscard]] std::string key_of(const std::string& action) const; // the name of its first key; empty: it has none
    void press_hotkeys(); // once a frame: what the keys pressed and held ask for
    [[nodiscard]] bool key_held(const std::string& action) const;
    void send(signalling::HumpAsk::What what, std::string track = {}, bool on = false, std::int32_t brake = -1);
    void type(char digit);
    void enter();
    void replace(bool down);
    void latch(std::size_t brake);
    void grab(std::size_t brake); // the mouse on a retarder (hump_pressed)
    void braking_part(); // who works the retarders, and what a cut leaves them at
    void light(const signalling::Hump::Approach& approach, signalling::Aspect aspect);
    void hold_brakes();
    void send_list();
    void take_train();

    // What is shown now: the diagram or the cells.
    [[nodiscard]] const HumpDiagram& drawn() const noexcept { return by_blocks_ ? blocks_.diagram : diagram_; }
    bool over(const diagram::Geometry& geometry, const ImRect& rect, bool hovered);
    void lay_tiles();
    diagram::Geometry paint_blocks(ImDrawList* list, const ImRect& rect, const diagram::DrawOptions& options, diagram::Interaction* interaction);
    ImRect warning_plate(const ImRect& rect); // where it is; an empty one: nothing to say // on the diagram, whichever the look: HumpView::warning
    bool over_blocks(const diagram::Geometry& geometry, const ImRect& rect, bool hovered);
    void shelf_window(const Fonts& fonts);
    void route_shelf(const Fonts& fonts);
    void work_window(const Fonts& fonts);
    [[nodiscard]] std::string push_text(openrts::signalling::Aspect aspect) const;
    [[nodiscard]] signalling::Aspect lit() const; // the hump signal that is open, by what it was lit with; red: none is
    void push(int by); // hump_push_step() asked for
    [[nodiscard]] std::int32_t pushing() const; // the speed: asked for here last, till the server has it
    void push_part(const signalling::Hump::Approach& approach, float width);
    void approach_part(const signalling::Hump::Approach& approach, std::size_t index, float width, const Fonts& fonts);
    void route_part(const Fonts& fonts);
    void displays(const Fonts& fonts, float width);
    void queue_lamps();
    void keypad(float width, float height); // `height`: of a key
    void mode_keys(float width, float height);
    void brake_part();
    void lever_part(const Fonts& fonts); // ... on the shelf
    void cut_part();
    void air_part(const Fonts& fonts);
    void uncouple_part(bool named); // who parts the cuts; `named`: the words before the buttons too
    void trainer_part();
    void list_window(const Fonts& fonts);
    void cuts_table(float height);
    void cars_table(float height);
    [[nodiscard]] HumpSheetData sheet_data() const;
    [[nodiscard]] std::string went_to(std::int32_t row) const; // the track a cut of the list went to, not its own; empty: no such
    // One that has gone another way than the list had it: that track and the one it went to, by the track typed on the
    // console or past it; empty: no such.
    [[nodiscard]] std::pair<std::string, std::string> other_way(std::int32_t row) const;
    // A text corrected in a table's cell; true when it has been, `text` is the new one then.
    bool typed_cell(const char* id, std::string& text);

    Client& client_;
    const signalling::Hump& hump_;
    HumpDiagram diagram_;
    HumpBlocks blocks_;
    bool by_blocks_ = false;
    std::size_t trainer_track_ = 0;      // of Hump::approaches
    std::string trainer_consist_;        // empty: a mixed one
    bool trainer_open_ = false;          // a hump signal was open at the last look
    std::array<char, 64> trainer_find_{}; // what the consists are looked for by
    std::optional<bool> view_asked_; // by the toolbar this frame
    struct Tile { // a cell with something in it
        int column = 0, row = 0;
        std::vector<std::size_t> slots; // of blocks_.slots
        std::optional<std::size_t> own; // of blocks_.cells
    };
    std::vector<Tile> tiles_;
    const Fonts* fonts_ = nullptr;
    double time_ = 0.0;

    std::string typed_;       // «Формируемый»
    std::string wrong_;       // why it was not taken
    double wrong_until_ = 0.0;
    std::int32_t push_asked_ = 0; // the speed asked for last, ...
    double push_until_ = 0.0;     // ... counted from till then or till the server has it: presses come faster than it answers
    double joined_until_ = 0.0; // «ГАЦ» blinks: a track has joined the queue
    bool replacing_ = false;    // «Замена» is held here
    bool replace_script_ = false;
    bool replace_button_ = false; // its button is held this frame

    std::vector<HumpHotkey> hotkeys_;
    std::vector<bool> held_;      // the retarders held raised by this console now,
    std::vector<bool> wanted_;    // ... asked for this frame,
    std::vector<bool> scripted_;  // ... by a script
    std::set<std::uint8_t> scripted_positions_;
    std::map<std::uint8_t, std::vector<std::size_t>> aims_; // the retarders the key of each position works now,
    std::vector<std::string> aimed_;                        // ... and that key's name by retarder, empty at the others
    std::vector<double> beat_;    // when each was last said to be held
    std::optional<std::size_t> pressed_; // held by the mouse
    std::size_t card_ = 0;               // the retarder whose card is open

    SortingList list_;
    std::uint64_t list_train_ = 0;
    int list_row_ = -1;         // the chosen cut
    std::int32_t rolled_ = 0;   // the rows of it that have gone, as far as this console saw
    std::map<int, std::string> track_texts_; // the tracks being typed, by row
    bool take_wanted_ = false; // the train's cars are asked for
    bool by_cars_ = false;     // the list's table: a row a car
    std::pair<unsigned, std::string> typing_; // the cell being typed in and its text so far
    SheetWindow sheet_;
};

} // namespace openrts::dispatch
