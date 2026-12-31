// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// Every scenario of an installation played through on a made-up world by a
// player who does what its events wait for, one after another: boards,
// arrives at the places, couples, reports from the menu, answers the
// messages, waits for the timers and the clock. Prints a line a scenario:
// how many of its events fired, whether it was completed, what it waits for
// at the end. Shows what the engine itself (viewer/src/activity_view) cannot
// get through; the trains, signals and block points are not in it.
//   openrts_activity_play_test <installation, folder or .act file> [name part] [-v]
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <openrts/core/installation.hpp>
#include <openrts/core/vfs.hpp>
#include <openrts/formats/activity.hpp>

#include "../viewer/src/activity_view.hpp"

namespace {

using namespace openrts;
using viewer::ActivityTrainId;
using viewer::ActivityView;
using formats::ActivityNode;

double number(const ActivityNode* node, const std::size_t k, const double fallback) {
    return node && k < node->values.size() ? std::strtod(node->values[k].c_str(), nullptr) : fallback;
}

std::string lower(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool same_place(const formats::ActivityPoint& a, const formats::ActivityPoint& b) {
    return a.tile_x == b.tile_x && a.tile_z == b.tile_z && std::hypot(a.x - b.x, a.z - b.z) < 0.01;
}

struct World final : viewer::ActivityWorld {
    std::optional<ActivityTrainId> cab;
    std::optional<std::pair<ActivityTrainId, formats::ActivityPoint>> place; // the train standing there now
    std::map<std::string, double> values;                                    // WagonState by area name idx sub
    std::vector<std::pair<ActivityTrainId, ActivityTrainId>> couplings;
    std::vector<viewer::ActivityUncoupling> cuts;
    std::vector<ActivityTrainId> started;
    std::map<ActivityTrainId, std::size_t> reversed;

    static std::string key(std::string_view area, std::string_view name, int idx, int sub) {
        std::ostringstream out;
        out << lower(std::string(area)) << ' ' << lower(std::string(name)) << ' ' << idx << ' ' << sub;
        return out.str();
    }
    [[nodiscard]] bool in_cab(const ActivityTrainId train) const override { return cab && *cab == train; }
    [[nodiscard]] std::optional<ActivityTrainId> player_train() const override { return cab; }
    [[nodiscard]] bool near(const ActivityTrainId train, const formats::ActivityPoint& at, double, std::string_view) const override {
        return place && place->first == train && same_place(place->second, at);
    }
    [[nodiscard]] std::optional<double> car_value(const viewer::ActivityCarRef&, const std::string_view area, const std::string_view name,
                                                  const int idx, const int sub) const override {
        const auto found = values.find(key(area, name, idx, sub));
        return found == values.end() ? 0.0 : found->second;
    }
    [[nodiscard]] std::vector<std::pair<ActivityTrainId, ActivityTrainId>> take_couplings() override { return std::exchange(couplings, {}); }
    [[nodiscard]] std::vector<viewer::ActivityUncoupling> take_uncouplings() override { return std::exchange(cuts, {}); }
    [[nodiscard]] std::vector<ActivityTrainId> take_started() override { return std::exchange(started, {}); }
    [[nodiscard]] std::optional<std::size_t> reverse_points_reached(const ActivityTrainId train) const override {
        const auto found = reversed.find(train);
        return found == reversed.end() ? 0 : found->second;
    }
    void reassign(const ActivityTrainId from, const ActivityTrainId to, const viewer::ActivityAssignment&) override {
        if (cab && *cab == from) cab = to;
        if (place && place->first == from) place->first = to;
    }
    bool override_signal(const formats::ActivityPoint&, const std::optional<simulation::SignalOverride>&) override { return true; }
    void sound_trigger(std::int32_t, std::uint32_t, const viewer::ActivityCarRef&) override {}
    void modify_wagons(ActivityTrainId, const formats::ActivityWagonGroup&) override {}
    void spawn_train(const ActivityTrainId train) override { started.push_back(train); }
    std::set<ActivityTrainId> at_end; // the trains at their paths' ends
    [[nodiscard]] std::optional<double> to_path_end(const ActivityTrainId train) const override { return at_end.contains(train) ? 0.0 : 1.0e6; }
    std::map<ActivityTrainId, std::pair<std::int32_t, bool>> stations; // the stop boarding goes on at, over or not
    [[nodiscard]] bool station_reached(const ActivityTrainId train, const std::int32_t station, const bool left) const override {
        const auto at = stations.find(train);
        return at != stations.end() && (station < 0 || at->second.first == station) && at->second.second == left;
    }
    bool uncouple(const viewer::ActivityCutOrder& order) override {
        cuts.push_back({.train = order.train, .head = 5, .tail = 5, .cut = {}, .cut_id = order.new_id});
        return true;
    }
    void remove_train(const ActivityTrainId train) override { removed.insert(train); }
    [[nodiscard]] bool has_train(const ActivityTrainId train) const override { return !removed.contains(train); }
    std::set<ActivityTrainId> removed;
};

// What fails the player on purpose (an exam's mistakes) is left alone.
bool a_mistake(const formats::ActivityEvent& event) {
    return std::any_of(event.outcomes.begin(), event.outcomes.end(), [](const ActivityNode& o) {
        return (o.name == "setactivationlevel" && number(&o, 2, 0) > 0) || o.name == "increaseactivationlevel" || o.name == "activityfailed" ||
               o.name == "applyemergencybrake";
    });
}

bool ends_it(const formats::ActivityEvent& event) {
    return std::any_of(event.outcomes.begin(), event.outcomes.end(), [](const ActivityNode& o) { return o.name == "successfullycompleteactivity"; });
}

// The cars as the player keeps them so that no mistake is made: what each
// mistake's WagonState waits for is not so.
void keep_right(const formats::Activity& activity, std::map<std::string, double>& values) {
    const auto look = [&](const formats::ActivityEvent& event) {
        if (!a_mistake(event)) return;
        for (const auto& c : event.conditions) {
            if (c.name != "wagonstate") continue;
            for (const auto& r : c.children) {
                if (r.values.size() < 5) continue;
                const double x = number(&r, 4, 0);
                const double right = r.name == "equal" || r.name == "beloworequal" ? x + 1 : r.name == "aboveorequal" ? x - 1 : x;
                values.emplace(World::key(r.values[0], r.values[1], static_cast<int>(number(&r, 2, 0)), static_cast<int>(number(&r, 3, 0))), right);
            }
        }
    };
    for (const auto& event : activity.global_events) look(event);
    for (const auto& service : activity.services)
        for (const auto& event : service.events) look(event);
}

// The player: what they do about one waiting event; false: nothing to do.
class Player {
public:
    Player(const formats::Activity& activity, ActivityView& view, World& world) : activity_(activity), view_(view), world_(world) {}

    void run(const double seconds, const double step = 0.25) {
        for (double t = 0.0; t < seconds; t += step) {
            if (view_.open_messages() > 0 && (message_shown_ += step) >= 1.0) {
                view_.close_message();
                message_shown_ = 0.0;
            }
            const float elapsed = view_.holds() ? 0.0f : static_cast<float>(step);
            clock_ += elapsed;
            // A train of any service comes at its time (docs/traffic.md).
            for (const auto& service : activity_.services)
                for (const auto& train : service.trains) {
                    if (!train.start_time || *train.start_time > clock_ || ActivityTrainId{service.id, train.id} == view_.player()) continue;
                    if (gone_.insert({service.id, train.id}).second) world_.started.push_back({service.id, train.id});
                }
            view_.update(elapsed, clock_, world_);
        }
    }

    // Everything of itself first (the pauses, the timers), at most `limit` s.
    void settle(const double limit = 3000.0) {
        for (double t = 0.0; t < limit; t += 5.0) {
            run(5.0);
            bool busy = view_.open_messages() > 0;
            for (const auto& w : view_.waiting())
                busy = busy || (w.suspended > 0.0 && w.suspended < 1e5) || (w.suspended <= 0.0 && condition(w, "activatebytimer") && !a_mistake(*w.event));
            if (!busy) break;
        }
    }

    [[nodiscard]] static const ActivityNode* condition(const ActivityView::Waiting& w, const std::string_view name) {
        for (const auto& c : w.event->conditions)
            if (c.name == name) return &c;
        return nullptr;
    }

    bool play(const ActivityView::Waiting& w) {
        const auto train = train_of(w);
        const auto before = view_.events_fired();
        const auto count = fires_[w.event];
        (void)count;
        if (const auto* c = condition(w, "playerboardstrain")) {
            const auto who = named(c, train);
            const auto* service = activity_.service(who.service); // the player's other engine too
            if (who != view_.player() && (!service || service->type != formats::ActivityServiceType::player)) return false;
            world_.cab = who;
            run(2.0);
        } else if (const auto* at = condition(w, "reachlocation")) {
            const auto* p = at->child("location");
            if (!p || p->values.size() < 5) return false;
            const auto old = go_at(at);
            const formats::ActivityPoint there{.tile_x = static_cast<std::int32_t>(number(p, 0, 0)),
                                               .tile_z = static_cast<std::int32_t>(number(p, 1, 0)),
                                               .x = number(p, 2, 0),
                                               .y = number(p, 3, 0),
                                               .z = number(p, 4, 0)};
            world_.place = std::make_pair(named(at, train), there);
            run(2.0);
            world_.place.reset();
            world_.values = old;
        } else if (const auto* couple = condition(w, "couplecars")) {
            const auto* other = couple->child("conjtrainid");
            world_.couplings.push_back({named(couple, train), {static_cast<std::uint32_t>(number(other, 0, 0)), static_cast<std::uint32_t>(number(other, 1, 0))}});
            run(1.0);
        } else if (const auto* cut = condition(w, "uncouplecars")) {
            const auto* range = cut->child("wagonrange");
            const auto head = static_cast<std::size_t>((std::max)(0.0, number(range, 0, 0))), tail = static_cast<std::size_t>((std::max)(0.0, number(range, 1, 0)));
            world_.cuts.push_back({.train = named(cut, train), .head = head ? head : 5, .tail = tail ? tail : 5, .cut = {}});
            run(1.0);
        } else if (const auto* menu = condition(w, "onmenuselect")) {
            const auto id = static_cast<std::int32_t>(number(menu->child("menuid"), 0, -1)), item = static_cast<std::int32_t>(number(menu->child("menuitemid"), 0, -1));
            const auto state = view_.menu_item(id, item);
            if (!state || !state->first || !state->second || (view_.main_menu() != id && !any_menu_)) return false;
            view_.choose(id, item);
            run(1.0);
        } else if (const auto* wagon = condition(w, "wagonstate")) {
            const auto old = world_.values;
            for (int phase = 0; phase < 2; ++phase) {
                for (const auto& r : wagon->children) {
                    if (r.values.size() < 5) continue;
                    const double x = number(&r, 4, 0);
                    const bool rises = r.name == "incpast", falls = r.name == "decpast", set = r.name == "setto", unset = r.name == "setnotto";
                    const double met = r.name == "notequal" || r.name == "above" || rises || unset ? x + 1 : r.name == "below" || falls ? x - 1 : x;
                    const double away = rises ? x - 1 : falls ? x + 1 : set ? x + 1 : unset ? x : met;
                    world_.values[World::key(r.values[0], r.values[1], static_cast<int>(number(&r, 2, 0)), static_cast<int>(number(&r, 3, 0)))] = phase ? met : away;
                }
                run(2.0);
            }
            world_.values = old;
            run(0.5);
        } else if (const auto* point = condition(w, "reachreversepoint")) {
            world_.reversed[named(point, train)] = static_cast<std::size_t>((std::max)(0.0, number(point->child("pointid"), 0, 0.0))) + 1;
            run(1.0);
        } else if (const auto* speed = condition(w, "reachvelocity")) {
            const auto old = go_at(speed);
            run(1.0);
            world_.values = old;
        } else if (const auto* end = condition(w, "reachendpoint")) {
            world_.at_end.insert(named(end, train));
            run(1.0);
            world_.at_end.clear();
        } else if (condition(w, "stopatstation") || condition(w, "departfromstation")) {
            const auto* stop = condition(w, "stopatstation");
            const bool left = stop == nullptr;
            const auto* c = left ? condition(w, "departfromstation") : stop;
            world_.stations[named(c, train)] = {static_cast<std::int32_t>(number(c->child("stationnum"), 0, 0)), left};
            run(1.0);
            world_.stations.clear();
        } else {
            return false;
        }
        return view_.events_fired() > before;
    }

    [[nodiscard]] double& clock() { return clock_; }
    bool any_menu_ = false; // a report taken from a menu not up now

private:
    // At the speed the condition asks for, else standing; the values before.
    std::map<std::string, double> go_at(const ActivityNode* asked) {
        auto old = world_.values;
        const auto* above = asked->child("speednotbelow");
        world_.values[World::key("WAGON", "Velocity", 0, -1)] = above ? number(above, 0, 0) + 1 : 0.0;
        return old;
    }
    [[nodiscard]] ActivityTrainId train_of(const ActivityView::Waiting& w) const {
        if (w.service == 0 || w.service == view_.player().service) return view_.player();
        const auto* s = activity_.service(w.service);
        return {w.service, s && !s->trains.empty() ? s->trains.front().id : 1u};
    }
    [[nodiscard]] static ActivityTrainId named(const ActivityNode* c, const ActivityTrainId own) {
        const auto* id = c->child("trainid");
        if (!id || number(id, 0, -1) < 0 || number(id, 1, -1) < 0) return own;
        return {static_cast<std::uint32_t>(number(id, 0, 0)), static_cast<std::uint32_t>(number(id, 1, 0))};
    }

    const formats::Activity& activity_;
    ActivityView& view_;
    World& world_;
    double clock_{};
    double message_shown_{};
    std::set<std::pair<std::uint32_t, std::uint32_t>> gone_;
    std::map<const formats::ActivityEvent*, int> fires_;
};

struct Result {
    std::size_t fired = 0, all = 0;
    bool completed = false, failed = false;
    std::vector<std::string> waits;
    std::set<std::string> not_run;
};

Result play(const formats::Activity& activity) {
    Result out;
    std::set<std::pair<std::uint32_t, std::uint32_t>> names;
    ActivityView view(std::make_shared<const formats::Activity>(activity));
    World world;
    keep_right(activity, world.values);
    Player player(activity, view, world);
    player.clock() = activity.start_time;
    view.start(activity.start_time, world);
    const auto note = [&] {
        if (view.outcome() == ActivityView::Outcome::succeeded) out.completed = true;
        if (view.outcome() == ActivityView::Outcome::failed) out.failed = true;
    };
    player.settle();
    note();
    std::map<const formats::ActivityEvent*, int> tried;
    for (int round = 0; round < 600; ++round) {
        // What completes the scenario comes last.
        auto waiting = view.waiting();
        std::stable_partition(waiting.begin(), waiting.end(), [](const ActivityView::Waiting& w) { return !ends_it(*w.event); });
        bool done = false;
        for (int pass = 0; pass < 3 && !done; ++pass) {
            for (const auto& w : waiting) {
                if (w.suspended > 0.0 || a_mistake(*w.event) || tried[w.event] > 2) continue;
                if (pass == 0 && !w.in_play) continue;
                player.any_menu_ = pass == 2;
                if (player.play(w)) {
                    done = true;
                    break;
                }
            }
        }
        if (!done) {
            // The clock: on to the next time an event waits for.
            double next = 1e9;
            for (const auto& w : waiting) {
                if (w.suspended > 0.0) continue;
                if (const auto* c = Player::condition(w, "activateontime")) {
                    const auto* time = c->child("time");
                    const auto at = formats::parse_activity_time(time && !time->values.empty() ? time->values.front() : std::string());
                    if (at && *at >= player.clock() - 1.0) next = (std::min)(next, static_cast<double>(*at));
                }
            }
            for (const auto& service : activity.services)
                for (const auto& train : service.trains)
                    if (train.start_time && *train.start_time > player.clock() && !service.events.empty())
                        next = (std::min)(next, static_cast<double>(*train.start_time));
            if (next > 1e8) break;
            player.clock() = (std::max)(player.clock(), next);
            player.run(5.0);
        }
        player.settle();
        note();
    }
    out.fired = view.events_fired();
    out.all = activity.event_count();
    out.not_run = view.not_run();
    for (const auto& w : view.waiting()) {
        std::ostringstream line;
        line << w.service << '/' << w.event->id << ' ' << (w.suspended > 0.0 ? "Suspend" : w.event->conditions.front().name);
        if (!w.in_play) line << " (no train)";
        out.waits.push_back(line.str());
    }
    return out;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) return 0; // nothing installed
    const std::filesystem::path root(std::u8string(reinterpret_cast<const char8_t*>(argv[1])));
    std::string part = argc > 2 ? argv[2] : "";
    const bool verbose = argc > 3;
    if (part == "-v") part.clear();
    std::vector<std::filesystem::path> files;
    std::error_code error;
    if (std::filesystem::is_regular_file(root, error)) {
        files.push_back(root);
    } else {
        for (const auto& route : std::filesystem::directory_iterator(root / "ROUTES", error))
            for (const auto& entry : std::filesystem::directory_iterator(route.path() / "RTS_ACT", error))
                if (entry.path().extension() == ".act") files.push_back(entry.path());
        if (!std::filesystem::is_directory(root / "ROUTES", error)) // a folder of scenarios
            for (const auto& entry : std::filesystem::directory_iterator(root, error))
                if (entry.path().extension() == ".act") files.push_back(entry.path());
        std::sort(files.begin(), files.end());
    }
    int failures = 0;
    std::ostringstream log;
    for (const auto& file : files) {
        const auto name8 = file.stem().u8string();
        const std::string name(name8.begin(), name8.end());
        if (!part.empty() && name.find(part) == std::string::npos) continue;
        std::ifstream input(file, std::ios::binary);
        const auto activity = formats::parse_activity(std::string((std::istreambuf_iterator<char>(input)), {}));
        if (!activity.ok()) {
            std::cerr << name << ": not an RTS scenario (" << activity.error << ")\n";
            continue;
        }
        if (activity.event_count() == 0) {
            std::cerr << name << ": no events\n";
            continue;
        }
        auto* const out = verbose ? nullptr : std::cout.rdbuf(log.rdbuf());
        const auto result = play(activity);
        if (out) std::cout.rdbuf(out);
        std::cerr << name << ": " << result.fired << " of " << result.all << " events, "
                  << (result.completed ? "completed" : result.failed ? "failed" : "NOT completed") << "; waits:";
        for (const auto& w : result.waits) std::cerr << ' ' << w << ',';
        std::cerr << " not run:";
        for (const auto& n : result.not_run) std::cerr << ' ' << n << ',';
        std::cerr << '\n';
        if (!result.completed) ++failures;
    }
    return std::getenv("OPENRTS_PLAY_STRICT") && failures ? 1 : 0;
}
