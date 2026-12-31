// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The route's own signals compared with the interlocking's (server/src/signalling_compare.cpp).
// Without the game's files: what counts as a difference. With them: the same traffic, shunting,
// cancels and turned stretches run twice on Kuban, with the comparison and without it. Every
// signal head and the interlocking's whole state are the same all the way, and the journal reads.
//
//   openrts_signalling_compare_test
//   openrts_signalling_compare_test <game folder>
//   openrts_signalling_compare_test <game folder> <route> <minutes> [<seed> [<trains> [off]]]
//       the exercise on a route, the journal kept in <the current folder>/signalling: for the statistics;
//       off: without the comparison, for the time it takes

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include <openrts/core/core.hpp>
#include <openrts/core/json5.hpp>
#include <openrts/server/signalling_compare.hpp>
#include <openrts/ui/text.hpp>

#include "signalling_exercise.hpp"
#include "test_temp.hpp"

namespace {

using namespace openrts;
namespace sg = openrts::signalling;
using server::Difference;
using server::MastLights;
using tests::exercise;
using tests::print;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void pictures() {
    using A = sg::Aspect;
    const auto diff = [](const A game, const A native) { return server::difference(server::lights_of(game), server::lights_of(native)); };
    check(diff(A::red, A::red) == Difference::none, "the same is no difference");
    check(diff(A::blue, A::red) == Difference::none, "a closed mast's red or blue is the mast's own");
    check(diff(A::red, A::off) == Difference::lamps, "a dark mast and a red one let nobody past");
    check(diff(A::green, A::red) == Difference::permission && diff(A::red, A::yellow) == Difference::permission, "open and closed");
    check(diff(A::white, A::red) == Difference::permission && diff(A::white, A::invitation) == Difference::permission, "the shunting white is not the invitation");
    check(diff(A::yellow, A::two_yellow) == Difference::speed && diff(A::two_yellow_flashing, A::green) == Difference::speed, "two yellows: a reduced speed past it");
    check(diff(A::yellow, A::green) == Difference::next && diff(A::yellow, A::yellow_flashing) == Difference::next && diff(A::two_yellow, A::two_yellow_flashing) == Difference::next,
          "the same speed, another word of the next signal");
    check(diff(A::yellow, A::yellow_white) == Difference::lamps, "the white beside the yellow is other lamps");
    // A head of the yellow and the green (an exit signal of a side track) is no two yellows.
    check(server::difference(MastLights{.yellow = 1, .green = 1}, server::lights_of(A::green)) == Difference::lamps, "the yellow and the green, the green");
    using C = simulation::LightColour;
    const std::vector<simulation::LitLight> lit{{.colour = C::yellow, .flashing = true}, {.colour = C::yellow}, {.colour = C::green, .stripe = true}};
    const auto l = server::lights_of(lit);
    check(l == MastLights{.yellow = 1, .stripe = 1, .yellow_flashing = 1}, "the lamps lit counted by colour, a stripe is no green lamp");
    check(server::lights_key(l) == "Y* Y stripe", "the journal's words: " + server::lights_key(l));
    check(server::joined(server::lights_of(A::yellow), server::lights_of(A::two_yellow)) == server::lights_of(A::two_yellow), "two heads of one mast light the same lenses");
}

// The journal's lines: each is JSON; how many cases, how many ends.
std::pair<std::size_t, std::size_t> read_journal(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    std::string text;
    std::size_t cases = 0, ends = 0, bad = 0, number = 0, poor = 0, unruled = 0;
    while (std::getline(f, text)) {
        ++number;
        const auto read = core::json5::parse(text);
        if (!read.ok()) {
            ++bad;
            continue;
        }
        if (number == 1) {
            check(read.value->find("journal") && read.value->find("infra") && read.value->find("rules"), "the journal's first line says what it is");
            continue;
        }
        if (read.value->find("end")) {
            ++ends;
            continue;
        }
        ++cases;
        for (const char* key : {"case", "group", "time", "tick", "station", "signal", "kind", "difference", "cause", "game", "native", "sections"})
            if (!read.value->find(key)) ++poor;
        // The aspect the interlocking shows is told with the rule it is by.
        if (const auto* native = read.value->find("native"); !native || !native->find("rule") || native->find("rule")->string.find('.') == std::string::npos) ++unruled;
    }
    check(number > 1 && bad == 0, "the journal reads, line by line (" + std::to_string(number) + " lines, " + std::to_string(bad) + " bad)");
    check(poor == 0, "every case has its place, both signallings' sides and the cause");
    check(unruled == 0, "every case has the name of the aspect table's rule (" + std::to_string(unruled) + " have not)");
    return {cases, ends};
}

void run(const std::filesystem::path& root) {
    const auto data = openrts::tests::test_temp_folder("openrts_signalling_compare_test");
    struct Clean {
        std::filesystem::path folder;
        ~Clean() {
            std::error_code e;
            std::filesystem::remove_all(folder, e);
        }
    } clean{data};
    const auto with = exercise(root, "kuban_rts", data / "with", true, 12.0, 28, 6);
    if (!with.ran) return;
    const auto without = exercise(root, "kuban_rts", data / "without", false, 12.0, 28, 6);
    for (const auto* one : {&with, &without})
        if (!one->error.empty()) check(false, one->error);
    print(with, "Kuban with the comparison");
    print(without, "Kuban without it");
    check(with.trains > 0 && with.trains == without.trains, "trains run on it");
    check(with.used > 0 && with.turns > 0 && with.cancelled > 0, "routes are used by trains (" + std::to_string(with.used) + "), cancelled, stretches turn (" +
                                                                     std::to_string(with.turns) + ")");
    check(with.marks.size() > 100 && with.marks == without.marks, "every head and the interlocking's state are the same with the comparison and without it");
    check(with.totals.pairs > 50, "pictures were compared (" + std::to_string(with.totals.pairs) + ")");
    check(with.totals.agreed * 10 > with.totals.pairs * 5, "most of them the same (" + std::to_string(with.totals.agreed) + ")");
    check(without.status.empty(), "without it nothing is compared");
    std::error_code ec;
    check(!std::filesystem::exists(data / "without" / "signalling", ec), "... and nothing is written");
    if (with.totals.cases > 0) {
        const auto [cases, ends] = read_journal(with.journal);
        check(cases + with.totals.left_out == with.totals.cases, "each difference is a line, or counted as left out");
        check(cases == ends, "each case in the journal has its end (" + std::to_string(cases) + ", " + std::to_string(ends) + ")");
    }
}

} // namespace

int main(int argc, char** argv) {
    ui::set_ui_language(ui::UiLanguage::english);
    pictures();
    if (argc >= 4) {
        core::Utf8CommandLine command_line(argc, argv);
        core::utf8_console();
        ui::set_ui_language(ui::UiLanguage::russian);
        const auto r = exercise(std::filesystem::path(argv[1]), argv[2], std::filesystem::current_path(), argc < 7, std::atof(argv[3]),
                                argc >= 5 ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 28u, argc >= 6 ? static_cast<std::size_t>(std::atoi(argv[5])) : 12u);
        print(r, argv[2]);
        return 0;
    }
    if (argc >= 2) run(std::filesystem::path(argv[1]));
    if (failures == 0) std::cout << "signalling compare: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
