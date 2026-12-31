// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// What a signal shows, read in one place (simulation/signal_reading.hpp).
// Without the game's files: the reading of made-up heads; openRTS's signalling answering for a head, which trains,
// the scripts before it and the server's units see like any other; and the sources, where nobody else takes a
// head's fields by itself. With them: on real routes with trains the new reading against the formulas each reader
// had before (signal_reading_before.hpp), every head and every signal.
//
//   openrts_signal_reading_test
//   openrts_signal_reading_test <game folder>
//   openrts_signal_reading_test <game folder> <route> <minutes> [<seed>]

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <random>
#include <regex>
#include <string>
#include <vector>

#include <openrts/formats/rolling_stock.hpp>
#include <openrts/formats/signal_script.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/server/console.hpp>
#include <openrts/server/game_server.hpp>
#include <openrts/server/server_route.hpp>
#include <openrts/server/transport.hpp>
#include <openrts/simulation/signal_reading.hpp>
#include <openrts/simulation/track_traveller.hpp>
#include <openrts/simulation/train.hpp>

#include "signal_reading_before.hpp"
#include "test_temp.hpp"

namespace {

using namespace openrts;
using formats::SignalAspect;
using simulation::SignalAnswerer;
using simulation::SignalHead;

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

void one_head() {
    formats::SignalType type;
    type.flash_on = 1.0f;
    type.flash_off = 0.5f;
    type.draw_states = {{.index = 0, .name = "No", .lights = {}},
                        {.index = 1, .name = "Yellow", .lights = {{.light = 0, .flashing = false}}},
                        {.index = 2, .name = "Flash", .lights = {{.light = 0, .flashing = true}}},
                        {.index = 1, .name = "Yellow again", .lights = {{.light = 1, .flashing = false}}}};
    SignalHead head;
    head.type = &type;
    head.draw_state = -1.0f;
    check(!simulation::head_picture(head) && simulation::head_dark(head), "a dark head shows no draw state");
    head.draw_state = 7.0f;
    check(!simulation::head_picture(head) && simulation::head_dark(head), "a number the type has not: dark");
    head.draw_state = 0.0f;
    check(simulation::head_picture(head) == &type.draw_states[0] && simulation::head_dark(head), "a draw state without lights is shown, and dark");
    head.draw_state = 1.0f;
    check(simulation::head_picture(head) == &type.draw_states[3], "of two draw states with one number the last is drawn");
    head.draw_state = 2.0f;
    head.flash_timer = 0.5f;
    check(simulation::lamp_burns(head, true) && simulation::lamp_burns(head, false), "in the lit part of the flash both burn");
    head.flash_timer = 1.2f;
    check(!simulation::lamp_burns(head, true) && simulation::lamp_burns(head, false), "in the dark part the steady one only");

    head.state = 12.7f;
    head.speed = 5.0f;
    const auto shown = simulation::reading_of(head);
    check(shown.state == 12.7f && shown.number() == 12 && shown.aspect() == SignalAspect::failed && shown.speed == 5.0f && shown.draw_state == 2.0f,
          "the reading keeps what the script left; as an aspect it is held to RTS's");
    check(head.aspect() == shown.aspect(), "SignalHead::aspect() is the same reading");
}

void strongest_head() {
    formats::SignalType normal, info;
    info.function = formats::SignalFunction::info;
    normal.draw_states = {{.index = 0, .name = "No", .lights = {}}, {.index = 1, .name = "Red", .lights = {{.light = 0, .flashing = false}}}};
    info.draw_states = normal.draw_states;
    const auto head = [&](const formats::SignalType& type, const float state, const float draw) {
        SignalHead h;
        h.type = &type;
        h.state = state;
        h.draw_state = draw;
        return h;
    };
    const std::vector<SignalHead> heads{head(info, 7.0f, 1.0f), head(normal, 0.0f, 0.0f), head(normal, 0.0f, 1.0f), head(normal, 0.0f, 1.0f)};
    simulation::StrongestHead s;
    check(!s.head(), "no head, no mark");
    for (const auto& h : heads) s.add(h);
    check(s.head() == &heads[2] && s.number() == 0, "of equal NORMAL heads the first that lights something");
}

void cab() {
    using L = simulation::CabLight;
    const L wanted[] = {L::red, L::red_yellow, L::white, L::yellow, L::yellow, L::yellow, L::green, L::green, L::none, L::none};
    const char* names[] = {"", "К", "КЖ", "Б", "Ж", "З"};
    for (std::uint32_t a = 0; a < std::size(wanted); ++a) {
        check(simulation::cab_light(a) == wanted[a], "the cab signal's light of aspect " + std::to_string(a));
        if (a < 8) check(tests::before::cab_name(a) == names[static_cast<int>(simulation::cab_light(a))], "as the drive card named it, " + std::to_string(a));
    }
    check(simulation::cab_aspect({}) == 0 && simulation::cab_aspect({.valid = true, .aspect = SignalAspect::clear_1}) == 6, "the cab's number: 0 without a signal ahead");
}

// The scripts' questions of a mast, by any states: as they were asked before.
// A cab's light by the code in the rails, where openRTS codes them.
void coded() {
    using simulation::TrackCode;
    check(simulation::coded_aspect(TrackCode::green, 6) == 6 && simulation::coded_aspect(TrackCode::green, 5) == 7, "З: the signal's own number when it is a green too");
    check(simulation::coded_aspect(TrackCode::yellow, 4) == 4 && simulation::coded_aspect(TrackCode::yellow, 7) == 3, "Ж");
    check(simulation::coded_aspect(TrackCode::red_yellow, 7) == 1 && simulation::coded_aspect(TrackCode::none, 7) == 8, "КЖ, no code");
    simulation::CabCodeLight cab;
    check(cab.aspect({}, 4) == 4, "not given: the signal's");
    check(cab.aspect({.given = true, .code = TrackCode::none}, 1) == 2, "no code: Б");
    check(cab.aspect({.given = true, .code = TrackCode::red_yellow}, 7) == 1, "КЖ");
    check(cab.aspect({.given = true, .code = TrackCode::none}, 7) == 0, "no code after КЖ: К");
    check(cab.aspect({.given = true, .code = TrackCode::green}, 1) == 7 && cab.aspect({.given = true, .code = TrackCode::none}, 1) == 2, "a code after it: Б again");
    cab.aspect({.given = true, .code = TrackCode::red_yellow}, 1);
    check(cab.aspect({}, 7) == 7 && cab.aspect({.given = true, .code = TrackCode::none}, 7) == 2, "out of the zone it is forgotten");
}

void neighbours() {
    formats::SignalType types[5];
    for (int f = 0; f < 5; ++f) types[f].function = static_cast<formats::SignalFunction>(f + 1);
    std::mt19937 random(28);
    std::size_t asked = 0;
    for (int round = 0; round < 2000; ++round) {
        std::vector<SignalHead> heads(1 + random() % 6);
        std::vector<std::uint32_t> object;
        for (std::uint32_t h = 0; h < heads.size(); ++h) {
            heads[h].type = random() % 9 == 0 ? nullptr : &types[random() % 5];
            heads[h].state = static_cast<float>(static_cast<int>(random() % 21)) * 0.5f;
            object.push_back(h);
        }
        for (int fn = 0; fn <= 5; ++fn) {
            const auto of = [&](const std::uint32_t h) { return tests::before::function_of(heads[h]) == fn; };
            float high = 0.0f, low = 100.0f;
            const bool any = simulation::highest_state(heads, object, of, high);
            const bool some = simulation::lowest_state(heads, object, of, low);
            check(tests::before::Asked{any, high} == tests::before::next_lr(heads, object, fn), "the strongest of a mast's heads");
            check(tests::before::Asked{some, some ? low : 0.0f} == tests::before::next_mr(heads, object, fn), "the weakest of a mast's heads");
            for (const auto self : object) {
                float own = -1.0f, before = 100.0f;
                (void)simulation::highest_state(heads, object, [&](const std::uint32_t h) { return h != self && of(h); }, own);
                const bool there = simulation::lowest_state(heads, std::span(object).first(self), of, before);
                check(own == tests::before::this_lr(heads, object, self, fn), "the strongest of its own mast's other heads");
                check((there ? before : 0.0f) == tests::before::this_mr(heads, object, self, fn), "the weakest of its own mast's heads before it");
                ++asked;
            }
        }
    }
    check(asked > 10000, "asked often enough");
}

// ---- openRTS's signalling answering for a head ------------------------------

// A straight 5 km track, three NORMAL signals facing forward at 1000, 2000 and 3000 m. The script: STOP with its
// block taken, APPROACH_1 before a STOP, else CLEAR_2.
struct Line {
    std::unique_ptr<simulation::TrackNetwork> network;
    std::shared_ptr<formats::SignalConfig> config;
    std::shared_ptr<formats::SignalScriptFile> scripts;
    std::vector<formats::WorldObjectPlacement> signals;
};
Line line() {
    Line out;
    std::string placements;
    for (int i = 0; i < 10; ++i) placements += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(i * 500.0) + " 0 0 0 ";
    const std::string database = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
                                 "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 10 " + placements
        + ") TrItemRefs ( 3 TrItemRef ( 0 ) TrItemRef ( 1 ) TrItemRef ( 2 ) ) ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
          "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
          "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
          ") TrItemTable ( 3\n"
          "SignalItem ( TrItemId ( 0 ) TrItemSData ( 1000 00000002 ) TrSignalType ( 00000000 0 0 TestHead ) )\n"
          "SignalItem ( TrItemId ( 1 ) TrItemSData ( 2000 00000002 ) TrSignalType ( 00000000 0 0 TestHead ) )\n"
          "SignalItem ( TrItemId ( 2 ) TrItemSData ( 3000 00000002 ) TrSignalType ( 00000000 0 0 TestHead ) )\n"
          ") )\n";
    const std::string sections = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n"
                                 "    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n";
    auto library = formats::parse_track_sections(sections);
    auto db = formats::parse_track_database(database);
    if (!library.ok() || !db.ok()) return out;
    out.config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 1 LightsTabEntry ( "Red Light" colour ( 255 255 0 0 ) ) )
SignalTypes ( 1
	SignalType ( "TestHead"
		SignalFnType ( NORMAL )
		SignalLights ( 1 SignalLight ( 0 "Red Light" Position ( 0 3 0 ) Radius ( 0.1 ) ) )
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 0 ) ) )
			SignalDrawState ( 1 "Yellow" )
			SignalDrawState ( 2 "Green" )
		)
		SignalAspects ( 3
			SignalAspect ( STOP "Red" )
			SignalAspect ( APPROACH_1 "Yellow" SpeedKPH ( 60 ) )
			SignalAspect ( CLEAR_2 "Green" )
		)
		SignalNumClearAhead ( 2 )
	)
)
SignalShapes ( 1
	SignalShape ( "test.s" "Test" SignalSubObjs ( 1 SignalSubObj ( 0 "HEAD" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestHead" ) ) ) )
)
ScriptFiles ( ScriptFile ( sigscr.dat ) )
)"));
    out.scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(R"(  header line padding for the 32-character start of the search
SCRIPT TestHead
	extern float block_state ();
	extern float next_sig_lr ();
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	state = SIGASP_STOP;
	if (block_state () ==# BLOCK_CLEAR)
	{
		if (next_sig_lr (SIGFN_NORMAL) ==# SIGASP_STOP)
		{
			state = SIGASP_APPROACH_1;
		}
		else
		{
			state = SIGASP_CLEAR_2;
		}
	}
	draw_state = def_draw_state (state);
)", out.config.get()));
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = "test.s"};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        out.signals.push_back(placement);
    }
    out.network = std::make_unique<simulation::TrackNetwork>(std::move(db), std::move(library));
    return out;
}

const std::string engine_text = R"(Wagon ( loco Type ( Engine ) Mass ( 80t ) Size ( 3m 4m 20m ) WheelRadius ( 0.6m )
    Coupling ( Spring ( Stiffness ( 1e6 1e6 ) Damping ( 1e6 1e6 ) Break ( 1e7 1e7 ) r0 ( 0.1m 0.1m ) ) )
    Friction ( 1000 1 0 0 1 ) Adheasion ( 0.2 0.3 2 0 )
    BrakeEquipmentType ( "Triple_valve, Auxilary_reservoir" ) BrakeSystemType ( "Air_single_pipe" )
    MaxBrakeForce ( 100kN ) TripleValveRatio ( 2.5 ) MaxReleaseRate ( 20 ) MaxApplicationRate ( 30 )
    MaxAuxilaryChargingRate ( 2 ) BrakeCylinderPressureForMaxBrakeBrakeForce ( 55 ) )
Engine ( loco Type ( Electric ) MaxPower ( 2000kW ) MaxForce ( 200kN ) MaxVelocity ( 100km/h ) AirBrakesMainResVolume ( 30 ) ))";

// The game's way: a train before the first signal, the second one openRTS's.
void answered_before_a_train() {
    auto made = line();
    check(made.network && made.config->ok() && made.scripts->scripts.size() == 1 && made.scripts->scripts.front().ok(), "the made-up line");
    if (!made.network) return;
    simulation::SignalSystem system(*made.network, made.config, made.scripts, made.signals);
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    std::string error;
    check(train.place(*made.network, 1, 500.0, true, &error), "train placed: " + error);
    const simulation::Train* trains[] = {&train};
    const auto step = [&] { system.update(trains, simulation::train_step); };
    step();
    check(system.heads()[1].answerer == SignalAnswerer::map, "a head is the map's unless told otherwise");
    check(!system.answer(1, {.aspect = SignalAspect::stop, .draw_state = 0}), "no answer for a head of the map's");
    const auto as_the_map = system.heads()[1].state;
    system.set_answerer(1, SignalAnswerer::openrts);
    step();
    check(system.heads()[1].state == as_the_map, "until it is answered it shows what it showed");

    check(system.answer(1, {.aspect = SignalAspect::stop, .draw_state = 0, .speed = 0.0f}), "openRTS answers for it");
    step();
    check(system.heads()[1].aspect() == SignalAspect::stop && system.heads()[1].draw_state == 0.0f && system.heads()[1].speed == 0.0f, "its script does not run: the answer stands");
    check(system.heads()[0].aspect() == SignalAspect::approach_1, "the map's script before it sees the STOP");
    check(system.answer(1, {.aspect = SignalAspect::stop_and_proceed, .draw_state = 0}), "a red as RTS's STOP_AND_PROCEED");
    step();
    check(system.heads()[0].aspect() == SignalAspect::clear_2, "the script before it asks for STOP only, as it would of a neighbour of the map's");
    system.set_override(1, {.aspect = SignalAspect::clear_2, .draw_state = 2});
    step();
    check(system.heads()[1].aspect() == SignalAspect::stop_and_proceed, "an override does not change it");
    system.clear_override(1);

    // Beyond the first signal the train sees the answer.
    check(train.place(*made.network, 1, 1500.0, true, &error), "train placed further: " + error);
    check(system.answer(1, {.aspect = SignalAspect::approach_1, .draw_state = 1, .speed = 11.0f}), "answered again");
    step();
    const auto ahead = system.ahead(train);
    check(ahead.valid && ahead.head == 1 && ahead.aspect == SignalAspect::approach_1 && ahead.speed == 11.0f, "the train sees openRTS's answer ahead");
    const auto positions = system.positions_ahead(train);
    check(!positions.empty() && positions.front().aspect[0] == 3 && positions.front().speed == 11.0f, "ALSN's array too");
    check(simulation::cab_aspect(ahead) == 3, "and the cab");

    system.set_answerer(1, SignalAnswerer::map);
    step();
    check(system.heads()[1].aspect() == SignalAspect::clear_2 || system.heads()[1].aspect() == SignalAspect::approach_1, "back to the map its script runs");
    check(system.heads()[1].speed != 11.0f, "nothing of the answer is left");
}

// The server's way: units by the dispatcher's modes.
void answered_on_the_server() {
    auto made = line();
    if (!made.network) return;
    simulation::SignalSystem system(*made.network, made.config, made.scripts, made.signals);
    system.set_dispatched(true);
    check(system.unit_count() == 3, "three units");
    if (system.unit_count() != 3) return;
    for (std::uint32_t u = 0; u < 3; ++u) system.set_unit_mode(u, simulation::UnitMode::automatic);
    const auto steps = [&](const int n) { for (int k = 0; k < n; ++k) system.update({}, simulation::train_step); };
    steps(4);
    check(system.unit_aspect(0) == SignalAspect::clear_2 && system.unit_aspect(1) == SignalAspect::clear_2, "the line as the map has it");

    system.set_answerer(1, SignalAnswerer::openrts);
    steps(4);
    check(system.unit_aspect(1) == SignalAspect::clear_2, "until it is answered it shows what it showed");
    check(system.answer(1, {.aspect = SignalAspect::stop, .draw_state = 0}), "openRTS answers for it");
    check(system.unit_aspect(1) == SignalAspect::stop, "the unit's aspect at once");
    steps(1);
    check(system.unit_aspect(0) == SignalAspect::approach_1, "the unit before it at the next step");
    steps(10);
    check(system.heads()[1].aspect() == SignalAspect::stop && system.heads()[1].draw_state == 0.0f, "no step runs its script");
    system.hold_aspect(1, SignalAspect::clear_2, true);
    check(system.unit_aspect(1) == SignalAspect::stop && !system.unit_held(1) && !system.unit_pinned(1), "the dispatcher's held aspect is not for it");
    system.set_unit_mode(1, simulation::UnitMode::manual);
    check(system.unit_aspect(1) == SignalAspect::stop && system.answer(1, {.aspect = SignalAspect::approach_1, .draw_state = 1}) &&
              system.unit_aspect(1) == SignalAspect::approach_1,
          "whatever its unit's mode");
    steps(1);
    check(system.unit_aspect(0) == SignalAspect::clear_2 && system.unit_next(0) == std::optional<std::uint32_t>(1), "the unit before it follows, its next signal the same");

    system.set_unit_mode(1, simulation::UnitMode::automatic);
    system.set_answerer(1, SignalAnswerer::map);
    check(system.unit_aspect(1) == SignalAspect::clear_2, "back to the map it runs at once");
}

// ---- the sources ------------------------------------------------------------

// Nobody but the signal system takes a head's state, draw state or flash timer by itself: a variable called
// head, or an element of heads / heads(). net/ is left out: its heads are the network's own structure.
void sources() {
    const std::filesystem::path source(OPENRTS_SOURCE_DIR);
    const std::regex taken(R"((^|[^A-Za-z0-9_])(head|heads_?(\(\))?\[[^;=]*\])(\.|->)(state|draw_state|flash_timer)\b(?!\s*=[^=]))");
    for (const char* text : {"if (head.state > 1)", "x = signals->heads()[h].draw_state;", "heads[*best].flash_timer < on", "(head->draw_state == 1.0f)"})
        check(std::regex_search(text, taken), std::string("a field taken: ") + text);
    for (const char* text : {"head.state = 1.0f;", "reading_of(head).state", "reading_of(heads[h]).draw_state", "head.states", "ahead.state"})
        check(!std::regex_search(text, taken), std::string("no field taken: ") + text);
    std::size_t files = 0;
    for (const char* folder : {"arm", "diagram", "dispatch", "editor", "game", "mods", "server", "signalling", "simulation", "tools", "trackmap", "trainplugin", "viewer", "include"}) {
        std::error_code error;
        for (auto it = std::filesystem::recursive_directory_iterator(source / folder, error); !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
            const auto extension = it->path().extension();
            if (!it->is_regular_file() || (extension != ".cpp" && extension != ".hpp")) continue;
            const auto name = it->path().filename().string();
            if (name == "signals.cpp" || name == "signal_reading.cpp" || name == "signal_reading.hpp") continue;
            ++files;
            std::ifstream f(it->path(), std::ios::binary);
            std::string text;
            for (std::size_t number = 1; std::getline(f, text); ++number) {
                if (text.find("head") == std::string::npos || !std::regex_search(text, taken)) continue;
                check(false, it->path().lexically_relative(source).generic_string() + ":" + std::to_string(number) +
                                 " takes a head's fields by itself; simulation/signal_reading.hpp reads them: " + text);
            }
        }
    }
    check(files > 300, "the sources were looked through: " + std::to_string(files));
}

// ---- the new reading against the old formulas, on a route with trains --------

struct Compared {
    std::size_t looks = 0, heads = 0, marks = 0, units = 0, lit = 0, bad = 0;
};
void compare(const simulation::SignalSystem& system, Compared& c) {
    const auto& heads = system.heads();
    const auto wrong = [&](const std::string& what, const std::uint32_t h) {
        if (++c.bad <= 5) check(false, what + ", item " + std::to_string(heads[h].track_item));
        else ++failures;
    };
    ++c.looks;
    for (std::uint32_t h = 0; h < heads.size(); ++h) {
        const auto& head = heads[h];
        ++c.heads;
        const auto shown = simulation::reading_of(head);
        const auto* picture = simulation::head_picture(head);
        std::vector<std::uint32_t> burning;
        if (picture)
            for (const auto& lit : picture->lights)
                if (simulation::lamp_burns(head, lit.flashing)) burning.push_back(lit.light);
        c.lit += burning.size();
        if (burning != tests::before::drawn_lights(head)) wrong("the lamps drawn", h);
        if ((picture ? picture->name : std::string("dark")) != tests::before::lit_name(head)) wrong("the draw state's name", h);
        if (shown.aspect() != tests::before::aspect(head) || shown.speed != head.speed || shown.state != head.state || shown.draw_state != head.draw_state) wrong("the numbers", h);
        if (simulation::lamp_burns(head, true) != tests::before::flash_lit(head)) wrong("the flash", h);
    }
    for (const auto& object : system.objects()) {
        if (object.heads.empty()) continue;
        // By the way they face, and all together, as the map and the profile strip ask.
        std::vector<std::uint32_t> ways[3];
        for (const auto h : object.heads) {
            ways[heads[h].forward ? 0 : 1].push_back(h);
            ways[2].push_back(h);
        }
        for (const auto& way : ways) {
            if (way.empty()) continue;
            ++c.marks;
            simulation::StrongestHead strongest;
            for (const auto h : way) strongest.add(heads[h]);
            const auto& marked = strongest.head() ? *strongest.head() : heads[way.front()];
            if (std::pair{simulation::reading_of(marked).number(), simulation::head_dark(marked)} != tests::before::map_mark(heads, way)) wrong("the map's square", way.front());
            for (int aspect = 0; aspect <= 7; ++aspect) {
                simulation::StrongestHead at;
                for (const auto h : object.heads)
                    if (simulation::reading_of(heads[h]).number() == aspect) at.add(heads[h]);
                if ((at.head() && simulation::head_dark(*at.head())) != tests::before::profile_dark(heads, object.heads, aspect)) wrong("the profile strip's lamp", way.front());
            }
        }
    }
    for (std::uint32_t u = 0; u < system.unit_count(); ++u) {
        // A held aspect is the dispatcher's word; a type shown as normal counts at the steps' runs only.
        if (system.unit_held(u) || !system.shown_as_normal_types().empty()) continue;
        ++c.units;
        if (static_cast<int>(system.unit_aspect(u)) != std::clamp(tests::before::unit_best(heads, system.unit_heads(u)), 0, 9)) wrong("the unit's aspect", system.unit_heads(u).empty() ? 0 : system.unit_heads(u).front());
    }
}

struct Recorder final : server::Transport {
    void send(server::ConnectionId, net::Bytes) override {}
    void send_message(server::ConnectionId, std::uint32_t, net::Bytes) override {}
    void close(server::ConnectionId) override {}
};

void on_a_route(const std::filesystem::path& root, const std::string& route_id, const double minutes, const std::uint32_t seed) {
    const auto data = tests::test_temp_folder("signal_reading");
    std::string error;
    auto route = server::ServerRoute::load(root, route_id, error, data);
    if (!route || !route->signals()) {
        std::cout << "signal reading: " << route_id << " not installed (" << error << "), skipped\n";
        return;
    }
    auto& network = route->network();
    auto& signals = *route->signals();
    std::mt19937 random(seed);
    std::vector<const SignalHead*> before; // train signals with 150 m of track before them
    for (const auto& head : signals.heads()) {
        if (!head.placed || !head.type || head.type->function != formats::SignalFunction::normal) continue;
        simulation::TrackTraveller back(network, head.node, head.offset, !head.forward);
        if (back.move(150.0).ok()) before.push_back(&head);
    }
    check(before.size() > 50, "train signals on " + route_id);
    if (before.empty()) return;
    const auto place_before = [&](const SignalHead& head) {
        simulation::TrackTraveller back(network, head.node, head.offset, !head.forward);
        (void)back.move(100.0);
        return simulation::TrackLocation{.node = back.node(), .offset = back.offset(), .forward = !back.forward()};
    };

    // The game's way: the trains' chains and the free heads, trains put before other signals every second.
    Compared game;
    {
        signals.set_dispatched(false);
        const auto engine = formats::parse_wagon(engine_text);
        std::vector<std::unique_ptr<simulation::Train>> trains;
        std::vector<const simulation::Train*> list;
        for (int k = 0; k < 12; ++k) {
            trains.push_back(std::make_unique<simulation::Train>(std::vector<simulation::CarSetup>{{.definition = &engine}}));
            list.push_back(trains.back().get());
        }
        for (int step = 0; step < 1200; ++step) {
            if (step % 20 == 0)
                for (auto& train : trains) {
                    const auto at = place_before(*before[random() % before.size()]);
                    (void)train->place(network, at.node, at.offset, at.forward, &error);
                }
            signals.update(list, simulation::train_step);
            if (step % 7 == 0) compare(signals, game);
        }
    }

    // The server's way: trains it drives and a dispatcher's orders to any signals.
    Compared served;
    std::size_t driven = 0, orders = 0;
    {
        Recorder rec;
        server::ServerOptions options;
        options.route_id = route_id;
        options.counts = route->counts();
        signals.set_dispatched(true);
        server::GameServer game_server(rec, options, network, &signals);
        game_server.set_content(&route->vfs(), route->route_path(), &route->route_database());
        std::string consist;
        for (const auto& name : route->consist_names())
            if (name.find("ED9M-0032 8 vag") != std::string::npos) consist = name;
        if (consist.empty() && !route->consist_names().empty()) consist = route->consist_names().front();
        for (std::uint32_t tries = 0; tries < 60 && driven < 16; ++tries) {
            auto made = server::train_at(*route, consist, place_before(*before[random() % before.size()]), 2001 + 2 * tries, error);
            const auto id = made ? game_server.add_train(std::move(*made), error) : std::nullopt;
            if (id && game_server.set_kind(*id, 2, error) && game_server.traffic_go(*id, true, error)) ++driven;
        }
        double next_look = 0.0, next_order = 0.0;
        for (double now = 0.05; now < minutes * 60.0; now += 0.05) {
            if (now >= next_order) {
                next_order += 1.0;
                for (int k = 0; k < 12; ++k, ++orders) {
                    const auto unit = static_cast<std::uint32_t>(random() % signals.unit_count());
                    const auto what = random() % 10;
                    if (what < 5) signals.set_unit_mode(unit, simulation::UnitMode::open);
                    else if (what < 8) signals.set_unit_mode(unit, simulation::UnitMode::automatic);
                    else if (what < 9) signals.set_unit_mode(unit, simulation::UnitMode::manual);
                    else signals.hold_aspect(unit, static_cast<SignalAspect>(random() % 8), true);
                }
            }
            game_server.tick(now);
            (void)game_server.take_log();
            if (now >= next_look) {
                next_look += 1.0;
                compare(signals, served);
            }
        }
    }
    for (const auto* c : {&game, &served})
        std::cout << "signal reading: " << route_id << (c == &game ? ", the game's way" : ", the server's way") << ": looks " << c->looks << ", heads read " << c->heads << ", lamps burning "
                  << c->lit << ", marks " << c->marks << ", units " << c->units << ", different from before " << c->bad << '\n';
    std::cout << "signal reading: " << route_id << ": trains the server drove " << driven << ", orders " << orders << '\n';
    check(game.lit > 0 && served.lit > 0 && served.units > 0 && driven > 0, "the reading was compared on " + route_id);
    std::error_code ignored;
    std::filesystem::remove_all(data, ignored);
}

} // namespace

int main(int argc, char* argv[]) {
    one_head();
    strongest_head();
    cab();
    coded();
    neighbours();
    answered_before_a_train();
    answered_on_the_server();
    if (argc < 2) sources();
    if (argc > 3) {
        on_a_route(argv[1], argv[2], std::atof(argv[3]), argc > 4 ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 28u);
    } else if (argc > 1) {
        on_a_route(argv[1], "Kuban_RTS", 5.0, 28);
        on_a_route(argv[1], "Novokuznetsk", 3.0, 28);
    }
    if (failures == 0) std::cout << "signal reading: ok\n";
    return failures == 0 ? 0 : 1;
}
