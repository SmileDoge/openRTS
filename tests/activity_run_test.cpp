// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// An RTS scenario's events run (viewer/src/activity_view) on a made-up
// world: the start's messages with a pause between, a modal message holding
// the rest, boarding and the report menu (F8), a signal overridden and let
// go, a coupling handing the train to another service (its OnStart), a place
// reached, a car's brake cylinder, an event enabled by another, outcomes not
// run named; with an installation, Novokuznetsk's "Скорый поезд 77" played
// through from the first report to the end of the shift.
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/activity.hpp>

#include "../viewer/src/activity_view.hpp"

namespace {

int failures = 0;

void check(const bool condition, const std::string& what) {
    if (!condition) {
        ++failures;
        std::cerr << "FAILED: " << what << '\n';
    }
}

using namespace openrts;
using viewer::ActivityTrainId;
using viewer::ActivityView;

// The world: who is in the cab, the places the trains have been to, cars'
// values, couplings to come, the signals overridden.
struct FakeWorld final : viewer::ActivityWorld {
    std::optional<ActivityTrainId> cab;
    std::vector<std::pair<ActivityTrainId, formats::ActivityPoint>> visited;
    double cylinder = 0.0;
    double speed = 0.0;
    double radio = 0.0; // the cab's stream 24 (the radio: 1 while the call to the station plays)
    bool all_cylinders = false; // every car's cylinder the same (else car 74's only)
    std::vector<std::pair<std::int32_t, std::uint32_t>> sounds;
    std::vector<bool> valves;
    std::vector<std::pair<ActivityTrainId, ActivityTrainId>> couplings;
    std::vector<std::pair<ActivityTrainId, ActivityTrainId>> reassigned;
    int overrides = 0, cancels = 0;
    std::optional<simulation::SignalOverride> last;
    struct Block {
        std::uint32_t service{};
        std::int32_t point{};
        bool enabled = false;
    };
    std::vector<Block> blocks; // ReleaseBlockPoint / EnableBlockPoint
    std::optional<std::size_t> reversed; // the reverse points the player's train reached
    std::size_t cars = 1;                         // the cars of every train (WagonState without WagonNum)
    std::map<std::int32_t, double> drags;         // the chocks by car number (Drag)
    std::vector<viewer::ActivityUncoupling> cuts; // to come (UncoupleCars)
    std::optional<viewer::ActivityUncoupleRule> rule;
    std::vector<std::pair<std::uint32_t, bool>> startups;
    std::vector<float> limits;
    std::vector<ActivityTrainId> arrivals; // trains to come onto the track
    [[nodiscard]] std::vector<ActivityTrainId> take_started() override { return std::exchange(arrivals, {}); }
    mutable std::set<std::string> reaches; // the ReachWith words asked
    std::pair<std::int32_t, bool> station{-5, false}; // the stop the boarding is at, over or not
    [[nodiscard]] bool station_reached(ActivityTrainId, const std::int32_t number, const bool left) const override {
        return station.second == left && station.first >= 0 && (number < 0 || number == station.first);
    }
    std::map<ActivityTrainId, double> ends; // how far a train is from its path's end
    [[nodiscard]] std::optional<double> to_path_end(const ActivityTrainId train) const override {
        const auto at = ends.find(train);
        return at == ends.end() ? std::nullopt : std::optional(at->second);
    }
    std::vector<ActivityTrainId> removed;
    void remove_train(const ActivityTrainId train) override { removed.push_back(train); }
    [[nodiscard]] bool has_train(const ActivityTrainId train) const override {
        return std::find(removed.begin(), removed.end(), train) == removed.end();
    }
    std::vector<viewer::ActivityCutOrder> orders;
    bool uncouple(const viewer::ActivityCutOrder& order) override {
        orders.push_back(order);
        cuts.push_back({.train = order.train, .head = 1, .tail = 18, .cut = {}, .cut_id = order.new_id});
        return true;
    }
    std::vector<std::pair<std::int32_t, double>> brakes;
    void emergency_brake(ActivityTrainId, const std::int32_t car, const double time) override { brakes.emplace_back(car, time); }
    std::optional<bool> shunting;
    void set_signal_mode(ActivityTrainId, const bool on) override { shunting = on; }
    std::vector<viewer::ActivityFailure> failed;
    [[nodiscard]] std::vector<viewer::ActivityFailure> take_failures() override { return std::exchange(failed, {}); }
    [[nodiscard]] std::size_t car_count(ActivityTrainId) const override { return cars; }
    [[nodiscard]] std::vector<viewer::ActivityUncoupling> take_uncouplings() override { return std::exchange(cuts, {}); }
    void set_default_uncouple(ActivityTrainId, const viewer::ActivityUncoupleRule& r) override { rule = r; }
    void set_service_startup(const std::uint32_t service, const bool starts) override { startups.emplace_back(service, starts); }
    void set_speed_limit(ActivityTrainId, const float limit) override { limits.push_back(limit); }
    std::vector<std::string> ignores; // Start / StopIgnoringSignals and the like
    void ignore_signals(const ActivityTrainId train, const bool on) override {
        ignores.push_back((on ? "signals off " : "signals on ") + std::to_string(train.service) + ' ' + std::to_string(train.train));
    }
    void ignore_speed_limits(const ActivityTrainId train, const bool on) override {
        ignores.push_back((on ? "limits off " : "limits on ") + std::to_string(train.service) + ' ' + std::to_string(train.train));
    }
    [[nodiscard]] std::optional<std::size_t> reverse_points_reached(ActivityTrainId) const override { return reversed; }
    [[nodiscard]] bool released(const std::uint32_t service, const std::int32_t point) const {
        return std::any_of(blocks.begin(), blocks.end(), [&](const Block& b) { return b.service == service && b.point == point && !b.enabled; });
    }
    void set_block_point(const std::uint32_t service, const std::int32_t point, const bool enabled, double) override {
        blocks.push_back({service, point, enabled});
    }

    [[nodiscard]] bool in_cab(const ActivityTrainId train) const override { return cab && *cab == train; }
    [[nodiscard]] bool near(const ActivityTrainId train, const formats::ActivityPoint& at, const double radius, const std::string_view reach) const override {
        reaches.emplace(reach);
        for (const auto& [who, p] : visited) {
            if (!(who == train)) continue;
            const double dx = (p.tile_x - at.tile_x) * 2048.0 + p.x - at.x;
            const double dz = (p.tile_z - at.tile_z) * 2048.0 + p.z - at.z;
            if (std::hypot(dx, dz) <= radius) return true;
        }
        return false;
    }
    [[nodiscard]] std::optional<double> car_value(const viewer::ActivityCarRef& car, std::string_view, const std::string_view name, int,
                                                  int) const override {
        if (name == "BrakeCylinder" && (car.number == 74 || all_cylinders)) return cylinder;
        if (name == "Velocity") return speed;
        if (name == "SMSStream") return radio;
        if (name == "Drag") {
            const auto d = drags.find(car.number);
            return d == drags.end() ? 0.0 : d->second;
        }
        return std::nullopt;
    }
    void sound_trigger(const std::int32_t object, const std::uint32_t code, const viewer::ActivityCarRef&) override {
        sounds.emplace_back(object, code);
    }
    void modify_wagons(ActivityTrainId, const formats::ActivityWagonGroup& group) override {
        if (group.ends_clear & 0xC0u) valves.push_back(true);
        if (group.ends_set & 0xC0u) valves.push_back(false);
    }
    [[nodiscard]] std::vector<std::pair<ActivityTrainId, ActivityTrainId>> take_couplings() override { return std::exchange(couplings, {}); }
    std::vector<viewer::ActivityAssignment> assignments;
    void reassign(const ActivityTrainId from, const ActivityTrainId to, const viewer::ActivityAssignment& how) override {
        reassigned.emplace_back(from, to);
        assignments.push_back(how);
        if (cab && *cab == from) cab = to;
        for (auto& [who, p] : visited)
            if (who == from) who = to;
    }
    bool override_signal(const formats::ActivityPoint&, const std::optional<simulation::SignalOverride>& value) override {
        (value ? overrides : cancels) += 1;
        last = value;
        return true;
    }
};

// Runs `seconds` of game time in frames, closing modal messages as they come
// when `ok` (the player's OK).
void run(ActivityView& view, viewer::ActivityWorld& world, double& clock, const double seconds, const bool ok = true) {
    for (double t = 0.0; t < seconds; t += 0.1) {
        if (ok && view.holds()) view.close_message();
        const float elapsed = view.holds() ? 0.0f : 0.1f; // the game waits for a modal message
        clock += elapsed;
        view.update(elapsed, clock, world);
    }
}

constexpr const char* sample = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Run" ) ActivityStarts ( 09:20:00 ) PlayerStartsInTile ( 1 2 ) PlayerStartPosition ( 0 0 0 ) )
ActivityMenus ( 2
	ActivityMenu ( MenuID ( 1 ) Name ( "Station" ) MenuItems ( 1 MenuItem ( ItemLabel ( "Report" ) MenuItemID ( 1 ) Enabled ( 1 ) Visible ( 1 ) ) ) )
	ActivityMenu ( MenuID ( 3 ) Name ( "Brakes" ) MenuItems ( 1 MenuItem ( ItemLabel ( "Ready" ) MenuItemID ( 3 ) Enabled ( 1 ) Visible ( 1 ) ) ) )
)
GlobalEvents ( 1
	ServiceEvent ( ID ( 1 ) ActivationLevel ( 1 ) Enabled ( 1 ) Action ( ActivityStarts ( FirstStartOnly ( 1 ) ) )
		Outcome ( ShowMessage ( Text ( "first" ) ShowModal ( 1 ) ) Suspend ( 1.0 ) ShowMessage ( Text ( "second" ) ShowModal ( 1 ) ) ) )
)
Services (
	Service ( ID ( 1 ) Name ( "Shunting" ) Type ( PLAYER ) Path ( A 1 )
		ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( Loco 1 ) TrainStartTime ( 09:19:00 ) ) )
		ServiceEvents ( 4
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( PlayerBoardsTrain ( Area ( CABIN ) ) ) Outcome ( SetMainMenu ( 1 ) ) )
			ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 1 ) ) )
				Outcome ( ShowMessage ( Text ( "wait" ) ShowModal ( 1 ) ) Suspend ( 10.0 ) ShowMessage ( Text ( "go" ) ShowModal ( 1 ) ) SetMainMenu ( -1 )
					SignalOverride ( Position ( 1 2 10 0 20 ) SignalMode ( SHUNTING ) SetAspect ( -1 RESTRICTING ) SetDrawState ( -1 -2 ) )
					ReleaseBlockPoint ( 1 1 ) EnableEvent ( 1 4 ) ) )
			ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Action ( CoupleCars ( ConjTrainID ( 2 4 ) ) ) Outcome ( AssignService ( NewID ( 4 1 ) NewPathLoad (  ) ) ) )
			ServiceEvent ( ID ( 4 ) Enabled ( 0 ) Action ( ReachLocation ( Location ( 1 2 100 0 0 ) Radius ( 5 ) ) ) Outcome ( PostMessage ( Text ( "enabled one" ) ) ) )
		)
	)
	Service ( ID ( 2 ) Name ( "Standing" ) Type ( STATIC ) ServiceTrains ( 1 Train ( ID ( 4 ) Consist ( Cars 1 ) ) ) )
	Service ( ID ( 4 ) Name ( "Express" ) Type ( PLAYER ) Path ( B 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( Loco 1 ) ) )
		ServiceEvents ( 4
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( OnStart (  ) )
				Outcome ( SetMainMenu ( 3 ) SignalOverride ( Position ( 1 2 10 0 20 ) Cancel (  ) ) StartWagonStateTracking ( Enable ( 1 ) ) ) )
			ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 3 ) MenuItemID ( 3 ) ) )
				Outcome ( ShowHint ( Text ( "brake" ) ) ) )
			ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Action ( WagonState ( TrainID ( 4 1 ) AboveOrEqual ( WAGON BrakeCylinder 0 -1 1.4 ) WagonNum ( 74 ) ) )
				Outcome ( PostMessage ( Text ( "braked" ) ) ) )
			ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Action ( ReachLocation ( Location ( 1 3 0 0 0 ) Radius ( 15 ) ) )
				Outcome ( Suspend ( 2 ) SuccessfullyCompleteActivity (  ) ) )
		)
	)
)
)";

// What RTS's activity.pdf says of the events: a message's buttons and
// OnCloseMessageBox, the activation level, Suspend ( 0 ) till ActivateEvent,
// WagonState only while tracked, a Permanent event's dynamic relation each
// time it comes true, sounds and end valves.
constexpr const char* semantics = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Rules" ) ActivityStarts ( 10:00:00 ) )
GlobalEvents ( 5
	ServiceEvent ( ID ( 5 ) ActivationLevel ( 0 ) Enabled ( 1 ) Action ( ActivateByTimer ( 0 ) ) Outcome ( PostMessage ( Text ( "too early" ) ) ) )
	ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ActivityStarts (  ) )
		Outcome ( ShowMessage ( MsgID ( 7 ) Text ( "ask" ) Buttons ( MB_YESNO ) ) Suspend ( 0 ) PostMessage ( Text ( "resumed" ) ) ) )
	ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( OnCloseMessageBox ( MsgID ( 7 ) ButtonID ( ID_NO ) ) )
		Outcome ( IncreaseActivationLevel ( -1 3 1 ) IncreaseActivationLevel ( -1 5 1 ) ActivateEvent ( -1 1 ) StartWagonStateTracking ( Enable ( 1 ) TrainID ( 1 1 ) ) ) )
	ServiceEvent ( ID ( 3 ) ActivationLevel ( 0 ) Enabled ( 1 ) Action ( ActivateByTimer ( 2 ) )
		Outcome ( PostMessage ( Text ( "levelled" ) ) SendSoundTrigger ( 0 901 ) ) )
	ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Permanent ( 1 ) Action ( WagonState ( TrainID ( 1 1 ) WagonNum ( 0 ) IncPast ( WAGON Velocity 0 0 5 ) ) )
		Outcome ( PostMessage ( Text ( "fast" ) ) ModifyWagons ( WagonParameters ( 1 WagonGroup ( OpenEndValves ( 1 ) ) ) ) ) )
)
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) ) ) )
)";

std::size_t journal_count(const ActivityView& view, const std::string& text);

// Reports kept in services without a train (testers' scenario of 2026-12-27):
// RTS asks every service's events for a menu's item, a closed message and the
// time (0x5C9C08, 0x5CC91C), a train's service only for the rest.
constexpr const char* reports = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Reports" ) ActivityStarts ( 01:00:00 ) )
ActivityMenus ( 2
	ActivityMenu ( MenuID ( 1 ) Name ( "Dispatcher" ) MainActivityMenu ( 1 ) MenuItems ( 3
		MenuItem ( ItemLabel ( "Taken over" ) MenuItemID ( 1 ) Enabled ( 1 ) Visible ( 1 ) )
		MenuItem ( ItemLabel ( "Brakes" ) MenuItemID ( 2 ) Enabled ( 0 ) Visible ( 1 ) )
		MenuItem ( ItemLabel ( "Ready" ) MenuItemID ( 3 ) Enabled ( 1 ) Visible ( 0 ) ) ) )
	ActivityMenu ( MenuID ( 2 ) Name ( "Shunting" ) MenuItems ( 1 MenuItem ( ItemLabel ( "Done" ) MenuItemID ( 1 ) ) ) )
)
Services (
	Service ( ID ( 1 ) Name ( "player" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 01:00:00 ) ) )
		ServiceEvents ( 1
			ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 1 ) ) ) Outcome ( PostMessage ( Text ( "own" ) ) ) ) ) )
	Service ( ID ( 3 ) Name ( "player_loc" ) Type ( STATIC ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( "" 1 ) ) )
		ServiceEvents ( 4
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 1 ) ) )
				Outcome ( AssignService ( NewPathLoad ( player ) ) AssignService ( NewID ( 1 1 ) ) ShowMessage ( MsgID ( 5 ) Text ( "answer" ) Buttons ( MB_OK ) )
					ReleaseBlockPoint ( 1 1 ) ModifyMenuItem ( 1 1 -1 0 ) ModifyMenuItem ( 1 2 -1 1 ) ModifyMenuItem ( 1 3 1 -1 ) ModifyMenuItem ( 7 1 1 1 ) ) )
			ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( OnCloseMessageBox ( MsgID ( 5 ) ButtonID ( ID_OK ) ) ) Outcome ( PostMessage ( Text ( "closed" ) ) ) )
			ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Action ( ActivateOnTime ( Time ( 01:00:03 ) ) ) Outcome ( PostMessage ( Text ( "by the clock" ) ) ) )
			ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Action ( PlayerBoardsTrain ( Area ( CABIN ) ) ) Outcome ( PostMessage ( Text ( "a train's" ) ) ) ) ) )
)
)";

// The timers as RTS's activities write them: Time ( ... ) inside.
constexpr const char* timers = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Timers" ) ActivityStarts ( 10:00:00 ) )
GlobalEvents ( 4
	ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ActivateByTimer ( Time ( 5.0 ) ) ) Outcome ( PostMessage ( Text ( "five" ) ) EnableEvent ( -1 2 ) ) )
	ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Action ( ReachReversePoint ( PointID ( 1 ) ) ) Outcome ( PostMessage ( Text ( "reversed" ) ) ) )
	ServiceEvent ( ID ( 2 ) Enabled ( 0 ) Action ( ActivateByTimer ( Time ( 3.0 ) ) ) Outcome ( PostMessage ( Text ( "three more" ) ) ) )
	ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Action ( ActivateOnTime ( Time ( 10:00:12 ) ) ) Outcome ( PostMessage ( Text ( "on time" ) ) ) )
)
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) ) ) )
)";

void test_timers() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(timers));
    check(activity->ok() && activity->global_events.size() == 4, "the timers read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    view.start(clock, world);
    run(view, world, clock, 4.0, false);
    check(journal_count(view, "five") == 0, "ActivateByTimer ( Time ( 5 ) ) waits 5 s");
    run(view, world, clock, 1.5, false);
    check(journal_count(view, "five") == 1, "ActivateByTimer ( Time ( 5 ) ) fires after 5 s");
    run(view, world, clock, 2.0, false);
    check(journal_count(view, "three more") == 0, "a timer counts from its EnableEvent");
    run(view, world, clock, 1.5, false);
    check(journal_count(view, "three more") == 1, "a timer fires its time after its EnableEvent");
    check(journal_count(view, "on time") == 0, "ActivateOnTime ( Time ( 10:00:12 ) ) waits for the time");
    run(view, world, clock, 4.0, false);
    check(journal_count(view, "on time") == 1, "ActivateOnTime ( Time ( 10:00:12 ) ) fires at the time");
    world.reversed = 1;
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "reversed") == 0, "ReachReversePoint ( PointID ( 1 ) ): not at the first reverse point");
    world.reversed = 2;
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "reversed") == 1, "ReachReversePoint ( PointID ( 1 ) ): at the second");
}

// The game's time faster (Ctrl++): Suspend goes by it, ten times as fast here.
void test_faster_time() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(sample));
    for (const float pace : {1.0f, 10.0f}) {
        ActivityView view(activity);
        FakeWorld world;
        double clock = 9 * 3600 + 20 * 60;
        view.start(clock, world);
        view.close_message();
        int frames = 0; // of 0.02 s; Suspend ( 1.0 ), then "second"
        for (; frames < 200 && journal_count(view, "second") == 0; ++frames) {
            clock += 0.02 * pace;
            view.update(0.02f, clock, world, 0.02f * pace);
        }
        const int wanted = pace > 1.0f ? 5 : 50;
        check(std::abs(frames - wanted) <= 2, "Suspend ( 1.0 ) at x" + std::to_string(static_cast<int>(pace)) + ": " + std::to_string(frames) + " frames");
    }
}

// The Pavlovsk exam's engine: failures by OnActivationLevel, the stop
// (ReachVelocity), the cut (SetDefaultUncouple, UncoupleCars), a WagonState
// on each car, SetSpeedLimit, ChangeServiceStartupType.
constexpr const char* exam = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Exam" ) ActivityStarts ( 10:00:00 ) )
GlobalEvents ( 2
	ServiceEvent ( ID ( 3 ) ActivationLevel ( 0 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnActivationLevel ( WhenAbove ( 0 ) ) )
		Outcome ( PostMessage ( Text ( "chocks left" ) ) SetActivationLevel ( -1 12 1 ) ) )
	ServiceEvent ( ID ( 12 ) ActivationLevel ( 0 ) Enabled ( 1 ) Action ( OnActivationLevel ( WhenAbove ( 0 ) ) ) Outcome ( ActivityFailed (  ) ) )
)
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) )
	ServiceEvents ( 4
		ServiceEvent ( ID ( 0 ) Enabled ( 1 ) Action ( OnStart (  ) )
			Outcome ( StartWagonStateTracking ( Enable ( 1 ) TrainID ( 1 1 ) ) SetSpeedLimit ( 11.9 ) ChangeServiceStartupType ( NewStartupType ( NONE ) TrainID ( 6 -1 ) ) ) )
		ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( WagonState ( All (  ) AboveOrEqual ( WAGON Velocity 0 -1 0.5 ) Above ( WAGON Drag 0 -1 0 ) ) )
			Outcome ( SetActivationLevel ( -1 3 1 ) ) )
		ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( ReachVelocity ( SpeedNotAbove ( 0.0 ) ) )
			Outcome ( PostMessage ( Text ( "stopped" ) ) SetDefaultUncouple ( NewID ( 2 1 ) NewType ( STATIC ) MainWagon ( 0001-0001-0000 ) ) EnableEvent ( 1 3 ) ) )
		ServiceEvent ( ID ( 3 ) Enabled ( 0 ) Action ( UncoupleCars ( WagonRange ( 2 0 ) ) ) Outcome ( PostMessage ( Text ( "cut" ) ) ) )
	) ) )
)";

void test_exam() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(exam));
    check(activity->ok() && activity->global_events.size() == 2, "the exam reads");
    ActivityView view(activity);
    FakeWorld world;
    world.cars = 3;
    world.speed = 3.0;
    double clock = 10 * 3600;
    view.start(clock, world);
    run(view, world, clock, 0.5, false);
    check(world.limits.size() == 1 && std::abs(world.limits[0] - 11.9f) < 1e-4f, "SetSpeedLimit ( 11.9 ) to the world");
    check(world.startups.size() == 1 && world.startups[0] == std::pair<std::uint32_t, bool>{6, false},
          "ChangeServiceStartupType ( NONE TrainID ( 6 -1 ) ) holds service 6");
    check(journal_count(view, "stopped") == 0, "ReachVelocity ( SpeedNotAbove ( 0 ) ): not on the move");
    world.speed = 0.0;
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "stopped") == 1, "ReachVelocity ( SpeedNotAbove ( 0 ) ): standing");
    check(world.rule && world.rule->new_id && world.rule->new_id->service == 2 && world.rule->new_id->train == 1 && world.rule->main_wagon
              && world.rule->main_wagon->by_id && world.rule->main_wagon->number == 0 && world.rule->new_type == "STATIC",
          "SetDefaultUncouple: NewID, NewType, MainWagon");
    world.cuts.push_back({.train = {1, 1}, .head = 3, .tail = 2, .cut = {}});
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "cut") == 0, "UncoupleCars ( WagonRange ( 2 0 ) ): not after 3 cars");
    world.cuts.push_back({.train = {1, 1}, .head = 2, .tail = 3, .cut = {}});
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "cut") == 1, "UncoupleCars ( WagonRange ( 2 0 ) ): after the first 2 cars");
    check(view.outcome() == ActivityView::Outcome::running, "no failure yet");
    world.speed = 3.0;
    world.drags[2] = 1.0;
    run(view, world, clock, 1.0, false);
    check(journal_count(view, "chocks left") == 1, "WagonState without WagonNum: car 2's chock seen; OnActivationLevel fires once");
    check(view.outcome() == ActivityView::Outcome::failed, "SetActivationLevel ( -1 12 1 ): ActivityFailed");
}

// A traffic train told to pass signals at danger and back (testers
// 2026-12-25: it stood before one for good), and the same for speed limits.
void test_ignoring() {
    const auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Ignoring" ) ActivityStarts ( 10:00:00 ) )
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) )
	ServiceEvents ( 1
		ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( OnStart (  ) )
			Outcome ( StartIgnoringSignals ( NORMAL TrainID ( 6 1 ) ) StartIgnoringSignals (  ) StopIgnoringSignals ( SHUNTING )
				StartIgnoringSpeedLimits ( TrainID ( 6 1 ) ) StopIgnoringSignals ( NORMAL TrainID ( 6 1 ) ) StopIgnoringSpeedLimits (  ) ) )
	) ) )
)"));
    check(activity->ok(), "the ignoring scenario reads");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    view.start(clock, world);
    run(view, world, clock, 0.5, false);
    std::string said;
    for (const auto& line : world.ignores) said += line + "; ";
    check(said == "signals off 6 1; signals off 1 1; limits off 6 1; signals on 6 1; limits on 1 1; ",
          "Start / StopIgnoringSignals and SpeedLimits reach their trains: " + said);
}

// What rts1.exe does with an event that has fired, its pauses and timers
// (0x5C9DB4, 0x5CC91C; read 2026-12-31).
constexpr const char* rules = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Rules 2" ) ActivityStarts ( 10:00:00 ) )
ActivityMenus ( 1 ActivityMenu ( MenuID ( 1 ) Name ( "M" ) MainActivityMenu ( 1 ) MenuItems ( 9
	MenuItem ( ItemLabel ( "1" ) MenuItemID ( 1 ) ) MenuItem ( ItemLabel ( "2" ) MenuItemID ( 2 ) ) MenuItem ( ItemLabel ( "3" ) MenuItemID ( 3 ) )
	MenuItem ( ItemLabel ( "4" ) MenuItemID ( 4 ) ) MenuItem ( ItemLabel ( "5" ) MenuItemID ( 5 ) ) MenuItem ( ItemLabel ( "6" ) MenuItemID ( 6 ) )
	MenuItem ( ItemLabel ( "7" ) MenuItemID ( 7 ) ) MenuItem ( ItemLabel ( "8" ) MenuItemID ( 8 ) ) MenuItem ( ItemLabel ( "9" ) MenuItemID ( 9 ) ) ) ) )
GlobalEvents ( 1
	ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ActivateByTimer ( Time ( 1.0 ) ) ) Outcome ( PostMessage ( Text ( "once" ) ) ) )
	ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 1 ) ) ) Outcome ( EnableEvent ( -1 1 ) ) )
	ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 2 ) ) ) Outcome ( ActivateEvent ( -1 1 ) ) )
	ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 3 ) ) )
		Outcome ( PostMessage ( Text ( "before" ) ) Suspend ( 3.0 ) PostMessage ( Text ( "after" ) ) ) )
	ServiceEvent ( ID ( 5 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 4 ) ) ) Outcome ( DisableEvent ( -1 4 ) DisableEvent ( -1 6 ) ) )
	ServiceEvent ( ID ( 6 ) Enabled ( 0 ) Action ( ActivateByTimer ( Time ( 4.0 ) ) ) Outcome ( PostMessage ( Text ( "four" ) ) ) )
	ServiceEvent ( ID ( 7 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 5 ) ) ) Outcome ( EnableEvent ( -1 6 ) ) )
	ServiceEvent ( ID ( 8 ) Enabled ( 0 ) Permanent ( 1 ) Action ( ActivateByTimer ( Time ( 2.0 ) ) ) Outcome ( PostMessage ( Text ( "every two" ) ) ) )
	ServiceEvent ( ID ( 9 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 6 ) ) ) Outcome ( EnableEvent ( -1 8 ) ) )
	ServiceEvent ( ID ( 10 ) ActivationLevel ( 0 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnActivationLevel ( WhenAbove ( 0 ) ) ) Outcome ( PostMessage ( Text ( "level" ) ) ) )
	ServiceEvent ( ID ( 11 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 7 ) ) ) Outcome ( SetActivationLevel ( -1 10 1 ) ) )
	ServiceEvent ( ID ( 12 ) Enabled ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 8 ) ) )
		Outcome ( SuccessfullyCompleteActivity (  ) Suspend ( 1.0 ) PostMessage ( Text ( "still on" ) ) ) )
	ServiceEvent ( ID ( 13 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( 1 ) MenuItemID ( 9 ) ) )
		Outcome ( SetEventCompletion ( -1 4 0 ) _ActivateEvent ( -1 4 ) ShowMessage ( Text ( "plain" ) ) ShowMessage ( Text ( "modal" ) ShowModal ( 1 ) Colour ( FFFF0000 ) ) ) )
	ServiceEvent ( ID ( 14 ) Enabled ( 1 ) Permanent ( 1 ) Action ( OnMenuSelect ( MenuID ( -1 ) MenuItemID ( -1 ) ) ) Outcome ( PostMessage ( Text ( "any item" ) ) ) )
	ServiceEvent ( ID ( 15 ) Enabled ( 1 ) Permanent ( 1 ) Action ( ActivateOnTime ( Time ( 10:00:01 ) ) ) Outcome ( PostMessage ( Text ( "the hour" ) ) ) )
	ServiceEvent ( ID ( 16 ) Enabled ( 1 ) Action ( ActivateOnTime ( Time ( 10:01:41 ) ) ) Outcome ( PostMessage ( Text ( "later" ) ) ) )
)
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) ) ) )
)";

void test_rules() {
    const auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(rules));
    check(activity->ok() && activity->global_events.size() == 16, "the second rules read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    view.start(clock, world);
    const auto pick = [&](const std::int32_t item, const double seconds = 0.3) {
        view.choose(1, item);
        run(view, world, clock, seconds, false);
    };
    run(view, world, clock, 1.5, false);
    check(journal_count(view, "once") == 1, "the timer's event, once");
    pick(1, 2.0);
    check(journal_count(view, "once") == 1, "EnableEvent does not bring back an event that has fired");
    pick(2);
    check(journal_count(view, "once") == 2, "ActivateEvent runs it again, fired or not");
    check(journal_count(view, "any item") == 2, "OnMenuSelect ( -1 -1 ): any item of any menu");
    pick(3);
    pick(4, 5.0);
    check(journal_count(view, "before") == 1 && journal_count(view, "after") == 0, "DisableEvent drops the outcomes after a Suspend");
    pick(9);
    check(view.open_messages() == 2 && view.holds(), "a modal message comes before one that is not");
    view.close_message();
    check(!view.holds() && view.open_messages() == 1, "the other after it");
    view.close_message();
    check(!view.not_run().contains("_activateevent"), "a word commented out is not one");
    pick(3);
    check(journal_count(view, "before") == 1, "SetEventCompletion ( 0 ): not fired, but not enabled either");
    // The timer: 2.5 s of its 4, off for 5 s, the other 1.5.
    pick(5, 2.5);
    pick(3);
    ActivityView again(activity);
    again.load(view.save());
    check(journal_count(view, "four") == 0, "4 s to wait");
    run(view, world, clock, 1.5, false);
    check(journal_count(view, "four") == 1, "the timer's time");
    double later = clock;
    run(again, world, later, 1.0, false);
    check(journal_count(again, "four") == 0, "a save keeps what is left of a timer");
    run(again, world, later, 0.7, false);
    check(journal_count(again, "four") == 1, "and it comes when that is over");
    check(journal_count(again, "once") == 2, "a save keeps the events that have fired");
    pick(6, 6.3);
    check(journal_count(view, "every two") == 3, "a Permanent timer comes again and again: " + std::to_string(journal_count(view, "every two")));
    check(journal_count(view, "the hour") == 1, "a Permanent time of day comes once, not every frame");
    pick(7);
    pick(7);
    check(journal_count(view, "level") == 2, "OnActivationLevel at every SetActivationLevel, the same level too");
    pick(8, 1.5);
    check(view.outcome() == ActivityView::Outcome::succeeded && journal_count(view, "still on") == 1, "completed: the events go on");
}

// A timer turned off keeps what is left; off and on again is not from the start.
void test_timer_off() {
    const auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Off" ) ActivityStarts ( 10:00:00 ) )
GlobalEvents ( 1
	ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ActivateByTimer ( Time ( 4.0 ) ) ) Outcome ( PostMessage ( Text ( "four" ) ) ) )
	ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( ActivateByTimer ( Time ( 2.5 ) ) ) Outcome ( DisableEvent ( -1 1 ) Suspend ( 5.0 ) EnableEvent ( -1 1 ) ) )
)
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) ) ) )
)"));
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    view.start(clock, world);
    run(view, world, clock, 8.5, false);
    check(journal_count(view, "four") == 0, "a timer does not count while its event is off");
    run(view, world, clock, 0.9, false);
    check(journal_count(view, "four") == 1, "and goes on from what it had left");
}

// A save from before 2026-12-31: an event that had fired was one not enabled,
// a timer had the time it began, the services were kept, not the trains.
void test_old_save() {
    const auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(rules));
    ActivityView view(activity);
    view.load("now=36100\noutcome=0\nmain_menu=1\nplayer=1 1\nevent=0 0 1 36000 0 0\nevent=3 0 1 36000 0 0\nevent=5 1 1 36097 0 0\n"
              "event=14 1 1 36000 1 0\nevent=15 1 1 36000 0 0\n"
              "script=3 0 1 1 2 inf\nservice=1\n");
    FakeWorld world;
    double clock = 36100;
    run(view, world, clock, 0.6, false);
    check(journal_count(view, "four") == 0, "an old save: 1 s of the timer's 4 is left");
    run(view, world, clock, 0.8, false);
    check(journal_count(view, "four") == 1, "an old save: the timer comes");
    check(journal_count(view, "the hour") == 0 && journal_count(view, "later") == 1, "an old save: a time of day that had come, and one that had not");
    view.choose(1, 2);
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "after") == 0 && view.waiting().size() > 0, "an old save: the endless pause goes on");
    check(view.player() == ActivityTrainId{1, 1}, "an old save: the player's train");
}

// What the trains do: the places, the ends of the paths, the stations, the
// cuts, another service.
constexpr const char* deeds = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Deeds" ) ActivityStarts ( 10:00:00 ) )
FailActivityOnDerail ( 1 )
FailActivityOnCouplingBreak ( 0 )
Services (
	Service ( ID ( 0 ) Name ( "Standing" ) Type ( STATIC ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( Cars 1 ) ) )
		ServiceEvents ( 1 ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( OnStart (  ) ) Outcome ( PostMessage ( Text ( "standing" ) ) ) ) ) )
	Service ( ID ( 1 ) Name ( "Me" ) Type ( PLAYER ) Path ( A 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) TrainStartTime ( 10:00:00 ) ) )
		ServiceEvents ( 1
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ReachLocation ( Location ( 1 2 0 0 0 ) Radius ( 5 ) ) ) Outcome ( PostMessage ( Text ( "head" ) ) ) )
			ServiceEvent ( ID ( 2 ) Enabled ( 1 ) Action ( ReachLocation ( Location ( 1 2 0 0 0 ) Radius ( 0.0 ) ReachWith ( WAGON_ANY ) ) ) Outcome ( PostMessage ( Text ( "no radius" ) ) ) )
			ServiceEvent ( ID ( 3 ) Enabled ( 1 ) Action ( ReachLocation ( Location ( 1 2 0 0 0 ) Radius ( 5 ) ReachWith ( WAGON_NUM 3 ) ) ) Outcome ( PostMessage ( Text ( "third" ) ) ) )
			ServiceEvent ( ID ( 4 ) Enabled ( 1 ) Action ( StopAtStation ( StationNum ( 2 ) ) ) Outcome ( PostMessage ( Text ( "boarding" ) ) ) )
			ServiceEvent ( ID ( 5 ) Enabled ( 1 ) Action ( DepartFromStation (  ) ) Outcome ( PostMessage ( Text ( "boarded" ) ) ) )
			ServiceEvent ( ID ( 6 ) Enabled ( 1 ) Action ( CoupleCars ( ConjTrainID ( 6 -1 ) ) ) Outcome ( PostMessage ( Text ( "coupled" ) )
				SetSignalMode ( SignalMode ( SHUNTING ) TrainID ( 1 1 ) ) ApplyEmergencyBrake ( 51 2.5 ) ) )
		) )
	Service ( ID ( 2 ) Name ( "Shunter" ) Type ( TRAFFIC ) Path ( B 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( B 1 ) TrainStartTime ( 10:00:00 ) ) Train ( ID ( 2 ) Consist ( B 1 ) TrainStartTime ( 10:00:00 ) ) )
		ServiceEvents ( 1
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ReachEndPoint ( Distance ( 20.0 ) ) )
				Outcome ( UncoupleCars ( StartNum ( -18 ) NewID ( 3 1 ) NewPathLoad (  ) ) Suspend ( 1.0 ) PostMessage ( Text ( "gone" ) ) RemoveTrain (  ) ) )
		) )
	Service ( ID ( 3 ) Name ( "Left" ) Type ( TRAFFIC ) Path ( C 1 )
		ServiceEvents ( 1
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( OnStart (  ) ) Outcome ( PostMessage ( Text ( "left" ) ) AssignService ( NewID ( 0 4 ) NewType ( STATIC ) ) ) )
		) )
	Service ( ID ( 4 ) Name ( "Next" ) Type ( PLAYER ) Path ( D 1 ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 ) ) )
		ServiceEvents ( 1
			ServiceEvent ( ID ( 1 ) Enabled ( 1 ) Action ( ActivateByTimer ( Time ( 30.0 ) ) )
				Outcome ( AssignService ( NewID ( 4 1 ) NewPathLoad ( other 1 ) TrainID ( 1 1 ) ) Suspend ( 1.0 ) PostMessage ( Text ( "mine now" ) ) ) )
		) )
)
)";

void test_deeds() {
    const auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(deeds));
    check(activity->ok() && activity->services.size() == 5 && activity->fail_on_derail && !activity->fail_on_coupling_break, "the deeds read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    view.start(clock, world);
    world.arrivals = {{0, 1}, {2, 1}, {2, 2}};
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "standing") == 1, "a standing train's service has its OnStart, its number 0 or not");
    world.visited.emplace_back(ActivityTrainId{1, 1}, formats::ActivityPoint{.tile_x = 1, .tile_z = 2});
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "head") == 1 && world.reaches.contains("WAGON_FRONT") && !world.reaches.contains(""), "ReachLocation without ReachWith: the first car");
    check(journal_count(view, "no radius") == 0, "Radius ( 0.0 ): the place is not one");
    check(journal_count(view, "third") == 1 && world.reaches.contains("WAGON_NUM 3"), "ReachWith ( WAGON_NUM 3 )");
    world.station = {1, false};
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "boarding") == 0, "StopAtStation ( 2 ): not at the second stop");
    world.station = {2, false};
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "boarding") == 1 && journal_count(view, "boarded") == 0, "StopAtStation ( 2 )");
    world.station = {2, true};
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "boarded") == 1, "DepartFromStation: any stop");
    world.couplings.emplace_back(ActivityTrainId{1, 1}, ActivityTrainId{6, 7});
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "coupled") == 1 && world.shunting == std::optional<bool>{true}, "ConjTrainID ( 6 -1 ): any train of the service; SetSignalMode");
    check(world.brakes.size() == 1 && world.brakes[0] == std::pair<std::int32_t, double>{51, 2.5}, "ApplyEmergencyBrake ( 51 2.5 )");
    // The second train of the traffic's service at its path's end.
    world.ends[{2, 2}] = 25.0;
    run(view, world, clock, 0.3, false);
    check(world.orders.empty(), "ReachEndPoint ( Distance ( 20 ) ): 25 m from the end");
    world.ends[{2, 2}] = 12.0;
    run(view, world, clock, 0.3, false);
    check(world.orders.size() == 1 && world.orders[0].train == ActivityTrainId{2, 2} && world.orders[0].start == -18 && !world.orders[0].reversed
              && world.orders[0].new_id == ActivityTrainId{3, 1},
          "UncoupleCars of the train that came to its end, not of the service's first");
    check(journal_count(view, "left") == 1, "the cut has its own service: OnStart");
    check(world.reassigned.size() == 1 && world.reassigned[0].second == ActivityTrainId{0, 4} && world.assignments[0].type == "STATIC" && !world.assignments[0].new_path,
          "AssignService ( NewID ( 0 4 ) NewType ( STATIC ) ): service 0, its path left as it is");
    run(view, world, clock, 1.2, false);
    check(world.removed == std::vector<ActivityTrainId>{{2, 2}}, "RemoveTrain: the event's own train");
    // A service without a train takes the player's.
    run(view, world, clock, 30.0, false);
    check(world.reassigned.size() == 2 && world.reassigned[1].first == ActivityTrainId{1, 1} && view.player() == ActivityTrainId{4, 1}
              && world.assignments[1].new_path && world.assignments[1].path == "other",
          "AssignService ( TrainID ( 1 1 ) NewPathLoad ( other ) ) from a service without a train");
    check(journal_count(view, "mine now") == 1, "its own Suspend goes on");
    world.failed = {viewer::ActivityFailure::coupling_break};
    run(view, world, clock, 0.3, false);
    check(view.outcome() == ActivityView::Outcome::running, "FailActivityOnCouplingBreak ( 0 )");
    world.failed = {viewer::ActivityFailure::derailed};
    run(view, world, clock, 0.3, false);
    check(view.outcome() == ActivityView::Outcome::failed && view.open_messages() == 1, "FailActivityOnDerail ( 1 )");
}

// WagonGroup's pressures, pantographs and doors.
void test_wagon_group() {
    const auto activity = formats::parse_activity(R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Groups" ) ActivityStarts ( 10:00:00 ) )
Services ( Service ( ID ( 1 ) Name ( "Me" ) Type ( STATIC ) ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( A 1 )
	WagonParameters ( 1 WagonGroup ( Range ( 0 3 ) TrainPipePressure ( 0.0 ) BrakeCylinderPressure ( 4.0 ) ChargingPipePressure ( 0.5 )
		AuxiliaryPressure ( 5.1 ) RaisePanto ( 2 ) LowerPanto ( 1 ) OpenDoors ( 2 ) CloseDoors ( 1 ) SandLeft ( 7 ) ) ) ) ) ) )
)");
    check(activity.ok() && activity.services.size() == 1 && activity.services[0].trains.size() == 1 && activity.services[0].trains[0].wagon_groups.size() == 1,
          "the wagon group reads");
    if (activity.services.empty() || activity.services[0].trains.empty() || activity.services[0].trains[0].wagon_groups.empty()) return;
    const auto& g = activity.services[0].trains[0].wagon_groups[0];
    check(g.pipe == 0.0f && g.cylinder == 4.0f && g.charging_pipe == 0.5f && g.auxiliary && std::abs(*g.auxiliary - 5.1f) < 1e-4f, "its pressures");
    check(g.raise_panto == 2 && g.lower_panto == 1 && g.open_doors == 2 && g.close_doors == 1, "its pantographs and doors");
    check(g.other == std::vector<std::string>{"sandleft"}, "what is not run is named");
}

void test_reports() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(reports));
    check(activity->ok() && activity->menus.size() == 2 && activity->services.size() == 2, "the reports read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 3600;
    view.start(clock, world);
    run(view, world, clock, 1.0, false);
    using Item = std::optional<std::pair<bool, bool>>;
    check(view.menu_item(1, 1) == Item{{true, true}} && view.menu_item(1, 2) == Item{{true, false}} && view.menu_item(1, 3) == Item{{false, true}}
              && !view.menu_item(1, 9) && !view.menu_item(9, 1),
          "the menu's items as the file has them");
    view.choose(1, 1);
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "own") == 1 && journal_count(view, "answer") == 1, "a report answered by the player's service and by one without a train");
    check(world.reassigned.empty(), "its AssignService without a train: for none");
    check(view.menu_item(1, 1) == Item{{true, false}} && view.menu_item(1, 2) == Item{{true, true}} && view.menu_item(1, 3) == Item{{true, true}},
          "ModifyMenuItem ( Menu Item Visible Enabled ), -1 as it was");
    check(journal_count(view, "closed") == 0, "the message is open");
    view.close_message("ID_OK");
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "closed") == 1, "OnCloseMessageBox of a service without a train");
    ActivityView again(activity);
    again.load(view.save());
    check(again.menu_item(1, 1) == Item{{true, false}} && again.menu_item(1, 3) == Item{{true, true}} && again.menu_item(2, 1) == Item{{true, true}},
          "a save keeps the menu's items");
    run(view, world, clock, 3.0, false);
    check(journal_count(view, "by the clock") == 1, "ActivateOnTime of a service without a train");
    check(journal_count(view, "a train's") == 0, "what a train does is asked of its own service only");
}

void test_semantics() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(semantics));
    check(activity->ok() && activity->global_events.size() == 5 && activity->global_events[4].permanent, "the rules read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 10 * 3600;
    world.speed = 3.0;
    view.start(clock, world);
    run(view, world, clock, 1.0, false);
    check(view.open_messages() == 1 && !view.holds(), "a message that is not modal: the game goes on");
    world.speed = 6.0;
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "fast") == 0, "WagonState waits while its train is not tracked");
    check(journal_count(view, "levelled") == 0, "an event at level 0 waits");
    check(journal_count(view, "resumed") == 0, "Suspend ( 0 ): till ActivateEvent");
    view.close_message("ID_NO");
    run(view, world, clock, 1.0, false);
    check(journal_count(view, "resumed") == 1, "OnCloseMessageBox ( 7 ID_NO ): its ActivateEvent resumes the suspended event");
    check(journal_count(view, "levelled") == 1 && world.sounds.size() == 1 && world.sounds[0] == std::pair<std::int32_t, std::uint32_t>{0, 901},
          "its IncreaseActivationLevel arms the timer, whose sound trigger goes to object 0");
    check(journal_count(view, "too early") == 0, "a timer that came to its end at level 0 has turned its event off (RTS 0x5CC91C)");
    world.speed = 3.0;
    run(view, world, clock, 0.3, false);
    world.speed = 6.0;
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "fast") == 1 && world.valves.size() == 1 && world.valves[0], "tracked: IncPast fires as 5 m/s is passed, the end valves open");
    run(view, world, clock, 0.5, false);
    check(journal_count(view, "fast") == 1, "not again while it stays above");
    world.speed = 4.0;
    run(view, world, clock, 0.3, false);
    world.speed = 7.0;
    run(view, world, clock, 0.3, false);
    check(journal_count(view, "fast") == 2, "Permanent: again when it is passed again");
}

std::size_t journal_count(const ActivityView& view, const std::string& text) {
    std::size_t n = 0;
    for (const auto& entry : view.journal()) n += entry.text == text ? 1 : 0;
    return n;
}

bool journal_has(const ActivityView& view, const std::string& text) {
    for (const auto& entry : view.journal())
        if (entry.text == text) return true;
    return false;
}

void test_sample() {
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(sample));
    check(activity->ok() && activity->menus.size() == 2 && activity->menu(3) && activity->menu(3)->items.front().label == "Ready",
          "the menus read");
    ActivityView view(activity);
    FakeWorld world;
    double clock = 9 * 3600 + 20 * 60;
    view.start(clock, world);
    check(view.player() == ActivityTrainId{1, 1}, "the player's train: the shunting service's");
    check(view.open_messages() == 1 && view.holds(), "the start's first message, modal");
    run(view, world, clock, 0.5, false);
    check(view.open_messages() == 1 && journal_has(view, "first") && !journal_has(view, "second"), "a modal message holds the rest");
    view.close_message();
    run(view, world, clock, 0.5, false);
    check(!journal_has(view, "second"), "then the pause (1 s) runs");
    run(view, world, clock, 1.0, false);
    check(journal_has(view, "second"), "and the second message comes");
    view.close_message();

    check(view.main_menu() == -1, "no report before boarding");
    world.cab = ActivityTrainId{1, 1};
    run(view, world, clock, 0.2);
    check(view.main_menu() == 1, "in the cab: the station's menu (SetMainMenu)");
    view.choose(1, 1);
    run(view, world, clock, 0.2, false);
    check(journal_has(view, "wait") && view.holds(), "the report's answer");
    view.close_message();
    run(view, world, clock, 5.0, false);
    check(!journal_has(view, "go"), "10 s to wait");
    run(view, world, clock, 6.0, false);
    check(journal_has(view, "go"), "then the next message");
    check(world.overrides == 1, "the outcomes after the message come at once, the game standing (RTS 0x5C9DB4)");
    view.close_message();
    run(view, world, clock, 0.2);
    check(world.overrides == 1 && world.last && world.last->mode == simulation::SignalMode::shunt
              && world.last->aspect == formats::SignalAspect::restricting && world.last->draw_state == -2,
          "the shunting signal opened (SignalOverride)");
    check(view.main_menu() == -1, "the menu taken away");
    check(world.released(1, 1) && !view.not_run().contains("releaseblockpoint"), "ReleaseBlockPoint ( 1 1 ): service 1's point 1 released");

    world.visited.emplace_back(ActivityTrainId{1, 1}, formats::ActivityPoint{.tile_x = 1, .tile_z = 2, .x = 102.0});
    run(view, world, clock, 0.2);
    check(journal_has(view, "enabled one"), "an event enabled by another fires at its place");

    world.couplings.emplace_back(ActivityTrainId{1, 1}, ActivityTrainId{2, 4});
    run(view, world, clock, 0.2);
    check(world.reassigned.size() == 1 && world.reassigned[0].second == ActivityTrainId{4, 1} && view.player() == ActivityTrainId{4, 1},
          "coupled: the train is the express service's (AssignService)");
    check(view.main_menu() == 3 && world.cancels == 1, "its OnStart: the brakes' menu, the signal let go");
    view.choose(3, 3);
    run(view, world, clock, 0.2);
    check(journal_has(view, "brake"), "the menu item's hint");
    world.cylinder = 1.0;
    run(view, world, clock, 0.2);
    check(!journal_has(view, "braked"), "the cylinder under 1.4");
    world.cylinder = 1.5;
    run(view, world, clock, 0.2);
    check(journal_has(view, "braked"), "car 74's cylinder at 1.5 (WagonState)");
    world.visited.emplace_back(ActivityTrainId{4, 1}, formats::ActivityPoint{.tile_x = 1, .tile_z = 3, .x = 10.0});
    run(view, world, clock, 1.0);
    check(view.outcome() == ActivityView::Outcome::running, "the end after its 2 s pause");
    run(view, world, clock, 1.5);
    check(view.outcome() == ActivityView::Outcome::succeeded, "the scenario completed");
}

// Novokuznetsk's "Скорый поезд 77" through: every report its menus offer,
// the coupling, the places of the way, the shift handed over.
void test_express(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/Novokuznetsk");
    auto file = route ? formats::load_activity(vfs, *route, "Скорый поезд 77") : std::nullopt;
    if (!file) {
        std::cout << "  no \"Скорый поезд 77\" in " << root.string() << ": its run skipped\n";
        return;
    }
    auto activity = std::make_shared<const formats::Activity>(std::move(file->activity));
    ActivityView view(activity);
    FakeWorld world;
    double clock = activity->start_time;
    view.start(clock, world);
    run(view, world, clock, 3.0);
    world.cab = view.player();
    run(view, world, clock, 1.0);
    // Reports, as the menus come; the coupling and the places as the
    // service's events ask for them.
    bool coupled = false;
    std::vector<std::pair<std::int32_t, std::int32_t>> reported; // a report once: a menu may stay (menu 2 till the coupling)
    for (int round = 0; round < 60 && view.outcome() == ActivityView::Outcome::running; ++round) {
        if (const auto* menu = activity->menu(view.main_menu())) {
            const std::pair choice{menu->id, menu->items.front().id};
            if (std::find(reported.begin(), reported.end(), choice) == reported.end()) {
                reported.push_back(choice);
                view.choose(choice.first, choice.second);
                run(view, world, clock, 200.0);
                continue;
            }
        }
        if (!coupled && view.player().service == 1) {
            world.couplings.emplace_back(view.player(), ActivityTrainId{2, 4});
            coupled = true;
            run(view, world, clock, 1.0);
            continue;
        }
        // The way: every place the player's service waits for.
        const auto* service = activity->service(view.player().service);
        if (!service) break;
        for (const auto& event : service->events)
            for (const auto& c : event.conditions)
                if (c.name == "reachlocation")
                    if (const auto* at = c.child("location"); at && at->values.size() >= 5)
                        world.visited.emplace_back(view.player(), formats::ActivityPoint{.tile_x = std::stoi(at->values[0]),
                                                                                         .tile_z = std::stoi(at->values[1]),
                                                                                         .x = std::stod(at->values[2]),
                                                                                         .y = std::stod(at->values[3]),
                                                                                         .z = std::stod(at->values[4])});
        run(view, world, clock, 5.0);
    }
    std::cout << "  \"Скорый поезд 77\": " << view.journal().size() << " messages, " << world.overrides << " signals held, "
              << world.cancels << " let go, the train now " << view.player().service << ' ' << view.player().train << "; not run:";
    for (const auto& name : view.not_run()) std::cout << ' ' << name;
    std::cout << '\n';
    check(coupled && world.reassigned.size() == 2 && view.player() == ActivityTrainId{13, 1},
          "Скорый поезд 77: shunting, the express, then Prokopyevsk's shunting");
    check(world.overrides >= 10 && world.cancels >= 10, "Скорый поезд 77: the shunting signals opened and let go");
    std::cout << "  \"Скорый поезд 77\": " << world.blocks.size() << " block points released\n";
    check(world.released(7, 1) && world.released(15, 1) && world.blocks.size() >= 10, "Скорый поезд 77: the traffic let go at its block points");
    check(view.outcome() == ActivityView::Outcome::succeeded, "Скорый поезд 77: the shift handed over, the scenario completed");
}

// Kuban's "Кубанский выльник" through: its reports are the radio's call to
// the station (the cab's sound stream 24 sounding, WagonState SMSStream),
// the brake test the last car's cylinder; the coupling and the places as
// the events ask.
void test_vylnik(const std::filesystem::path& root) {
    core::Vfs vfs;
    core::mount_installation(vfs, root, core::load_installation_config(root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/Kuban_RTS");
    auto file = route ? formats::load_activity(vfs, *route, "Кубанский Выльник") : std::nullopt;
    if (!file) {
        std::cout << "  no \"Кубанский Выльник\" in " << root.string() << ": its run skipped\n";
        return;
    }
    auto activity = std::make_shared<const formats::Activity>(std::move(file->activity));
    ActivityView view(activity);
    FakeWorld world;
    world.all_cylinders = true;
    double clock = activity->start_time;
    view.start(clock, world);
    run(view, world, clock, 3.0);
    world.cab = view.player();
    run(view, world, clock, 1.0);
    bool coupled = false;
    for (int round = 0; round < 120 && view.outcome() == ActivityView::Outcome::running; ++round) {
        // A call on the radio (the sound plays some seconds), then the answers.
        world.radio = 1.0;
        run(view, world, clock, 2.0);
        world.radio = 0.0;
        run(view, world, clock, 150.0);
        // The brake test: the last car's cylinder filled, then let off.
        world.cylinder = 2.0;
        run(view, world, clock, 2.0);
        world.cylinder = 0.0;
        run(view, world, clock, 60.0);
        if (!coupled && view.player().service == 1) {
            world.couplings.emplace_back(view.player(), ActivityTrainId{2, 1});
            coupled = true;
            run(view, world, clock, 1.0);
        }
        // The way: the next place the player's service waits for, one a round.
        const auto* service = activity->service(view.player().service);
        if (!service) break;
        bool moved = false;
        for (const auto& event : service->events) {
            for (const auto& c : event.conditions) {
                if (moved || c.name != "reachlocation") continue;
                const auto* at = c.child("location");
                if (!at || at->values.size() < 5) continue;
                const formats::ActivityPoint p{.tile_x = std::stoi(at->values[0]),
                                               .tile_z = std::stoi(at->values[1]),
                                               .x = std::stod(at->values[2]),
                                               .y = std::stod(at->values[3]),
                                               .z = std::stod(at->values[4])};
                const bool seen = std::any_of(world.visited.begin(), world.visited.end(), [&](const auto& v) {
                    return v.second.tile_x == p.tile_x && v.second.tile_z == p.tile_z && v.second.x == p.x && v.second.z == p.z;
                });
                if (seen) continue;
                world.visited.emplace_back(view.player(), p);
                moved = true;
            }
        }
    }
    std::cout << "  \"Кубанский выльник\": " << view.journal().size() << " messages, " << world.sounds.size() << " voice lines, "
              << world.overrides << " signals held, " << world.valves.size() << " end valve moves, the train now " << view.player().service
              << ' ' << view.player().train << "; not run:";
    for (const auto& name : view.not_run()) std::cout << ' ' << name;
    std::cout << '\n';
    check(coupled && view.player() == ActivityTrainId{4, 1}, "Кубанский выльник: shunting, then the player's train");
    check(world.sounds.size() >= 15, "Кубанский выльник: the station's voice lines (SendSoundTrigger)");
    std::cout << "  \"Кубанский выльник\": " << world.blocks.size() << " block points released\n";
    check(world.released(1, 1) && world.released(5, 1) && world.released(24, 1) && world.blocks.size() >= 18,
          "Кубанский выльник: the shunting's point and the traffic's let go");
    check(view.outcome() == ActivityView::Outcome::succeeded, "Кубанский выльник: completed");
}

} // namespace

// MainActivityMenu ( 1 ): the report menu from the start, before any
// SetMainMenu; Novokuznetsk's "Смена на Грузовом (Вторая Часть)" offers the
// brake test at Томусинская so (testers 2026-11-21).
void test_main_menu(const std::filesystem::path* root) {
    constexpr const char* text = R"(SIMISA@@@@@@@@@@JINX0a1t______
Tr_Activity_Header ( RouteID ( R ) Name ( "Main" ) ActivityStarts ( 09:20:00 ) PlayerStartsInTile ( 1 2 ) PlayerStartPosition ( 0 0 0 ) )
ActivityMenus ( 2
	ActivityMenu ( MenuID ( 1 ) Name ( "Later" ) MenuItems ( 1 MenuItem ( ItemLabel ( "Go" ) MenuItemID ( 1 ) Enabled ( 1 ) Visible ( 1 ) ) ) MainActivityMenu ( 0 ) )
	ActivityMenu ( MenuID ( 2 ) Name ( "First" ) MenuItems ( 1 MenuItem ( ItemLabel ( "Brakes" ) MenuItemID ( 1 ) Enabled ( 1 ) Visible ( 1 ) ) ) MainActivityMenu ( 1 ) )
)
Services (
	Service ( ID ( 1 ) Name ( "Shift" ) Type ( PLAYER ) Path ( A 1 )
		ServiceTrains ( 1 Train ( ID ( 1 ) Consist ( Loco 1 ) TrainStartTime ( 09:19:00 ) ) )
		ServiceEvents ( 0 ) )
)
)";
    auto activity = std::make_shared<const formats::Activity>(formats::parse_activity(text));
    ActivityView view(activity);
    FakeWorld world;
    double clock = 9 * 3600 + 20 * 60;
    view.start(clock, world);
    check(view.main_menu() == 2, "MainActivityMenu ( 1 ): the report menu from the start");
    if (!root) return;
    core::Vfs vfs;
    core::mount_installation(vfs, *root, core::load_installation_config(*root));
    vfs.build_index();
    const auto route = core::VirtualPath::parse("ROUTES/Novokuznetsk");
    auto file = route ? formats::load_activity(vfs, *route, "Смена на Грузовом (Вторая Часть)") : std::nullopt;
    if (!file) {
        std::cout << "  no \"Смена на Грузовом (Вторая Часть)\" in " << root->string() << ": skipped\n";
        return;
    }
    auto shift = std::make_shared<const formats::Activity>(std::move(file->activity));
    ActivityView shift_view(shift);
    double shift_clock = shift->start_time;
    shift_view.start(shift_clock, world);
    const auto* menu = shift->menu(shift_view.main_menu());
    check(menu && menu->id == 1 && !menu->items.empty() && menu->items.front().label == "Проба тормозов",
          "Смена на Грузовом (Вторая Часть): F8 offers the brake test from the start");
}

int main(int argc, char* argv[]) {
    test_sample();
    test_main_menu(nullptr);
    test_reports();
    test_rules();
    test_timer_off();
    test_old_save();
    test_deeds();
    test_wagon_group();
    test_semantics();
    test_timers();
    test_faster_time();
    test_exam();
    test_ignoring();
    if (argc > 1) {
        const std::filesystem::path root(std::u8string(reinterpret_cast<const char8_t*>(argv[1])));
        test_express(root);
        test_vylnik(root);
        test_main_menu(&root);
    }
    if (failures == 0) std::cout << "activity run: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
