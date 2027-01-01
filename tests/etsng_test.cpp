// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// The ЕТСНГ cargo classifier (openrts/etsng/etsng.hpp): its table as it is
// built in, the search of a cargo by its code or its words, the codes of the
// game's cargo kinds; with an installation, of the kinds it has.

#include <openrts/etsng/etsng.hpp>

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/cargo.hpp>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace openrts;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        ++failures;
    }
}

std::string first(const std::string& text) {
    const auto found = etsng::classifier().search(text);
    return found.empty() ? std::string() : std::string(found.front()->code);
}

bool finds(const std::string& text, const std::string_view code) {
    const auto found = etsng::classifier().search(text);
    return std::any_of(found.begin(), found.end(), [&](const etsng::Cargo* c) { return c->code == code; });
}

void test_table() {
    std::ifstream file(OPENRTS_SOURCE_DIR "/etsng/data/etsng.tsv", std::ios::binary);
    etsng::Classifier read;
    const auto error = read.read(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
    check(error.empty(), "the table reads: " + error);
    const auto& c = etsng::classifier();
    check(c.all().size() == read.all().size() && c.edition() == read.edition() && c.all().size() > 5000 && c.groups().size() == 40 && c.edition().size() == 10,
          "it is built in whole: " + std::to_string(c.all().size()) + " cargoes, " + std::to_string(c.groups().size()) + " groups, " + c.edition());
    std::size_t bad = 0;
    for (const auto& cargo : c.all()) bad += !etsng::is_code(cargo.code) || cargo.name.empty() || std::find(c.groups().begin(), c.groups().end(), cargo.group) == c.groups().end();
    check(bad == 0, "every code is one, with a name and a group");
    const auto* wheat = c.find("011005");
    check(c.group_of("011005") == "ЗЕРНО" && c.group_of("011005, 018057") == "ЗЕРНО" && c.group_of("") == "" && !c.group_of("011005, 281000") && !c.group_of("999993") &&
              !c.group_of("161005, \xE2\x80\x94"),
          "the group of a car's cargoes; of two groups, of a code that is not known and of one without a code: none");
    check(wheat && wheat->name == "ПШЕНИЦА" && wheat->group == "ЗЕРНО" && !c.find("11005") && !c.find("") && !c.find("999999"), "wheat by its code");
    check(etsng::is_code("011005") && !etsng::is_code("011006") && !etsng::is_code("11005") && !etsng::is_code("01100x"), "the last figure of a code checks it");
    check(c.typed("011005") == wheat && c.typed(" 11005 ") == wheat && c.typed("011 005") == wheat && !c.typed("1005") && !c.typed("0110055") && !c.typed("уголь") && !c.typed(""),
          "a code as it is typed, the zero before it left out or not");

    etsng::Classifier small;
    check(small.read("# a comment\r\nedition\t2030-01-01\r\ngroup\tЗЕРНО\r\n011005\tПШЕНИЦА\r\n").empty() && small.all().size() == 1 && small.edition() == "2030-01-01" &&
              small.all()[0].name == "ПШЕНИЦА",
          "another edition, with a checkout's line endings");
    check(!small.read("011005\tПШЕНИЦА\n").empty() && !small.read("group\tЗЕРНО\n011006\tПШЕНИЦА\n").empty() && !small.read("group\tЗЕРНО\n011005\n").empty() &&
              !small.read("group\tЗЕРНО\n011005\tПШЕНИЦА\n011005\tРОЖЬ\n").empty() && small.all().empty(),
          "a wrong table is not read");
}

void test_search() {
    const auto& c = etsng::classifier();
    // By a code.
    check(first("011005") == "011005" && c.search("011005").size() == 1, "a whole code: it alone");
    check(first("1610") == "161005" && c.search("161").size() == 26 && first("161") == "161005", "the beginning of a code: those of the position");
    check(first("11005") == "011005", "without the zero before it");
    const auto short_code = c.search("11");
    check(!short_code.empty() && short_code.front()->code.starts_with("11") && short_code.back()->code.starts_with("011"), "as typed first, with the zero after them");
    check(c.search("9999999").empty() && c.search("").empty() && c.search("  ").empty() && c.search("- ,").empty(), "nothing asked, or no such code: none");
    // By words.
    check(first("пшеница") == "011005" && first("Цемент") == "281000" && first("цемент ") == "281000", "called just so: the first");
    check(first("уголь") == "161005" && first("мазут") == "221009" && first("НЕФТЬ") == "200002", "a position before what it is made of");
    check(first("уголь каменный марки т") == "161185" && first("каменный уголь") == "161005", "the beginning of a name; the words in any order");
    check(finds("щеб", "232431") && finds("слан горюч", "191068") && finds("молоч сух", "516605"), "by the beginnings of words, whatever the case in the table");
    check(first("жёлуди") == "024012" && first("желуди") == "024012", "ё and е are the same");
    check(finds("портландцемент", "281048") && finds("ландцемент", "281048") && !finds("щебень молоко", "551007"), "a part of a word finds it, a word that is not there does not");
    // Better ones first: the words themselves, then their beginnings, then parts of words.
    const auto coke = c.search("кокс");
    const auto at = [&](const std::string_view code) { return std::find_if(coke.begin(), coke.end(), [&](const auto* x) { return x->code == code; }) - coke.begin(); };
    check(!coke.empty() && coke.front()->code == "171007" && at("171083") < at("171098") && at("171098") < static_cast<std::ptrdiff_t>(coke.size()), "coke before coke breeze");
}

// Kinds without a code, and why: etsng.cpp, kind_codes.
const std::set<std::string> uncoded{"electricity", "ore", "mail", "food", "luggage", "message", "container", "PORODA", "RESIN"};

void test_kinds(const formats::CargoKinds& kinds, const std::string& whose, const bool all) {
    std::size_t with = 0, without = 0;
    for (const auto& kind : kinds.all()) {
        const auto code = etsng::code_of_kind(kind.id);
        if (code.empty()) {
            ++without;
            if (all) check(uncoded.contains(kind.id), whose + ": the kind " + kind.id + " has a code, or it is known why not");
            continue;
        }
        ++with;
        const auto* cargo = etsng::classifier().find(code);
        check(cargo != nullptr, whose + ": the code of " + kind.id + " is in the classifier");
        const auto back = etsng::kinds_of_code(code);
        check(std::any_of(back.begin(), back.end(), [&](const std::string_view id) { return kinds.find(id) == &kind; }), whose + ": from its code to " + kind.id);
        if (cargo) std::printf("  %-15s %s  %-22s %s\n", kind.id.c_str(), std::string(code).c_str(), (kind.russian_name.empty() ? kind.name : kind.russian_name).c_str(), std::string(cargo->name).c_str());
    }
    std::printf("%s: %zu kinds with a code, %zu without\n", whose.c_str(), with, without);
    if (all) check(with == 54 && without == uncoded.size(), whose + ": fifty-four of sixty-three have a code");
}

void test_kinds() {
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/TRAINS/TRAINSET/DEFAULT/openRTSCargo.dat", std::ios::binary);
    formats::CargoKinds kinds;
    kinds.add_own(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
    test_kinds(kinds, "openRTS's kinds", true);
    check(etsng::code_of_kind("COAL") == "161005" && etsng::code_of_kind("coal") == "161005" && etsng::code_of_kind("ash") == "235035" && etsng::code_of_kind("").empty() &&
              etsng::code_of_kind("unnamed").empty(),
          "a kind's id in any case");
    check(etsng::kinds_of_code("161005") == std::vector<std::string_view>{"coal"} && etsng::kinds_of_code("011005") == std::vector<std::string_view>{"WHEAT"} && etsng::kinds_of_code("018023").empty() && etsng::kinds_of_code("").empty(),
          "a code of a kind, a code the game has none for");
    check(etsng::kinds_of_code("191068").size() == 2, "both of the game's shales are the one of the classifier");
}

// The cargo objects openRTS ships: each one's code is in the classifier.
void test_objects() {
    std::ifstream file(OPENRTS_SOURCE_DIR "/packs/cargo/TRAINS/TRAINSET/DEFAULT/openRTSObjects.dat", std::ios::binary);
    std::vector<formats::CargoObject> objects;
    formats::parse_cargo_objects(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()}, objects);
    check(!objects.empty(), "openRTS's cargo objects");
    for (const auto& object : objects) {
        const auto* cargo = etsng::classifier().find(object.code);
        check(cargo && etsng::is_code(object.code), "the code of " + object.id + " is in the classifier");
        if (cargo) std::printf("  %-24s %s  %-40s %s\n", object.id.c_str(), object.code.c_str(), object.russian_name.c_str(), std::string(cargo->name).c_str());
    }
}

} // namespace

int main(int argc, char** argv) {
    test_table();
    test_search();
    test_kinds();
    test_objects();
    if (argc > 1) {
        core::Vfs vfs;
        core::mount_installation(vfs, argv[1], core::load_installation_config(argv[1]));
        test_kinds(formats::load_cargo_kinds(vfs), "the installation's", false);
    }
    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::puts("etsng: all checks passed");
    return 0;
}
