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

#include <openrts/dispatch/client.hpp>
#include <openrts/dispatch/desk.hpp>
#include <openrts/dispatch/hump_layout.hpp>
#include <openrts/dispatch/hump_sheets.hpp>
#include <openrts/signalling/hump.hpp>

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace openrts::dispatch {

// The sorting list as it is worked on: the cuts and, where the train's cars are known, which of them each has.
class SortingList {
public:
    using Car = signalling::HumpCar;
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
    // The list goes to the server and comes back from it; more changes may be made meanwhile, so what comes back is the
    // server's own (another console's) only when it is none of those sent. heard: whether it has been adopted.
    void sent(double now);
    bool heard(const std::vector<signalling::HumpCut>& list, const signalling::HumpPaper& paper, double now);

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
    void count(); // the cuts' weights, lengths and last cars by their cars
    void join_marks(std::size_t into, std::size_t from); // what is written of a cut goes with it into another

    std::vector<signalling::HumpCut> cuts_;
    signalling::HumpPaper paper_; // the cars cut after cut, or none
    Whole heard_;                 // the server's last
    std::deque<std::pair<double, Whole>> sent_; // not come back yet, and when they went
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

class HumpDesk {
public:
    HumpDesk(Client& client, const signalling::Hump& hump, const diagram::Layout& station);

    void update(); // once a frame after Client::pump()
    void draw(const Fonts& fonts, double time);
    // Desk::perform's, and the hump's own: "hump.key:<digit>", "hump.enter", "hump.erase", "hump.replace:1|0",
    // "hump.mode:1|0", "hump.clear", "hump.light:<signal>:slow|normal|fast|back|stop", "hump.consent:<track>:1|0",
    // "hump.pull:<track>:1|0", "hump.brake:<number from 1>:1|0", "hump.latch:<number>:1|0", "hump.uncouple:1|0",
    // "hump.list:take|turn|add|clear|program", "hump.list:track:<row>:<track>", "hump.list:cars:<row>:<cars>",
    // "hump.list:mark:<row>:<text>", "hump.list:roll|marks|note:<car from 1>:<text>", "hump.list:by:cuts|cars",
    // "hump.sheet:cuts|cars|pdf|close".
    void perform(const std::string& action);

    Desk desk;
    std::function<void(const signalling::HumpAsk&)> ask; // to the server
    std::optional<signalling::HumpView> view;            // from it, by the workplace once a frame

private:
    [[nodiscard]] const signalling::HumpView& seen() const;
    [[nodiscard]] bool live() const; // the console works: it is this seat's hump and the server answers
    [[nodiscard]] std::string brake_name(std::size_t brake) const;
    [[nodiscard]] bool raised(std::size_t brake) const;
    [[nodiscard]] bool latched(std::size_t brake) const;
    [[nodiscard]] int throwing() const; // the hump's switches on their way now
    void send(signalling::HumpAsk::What what, std::string track = {}, bool on = false, std::int32_t brake = -1);
    void type(char digit);
    void enter();
    void replace(bool down);
    void latch(std::size_t brake);
    void light(const signalling::Hump::Approach& approach, signalling::Aspect aspect);
    void hold_brakes();
    void send_list();
    void take_train();

    bool over(const diagram::Geometry& geometry, const ImRect& rect, bool hovered);
    void work_window(const Fonts& fonts);
    void approach_part(const signalling::Hump::Approach& approach, std::size_t index, float width, const Fonts& fonts);
    void route_part(const Fonts& fonts);
    void brake_part();
    void cut_part();
    void air_part(const Fonts& fonts);
    void list_window(const Fonts& fonts);
    void cuts_table(float height);
    void cars_table(float height);
    [[nodiscard]] HumpSheetData sheet_data() const;
    // A text corrected in a table's cell; true when it has been, `text` is the new one then.
    bool typed_cell(const char* id, std::string& text);

    Client& client_;
    const signalling::Hump& hump_;
    HumpDiagram diagram_;
    const Fonts* fonts_ = nullptr;
    double time_ = 0.0;

    std::string typed_;       // «Формируемый»
    std::string wrong_;       // why it was not taken
    double wrong_until_ = 0.0;
    double joined_until_ = 0.0; // «ГАЦ» blinks: a track has joined the queue
    bool replacing_ = false;    // «Замена» is held here
    bool replace_script_ = false;

    std::vector<bool> held_;      // the retarders held raised by this console now,
    std::vector<bool> wanted_;    // ... asked for this frame,
    std::vector<bool> scripted_;  // ... by a script
    std::vector<double> beat_;    // when each was last said to be held
    std::optional<std::size_t> pressed_; // by the mouse on the diagram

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
