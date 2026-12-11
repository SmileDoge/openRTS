// openRTS's САВПЭ, stage 1 (simulation/savpe.hpp): a line's voices read from
// a САВПЭ script's timetables, both ways the installed one makes them (of
// parts, of whole phrases), and the stops given the line that fits them.
#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

#include <openrts/formats/sound.hpp>
#include <openrts/simulation/savpe.hpp>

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

} // namespace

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
    if (failures == 0) std::cout << "savpe: ok" << std::endl;
    return failures == 0 ? 0 : 1;
}
