// openRTS's САВПЭ, stage 1 (simulation/savpe.hpp): a line's voices read from
// a САВПЭ script's timetables, both ways the installed one makes them (of
// parts, of whole phrases), and the stops given the line that fits them;
// stage 2 its device, stage 3 its screen and keys, stage 4 its timetables.
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#include <openrts/formats/sound.hpp>
#include <openrts/simulation/savpe.hpp>
#include <openrts/simulation/savpe_panel.hpp>
#include <openrts/simulation/savpe_timetable.hpp>
#include <openrts/trainplugin/legacy_consist.hpp>

namespace {

int failures = 0;

void check(const bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::cerr << "FAIL: " << what << std::endl;
    }
}

// Two lines: 20 of parts (as Moscow's), 33 of whole phrases (as Kuzbass's).
// (The parser folds the files' Latin letters, as RTS finds files.)
const char* const script = R"(SIMISA@@@@@@@@@@JINX0x1t______
Tr_SMS (
    NamedTriggersTable (
        "MDD_INFO_R20_6501_NUMBER" 6501
        "MDD_INFO_R20_6501_COUNT" 4
        "MDD_INFO_R20_6501_WEL_SOUND" 100
        "MDD_INFO_R20_6501_S1_SOUND" 101
        "MDD_INFO_R20_6501_S1_POS" 0
        "MDD_INFO_R20_6501_S2_SOUND" 102
        "MDD_INFO_R20_6501_S2_POS" 62
        "MDD_INFO_R20_6501_S3_SOUND" 103
        "MDD_INFO_R20_6501_S3_POS" 0
        "MDD_INFO_R20_6501_S4_SOUND" 104
        "MDD_INFO_R20_6501_S4_POS" 80
        "MDD_INFO_R33_6872_NUMBER" 6872
        "MDD_INFO_R33_6872_COUNT" 2
        "MDD_INFO_R33_6872_S1_SOUND" 201
        "MDD_INFO_R33_6872_S1_POS" 0
        "MDD_INFO_R33_6872_S2_SOUND" 202
        "MDD_INFO_R33_6872_S2_POS" 3443
    )
    ScalabiltyGroup( 5
        Streams ( 1
            Stream ( Triggers ( 7
                Discrete_Trigger ( 100 PlayOneShot ( 3 File ( "m/welk.wav" -1 ) File ( "m/aprel.wav" -1 ) File ( "m/vsemi.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 101 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/matveev.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 102 PlayOneShot ( 3 File ( "m/matveev.wav" -1 ) File ( "m/sled.wav" -1 ) File ( "m/ochakovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 103 PlayOneShot ( 3 File ( "m/sled.wav" -1 ) File ( "m/ochakovo.wav" -1 ) File ( "m/dver.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 104 PlayOneShot ( 2 File ( "m/ochakovo.wav" -1 ) File ( "m/konech.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 201 PlayOneShot ( 1 File ( "k/slZenkovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
                Discrete_Trigger ( 202 PlayOneShot ( 1 File ( "k/Zenkovo.wav" -1 ) SelectionMethod ( SequentialSelection ) ) )
            ) )
        )
    )
)
)";

// Stage 2: the device along a route of three stops (at 1000, 3000 and
// 6000 m, 200 m platforms), a line made of parts.
void device_checks() {
    using namespace openrts::simulation;
    using Kind = SavpeAnnouncement::Kind;
    SavpeVoiceLine line;
    line.next = "sled.wav";
    line.doors = "dver.wav";
    line.welcome = "welk.wav";
    line.all_stops = "vsemi.wav";
    line.terminus = "konech.wav";
    std::vector<SavpeStop> stops(3);
    const char* names[] = {"a.wav", "b.wav", "c.wav"};
    for (std::size_t i = 0; i < 3; ++i) {
        stops[i].voice = names[i];
        stops[i].length = 200.0;
        stops[i].km = 10.0f + static_cast<float>(i);
    }
    SavpeDevice device(stops, {1000.0, 3000.0, 6000.0}, &line);
    std::vector<SavpeAnnouncement> heard;
    const auto run = [&](double from, const double to, const float speed, const float seconds) {
        const float dt = 0.1f;
        for (float t = 0.0f; t < seconds; t += dt) {
            for (auto& a : device.update(from, speed, dt)) heard.push_back(std::move(a));
            if (speed > 0.0f) from = (std::min)(to, from + speed * dt);
        }
    };
    // Standing at the first stop's platform: the welcome, the next stop.
    run(990.0, 990.0, 0.0f, 20.0f);
    check(heard.size() == 2 && heard[0].kind == Kind::welcome && heard[1].kind == Kind::departure && heard[1].stop == 1,
          "at the start: the welcome, then the next stop some 15 s on");
    check(!heard.empty() && heard[0].files == std::vector<std::string>{"welk.wav", "c.wav", "vsemi.wav"},
          "the welcome: the last stop, all stops");
    check(heard.size() > 1 && heard[1].files == std::vector<std::string>{"sled.wav", "b.wav", "dver.wav"}, "leaving: next B, doors closing");
    // To the second: its arrival 200 m before the far end, then standing.
    heard.clear();
    run(990.0, 2990.0, 20.0f, 100.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::arrival && heard[0].stop == 1
              && heard[0].files == std::vector<std::string>{"b.wav", "sled.wav", "c.wav"},
          "arriving at B: B, next C");
    heard.clear();
    run(2990.0, 2990.0, 0.0f, 16.0f);
    check(heard.size() == 1 && heard[0].kind == Kind::departure && heard[0].stop == 2, "standing at B: next C, no welcome again");
    // Through C without stopping is impossible (the last); its arrival: the terminus.
    heard.clear();
    run(2990.0, 5990.0, 20.0f, 200.0f);
    check(heard.size() == 1 && heard[0].files == std::vector<std::string>{"c.wav", "konech.wav"}, "the last stop: its name, the terminus");
    // A stop gone by without standing: the next one announced past it.
    SavpeDevice passing(stops, {1000.0, 3000.0, 6000.0}, &line);
    heard.clear();
    for (double at = 500.0; at < 1200.0; at += 2.0)
        for (auto& a : passing.update(at, 20.0f, 0.1f)) heard.push_back(std::move(a));
    check(heard.size() == 2 && heard[0].kind == Kind::arrival && heard[1].kind == Kind::departure && heard[1].stop == 1,
          "gone by A: A's arrival, then next B past it");
    // A name without a voice: nothing said for it.
    stops[1].voice.clear();
    SavpeDevice mute(stops, {1000.0, 3000.0, 6000.0}, &line);
    check(mute.departure_files(1).empty() && mute.arrival_files(0) == std::vector<std::string>{"a.wav"},
          "no voice for B: its departure silent, A's arrival without the next");
    // Off the route: the coordinate between the stops' own.
    const auto along = device.along_by_km(10.5f);
    check(along && std::abs(*along - 2000.0) < 1.0, "off the route: 10.5 km is halfway between A and B");
    const auto beyond = device.along_by_km(13.0f);
    check(beyond && std::abs(*beyond - 9000.0) < 1.0, "beyond the last: on by the last pair");
}

// Stage 3: the screen and keys (simulation/savpe_panel.hpp), as the
// installed САВПЭ shows them: its pages, the entries, the run screen.
void panel_checks() {
    using namespace openrts;
    using simulation::SavpeKey;
    using Page = simulation::SavpePanel::Page;
    const std::vector<formats::EngineParameter> parameters = {
        {"USAVP_SW", 14.0f, {}},  {"USAVP_LAMP", 64.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"USAVP_STB", 106.0f, {}},
        {"USAVP_F1B", 107.0f, {}}, {"USAVP_DOPB", 110.0f, {}}, {"USAVP_TESTB", 112.0f, {}}, {"USAVP_1B", 113.0f, {}},
        {"USAVP_9B", 121.0f, {}},  {"USAVP_0B", 124.0f, {}},   {"ITP_F1B", 154.0f, {}},     {"USAVP_TRAIN", 0.0f, "ЭД4М"}};
    const auto c = simulation::savpe_controls(parameters);
    check(c.power == 14 && c.lamp == 64 && c.screen == 499 && c.go == 106 && c.f1 == 107 && c.extra == 110 && c.test == 112 &&
              c.digits[1] == 113 && c.digits[9] == 121 && c.digits[0] == 124 && c.train == "ЭД4М" && c.any(),
          "the controls from the .eng's USAVP parameters");
    simulation::SavpePanel panel(c.train);
    simulation::SavpePanelInputs in;
    in.clock = 12.0 * 3600.0;
    const auto t = [&](const std::size_t k) { return panel.texts()[k]; };
    panel.update(0.1f, in);
    check(!panel.powered() && t(11).empty() && t(0).empty(), "without power: nothing shown");
    panel.set_power(true);
    panel.update(0.25f, in);
    check(t(11) == u"савпэ мвпс" && t(12).empty() && t(14) == u"W", "power on: its name, a blinking block");
    panel.update(0.5f, in);
    check(t(14).empty(), "the block blinks (0.5 s)");
    panel.press(SavpeKey::f1); // not while it starts
    for (int i = 0; i < 20; ++i) panel.update(0.5f, in);
    check(panel.page() == Page::run && t(0) == u"12:00:00" && t(2) == u"0" && t(4) == u"0" && t(9) == u"     *" && t(1).empty(),
          "then the run screen: no train, the time and the speed");
    panel.press(SavpeKey::f1);
    panel.update(0.1f, in);
    check(t(11) == u"таб.номер- 0" && t(13) == u"ХХХхх", "F1: the driver's number");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11).starts_with(u"дата - ") && t(12).starts_with(u"базы - ") && t(13) == u"деньХХмесХХгодХХ", "ДОП: the date");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"время    отклон." && t(12) == u"12:00    от расп" && t(13) == u"ХХ:ХХ", "the time");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"маршрут-0" && t(13) == u"Хх", "the route");
    panel.press(SavpeKey::digit, 2);
    panel.update(0.1f, in);
    check(t(13) == u"2х", "a digit in the first empty place");
    panel.press(SavpeKey::digit, 0);
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(panel.route() == 20 && t(11) == u"поезд-мнвр  эд4м" && t(13) == u"ХХХХ", "the route taken; the train page with the series");
    for (const int d : {7, 1, 6, 1}) panel.press(SavpeKey::digit, d);
    panel.press(SavpeKey::digit, 5); // no empty place left
    panel.update(0.1f, in);
    check(t(13) == u"7161", "the train's number");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    const auto entered = panel.take_entered_train();
    check(entered && *entered == 7161u && !panel.take_entered_train() && panel.train() == 7161u, "the number given to the game once");
    check(t(11) == u"перегон-0" && t(13) == u"Ххх", "the stretch");
    panel.press(SavpeKey::extra);
    panel.update(0.1f, in);
    check(t(11) == u"1-настройка" && t(12) == u"2-режим", "the menu");
    panel.press(SavpeKey::extra);
    // The run screen with a train: three stops, a timetable.
    const double noon = 12.0 * 3600.0;
    panel.set_stops({0.0, 1500.0, 4000.0}, {200.0, 200.0, 200.0}, {-1.0, noon + 180.0, noon + 420.0}, {noon + 60.0, noon + 210.0, -1.0});
    in.speed = 12.0f;
    in.limit = 90.0f / 3.6f;
    in.aspect = 7;
    in.signal_distance = 300.0f;
    in.place = 0.0;
    panel.update(0.1f, in);
    check(panel.page() == Page::run && t(1) == u"90" && t(2) == u"43" && t(3) == u"*" && t(4) == u"0" && t(5) == u"0.0" && t(6) == u"з" &&
              t(7) == u"300",
          "with a train: the limit, the speed, the star, the distance standing, the signal and its distance");
    check(t(9) == u"03:00*" && t(8).empty() && t(10) == u"30", "the time to the next stop's arrival, not late, the speed it takes");
    in.aspect = 1;
    panel.update(0.1f, in);
    check(t(6) == u"к", "КЖ: к");
    in.aspect = 4;
    panel.update(0.1f, in);
    check(t(6) == u"ж", "Ж: ж");
    panel.press(SavpeKey::test);
    panel.update(0.1f, in);
    check(t(3).empty(), "ТЕСТ: the star off");
    panel.press(SavpeKey::test);
    panel.press(SavpeKey::go);
    panel.update(0.1f, in);
    check(t(3) == u"*" && panel.counting() && t(4) == u"15", "ПУСК: the way to the next stop counted, in hundreds of metres");
    in.place = 1000.0;
    panel.update(0.1f, in);
    check(t(4) == u"5", "it counts down");
    in.place = 1560.0;
    panel.update(0.1f, in);
    check(!panel.counting() && t(4) == u"0", "past the stop: 0 till the next ПУСК");
    in.place = 1490.0;
    in.speed = 0.0f;
    in.clock = noon + 190.0;
    panel.update(0.1f, in);
    check(t(9) == u"00:20*" && t(8).empty(), "standing at a stop: the time to its departure");
    in.clock = noon + 300.0;
    panel.update(0.1f, in);
    check(t(8) == u"*" && t(9) == u"00:00*" && t(10) == u"90", "late: the star, the target the limit");
    panel.set_power(false);
    panel.update(0.1f, in);
    check(!panel.powered() && t(0).empty() && t(11).empty(), "power off: nothing");
}

// Stage 4: the timetable maker (simulation/savpe_timetable.hpp).
void timetable_checks() {
    using namespace openrts::simulation;
    // 72 km/h all along, 0.5 m/s² both ways: 40 s up, 40 s down, 1200 m at 20 m/s.
    SavpeLimits flat;
    flat.posts = {{0.0, 20.0f}};
    const SavpeDriving plain{0.5f, 0.0f};
    const double run = savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, plain);
    check(std::abs(run - 140.0) < 1.5, "a run at one limit: up, along, down (" + std::to_string(run) + " s)");
    check(std::abs(savpe_running_time(flat, 0.0, 2000.0, 0.0, 10.0f, plain) - 220.0) < 1.5, "the train's own top speed");
    SavpeLimits slow = flat;
    slow.posts.push_back({1000.0, 10.0f});
    slow.posts.push_back({1200.0, 20.0f});
    const double short_train = savpe_running_time(slow, 0.0, 3000.0, 0.0, 0.0f, plain);
    const double long_train = savpe_running_time(slow, 0.0, 3000.0, 200.0, 0.0f, plain);
    check(short_train > savpe_running_time(flat, 0.0, 3000.0, 0.0, 0.0f, plain) + 5.0, "a lower limit on the way takes longer");
    check(long_train > short_train + 5.0, "a higher limit once the whole train has passed");
    SavpeLimits turn = flat;
    turn.turns = {{1000.0, 40.0f / 3.6f}};
    check(savpe_running_time(turn, 0.0, 2000.0, 100.0, 0.0f, plain) > run + 5.0, "a switch off the straight slows it");
    check(savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_strict) < savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_easy),
          "strict is quicker than easy");

    std::vector<SavpeStop> stops(3);
    stops[0].name = "A";
    stops[0].station = true;
    stops[0].km = 10.0f;
    stops[1].name = "B";
    stops[1].km = 12.0f;
    stops[2].name = "C";
    stops[2].station = true;
    stops[2].km = 15.0f;
    auto timetable = savpe_new_timetable(stops);
    check(timetable.stops.size() == 3 && timetable.stops[0].standing == 60 && timetable.stops[1].standing == 30,
          "a new timetable: every stop, 60 s at a station, 30 at a halt");
    timetable.number = 7161;
    timetable.path = "A - C.pat";
    timetable.start = 12.0 * 3600.0;
    const std::vector<double> along = {0.0, 2000.0, 5000.0};
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    const auto& s = timetable.stops;
    const double first = std::round(savpe_running_time(flat, 0.0, 2000.0, 0.0, 0.0f, savpe_strict));
    check(s[0].arrival < 0.0 && s[0].departure == 43200.0 && s[1].arrival == 43200.0 + first && s[1].departure == s[1].arrival + 30.0 &&
              s[2].arrival > s[1].departure && s[2].departure < 0.0,
          "the times: the start, each run and standing, no departure from the last");
    timetable.stops[1].stops = false;
    savpe_make_times(timetable, along, flat, 0.0, 0.0f);
    check(s[1].arrival < 0.0 && s[1].departure < 0.0 &&
              s[2].arrival == 43200.0 + std::round(savpe_running_time(flat, 0.0, 5000.0, 0.0, 0.0f, savpe_strict)),
          "an unticked stop passed at speed");

    check(savpe_direction(stops) == 1, "the kilometres rise");
    check(savpe_check_number(7161, 1) == SavpeNumberCheck::fits && savpe_check_number(7162, 1) == SavpeNumberCheck::odd_wanted &&
              savpe_check_number(6402, -1) == SavpeNumberCheck::fits && savpe_check_number(6401, -1) == SavpeNumberCheck::even_wanted &&
              savpe_check_number(5123, 0) == SavpeNumberCheck::not_suburban && savpe_check_number(716, 0) == SavpeNumberCheck::not_four_digits,
          "the number: four digits from 6 or 7, odd with the kilometres rising");

    timetable.stops[1].name = "Б\tэто";
    const auto text = savpe_write_timetables({timetable});
    const auto back = savpe_read_timetables(text);
    check(back.size() == 1 && back[0].number == 7161 && back[0].path == "A - C.pat" && back[0].strict && back[0].start == 43200.0 &&
              back[0].stops.size() == 3 && back[0].stops[1].name == "Б\tэто" && !back[0].stops[1].stops && back[0].stops[2].arrival == s[2].arrival &&
              back[0].stops[0].station && !back[0].stops[1].station && std::abs(back[0].stops[2].km - 15.0f) < 0.01f,
          "the file written and read back");

    std::vector<SavpeStop> changed = stops;
    changed[1].name = "X";
    std::vector<std::string> missing;
    const auto matched = savpe_match_stops(back[0], changed, &missing);
    check(matched == std::vector<int>{0, -1, 2} && missing == std::vector<std::string>{"Б\tэто"},
          "a saved timetable on a changed path: the stops matched by name, the missing told");
    check(savpe_clock_text(12 * 3600.0 + 5 * 60.0 + 7) == "12:05:07" && savpe_parse_clock("12:05") == 43500.0 && savpe_parse_clock("25:00") < 0.0 &&
              savpe_parse_clock("12") < 0.0,
          "the clock written and read");
}

} // namespace

// A consist whose Usavp.dll also runs an ИТП keeps the installed САВПЭ
// (testers 2026-12-15: openRTS's in v0.74.0 left the ЭД4М's ИТП dark).
void itp_checks() {
    using namespace openrts;
    formats::AuxLibraryDefinition usavp;
    usavp.module = "..\\Libraries\\Usavp\\Usavp.dll";
    usavp.parameters = {{"USAVP_SW", 14.0f, {}}, {"USAVP_DISP", 499.0f, {}}, {"ITP_F1B", 154.0f, {}}};
    formats::EngineDefinition with_itp;
    with_itp.aux_libraries.push_back(usavp);
    check(trainplugin::LegacyConsist::savpe_runs_itp(with_itp), "ЭД4М: Usavp.dll with ITP_ keys runs an ИТП");
    usavp.parameters = {{"USAVP_SW", 14.0f, {}}, {"USAVP_DISP", 499.0f, {}}};
    formats::EngineDefinition without_itp;
    without_itp.aux_libraries.push_back(usavp);
    check(!trainplugin::LegacyConsist::savpe_runs_itp(without_itp), "ЭП2К: Usavp.dll without ITP_ keys, openRTS's САВПЭ takes it");
    formats::AuxLibraryDefinition other = usavp;
    other.module = "..\\Libraries\\Usavpl\\Usavpl.dll";
    other.parameters = {{"itp_f1b", 154.0f, {}}};
    formats::EngineDefinition other_library;
    other_library.aux_libraries.push_back(other);
    check(!trainplugin::LegacyConsist::savpe_runs_itp(other_library), "ITP keys of another library are not the САВПЭ's");
}

int main() {
    using namespace openrts;
    const auto parsed = formats::parse_sound_script(script);
    check(parsed.ok(), "the script parses");
    const auto lines = simulation::savpe_voice_lines(parsed);
    check(lines.size() == 2, "two lines");
    if (lines.size() == 2) {
        const auto& moscow = lines[0];
        check(moscow.route == 20 && moscow.made_of_parts(), "line 20 is made of parts");
        check(moscow.next == "m/sled.wav" && moscow.doors == "m/dver.wav" && moscow.welcome == "m/welk.wav" && moscow.all_stops == "m/vsemi.wav"
                  && moscow.terminus == "m/konech.wav",
              "its common phrases");
        check(moscow.points.size() == 2 && moscow.points[0].km == 6.2f && moscow.points[0].name == "m/matveev.wav"
                  && moscow.points[1].name == "m/ochakovo.wav" && moscow.points[1].approach.size() == 3,
              "its stops: the name, what is said leaving the stop before and arriving");
        const auto& kuzbass = lines[1];
        check(kuzbass.route == 33 && !kuzbass.made_of_parts(), "line 33 is of whole phrases");
        check(kuzbass.points.size() == 1 && kuzbass.points[0].approach == std::vector<std::string>{"k/slzenkovo.wav"}
                  && kuzbass.points[0].arrival == std::vector<std::string>{"k/zenkovo.wav"} && kuzbass.points[0].name.empty(),
              "its stop: the phrases as they are");
    }
    // The stops: the line with most of them near its points, by km.
    std::vector<simulation::SavpeStop> stops(3);
    stops[0].km = 6.3f;
    stops[1].km = 7.95f;
    stops[2].km = 12.0f; // none near
    const int line = simulation::match_savpe_voices(stops, lines);
    check(line == 0, "line 20 fits the stops");
    check(stops[0].voice == "m/matveev.wav" && stops[1].voice == "m/ochakovo.wav" && stops[2].arrival.empty(),
          "each stop its voice within 0.3 km, none further");
    std::vector<simulation::SavpeStop> one(1);
    one[0].km = 344.3f;
    check(simulation::match_savpe_voices(one, lines) == -1, "a single stop fits no line (two at least)");
    device_checks();
    panel_checks();
    itp_checks();
    timetable_checks();
    if (failures == 0) std::cout << "savpe: ok" << std::endl;
    return failures == 0 ? 0 : 1;
}
