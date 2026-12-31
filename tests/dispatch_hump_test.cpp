// The hump yard's console without its windows (dispatch/hump_layout.hpp, SortingList of dispatch/hump_desk.hpp): the
// diagram of a made-up hump has all of it, the approach tracks in the middle and the tracks in their order; the sorting
// list made from a train's cars and corrected.

#include "made_hump.hpp"

#include <openrts/core/core.hpp>
#include <openrts/dispatch/hump_desk.hpp>
#include <openrts/dispatch/hump_layout.hpp>
#include <openrts/signalling/infrastructure.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using sg::ix;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
}

void diagram_of(const bool turned) {
    const std::string word = turned ? " (upside down)" : "";
    auto plan = tests::yard_plan();
    auto built = sg::build(plan);
    check(built.ok(), "the yard is built: " + built.error);
    if (!built.ok()) return;
    auto& in = *built.infra;
    in.set_humps(sg::derive_humps({{"Горка", {}}}, in, tests::places(in), nullptr));
    check(in.humps.size() == 1, "its hump is found");
    if (in.humps.empty()) return;
    const auto& hump = in.humps.front();
    // The station's own diagram: its pieces where the plan has them, or the lower ones on top.
    diagram::Layout station;
    station.station = "Горка";
    for (const auto& p : plan.stations.front().pieces) station.tracks.push_back({p.section, {p.ax, turned ? -p.ay : p.ay}, {p.bx, turned ? -p.by : p.by}, 0});
    station.finish();
    const auto d = dispatch::hump_diagram(in, hump, station);

    std::set<std::string> drawn;
    for (const auto& p : d.layout.pieces) drawn.insert(p.section);
    for (const auto id : hump.sections) check(drawn.contains(in.at(id).name), "section " + in.at(id).name + " is drawn" + word);
    for (const auto& a : hump.approaches) check(drawn.contains(in.at(a.section).name), "the approach track " + a.track + " is drawn" + word);
    for (const auto id : hump.switches)
        check(std::any_of(d.layout.switches.begin(), d.layout.switches.end(), [&](const auto& s) { return s.number == in.at(id).number; }), "switch " + in.at(id).number + " is drawn" + word);
    for (const auto id : hump.signals) check(d.layout.find_signal(in.at(id).name) != nullptr, "signal " + in.at(id).name + " is drawn" + word);
    check(d.shapes.size() >= hump.sections.size(), "the graph's edges have their lines" + word);

    // The tracks one under another in the station's order, a row at the least between two of them.
    check(d.tracks.size() == hump.tracks.size(), "a place for each track's cars" + word);
    for (std::size_t t = 1; t < d.tracks.size(); ++t) {
        const double down = (d.tracks[t - 1].y - d.tracks[t].y) * (turned ? -1.0 : 1.0);
        check(down > 0.9, "track " + hump.tracks[t].number + " lies " + (turned ? "over" : "under") + " track " + hump.tracks[t - 1].number + word);
        check(std::abs(d.tracks[t].x - d.tracks[0].x) < 1e-6, "the tracks' numbers stand in one column" + word);
    }
    // The approach tracks in the middle of them.
    const auto middle = [&](const std::string& section) { return d.layout.section_middle(section).value_or(diagram::Point{0.0, 99.0}).y; };
    const double axis = (middle(in.at(hump.approaches[0].section).name) + middle(in.at(hump.approaches[1].section).name)) / 2.0;
    check(std::abs(axis - (d.tracks.front().y + d.tracks.back().y) / 2.0) < 1.01, "the approach tracks lie in the middle" + word);
    // The retarders along the way of a cut, and a cut between them.
    check(d.brakes.size() == hump.brakes.size(), "a place for each retarder" + word);
    for (std::size_t a = 0; a < hump.brakes.size(); ++a)
        for (std::size_t b = 0; b < hump.brakes.size(); ++b)
            if (hump.brakes[a].position < hump.brakes[b].position) check(d.brakes[a].x < d.brakes[b].x, "a position before another lies before it" + word);
    const auto head = d.place(in.at(hump.head).section, 0), yard = d.place(hump.tracks[0].section, 0);
    check(head && yard && head->x < yard->x, "a cut goes from the head switch to its track" + word);
    check(!d.place(sg::SectionId::none, std::nullopt), "a cut that is nowhere has no place" + word);
    check(d.left < d.right && d.bottom < d.top, "the borders" + word);
}

void list() {
    const auto car = [](const char* number, const char* to, const char* cargo, const int kg) { return dispatch::SortingList::Car{number, to, cargo, kg}; };
    dispatch::SortingList list;
    list.take({car("1", "А", "уголь", 90000), car("2", "А", "уголь", 90000), car("3", "Б", "", 24000), car("4", "А", "лес", 60000), car("5", "А", "руда", 0)}, {.car_mm = 14000});
    check(list.cars_known() && list.cuts().size() == 3, "a cut for each run of cars to one place: " + std::to_string(list.cuts().size()));
    if (list.cuts().size() != 3) return;
    check(list.cuts()[0].cars == 2 && list.cuts()[0].weight_t == 180 && list.cuts()[0].length == 20 && list.cuts()[0].last == "2", "its cars, weight, length and last car");
    check(list.cuts()[0].note == "А · уголь" && list.cuts()[1].note == "Б" && list.cuts()[2].note == "А", "where to, and the cargo when it is one");
    check(list.cuts()[2].weight_t == 0, "with a car of no known weight the cut's is not known");
    list.set_track(0, "28");
    list.set_cars(0, 1);
    check(list.cuts().size() == 3 && list.cuts()[1].cars == 2 && list.cuts()[1].weight_t == 114, "a car taken off goes to the next cut");
    list.set_track(1, "29");
    list.set_track(2, "30");
    list.set_cars(1, 1);
    check(list.cuts().size() == 4 && list.cuts()[2].cars == 1 && list.cuts()[2].track.empty() && list.cuts()[2].note == "Б", "with a track there already a cut of its own is made");
    list.set_cars(1, 3);
    check(list.cuts().size() == 3 && list.cuts()[1].cars == 3 && list.cuts()[2].cars == 1, "cars added come from the cuts after it");
    list.remove(1);
    check(list.cuts().size() == 2 && list.cuts()[0].cars == 4, "a cut taken out joins the one before it");
    list.turn();
    check(list.cuts()[0].cars == 1 && list.cuts()[0].last == "5" && list.cuts()[1].last == "1", "turned end for end");
    int cars = 0;
    for (const auto& c : list.cuts()) cars += c.cars;
    check(cars == 5, "no car is lost: " + std::to_string(cars));
    const auto known = list.cuts();
    const auto paper = list.paper();
    list.adopt(known, paper);
    check(list.cars_known() && list.cuts() == known && list.paper() == paper, "a list of the server's with its cars");
    list.adopt(known, {});
    check(!list.cars_known() && list.cuts() == known, "... and with none");
    list.set_cars(1, 2);
    check(list.cuts()[1].cars == 2 && list.cuts().size() == 2, "its cars are changed by hand");
    list.add();
    check(list.cuts().size() == 3 && list.cuts()[2].cars == 1, "a cut is added");
    list.clear();
    check(list.cuts().empty(), "cleared");

    // Changed faster than the server answers: its answers to the first changes do not undo the later ones.
    dispatch::SortingList quick;
    quick.take({car("1", "А", "", 0), car("2", "А", "", 0), car("3", "А", "", 0)}, {.car_mm = 14000});
    quick.sent(0.0);
    const auto first = quick.cuts();
    quick.set_cars(0, 1);
    quick.sent(0.1);
    const auto second = quick.cuts();
    quick.set_track(0, "28");
    quick.sent(0.2);
    const auto third = quick.cuts();
    const auto its = quick.paper();
    check(!quick.heard(first, its, 0.5) && !quick.heard(third, its, 0.6) && quick.cuts() == third && quick.cars_known(), "its own changes that come back late change nothing");
    check(quick.heard(second, its, 0.7) && quick.cuts() == second && quick.cars_known(), "a track the server has changed («Замена») is taken, the cars are still known");
    auto others = second;
    others[0].cars = 7;
    check(quick.heard(others, {}, 0.75) && quick.cuts() == others && !quick.cars_known(), "what another console has made of it is taken");
    check(quick.heard(second, its, 0.77) && quick.cars_known(), "and again, its cars with it");
    check(!quick.heard(second, its, 0.8), "and once");
    quick.set_track(0, "29");
    quick.sent(1.0);
    const auto lost = quick.cuts();
    quick.set_track(0, "30");
    quick.sent(30.0);
    check(quick.heard(lost, its, 30.1), "a change the server did not answer for long is not waited for");
}

// What is written of the cars and the cuts by hand.
void marks() {
    dispatch::SortingList list;
    using Field = dispatch::SortingList::Field;
    list.take({{.number = "1", .to = "А", .marks = "ЛВ"}, {.number = "2", .to = "А", .marks = "ЛВ КТС"}, {.number = "3", .to = "Б", .marks = "СЖ"}, {.number = "4", .to = "В"}}, {.car_mm = 14000});
    check(list.mark(0) == "ЛВ КТС" && list.mark(1) == "СЖ" && list.mark(2).empty() && !list.cuts()[0].mark, "a cut's mark is its cars' marks: " + list.mark(0));
    list.set_mark(0, "ЗМЧ");
    check(list.mark(0) == "ЗМЧ" && list.cuts()[0].mark, "... or what is written");
    list.set_mark(0, "ЛВ КТС");
    check(!list.cuts()[0].mark, "written the same as it was: not by hand any more");
    list.set_car(3, Field::marks, "ДБ НВ");
    check(list.mark(2) == "ДБ НВ", "a car's marks corrected");
    list.set_car(0, Field::roll, "Х");
    check(!list.paper().cars[0].roll, "the letter it has already is not kept as written");
    list.set_car(0, Field::roll, "");
    check(list.paper().cars[0].roll && list.paper().cars[0].roll->empty(), "a blank written over it is");
    list.set_car(1, Field::note, "к весам");
    check(list.paper().cars[1].note == "к весам", "a car's note");
    list.set_mark(1, "ЗМЧ");
    list.remove(1);
    check(list.cuts().size() == 2 && list.mark(0) == "ЛВ КТС ЗМЧ", "what is written of a cut goes with it into another: " + list.mark(0));
    list.set_cars(0, 4);
    check(list.cuts().size() == 1 && list.mark(0) == "ЛВ КТС ЗМЧ ДБ НВ", "... and when it is taken in by the number of cars: " + list.mark(0));
}

} // namespace

int main(int argc, char** argv) {
    core::Utf8CommandLine command_line(argc, argv);
    core::utf8_console();
    diagram_of(false);
    diagram_of(true);
    list();
    marks();
    if (failures == 0) std::printf("the hump's console: every check has passed\n");
    return failures == 0 ? 0 : 1;
}
