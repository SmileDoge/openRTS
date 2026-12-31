// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// openrts-dllhost32 end to end with the fake locomotive DLL
// (dllhost/test/fake_loco.cpp): setup, entering a cab with a multiple-unit
// group, steps, CanSwitch / Switched, sounds and DLL messages.
// Usage: openrts_dllhost_test <openrts-dllhost32.exe> <openrts_fake_loco.dll>

#include <array>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include <openrts/core/installation.hpp>
#include <openrts/trainplugin/legacy_consist.hpp>
#include <openrts/trainplugin/legacy_host.hpp>

using namespace openrts;
using namespace openrts::dllhost;

namespace {

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

// `base`: the value of its parameter "Alpha" (and "ALPHA", a later one of
// the same name in other case, base + 2: the first match is "Alpha").
CarSpec loco(const std::u16string& module, float base = 10.0f) {
    CarSpec c;
    c.parameters = {{u"Alpha", base, {}}, {u"Beta", base + 1.0f, {}}, {u"ALPHA", base + 2.0f, {}}};
    c.kind = car_electric;
    c.mass = 92000.0f;
    c.series = u"fake";
    c.module = module;
    c.stack_size = 4;
    c.num_engines = 4;
    c.num_axles = 4;
    c.lights = 2;
    c.cab.present = true;
    c.cab.signal_scripted = true; // ALSN is called
    for (std::uint32_t id = 0; id < 3; ++id) {
        SwitchSpec s;
        s.id = id;
        s.num_states = 6;
        s.anim_time = 0.1f;
        s.name = u"sw" + std::u16string(1, static_cast<char16_t>(u'0' + id));
        c.cab.switches.push_back(s);
    }
    // Two InteriorDoors: one opened by hand, one not (CanBeOpened 0).
    c.cab.doors = 2;
    c.cab.door_names = {u"door0", u"door1"};
    c.cab.door_groups = {0, 0};
    c.cab.door_can_open = {1, 0};
    return c;
}

CarInput input(std::uint32_t flags) {
    CarInput in;
    in.flags = flags;
    in.mass = 92000.0f;
    in.train_pipe = 5.0f;
    in.main_reservoir = 8.0f;
    in.line_voltage = 3000.0f;
    return in;
}

} // namespace

// AssignKey as RTS keeps it in ActSwitch::Key (0x45AE90).
void key_bytes_checks() {
    const auto bytes = [](std::vector<std::string> keys) {
        std::uint8_t out[4];
        trainplugin::switch_key_bytes(keys, out);
        return std::array<int, 4>{out[0], out[1], out[2], out[3]};
    };
    check(bytes({"P"}) == std::array<int, 4>{'P', 0, 0, 0}, "AssignKey ( P )");
    check(bytes({"D", "A"}) == std::array<int, 4>{'D', 0, 'A', 0}, "AssignKey ( D A ): two keys");
    check(bytes({"Shift+8"}) == std::array<int, 4>{'8', 1, 0, 0}, "Shift+8");
    check(bytes({"ctrl+alt+z"}) == std::array<int, 4>{'Z', 6, 0, 0}, "Ctrl+Alt, upper case");
    check(bytes({"Space"}) == std::array<int, 4>{0x20, 0, 0, 0}, "Space");
    // VkKeyScanW's codes (RTS 0x45B008): the 2ES6's valve on ; ' and the
    // 254 on [ ] (Brakes.dll polls them with GetAsyncKeyState).
    check(bytes({";", "'"}) == std::array<int, 4>{0xBA, 0, 0xDE, 0}, "; and ': VK_OEM_1, VK_OEM_7");
    check(bytes({"[", "]"}) == std::array<int, 4>{0xDB, 0, 0xDD, 0}, "[ and ]: VK_OEM_4, VK_OEM_6");
    check(bytes({"Shift+,", "."}) == std::array<int, 4>{0xBC, 1, 0xBE, 0}, ", and .: VK_OEM_COMMA, VK_OEM_PERIOD");
    check(bytes({"/", "-"}) == std::array<int, 4>{0xBF, 0, 0xBD, 0}, "/ and -");
}

// The DLLs' current directory: RTS's program folder in the installation,
// from which they name its files (testers 2026-12-27: the autopilot's list
// of lines, "../USAVPP_ROUTES", was looked for beside the game).
void working_folder_checks(const std::filesystem::path& executable, const std::u16string& module) {
    namespace fs = std::filesystem;
    const auto work = fs::temp_directory_path() / ("openrts_dllhost_folder_" + std::to_string(std::random_device{}()));
    fs::create_directories(work / "TRAINS" / "TRAINSET");
    fs::create_directories(work / "FAKE_LISTS");
    fs::create_directories(work / "elsewhere" / "deep");
    std::ofstream(work / "FAKE_LISTS" / "line.txt") << "Stations 0";
    const auto folder = [&](const fs::path& rts_root) {
        core::Vfs vfs;
        core::mount_installation(vfs, work, {});
        return trainplugin::dll_working_folder(vfs, rts_root);
    };
    const auto same = [](const fs::path& a, const fs::path& b) {
        std::error_code ec;
        return a.is_absolute() && fs::equivalent(a, b, ec);
    };
    check(same(folder(work / "RTS"), work / "TRAINS"), "no RTS folder: TRAINS, as deep in the installation");
    fs::create_directories(work / "RTS");
    fs::create_directories(work / "Program");
    check(same(folder({}), work / "RTS"), "RTS when no program folder is known");
    check(same(folder(work), work / "RTS"), "rts1.exe in the installation itself: RTS, not a folder up");
    check(same(folder(work / "elsewhere" / "deep"), work / "RTS"), "a program folder not beside TRAINS: RTS");
    check(same(folder(work / "Program"), work / "Program"), "the program folder beside TRAINS under another name");
    {
        core::Vfs empty;
        check(trainplugin::dll_working_folder(empty, work / "RTS").empty(), "no TRAINS on the disk: none");
    }

    // ALSNOn 10000 of the fake locomotive: it found the file.
    const auto found = [&](const fs::path& where) {
        std::string error;
        auto host = trainplugin::LegacyHost::start(&error, executable, where);
        if (!host) {
            std::printf("host in %s: %s\n", where.string().c_str(), error.c_str());
            return -1;
        }
        SetupRequest setup;
        setup.cars = {loco(module)};
        std::vector<ModuleReport> modules;
        EnterRequest enter;
        enter.car = 0;
        enter.cars = {input(0)};
        StepReply reply;
        if (!host->setup(setup, modules) || !host->enter(enter, reply)) return -1;
        StepRequest step;
        step.dt = 0.05f;
        step.cars = enter.cars;
        if (!host->step(step, reply) || reply.cars.empty()) return -1;
        return reply.cars[0].engine.alsn_on / 10000;
    };
    check(found(work / "RTS") == 1, "a file named from RTS's program folder is found");
    check(found({}) == 0, "not from the game's own folder");
    check(found(work / "gone") == 0, "a folder that is not there: the host starts all the same");
    std::error_code ec;
    fs::remove_all(work, ec);
}

int main(int argc, char** argv) {
    key_bytes_checks();
    if (argc < 3) {
        std::printf("usage: openrts_dllhost_test <openrts-dllhost32.exe> <fake_loco.dll>\n");
        return 2;
    }
    // Every by-name answer the host gives from its cache is scanned again;
    // a difference is logged ("the scan"), checked at the end.
    _putenv_s("OPENRTS_DLLHOST_NAME_CHECK", "1");
    std::string error;
    auto host = trainplugin::LegacyHost::start(&error, argv[1]);
    if (!host) {
        std::printf("host: %s\n", error.c_str());
        return 1;
    }
    const auto module = std::filesystem::path(argv[2]).u16string();
    working_folder_checks(argv[1], module);

    // Two engines joined by control cables, then a wagon.
    SetupRequest setup;
    setup.cars = {loco(module, 10.0f), loco(module, 20.0f), CarSpec{}};
    for (std::uint32_t i = 0; i < 3; ++i) setup.cars[i].key = i + 1; // the game's keys of the cars
    // The first engine's cab script: a NamedTriggersTable and one trigger
    // pair (vl80k_aux.sms has these two names).
    SoundTableSpec table;
    table.names = {u"aux on", u"aux off"};
    table.codes = {1, 2};
    table.pair_on = {{1}};
    setup.sound_tables = {table};
    setup.cars[0].sound_cab = 0;
    std::vector<ModuleReport> modules;
    check(host->setup(setup, modules), "setup");
    check(modules.size() == 1 && modules[0].status == 0, "the module loads");
    check(!modules.empty() && modules[0].version[1] == 104, "DLLVersion(1) = 104");

    EnterRequest enter;
    enter.car = 0;
    enter.cars = {input(0x20000), input(0x10000), input(0)};
    StepReply reply;
    check(host->enter(enter, reply), "enter");
    check(reply.cars.size() == 3, "three cars in the reply");
    if (reply.cars.size() == 3) {
        check(reply.cars[0].has_engine && reply.cars[1].has_engine, "both engines initialised");
        check((reply.cars[0].loco_flags & 0x21) == 0x21, "car 0 is master with its script loaded");
        check((reply.cars[1].loco_flags & 0x21) == 0x20, "car 1 is a slave with its script loaded");
        check(reply.cars[0].engine.panto == 3 && reply.cars[1].engine.panto == 3, "Init raised the pantographs");
        check(reply.cars[0].switches.size() == 3 && reply.cars[0].switches[0].state == 1, "Init set switch 0 with SetBoth");
    }

    StepRequest step;
    step.dt = 0.05f;
    step.cars = enter.cars;
    step.cars[0].velocity = step.cars[1].velocity = 2.0f;
    check(host->step(step, reply), "step");
    bool message = false, sound = false;
    for (const auto& m : reply.cars[0].messages)
        if (m.action == 14 && trainplugin::utf16_to_utf8(m.text) == "fake: init done") message = true;
    // The DLLs' GetAsyncKeyState is the host's: no key down while the game
    // has not got the keyboard (the ЭР9П's horn with the game minimised).
    check(reply.cars[0].engine.alsn_on == 7, "the DLL's GetAsyncKeyState import goes through the host; a display of a cab the host does not "
                                             "know is an empty one, not NULL");
    // The gamepad's keys (StepRequest::pad_keys) down as the keyboard's, not
    // without the keyboard.
    {
        StepRequest s = step;
        s.pad_keys = {0xBA};
        StepReply pressed;
        check(host->step(s, pressed) && pressed.cars[0].engine.alsn_on == 1007, "a gamepad's key down for the DLL's GetAsyncKeyState");
        s.keyboard = 0;
        check(host->step(s, pressed) && pressed.cars[0].engine.alsn_on == 7, "nor the gamepad's without the keyboard");
    }
    for (const auto t : reply.cars[0].sound_cab)
        if (t == 7) sound = true;
    check(message, "the ShowMessage text came through GlobalMsg");
    check(sound, "the cab sound trigger came through the SMS queue");
    check(std::abs(reply.cars[1].engine.equalising - 4.25f) < 1e-6f, "the master wrote into the slave's Engine");
    check(std::abs(reply.cars[0].engine.brake_force - 2.0f) < 1e-6f, "Run saw the velocity");
    check(std::abs(reply.cars[0].engine.power - 1.0f) < 1e-6f, "RTSGetInteger(TRAINDIR) answered 1");
    check(reply.cars[0].engine.wheelslip == 0 && !reply.tape_set, "no tape: RTSGetInteger(7) answers 0");
    // The tape (RTS 0x43929C / 0x43939C).
    {
        StepRequest s = step;
        s.tape_car = 1; // rolling on the slave
        check(host->step(s, reply), "step with the tape on car 1");
        check(reply.cars[0].engine.wheelslip == 10 && reply.cars[1].engine.wheelslip == 31,
              "RTSGetInteger(7): 1 on another engine, 3 on its own (LocoFlags 0x10000)");
        s.cars[0].velocity = 77.0f; // car 0 asks for it (1): refused, it rolls on another
        check(host->step(s, reply) && reply.cars[0].engine.wheelslip == 10 && !reply.tape_set,
              "RTSSetIntegerG(7, 1) while another engine records: 0, nothing changes");
        s.cars[0].velocity = 79.0f; // 2 | 4: take it over
        check(host->step(s, reply) && reply.tape_set && reply.tape_restart && reply.tape_car == 0,
              "RTSSetIntegerG(7, 6) takes the tape over");
        check(reply.cars[0].engine.wheelslip == 131, "it answered 1, then RTSGetInteger(7) said 3 with LocoFlags 0x10000");
        s.tape_car = 0;
        s.cars[0].velocity = 77.0f; // rolling on itself already: 2
        check(host->step(s, reply) && !reply.tape_set && reply.cars[0].engine.wheelslip == 231,
              "RTSSetIntegerG(7, 1) on its own tape: 2");
        s.cars[0].velocity = 78.0f; // 0: stop it
        check(host->step(s, reply) && reply.tape_set && reply.tape_car == -1 && reply.cars[0].engine.wheelslip == 100,
              "RTSSetIntegerG(7, 0) stops it: 1, then not rolling, the flag cleared");
    }
    // A cab door's CanBeOpened is ActDoor flag 4 from the .sd; the DLL takes
    // it away and gives it back (the ВЛ85's shutters of its high-voltage
    // chamber), the game sees it each step.
    {
        check(reply.cars[0].cab_doors_operable == std::vector<std::uint8_t>{1, 0}, "the cab doors' CanBeOpened from the .sd");
        // openRTS's extension of ts.h (openrts_ts.h): the display variables
        // its DLL set, each once with its last value.
        const auto& shown = reply.cars[0].display_variables;
        check(shown.size() == 7, ("seven display variables, got " + std::to_string(shown.size())).c_str());
        if (shown.size() == 7) {
            check(shown[0].display == "board" && shown[0].variable == "Destination" && shown[0].train == 1
                      && shown[0].kind == display_text && shown[0].text == "\xD0\x9A\xD0\xB8\xD1\x97\xD0\xB2",
                  "the train's destination, UTF-16 to UTF-8, the display's name in lower case");
            check(shown[1].display == "cab" && shown[1].variable == "Figure" && shown[1].train == 0 && shown[1].kind == display_number
                      && shown[1].number == 42.5 && shown[1].index == -1,
                  "the car's figure: its last value");
            // Version 2.
            check(shown[2].variable == "Lit" && shown[2].kind == display_bool && shown[2].number == 1.0, "a yes / no");
            check(shown[3].variable == "Stations" && shown[3].kind == display_list_size && shown[3].number == 3.0 && shown[3].index == -1,
                  "a list's length, its last one");
            check(shown[4].variable == "Stations" && shown[4].index == 0 && shown[4].field == "Name" && shown[4].kind == display_text
                      && shown[4].text == "\xD0\x9A\xD0\xB8\xD1\x97\xD0\xB2",
                  "a list item's text field");
            check(shown[5].index == 1 && shown[5].field == "Km" && shown[5].kind == display_number && shown[5].number == 12.5,
                  "a list item's number field");
            check(shown[6].variable == "Clicks" && shown[6].number == 0.0, "no clicks taken without any");
        }
        const auto& drawn = reply.cars[0].display_canvases;
        check(drawn.size() == 1, "one drawing finished");
        if (drawn.size() == 1) {
            check(drawn[0].display == "cab" && drawn[0].train == 0, "the drawing's display in lower case");
            check(drawn[0].commands.size() == 4, "its four commands, a rect of two numbers refused");
            if (drawn[0].commands.size() == 4) {
                check(drawn[0].commands[0].op == openrts::formats::CanvasOp::draw_color && drawn[0].commands[0].values.size() == 4,
                      "the draw colour");
                check(drawn[0].commands[1].op == openrts::formats::CanvasOp::rect && drawn[0].commands[1].values[2] == 3.0f, "the rect");
                check(drawn[0].commands[3].op == openrts::formats::CanvasOp::text
                          && drawn[0].commands[3].text == "\xD0\xA1\xD1\x82\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0",
                      "the text in UTF-8");
            }
        }
        // The player's clicks on the cab's buttons: each to its car's DLL,
        // the step after (OpenRTS_NextDisplayEvent).
        {
            StepRequest clicked = step;
            clicked.display_events = {{.car = 0, .display = "cab", .event = "horn", .value = "1", .number = 1.0},
                                      {.car = 1, .display = "cab", .event = "other", .value = "", .number = 0.0}};
            StepReply after;
            check(host->step(clicked, after), "step with clicks on the displays");
            std::string event, value;
            double clicks = -1.0;
            for (const auto& v : after.cars[0].display_variables) {
                if (v.variable == "Clicked") event = v.text;
                if (v.variable == "ClickedValue") value = v.text;
                if (v.variable == "Clicks") clicks = v.number;
            }
            check(clicks == 1.0 && event == "horn" && value == "1", "the DLL took its car's click, not the other car's");
            check(host->step(step, after), "step after the clicks");
            for (const auto& v : after.cars[0].display_variables)
                if (v.variable == "Clicks") check(v.number == 0.0, "a click is given once");
        }
        StepRequest s = step;
        s.cars[0].velocity = 61.0f; // the fake DLL turns them round
        check(host->step(s, reply) && reply.cars[0].cab_doors_operable == std::vector<std::uint8_t>{0, 1},
              "the DLL takes a door's CanBeOpened away and gives another's");
        check(host->step(step, reply), "step after the doors");
    }
    // Parameters by name (the host keeps the answers): each car its own
    // object for the same names; case aside, the first match; none missing.
    for (int again = 0; again < 3; ++again) {
        if (again) check(host->step(step, reply), "step again for the names");
        check(reply.cars.size() == 3 && reply.cars[0].engine.train_pipe_rate == 10.75f && reply.cars[1].engine.train_pipe_rate == 20.75f,
              again ? "by name again (kept): the same answers" : "by name: each car's own \"Alpha\", any case, \"missing\" none");
    }

    bool allowed = true;
    check(host->can_switch({0, 1, 2}, allowed) && !allowed, "CanSwitch refusal is honoured");
    check(host->can_switch({0, 0, 3}, allowed) && allowed, "CanSwitch allows switch 0 to 3");
    check(host->can_switch({0, 2, 1}, allowed) && allowed, "CanSwitch allows the reverser");
    for (int i = 0; i < 20; ++i) host->step(step, reply);
    // The reverser's Switched called ShellExecuteA: nothing opened, the
    // link handed to the game.
    check(host->take_messages().find("openrts-open: https://example.org/fake-loco") != std::string::npos,
          "a DLL's ShellExecute opens nothing in the host: the game is told");
    if (reply.cars.size() == 3) {
        check(reply.cars[0].switches[0].state == 3, "switch 0 reached state 3");
        check(reply.cars[0].switches[1].set_state == 0, "the refused switch did not move");
        check(reply.cars[0].engine.throttle == 3, "Switched(0) set the throttle");
        check(std::abs(reply.cars[0].engine.force - 3000.0f) < 1e-3f, "Run gave 3 kN");
        check(reply.cars[1].engine.throttle == 3, "the slave follows the master's throttle");
        check(std::abs(reply.cars[1].engine.force - 3000.0f) < 1e-3f, "the slave pulls too");
    }
    // A saved game (RTS 0x57194C / 0x57CD78): saved with the throttle at 3,
    // moved to 1, put back: the DLL goes on from 3.
    {
        std::vector<dllhost::CarDllState> saved;
        check(host->save_state(saved) && saved.size() == 2, "save_state: both engines");
        bool turned = false;
        check(host->can_switch({0, 0, 1}, turned) && turned, "the throttle to 1 after saving");
        for (int i = 0; i < 20; ++i) host->step(step, reply);
        check(reply.cars.size() == 3 && reply.cars[0].engine.throttle == 1, "the throttle at 1");
        StepReply back;
        check(host->restore_state(saved, back), "restore_state");
        check(back.cars.size() == 3 && back.cars[0].switches[0].state == 3 && back.cars[0].engine.throttle == 3,
              "restored: switch 0 and the throttle at 3 as saved");
        std::vector<dllhost::CarDllState> again;
        check(host->save_state(again) && again.size() == saved.size() && !again.empty() && again[0].bytes == saved[0].bytes,
              "saved again after restoring: the same bytes");
        for (int i = 0; i < 20; ++i) host->step(step, reply);
        check(reply.cars.size() == 3 && reply.cars[0].switches[0].state == 3 && reply.cars[1].engine.throttle == 3,
              "after restoring the DLLs go on from the saved state, the slave too");
        std::vector<dllhost::CarDllState> broken{{.car = 0, .bytes = {1, 2, 3}}};
        check(host->restore_state(broken, back), "a broken saved state is left out, not a failure");
    }
    // Dragging a switch (RTS 0x437E64 / 0x527190): the frame follows in
    // states, crossing a whole state fires Switched, the DLL can refuse,
    // and let go a controller takes the nearest state.
    bool moved = false;
    dllhost::SwitchState dragged;
    check(host->drag_switch({0, 0, 0.5f, 0}, moved, dragged) && moved, "drag switch 0 half a state");
    check(std::abs(dragged.current_frame - 3.5f) < 1e-4f, "the reply has the dragged frame at once");
    for (int i = 0; i < 3; ++i) host->step(step, reply);
    if (reply.cars.size() == 3) {
        check(std::abs(reply.cars[0].switches[0].current_frame - 3.5f) < 1e-4f, "a dragged switch keeps its frame");
        check(reply.cars[0].switches[0].state == 3, "no whole state crossed yet");
    }
    check(host->drag_switch({0, 0, 1.0f, 0}, moved, dragged) && moved, "drag switch 0 one state further");
    host->step(step, reply);
    if (reply.cars.size() == 3) {
        check(reply.cars[0].switches[0].state == 4, "crossing a state sets State");
        check(reply.cars[0].engine.throttle == 4, "Switched came with the crossing");
    }
    check(host->drag_switch({0, 1, 1.2f, 0}, moved, dragged) && !moved, "a drag the DLL refuses does not move");
    check(host->drag_switch({0, 0, 0.0f, 1}, moved, dragged) && moved, "let switch 0 go");
    for (int i = 0; i < 20; ++i) host->step(step, reply);
    if (reply.cars.size() == 3) {
        check(reply.cars[0].switches[0].state == 5 && reply.cars[0].switches[0].current_frame == 5.0f,
              "let go at 4.5, a controller goes to the nearest state");
        check(reply.cars[0].engine.throttle == 5, "and the DLL hears it");
    }

    // ALSN (RTS 0x508520): the three arrays and the next speed post.
    {
        StepRequest s = step;
        SignalInput ahead;
        ahead.distance = 500.0f;
        ahead.aspect[0] = 6;
        ahead.flags = 1;
        s.alsn_ahead = {ahead, ahead};
        s.alsn_behind = {ahead};
        s.next_limit = 16.0f;
        s.next_limit_distance = 300.0f;
        check(host->step(s, reply), "step with signals");
        if (reply.cars.size() == 3) {
            check(reply.cars[0].engine.charging_rate == 12.0f, "ALSN got two ahead, one behind, none passing");
            check(reply.cars[0].engine.handbrake_percent == 6.0f, "the aspect ahead");
            check(reply.cars[0].engine.dynamic_brake_percent == 16300.0f, "the next speed post in the integer slots");
        }
    }

    // Named SMS triggers and trigger pairs (RTS 0x4394F4, 0x439548): before
    // any pair code there are no PairedFlags (-2); then the pair's state.
    check(host->step(step, reply), "step for the sound tables");
    if (reply.cars.size() == 3) {
        check(reply.cars[0].engine.main_reservoir_rate == 108.0f, "\"Aux On\" is 1 (case aside), its pair not known yet (-2)");
        check(reply.cars[1].engine.main_reservoir_rate == 7.0f, "no script: 0 and -3");
    }
    {
        StepRequest s = step;
        SoundPairState pairs{.car = 0, .object = sound_cabin};
        pairs.on[0] = pairs.known[0] = 1;
        s.sound_pairs = {pairs};
        check(host->step(s, reply), "step with the pair on");
        check(reply.cars.size() == 3 && reply.cars[0].engine.main_reservoir_rate == 111.0f, "the pair is on");
        pairs.on[0] = 0;
        s.sound_pairs = {pairs};
        check(host->step(s, reply), "step with the pair off");
        check(reply.cars.size() == 3 && reply.cars[0].engine.main_reservoir_rate == 110.0f, "the pair is off");
    }

    // Track items (RTS 0x4805D8): ahead within the asked distance, under
    // the train always, signals never; the platform's station name.
    {
        StepRequest s = step;
        TrackItemSpec post{.id = 10, .type = 2};
        TrackItemSpec platform{.id = 11, .type = 3};
        platform.name = u"P1";
        platform.station = u"Станция";
        TrackItemSpec siding{.id = 12, .type = 4};
        TrackItemSpec signal{.id = 13, .type = 1};
        TrackItemSpec crossover{.id = 14, .type = 6};
        s.items = {post, platform, siding, signal, crossover};
        s.track_items = {{.distance = 300.0f, .z = 330.0f, .pos = item_ahead, .item = 10},
                         {.distance = 2000.0f, .z = 2030.0f, .pos = item_ahead, .item = 11},
                         {.distance = -10.0f, .z = 20.0f, .pos = item_under, .item = 12},
                         {.distance = 100.0f, .z = 130.0f, .pos = item_ahead, .item = 13},
                         {.distance = 50.0f, .z = -50.0f, .pos = item_behind, .item = 14}};
        s.items_range = 5000.0f;
        check(host->step(s, reply), "step with track items");
        if (reply.cars.size() == 3) {
            check(reply.cars[0].engine.ep_value == 224.0f, "within 1 km ahead and under: the speed post and the siding");
            check(reply.cars[0].engine.power_consuming == 7.0f, "the platform's station name (5 km)");
        }
        check(reply.items_wanted == 5000.0f, "the farthest distance asked comes back");
    }

    // ALSN's RTSSignalData (RTS 0x4903DC): the route database's entry.
    {
        StepRequest s = step;
        SignalUnitSpec unit{.id = 7};
        unit.tile[0] = -5;
        unit.tile[1] = 3;
        unit.name = u"M14";
        s.signal_units = {unit};
        SignalInput ahead;
        ahead.distance = 500.0f;
        ahead.unit = 7;
        s.alsn_ahead = {ahead};
        check(host->step(s, reply), "step with a named signal");
        check(reply.cars.size() == 3 && reply.cars[0].engine.independent_brake == 3003.0f, "ALSN sees the signal's name and tile");
        s.signal_units.clear();
        s.alsn_ahead[0].unit = -1;
        check(host->step(s, reply), "step with an unnamed signal");
        check(reply.cars.size() == 3 && reply.cars[0].engine.independent_brake == -1.0f, "no entry: no RTSSignalData");
    }

    // The control cable parts (the car menu): the slave gets LostMaster.
    {
        StepRequest s = step;
        s.cars[0].flags &= ~0x20000u;
        s.cars[1].flags &= ~0x10000u;
        check(host->step(s, reply), "step with the cable parted");
        check(reply.cars.size() == 3 && reply.cars[1].engine.auxiliary_rate == 7.0f, "the slave got LostMaster");
    }

    // A flipped car sees its velocity in its own direction.
    step.cars[1].flags |= 1;
    check(host->step(step, reply), "step with a flipped slave");
    check(std::abs(reply.cars[1].engine.brake_force + 2.0f) < 1e-6f, "the flipped car saw -velocity");
    check(std::abs(reply.cars[1].engine.power + 1.0f) < 1e-6f, "the flipped car's TRAINDIR is -1");
    check(reply.cars[1].engine.flags == 1u && reply.cars[0].engine.flags == 0u, "the flipped slave is shown turned");

    // The player's engine turned in its train too (coupled front to front
    // into another train, testers 2026-12-12): the DLLs see the turns
    // relative to it, as RTS shows the player his engine; its own speed and
    // TRAINDIR stay those of its real turn.
    {
        StepRequest s = step;
        s.cars[0].flags |= 1;
        s.train_direction = 0;
        check(host->step(s, reply), "step with the player's engine turned");
        check(reply.cars.size() == 3 && reply.cars[0].engine.flags == 0u && reply.cars[1].engine.flags == 0u,
              "the turned engine and its slave turned with it are shown not turned");
        check(reply.cars.size() == 3 && std::abs(reply.cars[0].engine.brake_force + 2.0f) < 1e-6f,
              "the turned engine saw -velocity");
        check(reply.cars.size() == 3 && std::abs(reply.cars[0].engine.power - 1.0f) < 1e-6f, "its TRAINDIR is 1");
    }

    // Coupling and cutting (RTS 0x469ED8 / 0x469858 -> 0x4F995C): the DLLs
    // keep their state, an engine coupled on joins the group as a slave
    // (bound and initialised), one cut off goes on running in its own train
    // (RTS: the cut train keeps flag 4, 0x4EEC50) and comes back as it is.
    {
        check(host->step(step, reply) && reply.cars.size() == 3, "step before the coupling");
        const auto switch0 = reply.cars.empty() ? 0u : reply.cars[0].switches[0].state;
        const auto throttle = reply.cars.empty() ? 0u : reply.cars[0].engine.throttle;
        std::printf("before the coupling: switch 0 at %u, throttle %u\n", switch0, throttle);
        auto added = loco(module, 30.0f);
        added.key = 4;
        ReconsistRequest r;
        r.trains = {{1, -1, {{reconsist_new, added}, {0, {}}, {1, {}}, {2, {}}}}};
        r.inputs = {input(0x20000), input(0x30000), input(0x10000 | 1), input(0)};
        check(host->reconsist(r, reply), "reconsist: an engine coupled on ahead");
        check(reply.cars.size() == 4, "four cars after the coupling");
        if (reply.cars.size() == 4) {
            check(reply.cars[1].switches.size() == 3 && reply.cars[1].switches[0].state == switch0 && reply.cars[1].engine.throttle == throttle
                      && switch0 != 1,
                  "the player's engine kept its state (no second Init: it sets switch 0 to 1)");
            check((reply.cars[1].loco_flags & 0x21) == 0x21, "the player's engine is still master");
            check(reply.cars[0].has_engine && (reply.cars[0].loco_flags & 0x21) == 0x20, "the new engine is bound as a slave");
            check(reply.cars[0].engine.panto == 0, "its Init had the standing train's state (1: no pantographs)");
            check(reply.cars[2].engine.auxiliary_rate == 7.0f, "the old slave kept its state");
        }
        StepRequest s = step;
        s.cars = r.inputs;
        check(host->step(s, reply), "step after the coupling");
        check(reply.cars.size() == 4 && reply.cars[0].engine.throttle == throttle, "the master drives the new slave");
        // Each car's outputs are taken as its own Run returns (RTS 0x424488):
        // the new slave stands ahead of its master, whose Run after it clears
        // its forces (testers: the ВЛ80С's rear cab driven, only its section
        // pulled). It hears the master of the step before.
        s.cars[0].velocity = s.cars[1].velocity = 1.5f;
        check(host->step(s, reply), "step for the slave ahead of its master");
        if (reply.cars.size() == 4) {
            const float pull = 1000.0f * static_cast<float>(throttle);
            check(throttle != 0 && reply.cars[1].engine.force == pull, "the master pulls");
            check(reply.cars[0].engine.force == pull, "the slave ahead of its master pulls too");
            check(reply.cars[0].engine.engine_force_count == 4 && reply.cars[0].engine.engine_forces[0] == pull, "its motor's force with it");
            check(reply.cars[0].engine.brake_force == s.cars[0].velocity && reply.cars[1].engine.brake_force == s.cars[1].velocity,
                  "and its brake force is its own");
        } else {
            check(false, "four cars with the slave ahead of its master");
        }
        check(reply.cars.size() == 4 && reply.cars[0].engine.train_pipe_rate == 30.75f && reply.cars[1].engine.train_pipe_rate == 10.75f
                  && reply.cars[2].engine.train_pipe_rate == 20.75f,
              "by name after the coupling: the new engine's own, the others' as they were");

        // The old slave (key 2) is cut off: LostMaster, and it goes on in a
        // train of its own (the player's train first, then the cut part).
        ReconsistRequest cut;
        cut.trains = {{1, -1, {{0, {}}, {1, {}}, {3, {}}}}, {3, -1, {{2, {}}}}};
        cut.inputs = {input(0x20000), input(0x10000), input(0), input(0)};
        cut.inputs[3].velocity = 3.0f;
        check(host->reconsist(cut, reply), "reconsist: a slave cut off into its own train");
        check(reply.cars.size() == 4 && reply.cars[1].engine.throttle == throttle, "the player's engine unchanged");
        if (reply.cars.size() == 4) {
            check(reply.cars[3].engine.auxiliary_rate == 7.0f, "the cut engine got LostMaster");
            check((reply.cars[3].loco_flags & 4) == 0, "it is no longer in the player's join");
        }
        s.cars = cut.inputs;
        check(host->step(s, reply), "step after the cut");
        check(reply.cars.size() == 4 && std::abs(reply.cars[3].engine.brake_force - 3.0f) < 1e-6f,
              "the cut engine's DLL still runs (Run saw its own train's velocity)");
        check(reply.cars.size() == 4 && std::abs(reply.cars[0].engine.brake_force - 2.0f) > 0.5f,
              "the player's train saw its own inputs");

        // And coupled back behind the player's engine: from the cut train.
        ReconsistRequest back;
        back.trains = {{1, -1, {{0, {}}, {1, {}}, {3, {}}, {2, {}}}}};
        back.inputs = {input(0x20000), input(0x30000), input(0x10000), input(0)};
        check(host->reconsist(back, reply), "reconsist: the cut engine coupled again");
        if (reply.cars.size() == 4) {
            check(reply.cars[2].has_engine && (reply.cars[2].loco_flags & 0x21) == 0x20, "it is a slave again");
            check(reply.cars[2].engine.auxiliary_rate == 7.0f && std::abs(reply.cars[2].engine.brake_force - 3.0f) < 1e-6f,
                  "with the state its own train left it in");
        } else {
            check(false, "four cars after coupling back");
        }

        // A car in no train is kept aside and comes back as it was.
        ReconsistRequest gone;
        gone.trains = {{1, -1, {{0, {}}, {1, {}}, {3, {}}}}};
        gone.inputs = {input(0x20000), input(0x10000), input(0)};
        check(host->reconsist(gone, reply) && reply.cars.size() == 3, "reconsist: the engine leaves every train");
        ReconsistRequest again;
        CarSpec parked;
        parked.key = 2;
        again.trains = {{1, -1, {{0, {}}, {1, {}}, {reconsist_parked, parked}, {2, {}}}}};
        again.inputs = back.inputs;
        check(host->reconsist(again, reply) && reply.cars.size() == 4 && reply.cars[2].engine.auxiliary_rate == 7.0f,
              "and comes back with its state");
        step.cars = again.inputs;
    }

    // Another player's two-section engine coupled on behind without the
    // control cable, handed over running (openrts_handover): the coupling
    // alone starts no DLL of it; its saved state, from DLLs that ran, starts
    // them (Init, then the state over it), its master drives its own second
    // section and the player's group stays his (testers 2026-12-04).
    {
        std::vector<dllhost::CarDllState> saved;
        check(host->save_state(saved) && saved.size() == 3, "save_state before the handover: three engines");
        const auto bytes_of = [&](const std::uint32_t car) {
            for (const auto& s : saved)
                if (s.car == car) return s.bytes;
            return std::vector<std::uint8_t>{};
        };
        auto first = loco(module, 40.0f);
        first.key = 5;
        auto second = loco(module, 50.0f);
        second.key = 6;
        ReconsistRequest r;
        r.trains = {{1, -1, {{0, {}}, {1, {}}, {2, {}}, {3, {}}, {reconsist_new, first}, {reconsist_new, second}}}};
        r.inputs = {input(0x20000), input(0x30000), input(0x10000), input(0), input(0x20000), input(0x10000)};
        check(host->reconsist(r, reply) && reply.cars.size() == 6, "reconsist: a two-section engine coupled on behind");
        check(reply.cars.size() == 6 && !reply.cars[4].has_engine && !reply.cars[5].has_engine, "the coupling alone starts none of its DLLs");
        StepReply back;
        // The master's state from the player's engine (car 1), the second
        // section's from his slave (car 2): both saved with their DLLs running.
        check(host->restore_state({{.car = 4, .bytes = bytes_of(1)}, {.car = 5, .bytes = bytes_of(2)}}, back), "restore_state of the handed-over engine");
        if (back.cars.size() == 6) {
            check(back.cars[4].has_engine && (back.cars[4].loco_flags & 0x21) == 0x21, "its DLL started, the master as saved");
            check(back.cars[5].has_engine && (back.cars[5].loco_flags & 0x21) == 0x20, "its second section's DLL started, a slave as saved");
            check(back.cars[4].switches.size() == 3 && back.cars[1].switches.size() == 3 && back.cars[4].switches[0].state == back.cars[1].switches[0].state
                      && back.cars[4].switches[0].state != 1,
                  "the saved switches over Init's (Init sets switch 0 to 1)");
            check((back.cars[1].loco_flags & 0x21) == 0x21 && (back.cars[0].loco_flags & 0x21) == 0x20, "the player's group stays his");
        } else {
            check(false, "six cars after restoring");
        }
        bool turned = false;
        check(host->can_switch({4, 0, 2}, turned) && turned, "the handed-over engine's throttle to 2 (its driver's hand)");
        StepRequest s = step;
        s.cars = r.inputs;
        s.cars[4].velocity = s.cars[5].velocity = 2.5f;
        for (int i = 0; i < 20; ++i) host->step(s, reply);
        if (reply.cars.size() == 6) {
            check(std::abs(reply.cars[4].engine.brake_force - 2.5f) < 1e-6f && std::abs(reply.cars[5].engine.brake_force - 2.5f) < 1e-6f,
                  "Run runs for both its sections");
            check(reply.cars[4].engine.throttle == 2 && reply.cars[5].engine.throttle == 2, "its master drives its own second section");
            check(std::abs(reply.cars[5].engine.force - 2000.0f) < 1e-3f, "and the second section pulls");
            check(reply.cars[1].engine.throttle != 2 && reply.cars[0].engine.throttle == reply.cars[1].engine.throttle,
                  "the player's group goes on at his throttle");
        } else {
            check(false, "six cars in the step");
        }
    }

    const auto messages = host->take_messages();
    if (!messages.empty()) std::printf("host said:\n%s", messages.c_str());
    check(messages.find("the scan") == std::string::npos, "every by-name answer kept was the scan's");
    host.reset(); // shutdown
    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("dllhost: all checks passed\n");
    return 0;
}
