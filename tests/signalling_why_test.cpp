// openRTS: https://github.com/SmileDoge/openRTS
// Copyright (C) 2026-2027 SmileDoge and openRTS contributors
// SPDX-License-Identifier: GPL-3.0-only

// "Why does it show that" (openrts/signalling/explain.hpp): for every reason a route is refused, waits or keeps its
// signal closed by, and for every reason a block signal is closed, the right one is named with the right object, in
// the World and on a console that has the state alone; and on every tick, of these worlds and of the recordings, all
// the conditions are met if and only if the signal is open (signalling_why.hpp).
//   openrts_signalling_why_test                                    the learning station and the recordings
//   openrts_signalling_why_test <game folder>                      a short run of an installed route's traffic
//   openrts_signalling_why_test <game folder> <route> <minutes> [<seed> [<trains>]]   a longer one, by hand

#include <openrts/core/core.hpp>
#include <openrts/signalling/canonical.hpp>
#include <openrts/signalling/case_file.hpp>
#include <openrts/signalling/explain.hpp>
#include <openrts/signalling/history.hpp>
#include <openrts/signalling/sim/recording.hpp>
#include <openrts/signalling/sim/simulator.hpp>
#include <openrts/signalling/world.hpp>
#include <openrts/ui/text.hpp>

#include "signalling_why.hpp"
#if defined(OPENRTS_WITH_ROUTES)
#include "signalling_exercise.hpp"
#include "test_temp.hpp"
#endif

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace openrts::signalling;
namespace sim = openrts::signalling::sim;
namespace tests = openrts::tests;

int failures = 0;
void check(const bool ok, const std::string& what) {
    if (ok) return;
    std::cerr << "FAIL: " << what << '\n';
    ++failures;
}
void told(const tests::WhyWatch& watch, const std::string& what) {
    for (const auto& w : watch.wrong) check(false, what + ": " + w);
}

void print(const tests::WhyWatch& w, const std::string& what) {
    std::cout << "signalling why: " << what << ": asked " << w.asked << " times, open " << w.open << ", closed " << w.closed << ", " << (w.asked > 0 ? w.seconds * 1e6 / static_cast<double>(w.asked) : 0.0)
              << " us each; a console does not see something " << w.unseen << " times; closed by:";
    for (const auto& [key, n] : w.reasons) std::cout << ' ' << key << " (" << n << ')';
    std::cout << '\n';
}

// A world with nothing but what the test puts into its field: a train on a section, a lamp out, points without control.
struct Rig {
    std::shared_ptr<const Infrastructure> infra;
    World world;
    Field field;
    std::vector<Reply> replies;
    std::string station = "Берёзово";
    std::uint64_t number = 0;
    tests::WhyWatch watch;

    explicit Rig(std::shared_ptr<const Infrastructure> i, std::string at = "Берёзово") : infra(std::move(i)), world(infra, game_settings(), 7), station(std::move(at)) { run(1); }

    [[nodiscard]] const Infrastructure& in() const { return *infra; }
    [[nodiscard]] const State& st() const { return world.state(); }
    [[nodiscard]] std::string key(const std::string& name) const { return name.find(':') == std::string::npos ? station + ":" + name : name; }
    [[nodiscard]] SignalId signal(const std::string& name) const {
        const auto id = in().signal(key(name));
        if (id == SignalId::none) check(false, "a signal: " + name);
        return id;
    }
    [[nodiscard]] SectionId section(const std::string& name) const {
        const auto id = in().section(key(name));
        if (id == SectionId::none) check(false, "a section: " + name);
        return id;
    }
    [[nodiscard]] SwitchId sw(const std::string& name) const {
        const auto id = in().sw(key(name));
        if (id == SwitchId::none) check(false, "a switch: " + name);
        return id;
    }
    [[nodiscard]] RouteId route(const std::string& name) const {
        const auto id = in().route(key(name));
        if (id == RouteId::none) check(false, "a route: " + name);
        return id;
    }

    void run(const int ticks) {
        TickOutput out;
        for (int i = 0; i < ticks; ++i) {
            world.tick(field, out);
            field.run_through.clear();
            field.thrown.clear();
            replies.insert(replies.end(), out.replies.begin(), out.replies.end());
            tests::why_holds(world, watch, station);
        }
    }
    void train(const std::string& name, const std::string& at, const bool certain = true, const int dir = +1) {
        off(name);
        TrainExtent t;
        t.train = static_cast<TrainId>(std::hash<std::string>{}(name) | 1u);
        t.number = name;
        t.dir = static_cast<std::int8_t>(dir);
        t.standing = true;
        t.certain = certain;
        t.edges = in().at(section(at)).edges;
        field.extents.push_back(std::move(t));
        run(1);
    }
    void off(const std::string& name) {
        std::erase_if(field.extents, [&](const TrainExtent& t) { return t.number == name; });
        run(1);
    }
    Reply command(CommandBody body, const std::string& reason = {}, const Actor& by = {0, 0, Role::server}) {
        const auto give = [&](const std::uint64_t confirm) {
            Command c;
            c.id = ++number;
            c.actor = by;
            c.body = body;
            c.reason = reason;
            c.confirm = confirm;
            world.submit(std::move(c));
            run(1);
            for (const auto& r : replies)
                if (r.command == number) return r;
            check(false, "a command got no reply");
            return Reply{};
        };
        auto r = give(0);
        if (r.outcome == Outcome::needs_confirmation) r = give(r.confirm_token);
        return r;
    }
    [[nodiscard]] SetRoute way(const std::string& name) const {
        SetRoute c;
        c.route = route(name);
        if (c.route == RouteId::none) return c;
        const auto& r = in().at(c.route);
        c.start = r.start;
        c.end.signal = r.end_signal;
        c.end.section = r.end_signal == SignalId::none ? r.destination : SectionId::none;
        c.kind = r.kind;
        return c;
    }
    Reply set(const std::string& name) {
        const auto reply = command(way(name));
        check(reply.outcome == Outcome::done, name + " is set: " + describe(reply.reasons, in(), &st()));
        return reply;
    }
    Reply queue(const std::string& name) {
        const auto reply = command(way(name));
        check(reply.outcome == Outcome::queued, name + " waits: " + describe(reply.reasons, in(), &st()));
        return reply;
    }
    [[nodiscard]] Aspect shown(const std::string& name) const { return st().signals[ix(signal(name))].shown; }
    [[nodiscard]] std::string text(const std::string& name) const { return explain_text(world.explain(signal(name))); }
};

[[nodiscard]] bool has(const std::vector<Condition>& list, const Verdict verdict, const Matter matter, const ReasonCode code, const ObjectRef& subject, const ObjectRef& by) {
    return std::any_of(list.begin(), list.end(), [&](const Condition& c) {
        return c.verdict == verdict && c.matter == matter && c.reason.code == code && c.reason.subject == subject && (by.kind == ObjectRef::none || c.reason.by == by);
    });
}
// The signal is closed, and this is why: in the World, on a console, and in the words' first line.
void closed(const Rig& rig, const std::string& signal, const ReasonCode code, const ObjectRef& subject, const std::string& words, const ObjectRef& by = {}) {
    const auto id = rig.signal(signal);
    const auto e = rig.world.explain(id), c = explain(rig.in(), rig.st(), id);
    check(!e.open && has(e.conditions, Verdict::unmet, Matter::reason, code, subject, by), signal + " closed by «" + words + "»: " + explain_text(e));
    check(!c.open && has(c.conditions, Verdict::unmet, Matter::reason, code, subject, by), signal + ", a console: «" + words + "»: " + explain_text(c));
    check(explain_text(e).find(words) != std::string::npos, signal + ": the words «" + words + "»: " + explain_text(e));
}
void closed(const Rig& rig, const std::string& signal, const Matter matter, const std::string& words) {
    const auto id = rig.signal(signal);
    const auto e = rig.world.explain(id), c = explain(rig.in(), rig.st(), id);
    const auto is = [&](const Explanation& x) { return std::any_of(x.conditions.begin(), x.conditions.end(), [&](const Condition& o) { return o.matter == matter && o.verdict == Verdict::unmet; }); };
    check(!e.open && is(e) && is(c), signal + ": «" + words + "»: " + explain_text(e));
    check(explain_text(e).find(words) != std::string::npos, signal + ": the words «" + words + "»: " + explain_text(e));
}
void open(const Rig& rig, const std::string& signal, const std::string& words) {
    const auto id = rig.signal(signal);
    const auto e = rig.world.explain(id), c = explain(rig.in(), rig.st(), id);
    check(e.open && e.all_met() && c.open && c.all_met(), signal + " is open: " + explain_text(e));
    check(explain_text(e).find(words) != std::string::npos, signal + ": the words «" + words + "»: " + explain_text(e));
}
// The route waits in the queue for this; what the queue has not met is what the same command would be answered now.
void waits(Rig& rig, const std::string& way, const ReasonCode code, const ObjectRef& subject, const std::string& words, const ObjectRef& by = {}) {
    const auto id = rig.route(way);
    const auto signal = rig.in().at(id).start;
    const auto e = rig.world.explain(signal), c = explain(rig.in(), rig.st(), signal);
    check(has(e.queue, Verdict::unmet, Matter::reason, code, subject, by), way + " waits for «" + words + "»: " + explain_text(e));
    check(has(c.queue, Verdict::unmet, Matter::reason, code, subject, by), way + " waits, a console: «" + words + "»: " + explain_text(c));
    check(explain_text(e).find(words) != std::string::npos, way + ": the words «" + words + "»: " + explain_text(e));
    std::vector<Reason> unmet;
    for (const auto& o : e.queue)
        if (o.verdict == Verdict::unmet) unmet.push_back(o.reason);
    const auto now = rig.world.preview(rig.way(way)).reasons;
    check(now == unmet, way + ": the refusal and the explanation have the same conditions: " + describe(now, rig.in(), &rig.st()) + " | " + describe(unmet, rig.in(), &rig.st()));
}

// --- A signal's opening

void opening(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    closed(rig, "Н", ReasonCode::no_route_from, ref(rig.signal("Н")), "маршрут не задан");
    const auto set = rig.set("Н-3П");
    // Just locked: its switches go.
    closed(rig, "Н", Matter::locking, "стрелки маршрута Н → 3П ещё переводятся");
    closed(rig, "Н", ReasonCode::switch_no_control, ref(rig.sw("9")), "стрелка 9 переводится в минус");
    rig.run(20);
    open(rig, "Н", "Открыт по маршруту Н → 3П: два жёлтых");
    const auto text = rig.text("Н");
    for (const char* part : {"Маршрут: Н → 3П (приём): замкнут, стрелки на месте", "Стрелки: лежат по маршруту, с контролем: 1 плюс, 9 минус, 11 минус, 3 плюс",
                             "Секции: замкнуты в маршруте и свободны: НП, 1СП, 9СП, 11СП", "путь приёма 3П свободен", "Враждебные маршруты: нет", "Следующий светофор: Н3",
                             "Правило: приём, с отклонением, следующий светофор закрыт → два жёлтых", "entry.diverging.next_closed"})
        check(text.find(part) != std::string::npos, std::string("the words of an open signal have «") + part + "»: " + text);

    rig.train("2001", "9СП");
    closed(rig, "Н", ReasonCode::section_occupied, ref(rig.section("9СП")), "Закрыт: секция 9СП занята (поезд 2001)");
    rig.off("2001");
    closed(rig, "Н", Matter::reopening, "нужна команда «Повторное открытие» (перекрыла причина: секция 9СП занята)");
    rig.command(Reopen{rig.signal("Н")});
    rig.run(1);
    open(rig, "Н", "Открыт");
    // Two at once: both are named.
    rig.field.lamp_faults = {{rig.signal("Н"), LampFault::permissive}};
    rig.field.no_control = {rig.sw("11")};
    rig.run(1);
    closed(rig, "Н", ReasonCode::signal_fault, ref(rig.signal("Н")), "перегорела лампа разрешающего огня");
    closed(rig, "Н", ReasonCode::switch_no_control, ref(rig.sw("11")), "стрелка 11 без контроля положения");
    check(rig.text("Н").find("(ещё препятствий: 2)") != std::string::npos, "the first line counts the rest: " + rig.text("Н"));
    rig.field.lamp_faults.clear();
    rig.field.no_control.clear();
    rig.run(1);
    rig.command(Reopen{rig.signal("Н")});
    rig.command(Block{ref(rig.signal("Н")), true});
    rig.run(1);
    closed(rig, "Н", ReasonCode::signal_blocked, ref(rig.signal("Н")), "сигнал Н заблокирован");
    rig.command(Block{ref(rig.signal("Н")), false});
    rig.command(Reopen{rig.signal("Н")});
    rig.run(1);
    open(rig, "Н", "Открыт");
    // The artificial release: running, then done.
    rig.command(ArtificialRelease{{rig.section("11СП")}}, "проверка");
    closed(rig, "Н", ReasonCode::release_running, ref(rig.section("11СП")), "секция 11СП размыкается искусственно, осталось 3 мин");
    rig.run(1800);
    closed(rig, "Н", ReasonCode::not_locked, ref(rig.section("11СП")), "секция 11СП не замкнута");
    // Cancelled with a train before the signal: the delay runs.
    rig.train("2003", "Л-I-1");
    rig.command(CancelRoute{set.instance});
    rig.run(1);
    closed(rig, "Н", Matter::cancelling, "маршрут Н → 3П отменяется, осталось");
    rig.run(1900);
    closed(rig, "Н", ReasonCode::no_route_from, ref(rig.signal("Н")), "маршрут не задан");
    // A train goes by it.
    rig.set("Н-IП");
    rig.run(20);
    open(rig, "Н", "Открыт по маршруту Н → IП: один жёлтый");
    rig.train("2003", "НП");
    closed(rig, "Н", Matter::passed, "поезд 2003 проследовал светофор по маршруту Н → IП");
    told(rig.watch, "opening");
}

void shunting(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    rig.set("М3-3П м");
    rig.run(20);
    open(rig, "М3", "Открыт по маршруту М3 → 3П: лунно-белый");
    check(rig.text("М3").find("замкнуты в маршруте: 9СП, 11СП") != std::string::npos, "the sections it does not need free are said to be locked alone: " + rig.text("М3"));
    rig.train("5", "1СП", true);
    // The section came occupied before the move entered it by the signal: closed as any other.
    check(!rig.world.explain(rig.signal("М3")).open || rig.st().from_signal(rig.in(), rig.signal("М3"))->signal_open, "М3 is explained as it stands");
    told(rig.watch, "shunting");

    Rig first(line);
    const auto set = first.set("М3-3П м");
    first.command(Block{ref(first.signal("М3")), true});
    first.train("5", "9СП");
    first.train("6", "1СП");
    (void)set;
    first.run(5);
    told(first.watch, "shunting, occupied");
}

// Conditions the interlocking does not let come about once a route stands (a stretch is not turned under a departure),
// and those of a compound route: a state made by hand, as a console might be sent one.
void by_state(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    rig.set("НI-Липовая");
    rig.run(20);
    open(rig, "НI", "Открыт по маршруту НI →");
    const auto id = rig.signal("НI");
    const auto& r = rig.in().at(rig.route("НI-Липовая"));
    const auto closes = [&](State st, const ReasonCode code, const ObjectRef& subject, const std::string& words) {
        st.signals[ix(id)].shown = Aspect::red;
        for (auto& inst : st.routes)
            if (rig.in().at(inst.route).start == id) inst.signal_open = false, inst.phase = Phase::locked_full;
        const auto e = explain(rig.in(), st, id);
        check(!e.open && has(e.conditions, Verdict::unmet, Matter::reason, code, subject, {}), "НI by a state: «" + words + "»: " + explain_text(e));
        check(explain_text(e).find(words) != std::string::npos, "НI by a state, the words «" + words + "»: " + explain_text(e));
    };
    auto st = rig.st();
    st.stretches[ix(r.stretch)][r.stretch_track].dir = static_cast<std::int8_t>(-r.end_dir());
    closes(st, ReasonCode::stretch_direction, ref(r.stretch, r.stretch_track), "направление перегона встречное");
    st = rig.st();
    st.stretches[ix(r.stretch)][r.stretch_track].changing_until = st.tick + 30;
    closes(st, ReasonCode::stretch_changing, ref(r.stretch, r.stretch_track), "направление перегона меняется, осталось 3");
    // The route after it in a compound one still throws its switches.
    st = rig.st();
    RouteInstance next;
    next.id = static_cast<RouteInstanceId>(900);
    next.route = rig.route("Н-3П");
    next.phase = Phase::throwing;
    next.progress.assign(rig.in().at(next.route).sections.size(), 0);
    st.switches[ix(rig.sw("9"))].position = Position::moving;
    for (auto& inst : st.routes)
        if (rig.in().at(inst.route).start == id) inst.signal_open = false, inst.phase = Phase::locked_full, inst.next = next.id;
    st.routes.push_back(next);
    st.signals[ix(id)].shown = Aspect::red;
    const auto e = explain(rig.in(), st, id);
    check(!e.open && e.first_unmet() && e.first_unmet()->matter == Matter::next_first && explain_text(e).find("сначала откроется светофор следующего маршрута составного — Н → 3П") != std::string::npos,
          "a compound route: the far signal opens first: " + explain_text(e));
    // Another aspect table: its rule is not made up.
    st = rig.st();
    st.signals[ix(id)].shown = Aspect::yellow_white;
    const auto other = explain(rig.in(), st, id);
    check(other.open && other.rule.empty() && explain_text(other).find("другая таблица показаний") != std::string::npos, "lights the table here does not give: " + explain_text(other));
    told(rig.watch, "by state");
}

void invitation(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    Invitation c;
    c.signal = rig.signal("Н");
    c.end.section = rig.section("3П");
    rig.command(c, "проверка");
    rig.run(20);
    closed(rig, "Н", Matter::invitation, "маршрут Н → 3П — по пригласительному");
    c.held = true;
    rig.command(c);
    rig.run(1);
    check(rig.shown("Н") == Aspect::invitation, "the invitation burns");
    const auto e = rig.world.explain(rig.signal("Н"));
    check(!e.open && e.first_unmet() && e.summary == "Горит пригласительный: маршрут Н → 3П", "and is said so: " + explain_text(e));
    told(rig.watch, "invitation");
}

// --- The block signals

void blocks(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    const auto& in = rig.in();
    // A block signal with another one after it.
    auto id = SignalId::none;
    for (std::size_t i = 0; i < in.signals.size(); ++i) {
        const auto& s = in.signals[i];
        if (s.kind == SignalKind::block && !s.through && s.stretch == in.stretch("Берёзово — Липовая") && s.dir > 0 && s.stretch_track == 0 && s.block_next != SignalId::none &&
            in.at(s.block_next).kind == SignalKind::block) {
            id = static_cast<SignalId>(i);
            break;
        }
    }
    check(id != SignalId::none, "a block signal before another one");
    if (id == SignalId::none) return;
    const auto& s = in.at(id);
    const auto name = s.key;
    const auto block = in.at(s.block.front()).key;
    open(rig, name, "Открыт: зелёный");
    check(rig.text(name).find("направление — по этому светофору") != std::string::npos && rig.text(name).find("Блок-участок: свободен (") != std::string::npos, "a block signal's words: " + rig.text(name));
    rig.train("2001", block);
    closed(rig, name, ReasonCode::section_occupied, ref(s.block.front()), "занята (поезд 2001)");
    rig.train("2001", block, false);
    closed(rig, name, ReasonCode::section_occupied, ref(s.block.front()), "нет данных о занятости");
    rig.off("2001");
    rig.field.lamp_faults = {{id, LampFault::permissive}};
    rig.run(1);
    closed(rig, name, ReasonCode::signal_fault, ref(id), "перегорела лампа разрешающего огня");
    // The next one's red lamp is out and it is closed: its red stands here.
    rig.field.lamp_faults = {{s.block_next, LampFault::red}};
    rig.train("2003", in.at(in.at(s.block_next).block.front()).key);
    closed(rig, name, Matter::red_moved, "перегорела красная лампа, красный перенесён сюда");
    rig.field.lamp_faults.clear();
    rig.off("2003");
    open(rig, name, "Открыт");
    // The stretch turns: both ways' signals are dark meanwhile, then those of the other way alone burn.
    const auto subject = ref(s.stretch, s.stretch_track);
    rig.command(ChangeDirection{s.stretch, s.stretch_track});
    for (int i = 0; i < 50 && rig.st().stretches[ix(s.stretch)][s.stretch_track].changing_until == 0; ++i) rig.run(1);
    closed(rig, name, ReasonCode::stretch_changing, subject, "Погашен: направление перегона меняется, осталось");
    rig.run(80);
    closed(rig, name, ReasonCode::stretch_direction, subject, "Погашен: направление перегона встречное");
    told(rig.watch, "blocks");

    // No block begins at it.
    auto changed = std::make_shared<Infrastructure>(*line);
    changed->signals[ix(id)].through = true;
    Rig through(changed);
    closed(through, name, Matter::no_block, "Погашен: блок-участок у него не кончается");
    changed = std::make_shared<Infrastructure>(*line);
    changed->signals[ix(id)].stretch = StretchId::none;
    Rig none(changed);
    closed(none, name, Matter::no_block, "светофор стоит не на перегоне");
    // The next one has no name: said so.
    changed = std::make_shared<Infrastructure>(*line);
    changed->signals[ix(s.block_next)].name.clear();
    Rig nameless(changed);
    nameless.run(1);
    check(nameless.text(name).find("Следующий светофор: без имени: ") != std::string::npos, "the next signal has no name: " + nameless.text(name));
    // The line ends behind it.
    changed = std::make_shared<Infrastructure>(*line);
    changed->signals[ix(id)].block.clear();
    Rig end(changed);
    closed(end, name, ReasonCode::no_path, ref(id), "за ним линия кончается, блок-участка нет");
    // No mast: said so.
    changed = std::make_shared<Infrastructure>(*line);
    changed->signals[ix(id)].als_only = true;
    Rig bare(changed);
    open(bare, name, "мачты нет: граница блок-участка для АЛС");
    told(bare.watch, "a border with no mast");
}

// A signal onto a depot's track: open by the shunting route that leads past it.
void depot(const std::shared_ptr<const Infrastructure>& line) {
    auto changed = std::make_shared<Infrastructure>(*line);
    const auto way = changed->route("Берёзово:М3-3П м"), id = changed->route("Берёзово:Н3-Липовая");
    if (way == RouteId::none || id == RouteId::none) return check(false, "the depot's routes");
    const auto inward = changed->at(id).start;
    changed->signals[ix(inward)].inward = true;
    changed->routes[ix(way)].next_signal = inward;
    Rig rig(changed);
    closed(rig, "Н3", Matter::depot, "маневровый маршрут за светофор не открыт");
    rig.set("М3-3П м");
    rig.run(20);
    open(rig, "Н3", "ведёт за этот светофор");
    told(rig.watch, "depot");
}

// --- The queue: what a route waits for, and is refused by

void queue(const std::shared_ptr<const Infrastructure>& line) {
    // A route waits for a section; everything else that may stand against it is put beside it.
    Rig rig(line);
    rig.train("2001", "3П");
    rig.queue("Н-3П");
    waits(rig, "Н-3П", ReasonCode::section_occupied, ref(rig.section("3П")), "Закрыт: маршрут Н → 3П ждёт: секция 3П занята (поезд 2001)");
    rig.command(Block{ref(rig.signal("Н")), true});
    waits(rig, "Н-3П", ReasonCode::signal_blocked, ref(rig.signal("Н")), "сигнал Н заблокирован");
    rig.command(Block{ref(rig.section("11СП")), true});
    waits(rig, "Н-3П", ReasonCode::section_blocked, ref(rig.section("11СП")), "секция 11СП заблокирована");
    rig.command(CloseTrack{rig.section("3П"), true});
    waits(rig, "Н-3П", ReasonCode::track_closed, ref(rig.section("3П")), "закрыт для движения");
    rig.command(Block{ref(rig.sw("9")), true});
    waits(rig, "Н-3П", ReasonCode::switch_blocked, ref(rig.sw("9")), "стрелка 9 заблокирована");
    rig.field.no_control = {rig.sw("11")};
    rig.run(1);
    waits(rig, "Н-3П", ReasonCode::switch_no_control, ref(rig.sw("11")), "стрелка 11 без контроля положения");
    rig.field.no_control.clear();
    rig.train("7", "9СП");
    rig.command(Block{ref(rig.sw("9")), false});
    waits(rig, "Н-3П", ReasonCode::switch_occupied, ref(rig.sw("9")), "стрелку 9 нельзя перевести: секция 9СП занята", ref(rig.section("9СП")));
    // Local control has no command yet: by the state.
    auto st = rig.st();
    st.switches[ix(rig.sw("9"))].local = true;
    auto e = explain(rig.in(), st, rig.signal("Н"));
    check(has(e.queue, Verdict::unmet, Matter::reason, ReasonCode::switch_local, ref(rig.sw("9")), {}), "a switch under local control: " + explain_text(e));
    told(rig.watch, "queue");

    // Against other routes: its sections, its switches, a route onto the same track from the other end.
    Rig busy(line);
    busy.set("М3-IIП м");
    busy.queue("Н-3П");
    const auto holds = ref(busy.route("М3-IIП м"));
    waits(busy, "Н-3П", ReasonCode::section_locked, ref(busy.section("1СП")), "секция 1СП замкнута в маршруте М3 → IIП", holds);
    waits(busy, "Н-3П", ReasonCode::switch_locked, ref(busy.sw("1")), "стрелка 1 замкнута в маршруте М3 → IIП", holds);
    told(busy.watch, "queue, locked");
    // A shunting move onto the track a reception is set to, from its other end.
    Rig meet(line);
    meet.set("Н-IП");
    meet.queue("М2-IП м");
    waits(meet, "М2-IП м", ReasonCode::conflicting_route, ref(meet.route("Н-IП")), "враждебный маршрут Н → IП");
    told(meet.watch, "queue, conflicting");
    // Another route set from the same signal since.
    Rig two(line);
    two.train("2001", "3П");
    two.queue("Н-3П");
    two.set("Н-IП");
    two.run(20);
    waits(two, "Н-3П", ReasonCode::route_already_set, ref(two.route("Н-IП")), "маршрут Н → 3П ждёт в очереди", ref(two.signal("Н")));
}

void departures(const std::shared_ptr<const Infrastructure>& line) {
    // Onto the wrong track the stretch runs the other way.
    Rig rig(line);
    rig.queue("НII-Липовая по II");
    const auto& r = rig.in().at(rig.route("НII-Липовая по II"));
    const auto subject = ref(r.stretch, r.stretch_track);
    waits(rig, "НII-Липовая по II", ReasonCode::stretch_direction, subject, "направление перегона встречное");
    rig.command(ChangeDirection{r.stretch, r.stretch_track});
    for (int i = 0; i < 50 && rig.st().stretches[ix(r.stretch)][r.stretch_track].changing_until == 0; ++i) rig.run(1);
    waits(rig, "НII-Липовая по II", ReasonCode::stretch_changing, subject, "направление перегона меняется, осталось");
    rig.run(100);
    open(rig, "НII", "Открыт по маршруту НII →");
    told(rig.watch, "a departure onto the wrong track");
    // The first block section: before the route is locked, and after.
    Rig block(line);
    const auto& d = block.in().at(block.route("НI-Липовая"));
    const auto first = block.in().at(d.block.front()).key;
    block.train("2001", first);
    block.queue("НI-Липовая");
    waits(block, "НI-Липовая", ReasonCode::block_occupied, ref(d.block.front()), "первый блок-участок Пр-I-1 занят (поезд 2001)");
    block.off("2001");
    block.run(20);
    open(block, "НI", "Блок-участок: свободен (Пр-I-1");
    check(block.text("НI").find("направление на отправление") != std::string::npos, "the stretch's direction in words: " + block.text("НI"));
    block.train("2001", first);
    closed(block, "НI", ReasonCode::block_occupied, ref(d.block.front()), "Закрыт: первый блок-участок Пр-I-1 занят (поезд 2001)");
    told(block.watch, "the first block section");
}

// «Выезд за входной»: it waits for the consents; a departure waits for its end.
void beyond(const std::shared_ptr<const Infrastructure>& line) {
    Rig rig(line);
    const auto wrong = rig.in().at(rig.route("ЧII-Сосновка")).end_signal; // НД, where the departures onto the stretch's right track go out
    const auto* way = [&]() -> const Route* {
        for (const auto& r : rig.in().routes)
            if (r.beyond_entry && r.end_signal == wrong && r.start == rig.signal("ЧII")) return &r;
        return nullptr;
    }();
    check(way != nullptr, "a way out past the entry signal from track II");
    if (!way) return;
    rig.world.set_dnc_present(true);
    rig.world.set_control(rig.in().station("Берёзово"), Control::dsp, 5);
    const Actor dsp{5, 1, Role::dsp};
    const auto reply = rig.command(ShuntBeyond{rig.signal("ЧII"), wrong}, "манёвры", dsp);
    if (reply.outcome == Outcome::queued) {
        const auto e = rig.world.explain(rig.signal("ЧII"));
        check(!e.queue.empty() && e.queue.front().reason.code == ReasonCode::beyond_consent && explain_text(e).find("соглас") != std::string::npos, "it waits for the consents: " + explain_text(e));
        rig.command(ConsentBeyond{reply.instance, true}, {}, Actor{0, 0, Role::server});
        rig.command(ConsentBeyond{reply.instance, true}, {}, Actor{6, 2, Role::dnc});
        rig.run(30);
    } else check(reply.outcome == Outcome::done, "the way out past the entry signal: " + describe(reply.reasons, rig.in(), &rig.st()));
    check(rig.shown("ЧII") == Aspect::white, "the white is lit: " + rig.text("ЧII"));
    const auto left = rig.command(rig.way("Ч4-Сосновка"));
    check(left.outcome == Outcome::queued, "a departure waits: " + describe(left.reasons, rig.in(), &rig.st()));
    waits(rig, "Ч4-Сосновка", ReasonCode::beyond_permitted, ref(wrong), "НД");
    told(rig.watch, "beyond");
}

// --- The semi-automatic block, on the stretch between the learning stations

void semi_automatic(const std::shared_ptr<const Infrastructure>& line) {
    auto changed = std::make_shared<Infrastructure>(*line);
    const auto way = changed->route("Берёзово:НI-Липовая");
    if (way == RouteId::none) return check(false, "a departure");
    const auto stretch = changed->at(way).stretch;
    const auto track = changed->at(way).stretch_track;
    changed->stretches[ix(stretch)].tracks[track].semi_automatic = true;
    Rig rig(changed);
    // Somebody sits at both: nobody answers for them.
    const auto west = rig.in().at(stretch).a, east = rig.in().at(stretch).b;
    rig.world.set_control(west, Control::dsp, 5);
    rig.world.set_control(east, Control::dsp, 6);
    const auto subject = ref(stretch, track);
    const auto signal = [&](const StationId at, const BlockSignal s) {
        const auto r = rig.command(SendBlockSignal{stretch, track, at, s}, "проверка", Actor{at == west ? 5u : 6u, 1, Role::dsp});
        check(r.outcome == Outcome::done, "the block's signal is taken: " + describe(r.reasons, rig.in(), &rig.st()));
    };
    // No route yet: it is closed by that, and what the neighbour's block says is told beside.
    check(rig.text("НI").starts_with("Закрыт: маршрут не задан") && rig.text("НI").find("    Перегон: нет согласия станции Липовая") != std::string::npos, "НI with no route: " + rig.text("НI"));
    rig.queue("НI-Липовая");
    waits(rig, "НI-Липовая", ReasonCode::no_consent, subject, "нет согласия станции Липовая", ref(east));
    signal(west, BlockSignal::ask);
    waits(rig, "НI-Липовая", ReasonCode::no_consent, subject, "согласие станции Липовая запрошено, но ещё не дано", ref(east));
    const auto inner = rig.in().at(rig.in().at(stretch).tracks[track].sections.back()).key;
    // The consent comes while something else holds the route; then a train that has none stands on the stretch.
    rig.command(Block{ref(rig.signal("НI")), true}, {}, Actor{5, 1, Role::dsp});
    signal(east, BlockSignal::consent);
    rig.train("2001", inner);
    waits(rig, "НI-Липовая", ReasonCode::stretch_occupied, subject, "перегон занят", {});
    rig.off("2001");
    rig.command(Block{ref(rig.signal("НI")), false}, {}, Actor{5, 1, Role::dsp});
    rig.run(20);
    open(rig, "НI", "открыт по согласию станции Липовая");
    // Its distant signals burn whatever way it is given for.
    for (std::size_t i = 0; i < rig.in().signals.size(); ++i)
        if (const auto& s = rig.in().signals[i]; s.kind == SignalKind::block && s.stretch == stretch && s.stretch_track == track && s.dir < 0) {
            open(rig, s.key, "полуавтоблокировка, светофор горит при любом направлении");
            break;
        }
    // Closed by a lost condition with its departure's consent used: the block is not its own any more.
    rig.command(Block{ref(rig.signal("НI")), true}, {}, Actor{5, 1, Role::dsp});
    closed(rig, "НI", ReasonCode::waits_arrival, subject, "не даст прибытие", ref(east));
    told(rig.watch, "a semi-automatic block");
}

// --- The crossings

void crossings(const std::shared_ptr<const Infrastructure>& line) {
    // A level crossing on the way out, and one between the train and its signal.
    for (const char* over : {"Берёзово:ЧДП", "Берёзово:IП"}) {
        auto changed = std::make_shared<Infrastructure>(*line);
        const auto sec = changed->section(over);
        if (sec == SectionId::none) return check(false, "a section for a crossing");
        RoadCrossing c;
        const auto edge = changed->at(sec).edges.back();
        c.places.push_back({edge, changed->edges[edge].length_mm - 1000});
        c.name = "42 км";
        c.station = changed->at(sec).station;
        c.notice_mm = 600000;
        changed->set_road_crossings({c});
        Rig rig(changed);
        rig.train("301", "IП");
        rig.field.extents.back().covers.clear();
        for (const auto e : rig.field.extents.back().edges) rig.field.extents.back().covers.push_back({0, rig.in().edges[e].length_mm / 2});
        rig.run(100); // the whole of a section taken at first had closed it
        rig.set("НI-Липовая");
        rig.run(50);
        const bool on_way = std::string(over) == "Берёзово:ЧДП";
        if (rig.shown("НI") == Aspect::red) closed(rig, "НI", ReasonCode::crossing_closing, ref(static_cast<RoadId>(0)), "переезд 42 км закрывается, осталось");
        else check(false, std::string(over) + ": НI waits for the crossing: " + rig.text("НI"));
        rig.run(700);
        open(rig, "НI", on_way ? "42 км закрыт для машин" : "Открыт");
        told(rig.watch, std::string("a level crossing over ") + over);
        if (!on_way) continue;
        // A console of before the level crossings has no word of them.
        auto old = rig.st();
        old.road_crossings.clear();
        for (auto& inst : old.routes) inst.signal_open = false, inst.phase = Phase::locked_full;
        old.signals[ix(rig.signal("НI"))].shown = Aspect::red;
        const auto e = explain(rig.in(), old, rig.signal("НI"));
        check(explain_text(e).find("с пульта не видно, ждёт ли его светофор") != std::string::npos, "an older console says that it does not see it: " + explain_text(e));
    }
    // A diamond crossing: 9СП's and 5СП's tracks made to cross. A train on the other one closes the signal.
    auto changed = std::make_shared<Infrastructure>(*line);
    Crossing d;
    d.sides[0] = changed->at(changed->section("Берёзово:9СП")).edges;
    d.sides[1] = changed->at(changed->section("Берёзово:5СП")).edges;
    changed->crossings.push_back(d);
    changed->finish();
    Rig rig(changed);
    check(rig.in().crossings_of(rig.route("Н-IП")).size() == 1, "Н → IП runs over the diamond");
    rig.set("Н-IП");
    rig.run(20);
    open(rig, "Н", "глухое пересечение на маршруте свободно");
    rig.train("2002", "5СП");
    const auto full = rig.world.explain(rig.signal("Н"));
    check(!full.open && full.first_unmet()->reason.subject == ref(rig.section("5СП")) && full.summary.find("Закрыт: секция 5СП занята (поезд 2002)") == 0, "a train on the other track closes Н: " + explain_text(full));
    // A console sees 5СП occupied, not that the train is on the crossing itself: closed once, the signal waits for its command anyway.
    const auto c = explain(rig.in(), rig.st(), rig.signal("Н"));
    check(!c.open && c.first_unmet() && c.first_unmet()->matter == Matter::reopening && explain_text(c).find("секция 5СП занята, на самом ли пересечении поезд, с пульта не видно") != std::string::npos,
          "a console says what it does not see: " + explain_text(c));
    // Before its first opening the signal's own reason is there, and the console names it.
    auto st = rig.st();
    for (auto& inst : st.routes) inst.needs_reopen = false;
    const auto why = explain(rig.in(), st, rig.signal("Н"));
    check(why.first_unmet() && why.first_unmet()->reason.subject == ref(rig.section("5СП")), "with the instance's own reason it is named: " + explain_text(why));
    rig.off("2002");
    closed(rig, "Н", Matter::reopening, "нужна команда «Повторное открытие»");
    told(rig.watch, "a diamond crossing");
    // ... and in the queue, by the train and by the route.
    Rig wait(changed);
    wait.train("2002", "5СП");
    wait.queue("Н-IП");
    const auto e = wait.world.explain(wait.signal("Н"));
    check(has(e.queue, Verdict::unmet, Matter::reason, ReasonCode::section_occupied, ref(wait.section("5СП")), {}), "Н → IП waits for the train on the other track: " + explain_text(e));
    told(wait.watch, "a diamond crossing, the queue");
}

// --- The route's own script

void game() {
    const auto summary = [](const GameSignal& g) { return explain(g).summary; };
    GameSignal g;
    g.mode = 2, g.route_set = 1, g.block_state = 1;
    check(summary(g) == "Скрипт карты: закрыт (блок-участок занят)", "a script's signal, its block taken: " + summary(g));
    g.block_state = 0, g.route_set = 0;
    check(summary(g) == "Скрипт карты: закрыт (стрелки никуда не ведут)", "its way not assembled: " + summary(g));
    g.route_set = 1;
    check(summary(g).find("хотя путь собран") != std::string::npos, "nothing known against it: " + summary(g));
    g.mode = 0;
    check(summary(g).find("ручной режим") != std::string::npos, "manual: " + summary(g));
    g.mode = 0 + 8;
    check(summary(g).find("задал диспетчер") != std::string::npos, "the dispatcher's own aspect: " + summary(g));
    g.mode = 2, g.aspect = 3, g.next = 0;
    check(summary(g) == "Скрипт карты: открыт, APPROACH_1" && explain_text(explain(g)).find("Следующий светофор: закрыт, STOP") != std::string::npos, "open: " + explain_text(explain(g)));
    g.next = GameSignal::no_next, g.route_set = -1, g.block_state = -1;
    check(explain_text(explain(g)).find("скрипт его не видит") != std::string::npos && explain(g).lines.size() == 3, "what is not written down is not said");
}

// Every rule of the table and every replacement of a mast has words of its own: no line stays empty.
void rules(const std::shared_ptr<const Infrastructure>& line) {
    const auto& table = *AspectTable::built_in();
    std::set<std::uint32_t> named;
    every_situation([&](const Situation& s) {
        const auto& i = table.indicate(s);
        if (i.rule != RuleId::none) check(table.rule_facts(i) != 0 || table.rules().size() == 0, "a rule names its facts");
        if (i.mast != RuleId::none) named.insert(table.mast_facts(i));
    });
    check(!named.empty(), "the masts' replacements name theirs");
    Rig rig(line);
    rig.run(1);
    for (std::size_t i = 0; i < rig.in().signals.size(); ++i) {
        const auto e = rig.world.explain(static_cast<SignalId>(i));
        check(!e.summary.empty() && !e.rule.empty() && !e.lines.empty(), rig.in().signals[i].key + " has its words");
        for (const auto& l : e.lines) check(!l.text.empty() && l.text.find("%") == std::string::npos, rig.in().signals[i].key + ": a line's words: " + l.text);
    }
}

// --- The recordings

void recordings(const std::shared_ptr<const sim::Line>& line) {
    std::size_t played = 0;
    for (const auto& entry : std::filesystem::directory_iterator(OPENRTS_SOURCE_DIR "/tests/data/signalling")) {
        if (entry.path().extension() != ".json5") continue;
        std::ifstream file(entry.path(), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const auto read = sim::read_recording(text, *line);
        const auto name = entry.path().filename().string();
        check(read.recording.has_value(), name + " reads: " + read.error);
        if (!read.recording) continue;
        tests::WhyWatch watch;
        const auto result = sim::replay(*read.recording, line, [&](const sim::Simulator& s, const sim::StepOutput&) { tests::why_holds(s.world(), watch, name); });
        (void)result;
        check(watch.open > 0 && watch.closed > 0, name + " has open signals and closed ones");
        told(watch, name);
        print(watch, name);
        ++played;
    }
    check(played >= 8, "recordings are played: " + std::to_string(played));
}

#if defined(OPENRTS_WITH_ROUTES)

// An installed route's line with trains and dispatchers' work: at every tick of its world.
void traffic(const std::filesystem::path& root, const std::string& route, const double minutes, const std::uint32_t seed, const std::size_t trains, const std::size_t examples) {
    const auto data = tests::test_temp_folder("openrts_signalling_why_test");
    tests::WhyWatch watch;
    Tick last = 0;
    std::map<std::string, std::string> said; // by the first reason of a closed signal: how it is told
    double told_s = 0.0;
    std::size_t told_n = 0;
    const auto result = tests::exercise(root, route, data, false, minutes, seed, trains, {}, [&](openrts::server::SignallingRouteHost& host, openrts::server::GameServer&, double) {
        const auto* world = &host.world();
        if (world->state().tick == last) return;
        last = world->state().tick;
        tests::why_holds(*world, watch, route);
        if (last % 50 != 0) return;
        // The words, of every signal every 5 s.
        for (std::size_t i = 0; i < world->infrastructure().signals.size(); ++i) {
            const auto began = std::chrono::steady_clock::now();
            const auto e = world->explain(static_cast<SignalId>(i));
            told_s += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
            ++told_n;
            check(!e.summary.empty() && !e.rule.empty(), route + ": " + world->infrastructure().signals[i].key + " has its words");
            const auto* first = e.first_unmet();
            const auto kind = first ? tests::matter_key(*first) + (e.queue.empty() ? "" : ", queue") : "open, " + e.rule;
            if (said.size() < examples) said.emplace(kind, world->infrastructure().signals[i].key + "\n" + explain_text(e));
        }
    });
    std::error_code ec;
    std::filesystem::remove_all(data, ec);
    if (!result.error.empty()) check(false, result.error);
    if (!result.ran) return;
    check(watch.asked > 0 && watch.open > 0 && watch.closed > 0, route + ": signals open and closed are asked");
    told(watch, route);
    print(watch, route);
    std::cout << "signalling why: " << route << ": trains " << result.trains << ", routes used " << result.used << ", with words " << told_n << " asked, "
              << (told_n > 0 ? told_s * 1e6 / static_cast<double>(told_n) : 0.0) << " us each\n";
    for (const auto& [kind, text] : said) std::cout << "--- " << kind << ": " << text << '\n';
}

#endif

} // namespace

int main(int argc, char** argv) {
    openrts::ui::set_ui_language(openrts::ui::UiLanguage::russian);
#if defined(OPENRTS_WITH_ROUTES)
    if (argc >= 2) {
        openrts::core::Utf8CommandLine command_line(argc, argv);
        openrts::core::utf8_console();
        const std::filesystem::path root(argv[1]);
        if (argc >= 4)
            traffic(root, argv[2], std::atof(argv[3]), argc >= 5 ? static_cast<std::uint32_t>(std::atoi(argv[4])) : 28u, argc >= 6 ? static_cast<std::size_t>(std::atoi(argv[5])) : 12u, 60);
        else traffic(root, "kuban_rts", 8.0, 31, 8, 0);
        if (failures == 0) std::cout << "signalling why: all checks passed\n";
        return failures == 0 ? 0 : 1;
    }
#else
    (void)argc;
    (void)argv;
#endif
    const auto loaded = sim::load_line(std::filesystem::path(OPENRTS_SOURCE_DIR "/arm/demo/sim-line.json5"));
    check(loaded.ok(), "the simulator's line reads: " + loaded.error);
    if (!loaded.ok()) return 1;
    const auto line = loaded.line->infra;
    opening(line);
    shunting(line);
    by_state(line);
    invitation(line);
    blocks(line);
    depot(line);
    queue(line);
    departures(line);
    beyond(line);
    semi_automatic(line);
    crossings(line);
    game();
    rules(line);
    recordings(loaded.line);
    if (failures == 0) std::cout << "signalling why: all checks passed\n";
    return failures == 0 ? 0 : 1;
}
