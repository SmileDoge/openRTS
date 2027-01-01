// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Signals: the RTS script compiler (text assembly as RTS writes it), the VM
// rules, and the signal system on a synthetic track with a train.
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/core/virtual_path.hpp>
#include <openrts/formats/rolling_stock.hpp>
#include <openrts/formats/route_database.hpp>
#include <openrts/formats/route_world.hpp>
#include <openrts/formats/signal_config.hpp>
#include <openrts/formats/signal_script.hpp>
#include <openrts/formats/track_database.hpp>
#include <openrts/formats/track_sections.hpp>
#include <openrts/simulation/dispatcher.hpp>
#include <openrts/simulation/signals.hpp>
#include <openrts/simulation/track_network.hpp>
#include <openrts/simulation/train.hpp>
#include <openrts/simulation/train_route.hpp>

namespace {

using namespace openrts;
using formats::SignalAspect;

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

// T_Head_YG of TestRoute_RTS and the assembly RTS wrote for it.
const std::string yg_source = R"(  header line padding for the 32-character start of the search
SCRIPT T_Head_YG

	extern float	block_state ();
	extern float	next_sig_lr ();
	extern float	def_draw_state ();
	extern float	state;
	extern float	draw_state;
	extern float	enabled;
	float		next_state;

	state = SIGASP_STOP_AND_PROCEED;
	next_state = next_sig_lr (SIGFN_NORMAL);
	if ((next_state ==# SIGASP_STOP_AND_PROCEED) || (next_state ==# SIGASP_RESTRICTING))
	{
		state = SIGASP_APPROACH_1;
	}
	else
	{
		state = SIGASP_CLEAR_2;
	}
	draw_state = def_draw_state (state);
	if (state >=# SIGASP_APPROACH_1)
	{
		if (next_state ==# SIGASP_APPROACH_2)
		{
			draw_state = 3;
		}
		else if ((next_state ==# SIGASP_APPROACH_3) || (next_state ==# SIGASP_CLEAR_1))
		{
			draw_state = 4;
		}
	}
)";

const std::string yg_assembly =
    "MOV BX,1\r\nMOV state,BX\r\nMOV BX,1\r\nPUSH BX\r\nCALL next_sig_lr,BX\r\nMOV next_state,BX\r\nMOV AX,next_state\r\n"
    "MOV BX,1\r\nCMPE AX,BX\r\nMOV BX,next_state\r\nMOV CX,2\r\nCMPE BX,CX\r\nOR AX,BX\r\nJZ if0\r\nMOV BX,3\r\n"
    "MOV state,BX\r\nJMP else0\r\n:if0\r\nMOV BX,7\r\nMOV state,BX\r\n:else0\r\nMOV BX,state\r\nPUSH BX\r\n"
    "CALL def_draw_state,BX\r\nMOV draw_state,BX\r\nMOV AX,state\r\nMOV BX,3\r\nCMPGE AX,BX\r\nJZ if0\r\n"
    "MOV AX,next_state\r\nMOV BX,4\r\nCMPE AX,BX\r\nJZ if1\r\nMOV BX,3\r\nMOV draw_state,BX\r\nJMP else1\r\n:if1\r\n"
    "MOV AX,next_state\r\nMOV BX,5\r\nCMPE AX,BX\r\nMOV BX,next_state\r\nMOV CX,6\r\nCMPE BX,CX\r\nOR AX,BX\r\n"
    "JZ if2\r\nMOV BX,4\r\nMOV draw_state,BX\r\nJMP else2\r\n:if2\r\n:else2\r\n:else1\r\nJMP else0\r\n:if0\r\n:else0\r\n";

void test_compiler() {
    const auto file = formats::compile_signal_scripts(yg_source);
    check(file.scripts.size() == 1, "one script");
    if (file.scripts.empty()) return;
    const auto& script = file.scripts.front();
    check(script.ok(), "compiles: " + script.error);
    check(script.name == "t_head_yg", "script name lower-cased");
    {
        // The same file saved as UTF-16 with its mark (as sigcfg.dat is).
        std::string wide = "\xFF\xFE";
        for (const char c : yg_source) {
            wide.push_back(c);
            wide.push_back('\0');
        }
        const auto utf16 = formats::compile_signal_scripts(wide);
        check(utf16.scripts.size() == 1 && utf16.scripts.front().ok() && utf16.scripts.front().assembly == yg_assembly, "a UTF-16 script file compiles the same");
    }
    check(script.assembly == yg_assembly, "assembly as RTS writes it");
    // Repeated labels: the second `JZ if0` jumps to the second `:if0`.
    std::vector<std::uint32_t> jz;
    for (std::size_t i = 0; i < script.code.size(); ++i) {
        if (script.code[i].op == formats::SignalOp::jz) jz.push_back(script.code[i].target);
    }
    // JZ if0 (the first :if0), JZ if0 (the second :if0, at the end), then
    // JZ if1 and JZ if2 in between.
    check(jz.size() == 4 && jz[0] < jz[2] && jz[2] < jz[3] && jz[3] < jz[1], "repeated labels resolve in order");

    // `a || b && c` is (a || b) && c: equal precedence, left to right.
    const auto precedence = formats::compile_signal_scripts(R"(  header line padding for the 32-character start of the search
SCRIPT P
	extern float state;
	float a;
	float b;
	float c;
	state = a || b && c;
)");
    check(!precedence.scripts.empty() && precedence.scripts.front().assembly
              == "MOV BX,a\r\nMOV CX,b\r\nOR BX,CX\r\nMOV CX,c\r\nAND BX,CX\r\nMOV state,BX\r\n",
          "|| and && share a precedence, applied left to right");
    // a, b and c are read before any write: the static check sees it.
    check(!precedence.scripts.empty() && precedence.scripts.front().reads_stale_local, "stale local detected");
}

// A straight 5 km track with three NORMAL signals facing forward.
std::unique_ptr<simulation::TrackNetwork> signal_track() {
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
    if (!library.ok() || !db.ok()) return nullptr;
    return std::make_unique<simulation::TrackNetwork>(std::move(db), std::move(library));
}

const std::string test_config = R"(SIMISA@@@@@@@@@@JINX0G0t______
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
)";

const std::string test_scripts = R"(  header line padding for the 32-character start of the search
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
)";

const std::string engine_text = R"(Wagon ( loco Type ( Engine ) Mass ( 80t ) Size ( 3m 4m 20m ) WheelRadius ( 0.6m )
    Coupling ( Spring ( Stiffness ( 1e6 1e6 ) Damping ( 1e6 1e6 ) Break ( 1e7 1e7 ) r0 ( 0.1m 0.1m ) ) )
    Friction ( 1000 1 0 0 1 ) Adheasion ( 0.2 0.3 2 0 )
    BrakeEquipmentType ( "Triple_valve, Auxilary_reservoir" ) BrakeSystemType ( "Air_single_pipe" )
    MaxBrakeForce ( 100kN ) TripleValveRatio ( 2.5 ) MaxReleaseRate ( 20 ) MaxApplicationRate ( 30 )
    MaxAuxilaryChargingRate ( 2 ) BrakeCylinderPressureForMaxBrakeBrakeForce ( 55 ) )
Engine ( loco Type ( Electric ) MaxPower ( 2000kW ) MaxForce ( 200kN ) MaxVelocity ( 100km/h ) AirBrakesMainResVolume ( 30 ) ))";

void test_system() {
    auto network = signal_track();
    check(network != nullptr, "signal track builds");
    if (!network) return;
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    check(config->ok(), "test sigcfg: " + config->error);
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(test_scripts, config.get()));
    check(scripts->scripts.size() == 1 && scripts->scripts.front().ok(), "test script compiles");
    std::vector<formats::WorldObjectPlacement> signals;
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = "test.s"};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        signals.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, signals);
    check(system.heads().size() == 3 && system.stats().unplaced == 0, "three placed heads");

    // No train: every block clear, no chain, so next_sig_lr gives STOP.
    system.update({}, simulation::train_step);
    for (const auto& head : system.heads()) check(head.aspect() == SignalAspect::approach_1, "free-running: APPROACH_1");
    check(system.heads()[0].speed > 16.0f && system.heads()[0].speed < 17.0f, "def_draw_state sets the speed (60 km/h)");

    // A train before the first signal: the chain clears from the far end.
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    std::string error;
    check(train.place(*network, 1, 500.0, true, &error), "train placed: " + error);
    const simulation::Train* trains[] = {&train};
    // Just put down, before its first step: taken in by take_new with no
    // time passing, the signal ahead known at once (the DLLs' first step);
    // once known, take_new does nothing.
    check(!system.ahead(train).valid, "a train just put down: no signal ahead before the signals take it");
    check(system.take_new(trains), "take_new runs for a train it has not seen");
    check(system.ahead(train).valid && system.ahead(train).object == 0 && system.ahead(train).aspect == SignalAspect::clear_2,
          "after take_new the train sees the first signal at CLEAR_2");
    check(!system.take_new(trains), "take_new does nothing for a train it knows");
    system.update(trains, simulation::train_step);
    check(system.heads()[2].aspect() == SignalAspect::approach_1, "last signal: APPROACH_1 (nothing beyond)");
    check(system.heads()[1].aspect() == SignalAspect::clear_2, "middle signal: CLEAR_2");
    check(system.heads()[0].aspect() == SignalAspect::clear_2, "first signal: CLEAR_2");
    const auto ahead = system.ahead(train);
    check(ahead.valid && ahead.object == 0 && std::abs(ahead.distance - 500.0) < 1.0 && ahead.aspect == SignalAspect::clear_2,
          "the train sees the first signal 500 m ahead at CLEAR_2");
    check(ahead.head == 0, "the head that gives it: the first signal's");

    // Drive past the first signal: it goes to STOP behind the train (its
    // block is occupied) and the pass is reported.
    auto driver = simulation::attach_keyboard_driver(train);
    driver->reverser = 1;
    driver->throttle = driver->notches;
    std::vector<simulation::SignalPass> passes;
    for (int i = 0; i < 20 * 120 && train.front_end()->offset() < 1100.0; ++i) {
        train.step();
        system.update(trains, simulation::train_step);
        for (const auto& pass : system.take_passes()) passes.push_back(pass);
    }
    check(train.front_end()->offset() >= 1100.0, "the train passed the first signal");
    check(passes.size() == 1 && passes.front().object == 0 && !passes.front().at_danger(), "one pass, not at danger");
    check(system.heads()[0].aspect() == SignalAspect::stop, "the first signal is at STOP behind the train");
    check(system.block_state(0) == 1, "its block is occupied");
    check(system.ahead(train).object == 1, "the next signal is the middle one");

    // Backing off a metre: the train last moved towards its rear (half a
    // metre turns it; less is a creep, Train::move_and_update). Another
    // train then leaves the middle signal to the free run (next_sig_lr gives
    // STOP: APPROACH_1); the player's train still runs the pass ahead of its
    // front (0x508520), so the signal keeps its aspect for the train
    // (CLEAR_2) - as RTS shows a shunting signal at ЗИП after backing off.
    driver->throttle = 0;
    driver->reverser = 0;
    train.add_velocity(-static_cast<float>(train.speed()) - 0.5f);
    for (int i = 0; i < 40; ++i) train.step();
    train.add_velocity(-static_cast<float>(train.speed()));
    system.update(trains, simulation::train_step);
    check(system.heads()[1].aspect() == SignalAspect::approach_1, "not the player's: the middle signal runs free (APPROACH_1)");
    system.set_player([&](const simulation::Train& t) { return t.id() == train.id(); });
    system.update(trains, simulation::train_step);
    check(system.heads()[1].aspect() == SignalAspect::clear_2, "the player's train keeps the signal ahead of its front (CLEAR_2)");
    check(system.ahead(train).object != 1, "what the train obeys still comes from the end it moves towards");
}

// A head as the exit signals' scripts are: at STOP unless a train's way is
// reserved past it (`enabled`) and its block is clear.
const std::string exit_scripts = R"(  header line padding for the 32-character start of the search
SCRIPT TestHead
	extern float block_state ();
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	extern float enabled;
	state = SIGASP_STOP;
	if (enabled)
	{
		if (block_state () ==# BLOCK_CLEAR)
		{
			state = SIGASP_CLEAR_2;
		}
	}
	draw_state = def_draw_state (state);
)";

// A path that goes back (testers 2026-12-25: after coupling to cars ahead in
// a scenario the exit signal never opened for the train standing): the engine
// couples to the cars ahead of it, its way then goes out past the exit signal
// behind it.
// The signals look along the way the path goes, not the way the train last
// moved. `reverse_at`: the path's reverse point on the track; the engine at
// 500..520 m faces the cars standing at 300..500 m, the exit signal stands
// at 1000 m behind it.
void test_way_back(const double reverse_at, const std::string& what) {
    auto network = signal_track();
    if (!network) return;
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(exit_scripts, config.get()));
    check(scripts->scripts.size() == 1 && scripts->scripts.front().ok(), "the exit signal's script compiles");
    std::vector<formats::WorldObjectPlacement> placements;
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = "test.s"};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        placements.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, placements);
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    simulation::Train cars(std::vector<simulation::CarSetup>(10, simulation::CarSetup{.definition = &engine}));
    std::string error;
    check(train.place(*network, 1, 500.0, false, &error), what + ": the engine placed: " + error);
    check(cars.place(*network, 1, 300.0, false, &error), what + ": the cars placed: " + error);
    simulation::PathPlan plan{.name = "back", .start = {1, 520.0, false}, .points = {}};
    plan.points.push_back({.kind = simulation::PlanPointKind::reverse, .node = 1, .offset = reverse_at});
    plan.points.push_back({.kind = simulation::PlanPointKind::end, .node = 1, .offset = 4000.0});
    auto route = simulation::build_route(*network, plan);
    check(route.ok() && route.legs.size() == 2, what + ": the path there and back builds: " + route.error);
    simulation::Dispatcher dispatcher(*network);
    dispatcher.assign(train.id(), plan, route);
    dispatcher.set_player_service(train.id(), true);
    system.set_authority([&](const simulation::Train& t) { return dispatcher.reserved_way(t.id()); });
    system.set_player([&](const simulation::Train& t) { return t.id() == train.id(); });
    check(train.couple(cars, true, false, 0.0) && train.cars().size() == 11, what + ": the engine coupled to the cars ahead");
    const simulation::Train* trains[] = {&train};
    for (int i = 0; i < 40; ++i) {
        dispatcher.update(trains);
        system.update(trains, simulation::train_step);
    }
    const auto* p = dispatcher.progress(train.id());
    check(p && p->on_route && p->leg == 1 && !p->front_leads && std::abs(p->head - (520.0 - reverse_at)) < 1.0,
          what + ": standing with the cars, the train is on its way back (leg " + (p ? std::to_string(p->leg) : std::string("-")) + ", head "
              + (p ? std::to_string(p->head) : std::string("-")) + ")");
    check(system.heads()[0].aspect() == SignalAspect::clear_2, what + ": the exit signal opens for the train standing");
}

// Another train standing ahead (SignalSystem::other_train): openRTS's КЛУБ
// takes no codes of the signals beyond it (testers 2026-12-17).
void test_other_train() {
    auto network = signal_track();
    if (!network) return;
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(test_scripts, config.get()));
    simulation::SignalSystem system(*network, config, scripts, {});
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train back({{.definition = &engine}});
    simulation::Train front({{.definition = &engine}});
    std::string error;
    check(back.place(*network, 1, 500.0, true, &error), "other train: the back one placed: " + error);
    check(front.place(*network, 1, 800.0, true, &error), "other train: the front one placed: " + error);
    const simulation::Train* trains[] = {&back, &front};
    system.update(trains, simulation::train_step);
    const auto gap = [](const simulation::Train& a, const simulation::Train& b) {
        return b.rear_end()->offset() - a.front_end()->offset();
    };
    const auto ahead = system.other_train(back, true, 2000.0);
    check(ahead && std::abs(*ahead - gap(back, front)) < 0.5,
          "other train: the one ahead stands " + std::to_string(gap(back, front)) + " m beyond the front (" +
              (ahead ? std::to_string(*ahead) : std::string("none")) + ")");
    const auto behind = system.other_train(front, false, 2000.0);
    check(behind && std::abs(*behind - gap(back, front)) < 0.5, "other train: the one behind the rear, as far");
    check(!system.other_train(front, true, 2000.0), "other train: none ahead of the front one (its own cars not counted)");
    check(!system.other_train(back, true, gap(back, front) - 10.0), "other train: none within a shorter reach");
}

// Modes and overrides (0x499948, 0x508520): an override replaces the
// script's aspect; FAILED skips the script and lights nothing; a train in
// shunting mode gives its chain SHUNT, which turns proceed aspects into
// RESTRICTING.
void test_modes() {
    auto network = signal_track();
    if (!network) return;
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(test_scripts, config.get()));
    std::vector<formats::WorldObjectPlacement> signals;
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = "test.s"};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        signals.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, signals);
    system.update({}, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::approach_1, "modes: free-running APPROACH_1 to start with");

    system.set_override(0, {.aspect = SignalAspect::clear_2});
    system.update({}, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::clear_2, "an override's aspect replaces the script's");
    system.clear_override(0);
    system.update({}, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::approach_1, "cleared: the script decides again");

    system.set_override(1, {.mode = simulation::SignalMode::failed});
    system.update({}, simulation::train_step);
    check(static_cast<int>(system.heads()[1].state) == 9 && system.heads()[1].draw_state < 0.0f,
          "FAILED: no script, aspect FAILED, no lights");
    system.clear_override(1);
    system.update({}, simulation::train_step);
    check(system.heads()[1].aspect() == SignalAspect::approach_1 && system.heads()[1].mode == 0.0f, "FAILED cleared");

    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    std::string error;
    check(train.place(*network, 1, 500.0, true, &error), "modes: train placed: " + error);
    const simulation::Train* trains[] = {&train};
    system.update(trains, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::clear_2, "a train's chain: CLEAR_2");
    system.set_train_settings(train.id(), {.mode = simulation::SignalMode::shunt});
    system.update(trains, simulation::train_step);
    check(system.heads()[0].mode == 1.0f && system.heads()[0].aspect() == SignalAspect::restricting,
          "a shunting train: SHUNT, CLEAR_2 becomes RESTRICTING");
    check(system.ahead(train).aspect == SignalAspect::restricting, "and the train obeys RESTRICTING");
    system.set_train_settings(train.id(), {.mode = simulation::SignalMode::normal});
    system.update(trains, simulation::train_step);
    check(system.heads()[0].mode == 0.0f && system.heads()[0].aspect() == SignalAspect::clear_2, "back to NORMAL: CLEAR_2");
}

// The same head reading `enabled`, as the routes' scripts do: STOP unless
// the signal is enabled.
const std::string enabled_scripts = R"(  header line padding for the 32-character start of the search
SCRIPT TestHead
	extern float block_state ();
	extern float next_sig_lr ();
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	extern float enabled;
	state = SIGASP_STOP;
	if (enabled)
	{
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
	}
	draw_state = def_draw_state (state);
)";

// The RTS server's way (rts_server.exe, docs/reverse/dispatcher.md): signal
// units with the dispatcher's modes; a running head sees `enabled` = its
// mode and the units ahead.
void test_dispatched() {
    using simulation::UnitMode;
    auto network = signal_track();
    if (!network) return;
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(enabled_scripts, config.get()));
    check(scripts->scripts.size() == 1 && scripts->scripts.front().ok(), "the script reading enabled compiles");
    std::vector<formats::WorldObjectPlacement> signals;
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = "test.s"};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        signals.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, signals);
    system.set_dispatched(true);
    check(system.dispatched() && system.unit_count() == 3 && system.unit_items(1) == std::vector<std::uint32_t>{1} &&
              system.unit_of_item(2) == 2u,
          "dispatched: a unit per signal place, in the TDB's order");
    for (std::uint32_t u = 0; u < 3; ++u) {
        check(system.unit_mode(u) == UnitMode::manual && system.heads()[u].aspect() == SignalAspect::stop && system.heads()[u].enabled == 0.0f,
              "every unit manual at the start, its script run with enabled 0: STOP");
    }
    system.update({}, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::stop, "a manual unit runs no script");

    // Automatic block from the far end: each head sees the next unit.
    system.set_unit_mode(2, UnitMode::automatic);
    check(system.heads()[2].aspect() == SignalAspect::approach_1 && system.heads()[2].enabled == 2.0f,
          "the last unit under automatic block: APPROACH_1 (nothing beyond), enabled 2");
    system.set_unit_mode(1, UnitMode::automatic);
    check(system.heads()[1].aspect() == SignalAspect::clear_2, "the middle one sees the last at APPROACH_1: CLEAR_2");
    check(system.heads()[0].aspect() == SignalAspect::stop, "the first, manual, stays at STOP");

    // Open: its script runs with enabled 1.
    system.set_unit_mode(0, UnitMode::open);
    check(system.unit_mode(0) == UnitMode::open && system.heads()[0].aspect() == SignalAspect::clear_2 && system.heads()[0].enabled == 1.0f,
          "the first opened: CLEAR_2, enabled 1");

    // The last held at STOP by the dispatcher: the middle one follows at the
    // next step (it reads the unit ahead).
    system.hold_aspect(2, SignalAspect::stop, true);
    check(system.unit_pinned(2) && system.unit_mode(2) == UnitMode::manual, "held by the dispatcher: manual, pinned");
    system.update({}, simulation::train_step);
    check(system.heads()[1].aspect() == SignalAspect::approach_1, "the middle one sees it: APPROACH_1");
    // An aspect its type lacks: every head takes it, drawn as STOP.
    system.hold_aspect(2, SignalAspect::restricting, true);
    check(static_cast<int>(system.heads()[2].state) == 2 && system.heads()[2].draw_state == 0.0f,
          "RESTRICTING, which the type lacks: the aspect kept, STOP's draw state");
    system.update({}, simulation::train_step);
    check(system.heads()[1].aspect() == SignalAspect::clear_2, "the middle one sees RESTRICTING, not STOP: CLEAR_2");

    // A train passing the open first signal closes it (manual, STOP).
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    std::string error;
    check(train.place(*network, 1, 500.0, true, &error), "dispatched: train placed: " + error);
    const simulation::Train* trains[] = {&train};
    system.update(trains, simulation::train_step);
    check(system.heads()[0].aspect() == SignalAspect::clear_2 && system.unit_mode(0) == UnitMode::open, "open ahead of the train");
    auto driver = simulation::attach_keyboard_driver(train);
    driver->reverser = 1;
    driver->throttle = driver->notches;
    std::vector<std::uint32_t> closed;
    for (int i = 0; i < 20 * 120 && train.front_end()->offset() < 1100.0; ++i) {
        train.step();
        system.update(trains, simulation::train_step);
        for (const auto u : system.take_closed()) closed.push_back(u);
    }
    check(closed == std::vector<std::uint32_t>{0}, "the first unit closed as the train reached it");
    check(system.unit_mode(0) == UnitMode::manual && system.heads()[0].aspect() == SignalAspect::stop, "manual again: STOP behind the train");
    // The dispatched way keeps chains too, nothing evaluated (2026-11-30: a
    // train the server runs gave its DLLs' ALSN no signal): what the train
    // sees is the heads as the units set them.
    {
        const auto seen = system.ahead(train);
        const auto& positions = system.positions(train, true);
        bool same = true;
        if (seen.valid) {
            const auto h = system.objects()[seen.object].heads.front();
            same = seen.aspect == system.heads()[h].aspect();
        }
        check(same && (seen.valid == !positions.empty() || !seen.valid), "the dispatched way: the signals ahead as the units set them");
    }

    // Defaults (the route database's) back.
    system.set_defaults(0, {.mode = UnitMode::automatic});
    system.restore_defaults(0);
    check(system.unit_mode(0) == UnitMode::automatic && system.heads()[0].aspect() == SignalAspect::stop,
          "back to its default: automatic block, STOP with the train in its block");
    system.set_dispatched(false);
    system.update(trains, simulation::train_step);
    check(!system.dispatched() && system.ahead(train).valid, "off: the trains' chains again");
}

// A mast of two heads before a junction, one per way out (their links): a
// held aspect only the other way's head has goes to the set way's head as
// its nearest more restrictive one, the other way's head dark (testers
// 2026-12-12: CLEAR_2 asked, the main track's head went green and the side
// track's set route dark).
void test_hold_on_the_set_way() {
    // end 4 - [1: 1000 m, the mast at 500 m] - junction 2 - main [3] / side [5] - ends 6, 7.
    const std::string database =
        "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 7\n"
        "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 2 1 0 0 0 0 1 1 00 0 0 0 0 0 0 0 0 1 0 0 0 0 1 1 00 0 0 0 0 500 0 0 0 ) "
        "TrItemRefs ( 2 TrItemRef ( 0 ) TrItemRef ( 1 ) ) ) TrPins ( 1 1 TrPin ( 4 1 ) TrPin ( 2 1 ) ) )\n"
        "TrackNode ( 2 TrJunctionNode ( 0 7 0 ) UiD ( 0 0 9 0 0 0 0 0 1000 0 0 0 ) TrPins ( 1 2 TrPin ( 1 0 ) TrPin ( 3 1 ) TrPin ( 5 1 ) ) )\n"
        "TrackNode ( 3 TrVectorNode ( TrVectorSections ( 1 1 0 0 0 0 1 1 00 0 0 0 0 1000 0 0 0 ) ) TrPins ( 1 1 TrPin ( 2 0 ) TrPin ( 6 1 ) ) )\n"
        "TrackNode ( 4 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
        "TrackNode ( 5 TrVectorNode ( TrVectorSections ( 1 1 0 0 0 0 1 1 00 0 0 5 0 1000 0 0 0 ) ) TrPins ( 1 1 TrPin ( 2 0 ) TrPin ( 7 1 ) ) )\n"
        "TrackNode ( 6 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 3 0 ) ) )\n"
        "TrackNode ( 7 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 5 0 ) ) )\n"
        ") TrItemTable ( 2\n"
        "SignalItem ( TrItemId ( 0 ) TrItemSData ( 500 00000002 ) TrSignalType ( 00000000 0 0 TestHead ) TrSignalDirs ( 1 TrSignalDir ( 2 0 0 0 ) ) )\n"
        "SignalItem ( TrItemId ( 1 ) TrItemSData ( 500 00000002 ) TrSignalType ( 00000000 0 0 TestSide ) TrSignalDirs ( 1 TrSignalDir ( 2 0 1 0 ) ) )\n"
        ") )\n";
    const std::string sections = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n"
                                 "    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n";
    auto library = formats::parse_track_sections(sections);
    auto db = formats::parse_track_database(database);
    check(library.ok() && db.ok(), "the junction track parses");
    if (!library.ok() || !db.ok()) return;
    simulation::TrackNetwork network(std::move(db), std::move(library));
    const std::string config_text = R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 1 LightsTabEntry ( "Red Light" colour ( 255 255 0 0 ) ) )
SignalTypes ( 2
	SignalType ( "TestHead"
		SignalFnType ( NORMAL )
		SignalLights ( 1 SignalLight ( 0 "Red Light" Position ( 0 3 0 ) Radius ( 0.1 ) ) )
		SignalDrawStates ( 3
			SignalDrawState ( 0 "No" )
			SignalDrawState ( 1 "Yellow" DrawLights ( 1 DrawLight ( 0 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP "No" )
			SignalAspect ( APPROACH_1 "Yellow" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "TestSide"
		SignalFnType ( NORMAL )
		SignalLights ( 1 SignalLight ( 0 "Red Light" Position ( 0 2 0 ) Radius ( 0.1 ) ) )
		SignalDrawStates ( 2
			SignalDrawState ( 0 "No" )
			SignalDrawState ( 1 "Yellow" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP "No" )
			SignalAspect ( APPROACH_1 "Yellow" )
		)
	)
)
SignalShapes ( 1
	SignalShape ( "test.s" "Test" SignalSubObjs ( 2
		SignalSubObj ( 0 "HEAD1" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestHead" ) )
		SignalSubObj ( 1 "HEAD2" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestSide" ) ) ) )
)
ScriptFiles ( ScriptFile ( sigscr.dat ) )
)";
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(config_text));
    check(config->ok(), "the two-head sigcfg: " + config->error);
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(test_scripts, config.get()));
    std::vector<formats::WorldObjectPlacement> signals;
    formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = 0, .shape_file = "test.s"};
    placement.signal_units.push_back({.sub_object = 0, .track_item = 0});
    placement.signal_units.push_back({.sub_object = 1, .track_item = 1});
    signals.push_back(placement);
    simulation::SignalSystem system(network, config, scripts, signals);
    system.set_dispatched(true);
    check(system.heads().size() == 2 && system.unit_count() == 1 && system.heads()[0].links.size() == 1 && system.heads()[1].links.size() == 1,
          "one unit of two heads, one link each");
    if (system.heads().size() != 2 || system.unit_count() != 1) return;
    {
        auto head = system.heads()[0];
        head.draw_state = 0.0f;
        const bool no_dark = simulation::head_dark(head);
        head.draw_state = 1.0f;
        check(no_dark && !simulation::head_dark(head), "a draw state without lights (\"No\") dark, one with a light not");
    }

    // The side way set: CLEAR_2, which only the main way's head has, goes
    // to the side head as APPROACH_1.
    check(network.throw_junction(2, 1), "the junction set to the side way");
    system.update({}, simulation::train_step);
    system.hold_aspect(0, SignalAspect::clear_2, true);
    const auto& main = system.heads()[0];
    const auto& side = system.heads()[1];
    check(side.aspect() == SignalAspect::approach_1 && side.draw_state == 1.0f && !simulation::head_dark(side),
          "the side way set: its head shows APPROACH_1, the nearest it has to CLEAR_2");
    check(main.draw_state < 0.0f && simulation::head_dark(main), "the main way's head dark, not green");
    check(system.unit_aspect(0) == SignalAspect::approach_1, "the unit's aspect is the one shown");

    // The main way set: its own head takes CLEAR_2.
    check(network.throw_junction(2, 0), "the junction set to the main way");
    system.update({}, simulation::train_step);
    system.hold_aspect(0, SignalAspect::clear_2, true);
    check(system.heads()[0].aspect() == SignalAspect::clear_2 && system.heads()[0].draw_state == 2.0f && system.heads()[1].draw_state < 0.0f,
          "the main way set: its head green, the side head dark");
}

// A straight 5 km track, every signal facing forward: a train signal whose
// script does not read `enabled` at 1000 m, a repeater (DISTANCE) at
// 1800 m, the train signal it repeats at 2000 m.
std::unique_ptr<simulation::TrackNetwork> repeater_track() {
    std::string placements;
    for (int i = 0; i < 10; ++i) placements += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(i * 500.0) + " 0 0 0 ";
    const std::string database = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
                                 "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 10 " + placements
        + ") TrItemRefs ( 3 TrItemRef ( 0 ) TrItemRef ( 1 ) TrItemRef ( 2 ) ) ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
          "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
          "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
          ") TrItemTable ( 3\n"
          "SignalItem ( TrItemId ( 0 ) TrItemSData ( 1000 00000002 ) TrSignalType ( 00000000 0 0 TestPlain ) )\n"
          "SignalItem ( TrItemId ( 1 ) TrItemSData ( 1800 00000002 ) TrSignalType ( 00000000 0 0 TestRepeater ) )\n"
          "SignalItem ( TrItemId ( 2 ) TrItemSData ( 2000 00000002 ) TrSignalType ( 00000000 0 0 TestHead ) )\n"
          ") )\n";
    const std::string sections = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n"
                                 "    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n";
    auto library = formats::parse_track_sections(sections);
    auto db = formats::parse_track_database(database);
    if (!library.ok() || !db.ok()) return nullptr;
    return std::make_unique<simulation::TrackNetwork>(std::move(db), std::move(library));
}

// A repeater the dispatcher's way (testers 2026-12-12: Uspensk's Богурово,
// a train received on track 1, the exit signal red and its repeater green).
// Its script does not read `enabled`: it shows green when the next train
// signal shows more than RESTRICTING, else nothing. Manual, it was run once
// and kept that: closed by the train's head while the exit was still open,
// it stayed green after the exit closed. Now a manual unit that only
// repeats follows the signal ahead; a manual train signal still holds what
// its one run gave, and an aspect held on the repeater stays.
void test_manual_repeater() {
    using simulation::UnitMode;
    auto network = repeater_track();
    check(network != nullptr, "the repeater's track builds");
    if (!network) return;
    const std::string config_text = R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 1 LightsTabEntry ( "Red Light" colour ( 255 255 0 0 ) ) )
SignalTypes ( 3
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
			SignalAspect ( APPROACH_1 "Yellow" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "TestPlain"
		SignalFnType ( NORMAL )
		SignalLights ( 1 SignalLight ( 0 "Red Light" Position ( 0 3 0 ) Radius ( 0.1 ) ) )
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Yellow" DrawLights ( 1 DrawLight ( 0 ) ) )
			SignalDrawState ( 1 "Green" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( APPROACH_1 "Yellow" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "TestRepeater"
		SignalFnType ( DISTANCE )
		SignalLights ( 1 SignalLight ( 0 "Red Light" Position ( 0 3 0 ) Radius ( 0.1 ) ) )
		SignalDrawStates ( 2
			SignalDrawState ( 0 "No" )
			SignalDrawState ( 1 "Green" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "No" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
)
SignalShapes ( 3
	SignalShape ( "plain.s" "Plain" SignalSubObjs ( 1 SignalSubObj ( 0 "HEAD" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestPlain" ) ) ) )
	SignalShape ( "repeater.s" "Repeater" SignalSubObjs ( 1 SignalSubObj ( 0 "HEAD" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestRepeater" ) ) ) )
	SignalShape ( "test.s" "Test" SignalSubObjs ( 1 SignalSubObj ( 0 "HEAD" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "TestHead" ) ) ) )
)
ScriptFiles ( ScriptFile ( sigscr.dat ) )
)";
    const std::string scripts_text = enabled_scripts + R"(
SCRIPT TestPlain
	extern float next_sig_lr ();
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	state = SIGASP_APPROACH_1;
	if (next_sig_lr (SIGFN_NORMAL) ># SIGASP_RESTRICTING)
	{
		state = SIGASP_CLEAR_2;
	}
	draw_state = def_draw_state (state);

SCRIPT TestRepeater
	extern float next_sig_lr ();
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	state = SIGASP_STOP_AND_PROCEED;
	if (next_sig_lr (SIGFN_NORMAL) ># SIGASP_RESTRICTING)
	{
		state = SIGASP_CLEAR_2;
	}
	draw_state = def_draw_state (state);
)";
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(config_text));
    check(config->ok(), "the repeater's sigcfg: " + config->error);
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(scripts_text, config.get()));
    bool compiled = scripts->scripts.size() == 3;
    for (const auto& script : scripts->scripts) compiled = compiled && script.ok();
    check(compiled, "the repeater's scripts compile");
    std::vector<formats::WorldObjectPlacement> signals;
    const char* const shapes[] = {"plain.s", "repeater.s", "test.s"};
    for (std::uint32_t i = 0; i < 3; ++i) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = i, .shape_file = shapes[i]};
        placement.signal_units.push_back({.sub_object = 0, .track_item = i});
        signals.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, signals);
    system.set_dispatched(true);
    check(system.unit_count() == 3 && system.heads().size() == 3 && system.stats().unplaced == 0, "three units: a train signal, the repeater, its signal");
    if (system.unit_count() != 3 || system.heads().size() != 3) return;
    const auto& plain = system.heads()[0];
    const auto& repeater = system.heads()[1];
    const auto& repeated = system.heads()[2];
    const auto dark = [&] { return repeater.aspect() == SignalAspect::stop_and_proceed && simulation::head_dark(repeater); };
    const auto green = [&] { return repeater.aspect() == SignalAspect::clear_2 && !simulation::head_dark(repeater); };
    system.update({}, simulation::train_step);
    check(repeated.aspect() == SignalAspect::stop && dark() && system.unit_mode(1) == UnitMode::manual,
          "every unit manual: the exit at STOP, its repeater dark");
    check(plain.aspect() == SignalAspect::approach_1, "the train signal before them: APPROACH_1, as its one run gave");

    // The exit opened alone (the console's "open"): the manual repeater
    // lights, the manual train signal before it is not run.
    system.set_unit_mode(2, UnitMode::open);
    system.update({}, simulation::train_step);
    check(repeated.aspect() == SignalAspect::approach_1, "the exit opened: APPROACH_1");
    check(green() && system.unit_mode(1) == UnitMode::manual && repeater.enabled == 0.0f && system.unit_aspect(1) == SignalAspect::clear_2,
          "its repeater, manual, follows it: green");
    check(plain.aspect() == SignalAspect::approach_1 && system.unit_mode(0) == UnitMode::manual,
          "a manual train signal still holds what its one run gave");
    system.set_unit_mode(2, UnitMode::manual);
    system.update({}, simulation::train_step);
    check(repeated.aspect() == SignalAspect::stop && dark(), "the exit closed: its repeater dark");

    // A route opens both; the train's head closes the repeater while the
    // exit is still open, then the route ends and the exit closes.
    system.set_unit_mode(1, UnitMode::open);
    system.set_unit_mode(2, UnitMode::open);
    const auto engine = formats::parse_wagon(engine_text);
    simulation::Train train({{.definition = &engine}});
    std::string error;
    check(train.place(*network, 1, 1700.0, true, &error), "the repeater's train placed: " + error);
    const simulation::Train* trains[] = {&train};
    system.update(trains, simulation::train_step);
    check(green() && repeater.enabled == 1.0f, "both open ahead of the train: the repeater green");
    auto driver = simulation::attach_keyboard_driver(train);
    driver->reverser = 1;
    driver->throttle = driver->notches;
    std::vector<std::uint32_t> closed;
    for (int i = 0; i < 20 * 60 && closed.empty() && train.front_end()->offset() < 1950.0; ++i) {
        train.step();
        system.update(trains, simulation::train_step);
        for (const auto u : system.take_closed()) closed.push_back(u);
    }
    check(closed == std::vector<std::uint32_t>{1} && system.unit_mode(1) == UnitMode::manual && system.unit_mode(2) == UnitMode::open,
          "the train's head closed the repeater, the exit still open");
    check(green(), "closed behind the head, it still shows what the open exit does");
    system.set_unit_mode(2, UnitMode::manual);
    system.update(trains, simulation::train_step);
    check(repeated.aspect() == SignalAspect::stop && dark(), "the route ended, the exit red: its repeater dark, not green");

    // An aspect held on it (the console's "close") stays whatever the exit
    // shows, till its next mode.
    system.hold_aspect(1, SignalAspect::stop_and_proceed, false);
    system.set_unit_mode(2, UnitMode::open);
    system.update(trains, simulation::train_step);
    check(repeated.aspect() == SignalAspect::approach_1 && dark(), "held closed by the dispatcher: dark before an open exit");
    system.set_defaults(1, {.mode = UnitMode::manual});
    system.restore_defaults(1);
    system.update(trains, simulation::train_step);
    check(green() && system.unit_mode(1) == UnitMode::manual, "back to its default, manual: it repeats again");
}

// Two masts on a straight track along +z, 37 m apart, each with heads of
// both ways at one place, as Uspensk's depot signals stand: the white
// marker of the other way (way 0, items 0-1 and 4-5) first in TrItemRefs,
// then the shunting signal (way 1, items 2-3 and 6-7). The first mast at
// 600 m, the second at 637 m. `types`: the items' signal types, TestHead where empty.
std::unique_ptr<simulation::TrackNetwork> two_way_track(const std::array<std::string, 8>& types = {}) {
    std::string placements;
    for (int i = 0; i < 3; ++i) placements += "1 0 0 0 0 1 1 00 0 0 0 0 " + std::to_string(i * 500.0) + " 0 0 0 ";
    std::string refs, items;
    for (int i = 0; i < 8; ++i) {
        const std::string at = i < 4 ? "600" : "637";
        const std::string way = i % 4 < 2 ? "0" : "1";
        refs += "TrItemRef ( " + std::to_string(i) + " ) ";
        items += "SignalItem ( TrItemId ( " + std::to_string(i) + " ) TrItemSData ( " + at + " 00000002 ) TrItemRData ( 0 0 " + at +
                 " 0 0 ) TrSignalType ( 00000000 " + way + " 0 " + (types[static_cast<std::size_t>(i)].empty() ? "TestHead" : types[static_cast<std::size_t>(i)]) + " ) )\n";
    }
    const std::string database = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 3\n"
                                 "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 3 " + placements + ") TrItemRefs ( 8 " + refs +
                                 ") ) TrPins ( 1 1 TrPin ( 2 1 ) TrPin ( 3 1 ) ) )\n"
                                 "TrackNode ( 2 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
                                 "TrackNode ( 3 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 0 ) ) )\n"
                                 ") TrItemTable ( 8\n" + items + ") )\n";
    const std::string sections = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n"
                                 "    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n";
    auto library = formats::parse_track_sections(sections);
    auto db = formats::parse_track_database(database);
    if (!library.ok() || !db.ok()) return nullptr;
    return std::make_unique<simulation::TrackNetwork>(std::move(db), std::move(library));
}

formats::RouteSignalUnit route_unit(const double z, const std::string& name) {
    return {.position = {.tile_x = 0, .tile_z = 0, .x = 0.0, .y = 0.0, .z = z}, .items = 2, .name = name};
}

// The second way's object of a mast before a switch: its 20 m run over the switch, and its unit in the
// route's database stands on the branch the switch lay for when RTS wrote the file (testers 2026-12-28:
// Pavlovsk's Немцово, М6 had no name). Named by whichever branch, the switch lying the other way.
void test_signal_name_over_a_switch() {
    const std::string database =
        "SIMISA@@@@@@@@@@JINX0T0t______\nTrackDB ( Serial ( 1 ) TrackNodes ( 7\n"
        "TrackNode ( 1 TrVectorNode ( TrVectorSections ( 2 1 0 0 0 0 1 1 00 0 0 0 0 0 0 0 0 1 0 0 0 0 1 1 00 0 0 0 0 500 0 0 0 ) "
        "TrItemRefs ( 2 TrItemRef ( 0 ) TrItemRef ( 1 ) ) ) TrPins ( 1 1 TrPin ( 4 1 ) TrPin ( 2 1 ) ) )\n"
        "TrackNode ( 2 TrJunctionNode ( 0 7 0 ) UiD ( 0 0 9 0 0 0 0 0 1000 0 0 0 ) TrPins ( 1 2 TrPin ( 1 0 ) TrPin ( 3 1 ) TrPin ( 5 1 ) ) )\n"
        "TrackNode ( 3 TrVectorNode ( TrVectorSections ( 1 1 0 0 0 0 1 1 00 0 0 0 0 1000 0 0 0 ) ) TrPins ( 1 1 TrPin ( 2 0 ) TrPin ( 6 1 ) ) )\n"
        "TrackNode ( 4 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 1 1 ) ) )\n"
        "TrackNode ( 5 TrVectorNode ( TrVectorSections ( 1 1 0 0 0 0 1 1 00 0 0 5 0 1000 0 0 0 ) ) TrPins ( 1 1 TrPin ( 2 0 ) TrPin ( 7 1 ) ) )\n"
        "TrackNode ( 6 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 3 0 ) ) )\n"
        "TrackNode ( 7 TrEndNode ( 0 ) UiD ( 0 0 0 0 0 0 0 0 0 0 0 0 ) TrPins ( 1 0 TrPin ( 5 0 ) ) )\n"
        ") TrItemTable ( 2\n"
        "SignalItem ( TrItemId ( 0 ) TrItemSData ( 985 00000002 ) TrItemRData ( 0 0 985 0 0 ) TrSignalType ( 00000000 0 0 TestHead ) )\n"
        "SignalItem ( TrItemId ( 1 ) TrItemSData ( 985 00000002 ) TrItemRData ( 0 0 985 0 0 ) TrSignalType ( 00000000 1 0 TestHead ) )\n"
        ") )\n";
    const std::string sections = "SIMISA@@@@@@@@@@JINX0T0t______\nTrackSections ( 1\n"
                                 "    TrackSection ( 1 SectionSize ( 1.5 500 ) )\n)\nTrackShapes ( 0 )\n";
    auto library = formats::parse_track_sections(sections);
    auto db = formats::parse_track_database(database);
    check(library.ok() && db.ok(), "the mast before a switch: the track parses");
    if (!library.ok() || !db.ok()) return;
    simulation::TrackNetwork network(std::move(db), std::move(library));
    const auto objects = simulation::rts_signal_objects(network.database());
    check(objects.size() == 2 && objects[1].moved && objects[1].items == std::vector<std::uint32_t>{1}, "the mast before a switch: the second way's object is moved");
    if (objects.size() != 2) return;
    const auto places = simulation::rts_moved_places(network, objects[1].node, network.database().items[1]);
    check(places.size() == 2 && std::abs(places[0].z - 1005.0) < 0.01 && std::abs(places[1].z - 1005.0) < 0.01 && std::abs(std::abs(places[0].x - places[1].x) - 5.0) < 0.01,
          "the mast before a switch: a place on either branch (" + std::to_string(places.size()) + ")");
    for (const double x : {0.0, 5.0}) {
        formats::RouteDatabase route;
        route.signal_units = {route_unit(985.0, ""), route_unit(1005.0, "М6")};
        route.signal_units[1].position.x = x;
        const auto named = simulation::rts_signal_name_items(network, route);
        check(named.size() == 2 && named[1] == std::vector<std::uint32_t>{1}, "the mast before a switch: named by the branch at " + std::to_string(x));
        const auto walked = simulation::rts_signal_name_items(network, route, &network);
        check(walked.size() == 2 && walked[1] == std::vector<std::uint32_t>{1}, "the mast before a switch: and as the switch lies, at " + std::to_string(x));
    }
}

// The signals' names (2026-12-13, testers on Uspensk: М26 shown at М28's
// mast, М28 at М30's). rts_server.exe's objects are a place and a way; the
// second way's object of a mast is kept 20 m along the track (from the
// first 5 m step within 2.6 m of it), and the route database's SignalUnit
// stands there. Matched by the TDB items' own places and else the nearest
// item, such a name went to the next mast, nearer than its own.
void test_signal_names() {
    auto network = two_way_track();
    check(network != nullptr, "the two masts' track builds");
    if (!network) return;
    const auto objects = simulation::rts_signal_objects(network->database());
    check(objects.size() == 4 && objects[0].items == std::vector<std::uint32_t>{0, 1} && !objects[0].moved &&
              objects[1].items == std::vector<std::uint32_t>{2, 3} && objects[1].moved && objects[2].items == std::vector<std::uint32_t>{4, 5} &&
              !objects[2].moved && objects[3].items == std::vector<std::uint32_t>{6, 7} && objects[3].moved,
          "an object per place and way, the second way's moved");
    if (objects.size() != 4) return;
    std::vector<std::optional<simulation::TrackPoint>> places(objects.size());
    for (std::size_t o = 0; o < objects.size(); ++o) places[o] = simulation::rts_object_place(*network, objects[o], network.get());
    const auto z_of = [&](const std::size_t o) { return places[o] ? places[o]->z : -1.0; };
    check(std::abs(z_of(0) - 600.0) < 0.01 && std::abs(z_of(1) - 620.0) < 0.01 && std::abs(z_of(2) - 637.0) < 0.01 &&
              std::abs(z_of(3) - 655.0) < 0.01,
          "places: 600, moved 620; 637, moved from the 635 m step to 655");

    // The file as rts_server.exe writes it: a unit per object, in order,
    // the shunting signals named.
    formats::RouteDatabase database;
    database.signal_units = {route_unit(600.0, ""), route_unit(620.0, "М26"), route_unit(637.0, ""), route_unit(655.0, "М28")};

    // The old rule (formats::match_signal_units, path-check's statistics
    // now): neither name at its place, М26 takes the second mast's item 17 m
    // off, М28 the next one there; the first mast has none.
    const auto old = formats::match_signal_units(network->database(), database);
    check(old.contains(4) && old.at(4) == 1 && old.contains(5) && old.at(5) == 3 && !old.contains(2) && !old.contains(3),
          "the old rule: М26 and М28 both on the second mast");

    const auto records = simulation::rts_signal_records(objects, places, database);
    check(records == std::vector<std::int32_t>{0, 1, 2, 3}, "0x449C68: each unit on the object of its index, standing at its place");
    const auto named = simulation::rts_signal_name_items(*network, database, network.get());
    check(named.size() == 4 && named[0].empty() && named[1] == std::vector<std::uint32_t>{2, 3} && named[2].empty() &&
              named[3] == std::vector<std::uint32_t>{6, 7},
          "М26 on the first mast's shunting signal, М28 on the second's");
    const auto names = simulation::rts_signal_names(*network, database, network.get());
    check(names.size() == 4 && names.at(2) == "М26" && names.at(3) == "М26" && names.at(6) == "М28" && names.at(7) == "М28",
          "the names by item: every item of the object");

    // A unit standing a little off the computed place (under 3 m) keeps its
    // object; one 25 m off gets none, never the neighbour's.
    {
        auto off = database;
        off.signal_units[3].position.z = 656.0;
        const auto off_records = simulation::rts_signal_records(objects, places, off);
        const auto off_named = simulation::rts_signal_name_items(*network, off, network.get());
        check(off_records[3] == -1 && off_named.size() == 4 && off_named[3] == std::vector<std::uint32_t>{6, 7},
              "1 m off: not RTS's match, openRTS's within 3 m");
        off.signal_units[3].position.z = 680.0;
        const auto far_named = simulation::rts_signal_name_items(*network, off, network.get());
        check(far_named.size() == 4 && far_named[3].empty() && far_named[1] == std::vector<std::uint32_t>{2, 3}, "25 m off: no object");
    }

    // The world's two masts, their shunting heads first as on Uspensk: the
    // server's units are these objects, and each mast's name its own.
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(test_config));
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(test_scripts, config.get()));
    std::vector<formats::WorldObjectPlacement> signals;
    for (std::uint32_t mast = 0; mast < 2; ++mast) {
        formats::WorldObjectPlacement placement{.kind = formats::WorldObjectKind::signal, .uid = mast, .shape_file = "test.s"};
        for (const std::uint32_t k : {2u, 3u, 0u, 1u}) placement.signal_units.push_back({.sub_object = 0, .track_item = mast * 4 + k});
        signals.push_back(placement);
    }
    simulation::SignalSystem system(*network, config, scripts, signals);
    system.set_dispatched(true);
    const auto unit_z = [&](const std::uint32_t u) {
        const auto at = system.unit_places(u);
        return at.empty() ? -1.0 : at.front().z;
    };
    check(system.unit_count() == 4 && system.unit_items(1) == std::vector<std::uint32_t>{2, 3} &&
              system.unit_items(3) == std::vector<std::uint32_t>{6, 7} && std::abs(unit_z(1) - 620.0) < 0.01 && std::abs(unit_z(3) - 655.0) < 0.01,
          "the server's units are rts_signal_objects', the moved ones at their place");
    check(simulation::signal_object_name(system, 0, names) == "М26" && simulation::signal_object_name(system, 1, names) == "М28",
          "each mast named by its own heads");
    auto both = names;
    both[0] = "Н";
    check(simulation::signal_object_name(system, 0, both) == "М26 / Н", "a mast named both ways: both names");
}

// Two masts of one joint standing crosswise, each beside the other's place on
// the track: a name hangs at its own mast (testers 2026-12-28, М44 and М46).
void test_signal_name_places() {
    const auto at = [](const double x, const double z, const std::int32_t tile = 0) {
        return formats::RoutePosition{.tile_x = 0, .tile_z = tile, .x = x, .y = 5.0, .z = z};
    };
    const float north = 0.0f;
    const auto m44 = simulation::signal_name_place(at(0.0, 75.1), north, at(2.5, 72.9));
    const auto m46 = simulation::signal_name_place(at(0.0, 73.0), north, at(-2.4, 74.8));
    check(std::abs(m44.z - 72.9) < 1e-3 && std::abs(m46.z - 74.8) < 1e-3 && std::abs(m44.x) < 1e-3 && std::abs(m46.x) < 1e-3 &&
              std::abs(m44.y - 5.0) < 1e-3,
          "each name over the track beside its own mast");
    const auto back = simulation::signal_name_place(at(0.0, 75.1), 3.14159265f, at(2.5, 72.9));
    check(std::abs(back.z - 72.9) < 1e-3, "the same with the track read the other way");
    const auto next_tile = simulation::signal_name_place(at(0.0, 1023.0), north, at(2.5, -1024.0, 1));
    check(next_tile.tile_z == 0 && std::abs(next_tile.z - 1024.0) < 1e-3, "a mast on the next tile");
    const auto far_off = simulation::signal_name_place(at(0.0, 75.0), north, at(2.5, 175.0));
    check(std::abs(far_off.z - 75.0) < 1e-6, "a mast 100 m off is not followed");
}

// Shunting signals the dispatcher's way (testers 2026-12-26, Kuban). A white
// and blue one's script reads no `enabled`: closed, it lit white by itself
// where the switches led to a signal at red. And a shunting white held on a
// mast went to a head that draws its RESTRICTING "White" by its red lens.
void test_shunting_lights() {
    using simulation::UnitMode;
    auto network = two_way_track({"", "", "ExitRed", "ExitWhite", "", "", "Small", "Small"});
    check(network != nullptr, "the shunting signals' track builds");
    if (!network) return;
    const std::string config_text = R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 5
	LightsTabEntry ( "White Light" colour ( 255 215 243 255 ) )
	LightsTabEntry ( "Blue Light" colour ( 255 40 60 255 ) )
	LightsTabEntry ( "Red Light" colour ( 255 255 20 28 ) )
	LightsTabEntry ( "Yellow Light" colour ( 255 255 142 13 ) )
	LightsTabEntry ( "No Light" colour ( 0 0 0 0 ) )
)
SignalTypes ( 3
	SignalType ( "Small"
		SignalFnType ( INFO )
		SignalLights ( 2
			SignalLight ( 0 "White Light" Position ( 0 1 0 ) Radius ( 0.1 ) )
			SignalLight ( 1 "Blue Light" Position ( 0 0.7 0 ) Radius ( 0.1 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Blue" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Blue" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "ExitRed"
		SignalFnType ( NORMAL )
		SignalLights ( 2
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.1 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.1 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "ExitWhite"
		SignalFnType ( NORMAL )
		SignalLights ( 2
			SignalLight ( 0 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.1 ) )
			SignalLight ( 1 "White Light" Position ( 0 2.4 0 ) Radius ( 0.1 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 0 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
)
SignalShapes ( 2
	SignalShape ( "small.s" "Small" SignalSubObjs ( 1 SignalSubObj ( 0 "HEAD" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "Small" ) ) ) )
	SignalShape ( "exit.s" "Exit" SignalSubObjs ( 2
		SignalSubObj ( 0 "HEAD1" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "ExitRed" ) )
		SignalSubObj ( 1 "HEAD2" "Head" SigSubType ( SIGNAL_HEAD ) SigSubSType ( "ExitWhite" ) )
	) )
)
ScriptFiles ( ScriptFile ( sigscr.dat ) )
)";
    std::string scripts_text = "  header line padding for the 32-character start of the search\n";
    for (const auto* const name : {"Small", "ExitRed", "ExitWhite"})
        scripts_text += std::string("SCRIPT ") + name + R"(
	extern float def_draw_state ();
	extern float state;
	extern float draw_state;
	extern float enabled;
	state = SIGASP_)" + (std::string(name) == "Small" ? "RESTRICTING" : "STOP_AND_PROCEED") + R"(;
	draw_state = def_draw_state (state);

)";
    auto config = std::make_shared<formats::SignalConfig>(formats::parse_signal_config(config_text));
    check(config->ok(), "the shunting signals' sigcfg: " + config->error);
    auto scripts = std::make_shared<formats::SignalScriptFile>(formats::compile_signal_scripts(scripts_text, config.get()));
    bool compiled = scripts->scripts.size() == 3;
    std::string why;
    for (const auto& script : scripts->scripts) {
        compiled = compiled && script.ok();
        why += script.error;
    }
    check(compiled, "the shunting signals' scripts compile: " + why);
    if (!compiled) return;
    std::vector<formats::WorldObjectPlacement> signals;
    formats::WorldObjectPlacement exit{.kind = formats::WorldObjectKind::signal, .uid = 0, .shape_file = "exit.s"};
    exit.signal_units.push_back({.sub_object = 0, .track_item = 2});
    exit.signal_units.push_back({.sub_object = 1, .track_item = 3});
    formats::WorldObjectPlacement small{.kind = formats::WorldObjectKind::signal, .uid = 1, .shape_file = "small.s"};
    small.signal_units.push_back({.sub_object = 0, .track_item = 6});
    signals.push_back(exit);
    signals.push_back(small);
    simulation::SignalSystem system(*network, config, scripts, signals);
    system.set_dispatched(true);
    const auto exit_unit = system.unit_of_item(2), small_unit = system.unit_of_item(6);
    check(system.heads().size() == 3 && exit_unit && small_unit && system.unit_heads(*exit_unit).size() == 2, "a mast of two heads and a shunting signal");
    if (system.heads().size() != 3 || !exit_unit || !small_unit || system.unit_heads(*exit_unit).size() != 2) return;
    const auto lit = [&](const std::uint32_t head) {
        const auto lights = simulation::head_lights(system.heads()[head], *config);
        return lights.size() == 1 ? std::optional(lights.front().colour) : std::nullopt;
    };
    const auto small_head = system.unit_heads(*small_unit).front();
    check(lit(small_head) == simulation::LightColour::blue && system.unit_aspect(*small_unit) == SignalAspect::stop_and_proceed,
          "a shunting signal nobody opened is blue, whatever its script gives");
    system.set_full_evaluation(true);
    for (int i = 0; i < 3; ++i) system.update({}, simulation::train_step);
    check(lit(small_head) == simulation::LightColour::blue, "and stays so, run again");
    system.hold_aspect(*small_unit, SignalAspect::restricting, false);
    system.update({}, simulation::train_step);
    check(lit(small_head) == simulation::LightColour::white && system.unit_aspect(*small_unit) == SignalAspect::restricting, "a shunting route opens it: white");
    system.set_unit_mode(*small_unit, UnitMode::manual);
    check(lit(small_head) == simulation::LightColour::blue, "the route cancelled: blue at once");
    system.update({}, simulation::train_step);
    check(lit(small_head) == simulation::LightColour::blue, "and after a step");
    system.set_unit_mode(*small_unit, UnitMode::open);
    check(lit(small_head) == simulation::LightColour::white, "open, it shows what its script gives");

    const auto red = system.unit_heads(*exit_unit)[0], white = system.unit_heads(*exit_unit)[1];
    check(system.heads()[red].type->display_name != system.heads()[white].type->display_name && lit(red) == simulation::LightColour::red, "the mast closed: red");
    system.hold_aspect(*exit_unit, SignalAspect::restricting, false);
    check(!lit(red) && lit(white) == simulation::LightColour::white, "a shunting route from the mast: the head with the white lens lights it, the other is dark");
}

// Uspensk (content, when installed): the depot of Успенская-II, where М26
// showed at М28's mast and М28 at М30's, and Озёрное-II's М3, a mast with
// the other way's white marker on it (testers 2026-12-13). Each name on the
// shunting signal of its own mast, as rts_server.exe's console shows them.
// The lights a head shows (simulation::head_lights): its draw state's lights
// by their LightsTab colours, top first, flashing kept; "No Light" left out.
// What the driver's hints name a signal by (testers 2026-12-19: an entry
// signal's CLEAR_2 drawn as a flashing yellow was named green).
const std::string lights_config = R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 5
	LightsTabEntry ( "Red Light" colour ( 255 255 20 28 ) )
	LightsTabEntry ( "Yellow Light" colour ( 255 255 142 13 ) )
	LightsTabEntry ( "Green Light" colour ( 255 0 255 130 ) )
	LightsTabEntry ( "Route Light" colour ( 255 255 215 183 ) )
	LightsTabEntry ( "No Light" colour ( 0 0 0 0 ) )
)
SignalTypes ( 3
	SignalType ( "Stripes"
		SignalFnType ( NORMAL )
		SignalLights ( 13
			SignalLight ( 0 "Yellow Light" Position ( 0 7.475 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Green Light" Position ( 0 7.175 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Red Light" Position ( 0 6.875 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "Yellow Light" Position ( 0 5.975 0 ) Radius ( 0.49 ) )
			SignalLight ( 4 "Green Light" Position ( -0.22 4.775 0 ) Radius ( 0.1 ) )
			SignalLight ( 5 "Green Light" Position ( 0 4.775 0 ) Radius ( 0.1 ) )
			SignalLight ( 6 "Green Light" Position ( 0.22 4.775 0 ) Radius ( 0.1 ) )
			SignalLight ( 7 "Green Light" Position ( -0.22 4.475 0 ) Radius ( 0.1 ) )
			SignalLight ( 8 "Green Light" Position ( 0 4.475 0 ) Radius ( 0.1 ) )
			SignalLight ( 9 "Green Light" Position ( 0.22 4.475 0 ) Radius ( 0.1 ) )
			SignalLight ( 10 "Route Light" Position ( 0.048 5.281 0 ) Radius ( 0.048 ) )
			SignalLight ( 11 "Route Light" Position ( -0.048 5.281 0 ) Radius ( 0.048 ) )
			SignalLight ( 12 "Route Light" Position ( 0 5.185 0 ) Radius ( 0.048 ) )
		)
		SignalDrawStates ( 4
			SignalDrawState ( 0 "Red" DrawLights ( 3 DrawLight ( 2 ) DrawLight ( 10 ) DrawLight ( 11 ) ) )
			SignalDrawState ( 1 "One" DrawLights ( 5 DrawLight ( 1 SignalFlags ( FLASHING ) ) DrawLight ( 3 ) DrawLight ( 4 ) DrawLight ( 5 ) DrawLight ( 6 ) ) )
			SignalDrawState ( 2 "Two" DrawLights ( 7 DrawLight ( 3 ) DrawLight ( 4 ) DrawLight ( 5 ) DrawLight ( 6 ) DrawLight ( 7 ) DrawLight ( 8 ) DrawLight ( 9 ) ) )
			SignalDrawState ( 3 "Back" DrawLights ( 4 DrawLight ( 2 ) DrawLight ( 10 ) DrawLight ( 11 ) DrawLight ( 12 ) ) )
		)
		SignalAspects ( 1 SignalAspect ( STOP "Red" ) )
		SignalNumClearAhead ( 2 )
	)
	SignalType ( "Entry"
		SignalFnType ( NORMAL )
		SignalLights ( 4
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.1 ) )
			SignalLight ( 1 "Green Light" Position ( 0 2.7 0 ) Radius ( 0.1 ) )
			SignalLight ( 2 "Red Light" Position ( 0 2.4 0 ) Radius ( 0.1 ) )
			SignalLight ( 3 "Yellow Light" Position ( 0 2.1 0 ) Radius ( 0.1 ) )
		)
		SignalDrawStates ( 4
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 2 ) ) )
			SignalDrawState ( 1 "TwoYellow" DrawLights ( 2 DrawLight ( 3 ) DrawLight ( 0 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 3 "Yellow F" DrawLights ( 1 DrawLight ( 0 SignalFlags ( FLASHING ) ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP "Red" )
			SignalAspect ( APPROACH_1 "TwoYellow" )
			SignalAspect ( CLEAR_2 "Yellow F" )
		)
		SignalNumClearAhead ( 2 )
	)
	SignalType ( "Marker"
		SignalFnType ( NORMAL )
		SignalLights ( 1 SignalLight ( 0 "No Light" Position ( 0 -1 0 ) Radius ( 0.01 ) ) )
		SignalDrawStates ( 1 SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 0 ) ) ) )
		SignalAspects ( 1 SignalAspect ( STOP_AND_PROCEED "Red" ) )
	)
)
)";

void test_head_lights() {
    using simulation::LightColour;
    check(simulation::light_colour({255, 255, 20, 28}) == LightColour::red, "light colour: red");
    check(simulation::light_colour({255, 255, 142, 13}) == LightColour::yellow && simulation::light_colour({255, 255, 220, 0}) == LightColour::yellow,
          "light colour: the yellows");
    check(simulation::light_colour({255, 0, 255, 130}) == LightColour::green && simulation::light_colour({255, 60, 255, 60}) == LightColour::green,
          "light colour: the greens");
    check(simulation::light_colour({255, 255, 215, 183}) == LightColour::white && simulation::light_colour({255, 215, 243, 255}) == LightColour::white,
          "light colour: a route light and a white are white");
    check(simulation::light_colour({255, 31, 117, 254}) == LightColour::blue, "light colour: blue");
    check(!simulation::light_colour({0, 0, 0, 0}) && !simulation::light_colour({255, 0, 0, 0}), "light colour: No Light and Black Light light nothing");

    const auto config = formats::parse_signal_config(lights_config);
    check(config.ok(), "lights sigcfg: " + config.error);
    const auto* entry = config.find_type("Entry");
    const auto* marker = config.find_type("Marker");
    check(entry && marker, "lights sigcfg: its types");
    if (!entry || !marker) return;
    simulation::SignalHead head;
    head.type = entry;
    head.draw_state = 3.0f; // CLEAR_2 drawn as a flashing yellow
    auto lights = simulation::head_lights(head, config);
    check(lights.size() == 1 && lights[0].colour == LightColour::yellow && lights[0].flashing, "CLEAR_2: one yellow, flashing");
    head.draw_state = 1.0f; // two yellows, listed bottom first
    lights = simulation::head_lights(head, config);
    check(lights.size() == 2 && lights[0].colour == LightColour::yellow && lights[1].colour == LightColour::yellow && !lights[0].flashing
              && lights[0].height > lights[1].height,
          "two yellows, top first");
    head.draw_state = 2.0f;
    lights = simulation::head_lights(head, config);
    check(lights.size() == 1 && lights[0].colour == LightColour::green && !lights[0].flashing, "green");
    head.draw_state = -1.0f;
    check(simulation::head_lights(head, config).empty(), "no draw state: no lights");
    head.type = marker;
    head.draw_state = 0.0f;
    check(simulation::head_lights(head, config).empty(), "an invisible marker's No Light: no lights");

    // Green stripes, a row of lamps each (testers 2026-12-27: named «жёлтый, два зелёных и зелёный»).
    const auto* stripes = config.find_type("Stripes");
    check(stripes != nullptr, "lights sigcfg: the stripes' type");
    if (!stripes) return;
    head.type = stripes;
    head.draw_state = 1.0f;
    lights = simulation::head_lights(head, config);
    check(lights.size() == 3 && lights[0].colour == LightColour::green && lights[0].flashing && !lights[0].stripe &&
              lights[1].colour == LightColour::yellow && lights[2].colour == LightColour::green && lights[2].stripe,
          "green flashing, yellow and a green stripe: three lights");
    head.draw_state = 2.0f;
    lights = simulation::head_lights(head, config);
    check(lights.size() == 3 && lights[0].colour == LightColour::yellow && lights[1].stripe && lights[2].stripe && lights[1].height > lights[2].height,
          "yellow and two green stripes");
    head.draw_state = 0.0f;
    lights = simulation::head_lights(head, config);
    check(lights.size() == 1 && lights[0].colour == LightColour::red, "red with an indicator's small lamps: one red");
    check(!simulation::head_says_back(head, config), "two lamps are no letter");
    head.draw_state = 3.0f;
    lights = simulation::head_lights(head, config);
    check(lights.size() == 1 && lights[0].colour == LightColour::red && simulation::head_says_back(head, config), "red with the letter of a hump signal: back");
    head.draw_state = 1.0f;
    check(!simulation::head_says_back(head, config), "its other lights are not back");
}

// A mast's lamps for the invitation (simulation::invitation_lamps), on types made as the routes' own
// are: an entry signal's two heads (the side way's with the invitation's own white), an additional
// entry signal (yellow, red, yellow: RESTRICTING draws its red), an exit signal with the shunting
// white, one whose white lens RESTRICTING does not light (it burns with the yellow flashing alone), a
// head with a route indicator's small whitish lamps built in, with a white lens under them and
// without, a shunting signal, a route indicator of its own.
const std::string invitation_config = R"(SIMISA@@@@@@@@@@JINX0G0t______
LightsTab ( 7
	LightsTabEntry ( "Red Light" colour ( 255 255 20 28 ) )
	LightsTabEntry ( "Yellow Light" colour ( 255 255 142 13 ) )
	LightsTabEntry ( "Green Light" colour ( 255 0 255 130 ) )
	LightsTabEntry ( "White Light" colour ( 255 215 243 255 ) )
	LightsTabEntry ( "Blue Light" colour ( 255 31 117 254 ) )
	LightsTabEntry ( "Route Light" colour ( 255 255 215 183 ) )
	LightsTabEntry ( "No Light" colour ( 0 0 0 0 ) )
)
SignalTypes ( 10
	SignalType ( "T_Head_YG_R"
		SignalFnType ( NORMAL )
		SignalLights ( 3
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Green Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Red Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 2 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 2 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "T_Head_Yx_RY_I"
		SignalFnType ( NORMAL )
		SignalLights ( 4
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Yellow Light" Position ( 0 2.1 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "White Light" Position ( 0 1.8 0 ) Radius ( 0.4 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 3 SignalFlags ( FLASHING ) ) ) )
			SignalDrawState ( 2 "TwoYellow" DrawLights ( 2 DrawLight ( 0 ) DrawLight ( 2 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( APPROACH_2 "TwoYellow" )
		)
	)
	SignalType ( "T_Head_YRY"
		SignalFnType ( NORMAL )
		SignalLights ( 3
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Yellow Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Stop" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "Approach J" DrawLights ( 2 DrawLight ( 0 ) DrawLight ( 2 ) ) )
			SignalDrawState ( 2 "White" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Stop" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( APPROACH_2 "Approach J" )
		)
	)
	SignalType ( "T_Head_YG_RW"
		SignalFnType ( NORMAL )
		SignalLights ( 4
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Green Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Red Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "White Light" Position ( 0 2.1 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 2 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 3 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 1 DrawLight ( 1 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "T_Small_WB"
		SignalFnType ( NORMAL )
		SignalLights ( 2
			SignalLight ( 0 "White Light" Position ( 0 1 0 ) Radius ( 0.3 ) )
			SignalLight ( 1 "Blue Light" Position ( 0 0.7 0 ) Radius ( 0.3 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Blue" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Blue" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
	SignalType ( "T_Cover_WR"
		SignalFnType ( INFO )
		SignalLights ( 2
			SignalLight ( 0 "White Light" Position ( 0 1 0 ) Radius ( 0.3 ) )
			SignalLight ( 1 "Red Light" Position ( 0 0.7 0 ) Radius ( 0.3 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( CLEAR_2 "White" )
		)
	)
	SignalType ( "T_Head_Route_1"
		SignalFnType ( INFO )
		SignalLights ( 2
			SignalLight ( 0 "Route Light" Position ( 0 4 0 ) Radius ( 0.048 ) )
			SignalLight ( 1 "No Light" Position ( 0 -1 0 ) Radius ( 0.01 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "Off" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "On" DrawLights ( 1 DrawLight ( 0 ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "Off" )
			SignalAspect ( CLEAR_2 "On" )
		)
	)
	SignalType ( "T_Head_YR_xW"
		SignalFnType ( NORMAL )
		SignalLights ( 4
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "White Light" Position ( 0 2.1 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "No Light" Position ( 0 -1 0 ) Radius ( 0.01 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 3 ) ) )
			SignalDrawState ( 2 "YellowWhite" DrawLights ( 2 DrawLight ( 0 SignalFlags ( FLASHING ) ) DrawLight ( 2 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( APPROACH_2 "YellowWhite" )
		)
	)
	SignalType ( "T_Head_YR_Gx_N"
		SignalFnType ( NORMAL )
		SignalLights ( 6
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Green Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "Route Light" Position ( 0.1 1.5 0 ) Radius ( 0.048 ) )
			SignalLight ( 4 "Route Light" Position ( -0.1 1.5 0 ) Radius ( 0.048 ) )
			SignalLight ( 5 "White Light" Position ( 0 2.1 0 ) Radius ( 0.49 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 5 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 3 DrawLight ( 2 ) DrawLight ( 3 ) DrawLight ( 4 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "T_Head_YR_G_N"
		SignalFnType ( NORMAL )
		SignalLights ( 5
			SignalLight ( 0 "Yellow Light" Position ( 0 3 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "Red Light" Position ( 0 2.7 0 ) Radius ( 0.49 ) )
			SignalLight ( 2 "Green Light" Position ( 0 2.4 0 ) Radius ( 0.49 ) )
			SignalLight ( 3 "Route Light" Position ( 0.1 1.5 0 ) Radius ( 0.048 ) )
			SignalLight ( 4 "Route Light" Position ( -0.1 1.5 0 ) Radius ( 0.048 ) )
		)
		SignalDrawStates ( 3
			SignalDrawState ( 0 "Red" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 2 DrawLight ( 3 ) DrawLight ( 4 ) ) )
			SignalDrawState ( 2 "Green" DrawLights ( 1 DrawLight ( 2 ) ) )
		)
		SignalAspects ( 3
			SignalAspect ( STOP_AND_PROCEED "Red" )
			SignalAspect ( RESTRICTING "White" )
			SignalAspect ( CLEAR_2 "Green" )
		)
	)
	SignalType ( "T_Head_I"
		SignalFnType ( DISTANCE )
		SignalLights ( 2
			SignalLight ( 0 "White Light" Position ( 0 1.8 0 ) Radius ( 0.49 ) )
			SignalLight ( 1 "No Light" Position ( 0 -1 0 ) Radius ( 0.01 ) )
		)
		SignalDrawStates ( 2
			SignalDrawState ( 0 "No Light" DrawLights ( 1 DrawLight ( 1 ) ) )
			SignalDrawState ( 1 "White" DrawLights ( 1 DrawLight ( 0 SignalFlags ( FLASHING ) ) ) )
		)
		SignalAspects ( 2
			SignalAspect ( STOP_AND_PROCEED "No Light" )
			SignalAspect ( RESTRICTING "White" )
		)
	)
)
)";

void test_invitation_lamps() {
    const auto config = formats::parse_signal_config(invitation_config);
    check(config.ok(), "invitation sigcfg: " + config.error);
    std::vector<simulation::SignalHead> heads;
    for (const char* name : {"T_Head_YG_R", "T_Head_Yx_RY_I", "T_Head_YRY", "T_Head_YG_RW", "T_Small_WB", "T_Head_Route_1", "T_Head_YR_xW", "T_Head_YR_Gx_N",
                             "T_Head_YR_G_N"}) {
        simulation::SignalHead head;
        head.type = config.find_type(name);
        check(head.type != nullptr, std::string("invitation sigcfg: type ") + name);
        heads.push_back(head);
    }
    const auto lamps = [&](const std::vector<std::uint32_t>& mast) { return simulation::invitation_lamps(heads, mast, config); };
    const auto entry = lamps({0, 1});
    check(entry.train && entry.white && !entry.missing(), "an entry signal's mast: the invitation's own white on the side way's head");
    const auto extra = lamps({2});
    check(extra.train && !extra.white && extra.missing(), "an additional entry signal (yellow, red, yellow): a train signal with no white lens");
    check(lamps({2, 5}).missing(), "a route indicator's small whitish lamps beside it are no lens");
    const auto exit = lamps({3});
    check(exit.train && exit.white && !exit.missing(), "an exit signal with the shunting white: that lens shows it");
    const auto shunt = lamps({4});
    check(!shunt.train && shunt.white && !shunt.missing(), "a shunting signal (blue, white) is no train signal: nothing is missing there");
    check(!lamps({0}).white && lamps({0}).missing(), "the main way's head alone has no white");
    check(!lamps({2, 4}).missing(), "a white lens on the mast, of whatever head, is the light (nothing refused by a guess)");
    const auto unlit = lamps({6});
    check(unlit.train && unlit.white, "a white lens RESTRICTING does not light is a lens all the same");
    const auto indicator = lamps({7});
    check(indicator.train && indicator.white, "a white lens under a built-in route indicator, the type's name without it");
    check(lamps({8}).missing(), "the route indicator's lamps alone, lit at RESTRICTING, are no lens");
    check(!lamps({}).missing() && !lamps({99}).missing(), "no head, a head that is not there: nothing missing");
    simulation::SignalHead bare;
    heads.push_back(bare);
    check(!lamps({9}).missing(), "a head with no type: nothing missing");
    // By the types themselves, as a line's builder asks with the track database's type names.
    const std::vector<const formats::SignalType*> mast{config.find_type("T_Head_YRY"), nullptr, config.find_type("T_Head_Yx_RY_I")};
    check(!simulation::invitation_lamps(mast, config).missing() && simulation::invitation_lamps(std::vector<const formats::SignalType*>{mast[0]}, config).missing(),
          "the same by the heads' types, a null one passed over");
    // A shunting signal by its lamps: blue or red with a white lens, no yellow, no green.
    const auto shunting = [&](const std::vector<const char*>& names) {
        std::vector<const formats::SignalType*> of;
        for (const char* name : names) of.push_back(config.find_type(name));
        return simulation::shunting_signal(of, config);
    };
    check(shunting({"T_Small_WB"}), "blue and white: a shunting signal");
    check(!shunting({"T_Cover_WR"}), "white and red, the white CLEAR: the signal covering a crossing, not a shunting one");
    check(!shunting({"T_Head_YG_RW"}) && !shunting({"T_Head_YRY"}) && !shunting({"T_Head_YG_R", "T_Small_WB"}), "with a yellow or a green lamp on the mast: a train signal");
    check(!shunting({"T_Head_Route_1"}) && !shunting({}) && !simulation::shunting_signal(std::vector<const formats::SignalType*>{nullptr}, config), "a route indicator, no head: none");
    // The white lens standing apart: a head of one white lamp (the routes' T_Head_I), a signal item of
    // its own some metres along the track from the mast's.
    const auto types = [&](const std::initializer_list<const char*> names) {
        std::vector<const formats::SignalType*> out;
        for (const char* name : names) out.push_back(config.find_type(name));
        return out;
    };
    check(config.find_type("T_Head_I") != nullptr, "invitation sigcfg: type T_Head_I");
    check(simulation::white_lens_apart(types({"T_Head_YRY"}), types({"T_Head_I"}), config), "a head of one white lamp beside the mast is its white lens");
    check(!simulation::white_lens_apart(types({"T_Head_YRY"}), types({"T_Head_Route_1"}), config), "a route indicator beside the mast is none");
    check(!simulation::white_lens_apart(types({"T_Head_YRY"}), types({"T_Small_WB"}), config), "a shunting signal beside the mast (its blue lamp) is none");
    check(!simulation::white_lens_apart(types({"T_Head_YRY"}), types({"T_Head_I", "T_Small_WB"}), config),
          "nor a white lamp of a signal that has a coloured one");
    check(!simulation::white_lens_apart(types({"T_Head_Route_1"}), types({"T_Head_I"}), config) &&
              !simulation::white_lens_apart(types({}), types({"T_Head_I"}), config) && !simulation::white_lens_apart(types({"T_Head_YRY"}), types({}), config),
          "no lens on the mast to measure by, nothing beside it: none");
    // The same by the heads: the white head on the mast's node, facing its way, within the reach.
    const auto placed = [&](const char* name, const std::uint32_t node, const double offset, const bool forward) {
        simulation::SignalHead head;
        head.type = config.find_type(name);
        head.placed = true;
        head.node = node;
        head.offset = offset;
        head.forward = forward;
        return head;
    };
    std::vector<simulation::SignalHead> line;
    line.push_back(placed("T_Head_YRY", 7, 100.0, true));     // 0: a mast
    line.push_back(placed("T_Head_I", 7, 101.3, true));       // 1: its white head, 1.3 m on
    line.push_back(placed("T_Head_YRY", 7, 300.0, true));     // 2: a mast, the white head beside it faces the other way
    line.push_back(placed("T_Head_I", 7, 301.3, false));      // 3
    line.push_back(placed("T_Head_YRY", 7, 500.0, true));     // 4: a mast, the white head 12 m along
    line.push_back(placed("T_Head_I", 7, 512.0, true));       // 5
    line.push_back(placed("T_Head_YRY", 8, 100.0, true));     // 6: a mast of another node, at the first one's offset
    line.push_back(placed("T_Head_YRY", 7, 700.0, true));     // 7: a mast, a route indicator and a shunting signal beside it
    line.push_back(placed("T_Head_Route_1", 7, 701.0, true)); // 8
    line.push_back(placed("T_Small_WB", 7, 702.0, true));     // 9
    line.push_back(placed("T_Head_YRY", 7, 900.0, true));     // 10: a mast, beside it a signal of a white and a blue head
    line.push_back(placed("T_Head_I", 7, 903.0, true));       // 11
    line.push_back(placed("T_Small_WB", 7, 903.0, true));     // 12
    const auto at = [&](const std::vector<std::uint32_t>& mast_heads) { return simulation::invitation_lamps(line, mast_heads, config); };
    check(at({0}).train && at({0}).white && !at({0}).missing(), "a white head 1.3 m along the track, facing the same way: the mast's lens");
    check(at({2}).missing(), "a white head facing the other way is not the mast's");
    check(at({4}).missing(), "nor one 12 m along the track");
    check(at({6}).missing(), "nor one of another node");
    check(at({7}).missing(), "a route indicator and a shunting signal beside the mast are no lens of it");
    check(at({10}).missing(), "nor the white lamp of a signal that has a blue one");
    check(!at({1}).train && !at({1}).missing(), "the white head itself is no train signal");
}

// The test install's entry signals (Novokuznetsk's T_Head_YB_RW): CLEAR_2
// is a flashing yellow.
void test_route_lights(const std::filesystem::path& root) {
    if (!std::filesystem::is_directory(root / "ROUTES" / "Novokuznetsk")) {
        std::cout << "Novokuznetsk not installed: its signal lights not checked\n";
        return;
    }
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto path = core::VirtualPath::parse("ROUTES/Novokuznetsk/sigcfg.dat");
    const auto bytes = path ? vfs.read(*path) : std::nullopt;
    check(bytes.has_value(), "Novokuznetsk's sigcfg reads");
    if (!bytes) return;
    const auto config = formats::parse_signal_config(*bytes);
    const auto* type = config.find_type("T_Head_YB_RW");
    check(type != nullptr, "Novokuznetsk: T_Head_YB_RW");
    if (!type) return;
    int clear = -1;
    for (const auto& aspect : type->aspects)
        if (aspect.aspect == SignalAspect::clear_2) clear = aspect.draw_state_index;
    simulation::SignalHead head;
    head.type = type;
    head.draw_state = static_cast<float>(clear);
    const auto lights = simulation::head_lights(head, config);
    check(clear >= 0 && lights.size() == 1 && lights[0].colour == simulation::LightColour::yellow && lights[0].flashing,
          "Novokuznetsk: T_Head_YB_RW's CLEAR_2 is a flashing yellow");
}

void test_uspensk_names(const std::filesystem::path& root) {
    if (!std::filesystem::is_directory(root / "ROUTES" / "Uspensk_RTS")) {
        std::cout << "Uspensk_RTS not installed: its signal names not checked\n";
        return;
    }
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/Uspensk_RTS");
    std::string error;
    auto network = route ? simulation::TrackNetwork::load(vfs, *route, &error) : nullptr;
    check(network != nullptr, "Uspensk's track loads: " + error);
    if (!network) return;
    const auto database = formats::load_route_database(vfs, *route);
    check(database.ok() && !database.signal_units.empty(), "Uspensk's route database: " + database.error);
    const auto named = simulation::rts_signal_name_items(*network, database, network.get());
    std::size_t names = 0, found = 0;
    for (std::size_t u = 0; u < database.signal_units.size(); ++u) {
        if (database.signal_units[u].name.empty()) continue;
        ++names;
        if (u < named.size() && !named[u].empty()) ++found;
    }
    std::cout << "Uspensk: " << found << " of " << names << " named signal units on their signal objects\n";
    check(names > 0 && found * 100 >= names * 98, "Uspensk: the named units on their objects");
    // The unit (tile, its Position's x and z) and where its object's first
    // item stands (x, z, its way).
    struct Expected {
        const char* name;
        int tile_x, tile_z;
        double unit_x, unit_z, x, z;
        std::uint32_t way;
    };
    const Expected expected[] = {
        {"М24", -4678, 15582, 1006.5888, -417.0586, 1010.85, -436.208, 1},
        {"М26", -4678, 15582, 1006.5688, -367.0586, 1010.85, -386.3008, 1},
        {"М28", -4678, 15582, 1023.0437, -352.6370, 1023.05, -372.018, 1},
        {"М3", -4683, 15558, 861.8759, -970.1282, 852.4747, -990.306, 1},
    };
    const auto& items = network->database().items;
    for (const auto& e : expected) {
        bool on_its_own = false;
        for (std::size_t u = 0; u < database.signal_units.size(); ++u) {
            const auto& unit = database.signal_units[u];
            if (unit.name != e.name || unit.position.tile_x != e.tile_x || unit.position.tile_z != e.tile_z ||
                std::abs(unit.position.x - e.unit_x) > 0.01 || std::abs(unit.position.z - e.unit_z) > 0.01)
                continue;
            if (u < named.size() && !named[u].empty() && named[u].front() < items.size()) {
                const auto& item = items[named[u].front()];
                on_its_own = item.tile_x == e.tile_x && item.tile_z == e.tile_z && std::abs(item.x - e.x) < 0.1 && std::abs(item.z - e.z) < 0.1 &&
                             item.signal_direction == e.way;
            }
            break;
        }
        check(on_its_own, std::string("Uspensk: ") + e.name + " on its own mast's shunting signal");
    }
}

// sigcfg.dat's script files for each simulator: openRTS's own alone, else
// RTS's alone, else MSTS's.
void test_script_files() {
    const auto folder = std::filesystem::temp_directory_path() / "openrts_signal_test_scripts";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder / "ROUTES" / "R");
    // Each file the same script, giving a state of its own.
    for (const auto& [name, state] : {std::pair{"sigscr.dat", "SIGASP_STOP"}, std::pair{"sigscr_RTS.dat", "SIGASP_APPROACH_1"}, std::pair{"own.dat", "SIGASP_CLEAR_2"}})
        std::ofstream(folder / "ROUTES" / "R" / name, std::ios::binary)
            << "  header line padding for the 32-character start of the search\nSCRIPT TestHead\n\textern float state;\n\tstate = " << state << ";\n";
    core::Vfs vfs;
    vfs.mount_directory(folder);
    vfs.build_index();
    const auto route = *core::VirtualPath::parse("ROUTES/R");
    const std::string line = "ScriptFiles ( ScriptFile ( sigscr.dat ) )";
    const auto assembly = [&](const std::string& files) {
        auto text = test_config;
        text.replace(text.find(line), line.size(), "ScriptFiles ( " + files + " )");
        const auto config = formats::parse_signal_config(text);
        check(config.ok(), "a sigcfg with " + files + ": " + config.error);
        const auto scripts = formats::load_signal_scripts(vfs, route, config);
        return scripts.messages.empty() ? scripts.assembly() : "message: " + scripts.messages.front();
    };
    const std::string msts = "ScriptFile ( sigscr.dat )", rts = "RTS_ScriptFile ( sigscr_RTS.dat )", own = "ORTS_ScriptFile ( own.dat )";
    const auto a = assembly(msts), b = assembly(rts), c = assembly(own);
    check(a != b && b != c && a != c && !a.starts_with("message") && !b.starts_with("message") && !c.starts_with("message"), "each kind of script file read by itself: " + a + b + c);
    check(assembly(msts + rts) == b && assembly(rts + msts) == b, "RTS_ScriptFile before ScriptFile, in either order");
    check(assembly(msts + rts + own) == c && assembly(own + rts + msts) == c && assembly(own + msts) == c, "ORTS_ScriptFile before both, in either order");
    check(assembly(msts + "orts_scriptfile ( own.dat )") == c, "the kinds in any case of letters");
    check(assembly(msts + "ORTS_ScriptFile ( none.dat )").starts_with("message: script file none.dat"), "a file that is not there: said, no other kind in its place");
    std::error_code error;
    std::filesystem::remove_all(folder, error);
}

} // namespace

int main(int argc, char* argv[]) {
    test_compiler();
    test_script_files();
    test_system();
    test_way_back(290.0, "the reverse point 10 m past the cars");
    test_way_back(400.0, "the reverse point under the cars");
    test_way_back(100.0, "the reverse point 200 m past the cars");
    test_other_train();
    test_modes();
    test_dispatched();
    test_hold_on_the_set_way();
    test_manual_repeater();
    test_signal_names();
    test_signal_name_places();
    test_signal_name_over_a_switch();
    test_shunting_lights();
    test_head_lights();
    test_invitation_lamps();
    // With an installation (openrts.content.signal_names): Uspensk's names,
    // Novokuznetsk's entry signal lights.
    if (argc > 1) test_uspensk_names(argv[1]);
    if (argc > 1) test_route_lights(argv[1]);
    if (failures == 0) std::cout << "signal tests passed\n";
    return failures == 0 ? 0 : 1;
}
